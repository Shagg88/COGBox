// Layer 0 (Xbox 360 GPU core and game-free tooling). Nothing here may include layer 1-3 headers.
// Developer tools that work for any 360 title: crash report, scripted gamepad, image dump.
#pragma once

#include <filesystem>
#include <cstddef>
#include <cstdint>
#include <string>

namespace rex { class Runtime; }
namespace rex::system { class XThread; }
namespace rex::graphics { class DrawObserver; class RegisterFile; struct ObservedIndexBuffer; }
namespace rex::ui { class ImGuiDrawer; class ImmediateDrawer; class Window; }

// Crash report (unwound stack, every thread's state and stack, minidump) for unhandled host exceptions, written by a
// helper thread made here without CRT / heap / logger locks (GitHub #286); --gow2_crash_dir, --gow2_crash_test.
void XenosInstallCrashHandler();
// A line the next crash report prints under "notes:" (e.g. a game file the start-up scan found damaged), so a report
// whose stack is deep in the game's own code still says what was wrong. Thread-safe; the first 16 notes are kept.
void XenosCrashNote(const std::string& note);
// Patch 0131: a description of the PC (Windows / Wine, CPU, memory, graphics cards and drivers, screens, controllers,
// build, command line) at the top of the log. system_report.cpp.
void XenosLogSystemReport(const char* game);
// Patch 0135 (latency_reflex.cpp): NVIDIA Reflex when --gow2_reflex is on and the build has NVAPI. Install once at
// start-up; the renderer hands over its D3D12 device and reports each submitted frame.
void XenosLatencyInstall();
void XenosLatencySetDevice(void* d3d12_device);
void XenosLatencyFrameSubmitted();
// Patch 0146 (renderer/frame_generation.cpp): frame generation (--gow2_frame_generation). XenosLatencyInstall calls it, so
// every game that installs the latency tools gets it.
void XenosFrameGenerationInstall();
// Patch 0147: frame generation step 3. The renderer asks whether to hand over inputs, then for each image it writes
// into the presenter (the guest-output texture, ID3D12Resource*) gives that frame's inputs, or null when the frame has
// no 3D scene (frame generation pauses). Depth / motion are ID3D12Resource* in NON_PIXEL_SHADER_RESOURCE state, at the
// render size, kept unchanged until the same guest-output texture is written again.
struct XenosFgFrame {
  void* depth = nullptr;   // R32F, guest convention (0 near .. 1 far)
  void* motion = nullptr;  // R16G16F, previous minus current position, render pixels
  uint32_t width = 0, height = 0;
  float jitter_x = 0.0f, jitter_y = 0.0f;
  float vertical_fov = 1.0f, camera_near = 10.0f, camera_far = 100000.0f, frame_ms = 16.7f;
  bool reset = true, infinite = false;
  uint64_t frame = 0;      // the renderer's frame number (a gap = an image that was never shown)
  float camera_position[3] = {}, camera_up[3] = {}, camera_right[3] = {}, camera_forward[3] = {};
  // Patch 0148 (--gow2_frame_generation_hudless): the presented image as it was before the HUD, in the format
  // XenosFrameGenerationHudlessFormat names, at the presented size; NON_PIXEL_SHADER_RESOURCE; null = none this frame.
  void* hudless = nullptr;
  uint32_t hudless_width = 0, hudless_height = 0;
};
bool XenosFrameGenerationWanted();
// Patch 0148: 0 = no HUD-less image wanted; 1 = R8G8B8A8_UNORM, 2 = R10G10B10A2_UNORM (the back buffer's format);
// 3 = an R8G8B8A8_UNORM texture holding B8G8R8A8 bytes (red/blue swapped) for a B8G8R8A8_UNORM back buffer.
uint32_t XenosFrameGenerationHudlessFormat();
// Patch 0148: the size of the last frame's generation rectangle (where the presenter showed the image in the back
// buffer; the HUD-less image must be exactly this size); false = none yet.
bool XenosFrameGenerationHudlessSize(uint32_t& width, uint32_t& height);
void XenosFrameGenerationSetInputs(void* guest_output_resource, const XenosFgFrame* frame);
// The renderer destroyed and made again a slot's depth / motion / HUD-less textures: frames handed over before this
// name freed images (Vulkan frame generation stops re-sending its last frame). Only the Vulkan path acts on it.
void XenosFrameGenerationSlotsRecreated();
// --gow2_input_script: a scripted gamepad for unattended tests.
void XenosAddScriptPadIfRequested(rex::Runtime* runtime);
// --gow2_dump_image: write the loaded game image for tools/scan_vtables.py.
void XenosDumpImageIfRequested(rex::Runtime* runtime);
// --gow2_draw_stats=N: log per-frame draw/copy counts every N frames (uses SDK patch 2, the draw observer).
void XenosInstallDrawStatsIfRequested();
// The one SDK draw observer is a hub in layer 0; tools register with it (before the game starts).
void XenosRegisterDrawObserver(rex::graphics::DrawObserver* observer);
// Shagg 3 Nov: save the next finished frame to Pictures\COGBox\<game> (the backslash key; frame_capture.cpp).
void XenosRequestScreenshot();
// To-do 8 (--gow2_screenshot_presented): the renderer reads back the image as presented for the screenshot key.
// SetPresented(true): the screenshot observer no longer takes a frame image; the renderer takes the request (true once
// per press - it clears it) and hands the pixels (RGB10A2 words) to XenosSaveScreenshot.
void XenosScreenshotSetPresented(bool on);
bool XenosTakeScreenshotRequest();
void XenosSaveScreenshot(const uint8_t* rgb10a2, uint32_t width, uint32_t height, uint32_t row_pitch);
// --gow2_frame_shots=N and --gow2_frame_dir: save every Nth finished frame as PNG, read back inside the process
// (SDK patch 3) - no window capture, no focus stealing.
void XenosInstallFrameCaptureIfRequested();
// The hub without any tool: needed for the swap count alone.
void XenosEnsureObserverHub();
// Swaps seen so far (counted by the hub on the GPU worker thread; 0 until the hub is installed).
uint64_t XenosSwapCount();
// --gow2_fps_bar=top|bottom: a one-line frame-rate bar drawn by us over the game (no game patch). Create from the
// app's OnCreateDialogs; destroy from OnShutdown (before the SDK drops its ImGui drawer).
void XenosCreateFpsBarIfRequested(rex::ui::ImGuiDrawer* drawer);
// Shagg 22 Nov: the system report found another launcher as the parent process - show the on-screen note.
void XenosSetStartedByOtherLauncher(const char* name);
void XenosDestroyFpsBar();
// The game window is closing (each app's OnClosing): end the title, flush the log and end the process WITHOUT
// Windows unloading DLLs - NVIDIA Streamline crashes in its unload once NGX is gone (quit with frame generation).
void XenosQuitWithoutDllUnload(rex::Runtime* runtime);
// GitHub #121: --gow2_hide_onscreen_notes - no "Building shaders" note, no "Loading shaders" indicator and no
// achievement toast drawn over the game (achievements still unlock). The apps' CreateAchievementNotificationDialog asks.
bool XenosOnScreenNotesHidden();
// 0.4.9 live settings (in-game menu): make the FPS bar and the shader note again from --gow2_fps_bar /
// --gow2_hide_onscreen_notes (deferred to the UI thread).
void XenosRefreshOverlays();
// 0.4.9 live settings: --gow2_present_gamma changed - the renderer builds its display ramp again on the next present.
void XenosPresentGammaChanged();
// 0.4.9 live settings batch 2: SMAA on / off at present (--gow2_present_aa smaa / off); the renderer picks it up at its
// next present and remakes its output texture (SMAA needs it as a render target).
void XenosPresentAaChanged(bool smaa);
// Review 049: the frame cap (--<game>_max_fps) changed in the menu. The game thread reads the cap every tick, so the menu
// does not write the cvar (a plain int the UI thread would write under the game thread's read): it publishes the value
// here and the game reads XenosLiveMaxFps (false = no live change: use the cvar, which then is only set at start).
void XenosSetLiveMaxFps(int32_t fps);
bool XenosLiveMaxFps(int32_t* fps);
// 0.4.9 live settings batch 2: --gow2_frame_generation changed in the menu. AMD FSR frame generation on DirectX 12 that
// was on at start pauses ("off") or runs again ("fsr"); the swap chain stays AMD's. false = can't here (restart).
bool XenosFrameGenerationLive(const std::string& mode);
// Notes/80 s.12 (ao_debug.cpp): --gow2_ao_debug_keys - F9 / F10 / F11 cycle the AO the game gets (0 XeGTAO,
// 1 none, 2 the game's own), the debug view (0-5, as --gow2_ao_debug) and XeGTAO's quality (0 low .. 3 ultra); F8 its
// denoise passes (1-3); with a
// label. Install from OnCreateDialogs, shut down from OnShutdown. The renderer sets the starting state from its cvars
// (XenosAoDebugSetState, which also turns the keys on) and reads the current one once per frame.
void XenosInstallAoDebugKeys(rex::ui::ImGuiDrawer* drawer);
void XenosShutdownAoDebugKeys();
void XenosAoDebugSetState(uint32_t show, uint32_t view, uint32_t quality, uint32_t denoise_passes);
uint32_t XenosAoDebugShow();
uint32_t XenosAoDebugView();
uint32_t XenosAoDebugQuality();
uint32_t XenosAoDebugDenoisePasses();  // 1-3
void XenosAoDebugSetMipBias(bool on);  // notes/82: F2
bool XenosAoDebugMipBias();
void XenosAoDebugSetDenoisePasses(uint32_t passes);
// Notes/80 s.16 (PCSS): the patched shadow shaders' live state (F12 filter, Shift+F12 view, Ctrl+F12 quality, Alt+F12 radius).
// xe_sys1.z: bit 0 PCSS on, bits 1-2 view (normal / split / coverage), bits 3-4 quality (F12, Shift+F12, Ctrl+F12).
void XenosPcssSetAvailable(bool on, uint32_t mode, uint32_t quality, float radius);
float XenosPcssRadius();
bool XenosPcssTakeTrace();  // Ctrl+Shift+F12 pressed since the last call: trace the next frame  // xe_sys1.w: scales the penumbra, its widest and the blocker search (Alt+F12)
uint32_t XenosPcssMode();
// --gow2_ssil (prototype): screen-space indirect lighting's live state - Insert on / off, Shift+Insert view (normal,
// indirect only, split), Ctrl+Insert strength, Alt+Insert albedo estimate (0 hue, 1 grey, 2 scene colour, 3 local).
void XenosSsilSetState(bool on, uint32_t view, float strength, uint32_t albedo);
bool XenosSsilOn();
uint32_t XenosSsilView();
float XenosSsilStrength();
uint32_t XenosSsilAlbedo();
// The tricks (bits): 0 back faces (Home), 1 only the difference (Shift+Home), 2 temporal (Ctrl+Home), 3 bounces
// (Alt+Home), 4 adaptive scale (End).
void XenosSsilSetTricks(uint32_t bits);
uint32_t XenosSsilTricks();
// The adaptive scale last read back (median view distance, radius, 0..1 from room to open ground), for the label.
void XenosSsilSetScale(float median, float radius, float t);
// SSIL is on but this frame had no XeGTAO depth pyramid (no scene depth): the label says it is paused.
void XenosSsilSetPaused(bool paused);
// Patch 0163: COGBox's in-game menu (ingame_menu.cpp) - Back + Start or F1 opens it; COGBox's settings for this game
// (--cogbox_menu=<file>), Resume, Restart to apply, Quit game. Install from OnCreateDialogs (with the app's window and
// runtime), shut down from OnShutdown.
// Achievements part 3: `immediate` makes the Achievements page's icon textures; F7 opens the menu on that page.
void XenosInstallInGameMenu(rex::ui::ImGuiDrawer* drawer, rex::ui::ImmediateDrawer* immediate, rex::ui::Window* window,
                            rex::Runtime* runtime);
