// Layer 0 (game-free): guest textures for our renderer (S3.5 M2 start, notes/42 "Textures"). For every texture fetch
// constant a draw's shaders use, finds or creates the host texture holding that guest texture: all mips, untiled
// (xenos/texture_layout.h: Tiled2D/3D addressing, packed mip tails, the full guest layout), endian-swapped and converted
// to a host format (BC1/2/3/4/5 kept compressed; DXT3A, CTX1, 24-bit depth and 10:11:11 formats converted on the CPU).
// The fetch constant's swizzle and signedness become the view; its filter/address/LOD fields become the sampler. Gamma,
// biased components and the exponent adjust stay in the translated shader (notes/39), so texel data is uploaded raw.
//
// Invalidation: GuestWatch (CPU writes seen by the guest memory system, plus our resolves). A texture is re-uploaded
// when the version of its guest bytes changed since its last upload, checked at most once per frame per texture unless
// a callback arrived meanwhile.
//
// Host format table and swizzles follow Xenia Canary e6cd2e4 d3d12/d3d12_texture_cache.h host_formats_ (BSD-3-Clause,
// Copyright (c) Ben Vanik and Xenia project contributors); the CPU decoders for DXT3A and CTX1 follow Canary's
// texture_load_dxt3a / texture_load_ctx1 shaders. Our code (MIT) otherwise.
#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include <xenos/renderer/gpu.h>
#include <xenos/renderer/guest_watch.h>
#include <xenos/renderer/texture_pack.h>  // GitHub #481: DdsImage (pack files read on worker threads)

