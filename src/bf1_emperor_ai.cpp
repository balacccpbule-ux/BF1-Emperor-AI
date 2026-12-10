#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "emperor_shared.h"

extern "C" {
__declspec(dllexport) alignas(64) EmperorAISharedState g_emp_shared = {};
}

namespace {

// Verified bf1bot.dll offsets
constexpr uintptr_t RVA_BF1_BASE_PTR       = 0xECA360;
constexpr uintptr_t RVA_BOT_COUNT          = 0xBADC18;
constexpr uintptr_t RVA_GAME_MODE          = 0x7EDFF8;
constexpr uintptr_t RVA_NOW_TICK           = 0xCB08F8;
constexpr uintptr_t RVA_SERVER_PLAYERS     = 0xBB1C00; // ServerPlayer*[254]
constexpr uintptr_t RVA_CLASS_TABLE        = 0xEBF810; // uint32_t[254]: 0=Assault,1=Medic,2=Support,3=Scout
constexpr uintptr_t RVA_GOAL_COUNT         = 0x7F3898; // uint32_t
constexpr uintptr_t RVA_GOAL_ARRAY         = 0x3145A0; // stride 0x38: +0x00=cp*, +0x08/0x0C/0x10=pos.xyz
constexpr uintptr_t RVA_BOT_NAV_BASE       = 0x32FFF0; // stride 0x15A8
constexpr uintptr_t RVA_SOLDIER_CNT        = 0xB7F8A8; // uint32_t
constexpr uintptr_t RVA_SOLDIER_TBL        = 0xB80CA0; // stride 0x40: +0x00=ServerPlayer*,+0x08=Soldier*,+0x10/+14/+18=pos,+0x1C=team,+0x20=valid

constexpr size_t    BOT_NAV_STRIDE         = 0x15A8;
constexpr size_t    NAV_OFF_SEARCH_STARTED = 0x08;
constexpr size_t    NAV_OFF_GOAL_IDX       = 0x28;
constexpr size_t    NAV_OFF_TPOS_X         = 0xF34;
constexpr size_t    NAV_OFF_TPOS_Y         = 0xF38;
constexpr size_t    NAV_OFF_TPOS_Z         = 0xF3C;
constexpr size_t    NAV_OFF_NEXT_REPLAN    = 0xF50;

// Verified BF1OFFLINE.exe offsets
constexpr uintptr_t BF1_RVA_CTX            = 0x39C92E0;
constexpr uintptr_t BF1_RVA_WORLD          = 0x39C92E8;
constexpr uintptr_t BF1_RVA_SOLDIER_VT     = 0x2C6F538;
constexpr uintptr_t BF1_RVA_HEALTH_VT      = 0x2CC9230;
constexpr uintptr_t BF1_RVA_PLAYER_EXT_OFF = 0x34AA138;
constexpr uintptr_t BF1_RVA_IS_WAITING_REV = 0x157F190;

constexpr uint64_t BOT_PERSONA_PREFIX_MASK = 0xFFFFFFFFFFFFFF00ULL;
constexpr uint64_t BOT_PERSONA_PREFIX_VAL  = 0x4246314400000000ULL;
constexpr uint32_t MAX_GOALS               = 32;

EmperorAISharedState& g_s = g_emp_shared;
HANDLE   g_self_proc = nullptr;
HMODULE  g_self_mod  = nullptr;

struct Vec3 {
    float x = 0.0f, y = 0.0f, z = 0.0f;
};

struct GoalInfo {
    bool    valid = false;
    int32_t owner = 0; // 0=neutral, 1=T1, 2=T2
    float   prog  = 0.0f;
    Vec3    pos;
    int32_t enemy_near_t1     = 0;
    int32_t enemy_near_t2     = 0;
    int32_t enemy_approach_t2 = 0;
    float   threat_score      = 0.0f;
};

struct DeathBeacon {
    bool     active = false;
    Vec3     pos;
    uint64_t expire_tick = 0;
};

constexpr size_t MAX_BEACONS = 16;
GoalInfo    g_goals[MAX_GOALS] = {};
uint32_t    g_goal_cnt = 0;
DeathBeacon g_beacons[2][MAX_BEACONS] = {};
uint32_t    g_beacon_cursor[2] = {0, 0};

uint8_t   g_was_alive[EMP_MAX_BOTS]          = {};
Vec3      g_prev_real_pos[EMP_MAX_BOTS]      = {};
uint8_t   g_has_prev_real_pos[EMP_MAX_BOTS]  = {};
uint16_t  g_still_ticks[EMP_MAX_BOTS]        = {};
Vec3      g_bot_pos[EMP_MAX_BOTS]            = {};
uint8_t   g_bot_has_pos[EMP_MAX_BOTS]        = {};
float     g_bot_hp[EMP_MAX_BOTS]             = {};
int32_t   g_bot_team[EMP_MAX_BOTS]           = {};
uint32_t  g_bot_cls[EMP_MAX_BOTS]            = {};
uint8_t   g_bot_alive[EMP_MAX_BOTS]          = {};
uint8_t   g_is_escort[EMP_MAX_BOTS]          = {};
uintptr_t g_bot_sp[EMP_MAX_BOTS]             = {};
uint64_t  g_last_goal_switch_tick[EMP_MAX_BOTS] = {};
uint64_t  g_last_alert_tick[EMP_MAX_BOTS]       = {};
uint64_t  g_last_medic_human_tick[EMP_MAX_BOTS] = {};
float     g_bot_prev_hp[EMP_MAX_BOTS]           = {};
uint64_t  g_under_fire_until[EMP_MAX_BOTS]      = {};
uint64_t  g_heavy_hit_until[EMP_MAX_BOTS]       = {};
uint64_t  g_last_jump_tick[EMP_MAX_BOTS]        = {};
uint64_t  g_last_evade_replan[EMP_MAX_BOTS]     = {};
uint8_t   g_bot_exposed_open[EMP_MAX_BOTS]      = {};
uint16_t  g_still_move_ticks[EMP_MAX_BOTS]      = {};
uint32_t  g_move_seq[EMP_MAX_BOTS]              = {};
int32_t   g_flank_goal[EMP_MAX_BOTS]            = {};
Vec3      g_flank_wp[EMP_MAX_BOTS]              = {};
Vec3      g_anchor_pos[EMP_MAX_BOTS]            = {};
uint8_t   g_has_anchor_pos[EMP_MAX_BOTS]        = {};
uint16_t  g_anchor_ticks[EMP_MAX_BOTS]          = {};
uint8_t   g_bot_wants_move[EMP_MAX_BOTS]        = {};
uint8_t   g_bot_firing_now[EMP_MAX_BOTS]        = {};
uint64_t  g_unstuck_until[EMP_MAX_BOTS]         = {};
uint8_t   g_unstuck_attempts[EMP_MAX_BOTS]      = {};
uint64_t  g_last_clash_tick[EMP_MAX_BOTS]       = {};
uint8_t   g_bot_in_veh[EMP_MAX_BOTS]            = {};
uint16_t  g_bot_rear_idle_ticks[EMP_MAX_BOTS]   = {};
uint64_t  g_last_clump_spread_tick[EMP_MAX_BOTS]= {};
uint64_t  g_spread_until[EMP_MAX_BOTS]          = {};
float     g_spread_side[EMP_MAX_BOTS]           = {};
uint64_t  g_push_until[EMP_MAX_BOTS]            = {};
uintptr_t g_human_last_soldier                  = 0;
Vec3      g_human_last_pos{};
uint8_t   g_has_human_last_pos                  = 0;
uint32_t  g_final_move_calls                    = 0;

uint64_t g_last_dir_tick = 0;
SHORT    g_prev_f9 = 0, g_prev_f10 = 0, g_prev_f11 = 0;

template <typename T>
bool SafeRead(uintptr_t addr, T& out) {
    if (addr < 0x10000ULL || addr > 0x00007FFFFFFFFFFFULL) return false;
    SIZE_T got = 0;
    return ReadProcessMemory(g_self_proc ? g_self_proc : GetCurrentProcess(),
                             reinterpret_cast<LPCVOID>(addr), &out, sizeof(T), &got) && got == sizeof(T);
}

template <typename T>
bool SafeWrite(uintptr_t addr, const T& val) {
    if (addr < 0x10000ULL || addr > 0x00007FFFFFFFFFFFULL) return false;
    SIZE_T written = 0;
    return WriteProcessMemory(g_self_proc ? g_self_proc : GetCurrentProcess(),
                              reinterpret_cast<LPVOID>(addr), &val, sizeof(T), &written) && written == sizeof(T);
}

void LogEvent(const char* fmt, ...) {
    char dirBuf[MAX_PATH] = {};
    if (g_self_mod && GetModuleFileNameA(g_self_mod, dirBuf, MAX_PATH) > 0) {
        char* slash = std::strrchr(dirBuf, '\\');
        if (slash) *(slash + 1) = '\0';
    } else {
        DWORD tlen = GetTempPathA(MAX_PATH, dirBuf);
        if (tlen == 0 || tlen >= MAX_PATH) {
            std::strcpy(dirBuf, ".\\");
        }
    }
    char pathBuf[MAX_PATH] = {};
    std::snprintf(pathBuf, sizeof(pathBuf), "%semperor_ai.log", dirBuf);

    FILE* fp = std::fopen(pathBuf, "a");
    if (!fp) return;

    SYSTEMTIME st;
    GetLocalTime(&st);
    std::fprintf(fp, "[%04u-%02u-%02u %02u:%02u:%02u.%03u] ",
                 st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);

    va_list args;
    va_start(args, fmt);
    std::vfprintf(fp, fmt, args);
    va_end(args);
    std::fputc('\n', fp);
    std::fclose(fp);
}

uintptr_t GetBf1BotBase() {
    static uintptr_t cached = 0;
    if (!cached) {
        HMODULE h = GetModuleHandleW(L"bf1bot.dll");
        if (h) cached = reinterpret_cast<uintptr_t>(h);
    }
    return cached;
}

float ReadSoldierHp(uintptr_t soldier, uintptr_t bf1_base, bool& out_valid) {
    out_valid = false;
    if (soldier < 0x10000ULL) return -1.0f;
    uintptr_t vt = 0;
    if (!SafeRead(soldier, vt) || vt != bf1_base + BF1_RVA_SOLDIER_VT) return -1.0f;

    uintptr_t hc = 0;
    float hp = -1.0f;
    if (SafeRead(soldier + 0x210, hc) && hc > 0x10000ULL) {
        uintptr_t hcvt = 0;
        if (SafeRead(hc, hcvt) && hcvt == bf1_base + BF1_RVA_HEALTH_VT) {
            SafeRead(hc + 0x20, hp);
        }
    }
    out_valid = true;
    return hp;
}

bool IsHumanInManDown(uintptr_t sp, uintptr_t last_soldier, uintptr_t bf1_base) {
    if (sp < 0x10000ULL || last_soldier < 0x10000ULL) return false;
    uint32_t ext_off = 0;
    if (!SafeRead(bf1_base + BF1_RVA_PLAYER_EXT_OFF, ext_off) || ext_off < 0x1DE0u || ext_off > 0x4000u) {
        return false;
    }
    using IsWaitingRevFn = uint8_t(__fastcall*)(void*);
    if (reinterpret_cast<IsWaitingRevFn>(bf1_base + BF1_RVA_IS_WAITING_REV)(reinterpret_cast<void*>(sp + ext_off)) == 0) {
        return false;
    }
    uintptr_t vt = 0;
    if (!SafeRead(last_soldier, vt) || vt != bf1_base + BF1_RVA_SOLDIER_VT) return false;
    uintptr_t hc = 0;
    if (!SafeRead(last_soldier + 0x210, hc) || hc < 0x10000ULL) return false;
    uintptr_t hcvt = 0;
    if (!SafeRead(hc, hcvt) || hcvt != bf1_base + BF1_RVA_HEALTH_VT) return false;
    float hp = 1.0f;
    if (!SafeRead(hc + 0x20, hp) || hp > 0.0f) return false;
    uintptr_t owner_ref = 0, owner_ptr = 0;
    if (!SafeRead(last_soldier + 0x290, owner_ref) || owner_ref < 0x10000ULL) return false;
    if (!SafeRead(owner_ref, owner_ptr) || owner_ptr != sp + 0x08) return false;
    return true;
}

float Dist2DSq(const Vec3& a, const Vec3& b) {
    float dx = a.x - b.x;
    float dz = a.z - b.z;
    return dx * dx + dz * dz;
}

Vec3 ComputeDispersedSlot(const Vec3& center, uint32_t bot_idx, uint32_t salt, float min_r, float max_r) {
    float angle = static_cast<float>((bot_idx * 73u + salt * 19u) % 360u) * 0.01745329f;
    float frac  = static_cast<float>((bot_idx * 37u + salt * 13u) % 100u) / 99.0f;
    float r     = min_r + frac * (max_r - min_r);
    return Vec3{
        center.x + std::cos(angle) * r,
        center.y,
        center.z + std::sin(angle) * r
    };
}

bool WriteBotTargetPos(uintptr_t bf1bot_base, uint32_t bot_idx, const Vec3& tgt, bool force_replan) {
    if (!std::isfinite(tgt.x) || !std::isfinite(tgt.y) || !std::isfinite(tgt.z)) return false;
    uintptr_t nav = bf1bot_base + RVA_BOT_NAV_BASE + static_cast<uintptr_t>(bot_idx) * BOT_NAV_STRIDE;
    uint8_t search_started = 1;
    if (!SafeRead(nav + NAV_OFF_SEARCH_STARTED, search_started) || search_started != 0) {
        return false; // NEVER mutate BotNav while async A* is running!
    }
    SafeWrite(nav + NAV_OFF_TPOS_X, tgt.x);
    SafeWrite(nav + NAV_OFF_TPOS_Y, tgt.y);
    SafeWrite(nav + NAV_OFF_TPOS_Z, tgt.z);
    if (force_replan) {
        uint64_t zero = 0;
        SafeWrite(nav + NAV_OFF_NEXT_REPLAN, zero);
    }
    return true;
}

bool WriteBotTargetPosIfChanged(
    uintptr_t bf1bot_base, uint32_t bot_idx, const Vec3& cur_tpos, const Vec3& tgt,
    float min_diff_m, bool force_replan)
{
    if (std::isfinite(cur_tpos.x) && std::isfinite(cur_tpos.z) &&
        (cur_tpos.x != 0.0f || cur_tpos.z != 0.0f)) {
        if (Dist2DSq(cur_tpos, tgt) <= min_diff_m * min_diff_m) {
            return false; // Avoid 10Hz waypoint jitter ("东张西望")
        }
    }
    return WriteBotTargetPos(bf1bot_base, bot_idx, tgt, force_replan);
}

void PushDeathBeacon(int32_t team, const Vec3& pos, uint64_t now_tick) {
    if (team != 1 && team != 2) return;
    if (!std::isfinite(pos.x) || !std::isfinite(pos.z) || (pos.x == 0.0f && pos.z == 0.0f)) return;
    int t = team - 1;
    uint32_t idx = g_beacon_cursor[t] % MAX_BEACONS;
    g_beacon_cursor[t] += 1;
    g_beacons[t][idx].active = true;
    g_beacons[t][idx].pos = pos;
    g_beacons[t][idx].expire_tick = now_tick + 180; // ~6 seconds
}

void ClearRoundCaches() {
    std::memset(g_beacons, 0, sizeof(g_beacons));
    std::memset(g_was_alive, 0, sizeof(g_was_alive));
    std::memset(g_has_prev_real_pos, 0, sizeof(g_has_prev_real_pos));
    std::memset(g_still_ticks, 0, sizeof(g_still_ticks));
    std::memset(g_last_goal_switch_tick, 0, sizeof(g_last_goal_switch_tick));
    std::memset(g_last_alert_tick, 0, sizeof(g_last_alert_tick));
    std::memset(g_last_medic_human_tick, 0, sizeof(g_last_medic_human_tick));
    std::memset(g_bot_prev_hp, 0, sizeof(g_bot_prev_hp));
    std::memset(g_under_fire_until, 0, sizeof(g_under_fire_until));
    std::memset(g_heavy_hit_until, 0, sizeof(g_heavy_hit_until));
    std::memset(g_last_jump_tick, 0, sizeof(g_last_jump_tick));
    std::memset(g_last_evade_replan, 0, sizeof(g_last_evade_replan));
    std::memset(g_bot_exposed_open, 0, sizeof(g_bot_exposed_open));
    std::memset(g_still_move_ticks, 0, sizeof(g_still_move_ticks));
    std::memset(g_move_seq, 0, sizeof(g_move_seq));
    std::fill_n(g_flank_goal, EMP_MAX_BOTS, -1);
    std::fill_n(g_flank_wp, EMP_MAX_BOTS, Vec3{});
    std::fill_n(g_anchor_pos, EMP_MAX_BOTS, Vec3{});
    std::memset(g_has_anchor_pos, 0, sizeof(g_has_anchor_pos));
    std::memset(g_anchor_ticks, 0, sizeof(g_anchor_ticks));
    std::memset(g_bot_wants_move, 0, sizeof(g_bot_wants_move));
    std::memset(g_bot_firing_now, 0, sizeof(g_bot_firing_now));
    std::memset(g_unstuck_until, 0, sizeof(g_unstuck_until));
    std::memset(g_unstuck_attempts, 0, sizeof(g_unstuck_attempts));
    std::memset(g_last_clash_tick, 0, sizeof(g_last_clash_tick));
    std::memset(g_bot_in_veh, 0, sizeof(g_bot_in_veh));
    std::memset(g_bot_rear_idle_ticks, 0, sizeof(g_bot_rear_idle_ticks));
    std::memset(g_last_clump_spread_tick, 0, sizeof(g_last_clump_spread_tick));
    std::memset(g_spread_until, 0, sizeof(g_spread_until));
    std::memset(g_spread_side, 0, sizeof(g_spread_side));
    std::memset(g_push_until, 0, sizeof(g_push_until));
    g_human_last_soldier = 0;
    g_human_last_pos = Vec3{};
    g_has_human_last_pos = 0;
}

void Emp_RunDirectorIfDue(uintptr_t bf1bot_base) {
    if (!g_s.enable || !bf1bot_base) return;

    uint64_t now_tick = 0;
    if (!SafeRead(bf1bot_base + RVA_NOW_TICK, now_tick)) return;
    if (now_tick >= g_last_dir_tick && (now_tick - g_last_dir_tick) < 3) {
        return; // ~10Hz Director cadence
    }
    if (now_tick < g_last_dir_tick) {
        ClearRoundCaches();
    }
    g_last_dir_tick = now_tick;
    g_s.director_ticks += 1;

    // Hotkey edge triggers (F9=FOLLOW, F10=CHARGE, F11=AUTO)
    SHORT f9  = GetAsyncKeyState(VK_F9);
    SHORT f10 = GetAsyncKeyState(VK_F10);
    SHORT f11 = GetAsyncKeyState(VK_F11);
    if ((f9 & 0x8000) && !(g_prev_f9 & 0x8000)) {
        g_s.order_mode = EMP_ORDER_FOLLOW_HUMAN;
        g_s.escort_count = 10;
        LogEvent("ORDER_HOTKEY F9 -> FOLLOW_HUMAN (escort=10)");
    } else if ((f10 & 0x8000) && !(g_prev_f10 & 0x8000)) {
        g_s.order_mode = EMP_ORDER_ALL_OUT_CHARGE;
        g_s.escort_count = 3;
        LogEvent("ORDER_HOTKEY F10 -> ALL_OUT_CHARGE");
    } else if ((f11 & 0x8000) && !(g_prev_f11 & 0x8000)) {
        g_s.order_mode = EMP_ORDER_AUTO;
        g_s.escort_count = 4;
        LogEvent("ORDER_HOTKEY F11 -> AUTO (escort=4)");
    }
    g_prev_f9 = f9;
    g_prev_f10 = f10;
    g_prev_f11 = f11;

    uintptr_t bf1_base = 0;
    if (!SafeRead(bf1bot_base + RVA_BF1_BASE_PTR, bf1_base) || bf1_base < 0x10000ULL) return;

    uintptr_t world = 0;
    SafeRead(bf1_base + BF1_RVA_WORLD, world);
    if (world != g_s.last_world) {
        g_s.last_world = world;
        ClearRoundCaches();
    }
    if (world < 0x10000ULL) return;

    int32_t mode = 0;
    SafeRead(bf1bot_base + RVA_GAME_MODE, mode);
    g_s.game_mode = mode;

    uint32_t bot_count = 0;
    SafeRead(bf1bot_base + RVA_BOT_COUNT, bot_count);
    if (bot_count > EMP_MAX_BOTS) bot_count = EMP_MAX_BOTS;
    g_s.bot_count = bot_count;

    // 1. Scan active goals (MAX_GOALS = 32 to avoid truncation on multi-sector Operations!)
    uint32_t gcnt = 0;
    SafeRead(bf1bot_base + RVA_GOAL_COUNT, gcnt);
    if (gcnt > MAX_GOALS) gcnt = MAX_GOALS;
    g_goal_cnt = gcnt;
    uint32_t valid_goal_count = 0;
    for (uint32_t i = 0; i < gcnt; ++i) {
        g_goals[i] = GoalInfo{};
        uintptr_t entry = bf1bot_base + RVA_GOAL_ARRAY + static_cast<uintptr_t>(i) * 0x38;
        uintptr_t cp = 0;
        if (!SafeRead(entry + 0x00, cp) || cp < 0x10000ULL) continue;
        uint8_t flags = 0;
        SafeRead(cp + 0x2FC, flags);
        if ((flags & 0x12u) != 0x12u) continue;
        SafeRead(cp + 0x180, g_goals[i].owner);
        SafeRead(cp + 0x2EC, g_goals[i].prog);
        SafeRead(entry + 0x08, g_goals[i].pos.x);
        SafeRead(entry + 0x0C, g_goals[i].pos.y);
        SafeRead(entry + 0x10, g_goals[i].pos.z);
        if (std::isfinite(g_goals[i].pos.x) && std::isfinite(g_goals[i].pos.z)) {
            g_goals[i].valid = true;
            valid_goal_count++;
        }
    }

    // 2. Scan active SoldierTbl (+0x00 = ServerPlayer*, +0x10/+14/+18 = exact 3D pos, +0x1C = team, +0x20 = valid)
    struct SolSample { uintptr_t sp; Vec3 pos; int32_t team; };
    SolSample active_sol[255] = {};
    uint32_t active_sol_cnt = 0;
    uint32_t scnt = 0;
    SafeRead(bf1bot_base + RVA_SOLDIER_CNT, scnt);
    if (scnt > 255) scnt = 255;

    Vec3 t1_centroid{};
    int  t1_sol_cnt = 0;
    for (uint32_t s = 0; s < scnt; ++s) {
        uintptr_t ent = bf1bot_base + RVA_SOLDIER_TBL + static_cast<uintptr_t>(s) * 0x40;
        uint8_t valid = 0;
        SafeRead(ent + 0x20, valid);
        if (!valid) continue;
        SolSample ss{};
        SafeRead(ent + 0x00, ss.sp);
        SafeRead(ent + 0x10, ss.pos.x);
        SafeRead(ent + 0x14, ss.pos.y);
        SafeRead(ent + 0x18, ss.pos.z);
        SafeRead(ent + 0x1C, ss.team);
        if (!std::isfinite(ss.pos.x) || !std::isfinite(ss.pos.z)) continue;
        if (ss.team != 1 && ss.team != 2) continue;
        active_sol[active_sol_cnt++] = ss;
        if (ss.team == 1) {
            t1_centroid.x += ss.pos.x;
            t1_centroid.y += ss.pos.y;
            t1_centroid.z += ss.pos.z;
            t1_sol_cnt++;
        }
        for (uint32_t g = 0; g < g_goal_cnt; ++g) {
            if (!g_goals[g].valid) continue;
            float d2g = Dist2DSq(ss.pos, g_goals[g].pos);
            if (d2g <= 35.0f * 35.0f) {
                if (ss.team == 2) g_goals[g].enemy_near_t1 += 1;
                else g_goals[g].enemy_near_t2 += 1;
            }
            if (ss.team == 1 && d2g <= 90.0f * 90.0f) {
                g_goals[g].enemy_approach_t2 += 1;
            }
        }
    }

    bool has_attacker_front = false;
    if (t1_sol_cnt > 0) {
        t1_centroid.x /= static_cast<float>(t1_sol_cnt);
        t1_centroid.y /= static_cast<float>(t1_sol_cnt);
        t1_centroid.z /= static_cast<float>(t1_sol_cnt);
        has_attacker_front = true;
    }

    // Build active goal lists & rank active goals by threat score for Defender dynamic reinforcement
    uint32_t valid_goals[MAX_GOALS]     = {};
    uint32_t t1_attack_goals[MAX_GOALS] = {};
    uint32_t t2_attack_goals[MAX_GOALS] = {};
    uint32_t valid_list_cnt = 0, t1_attack_cnt = 0, t2_attack_cnt = 0;
    int hot_goal = -1;
    float best_threat = -1.0f;
    bool has_quiet_goal = false;
    for (uint32_t g = 0; g < g_goal_cnt; ++g) {
        if (!g_goals[g].valid) continue;
        valid_goals[valid_list_cnt++] = g;
        if (g_goals[g].owner != 1) t1_attack_goals[t1_attack_cnt++] = g;
        if (g_goals[g].owner != 2) t2_attack_goals[t2_attack_cnt++] = g;
        float sc = ((g_goals[g].owner != 2) ? 100.0f : 0.0f) +
                   std::max(0.0f, 100.0f - g_goals[g].prog) +
                   static_cast<float>(g_goals[g].enemy_near_t2) * 14.0f +
                   static_cast<float>(g_goals[g].enemy_approach_t2) * 3.0f;
        g_goals[g].threat_score = sc;
        bool threatened = (g_goals[g].owner != 2) || (g_goals[g].prog < 96.0f) ||
                          (g_goals[g].enemy_near_t2 >= 1) || (g_goals[g].enemy_approach_t2 >= 3);
        if (threatened && sc > best_threat) {
            best_threat = sc;
            hot_goal = static_cast<int>(g);
        }
        if (g_goals[g].owner == 2 && g_goals[g].prog >= 98.0f && g_goals[g].enemy_near_t2 == 0) {
            has_quiet_goal = true;
        }
    }

    // 3. Find local human player + match exact 3D position via SoldierTbl[s].sp == human_sp
    bool human_valid = false;
    bool human_needs_medic = false;
    int32_t human_team = 0;
    Vec3 human_pos{};
    uintptr_t human_sp = 0;
    uintptr_t ctx = 0, pm = 0;
    if (SafeRead(bf1_base + BF1_RVA_CTX, ctx) && ctx > 0x10000ULL &&
        SafeRead(ctx + 0x68, pm) && pm > 0x10000ULL) {
        uint32_t pcount = 0;
        uintptr_t parr = 0;
        SafeRead(pm + 0x10, pcount);
        SafeRead(pm + 0x2C0, parr);
        if (pcount > 256) pcount = 256;
        if (parr > 0x10000ULL) {
            for (uint32_t p = 0; p < pcount; ++p) {
                uintptr_t sp = 0;
                if (!SafeRead(parr + static_cast<uintptr_t>(p) * 8, sp) || sp < 0x10000ULL) continue;
                uint64_t persona_id = 0;
                SafeRead(sp + 0x38, persona_id);
                if ((persona_id & BOT_PERSONA_PREFIX_MASK) == BOT_PERSONA_PREFIX_VAL) continue;
                int32_t t = 0;
                SafeRead(sp + 0x1C34, t);
                if (t != 1 && t != 2) continue;
                human_sp = sp;
                human_team = t;
                g_s.human_team = t;
                uintptr_t sol = 0;
                SafeRead(sp + 0x1D18, sol);
                bool sv = false;
                float hp = ReadSoldierHp(sol, bf1_base, sv);
                if (sol != 0 && sv) {
                    human_needs_medic = (hp <= 65.0f);
                    for (uint32_t s = 0; s < active_sol_cnt; ++s) {
                        if (active_sol[s].sp == human_sp) {
                            human_pos = active_sol[s].pos;
                            human_valid = true;
                            if (hp > 0.0f) {
                                g_human_last_soldier = sol;
                                g_human_last_pos = human_pos;
                                g_has_human_last_pos = 1;
                            }
                            break;
                        }
                    }
                } else if (sol == 0 && g_has_human_last_pos && IsHumanInManDown(human_sp, g_human_last_soldier, bf1_base)) {
                    // Human is downed in ManDown and revivable — actively pull nearby medics to revive!
                    human_pos = g_human_last_pos;
                    human_valid = true;
                    human_needs_medic = true;
                }
                break;
            }
        }
    }

    // 4. Match every bot's ServerPlayer*, class, HP, and exact real-time 3D pos via SoldierTbl
    Vec3 t1_med_pos{};
    int  t1_med_cnt = 0;
    std::memset(g_is_escort, 0, sizeof(g_is_escort));

    for (uint32_t i = 0; i < bot_count; ++i) {
        g_bot_alive[i] = 0;
        g_bot_has_pos[i] = 0;
        g_bot_hp[i] = -1.0f;
        uintptr_t sp = 0;
        if (!SafeRead(bf1bot_base + RVA_SERVER_PLAYERS + static_cast<uintptr_t>(i) * 8, sp) || sp < 0x10000ULL) {
            if (g_was_alive[i]) {
                g_was_alive[i] = 0;
                if (g_has_prev_real_pos[i]) PushDeathBeacon(g_bot_team[i], g_prev_real_pos[i], now_tick);
            }
            continue;
        }
        g_bot_sp[i] = sp;
        int32_t team = 0;
        SafeRead(sp + 0x1C34, team);
        if (team != 1 && team != 2) continue;
        g_bot_team[i] = team;

        uint32_t cls = 0;
        SafeRead(bf1bot_base + RVA_CLASS_TABLE + static_cast<uintptr_t>(i) * 4, cls);
        g_bot_cls[i] = cls;

        uintptr_t sol = 0, veh = 0;
        SafeRead(sp + 0x1D18, sol);
        SafeRead(sp + 0x1D38, veh);
        bool sv = false;
        float hp = ReadSoldierHp(sol, bf1_base, sv);
        bool alive = (sol != 0 && sv && hp > 0.0f);
        g_bot_hp[i] = hp;
        g_bot_alive[i] = alive ? 1 : 0;
        g_bot_in_veh[i] = (veh != 0) ? 1 : 0;

        if (!alive || g_bot_in_veh[i]) {
            if (!alive && g_was_alive[i] && g_has_prev_real_pos[i]) {
                PushDeathBeacon(team, g_prev_real_pos[i], now_tick);
            }
            g_was_alive[i] = alive ? 1 : 0;
            g_still_ticks[i] = 0;
            g_has_prev_real_pos[i] = 0;
            g_bot_prev_hp[i] = alive ? hp : 0.0f;
            g_under_fire_until[i] = 0;
            g_heavy_hit_until[i] = 0;
            g_bot_exposed_open[i] = 0;
            g_still_move_ticks[i] = 0;
            g_flank_goal[i] = -1;
            g_has_anchor_pos[i] = 0;
            g_anchor_ticks[i] = 0;
            g_bot_wants_move[i] = 0;
            g_bot_firing_now[i] = 0;
            g_unstuck_until[i] = 0;
            g_unstuck_attempts[i] = 0;
            g_last_clash_tick[i] = 0;
            g_bot_rear_idle_ticks[i] = 0;
            g_spread_until[i] = 0;
            g_push_until[i] = 0;
            continue;
        }
        g_was_alive[i] = 1;

        if (g_bot_prev_hp[i] > 0.0f && hp > 0.0f && (g_bot_prev_hp[i] - hp) >= 1.0f) {
            float dmg = g_bot_prev_hp[i] - hp;
            g_under_fire_until[i] = now_tick + ((hp < 65.0f || dmg >= 18.0f) ? 135ULL : 90ULL);
            if (dmg >= 20.0f) {
                g_heavy_hit_until[i] = now_tick + 30ULL;
            }
        }
        g_bot_prev_hp[i] = hp;

        for (uint32_t s = 0; s < active_sol_cnt; ++s) {
            if (active_sol[s].sp == sp) {
                g_bot_pos[i] = active_sol[s].pos;
                g_bot_has_pos[i] = 1;
                break;
            }
        }

        uint8_t in_cover = 0;
        if (g_bot_has_pos[i]) {
            for (uint32_t g = 0; g < g_goal_cnt; ++g) {
                if (!g_goals[g].valid) continue;
                bool active_front = (g_goals[g].owner != team) || (g_goals[g].prog < 98.0f) ||
                                    ((team == 1) ? (g_goals[g].enemy_near_t1 > 0) : (g_goals[g].enemy_near_t2 > 0));
                if (active_front && Dist2DSq(g_bot_pos[i], g_goals[g].pos) <= 20.0f * 20.0f) {
                    in_cover = 1;
                    break;
                }
            }
            g_bot_exposed_open[i] = in_cover ? 0 : 1;
        } else {
            g_bot_exposed_open[i] = 0;
        }
        if (team == 1 && cls == 1 && g_bot_has_pos[i]) {
            t1_med_pos.x += g_bot_pos[i].x;
            t1_med_pos.y += g_bot_pos[i].y;
            t1_med_pos.z += g_bot_pos[i].z;
            t1_med_cnt++;
        }
    }
    if (t1_med_cnt > 0) {
        t1_med_pos.x /= static_cast<float>(t1_med_cnt);
        t1_med_pos.y /= static_cast<float>(t1_med_cnt);
        t1_med_pos.z /= static_cast<float>(t1_med_cnt);
    }

    // 5. Assign Human Escort Squad based on exact distance to human_pos
    int escort_limit = (g_s.order_mode == EMP_ORDER_FOLLOW_HUMAN) ? 10 :
                       (g_s.order_mode == EMP_ORDER_ALL_OUT_CHARGE) ? 3 : 4;
    g_s.escort_count = escort_limit;
    if (human_valid && (human_team == 1 || human_team == 2)) {
        float max_dist_sq = (g_s.order_mode == EMP_ORDER_FOLLOW_HUMAN) ? (120.0f * 120.0f) : (45.0f * 45.0f);
        int medics_picked = 0;
        int picked = 0;
        // Greedy nearest passes (Medics first up to 2, then closest Assault/Support)
        for (int pass = 0; pass < 2 && picked < escort_limit; ++pass) {
            while (picked < escort_limit) {
                int best_idx = -1;
                float best_d2 = max_dist_sq;
                for (uint32_t i = 0; i < bot_count; ++i) {
                    if (!g_bot_alive[i] || !g_bot_has_pos[i] || g_bot_team[i] != human_team || g_is_escort[i]) continue;
                    if (pass == 0 && (g_bot_cls[i] != 1 || medics_picked >= 2)) continue;
                    if (pass == 1 && g_bot_cls[i] == 3 && g_s.order_mode != EMP_ORDER_FOLLOW_HUMAN) continue;
                    float d2 = Dist2DSq(g_bot_pos[i], human_pos);
                    if (d2 < best_d2) {
                        best_d2 = d2;
                        best_idx = static_cast<int>(i);
                    }
                }
                if (best_idx < 0) break;
                g_is_escort[best_idx] = 1;
                picked++;
                if (pass == 0) medics_picked++;
            }
        }
    }

    // 6. Apply Per-Bot Doctrine
    for (uint32_t i = 0; i < bot_count; ++i) {
        if (!g_bot_alive[i] || g_bot_in_veh[i]) continue;
        int32_t team = g_bot_team[i];
        uintptr_t nav = bf1bot_base + RVA_BOT_NAV_BASE + static_cast<uintptr_t>(i) * BOT_NAV_STRIDE;

        uint8_t search_started = 1;
        SafeRead(nav + NAV_OFF_SEARCH_STARTED, search_started);

        int32_t goal_idx = -1;
        SafeRead(nav + NAV_OFF_GOAL_IDX, goal_idx);
        bool has_valid_goal = (goal_idx >= 0 && static_cast<uint32_t>(goal_idx) < g_goal_cnt && g_goals[goal_idx].valid);
        bool has_pos = (g_bot_has_pos[i] != 0);

        // Active Frontline Goal Reassignment: eliminate goal_idx==-1, stale old-sector flags, and rear-flag idling!
        if (search_started == 0 && valid_list_cnt > 0) {
            int32_t desired_g = -1;
            bool force_push = false;
            if (!has_valid_goal) {
                if (mode == 2 && team == 1 && t1_attack_cnt > 0) {
                    desired_g = static_cast<int32_t>(t1_attack_goals[(i >> 2) % t1_attack_cnt]);
                } else if (mode == 2 && team == 2 && hot_goal >= 0 && (i % 10u) < 8u) {
                    desired_g = hot_goal;
                } else if (mode != 2) {
                    uint32_t ecnt = (team == 1) ? t1_attack_cnt : t2_attack_cnt;
                    const uint32_t* earr = (team == 1) ? t1_attack_goals : t2_attack_goals;
                    desired_g = (ecnt > 0) ? static_cast<int32_t>(earr[(i >> 2) % ecnt])
                                           : static_cast<int32_t>(valid_goals[i % valid_list_cnt]);
                } else {
                    desired_g = static_cast<int32_t>(valid_goals[(i >> 2) % valid_list_cnt]);
                }
                force_push = true;
            } else if (mode == 2 && team == 1 && g_goals[goal_idx].owner == 1 && g_goals[goal_idx].prog >= 98.0f &&
                       t1_attack_cnt > 0 && now_tick >= g_last_goal_switch_tick[i] + 45) {
                desired_g = static_cast<int32_t>(t1_attack_goals[(i >> 2) % t1_attack_cnt]);
                force_push = true;
            } else if (mode != 2 && g_goals[goal_idx].owner == team && g_goals[goal_idx].prog >= 98.0f &&
                       ((team == 1) ? (g_goals[goal_idx].enemy_near_t1 == 0) : (g_goals[goal_idx].enemy_near_t2 == 0)) &&
                       ((team == 1) ? (t1_attack_cnt > 0) : (t2_attack_cnt > 0)) &&
                       (i % 10u) < 9u && now_tick >= g_last_goal_switch_tick[i] + 75) {
                uint32_t ecnt = (team == 1) ? t1_attack_cnt : t2_attack_cnt;
                const uint32_t* earr = (team == 1) ? t1_attack_goals : t2_attack_goals;
                desired_g = static_cast<int32_t>(earr[(i >> 2) % ecnt]);
                force_push = true;
            }
            if (desired_g >= 0 && desired_g != goal_idx) {
                uint64_t zero = 0;
                SafeWrite(nav + NAV_OFF_GOAL_IDX, desired_g);
                SafeWrite(nav + NAV_OFF_NEXT_REPLAN, zero);
                Vec3 slot = ComputeDispersedSlot(g_goals[desired_g].pos, i, 1, 6.0f, 16.0f);
                WriteBotTargetPos(bf1bot_base, i, slot, true);
                g_last_goal_switch_tick[i] = now_tick;
                if (force_push) g_push_until[i] = now_tick + 30ULL;
                goal_idx = desired_g;
                has_valid_goal = true;
            }
        }

        Vec3 gpos = has_valid_goal ? g_goals[goal_idx].pos : g_bot_pos[i];
        float dist_to_goal_sq = (has_pos && has_valid_goal) ? Dist2DSq(g_bot_pos[i], gpos) : 9999.0f;

        // 2-Tier Physical + Nav Escalating Anti-Stuck (runs even when A* search_started != 0!)
        bool real_stuck = false;
        if (has_pos) {
            if (!g_has_prev_real_pos[i]) {
                g_prev_real_pos[i] = g_bot_pos[i];
                g_has_prev_real_pos[i] = 1;
                g_still_ticks[i] = 0;
            } else if (Dist2DSq(g_bot_pos[i], g_prev_real_pos[i]) < 1.5f * 1.5f) {
                if (g_bot_wants_move[i] && !g_bot_firing_now[i] && now_tick >= g_unstuck_until[i]) {
                    g_still_ticks[i] += 1;
                    if (g_still_ticks[i] >= 25) {
                        g_still_ticks[i] = 0;
                        real_stuck = true;
                    }
                } else if (!g_bot_wants_move[i]) {
                    g_still_ticks[i] = 0;
                }
            } else {
                g_prev_real_pos[i] = g_bot_pos[i];
                g_still_ticks[i] = 0;
            }

            // Macro-oscillation detector (catches bots pacing 2m back & forth in rooms/corners/trenches)
            if (!g_has_anchor_pos[i]) {
                g_anchor_pos[i] = g_bot_pos[i];
                g_has_anchor_pos[i] = 1;
                g_anchor_ticks[i] = 0;
            } else if (Dist2DSq(g_bot_pos[i], g_anchor_pos[i]) >= 4.5f * 4.5f) {
                g_anchor_pos[i] = g_bot_pos[i];
                g_anchor_ticks[i] = 0;
                g_unstuck_attempts[i] = 0;
            } else if (!real_stuck && g_bot_wants_move[i] &&
                       dist_to_goal_sq > 20.0f * 20.0f &&
                       now_tick >= g_under_fire_until[i] &&
                       g_bot_cls[i] != 3 &&
                       now_tick >= g_unstuck_until[i]) {
                g_anchor_ticks[i] += 1;
                if (g_anchor_ticks[i] >= 65) {
                    g_anchor_ticks[i] = 0;
                    real_stuck = true;
                }
            }
        }
        if (real_stuck) {
            uint8_t attempt = static_cast<uint8_t>(std::min<int>(g_unstuck_attempts[i] + 1, 10));
            g_unstuck_attempts[i] = attempt;
            g_unstuck_until[i] = now_tick + 42ULL; // ~1.4s physical vault + backout/sidestep
            g_s.unstuck_nudges += 1;

            if (search_started == 0) {
                Vec3 escape_pt{};
                bool has_escape = false;
                if (attempt <= 2) {
                    float dx = gpos.x - g_bot_pos[i].x;
                    float dz = gpos.z - g_bot_pos[i].z;
                    float len = std::sqrt(dx * dx + dz * dz);
                    float nx = (len > 1.0f) ? (dx / len) : 1.0f;
                    float nz = (len > 1.0f) ? (dz / len) : 0.0f;
                    float sign = ((attempt + i) & 1u) ? 1.0f : -1.0f;
                    escape_pt = Vec3{
                        g_bot_pos[i].x - nx * 4.0f - nz * 14.0f * sign,
                        g_bot_pos[i].y,
                        g_bot_pos[i].z - nz * 4.0f + nx * 14.0f * sign
                    };
                    has_escape = true;
                } else {
                    // Escalation >= 3: route to nearest living teammate on open NavMesh (preferring closer to goal)
                    float best_score = 1e9f;
                    for (uint32_t s = 0; s < active_sol_cnt; ++s) {
                        if (active_sol[s].team != team || active_sol[s].sp == g_bot_sp[i]) continue;
                        float d2 = Dist2DSq(g_bot_pos[i], active_sol[s].pos);
                        if (d2 < 10.0f * 10.0f || d2 > 85.0f * 85.0f) continue;
                        float dg = has_valid_goal ? Dist2DSq(active_sol[s].pos, gpos) : 0.0f;
                        float sc = d2 + dg * 0.25f;
                        if (sc < best_score) {
                            best_score = sc;
                            escape_pt = active_sol[s].pos;
                            has_escape = true;
                        }
                    }
                    if (attempt >= 4 && valid_goal_count >= 2 && has_valid_goal) {
                        for (uint32_t g = 0; g < g_goal_cnt; ++g) {
                            uint32_t cand = (static_cast<uint32_t>(goal_idx) + 1u + g) % g_goal_cnt;
                            if (g_goals[cand].valid && static_cast<int32_t>(cand) != goal_idx) {
                                int32_t next_g = static_cast<int32_t>(cand);
                                uint64_t zero = 0;
                                SafeWrite(nav + NAV_OFF_GOAL_IDX, next_g);
                                SafeWrite(nav + NAV_OFF_NEXT_REPLAN, zero);
                                break;
                            }
                        }
                    }
                }
                if (has_escape) {
                    WriteBotTargetPos(bf1bot_base, i, escape_pt, true);
                }
            }
            continue;
        }

        // Rear-Idle Wakeup: catch bots spacing out (>26m from frontline, or Scout >85m) with move_out==0!
        if (has_pos && has_valid_goal && !g_bot_firing_now[i]) {
            bool medic_near_human = (g_bot_cls[i] == 1 && human_valid && human_needs_medic &&
                                     Dist2DSq(g_bot_pos[i], human_pos) <= 25.0f * 25.0f);
            float rear_thresh_sq = (g_bot_cls[i] == 3) ? (85.0f * 85.0f) : (26.0f * 26.0f);
            if (!medic_near_human && dist_to_goal_sq > rear_thresh_sq &&
                Dist2DSq(g_bot_pos[i], g_prev_real_pos[i]) < 2.0f * 2.0f &&
                now_tick >= g_push_until[i] && now_tick >= g_unstuck_until[i]) {
                g_bot_rear_idle_ticks[i] += 1;
                if (g_bot_rear_idle_ticks[i] >= 35) {
                    g_bot_rear_idle_ticks[i] = 0;
                    g_push_until[i] = now_tick + 30ULL; // ~1.0s forward sprint wakeup
                    if (search_started == 0) {
                        float dist = std::sqrt(dist_to_goal_sq);
                        float step = std::min(dist, 32.0f);
                        float dx = (gpos.x - g_bot_pos[i].x) / std::max(dist, 1.0f);
                        float dz = (gpos.z - g_bot_pos[i].z) / std::max(dist, 1.0f);
                        Vec3 mid{g_bot_pos[i].x + dx * step, g_bot_pos[i].y, g_bot_pos[i].z + dz * step};
                        Vec3 adv_pt = ComputeDispersedSlot(mid, i, 2, 4.0f, 10.0f);
                        if (WriteBotTargetPos(bf1bot_base, i, adv_pt, true)) {
                            g_s.unstuck_nudges += 1;
                            continue;
                        }
                    }
                }
            } else {
                g_bot_rear_idle_ticks[i] = 0;
            }
        }

        if (search_started != 0 || !has_valid_goal) continue;

        Vec3 cur_tpos{};
        SafeRead(nav + NAV_OFF_TPOS_X, cur_tpos.x);
        SafeRead(nav + NAV_OFF_TPOS_Y, cur_tpos.y);
        SafeRead(nav + NAV_OFF_TPOS_Z, cur_tpos.z);

        // Open-Ground Under-Fire Cover Dash: never linger on flat ground while soaking shots!
        if (g_bot_exposed_open[i] && now_tick < g_under_fire_until[i] &&
            now_tick >= g_last_evade_replan[i] + 60) {
            Vec3 dash_pt{};
            bool has_dash = false;
            if (mode == 2 && team == 2) {
                Vec3 front_dir{0.0f, 0.0f, 1.0f};
                if (has_attacker_front) {
                    float fx = t1_centroid.x - gpos.x;
                    float fz = t1_centroid.z - gpos.z;
                    float flen = std::sqrt(fx * fx + fz * fz);
                    if (flen > 1.0f) { front_dir.x = fx / flen; front_dir.z = fz / flen; }
                }
                float lat = (static_cast<float>((i * 7) % 13) / 12.0f * 2.0f - 1.0f) * 3.5f;
                dash_pt = Vec3{
                    gpos.x - front_dir.x * 4.0f - front_dir.z * lat,
                    gpos.y,
                    gpos.z - front_dir.z * 4.0f + front_dir.x * lat
                };
                has_dash = true;
            } else if (has_pos && dist_to_goal_sq <= 45.0f * 45.0f) {
                float angle = static_cast<float>((i * 53) % 360) * 0.0174533f;
                dash_pt = Vec3{gpos.x + std::cos(angle) * 4.5f, gpos.y, gpos.z + std::sin(angle) * 4.5f};
                has_dash = true;
            } else if (has_pos) {
                float dx = gpos.x - g_bot_pos[i].x;
                float dz = gpos.z - g_bot_pos[i].z;
                float len = std::sqrt(dx * dx + dz * dz);
                if (len > 1.0f) {
                    float nx = dx / len, nz = dz / len;
                    float sign = (i & 1) ? 1.0f : -1.0f;
                    dash_pt = Vec3{
                        g_bot_pos[i].x + nx * 20.0f - nz * 10.0f * sign,
                        g_bot_pos[i].y,
                        g_bot_pos[i].z + nz * 20.0f + nx * 10.0f * sign
                    };
                    has_dash = true;
                }
            }
            if (has_dash && WriteBotTargetPos(bf1bot_base, i, dash_pt, true)) {
                g_last_evade_replan[i] = now_tick;
                g_s.open_evade_bursts += 1;
                continue;
            }
        }

        // Priority Medic Rescue for Human Player (either team)
        if (human_valid && human_needs_medic && g_bot_cls[i] == 1 && has_pos &&
            Dist2DSq(g_bot_pos[i], human_pos) <= 50.0f * 50.0f &&
            (now_tick >= g_last_medic_human_tick[i] + 45)) {
            if (WriteBotTargetPos(bf1bot_base, i, human_pos, true)) {
                g_last_medic_human_tick[i] = now_tick;
                g_s.medic_human_rescues += 1;
                continue;
            }
        }

        // Real-Time Anti-Clump Separation: break up 4+ same-team bots jammed within 4.5m!
        if (has_pos && now_tick >= g_last_clump_spread_tick[i] + 75) {
            int clump_cnt = 0;
            float cx = 0.0f, cz = 0.0f;
            for (uint32_t s = 0; s < active_sol_cnt; ++s) {
                if (active_sol[s].team != team || active_sol[s].sp == g_bot_sp[i]) continue;
                if (Dist2DSq(g_bot_pos[i], active_sol[s].pos) < 4.5f * 4.5f) {
                    cx += active_sol[s].pos.x;
                    cz += active_sol[s].pos.z;
                    clump_cnt++;
                }
            }
            if (clump_cnt >= 3) {
                cx /= static_cast<float>(clump_cnt);
                cz /= static_cast<float>(clump_cnt);
                float rx = g_bot_pos[i].x - cx;
                float rz = g_bot_pos[i].z - cz;
                float rlen = std::sqrt(rx * rx + rz * rz);
                if (rlen > 0.25f) {
                    rx /= rlen; rz /= rlen;
                } else {
                    float ang = static_cast<float>((i * 73u) % 360u) * 0.01745329f;
                    rx = std::cos(ang); rz = std::sin(ang);
                }
                float fx = gpos.x - g_bot_pos[i].x;
                float fz = gpos.z - g_bot_pos[i].z;
                float flen = std::sqrt(fx * fx + fz * fz);
                if (flen > 1.0f) { fx /= flen; fz /= flen; } else { fx = rx; fz = rz; }
                float dx = rx * 0.65f + fx * 0.35f;
                float dz = rz * 0.65f + fz * 0.35f;
                float dlen = std::sqrt(dx * dx + dz * dz);
                if (dlen > 0.1f) { dx /= dlen; dz /= dlen; } else { dx = rx; dz = rz; }
                float step = 10.0f + static_cast<float>(i % 6u);
                Vec3 spread_pt{g_bot_pos[i].x + dx * step, g_bot_pos[i].y, g_bot_pos[i].z + dz * step};
                if (WriteBotTargetPos(bf1bot_base, i, spread_pt, true)) {
                    g_last_clump_spread_tick[i] = now_tick;
                    g_spread_until[i] = now_tick + 18ULL;
                    g_spread_side[i] = (i & 1u) ? 1.0f : -1.0f;
                    g_s.flank_waypoints_set += 1;
                    continue;
                }
            }
        }

        // Human Escort Positioning (FOLLOW F9 or nearby AUTO)
        if (g_is_escort[i] && human_valid) {
            float d2h = Dist2DSq(g_bot_pos[i], human_pos);
            if (g_s.order_mode == EMP_ORDER_FOLLOW_HUMAN || d2h >= 144.0f) {
                float angle = static_cast<float>(i % 10) * 0.628318f;
                Vec3 form{
                    human_pos.x + std::cos(angle) * 8.0f,
                    human_pos.y,
                    human_pos.z + std::sin(angle) * 8.0f
                };
                if (WriteBotTargetPosIfChanged(bf1bot_base, i, cur_tpos, form, 4.0f, false)) {
                    g_s.escort_assignments += 1;
                    continue;
                }
            }
        }

        // =====================================================================
        // AGGRESSIVE COUNTER-ASSAULT DEFENDER DOCTRINE (Breakthrough Team 2)
        // =====================================================================
        if (mode == 2 && team == 2) {
            // 1. Dynamic Defender Emergency Reinforcement (85% quiet / 75% lightly contested shift to hot_goal!)
            if (valid_goal_count >= 2 && hot_goal >= 0 && has_quiet_goal &&
                goal_idx != hot_goal &&
                (now_tick >= g_last_goal_switch_tick[i] + 90)) {
                const GoalInfo& cur_g = g_goals[goal_idx];
                bool completely_quiet = (cur_g.owner == 2 && cur_g.enemy_near_t2 == 0 && cur_g.prog >= 98.0f);
                bool lightly_contested = (cur_g.owner == 2 && cur_g.enemy_near_t2 <= 2);
                uint32_t shift_mod = i % 20u;
                if ((completely_quiet && shift_mod < 17u) || (lightly_contested && shift_mod < 15u)) {
                    int32_t next_g = hot_goal;
                    uint64_t zero = 0;
                    SafeWrite(nav + NAV_OFF_GOAL_IDX, next_g);
                    SafeWrite(nav + NAV_OFF_NEXT_REPLAN, zero);
                    g_last_goal_switch_tick[i] = now_tick;
                    goal_idx = next_g;
                    gpos = g_goals[goal_idx].pos;
                    dist_to_goal_sq = has_pos ? Dist2DSq(g_bot_pos[i], gpos) : 9999.0f;
                    Vec3 shift_slot = ComputeDispersedSlot(gpos, i, 4, 6.0f, 16.0f);
                    WriteBotTargetPos(bf1bot_base, i, shift_slot, true);
                }
            }

            const GoalInfo& cur_g = g_goals[goal_idx];
            bool flag_hot = (cur_g.owner != 2 || cur_g.prog < 94.0f || cur_g.enemy_near_t2 >= 1);

            // 2. Contested/Lost Flag Counter-Recap Push: distribute across up to 8 enemies inside 32m with radial spread!
            if (flag_hot && has_pos) {
                if (g_bot_cls[i] != 3 && (now_tick >= g_last_clash_tick[i] + 75)) {
                    Vec3 cands[8] = {};
                    uint32_t ccnt = 0;
                    for (uint32_t s = 0; s < active_sol_cnt && ccnt < 8u; ++s) {
                        if (active_sol[s].team != 1) continue;
                        if (Dist2DSq(active_sol[s].pos, gpos) > 32.0f * 32.0f) continue;
                        if (Dist2DSq(g_bot_pos[i], active_sol[s].pos) > 6.0f * 6.0f) {
                            cands[ccnt++] = active_sol[s].pos;
                        }
                    }
                    if (ccnt > 0) {
                        Vec3 tgt = ComputeDispersedSlot(cands[(i * 5u) % ccnt], i, 3, 4.0f, 9.0f);
                        if (WriteBotTargetPosIfChanged(bf1bot_base, i, cur_tpos, tgt, 5.0f, true)) {
                            g_last_clash_tick[i] = now_tick;
                            g_s.flank_waypoints_set += 1;
                            continue;
                        }
                    }
                }
                if (dist_to_goal_sq > 18.0f * 18.0f) {
                    Vec3 rally = ComputeDispersedSlot(gpos, i, 5, 6.0f, 15.0f);
                    if (WriteBotTargetPosIfChanged(bf1bot_base, i, cur_tpos, rally, 5.0f, false)) {
                        g_s.flank_waypoints_set += 1;
                    }
                }
                continue;
            }

            // 3. Vanguard Counter-Push: distribute across attackers within 65m of flag with skirmish-line spread!
            bool is_vanguard = (g_bot_cls[i] == 0) || (g_bot_cls[i] != 3 && (i & 1u) == 0u);
            if (is_vanguard && has_pos && (now_tick >= g_last_clash_tick[i] + 105)) {
                Vec3 cands[8] = {};
                uint32_t ccnt = 0;
                for (uint32_t s = 0; s < active_sol_cnt && ccnt < 8u; ++s) {
                    if (active_sol[s].team != 1) continue;
                    if (Dist2DSq(active_sol[s].pos, gpos) > 65.0f * 65.0f) continue;
                    if (Dist2DSq(g_bot_pos[i], active_sol[s].pos) > 10.0f * 10.0f) {
                        cands[ccnt++] = active_sol[s].pos;
                    }
                }
                if (ccnt > 0) {
                    Vec3 tgt = ComputeDispersedSlot(cands[(i * 5u) % ccnt], i, 6, 5.0f, 11.0f);
                    if (WriteBotTargetPosIfChanged(bf1bot_base, i, cur_tpos, tgt, 6.0f, false)) {
                        g_last_clash_tick[i] = now_tick;
                        g_s.flank_waypoints_set += 1;
                        continue;
                    }
                }
            }

            // 4. Garrison Defenders: preserve natural cover inside 22m; rally distant Defenders to dispersed flag slots
            if (has_pos && dist_to_goal_sq <= 22.0f * 22.0f) {
                continue;
            }
            bool tpos_stale = !std::isfinite(cur_tpos.x) || !std::isfinite(cur_tpos.z) ||
                              (cur_tpos.x == 0.0f && cur_tpos.z == 0.0f) ||
                              (Dist2DSq(cur_tpos, gpos) > 26.0f * 26.0f);
            if (dist_to_goal_sq > 484.0f && tpos_stale) {
                Vec3 rally = ComputeDispersedSlot(gpos, i, 7, 6.0f, 15.0f);
                if (WriteBotTargetPosIfChanged(bf1bot_base, i, cur_tpos, rally, 5.0f, false)) {
                    g_s.flank_waypoints_set += 1;
                }
            }
            continue;
        }

        // =====================================================================
        // ATTACKER / GENERAL AGGRESSIVE CLASH DOCTRINE (Team 1 / Conquest)
        // =====================================================================
        // (a) Low-HP retreat ONLY if > 32m away from objective and critically wounded (< 22 HP)
        if (g_bot_hp[i] > 0.0f && g_bot_hp[i] < 22.0f && t1_med_cnt > 0 && dist_to_goal_sq > 1024.0f) {
            if (Dist2DSq(t1_med_pos, gpos) > 100.0f) {
                Vec3 retreat_pos{
                    t1_med_pos.x + static_cast<float>((static_cast<int>(i & 3) - 1) * 2),
                    t1_med_pos.y,
                    t1_med_pos.z + static_cast<float>((static_cast<int>((i >> 2) & 3) - 1) * 2)
                };
                if (WriteBotTargetPosIfChanged(bf1bot_base, i, cur_tpos, retreat_pos, 5.0f, false)) {
                    g_s.lowhp_retreats += 1;
                    continue;
                }
            }
        }

        // (a2) Close-Range Clash Drive: distribute across nearby enemies within 32m of flag with radial spread!
        bool clash_eligible = (g_bot_cls[i] == 0) || (g_bot_cls[i] != 3 && (i & 1u) == 0u);
        if (clash_eligible && has_pos && dist_to_goal_sq <= 45.0f * 45.0f &&
            (now_tick >= g_last_clash_tick[i] + 90)) {
            Vec3 cands[8] = {};
            uint32_t ccnt = 0;
            for (uint32_t s = 0; s < active_sol_cnt && ccnt < 8u; ++s) {
                if (active_sol[s].team == team) continue;
                if (Dist2DSq(active_sol[s].pos, gpos) > 32.0f * 32.0f) continue;
                float d2 = Dist2DSq(g_bot_pos[i], active_sol[s].pos);
                if (d2 >= 10.0f * 10.0f && d2 < 38.0f * 38.0f) {
                    cands[ccnt++] = active_sol[s].pos;
                }
            }
            if (ccnt > 0) {
                Vec3 tgt = ComputeDispersedSlot(cands[(i * 5u) % ccnt], i, 8, 4.0f, 10.0f);
                if (WriteBotTargetPosIfChanged(bf1bot_base, i, cur_tpos, tgt, 5.0f, false)) {
                    g_last_clash_tick[i] = now_tick;
                    g_s.flank_waypoints_set += 1;
                    continue;
                }
            }
        }

        // (b) Ally-Death Awareness: only for Attackers > 18m from objective, throttled once per 4s
        bool alerted = false;
        if (dist_to_goal_sq > 324.0f && (now_tick >= g_last_alert_tick[i] + 120)) {
            int t = team - 1;
            for (size_t b = 0; b < MAX_BEACONS; ++b) {
                const auto& bc = g_beacons[t][b];
                if (!bc.active || now_tick > bc.expire_tick) continue;
                float d2 = Dist2DSq(bc.pos, gpos);
                if (d2 >= 64.0f && d2 <= 900.0f && ((i + b) & 3) == 0) {
                    float dx = bc.pos.x - gpos.x;
                    float dz = bc.pos.z - gpos.z;
                    float len = std::sqrt(dx * dx + dz * dz);
                    if (len > 1.0f) {
                        float sign = (i & 1) ? 1.0f : -1.0f;
                        Vec3 peek{
                            bc.pos.x - (dz / len) * 9.0f * sign,
                            bc.pos.y,
                            bc.pos.z + (dx / len) * 9.0f * sign
                        };
                        if (WriteBotTargetPosIfChanged(bf1bot_base, i, cur_tpos, peek, 6.0f, false)) {
                            g_last_alert_tick[i] = now_tick;
                            g_s.death_alerts_sent += 1;
                            alerted = true;
                            break;
                        }
                    }
                }
            }
        }
        if (alerted) continue;

        // (c) Tighter 3-Lane Assault Flanking (> 34m from flag); inside 34m or once turn reached, push straight into cap!
        if (has_pos && dist_to_goal_sq > 1156.0f) {
            uint32_t lane = i % 3; // 0=center, 1=left, 2=right
            if (lane != 0) {
                if (g_flank_goal[i] != goal_idx) {
                    float dx = g_bot_pos[i].x - gpos.x;
                    float dz = g_bot_pos[i].z - gpos.z;
                    float len = std::sqrt(dx * dx + dz * dz);
                    if (len > 1.0f) {
                        float nx = dx / len, nz = dz / len;
                        float spread = (g_s.order_mode == EMP_ORDER_ALL_OUT_CHARGE) ? 5.0f : 8.0f;
                        float sign = (lane == 1) ? 1.0f : -1.0f;
                        Vec3 base_wp{
                            gpos.x + nx * 16.0f - nz * sign * spread,
                            g_bot_pos[i].y,
                            gpos.z + nz * 16.0f + nx * sign * spread
                        };
                        g_flank_wp[i] = ComputeDispersedSlot(base_wp, i, 9, 3.0f, 7.0f);
                        g_flank_goal[i] = goal_idx;
                    }
                }
                if (g_flank_goal[i] == goal_idx) {
                    if (Dist2DSq(g_bot_pos[i], g_flank_wp[i]) <= 12.0f * 12.0f) {
                        g_flank_goal[i] = -1; // Flank turn complete -> push straight into flag
                    } else if (WriteBotTargetPosIfChanged(bf1bot_base, i, cur_tpos, g_flank_wp[i], 5.0f, false)) {
                        g_s.flank_waypoints_set += 1;
                    }
                }
            }
        } else {
            g_flank_goal[i] = -1;
        }
    }
}

struct ActiveCallGuard {
    ActiveCallGuard() { InterlockedIncrement(&g_s.active_calls); }
    ~ActiveCallGuard() { InterlockedDecrement(&g_s.active_calls); }
};

} // namespace

