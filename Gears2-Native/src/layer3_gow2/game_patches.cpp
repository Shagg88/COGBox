// Layer 3 (Gears of War 2): the few xenia-canary game patches worth keeping (D28, notes/40), as switches. Source:
// xenia-canary/game-patches "4D53082D - Gears of War 2" (authors credited there: boma; Sowa_95, boma). Each site was
// disassembled from our image dump first; the manifest hooks reproduce the patched instruction's effect:
//  - --gow2_patch_aniso16: 0x8280E7FC `lwz r5,0x198(r30)` (the anisotropy setting) -> after it, r5 = 16.
//  - --gow2_patch_skip_coalesced_check: 0x82AA8904 `li r3,1` -> after it, r3 = 0; and 0x827F9148 (function entry,
//    `mflr r12`) returns at once - lets edited Coalesced (engine .ini) files load without the dirty-disc error.
//  - --gow2_patch_show_fps: sets the two engine flags at 0x83123468 / 0x83123470 (FPS and frame time) to 1 at load.
//  - --gow2_patch_texture_pool_mb (Canary "Texture Streaming Fix" part 1, boma; Canary uses 196): 0x8280D534
//    `lwz r4,80(r1)` in the pool setup 8280D4C8 reads the ini PoolSize in MB (140 on the disc: the pool is 140 MB,
//    0x8C00000) -> after it, r4 = the switch's value. 0 = the game's own value.
//  - --gow2_patch_texture_stats_off (part 2): RHIGetTextureMemoryStats 8280DDC8 (a leaf: writes the pool's allocated and
//    available bytes, returns 1) returns 0 at its first instruction, so the streamer never scales its budget down
//    ("FudgeFactor" stays 1.0).
//  - --gow2_ultrawide (Stage 7.5, notes/57; Canary "21:9 Ultrawide Aspect Ratio Support", authors boma and
//    TudorHorse): the game draws a 21:9 picture. Five sites, as the patch:
//      0x8252D73C `lfs f0,1032(r7)` (the field-of-view factor) -> after it, f0 = 0.0106355;
//      0x8252D608 `beq cr6,0x8252D69C` -> always taken (ConstrainAspectRatio off);
//      0x82806B10 `li r11,720` (the scene buffer height after the video-mode query) -> after it, r11 = 550;
//      0x826E3728 `bctrl` (the UI scene viewport's height getter) -> after it, r3 = 564 (the patch replaces the call);
//      the .rdata float at 0x821D0B28 (the widescreen aspect used at 0x82806B04) -> 2.33333, written at load.
//    The game's front buffer becomes 1280x550 itself (job 200), so the switch also has the window show it at that shape
//    (--gow2_present_frame_aspect): it fills a 21:9 window and is letterboxed in others.
//  Why (notes/51, jobs 150-152): when a texture allocation fails, the pool defragmenter 8280D848 (from the allocator
//  8280DB18) protects the whole pool writable and moves textures; in ch18 it runs ~1 s into the chapter title and the
//  title's font comes out as garbage. --gow2_log_texture_defrag logs every defrag (entry of 8280D848) with the swap.
// All off by default except the two texture streaming switches (on since job 154: job 153 passed - notes/51 section 12). The Black Shading Fix lives in untiled.cpp (on by default). The other patches in that file are
// emulator workarounds or cheap hacks and are deliberately not ported (D28).
#include <rex/cvar.h>
#include <rex/filesystem.h>   // rex::path_to_utf8 (#90 log)
#include <rex/filesystem/vfs.h>
#include <rex/logging/macros.h>
#include <rex/memory/utils.h>  // Linux port: rex::memory::Protect (VirtualProtect / mprotect)
#include <rex/ppc/context.h>
#include <rex/runtime.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>
#include <xenos/dev_tools.h>
#include <xenos/frame_limiter.h>

#include "gow2_addresses.h"
#include <ue3/tick_log.h>  // --gow2_tick_log (shared with Gears 3 / Judgment)
#include <ue3/aspect.h>  // the ultrawide shape maths (shared)
#include <ue3/menu_fps.h>  // GitHub #101 front-end cap (layer 2, shared with Judgment)
#include <ue3/idle_spin.h>  // review B: the idle work-queue thread's wait
#include <ue3/native_viewport.h>  // 0.6.6 true 1080p menus
#include <ue3/split_layout.h>  // GitHub #420
#include <ue3/canvas_tile_clip.h>  // GitHub #420: the Longshot overlay side by side
#include <ue3/objects.h>  // GitHub #313 pace check: ue3::obj::Read32 (safe guest reads; no table lookup)
#include "mouse_look.h"  // GitHub #52: CogMouseLookNoteFov

#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>
#include <immintrin.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <xenos/win_compat.h>
#endif

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <string_view>
#include <algorithm>
#include <cmath>

REXCVAR_DEFINE_BOOL(gow2_patch_aniso16, false, "Gears2", "Force 16x anisotropic filtering (community patch, boma)");
// Performance option (Shagg 22 Nov; idea from boma's Canary "Smart Shadow Cuts", made our own way): UE3's per-view
// shadow pass (sub_8273C770) collects the lights that cast dynamic shadows into a list; each one costs game-thread time
// (its own shadow view, culling, draws) and GPU time (its shadow map). 0x8273C920 `mr r31,r22` (r31 = this light's slot,
// r22 = the count): with a cap N, a light past the N-th takes the last slot instead (the count stays N), so at most N
// shadows are made a view. The game's own grow-the-list check after it is untouched. boma's value: 12.
REXCVAR_DEFINE_INT32(gow2_shadow_cap, 0, "Gears2",
                     "Most dynamic shadows per view (0 = the game's own, no limit; 12 = Canary's Smart Shadow Cuts). "
                     "Fewer shadows = less game-thread and GPU work; some lights lose their shadow");
// 0x82748038 / 0x827485BC `lwz r11,560(...)` (sub_82747DA8 / sub_82748540): the default value of a per-light shadow
// setting, read when the light has no override of its own; boma's patch makes it 400. Capped here (never raised).
REXCVAR_DEFINE_INT32(gow2_shadow_value_cap, 0, "Gears2",
                     "Cap for the per-light shadow default read at 0x82748038 / 0x827485BC (0 = off; 400 = Smart Shadow Cuts)");
REXCVAR_DEFINE_INT32(gow2_patch_query_poll_yield, 0, "Gears2",
                     "The render thread's GPU query poll: 0 as the title (spins), 1 pause per poll, 2 yield per poll "
                     "(job 178), 3 sleep until our GPU side writes guest memory after 64 quick polls (as gow2_patch_gpu_wait)");
REXCVAR_DEFINE_INT32(gow2_patch_gpu_wait, 1, "Gears2",
                     "Jobs 225/227 (notes/60), default on since job 227: the XDK's wait-for-the-GPU step (sub_82977688) - 0 as the title (its delay "
                     "loop is empty here, so it spins), 1 sleep until our GPU side writes a fence / the read pointer "
                     "(after a short spin; 1 ms safety timeout)");
REXCVAR_DEFINE_INT32(gow2_patch_query_wait, 2, "Gears2",
                     "Jobs 231/232 (notes/60): sub_82807588 (UE3's block-until-a-query-has-its-answer) polls ONE query in "
                     "a loop; 1 = after 32 quick polls each retry sleeps until our GPU side writes guest memory (1 ms max); "
                     "2 (default) = as 1 when the frame rate is capped (vsync on or --gow2_max_fps not -1), else off; 0 = off");
REXCVAR_DEFINE_INT32(gow2_patch_query_buffered, 0, "Gears2",
                     "Speed study (Gears 2 TU6, opt-in): UE3's occlusion test (sub_82730F70) no longer waits for a query "
                     "answer that is not back yet - the query stays pending for the next frame (its answer is read then) "
                     "and this frame the object is 1 = drawn (never wrongly hidden), 2 = as it was last decided "
                     "(PC UE3's lag; may show an uncovered object a frame late); 0 = the game's own wait");
// GitHub #392 / PR #393 (Shagg 19 Nov: "a behind the scenes option rather than something to select in the launcher"):
// on by default, so an edited Coalesced loads with no launcher setting; =false brings the game's own check back.
REXCVAR_DEFINE_BOOL(gow2_patch_skip_coalesced_check, true, "Gears2",
                    "Skip the Coalesced (engine .ini) hash check so edited files load (community patch, Sowa_95/boma); "
                    "on by default (GitHub #392), false = the game's own check");
REXCVAR_DEFINE_BOOL(gow2_patch_show_fps, false, "Gears2", "Turn on the engine's FPS and frame-time display (community patch, Sowa_95)");
REXCVAR_DEFINE_INT32(gow2_patch_texture_pool_mb, 196, "Gears2",
                     "Texture pool size in MB (0 = the game's 140; default 196 as Canary's Texture Streaming Fix, boma)");
REXCVAR_DEFINE_BOOL(gow2_patch_texture_stats_off, true, "Gears2",
                    "Texture streaming never scales its budget down for a full pool (Canary Texture Streaming Fix, boma)");
// 0.7.3 (GitHub #519 / #522 / #527, Discord RTX 3050 on 0.7.2): read of guest 0x20 on a loading thread in the
// texture pool flag setter 82816250 (TU6) when it is handed a null object
REXCVAR_DEFINE_BOOL(gow2_guard_null_pool_flag, true, "Gears2",
                    "Skip a texture pool fill when the game's pool slot holds no object (it would lock and read guest 0x20 "
                    "and crash during a level load; GitHub #519)");
REXCVAR_DEFINE_BOOL(gow2_mute_unfocused, false, "Gears2",
                    "Patch 0130: mute the sound while another window is in front (sets audio_mute; a player's own "
                    "--audio_mute=true is left alone)");
REXCVAR_DEFINE_BOOL(gow2_log_texture_defrag, false, "Gears2", "Log each texture pool defragmentation (8280D848) with the swap");
REXCVAR_DEFINE_BOOL(gow2_ultrawide, false, "Gears2",
                    "Stage 7.5: 21:9 ultrawide (Canary patch by boma and TudorHorse): a 1280x550 picture (x the "
                    "resolution scale) with a wider view; fills a 21:9 window or monitor, letterboxed in others");
REXCVAR_DEFINE_INT32(gow2_max_fps, 0, "Gears2",
                     "Stage 7.4: the engine's frame-rate limit (UE3 MaxSmoothedFrameRate, 62 in the game's GearEngine.ini): "
                     "0 = the game's, N = N fps, -1 = none. Above 30 also needs --gow2_gpu_vsync=false (the game asks for "
                     "every second vertical blank)");
// GitHub #101 (Gears 3's --gow3_menu_fps, 23 Nov parity pass): the title screen and its menus ran at the player's
// limit - with none, hundreds of fps on a still menu. While GearStart.xxx is the last level package the game opened
// (layer 2 ue3/menu_fps.h, the file-open signal only) the limit is held at this. Gears 2 does not open GearStart.xxx
// again when a level returns to the main menu (main_menu_exit.cpp), so that menu keeps the player's limit: the menu
// label signal Exit Game uses is not taken here, since a pause screen may look it up too and would cap gameplay.
REXCVAR_DEFINE_INT32(gow2_menu_fps, 60, "Gears2",
                     "GitHub #101: the engine's frame-rate limit on the title screen and its menus (0 = the player's)");
// Gears 3's GitHub #55 #68 #79 #80 #120 (23 Nov parity pass): with no limit (--gow2_max_fps=-1) only the presents pace
// the engine loop, so where nothing is presented (checkpoint saves, streaming) it can tick at sub-millisecond rates.
REXCVAR_DEFINE_INT32(gow2_tick_floor_fps, 0, "Gears2",
                     "With no frame-rate limit: the engine still ticks at most N times a second (no sub-millisecond ticks "
                     "while nothing is presented, e.g. checkpoint saves). 0 = off");
// --gow2_tick_log (Gears 3 / Judgment's, 23 Nov parity pass; layer 2 ue3/tick_log.h): the engine tick's rhythm every N
// ticks, read-only, from the engine loop's GetMaxTickRate call (the hook below; not ServerTickClients' second call).
REXCVAR_DEFINE_INT32(gow2_tick_log, 600, "Gears2",
                     "Log the engine's tick rhythm every N ticks (median / p95 / max, slow ticks and their spacing). "
                     "0 = off");
void Gow2InstallMenuCap() { ue3::InstallMenuFpsCap("gow2_menu_fps", REXCVAR_GET(gow2_menu_fps)); }

// Review 049: the in-game menu's live frame cap (an atomic from the UI thread), else the start-up cvar.
static int32_t Gow2MaxFps() {
  int32_t v = 0;
  return XenosLiveMaxFps(&v) ? v : REXCVAR_GET(gow2_max_fps);
}

// --gow2_memory_log_seconds (patch 0087; Gears 3's job 113 gauge, Gow3StartMemoryGauge, game-free - Gears 3 mail
// 23 Oct 21:24): the SDK gives the title 512 MB of "physical" memory (everything the GPU reads: textures, the texture
// pool, vertex buffers); "virtual" allocations are separate host memory and do not count against it. Logs both and the
// lowest free physical memory seen, so the texture pool (196 MB) can be sized from a measurement. Starts with the pool.
REXCVAR_DEFINE_INT32(gow2_memory_log_seconds, 0,  // off for players (outside review: the gauge thread could
                     // read the kernel during shutdown); 10 is the old diagnostic value
                      "Gears2",
                     "Log the game's memory use every N seconds (physical = the 512 MB the GPU sees; virtual = the "
                     "game's other memory; lowest free physical so far). 0 = off");