void XenosShutdownInGameMenu();
// GitHub #223: the running game's title ID, before XenosInstallInGameMenu: button-prompt overlays are then built only
// for the atlases that game draws (the dialogs, and with them the prompt monitor, start before the game is loaded).
void XenosSetPromptGame(uint32_t title_id);
// 0.6.0: the GPU's memory waits give up after limit_ms (Judgment's freeze back to the main menu: a wait for a write that
// never lands). 0, the default, waits as long as it takes; only Judgment sets it, before the GPU starts.
void XenosSetPm4MemoryWaitLimit(uint32_t limit_ms);
uint32_t XenosPm4MemoryWaitLimit();
// PR #134 (Flippage): true while the in-game menu is open - the native mouse look drops mouse motion then.
bool XenosInGameMenuIsOpen() noexcept;
// Patch 0062: --gow2_shader_note (default on) - a small "Building shaders N%" note in the bottom-left corner while the
// renderer's pipeline workers have work queued for more than a second (created and destroyed with the FPS bar, shown
// whatever the bar's setting). The renderer reports, once a frame: jobs left (queued + being built), jobs ever queued.
void XenosSetShaderJobs(uint64_t left, uint64_t ever_queued);
// Patch 0067: while the renderer holds a frame back (the game paused behind it) an animated "Loading shaders N%"
// indicator is drawn over the last picture; the renderer reports the held frame's pipelines and how many are left.
void XenosSetLoadHold(bool active, uint32_t pipelines_total, uint32_t pipelines_left);
// Patch 0066: a game's shader-creation hook (layer 3) reports each shader the game creates - its microcode's guest
// address and size in bytes - so the renderer can translate it and have the driver build it before the first draw.
// Any thread; no-op unless our renderer runs (--gow2_renderer_shader_precreate, default on).
void XenosGuestShaderCreated(bool is_vertex, uint32_t guest_address, uint32_t size_bytes);
// (Review B: the texture pre-load is removed - it never pre-loaded a texture. The games' XGOffsetBaseTextureAddress hooks
// still call this; it does nothing.)
void XenosGuestTextureAddressed(uint32_t header, uint32_t base_address, uint32_t mip_address);
// Patch 0068: false unless our renderer runs the DXBC path with --gow2_renderer_shader_prebuild (default on), so
// layer 2 reads nothing otherwise.
bool XenosPrebuildWanted();
// Pixel shaders found in a package the game just opened (layer 2 reads the file), microcode as stored (big-endian
// dwords), to translate like a draw's and put through the driver before their first draw. 0.6.3 (review r61 #2):
// handed over several at once - the renderer takes its lock once for the batch, so a reader at low priority holds it
// only briefly. Any thread; copies the bytes.
// `variant` says which part of the game's shader record this is (layer 2: 0 = the whole microcode region, 1 = the code
// after its literal-constant block); XenosPrebuildVariantHits(v) = new draw pipelines so far whose pixel shader was a
// prebuilt one of that variant, so layer 2 can stop offering a variant a game never draws.
struct XenosPrebuildShaderRef {
  const void* be_ucode;
  uint32_t size_bytes;
  uint32_t variant;
};
void XenosPrebuildPixelShaders(const XenosPrebuildShaderRef* items, size_t count);
// notes/78 C3: a vertex shader found in a package (its record's whole microcode region, big-endian). Used only with
// --gow2_renderer_recipe_pack: the recipe vertex shaders it rebuilds exactly are prepared. Any thread; copies.
// 0.6.3: report_match = true -> returns whether this region rebuilds one of the pack's vertex shaders (found now or
// earlier in the session; layer 2's done-list keeps exactly those regions). false -> as before (shaders already found
// are not looked at again; slightly cheaper), and the result only says whether one was found now.
bool XenosPrebuildVertexShader(const void* be_ucode, uint32_t size_bytes, bool report_match = false);
// 0.6.3 (prebuild done-list, layer 2): does the renderer want this pixel shader (XXH3 key as above)? With a recipe pack
// (or chapter recipes) only the listed ones; otherwise every one. Any thread (the sets are read-only after Init).
bool XenosPrebuildPixelWanted(uint64_t key);
// 0.6.3: non-zero while the renderer wants only a fixed list of shaders (a recipe pack or chapter recipes): an identity
// of that list (XXH3 of the pack file / of the sorted fingerprints). 0 = every pixel shader is wanted. Layer 2 keeps
// the shaders it found per package on disk only in the first case, and starts its done-list again when this changes.
uint64_t XenosPrebuildSelectiveKey();
// 0.6.3: true while the game is being played - a frame with 64+ draws ended within the last half second (the same line
// the renderer draws between play and a loading screen / video / 2D menu). Any thread; false before the first frame.
bool XenosRendererInPlay();
// 0.6.3: the logical processors this process may run on - the popcount of its affinity mask (GetProcessAffinityMask),
// else std::thread::hardware_concurrency() - so a PC limited by an affinity mask gets the small-CPU defaults (prebuild
// readers and pacing, pipeline workers and their backlog limits). Logged once (count and source). Any thread; >= 1.
uint32_t XenosUsableProcessors();
uint64_t XenosPrebuildVariantHits(uint32_t variant);
// Job 641: layer 2 says its start-up package reading (--ue3_shader_prebuild_at_start) has read every queued file
// (`files` read in all). --gow2_renderer_prepare_all waits for it before it can finish.
void XenosPrebuildAtStartDone(uint64_t files);
// 0.6.2 (--gow2_renderer_chapter_hold): layer 2's reader has read a package - the keys (XXH3 of the microcode, as
// XenosPrebuildPixelShaders') of every pixel shader in it, new or not; sent once per file read, also with none.
void XenosPrebuildFileShaders(uint64_t file_key, const uint64_t* pixel_keys, size_t count);
// ... and the GAME has opened a package (the same key: XXH3 of its lower-case file name). level: a map's package.
void XenosPrebuildGameOpened(uint64_t file_key, bool level, const char* name);
// r070 cold start (--ue3_shader_prebuild_first): this package (the same key) belongs to the rank-th most likely map
// (0 = the player's saved map, 1 = chapter 1's ...; `map` = the map name without _p); sent before its shaders are read.
void XenosPrebuildPredictedMap(uint64_t file_key, uint32_t rank, const char* map);
// --gow2_frame_times=N: every N swaps log swap interval (mean/p99/max) and the observer callbacks' own time per frame.
void XenosInstallFrameTimesIfRequested();
// --gow2_profile=S (--gow2_profile_start, --gow2_profile_top): sampling profiler of every busy thread (notes/52).
void XenosInstallProfilerIfRequested();
// --gow2_draw_log_frames="1200,1350" and --gow2_draw_log_dir: per-draw log (state/constant hashes) of chosen frames.
void XenosInstallDrawLogIfRequested();
// --gow2_resolve_log_frames="1500,2400": log every EDRAM copy/clear of those frames (source, destination, formats).
void XenosInstallResolveLogIfRequested();
// --gow2_shader_dump_dir: write every distinct shader (microcode + the SDK disassembly) once (Stage 3 corpus).
void XenosInstallShaderDumpIfRequested();
// --gow2_hold_guest: keep the game's main thread suspended (for the SDK's --trace_gpu_replay).
void XenosHoldGuestIfRequested(rex::system::XThread* main_thread);
// --gow2_renderer=takeover (set by --gow2_gpu=ours, the default): our own D3D12 renderer draws, resolves and presents
// (notes/44, 50). Also --gow2_shader_cache_dir, --gow2_dxc_dir, --gow2_renderer_debug, --gow2_renderer_log_every,
// --gow2_renderer_log_aliases, --gow2_shader_threads.
// The hints name the D3D library's fixed shaders by microcode hash (they belong to the XDK's D3D, not to layer 0):
// the fast-clear pair drawn as a half-pitch 4x MSAA rectangle, and the vertex shader of its no-op single-point draws.
// 0 = not known (no clear detection; point draws of one vertex are then all treated as no-ops).
struct XenosRendererHints {
  uint64_t clear_vs = 0, clear_ps = 0;
  uint64_t dummy_point_vs = 0;
  // 0.6.1: this game has captured native-HDR scene / HUD profiles (PR #267: Gears 2, Gears 3 TU6). Without it (Gears 1,
  // Judgment) HDR10 output keeps the Stage 7.3 encoder of 0.6.0 (paper white, knee, highlight expansion).
  // Experimental Gears 1/Judgment profiles enable this hint only through their opt-in switches.
  bool native_hdr = false;
  // 0.6.1 (GitHub #185 / #250, GitLab 4): the game reads a resolved texture back on the CPU to set its exposure
  // (Judgment's eye adaptation). With --gow2_renderer_resolve_readback left at its default, resolves are then copied
  // back into guest memory the fast way; without that the game never sees its own measurement and every scene comes
  // out one stop too bright (measured at Wharf District against Xbox 360 footage: mean 107 -> 68, console 70).
  bool exposure_readback = false;
  // Judgment's captured post-scene FXAA must sample the FP16 scene. Does not
  // opt Gears 2/3 into the experimental scene-effect replay path.
  bool native_hdr_fxaa = false;
  // Gears 1: captured post-grade motion blur consumes an encoded FP16 scene.
  bool native_hdr_motion_blur = false;
  // Gears 3: replay the captured late scene blend with automatic HDR UI enabled.
  bool native_hdr_scene_blend = false;
};
void XenosInstallRendererIfRequested(rex::Runtime* runtime, const XenosRendererHints& hints = {});
// --gow2_pm4_shadow=N (Stage 5B, notes/49): our own PM4 processor runs on every ring range (SDK patch 20) and the GPU
// state it reaches is compared with the SDK's at every draw; summary every N frames.
void XenosInstallPm4ShadowIfRequested(rex::Runtime* runtime);
// Stage 5B phase 3 (notes/49): shader ucode as our PM4 processor holds it - host-order dwords; hash = XXH3-64 of the
// guest's big-endian bytes, i.e. the SDK's Shader::ucode_data_hash, so caches keyed on it stay valid.
struct XenosUcode {
  uint64_t hash = 0;
  const uint32_t* dwords = nullptr;
  uint32_t count = 0;
};
// Patch 0051: the shaders of the draws our PM4 processor has queued for the renderer but the renderer has not run yet
// (the rest of the block it is in, then the queued blocks), up to max_draws - called on the renderer thread, so a draw
// about to wait for its shader can start compiling the next ones on the worker threads too. No-op without the split.
using XenosUcodeVisitor = void (*)(void* ctx, const XenosUcode& vertex, const XenosUcode& pixel);
uint32_t XenosLookaheadUcode(XenosUcodeVisitor visitor, void* ctx, uint32_t max_draws);
// Patch 0053: shaders our PM4 processor met for the first time since the last call (it records them as it parses a
// draw, ahead of the renderer), visited once each with pixel = {} or vertex = {}; renderer thread. No-op without the
// split. Returns how many.
uint32_t XenosTakeNewUcode(XenosUcodeVisitor visitor, void* ctx);
bool XenosNewUcodePending();
// Observers that can take ucode directly (our renderer) implement this next to DrawObserver.
class XenosUcodeSink {
 public:
  virtual ~XenosUcodeSink() = default;
  virtual void OnDrawUcode(const XenosUcode& vertex, const XenosUcode& pixel) = 0;
};
// A draw/copy our processor ran: every hub observer gets OnDrawUcode (sinks) or OnDrawShaders(nullptr, nullptr),
// then OnDraw - the same order the SDK used.
void XenosDispatchOurDraw(const rex::graphics::RegisterFile& regs, uint32_t primitive, uint32_t index_count,
                          const rex::graphics::ObservedIndexBuffer* index_buffer, bool major_mode_explicit,
                          const XenosUcode& vertex, const XenosUcode& pixel);