namespace xenos::renderer {

// Computes the 6-qword metadata + content XXH3 texture hash used by ReXGlue texture packs (rex_hash), where
// `swap_hash` is the XXH3_64bits of the base-level guest bytes.
uint64_t ComputeRexTextureHash(uint64_t swap_hash, uint32_t width, uint32_t height, uint32_t layers,
                               uint32_t pitch_div_32, uint32_t format, uint32_t endian, uint32_t dim, bool tiled,
                               bool packed, uint32_t max_level, uint32_t base_extent_bytes,
                               uint32_t mips_extent_bytes);

// In-memory dynamic texture overlays (auto-switching prompt glyphs and unit tests). `overlay_data` may be either raw
// [width:u32, height:u32, rgba...] or prefixed with the 8-byte "COGBOXOV" file header; empty removes the overlay.
// Calling SetDynamicOverlay, SetDynamicOverlayShared, or ClearDynamicOverlays automatically advances OverlayGeneration().
void SetDynamicOverlay(uint64_t hash, std::vector<uint8_t> overlay_data);
void SetDynamicOverlayShared(uint64_t hash, std::shared_ptr<const std::vector<uint8_t>> overlay_data);
void SetSuppressDiskOverlaysForPrompts(bool suppress);
bool DiskPromptOverlaysSuppressed();
void ClearDynamicOverlays();
// Unit tests only (0.6.4, GitHub #341): the texture-pack folders and the pack dump folder, as --gow2_texture_pack_dirs /
// --gow2_texture_pack_dump_dir would give them at start-up ("" = none); what was refused or dumped before is forgotten.
void SetTexturePacksForTests(const std::string& pack_dirs, const std::string& pack_dump_dir);
// Unit tests only (#481 white textures): extra milliseconds counted for every pack texture made from a file, so a test
// can stand in for a 4x pack's upload cost (0 = none, the default).
void SetPackUploadCostForTests(double ms);
uint64_t OverlayGeneration();

struct TextureCacheStats {
  uint64_t textures = 0, uploads = 0, upload_bytes = 0, bound = 0, stand_ins = 0;
  uint64_t gpu_loads = 0, gpu_load_bytes = 0, gpu_loads_stacked = 0;
  uint64_t gpu_block_loads = 0, gpu_block_subresources = 0, gpu_block_failures = 0, cpu_loads = 0;  // patch 0021
  // 0.6.2 (#311): loads that did not complete (the backend dropped part of them; the texture is loaded again) and the
  // loads repeated for that reason.
  uint64_t load_failures = 0, load_retries = 0;
  // Patch 0087: loads whose packed mip tail (level 0 packed, mip address 0) was read from the base address (Canary
  // 344fca7), and loads whose fetch constant has a per-axis gradient exponent bias (dword 4 bits 22-31; not applied).
  uint64_t packed_tail_at_base = 0, grad_exp_bias_loads = 0;
  // 0.7.0 (Canary ec5e0f40e): 2D fetches of a header with no address whose swizzle is only constant 0s / 1s, bound
  // to the 1x1 constant texture with that swizzle (they used to read the white stand-in).
  uint64_t constant_header_binds = 0;
  uint64_t gpu_volume_loads = 0;  // patch 0026  // loads done by the GPU untile (guest bytes copied to the GPU)
  uint64_t host_bytes = 0;                      // all live host textures
  // upl-n108: re-checks whose written pages all hashed the same as before (no reload), pages hashed for them, and
  // textures evicted by the host-memory cap.
  uint64_t content_unchanged = 0, pages_hashed = 0, evictions = 0, evicted_bytes = 0;
  // 0.7.2 (measure first): the eviction passes over the cap - how many, entries sorted per pass (the pass sorts every
  // entry not used this frame), and their time on the render thread (total / worst).
  uint64_t evict_passes = 0, evict_scanned = 0, evict_scan_max = 0;
  double evict_ms = 0.0, evict_ms_max = 0.0;
  uint64_t verify_reloads = 0;  // --gow2_renderer_texture_verify_frames: changes the page watch missed
  uint64_t pages_skipped = 0, volatile_reloads = 0;  // upl-n109: pages not hashed / reloads of volatile textures
  // Takeover T2: pages our resolves wrote on the GPU - kept (not re-uploaded from CPU bytes), counted as changed - and
  // CPU-path loads that read such pages (their CPU bytes are not ours: shown as a count, should stay 0).
  uint64_t gpu_pages_kept = 0, gpu_pages_changed = 0, cpu_loads_of_gpu_pages = 0;
  // GitHub #315 (review r44): texture uploads over pages our GPU once wrote but no longer GPU-current, for which pending
  // memexport read-backs were landed first (--gow2_renderer_texture_land_exports); this window.
  uint64_t land_export_calls = 0;
  // GitHub #315 (0.6.3, --gow2_renderer_bc_cpu_over_gpu auto): GPU-current pages of BC textures that took guest memory
  // over the mirror (pending memexport read-backs landed first), and the loads with at least one such page (r80 L3:
  // both count the same pages - changed since the entry's last copy); this window. bc_guest_failed_loads: BC loads that
  // kept the mirror instead because a memexport read-back over them failed (r80 L6).
  uint64_t bc_guest_loads = 0, bc_guest_pages = 0, bc_guest_failed_loads = 0;
  // Stage 7: textures loaded at the resolution scale from our scaled resolves (live entries, loads, bound slots).
  uint64_t scaled_textures = 0, scaled_loads = 0, scaled_bound = 0, scaled_bytes = 0, scaled_through_writes = 0;
  std::map<std::string, uint64_t> stand_in_reasons;  // why a slot got the white stand-in
  // Job 047 resolve-through: resolves that wrote a cached texture directly (its reload skipped); resolves that matched
  // a texture whose content was already out of date (normal reload); writes whose version moved meanwhile.
  uint64_t through_writes = 0, through_out_of_date = 0, through_raced = 0;
  // Patch 0137 (frame-rate research): where texture binding time goes as the cache grows. Slot-cache hits (no lookup)
  // and misses; lookups that ended at "no write anywhere" (epoch), at "its pages unchanged" (version walk), or went on
  // to re-check bytes; 4 KB pages walked by those version checks; watch epoch changes seen by Bind.
  uint64_t slot_hits = 0, slot_misses = 0, lookups = 0, lookup_epoch_hits = 0, lookup_version_hits = 0;
  uint64_t lookup_rechecks = 0, version_pages = 0, epoch_changes = 0;
  uint64_t slot_revalidated = 0;  // 19 Nov: slot results kept across a watch epoch (their textures' pages unwritten)
  uint64_t swap_hash_skipped_gpu = 0;  // 19 Nov: reloads of GPU-written (uncompressed) textures not hashed for packs / overlays
  // 0.4.5 texture-time research: wall time inside Bind (all of it), inside Lookup (incl. loads), inside Load, and
  // in RunGpuJobs; slot-cache misses whose fetch constant was the same as the slot's last one apart from the epoch.
  double bind_ms = 0, lookup_ms = 0, load_ms = 0, gpu_jobs_ms = 0;
  uint64_t slot_epoch_misses = 0;
  // job 1207: reloads per frame by reason, and their guest bytes
  uint64_t reload_gpu = 0, reload_volatile = 0, reload_cpu = 0, reload_bytes = 0;
};

class TextureCache {
 public:
  TextureCache(gpu::Backend& backend, const uint8_t* guest_physical_base, GuestWatch& watch)
      : backend_(backend), guest_(guest_physical_base), watch_(watch) {}
  ~TextureCache();  // GitHub #481: stops the pack-file reader threads
  TextureCache(const TextureCache&) = delete;
  TextureCache& operator=(const TextureCache&) = delete;
  // `fetch` = the 192 fetch-constant dwords (register 0x4800 on). Fills views (index = binding register t0-t95) and
  // samplers (s0-s31) for the slots in the three masks. Returns the number of slots that got a stand-in.
  uint32_t Bind(const uint32_t* fetch, uint32_t slots_2d, uint32_t slots_cube, uint32_t slots_3d, uint64_t frame,
                gpu::TextureView views[96], gpu::SamplerDesc samplers[32]);
  const TextureCacheStats& Stats() const { return stats_; }
  // Unit tests only (#481): pack files asked for and not yet read by the reader threads
  size_t PackReadsPendingForTests();
  uint64_t CreateRetries() const { return create_retries_total_; }  // patch 0149: session totals
  uint64_t ScaledDropped() const { return scaled_evicted_total_; }
  // GPU loads (upl-n106): uncompressed 2D textures are untiled by this compute pipeline (builtin kUntileCs) from the
  // guest-memory buffer instead of on the CPU. 0 = CPU only.
  void SetGpuUntile(gpu::PipelineHandle untile) { untile_ = untile; }
  // Gears 3: the same untile writing one z slice of a 3D host texture (stacked textures fetched as 3D).
  void SetGpuUntile3D(gpu::PipelineHandle untile3d) { untile3d_ = untile3d; }
  // Patch 0021 (Canary texture_cache): BC1-5 textures (2D, arrays, cubes) also load on the GPU from the mirror through
  // this pipeline (builtin kUntileBlocksCs) and the backend's scratch buffer. 0 = CPU path, as before.
  void SetGpuUntileBlocks(gpu::PipelineHandle untile_blocks) { untile_blocks_ = untile_blocks; }
  // Batched texture loads (--gow2_renderer_texture_batch): a GPU-path load's untile dispatches (and BC scratch copies)
  // are recorded at the end of the draw's Bind, after every upload that Bind made, instead of between them - so the
  // guest-memory mirror changes state once per draw instead of twice per texture, and the backend can batch the scratch
  // copies (notes/texture-batching-2026-10-29.md).
  void SetBatchLoads(bool on) { batch_loads_ = on; }
  // Patch 0026: true 3D textures (32/64/128bpp raw-copy formats) untiled on the GPU into a 3D host texture.
  void SetGpuUntileVolume(gpu::PipelineHandle untile_volume) { untile_volume_ = untile_volume; }
  void ResetCounters();
  // Host-memory cap (upl-n108): past it, textures not bound this frame or the previous one are destroyed, least
  // recently used first, down to 90% of the cap. 0 = no cap. Call EndFrame once per frame.
  void SetHostMemoryCap(uint64_t bytes) { cap_bytes_ = bytes; }
  // Job 150 diagnostic (the ch18 title overwritten): a texture unchanged for at least `frames` frames and then reloaded
  // with changed bytes is reported, with whether its pages were last written by our resolves (GPU) or the CPU.
  struct StaleReload {
    uint32_t base_start = 0, base_length = 0, mip_start = 0, mip_length = 0;
    uint32_t guest_format = 0, width = 0, height = 0;
    uint64_t frame = 0, loaded_frame = 0;
    bool gpu_pages = false;  // any of its pages holds our resolve's data (takeover T2)
  };
  // Job 042 (Gears 3 ground flicker): called before a CPU-path load reads guest memory that our GPU wrote last (any
  // GPU-current page in [start, start + length)), so the owner can bring pending GPU results (memexport readbacks)
  // into guest memory first.
  // Job 284 diagnostic (Gears 2 ch10 rainbow flash: a colour-grading volume texture): for textures whose guest base
  // is in `bases`, during frames [first, last], log every lookup once per frame and texture - what the cache did (hit
  // with no write since, checked unchanged, reloaded, new), the frame of its last load, and the XXH3 of its guest bytes
  // now and at that load - and save the guest bytes as <dir>/probe-<base>-<frame>.bin.
  void SetProbe(std::vector<uint32_t> bases, uint64_t first, uint64_t last, std::string dir) {
    probe_bases_ = std::move(bases);
    probe_first_ = first;
    probe_last_ = last;
    probe_dir_ = std::move(dir);
  }
  // r26 R1: also flush before loads over pages our GPU wrote at some time (not only GPU-current ones) - with
  // --gow2_renderer_export_settle (the green-vine change); off = as before
  void SetFlushEverGpuWritten(bool on) { flush_ever_gpu_ = on; }
  // GitHub #315 (#202): BC textures take guest memory for pages our GPU wrote last, after landing pending memexport
  // read-backs over them (--gow2_renderer_bc_cpu_over_gpu, resolved by the renderer); off = the mirror's bytes
  void SetBcGuestOverMirror(bool on) { bc_guest_over_mirror_ = on; }
  // The hook returns false when a memexport read-back over the range failed (guest memory lacks the export there).
  void SetBeforeCpuLoadOfGpuPages(std::function<bool(uint32_t start, uint32_t length)> hook) {
    before_cpu_load_ = std::move(hook);
  }
  // #315 diagnostic (--gow2_renderer_bc_gpu_page_log): who wrote a GPU-current page last, kGpuPage* bits (0 = unknown).
  static constexpr uint8_t kGpuPageResolve = 1, kGpuPageExport = 2, kGpuPageExportPartial = 4, kGpuPageExportRefused = 8;
  void SetGpuPageOrigin(std::function<uint8_t(uint32_t page)> origin) { gpu_page_origin_ = std::move(origin); }
  void SetStaleReloadReport(uint32_t frames, std::function<void(const StaleReload&)> report) {
    stale_after_ = frames;
    on_stale_ = std::move(report);
  }
  // A fetch whose dimension doesn't match the texture (cube fetch of a 2D texture, or the reverse) reads zero, as
  // Canary's null view does (default), instead of the white stand-in.
  void SetMismatchZero(bool on) { mismatch_zero_ = on; }
  // Added to the LOD bias of textures with mips: an upscaler's scene is below the output, so the game's own mip choice
  // is too blurry for it (notes/82). Rendered targets have no mips and are left alone.
  void SetMipBias(float bias) { mip_bias_ = bias; }
  // Patch 0087 (Canary texture_util.cc, 344fca7): a texture whose level 0 is already the packed mip tail keeps its whole
  // tail at the base address - also when D3D left the mip address at 0 (then we used to load level 0 only).
  void SetPackedTailAtBase(bool on) { packed_tail_at_base_ = on; }
  void EndFrame(uint64_t frame);

