// ufc3 - career hot trace (--ufc3_career_hot_trace), a diagnostic.
//
// Counts the calls of every guest function in the career code range (career_hot_trace_calls.h, written by
// tools/gen_career_hot_trace.py) and logs, once a second, the total and the 30 most-called functions of that
// second. Made to find what the game runs while it sits on the loading screen after a career fight.

#pragma once

#include <algorithm>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

#include <rex/cvar.h>
#include <rex/logging.h>

REXCVAR_DEFINE_BOOL(ufc3_career_hot_trace, false, "ufc3",
                    "Diagnostic: log the most-called career functions once a second");

#include "career_hot_trace_calls.h"

namespace ufc3_career_hot {

inline void Dumper() {
  std::vector<std::pair<uint32_t, int>> v;
  v.reserve(kCount);
  for (int64_t s = 0;; ++s) {
    std::this_thread::sleep_for(std::chrono::seconds(1));
    if (!REXCVAR_GET(ufc3_career_hot_trace)) continue;
    v.clear();
    uint64_t total = 0;
    for (int i = 0; i < kCount; ++i) {
      const uint32_t c = g_calls[i].exchange(0, std::memory_order_relaxed);
      if (c) {
        v.emplace_back(c, i);
        total += c;
      }
    }
    std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.first > b.first; });
    std::string line;
    for (size_t k = 0; k < v.size() && k < 30; ++k) line += fmt::format(" {:08X}:{}", kAddr[v[k].second], v[k].first);
    REXLOG_INFO("[hot] s={} total={} funcs={}{}", s, total, v.size(), line);
  }
}

inline const bool g_started = [] {
  std::thread(Dumper).detach();
  return true;
}();

}  // namespace ufc3_career_hot