static void Gow2StartMemoryGauge() {
  const int32_t secs = REXCVAR_GET(gow2_memory_log_seconds);
  if (secs <= 0) return;
  std::thread([secs] {
    uint32_t lowest_free_mb = 0xFFFFFFFFu;
    for (;;) {
      std::this_thread::sleep_for(std::chrono::seconds(secs));
      auto* ks = REX_KERNEL_STATE();
      auto* mem = ks ? ks->memory() : nullptr;
      if (!mem) continue;
      const rex::memory::BaseHeap* phys = mem->GetPhysicalHeap();
      const rex::memory::BaseHeap* v4k = mem->LookupHeap(0x10000000u);
      const rex::memory::BaseHeap* v64k = mem->LookupHeap(0x50000000u);
      if (!phys || !v4k || !v64k) continue;
      auto used_mb = [](const rex::memory::BaseHeap* h) {
        return uint32_t((uint64_t(h->reserved_page_count()) * h->page_size()) >> 20);
      };
      const uint32_t total_mb = uint32_t((uint64_t(phys->total_page_count()) * phys->page_size()) >> 20);
      const uint32_t phys_used = used_mb(phys);
      const uint32_t free_mb = total_mb > phys_used ? total_mb - phys_used : 0;
      if (free_mb < lowest_free_mb) lowest_free_mb = free_mb;
      REXLOG_INFO("gow2_memory: physical {} of {} MB used, {} MB free (lowest {} MB) | virtual 4K {} MB, 64K {} MB",
                  phys_used, total_mb, free_mb, lowest_free_mb, used_mb(v4k), used_mb(v64k));
    }
  }).detach();
}

void Gow2PatchTexturePoolSize(PPCRegister& r4) {
  static std::atomic<bool> gauge{false};
  if (!gauge.exchange(true)) Gow2StartMemoryGauge();  // patch 0087
  const int32_t mb = REXCVAR_GET(gow2_patch_texture_pool_mb);
  REXLOG_INFO("gow2_patch_texture_pool_mb: texture pool {} MB (game's value {} MB)", mb > 0 ? uint32_t(mb) : r4.u32, r4.u32);
  if (mb > 0) r4.u64 = uint32_t(std::min<int32_t>(mb, 256));   // 0.6.9 (Shagg): at most 256 MB (#458)
}

bool Gow2PatchTextureStatsOff(PPCRegister& r3) {
  if (!REXCVAR_GET(gow2_patch_texture_stats_off)) return false;
  static bool logged = false;
  if (!logged) { logged = true; REXLOG_INFO("gow2_patch_texture_stats_off: RHIGetTextureMemoryStats returns FALSE"); }
  r3.u64 = 0;
  return true;  // return_on_true: return before the function's first instruction
}


void Gow2NoteTextureDefrag() {
  if (!REXCVAR_GET(gow2_log_texture_defrag)) return;
  static std::atomic<uint32_t> n{0};
  const uint32_t i = n.fetch_add(1, std::memory_order_relaxed) + 1;
  if (i <= 200) REXLOG_INFO("gow2_texture_defrag: defrag #{} at swap {}", i, XenosSwapCount());
}

// Job 225: one step of a wait for the GPU. Steps less than 200 us apart belong to the same wait; its first 64 steps
// only pause (short waits stay fast), later ones sleep until our GPU side writes guest memory (a fence, the read
// pointer, a query report - XenosNotifyGuestWrite) or 1 ms.
struct Gow2WaitStreak {
  uint64_t last_qpc = 0;
  uint32_t count = 0;
  uint32_t write_seq = 0;
};
static void Gow2SleepStep(Gow2WaitStreak& w, uint32_t quick_steps = 64) {
  static const uint64_t freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return uint64_t(f.QuadPart); }();
  LARGE_INTEGER now;
  QueryPerformanceCounter(&now);
  if (uint64_t(now.QuadPart) - w.last_qpc > freq / 5000) w.count = 0;
  if (++w.count <= quick_steps) {
    for (int i = 0; i < 32; ++i) _mm_pause();
  } else {
    // This sequence was sampled before the guest's preceding completion check.
    // Sampling here can miss a completion between that check and this wait.
    XenosWaitGuestWrite(w.write_seq, 1);
  }
  w.write_seq = XenosGuestWriteSeq();
  QueryPerformanceCounter(&now);
  w.last_qpc = uint64_t(now.QuadPart);
}

// Job 178: the title's render thread polls the GPU (a D3D query's GetData, sub_829783A8, called in a loop by
// sub_82807588) flat out - ~45% of a core in the call alone. 1: a short pause per poll (frees the core's other
// hardware thread - our renderer may share the physical core); 2: give up the time slice every poll.
void Gow2QueryPollYield() {
  const int mode = REXCVAR_GET(gow2_patch_query_poll_yield);
  if (mode == 1) {
    for (int i = 0; i < 32; ++i) _mm_pause();
  } else if (mode == 2) {
    SwitchToThread();
  } else if (mode == 3) {
    thread_local Gow2WaitStreak streak;
    Gow2SleepStep(streak);
  }
}

// Job 231 (notes/60): sub_82807588 is UE3's wait for one query's answer: GetData(query, out, 4, 0) once, then
// GetData(..., FLUSH) in a loop (0x828075BC-0x828075D8) until it returns 0, timing the stall into a global counter.
// Unlike every GetData call (job 227's mode 3, which caught the many queries a frame that answer at once), each pass
// of this loop is a real wait on the same query, whose answer (a sample-count report or a fence / read pointer) our
// GPU side writes - so the retry can sleep on XenosNotifyGuestWrite. The hook sits on the loop head (0x828075BC).
void Gow2QueryWaitStep() {
  thread_local XenosWaitClock fl_clock;  // the frame log times this wait in every mode (also the spinning ones)
  XenosFrameWaitStep fl_step(kXenosWaitGameQuery, fl_clock);
  if (XenosTimelineOn()) {  // speed study: when in the frame the game waits for answers
    XenosTimelineMark(1, kTlGameQueryWaitBegin, true);
    XenosTimelineMark(1, kTlGameQueryWaitEnd, false);
  }
  const int32_t mode = REXCVAR_GET(gow2_patch_query_wait);
  if (mode == 0) return;
  // Job 232: uncapped (vsync off and no frame limit) the sleep cost ~2% in job 231; capped it saves ~0.3 of a core.
  // Job 233: Query<bool> looks the cvar up by name (GetFlagByName) - 4.3% of the game's render thread when this loop
  // spins uncapped. Read it once per 1024 calls instead (the F4 overlay can still change it while playing).
  thread_local uint32_t vsync_calls = 0;
  thread_local bool vsync_on = true;
  if ((vsync_calls++ & 1023) == 0) vsync_on = rex::cvar::Query<bool>("gow2_gpu_vsync");
  if (mode == 2 && !vsync_on && Gow2MaxFps() == -1) return;
  if (mode != 1 && mode != 2) return;
  static std::atomic<bool> logged{false};
  if (!logged.exchange(true)) REXLOG_INFO("gow2_patch_query_wait: on - the query wait loop sleeps between polls");
  thread_local Gow2WaitStreak streak;
  Gow2SleepStep(streak, 32);
}

// Speed study 19 Nov (--gow2_patch_query_buffered; notes 20261119-2015): the frame was the game's 3.7 ms plus ~1.3 ms
// waiting for occlusion answers. sub_828170F0 (RHIGetOcclusionQueryResult) asks GetData once, then loops with a
// flush until the answer is back - it ignores its bWait argument. Its only caller, sub_82730F70 (one primitive's
// occlusion update), then always releases the query and issues a new one. With the switch on: GetData is asked once;
// not back = return "no answer" and remember it; the hook on the caller's release (0x8273116C) then skips the release
// and the re-issue (the query stays at 4(r29), read next frame, when it has landed) and gives this frame's decision.
namespace {
thread_local bool t_query_late = false;
std::atomic<uint64_t> g_query_asked{0}, g_query_late{0};
}  // namespace
#if defined(GOW2_TU6) && GOW2_TU6
// 0.7.3 (GitHub #519 / #522 / #527, Discord RTX 3050 on 0.7.2; crash stack via the 0.7.2 gow2.map: 82816250 <- 8281B450
// <- 823C4458): 823C4458(slot, src, stride, count) reads the pool object from *slot, locks it (8281B450 -> 82816250,
// which reads obj+0x20), copies `count` entries into the locked memory and unlocks it (8281B538). With *slot == 0 every
// step reads or writes through a null object - the lock alone crashes at guest 0x20, and its callers read obj+0x8 /
// +0x18 right after. Skipping the whole fill is the only safe point (review of the first guard, which only moved the
// crash one instruction later).
extern "C" void __imp__sub_823C4458(PPCContext& ctx, uint8_t* base);
extern "C" void sub_823C4458(PPCContext& ctx, uint8_t* base) {
  if (REXCVAR_GET(gow2_guard_null_pool_flag) && ctx.r3.u32 != 0) {
    uint32_t be = 0;
    std::memcpy(&be, base + ctx.r3.u32, 4);
    const uint32_t obj = (be >> 24) | ((be >> 8) & 0xFF00u) | ((be << 8) & 0xFF0000u) | (be << 24);
    if (obj == 0) {
      static std::atomic<uint32_t> n{0};
      const uint32_t i = n.fetch_add(1, std::memory_order_relaxed) + 1;
      if (i <= 20 || (i & (i - 1)) == 0)
        REXLOG_WARN("gow2_guard_null_pool_flag: texture pool fill with no object skipped (#{}, GitHub #519)", i);
      return;
    }
  }
  __imp__sub_823C4458(ctx, base);
}
extern "C" void __imp__sub_828170F0(PPCContext& ctx, uint8_t* base);
extern "C" void sub_82992348(PPCContext& ctx, uint8_t* base);
extern "C" void sub_828170F0(PPCContext& ctx, uint8_t* base) {
  if (REXCVAR_GET(gow2_patch_query_buffered) <= 0) {
    __imp__sub_828170F0(ctx, base);
    return;
  }
  // GetData(query, out, sizeof(DWORD), D3DGETDATA_FLUSH): job 2134 asked without the flush and 99.6% of the answers
  // were never back, even a frame later - on the 360 the flush is what sends the pending commands (the query's end
  // included) to the GPU, so an unflushed query never completes. The original's loop asks with the flush.
  ctx.r5.u64 = 4;
  ctx.r6.u64 = 1;
  sub_82992348(ctx, base);
  const uint64_t asked = g_query_asked.fetch_add(1, std::memory_order_relaxed) + 1;
  if (ctx.r3.u32 == 0) {  // S_OK: the answer is in *out
    ctx.r3.u64 = 1;
    return;
  }
  t_query_late = true;
  const uint64_t late = g_query_late.fetch_add(1, std::memory_order_relaxed) + 1;
  if ((late & (late - 1)) == 0 && late >= 64)
    REXLOG_INFO("gow2_patch_query_buffered: {} of {} answers not back when asked - kept for the next frame", late, asked);
  ctx.r3.u64 = 0;
}
#endif
// 0x8273116C `addi r4,r29,4` (before the release): jump to 0x82731408 with this frame's decision in r25 / r28
// (r28 = occluded, r25 = take the visible path) - the pending query is neither released nor replaced.
bool Gow2QueryKeepLate(PPCRegister& r25, PPCRegister& r28, PPCRegister& r29) {
  if (!t_query_late) return false;
  t_query_late = false;
  const bool occluded = REXCVAR_GET(gow2_patch_query_buffered) == 2 && ue3::obj::Read32(r29.u32 + 20) != 0;
  r28.u64 = occluded ? 1 : 0;
  r25.u64 = occluded ? 0 : 1;
  return true;
}

// Job 225 (notes/60): sub_82977688 is one step of the XDK's wait for the GPU (sub_8298C2A0 calls it until the GPU's read
// pointer passes a point in the ring). On the console the step lowers the hardware thread's priority (cctpl), burns
// 32 x db16cyc and raises it again (cctpm); recompiled, those are empty, so the game's render thread spins at 100%,
// also when the frame rate is capped. The hook sits on the cctpl at 0x829776A0 and, when on, replaces the delay loop
// (jump to the cctpm at 0x829776CC): the first 64 steps of a wait just pause (short waits stay fast), after that each
// step sleeps until our GPU side writes guest memory (fences, the read pointer - XenosNotifyGuestWrite) or 1 ms. The
// rest of the step (the GPU-hang check, the read-pointer test in the caller) runs as before.
bool Gow2GpuWaitStep() {
  thread_local XenosWaitClock fl_clock;  // the frame log times this wait, patched or not
  XenosFrameWaitStep fl_step(kXenosWaitGameGpu, fl_clock);
  if (REXCVAR_GET(gow2_patch_gpu_wait) != 1) return false;
  static std::atomic<bool> logged{false};
  if (!logged.exchange(true)) REXLOG_INFO("gow2_patch_gpu_wait: on - the GPU wait sleeps instead of spinning");
  thread_local Gow2WaitStreak streak;
  Gow2SleepStep(streak);
  return true;
}