extern "C" {

__declspec(dllexport) EmperorAISharedState* __stdcall Emp_GetSharedState() {
    return &g_emp_shared;
}

__declspec(dllexport) float __fastcall Emp_ScoreGoal(
    uint32_t bot_idx, uint32_t goal_idx, int32_t self_team, float base_score)
{
    ActiveCallGuard guard;
    if (!g_s.enable || !std::isfinite(base_score)) {
        return base_score;
    }

    uintptr_t bf1bot_base = GetBf1BotBase();
    if (!bf1bot_base) return base_score;

    Emp_RunDirectorIfDue(bf1bot_base);

    if (goal_idx >= g_goal_cnt || !g_goals[goal_idx].valid || (self_team != 1 && self_team != 2)) {
        return base_score;
    }

    const GoalInfo& g = g_goals[goal_idx];
    float delta = 0.0f;

    uint32_t enemy_goals[MAX_GOALS] = {};
    uint32_t enemy_cnt = 0;
    for (uint32_t k = 0; k < g_goal_cnt; ++k) {
        if (g_goals[k].valid && g_goals[k].owner != self_team) {
            enemy_goals[enemy_cnt++] = k;
        }
    }

    if (g_s.game_mode == 2) {
        if (self_team == 1) {
            if (g.owner != 1) {
                delta -= 95.0f;
                if (g.prog > 15.0f && g.prog < 98.0f) {
                    delta -= 90.0f;
                } else if (g.prog > 5.0f && g.prog < 98.0f) {
                    delta -= 70.0f;
                }
                if (enemy_cnt > 1) {
                    uint32_t squad = (bot_idx >> 2) % enemy_cnt;
                    if (enemy_goals[squad] == goal_idx) {
                        delta -= (g_s.order_mode == EMP_ORDER_ALL_OUT_CHARGE) ? 200.0f : 135.0f;
                    }
                }
                if (g_s.order_mode == EMP_ORDER_ALL_OUT_CHARGE) {
                    delta -= 90.0f;
                }
            } else {
                delta += 250.0f;
            }
        } else {
            // Aggressive Counter-Assault Defender scoring: converge rapidly onto threatened/contested flags
            bool threatened = (g.owner != 2) || (g.prog < 96.0f) || (g.enemy_near_t2 > 0);
            if (threatened) {
                delta -= 160.0f + std::min(180.0f, g.threat_score * 0.9f);
                if (g.owner != 2 || g.prog < 60.0f) {
                    delta -= 65.0f; // Urgent counter-recap pull
                }
            } else if (g_goal_cnt > 1) {
                uint32_t squad = (bot_idx >> 2) % g_goal_cnt;
                if (squad == goal_idx) delta -= 45.0f;
            }
        }
    } else {
        if (g.owner != self_team) {
            delta -= 70.0f;
            if (g.prog > 10.0f && g.prog < 98.0f) delta -= 55.0f;
            if (enemy_cnt > 1) {
                uint32_t squad = (bot_idx >> 2) % enemy_cnt;
                if (enemy_goals[squad] == goal_idx) {
                    delta -= 110.0f;
                }
            }
        } else if (g.prog < 95.0f || (self_team == 1 ? g.enemy_near_t1 > 0 : g.enemy_near_t2 > 0)) {
            delta -= 95.0f;
        }
    }

    float out = base_score + delta;
    if (!std::isfinite(out)) return base_score;
    InterlockedIncrement64(reinterpret_cast<volatile LONGLONG*>(&g_s.goal_scores_mod));
    return out;
}

__declspec(dllexport) void __fastcall Emp_OnCombatMoveOverflow(
    uint32_t bot_idx, float* move_out, uint32_t visible, float dist)
{
    ActiveCallGuard guard;
    if (!g_s.enable || !move_out || bot_idx >= EMP_MAX_BOTS || g_bot_in_veh[bot_idx]) return;

    uintptr_t bf1bot_base = GetBf1BotBase();
    if (!bf1bot_base) return;

    Emp_RunDirectorIfDue(bf1bot_base);

    if (bot_idx >= 79 && bot_idx > g_s.overflow_bots_seen) {
        g_s.overflow_bots_seen = bot_idx;
    }

    if (!visible || !std::isfinite(dist) || dist <= 0.1f || dist > 65.0f) {
        return;
    }

    uint64_t now_tick = 0;
    SafeRead(bf1bot_base + RVA_NOW_TICK, now_tick);
    float hp = g_bot_hp[bot_idx];
    uint32_t cls = g_bot_cls[bot_idx];
    int32_t team = g_bot_team[bot_idx];

    uint8_t* raw = reinterpret_cast<uint8_t*>(move_out);
    float side_sign = (((now_tick + bot_idx * 7ULL) / 26ULL) & 1ULL) ? 1.0f : -1.0f;

    // Defenders in Breakthrough: NEVER backpedal; actively counter-charge visible attackers!
    if (g_s.game_mode == 2 && team == 2) {
        if (move_out[0] < 0.0f) {
            move_out[0] = 0.0f;
        }
        if (hp >= 35.0f) {
            if (cls == 0 && dist <= 45.0f) {
                if (move_out[0] < 0.72f) move_out[0] = 0.72f;
                move_out[1] = side_sign * 0.62f;
                InterlockedIncrement64(reinterpret_cast<volatile LONGLONG*>(&g_s.overflow_combat_moves));
                return;
            } else if (cls == 1 && dist <= 38.0f) {
                if (move_out[0] < 0.55f) move_out[0] = 0.55f;
                move_out[1] = side_sign * 0.58f;
                InterlockedIncrement64(reinterpret_cast<volatile LONGLONG*>(&g_s.overflow_combat_moves));
                return;
            } else if (cls == 2 && dist <= 40.0f) {
                if (move_out[0] < 0.42f) move_out[0] = 0.42f;
                move_out[1] = side_sign * 0.48f;
                InterlockedIncrement64(reinterpret_cast<volatile LONGLONG*>(&g_s.overflow_combat_moves));
                return;
            } else if (cls == 3 && dist < 22.0f) {
                move_out[1] = side_sign * 0.45f;
                raw[0x13] = 0;
                InterlockedIncrement64(reinterpret_cast<volatile LONGLONG*>(&g_s.overflow_combat_moves));
                return;
            }
        }
        if (bot_idx >= 79 || std::fabs(move_out[1]) < 0.12f) {
            move_out[1] = side_sign * 0.55f;
            raw[0x13] = 0;
            InterlockedIncrement64(reinterpret_cast<volatile LONGLONG*>(&g_s.overflow_combat_moves));
        }
        return;
    }

    // Attackers / General: only back off when critically wounded at long-mid range; otherwise push & clash!
    if (hp > 0.0f && hp < 25.0f && dist > 22.0f) {
        move_out[0] = -0.55f;
        move_out[1] = side_sign * 0.85f;
        raw[0x13]   = 0;
        InterlockedIncrement64(reinterpret_cast<volatile LONGLONG*>(&g_s.overflow_combat_moves));
        return;
    }

    if (hp >= 35.0f) {
        if (cls == 0 && dist <= 45.0f) {
            if (move_out[0] < 0.78f) move_out[0] = 0.78f;
            move_out[1] = side_sign * 0.68f;
            InterlockedIncrement64(reinterpret_cast<volatile LONGLONG*>(&g_s.overflow_combat_moves));
            return;
        } else if (cls == 1 && dist <= 38.0f) {
            if (move_out[0] < 0.58f) move_out[0] = 0.58f;
            move_out[1] = side_sign * 0.62f;
            InterlockedIncrement64(reinterpret_cast<volatile LONGLONG*>(&g_s.overflow_combat_moves));
            return;
        } else if (cls == 2 && dist <= 42.0f) {
            if (move_out[0] < 0.48f) move_out[0] = 0.48f;
            move_out[1] = side_sign * 0.48f;
            InterlockedIncrement64(reinterpret_cast<volatile LONGLONG*>(&g_s.overflow_combat_moves));
            return;
        }
    }

    if (bot_idx >= 79 || std::fabs(move_out[1]) < 0.12f) {
        float strafe_amp = (cls == 0 || cls == 1) ? 0.72f : 0.48f;
        move_out[1] = side_sign * strafe_amp;
        InterlockedIncrement64(reinterpret_cast<volatile LONGLONG*>(&g_s.overflow_combat_moves));
    }
}

__declspec(dllexport) void __fastcall Emp_OnFinalBotMove(
    uint32_t bot_idx, float* move_out, uint32_t door_or_vault)
{
    ActiveCallGuard guard;
    if (!g_s.enable || !move_out || bot_idx >= EMP_MAX_BOTS || door_or_vault != 0) {
        return;
    }

    uintptr_t bf1bot_base = GetBf1BotBase();
    if (!bf1bot_base) return;

    if ((g_final_move_calls++ & 0x3Fu) == 0 || bot_idx == 0) {
        Emp_RunDirectorIfDue(bf1bot_base);
    }

    if (!g_bot_alive[bot_idx] || g_bot_in_veh[bot_idx]) {
        return;
    }

    uint32_t seq = g_move_seq[bot_idx]++;
    uint64_t dir_tick = g_last_dir_tick;
    uint8_t* raw = reinterpret_cast<uint8_t*>(move_out);
    uint8_t firing = raw[0x10];
    uint8_t ads    = raw[0x11];

    g_bot_wants_move[bot_idx] = (std::fabs(move_out[0]) > 0.25f || std::fabs(move_out[1]) > 0.25f) ? 1 : 0;
    g_bot_firing_now[bot_idx] = (firing != 0 || ads != 0) ? 1 : 0;

    // Priority 0: Active Physical Unstuck Escape (Vault/Jump -> Back-out & Wide Lateral Sidestep)
    if (dir_tick < g_unstuck_until[bot_idx]) {
        uint64_t rem = g_unstuck_until[bot_idx] - dir_tick;
        float esc_side = ((bot_idx + g_unstuck_attempts[bot_idx]) & 1u) ? 1.0f : -1.0f;
        if (rem > 28ULL) {
            move_out[0] = 0.85f;
            move_out[1] = esc_side * 0.70f;
            raw[0x13] = 1;
            if ((seq & 3u) == 0u) raw[0x12] = 1; // pulse jump/vault edge
        } else {
            move_out[0] = -0.55f;
            move_out[1] = esc_side * 1.0f;
            raw[0x13] = 0;
        }
        g_still_move_ticks[bot_idx] = 0;
        return;
    }

    // Priority 0.5a: Active Anti-Clump Lateral Spread (when not firing)
    if (dir_tick < g_spread_until[bot_idx] && firing == 0) {
        if (move_out[0] < 0.55f) move_out[0] = 0.55f;
        move_out[1] = g_spread_side[bot_idx] * 0.85f;
        raw[0x13] = 1;
        g_still_move_ticks[bot_idx] = 0;
        return;
    }

    // Priority 0.5b: Active Rear-Idle Wakeup Sprint (when not firing)
    if (dir_tick < g_push_until[bot_idx] && firing == 0) {
        if (move_out[0] < 0.85f) move_out[0] = 0.85f;
        raw[0x13] = 1;
        g_still_move_ticks[bot_idx] = 0;
        return;
    }

    bool under_fire = (dir_tick < g_under_fire_until[bot_idx]);
    bool exposed    = (g_bot_exposed_open[bot_idx] != 0);
    int32_t team    = g_bot_team[bot_idx];
    uint32_t cls    = g_bot_cls[bot_idx];

    // Priority 1: Under fire in open flat ground -> sprint-zigzag toward cover (never freeze & soak fire!)
    if (under_fire && exposed) {
        uint32_t period = 16u + (bot_idx % 7u);
        float side = (((seq + bot_idx * 5u) / period) & 1u) ? 1.0f : -1.0f;
        if (g_s.game_mode == 2 && team == 2) {
            if (move_out[0] < 0.70f) move_out[0] = 0.70f;
        } else {
            if (move_out[0] < 0.80f) move_out[0] = 0.80f;
        }
        move_out[1] = side * 0.88f;
        if (firing == 0) {
            raw[0x13] = 1; // sprint into cover!
        }
        if (dir_tick < g_heavy_hit_until[bot_idx] && dir_tick >= g_last_jump_tick[bot_idx] + 105ULL) {
            raw[0x12] = 1; // evasive jump on heavy hit
            g_last_jump_tick[bot_idx] = dir_tick;
        }
        g_still_move_ticks[bot_idx] = 0;
        InterlockedIncrement64(reinterpret_cast<volatile LONGLONG*>(&g_s.open_evade_bursts));
        return;
    }

    // Priority 2: Surgical Class-Aware Anti-Statue — preserve cover/crouch/bipod/sniper/medic actions!
    if (std::fabs(move_out[0]) < 0.14f && std::fabs(move_out[1]) < 0.14f) {
        if (!exposed && !under_fire) {
            g_still_move_ticks[bot_idx] = 0;
            return;
        }

        uint32_t period = 22u + (bot_idx % 13u);
        float side = (((seq + bot_idx * 9u) / period) & 1u) ? 1.0f : -1.0f;

        if (under_fire) {
            g_still_move_ticks[bot_idx] += 1;
            if (g_still_move_ticks[bot_idx] >= 5) {
                if (g_s.game_mode == 2 && team == 2 && move_out[0] < 0.0f) {
                    move_out[0] = 0.0f;
                }
                move_out[1] = side * 0.75f;
                InterlockedIncrement64(reinterpret_cast<volatile LONGLONG*>(&g_s.anti_statue_moves));
            }
        } else if (exposed && (firing != 0 || ads != 0)) {
            if (cls == 0 || cls == 1) {
                g_still_move_ticks[bot_idx] += 1;
                if (g_still_move_ticks[bot_idx] >= 8) {
                    move_out[1] = side * 0.62f;
                    InterlockedIncrement64(reinterpret_cast<volatile LONGLONG*>(&g_s.anti_statue_moves));
                }
            } else {
                // Support (LMG/bipod) & Scout (sniper) stay rock-steady until actually shot at
                g_still_move_ticks[bot_idx] = 0;
                return;
            }
        } else if (exposed) {
            if (cls == 1) {
                // Never shove a Medic off a revive/heal in open ground while unhit
                g_still_move_ticks[bot_idx] = 0;
                return;
            }
            g_still_move_ticks[bot_idx] += 1;
            if (g_still_move_ticks[bot_idx] >= 55) {
                move_out[0] = 0.72f;
                move_out[1] = side * 0.28f;
                InterlockedIncrement64(reinterpret_cast<volatile LONGLONG*>(&g_s.anti_statue_moves));
            }
        }
    } else {
        g_still_move_ticks[bot_idx] = 0;
    }
}

} // extern "C"

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID /*reserved*/) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinst);
        g_self_mod = hinst;
        g_self_proc = GetCurrentProcess();
        g_s.magic = EMP_MAGIC;
        g_s.version = EMP_VERSION;
        g_s.enable = 1;
        g_s.order_mode = EMP_ORDER_AUTO;
        g_s.escort_count = 4;
        std::fill_n(g_flank_goal, EMP_MAX_BOTS, -1);
        LogEvent("DLL_PROCESS_ATTACH base=0x%llX", static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(hinst)));
    }
    return TRUE;
}