// Stage 5C-2: an XE_SWAP our processor ran: every hub observer gets OnSwap, as from the SDK.
void XenosDispatchOurSwap(const rex::graphics::RegisterFile& regs, uint32_t frontbuffer, uint32_t width,
                          uint32_t height);
void* XenosRendererIdleEvent();
// Stage 5C-2: whether any hub observer wants frame images (frame shots), and our presented image for them (in place
// of the SDK's patch-3 readback, which needs the SDK's swap).
bool XenosFrameImagesWanted();
void XenosDispatchFrameImage(const uint8_t* rgb10a2, uint32_t width, uint32_t height, uint32_t row_pitch,
                             uint64_t frame);
// Stage 5C-2: true once our renderer presents its own image (--gow2_present=ours on the presenter's device); our PM4
// processor then runs XE_SWAP itself.
bool XenosRendererPresents();
// PR #43 (legoliamneeson), strict occlusion queries (--gow2_renderer_queries=strict, off by default): true once our
// renderer answers each end report with its own GPU result; pm4_shadow then leaves the end's pending marker for it
// instead of writing the fake count. XenosPollRendererIdle: the renderer thread, with nothing queued, submits and polls
// outstanding query results (the guest may be spinning on one and cannot send the next frame); true = some still out.
bool XenosRendererStrictQueries();
bool XenosPollRendererIdle();
// Job 617: with a chapter recipe pack, the renderer thread does pack work in ~2 ms slices while it waits for the game,
// so a hitch or a long pause doesn't stop it. XenosRendererRecipeIdle: true = call again after a short wait.
bool XenosRendererRecipePackOn();
bool XenosRendererRecipeIdle();
// Job 171: our renderer finishes every guest-memory copy it deferred (to its copy threads) - called before the title's
// CPU can learn the GPU got past them. No-op without our renderer or without copy threads.
void XenosRendererRelease();
// Job 173: with --gow2_pm4_split, queue a guest-memory write (at most 16 bytes, guest byte order) for the renderer
// thread to make once it has run everything queued before it; false (write it yourself) without the split. GPU
// thread only.
bool XenosPm4DeferWrite(uint32_t physical, const void* bytes, uint32_t size);
// Job 225 (notes/60): every guest-memory write made for the title from our GPU side (a fence, the read pointer) bumps
// a counter. A title thread waiting on the GPU can sleep until it changes (XenosWaitGuestWrite, at most timeout_ms)
// instead of spinning. Called by the writer: XenosNotifyGuestWrite (the renderer thread's deferred writes, the GPU
// thread's own read-pointer write).
uint32_t XenosGuestWriteSeq();
void XenosNotifyGuestWrite();
void XenosWaitGuestWrite(uint32_t seen, uint32_t timeout_ms);
// Job 240 (notes/60): generations of the shader constant ranges as our render pipe applies register changes (VS floats
// 0x4000-0x43FF, PS floats 0x4400-0x47FF, bool + loop 0x4900-0x4927): a counter moves whenever a write lands in its
// range or the whole file is reloaded. valid only while the pipe feeds the renderer (otherwise compare as before).
struct XenosConstGenerations {
  uint64_t vs = 0, ps = 0, bool_loop = 0;
  bool valid = false;
};
XenosConstGenerations XenosConstGens();
// An EVENT_WRITE_ZPD our processor ran (report already written): every hub observer gets OnZpd, as from the SDK.
void XenosDispatchOurZpd(const rex::graphics::RegisterFile& regs, uint32_t report_address, bool is_end,
                         uint8_t answer, uint64_t samples);

