// ufc3 NR-F1: find code that steps animation once per frame (select-screen previews and walkouts run
// fast above 60 fps). Test only, off by default.
//
// --ufc3_anim_probe_at=100,140 (seconds since the first frame): at each time, on the render loop,
//  1. snapshot every committed, readable guest range below 0xC0000000 (0xC0000000+ alias physical);
//  2. next frame: keep 4-byte aligned floats that moved by one of the per-frame steps in kSteps;
//  3. 5 more frames: keep only those that moved by the same step every frame;
//  4. log the survivors per step, then put x64 hardware write watchpoints (DR0-DR3) on up to 4 of them
//     (1/60 and 1/30 first: animation time per frame) for 120 frames and log the writing code
//     (ufc3.exe+offset: tools/nr_symbolize.py names the guest function).
// A tick-based stepper moves by ticks/60 s per frame (1/240 at 240 Hz), so it doesn't match 1/60.

#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include <rex/cvar.h>
#include <rex/logging.h>

REXCVAR_DEFINE_STRING(ufc3_anim_probe_at, "", "ufc3",
                      "Test (NR-F1): comma list of seconds; find floats stepped by a fixed amount per frame "
                      "and log the code that writes them");

REXCVAR_DEFINE_BOOL(ufc3_anim_probe_any, false, "ufc3",
                    "Test (NR-F1): the anim probe keeps floats with ANY constant non-zero change per frame (use with "
                    "ufc3_probe_jitter: frame-step-scaled values change unevenly then, frame-tied ones evenly)");

REXCVAR_DEFINE_BOOL(ufc3_anim_probe_ratio, false, "ufc3",
                    "Test (NR-F1, with ufc3_anim_probe_any): keep floats multiplied by the SAME factor every frame "
                    "(x *= k per frame: decays/smoothers that ignore the frame step; with ufc3_probe_jitter the "
                    "step-aware ones, pow(k, ticks), change by uneven factors and drop out)");

