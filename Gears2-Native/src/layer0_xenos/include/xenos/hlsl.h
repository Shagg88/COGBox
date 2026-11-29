// Layer 0 (game-free): Xbox 360 GPU (Xenos) shader microcode -> HLSL (Stage 3 step S3.3, notes/36, 38, 39).
// Input is the decoded program from xenos/ucode.h (S3.2); output is one HLSL source per shader that compiles with DXC
// for both D3D12 (DXIL, Shader Model 6.6) and Vulkan (SPIR-V, vulkan1.3). The binding layout below is the contract the
// S3.5 device must follow; notes/39 has the same table.
//
// Semantics follow Xenia (Copyright Ben Vanik and Xenia project contributors) via rexglue, BSD-3-Clause: the CPU shader
// interpreter (src/graphics/pipeline/shader/interpreter.cpp) for ALU, control flow and vertex fetch, and the DXBC
// translator (dxbc_translator*.cpp) for texture fetch, position completion and pixel parameter generation. Where the
// two differ, the choice is written next to the code. XenosRecomp (MIT, hedge-dev) was read for structure only; nothing
// is copied from it. This file and hlsl.cpp are our own code (MIT).
//
// Standalone on purpose (standard library only), like ucode.h.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <xenos/ucode.h>

namespace xenos::hlsl {

// 0.6.5: every field is part of the DXBC store's key - a new field must also go into ShaderCache::DxbcStoreKey
// (shader_cache.cpp), or a stored translation made with the other value could be used.
struct HlslOptions {
  // Patch 0059 (DXBC back end only - the HLSL path ignores these; all off = the 0055 output, unchanged):
  // dxbc_loop_only_if_needed: a straight-line shader is wrapped in a one-pass loop only when it has a conditional
  // exec_end (the only thing that `break`s out of it).
  bool dxbc_loop_only_if_needed = false;
  // dxbc_canary_minmax: max / min as Canary (dxbc_shader_translator_alu.cc: SM3 `a >= b ? a : b` / `a < b ? a : b`,
  // 2 instructions) instead of the FTZ + total-order + NaN emulation (~20), and result clamps as DXBC _sat.
  bool dxbc_canary_minmax = false;
  // dxbc_salt != 0: one dead instruction carrying this value, so the bytecode (and the driver's cache key) is unique -
  // for the pipeline benchmark, which must time the driver's real compile.
  uint32_t dxbc_salt = 0;
  // perf 23 Nov (2): dxbc_no_checksum - the container's MD5 left zero. Only where nothing checks it: the Vulkan path
  // converts the DXBC to SPIR-V and never gives it to D3D12 (the MD5 was ~5 % of a translation).
  bool dxbc_no_checksum = false;
  // Patch 0060: dxbc_direct_operands - ALU sources without abs / negate and with absolute addressing are used in
  // place (register or constant buffer, swizzled) instead of being copied to a temp first. Same values.
  bool dxbc_direct_operands = false;
  // Patch 0060: dxbc_slim_prologue - the pixel shader's interpolator and pixel-parameter copies as selects (4 tests per
  // instruction) instead of one if / mov / endif per register. Same values.
  bool dxbc_slim_prologue = false;
  // Kills become demote-to-helper (HLSL `discard` keeps the lane as a helper on D3D12; on Vulkan 1.3 DXC lowers it to
  // OpDemoteToHelperInvocation). Kept as an option so a terminate variant can be tried if a game depends on it.
  bool kill_as_demote = true;
  // Name of the entry point.
  std::string entry = "main";
  // Vertex shaders: N > 0 makes the variant for Xenos quad-patch tessellation (prim 0x12, notes/51 section 10): the
  // host draws patch_count * 6 * N * N vertices with no vertex streams, and the prologue gives the guest shader what
  // the tessellator gives it - r0 = (patch index, u, v, 0), r1.x = 0 (Xenia dxbc_shader_translator.cc domain-shader
  // inputs: patch index as float, domain location u/v, r1.x the corner-swizzle selector = identity) - for an N x N
  // grid of two triangles per cell. The first patch comes from xe_sys0.y (VGT_INDX_OFFSET), as the vertex offset does.
  uint32_t tess_quad_segments = 0;
  // Speed study (pixel shaders): no alpha test in the epilogue (no discard, so early depth rejection stays on). For
  // draws whose alpha test is off; the renderer picks this variant per draw.
  bool no_alpha_test = false;
  // Speed study (19 Nov, job 2127): a pixel shader drawn with no colour target bound (stencil / depth passes of masked
  // surfaces) without its colour outputs, so only what feeds the alpha test, kills and depth is left (DXBC path).
  bool no_color_outputs = false;
  // Float-constant compaction (speed; off by default until a renderer run proves it): when a shader reads no
  // constant relatively and its reads leave a gap of kCompactMinGap+ registers, absolute reads index a compacted
  // array - c[0, float_constants_low) then c[float_constants_high, float_constants) - see Translation.
  bool compact_float_constants = false;
  // Patch 0024: texture sign / bias / gamma per component from the component the fetch swizzle picked (as Canary).
  bool tex_sign_by_swizzle = false;
  // Patch 0041: Canary 21-bit rounding of the scalar approximations (0037), off by default.
  bool canary_r21 = false;
  // Patch 0040: Canary texture num_format scaling, offset-binary unsigned-biased decode and Q16 rounding.
  bool tex_num_format = false;
  // Patch 0028: vertex index masked to 24 bits and clamped to VGT_MIN/MAX_VTX_INDX (xe_sys2.xy), as Canary.
  bool vertex_index_clamp = false;
  // Patch 0087 (DXBC back end only; the HLSL path ignores these):
  // canary_tfetch1d_xy - a tfetch1D the decoder gave two coordinates (Canary fbdb1f2: swizzle not X-replicated) reads
  // Y too, kept only when the fetch constant is not really 1D (Canary 7cd4794's run-time check); before, Y was 0.
  bool canary_tfetch1d_xy = false;
  // mulsc_round_toward_zero - Canary's experimental mulsc rounding (3390fc2, its switch off by default there too).
  bool mulsc_round_toward_zero = false;
  // 0.7.0 / 0.7.1: vertex-shader sums and products rounded toward zero, as the Xenos ALU - in software, only the
  // results that can reach the position's Z / W, a0, a vertex fetch index, a memory export or a floor / trunc / frc
  // (ucode::MarkRoundingSensitive; both translators, so the DXIL twin positions match the DXBC ones bit for bit).
  bool vs_round_toward_zero = false;
  // 0.7.1 (Vulkan): the SPIR-V made from this DXBC carries ExecutionMode RoundingModeRTZ (the device has
  // shaderRoundingModeRTZFloat32), so the DXBC has no software rounding; the HLSL path ignores it (keeps software).
  bool vs_round_toward_zero_hw = false;
  // 0.7.1 (measurement): software rounding on EVERY add / mul / mad / dot, the 0.7.0 form (2x shader size, b2400j).
  bool vs_round_toward_zero_everywhere = false;
  // memexport_f16_nan_zero - NaN becomes 0 before a float16 memory export (Canary 3ff230d's rule); was -131008.
  bool memexport_f16_nan_zero = false;
  // Patch 0088 (Vulkan, measurement): false = the SPIR-V made from our DXBC has no NoContraction, so the driver may
  // fuse multiply-adds - whether our strict "precise everywhere" maths is the light-scene GPU cost.
  bool spirv_precise = true;
  // Patch 0095 (DXBC back end): pixel shaders that don't write depth declare "refactoring allowed", so the driver may
  // fuse multiply-adds and reorder maths there (colour results can differ in the last bit; positions and depth stay
  // precise - vertex shaders and depth-writing pixel shaders keep the flag off, notes/42).
  bool ps_refactoring_allowed = false;
  // Patch 0105 (DXBC back end, with tex_num_format): the texture fetch post-processing values that depend only on the
  // fetch constant (per component: sign mode, signed mode, fixed width; per fetch: fixed / integer / point sampled) are
  // read from the fetch-constant buffer (2 dwords per fetch slot after the 192 fetch dwords, filled by the renderer -
  // xenos::TexPostConstants) instead of being worked out per pixel (a 25-way format switch and ~40 integer ops per
  // fetch). Same results.
  bool tex_post_constants = false;
  // Job 634 (DXBC back end, with tex_post_constants): the post-processing as multiply-adds and selects on per-slot
  // constants (TexPostAffine below) - ~45 instructions a fetch instead of ~100, the same values bit for bit.
  bool tex_post_affine = false;
  // Speed study (19 Nov, with tex_post_affine): the whole post-processing inside one uniform branch, skipped when the
  // slot's step masks are all 0 and its exponent adjust is 1 (the fetch's value is used as sampled). Same values.
  bool tex_post_skip_identity = false;
  // Job 634 (DXBC back end): the legacy multiply's zero rule as min(|x|, |y|) != 0 (four instructions, same bits).
  bool dxbc_mul_min_abs = false;
  // Job 634 (DXBC back end): forward-jump-only programs as nested if / else instead of the pc loop.
  bool dxbc_structured_jumps = false;
  // Job 634 (DXBC back end): the multiply's zero rule in three instructions (movc on min(|x|, |y|)); overrides
  // dxbc_mul_min_abs. Differs only for a denormal times Inf / NaN.
  bool dxbc_mul_movc = false;
  // Job 634 (DXBC back end): xe_r21 in nine instructions instead of eleven (the same bits for every input).
  bool dxbc_short_r21 = false;
  // Job 634 (DXBC back end): the vertex word swap in 12 instructions and the gamma decode in 12, both the same bits.
  bool dxbc_short_swap = false, dxbc_short_degamma = false;
  // Job 634 (DXBC back end): an op into a scratch temp followed by its move to the destination writes the
  // destination directly when the temp is not read again (a peephole pass on the finished code).
  bool dxbc_coalesce_moves = false;
  // Job 636 (with dxbc_coalesce_moves): drop instructions whose temp result is never read (dead stores).
  bool dxbc_dead_stores = false;
  // Job 637 (DXBC back end): a vertex fetch's words addressed, range-tested and swapped together.
  bool dxbc_vertex_words_vector = false;
  // Job 637 (DXBC back end): an operand's abs / negate applied while reading it (no mov first).
  bool dxbc_fold_modifiers = false;
  // Job 637 (with dxbc_coalesce_moves): consecutive one-component movs between two registers merged into one.
  bool dxbc_merge_movs = false;
  // Explicit UNORM bounds for identified SDR UI shaders, including their alpha.
  // Keep this after the target exponent so widening a target cannot expose HDR UI.
  bool clamp_ui_output = false;
  // Native HDR replay only: output display-linear reference-white units.
  // Pixel b0 vector 5 holds (peak / scene white, UI white / scene white, 0, 0).
  bool native_hdr_linear = false;
  bool native_hdr_ui = false;
  // A dimensionless scene modulation factor: bounded linear RGB, with no
  // UI-white gain or scene highlight shoulder.
  bool native_hdr_modulation = false;
  bool native_hdr_modulation_x2 = false;
  bool native_hdr_premultiplied = false;
  bool native_hdr_filter = false; // verified single-input blur, RGB lower clamp only; original alpha
};

// Patch 0105: the two dwords per fetch slot that tex_post_constants shaders read (fetch = the slot's 6 fetch-constant
// dwords as the shaders see them; sign_by_swizzle = tex_sign_by_swizzle). dw0: per component c bits 4c..4c+1 sign mode,
// 4c+2..4c+3 signed mode; bit 16 fixed, 17 integer, 18 point sampled. dw1: per component c bits 8c..8c+7 the fixed width
// that carries (0 = none).
void TexPostConstants(const uint32_t* fetch, bool sign_by_swizzle, uint32_t out[2]);
// Job 634 (tex_post_affine): kTexPostAffineVectors float4s per fetch slot, after the 48 fetch-constant vectors (slot k
// at vector 48 + 8k). Vector 0: per component the steps as bits - 1 gamma, 2 unsigned biased, 4 integer, 8 integer
// rounding (point sampled), 16 point-sampled 4-6 bit decode, 32 16 fractional bits, 64 clamp to -1. Vectors 1-3: the
// biased decode's A1, B1, D1 ((v * A1 + B1) / D1); 4-5: the integer A2, B2 (v * A2 + B2); 6: P (= e - 1 of the 4-6
// bit decode); 7: the exponent adjust 2^k in every component.
inline constexpr uint32_t kTexPostAffineVectors = 8;
void TexPostAffine(const uint32_t* fetch, bool sign_by_swizzle, uint32_t out[kTexPostAffineVectors * 4]);

// Smallest unread gap worth compacting (16 registers = 256 bytes, the constant-buffer upload granularity).
inline constexpr uint32_t kCompactMinGap = 16;

// A place where the generated code uses a placeholder, a stub or a simplified path, so S3.4's comparisons know which
// differences are expected. Hashes plus these strings are all that leaves the tool (no shader content).
struct Simplification {
  std::string feature;  // short machine-readable name, e.g. "tex_get_weights"
  std::string note;     // one line of human-readable detail
};

struct Translation {
  std::string hlsl;
  std::vector<Simplification> simplifications;  // per-shader (global caveats are in notes/39)
  bool uses_pc_loop = false;                     // control flow needed the pc-driven loop (jumps, calls or loops)
  uint32_t texture_slots_2d = 0;                 // bit per fetch constant 0-31 bound as Texture2D
  uint32_t texture_slots_3d = 0;                 // ... as Texture3D
  uint32_t texture_slots_cube = 0;               // ... as TextureCube
  bool uses_shared_memory = false;               // vertex fetch reads the guest memory buffer
  uint32_t float_constants = 0;                  // c0..c(n-1) can be read (256 once any read is relative)
  // The constant buffer this shader reads: c[0, float_constants_low) followed by c[float_constants_high,
  // float_constants). Both equal float_constants when nothing was compacted (then it is c[0, float_constants)).
  uint32_t float_constants_low = 0, float_constants_high = 0;
  uint64_t float_constants_read[4] = {};  // bit per constant read with absolute addressing (original numbering)
  bool float_constants_relative = false;  // any a0/aL-relative constant read
  bool memexport = false;                        // eA/eM writes: the shader writes guest memory through u0 (notes/11)
  std::vector<uint32_t> memexport_stream_constants;  // float constants read by eA writes (the stream constants)
};

Translation TranslateToHlsl(const ucode::Program& program, const HlslOptions& options = {});

// The fixed part of every shader (bindings, system constants, helper functions), for documentation and tests.
std::string CommonPrelude(bool is_vertex_shader);

}  // namespace xenos::hlsl
