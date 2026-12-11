#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

#include "emperor_shared.h"

namespace {

constexpr uintptr_t HOOK_E1_RVA     = 0x0E5235;
constexpr size_t    SIZE_E1         = 8;
constexpr uintptr_t SLOT_E1_RVA     = 0x28BC80;
constexpr uintptr_t RET_E1_CONT_RVA = 0x0E523D;
const uint8_t ORIG_E1[SIZE_E1]      = {0xF3,0x0F,0x58,0xF7,0x44,0x0F,0x2F,0xCE};

constexpr uintptr_t HOOK_E2_RVA     = 0x0BB3FF;
constexpr size_t    SIZE_E2         = 16;
constexpr uintptr_t SLOT_E2_RVA     = 0x28BC88;
constexpr uintptr_t RET_E2_CONT_RVA = 0x0BB40F;
const uint8_t ORIG_E2[SIZE_E2]      = {0xF3,0x41,0x0F,0x11,0x7D,0x00,0xF3,0x41,0x0F,0x11,0x4D,0x04,0x45,0x88,0x4D,0x13};

constexpr uintptr_t HOOK_E3_RVA     = 0x133FDE;
constexpr size_t    SIZE_E3         = 10;
constexpr uintptr_t SLOT_E3_RVA     = 0x28BC90;
constexpr uintptr_t RET_E3_CONT_RVA = 0x133FE8;
const uint8_t ORIG_E3[SIZE_E3]      = {0x48,0x05,0x80,0x40,0x1D,0x06,0x48,0x8B,0x4D,0xC8};

constexpr size_t TRAMP_PAGE_SIZE = 0x2000;
constexpr size_t TRAMP_OFF_E1    = 0x0000;
constexpr size_t TRAMP_OFF_E2    = 0x0400;
constexpr size_t TRAMP_OFF_E3    = 0x0800;
constexpr size_t PTR_TABLE_OFF   = 0x1000;

enum PtrSlot : size_t {
    PTR_FN_SCORE_GOAL = 0,
    PTR_FN_COMBAT_MV  = 1,
    PTR_RET_E1        = 2,
    PTR_RET_E2        = 3,
    PTR_FN_FINAL_MV   = 4,
    PTR_RET_E3        = 5,
};

struct TrampBuilder {
    std::vector<uint8_t> buf;
    uint64_t page_base = 0;
    uint64_t start_va = 0;

