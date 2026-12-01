// Layer 0: a small auto-reset event that one thread sets and another waits on, together with a second one - the
// renderer thread's idle wait for "queued work" or "the GPU finished the oldest pending query" (pm4_shadow.cpp,
// vulkan_backend.cpp). Windows: Win32 events (the same calls as before). COGBox-linux: eventfd + poll - before this
// the Linux build had no GPU completion event and polled the query answers every 1 ms (job 2204 measured 4.4 ms of
// query waits a frame that way).
#pragma once
#include <cstdint>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>
#endif

namespace xenos {

// nullptr when it can't be made (callers then fall back to their timed wait)
inline void* WaitEventCreate() {
#ifdef _WIN32
  return CreateEventW(nullptr, FALSE, FALSE, nullptr);
#else
  const int fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
  return fd < 0 ? nullptr : reinterpret_cast<void*>(intptr_t(fd) + 1);   // +1: fd 0 is not a null handle
#endif
}

inline void WaitEventSet(void* e) {
  if (!e) return;
#ifdef _WIN32
  SetEvent(static_cast<HANDLE>(e));
#else
  const uint64_t one = 1;
  [[maybe_unused]] ssize_t r = write(int(reinterpret_cast<intptr_t>(e) - 1), &one, sizeof(one));
#endif
}

inline void WaitEventClose(void* e) {
  if (!e) return;
#ifdef _WIN32
  CloseHandle(static_cast<HANDLE>(e));
#else
  close(int(reinterpret_cast<intptr_t>(e) - 1));
#endif
}

// Waits until a or b is set, or ms pass. The one that woke the wait is reset (auto-reset, as a Win32 event).
// Returns 0 for a, 1 for b, -1 on a timeout.
inline int WaitEventAny2(void* a, void* b, uint32_t ms) {
#ifdef _WIN32
  const HANDLE events[] = {static_cast<HANDLE>(a), static_cast<HANDLE>(b)};
  const DWORD r = WaitForMultipleObjects(2, events, FALSE, ms);
  return r == WAIT_OBJECT_0 ? 0 : r == WAIT_OBJECT_0 + 1 ? 1 : -1;
#else
  pollfd p[2] = {{int(reinterpret_cast<intptr_t>(a) - 1), POLLIN, 0}, {int(reinterpret_cast<intptr_t>(b) - 1), POLLIN, 0}};
  if (poll(p, 2, int(ms)) <= 0) return -1;
  for (int i = 0; i < 2; ++i) {
    if (p[i].revents & POLLIN) {
      uint64_t v;
      [[maybe_unused]] ssize_t r = read(p[i].fd, &v, sizeof(v));   // reset (non-blocking: never stalls)
      return i;
    }
  }
  return -1;
#endif
}

}  // namespace xenos
