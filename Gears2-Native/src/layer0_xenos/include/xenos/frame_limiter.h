// Shared precise frame-rate limiter (all four games). UE3's own limiter (GetMaxTickRate -> FEngineLoop's wait) sleeps in
// whole guest milliseconds, so a cap of N gave about N +- 2 (Gears 3: 62.1 at 62, Judgment: 162 at 165, 121-123 at 120).
// This one waits on the host clock until the next frame's deadline: a high-resolution waitable timer to ~1 ms before it,
// then a yield spin. The deadline moves by exactly 1/N s each call, so the average is N; after a slow frame (more than
// one period late) it restarts from now instead of catching up in a burst, so the rate never reads above N.
#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include <rex/cvar.h>
#include <rex/logging/macros.h>

// perf049: how long before the deadline the limiter stops sleeping and spins (frame_log.cpp; default 1000 = as 0.4.8).
REXCVAR_DECLARE(int32_t, gow2_frame_limiter_spin_us);
// 0.7.0: the screen's real refresh rate; caps near it (or a simple fraction / multiple of it) pace at it exactly
REXCVAR_DECLARE(double, gow2_frame_cap_exact_hz);
REXCVAR_DECLARE(bool, gow2_frame_present_paced);
// shadow_renderer.cpp: images the SDK presenter has put on screen so far (0 = none / no presenter)
uint64_t XenosHostPresentedCount();

namespace xenos {

class FrameLimiter {
 public:
  // Waits until the next frame's time for a limit of fps (<= 0: no wait, and the rhythm restarts). Returns how long it
  // waited, in ms (0 = the frame was already late: the game was slower than the limit) - GitHub #313's pace check.
  double Wait(double fps) {
    using clock = std::chrono::steady_clock;
    if (!(fps > 0.0)) { next_ = {}; return 0.0; }
    const double exact_hz = REXCVAR_GET(gow2_frame_cap_exact_hz);
    fps = SnapToRefresh(fps, exact_hz);
    // 0.7.0 present-paced mode (reviewer A's model: 0 repeats / 0 drops): with the cap at the screen's rate, the next
    // frame starts when the screen has taken the last one (the presenter's count moved) - the timer is only the upper
    // bound (1.5 periods), so a minimized window or a stalled present never holds the game.
    // review C: only at the screen's own rate (not 2x it: that would cap 120 to 60) and only while a presenter counts
    // (no presenter = count 0 = no wait at all = no cap)
    if (exact_hz > 0.0 && fps > exact_hz - 0.6 && fps < exact_hz + 0.6 && REXCVAR_GET(gow2_frame_present_paced) &&
        XenosHostPresentedCount() != 0)
      return WaitForPresent(fps);
    const auto period = std::chrono::duration_cast<clock::duration>(std::chrono::duration<double>(1.0 / fps));
    auto now = clock::now();
    if (fps != fps_ || next_.time_since_epoch().count() == 0 || now - next_ > period) next_ = now;  // first / changed / late
    fps_ = fps;
    double waited_ms = 0.0;
    if (now < next_) {
      // perf049: the yield spin before the deadline (1000 us in 0.4.8 = up to 1 ms of a core every frame). With the
      // high-resolution timer a shorter margin keeps the same pacing; without it (old Windows / Wine) keep 1000.
      const int32_t spin_us = std::clamp<int32_t>(REXCVAR_GET(gow2_frame_limiter_spin_us), 0, 4000);
      if (spin_us == 0) {
        // to-do list 25 Nov (handheld battery, opt-in): no spin at all - timed waits up to the deadline (a timed wait can
        // return early, so the deadline is checked again; at least 100 us a wait). The default (1000) is unchanged.
        for (auto cur = now; cur < next_; cur = clock::now())
          SleepFor((std::max)(clock::duration(next_ - cur), clock::duration(std::chrono::microseconds(100))));
      } else {
        const auto margin = std::chrono::microseconds(HighResTimer() ? spin_us : (std::max)(spin_us, int32_t(1000)));
        const auto coarse = next_ - now - margin;
        if (coarse > std::chrono::microseconds(500)) SleepFor(coarse);
        while (clock::now() < next_) std::this_thread::yield();
      }
      waited_ms = std::chrono::duration<double, std::milli>(clock::now() - now).count();
    }
    next_ += period;
    return waited_ms;
  }

  // 0.7.0 frame pacing: a cap within 0.6 fps of the screen's real rate hz (or of hz/4, hz/3, hz/2, 2*hz) is that rate
  // exactly - 60 on a 59.94 Hz screen runs at 59.94, so the game's frames line up with the screen's instead of drifting
  // through it (a repeated and a dropped frame in bursts). Anything else, or hz <= 0, is left as asked.
  static double SnapToRefresh(double fps, double hz) {
    if (!(hz > 0.0) || !(fps > 0.0)) return fps;
    for (const double m : {1.0, 0.5, 2.0, 1.0 / 3.0, 0.25}) {
      const double target = hz * m;
      if (fps > target - 0.6 && fps < target + 0.6) return target;
    }
    return fps;
  }

