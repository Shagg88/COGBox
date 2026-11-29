// Layer 0 (game-free): guest shader microcode -> our translated HLSL (xenos/hlsl.h, S3.3) -> host bytecode (DXIL now,
// SPIR-V for the Vulkan backend later), cached in memory by the microcode hash and on disk (default out\shader-cache,
// never committed: game-derived, R3). S3.5 steps 1-2 (notes/42 section 4).
//
// Disk file name: <vs|ps>-<microcode hash>-<key>.<dxil|spv> where key hashes the generated HLSL, the compiler
// arguments and the compiler's version, so a translator or compiler update simply misses the old files (they are not
// deleted - R11).
//
// Threads (jobs 095/096: ~72 ms per DXC compile stalled the emulated game when done on the GPU worker thread):
//  - Get() runs on the caller's thread (the GPU worker thread): decode + translate (~0.1 ms) and a disk-cache lookup.
//    A disk hit is ready at once. A miss is queued and Get() returns the shader in state kPending.
//  - Worker threads (hardware_concurrency() - 2, at least 1), each with its own compiler instance, run DXC and write
//    the disk file.
//  - Poll() (caller's thread) picks up finished compiles and creates the backend shader objects (the backend is not
//    thread-safe, so only the caller's thread touches it).
// Built-in shaders (GetBuiltin) are compiled synchronously: there are a few, at start-up. Our code (MIT).
//
// Shader pop-in (Gears 3 2026-10-23, research in Gears-Mailbox\to-gears2\20261023-001500-research-shader-popin.md):
//  - SetUcodeRecord(true): every guest shader seen is also saved as <dir>\ucode\<vs|ps>-<hash>.ucode (game-derived,
//    never committed). That list does not depend on the translator or the compiler, so it survives their updates.
//  - WarmFromDisk(): translates every recorded shader at start-up and queues the ones without a DXIL file, behind the
//    live misses (which go to the front of the queue), so areas seen in any earlier session have their shaders ready.
//  - WaitReady(): lets a draw wait (within a budget) for its shader instead of being skipped; a still-queued job is
//    compiled on the caller's thread, one already on a worker is waited for.
#pragma once

#include <chrono>
#include <unordered_set>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include <xenos/hlsl.h>
#include <xenos/renderer/hdr_overlay.h>
#include <xenos/renderer/gpu.h>
#include <xenos/ucode.h>