// Stage 7.4 (notes/56): sub_824A2E78 is the engine's GetMaxTickRate: with frame-rate smoothing on it loads
// MaxSmoothedFrameRate (`lfs f1,1284(r3)` at 0x824A2E94) and returns it; this hook runs after that load. The same site is
// the first half of the community "Unlock FPS" patch (illusion, boma), which nops the load (the default, no limit, is
// returned then); the second half (swap interval 2 -> 1) is our --gow2_gpu_vsync=false.
// 0.6.3 host frame-rate halving (as Gears 3): the guest return address of the GetMaxTickRate call in progress, set by
// cheats.cpp's override before the original runs (game thread). UWorld::ServerTickClients' call (every frame on a host
// with remote players; gow2_addresses.h) gets the limit without the wait - a second wait per frame halved the limit.
std::atomic<uint32_t> g_gow2_tick_caller{0};
// GitHub #313 pace check (xenos::PaceCheck; game thread only): the engine loop's limiter wait in this frame (ms), < 0
// until the hook below runs in it - set back to -1 after each engine-loop call.
static double g_gow2_frame_wait_ms = -1.0;
// GitHub #237 / #420: two-player split side by side (--gow2_split_vertical, layer 2 config_install.cpp). The split is
// decided in UnrealScript (GameViewportClient.UpdateActiveSplitscreenType / LayoutPlayers - no native function to hook).
// Task 6b: values written from outside were undone at every profile save (GearPC.UpdateLocalCacheOfProfileSettings sets
// the profile's horizontal split again), so the game now makes the choice itself - --gow2_split_vertical adds an
// Engine.xxx package patch (ue3/gow2_split_package_patch.h) and every relayout runs the game's own code with
// eSST_2P_VERTICAL. This tick only reads and logs: Default2PSplitType once (2 = the patched package is the one loaded),
// then the types the game set, capped and only on change.
REXCVAR_DECLARE(bool, gow2_split_vertical);  // layer 2 config_install.cpp
// True while two players are side by side (set below each frame; read by the canvas hook).
static std::atomic<bool> g_gow2_side_by_side{false};
void Gow2SplitLayoutTick() {
  if (!REXCVAR_GET(gow2_split_vertical)) return;   // reads only
  namespace obj = ue3::obj;
  // Offsets are class layout: found once (a failed class lookup scans every object: at most every 5 s). Objects are read
  // from GEngine every frame, so a level change never leaves a stale pointer.
  static int vp_off = -1, players_off = -1, desired_off = -1, active_off = -1, default_off = -1;
  static bool gave_up = false;
  if (desired_off < 0 || active_off < 0) {
    if (gave_up) return;
    using Clock = std::chrono::steady_clock;
    static Clock::time_point next_lookup{};
    const Clock::time_point now = Clock::now();
    if (now < next_lookup) return;
    next_lookup = now + std::chrono::seconds(5);
    if (!obj::Ready() && !obj::Init(gow2::addr::kGNamesVar, gow2::addr::kGObjectsVar)) return;
    const uint32_t engine_cls = obj::FindClass("Engine"), game_engine_cls = obj::FindClass("GameEngine");
    const uint32_t vpc_cls = obj::FindClass("GameViewportClient");
    if (!engine_cls || !game_engine_cls || !vpc_cls) return;
    vp_off = obj::PropertyOffset(game_engine_cls, "GameViewport");
    players_off = obj::PropertyOffset(engine_cls, "GamePlayers");
    default_off = obj::PropertyOffset(vpc_cls, "Default2PSplitType");
    const int desired = obj::PropertyOffset(vpc_cls, "DesiredSplitscreenType");
    const int active = obj::PropertyOffset(vpc_cls, "ActiveSplitscreenType");
    if (vp_off < 0 || players_off < 0 || desired < 0 || active < 0) {
      REXLOG_WARN("gow2_split_vertical: viewport properties not found - the split is not logged");
      gave_up = true;
      return;
    }
    desired_off = desired;
    active_off = active;
  }
  const uint32_t engine = obj::Read32(gow2::addr::kGEngine);
  const uint32_t viewport = engine ? obj::Read32(engine + uint32_t(vp_off)) : 0;
  if (!viewport) {
    g_gow2_side_by_side.store(false, std::memory_order_relaxed);
    return;
  }
  auto read8 = [](uint32_t a) { return uint8_t(obj::Read32(a & ~3u) >> (8 * (3 - (a & 3u)))); };
  static bool default_logged = false;
  if (!default_logged && default_off >= 0) {
    default_logged = true;
    const uint8_t d = read8(viewport + uint32_t(default_off));
    REXLOG_INFO("gow2_split_vertical: the game's Default2PSplitType is {}{}", d,
                d == ue3::kSplitVertical ? " (side by side: the patched Engine.xxx is loaded)" : " - not the patched value");
  }
  const int players = int(obj::Read32(engine + uint32_t(players_off) + 4));  // TArray: data, count, max
  if (players != 2) {
    g_gow2_side_by_side.store(false, std::memory_order_relaxed);
    return;
  }
  const uint8_t desired = read8(viewport + uint32_t(desired_off)), active = read8(viewport + uint32_t(active_off));
  g_gow2_side_by_side.store(active == ue3::kSplitVertical, std::memory_order_relaxed);
  // The split is the game's own choice (the Engine.xxx patch); logged capped and only on change.
  static uint8_t seen_desired = 0xFF, seen_active = 0xFF;
  static int lines = 0;
  if ((desired != seen_desired || active != seen_active) && ++lines <= 50)
    REXLOG_INFO("gow2_split_vertical: the game set split type desired {} active {}{}", desired, active,
                active == ue3::kSplitVertical ? " (side by side)" : active == 0 ? " (full screen)" : "");
  seen_desired = desired;
  seen_active = active;
}

// GitHub #420, the Longshot's zoom overlay side by side (ue3/canvas_tile_clip.h FitFullViewTile16x9, as Judgment's):
// GearHUD_Base.DrawWeaponCrosshair draws SniperOverlayMaterialConstant with DrawMaterialTile(ClipX, ClipY), its art made
// for a 16:9 view; on a 640x720 view the rings were half as wide and too tall. At UCanvas::DrawMaterialTile's entry
// (sub_8263ECF8, from execDrawMaterialTile 0x8263FAF0; gow2_manifest_tu6.toml), only while two players are side by side,
// a material tile covering the whole view samples a centred part of its texture (U 0.5, V 2 at 640x720). One atomic
// load per material tile otherwise. Capped log.
void Gow2CanvasMaterialTileFit(PPCRegister& f1, PPCRegister& f3, PPCRegister& f4, PPCRegister& f5, PPCRegister& f6,
                               PPCRegister& f7, PPCRegister& f8, PPCRegister& r3) {
  if (!g_gow2_side_by_side.load(std::memory_order_relaxed)) return;
  auto rf = [](uint32_t a) {
    const uint32_t v = ue3::obj::Read32(a);
    float f;
    std::memcpy(&f, &v, 4);
    return f;
  };
  const float org_x = rf(r3.u32 + 64), clip_x = rf(r3.u32 + 72), clip_y = rf(r3.u32 + 76);
  const float u = float(f5.f64), ul = float(f7.f64), v = float(f6.f64), vl = float(f8.f64);
  const ue3::TileUV t =
      ue3::FitFullViewTile16x9(float(f1.f64), float(f3.f64), float(f4.f64), u, ul, v, vl, org_x, clip_x, clip_y, 2.0f);
  if (t.u == u && t.ul == ul && t.v == v && t.vl == vl) return;
  static std::atomic<int> n{0};
  if (n++ < 16)
    REXLOG_INFO("gow2_split_vertical: full-view material tile on {}x{}: u {} +{} v {} +{} -> u {} +{} v {} +{}", clip_x,
                clip_y, u, ul, v, vl, t.u, t.ul, t.v, t.vl);
  f5.f64 = double(t.u);
  f7.f64 = double(t.ul);
  f6.f64 = double(t.v);
  f8.f64 = double(t.vl);
}

// GitHub #420 (task 13): --gow2_pause_fullscreen patches GearGame.xxx (layer 2, ue3/gow2_pause_package_patch.h). Reads
// once, after the objects are up: Default__GearUIScenePause_Base's SceneRenderMode (0 = SPLITRENDER_Fullscreen: the
// patched GearGame.xxx is the one loaded). Read-only; a failed lookup is tried again at most every 5 s.
REXCVAR_DECLARE(bool, gow2_pause_fullscreen);  // layer 2 config_install.cpp
void Gow2PauseFullscreenLogOnce() {
  static bool done = false;
  if (done || !REXCVAR_GET(gow2_pause_fullscreen)) return;
  namespace obj = ue3::obj;
  using Clock = std::chrono::steady_clock;
  static Clock::time_point next_lookup{};
  const Clock::time_point now = Clock::now();
  if (now < next_lookup) return;
  next_lookup = now + std::chrono::seconds(5);
  if (!obj::Ready() && !obj::Init(gow2::addr::kGNamesVar, gow2::addr::kGObjectsVar)) return;
  const uint32_t scene_cls = obj::FindClass("UIScene");
  const uint32_t pause = obj::FindObject("Default__GearUIScenePause_Base");
  if (!scene_cls || !pause) return;
  done = true;
  const int off = obj::PropertyOffset(scene_cls, "SceneRenderMode");
  if (off < 0) {
    REXLOG_WARN("gow2_pause_fullscreen: UIScene.SceneRenderMode not found - not logged");
    return;
  }
  const uint32_t a = pause + uint32_t(off);
  const uint8_t mode = uint8_t(obj::Read32(a & ~3u) >> (8 * (3 - (a & 3u))));
  REXLOG_INFO("gow2_pause_fullscreen: the game's pause scene SceneRenderMode is {}{}", mode,
              mode == 0 ? " (full window: the patched GearGame.xxx is loaded)" : " - not the patched value");
}

void Gow2NoteTickCall(uint32_t caller) {  // after the original returned; read-only (frame_limiter.h)
  static xenos::TickCallSites sites;
  const bool main = caller != gow2::addr::kServerTickClientsTickRateRet;
  sites.Note("gow2_max_fps", caller, main);
  if (!main) return;
  Gow2SplitLayoutTick();  // GitHub #237 / #420: once per engine frame (game thread)
  Gow2PauseFullscreenLogOnce();   // GitHub #420 (task 13): one read-only log line
  // GitHub #313 (a 120 limit "stops working" in split screen): engine frames / frames shown / limiter waits, every 10 s
  // while 2+ local players are in. Local players: UGameEngine::GamePlayers count (GEngine + 816, the console target's).
  static xenos::PaceCheck pace;
  pace.Tick("gow2_max_fps", Gow2MaxFps(), g_gow2_frame_wait_ms, XenosSwapCount(), [] {
    const uint32_t engine = ue3::obj::Read32(gow2::addr::kGEngine);
    return engine ? int(ue3::obj::Read32(engine + 816)) : -1;
  });
  g_gow2_frame_wait_ms = -1.0;
}

static xenos::FrameLimiter& Gow2Limiter() {
  static xenos::FrameLimiter limiter;
  return limiter;
}
void Gow2MaxTickRate(PPCRegister& f1) {
  const int32_t v = Gow2MaxFps();
  const bool server_tick =
      g_gow2_tick_caller.load(std::memory_order_relaxed) == gow2::addr::kServerTickClientsTickRateRet;
  if (!server_tick) {
    g_gow2_frame_wait_ms = 0.0;  // GitHub #313 pace check: the hook ran in this engine frame (the wait, if any, below)
    ue3::TickLog("gow2_tick_log", REXCVAR_GET(gow2_tick_log));  // once per engine loop (read-only)
  }
  // GitHub #101 (as Gears 3): the front end at --gow2_menu_fps at most. With a player's limit the exact limiter waits
  // (as below); with the game's own limit the engine waits for the capped value itself.
  if (const int32_t m = REXCVAR_GET(gow2_menu_fps); m > 0 && ue3::InMenuFront()) {
    f1.f64 = ue3::MenuCappedLimit(v, f1.f64, m);
    if (v == 0) return;
    if (server_tick) { f1.f64 = 0.0; return; }  // ServerTickClients: no second wait (see below)
    g_gow2_frame_wait_ms = Gow2Limiter().Wait(f1.f64);
    f1.f64 = 0.0;
    return;
  }
  const int32_t floor_fps = REXCVAR_GET(gow2_tick_floor_fps);
  if (!v) {
    if (floor_fps > 0 && !(f1.f64 > 0.0)) f1.f64 = double(floor_fps);  // the game's own "none" (0) gets the floor too
    return;
  }
  static bool logged = false;
  if (!logged) {
    logged = true;
    REXLOG_INFO("gow2_max_fps: engine frame-rate limit {} -> {}{}", f1.f64, v < 0 ? std::string("none") : std::to_string(v),
                v < 0 && floor_fps > 0 ? " (tick floor " + std::to_string(floor_fps) + "/s)" : std::string());
  }
  if (v < 0) { f1.f64 = server_tick ? 0.0 : ue3::TickFloorLimit(floor_fps, 0.0); return; }
  // Exact cap: the engine's own wait sleeps whole milliseconds (N +- 2 fps), so the game thread waits here on the host
  // clock and the engine is told "no limit" (it measured the time before this call, so its wait would come on top).
  if (server_tick) {
    f1.f64 = 0.0;  // ServerTickClients: no second wait; 0 = what it got in 0.6.2 (review r62 M1: v would change its
                   // CPU-saturated test and the WorldInfo flags it clears); the engine loop's call did the waiting
    return;
  }
  g_gow2_frame_wait_ms = Gow2Limiter().Wait(double(v));
  f1.f64 = 0.0;
}

