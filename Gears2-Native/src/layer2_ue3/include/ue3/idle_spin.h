// Layer 2 (UE3, shared by Gears 2 / 3 / Judgment): the idle work-queue thread's wait (review B, 29 Nov).
// 0.7.0 turned that thread's Sleep(0) into Sleep(1) whenever its queue was empty: a core saved, but new work then waits
// up to a timer tick for the thread to wake (b2399a, Gears 2 warm: 5.30 / 5.34 ms with it, 5.17 ms without). This keeps
// both: the loop goes on yielding (the game's own Sleep(0)) for the first spin_us microseconds after it last had work,
// and only then sleeps 1 ms per look. "Had work" = the loop did not come straight back to its Sleep call (more than
// kWorkGapUs between one call's return and the next call). spin_us 0 = sleep at once, as 0.7.0.
#pragma once

#include <chrono>
#include <cstdint>

namespace ue3::idle_spin {

struct State {
  int64_t streak_start_us = 0;  // when this idle streak began
  int64_t last_exit_us = 0;     // when the previous idle call returned
};

inline int64_t NowUs() {
  return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

constexpr int64_t kWorkGapUs = 20;

// Called at the idle site before the game's Sleep: true = sleep 1 ms now, false = yield (the game's Sleep(0)).
inline bool ShouldSleep(State& s, int64_t now_us, int64_t spin_us) {
  if (spin_us <= 0) return true;
  if (s.last_exit_us == 0 || now_us - s.last_exit_us > kWorkGapUs) s.streak_start_us = now_us;  // work was done since
  return now_us - s.streak_start_us >= spin_us;
}
inline void NoteExit(State& s, int64_t now_us) { s.last_exit_us = now_us; }

}  // namespace ue3::idle_spin
