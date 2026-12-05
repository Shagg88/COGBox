// Layer 0: the tick source of the renderer's and the observer hub's CPU timers (part timers, frame steps, the frame
// log's renderer busy time). Windows: the time-stamp counter, as before.
// COGBox-linux: the time-stamp counter only when the kernel keeps it as its clock source. On a machine whose cores'
// counters are out of step (firmware bug: "TSC warp between CPUs ... Marking TSC unstable", clock source hpet or
// acpi_pm) a timer whose thread moved to another core between its two reads got a delta of up to seconds, or one that
// went below zero and wrapped: the frame log showed "renderer own CPU 683431112826 ms" (a laptop with a 1.4 s warp).
// There the ticks are CLOCK_MONOTONIC nanoseconds instead; every caller converts ticks with a ratio measured against
// steady_clock / QueryPerformanceCounter at start, so the units follow on their own.
#pragma once

#include <cstdint>

#ifdef _WIN32
#include <intrin.h>
#else
#include <x86intrin.h>
#include <cstdio>
#include <cstring>
#include <ctime>
#endif

namespace tsc_clock {

#ifndef _WIN32
// true when the kernel's current clock source is the TSC (it drops it when the cores' counters disagree)
inline bool IsReliable() {
  static const bool reliable = [] {
    char name[32] = {};
    if (FILE* f = std::fopen("/sys/devices/system/clocksource/clocksource0/current_clocksource", "r")) {
      const bool read = std::fgets(name, sizeof(name), f) != nullptr;
      std::fclose(f);
      if (read) return std::strncmp(name, "tsc", 3) == 0 && (name[3] == '\n' || name[3] == '\0');
    }
    return true;  // not readable (container, sandbox): keep the counter, as on Windows
  }();
  return reliable;
}
#endif

inline uint64_t Now() {
#ifdef _WIN32
  return __rdtsc();
#else
  if (IsReliable()) return __rdtsc();
  timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return uint64_t(ts.tv_sec) * 1000000000ull + uint64_t(ts.tv_nsec);
#endif
}

}  // namespace tsc_clock