namespace ufc3_anim_probe {

constexpr float kSteps[] = {1.0f / 60.0f, 1.0f / 30.0f, 1.0f, 2.0f, 0.5f};
constexpr const char* kStepNames[] = {"1/60", "1/30", "1.0", "2.0", "0.5", "any"};
constexpr int kStepCount = 6;  // 5 = any constant change (ufc3_anim_probe_any)
constexpr int kConfirmFrames = 5;
constexpr int kWatchFrames = 120;
constexpr size_t kMaxCandidates = 4u << 20;

struct Range {
  uint32_t va, size;
  size_t offset;  // in the snapshot
};
struct Cand {
  uint32_t va;
  uint8_t step;
};

inline std::vector<Range> g_ranges;
inline std::vector<uint8_t> g_snap;
inline std::vector<Cand> g_cands;
inline std::vector<float> g_prev;
inline std::vector<float> g_delta;  // any-step mode: the first change
inline int g_probe_index = 0;
inline int g_phase = 0;  // 0 idle, 1 snapshotted, 2.. confirming, 100 watching
inline int g_frames = 0;
inline size_t g_next_time = 0;
inline std::vector<double> g_times;
inline auto g_start = std::chrono::steady_clock::now();
inline bool g_started = false;
inline uint8_t* g_base = nullptr;

// Writer table for the watchpoints (filled from the exception handler).
struct Hit {
  std::atomic<uint64_t> rip{0};
  std::atomic<uint32_t> n{0};
  std::atomic<uint32_t> slot_bits{0};
};
inline Hit g_hits[256];
inline uint32_t g_watch_va[4] = {};
inline int g_watch_count = 0;
inline PVOID g_veh = nullptr;

inline float LoadBE(const uint8_t* p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  v = _byteswap_ulong(v);
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}

inline int MatchStep(float d) {
  for (int i = 0; i < kStepCount; ++i)
    if (std::fabs(d - kSteps[i]) <= kSteps[i] * 1e-3f) return i;
  return -1;
}

inline LONG CALLBACK Handler(EXCEPTION_POINTERS* e) {
  if (e->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP) return EXCEPTION_CONTINUE_SEARCH;
  const uint64_t dr6 = e->ContextRecord->Dr6;
  if (!(dr6 & 0xF)) return EXCEPTION_CONTINUE_SEARCH;
  const uint64_t rip = uint64_t(e->ExceptionRecord->ExceptionAddress);
  const uint32_t h = uint32_t((rip * 0x9E3779B97F4A7C15ull) >> 56);
  for (uint32_t i = 0; i < 256; ++i) {
    Hit& slot = g_hits[(h + i) & 255];
    uint64_t cur = slot.rip.load(std::memory_order_relaxed);
    if (cur == 0) {
      if (slot.rip.compare_exchange_strong(cur, rip)) cur = rip;
    }
    if (cur == rip) {
      slot.n.fetch_add(1, std::memory_order_relaxed);
      slot.slot_bits.fetch_or(uint32_t(dr6 & 0xF), std::memory_order_relaxed);
      break;
    }
  }
  e->ContextRecord->Dr6 = 0;
  return EXCEPTION_CONTINUE_EXECUTION;
}

// Sets (or clears, count 0) DR0-DR3 write watchpoints on every thread of the process. Runs on a helper
// thread so the calling thread can be suspended and changed too.
inline void SetWatchpoints(const uint64_t* host_addrs, int count) {
  std::thread([&] {
    const DWORD self = GetCurrentThreadId();
    const DWORD pid = GetCurrentProcessId();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    THREADENTRY32 te{sizeof(te)};
    int threads = 0;
    for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te)) {
      if (te.th32OwnerProcessID != pid || te.th32ThreadID == self) continue;
      HANDLE t = OpenThread(THREAD_GET_CONTEXT | THREAD_SET_CONTEXT | THREAD_SUSPEND_RESUME, FALSE,
                            te.th32ThreadID);
      if (!t) continue;
      if (SuspendThread(t) != DWORD(-1)) {
        CONTEXT c{};
        c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
        if (GetThreadContext(t, &c)) {
          uint64_t dr7 = 0;
          uint64_t* drs[4] = {&c.Dr0, &c.Dr1, &c.Dr2, &c.Dr3};
          for (int i = 0; i < 4; ++i) {
            *drs[i] = i < count ? host_addrs[i] : 0;
            if (i < count)
              dr7 |= (1ull << (2 * i)) | (1ull << (16 + 4 * i)) | (3ull << (18 + 4 * i));  // L, write, 4 bytes
          }
          c.Dr7 = dr7;
          c.Dr6 = 0;
          if (SetThreadContext(t, &c)) ++threads;
        }
        ResumeThread(t);
      }
      CloseHandle(t);
    }
    CloseHandle(snap);
    REXLOG_INFO("[animprobe] watchpoints {} on {} threads", count ? "set" : "cleared", threads);
  }).join();
}

inline void Snapshot() {
  g_ranges.clear();
  g_snap.clear();
  size_t total = 0;
  for (uint64_t va = 0x00010000; va < 0xC0000000ull;) {
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(g_base + va, &mbi, sizeof(mbi))) break;
    const uint64_t region_end = uint64_t(static_cast<uint8_t*>(mbi.BaseAddress) - g_base) + mbi.RegionSize;
    const bool readable = mbi.State == MEM_COMMIT && !(mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) &&
                          (mbi.Protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
                                          PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE));
    if (readable) {
      const uint32_t start = uint32_t(va);
      const uint32_t end = uint32_t(std::min<uint64_t>(region_end, 0xC0000000ull));
      g_ranges.push_back({start, end - start, total});
      total += end - start;
    }
    va = std::max<uint64_t>(region_end, va + 0x1000);
  }
  g_snap.resize(total);
  for (const Range& r : g_ranges) std::memcpy(g_snap.data() + r.offset, g_base + r.va, r.size);
  REXLOG_INFO("[animprobe] snapshot {} ranges, {} MB", g_ranges.size(), total >> 20);
}