    explicit TrampBuilder(uint64_t pb, size_t off) : page_base(pb), start_va(pb + off) {}
    uint64_t CurVa() const { return start_va + buf.size(); }
    void Emit(std::initializer_list<uint8_t> bytes) { buf.insert(buf.end(), bytes); }
    void EmitBytes(const uint8_t* p, size_t n) { buf.insert(buf.end(), p, p + n); }
    void EmitI32(int32_t v) {
        const uint8_t* p = reinterpret_cast<const uint8_t*>(&v);
        buf.insert(buf.end(), p, p + 4);
    }
    uint64_t SlotVa(size_t idx) const { return page_base + PTR_TABLE_OFF + idx * 8; }
    void EmitRipCallSlot(size_t idx) {
        int32_t disp = static_cast<int32_t>(SlotVa(idx) - (CurVa() + 6));
        Emit({0xFF, 0x15});
        EmitI32(disp);
    }
    void EmitRipJmpSlot(size_t idx) {
        int32_t disp = static_cast<int32_t>(SlotVa(idx) - (CurVa() + 6));
        Emit({0xFF, 0x25});
        EmitI32(disp);
    }
};

// Hook E1 @ 0x1800E5235 (8B):
//   orig: addss xmm6, xmm7 (4B); comiss xmm9, xmm6 (4B) -> ret 0x1800E523D
//   Entry: r15d=bot_idx, r14d=goal_idx, [rbp-0x28]=self_team, xmm6=friendly*xmm12
std::vector<uint8_t> BuildTrampolineE1(uint64_t page_base) {
    TrampBuilder b(page_base, TRAMP_OFF_E1);
    b.Emit({0xF3, 0x0F, 0x58, 0xF7});                   // addss xmm6, xmm7
    b.Emit({0x9C});                                     // pushfq
    b.Emit({0x50, 0x51, 0x52, 0x41, 0x50, 0x41, 0x51, 0x41, 0x52, 0x41, 0x53}); // push rax,rcx,rdx,r8..r11
    b.Emit({0x44, 0x89, 0xF9});                         // mov ecx, r15d (bot_idx)
    b.Emit({0x44, 0x89, 0xF2});                         // mov edx, r14d (goal_idx)
    b.Emit({0x44, 0x8B, 0x45, 0xD8});                   // mov r8d, dword ptr [rbp - 0x28] (self_team)
    b.Emit({0x55});                                     // push rbp
    b.Emit({0x48, 0x89, 0xE5});                         // mov rbp, rsp
    b.Emit({0x48, 0x83, 0xE4, 0xF0});                   // and rsp, -16
    b.Emit({0x48, 0x81, 0xEC, 0x90, 0x00, 0x00, 0x00}); // sub rsp, 0x90
    b.Emit({0x0F, 0x29, 0x44, 0x24, 0x20});             // movaps [rsp+0x20], xmm0
    b.Emit({0x0F, 0x29, 0x4C, 0x24, 0x30});             // movaps [rsp+0x30], xmm1
    b.Emit({0x0F, 0x29, 0x54, 0x24, 0x40});             // movaps [rsp+0x40], xmm2
    b.Emit({0x0F, 0x29, 0x5C, 0x24, 0x50});             // movaps [rsp+0x50], xmm3
    b.Emit({0x0F, 0x29, 0x64, 0x24, 0x60});             // movaps [rsp+0x60], xmm4
    b.Emit({0x0F, 0x29, 0x6C, 0x24, 0x70});             // movaps [rsp+0x70], xmm5
    b.Emit({0x0F, 0x28, 0xDE});                         // movaps xmm3, xmm6 (4th float arg: base_score)
    b.EmitRipCallSlot(PTR_FN_SCORE_GOAL);
    b.Emit({0x0F, 0x28, 0xF0});                         // movaps xmm6, xmm0 (updated score!)
    b.Emit({0x0F, 0x28, 0x44, 0x24, 0x20});             // movaps xmm0, [rsp+0x20]
    b.Emit({0x0F, 0x28, 0x4C, 0x24, 0x30});             // movaps xmm1, [rsp+0x30]
    b.Emit({0x0F, 0x28, 0x54, 0x24, 0x40});             // movaps xmm2, [rsp+0x40]
    b.Emit({0x0F, 0x28, 0x5C, 0x24, 0x50});             // movaps xmm3, [rsp+0x50]
    b.Emit({0x0F, 0x28, 0x64, 0x24, 0x60});             // movaps xmm4, [rsp+0x60]
    b.Emit({0x0F, 0x28, 0x6C, 0x24, 0x70});             // movaps xmm5, [rsp+0x70]
    b.Emit({0x48, 0x89, 0xEC});                         // mov rsp, rbp
    b.Emit({0x5D});                                     // pop rbp
    b.Emit({0x41, 0x5B, 0x41, 0x5A, 0x41, 0x59, 0x41, 0x58, 0x5A, 0x59, 0x58}); // pop r11..r8, rdx, rcx, rax
    b.Emit({0x9D});                                     // popfq
    b.Emit({0x44, 0x0F, 0x2F, 0xCE});                   // comiss xmm9, xmm6 (exact exit EFLAGS!)
    b.EmitRipJmpSlot(PTR_RET_E1);
    return b.buf;
}

// Hook E2 @ 0x1800BB3FF (16B):
//   orig: writes move_fwd ([r13]), move_strafe ([r13+4]), sprint ([r13+0x13])
//   Entry: [rbp-0x78]=bot_idx, r13=move_out*, [rbp-0x7E]=visible(u8), [rbp+0x08]=dist(f32)
std::vector<uint8_t> BuildTrampolineE2(uint64_t page_base) {
    TrampBuilder b(page_base, TRAMP_OFF_E2);
    b.EmitBytes(ORIG_E2, SIZE_E2);
    b.Emit({0x9C});                                     // pushfq
    b.Emit({0x50, 0x51, 0x52, 0x41, 0x50, 0x41, 0x51, 0x41, 0x52, 0x41, 0x53}); // push rax,rcx,rdx,r8..r11
    b.Emit({0x8B, 0x4D, 0x88});                         // mov ecx, dword ptr [rbp - 0x78] (bot_idx)
    b.Emit({0x4C, 0x89, 0xEA});                         // mov rdx, r13 (move_out*)
    b.Emit({0x44, 0x0F, 0xB6, 0x45, 0x82});             // movzx r8d, byte ptr [rbp - 0x7E] (visible)
    b.Emit({0x8B, 0x45, 0x08});                         // mov eax, dword ptr [rbp + 0x08] (dist bits)
    b.Emit({0x55});                                     // push rbp
    b.Emit({0x48, 0x89, 0xE5});                         // mov rbp, rsp
    b.Emit({0x48, 0x83, 0xE4, 0xF0});                   // and rsp, -16
    b.Emit({0x48, 0x81, 0xEC, 0x90, 0x00, 0x00, 0x00}); // sub rsp, 0x90
    b.Emit({0x0F, 0x29, 0x44, 0x24, 0x20});             // movaps [rsp+0x20], xmm0
    b.Emit({0x0F, 0x29, 0x4C, 0x24, 0x30});             // movaps [rsp+0x30], xmm1
    b.Emit({0x0F, 0x29, 0x54, 0x24, 0x40});             // movaps [rsp+0x40], xmm2
    b.Emit({0x0F, 0x29, 0x5C, 0x24, 0x50});             // movaps [rsp+0x50], xmm3
    b.Emit({0x0F, 0x29, 0x64, 0x24, 0x60});             // movaps [rsp+0x60], xmm4
    b.Emit({0x0F, 0x29, 0x6C, 0x24, 0x70});             // movaps [rsp+0x70], xmm5
    b.Emit({0x66, 0x0F, 0x6E, 0xD8});                   // movd xmm3, eax (4th float arg: dist)
    b.EmitRipCallSlot(PTR_FN_COMBAT_MV);
    b.Emit({0x0F, 0x28, 0x44, 0x24, 0x20});
    b.Emit({0x0F, 0x28, 0x4C, 0x24, 0x30});
    b.Emit({0x0F, 0x28, 0x54, 0x24, 0x40});
    b.Emit({0x0F, 0x28, 0x5C, 0x24, 0x50});
    b.Emit({0x0F, 0x28, 0x64, 0x24, 0x60});
    b.Emit({0x0F, 0x28, 0x6C, 0x24, 0x70});
    b.Emit({0x48, 0x89, 0xEC});
    b.Emit({0x5D});
    b.Emit({0x41, 0x5B, 0x41, 0x5A, 0x41, 0x59, 0x41, 0x58, 0x5A, 0x59, 0x58});
    b.Emit({0x9D});
    b.EmitRipJmpSlot(PTR_RET_E2);
    return b.buf;
}

// Hook E3 @ 0x180133FDE (10B, post-Hook-B final arbiter for ALL 254 bots 0..253):
//   orig: add rax, 0x61d4080; mov rcx, [rbp - 0x38] -> ret 0x180133FE8
//   Entry: esi=bot_idx, rbp-0x80=BotMoveOut*, [rsp+0x77]=door, [rsp+0x76]=vault
std::vector<uint8_t> BuildTrampolineE3(uint64_t page_base) {
    TrampBuilder b(page_base, TRAMP_OFF_E3);
    b.Emit({0x9C});                                     // pushfq
    b.Emit({0x50, 0x51, 0x52, 0x41, 0x50, 0x41, 0x51, 0x41, 0x52, 0x41, 0x53}); // push rax..r11 (0x40B total stack)
    b.Emit({0x89, 0xF1});                               // mov ecx, esi (bot_idx)
    b.Emit({0x48, 0x8D, 0x55, 0x80});                   // lea rdx, [rbp - 0x80] (move_out*)
    b.Emit({0x44, 0x0F, 0xB6, 0x84, 0x24, 0xB7, 0x00, 0x00, 0x00}); // movzx r8d, byte ptr [rsp + 0xB7]
    b.Emit({0x0F, 0xB6, 0x84, 0x24, 0xB6, 0x00, 0x00, 0x00});       // movzx eax, byte ptr [rsp + 0xB6]
    b.Emit({0x41, 0x09, 0xC0});                         // or r8d, eax (door_or_vault)
    b.Emit({0x55});                                     // push rbp
    b.Emit({0x48, 0x89, 0xE5});                         // mov rbp, rsp
    b.Emit({0x48, 0x83, 0xE4, 0xF0});                   // and rsp, -16
    b.Emit({0x48, 0x81, 0xEC, 0x90, 0x00, 0x00, 0x00}); // sub rsp, 0x90
    b.Emit({0x0F, 0x29, 0x44, 0x24, 0x20});             // movaps [rsp+0x20], xmm0
    b.Emit({0x0F, 0x29, 0x4C, 0x24, 0x30});             // movaps [rsp+0x30], xmm1
    b.Emit({0x0F, 0x29, 0x54, 0x24, 0x40});             // movaps [rsp+0x40], xmm2
    b.Emit({0x0F, 0x29, 0x5C, 0x24, 0x50});             // movaps [rsp+0x50], xmm3
    b.Emit({0x0F, 0x29, 0x64, 0x24, 0x60});             // movaps [rsp+0x60], xmm4
    b.Emit({0x0F, 0x29, 0x6C, 0x24, 0x70});             // movaps [rsp+0x70], xmm5
    b.EmitRipCallSlot(PTR_FN_FINAL_MV);
    b.Emit({0x0F, 0x28, 0x44, 0x24, 0x20});
    b.Emit({0x0F, 0x28, 0x4C, 0x24, 0x30});
    b.Emit({0x0F, 0x28, 0x54, 0x24, 0x40});
    b.Emit({0x0F, 0x28, 0x5C, 0x24, 0x50});
    b.Emit({0x0F, 0x28, 0x64, 0x24, 0x60});
    b.Emit({0x0F, 0x28, 0x6C, 0x24, 0x70});
    b.Emit({0x48, 0x89, 0xEC});
    b.Emit({0x5D});
    b.Emit({0x41, 0x5B, 0x41, 0x5A, 0x41, 0x59, 0x41, 0x58, 0x5A, 0x59, 0x58});
    b.Emit({0x9D});
    b.Emit({0xF3, 0x0F, 0x10, 0x55, 0x80});             // movss xmm2, dword ptr [rbp - 0x80] (reload updated fwd!)
    b.EmitBytes(ORIG_E3, SIZE_E3);
    b.EmitRipJmpSlot(PTR_RET_E3);
    return b.buf;
}

std::string SelfDir() {
    char buf[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, buf, MAX_PATH);
    char* slash = std::strrchr(buf, '\\');
    if (slash) *(slash + 1) = '\0';
    return std::string(buf);
}

std::string StateFilePath(DWORD pid) {
    std::ostringstream os;
    os << SelfDir() << "emperor_state_" << pid << ".json";
    return os.str();
}

uint64_t FindRemoteModuleBase(DWORD pid, const wchar_t* modName) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    MODULEENTRY32W me = {};
    me.dwSize = sizeof(me);
    uint64_t base = 0;
    if (Module32FirstW(snap, &me)) {
        do {
            if (_wcsicmp(me.szModule, modName) == 0) {
                base = reinterpret_cast<uint64_t>(me.modBaseAddr);
                break;
            }
        } while (Module32NextW(snap, &me));
    }
    CloseHandle(snap);
    return base;
}

