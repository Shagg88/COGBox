// Layer 0: the calling thread's priority with Win32's levels (THREAD_PRIORITY_LOWEST -2 ... HIGHEST 2), on every
// platform. Windows: SetThreadPriority. COGBox-linux: the thread's nice value (setpriority on its tid; on Linux nice is
// per thread, and threads of one process share an autogroup, so it ranks them against each other):
//   lowest +10, below normal +5, normal 0, above normal -3, highest -5.
// Before this every SetThreadPriority in the renderer was Windows-only: the render thread was not raised and the
// background shader work (SPIR-V backlog, pre-translation, pack reading) was not lowered, so in play it competed with
// the game's threads as equals (job 1748a measured frames of 23-37 ms against 13-19 ms that way on Windows).
// An unprivileged Linux thread may raise its priority again (or above normal) only within RLIMIT_NICE (0 on some
// distributions, 30+ on Arch/CachyOS/Void): CanRestoreNormal() tells callers that lower a thread temporarily whether
// they can bring it back; a raise the limit refuses leaves the thread as it is.
#pragma once

// Linux only: the Windows code keeps its own SetThreadPriority calls (and some files avoid windows.h on purpose).
#ifndef _WIN32
#include <cerrno>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace xenos {

inline int ProcessBaseNice();

// true when a thread lowered by SetCurrentThreadPriority can be put back to normal: the game's nice value n needs
// RLIMIT_NICE >= 20 - n
inline bool CanRestoreNormal() {
  static const bool ok = [] {
    rlimit r{};
    return getrlimit(RLIMIT_NICE, &r) == 0 &&
           (r.rlim_cur == RLIM_INFINITY || int(r.rlim_cur) >= 20 - ProcessBaseNice());
  }();
  return ok;
}

// The game's own nice value (its main thread's), read once: the levels are offsets from it. A system that starts games
// at another nice (CachyOS' ananicy-cpp: -4) keeps that for "normal"; an absolute 0 would have put "normal" BELOW the
// rest of the game there.
inline int ProcessBaseNice() {
  static const int base = [] {
    errno = 0;
    const int n = getpriority(PRIO_PROCESS, static_cast<id_t>(getpid()));
    return errno ? 0 : n;
  }();
  return base;
}

// win_level: THREAD_PRIORITY_LOWEST (-2) .. THREAD_PRIORITY_HIGHEST (2). Returns false if the system refused it.
inline bool SetCurrentThreadPriority(int win_level) {
  const int offset = win_level <= -2 ? 10 : win_level == -1 ? 5 : win_level == 0 ? 0 : win_level == 1 ? -3 : -5;
  int nice = ProcessBaseNice() + offset;
  nice = nice < -20 ? -20 : nice > 19 ? 19 : nice;
  return setpriority(PRIO_PROCESS, static_cast<id_t>(syscall(SYS_gettid)), nice) == 0;
}

}  // namespace xenos
#endif