inline void FirstDiff() {
  g_cands.clear();
  g_delta.clear();
  for (const Range& r : g_ranges) {
    const uint8_t* now = g_base + r.va;
    const uint8_t* was = g_snap.data() + r.offset;
    for (uint32_t o = 0; o + 4 <= r.size; o += 4) {
      if (std::memcmp(now + o, was + o, 4) == 0) continue;
      const float a = LoadBE(was + o), b = LoadBE(now + o);
      if (!std::isfinite(a) || !std::isfinite(b)) continue;
      int s = MatchStep(b - a);
      if (REXCVAR_GET(ufc3_anim_probe_ratio)) {
        // ratio mode: g_delta holds the per-frame factor b / a
        if (!(std::fabs(a) > 1e-4f && std::fabs(a) < 1e6f)) continue;
        const float k = b / a;
        if (!(k > 0.5f && k < 2.0f && std::fabs(k - 1.0f) > 2e-5f)) continue;
        if (g_cands.size() < kMaxCandidates) {
          g_cands.push_back({r.va + o, uint8_t(5)});
          g_delta.push_back(k);
        }
        continue;
      }
      if (REXCVAR_GET(ufc3_anim_probe_any)) {
        const float d = b - a;
        if (!(std::fabs(d) > 1e-6f && std::fabs(d) < 1e4f)) continue;
        s = 5;
        if (g_cands.size() < kMaxCandidates) {
          g_cands.push_back({r.va + o, uint8_t(s)});
          g_delta.push_back(d);
        }
        continue;
      }
      if (s < 0) continue;
      if (g_cands.size() < kMaxCandidates) g_cands.push_back({r.va + o, uint8_t(s)});
    }
  }
  g_prev.resize(g_cands.size());
  for (size_t i = 0; i < g_cands.size(); ++i) g_prev[i] = LoadBE(g_base + g_cands[i].va);
  std::vector<uint8_t>().swap(g_snap);
  REXLOG_INFO("[animprobe] first diff: {} candidates", g_cands.size());
}

inline void Confirm() {
  size_t keep = 0;
  for (size_t i = 0; i < g_cands.size(); ++i) {
    const float v = LoadBE(g_base + g_cands[i].va);
    bool same;
    if (g_cands[i].step == 5 && REXCVAR_GET(ufc3_anim_probe_ratio)) {
      const float k = g_delta[i];
      const float p = g_prev[i];
      same = std::fabs(p) > 1e-6f && std::fabs(v / p - k) <= std::fabs(k - 1.0f) * 2e-2f + 2e-6f;
    } else if (g_cands[i].step == 5) {
      const float d = g_delta[i];
      same = std::fabs((v - g_prev[i]) - d) <= std::fabs(d) * 1e-3f + 1e-7f;
    } else {
      same = MatchStep(v - g_prev[i]) == g_cands[i].step;
    }
    if (same) {
      g_cands[keep] = g_cands[i];
      g_prev[keep] = v;
      if (!g_delta.empty()) g_delta[keep] = g_delta[i];
      ++keep;
    }
  }
  g_cands.resize(keep);
  g_prev.resize(keep);
  if (!g_delta.empty()) g_delta.resize(keep);
}