DWORD FindBf1OfflinePid() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe = {};
    pe.dwSize = sizeof(pe);
    DWORD found = 0;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, L"BF1OFFLINE.exe") == 0) {
                found = pe.th32ProcessID;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

bool ReadMem(HANDLE hp, uint64_t va, void* dst, size_t n) {
    SIZE_T got = 0;
    return ReadProcessMemory(hp, reinterpret_cast<LPCVOID>(va), dst, n, &got) && got == n;
}

bool WriteMem(HANDLE hp, uint64_t va, const void* src, size_t n, bool rwx_protect = false) {
    DWORD oldProt = 0;
    if (rwx_protect) {
        if (!VirtualProtectEx(hp, reinterpret_cast<LPVOID>(va), n, PAGE_EXECUTE_READWRITE, &oldProt)) {
            return false;
        }
    }
    SIZE_T written = 0;
    BOOL ok = WriteProcessMemory(hp, reinterpret_cast<LPVOID>(va), src, n, &written);
    if (rwx_protect) {
        DWORD dummy = 0;
        VirtualProtectEx(hp, reinterpret_cast<LPVOID>(va), n, oldProt, &dummy);
    }
    FlushInstructionCache(hp, reinterpret_cast<LPCVOID>(va), n);
    return ok && written == n;
}

std::vector<uint8_t> MakeHookJumpPatch(uint64_t hook_va, uint64_t slot_va, size_t hook_size) {
    std::vector<uint8_t> p(hook_size, 0x90);
    int32_t disp = static_cast<int32_t>(slot_va - (hook_va + 6));
    p[0] = 0xFF;
    p[1] = 0x25;
    std::memcpy(&p[2], &disp, 4);
    return p;
}

uint64_t GetRemoteExportOffset(const std::string& dllPath, const char* exportName) {
    HMODULE hMod = LoadLibraryExA(dllPath.c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
    if (!hMod) return 0;
    FARPROC proc = GetProcAddress(hMod, exportName);
    uint64_t off = proc ? (reinterpret_cast<uint64_t>(proc) - reinterpret_cast<uint64_t>(hMod)) : 0;
    FreeLibrary(hMod);
    return off;
}

bool InjectDllRemote(HANDLE hp, const std::string& dllPath) {
    void* remPath = VirtualAllocEx(hp, nullptr, dllPath.size() + 1, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remPath) return false;
    SIZE_T w = 0;
    if (!WriteProcessMemory(hp, remPath, dllPath.c_str(), dllPath.size() + 1, &w)) {
        VirtualFreeEx(hp, remPath, 0, MEM_RELEASE);
        return false;
    }
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    auto loadLib = reinterpret_cast<LPTHREAD_START_ROUTINE>(reinterpret_cast<void*>(GetProcAddress(k32, "LoadLibraryA")));
    HANDLE ht = CreateRemoteThread(hp, nullptr, 0, loadLib, remPath, 0, nullptr);
    if (!ht) {
        VirtualFreeEx(hp, remPath, 0, MEM_RELEASE);
        return false;
    }
    WaitForSingleObject(ht, 15000);
    DWORD exitCode = 0;
    GetExitCodeThread(ht, &exitCode);
    CloseHandle(ht);
    VirtualFreeEx(hp, remPath, 0, MEM_RELEASE);
    return exitCode != 0;
}

bool ParseJsonU64(const std::string& json, const char* key, uint64_t& out) {
    std::string pat = std::string("\"") + key + "\":";
    size_t pos = json.find(pat);
    if (pos == std::string::npos) return false;
    pos += pat.size();
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\"')) pos++;
    out = std::strtoull(json.c_str() + pos, nullptr, 0);
    return out != 0;
}

bool ReadStateFile(DWORD pid, uint64_t& dllBase, uint64_t& trampBase, uint64_t& sharedVa) {
    std::ifstream ifs(StateFilePath(pid));
    if (!ifs) return false;
    std::ostringstream ss;
    ss << ifs.rdbuf();
    std::string s = ss.str();
    return ParseJsonU64(s, "dll_base", dllBase) &&
           ParseJsonU64(s, "tramp_base", trampBase) &&
           ParseJsonU64(s, "shared_va", sharedVa);
}

int CmdDumpTramps(const char* outPath) {
    uint64_t dummy = 0x1216000000ULL;
    std::vector<uint8_t> page(TRAMP_PAGE_SIZE, 0xCC);
    auto t1 = BuildTrampolineE1(dummy);
    auto t2 = BuildTrampolineE2(dummy);
    auto t3 = BuildTrampolineE3(dummy);
    std::memcpy(&page[TRAMP_OFF_E1], t1.data(), t1.size());
    std::memcpy(&page[TRAMP_OFF_E2], t2.data(), t2.size());
    std::memcpy(&page[TRAMP_OFF_E3], t3.data(), t3.size());
    std::ofstream ofs(outPath, std::ios::binary);
    ofs.write(reinterpret_cast<const char*>(page.data()), static_cast<std::streamsize>(page.size()));
    std::printf("[PASS] Built EmperorAI trampolines: E1=%zuB E2=%zuB E3=%zuB -> %s\n", t1.size(), t2.size(), t3.size(), outPath);
    return 0;
}

int CmdInject(DWORD pid, int enableVal) {
    std::string dllPath = SelfDir() + "bf1_emperor_ai.dll";
    HANDLE hp = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid);
    if (!hp) {
        std::printf("[FAIL] OpenProcess(%lu) error=%lu\n", pid, GetLastError());
        return 1;
    }
    uint64_t botBase = FindRemoteModuleBase(pid, L"bf1bot.dll");
    if (!botBase) {
        std::printf("[FAIL] bf1bot.dll not loaded in PID %lu\n", pid);
        CloseHandle(hp);
        return 1;
    }

    struct HookSite { const char* name; uintptr_t rva; uintptr_t slot_rva; const uint8_t* orig; size_t sz; };
    HookSite sites[] = {
        {"E1_GoalScore",  HOOK_E1_RVA, SLOT_E1_RVA, ORIG_E1, SIZE_E1},
        {"E2_CombatMove", HOOK_E2_RVA, SLOT_E2_RVA, ORIG_E2, SIZE_E2},
        {"E3_FinalMove",  HOOK_E3_RVA, SLOT_E3_RVA, ORIG_E3, SIZE_E3},
    };

    // Idempotent check: if already injected in this PID with all 3 hooks active, refresh enable cleanly
    {
        uint64_t exDll = 0, exTramp = 0, exShared = 0;
        if (ReadStateFile(pid, exDll, exTramp, exShared) &&
            FindRemoteModuleBase(pid, L"bf1_emperor_ai.dll") != 0) {
            int hooked = 0;
            for (const auto& s : sites) {
                uint8_t b2[2] = {};
                if (ReadMem(hp, botBase + s.rva, b2, 2) && b2[0] == 0xFF && b2[1] == 0x25) hooked++;
            }
            if (hooked == 3) {
                WriteMem(hp, exShared + offsetof(EmperorAISharedState, enable), &enableVal, sizeof(enableVal));
                std::printf("[OK] PID %lu: Already injected, refreshed enable=%d (hooks=3/3)\n", pid, enableVal);
                CloseHandle(hp);
                return 0;
            }
        }
    }
    for (const auto& s : sites) {
        uint8_t cur[32] = {};
        uint64_t slotVal = 0;
        if (!ReadMem(hp, botBase + s.rva, cur, s.sz) || std::memcmp(cur, s.orig, s.sz) != 0) {
            std::printf("[FAIL] Hook %s orig bytes mismatch at 0x%llX\n", s.name, static_cast<unsigned long long>(botBase + s.rva));
            CloseHandle(hp);
            return 1;
        }
        if (!ReadMem(hp, botBase + s.slot_rva, &slotVal, 8) || slotVal != 0) {
            std::printf("[FAIL] Slot 0x%llX non-zero (0x%llX)\n", static_cast<unsigned long long>(botBase + s.slot_rva), static_cast<unsigned long long>(slotVal));
            CloseHandle(hp);
            return 1;
        }
    }

    uint64_t dllBase = FindRemoteModuleBase(pid, L"bf1_emperor_ai.dll");
    if (!dllBase) {
        if (!InjectDllRemote(hp, dllPath)) {
            std::printf("[FAIL] LoadLibraryA failed for %s\n", dllPath.c_str());
            CloseHandle(hp);
            return 1;
        }
        dllBase = FindRemoteModuleBase(pid, L"bf1_emperor_ai.dll");
        if (!dllBase) {
            std::printf("[FAIL] DLL verify failed\n");
            CloseHandle(hp);
            return 1;
        }
    }

    uint64_t offShared = GetRemoteExportOffset(dllPath, "g_emp_shared");
    uint64_t offScore  = GetRemoteExportOffset(dllPath, "Emp_ScoreGoal");
    uint64_t offCombat = GetRemoteExportOffset(dllPath, "Emp_OnCombatMoveOverflow");
    uint64_t offFinal  = GetRemoteExportOffset(dllPath, "Emp_OnFinalBotMove");
    if (!offShared || !offScore || !offCombat || !offFinal) {
        std::printf("[FAIL] Missing DLL exports\n");
        CloseHandle(hp);
        return 1;
    }

    uint64_t sharedVa = dllBase + offShared;
    EmperorAISharedState st = {};
    if (!ReadMem(hp, sharedVa, &st, sizeof(st)) || st.magic != EMP_MAGIC) {
        std::printf("[FAIL] Invalid EmperorAISharedState @ 0x%llX (magic=0x%08X)\n",
                    static_cast<unsigned long long>(sharedVa), st.magic);
        CloseHandle(hp);
        return 1;
    }

    void* trampMem = VirtualAllocEx(hp, nullptr, TRAMP_PAGE_SIZE, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!trampMem) {
        std::printf("[FAIL] VirtualAllocEx trampoline failed\n");
        CloseHandle(hp);
        return 1;
    }
    uint64_t tb = reinterpret_cast<uint64_t>(trampMem);

    uint64_t ptrs[6] = {
        dllBase + offScore,
        dllBase + offCombat,
        botBase + RET_E1_CONT_RVA,
        botBase + RET_E2_CONT_RVA,
        dllBase + offFinal,
        botBase + RET_E3_CONT_RVA,
    };
    WriteMem(hp, tb + PTR_TABLE_OFF, ptrs, sizeof(ptrs));

    auto t1 = BuildTrampolineE1(tb);
    auto t2 = BuildTrampolineE2(tb);
    auto t3 = BuildTrampolineE3(tb);
    WriteMem(hp, tb + TRAMP_OFF_E1, t1.data(), t1.size());
    WriteMem(hp, tb + TRAMP_OFF_E2, t2.data(), t2.size());
    WriteMem(hp, tb + TRAMP_OFF_E3, t3.data(), t3.size());

    uint64_t targets[3] = { tb + TRAMP_OFF_E1, tb + TRAMP_OFF_E2, tb + TRAMP_OFF_E3 };
    for (int i = 0; i < 3; ++i) {
        if (!WriteMem(hp, botBase + sites[i].slot_rva, &targets[i], 8, true)) {
            std::printf("[FAIL] Failed writing slot %d\n", i);
            CloseHandle(hp);
            return 1;
        }
    }

    WriteMem(hp, sharedVa + offsetof(EmperorAISharedState, enable), &enableVal, sizeof(enableVal));

    for (int i = 0; i < 3; ++i) {
        auto jp = MakeHookJumpPatch(botBase + sites[i].rva, botBase + sites[i].slot_rva, sites[i].sz);
        if (!WriteMem(hp, botBase + sites[i].rva, jp.data(), jp.size(), true)) {
            std::printf("[FAIL] Failed patching hook %s\n", sites[i].name);
            CloseHandle(hp);
            return 1;
        }
    }

    std::ofstream ofs(StateFilePath(pid));
    ofs << "{\n"
        << "  \"pid\": " << pid << ",\n"
        << "  \"bf1bot_base\": \"0x" << std::hex << botBase << "\",\n"
        << "  \"dll_base\": \"0x" << std::hex << dllBase << "\",\n"
        << "  \"tramp_base\": \"0x" << std::hex << tb << "\",\n"
        << "  \"shared_va\": \"0x" << std::hex << sharedVa << "\"\n"
        << "}\n";

    std::printf("[OK] PID %lu: Injected bf1_emperor_ai.dll @ 0x%llX, shared=0x%llX, hooks=3/3, enable=%d\n",
                pid, static_cast<unsigned long long>(dllBase),
                static_cast<unsigned long long>(sharedVa), enableVal);
    CloseHandle(hp);
    return 0;
}

int CmdStatus(DWORD pid) {
    uint64_t dllBase = 0, trampBase = 0, sharedVa = 0;
    if (!ReadStateFile(pid, dllBase, trampBase, sharedVa)) {
        std::printf("[FAIL] No state file for PID %lu\n", pid);
        return 1;
    }
    HANDLE hp = OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, FALSE, pid);
    if (!hp) {
        std::printf("[FAIL] OpenProcess(%lu) error=%lu\n", pid, GetLastError());
        return 1;
    }
    uint64_t botBase = FindRemoteModuleBase(pid, L"bf1bot.dll");
    EmperorAISharedState st = {};
    if (!botBase || !ReadMem(hp, sharedVa, &st, sizeof(st))) {
        std::printf("[FAIL] Cannot read remote EmperorAISharedState\n");
        CloseHandle(hp);
        return 1;
    }

    const uintptr_t rvas[3] = {HOOK_E1_RVA, HOOK_E2_RVA, HOOK_E3_RVA};
    int hooked = 0;
    for (int i = 0; i < 3; ++i) {
        uint8_t b2[2] = {};
        if (ReadMem(hp, botBase + rvas[i], b2, 2) && b2[0] == 0xFF && b2[1] == 0x25) hooked++;
    }
    const char* onames[] = {"AUTO", "FOLLOW", "CHARGE"};
    const char* oname = (st.order_mode >= 0 && st.order_mode <= 2) ? onames[st.order_mode] : "UNKNOWN";

    std::printf("=== BF1-Emperor-AI Status (PID=%lu) ===\n", pid);
    std::printf("  magic=0x%08X (%s) ver=%u hooks=%d/3 enable=%d order_mode=%s(%d) escort=%d active_calls=%ld\n",
                st.magic, (st.magic == EMP_MAGIC ? "OK" : "BAD"), st.version,
                hooked, st.enable, oname, st.order_mode, st.escort_count, st.active_calls);
    std::printf("  game_mode=%d bots=%u human_team=%d overflow_max_idx=%u\n",
                st.game_mode, st.bot_count, st.human_team, st.overflow_bots_seen);
    std::printf("  Director: ticks=%llu goal_scores=%llu combat_moves=%llu flanks=%llu anti_statue=%llu open_evade=%llu\n",
                static_cast<unsigned long long>(st.director_ticks),
                static_cast<unsigned long long>(st.goal_scores_mod),
                static_cast<unsigned long long>(st.overflow_combat_moves),
                static_cast<unsigned long long>(st.flank_waypoints_set),
                static_cast<unsigned long long>(st.anti_statue_moves),
                static_cast<unsigned long long>(st.open_evade_bursts));
    std::printf("  Tactics : escorts=%llu medic_rescues=%llu rescue_smokes=%llu rescue_guards=%llu death_alerts=%llu retreats=%llu unstucks=%llu\n",
                static_cast<unsigned long long>(st.escort_assignments),
                static_cast<unsigned long long>(st.medic_human_rescues),
                static_cast<unsigned long long>(st.human_rescue_smokes),
                static_cast<unsigned long long>(st.human_rescue_guards),
                static_cast<unsigned long long>(st.death_alerts_sent),
                static_cast<unsigned long long>(st.lowhp_retreats),
                static_cast<unsigned long long>(st.unstuck_nudges));
    CloseHandle(hp);
    return 0;
}