namespace xenos::renderer {

// HLSL -> bytecode. The DXC implementation loads dxcompiler.dll (and DXC loads dxil.dll for signing) at run time.
// One instance is used by one thread at a time.
class ShaderCompiler {
 public:
  virtual ~ShaderCompiler() = default;
  virtual std::string Describe() const = 0;
  // Compiler identity for cache keys (version + arguments).
  virtual std::string CacheTag(gpu::ShaderIL il) const = 0;
  virtual bool Compile(const std::string& hlsl, gpu::ShaderStage stage, gpu::ShaderIL il, std::vector<uint8_t>& out,
                       std::string& messages) = 0;
};
// `dll_dir` empty = the folder of the running executable. Null + error text when the DLL can't be loaded.
std::unique_ptr<ShaderCompiler> CreateDxcCompiler(const std::filesystem::path& dll_dir, std::string& error);
using ShaderCompilerFactory = std::function<std::unique_ptr<ShaderCompiler>()>;

enum class ShaderState : uint8_t { kPending, kReady, kFailed };

// What the renderer needs to know about a guest shader, from the decoded microcode.
struct GuestShader {
  uint64_t ucode_hash = 0;
  bool is_vertex = true;
  ShaderState state = ShaderState::kPending;
  gpu::ShaderHandle handle = 0;  // valid in kReady
  bool ready() const { return state == ShaderState::kReady; }
  // Analysis (independent of compile success).
  bool kills = false;            // any kill instruction (pixel shaders)
  bool writes_depth = false;     // oDepth
  uint32_t color_targets_written = 0;  // bit per oC0-3
  bool memexport = false;        // eA / eM writes (notes/11: run with --gow2_renderer_memexport)
  std::vector<uint32_t> memexport_stream_constants;  // float constants read by eA writes (notes/11)
  bool uses_textures = false;
  uint32_t texture_slots = 0;    // bit per texture fetch constant used (any dimension)
  uint32_t texture_slots_2d = 0, texture_slots_cube = 0, texture_slots_3d = 0;  // as the translation declares them
  uint32_t float_constants = 256;  // c0..c(n-1) the translation can read (only those need uploading)
  // Compacted layout (hlsl::Translation): the shader's constant buffer is c[0, low) then c[high, float_constants).
  // low == high == float_constants when not compacted.
  uint32_t float_constants_low = 256, float_constants_high = 256;
  bool compacted() const { return float_constants_low != float_constants_high; }
  uint64_t float_constants_read[4] = {};  // bit per constant read absolutely (hlsl::Translation)
  bool float_constants_relative = false;
  bool Reads(uint32_t c) const { return c < 256 && ((float_constants_read[c >> 6] >> (c & 63)) & 1); }
  // Pixel shaders whose only colour output is oC0 = c[k] (a constant colour, as clear shaders are): k, else -1.
  int32_t constant_color0 = -1;
  // Vertex fetch data formats read (xenos VertexFormat values, bit per format 0-63), for diagnostics.
  uint64_t vfetch_formats = 0;
  bool precise_positions = false;  // vertex shader: precise added to the register file and position (see .cpp)
  // Pixel shader: its depth output follows the D24FS8 host remap (system flag 64, see .cpp).
  bool depth_remap_ready = false;
  uint32_t vfetch_constants[3] = {};  // bit per vertex fetch constant 0-95 the shader reads
  // Registers: highest absolute register index used + 1, and whether any operand is a0/aL-relative (Xenia's
  // register_static_address_bound / uses_register_dynamic_addressing, for the pixel interpolator mask).
  uint32_t register_bound = 0;
  bool dynamic_addressing = false;
  uint32_t simplifications = 0;  // count of per-shader translator simplifications (hlsl.h)
  // Patch 0045 (Edge): a vertex shader some draw has used (or that the start-up warm-up brought from an earlier
  // session). A new one drawing to a render target not drawn recently makes the draw wait for its shaders.
  mutable bool drawn = false;
  // b2399o: made ahead by PrecreateNoAlpha (no draw asked for it yet) - its noat.list record waits for the first draw
  mutable bool noat_note = false;
  // Overhaul option B: the bytecode is DXBC from xenos::dxbc_gen (made on the calling thread, no DXC), not DXIL. A
  // pipeline takes one bytecode kind, so the renderer pairs it with the DXBC rectangle-list geometry shader.
  bool dxbc = false;
  std::string error;             // translation/compile failure, first line
  mutable bool spv_promoted = false;  // 0.6.2 (async SPIR-V): its job was moved to the front for a draw
};

struct ShaderCacheStats {
  uint64_t lookups = 0, translated = 0, disk_hits = 0, compiled = 0, errors = 0, queued = 0;
  double compile_ms = 0.0, translate_ms = 0.0;  // compile_ms summed over the worker threads
  double disk_ms = 0.0;  // patch 0014: caller-thread time reading compiled shaders from the disk cache
  uint64_t pack_hits = 0;  // patch 0015: of disk_hits, read from shaders.pack (the rest from loose .dxil files)
  uint64_t dxbc = 0, dxbc_fallbacks = 0;  // DXBC back end: shaders made as DXBC, and ones it left to the HLSL path
  uint32_t threads = 0;
};

class ShaderCache {
 public:
  // `factory` makes one compiler per worker thread plus one for built-ins; it may return null (then nothing compiles
  // and only disk hits work). threads = 0: hardware_concurrency() - 2, at least 1.
  ShaderCache(gpu::Backend& backend, const ShaderCompilerFactory& factory, std::filesystem::path dir,
              uint32_t threads = 0);
  ~ShaderCache();
  // `dwords` in host byte order (rex::graphics::Shader::ucode_dwords()). Returns a stable reference; its state moves
  // from kPending to kReady/kFailed in a later Poll().
  // tess_quad_segments > 0 (vertex shaders): the quad-patch tessellation variant with N segments per patch edge.
  // Pixel shaders: tess_quad_segments = 1 is the variant without the alpha test (speed study: no discard, so the GPU
  // keeps early depth rejection) - for draws whose alpha test is off.
  const GuestShader& Get(uint64_t ucode_hash, const uint32_t* dwords, size_t dword_count, bool is_vertex,
                         uint32_t tess_quad_segments = 0) {
    return GetImpl(ucode_hash, dwords, dword_count, is_vertex, tess_quad_segments, false);
  }
  // 0.7.0: Get from the draw path - a new vertex shader may then be translated on the workers too (pending until then;
  // the draw rules decide what waits). Other callers (recipes, created shaders, export pipelines) keep vertex shaders
  // made at once, as their pipelines need the handle.
  const GuestShader& GetDraw(uint64_t ucode_hash, const uint32_t* dwords, size_t dword_count, bool is_vertex,
                             uint32_t tess_quad_segments = 0) {
    draw_call_ = true;
    const GuestShader& g = GetImpl(ucode_hash, dwords, dword_count, is_vertex, tess_quad_segments, false);
    draw_call_ = false;
    return g;
  }
  // b2399o (28 Nov): the no-alpha-test variant (Get with tess_quad_segments = 1) of a pixel shader the game created,
  // made ahead on the render thread's loading frames (DrainCreatedShaders) - as the variant-0 one always was (patch
  // 0066) - so the first gameplay frame finds both in the cache (b2399o Gears 3: 415 made there, 280 ms). Not noted in
  // noat.list until a draw really asks for it (the first draw does that, through noat_note).
  const GuestShader& PrecreateNoAlpha(uint64_t ucode_hash, const uint32_t* dwords, size_t dword_count) {
    precreating_ = true;
    const GuestShader& g = GetImpl(ucode_hash, dwords, dword_count, false, 1, false);
    precreating_ = false;
    return g;
  }
  // A vertex shader translated through the HLSL compiler (DXIL) whatever the back end: a pipeline takes one bytecode
  // kind, so a DXBC vertex shader drawn with an HLSL-path pixel shader (an --gow2_renderer_hlsl_override_dir
  // replacement, a DXBC fallback) uses this twin. Its own cache key; compiled like any HLSL-path shader.
  const GuestShader& GetDxilTwin(uint64_t ucode_hash, const uint32_t* dwords, size_t dword_count,
                                 uint32_t tess_quad_segments = 0) {
    return GetImpl(ucode_hash, dwords, dword_count, true, tess_quad_segments, false, true);
  }
  // Patch 0058: a shader already known to this cache (Get or the warm-up), or nullptr - no translation, no queueing.
  const GuestShader* Find(uint64_t ucode_hash, bool is_vertex, uint32_t tess_quad_segments = 0) const {
    const auto& map = shaders_[is_vertex ? 1 : 0];
    const uint64_t key = (is_vertex && tess_quad_segments)
                             ? ucode_hash ^ (0x7E55ull << 48) ^ (uint64_t(tess_quad_segments) << 40)
                             : (!is_vertex && tess_quad_segments) ? ucode_hash ^ (0xA17Full << 48)  // no alpha test
                             : ucode_hash;  // the same key as GetImpl
    const auto it = map.find(key);
    return it == map.end() ? nullptr : it->second.get();
  }
  // r070 (job b2398q: the chapter recipe pack's shaders were translated on the renderer thread, ~20% of it during the
  // cold-start "Building shaders" burst - Gears 3 ~10.2 ms a frame against ~8.2 after it): a shader translated on a
  // background thread (decode, analysis, DXBC / SPIR-V as the start-up warm-up's workers do) and taken into this cache
  // later by AdoptLater on the caller's thread. Returns kQueued (also when it is already queued), kFull (try again
  // later) or kNotTaken (not the DXBC path, an override / PCSS / dump shader, already in the cache: use Get()).
  enum class Later { kQueued, kFull, kNotTaken };
  Later TranslateLater(uint64_t ucode_hash, const uint32_t* dwords, size_t dword_count, bool is_vertex,
                       uint32_t tess_quad_segments = 0);
  // Takes the finished background translations into the cache (the caller's thread - the one that calls Get), for at
  // most budget_ms (at least one). Returns how many were taken.
  uint32_t AdoptLater(double budget_ms);
  // Background translations queued or finished but not adopted yet.
  size_t LaterOutstanding() const { return later_outstanding_; }
  // This shader is queued or translated in the background, not adopted yet (review r070: Find() is null for it, but it
  // is coming - not "no package has brought it").
  bool LaterQueued(uint64_t ucode_hash, bool is_vertex, uint32_t tess_quad_segments = 0) const {
    return later_keys_[is_vertex ? 1 : 0].count(KeyFor(ucode_hash, is_vertex, tess_quad_segments)) != 0;
  }
  // The background threads' own work, adopted so far (kept out of stats_: not the caller's thread's time).
  uint64_t LaterTranslated() const { return later_translated_; }
  double LaterMs() const { return later_ms_; }
  // Pending shaders finished by Poll / WaitReady so far (compiles, SPIR-V conversions): ready or failed now.
  uint64_t FinishedJobs() const { return finished_jobs_; }
  // Finishes compiles that are done (creates the backend shaders). Call often on the caller's thread.
  void Poll();
  size_t PendingCount() const { return in_flight_; }
  // 0.6.2 (first playthrough, Vulkan): with this on, a shader whose SPIR-V is not in the store is adopted PENDING and
  // converted (and optimised, stored) on background threads - never on the render thread, never before the first
  // frame. Store hits are ready at once, as before. Off = the conversion where it always ran (0.6.0 / 0.6.1).
  static void SetSpirvAsync(bool on);
  static bool SpirvAsync();
  // Async SPIR-V: Poll finishes at most ~3 ms of jobs between two calls of this (once a frame, and in idle slices).
  void NewPollBudget() { poll_spent_ms_ = 0.0; }
  // A draw was skipped for this pending shader: its conversion goes to the front of the queue (once per shader).
  void Promote(const GuestShader& s);
  // 0.6.2: how many background threads may work on the backlog (the warm-up's shaders) at once - few while the game
  // draws (job 1750b: at the lowest priority they still cost Judgment 24 ms a frame against 17), all of them on a
  // loading screen or in a hold. A job a draw waits for is never limited.
  void SetSpirvBacklogThreads(uint32_t n);
  // Shader pop-in (see the header comment).
  void SetUcodeRecord(bool on) { record_ucode_ = on && dir_ok_; }
  // Patch 0015 (stutter): keep compiled shaders in one file, <dir>\shaders.pack, opened once and kept open. Each loose
  // .dxil file cost ~8 ms to open mid-game (job 296: 118 reads = 920 ms in one frame, ch05) - the per-file open, not
  // the 16 KB read. Loose files found on disk are copied into the pack the first time they are read, so an existing
  // cache moves over by itself; new compiles go to the pack only. Call before the first Get / GetBuiltin.
  void SetPack(bool on);
  struct PackInfo {
    bool open = false;
    uint64_t shaders = 0, bytes = 0, added = 0, bad = 0;
  };
  PackInfo GetPackInfo();
  struct WarmResult {
    size_t files = 0, known = 0, disk_hits = 0, queued = 0, failed = 0;
    double ms = 0.0;
    double list_ms = 0.0, read_ms = 0.0, translate_ms = 0.0, make_ms = 0.0;
    size_t from_pack = 0, packed_now = 0;  // patch 0085: shaders read from recorded.pack / files queued into it  // patch 0083: where the time went
  };
  WarmResult WarmFromDisk();
  // Patch 0068 (first-start shader prebuild): the DXBC this cache would make for these dwords - same decode and
  // translation options, so the driver later sees identical bytes - without keeping, recording or creating anything.
  // False when the DXBC back end is off or the shader is not translatable to DXBC. On Vulkan: the SPIR-V instead
  // (converted, optimised and stored exactly as for a draw - warm pipeline libraries).
  // 28 Nov: `variant` = the pixel-shader translation variant (bit 0 without the alpha test, bit 1 without the colour
  // outputs), as GetImpl's. (Not layer 2's PrebuildItem::variant - that one names the package's microcode container.)
  bool TranslateDxbcOnly(const uint32_t* dwords, size_t dword_count, bool is_vertex, std::vector<uint8_t>& out,
                         uint32_t variant = 0);
  // 23 Nov (Shagg: "we have 16 threads"): patch 0066's translation off the render thread. Translates these dwords
  // exactly as Get would (same decode / translation options, same DxbcStoreKey) and puts the result into the DXBC
  // store, so the render thread's later Get of the same shader is a store hit (a read, no translation). Any thread
  // (the same rule as TranslateDxbcOnly, which patch 0068's prebuild thread calls). Keeps and creates nothing in this
  // cache. False when there is no DXBC store or the shader does not translate to DXBC (Get then does what it did).
  // 28 Nov (b2399j): `variant` as TranslateDxbcOnly's - with --gow2_renderer_ps_no_alpha_variant on, draws without an
  // alpha test ask for variant 1 (its own store key), so the background threads make both (cold level start: the first
  // gameplay frame translated 417 shaders in Gears 3, 741 in Judgment, 126 in Gears 2 on the render thread).
  bool PreTranslate(const uint32_t* dwords, size_t dword_count, bool is_vertex, uint32_t variant = 0);
  // Exact Gears 2 scene / Canvas profile, a DXBC twin for float HDR composition.
  // Does not replace the guest's normal shader or change its constant layout.
  gpu::ShaderHandle GetNativeHdr(uint64_t hash, const uint32_t* dwords, size_t count, bool canvas_material = false);
  const GuestShader* FindNativeOverlay(uint64_t hash, native_hdr::OverlayMode mode) const;
  const GuestShader& GetNativeOverlay(uint64_t hash, const uint32_t* dwords, size_t count,
                                      native_hdr::OverlayMode mode, bool warm = false);
  void SetPrepareNativeUi(bool on) { prepare_native_ui_ = on; }
  void SetPrepareNativeEffects(bool on) { prepare_native_effects_ = on; }
  void SetPrepareNativeJudgment(bool on) { prepare_native_judgment_ = on; }
  gpu::ShaderHandle GetJudgmentFxaaPair(uint64_t hash,const uint32_t* dwords,size_t count);
  gpu::ShaderHandle GetNativeSceneUi(const uint32_t* dwords, size_t count);
  // True when `s` is no longer pending (ready or failed) on return; waits at most budget_ms.
  bool WaitReady(const GuestShader& s, double budget_ms);
  // Our own fixed shaders (rectangle-list geometry shader, resolve compute shaders), compiled synchronously.
  gpu::ShaderHandle GetBuiltin(const std::string& name, const std::string& hlsl, gpu::ShaderStage stage);
  const ShaderCacheStats& Stats() const { return stats_; }
  const std::filesystem::path& Dir() const { return dir_; }
  // Float-constant compaction for shaders translated from now on (hlsl::HlslOptions::compact_float_constants).
  // Set once, before the first Get: a shader's layout must not change while the renderer uploads for it.
  void SetCompactFloatConstants(bool on) { compact_float_constants_ = on; }
  void SetTexSignBySwizzle(bool on) { tex_sign_by_swizzle_ = on; }  // patch 0024
  void SetCanaryR21(bool on) { canary_r21_ = on; }  // patch 0041
  void SetPsR21(bool on) { ps_r21_ = on; }          // speed study: false = vertex shaders only (Edge b13a0478d)
  void SetCanaryDecode(bool on) { canary_decode_ = on; }  // patch 0041
  void SetMulscTowardZero(bool on) { mulsc_toward_zero_ = on; }   // patch 0087
  // 0.7.0 / 0.7.1: vertex-shader rounding toward zero. hardware = the SPIR-V made from our DXBC carries the
  // RoundingModeRTZ execution mode (Vulkan device with shaderRoundingModeRTZFloat32: no software rounding in the DXBC);
  // everywhere = the 0.7.0 software form on every add / mul / mad / dot (measurement).
  void SetVsTowardZero(bool on, bool hardware = false, bool everywhere = false) {
    vs_toward_zero_ = on;
    vs_toward_zero_hw_ = on && hardware;
    vs_toward_zero_all_ = on && everywhere;
  }
  void SetMemexportF16NanZero(bool on) { f16_nan_zero_ = on; }    // patch 0087
  void SetSpirvPrecise(bool on) { spirv_precise_ = on; }          // patch 0088 (measurement)
  void SetPsRefactoring(bool on) { ps_refactoring_ = on; }        // patch 0095
  // 0.6.1 (Vulkan first-run cost): SPIRV-Tools' performance passes over each converted module before the driver
  // sees it. False when this build has no optimiser (GN_SPIRV_OPT not defined) - then nothing changes.
  static bool SetSpirvOptimise(bool on);
  // The same passes on one module, whatever the switch says (gn_pipebench). False = left as it was.
  static bool OptimiseSpirvModule(std::vector<uint32_t>& words);
  // 0.6.1: converted (and optimised) modules kept in <dir>\spirv-store.bin, so a start-up converts each shader once
  // and not at every launch (Gears 3: 31.6 s of conversion for 8,974 shaders, more with the optimiser). `switches` =
  // every setting that changes the words (discard form, float controls, optimiser on). Empty dir = no store.
  static void SetSpirvStore(const std::filesystem::path& dir, uint32_t switches);
  // 0.6.5: translated DXBC (and the metadata the renderer reads from it) kept in <dir>\dxbc-store.bin, so a start-up
  // translates each recorded shader once per build and not at every launch (Gears 3: 9,296 shaders, 14 s of CPU).
  // Empty dir = no store. DxbcStoreKey: 0 = not stored (no store, or no ucode words).
  static void SetDxbcStore(const std::filesystem::path& dir);
  static uint64_t DxbcStoreKey(const uint32_t* dwords, size_t dword_count, bool is_vertex, const ucode::DecodeOptions& d,
                               const hlsl::HlslOptions& o);
  static void DxbcStoreCounts(uint64_t* hits, uint64_t* misses, uint64_t* stored);
  void SetTexNumFormat(bool on) { tex_num_format_ = on; }  // patch 0040
  void SetTexPostConstants(bool on) { tex_post_constants_ = on; }  // patch 0105
  void SetTexPostAffine(bool on) { tex_post_affine_ = on; }        // job 634
  void SetTexPostSkip(bool on) { tex_post_skip_ = on; }            // speed study
  // Review 19 Nov #11: the warm-up also makes the no-alpha-test variant of each pixel shader an earlier session drew
  // that way (ucode/noat.list), so recorded pipelines with that variant are found at the start.
  void SetPsNoAlphaWarm(bool on) { ps_noat_warm_ = on; }
  // 0.6.6: more pixel shaders whose variant the warm-up should make (the recorded pipelines' - before WarmFromDisk).
  // In memory only: ucode/noat.list still lists what was drawn.
  void SeedNoAlpha(const std::vector<uint64_t>& hashes) { noat_.insert(hashes.begin(), hashes.end()); }
  void SetMulMinAbs(bool on) { mul_min_abs_ = on; }                // job 634
  // Job 636: the leaner DXBC forms (xenos::hlsl::HlslOptions dxbc_structured_jumps ... dxbc_coalesce_moves).
  struct Lean {
    bool structured_jumps = false, mul_movc = false, short_r21 = false, short_swap = false, short_degamma = false,
         coalesce_moves = false, dead_stores = false;  // dead_stores: job 637
    bool vertex_words = false, fold_modifiers = false, merge_movs = false;  // job 638
  };
  void SetLean(const Lean& l) { lean_ = l; }
  void SetVertexIndexClamp(bool on) { vertex_index_clamp_ = on; }    // patch 0028
  // --gow2_renderer_shader_backend=dxbc: guest shaders are translated straight to DXBC (D3D12 only). Set once,
  // before the first Get.
  void SetDxbc(bool on) { dxbc_ = on; }
  void SetAsyncPixelShaders(bool on) { async_ps_ = on; }  // 0.7.0: game pixel shaders translated on the workers
  void SetAsyncVertexShaders(bool on) { async_vs_ = on; }  // 0.7.0: and vertex shaders first met by a draw
  // 0.7.0 step 6 (--gow2_renderer_vs_interpreter, the idea of Xenia Edge's ucode interpreter, our own design): a draw
  // whose vertex shader is still pending on the workers can be drawn with ONE shared interpreter vertex shader
  // (xenos::dxbc_gen::VsInterpreterShader) that runs the shader's program from the upload ring. VsInterpreter() makes
  // it on the first call (DXBC on D3D12; on Vulkan its SPIR-V, through the SPIR-V store like any translated shader) -
  // 0 when off, without the DXBC back end, or if it failed. VsInterpProgram() is the shader's program
  // (dxbc_gen::EncodeVsInterpreterProgram from the same decode as the translation), made once per shader; nullptr = not
  // interpretable (loops, calls, jumps, texture fetches, memory export), remembered. ring_*: the renderer's copy of it
  // in the upload ring, valid for the command list and release epoch it was made in.
  struct VsInterp {
    std::vector<uint32_t> words;
    uint32_t records = 0;
    mutable uint64_t ring_list = ~0ull, ring_epoch = ~0ull;
    mutable uint32_t ring_offset = UINT32_MAX;
  };
  void SetVsInterpreter(bool on) { vs_interp_on_ = on; }
  gpu::ShaderHandle VsInterpreter();
  const VsInterp* VsInterpProgram(const GuestShader& s, const uint32_t* dwords, size_t dword_count);
  // Patch 0060 (DXBC back end): slim = the exact size cuts (operands in place, no needless one-pass loop, branch-free
  // pixel prologue - the same values); canary_maths = Canary's max / min / clamp rules. Set once, before the first Get.
  void SetDxbcSlim(bool slim, bool canary_maths) {
    dxbc_slim_ = slim;
    dxbc_canary_maths_ = canary_maths;
  }
  void SetDxbcSalt(uint32_t salt) { dxbc_salt_ = salt; }  // patch 0063: test only (--gow2_renderer_dxbc_salt)
  bool Dxbc() const { return dxbc_; }
  std::string CompilerDescription() const;