  double WaitForPresent(double fps) {
    using clock = std::chrono::steady_clock;
    const auto period = std::chrono::duration_cast<clock::duration>(std::chrono::duration<double>(1.0 / fps));
    const auto start = clock::now();
    const auto limit = start + period + period / 2;
    // review C: a lower bound too - with vsync off (or a repaint that presents again) the count moves at once and the
    // game would run uncapped; never start a frame sooner than 0.9 period after the last release
    const auto floor = next_.time_since_epoch().count() ? next_ - period / 10 : start;
    double waited_ms = 0.0;
    if (presented_seen_ != 0) {
      for (auto now = start; now < limit && (XenosHostPresentedCount() == presented_seen_ || now < floor); now = clock::now())
        SleepFor((std::min)(clock::duration(limit - now), clock::duration(std::chrono::microseconds(250))));
      waited_ms = std::chrono::duration<double, std::milli>(clock::now() - start).count();
    }
    presented_seen_ = XenosHostPresentedCount();
    next_ = clock::now() + period;   // the timer path picks up from here if the mode is switched off
    fps_ = fps;
    return waited_ms;
  }

  // The same high-resolution timed wait for other pacing threads (gpu_system.cpp's vblank thread).
  static void SleepPrecise(std::chrono::steady_clock::duration d) { SleepFor(d); }

 private:
#ifdef _WIN32
  // to-do list 25 Nov (maintenance): the thread's timer is closed when the thread ends (0.6.9 kept one handle per thread
  // that ever waited, for the rest of the process)
  struct Timer {
    HANDLE h = nullptr;
    bool high_res = false;
    Timer() {
      constexpr DWORD kAccess = TIMER_MODIFY_STATE | SYNCHRONIZE;
      h = CreateWaitableTimerExW(nullptr, nullptr, 0x00000002 /*CREATE_WAITABLE_TIMER_HIGH_RESOLUTION*/, kAccess);
      high_res = h != nullptr;
      if (!h) h = CreateWaitableTimerExW(nullptr, nullptr, 0, kAccess);
    }
    ~Timer() {
      if (h) CloseHandle(h);
    }
    Timer(const Timer&) = delete;
    Timer& operator=(const Timer&) = delete;
  };
  static Timer& ThreadTimer() {
    static thread_local Timer t;
    return t;
  }
  static bool HighResTimer() { return ThreadTimer().high_res; }
#else
  static bool HighResTimer() { return false; }
#endif
  static void SleepFor(std::chrono::steady_clock::duration d) {
    const auto deadline = std::chrono::steady_clock::now() + d;
#ifdef _WIN32
    const HANDLE timer = ThreadTimer().h;
    if (timer) {
      LARGE_INTEGER due;
      // relative, 100 ns units (at least 1: 0 would be an absolute time)
      due.QuadPart = -(std::max)(int64_t(1), int64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(d).count() / 100));
      // to-do list 25 Nov: a failed wait falls back to sleeping the rest (0.6.9 returned at once - no pacing that frame)
      if (SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE) && WaitForSingleObject(timer, INFINITE) == WAIT_OBJECT_0) return;
    }
#endif
    std::this_thread::sleep_until(deadline);
  }
  std::chrono::steady_clock::time_point next_{};
  double fps_ = 0.0;
  uint64_t presented_seen_ = 0;   // 0.7.0 present-paced mode: the presenter's count at the last release
};

// 0.6.3 (Discord, Gears 3 host: 60 -> 30, 144 -> 72 while a friend is in the match; unlimited not affected): UE3 asks
// GEngine->GetMaxTickRate twice per frame on a host with remote players - once from the engine loop (the frame wait) and
// once from UWorld::ServerTickClients, which runs only while NetDriver->ClientConnections is non-empty and uses the value
// only for the replication interval ("ServerTickTime": 0 -> DeltaSeconds, else 1/x). The exact limiters waited a full
// frame on every call, so a host waited twice per frame. The games now pass the guest return address of each call
// (the GetMaxTickRate override's ctx.lr) and skip the wait (and the per-frame ticks) for the ServerTickClients one.
// This counter logs each call site once, and - only when more than one site is in use - how many calls each made per
// window of engine-loop calls, so a report shows a second caller. Game thread only. Read-only.
class TickCallSites {
 public:
  // lr: the call's guest return address; main: it is an engine-loop call (the one that waits).
  void Note(const char* tag, uint32_t lr, bool main) {
    int i = 0;
    while (i < n_ && site_[i] != lr) ++i;
    if (i == n_) {
      if (n_ == kMax) return;  // more sites than kept: not counted (logged below once)
      site_[n_] = lr, count_[n_] = 0, main_[n_] = main, ++n_;
      REXLOG_INFO("{}: GetMaxTickRate called from 0x{:08X} ({})", tag, lr,
                  main ? "engine loop - the frame-rate limit waits here" : "UWorld::ServerTickClients (host with remote "
                  "players) - no wait, the limit is only reported");
      if (n_ == kMax) REXLOG_INFO("{}: {} GetMaxTickRate call sites seen - later new ones are not counted", tag, kMax);
    }
    ++count_[i];
    if (main && ++frames_ >= kWindow) {
      if (n_ > 1 && lines_ < 30) {
        ++lines_;
        std::string s;
        for (int k = 0; k < n_; ++k) s += std::string(k ? ", " : "") + Hex(site_[k]) + (main_[k] ? "=" : " (server)=") + std::to_string(count_[k]);
        REXLOG_INFO("{}: GetMaxTickRate calls in the last {} engine-loop calls: {}", tag, frames_, s);
      }
      frames_ = 0;
      for (int k = 0; k < n_; ++k) count_[k] = 0;
    }
  }