int CmdSetIntField(DWORD pid, size_t off, int32_t val, const char* label) {
    uint64_t dllBase = 0, trampBase = 0, sharedVa = 0;
    if (!ReadStateFile(pid, dllBase, trampBase, sharedVa)) {
        std::printf("[FAIL] No state file for PID %lu\n", pid);
        return 1;
    }
    HANDLE hp = OpenProcess(PROCESS_VM_OPERATION | PROCESS_VM_WRITE, FALSE, pid);
    if (!hp) return 1;
    bool ok = WriteMem(hp, sharedVa + off, &val, sizeof(val));
    CloseHandle(hp);
    if (!ok) {
        std::printf("[FAIL] Write %s failed\n", label);
        return 1;
    }
    std::printf("[OK] PID %lu: %s = %d\n", pid, label, val);
    return 0;
}

int CmdRollback(DWORD pid) {
    uint64_t dllBase = 0, trampBase = 0, sharedVa = 0;
    if (!ReadStateFile(pid, dllBase, trampBase, sharedVa)) {
        std::printf("[SKIP] No state file for PID %lu\n", pid);
        return 0;
    }
    HANDLE hp = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid);
    if (!hp) {
        std::printf("[FAIL] OpenProcess(%lu) error=%lu\n", pid, GetLastError());
        return 1;
    }
    uint64_t botBase = FindRemoteModuleBase(pid, L"bf1bot.dll");
    if (!botBase) {
        CloseHandle(hp);
        return 1;
    }

    int32_t disable = 0;
    WriteMem(hp, sharedVa + offsetof(EmperorAISharedState, enable), &disable, sizeof(disable));

    WriteMem(hp, botBase + HOOK_E1_RVA, ORIG_E1, SIZE_E1, true);
    WriteMem(hp, botBase + HOOK_E2_RVA, ORIG_E2, SIZE_E2, true);
    WriteMem(hp, botBase + HOOK_E3_RVA, ORIG_E3, SIZE_E3, true);

    for (int i = 0; i < 60; ++i) {
        long active = 0;
        if (ReadMem(hp, sharedVa + offsetof(EmperorAISharedState, active_calls), &active, sizeof(active)) && active == 0) {
            break;
        }
        Sleep(25);
    }
    Sleep(50);

    uint64_t zero = 0;
    WriteMem(hp, botBase + SLOT_E1_RVA, &zero, 8, true);
    WriteMem(hp, botBase + SLOT_E2_RVA, &zero, 8, true);
    WriteMem(hp, botBase + SLOT_E3_RVA, &zero, 8, true);

    if (trampBase) {
        VirtualFreeEx(hp, reinterpret_cast<LPVOID>(trampBase), 0, MEM_RELEASE);
    }
    std::remove(StateFilePath(pid).c_str());
    CloseHandle(hp);
    std::printf("[OK] PID %lu: Rolled back EmperorAI hooks cleanly.\n", pid);
    return 0;
}