// GitHub #420 (and #313's "120 stops working in split screen"): job log 20261122-035851 - two local players, 144 asked:
// "the limiter waited in 0% of frames ... did not run in 1808 of 1808" at 187 fps. Once the split-screen level runs as a
// listen server, UGameEngine::GetMaxTickRate takes its net-driver branch and returns without reaching the smoothing
// load the hook above sits on. The override (cheats.cpp) calls this after the original for the engine loop's call: when
// the hook did not run in this frame, the same limiter waits here (f1 = 0: no second wait by the engine).
void Gow2MaxTickRateFallback(PPCRegister& f1) {
  if (g_gow2_frame_wait_ms >= 0.0) return;   // the hook ran in this frame
  int32_t v = Gow2MaxFps();
  if (const int32_t m = REXCVAR_GET(gow2_menu_fps); m > 0 && ue3::InMenuFront())
    v = (v <= 0 || v > m) ? m : v;  // GitHub #101: the menu limit here too (as Gears 3's fallback)
  if (v <= 0) return;
  static std::atomic<int> told{0};
  if (told.fetch_add(1) == 0)
    REXLOG_INFO("gow2_max_fps: GetMaxTickRate returned {} without reaching the limiter hook (split screen / listen server) - "
                "the limit {} is kept from here", f1.f64, v);
  g_gow2_frame_wait_ms = Gow2Limiter().Wait(double(v));
  f1.f64 = 0.0;
}

// Stage 7.5 ultrawide hooks (see the top of the file).
// ---- 0.3.0: any ultrawide shape (GitHub #60: 21:9 and 32:9) --------------------------------------------------------
// --gow2_aspect picks the shape when gow2_ultrawide is on: "" = the Canary patch's own 21:9 (1280x550, unchanged), "auto"
// = the monitor's shape, or "21:9", "32:9", "3440:1440", "3.56". The scene height is 1280 / aspect (even, 240-720; GitHub #137, #293).
// The field-of-view factor is Canary's 21:9 value times how much more the shape widens than 21:9 does, at the half
// angle (34.05 deg) where Canary's 21:9 factor is exact (the hooks don't see the game's own field of view).
// GitHub #94: the clamp below as a switch, so a PC job can reproduce the 32:9 trap (360) and read where it is.
// GitHub #137: 0.4.0 fixed the trap (gow2_rt_pool_grow, job 1028d: 32:9 / 360 rows, TU6 and disc, no crash) but the
// floor stayed 536, so 32:9 was still drawn 2.39:1 and pillarboxed. The floor is now 360 rows (32:9, the shape job
// 1028d ran) while the pool fix is on; with --gow2_rt_pool_grow=false the old 536 still applies, since narrower than that traps.
// GitHub #293 (0.6.2): 240 rows = 48:9 (three 16:9 screens side by side), with the pool fix on.
REXCVAR_DEFINE_INT32(gow2_ultrawide_min_rows, 240, "Gears2",
                     "With --gow2_ultrawide: the fewest scene rows (240 = 48:9 triple screens; with --gow2_rt_pool_grow=false "
                     "at least 536 = 3440x1440, as fewer trap in the render-target pool setup - GitHub #94/#137/#293)")
    .range(240, 720);
REXCVAR_DEFINE_BOOL(gow2_rt_pool_grow, true, "Gears2",
                    "GitHub #94: a render target too large for its pool (Gears 2 wider than ~2.39:1) gets memory of its "
                    "own instead of the game's trap");
namespace uwshape {
// Parse / Monitor / Widen / FovScale: layer 2 ue3/aspect.h (one copy for all four games, 23 Nov)
using ue3::aspect::FovScale;
using ue3::aspect::Widen;
// 550 = Canary's shape; another height when --gow2_aspect asks for one
inline uint32_t Height(const std::string& v, const char* tag) {
  if (v.empty()) return 550u;
  const double aspect = v == "auto" ? ue3::aspect::Monitor(tag) : ue3::aspect::Parse(v);
  if (!(aspect > 16.0 / 9.0 + 0.01)) {
    REXLOG_INFO("{}: aspect '{}' = {:.4f} is not wider than 16:9 - Canary's 21:9 is used", tag, v, aspect);
    return 550u;
  }
  // GitHub #60/#73: below ~536 rows (wider than ~2.39:1) the game's render-target pool setup sub_8281C680 traps
  // (size from sub_829BABD8, page-aligned, > the pool's capacity at +20 -> sub_82AC6098). 536 = 3440x1440, the widest
  // shape reported working. Wider monitors get a 1280x536 picture, pillarboxed by gow2_present_frame_aspect.
  uint32_t kMinRows = uint32_t(REXCVAR_GET(gow2_ultrawide_min_rows));
  if (!REXCVAR_GET(gow2_rt_pool_grow)) kMinRows = std::max(kMinRows, 536u);   // the trap is back without the pool fix
  const uint32_t want = uint32_t(std::lround(1280.0 / aspect / 2.0)) * 2u;
  const uint32_t h = std::clamp(want, kMinRows, 720u);
  if (h != want) REXLOG_INFO("{}: aspect {:.4f} wants {} rows; clamped to {} (pillarboxed)", tag, aspect, want, h);
  REXLOG_INFO("{}: aspect '{}' = {:.4f} -> scene 1280x{}", tag, v, aspect, h);
  return h;
}
}  // namespace uwshape
REXCVAR_DEFINE_STRING(gow2_aspect, "", "Gears2",
                      "With --gow2_ultrawide: the shape. Empty = 21:9 (1280x550, the Canary patch); auto = the monitor's; "
                      "or e.g. '21:9', '32:9', '3440:1440'");
namespace {
uint32_t Gow2WideHeight() {
  static const uint32_t h = uwshape::Height(REXCVAR_GET(gow2_aspect), "gow2_ultrawide");
  return h;
}
}  // namespace
// GitHub #74: exact Hor+ (as Gears 3's gow3_ultrawide_fov_exact). Job 1022 (disc sub_8252D1B8, TU6 sub_82531F30):
// right after this `lfs f0,1032(r7)` the game does `fmuls f1,f30,f0` (0x8252D750 / TU6 0x825324C8) - f30 is the camera's
// horizontal field of view in degrees and f0 pi/360, so f1 is the half angle passed to the projection (bl 0x82531840).
// The old fixed factor (Canary's 0.0106355 scaled at a 34.05 degree half angle) was exact only for one camera; every
// other camera (aiming, cover, the launcher's FOV %) came out Vert- - the view cut at the top and bottom, which looks
// like a camera placed higher (#74). Now the factor is worked out from f30 for each camera so the vertical view is
// exactly 16:9's: half' = atan(tan(half) * widen), f0 = half' / fov. --gow2_ultrawide_fov_exact=false = the old factor.
REXCVAR_DEFINE_BOOL(gow2_ultrawide_fov_exact, true, "Gears2",
                    "With --gow2_ultrawide: the wider view computed exactly from each camera's field of view, keeping "
                    "16:9's vertical view (GitHub #74); false = the fixed factor of 0.3.7");
void Gow2UltrawideFov(PPCRegister& f0, PPCRegister& f30) {
  CogMouseLookNoteFov(f30.f64);  // GitHub #52: the camera's own FOV, also without ultrawide
  {  // GitHub #132: with --gow2_renderer_camera_log, every change of the camera's FOV (and the factor) is logged too
    static const bool camera_log = [] {
      const std::string v = rex::cvar::GetFlagByName("gow2_renderer_camera_log");
      return !v.empty() && v != "0";
    }();
    static double last_fov = -1.0;
    static int lines = 0;
    if (camera_log && f30.f64 != last_fov && lines < 400) {
      last_fov = f30.f64;
      ++lines;
      REXLOG_INFO("gow2_camera_log: camera FOV {:.3f} deg, game factor {} (ultrawide {})", f30.f64, f0.f64,
                  REXCVAR_GET(gow2_ultrawide) ? "on" : "off");
    }
  }
  if (!REXCVAR_GET(gow2_ultrawide)) return;
  const double game = f0.f64, fov = f30.f64;
  double f = double(0.0106355f) * uwshape::FovScale(Gow2WideHeight());
  if (REXCVAR_GET(gow2_ultrawide_fov_exact) && fov > 1.0 && fov < 170.0 && game > 0.0 && fov * game < 1.5) {
    f = std::atan(std::tan(fov * game) * uwshape::Widen(Gow2WideHeight())) / fov;  // fov * game = the game's half angle
  }
  static std::atomic<int> logged{0};
  if (logged.fetch_add(1) < 8)
    REXLOG_INFO("gow2_ultrawide: field of view {:.2f} deg: factor {} -> {} (half angle {:.2f} -> {:.2f} deg)", fov, game, f,
                fov * game * 57.29578, fov * f * 57.29578);
  f0.f64 = f;
}

bool Gow2UltrawideNoConstrain() { return REXCVAR_GET(gow2_ultrawide); }  // jump_address_on_true: the beq is taken

// ---- Experiment (Shagg, 20 Nov): the game draws above 1280x720 itself ------------------------------------------------
// sub_82816638 (TU6; disc sub_82806A80) sets the screen size the whole renderer follows: it asks the console for the
// video mode and, whatever that says, makes the height 720 (`li r11,720` at 0x828166C8, stored to 0x830EB348) and the
// width aspect x 720 clamped to 900..1280 (stored to 0x830EB344 at 0x828166F8, or 1280 at 0x82816A24). A mode above
// 720 lines is ignored (it falls back to 16:9), so reporting 1080p to the game changes nothing - the two numbers have
// to be given here. --gow2_native_lines=1080 makes them 1920x1080 (16:9; ultrawide is left alone for now). The
// console's 10 MiB of EDRAM cannot hold that (colour + depth = 3264 tiles of 2048): it needs
// --gow2_renderer_edram_extended=true, as Xenia Canary's edram_tile_count = extended. Targets the game's pools cannot
// hold get their own memory (gow2_rt_pool_grow, GitHub #94). TU6 only so far.
REXCVAR_DEFINE_INT32(gow2_native_lines, 0, "Gears2",
                     "Experiment (true 1080p): the game's own screen height in lines, 0 = 720 as on the console. 1080 "
                     "makes the game draw 1920x1080 itself (width = lines x 16 / 9, a multiple of 8). Needs "
                     "--gow2_renderer_edram_extended=true. With --gow2_ultrawide the wide picture is scaled the same way "
                     "(1280x550 becomes 1920x826). To-do list 25 Nov: 240-719 too - a smaller screen for a true upscale (FSR / DLSS) "
                     "at any output, with --gow2_renderer_resolution_scale and --gow2_upscale_mode")
    .range(0, 1440);
namespace {
uint32_t Gow2NativeLines() {
  static const uint32_t lines = [] {
    const int v = REXCVAR_GET(gow2_native_lines);
    // to-do list 25 Nov (true FSR / DLSS at every output): below 720 too (240 at least) - a smaller game screen that the
    // render-resolution scale then multiplies, so the upscaler gets a whole-number pair at any output (1080p Quality:
    // 360 lines, scene 2x = 1280x720, output 3x = 1920x1080). 0.6.6: also with --gow2_ultrawide (height x lines / 720)
    if (v < 240 || v == 720) return 0u;
    return uint32_t(v + 7) / 8u * 8u;
  }();
  return lines;
}
// review 20 Nov: the game's own width times lines / 720 (a multiple of 8), so the 16:10 and 4:3 video modes keep
// their shape: 1280 -> 1920, 1152 -> 1728 at 1080 lines
uint32_t Gow2NativeWidth(uint32_t game_width) { return (game_width * Gow2NativeLines() / 720u + 7u) / 8u * 8u; }
}  // namespace
// 0x828166F8 `stw r11,-19644(r10)` (before it) and 0x82816A20 `li r11,1280` (after it): the screen width.
void Gow2NativeSceneWidth(PPCRegister& r11) {
  if (!Gow2NativeLines()) return;
  static bool logged = false;
  const uint32_t width = Gow2NativeWidth(r11.u32);
  if (!logged) { logged = true; REXLOG_INFO("gow2_native_lines: screen width {} -> {}", r11.u32, width); }
  ue3::native_viewport::NoteScreenWidth(width);  // 0.7.0: the menus never wider than this
  r11.u64 = width;
}

void Gow2NativeSceneWidthMax(PPCRegister& r11) { Gow2NativeSceneWidth(r11); }   // the second site (one name per hook)

