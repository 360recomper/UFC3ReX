// ufc3 - diagnostic (claude/pride-walkout-race): who writes a light entry's model field [entry+112]?
//
// ufc3_walkout_race_watch=true (default off): the walkout race guard's first hook site (venues.h) passes each light
// entry it sees with a model attached; the first 4 distinct ones get a hardware write watchpoint (DR0-DR3, 4 bytes at
// host base + entry + 112) on every other thread of the process, re-applied every few seconds for new threads. A
// vectored handler takes the debug trap (raised right after the store), records the host RIP, the new value and the
// guest lr / r3 / r30 / r31 of the writer when its PPCContext can be found, and resumes. Records are drained and logged
// by the guard's own thread (no logging inside the trap). Host RIPs name the generated function via the PDB.
#if defined(_WIN32)

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <tlhelp32.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

struct Hit {
  uint64_t rip;
  uint32_t value, slot, tid, lr, r3, r30, r31, ok;
};
constexpr int kMaxHits = 256;
Hit g_hits[kMaxHits];
std::atomic<int> g_hit_n{0};
std::atomic<int> g_hit_read{0};
uint64_t g_addr[4] = {};
std::atomic<int> g_slots{0};
std::atomic<uint32_t> g_last[4];
std::atomic<bool> g_veh{false};
uint64_t g_mem_base = 0;

bool ReadHost(uint64_t address, void* out, size_t size) {
  SIZE_T done = 0;
  return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(address), out, size, &done) &&
         done == size;
}

// Same heuristic as native/crash_trace.cpp: a callee-saved register pointing at a PPCContext (r3, r0, r1, r2, r4..r31
// as 8-byte slots, lr at 0x100) whose r1 is a guest stack address.
bool FindGuest(const CONTEXT* c, Hit& h) {
  const DWORD64 cand[] = {c->Rdi, c->Rbx, c->Rsi, c->Rbp, c->R12, c->R13, c->R14, c->R15, c->Rcx};
  for (DWORD64 p : cand) {
    uint64_t regs[34];
    if (!ReadHost(p, regs, sizeof(regs))) continue;
    const uint64_t r1 = regs[2];
    if (r1 < 0x40000000ull || r1 >= 0x80000000ull) continue;
    h.r3 = uint32_t(regs[0]);
    h.r30 = uint32_t(regs[30]);
    h.r31 = uint32_t(regs[31]);
    h.lr = uint32_t(regs[32]);
    return true;
  }
  return false;
}

LONG CALLBACK WatchHandler(PEXCEPTION_POINTERS info) {
  if (info->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP) return EXCEPTION_CONTINUE_SEARCH;
  CONTEXT* c = info->ContextRecord;
  const DWORD64 dr6 = c->Dr6;
  if (!(dr6 & 0xF)) return EXCEPTION_CONTINUE_SEARCH;
  for (int s = 0; s < 4; ++s) {
    if (!(dr6 & (1ull << s)) || !g_addr[s]) continue;
    uint32_t raw = 0;
    ReadHost(g_addr[s], &raw, 4);
    const uint32_t v = _byteswap_ulong(raw);
    if (g_last[s].exchange(v) == v) continue;  // same value rewritten: not a change
    const int n = g_hit_n.fetch_add(1);
    if (n >= kMaxHits) continue;
    Hit& h = g_hits[n];
    h = Hit{};
    h.rip = c->Rip;
    h.value = v;
    h.slot = uint32_t(s);
    h.tid = GetCurrentThreadId();
    h.ok = FindGuest(c, h) ? 1u : 0u;
  }
  c->Dr6 = 0;
  return EXCEPTION_CONTINUE_EXECUTION;
}

void ApplyAll() {
  const int slots = g_slots.load();
  DWORD64 dr7 = 0;
  for (int s = 0; s < slots; ++s) dr7 |= (1ull << (s * 2)) | (1ull << (16 + s * 4)) | (3ull << (18 + s * 4));
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
  if (snap == INVALID_HANDLE_VALUE) return;
  const DWORD pid = GetCurrentProcessId(), self = GetCurrentThreadId();
  THREADENTRY32 te{};
  te.dwSize = sizeof(te);
  for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te)) {
    if (te.th32OwnerProcessID != pid || te.th32ThreadID == self) continue;
    HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_SET_CONTEXT, FALSE, te.th32ThreadID);
    if (!h) continue;
    if (SuspendThread(h) != DWORD(-1)) {
      CONTEXT c{};
      c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
      if (GetThreadContext(h, &c)) {
        c.Dr0 = g_addr[0];
        c.Dr1 = g_addr[1];
        c.Dr2 = g_addr[2];
        c.Dr3 = g_addr[3];
        c.Dr7 = dr7;
        SetThreadContext(h, &c);
      }
      ResumeThread(h);
    }
    CloseHandle(h);
  }
  CloseHandle(snap);
}

}  // namespace

// Called by the guard's first hook site for an entry with a model attached. Returns true when the watch set changed.
bool Ufc3RaceWatchSee(uint64_t mem_base, uint32_t entry) {
  if (!g_veh.exchange(true)) AddVectoredExceptionHandler(1, WatchHandler);
  g_mem_base = mem_base;
  const uint64_t a = mem_base + entry + 112;
  const int slots = g_slots.load();
  for (int s = 0; s < slots; ++s)
    if (g_addr[s] == a) goto periodic;
  if (slots < 4) {
    uint32_t raw = 0;
    ReadHost(a, &raw, 4);
    g_last[slots].store(_byteswap_ulong(raw));
    g_addr[slots] = a;
    g_slots.store(slots + 1);
    ApplyAll();
    return true;
  }
periodic:
  static ULONGLONG last = 0;
  const ULONGLONG now = GetTickCount64();
  if (now - last > 3000) {
    last = now;
    ApplyAll();
  }
  return false;
}

// Next unreported write record; false when none. Text in buf.
bool Ufc3RaceWatchNext(char* buf, size_t size) {
  const int r = g_hit_read.load();
  int n = g_hit_n.load();
  if (n > kMaxHits) n = kMaxHits;
  if (r >= n) return false;
  g_hit_read.store(r + 1);
  const Hit& h = g_hits[r];
  const HMODULE exe = GetModuleHandleW(nullptr);
  HMODULE mod = nullptr;
  char module[MAX_PATH] = "?";
  if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         reinterpret_cast<LPCSTR>(h.rip), &mod))
    GetModuleFileNameA(mod, module, MAX_PATH);
  const char* name = strrchr(module, '\\');
  snprintf(buf, size,
           "entry %08llX+112 <- %08X by host tid %u at %s+0x%llX%s; guest lr %08X r3 %08X r30 %08X r31 %08X%s",
           (unsigned long long)(g_addr[h.slot] - g_mem_base - 112), h.value, h.tid, name ? name + 1 : module,
           (unsigned long long)(h.rip - reinterpret_cast<uint64_t>(mod)), mod == exe ? "" : " (not ufc3.exe)", h.lr,
           h.r3, h.r30, h.r31, h.ok ? "" : " (guest ctx not found)");
  return true;
}

#else
#include <cstddef>
#include <cstdint>
bool Ufc3RaceWatchSee(uint64_t, uint32_t) { return false; }
bool Ufc3RaceWatchNext(char*, size_t) { return false; }
#endif