void PrintUsage() {
    std::printf("BF1-Emperor-AI Loader v1.0.4 (ABI v%u)\n", EMP_VERSION);
    std::printf("Usage: EmperorAILoader <command> [--pid <PID>] [args]\n");
    std::printf("  inject   [--pid <PID>] [--enable 0|1]  Inject DLL & install 3 hooks (idempotent)\n");
    std::printf("  status   [--pid <PID>]                 Show live AI telemetry & counters\n");
    std::printf("  enable   [--pid <PID>] <0|1>           Toggle master enable live\n");
    std::printf("  order    [--pid <PID>] <auto|follow|charge>  Switch tactical order (F11/F9/F10)\n");
    std::printf("  rollback [--pid <PID>]                 Cleanly restore all 3 hooks\n");
    std::printf("  dump-tramps <out.bin>                  Dump raw x64 trampolines for auditing\n");
    std::printf("  version | --help                       Show version or usage\n");
    std::printf("Note: If --pid is omitted, BF1OFFLINE.exe is auto-detected.\n");
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        PrintUsage();
        return 1;
    }
    std::string cmd = argv[1];
    if (cmd == "--help" || cmd == "-h" || cmd == "help") {
        PrintUsage();
        return 0;
    }
    if (cmd == "version" || cmd == "--version") {
        std::printf("BF1-Emperor-AI v1.0.4 (ABI v%u, 3 hooks: E1@0x0E5235 E2@0x0BB3FF E3@0x133FDE)\n", EMP_VERSION);
        return 0;
    }
    if (cmd == "dump-tramps") {
        if (argc < 3) return 1;
        return CmdDumpTramps(argv[2]);
    }

    DWORD pid = 0;
    int enableVal = 1;
    int numArg = -1;
    std::string strArg;
    for (int i = 2; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--pid" && i + 1 < argc) {
            pid = static_cast<DWORD>(std::strtoul(argv[++i], nullptr, 10));
        } else if (a == "--enable" && i + 1 < argc) {
            enableVal = std::atoi(argv[++i]);
        } else if (numArg < 0 && (a == "0" || a == "1" || a == "2")) {
            numArg = std::atoi(a.c_str());
        } else if (strArg.empty()) {
            strArg = a;
        }
    }
    if (pid == 0) {
        pid = FindBf1OfflinePid();
    }
    if (pid == 0) {
        std::printf("[FAIL] No running BF1OFFLINE.exe found (or pass --pid <PID>)\n");
        return 1;
    }

    if (cmd == "inject")   return CmdInject(pid, enableVal);
    if (cmd == "status")   return CmdStatus(pid);
    if (cmd == "enable")   return CmdSetIntField(pid, offsetof(EmperorAISharedState, enable), numArg >= 0 ? numArg : 1, "enable");
    if (cmd == "rollback") return CmdRollback(pid);
    if (cmd == "order") {
        int32_t m = EMP_ORDER_AUTO;
        if (strArg == "follow" || numArg == 1) m = EMP_ORDER_FOLLOW_HUMAN;
        else if (strArg == "charge" || numArg == 2) m = EMP_ORDER_ALL_OUT_CHARGE;
        return CmdSetIntField(pid, offsetof(EmperorAISharedState, order_mode), m, "order_mode");
    }

    std::printf("[FAIL] Unknown command: %s\n", cmd.c_str());
    return 1;
}