// Frame log (frame_log.cpp; --gow2_frame_log, off by default): every frame's time and what it went on. Writes a
// summary line every --gow2_frame_log_every frames
// (mean, p50/p95/p99, max, 1% low, frame-to-frame jitter, spikes by cause), one line per spike and, with
// --gow2_frame_log_csv, <log name>-frames.csv next to the log file (one row per frame). The game frame is
// measured on the GPU thread (swap to swap as the game hands them over), the shown frame on our renderer thread; the
// waits below are charged to the game frame they happened in.
enum XenosWaitKind : uint32_t {
  kXenosWaitGameGpu = 0,  // a game thread in the D3D library's wait for the GPU (read pointer / fence)
  kXenosWaitGameQuery,    // a game thread in UE3's wait for one GPU query's answer
  kXenosWaitPm4,          // the GPU thread at a WAIT_REG_MEM (the command ring stops until it matches)
  kXenosWaitRenderer,     // the GPU thread at a swap, waiting for our renderer thread to catch up
  kXenosWaitCount
};
// One step of a game's wait loop (call XenosFrameWaitBegin at the top of the step, XenosFrameWaitEnd at its end, or
// use XenosFrameWaitStep): the time from one step to the next counts when the next one starts within 200 us of the
// previous one's end; a longer gap starts a new wait.
struct XenosWaitClock {
  uint64_t begin = 0, end = 0;
};
void XenosFrameWaitBegin(uint32_t kind, XenosWaitClock& clock);
void XenosFrameWaitEnd(XenosWaitClock& clock);
struct XenosFrameWaitStep {
  XenosFrameWaitStep(uint32_t kind, XenosWaitClock& clock) : clock_(clock) { XenosFrameWaitBegin(kind, clock); }
  ~XenosFrameWaitStep() { XenosFrameWaitEnd(clock_); }
  XenosWaitClock& clock_;
};
bool XenosFrameLogOn();
// 0.7.3 (the \ key): the frame log writes its last 600 frames to snapshot-<time>-frames.txt in the session's log folder
void XenosFrameLogRequestSnapshot();
// The session's log folder (the folder of --log_file; else --gow2_crash_dir; else the current folder)
std::filesystem::path XenosSessionLogDir();
// 0.7.3 (the \ key, Shagg: "every diagnostic", a short stutter is fine): a hook run on its own thread at each press
// (the freeze watchdog's full guest + host thread report), and a flag the renderer takes to log its full summary
// out of turn at its next frame
void XenosSetSnapshotHook(void (*fn)());
bool XenosTakeRendererSnapshot();
void XenosFrameAddWait(uint32_t kind, double ms, uint32_t waits = 1);  // a wait measured by its caller
void XenosFrameGuestSwap();  // GPU thread: the game handed over a frame (its swap)