inline void Report() {
  int counts[kStepCount] = {};
  for (const Cand& c : g_cands) ++counts[c.step];
  std::string line;
  for (int s = 0; s < kStepCount; ++s) line += fmt::format(" {}={}", kStepNames[s], counts[s]);
  REXLOG_INFO("[animprobe] stepped every frame for {} frames:{}", kConfirmFrames + 1, line);
  for (int s = 0; s < kStepCount; ++s) {
    int shown = 0;
    std::string list;
    for (size_t i = 0; i < g_cands.size(); ++i) {
      const Cand& c = g_cands[i];
      if (c.step != s || shown >= (s == 5 ? (REXCVAR_GET(ufc3_anim_probe_ratio) ? 400 : 120) : 40)) continue;
      if (s == 5 && REXCVAR_GET(ufc3_anim_probe_ratio))
        list += fmt::format(" {:08X}={:.4f}/x{:.6f}", c.va, LoadBE(g_base + c.va), g_delta[i]);
      else if (s == 5)
        list += fmt::format(" {:08X}={:.4f}/{:+.6f}", c.va, LoadBE(g_base + c.va), g_delta[i]);
      else
        list += fmt::format(" {:08X}={:.4f}", c.va, LoadBE(g_base + c.va));
      ++shown;
    }
    if (shown) REXLOG_INFO("[animprobe] step {}:{}", kStepNames[s], list);
  }
  // Watch the per-time steps first (animation clocks), spread over different objects.
  g_watch_count = 0;
  uint64_t host[4];
  // any-step mode: a different window of objects per probe, so successive probes name different writers
  const size_t skip_objs = size_t(g_probe_index) * 4;
  size_t objs_seen = 0;
  uint32_t last_obj = 0;
  const bool ratio = REXCVAR_GET(ufc3_anim_probe_ratio);
  if (ratio || REXCVAR_GET(ufc3_anim_probe_any)) {
    // ratio / any mode: watch the biggest steps first (largest |k - 1| or |d|), objects not watched by an earlier probe
    static std::vector<uint32_t> watched_objs;
    std::vector<size_t> order(g_cands.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [ratio](size_t x, size_t y) {
      return ratio ? std::fabs(g_delta[x] - 1.0f) > std::fabs(g_delta[y] - 1.0f)
                   : std::fabs(g_delta[x]) > std::fabs(g_delta[y]);
    });
    for (size_t i : order) {
      if (g_watch_count >= 4) break;
      const uint32_t obj = g_cands[i].va >> 8;
      if (std::find(watched_objs.begin(), watched_objs.end(), obj) != watched_objs.end()) continue;
      watched_objs.push_back(obj);
      g_watch_va[g_watch_count] = g_cands[i].va;
      host[g_watch_count++] = uint64_t(g_base + g_cands[i].va);
    }
  }
  for (int s : {0, 1, 4, 3, 2, 5}) {
    if (ratio || REXCVAR_GET(ufc3_anim_probe_any)) break;
    for (const Cand& c : g_cands) {
      if (c.step != s || g_watch_count >= 4) continue;
      if (s == 5) {
        if ((c.va >> 8) != last_obj) {
          last_obj = c.va >> 8;
          ++objs_seen;
        }
        if (objs_seen <= skip_objs) continue;
      }
      bool same_obj = false;
      for (int i = 0; i < g_watch_count; ++i) same_obj |= (c.va >> 8) == (g_watch_va[i] >> 8);
      if (same_obj) continue;
      g_watch_va[g_watch_count] = c.va;
      host[g_watch_count++] = uint64_t(g_base + c.va);
    }
  }
  if (!g_watch_count) return;
  for (auto& h : g_hits) {
    h.rip = 0;
    h.n = 0;
    h.slot_bits = 0;
  }
  if (!g_veh) g_veh = AddVectoredExceptionHandler(1, Handler);
  std::string w;
  for (int i = 0; i < g_watch_count; ++i) w += fmt::format(" {:08X}", g_watch_va[i]);
  REXLOG_INFO("[animprobe] watching{}", w);
  SetWatchpoints(host, g_watch_count);
}

inline void ReportWriters() {
  SetWatchpoints(nullptr, 0);
  HMODULE exe = GetModuleHandleW(nullptr);
  for (auto& h : g_hits) {
    const uint64_t rip = h.rip.load();
    if (!rip) continue;
    std::string watched;
    for (int i = 0; i < 4; ++i)
      if (h.slot_bits.load() & (1u << i)) watched += fmt::format(" {:08X}", g_watch_va[i]);
    REXLOG_INFO("[animprobe] writer ufc3.exe+0x{:X} n={} wrote{}", rip - uint64_t(exe), h.n.load(), watched);
  }
}

// Once per frame on the render loop.
inline void Frame(uint8_t* base) {
  if (!g_started) {
    g_started = true;
    g_start = std::chrono::steady_clock::now();
    const std::string spec = REXCVAR_GET(ufc3_anim_probe_at);
    size_t p = 0;
    while (p < spec.size()) {
      size_t q = spec.find(',', p);
      if (q == std::string::npos) q = spec.size();
      if (q > p) g_times.push_back(std::atof(spec.substr(p, q - p).c_str()));
      p = q + 1;
    }
  }
  if (g_times.empty()) return;
  g_base = base;
  switch (g_phase) {
    case 0: {
      if (g_next_time >= g_times.size()) return;
      const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - g_start).count();
      if (t < g_times[g_next_time]) return;
      ++g_next_time;
      REXLOG_INFO("[animprobe] probe at {:.1f} s", t);
      g_probe_index = int(g_next_time) - 1;
      Snapshot();
      g_phase = 1;
      return;
    }
    case 1:
      FirstDiff();
      g_phase = 2;
      g_frames = 0;
      return;
    case 2:
      Confirm();
      if (++g_frames >= kConfirmFrames) {
        Report();
        g_phase = g_watch_count ? 100 : 0;
        g_frames = 0;
      }
      return;
    case 100:
      if (++g_frames >= kWatchFrames) {
        ReportWriters();
        g_phase = 0;
      }
      return;
  }
}

}  // namespace ufc3_anim_probe