 private:
  // Patch 0068: the decode / translation options of every translation (GetImpl and TranslateDxbcOnly alike).
  ucode::DecodeOptions DecodeOptions() const;
  hlsl::HlslOptions TranslateOptions(bool is_vertex, uint32_t tess_quad_segments,
                                     const uint32_t* dwords, size_t dword_count) const;
  struct Job {
    GuestShader* shader = nullptr;  // only dereferenced on the caller's thread (in Poll)
    std::string name;               // disk file name
    std::string hlsl;
    gpu::ShaderStage stage = gpu::ShaderStage::kVertex;
    // Results (written by the worker).
    bool ok = false;
    std::vector<uint8_t> bytecode;
    std::string messages;
    double ms = 0.0;
    bool overlay_job = false, overlay_warm = false;
    std::vector<uint32_t> overlay_dwords;
    hlsl::HlslOptions overlay_options;
    ucode::DecodeOptions overlay_decode;
    bool spirv_job = false;      // 0.6.2: bytecode holds DXBC going in and SPIR-V words coming out (SpvWorker)
    bool spirv_precise = false;
    bool spirv_urgent = false;   // a draw waits for it: converted only (no optimiser, not stored) - 45 ms, not ~200
    // 0.7.0: how long a shader the game needs now waits (queued or promoted -> handed to the renderer), logged by
    // FinishJob ("shader waits (needed now)"); backlog jobs are not counted until a draw promotes them.
    bool warm = false;
    std::chrono::steady_clock::time_point queued_at = std::chrono::steady_clock::now();
    // 0.7.0 (Xenia Edge's rule: a draw never translates a pixel shader itself): a game pixel shader's DXBC translation
    // (store lookup or translation, and on Vulkan its SPIR-V when not async) done on a worker; FinishJob makes the module.
    bool dxbc_job = false;
    std::vector<uint32_t> dxbc_dwords;
    hlsl::HlslOptions dxbc_options;
    ucode::DecodeOptions dxbc_decode;
    uint64_t dxbc_key = 0;
    uint32_t dxbc_tess = 0;
    bool dxbc_spirv = false, dxbc_spv_pending = false;
    hlsl::Translation dxbc_meta;
    uint64_t dxbc_seq = 0;   // order the draws first asked for it (publish order)
    bool expedited = false;  // a draw waited for it: published at once, ahead of its turn
  };
  void RunDxbcJob(Job& job);  // the worker's half of a dxbc_job (also WaitReady, inline)
  // GetImpl's HLSL path for one shader (also a background DXBC translation that the DXBC back end could not take).
  void HlslTail(GuestShader& ref, const ucode::Program& program, const hlsl::HlslOptions& options, std::string override_hlsl,
                bool pcss, uint32_t tess_quad_segments, bool warm, std::chrono::steady_clock::time_point t0,
                size_t dword_count);
  bool async_ps_ = false;  // --gow2_renderer_ps_translate_async (0.7.0)
  bool async_vs_ = false, draw_call_ = false;  // --gow2_renderer_vs_translate_async (0.7.0); inside GetDraw
  bool vs_toward_zero_ = false;  // --gow2_renderer_vs_round_toward_zero (0.7.0)
  bool vs_toward_zero_hw_ = false, vs_toward_zero_all_ = false;  // 0.7.1 (SetVsTowardZero)
  bool vs_interp_on_ = false, vs_interp_tried_ = false;  // 0.7.0 step 6 (caller's thread only)
  gpu::ShaderHandle vs_interp_ = 0;
  std::unordered_map<uint64_t, std::unique_ptr<VsInterp>> vs_interp_programs_;  // null = not interpretable
  uint64_t vs_interp_rejected_ = 0;
  uint64_t async_ps_queued_ = 0, async_ps_done_ = 0, async_ps_fallbacks_ = 0;
  double async_ps_ms_ = 0.0;
  // 0.7.0 publish order (the idea of Xenia Edge 7ac465fd6): background pixel shaders become ready in the order the draws
  // first asked for them, so an effect never shows before the passes it builds on have theirs; one a draw waits for
  // goes ahead of its turn (its turn later passes without a publish). Caller's thread only.
  void PublishDxbc(std::unique_ptr<Job> job);
  uint64_t dxbc_next_seq_ = 1, dxbc_next_publish_ = 1, async_ps_parked_ = 0;
  std::unordered_map<uint64_t, std::unique_ptr<Job>> dxbc_parked_;
  std::unordered_set<uint64_t> dxbc_published_early_;
  std::vector<float> live_waits_;   // 0.7.0: ms, FinishJob (the caller's thread)
  void NoteLiveWait(const Job& job);
  void SpvWorker();
  void QueueSpirv(GuestShader& s, const std::vector<uint8_t>& dxbc, bool precise, bool warm);
  const GuestShader& GetImpl(uint64_t ucode_hash, const uint32_t* dwords, size_t dword_count, bool is_vertex,
                             uint32_t tess_quad_segments, bool warm, bool hlsl_path = false);
  void SaveUcode(uint64_t ucode_hash, bool is_vertex, const uint32_t* dwords, size_t dword_count);
  // Patch 0084: a translated DXBC / SPIR-V shader taken into the cache (its module made, stats counted) - one place for
  // GetImpl and the warm-up, which translates on several threads first.
  // (spv_pending: bytecode is still DXBC - adopt pending and queue its conversion; spv_flags bit 0 precise, bit 1 warm)
  const GuestShader& AdoptDxbc(uint64_t key, std::unique_ptr<GuestShader> s, const std::vector<uint8_t>& bytecode,
                               const hlsl::Translation& meta, bool spv_pending = false, uint32_t spv_flags = 0);
  void UcodeWriter();  // patch 0014: writes queued ucode records off the caller's thread
  void FinishJob(std::unique_ptr<Job> job);  // the caller's half of a finished compile (Poll / WaitReady)
  std::string FileName(const std::string& stem, const std::string& hlsl) const;
  bool LoadFromDisk(const std::string& name, std::vector<uint8_t>& bytecode, bool* from_pack = nullptr);
  void SaveToDisk(const std::string& name, const std::vector<uint8_t>& bytecode, const std::string& hlsl,
                  const std::string& messages, bool ok);
  bool PackFind(const std::string& name, std::vector<uint8_t>& bytecode);  // patch 0015
  void PackAppend(const std::string& name, const std::vector<uint8_t>& bytecode);
  void Worker(ShaderCompiler* compiler);