// Speed study (19 Nov): --gow2_frame_timeline - when each thread reaches the same points of a frame, as milliseconds
// after the GPU thread passed the previous swap, averaged per 600 frames in one log line. Shows where the time between
// the game issuing its occlusion queries and reading their answers goes (the game's wait for them holds the frame).
enum XenosTimelineEvent : uint32_t {
  kTlGameQueryWaitBegin = 0,  // game thread: first step of UE3's wait for a query answer in this frame
  kTlGameQueryWaitEnd,        // game thread: its last step
  kTlPm4ZpdFirst,             // GPU thread: first / last query end of the frame parsed
  kTlPm4ZpdLast,
  kTlPm4Swap,                 // GPU thread: the frame's swap parsed (the next frame's zero)
  kTlRenFirstDraw,            // renderer thread: first draw of the frame
  kTlRenZpdFirst,             // renderer thread: first / last query end
  kTlRenZpdLast,
  kTlRenQuerySubmit,          // renderer thread: the closed query batch submitted (last such submit)
  kTlRenAnswerLast,           // renderer thread: the frame's last answer written
  kTlRenSwapBegin,            // renderer thread: the frame's swap begins / is done
  kTlRenSwapEnd,
  kXenosTlCount
};
bool XenosTimelineOn();
// thread: 1 = GPU (PM4) thread and the game thread's events, 2 = renderer. frame < 0 = that thread's current frame.
void XenosTimelineMark(uint32_t thread, uint32_t event, bool first_only, int64_t frame = -1);
uint64_t XenosTimelineFrame(uint32_t thread);
void XenosTimelineAdvance(uint32_t thread);  // after that thread's swap mark
// Our renderer thread, at the end of each swap: what that frame cost on our side.
struct XenosRenderedFrame {
  double cpu_ms = 0;            // renderer thread busy on the frame (includes the three waits below)
  double gpu_wait_ms = 0;       // of which waiting for our GPU (fences: frames in flight, readbacks)
  double hold_ms = 0;           // of which a shader / pipeline hold (load hold, compile step)
  double pipeline_wait_ms = 0;  // of which draws waiting for their new pipelines
  double gpu_ms = 0;            // GPU time of our command lists that finished since the previous frame
  const char* top_part = "";    // biggest renderer CPU part (--gow2_renderer_cpu_split >= 1), "" when not measured
  double top_part_ms = 0;
  uint32_t draws = 0, skipped_draws = 0, pipelines_new = 0, shaders_new = 0;
  double upload_mb = 0;
};
void XenosFrameRendered(const XenosRenderedFrame& frame);
