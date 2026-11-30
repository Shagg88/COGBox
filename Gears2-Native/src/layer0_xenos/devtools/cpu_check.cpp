// Layer 0 (game-free), patch 0134: a plain-English message instead of a silent crash on a CPU too old for the build.
// When GN_CPU_ARCH is x86-64-v3 the recompiled code uses AVX2 / FMA / BMI2 (x86-64-v2: SSE3 / SSSE3 / SSE4.1 / SSE4.2 /
// POPCNT / CMPXCHG16B, the 0.7.0 default), and an older CPU (or a VM that hides those features) dies with 0xC000001D,
// "illegal instruction", before anything is logged. This file is always compiled for the
// plain x86-64 baseline (CMakeLists sets that per file), and its check runs among the compiler's own start-up work
// (init_seg(compiler)), before our other start-up code. It only reads the CPU's feature bits; nothing is changed.
// GN_CPU_LEVEL is the level the build asked for; with the baseline (empty) the check does nothing.
#if !defined(_M_ARM64) && defined(_WIN32)  // Linux port: build flags are ours, no MessageBox check

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <intrin.h>

#include <cstring>

#ifndef GN_CPU_LEVEL
#define GN_CPU_LEVEL ""
#endif

// The launcher looks for this text in the exe to know which CPU level it was built for (patch 0134).
extern "C" __declspec(dllexport) const char gn_cpu_level_marker[] = "gn_cpu_level=" GN_CPU_LEVEL;

namespace {

// xgetbv is only reached once the CPU says OSXSAVE is on; the target attribute lets the baseline build use it.
#if defined(__clang__)
__attribute__((target("xsave")))
#endif
bool HasV3() {
  int r[4] = {};
  __cpuid(r, 0);
  const int max_leaf = r[0];
  if (max_leaf < 7) return false;
  __cpuid(r, 1);
  const unsigned ecx1 = static_cast<unsigned>(r[2]);
  const bool fma = ecx1 & (1u << 12), movbe = ecx1 & (1u << 22), osxsave = ecx1 & (1u << 27),
             avx = ecx1 & (1u << 28), f16c = ecx1 & (1u << 29);
  if (!(fma && movbe && osxsave && avx && f16c)) return false;
  // The OS must save the AVX registers on a task switch (XCR0 bits 1 and 2), or AVX code faults anyway.
  if ((_xgetbv(0) & 0x6) != 0x6) return false;
  __cpuidex(r, 7, 0);
  const unsigned ebx7 = static_cast<unsigned>(r[1]);
  const bool bmi1 = ebx7 & (1u << 3), avx2 = ebx7 & (1u << 5), bmi2 = ebx7 & (1u << 8);
  __cpuid(r, static_cast<int>(0x80000001u));
  const bool lzcnt = static_cast<unsigned>(r[2]) & (1u << 5);
  return bmi1 && avx2 && bmi2 && lzcnt;
}

bool HasV2() {
  int r[4] = {};
  __cpuid(r, 0);
  if (r[0] < 1) return false;
  __cpuid(r, 1);
  const unsigned ecx1 = static_cast<unsigned>(r[2]);
  const bool sse3 = ecx1 & (1u << 0), ssse3 = ecx1 & (1u << 9), cx16 = ecx1 & (1u << 13), sse41 = ecx1 & (1u << 19),
             sse42 = ecx1 & (1u << 20), popcnt = ecx1 & (1u << 23);
  __cpuid(r, static_cast<int>(0x80000000u));
  bool lahf = false;
  if (static_cast<unsigned>(r[0]) >= 0x80000001u) {
    __cpuid(r, static_cast<int>(0x80000001u));
    lahf = static_cast<unsigned>(r[2]) & 1u;
  }
  return sse3 && ssse3 && cx16 && sse41 && sse42 && popcnt && lahf;
}

struct CpuCheck {
  CpuCheck() {
    const bool v3 = std::strcmp(GN_CPU_LEVEL, "x86-64-v3") == 0 || std::strcmp(GN_CPU_LEVEL, "x86-64-v4") == 0;
    const bool v2 = std::strcmp(GN_CPU_LEVEL, "x86-64-v2") == 0;
    if (!v3 && !v2) return;
    if (v3 ? HasV3() : HasV2()) return;
    MessageBoxW(nullptr,
                v3 ? L"This build needs a CPU with AVX2 (Intel Haswell / AMD Excavator or Ryzen, about 2013 and newer).\r\n\r\n"
                     L"This CPU does not report AVX2, FMA and BMI2, so the game would crash at once. If this is a virtual "
                     L"machine, turn on passing the host CPU's features through to it."
                   : L"This build needs a CPU with SSE4.2 (Intel Core i 1st generation / AMD Bulldozer, about 2009 and newer).\r\n\r\n"
                     L"This CPU does not report SSE4.2 and POPCNT, so the game would crash at once. If this is a virtual "
                     L"machine, turn on passing the host CPU's features through to it.",
                L"CPU too old for this build", MB_OK | MB_ICONERROR);
    ExitProcess(0xC000001Du);  // the same code an illegal instruction gives, so the launcher's message matches
  }
};

#pragma warning(push)
#pragma warning(disable : 4073)  // "initializers put in library initialization area" - wanted: it runs first
#pragma init_seg(compiler)
const CpuCheck g_cpu_check;
#pragma warning(pop)

}  // namespace

#endif