  gpu::Backend& backend_;
  std::unique_ptr<ShaderCompiler> sync_compiler_;  // built-ins, and the cache tag
  std::vector<std::unique_ptr<ShaderCompiler>> worker_compilers_;
  std::filesystem::path dir_;
  bool dir_ok_ = false;
  std::string tag_;
  std::unordered_map<uint64_t, std::unique_ptr<GuestShader>> shaders_[2];  // [vertex]
  std::unordered_map<std::string, gpu::ShaderHandle> builtins_;
  std::unordered_map<uint64_t, gpu::ShaderHandle> native_hdr_shaders_;
  std::unordered_map<uint64_t, std::unordered_map<uint8_t, std::unique_ptr<GuestShader>>> native_hdr_overlays_;
  bool prepare_native_ui_ = false;
  bool prepare_native_effects_ = false;
  bool prepare_native_judgment_ = false;
  std::unordered_map<uint64_t,gpu::ShaderHandle> judgment_fxaa_pairs_;
  ShaderCacheStats stats_;
  bool compact_float_constants_ = false;
  bool precreating_ = false;  // b2399o: inside PrecreateNoAlpha (caller's thread only)
  bool tex_sign_by_swizzle_ = false;  // patch 0024
  bool canary_r21_ = false;  // patch 0041
  bool ps_r21_ = true;       // speed study
  bool ps_noat_warm_ = false;                 // review 19 Nov #11
  std::unordered_set<uint64_t> noat_;         // pixel shaders drawn as the no-alpha-test variant (ucode/noat.list)
  std::ofstream noat_file_;
  void NoteNoAlpha(uint64_t ucode_hash);
  bool canary_decode_ = false;  // patch 0041
  bool mulsc_toward_zero_ = false, f16_nan_zero_ = false;  // patch 0087
  bool spirv_precise_ = true;  // patch 0088
  bool ps_refactoring_ = false;  // patch 0095
  bool tex_num_format_ = false;  // patch 0040
  bool tex_post_constants_ = false;  // patch 0105
  bool tex_post_affine_ = false, mul_min_abs_ = false;  // job 634
  bool tex_post_skip_ = false;                           // speed study
  Lean lean_;                                            // job 636
  bool vertex_index_clamp_ = false;   // patch 0028
  bool dxbc_ = false;
  bool dxbc_slim_ = false, dxbc_canary_maths_ = false;  // patch 0060
  uint32_t dxbc_salt_ = 0;                              // patch 0063 (test only)
  bool record_ucode_ = false;
  size_t in_flight_ = 0;
  // Worker pool.
  std::mutex mutex_;
  std::condition_variable wake_;
  std::condition_variable done_cv_;  // a worker finished a job (WaitReady)
  std::deque<std::unique_ptr<Job>> queue_, done_;
  std::deque<std::unique_ptr<Job>> warm_queue_;  // WarmFromDisk's compiles: taken only when queue_ is empty
  std::deque<std::unique_ptr<Job>> spv_queue_, spv_warm_queue_;  // 0.6.2: SPIR-V conversions (live first, then the warm-up's)
  std::condition_variable spv_wake_;
  uint32_t spv_warm_limit_ = UINT32_MAX, spv_warm_active_ = 0;  // under mutex_
  std::vector<std::thread> spv_workers_;
  // 0.6.5 (job 1991): while the warm-up's own workers run, warm SPIR-V jobs only queue - the background threads start
  // when it ends (or at once for a live job), as before the streaming adoption. Under mutex_.
  bool spv_hold_ = false;
  void StartSpvWorkersLocked();
  uint64_t spv_jobs_done_ = 0, spv_jobs_failed_ = 0;
  double poll_spent_ms_ = 0.0;
  double spv_jobs_ms_ = 0.0;
  bool stop_ = false;
  std::vector<std::thread> workers_;
  // r070 TranslateLater: jobs (guarded by later_mutex_), finished results, and the keys outstanding (caller's thread).
  struct LaterJob;
  struct LaterDone;
  std::mutex later_mutex_;
  std::condition_variable later_wake_;
  std::deque<std::unique_ptr<LaterJob>> later_jobs_;
  std::deque<std::unique_ptr<LaterDone>> later_done_;
  bool later_stop_ = false;
  std::vector<std::thread> later_workers_;
  std::unordered_map<uint64_t, uint8_t> later_keys_[2];  // caller's thread only
  size_t later_outstanding_ = 0;                          // caller's thread only
  uint64_t later_translated_ = 0;                         // caller's thread only
  double later_ms_ = 0.0;                                 // caller's thread only
  uint64_t finished_jobs_ = 0;                            // FinishJob's thread (the caller's)
  void LaterWorker();
  static uint64_t KeyFor(uint64_t ucode_hash, bool is_vertex, uint32_t tess_quad_segments) {
    return (is_vertex && tess_quad_segments) ? ucode_hash ^ (0x7E55ull << 48) ^ (uint64_t(tess_quad_segments) << 40)
           : (!is_vertex && tess_quad_segments == 1) ? ucode_hash ^ (0xA17Full << 48)
           : (!is_vertex && tess_quad_segments) ? ucode_hash ^ (0xA17Full << 48) ^ (uint64_t(tess_quad_segments) << 40)
                                                : ucode_hash;  // GetImpl's key (no HLSL twin)
  }
  // Patch 0014 (stutter): ucode records are written by one background thread - creating a file on Windows (with the
  // virus scanner looking at it) cost ~10 ms each on the recording thread, a 700-880 ms frame when a new area brought
  // ~60 new shaders (job 292, ch05 first run).
  std::mutex ucode_mutex_;
  std::condition_variable ucode_cv_;
  // Patch 0085: each item also goes into ucode/recorded.pack (one file the warm-up reads in one go); `file` false =
  // the pack only (a recorded shader the warm-up found as a file but not yet in the pack).
  struct UcodeItem {
    std::filesystem::path path;
    std::vector<uint32_t> dwords;
    uint64_t hash = 0;
    bool is_vertex = false;
    bool file = true;
  };
  std::deque<UcodeItem> ucode_queue_;
  bool ucode_stop_ = false;
  std::thread ucode_thread_;
  // Patch 0015: the pack (any thread; guarded by pack_mutex_).
  struct PackEntry {
    uint64_t offset = 0;  // of the bytecode
    uint32_t size = 0;
    uint64_t checksum = 0;  // Fnv1a64 of the name, then the bytecode
  };
  std::mutex pack_mutex_;
  std::atomic<bool> pack_on_{false};
  std::fstream pack_;
  uint64_t pack_end_ = 0;  // where the next record goes (the end of the last good record)
  uint64_t pack_added_ = 0, pack_bad_ = 0;
  std::unordered_map<std::string, PackEntry> pack_index_;
};

uint64_t Fnv1a64(const void* data, size_t size, uint64_t seed = 1469598103934665603ull);

}  // namespace xenos::renderer