  // Stage 7 (notes/53, job 190): textures whose memory our resolves wrote at the resolution scale. The renderer answers
  // whether the base level (guest base address, extent in bytes) is wholly held by its scaled copy of guest memory and
  // still current; if so the texture is loaded from that copy at scale x size (kScaledLoadCs) and its slot is reported
  // in LastScaledMask(), so the shaders use the guest size for texel maths.
  struct ScaledSource {
    gpu::TextureHandle words = 0;  // the R32_UINT chunk texture holding the scaled copy of [chunk_base, + chunk_bytes)
    uint32_t chunk_base = 0, chunk_width = 0, chunk_bytes = 0;
    uint64_t gen = 0;  // changes whenever the extent's memory is written
    // Job 193: when the extent is not wholly scaled-current, its pages that are / are not.
    uint32_t pages_scaled = 0, pages_other = 0;
  };
  using ScaledLookup = std::function<bool(uint32_t base, uint32_t extent_bytes, ScaledSource& out)>;
  void SetScaled(uint32_t scale, gpu::PipelineHandle load, ScaledLookup lookup) {
    if (scale != scale_) DropScaledEntries();  // 0.4.9 task 7: they were made at the old scale (live settings)
    scale_ = scale;
    scaled_load_ = load;
    scaled_lookup_ = std::move(lookup);
  }
  // 0.4.9 task 7: frees every scaled texture (made again from its resolve when a draw needs it). Returns the count.
  uint32_t DropScaledEntries();
  // Slots (bit k = fetch constant k) whose 2D view the last Bind took from a scaled texture.
  uint32_t LastScaledMask() const { return last_scaled_mask_; }
  // Only queried for additional post-scene screen-space UI; never replaces scene lineage.
  uint32_t IndependentUiMask(uint32_t slots);
  struct SceneInput { uint32_t base=0,length=0,width=0,height=0; gpu::TextureHandle texture=0; };
  bool BoundSceneInput(uint32_t slot,const uint32_t* fetch,SceneInput& out) const;

