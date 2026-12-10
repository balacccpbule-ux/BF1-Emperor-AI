#pragma once

#include <cstdint>
#include <windows.h>

#define EMP_MAGIC   0x454D5031u // 'EMP1'
#define EMP_VERSION 3u
#define EMP_MAX_BOTS 254u

enum EmpOrderMode : int32_t {
    EMP_ORDER_AUTO           = 0,
    EMP_ORDER_FOLLOW_HUMAN   = 1,
    EMP_ORDER_ALL_OUT_CHARGE = 2,
};

struct alignas(8) EmperorAISharedState {
    uint32_t magic;                 // +0x00 'EMP1'
    uint32_t version;               // +0x04 1
    int32_t  enable;                // +0x08 0/1 master enable
    int32_t  order_mode;            // +0x0C 0=AUTO, 1=FOLLOW_HUMAN, 2=ALL_OUT_CHARGE
    int32_t  escort_count;          // +0x10 5 (AUTO) or 10 (FOLLOW)
    int32_t  game_mode;             // +0x14 1=Conquest, 2=Breakthrough
    uint32_t bot_count;             // +0x18 live bot count
    int32_t  human_team;            // +0x1C 1 or 2
    volatile LONG active_calls;     // +0x20 in-flight hook refcount
    uint32_t overflow_bots_seen;    // +0x24 highest bot index >= 79 seen in combat move
    uint64_t last_world;            // +0x28 current ServerLevel*
    uint64_t director_ticks;        // +0x30 10Hz Director updates
    uint64_t goal_scores_mod;       // +0x38 Emp_ScoreGoal overrides
    uint64_t overflow_combat_moves; // +0x40 Emp_OnCombatMoveOverflow active maneuvers
    uint64_t flank_waypoints_set;   // +0x48 3-lane breakthrough flank waypoints written
    uint64_t unstuck_nudges;        // +0x50 anti-stuck lateral nudges
    uint64_t escort_assignments;    // +0x58 human squad escort bot-ticks
    uint64_t medic_human_rescues;   // +0x60 medic redirects to downed/wounded human
    uint64_t death_alerts_sent;     // +0x68 ally-death beacon tactical nudges
    uint64_t lowhp_retreats;        // +0x70 low-HP cover/medic retreats
    uint64_t anti_statue_moves;     // +0x78 Emp_OnFinalBotMove motionless breaks across all 254 bots
    uint64_t open_evade_bursts;     // +0x80 under-fire open-ground evasive sprint-zigzag & cover-dash triggers
    uint64_t human_rescue_smokes;   // +0x88 verified Smoke Grenades triggered to cover downed human
    uint64_t human_rescue_guards;   // +0x90 protective cordon / threat-clear assignments during human ManDown
};

static_assert(sizeof(EmperorAISharedState) == 0x98, "ABI size mismatch for EmperorAISharedState");
static_assert(offsetof(EmperorAISharedState, active_calls) == 0x20, "ABI offset mismatch");