void Gow2UltrawideSceneHeight(PPCRegister& r11, PPCRegister& f13) {
  if (Gow2NativeLines()) {
    // with ultrawide: the wide height (550 of 720 at 21:9) times lines / 720, even - the width hooks give 1280 -> 1920
    const uint32_t rows = REXCVAR_GET(gow2_ultrawide) ? (Gow2WideHeight() * Gow2NativeLines() / 720u + 1u) & ~1u : Gow2NativeLines();
    static bool logged = false;
    if (!logged) { logged = true; REXLOG_INFO("gow2_native_lines: screen height {} -> {} (aspect factor {}{})", r11.u32, rows, f13.f64, REXCVAR_GET(gow2_ultrawide) ? ", ultrawide" : ""); }
    r11.u64 = rows;
    return;
  }
  if (!REXCVAR_GET(gow2_ultrawide)) return;
  static bool logged = false;
  if (!logged) { logged = true; REXLOG_INFO("gow2_ultrawide: scene buffer height {} -> {} (aspect factor {})", r11.u32, Gow2WideHeight(), f13.f64); }
  r11.u64 = Gow2WideHeight();
}

void Gow2UltrawideUiHeight(PPCRegister& r3) {
  if (!REXCVAR_GET(gow2_ultrawide)) return;
  static bool logged = false;
  const uint32_t ui = Gow2WideHeight() == 550 ? 564u : (Gow2WideHeight() * 564u / 550u + 1u) & ~1u;   // (true 1080p: scaled in GetViewportSize)
  if (!logged) { logged = true; REXLOG_INFO("gow2_ultrawide: UI viewport height {} -> {}", r3.u32, ui); }
  r3.u64 = ui;
}

// GitHub #278 (32:9 menus too large / "zoomed in"): the UI scenes (UE3 UIScene: menus, pause, loading and title screens)
// lay themselves out in the size UGameUISceneClient::GetViewportSize reports - with ultrawide 1280 x 369 at 32:9 (the
// height hook above) - so every panel placed or sized in percent of the viewport's width is stretched across the whole
// 32:9 picture, and art that keeps its shape grows with that width. --gow2_ultrawide_ui_centre (test switch, off) makes
// the scene client report a 16:9 box instead: size (H * 16/9) x H and origin ((W - that) / 2, 0), so the scenes lay
// out as on a 16:9 screen in the centre of the wide picture (the HUD is drawn through UCanvas, not here - unchanged).
// Both are virtuals of the scene client: GetViewportSize (disc sub_826E36C0, TU6 sub_826E9B90: RenderViewport at +64,
// GetSizeX / GetSizeY into out[0] / out[1]; the height hook above runs inside it) and, in the vtable slot before it,
// GetViewportOrigin (disc sub_826E2630, TU6 sub_826E8B80: out = (0, 0), returns TRUE; the base class's returns FALSE).
// [unchecked on the PC: whether the UI adds that origin to its positions - if not, the scenes sit at the left edge and
// the switch stays off]
REXCVAR_DEFINE_BOOL(gow2_ultrawide_ui_centre, false, "Gears2",
                    "GitHub #278 test: with --gow2_ultrawide wider than 16:9, menus and other UI scenes laid out as 16:9 in "
                    "the centre of the picture instead of stretched across it (the HUD is not changed)");