  // Job 047 (resolve-through): a resolve into tiled guest memory at `base` (pitch in texels, 4 or 8 bytes per texel)
  // can write the cached texture that the GPU untile would load from those bytes, if one exists (single level, same
  // base/pitch/size per texel) and is current - its content equals the bytes before the resolve - or the resolve
  // rectangle covers it wholly. Then the resolve shader writes it too (kWordsToGuestThroughCs) and ResolveThroughWritten
  // records it as current, so the next fetch needs no reload.
  struct ResolveThrough {
    gpu::TextureHandle texture = 0;
    uint32_t code = 0, endian = 0, width = 0, height = 0;
    uint32_t offset_x = 0, offset_y = 0, base = 0;
    void* entry = nullptr;
    uint64_t version_before = 0;
    bool covers = false;
    bool direct_ok = false;
  };
  bool FindResolveThrough(uint32_t base, uint32_t pitch, uint32_t bpb_log2, uint32_t dx, uint32_t dy, uint32_t w,
                          uint32_t h, ResolveThrough& out);
  // Stage 7: invalidate scaled cache entries pointing to a retired chunk texture handle.
  void InvalidateScaledChunk(gpu::TextureHandle words);
  void RetargetScaledChunk(gpu::TextureHandle old_words, gpu::TextureHandle new_words);
  void NoteScaledChunkWritten(uint32_t extent_start, uint32_t extent_length, uint32_t bpb_log2);
  void NoteMirror1xWritten(uint32_t extent_start, uint32_t extent_length, uint32_t bpb_log2);
  struct ScaledResolveThrough {
    gpu::TextureHandle texture = 0;
    gpu::TextureHandle chunk_texture = 0;
    uint32_t code = 0, endian = 0, width = 0, height = 0;
    uint32_t offset_x = 0, offset_y = 0, base = 0;
    void* entry = nullptr;
    uint64_t version_before = 0;
    uint32_t overlap_count = 0;
    bool covers = false;
    bool sole_entry = false;
    bool direct_ok = false;
    bool guest_lean_ok = false;
  };
  bool FindScaledResolveThrough(uint32_t base, uint32_t pitch, uint32_t bpb_log2, uint32_t dx, uint32_t dy,
                                uint32_t w, uint32_t h, gpu::TextureHandle chunk_texture, ScaledResolveThrough& out,
                                bool smart_direct = false);
  void ScaledResolveThroughWritten(const ScaledResolveThrough& t, uint32_t extent_start, uint32_t extent_length,
                                   bool direct_only = false);
  // After the resolve's dispatch and its GuestWatch::MarkGpuWritten(extent_start, extent_length).
  void ResolveThroughWritten(const ResolveThrough& t, uint32_t extent_start, uint32_t extent_length);
  // Job 047 check: a new texture holding what the GPU untile loads from the same memory now (in queue order), to
  // compare with the texture the resolve wrote. Its texel size in bytes in `texel_bytes`. The caller destroys it.
  gpu::TextureHandle UntileCopyForCheck(const ResolveThrough& t, uint32_t& texel_bytes);

