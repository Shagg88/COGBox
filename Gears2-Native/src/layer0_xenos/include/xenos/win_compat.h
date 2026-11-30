// COGBox Linux port: the few small Win32 APIs the game code uses, on POSIX. Included instead of <windows.h> when
// !_WIN32. Only what the sources need; anything bigger (minidumps, the registry, DLL loading) is #ifdef'd at its site.
#pragma once
#if !defined(_WIN32)

#include <cerrno>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>

#include <linux/futex.h>
#include <sched.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#ifndef WINAPI
#define WINAPI
#endif
#ifndef INFINITE
#define INFINITE 0xFFFFFFFFu
#endif

using BOOL = int;
using DWORD = uint32_t;
using LONG = int32_t;
using LONGLONG = int64_t;
using ULONGLONG = uint64_t;
using SIZE_T = size_t;

union LARGE_INTEGER {
  struct { DWORD LowPart; LONG HighPart; };
  LONGLONG QuadPart;
};

// Nanosecond counter (CLOCK_MONOTONIC), as the high-resolution performance counter.
inline BOOL QueryPerformanceFrequency(LARGE_INTEGER* f) { f->QuadPart = 1000000000LL; return 1; }
inline BOOL QueryPerformanceCounter(LARGE_INTEGER* c) {
  timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  c->QuadPart = LONGLONG(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
  return 1;
}
inline ULONGLONG GetTickCount64() {
  timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ULONGLONG(ts.tv_sec) * 1000ULL + ULONGLONG(ts.tv_nsec) / 1000000ULL;
}

inline BOOL SwitchToThread() { return sched_yield() == 0; }
inline void Sleep(DWORD ms) { usleep(useconds_t(ms) * 1000); }
inline DWORD GetCurrentThreadId() { return DWORD(syscall(SYS_gettid)); }
inline DWORD GetCurrentProcessId() { return DWORD(getpid()); }

inline uint16_t _byteswap_ushort(uint16_t v) { return __builtin_bswap16(v); }
inline uint32_t _byteswap_ulong(uint32_t v) { return __builtin_bswap32(v); }
inline uint64_t _byteswap_uint64(uint64_t v) { return __builtin_bswap64(v); }

// WaitOnAddress / WakeByAddress* on a futex. Like Windows, the wait returns when *address differs from *compare
// (or on a spurious wake); sizes 1, 2 and 8 fall back to a short sleep-poll since a futex is 32-bit.
inline BOOL WaitOnAddress(volatile void* address, void* compare, SIZE_T size, DWORD ms) {
  timespec ts, *tp = nullptr;
  if (ms != INFINITE) {
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = long(ms % 1000) * 1000000L;
    tp = &ts;
  }
  if (size == 4) {
    uint32_t expected;
    std::memcpy(&expected, compare, 4);
    const long r = syscall(SYS_futex, const_cast<void*>(address), FUTEX_WAIT_PRIVATE, expected, tp, nullptr, 0);
    if (r == -1 && errno == ETIMEDOUT) { errno = 0; return 0; }
    return 1;
  }
  if (std::memcmp(const_cast<const void*>(address), compare, size) != 0) return 1;
  usleep(ms == 0 ? 0 : 200);
  return std::memcmp(const_cast<const void*>(address), compare, size) != 0 || ms == INFINITE;
}
inline void WakeByAddressAll(void* address) {
  syscall(SYS_futex, address, FUTEX_WAKE_PRIVATE, INT_MAX, nullptr, nullptr, 0);
}
inline void WakeByAddressSingle(void* address) {
  syscall(SYS_futex, address, FUTEX_WAKE_PRIVATE, 1, nullptr, nullptr, 0);
}

// MSVC CRT time helpers.
inline int localtime_s(std::tm* out, const std::time_t* t) { return localtime_r(t, out) ? 0 : errno; }
inline int gmtime_s(std::tm* out, const std::time_t* t) { return gmtime_r(t, out) ? 0 : errno; }
inline std::time_t _mkgmtime(std::tm* tm) { return timegm(tm); }

// Wide-path fopen: Linux paths are UTF-8 bytes.
inline FILE* _wfopen(const wchar_t* path, const wchar_t* mode) {
  auto narrow = [](const wchar_t* w) {
    std::string s;
    for (; *w; ++w) {  // UTF-32 -> UTF-8
      const uint32_t c = uint32_t(*w);
      if (c < 0x80) s += char(c);
      else if (c < 0x800) { s += char(0xC0 | (c >> 6)); s += char(0x80 | (c & 0x3F)); }
      else if (c < 0x10000) { s += char(0xE0 | (c >> 12)); s += char(0x80 | ((c >> 6) & 0x3F)); s += char(0x80 | (c & 0x3F)); }
      else { s += char(0xF0 | (c >> 18)); s += char(0x80 | ((c >> 12) & 0x3F)); s += char(0x80 | ((c >> 6) & 0x3F)); s += char(0x80 | (c & 0x3F)); }
    }
    return s;
  };
  return std::fopen(narrow(path).c_str(), narrow(mode).c_str());
}

#endif  // !_WIN32