namespace uicentre {
inline std::atomic<float> g_offset_x{0.0f};  // (W - 16:9 width) / 2 of the last size reported
inline bool On() { return REXCVAR_GET(gow2_ultrawide) && REXCVAR_GET(gow2_ultrawide_ui_centre); }
inline float LoadF(const uint8_t* base, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, base + a, 4);
  v = __builtin_bswap32(v);
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}
inline void StoreF(uint8_t* base, uint32_t a, float f) {
  uint32_t v;
  std::memcpy(&v, &f, 4);
  v = __builtin_bswap32(v);
  std::memcpy(base + a, &v, 4);
}
}  // namespace uicentre
#if defined(GOW2_TU6) && GOW2_TU6
#define GOW2_UI_VIEWPORT_SIZE sub_826E9B90
#define GOW2_UI_VIEWPORT_ORIGIN sub_826E8B80
#else
#define GOW2_UI_VIEWPORT_SIZE sub_826E36C0
#define GOW2_UI_VIEWPORT_ORIGIN sub_826E2630
#endif
#define GOW2_UI_JOIN2(a, b) a##b
#define GOW2_UI_JOIN(a, b) GOW2_UI_JOIN2(a, b)
extern "C" void GOW2_UI_JOIN(__imp__, GOW2_UI_VIEWPORT_SIZE)(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void GOW2_UI_JOIN(__imp__, GOW2_UI_VIEWPORT_ORIGIN)(PPCContext& __restrict ctx, uint8_t* base);
// 0.6.6 true 1080p menus. UUISceneClient's CanvasToScreen (UT3 script: "Stores the 3D projection matrix being used
// to render the UI"; UpdateCanvasToScreen "should be called anytime the viewport size or origin changes" -
// wiki.beyondunreal.com/UE3:UISceneClient_(UT3)). At client +112 (16 floats, row vectors: m00 +112, m11 +132, the
// translation row +160..+172) per santiquiroz's port (disc build; TU6 assumed the same - checked here, not trusted).
// A canvas point (x, y, 0, 1) times the matrix, divided by w, is the screen position in -1..1. Wanted: the layout
// corners (0,0) / (W,H) at (-1,1) / (1,-1). If instead (W*k, H*k) lands there (the matrix was built for the 1920x1080
// FViewport), rows 0 and 1 are multiplied by k (layout pixel -> screen pixel first), and the inverse (+176, used only
// if matrix x inverse is the identity) gets its columns 0 and 1 divided by k. Anything else: logged, left alone.
REXCVAR_DEFINE_BOOL(gow2_native_ui_layout720, true, "Gears2",
                    "With --gow2_native_lines: menus and other UI scenes lay out in the console's 1280x720 and are "
                    "scaled to the whole screen (false = the 0.6.6 behaviour, laid out in screen pixels)");
namespace {
struct UiCorner { float x, y; bool ok; };
UiCorner Gow2UiProject(const uint8_t* base, uint32_t m, float x, float y) {
  auto e = [&](int r, int c) { return uicentre::LoadF(base, m + uint32_t(r * 4 + c) * 4u); };
  const float X = x * e(0, 0) + y * e(1, 0) + e(3, 0), Y = x * e(0, 1) + y * e(1, 1) + e(3, 1);
  const float W = x * e(0, 3) + y * e(1, 3) + e(3, 3);
  if (!(std::fabs(W) > 1e-6f) || !std::isfinite(X) || !std::isfinite(Y)) return {0, 0, false};
  return {X / W, Y / W, true};
}
bool Gow2UiCornersFit(const uint8_t* base, uint32_t m, float w, float h) {
  const UiCorner a = Gow2UiProject(base, m, 0, 0), b = Gow2UiProject(base, m, w, h);
  constexpr float t = 0.02f;
  return a.ok && b.ok && std::fabs(a.x + 1) < t && std::fabs(a.y - 1) < t && std::fabs(b.x - 1) < t && std::fabs(b.y + 1) < t;
}
void Gow2NativeUiMatrix(uint32_t client, float w, float h, float k, uint8_t* base) {
  const uint32_t m = client + 112u, inv = client + 176u;
  if (!(w > 0) || !(h > 0) || Gow2UiCornersFit(base, m, w, h)) return;  // already right (or fixed before)
  static std::atomic<int> fixes{0}, misses{0};
  auto dump = [&](const char* what) {
    std::string t;
    for (int i = 0; i < 32; ++i) t += fmt::format("{}{:.4f}", i ? (i == 16 ? " | inv " : " ") : "", uicentre::LoadF(base, m + uint32_t(i) * 4u));
    const UiCorner a = Gow2UiProject(base, m, 0, 0), b = Gow2UiProject(base, m, w, h);
    REXLOG_INFO("gow2_native_lines: UI matrix {} (client 0x{:08X}, layout {}x{}, corners ({:.3f},{:.3f}) ({:.3f},{:.3f})): {}", what,
                client, w, h, a.x, a.y, b.x, b.y, t);
  };
  if (!Gow2UiCornersFit(base, m, w * k, h * k)) {
    if (misses.fetch_add(1) < 3) dump("NOT changed - neither the layout nor the screen size fits");
    return;
  }
  // inverse check (before changing m): (m x inv)[i][j] == identity
  bool inv_ok = true;
  for (int i = 0; i < 4 && inv_ok; ++i)
    for (int j = 0; j < 4; ++j) {
      float sum = 0;
      for (int n = 0; n < 4; ++n) sum += uicentre::LoadF(base, m + uint32_t(i * 4 + n) * 4u) * uicentre::LoadF(base, inv + uint32_t(n * 4 + j) * 4u);
      if (std::fabs(sum - (i == j ? 1.0f : 0.0f)) > 0.01f) { inv_ok = false; break; }
    }
  const bool first = fixes.fetch_add(1) < 3;
  if (first) dump("before");
  for (int c = 0; c < 4; ++c)
    for (int r = 0; r < 2; ++r) uicentre::StoreF(base, m + uint32_t(r * 4 + c) * 4u, uicentre::LoadF(base, m + uint32_t(r * 4 + c) * 4u) * k);
  if (inv_ok)
    for (int r = 0; r < 4; ++r)
      for (int c = 0; c < 2; ++c) uicentre::StoreF(base, inv + uint32_t(r * 4 + c) * 4u, uicentre::LoadF(base, inv + uint32_t(r * 4 + c) * 4u) / k);
  if (first) {
    dump(inv_ok ? "after (x scale, inverse too)" : "after (x scale; +176 is not its inverse - left alone)");
    REXLOG_INFO("gow2_native_lines: UI matrix fixed: corners now fit the layout: {}", Gow2UiCornersFit(base, m, w, h));
  }
}
}  // namespace
// UBOOL GetViewportSize(const UUIScene*, FVector2D& out): r5 = out
extern "C" void GOW2_UI_VIEWPORT_SIZE(PPCContext& __restrict ctx, uint8_t* base) {
  const uint32_t out = ctx.r5.u32;
  // job 2204: r3 holds the scene client only on entry - after the call it is the UBOOL result (1), and 1 + 112 = guest
  // 0x71 crashed the matrix check. Keep the client from here.
  const uint32_t client = ctx.r3.u32;
  // 0.6.6 (job 2189): the game's FViewport (this scene client's RenderViewport, +64: `lwz r11,64(r31)` here) reports the
  // larger screen from now on - its GetSizeX / GetSizeY (vtable +8 / +12, the two bctrl in this function) through the
  // dispatcher (ue3/native_viewport.h), so the canvas and every other caller see it too. Set before the original runs.
  if (Gow2NativeLines() && !ue3::native_viewport::g_installed.load(std::memory_order_relaxed) && ctx.r3.u32) {
    static int tries = 0;
    if (tries < 20) {
      const uint32_t viewport = ue3::obj::Read32(ctx.r3.u32 + 64u);
      const ue3::native_viewport::Result r = viewport ? ue3::native_viewport::Install(viewport, Gow2NativeLines())
                                                      : ue3::native_viewport::Result{};
      if (r.ok)
        REXLOG_INFO("gow2_native_lines: UI scene viewport (the game's FViewport 0x{:08X}) {}x{} -> {}x{}: GetSizeX / "
                    "GetSizeY 0x{:08X} / 0x{:08X}, vtable slots {} / {}", viewport, r.w0, r.h0, r.w1, r.h1, r.fn_x, r.fn_y,
                    r.slot, r.slot + 1);
      else if (viewport && ++tries == 20)
        REXLOG_WARN("gow2_native_lines: the FViewport keeps 1280x720 ({}) - only the UI scenes' size is scaled", r.why);
    }
  }
  GOW2_UI_JOIN(__imp__, GOW2_UI_VIEWPORT_SIZE)(ctx, base);
  // 0.6.6 (job 2200: the 0.6.6 scale-up changed nothing - the FViewport already is 1920x1080, so this size already
  // was): the UI scenes are authored in pixels of the console's 1280x720 - full-width images are 0..1280 pixels
  // (Position.Value[2] = 1280; santiquiroz's gow2_widescreen.cpp, disc build), text has no auto-scale - so with a
  // 1920x1080 layout space the percent-placed parts fill the screen and the pixel-placed ones stay 720p-sized at the
  // top-left (the pause backdrop x 0..1280, y 70..950). So the scenes lay out in the console's size again (a value
  // above 1280 / 720 is divided by lines / 720) and the scene client's canvas-to-screen matrix is made to map that
  // 1280x720 onto the whole screen (Gow2NativeUiMatrix, checked by projecting the corners).
  if (Gow2NativeLines() && ctx.r3.u32 != 0 && out && REXCVAR_GET(gow2_native_ui_layout720)) {
    const float w0 = uicentre::LoadF(base, out), h0 = uicentre::LoadF(base, out + 4);
    const float k = float(Gow2NativeLines()) / 720.0f;
    // (to-do list 25 Nov: below 720 lines the size is smaller than the console's - scaled up the same way)
    const bool up = k > 1.0f;
    const float w1 = (up ? w0 > 1280.5f : w0 < 1279.5f) ? std::round(w0 / k) : w0;
    const float h1 = (up ? h0 > 720.5f : h0 < 719.5f) ? std::round(h0 / k) : h0;
    uicentre::StoreF(base, out, w1);
    uicentre::StoreF(base, out + 4, h1);
    static std::atomic<bool> told{false};
    if (!told.exchange(true)) REXLOG_INFO("gow2_native_lines: UI scene layout size {}x{} -> {}x{} (console pixels)", w0, h0, w1, h1);
    if (client) Gow2NativeUiMatrix(client, w1, h1, k, base);
  }
  if (!uicentre::On() || ctx.r3.u32 == 0 || !out) return;
  const float w = uicentre::LoadF(base, out), h = uicentre::LoadF(base, out + 4);
  const float w169 = std::round(h * 16.0f / 9.0f / 2.0f) * 2.0f;
  if (!(h > 0.0f) || !(w169 < w)) {  // not wider than 16:9: as the game had it
    uicentre::g_offset_x.store(0.0f);
    return;
  }
  uicentre::g_offset_x.store((w - w169) / 2.0f);
  uicentre::StoreF(base, out, w169);
  static std::atomic<bool> logged{false};
  if (!logged.exchange(true))
    REXLOG_INFO("gow2_ultrawide_ui_centre: UI scenes laid out in {}x{} of {}x{}, from x {}", w169, h, w, h, (w - w169) / 2.0f);
}
// UBOOL GetViewportOrigin(const UUIScene*, FVector2D& out): r5 = out
extern "C" void GOW2_UI_VIEWPORT_ORIGIN(PPCContext& __restrict ctx, uint8_t* base) {
  const uint32_t out = ctx.r5.u32;
  GOW2_UI_JOIN(__imp__, GOW2_UI_VIEWPORT_ORIGIN)(ctx, base);
  if (!uicentre::On() || ctx.r3.u32 == 0 || !out) return;
  const float dx = uicentre::g_offset_x.load();
  if (dx > 0.0f) uicentre::StoreF(base, out, uicentre::LoadF(base, out) + dx);
}

// GitHub #94 (Gears 2 wider than ~2.39:1 trapped at start-up). sub_8281C680 (TU6; disc sub_8280CAB8) places a render
// target in a pool: size = sub_829BABD8(w, h, ...) rounded up to 4 KB (r10) against the pool's capacity `lwz r11,20(r31)`;
// larger -> bl 0x82AC6098 -> the trap. Job 1028: at 32:9 / 360 rows the capacity is 0x1E0000 = 1280 x 384 x 4 (the pool
// is sized from the scene buffer: 360 rows, tiled to 384) and the 8th target is 800 x 800 (0x271000), which fits a
// pool sized from 1280 x 512+ rows (536 = the old clamp) but not this one. The target only borrows the pool's memory
// (`lwz r4,16(r31)` -> sub_829BADF0 sets its base); so a target the pool can't hold gets memory of its own instead:
// one physical allocation per pool, as large as the largest such target (targets in one pool share it, as they share
// the pool), and the check is passed (r11 = r10). Nothing changes for a target that fits.
// Sites (checked against the guest code words before use, else left alone): cmplw cr6,r10,r11 (7F0A5840) then 16 bytes
// on lwz r4,16(r31) (809F0010): TU6 0x8281C718 / 0x8281C728, disc 0x8280CB4C / 0x8280CB5C (job 1028's shape search).
// (gow2_rt_pool_grow is defined above, beside gow2_ultrawide_min_rows, which depends on it - GitHub #137)
namespace rtpool {
struct Extra { uint32_t pool, size, va; };
inline std::mutex g_mutex;
inline Extra g_extra[16];
inline int g_count = 0;
inline thread_local uint32_t t_pool = 0, t_size = 0;  // set by the check hook for the lwz hook right after it
inline bool SiteOk(uint32_t cmp_addr) {
  static std::atomic<int> ok{-1};
  int v = ok.load();
  if (v < 0) {
    rex::Runtime* rt = rex::Runtime::instance();
    const uint8_t* b = rt ? rt->virtual_membase() : nullptr;
    auto w = [&](uint32_t a) { const uint8_t* q = b + a; return (uint32_t(q[0]) << 24) | (uint32_t(q[1]) << 16) | (uint32_t(q[2]) << 8) | q[3]; };
    v = b && w(cmp_addr) == 0x7F0A5840u && w(cmp_addr + 16) == 0x809F0010u ? 1 : 0;
    ok.store(v);
    REXLOG_INFO("gow2_rt_pool: check site {:08X} {}", cmp_addr, v ? "matches" : "does not match this build - left alone");
  }
  return v == 1;
}
// A guest base for `size` bytes, in the form the pool's own base has (virtual 0xA0000000+ or physical). 0 = none.
inline uint32_t BaseFor(uint32_t pool, uint32_t size, uint32_t pool_base) {
  std::lock_guard<std::mutex> l(g_mutex);
  for (int k = 0; k < g_count; ++k)
    if (g_extra[k].pool == pool && g_extra[k].size >= size) return g_extra[k].va;
  auto* ks = REX_KERNEL_STATE();
  auto* mem = ks ? ks->memory() : nullptr;
  rex::memory::BaseHeap* heap = mem ? mem->LookupHeapByType(true, 4096) : nullptr;
  uint32_t va = 0;
  if (!heap || g_count >= 16 ||
      !heap->Alloc(size, 0x10000, rex::memory::kMemoryAllocationReserve | rex::memory::kMemoryAllocationCommit,
                   rex::memory::kMemoryProtectRead | rex::memory::kMemoryProtectWrite, true, &va) || !va)
    return 0;
  const uint32_t base = pool_base >= 0xA0000000u ? va : mem->GetPhysicalAddress(va);
  if (base == UINT32_MAX) return 0;
  g_extra[g_count++] = {pool, size, base};
  REXLOG_INFO("gow2_rt_pool: pool {:08X}: a {:#x}-byte target gets its own memory at {:08X} (pool base {:08X})", pool,
              size, base, pool_base);
  return base;
}
}  // namespace rtpool

void Gow2RtPoolCheck(PPCRegister& r10, PPCRegister& r11, PPCRegister& r28, PPCRegister& r30, PPCRegister& r31) {
#if defined(GOW2_TU6) && GOW2_TU6
  constexpr uint32_t kSite = 0x8281C718;
#else
  constexpr uint32_t kSite = 0x8280CB4C;
#endif
  static std::atomic<int> calls{0}, over{0};
  rtpool::t_pool = rtpool::t_size = 0;
  const bool traps = r10.u32 > r11.u32;
  const int n = calls.fetch_add(1);
  if (n < 24 || (traps && over.fetch_add(1) < 24))
    REXLOG_INFO("gow2_rt_pool: call {} pool {:08X} size {:#x} capacity {:#x}{} (args {:08X} {:08X}, scene rows {})", n,
                r31.u32, r10.u32, r11.u32, traps ? " - too big for the pool" : "", r30.u32, r28.u32,
                REXCVAR_GET(gow2_ultrawide) ? Gow2WideHeight() : 720u);
  if (!traps || !REXCVAR_GET(gow2_rt_pool_grow) || !rtpool::SiteOk(kSite)) return;
  rtpool::t_pool = r31.u32;
  rtpool::t_size = r10.u32;
  r11.u64 = r10.u32;  // the check passes (ble taken); the base is replaced right after
}
// After `lwz r4,16(r31)`: the pool's base, replaced for a target the check hook let through.
void Gow2RtPoolBase(PPCRegister& r4, PPCRegister& r31) {
  if (!rtpool::t_size || rtpool::t_pool != r31.u32) return;
  const uint32_t size = rtpool::t_size;
  rtpool::t_pool = rtpool::t_size = 0;
  if (const uint32_t base = rtpool::BaseFor(r31.u32, size, r4.u32)) r4.u64 = base;
  else REXLOG_ERROR("gow2_rt_pool: no memory for a {:#x}-byte target - it overlaps the pool's neighbour", size);
}

// Stage 6 Horde crash (notes/58, jobs 206-208): about 2 s into Horde's first wave countdown the main thread reads through
// a null pointer in sub_828307A0 (`lwz r11,4(r4)` then `lwz r9,4(r11)`), called from sub_82826EC8 with r4 = the
// caller's field at +1004. Same on the SDK reference, so not a drawing problem. This hook (the function's first
// instruction) logs the arguments when that pointer is null; --gow2_patch_horde_guard makes the function return at
// once then (a test of what follows, not a fix).
REXCVAR_DEFINE_BOOL(gow2_patch_horde_guard, false, "Gears2",
                    "Test only: sub_828307A0 returns at once when its second argument's +4 pointer is null (Horde crash, "
                    "notes/58)");
static uint8_t* g_gow2_membase = nullptr;
static uint32_t Gow2Load32(uint32_t a) {
  const uint8_t* p = g_gow2_membase + a;
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}
static bool Gow2Readable(uint32_t a) { return a >= 0x10000u && a < 0xFFFF0000u; }

bool Gow2HordeGuard(PPCRegister& r3, PPCRegister& r4) {
  if (!g_gow2_membase) return false;
  const uint32_t a = r4.u32;
  if (Gow2Readable(a) && Gow2Readable(Gow2Load32(a + 4))) return false;
  static std::atomic<uint32_t> n{0};
  const uint32_t i = n.fetch_add(1, std::memory_order_relaxed) + 1;
  if (i <= 20) {
    std::string words;
    if (Gow2Readable(a))
      for (uint32_t k = 0; k < 8; ++k) {
        char w[12];
        std::snprintf(w, sizeof(w), " %08X", Gow2Load32(a + 4 * k));
        words += w;
      }
    const uint32_t self = r3.u32;
    REXLOG_INFO("gow2_horde_guard: #{} at swap {}: sub_828307A0(r3 {:08X} vtable {:08X}, r4 {:08X}) - r4+4 is not a "
                "pointer; r4 words:{}{}",
                i, XenosSwapCount(), self, Gow2Readable(self) ? Gow2Load32(self) : 0u, a, words.empty() ? " (unreadable)" : words,
                REXCVAR_GET(gow2_patch_horde_guard) ? " -> returning" : "");
  }
  return REXCVAR_GET(gow2_patch_horde_guard);
}

void Gow2ShadowCap(PPCRegister& r31, PPCRegister& r22) {   // after `mr r31,r22` at 0x8273C920
  const int32_t cap = REXCVAR_GET(gow2_shadow_cap);
  if (cap <= 0 || int32_t(r22.u32) < cap) return;
  static std::atomic<bool> logged{false};
  if (!logged.exchange(true)) REXLOG_INFO("gow2_shadow_cap: more than {} dynamic shadows in a view - the rest share the last slot", cap);
  r31.u64 = uint32_t(cap - 1);
  r22.u64 = uint32_t(cap - 1);
}
static void ShadowValueCap(PPCRegister& r11) {
  const int32_t cap = REXCVAR_GET(gow2_shadow_value_cap);
  if (cap <= 0 || int32_t(r11.u32) <= cap) return;
  static std::atomic<bool> logged{false};
  if (!logged.exchange(true)) REXLOG_INFO("gow2_shadow_value_cap: per-light shadow default {} -> {}", int32_t(r11.u32), cap);
  r11.u64 = uint32_t(cap);
}
void Gow2ShadowValueCapA(PPCRegister& r11) { ShadowValueCap(r11); }   // after `lwz r11,560(r26)` at 0x82748038
void Gow2ShadowValueCapB(PPCRegister& r11) { ShadowValueCap(r11); }   // after `lwz r11,560(r25)` at 0x827485BC
void Gow2PatchAniso16(PPCRegister& r5) {
  if (!REXCVAR_GET(gow2_patch_aniso16)) return;
  static bool logged = false;
  if (!logged) { logged = true; REXLOG_INFO("gow2_patch_aniso16: anisotropy {} -> 16", r5.u32); }
  r5.u64 = 16;
}

void Gow2PatchCoalescedResult(PPCRegister& r3) {
  if (REXCVAR_GET(gow2_patch_skip_coalesced_check)) r3.u64 = 0;
}

bool Gow2PatchCoalescedSkip() {
  if (!REXCVAR_GET(gow2_patch_skip_coalesced_check)) return false;
  static bool logged = false;
  if (!logged) { logged = true; REXLOG_INFO("gow2_patch_skip_coalesced_check: hash check skipped"); }
  return true;  // return_on_true: the function returns before its prologue
}

// Writes a big-endian float into the loaded image (.rdata may be mapped read-only on the host: lift that for the write).
static void Gow2WriteGuestFloat(rex::Runtime* runtime, uint32_t addr, float value, const char* what) {
  uint8_t* p = runtime->memory()->TranslateVirtual<uint8_t*>(addr);
  uint32_t old_bits = 0, bits = 0;
  std::memcpy(&bits, &value, 4);
  for (int i = 0; i < 4; ++i) old_bits = (old_bits << 8) | p[i];
  float old_value;
  std::memcpy(&old_value, &old_bits, 4);
  // Linux port: rex::memory::Protect (VirtualProtect / mprotect). mprotect needs a page-aligned start, which the POSIX
  // Protect does not do itself: without the write unlocked the store below faults (guest access violation, ultrawide).
  const size_t page = rex::memory::page_size();
  const uintptr_t first = reinterpret_cast<uintptr_t>(p) & ~uintptr_t(page - 1);
  const size_t span = ((reinterpret_cast<uintptr_t>(p) + 4 - first) + page - 1) & ~(page - 1);
  rex::memory::PageAccess old_access = rex::memory::PageAccess::kReadOnly;
  if (!rex::memory::Protect(reinterpret_cast<void*>(first), span, rex::memory::PageAccess::kReadWrite, &old_access)) {
    REXLOG_WARN("{}: {:08X} could not be unlocked - left at {}", what, addr, old_value);
    return;
  }
  for (int i = 0; i < 4; ++i) p[i] = uint8_t(bits >> (24 - 8 * i));
  rex::memory::Protect(reinterpret_cast<void*>(first), span, old_access, nullptr);
  REXLOG_INFO("{}: {:08X} {} -> {}", what, addr, old_value, value);
}

// GitHub #132 (ultrawide: the camera sits higher than at 16:9 - Marcus lower in the frame, cut at the chest).
// The camera's native view offset (disc sub_82886238, run every frame) picks a viewport type from the viewport's shape
// (sub_82527760): X / Y strictly between the .rdata floats 1.7677778 and 1.7877778 (16:9 +- 0.01; disc 0x821D0D20 /
// 0x821D0D1C, read only there, 0x828862C0 / 0x828862D0) is widescreen (CVT_16to9_*), anything else CVT_4to3_* - so
// every ultrawide shape got the 4:3 camera. GearGame.xxx's defaults add ViewOffset_ViewportAdjustments[CVT_4to3_Full]
// to the camera offset: Z +17 (GameplayCam_Default), +25 (Cover), +3 (Targeting): the camera 17 units higher. That
// matches Shagg's 16:9 / 21:9 shots (JacintoMed lobby): with the 16:9 shot mapped to 21:9 (x 0.761 about the centre,
// exact Hor+), the back wall lands ~10 px high and Marcus (~150 units away) 56 px high; 17 units explains both.
// The property is not config (flags 0x3), so no ini edit reaches it. Fix: with --gow2_ultrawide the upper bound
// becomes the ultrawide shape's aspect + 0.05, so the full-screen ultrawide viewport counts as widescreen like 16:9.
// The pair is found by value in .rdata (one copy on the disc; TU6 moves .rdata) and written only if found exactly once.
static void Gow2UltrawideCameraViewportType(rex::Runtime* runtime) {
  const uint8_t* image = runtime->virtual_membase() + 0x82000000u;
  uint32_t lo = 0, hi = 0;  // .rdata, from the PE header (little-endian)
  if (image[0] == 'M' && image[1] == 'Z') {
    uint32_t pe = 0;
    std::memcpy(&pe, image + 0x3C, 4);
    if (pe > 0 && pe < 0x1000 && std::memcmp(image + pe, "PE\0\0", 4) == 0) {
      uint16_t sections = 0, opt = 0;
      std::memcpy(&sections, image + pe + 6, 2);
      std::memcpy(&opt, image + pe + 20, 2);
      for (uint32_t i = 0; i < sections && i < 32; ++i) {
        const uint8_t* s = image + pe + 24 + opt + 40 * i;
        if (std::memcmp(s, ".rdata", 7) == 0) {
          uint32_t vsize = 0, va = 0;
          std::memcpy(&vsize, s + 8, 4);
          std::memcpy(&va, s + 12, 4);
          lo = va, hi = va + vsize;
        }
      }
    }
  }
  static const uint8_t kPair[8] = {0x3F, 0xE4, 0xD5, 0xE7, 0x3F, 0xE2, 0x46, 0x8B};  // 1.7877778f, 1.7677778f (BE)
  uint32_t found = 0, count = 0;
  for (uint32_t o = lo; hi > lo && hi < 0x02000000u && o + 8 <= hi; o += 4)
    if (std::memcmp(image + o, kPair, 8) == 0) found = 0x82000000u + o, ++count;
  if (count != 1) {
    REXLOG_INFO("gow2_ultrawide: camera viewport bounds not found ({} copies in .rdata {:08X}-{:08X}) - left alone "
                "(GitHub #132)", count, 0x82000000u + lo, 0x82000000u + hi);
    return;
  }
  Gow2WriteGuestFloat(runtime, found, float(1280.0 / Gow2WideHeight() + 0.05),
                      "gow2_ultrawide: camera widescreen upper bound (GitHub #132: no 4:3 camera offset)");
}

void Gow2ApplyDataPatchesIfRequested(rex::Runtime* runtime) {
  if (!runtime || !runtime->memory()) return;
  g_gow2_membase = runtime->virtual_membase();
  if (REXCVAR_GET(gow2_patch_show_fps)) {
    for (uint32_t addr : {gow2::addr::kShowFpsFlag, gow2::addr::kShowFrameTimeFlag}) {
      *runtime->memory()->TranslateVirtual<uint8_t*>(addr) = 1;
    }
    REXLOG_INFO("gow2_patch_show_fps: FPS and frame-time display flags set");
  }
  if (REXCVAR_GET(gow2_ultrawide)) {
    Gow2WriteGuestFloat(runtime, gow2::addr::kWidescreenAspect, Gow2WideHeight() == 550 ? 2.33333f : float(1280.0 / Gow2WideHeight()),
                        "gow2_ultrawide: widescreen aspect");
    Gow2UltrawideCameraViewportType(runtime);
    // Job 200: the front buffer itself becomes 1280x550 (x the resolution scale). Show it at that shape (letterboxed in
    // a window of another shape) rather than Canary's way (letterbox off, which is right only in a 21:9 window).
    const bool a = rex::cvar::SetFlagByName("gow2_present_frame_aspect", "true");
    REXLOG_INFO("gow2_ultrawide: present at the front buffer's own shape {}", a);
  }
}

// Patch 0066 (Shagg 19:09-19:23: build new chapters' shaders behind the loading screen): UE3's shader constructors,
// after each has copied the shader's microcode into its own allocation (disassembled from the image dumps;
// gow2_manifest.toml / gow2_manifest_tu6.toml):
//  - pixel shader 82809A38 (TU6 82819608): at 82809BBC (TU6 82819790) `stw r30,8(r31)`, r6 = the microcode it just
//    stored at header +24 (stw r6,0x18(r30)), r27 = its size in bytes (lwz r27,8(blob));
//  - vertex shader 828098D0 (TU6 82819440): at 82809A20 (TU6 82819594) `bl 829831F0` (the XDK's vertex-shader
//    header init, notes/29), r4 = the microcode, r28 = its size in bytes.
// The renderer translates each one and has the driver build it before its first draw (XenosGuestShaderCreated).
void Gow2ShaderCreatedPixel(PPCRegister& r6, PPCRegister& r27) { XenosGuestShaderCreated(false, r6.u32, r27.u32); }
void Gow2ShaderCreatedVertex(PPCRegister& r4, PPCRegister& r28) { XenosGuestShaderCreated(true, r4.u32, r28.u32); }

REXCVAR_DEFINE_BOOL(cogbox_test_skip_movies, false, "COGBox",
                    "TEST ONLY (scripted test runs): no full-screen movies - the engine's own [FullScreenMovie] "
                    "bForceNoMovies, so the logos, the loading movie and every pre-rendered (.bik) cutscene are passed as "
                    "if skipped and a run reaches gameplay without button presses. In-engine (real-time) cutscenes still "
                    "play. Not for players: loading screens go black.");
REXCVAR_DECLARE(std::string, ue3_ini_edits);  // layer 2 config_install.cpp
void Gow2AddTestIniEdits() {
  if (!REXCVAR_GET(cogbox_test_skip_movies)) return;
  rex::cvar::SetFlagByName("ue3_ini_edits", "Xe-GearEngine.ini|FullScreenMovie|bForceNoMovies=True;" + REXCVAR_GET(ue3_ini_edits));
  REXLOG_INFO("cogbox_test_skip_movies: full-screen movies off (bForceNoMovies) - test runs only");
}

// GitHub #90 (French / Italian voices fall back to English): logging only, nothing changes. Every file the game opens
// whose name looks localized (_LOC_, _FRA, _ITA, _DEU, _ESN, _INT, or a .int/.fra/.ita/.deu/.esn file) is logged with
// the language the runtime was given (--user_language), the first 200 of them, so a report shows which language's
// packages the game asked for.
REXCVAR_DEFINE_BOOL(gow2_loc_log, true, "Gears2", "GitHub #90: log the localized files the game opens (first 200)");

void Ue3ShaderPrebuildChainFileOpened(void (*listener)(std::string_view, const std::filesystem::path*));  // shader_prebuild.cpp

namespace {
std::atomic<int> g_loc_log_lines{0};
constexpr int kLocLogMax = 200;

bool Gow2ContainsNoCase(std::string_view s, std::string_view needle) {  // needle in lower case
  for (size_t i = 0; i + needle.size() <= s.size(); ++i) {
    size_t k = 0;
    while (k < needle.size() && std::tolower(static_cast<unsigned char>(s[i + k])) == needle[k]) ++k;
    if (k == needle.size()) return true;
  }
  return false;
}
bool Gow2EndsWithNoCase(std::string_view s, std::string_view tail) {  // tail in lower case
  if (s.size() < tail.size()) return false;
  for (size_t i = 0; i < tail.size(); ++i)
    if (std::tolower(static_cast<unsigned char>(s[s.size() - tail.size() + i])) != tail[i]) return false;
  return true;
}
bool Gow2LooksLocalized(std::string_view path) {
  const size_t slash = path.find_last_of("\\/");
  const std::string_view name = slash == std::string_view::npos ? path : path.substr(slash + 1);
  for (const std::string_view tag : {"_loc_", "_fra.", "_ita.", "_deu.", "_esn.", "_int."})
    if (Gow2ContainsNoCase(name, tag)) return true;
  for (const std::string_view ext : {".int", ".fra", ".ita", ".deu", ".esn"})
    if (Gow2EndsWithNoCase(name, ext)) return true;
  return false;
}
// GitHub #103 (Japanese Gears 2: movie voices stay English, with the Japanese disc's own .bik files): logging only. The
// movie's language is not the file - the installed movies match the Japanese disc byte for byte - so it is the sound
// track the engine asks Bink for. The first 40 .bik opens are logged with the audio tracks the header lists (count,
// track IDs, sample rate, stereo), so a Japanese player's log shows whether a Japanese track is in the file and which ID
// it has; picking it needs that ID and the address of this build's Bink track choice (BinkSetSoundTrack / the BinkOpen
// track flag), which nobody has yet. Header layout as FFmpeg's Bink demuxer reads it (little-endian).
void Gow2LogBinkTracks(std::string_view guest_path, const std::filesystem::path* host_path) {
  static std::atomic<int> lines{0};
  if (!host_path || lines.fetch_add(1, std::memory_order_relaxed) >= 40) return;
  auto le32 = [](const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; };
  uint8_t h[256] = {};
  size_t got = 0;
#ifdef _WIN32
  if (FILE* fp = _wfopen(host_path->c_str(), L"rb")) {
#else
  if (FILE* fp = std::fopen(host_path->c_str(), "rb")) {
#endif
    got = std::fread(h, 1, sizeof(h), fp);
    std::fclose(fp);
  }
  if (got < 44 || !((h[0] == 'B' && h[1] == 'I' && h[2] == 'K') || (h[0] == 'K' && h[1] == 'B' && h[2] == '2'))) {
    REXLOG_INFO("gow2_movie_log: opened {} - not a Bink header we know ({} bytes read)", guest_path, got);
    return;
  }
  const uint32_t n = le32(h + 40);
  // Bink 1 revisions before 'k': the track table follows at once; 'BIKk' and later have 4 more bytes first, Bink 2
  // ('KB2a', Gears 3 / Judgment) 8 (measured: with 4 the IDs read 1..n and a size - ticket 1).
  const size_t extra = h[0] == 'K' ? 8 : (h[3] >= 'k' ? 4 : 0);
  std::string tracks;
  if (n <= 16 && got >= 44 + extra + 12 * size_t(n)) {
    const uint8_t* info = h + 44 + extra + 4 * n;  // past each track's largest-packet size
    const uint8_t* ids = info + 4 * n;
    for (uint32_t i = 0; i < n; ++i) {
      const uint32_t rate = uint32_t(info[4 * i]) | uint32_t(info[4 * i + 1]) << 8;
      const uint32_t flags = uint32_t(info[4 * i + 2]) | uint32_t(info[4 * i + 3]) << 8;
      tracks += (i ? ", " : " [") + std::string("id ") + std::to_string(le32(ids + 4 * i)) + " " + std::to_string(rate) +
                " Hz" + ((flags & 0x2000) ? " stereo" : " mono");
    }
    if (n) tracks += "]";
  } else {
    tracks = " (track table not read)";
  }
  char raw[3 * 32 + 1] = {};   // the bytes from the track count on, in case this revision's layout differs
  for (size_t i = 0; i < 32 && 40 + i < got; ++i) std::snprintf(raw + 3 * i, 4, "%02X ", h[40 + i]);
  REXLOG_INFO("gow2_movie_log: opened {} - Bink {}{}{}{}, {} audio track(s){} (user_language {}, voice {}) raw@40: {}", guest_path,
              char(h[0]), char(h[1]), char(h[2]), char(h[3]), n, tracks, rex::cvar::GetFlagByName("user_language"),
              rex::cvar::GetFlagByName("ue3_voice_language"), raw);
}

void Gow2OnFileOpenedLoc(std::string_view guest_path, const std::filesystem::path* host_path) {
  if (Gow2EndsWithNoCase(guest_path, ".bik")) {   // GitHub #103
    Gow2LogBinkTracks(guest_path, host_path);
    return;
  }
  if (!Gow2LooksLocalized(guest_path)) return;
  const int n = g_loc_log_lines.fetch_add(1, std::memory_order_relaxed);
  if (n >= kLocLogMax) return;
  // 0.4.5 (#90): also the file actually served - with --ue3_voice_language its twin in the voice language
  REXLOG_INFO("gow2_loc_log: opened {} -> {} (user_language {}, voice {}){}", guest_path,
              host_path ? rex::path_to_utf8(host_path->filename()) : std::string("?"), rex::cvar::GetFlagByName("user_language"),
              rex::cvar::GetFlagByName("ue3_voice_language"), n + 1 == kLocLogMax ? " - last line of this log (200)" : "");
}
}  // namespace

void Gow2InstallLocLogIfRequested() {
  if (!REXCVAR_GET(gow2_loc_log)) return;
#if defined(REX_FILESYSTEM_FILE_OPEN_OBSERVER)
  Ue3ShaderPrebuildChainFileOpened(&Gow2OnFileOpenedLoc);  // through the shader reader's observer (either order works)
  REXLOG_INFO("gow2_loc_log: on - user_language {}; localized files the game opens are logged (GitHub #90, first {})",
              rex::cvar::GetFlagByName("user_language"), kLocLogMax);
#else
  REXLOG_WARN("gow2_loc_log: this SDK has no file-open observer (SDK patch 32); localized files are not logged");
#endif
}

// HUD at true 1080p (same fix in all four games; Discord "small UI with DLSS Performance from 1080p",
// GitHub #426): the in-game HUD is drawn on a UCanvas in screen pixels with the console's piece sizes - 2/3 size at 1080
// lines. Gears 2 TU6 (disc build unchanged): UGameViewportClient::Draw sub_8252C640 calls the canvas update sub_8263EAE0 (sizes at +100 / +104, clip floats +72 / +76) and pushes the HUD transform with sub_8263BBA0 (matrix at r1+432).
// For that one Update the canvas size (+100 / +104) is divided by lines / 720 and the matrix of the push
// right after it gets rows 0 / 1 times lines / 720; the pop after the HUD restores the transform.
REXCVAR_DEFINE_BOOL(gow2_native_hud_layout720, true, "Gears2",
                    "With --gow2_native_lines: the in-game HUD lays out in the console's 1280x720 and is scaled to the "
                    "screen (off = the HUD in screen pixels, smaller, as in 0.6.6 / 0.6.7)");
#if defined(GOW2_TU6) && GOW2_TU6
namespace {
uint32_t gow2_HudLines() {
  const int32_t v = REXCVAR_GET(gow2_native_lines);
  return (v >= 240 && v != 720 && v <= 4320) ? uint32_t(v) : 0u;   // to-do list 25 Nov: below 720 too
}
}  // namespace
namespace {
constexpr uint32_t kgow2_HudUpdateRet = 0x8252E01Cu, kgow2_HudPushRet = 0x8252E098u;
thread_local bool t_gow2_hud_scaled = false;
float gow2_HudLoadF(const uint8_t* base, uint32_t a) {
  const uint32_t v = ue3::native_viewport::Load32(base, a);
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}
void gow2_HudStore32(uint8_t* base, uint32_t a, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(base + a, &v, 4);
}
void gow2_HudStoreF(uint8_t* base, uint32_t a, float f) {
  uint32_t v;
  std::memcpy(&v, &f, 4);
  gow2_HudStore32(base, a, v);
}
}  // namespace
extern "C" void __imp__sub_8263EAE0(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_8263EAE0(PPCContext& __restrict ctx, uint8_t* base) {  // UCanvas::Update
  const uint32_t canvas = ctx.r3.u32;
  const uint32_t lines = gow2_HudLines();
  if (uint32_t(ctx.lr) == kgow2_HudUpdateRet && lines && lines != 720u && REXCVAR_GET(gow2_native_hud_layout720) &&
      ue3::native_viewport::InHeap(canvas) && ue3::obj::Readable(canvas + 100u, 8)) {
    const uint32_t w0 = ue3::native_viewport::Load32(base, canvas + 100u), h0 = ue3::native_viewport::Load32(base, canvas + 104u);
    if (w0 >= 64u && w0 <= 16384u && h0 >= 64u && h0 <= 16384u) {
      const uint32_t w1 = (w0 * 720u + lines / 2u) / lines, h1 = (h0 * 720u + lines / 2u) / lines;
      gow2_HudStore32(base, canvas + 100u, w1);
      gow2_HudStore32(base, canvas + 104u, h1);
      t_gow2_hud_scaled = true;
      static std::atomic<int> told{0};
      if (told.fetch_add(1) < 4)
        REXLOG_INFO("gow2_native_hud_layout720: HUD canvas 0x{:08X} {}x{} -> {}x{} (console pixels, scaled x{:.3f})", canvas,
                    w0, h0, w1, h1, double(lines) / 720.0);
    }
  }
  __imp__sub_8263EAE0(ctx, base);
}
extern "C" void __imp__sub_8263BBA0(PPCContext& __restrict ctx, uint8_t* base);
extern "C" void sub_8263BBA0(PPCContext& __restrict ctx, uint8_t* base) {  // FCanvas::PushRelativeTransform
  if (uint32_t(ctx.lr) == kgow2_HudPushRet) {
    if (t_gow2_hud_scaled && ue3::obj::Readable(ctx.r4.u32, 64)) {
      const uint32_t m = ctx.r4.u32;
      const float k = float(gow2_HudLines()) / 720.0f;
      for (uint32_t i = 0; i < 8; ++i) gow2_HudStoreF(base, m + 4u * i, gow2_HudLoadF(base, m + 4u * i) * k);
      static std::atomic<int> told{0};
      if (told.fetch_add(1) < 4)
        REXLOG_INFO("gow2_native_hud_layout720: HUD transform x{:.3f} at origin ({}, {})", k, gow2_HudLoadF(base, m + 48u),
                    gow2_HudLoadF(base, m + 52u));
    }
    t_gow2_hud_scaled = false;
  }
  __imp__sub_8263BBA0(ctx, base);
}
#endif  // GOW2_TU6

// perf072 (outside research: santiquiroz/gears-of-war-2-pc-port src/gow2_idle_worker.cpp, BSD-3, disc addresses
// sub_823348E0 / Sleep sub_82AA85B8 / return 0x82334B14; their measurement: at 30 fps the game's CPU 166% -> 69% of a
// core, on 4 cores unlocked 150 -> 184 fps): the engine's queued-work thread polls its queue and the clock in a loop and,
// when the queue is empty, calls Sleep(0) - a yield, so it spins a whole core. In TU6 the loop is sub_823452E0 (same
// size, 0x2C8, and the call at the same offset as the disc's) calling Sleep = sub_82AC2AE0 (li r4,0; b SleepEx
// sub_82ACC2C0, the one caller of KeDelayExecutionThread) from 0x82345510. That one call sleeps 1 ms instead (the
// process timer resolution is already the finest, patch 0087). Every other Sleep caller is untouched.
REXCVAR_DEFINE_BOOL(gow2_idle_worker_sleep, true, "Gears2",
                    "The engine's queued-work thread sleeps 1 ms when its queue is empty instead of yielding in a loop "
                    "(which keeps a whole CPU core busy). false = the game's own Sleep(0)");
REXCVAR_DEFINE_INT32(gow2_idle_worker_spin_us, 200, "Gears2",
                     "With --gow2_idle_worker_sleep: microseconds the queued-work thread keeps yielding after it last "
                     "had work before it starts sleeping 1 ms per look (new work then waits no timer tick). 0 = sleep "
                     "at once, as 0.7.0");
#if defined(GOW2_TU6) && GOW2_TU6
extern "C" void __imp__sub_82AC2AE0(PPCContext& ctx, uint8_t* base);
extern "C" void sub_82AC2AE0(PPCContext& ctx, uint8_t* base) {
  static const bool idle_sleep = REXCVAR_GET(gow2_idle_worker_sleep);
  if (idle_sleep && ctx.r3.u32 == 0 && static_cast<uint32_t>(ctx.lr) == 0x82345514u) {
    static std::atomic<bool> logged{false};
    static const int64_t spin_us = std::clamp(REXCVAR_GET(gow2_idle_worker_spin_us), 0, 100000);
    if (!logged.exchange(true))
      REXLOG_INFO("gow2_idle_worker_sleep: the queued-work thread sleeps 1 ms when idle (after {} us of yielding)", spin_us);
    // Review B: yield (the game's own Sleep(0)) for the first spin_us after the loop last had work, then 1 ms sleeps.
    thread_local ue3::idle_spin::State spin;
    if (ue3::idle_spin::ShouldSleep(spin, ue3::idle_spin::NowUs(), spin_us))
      ctx.r3.u64 = 1;  // Sleep(1) through the game's own path (SleepEx -> KeDelayExecutionThread)
    __imp__sub_82AC2AE0(ctx, base);
    ue3::idle_spin::NoteExit(spin, ue3::idle_spin::NowUs());
    return;
  }
  __imp__sub_82AC2AE0(ctx, base);
}
#endif  // GOW2_TU6

// GitHub #554 / #542: the sound stops after 10-15 minutes (Steam Deck / Linux) while the game runs on, until a restart.
// The runtime's audio worker runs the game's render callback (sub_8296E8A8, the game's XAudio render driver client) once
// for every frame the output plays. With hardware voices playing it sets the mixer thread's wake event (0x83128B28),
// then waits for "mix done" (0x83128B04) or the DPC's event (0x83128B48) - with NO timeout, while it holds a critical
// section (0x830F8A54). One lost wake-up and the callback never returns: no more frames reach the output, the worker
// has no credits left, the game plays on in silence. Fix: that one wait gets a timeout (--gow2_audio_mixer_wait_ms,
// 250 ms: long enough that a load hitch does not trip it, a normal mix takes well under one 5.3 ms frame). A timed-out wait returns
// STATUS_TIMEOUT, which the game's own code treats like "mix done": the frame is handed to the output, the lock is let
// go and the next frame sets the wake event again, so the mixer resumes - a short gap instead of silence for good.
// 0 = the game's own wait (no timeout). Sites: `li r3,2` at 0x8296E944 (r9 = the timeout pointer, NULL there; the
// 8 bytes at r1+0x58 are unused by sub_8296E8A8 - objects at +0x50 / +0x54, wait blocks from +0x60) and the result
// check `cmpwi cr6,r3,1` at 0x8296E94C.
REXCVAR_DEFINE_INT32(gow2_audio_mixer_wait_ms, 250, "Gears2",
                     "GitHub #554: longest wait (ms) of the game's audio callback for its mixer before it hands the "
                     "frame on anyway; stops the sound going silent for good after a lost wake-up. 0 = the game's own "
                     "(waits for ever)");

void Gow2AudioMixerWaitTimeout(PPCRegister& r1, PPCRegister& r9) {   // after `li r3,2` at 0x8296E944
  const int32_t ms = REXCVAR_GET(gow2_audio_mixer_wait_ms);
  if (ms <= 0 || r9.u32 != 0) return;   // off, or the game passed a timeout of its own (it never does in TU6)
  auto* rt = rex::Runtime::instance();
  if (!rt) return;
  const uint32_t slot = r1.u32 + 0x58;
  // relative timeout: negative, in 100 ns units, big-endian 64-bit
  const int64_t t = -int64_t(std::min(ms, 10000)) * 10000;
  uint8_t* p = rt->virtual_membase() + slot;
  for (int i = 0; i < 8; ++i) p[i] = uint8_t(uint64_t(t) >> (56 - 8 * i));
  r9.u64 = slot;
}

void Gow2AudioMixerWaitResult(PPCRegister& r3) {   // `cmpwi cr6,r3,1` at 0x8296E94C, before it
  if (r3.u32 != 0x102u) return;   // STATUS_TIMEOUT
  static std::atomic<uint64_t> s_timeouts{0};
  const uint64_t n = s_timeouts.fetch_add(1) + 1;
  if (n <= 3 || n % 100 == 0)
    REXLOG_WARN("gow2_audio_mixer_wait_ms: the game's audio mixer did not answer within {} ms - the frame goes to the "
                "output anyway so the sound keeps going (GitHub #554; {} time(s) so far)",
                REXCVAR_GET(gow2_audio_mixer_wait_ms), n);
}

// GitHub #525: depth of field without its blur. In these games depth of field, bloom and the colour grading are one
// post-process pass, so DepthOfField=False also drops the grading (a brighter, cleaner picture). This leaves the pass on
// and only zeroes the two blur limits the engine sends to its shader (FDOFShaderParameters: MinMaxBlurClamp x = the
// most near blur, y = the most far blur; PackedParameters - focus distance, radius, exponent - untouched), so nothing
// is blurred and the grading and bloom stay. Found by decompiling the parameter set in each game (same function, four
// builds). Launcher: Depth of field "On - no blur".
// Site: the DOF parameter set (sub_822E27E8, after its bind sub_822E2770): f4 / f5 = the near / far blur limits.
REXCVAR_DEFINE_BOOL(gow2_dof_no_blur, false, "Gears2",
                    "GitHub #525: depth of field stays on (colour grading and bloom kept) but blurs nothing");
void Gow2DofNoBlur(PPCRegister& f4, PPCRegister& f5) {   // first instruction of sub_822E27E8
  static const bool on = REXCVAR_GET(gow2_dof_no_blur);
  if (!on) return;
  f4.f64 = 0.0;
  f5.f64 = 0.0;
}