  static void SetPhaseTiming(bool on);  // review 19 Nov #6: the load / bind / lookup timers (off = no clock reads)
  static void SetDynamicOverlay(uint64_t hash, std::vector<uint8_t> overlay_data) {
    ::xenos::renderer::SetDynamicOverlay(hash, std::move(overlay_data));
  }
  static void SetDynamicOverlayShared(uint64_t hash, std::shared_ptr<const std::vector<uint8_t>> overlay_data) {
    ::xenos::renderer::SetDynamicOverlayShared(hash, std::move(overlay_data));
  }
  static void SetSuppressDiskOverlaysForPrompts(bool suppress) {
    ::xenos::renderer::SetSuppressDiskOverlaysForPrompts(suppress);
  }
  static void ClearDynamicOverlays() { ::xenos::renderer::ClearDynamicOverlays(); }
  static uint64_t OverlayGeneration() { return ::xenos::renderer::OverlayGeneration(); }

 private:
  // 0.7.0 (Canary ec5e0f40e): a 1x1 white RGBA8 texture, made on first use, viewed through the swizzle of a header
  // that has no data and asks only for constant components.
  gpu::TextureHandle ConstantTexture();
  gpu::TextureHandle PendingTexture();   // Linux port
  gpu::TextureHandle constant_texture_ = 0;
  bool constant_texture_failed_ = false;
  struct OverlayVariant {
    gpu::TextureHandle texture = 0;
    uint32_t ov_scale = 1;
    uint64_t host_bytes = 0;
    bool has_overlay = false;
    std::shared_ptr<const std::vector<uint8_t>> overlay_ref;
  };
  struct Entry {
    gpu::TextureHandle texture = 0;
    gpu::Format format = gpu::Format::kUnknown;
    uint32_t base_start = 0, base_length = 0, mip_start = 0, mip_length = 0;
    uint64_t version = ~0ull;
    uint64_t ui_checked_version = ~0ull;
    bool ui_cpu_authored = false;
    uint64_t checked_frame = ~0ull, callbacks_at_check = 0;
    uint64_t host_bytes = 0;
    uint64_t last_used = 0;  // frame of the last Bind
    uint64_t freed_at_load = 0;  // patch 0149: freed_total_ when it was loaded (a failed creation retries after a free)
    uint64_t released_at_load = 0;  // 0.7.0: the backend's ResourcesReleased() then (a free outside this cache counts too)
    uint32_t create_fails = 0;      // 0.7.0: refused creations of this content in a row (the retry waits 300 frames << n)
    uint64_t loaded_frame = ~0ull;  // frame of the last (re)load (job 150 diagnostic)
    uint64_t probe_load_hash = 0;   // job 284: XXH3 of the guest bytes at the last (re)load (probed textures only)
    uint64_t verify_hash = 0, verify_frame = 0;  // --gow2_renderer_texture_verify_frames (#131 / #59 Proton fallback)
    std::string failure;  // non-empty: this guest texture can't be represented (stand-in)
    bool load_failed = false;  // 0.6.2 (#311): the last Load did not complete; Lookup loads it again (once a frame)
    uint64_t retry_frame = ~0ull;
    bool deferred = false;  // 23 Nov (stutter): new texture held back - this frame's load budget was used (loads later)
    uint64_t deferred_frame = ~0ull;  // first frame it was held back (loaded anyway 8 frames later)
    uint64_t reload_deferred_frame = ~0ull;  // Linux port: first frame its changed-content reload was held back
    uint32_t retry_count = 0;
    bool dimension_mismatch = false;  // the failure is a fetch-dimension mismatch (zero view, see SetMismatchZero)
    bool gpu_storage = false;  // created with UAV access: loads go through the GPU untile
    uint32_t ov_scale = 1;     // job 661: an overlay N times the guest size made the host texture N times bigger
    uint64_t overlay_gen = 0;  // overlay generation at the last Load
    bool has_overlay = false;  // whether an overlay or replacement was applied at the last Load
    uint64_t variant_swap_hash = 0;  // base-level XXH3 hash for which `overlay_variants` is valid
    bool swap_checked = false;  // PR117 fix: content hashed at the last Load (a generation bump need not reload it)
    bool prompt_known = false;  // PR117 fix: that content is a prompt atlas / alias or had an overlay
    std::unordered_map<const std::vector<uint8_t>*, OverlayVariant> overlay_variants;
    uint64_t TotalHostBytes() const {
      if (overlay_variants.empty()) return host_bytes;
      uint64_t sum = 0;
      for (const auto& [_, var] : overlay_variants) sum += var.host_bytes;
      return sum;
    }
    // GPU path: the page versions of [base] and [mip] last copied to the GPU's guest-memory mirror, so a reload copies
    // only the 4 KB pages written since (upl-n107).
    std::vector<uint32_t> copied_pages[2];
    uint32_t copied_start[2] = {}, copied_length[2] = {};
    // Content validation (upl-n108): per 4 KB page of [base] and [mip], the version and XXH3 of its bytes at the last
    // check. A version change re-hashes only the pages whose version moved; when every one hashes the same (a 4 MB
    // block bump, or a rewrite of the same bytes) the texture is not reloaded.
    std::vector<uint32_t> page_versions[2];
    std::vector<uint64_t> page_hashes[2];
    uint32_t hashed_start[2] = {}, hashed_length[2] = {};
    uint32_t changed_streak = 0, checks = 0;  // upl-n109: consecutive changed checks (volatile at 2)
    bool hashes_stale = false;
    // Stage 7: scaled entries - the source generation and texture last loaded from.
    uint64_t scaled_gen = ~0ull;
    gpu::TextureHandle scaled_words = 0;
    // Job 047 resolve-through: a single-level tiled 2D GPU-untile texture (base level not in a packed tail) that a
    // resolve can write directly; its untile parameters.
    bool through_ok = false, through_indexed = false;
    uint32_t through_base = 0, through_pitch = 0, through_bpb_log2 = 0, through_code = 0, through_endian = 0;
    uint32_t width = 0, height = 0;
    // Texture packs (KiltedKernel, --gow2_texture_pack_dirs): the content hash whose pack file this host texture holds
    // (its size, format and mips are the file's), 0 = the guest texture's own
    uint64_t pack_hash = 0;
    bool pack_complete = false;  // r95 M1: that file is in it whole (uploaded with no drop) - a reload need not read it
    // 0.6.4 (GitHub #341): `texture` is the shared host texture of pack_hash (pack_shared_), not this entry's own: never
    // destroyed through this entry (ReleasePack); host_bytes is 0 (the shared texture's bytes are counted once).
    bool pack_shared = false;
    // GitHub #481: the content hash whose pack file is being read on a worker thread; meanwhile `texture` is the guest's
    // own picture. Lookup loads the pack file into it once the read is done. 0 = nothing waiting.
    uint64_t pack_wait = 0;
  };
  // Stage 7: the scaled entry for a 2D fetch constant if its texture is held by a current scaled resolve, else null.
  Entry* LookupScaled(const uint32_t* tf);
  // Re-hashes the pages of `e` whose version changed; true if any page's bytes differ (or the ranges changed).
  bool PagesChanged(Entry& e, bool from_check = true);
  // 0 = 2D, 1 = cube, 2 = 3D host texture.
  Entry& Lookup(const uint32_t* tf, uint32_t host_kind, uint64_t frame);
  void Load(Entry& e, const uint32_t* tf, uint32_t host_kind);
  void FailLoad(Entry& e, gpu::TextureHandle tex, bool created, const char* why);  // 0.6.2 (#311)
  // Destroys e's host texture (and the bookkeeping that points at it) so the next load creates one of a new shape.
  void DestroyHost(Entry& e);
  // Texture packs: loads e from a pack's DDS file instead of guest memory; false (nothing changed) when the file cannot
  // stand in for this texture (unreadable, wrong size or mips, a signed fetch) - the guest texture loads as usual.
  bool LoadFromPack(Entry& e, const uint32_t* tf, const std::filesystem::path& file, uint64_t hash, uint32_t w, uint32_t h,
                    uint32_t mips, uint32_t base_start, uint32_t base_length, uint32_t mip_start, uint32_t mip_length);
  void StandIn(const std::string& why);
  // 0.6.4 (GitHub #341): texture packs - one host texture per pack file content (pack hash), shared by every entry that
  // shows it. Entries are keyed by guest address, and the game's streaming pool moves its textures around all the time:
  // before, each new address read the (large) DDS file from disk again and uploaded it, on the render thread - a hitch
  // each time with 4x packs. A shared texture no entry uses any more is kept (counted in HostBytes) until the cap needs
  // the memory, so a texture the game streams back in shows at once.
  struct PackShared {
    gpu::TextureHandle texture = 0;
    gpu::Format format = gpu::Format::kUnknown;
    uint64_t bytes = 0;
    uint32_t refs = 0;
    uint64_t last_used = 0;  // frame it was last released (refs 0) or taken
  };
  std::unordered_map<uint64_t, PackShared> pack_shared_;
  uint64_t frame_now_ = 0;  // Lookup's frame (ReleasePack stamps it)
  double frame_load_ms_ = 0.0;      // 23 Nov: time spent loading new textures this frame (load budget)
  gpu::TextureHandle pending_texture_ = 0;   // Linux port: the 1x1 colour drawn for a held-back new texture
  bool pending_texture_failed_ = false;
  double frame_reload_ms_ = 0.0;    // Linux port: time spent re-checking / reloading changed textures this frame
  uint64_t reloads_deferred_ = 0;   // Linux port: reloads held back by --gow2_renderer_texture_reload_budget_ms
  // #481 (white textures with a 4x pack): time spent making pack textures from files this frame. It has a budget of its
  // own (the same number of ms), so big pack uploads no longer hold the game's own new textures back as stand-ins;
  // a pack file that does not fit this frame waits, with the game's own texture drawn meanwhile.
  double frame_pack_ms_ = 0.0;
  uint64_t pack_held_ = 0;  // pack uploads moved to a later frame by that budget (log)
  // ms since t0, less what pack uploads added to frame_pack_ms_ since pack_ms_before (never below 0)
  double LoadMsLessPack(std::chrono::steady_clock::time_point t0, double pack_ms_before) const {
    const double all = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return std::max(0.0, all - (frame_pack_ms_ - pack_ms_before));
  }
  uint64_t budget_frame_ = ~0ull;  // b2397c: the frame frame_load_ms_ counts (Bind starts it again on a new frame)
  uint32_t deferred_this_frame_ = 0;  // new textures held back this frame
  uint64_t deferred_total_ = 0;
  uint64_t pack_reads_ = 0, pack_reuses_ = 0, pack_freed_ = 0, pack_logged_reads_ = ~0ull, pack_logged_reuses_ = ~0ull;
  // Drops e's reference to its shared pack texture (the texture stays in pack_shared_); e.texture = 0.
  void ReleasePack(Entry& e);
  // Destroys shared pack textures no entry uses, least recently used first, until HostBytes <= target (0: all of them).
  void FreeUnusedPacks(uint64_t target);
  // GitHub #481 (0.6.8's 4 ms texture-load budget + 4x packs: each pack file read on the render thread used the whole
  // budget, so the other new textures waited as white stand-ins for seconds, then landed together). Pack files are read
  // on worker threads now (--gow2_texture_pack_async); the guest texture shows until the file is in memory.
  struct PackRead {
    std::shared_ptr<texpack::DdsImage> image;  // done and readable
    std::string why;                           // done and refused (with image null)
    bool done = false;
    // last time an entry waiting for it asked (Lookup, every bind): a read nobody asked for in 2 s is not made, and a
    // result nobody asked for in 2 s is dropped (its entry went or got other content) - the read-ahead cap never fills
    // with files nothing waits for (review 26 Nov)
    std::chrono::steady_clock::time_point asked{};
  };
  enum class PackPoll { kPending, kReady, kFailed, kInline };  // kInline: no reader thread - read it here
  // Asks for `file` (unless already asked) and says where its read stands; kReady / kFailed hand the result over (image
  // or why) and forget it.
  PackPoll TakePackRead(uint64_t hash, const std::filesystem::path& file, std::shared_ptr<texpack::DdsImage>& image,
                        std::string& why);
  // Lookup's question for an entry waiting for `hash` (it also marks the read as still wanted): kReady = load it now
  // (read, or the texture already shared); kPending = not yet (asked again here when it had been dropped).
  PackPoll PackReadState(uint64_t hash);
  void PackWorker();
  void SweepPackReads();  // EndFrame: results nobody asked for in 2 s go (their entry was evicted or got other content)
  std::mutex pack_io_mutex_;
  std::condition_variable pack_io_cv_;
  std::deque<std::pair<uint64_t, std::filesystem::path>> pack_io_queue_;
  std::unordered_map<uint64_t, PackRead> pack_io_;
  std::vector<std::thread> pack_io_threads_;
  bool pack_io_stop_ = false;
  bool pack_io_broken_ = false;  // the reader threads could not start: files are read at first use (render thread only)
  uint64_t pack_io_bytes_ = 0;  // bytes of done, unclaimed images (workers wait above kPackReadAheadBytes)
  static constexpr uint64_t kPackReadAheadBytes = 512ull << 20;
  uint64_t pack_async_reads_ = 0, pack_upgrades_ = 0;  // stats: files read on workers, entries switched to their file