 private:
  static std::string Hex(uint32_t v) {
    char b[12];
    std::snprintf(b, sizeof b, "0x%08X", unsigned(v));
    return b;
  }
  static constexpr int kMax = 8;
  static constexpr uint32_t kWindow = 1800;  // 30 s at 60
  uint32_t site_[kMax] = {}, count_[kMax] = {};
  bool main_[kMax] = {};
  int n_ = 0, lines_ = 0;
  uint32_t frames_ = 0;
};

// GitHub #313 (Gears 2 and 3, a 120 limit "stops working" in split screen, vsync on or off; no log yet). In the
// recompiled code of both games (disc and TU6) nothing on the limiter's way depends on the number of local players:
// the engine loop asks GEngine->GetMaxTickRate every frame unless GIsBenchmarking / GUseFixedTimeStep (start-up flags),
// and GetMaxTickRate reaches our hook whenever its smoothing flag is set - written once, at start-up. So the report has
// to tell which of three things happens. Every 10 s one line: engine frames per second, game frames handed to the screen
// per second (swaps), the limit asked, and in how many frames the limiter had to wait (and for how long on average).
//  - engine frames above the limit: the limit is not applied (frames that did not reach the limiter are counted too);
//  - frames shown above engine frames: more than one picture per engine frame;
//  - engine frames below the limit with few waits: the game (CPU or GPU) is slower than the limit, nothing is broken.
// Lines while 2+ local players are in (at most 120), and one after each change in the number of players (so a report
// has the one-player rate beside it). Game thread only (the engine loop's GetMaxTickRate call). Read-only.
class PaceCheck {
 public:
  // waited_ms: the limiter's wait in this frame (0 = none needed; < 0 = the limiter did not run in this frame).
  // swaps: XenosSwapCount(). players(): local players now (-1 = unknown), called only when a window ends.
  template <class Players>
  void Tick(const char* tag, int32_t limit_asked, double waited_ms, uint64_t swaps, Players&& players) {
    using clock = std::chrono::steady_clock;
    const clock::time_point now = clock::now();
    if (start_.time_since_epoch().count() == 0) { start_ = now, swaps_ = swaps; return; }
    ++ticks_;
    if (waited_ms < 0.0) ++missed_;
    else if (waited_ms > 0.0) ++waits_, wait_ms_ += waited_ms;
    const double span = std::chrono::duration<double>(now - start_).count();
    if (span < 10.0) return;
    const int p = players();
    const bool changed = p != last_players_;
    last_players_ = p;
    if ((p >= 2 || changed) && lines_ < 120) {
      ++lines_;
      REXLOG_INFO("{}: pace, local players {}: engine frames {:.1f}/s, frames shown {:.1f}/s, limit asked {} ({}); the "
                  "limiter waited in {:.0f}% of frames (mean {:.2f} ms), did not run in {} of {}",
                  tag, p, double(ticks_) / span, double(swaps - swaps_) / span, limit_asked,
                  limit_asked > 0 ? "fps" : (limit_asked < 0 ? "none" : "the game's own"),
                  ticks_ ? 100.0 * double(waits_) / double(ticks_) : 0.0, waits_ ? wait_ms_ / double(waits_) : 0.0,
                  missed_, ticks_);
    }
    start_ = now, swaps_ = swaps, ticks_ = waits_ = missed_ = 0, wait_ms_ = 0.0;
  }

 private:
  std::chrono::steady_clock::time_point start_{};
  uint64_t swaps_ = 0, ticks_ = 0, waits_ = 0, missed_ = 0;
  double wait_ms_ = 0.0;
  int last_players_ = -2, lines_ = 0;
};

}  // namespace xenos