  gpu::Backend& backend_;
  const uint8_t* guest_;
  uint64_t last_bind_epoch_ = 0;  // patch 0137
  uint64_t last_bind_overlay_gen_ = 0;
  GuestWatch& watch_;
  struct Key {
    uint64_t a, b;
    bool operator==(const Key&) const = default;
  };
  struct KeyHash {
    // Patch 0144 (frame-rate item 1): a full 64-bit mix. The old hash (a * c ^ (b + (a >> 29))) left the texture's
    // base address (fetch dword 1 bits 12-31) out of the low bits, and the standard library picks the bucket from the
    // low bits - so textures that differ only by address shared buckets and lookups got slower as the cache grew.
    static uint64_t Mix(uint64_t x) {  // splitmix64 finaliser
      x ^= x >> 30;
      x *= 0xBF58476D1CE4E5B9ull;
      x ^= x >> 27;
      x *= 0x94D049BB133111EBull;
      return x ^ (x >> 31);
    }
    size_t operator()(const Key& k) const { return size_t(Mix(k.a ^ Mix(k.b + 0x9E3779B97F4A7C15ull))); }
  };
  std::unordered_map<Key, std::unique_ptr<Entry>, KeyHash> entries_;
  std::unordered_map<Key, std::unique_ptr<Entry>, KeyHash> scaled_entries_;  // Stage 7
  std::unordered_multimap<uint32_t, Entry*> through_;  // job 047: resolve-through entries by base address
  uint32_t scale_ = 1;
  gpu::PipelineHandle scaled_load_ = 0;
  ScaledLookup scaled_lookup_;
  uint32_t last_scaled_mask_ = 0;
  // Per fetch slot: the last result, reused while the slot's six fetch-constant dwords, the dimensions the shaders use
  // and the guest-watch epoch are unchanged (upl-n102: Bind was 8-10 ms/frame).
  struct SlotCache {
    bool valid = false;
    uint32_t tf[6] = {};
    uint32_t kinds = 0;
    uint64_t epoch = 0;
    gpu::SamplerDesc sampler;
    gpu::TextureView views[3];
    Entry* entries[3] = {};  // for the LRU stamp on a hit
    uint32_t stand_ins = 0, bound = 0;
    bool scaled = false;  // Stage 7: the 2D view is a scaled texture
  };
  SlotCache slot_cache_[32];
  uint64_t freed_total_ = 0;  // patch 0149: host textures freed this session (evicted, scaled dropped)
  uint64_t create_retries_total_ = 0, scaled_evicted_total_ = 0;
  TextureCacheStats stats_;
  std::vector<uint8_t> scratch_;
  gpu::PipelineHandle untile_ = 0;
  gpu::PipelineHandle untile3d_ = 0;
  gpu::PipelineHandle untile_blocks_ = 0;  // patch 0021
  bool batch_loads_ = false;
  std::vector<std::function<void()>> gpu_jobs_;  // batched loads: this Bind's untile work, run at its end
  void RunGpuJobs();
  gpu::PipelineHandle untile_volume_ = 0;  // patch 0026
  uint64_t cap_bytes_ = 0;
  bool mismatch_zero_ = true;
  float mip_bias_ = 0.0f, last_bind_mip_bias_ = 0.0f;
  bool packed_tail_at_base_ = true;  // patch 0087
  uint32_t stale_after_ = 0;
  std::function<void(const StaleReload&)> on_stale_;
  std::function<bool(uint32_t start, uint32_t length)> before_cpu_load_;
  std::function<uint8_t(uint32_t page)> gpu_page_origin_;  // SetGpuPageOrigin (#315 diagnostic)
  bool flush_ever_gpu_ = false;  // SetFlushEverGpuWritten (r26 R1)
  bool bc_guest_over_mirror_ = false;  // SetBcGuestOverMirror (#315)
  std::vector<uint32_t> probe_bases_;
  uint64_t probe_first_ = 0, probe_last_ = 0;
  std::string probe_dir_;
  std::vector<std::pair<uint64_t, uint32_t>> probe_done_;  // (frame, base) already logged
  bool Probed(const uint32_t* tf, uint64_t frame) const;
  uint64_t GuestHash(const Entry& e) const;
  void Probe(const Entry& e, const uint32_t* tf, uint64_t frame, const char* what);
  static constexpr size_t kPageWords = (512u << 20) >> (GuestWatch::kPageShift + 6);
  std::array<uint64_t, kPageWords> direct_only_pages_[2]{};
  std::array<uint64_t, kPageWords> chunk_needed_pages_[2]{};
  std::array<uint64_t, kPageWords> guest_mirror_pages_[2]{};
  std::array<uint64_t, kPageWords> direct_1x_pages_[2]{};
  std::array<uint64_t, kPageWords> mirror_1x_needed_pages_[2]{};
  uint32_t s5_poison_logs_ = 0;
  uint32_t s6_poison_logs_ = 0;
  static void MarkPageBit(std::array<uint64_t, kPageWords>& bits, uint32_t page) {
    if ((page >> 6) < kPageWords) bits[page >> 6] |= 1ull << (page & 63);
  }
  static void MarkPageRange(std::array<uint64_t, kPageWords>& bits, uint32_t start, uint32_t len) {
    start &= 0x1FFFFFFFu;
    if (!len) return;
    const uint32_t p0 = start >> GuestWatch::kPageShift;
    const uint32_t p1 = std::min<uint32_t>((start + len - 1) >> GuestWatch::kPageShift, uint32_t(kPageWords * 64 - 1));
    for (uint32_t p = p0; p <= p1; ++p) bits[p >> 6] |= 1ull << (p & 63);
  }
  static void ClearPageRange(std::array<uint64_t, kPageWords>& bits, uint32_t start, uint32_t len) {
    start &= 0x1FFFFFFFu;
    if (!len) return;
    const uint32_t p0 = start >> GuestWatch::kPageShift;
    const uint32_t p1 = std::min<uint32_t>((start + len - 1) >> GuestWatch::kPageShift, uint32_t(kPageWords * 64 - 1));
    for (uint32_t p = p0; p <= p1; ++p) bits[p >> 6] &= ~(1ull << (p & 63));
  }
  static bool AnyPageBit(const std::array<uint64_t, kPageWords>& bits, uint32_t start, uint32_t len) {
    start &= 0x1FFFFFFFu;
    if (!len) return false;
    const uint32_t p0 = start >> GuestWatch::kPageShift;
    const uint32_t p1 = std::min<uint32_t>((start + len - 1) >> GuestWatch::kPageShift, uint32_t(kPageWords * 64 - 1));
    const uint32_t w0 = p0 >> 6, w1 = p1 >> 6;
    for (uint32_t w = w0; w <= w1; ++w) {
      uint64_t mask = ~0ull;
      if (w == w0) mask &= ~0ull << (p0 & 63);
      if (w == w1 && (p1 & 63) < 63) mask &= (1ull << ((p1 & 63) + 1)) - 1;
      if (bits[w] & mask) return true;
    }
    return false;
  }
};

}  // namespace xenos::renderer
