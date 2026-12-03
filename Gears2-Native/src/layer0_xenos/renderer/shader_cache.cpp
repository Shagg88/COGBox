// Layer 0 (game-free): see xenos/renderer/shader_cache.h. Our code (MIT).
#ifdef _WIN32   // job 1969: GetThreadTimes / GetProcessTimes / GetSystemTimes for the warm-up's CPU line
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#ifndef PSAPI_VERSION
#define PSAPI_VERSION 2   // GetProcessMemoryInfo from kernel32 (K32...): no psapi.lib
#endif
#include <psapi.h>
#endif
#include <xenos/renderer/shader_cache.h>
#include "shadow_renderer_cvars.h"  // how-audit: gow2_renderer_shader_publish_order
#if __has_include(<xenos/translator_id.h>)
#include <xenos/translator_id.h>  // 0.7.0: generated at build time (cmake/gn_translator_id.cmake)
#endif

#include <xenos/dev_tools.h>
#include <xenos/edram.h>
#include <xenos/dxbc_gen.h>
#include <xenos/dxbc_spirv.h>
#include <xenos/hlsl.h>
#include <xenos/renderer/native_hdr.h>
#include <xenos/renderer/judgment_hdr_bridge.h>
#include <xenos/renderer/judgment_fxaa_bridge.h>
#include <xenos/renderer/hdr_scene_effect.h>
#include <xenos/ucode.h>

#include <rex/cvar.h>
#include <rex/filesystem.h>  // path_to_utf8 (F-12)
#include <rex/logging/macros.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <thread>
#include <system_error>
#include <unordered_set>
#include <xenos/thread_priority.h>
#ifdef GN_SPIRV_OPT
#include <spirv-tools/optimizer.hpp>
#endif

// Notes/80 developer diagnostic: the translated HLSL of the listed shaders (ucode hashes, hex, comma-separated) is written
// to --gow2_renderer_hlsl_dump_dir as <vs|ps>-<hash>.hlsl, whatever back end compiles them.
REXCVAR_DEFINE_STRING(gow2_renderer_hlsl_dump_hashes, "", "Gears2",
                      "Developer (notes/80): comma list of shader ucode hashes whose translated HLSL is written out");
REXCVAR_DEFINE_STRING(gow2_renderer_hlsl_dump_dir, "", "Gears2", "Developer: folder for --gow2_renderer_hlsl_dump_hashes");
REXCVAR_DEFINE_STRING(gow2_pcss, "off", "Gears2",
                      "Notes/80 s.16 (Gears 3): soft shadows (PCSS) for the dynamic shadows - off | high (quality high, "
                      "radius 0.35) | ultra (quality ultra, radius 0.25, the shadow maps drawn at the render scale). The "
                      "three shadow-projection shaders get a blocker search and a filter as wide as the blocker's distance");
REXCVAR_DEFINE_INT32(gow2_pcss_mode, 1, "Gears2",
                     "Notes/80 s.16 (developer): the start-up state of the PCSS shadow shaders - 0 the game's filter, 1 PCSS, "
                     "2 split view (left the game's, right PCSS), 3 coverage view; F12 toggles the filter, Shift+F12 the view "
                     "(with --gow2_ao_debug_keys)");
REXCVAR_DEFINE_INT32(gow2_pcss_quality, 2, "Gears2",
                     "Notes/80 s.16 (developer): the PCSS quality - 0 low, 1 medium, 2 high, 3 ultra (blocker-search / filter samples "
                     "8/16, 16/24, 16/32, 32/64); Ctrl+F12 cycles it");
REXCVAR_DEFINE_DOUBLE(gow2_pcss_radius, 0.5, "Gears2",
                      "Notes/80 s.16 (developer): the PCSS radius - scales the penumbra, its widest and the blocker search (1.0, 0.75, "
                      "0.5, 0.35 or 0.25, the nearest is taken); Alt+F12 cycles it");
REXCVAR_DEFINE_STRING(gow2_renderer_hlsl_override_dir, "", "Gears2",
                      "Developer (notes/80 s.16): folder of <vs|ps>-<hash>.hlsl files used in place of those shaders' "
                      "translated HLSL (same resources and constants; the HLSL compiler path, not DXBC)");

REXCVAR_DEFINE_BOOL(gow3_hdr_compressed_lut, true, "Gears3",
                    "Native HDR: compress/sample/restore Gears 3 LUT grading; false uses edge-gradient sampling");

namespace xenos::renderer {

// Notes/80 s.16 (--gow2_pcss): Gears 3's three dynamic-shadow projection shaders keep their 9-tap 3x3 filter; PCSS is
// computed from the same receiver depth and shadow-map coordinate and replaces the filter's combined result (r0.x)
// before the game's fade / modulate maths. Live state from the system constants: xe_sys1.z bit 0 PCSS on, bits 1-2 the
// view (0 normal, 1 split: left the game's filter, right PCSS, 2 coverage: the right half shadowed where a shadow pass
// draws), bits 3-4 the quality (blocker-search texels 16/32/32/64 and bilinear filter gathers 8/12/16/32; a pixel
// whose whole search is blockers skips the filter); the penumbra in world units from the shadow matrix (orthographic:
// depth gap x angle; perspective: similar triangles with a light size), in texels at the receiver; xe_sys1.w the radius, which
// scales the penumbra growth, its widest and the blocker search. Distances in the game's shadow-map texels, so a map
// drawn at the render scale gives finer samples, not a different shape.
// The shadow matrix: the receiver's shadow-space position is col0 * a + col1 * b + col2 * c + konst (a, b, c its
// view-space coordinates; what each column is varies by shader), components depth / u / w as `dz` / `du` / `dw`.
struct PcssMatrix { int col0, col1, col2, konst; char dz, du, dw; };
static std::string PcssBlock(uint32_t slot, const char* sharp, const char* one, const PcssMatrix& m) {
  std::string b = R"({  // PCSS (notes/80 s.16)
  const uint pc_st = xe_sys1.z;
  const uint pc_view = (pc_st >> 1u) & 3u, pc_q = (pc_st >> 3u) & 3u;
  const float pc_rs = asfloat(xe_sys1.w) > 0.0 ? asfloat(xe_sys1.w) : 1.0;
  float2 pc_ssz; xe_tex_2d_0.GetDimensions(pc_ssz.x, pc_ssz.y);
  const bool pc_right = xe_in.position.x >= pc_ssz.x * 0.5;
  if (pc_view == 1u ? pc_right : (pc_st & 1u) != 0u) {
    const uint nb = pc_q == 0u ? 8u : (pc_q == 3u ? 32u : 16u);
    const uint nf = pc_q == 0u ? 8u : (pc_q == 1u ? 12u : (pc_q == 2u ? 16u : 32u));  // bilinear gathers
    float2 gsz; xe_tex_2d_@S.GetDimensions(gsz.x, gsz.y);
    if ((asuint(xe_ndc_offset.w) >> @Su) & 1u) gsz /= xe_ndc_scale.w;
    float2 hsz; xe_tex_2d_@S.GetDimensions(hsz.x, hsz.y);  // the host texture (a scaled map: more texels)
    const float2 texel = 1.0 / gsz;
    const float sharp = @K, one = @O;
    const float spin = frac(sin(dot(floor(xe_in.position.xy), float2(12.9898, 78.233))) * 43758.5453) * 6.2831853;
    const float dec0 = xe_tex_post(float4(0.0, 0.0, 0.0, 0.0), @Su).x, dec1 = xe_tex_post(float4(1.0, 0.0, 0.0, 0.0), @Su).x - dec0;
    // The light, from the shadow matrix: orthographic (the sun, directional lights: no w row) or perspective (spot lights).
    const float3 rz = float3(xe_c[@A].@Z, xe_c[@B].@Z, xe_c[@C].@Z), ru = float3(xe_c[@A].@U, xe_c[@B].@U, xe_c[@C].@U);
    const float3 rw = float3(xe_c[@A].@W, xe_c[@B].@W, xe_c[@C].@W);
    const float cz = xe_c[@N].@Z, cw = xe_c[@N].@W;
    const bool persp = dot(rw, rw) > 1e-8;
    const float ru_len = max(length(ru), 1e-20), rz_len = max(length(rz), 1e-20);
    const float alpha = persp ? dot(rz, rw) / dot(rw, rw) : 0.0, beta = cz - alpha * cw;  // perspective: depth = alpha * w + beta
    // Blocker search: a gather per sample (4 texels).
    const uint ng = max(nb / 2u, 4u);
    float bsum = 0.0, bn = 0.0;
    [loop] for (uint i = 0u; i < ng; ++i) {
      const float a = spin + float(i) * 2.39996323, rr = sqrt((float(i) + 0.5) / float(ng));
      const float2 o = float2(cos(a), sin(a)) * rr * (8.0 * pc_rs) * texel;
      const float4 g = xe_tex_2d_@S.GatherRed(xe_sampler_@S, pc_uv + o) * dec1 + dec0;
      const float4 c = saturate((g - pc_recv) * sharp + one);
      const float4 blk = float4(c < 0.5);
      bn += dot(blk, 1.0);
      bsum += dot(blk, g);
    }
    float lit = 1.0;
    if (bn > 0.0) {
      // The penumbra in world units at the receiver, then in the game's texels. Orthographic: the depth gap (world) x the
      // light's angular size. Perspective: (receiver - blocker) / blocker distance x the light's size (similar triangles).
      const float db = bsum / bn;
      float pen;
      if (!persp) {
        pen = (pc_recv - db) / rz_len * (0.2 * pc_rs) * ru_len * gsz.x;
      } else {
        const float lr = max(pc_w, 1e-4), lb = max((db - beta) / alpha, 1e-4);
        pen = max(lr - lb, 0.0) / lb * (40.0 * pc_rs) * ru_len * gsz.x / lr;
      }
      pen = clamp(pen, 1.0, max(1.0, 12.0 * pc_rs));
      // Filter: bilinear-weighted soft comparisons, a gather each, on a spiral rotated per pixel. Always run where the
      // search found a blocker (an "all blockers" shortcut can't be exact - the search's sparse samples don't
      // prove that the filter's own samples see no light).
      float sum = 0.0;
      [loop] for (uint j = 0u; j < nf; ++j) {
        const float a = spin + float(j) * 2.39996323, rr = sqrt((float(j) + 0.5) / float(nf));
        const float2 suv = pc_uv + float2(cos(a), sin(a)) * rr * pen * texel;
        const float4 g = xe_tex_2d_@S.GatherRed(xe_sampler_@S, suv) * dec1 + dec0;
        const float4 c = saturate((g - pc_recv) * sharp + one);
        const float2 f = frac(suv * hsz - 0.5);
        sum += lerp(lerp(c.w, c.z, f.x), lerp(c.x, c.y, f.x), f.y);
      }
      lit = sum / float(nf);
    }
    r[0].x = lit;
  }
  if (pc_view == 2u && pc_right) r[0].x = 0.0;
}
)";
  const auto put = [&b](const std::string& from, const std::string& to) {
    for (size_t at = b.find(from); at != std::string::npos; at = b.find(from, at + to.size())) b.replace(at, from.size(), to);
  };
  put("@S", std::to_string(slot));
  put("@K", sharp);
  put("@O", one);
  put("@A", std::to_string(m.col0));
  put("@B", std::to_string(m.col1));
  put("@C", std::to_string(m.col2));
  put("@N", std::to_string(m.konst));
  put("@Z", std::string(1, m.dz));
  put("@U", std::string(1, m.du));
  put("@W", std::string(1, m.dw));
  return b;
}

// The PCSS patch for one of the three shaders (translated HLSL in), or false when the text is not the shape it was
// written against (a translator change) - the shader then keeps the game's filter.
static bool ApplyPcss(uint64_t ucode_hash, std::string& hlsl) {
  const auto once = [&hlsl](const std::string& a) {
    const size_t at = hlsl.find(a);
    return at != std::string::npos && hlsl.find(a, at + 1) == std::string::npos;
  };
  const auto insert_before = [&hlsl](const std::string& a, const std::string& text) { hlsl.insert(hlsl.find(a), text); };
  const auto insert_after = [&hlsl](const std::string& a, const std::string& text) { hlsl.insert(hlsl.find(a) + a.size(), text); };
  if (ucode_hash == 0x3C5E875D17B49A36ull) {  // the light-attenuation buffer: one straight block, cf 2 - cf 7 the filter
    const std::string cf2 = "    // cf 2\n";
    const std::string tail = "      {\n        float4 s0 = r[0].xxxx;\n        float4 s1 = r[0].xxxx;\n        float4 s2 = -(xe_c[12].yyyy);";
    if (!once(cf2) || !once(tail)) return false;
    insert_before(cf2, "    const float pc_recv = xe_min(r[0].xxxx, xe_c[12].zzzz).x;\n"
                       "    const float2 pc_uv = r[0].yz * xe_rcp(r[0].w);\n"
                       "    const float pc_w = r[0].w;\n");
    // r0 = c8.zxyw * x + c9.zxyw * y + c10.zxyw * z + c11.zxyw: depth in the constants' z, u in x, w in w
    insert_before(tail, PcssBlock(1, "xe_c[7].z", "xe_c[12].y", PcssMatrix{8, 9, 10, 11, 'z', 'x', 'w'}));
    return true;
  }
  struct Modulated { uint64_t hash; int reg; const char* clamp; const char* sharp; const char* one; PcssMatrix m; };
  static const Modulated kModulated[] = {  // modulated shadows: a state machine, the coordinate ready at step 2
      {0xCA3F4A808B09D6F4ull, 5, "xe_c[18].zzzz", "xe_c[12].z", "xe_c[18].y", {13, 14, 15, 16, 'z', 'x', 'w'}},
      {0x857CECDEB64A657Full, 6, "xe_c[20].zzzz", "xe_c[14].z", "xe_c[20].y", {15, 16, 17, 18, 'z', 'x', 'w'}},
  };
  for (const Modulated& m : kModulated) {
    if (ucode_hash != m.hash) continue;
    const std::string top = "  [loop] while (xe_guard++ < 65536u) {\n";
    const std::string step2 = "    if (xe_pc == 2u) {\n";
    const std::string step9_end = "      xe_pc = 10u;\n";
    if (!once(top) || !once(step2) || !once(step9_end)) return false;
    const std::string reg = "r[" + std::to_string(m.reg) + "]";
    insert_before(top, "  float pc_recv = 0.0, pc_w = 1.0;\n  float2 pc_uv = float2(0.0, 0.0);\n");
    insert_after(step2, "      pc_recv = xe_min(" + reg + ".zzzz, " + m.clamp + ").x;\n      pc_uv = " + reg + ".xy * xe_rcp(" +
                            reg + ".w);\n      pc_w = " + reg + ".w;\n");
    insert_before(step9_end, PcssBlock(2, m.sharp, m.one, m.m));
    return true;
  }
  return false;
}
static bool PcssShader(uint64_t ucode_hash) {
  return ucode_hash == 0x3C5E875D17B49A36ull || ucode_hash == 0xCA3F4A808B09D6F4ull || ucode_hash == 0x857CECDEB64A657Full;
}
static bool PcssOn() {  // --gow2_pcss high / ultra
  static const bool on = REXCVAR_GET(gow2_pcss) == "high" || REXCVAR_GET(gow2_pcss) == "ultra";
  return on;
}

// Developer (--gow2_renderer_hlsl_override_dir): the replacement HLSL for this shader, empty if there is none.
static std::string HlslOverride(uint64_t ucode_hash, bool is_vertex) {
  static const std::string dir = REXCVAR_GET(gow2_renderer_hlsl_override_dir);
  if (dir.empty()) return {};
  char hex[17];
  std::snprintf(hex, sizeof(hex), "%016llX", static_cast<unsigned long long>(ucode_hash));
  std::ifstream f(std::filesystem::path(dir) / ((is_vertex ? "vs-" : "ps-") + std::string(hex) + ".hlsl"), std::ios::binary);
  if (!f) return {};
  return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

uint64_t Fnv1a64(const void* data, size_t size, uint64_t seed) {
  uint64_t h = seed;
  const auto* p = static_cast<const uint8_t*>(data);
  for (size_t i = 0; i < size; ++i) {
    h ^= p[i];
    h *= 1099511628211ull;
  }
  return h;
}

namespace {
// to-do list 25 Nov (P1, #437): the warm-up's finished translations, in the order they finish, for the adopting thread.
// Bounded: a worker waits when it is full (the 0.6.5 lesson, job 1975 - results must not pile up in memory).
class WarmCompletions {
 public:
  explicit WarmCompletions(size_t capacity) : slots_(std::max<size_t>(1, capacity)) {}
  void Publish(size_t index) {
    std::unique_lock<std::mutex> lock(mutex_);
    space_.wait(lock, [&] { return count_ < slots_.size(); });
    slots_[tail_] = index;
    tail_ = (tail_ + 1) % slots_.size();
    ++count_;
    lock.unlock();
    available_.notify_one();
  }
  size_t Take() {
    std::unique_lock<std::mutex> lock(mutex_);
    available_.wait(lock, [&] { return count_ != 0; });
    const size_t index = slots_[head_];
    head_ = (head_ + 1) % slots_.size();
    --count_;
    lock.unlock();
    space_.notify_one();
    return index;
  }
 private:
  std::mutex mutex_;
  std::condition_variable available_, space_;
  std::vector<size_t> slots_;
  size_t head_ = 0, tail_ = 0, count_ = 0;
};

// 23 Nov (#437 stutter): one line per translation of 20 ms or more (the first 300), so the shaders that make the
// "ms translating in all" total jump in play can be named and pulled out for tests. where: game = a draw's lookup on the
// render thread (the frame waits for it), warm = the start-up / recipe warm-up's workers (thread time).
void NoteSlowTranslate(uint64_t hash, bool is_vertex, double ms, size_t dwords, const char* where, const char* path) {
  if (ms < 20.0) return;
  static std::atomic<uint32_t> logged{0};
  const uint32_t n = logged.fetch_add(1, std::memory_order_relaxed);
  if (n >= 300) return;
  REXLOG_INFO("gow2_renderer: slow translation {}: {}-{:016X} {:.1f} ms ({} microcode dwords, {}, {}){}", n + 1,
              is_vertex ? "vs" : "ps", hash, ms, dwords, path, where, n + 1 == 300 ? " - no more of these lines" : "");
}
double MsSince(std::chrono::steady_clock::time_point t0) {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

void Analyse(const ucode::Program& program, GuestShader& s) {
  using ucode::Instruction;
  using ucode::Target;
  auto reg = [&](uint32_t index, ucode::Addressing addressing) {
    if (addressing != ucode::Addressing::kAbsolute) s.dynamic_addressing = true;
    else s.register_bound = std::max(s.register_bound, index + 1);
  };
  auto operand = [&](const ucode::Operand& o) {
    if (o.source == ucode::Source::kRegister) reg(o.index, o.addressing);
  };
  int color0_writes = 0;
  int32_t color0_constant = -1;
  auto result = [&](const ucode::Result& r) {
    if (r.target == Target::kRegister && r.write_mask) reg(r.index, r.addressing);
    if (r.target == Target::kColor && r.index == 0 && r.write_mask) ++color0_writes;
    switch (r.target) {
      case Target::kDepth: if (r.write_mask) s.writes_depth = true; break;
      case Target::kColor: if (r.index < 4) s.color_targets_written |= 1u << r.index; break;
      case Target::kExportAddress: case Target::kExportData: s.memexport = true; break;
      default: break;
    }
  };
  for (const ucode::ControlFlow& cf : program.control_flow) {
    for (const Instruction& ins : cf.instructions) {
      switch (ins.kind) {
        case Instruction::Kind::kAlu: {
          const ucode::Alu& a = ins.alu;
          const uint32_t v = uint32_t(a.vector_opcode);
          if (!a.IsVectorOpDefaultNop()) {
            if (v >= uint32_t(ucode::AluVectorOpcode::kKillEq) && v <= uint32_t(ucode::AluVectorOpcode::kKillNe))
              s.kills = true;
          }
          const uint32_t sc = uint32_t(a.scalar_opcode);
          if (sc >= uint32_t(ucode::AluScalarOpcode::kKillsEq) && sc <= uint32_t(ucode::AluScalarOpcode::kKillsOne))
            s.kills = true;
          result(a.vector_result);
          result(a.scalar_result);
          // oC0 = c[k]: Xenos "mov" is max(x, x); both operands the same absolute float constant, plain swizzle.
          if (a.vector_result.target == Target::kColor && a.vector_result.index == 0 && !a.predicated &&
              a.vector_opcode == ucode::AluVectorOpcode::kMax && a.vector_operand_count == 2 &&
              a.vector_result.write_mask == 0xF && !a.vector_result.clamp) {
            const ucode::Operand& o0 = a.vector_operands[0];
            const ucode::Operand& o1 = a.vector_operands[1];
            if (o0.source == ucode::Source::kConstantFloat && o1.source == o0.source && o0.index == o1.index &&
                o0.addressing == ucode::Addressing::kAbsolute && o1.addressing == o0.addressing &&
                o0.IsStandardSwizzle() && o1.IsStandardSwizzle() && !o0.negate && !o1.negate && !o0.absolute &&
                !o1.absolute)
              color0_constant = int32_t(o0.index);
          }
          for (uint32_t i = 0; i < a.vector_operand_count && i < 3; ++i) operand(a.vector_operands[i]);
          for (uint32_t i = 0; i < a.scalar_operand_count && i < 2; ++i) operand(a.scalar_operands[i]);
          break;
        }
        case Instruction::Kind::kVertexFetch:
          result(ins.vfetch.result);
          operand(ins.vfetch.address);
          if (ins.vfetch.data_format < 64) s.vfetch_formats |= uint64_t(1) << ins.vfetch.data_format;
          if (ins.vfetch.fetch_constant < 96)
            s.vfetch_constants[ins.vfetch.fetch_constant >> 5] |= 1u << (ins.vfetch.fetch_constant & 31);
          break;
        case Instruction::Kind::kTextureFetch:
          if (ins.tfetch.has_result) {
            result(ins.tfetch.result);
            if (ins.tfetch.result.target == Target::kColor) color0_writes += 2;  // not a constant colour
          }
          operand(ins.tfetch.coordinates);
          if (ins.tfetch.opcode == ucode::FetchOpcode::kTextureFetch && ins.tfetch.fetch_constant < 32)
            s.texture_slots |= 1u << ins.tfetch.fetch_constant;
          break;
      }
    }
  }
  if (!s.is_vertex && color0_writes == 1 && color0_constant >= 0 && color0_constant < 256)
    s.constant_color0 = color0_constant;
}

const char* StageProfile(gpu::ShaderStage stage) {
  switch (stage) {
    case gpu::ShaderStage::kVertex: return "vs";
    case gpu::ShaderStage::kPixel: return "ps";
    case gpu::ShaderStage::kGeometry: return "gs";
    case gpu::ShaderStage::kCompute: return "cs";
  }
  return "xx";
}

}  // namespace

// r070 (job b2398q, see the header): the chapter recipe pack's shaders translated on background threads.
struct ShaderCache::LaterJob {
  uint64_t hash = 0;
  std::vector<uint32_t> dwords;
  bool is_vertex = false;
  uint32_t tess = 0;
};
struct ShaderCache::LaterDone {
  std::unique_ptr<LaterJob> job;
  std::unique_ptr<GuestShader> s;
  dxbc_gen::DxbcTranslation dt;
  bool spv_pending = false;
  uint32_t spv_flags = 0;
  double ms = 0.0;
};

ShaderCache::ShaderCache(gpu::Backend& backend, const ShaderCompilerFactory& factory, std::filesystem::path dir,
                         uint32_t threads)
    : backend_(backend), dir_(std::move(dir)) {
  std::error_code ec;
  std::filesystem::create_directories(dir_, ec);
  dir_ok_ = std::filesystem::is_directory(dir_, ec);
  if (!dir_ok_) REXLOG_WARN("gow2_renderer: shader cache folder {} not usable; compiling in memory only", rex::path_to_utf8(dir_));
  if (factory) sync_compiler_ = factory();
  tag_ = sync_compiler_ ? sync_compiler_->CacheTag(backend_.GetShaderIL()) : std::string("no-compiler");
  if (!sync_compiler_ || !factory) return;
  if (!threads) {
    const uint32_t hw = XenosUsableProcessors();  // 0.6.5: the processors this process may use (affinity)
    threads = hw > 3 ? hw - 2 : 1;
  }
  for (uint32_t i = 0; i < threads; ++i) {
    std::unique_ptr<ShaderCompiler> c = factory();
    if (!c) break;
    worker_compilers_.push_back(std::move(c));
  }
  for (auto& c : worker_compilers_) workers_.emplace_back([this, raw = c.get()] { Worker(raw); });
  stats_.threads = uint32_t(workers_.size());
}

ShaderCache::~ShaderCache() {
  {  // r070 TranslateLater's workers first (a finished result not adopted is simply dropped)
    std::lock_guard<std::mutex> lock(later_mutex_);
    later_stop_ = true;
  }
  later_wake_.notify_all();
  for (std::thread& t : later_workers_) t.join();
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stop_ = true;
  }
  wake_.notify_all();
  for (std::thread& t : workers_) t.join();
  spv_wake_.notify_all();
  for (std::thread& t : spv_workers_) t.join();
  {
    std::lock_guard<std::mutex> lock(ucode_mutex_);  // patch 0014: the writer finishes its queue first
    ucode_stop_ = true;
  }
  ucode_cv_.notify_all();
  if (ucode_thread_.joinable()) ucode_thread_.join();
  if (pack_on_) {
    const PackInfo p = GetPackInfo();
    REXLOG_INFO("gow2_renderer: shader pack at exit: {} shaders, {:.1f} MB, {} added this session, {} bad reads",
                p.shaders, double(p.bytes) / 1048576.0, p.added, p.bad);
    std::lock_guard<std::mutex> lock(pack_mutex_);
    pack_.close();
  }
}

std::string ShaderCache::CompilerDescription() const {
  if (!sync_compiler_) return "no compiler";
  return sync_compiler_->Describe() + ", " + std::to_string(workers_.size()) + " compile thread(s)";
}

std::string ShaderCache::FileName(const std::string& stem, const std::string& hlsl) const {
  uint64_t key = Fnv1a64(hlsl.data(), hlsl.size());
  key = Fnv1a64(tag_.data(), tag_.size(), key);
  char name[112];
  std::snprintf(name, sizeof(name), "%s-%016llX.%s", stem.c_str(), static_cast<unsigned long long>(key),
                backend_.GetShaderIL() == gpu::ShaderIL::kDxil ? "dxil" : "spv");
  return name;
}

bool ShaderCache::LoadFromDisk(const std::string& name, std::vector<uint8_t>& bytecode, bool* from_pack) {
  if (from_pack) *from_pack = false;
  if (!dir_ok_) return false;
  if (PackFind(name, bytecode)) {
    if (from_pack) *from_pack = true;
    return true;
  }
  // Patch 0015: one read of the known size (was a byte-at-a-time istreambuf_iterator copy).
  std::ifstream f(dir_ / name, std::ios::binary | std::ios::ate);
  if (!f) return false;
  const std::streamoff size = f.tellg();
  if (size <= 0 || size > (std::streamoff(64) << 20)) return false;
  bytecode.resize(size_t(size));
  f.seekg(0);
  f.read(reinterpret_cast<char*>(bytecode.data()), size);
  if (!f) {
    bytecode.clear();
    return false;
  }
  PackAppend(name, bytecode);  // an existing cache moves into the pack as it is used
  return true;
}

namespace {
constexpr char kPackMagic[8] = {'G', 'N', 'S', 'H', 'P', 'A', 'C', 'K'};
constexpr uint32_t kPackVersion = 1;
constexpr uint32_t kRecordMagic = 0x43455253u;  // "SREC"
constexpr uint64_t kPackHeaderSize = 16;
struct PackRecordHeader {
  uint32_t magic, name_size, data_size, reserved;
  uint64_t checksum;
};
static_assert(sizeof(PackRecordHeader) == 24, "pack record header layout");
uint64_t PackChecksum(const std::string& name, const uint8_t* data, size_t size) {
  return Fnv1a64(data, size, Fnv1a64(name.data(), name.size()));
}
}  // namespace

void ShaderCache::SetPack(bool on) {
  std::lock_guard<std::mutex> lock(pack_mutex_);
  if (!on || !dir_ok_ || pack_on_) return;
  const auto t0 = std::chrono::steady_clock::now();
  const std::filesystem::path path = dir_ / "shaders.pack";
  std::error_code ec;
  const uint64_t size = std::filesystem::exists(path, ec) ? uint64_t(std::filesystem::file_size(path, ec)) : 0;
  uint64_t good = 0;
  if (size) {
    // Index pass: record headers and names only; each bytecode is checked against its checksum when it is read.
    std::ifstream in(path, std::ios::binary);
    char header[kPackHeaderSize] = {};
    in.read(header, sizeof(header));
    uint32_t version = 0;
    std::memcpy(&version, header + 8, 4);
    if (!in || std::memcmp(header, kPackMagic, 8) != 0 || version != kPackVersion) {
      REXLOG_WARN("gow2_renderer: {} is not a shader pack this build reads; shader pack off (loose files only)",
                  rex::path_to_utf8(path));
      return;
    }
    good = kPackHeaderSize;
    std::string name;
    while (good + sizeof(PackRecordHeader) <= size) {
      PackRecordHeader h{};
      in.seekg(std::streamoff(good));
      in.read(reinterpret_cast<char*>(&h), sizeof(h));
      if (!in || h.magic != kRecordMagic || !h.name_size || h.name_size > 255 || !h.data_size ||
          h.data_size > (64u << 20))
        break;
      const uint64_t end = good + sizeof(h) + h.name_size + h.data_size;
      if (end > size) break;
      name.assign(h.name_size, '\0');
      in.read(name.data(), h.name_size);
      if (!in) break;
      pack_index_[name] = PackEntry{good + sizeof(h) + h.name_size, h.data_size, h.checksum};
      good = end;
    }
  }
  if (!size) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    char header[kPackHeaderSize] = {};
    std::memcpy(header, kPackMagic, 8);
    std::memcpy(header + 8, &kPackVersion, 4);
    out.write(header, sizeof(header));
    if (!out) {
      REXLOG_WARN("gow2_renderer: can't create {}; shader pack off (loose files only)", rex::path_to_utf8(path));
      return;
    }
    good = kPackHeaderSize;
  } else if (good < size) {
    // A torn last record (the game was closed while it was written): cut it off; the shader is compiled again.
    std::filesystem::resize_file(path, good, ec);
    REXLOG_WARN("gow2_renderer: shader pack: cut a torn record at byte {} of {} ({})", good, size,
                ec ? ec.message() : std::string("ok"));
    if (ec) return;
  }
  pack_.open(path, std::ios::binary | std::ios::in | std::ios::out);
  if (!pack_) {
    REXLOG_WARN("gow2_renderer: can't open {}; shader pack off (loose files only)", rex::path_to_utf8(path));
    pack_index_.clear();
    return;
  }
  pack_end_ = good;
  pack_on_ = true;
  REXLOG_INFO("gow2_renderer: shader pack {}: {} shaders, {:.1f} MB, indexed in {:.0f} ms", rex::path_to_utf8(path),
              pack_index_.size(), double(good) / 1048576.0, MsSince(t0));
}

bool ShaderCache::PackFind(const std::string& name, std::vector<uint8_t>& bytecode) {
  if (!pack_on_) return false;
  std::lock_guard<std::mutex> lock(pack_mutex_);
  auto it = pack_index_.find(name);
  if (it == pack_index_.end()) return false;
  bytecode.resize(it->second.size);
  pack_.clear();
  pack_.seekg(std::streamoff(it->second.offset));
  pack_.read(reinterpret_cast<char*>(bytecode.data()), std::streamsize(bytecode.size()));
  if (!pack_ || PackChecksum(name, bytecode.data(), bytecode.size()) != it->second.checksum) {
    pack_.clear();
    bytecode.clear();
    pack_index_.erase(it);  // read the loose file (or compile) instead; a good copy is appended again
    ++pack_bad_;
    return false;
  }
  return true;
}

void ShaderCache::PackAppend(const std::string& name, const std::vector<uint8_t>& bytecode) {
  if (!pack_on_ || bytecode.empty() || name.empty() || name.size() > 255) return;
  std::lock_guard<std::mutex> lock(pack_mutex_);
  if (pack_index_.count(name)) return;
  PackRecordHeader h{kRecordMagic, uint32_t(name.size()), uint32_t(bytecode.size()), 0,
                     PackChecksum(name, bytecode.data(), bytecode.size())};
  pack_.clear();
  pack_.seekp(std::streamoff(pack_end_));
  pack_.write(reinterpret_cast<const char*>(&h), sizeof(h));
  pack_.write(name.data(), std::streamsize(name.size()));
  pack_.write(reinterpret_cast<const char*>(bytecode.data()), std::streamsize(bytecode.size()));
  pack_.flush();
  if (!pack_) {
    pack_.clear();  // not indexed; the next record overwrites from the same place
    return;
  }
  pack_index_[name] = PackEntry{pack_end_ + sizeof(h) + name.size(), uint32_t(bytecode.size()), h.checksum};
  pack_end_ += sizeof(h) + name.size() + bytecode.size();
  ++pack_added_;
}

ShaderCache::PackInfo ShaderCache::GetPackInfo() {
  std::lock_guard<std::mutex> lock(pack_mutex_);
  PackInfo r;
  r.open = pack_on_;
  r.shaders = pack_index_.size();
  r.bytes = pack_end_;
  r.added = pack_added_;
  r.bad = pack_bad_;
  return r;
}

void ShaderCache::SaveToDisk(const std::string& name, const std::vector<uint8_t>& bytecode, const std::string& hlsl,
                             const std::string& messages, bool ok) {
  if (!dir_ok_) return;
  if (!ok) {
    // Keep the failing source next to the cache for diagnosis (game-derived: out\ is never committed).
    std::ofstream(dir_ / (name + ".failed.hlsl"), std::ios::binary) << hlsl << "\n/*\n" << messages << "\n*/\n";
    return;
  }
  if (pack_on_) {  // patch 0015: the pack only (no new loose file to open)
    PackAppend(name, bytecode);
    return;
  }
  // Unique temporary name per thread, then rename: a half-written file is never read.
  const std::filesystem::path tmp =
      dir_ / (name + "." + std::to_string(std::hash<std::thread::id>{}(std::this_thread::get_id())) + ".tmp");
  bool written = false;
  {
    std::ofstream f(tmp, std::ios::binary);
    f.write(reinterpret_cast<const char*>(bytecode.data()), std::streamsize(bytecode.size()));
    f.flush();
    written = f.good();
  }
  std::error_code ec;
  // 0.6.1 (second review S1): a full disk left a cut-off file under the final name, loaded on every later run
  if (!written) { std::filesystem::remove(tmp, ec); return; }
  std::filesystem::rename(tmp, dir_ / name, ec);
  if (ec) std::filesystem::remove(tmp, ec);
}

void ShaderCache::Worker(ShaderCompiler* compiler) {
  for (;;) {
    std::unique_ptr<Job> job;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      wake_.wait(lock, [this] { return stop_ || !queue_.empty() || !warm_queue_.empty(); });
      if (stop_) return;
      // Live misses (what is on screen now) first, then the start-up warm-up backlog.
      auto& q = queue_.empty() ? warm_queue_ : queue_;
      job = std::move(q.front());
      q.pop_front();
    }
    const auto t0 = std::chrono::steady_clock::now();
    if (job->dxbc_job) {
      RunDxbcJob(*job);
    } else if(job->overlay_job) {
      const auto program=ucode::Decode(job->overlay_dwords.data(),job->overlay_dwords.size(),false,job->overlay_decode);
      auto translated=dxbc_gen::TranslateToDxbc(program,job->overlay_options);
      job->ok=translated.ok;job->bytecode=std::move(translated.bytecode);job->messages=translated.unsupported;
      job->overlay_dwords.clear();
    } else job->ok = compiler->Compile(job->hlsl, job->stage, backend_.GetShaderIL(), job->bytecode, job->messages);
    job->ms = MsSince(t0);
    if(!job->overlay_job && !job->dxbc_job) SaveToDisk(job->name, job->bytecode, job->hlsl, job->messages, job->ok);
    job->hlsl.clear();
    job->hlsl.shrink_to_fit();
    {
      std::lock_guard<std::mutex> lock(mutex_);
      done_.push_back(std::move(job));
    }
    done_cv_.notify_all();
  }
}

void ShaderCache::NoteLiveWait(const Job& job) {
  if (job.warm || job.overlay_job) return;
  live_waits_.push_back(float(MsSince(job.queued_at)));
  const size_t n = live_waits_.size();
  if (n < 16 || (n & (n - 1)) != 0) {   // 16, 32, 64, ... and every 1024 after that
    if (n < 1024 || n % 1024 != 0) return;
  }
  std::vector<float> v = live_waits_;
  std::sort(v.begin(), v.end());
  size_t over50 = 0, over200 = 0;
  for (float x : v) over50 += x > 50.f, over200 += x > 200.f;
  REXLOG_INFO("gow2_renderer: shader waits (needed now): {} jobs, median {:.1f} ms, p90 {:.1f}, p99 {:.1f}, max {:.1f}; "
              "over 50 ms {}, over 200 ms {}", n, v[n / 2], v[n * 9 / 10], v[std::min(n - 1, n * 99 / 100)], v.back(), over50, over200);
}

static void ApplyMeta(GuestShader& s, const hlsl::Translation& tr);  // (defined with the DXBC back end below)

void ShaderCache::PublishDxbc(std::unique_ptr<Job> job) {  // 0.7.0: AdoptDxbc's steps on the pending entry
  GuestShader& s = *job->shader;
  const bool spirv = backend_.GetShaderIL() == gpu::ShaderIL::kSpirv;
  ++async_ps_done_;
  async_ps_ms_ += job->ms;  // background time (not the renderer's own translate_ms)
  if ((async_ps_done_ & (async_ps_done_ - 1)) == 0)
    REXLOG_INFO("gow2_renderer: shaders translated in the background (0.7.0, Xenia Edge's rule): {} done of {} "
                "queued, {:.0f} ms on the workers, {} went to the HLSL path", async_ps_done_, async_ps_queued_,
                async_ps_ms_, async_ps_fallbacks_);
  if (job->ok) {
    ApplyMeta(s, job->dxbc_meta);
    s.precise_positions = s.is_vertex;  // as AdoptDxbc
    s.depth_remap_ready = !s.is_vertex;
    s.uses_textures = s.texture_slots != 0;
    s.simplifications = uint32_t(job->dxbc_meta.simplifications.size());
    s.dxbc = !spirv;
    ++stats_.dxbc;
    ++stats_.translated;
    NoteSlowTranslate(s.ucode_hash, s.is_vertex, job->ms, job->dxbc_dwords.size(), "game (background)", spirv ? "DXBC->SPIR-V" : "DXBC");
    if (job->dxbc_spv_pending) {  // as AdoptDxbc: the module comes from SpvWorker
      s.state = ShaderState::kPending;
      QueueSpirv(s, job->bytecode, job->dxbc_options.spirv_precise, false);
      return;
    }
    s.handle = backend_.CreateShader(job->stage, job->bytecode.data(), job->bytecode.size());
    s.state = s.handle ? ShaderState::kReady : ShaderState::kFailed;
    if (!s.handle) {
      ++stats_.errors;
      s.error = spirv ? "CreateShader failed for the converted SPIR-V" : "CreateShader failed for the DXBC";
      REXLOG_WARN("gow2_renderer: SHADER-FAIL {} ({}): {}", job->name, spirv ? "DXBC -> SPIR-V" : "DXBC", s.error);
    }
    return;
  }
  ++stats_.dxbc_fallbacks;
  ++async_ps_fallbacks_;
  REXLOG_WARN("gow2_renderer: DXBC back end: {} goes through the HLSL path ({})", job->name, job->messages);
  s.dxbc = false;
  const ucode::Program program = ucode::Decode(job->dxbc_dwords.data(), job->dxbc_dwords.size(), s.is_vertex, job->dxbc_decode);
  HlslTail(s, program, job->dxbc_options, std::string(), false, job->dxbc_tess, false, std::chrono::steady_clock::now(),
           job->dxbc_dwords.size());
  return;
}

void ShaderCache::FinishJob(std::unique_ptr<Job> job) {
  ++finished_jobs_;  // r070 (review): a pending shader became ready / failed (the recipe idle poll looks again)
  --in_flight_;
  NoteLiveWait(*job);
  if (job->dxbc_job) {  // 0.7.0: a background pixel shader, in publish order (see the header); a waited-for one at once
    // how-audit: --gow2_renderer_shader_publish_order=false publishes each one as soon as it is done (no head-of-line
    // wait behind a slow shader; the order never covered the pipelines built after it anyway). Fixed for the session.
    static const bool ordered = REXCVAR_GET(gow2_renderer_shader_publish_order);
    if (!ordered) {
      PublishDxbc(std::move(job));
      return;
    }
    const uint64_t seq = job->dxbc_seq;
    if (seq == dxbc_next_publish_) {
      ++dxbc_next_publish_;
      PublishDxbc(std::move(job));
    } else if (job->expedited) {
      dxbc_published_early_.insert(seq);
      PublishDxbc(std::move(job));
    } else {
      ++async_ps_parked_;
      dxbc_parked_.emplace(seq, std::move(job));
    }
    for (;;) {
      if (dxbc_published_early_.erase(dxbc_next_publish_)) {
        ++dxbc_next_publish_;
        continue;
      }
      auto it = dxbc_parked_.find(dxbc_next_publish_);
      if (it == dxbc_parked_.end()) break;
      std::unique_ptr<Job> next = std::move(it->second);
      dxbc_parked_.erase(it);
      ++dxbc_next_publish_;
      PublishDxbc(std::move(next));
    }
    return;
  }
  if(job->overlay_job && job->ok && backend_.GetShaderIL()==gpu::ShaderIL::kSpirv) {
    // Reuse upstream's low-priority, concurrency-limited conversion backlog.
    // Native UI must not bypass those frame-pacing safeguards during warm-up.
    job->shader->spv_promoted=false;
    QueueSpirv(*job->shader,job->bytecode,job->overlay_options.spirv_precise,job->overlay_warm);
    return;
  }
  if (job->spirv_job) {  // 0.6.2: a conversion, not a compile - its own counters
    ++spv_jobs_done_;
    spv_jobs_ms_ += job->ms;
    if (!job->ok) ++spv_jobs_failed_;
    if ((spv_jobs_done_ & (spv_jobs_done_ - 1)) == 0 || in_flight_ == 0)
      REXLOG_INFO("gow2_renderer: SPIR-V jobs: {} done ({} failed), {:.0f} ms of conversion on the background threads, {} still to do",
                  spv_jobs_done_, spv_jobs_failed_, spv_jobs_ms_, in_flight_);
  } else {
    stats_.compile_ms += job->ms;
  }
  GuestShader& s = *job->shader;
  if (job->ok && !job->bytecode.empty()) {
    if (!job->spirv_job) ++stats_.compiled;
    if (!job->messages.empty() && stats_.compiled <= 3)
      REXLOG_INFO("gow2_renderer: compiler messages for {}: {}", job->name, job->messages.substr(0, 400));
    s.handle = backend_.CreateShader(job->stage, job->bytecode.data(), job->bytecode.size());
    s.state = s.handle ? ShaderState::kReady : ShaderState::kFailed;
    if (!s.handle) s.error = "backend rejected the bytecode";
  } else {
    s.state = ShaderState::kFailed;
    s.error = job->messages.substr(0, job->messages.find('\n'));
  }
  if (s.state == ShaderState::kFailed) {
    ++stats_.errors;
    REXLOG_WARN("gow2_renderer: SHADER-FAIL {}: {}", job->name, s.error);
  }
}

bool ShaderCache::WaitReady(const GuestShader& s, double budget_ms) {
  if (s.state != ShaderState::kPending) return true;
  if (budget_ms <= 0.0) return false;
  for (auto it = dxbc_parked_.begin(); it != dxbc_parked_.end(); ++it)  // 0.7.0: done, only waiting for its turn
    if (it->second->shader == &s) {
      std::unique_ptr<Job> job = std::move(it->second);
      dxbc_parked_.erase(it);
      dxbc_published_early_.insert(job->dxbc_seq);
      PublishDxbc(std::move(job));
      return s.state != ShaderState::kPending;
    }
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::duration<double, std::milli>(budget_ms);
  // Still queued: compile it here (the caller's own compiler) instead of waiting for a free worker.
  std::unique_ptr<Job> mine;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto* q : {&queue_, &warm_queue_}) {
      for (auto it = q->begin(); it != q->end(); ++it)
        if ((*it)->shader == &s && !(*it)->overlay_job) {
          mine = std::move(*it);
          q->erase(it);
          break;
        }
      if (mine) break;
    }
    if (!mine) {  // 0.6.2: a SPIR-V job is never converted here (45 ms and more against these budgets) - it goes first
      bool moved = false;
      for (auto* q : {&spv_warm_queue_, &spv_queue_}) {
        for (auto it = q->begin(); it != q->end() && !moved; ++it)
          if ((*it)->shader == &s) {
            std::unique_ptr<Job> job = std::move(*it);
            q->erase(it);
            job->spirv_urgent = true;  // job 1752a: a dozen new shaders in one frame waited ~185 ms each with the optimiser
            if (job->warm) job->warm = false, job->queued_at = std::chrono::steady_clock::now();
            spv_queue_.push_front(std::move(job));
            spv_wake_.notify_one();
            moved = true;
            break;
          }
        if (moved) break;
      }
    }
  }
  if (mine && mine->dxbc_job) {  // 0.7.0: still queued - translated here (well under a millisecond as a rule)
    const auto t0 = std::chrono::steady_clock::now();
    RunDxbcJob(*mine);
    mine->ms = MsSince(t0);
    mine->expedited = true;
    FinishJob(std::move(mine));
    return s.state != ShaderState::kPending;
  }
  if (mine) {
    if (mine->warm) mine->warm = false, mine->queued_at = std::chrono::steady_clock::now();
    if (sync_compiler_) {
      const auto t0 = std::chrono::steady_clock::now();
      mine->ok = sync_compiler_->Compile(mine->hlsl, mine->stage, backend_.GetShaderIL(), mine->bytecode, mine->messages);
      mine->ms = MsSince(t0);
      SaveToDisk(mine->name, mine->bytecode, mine->hlsl, mine->messages, mine->ok);
      FinishJob(std::move(mine));
      return s.state != ShaderState::kPending;
    }
    std::lock_guard<std::mutex> lock(mutex_);  // no compiler of our own: give it back to the workers
    queue_.push_front(std::move(mine));
    wake_.notify_one();
  }
  // On a worker (or handed back): wait until it is done, within the budget.
  {
    std::unique_lock<std::mutex> lock(mutex_);
    done_cv_.wait_until(lock, deadline, [&] {
      for (const auto& j : done_)
        if (j->shader == &s) return true;
      return false;
    });
  }
  {  // its own job first (Poll has a time budget)
    std::unique_ptr<Job> own;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      for (auto it = done_.begin(); it != done_.end(); ++it)
        if ((*it)->shader == &s) {
          own = std::move(*it);
          done_.erase(it);
          break;
        }
    }
    if (own) {
      own->expedited = true;  // 0.7.0: a draw waited for it - not held for its publish turn
      FinishJob(std::move(own));
    }
  }
  Poll();
  return s.state != ShaderState::kPending;
}

void ShaderCache::SaveUcode(uint64_t ucode_hash, bool is_vertex, const uint32_t* dwords, size_t dword_count) {
  if (!record_ucode_ || !dwords || !dword_count) return;
  char name[48];
  std::snprintf(name, sizeof(name), "%s-%016llX.ucode", is_vertex ? "vs" : "ps", static_cast<unsigned long long>(ucode_hash));
  // Patch 0014: queued for the writer thread (the file checks and writes no longer run on the caller's thread).
  {
    std::lock_guard<std::mutex> lock(ucode_mutex_);
    UcodeItem item;
    item.path = dir_ / "ucode" / name;
    item.dwords.assign(dwords, dwords + dword_count);
    item.hash = ucode_hash;
    item.is_vertex = is_vertex;
    ucode_queue_.push_back(std::move(item));
    if (!ucode_thread_.joinable()) ucode_thread_ = std::thread([this] { UcodeWriter(); });
  }
  ucode_cv_.notify_one();
}

// Patch 0085: ucode/recorded.pack - every recorded shader in one file, so the start-up warm-up reads one file instead
// of thousands (job 388: reading ~13,500 .ucode files took ~15 s even on 8 threads). Layout: "GNUCPAK1" (8 bytes),
// then records of {u64 ucode hash, u32 flags (bit 0 = vertex), u32 dword count, dwords}. Records are appended by the
// writer thread; a record cut short (the process ended mid-write) ends the valid part, and the writer cuts the file
// back to it before appending. The .ucode files stay as before (tools read them).
static constexpr char kUcodePackMagic[8] = {'G', 'N', 'U', 'C', 'P', 'A', 'K', '1'};
struct UcodePackRecord {
  uint64_t hash = 0;
  bool is_vertex = false;
  size_t offset = 0;  // of the dwords, in the buffer
  uint32_t count = 0;
};
// The records of a pack image; returns the bytes of whole records (0 = no valid header).
static size_t ParseUcodePack(const std::vector<char>& b, std::vector<UcodePackRecord>* out) {
  if (b.size() < 8 || std::memcmp(b.data(), kUcodePackMagic, 8) != 0) return 0;
  size_t at = 8;
  while (at + 16 <= b.size()) {
    UcodePackRecord r;
    uint32_t flags = 0;
    std::memcpy(&r.hash, b.data() + at, 8);
    std::memcpy(&flags, b.data() + at + 8, 4);
    std::memcpy(&r.count, b.data() + at + 12, 4);
    if (!r.count || r.count > (1u << 20) || (flags & ~1u) || at + 16 + size_t(r.count) * 4 > b.size()) break;
    r.is_vertex = (flags & 1u) != 0;
    r.offset = at + 16;
    if (out) out->push_back(r);
    at += 16 + size_t(r.count) * 4;
  }
  return at;
}
static bool ReadWholeFile(const std::filesystem::path& p, std::vector<char>& out) {
  std::ifstream f(p, std::ios::binary | std::ios::ate);
  if (!f) return false;
  const std::streamoff n = f.tellg();
  if (n < 0 || n > (std::streamoff(1) << 31)) return false;
  out.resize(size_t(n));
  f.seekg(0);
  return n == 0 || bool(f.read(out.data(), n));
}

void ShaderCache::UcodeWriter() {
  std::error_code ec;
  bool dir_made = false;
  const std::filesystem::path pack_path = dir_ / "ucode" / "recorded.pack";
  std::ofstream pack;
  std::unordered_map<uint64_t, bool> in_pack;  // key: hash ^ (vertex << 63)
  bool pack_ready = false;
  for (;;) {
    UcodeItem item;
    {
      std::unique_lock<std::mutex> lock(ucode_mutex_);
      ucode_cv_.wait(lock, [this] { return ucode_stop_ || !ucode_queue_.empty(); });
      if (ucode_queue_.empty()) break;  // stop requested and nothing left
      item = std::move(ucode_queue_.front());
      ucode_queue_.pop_front();
    }
    const std::filesystem::path& path = item.path;
    if (!dir_made) {
      std::filesystem::create_directories(path.parent_path(), ec);
      dir_made = true;
    }
    if (item.file && !std::filesystem::exists(path, ec)) {
      std::filesystem::path tmp = path;
      tmp += ".tmp";
      {
        std::ofstream f(tmp, std::ios::binary);
        f.write(reinterpret_cast<const char*>(item.dwords.data()), std::streamsize(item.dwords.size() * sizeof(uint32_t)));
      }
      std::filesystem::rename(tmp, path, ec);
      if (ec) std::filesystem::remove(tmp, ec);
    }
    // The pack: opened once, after cutting it back to its whole records (or started anew).
    if (!pack_ready) {
      pack_ready = true;
      std::vector<char> b;
      std::vector<UcodePackRecord> recs;
      size_t valid = 0;
      const bool read_ok = ReadWholeFile(pack_path, b);
      if (read_ok) valid = ParseUcodePack(b, &recs);
      for (const auto& r : recs) in_pack[r.hash ^ (uint64_t(r.is_vertex) << 63)] = true;
      // Cut or restart the pack only when it was read and found bad (or is not there at all); a pack that exists but
      // could not be read (locked, I/O error) is left alone and not recorded to this run.
      const bool unreadable = !read_ok && std::filesystem::exists(pack_path, ec);
      if (unreadable) {
        REXLOG_WARN("gow2_renderer: can't read {}; left as it is, not recorded to this run", rex::path_to_utf8(pack_path));
      } else if (valid == 0) {
        std::ofstream f(pack_path, std::ios::binary | std::ios::trunc);
        f.write(kUcodePackMagic, 8);
      } else if (valid < b.size()) {
        std::filesystem::resize_file(pack_path, valid, ec);
      }
      if (!unreadable) pack.open(pack_path, std::ios::binary | std::ios::app);
      else pack.setstate(std::ios::failbit);  // "!pack" below: nothing written
    }
    const uint64_t key = item.hash ^ (uint64_t(item.is_vertex) << 63);
    if (!pack || in_pack.count(key) || item.dwords.empty()) continue;
    in_pack[key] = true;
    const uint32_t flags = item.is_vertex ? 1u : 0u, count = uint32_t(item.dwords.size());
    pack.write(reinterpret_cast<const char*>(&item.hash), 8);
    pack.write(reinterpret_cast<const char*>(&flags), 4);
    pack.write(reinterpret_cast<const char*>(&count), 4);
    pack.write(reinterpret_cast<const char*>(item.dwords.data()), std::streamsize(size_t(count) * 4));
    pack.flush();  // whole records on disk as early as possible (the harness ends the process hard)
  }
}

// What the renderer reads from a translation (the same fields for both back ends).
static void ApplyMeta(GuestShader& s, const hlsl::Translation& tr) {
  s.texture_slots |= tr.texture_slots_2d | tr.texture_slots_3d | tr.texture_slots_cube;
  s.texture_slots_2d = tr.texture_slots_2d;
  s.texture_slots_cube = tr.texture_slots_cube;
  s.texture_slots_3d = tr.texture_slots_3d;
  s.float_constants = std::max<uint32_t>(tr.float_constants, 1);
  s.float_constants_low = tr.float_constants_low == tr.float_constants_high ? s.float_constants : tr.float_constants_low;
  s.float_constants_high = tr.float_constants_low == tr.float_constants_high ? s.float_constants : tr.float_constants_high;
  for (int i = 0; i < 4; ++i) s.float_constants_read[i] = tr.float_constants_read[i];
  s.float_constants_relative = tr.float_constants_relative;
  s.memexport_stream_constants = tr.memexport_stream_constants;
}
// Patch 0084: DXBC, and on Vulkan its SPIR-V (dxbc_spirv.cpp) in place of it - a pure function of the program and the
// options, so the warm-up runs it on several threads.
// 0.6.1 (Vulkan first-run cost; gn_pipebench jobs 1736 / 1737 on an RTX 3080 Ti): dxbc_spirv writes every register as
// a variable and every instruction as load / all four lanes / masked store - 357 KB of SPIR-V a pipeline against 67 KB
// of DXBC, and the driver's build took 303 ms against 158 ms on D3D12. SPIRV-Tools' performance passes (the variables
// become SSA values, dead lanes go) leave 129 KB and 193 ms. The optimiser keeps NoContraction and the float controls,
// so values are the same; a module it cannot take is used as converted.
static std::atomic<bool> g_spv_optimise{false};
static std::atomic<uint64_t> g_spv_opt_done{0}, g_spv_opt_failed{0}, g_spv_opt_in{0}, g_spv_opt_out{0};
bool ShaderCache::SetSpirvOptimise(bool on) {
#ifdef GN_SPIRV_OPT
  g_spv_optimise.store(on);
  return true;
#else
  (void)on;
  return false;
#endif
}
bool ShaderCache::OptimiseSpirvModule(std::vector<uint32_t>& words) {
#ifdef GN_SPIRV_OPT
  if (words.empty()) return false;
  spvtools::Optimizer opt(SPV_ENV_VULKAN_1_3);  // (SPIR-V 1.6, what dxbc_spirv writes)
  opt.SetMessageConsumer([](spv_message_level_t, const char*, const spv_position_t&, const char*) {});
  opt.RegisterPerformancePasses();
  spvtools::OptimizerOptions oo;
  oo.set_run_validator(false);  // the converter's output is valid by construction (spirv-val: tests and job 1737)
  std::vector<uint32_t> out;
  if (!opt.Run(words.data(), words.size(), &out, oo) || out.size() < 5) {
    ++g_spv_opt_failed;
    return false;
  }
  g_spv_opt_in += words.size() * 4;
  g_spv_opt_out += out.size() * 4;
  const uint64_t n = ++g_spv_opt_done;
  words.swap(out);
  if ((n & (n - 1)) == 0)
    REXLOG_INFO("gow2_renderer: SPIR-V optimiser: {} modules, {:.1f} MB -> {:.1f} MB, {} left as converted", n,
                double(g_spv_opt_in.load()) / 1048576.0, double(g_spv_opt_out.load()) / 1048576.0, g_spv_opt_failed.load());
  return true;
#else
  (void)words;
  return false;
#endif
}
static void OptimiseSpirv(std::vector<uint32_t>& words) {
  if (g_spv_optimise.load()) ShaderCache::OptimiseSpirvModule(words);
}
// 0.6.1: the SPIR-V store. One append-only file: "GNSPVST1", then records { u64 key, u32 words, u32 sum } + the words.
// Key = FNV-1a 64 of the DXBC container (so every translator option and salt is in it) mixed with the converter
// version, the precise flag and the renderer's switches. Only an index is held in memory; a record is read when asked
// for. A torn tail (crash while writing) is cut off when the file is opened. A record whose sum is wrong is not used.
namespace fs = std::filesystem;
namespace {
struct SpvStore {
  std::mutex mutex;
  fs::path path;
  uint32_t switches = 0;
  std::unordered_map<uint64_t, std::pair<uint64_t, uint32_t>> index;  // key -> (offset of the words, count)
  uint64_t end = 0;
  std::atomic<uint64_t> hits{0}, misses{0}, stored{0};
  // 0.6.5 (Gears 3 Vulkan start, on by default now): one append stream for the run (each record was an open + write +
  // flush + close under the lock, thousands of them on a first start) and a read stream per thread (each hit opened the
  // file again). The bumped `generation` makes the readers reopen after SetSpirvStore.
  std::ofstream out;
  std::atomic<uint32_t> generation{0};
};
SpvStore g_spv_store;
constexpr char kSpvMagic[8] = {'G', 'N', 'S', 'P', 'V', 'S', 'T', '1'};
uint32_t SpvSum(const std::vector<uint32_t>& w) {
  uint32_t s = 0x9E3779B9u;
  for (uint32_t x : w) s = (s << 5 | s >> 27) ^ x;
  return s;
}
uint64_t SpvKey(const uint8_t* dxbc, size_t n, bool precise, uint32_t switches) {
  uint64_t h = 1469598103934665603ull;
  auto mix = [&h](uint8_t b) { h = (h ^ b) * 1099511628211ull; };
  for (size_t i = 0; i < n; ++i) mix(dxbc[i]);
  // (kSpvPasses: bump when the optimiser's pass list or the vendored SPIRV-Tools version changes)
  constexpr uint32_t kSpvPasses = 1;
  const uint32_t tail[4] = {dxbc_spirv::kConverterVersion, precise ? 1u : 0u, switches, kSpvPasses};
  for (uint32_t t : tail)
    for (int i = 0; i < 4; ++i) mix(uint8_t(t >> (8 * i)));
  return h;
}
bool SpvStoreGet(uint64_t key, std::vector<uint32_t>& words) {
  std::pair<uint64_t, uint32_t> at;
  fs::path path;  // review: a copy - a failed write on another thread clears the store's own
  {
    std::lock_guard<std::mutex> lock(g_spv_store.mutex);
    if (g_spv_store.path.empty()) return false;
    path = g_spv_store.path;
    auto it = g_spv_store.index.find(key);
    if (it == g_spv_store.index.end()) {
      ++g_spv_store.misses;
      return false;
    }
    at = it->second;
  }
  // a read stream per thread, reopened when the store changes (SetSpirvStore) or after a failed read
  thread_local struct Reader { std::ifstream f; fs::path path; uint32_t generation = ~0u; } reader;
  const uint32_t gen = g_spv_store.generation.load(std::memory_order_acquire);
  if (!reader.f.is_open() || reader.generation != gen || reader.path != path) {
    reader.f.close();
    reader.f.clear();
    reader.f.open(path, std::ios::binary);
    reader.path = path;
    reader.generation = gen;
  }
  std::ifstream& f = reader.f;
  f.clear();  // an earlier read past the end (a record written after this stream's view) must not stick
  std::vector<uint32_t> w(at.second);
  uint32_t sum = 0;
  if (!f || !f.seekg(std::streamoff(at.first - 4)) || !f.read(reinterpret_cast<char*>(&sum), 4) ||
      !f.read(reinterpret_cast<char*>(w.data()), std::streamsize(w.size()) * 4) || SpvSum(w) != sum) {
    // review: a damaged record leaves the index, so the module converted now is stored again (a new record)
    reader.f.close();  // reopened next time (a stream in a failed state, or one opened before the record was flushed)
    std::lock_guard<std::mutex> lock(g_spv_store.mutex);
    auto it = g_spv_store.index.find(key);
    if (it != g_spv_store.index.end() && it->second == at) g_spv_store.index.erase(it);
    ++g_spv_store.misses;
    return false;
  }
  words.swap(w);
  ++g_spv_store.hits;
  return true;
}
void SpvStorePut(uint64_t key, const std::vector<uint32_t>& words) {
  std::lock_guard<std::mutex> lock(g_spv_store.mutex);
  if (g_spv_store.path.empty() || words.empty() || g_spv_store.index.count(key)) return;
  std::ofstream& f = g_spv_store.out;
  const uint32_t n = uint32_t(words.size()), sum = SpvSum(words);
  if (!f.is_open() || !f.write(reinterpret_cast<const char*>(&key), 8) || !f.write(reinterpret_cast<const char*>(&n), 4) ||
      !f.write(reinterpret_cast<const char*>(&sum), 4) ||
      !f.write(reinterpret_cast<const char*>(words.data()), std::streamsize(n) * 4) || !f.flush()) {
    g_spv_store.path.clear();  // disk full or not writable: no store for the rest of this run
    f.close();
    return;
  }
  g_spv_store.index[key] = {g_spv_store.end + 16, n};
  g_spv_store.end += 16 + uint64_t(n) * 4;
  ++g_spv_store.stored;
}
}  // namespace
void ShaderCache::SetSpirvStore(const std::filesystem::path& dir, uint32_t switches) {
  std::lock_guard<std::mutex> lock(g_spv_store.mutex);
  g_spv_store.index.clear();
  g_spv_store.path.clear();
  g_spv_store.out.close();
  g_spv_store.out.clear();
  g_spv_store.generation.fetch_add(1, std::memory_order_release);
  g_spv_store.switches = switches;
  if (dir.empty()) return;
  const fs::path p = dir / "spirv-store.bin";
  std::error_code ec;
  uint64_t size = fs::exists(p, ec) ? uint64_t(fs::file_size(p, ec)) : 0;
  uint64_t good = 0;
  if (size >= 8) {
    std::ifstream f(p, std::ios::binary);
    char magic[8] = {};
    if (f.read(magic, 8) && std::memcmp(magic, kSpvMagic, 8) == 0) {
      good = 8;
      for (;;) {
        uint64_t key = 0;
        uint32_t n = 0, sum = 0;
        if (!f.read(reinterpret_cast<char*>(&key), 8) || !f.read(reinterpret_cast<char*>(&n), 4) ||
            !f.read(reinterpret_cast<char*>(&sum), 4))
          break;
        const uint64_t next = good + 16 + uint64_t(n) * 4;
        if (n < 5 || n > (64u << 20) || next > size) break;
        g_spv_store.index[key] = {good + 16, n};
        good = next;
        if (!f.seekg(std::streamoff(good))) break;
      }
    }
  }
  if (good == 0) {  // new, or not ours: start a fresh file (an unreadable old one is kept beside it)
    if (size) fs::rename(p, dir / "spirv-store.unreadable.bin", ec);
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    if (!f.write(kSpvMagic, 8)) return;
    good = 8;
  } else if (good < size) {
    fs::resize_file(p, good, ec);  // a torn last record
    if (ec) return;
  }
  g_spv_store.out.open(p, std::ios::binary | std::ios::app);   // stays open for the run (SpvStorePut)
  if (!g_spv_store.out.is_open()) return;
  g_spv_store.end = good;
  g_spv_store.path = p;
  REXLOG_INFO("gow2_renderer: SPIR-V store {}: {} modules, {:.1f} MB", p.string(), g_spv_store.index.size(), double(good) / 1048576.0);
}
// 0.6.5: the DXBC store. The warm-up translated every recorded shader at every start (Gears 3: 9,296 shaders, 14 s of
// CPU on 14 threads, ~1.0 s before the first frame - job 2006). Each translation is a pure function of the ucode, the
// decode options, the translation options and this build's translator, so it is kept in <dir>\dxbc-store.bin and read
// back at the next start. One append-only file: "GNDXBST1", u64 this executable's identity (its size and write time;
// another executable - an update, a rebuild - starts the file again, so a changed translator never meets an old record
// and the file never holds more than one build's), then records { u64 key, u32 bytes, u32 0, u64 sum } + the
// payload (the bytecode and the metadata the renderer reads, DxbcPayload). Key: DxbcStoreKey - the ucode words, the
// stage, every decode and translation option (and the executable's identity again). Only an index is held in memory; a torn tail is cut off
// at open; a record whose sum is wrong is not used (and is translated again).
namespace {
struct DxbcStore {
  std::mutex mutex;
  fs::path path;
  uint64_t build = 0;  // this executable's identity (size, write time), part of every key
  std::unordered_map<uint64_t, std::pair<uint64_t, uint32_t>> index;  // key -> (offset of the payload, bytes)
  uint64_t end = 0;
  std::atomic<uint64_t> hits{0}, misses{0}, stored{0};
  std::ofstream out;
  std::atomic<uint32_t> generation{0};
};
DxbcStore g_dxbc_store;
constexpr char kDxbcMagic[8] = {'G', 'N', 'D', 'X', 'B', 'S', 'T', '1'};
constexpr uint32_t kDxbcRecordHeader = 24;  // u64 key, u32 bytes, u32 0, u64 sum
uint64_t DxbcSum(const uint8_t* p, size_t n) {
  uint64_t h = 0x9E3779B97F4A7C15ull ^ n;
  size_t i = 0;
  for (; i + 8 <= n; i += 8) {
    uint64_t w;
    std::memcpy(&w, p + i, 8);
    h = (h ^ w) * 0x100000001B3ull;
    h ^= h >> 29;
  }
  for (; i < n; ++i) h = (h ^ p[i]) * 0x100000001B3ull;
  return h ^ (h >> 32);
}
struct KeyMix {
  uint64_t h = 1469598103934665603ull;
  void u8(uint8_t b) { h = (h ^ b) * 1099511628211ull; }
  void u32(uint32_t v) { for (int i = 0; i < 4; ++i) u8(uint8_t(v >> (8 * i))); }
  void u64(uint64_t v) { u32(uint32_t(v)); u32(uint32_t(v >> 32)); }
  void b(bool v) { u8(v ? 1 : 0); }
  void str(const std::string& s) { u32(uint32_t(s.size())); for (char c : s) u8(uint8_t(c)); }
};
// The payload: what the renderer reads from a DxbcTranslation (AdoptDxbc / ApplyMeta), little-endian.
struct Writer {
  std::vector<uint8_t> b;
  void u8(uint8_t v) { b.push_back(v); }
  void u32(uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back(uint8_t(v >> (8 * i))); }
  void u64(uint64_t v) { u32(uint32_t(v)); u32(uint32_t(v >> 32)); }
  void words(const std::vector<uint32_t>& w) { u32(uint32_t(w.size())); for (uint32_t x : w) u32(x); }
};
struct Reader {
  const uint8_t* p;
  size_t n, at = 0;
  bool ok = true;
  bool need(size_t k) { if (!ok || n - at < k) ok = false; return ok; }
  uint8_t u8() { return need(1) ? p[at++] : 0; }
  uint32_t u32() { uint32_t v = 0; if (need(4)) { for (int i = 0; i < 4; ++i) v |= uint32_t(p[at + i]) << (8 * i); at += 4; } return v; }
  uint64_t u64() { const uint64_t lo = u32(); return lo | (uint64_t(u32()) << 32); }
  bool words(std::vector<uint32_t>& w) {
    const uint32_t c = u32();
    if (!need(size_t(c) * 4)) return false;
    w.resize(c);
    for (uint32_t& x : w) x = u32();
    return ok;
  }
};
std::vector<uint8_t> DxbcPayload(const dxbc_gen::DxbcTranslation& dt) {
  Writer w;
  const hlsl::Translation& m = dt.meta;
  w.u8(dt.writes_depth ? 1 : 0);
  w.u8(m.uses_pc_loop ? 1 : 0);
  w.u8(m.uses_shared_memory ? 1 : 0);
  w.u8(m.float_constants_relative ? 1 : 0);
  w.u8(m.memexport ? 1 : 0);
  w.u32(m.texture_slots_2d);
  w.u32(m.texture_slots_3d);
  w.u32(m.texture_slots_cube);
  w.u32(m.float_constants);
  w.u32(m.float_constants_low);
  w.u32(m.float_constants_high);
  for (uint64_t r : m.float_constants_read) w.u64(r);
  w.words(m.memexport_stream_constants);
  w.u32(uint32_t(m.simplifications.size()));  // only the count is used (GuestShader::simplifications)
  w.words(dt.srv_registers);
  w.words(dt.sampler_registers);
  w.u32(uint32_t(dt.bytecode.size()));
  w.b.insert(w.b.end(), dt.bytecode.begin(), dt.bytecode.end());
  return std::move(w.b);
}
bool DxbcFromPayload(const uint8_t* p, size_t n, dxbc_gen::DxbcTranslation& dt) {
  Reader r{p, n};
  hlsl::Translation& m = dt.meta;
  dt.writes_depth = r.u8() != 0;
  m.uses_pc_loop = r.u8() != 0;
  m.uses_shared_memory = r.u8() != 0;
  m.float_constants_relative = r.u8() != 0;
  m.memexport = r.u8() != 0;
  m.texture_slots_2d = r.u32();
  m.texture_slots_3d = r.u32();
  m.texture_slots_cube = r.u32();
  m.float_constants = r.u32();
  m.float_constants_low = r.u32();
  m.float_constants_high = r.u32();
  for (uint64_t& x : m.float_constants_read) x = r.u64();
  if (!r.words(m.memexport_stream_constants)) return false;
  const uint32_t simplifications = r.u32();
  if (!r.ok || simplifications > 4096) return false;
  m.simplifications.assign(simplifications, hlsl::Simplification{"stored", ""});
  if (!r.words(dt.srv_registers) || !r.words(dt.sampler_registers)) return false;
  const uint32_t bytes = r.u32();
  if (!r.need(bytes) || bytes < 32) return false;
  dt.bytecode.assign(p + r.at, p + r.at + bytes);
  r.at += bytes;
  if (r.at != n) return false;  // the whole payload, nothing left over
  dt.ok = true;
  return true;
}
bool DxbcStoreGet(uint64_t key, dxbc_gen::DxbcTranslation& dt) {
  std::pair<uint64_t, uint32_t> at;
  fs::path path;
  {
    std::lock_guard<std::mutex> lock(g_dxbc_store.mutex);
    if (g_dxbc_store.path.empty()) return false;
    path = g_dxbc_store.path;
    auto it = g_dxbc_store.index.find(key);
    if (it == g_dxbc_store.index.end()) {
      ++g_dxbc_store.misses;
      return false;
    }
    at = it->second;
  }
  thread_local struct StoreReader { std::ifstream f; fs::path path; uint32_t generation = ~0u; std::vector<uint8_t> buf; } reader;
  const uint32_t gen = g_dxbc_store.generation.load(std::memory_order_acquire);
  if (!reader.f.is_open() || reader.generation != gen || reader.path != path) {
    reader.f.close();
    reader.f.clear();
    reader.f.open(path, std::ios::binary);
    reader.path = path;
    reader.generation = gen;
  }
  std::ifstream& f = reader.f;
  f.clear();
  uint64_t sum = 0;
  reader.buf.resize(at.second);
  if (!f || !f.seekg(std::streamoff(at.first - 8)) || !f.read(reinterpret_cast<char*>(&sum), 8) ||
      !f.read(reinterpret_cast<char*>(reader.buf.data()), std::streamsize(at.second)) ||
      DxbcSum(reader.buf.data(), reader.buf.size()) != sum ||
      !DxbcFromPayload(reader.buf.data(), reader.buf.size(), dt)) {
    reader.f.close();
    std::lock_guard<std::mutex> lock(g_dxbc_store.mutex);
    auto it = g_dxbc_store.index.find(key);
    if (it != g_dxbc_store.index.end() && it->second == at) g_dxbc_store.index.erase(it);
    ++g_dxbc_store.misses;
    dt = dxbc_gen::DxbcTranslation{};
    return false;
  }
  ++g_dxbc_store.hits;
  return true;
}
void DxbcStorePut(uint64_t key, const dxbc_gen::DxbcTranslation& dt) {
  if (!dt.ok || dt.bytecode.empty() || dt.bytecode.size() > (32u << 20)) return;  // only good translations (a failure takes the HLSL path each time)
  {
    std::lock_guard<std::mutex> lock(g_dxbc_store.mutex);
    if (g_dxbc_store.path.empty() || g_dxbc_store.index.count(key)) return;
  }
  const std::vector<uint8_t> payload = DxbcPayload(dt);  // built outside the lock
  const uint64_t sum = DxbcSum(payload.data(), payload.size());
  const uint32_t bytes = uint32_t(payload.size()), zero = 0;
  std::lock_guard<std::mutex> lock(g_dxbc_store.mutex);
  if (g_dxbc_store.path.empty() || g_dxbc_store.index.count(key)) return;
  std::ofstream& f = g_dxbc_store.out;
  if (!f.is_open() || !f.write(reinterpret_cast<const char*>(&key), 8) || !f.write(reinterpret_cast<const char*>(&bytes), 4) ||
      !f.write(reinterpret_cast<const char*>(&zero), 4) || !f.write(reinterpret_cast<const char*>(&sum), 8) ||
      !f.write(reinterpret_cast<const char*>(payload.data()), std::streamsize(bytes)) || !f.flush()) {
    g_dxbc_store.path.clear();  // disk full or not writable: no store for the rest of this run
    f.close();
    return;
  }
  g_dxbc_store.index[key] = {g_dxbc_store.end + kDxbcRecordHeader, bytes};
  g_dxbc_store.end += kDxbcRecordHeader + bytes;
  ++g_dxbc_store.stored;
}
// This executable's size and last write time: a rebuilt (or updated) game gets new keys.
// 0.7.0: the store's identity is the TRANSLATOR's (a build-time hash of the decoder, translators, this file, the xenos
// headers, the SDK's DXBC assembler and the compiler - cmake/gn_translator_id.cmake), so an update that changes none of
// them keeps every stored translation; without the generated header (a build that does not run the CMake step), the
// executable's identity as before.
[[maybe_unused]] uint64_t ExecutableIdentity();
uint64_t TranslatorIdentity() {
#if __has_include(<xenos/translator_id.h>)
  return uint64_t(XENOS_TRANSLATOR_ID) | 1;
#else
  return ExecutableIdentity();
#endif
}
[[maybe_unused]] uint64_t ExecutableIdentity() {
  KeyMix k;
#ifdef _WIN32
  wchar_t name[32768];
  const DWORD n = GetModuleFileNameW(nullptr, name, DWORD(std::size(name)));
  if (n == 0 || n >= std::size(name)) return 0;
  std::error_code ec;
  const fs::path exe(std::wstring(name, n));
  const uint64_t size = uint64_t(fs::file_size(exe, ec));
  if (ec) return 0;
  const auto when = fs::last_write_time(exe, ec);
  if (ec) return 0;
  k.u64(size);
  k.u64(uint64_t(when.time_since_epoch().count()));
  return k.h | 1;  // never 0 (0 = unknown: no store)
#else
  return 0;
#endif
}
}  // namespace
void ShaderCache::SetDxbcStore(const std::filesystem::path& dir) {
  std::lock_guard<std::mutex> lock(g_dxbc_store.mutex);
  g_dxbc_store.index.clear();
  g_dxbc_store.path.clear();
  g_dxbc_store.out.close();
  g_dxbc_store.out.clear();
  g_dxbc_store.generation.fetch_add(1, std::memory_order_release);
  if (dir.empty()) return;
  g_dxbc_store.build = TranslatorIdentity();  // 0.7.0 (was ExecutableIdentity)
  if (!g_dxbc_store.build) {
    REXLOG_WARN("gow2_renderer: DXBC store off (this executable's size / time could not be read)");
    return;
  }
  const fs::path p = dir / "dxbc-store.bin";
  std::error_code ec;
  uint64_t size = fs::exists(p, ec) ? uint64_t(fs::file_size(p, ec)) : 0;
  uint64_t good = 0;
  bool other_build = false;
  if (size >= 16) {
    std::ifstream f(p, std::ios::binary);
    char magic[8] = {};
    uint64_t build = 0;
    if (f.read(magic, 8) && std::memcmp(magic, kDxbcMagic, 8) == 0 && f.read(reinterpret_cast<char*>(&build), 8) &&
        build != g_dxbc_store.build) {
      other_build = true;  // an earlier version's translations: none of them can be asked for
    } else if (f && std::memcmp(magic, kDxbcMagic, 8) == 0) {
      good = 16;
      for (;;) {
        uint64_t key = 0, sum = 0;
        uint32_t bytes = 0, zero = 0;
        if (!f.read(reinterpret_cast<char*>(&key), 8) || !f.read(reinterpret_cast<char*>(&bytes), 4) ||
            !f.read(reinterpret_cast<char*>(&zero), 4) || !f.read(reinterpret_cast<char*>(&sum), 8))
          break;
        const uint64_t next = good + kDxbcRecordHeader + bytes;
        if (zero != 0 || bytes < 64 || bytes > (64u << 20) || next > size) break;
        g_dxbc_store.index[key] = {good + kDxbcRecordHeader, bytes};
        good = next;
        if (!f.seekg(std::streamoff(good))) break;
      }
    }
  }
  if (good == 0) {  // new, another build's, or not ours (an unreadable one is kept beside it)
    if (size && !other_build) fs::rename(p, dir / "dxbc-store.unreadable.bin", ec);
    g_dxbc_store.index.clear();
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    if (!f.write(kDxbcMagic, 8) || !f.write(reinterpret_cast<const char*>(&g_dxbc_store.build), 8)) {
      REXLOG_WARN("gow2_renderer: DXBC store off: {} could not be written", rex::path_to_utf8(p));
      return;
    }
    good = 16;
  } else if (good < size) {
    fs::resize_file(p, good, ec);  // a torn last record
    if (ec) {
      REXLOG_WARN("gow2_renderer: DXBC store off: {} could not be cut to its last whole record", rex::path_to_utf8(p));
      return;
    }
  }
  g_dxbc_store.out.open(p, std::ios::binary | std::ios::app);
  if (!g_dxbc_store.out.is_open()) {
    REXLOG_WARN("gow2_renderer: DXBC store off: {} could not be opened for writing", rex::path_to_utf8(p));
    return;
  }
  g_dxbc_store.end = good;
  g_dxbc_store.path = p;
  REXLOG_INFO("gow2_renderer: DXBC store {}: {} records, {:.1f} MB{}", rex::path_to_utf8(p), g_dxbc_store.index.size(),
              double(good) / 1048576.0, other_build ? " (started again: the last one was another build's)" : "");
}
uint64_t ShaderCache::DxbcStoreKey(const uint32_t* dwords, size_t dword_count, bool is_vertex,
                                   const ucode::DecodeOptions& d, const hlsl::HlslOptions& o) {
  if (!dwords || !dword_count || !g_dxbc_store.build) return 0;
  KeyMix k;
  k.u32(2);  // the key's own layout (bump when the list below changes) - 2: 0.7.0 rounding toward zero forms
  k.u64(g_dxbc_store.build);
  k.b(is_vertex);
  k.b(d.canary_tfetch1d_two_components);
  k.b(d.canary_scalar_operand_z);
  // every HlslOptions field (hlsl.h: a new field must be added here too)
  k.u32(uint32_t(sizeof(hlsl::HlslOptions)));
  k.b(o.dxbc_loop_only_if_needed); k.b(o.dxbc_canary_minmax); k.u32(o.dxbc_salt); k.b(o.dxbc_no_checksum); k.b(o.dxbc_direct_operands);
  k.b(o.dxbc_slim_prologue); k.b(o.kill_as_demote); k.str(o.entry); k.u32(o.tess_quad_segments); k.b(o.no_alpha_test); k.b(o.no_color_outputs);
  k.b(o.compact_float_constants); k.b(o.tex_sign_by_swizzle); k.b(o.canary_r21); k.b(o.tex_num_format);
  k.b(o.vertex_index_clamp); k.b(o.canary_tfetch1d_xy); k.b(o.mulsc_round_toward_zero); k.b(o.memexport_f16_nan_zero); k.b(o.vs_round_toward_zero);
  k.b(o.vs_round_toward_zero_hw); k.b(o.vs_round_toward_zero_everywhere);  // 0.7.0
  k.b(o.spirv_precise); k.b(o.ps_refactoring_allowed); k.b(o.tex_post_constants); k.b(o.tex_post_affine); k.b(o.tex_post_skip_identity);
  k.b(o.dxbc_mul_min_abs); k.b(o.dxbc_structured_jumps); k.b(o.dxbc_mul_movc); k.b(o.dxbc_short_r21);
  k.b(o.dxbc_short_swap); k.b(o.dxbc_short_degamma); k.b(o.dxbc_coalesce_moves); k.b(o.dxbc_dead_stores);
  k.b(o.dxbc_vertex_words_vector); k.b(o.dxbc_fold_modifiers); k.b(o.dxbc_merge_movs); k.b(o.clamp_ui_output);
  k.b(o.native_hdr_linear); k.b(o.native_hdr_ui); k.b(o.native_hdr_modulation); k.b(o.native_hdr_modulation_x2);
  k.b(o.native_hdr_premultiplied); k.b(o.native_hdr_filter);
  k.u64(uint64_t(dword_count));
  for (size_t i = 0; i < dword_count; ++i) k.u32(dwords[i]);
  return k.h | 1;  // never 0 (0 = not stored)
}
void ShaderCache::DxbcStoreCounts(uint64_t* hits, uint64_t* misses, uint64_t* stored) {
  if (hits) *hits = g_dxbc_store.hits.load();
  if (misses) *misses = g_dxbc_store.misses.load();
  if (stored) *stored = g_dxbc_store.stored.load();
}
static std::atomic<bool> g_spv_async{false};
void ShaderCache::SetSpirvAsync(bool on) { g_spv_async.store(on); }
bool ShaderCache::SpirvAsync() { return g_spv_async.load(); }
// (spv_pending, 0.6.2: given and async on -> a store miss is NOT converted here; the bytecode stays DXBC and
// *spv_pending is set, for AdoptDxbc to queue the conversion. Null = convert here, as always.)
// Job 1962 (Gears 3 Vulkan warm-up 34 s with every module a store hit, D3D12 8.4 s for the same shaders): where the time
// goes, summed over all threads (thread time, not wall time), logged at the end of the warm-up.
struct WarmSplit {
  std::atomic<uint64_t> decode_ns{0}, dxbc_ns{0}, key_ns{0}, get_ns{0}, convert_ns{0}, optimise_ns{0}, put_ns{0}, copy_ns{0};
  std::atomic<uint64_t> dxbc_bytes{0}, spv_bytes{0}, items{0}, hits{0}, converted{0};
  std::atomic<uint64_t> dxbc_key_ns{0}, dxbc_read_ns{0}, dxbc_put_ns{0}, dxbc_hits{0};  // 0.6.5: the DXBC store
  void Reset() {
    for (auto* a : {&decode_ns, &dxbc_ns, &key_ns, &get_ns, &convert_ns, &optimise_ns, &put_ns, &copy_ns, &dxbc_bytes, &spv_bytes,
                    &items, &hits, &converted, &dxbc_key_ns, &dxbc_read_ns, &dxbc_put_ns, &dxbc_hits})
      a->store(0);
  }
};
static WarmSplit g_warm_split;
// Job 1969: the same DXBC work took 457 s of thread time on Vulkan and 118 s on D3D12 (same 233 MB out). These tell
// "slower" from "starved": the workers' own CPU time, the whole process's and the whole system's busy time, over the
// warm-up's translation (FILETIME = 100 ns units; windows.h is included at the top of the file for these).
#ifdef _WIN32
static uint64_t Ft(const FILETIME& f) { return (uint64_t(f.dwHighDateTime) << 32) | f.dwLowDateTime; }
static uint64_t ThreadCpu100ns(uint64_t* kernel = nullptr) {
  FILETIME c, e, k, u;
  if (!GetThreadTimes(GetCurrentThread(), &c, &e, &k, &u)) return 0;
  if (kernel) *kernel = Ft(k);
  return Ft(k) + Ft(u);
}
// page faults so far / peak working set / private bytes, MB (0 when unknown)
static void ProcessMemory(uint64_t* faults, double* peak_ws_mb, double* private_mb) {
  PROCESS_MEMORY_COUNTERS_EX m{};
  m.cb = sizeof(m);
  if (!GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m), sizeof(m))) return;
  *faults = m.PageFaultCount, *peak_ws_mb = double(m.PeakWorkingSetSize) / 1048576.0, *private_mb = double(m.PrivateUsage) / 1048576.0;
}
static uint64_t ProcessCpu100ns() {
  FILETIME c, e, k, u;
  return GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u) ? Ft(k) + Ft(u) : 0;
}
static bool SystemTimes100ns(uint64_t* idle, uint64_t* total) {   // total = kernel (includes idle) + user
  FILETIME i, k, u;
  if (!GetSystemTimes(&i, &k, &u)) return false;
  *idle = Ft(i), *total = Ft(k) + Ft(u);
  return true;
}
#else
static uint64_t ThreadCpu100ns(uint64_t* kernel = nullptr) { if (kernel) *kernel = 0; return 0; }
static void ProcessMemory(uint64_t*, double*, double*) {}
static uint64_t ProcessCpu100ns() { return 0; }
static bool SystemTimes100ns(uint64_t*, uint64_t*) { return false; }
#endif
static std::atomic<uint64_t> g_warm_worker_cpu{0}, g_warm_worker_kernel{0};
static thread_local bool t_warm_split = false;   // set by the warm-up's workers only
static uint64_t NsSince(std::chrono::steady_clock::time_point t0) {
  return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
}
// dxbc_key != 0 (ShaderCache::DxbcStoreKey): the translation comes from the DXBC store when it holds it, and a new one
// goes into it (0.6.5).
static dxbc_gen::DxbcTranslation TranslateDxbcFor(const ucode::Program& program, const hlsl::HlslOptions& options,
                                                  bool spirv, bool* spv_pending = nullptr, uint64_t dxbc_key = 0) {
  const bool split = t_warm_split;
  auto tq = std::chrono::steady_clock::now();
  dxbc_gen::DxbcTranslation dt;
  const bool from_store = dxbc_key && DxbcStoreGet(dxbc_key, dt);
  if (from_store) {
    if (split) g_warm_split.dxbc_read_ns += NsSince(tq), ++g_warm_split.dxbc_hits, g_warm_split.dxbc_bytes += dt.bytecode.size();
  } else {
    dt = dxbc_gen::TranslateToDxbc(program, options);
    if (split) g_warm_split.dxbc_ns += NsSince(tq), g_warm_split.dxbc_bytes += dt.bytecode.size();
    if (dxbc_key && dt.ok) {
      tq = std::chrono::steady_clock::now();
      DxbcStorePut(dxbc_key, dt);
      if (split) g_warm_split.dxbc_put_ns += NsSince(tq);
    }
  }
  if (dt.ok && spirv) {
    tq = std::chrono::steady_clock::now();
    const uint64_t store_key = SpvKey(dt.bytecode.data(), dt.bytecode.size(), options.spirv_precise, g_spv_store.switches);
    if (split) g_warm_split.key_ns += NsSince(tq);
    dxbc_spirv::SpirvResult sv;
    if (spv_pending && g_spv_async.load()) {
      if (SpvStoreGet(store_key, sv.words)) {
        dt.bytecode.resize(sv.words.size() * 4);
        std::memcpy(dt.bytecode.data(), sv.words.data(), dt.bytecode.size());
      } else {
        *spv_pending = true;  // DXBC kept; SpvWorker converts it
      }
      return dt;
    }
    // (A store hit skips the conversion, so patch 0102's discard counts only cover shaders converted in this run.)
    tq = std::chrono::steady_clock::now();
    const bool stored = SpvStoreGet(store_key, sv.words);  // 0.6.1: converted in an earlier run
    if (split) g_warm_split.get_ns += NsSince(tq), g_warm_split.hits += stored ? 1 : 0;
    if (stored) sv.ok = true;
    else {
      tq = std::chrono::steady_clock::now();
      sv = dxbc_spirv::ConvertDxbcToSpirv(dt.bytecode.data(), dt.bytecode.size(), options.spirv_precise);
      if (split) g_warm_split.convert_ns += NsSince(tq), ++g_warm_split.converted;
    }
    if (sv.ok) {
      if (!stored) {
        tq = std::chrono::steady_clock::now();
        OptimiseSpirv(sv.words);  // 0.6.1
        if (split) g_warm_split.optimise_ns += NsSince(tq);
        tq = std::chrono::steady_clock::now();
        SpvStorePut(store_key, sv.words);
        if (split) g_warm_split.put_ns += NsSince(tq);
      }
      if (split) g_warm_split.spv_bytes += sv.words.size() * 4;
      tq = std::chrono::steady_clock::now();
      dt.bytecode.resize(sv.words.size() * 4);
      std::memcpy(dt.bytecode.data(), sv.words.data(), dt.bytecode.size());
      if (split) g_warm_split.copy_ns += NsSince(tq);
    } else {
      dt.ok = false;
      dt.unsupported = "SPIR-V conversion: " + sv.error;
    }
  }
  return dt;
}

// 0.6.2 (first playthrough, Vulkan): the conversion off the render thread. Live jobs (a draw is waiting) first.
// Job 1748a (Gears 3, true first run): with every worker at normal priority the 8,971-shader backlog took the CPU from
// the game for minutes (frames 23-37 ms against 13-19 ms). So the BACKLOG is converted at the lowest thread priority -
// it gets whatever the game leaves, all of it on loading screens and menus - and only a job a draw waits for runs at
// normal priority. (The two Win32 calls are declared here; windows.h is not pulled into this file.)
#ifdef _WIN32
extern "C" {
__declspec(dllimport) void* __stdcall GetCurrentThread();
__declspec(dllimport) int __stdcall SetThreadPriority(void* thread, int priority);
}
static void SpvThreadPriority(bool live) { SetThreadPriority(GetCurrentThread(), live ? 0 : -2); }  // NORMAL / LOWEST
#else
// COGBox-linux: the same levels (thread_priority.h), only where a lowered thread can be put back to normal
static void SpvThreadPriority(bool live) {
  if (::xenos::CanRestoreNormal()) ::xenos::SetCurrentThreadPriority(live ? 0 : -2);
}
#endif
void ShaderCache::SpvWorker() {
  bool live_now = true;
  for (;;) {
    std::unique_ptr<Job> job;
    bool live = false;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      spv_wake_.wait(lock, [this] {
        return stop_ || !spv_queue_.empty() || (!spv_warm_queue_.empty() && spv_warm_active_ < spv_warm_limit_);
      });
      if (stop_) return;
      live = !spv_queue_.empty();
      if (!live) ++spv_warm_active_;
      auto& q = live ? spv_queue_ : spv_warm_queue_;
      job = std::move(q.front());
      q.pop_front();
    }
    if (live != live_now) {
      SpvThreadPriority(live);
      live_now = live;
    }
    const auto t0 = std::chrono::steady_clock::now();
    const uint64_t store_key = SpvKey(job->bytecode.data(), job->bytecode.size(), job->spirv_precise, g_spv_store.switches);
    dxbc_spirv::SpirvResult sv;
    if (SpvStoreGet(store_key, sv.words)) {  // the same DXBC was converted for another shader meanwhile
      sv.ok = true;
    } else {
      sv = dxbc_spirv::ConvertDxbcToSpirv(job->bytecode.data(), job->bytecode.size(), job->spirv_precise);
      // An urgent one is neither optimised nor stored (a later run's backlog does both) - unless the optimiser is
      // off anyway (review). The store's lock is taken at normal priority: the render thread takes it too (review).
      if (sv.ok && (!job->spirv_urgent || !g_spv_optimise.load())) {
        OptimiseSpirv(sv.words);
        if (!live) SpvThreadPriority(true);
        SpvStorePut(store_key, sv.words);
        if (!live) SpvThreadPriority(false);
      }
    }
    job->ok = sv.ok && !sv.words.empty();
    if (job->ok) {
      job->bytecode.resize(sv.words.size() * 4);
      std::memcpy(job->bytecode.data(), sv.words.data(), job->bytecode.size());
    } else {
      job->bytecode.clear();
      // KNOWN GAP (must be closed before this is on by default): the synchronous path fell through to the HLSL
      // path here; a job has no microcode to do that, so the shader fails for this run. 0 of ~34,000 shaders of the
      // four games failed this conversion (jobs 1741a-d).
      job->messages = "DXBC -> SPIR-V conversion failed: " + sv.error;
    }
    job->ms = MsSince(t0);
    {
      std::lock_guard<std::mutex> lock(mutex_);
      done_.push_back(std::move(job));
      if (!live) --spv_warm_active_;
    }
    if (!live) {
      spv_wake_.notify_one();  // a thread held back by the backlog limit may take the next one
      // (review) It waits at normal priority: a job a draw waits for must not first be scheduled at the lowest.
      SpvThreadPriority(true);
      live_now = true;
    }
    done_cv_.notify_all();
  }
}
void ShaderCache::SetSpirvBacklogThreads(uint32_t n) {
  n = std::max<uint32_t>(n, 1);
  bool more = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    more = n > spv_warm_limit_;
    spv_warm_limit_ = n;
  }
  if (more) spv_wake_.notify_all();
}
void ShaderCache::QueueSpirv(GuestShader& s, const std::vector<uint8_t>& dxbc, bool precise, bool warm) {
  auto job = std::make_unique<Job>();
  job->shader = &s;
  char nm[64];
  std::snprintf(nm, sizeof(nm), "%s-%016llX (DXBC -> SPIR-V)", s.is_vertex ? "vs" : "ps", static_cast<unsigned long long>(s.ucode_hash));
  job->name = nm;
  job->stage = s.is_vertex ? gpu::ShaderStage::kVertex : gpu::ShaderStage::kPixel;
  job->bytecode = dxbc;
  job->spirv_job = true;
  job->spirv_precise = precise;
  ++in_flight_;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    job->warm = warm;
    (warm ? spv_warm_queue_ : spv_queue_).push_back(std::move(job));
    if (!warm || !spv_hold_) StartSpvWorkersLocked();   // job 1991: warm jobs wait while the warm-up runs
  }
  spv_wake_.notify_one();
}
void ShaderCache::StartSpvWorkersLocked() {
  if (!spv_workers_.empty()) return;
  const uint32_t hw = XenosUsableProcessors();  // 0.6.5 (affinity)
  const uint32_t n = hw > 3 ? hw - 2 : 1;
  for (uint32_t i = 0; i < n; ++i) spv_workers_.emplace_back([this] { SpvWorker(); });
  REXLOG_INFO("gow2_renderer: SPIR-V conversion on {} background thread(s)", n);
}
void ShaderCache::Promote(const GuestShader& s) {
  if (s.state != ShaderState::kPending || s.spv_promoted) return;
  s.spv_promoted = true;
  std::lock_guard<std::mutex> lock(mutex_);
  for (auto* q : {&spv_warm_queue_, &spv_queue_}) {  // (a live job that is not at the front moves up too)
    for (auto it = q->begin(); it != q->end(); ++it) {
      if ((*it)->shader != &s) continue;
      std::unique_ptr<Job> job = std::move(*it);
      q->erase(it);
      if (job->warm) job->warm = false, job->queued_at = std::chrono::steady_clock::now();
      spv_queue_.push_front(std::move(job));
      StartSpvWorkersLocked();   // review r1991: a promoted job never waits for the warm-up's hold
      spv_wake_.notify_one();
      return;
    }
  }
}

void ShaderCache::RunDxbcJob(Job& job) {  // any thread: a pure function of the program, the options and the store
  const ucode::Program program = ucode::Decode(job.dxbc_dwords.data(), job.dxbc_dwords.size(),
                                               job.stage == gpu::ShaderStage::kVertex, job.dxbc_decode);
  bool pending = false;
  dxbc_gen::DxbcTranslation dt = TranslateDxbcFor(program, job.dxbc_options, job.dxbc_spirv, &pending, job.dxbc_key);
  job.ok = dt.ok;
  job.bytecode = std::move(dt.bytecode);
  job.dxbc_meta = std::move(dt.meta);
  job.messages = std::move(dt.unsupported);
  job.dxbc_spv_pending = pending;
}

const GuestShader& ShaderCache::AdoptDxbc(uint64_t key, std::unique_ptr<GuestShader> s,
                                          const std::vector<uint8_t>& bytecode, const hlsl::Translation& meta,
                                          bool spv_pending, uint32_t spv_flags) {
  const bool spirv = backend_.GetShaderIL() == gpu::ShaderIL::kSpirv;
  const bool is_vertex = s->is_vertex;
  ApplyMeta(*s, meta);
  s->precise_positions = is_vertex;
  s->depth_remap_ready = !is_vertex;
  s->uses_textures = s->texture_slots != 0;
  s->simplifications = uint32_t(meta.simplifications.size());
  s->dxbc = !spirv;  // DXBC bytecode (D3D12; picks the DXBC rectangle-list GS); on Vulkan the module is SPIR-V
  ++stats_.dxbc;
  GuestShader& ref = *s;
  if (spv_pending) {  // 0.6.2: everything the renderer needs to know is set; the module comes from SpvWorker (Poll)
    ref.state = ShaderState::kPending;
    shaders_[is_vertex ? 1 : 0].emplace(key, std::move(s));
    QueueSpirv(ref, bytecode, (spv_flags & 1u) != 0, (spv_flags & 2u) != 0);
    return ref;
  }
  ref.handle = backend_.CreateShader(is_vertex ? gpu::ShaderStage::kVertex : gpu::ShaderStage::kPixel, bytecode.data(),
                                     bytecode.size());
  ref.state = ref.handle ? ShaderState::kReady : ShaderState::kFailed;
  if (!ref.handle) {
    ++stats_.errors;
    ref.error = spirv ? "CreateShader failed for the converted SPIR-V" : "CreateShader failed for the DXBC";
    REXLOG_WARN("gow2_renderer: SHADER-FAIL {}-{:016X} ({}): {}", is_vertex ? "vs" : "ps", ref.ucode_hash,
                spirv ? "DXBC -> SPIR-V" : "DXBC", ref.error);
  }
  shaders_[is_vertex ? 1 : 0].emplace(key, std::move(s));
  return ref;
}

// r070 TranslateLater / LaterWorker / AdoptLater (job b2398q, see the header); LaterJob / LaterDone are above the constructor.

ShaderCache::Later ShaderCache::TranslateLater(uint64_t ucode_hash, const uint32_t* dwords, size_t dword_count,
                                               bool is_vertex, uint32_t tess_quad_segments) {
  const gpu::ShaderIL il = backend_.GetShaderIL();
  if (!dxbc_ || (il != gpu::ShaderIL::kDxil && il != gpu::ShaderIL::kSpirv) || !dwords || !dword_count)
    return Later::kNotTaken;
  const int v = is_vertex ? 1 : 0;
  const uint64_t key = KeyFor(ucode_hash, is_vertex, tess_quad_segments);
  if (shaders_[v].count(key)) return Later::kNotTaken;
  if (later_keys_[v].count(key)) return Later::kQueued;
  // As GetImpl: a developer dump, a hand-written replacement or a PCSS shader is made there (with its side effects).
  static const bool dump = !REXCVAR_GET(gow2_renderer_hlsl_dump_dir).empty();
  if (dump || !HlslOverride(ucode_hash, is_vertex).empty() || (!is_vertex && PcssOn() && PcssShader(ucode_hash)))
    return Later::kNotTaken;
  constexpr size_t kLaterCap = 256;  // queued + finished, not adopted: bounded (the 0.6.5 lesson, job 1975)
  if (later_outstanding_ >= kLaterCap) return Later::kFull;
  auto job = std::make_unique<LaterJob>();
  job->hash = ucode_hash;
  job->dwords.assign(dwords, dwords + dword_count);
  job->is_vertex = is_vertex;
  job->tess = tess_quad_segments;
  {
    std::lock_guard<std::mutex> lock(later_mutex_);
    if (later_workers_.empty()) {  // started on first use: 2 threads (1 on 8 or fewer processors), normal priority
      const uint32_t hw = std::max(1u, XenosUsableProcessors());
      const uint32_t n = hw > 8 ? 2u : 1u;
      for (uint32_t i = 0; i < n; ++i) later_workers_.emplace_back([this] { LaterWorker(); });
      REXLOG_INFO("gow2_renderer: recipe shaders translated on {} background thread(s) (r070; "
                  "--gow2_renderer_recipe_translate_async)", n);
    }
    later_jobs_.push_back(std::move(job));
  }
  later_wake_.notify_one();
  later_keys_[v].emplace(key, 1);
  ++later_outstanding_;
  return Later::kQueued;
}

void ShaderCache::LaterWorker() {
  const bool spirv = backend_.GetShaderIL() == gpu::ShaderIL::kSpirv;
  for (;;) {
    std::unique_ptr<LaterJob> job;
    {
      std::unique_lock<std::mutex> lock(later_mutex_);
      later_wake_.wait(lock, [&] { return later_stop_ || !later_jobs_.empty(); });
      if (later_stop_) return;
      job = std::move(later_jobs_.front());
      later_jobs_.pop_front();
    }
    auto d = std::make_unique<LaterDone>();
    const auto t0 = std::chrono::steady_clock::now();
    d->s = std::make_unique<GuestShader>();
    d->s->ucode_hash = job->hash;
    d->s->is_vertex = job->is_vertex;
    d->s->drawn = false;  // as GetImpl for a game shader (warm = false)
    // The same steps as GetImpl's DXBC path (and the warm-up's workers): decode, analysis, options, DXBC (store).
    const ucode::DecodeOptions decode_options = DecodeOptions();
    const ucode::Program program = ucode::Decode(job->dwords.data(), job->dwords.size(), job->is_vertex, decode_options);
    Analyse(program, *d->s);
    const hlsl::HlslOptions options = TranslateOptions(job->is_vertex, job->tess, job->dwords.data(), job->dwords.size());
    d->dt = TranslateDxbcFor(program, options, spirv, &d->spv_pending,
                             DxbcStoreKey(job->dwords.data(), job->dwords.size(), job->is_vertex, decode_options, options));
    d->spv_flags = options.spirv_precise ? 1u : 0u;
    d->ms = MsSince(t0);
    d->job = std::move(job);
    std::lock_guard<std::mutex> lock(later_mutex_);
    later_done_.push_back(std::move(d));
  }
}

uint32_t ShaderCache::AdoptLater(double budget_ms) {
  if (!later_outstanding_) return 0;
  const bool spirv = backend_.GetShaderIL() == gpu::ShaderIL::kSpirv;
  const auto t0 = std::chrono::steady_clock::now();
  uint32_t taken = 0;
  for (;;) {
    std::unique_ptr<LaterDone> d;
    {
      std::lock_guard<std::mutex> lock(later_mutex_);
      if (later_done_.empty()) break;
      d = std::move(later_done_.front());
      later_done_.pop_front();
    }
    const LaterJob& j = *d->job;
    const int v = j.is_vertex ? 1 : 0;
    const uint64_t key = KeyFor(j.hash, j.is_vertex, j.tess);
    later_keys_[v].erase(key);
    --later_outstanding_;
    ++taken;
    if (!shaders_[v].count(key)) {  // (a draw may have made it meanwhile: then this result is dropped)
      if (!d->dt.ok) {
        Get(j.hash, j.dwords.data(), j.dwords.size(), j.is_vertex, j.tess);  // GetImpl's HLSL path, with its warning
      } else {
        // GetImpl's steps for a game shader, in its order
        ++stats_.lookups;
        if (!j.tess || (!j.is_vertex && j.tess == 1)) SaveUcode(j.hash, j.is_vertex, j.dwords.data(), j.dwords.size());  // #536
        if (!j.is_vertex && j.tess == 1) NoteNoAlpha(j.hash);
        NoteSlowTranslate(j.hash, j.is_vertex, d->ms, j.dwords.size(), "recipe (background)", spirv ? "DXBC->SPIR-V" : "DXBC");
        later_ms_ += d->ms;  // (review r070) background time, not added to stats_ (the renderer's own, in HITCH lines)
        ++later_translated_;
        AdoptDxbc(key, std::move(d->s), d->dt.bytecode, d->dt.meta, d->spv_pending, d->spv_flags);
      }
    }
    if (MsSince(t0) >= budget_ms) break;
  }
  return taken;
}

ShaderCache::WarmResult ShaderCache::WarmFromDisk() {
  WarmResult r;
  if (!dir_ok_) return r;
  const auto t0 = std::chrono::steady_clock::now();
  std::error_code ec;
  const std::filesystem::path dir = dir_ / "ucode";
  if (!std::filesystem::is_directory(dir, ec)) return r;
  // Patch 0083: the files are listed first, read on several threads, then made one by one on this thread. Job 385:
  // 13,581 recorded shaders took 81 s to warm on D3D12 (91 s for 12,498 on Vulkan) while their translation took 2 s
  // in all - the time went on opening and reading thousands of small files one after another. The log line now
  // splits the time (listing, reading, making).
  struct Item {
    std::filesystem::path path;
    uint64_t hash = 0;
    bool is_vertex = false;
    std::vector<uint32_t> dwords;
  };
  std::vector<Item> items;
  // Patch 0085: the pack first - one read for every shader recorded into it.
  std::unordered_map<uint64_t, bool> packed;  // key: hash ^ (vertex << 63)
  {
    std::vector<char> b;
    std::vector<UcodePackRecord> recs;
    if (ReadWholeFile(dir / "recorded.pack", b)) ParseUcodePack(b, &recs);
    for (const auto& rec : recs) {
      const uint64_t key = rec.hash ^ (uint64_t(rec.is_vertex) << 63);
      if (packed.count(key)) continue;
      packed[key] = true;
      ++r.files;
      ++r.from_pack;
      if (shaders_[rec.is_vertex ? 1 : 0].count(rec.hash)) {
        ++r.known;
        continue;
      }
      Item it;
      it.hash = rec.hash;
      it.is_vertex = rec.is_vertex;
      it.dwords.resize(rec.count);
      std::memcpy(it.dwords.data(), b.data() + rec.offset, size_t(rec.count) * 4);
      items.push_back(std::move(it));
    }
  }
  const size_t first_file_item = items.size();
  for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
    const std::string n = e.path().filename().string();
    // <vs|ps>-<16 hex>.ucode
    if (n.size() != 25 || n.compare(19, 6, ".ucode") != 0 || n[2] != '-' || (n.compare(0, 2, "vs") && n.compare(0, 2, "ps")))
      continue;
    Item it;
    it.is_vertex = n[0] == 'v';
    try {
      it.hash = std::stoull(n.substr(3, 16), nullptr, 16);
    } catch (...) {
      continue;
    }
    if (packed.count(it.hash ^ (uint64_t(it.is_vertex) << 63))) continue;  // patch 0085: read from the pack
    ++r.files;  // patch 0086: counted once (job 389's log counted pack shaders twice)
    if (shaders_[it.is_vertex ? 1 : 0].count(it.hash)) {
      ++r.known;
      continue;
    }
    it.path = e.path();
    items.push_back(std::move(it));
  }
  r.list_ms = MsSince(t0);
  const auto t1 = std::chrono::steady_clock::now();
  {
    const uint32_t hw = std::max(1u, XenosUsableProcessors());  // 0.6.5 (affinity)
    const uint32_t n = uint32_t(std::min<size_t>(std::min(8u, hw), std::max<size_t>(1, (items.size() - first_file_item) / 64)));
    std::atomic<size_t> next{first_file_item};
    auto reader = [&]() {
      for (size_t i; (i = next.fetch_add(1)) < items.size();) {
        Item& it = items[i];
        std::ifstream f(it.path, std::ios::binary | std::ios::ate);
        if (!f) continue;
        const std::streamoff size = f.tellg();
        if (size <= 0 || size % 4 || size > (64 << 20)) continue;
        it.dwords.resize(size_t(size) / 4);
        f.seekg(0);
        if (!f.read(reinterpret_cast<char*>(it.dwords.data()), size)) it.dwords.clear();
      }
    };
    std::vector<std::thread> threads;
    for (uint32_t i = 1; i < n; ++i) threads.emplace_back(reader);
    reader();
    for (auto& t : threads) t.join();
  }
  r.read_ms = MsSince(t1);
  // Patch 0085: shaders found only as files go into the pack too, so the next start reads them from it.
  if (record_ucode_ && items.size() > first_file_item) {
    {
      std::lock_guard<std::mutex> lock(ucode_mutex_);
      for (size_t i = first_file_item; i < items.size(); ++i) {
        if (items[i].dwords.empty()) continue;
        UcodeItem u;
        u.path = items[i].path;
        u.dwords = items[i].dwords;
        u.hash = items[i].hash;
        u.is_vertex = items[i].is_vertex;
        u.file = false;
        ucode_queue_.push_back(std::move(u));
        ++r.packed_now;
      }
      if (r.packed_now && !ucode_thread_.joinable()) ucode_thread_ = std::thread([this] { UcodeWriter(); });
    }
    ucode_cv_.notify_one();
  }
  // Patch 0084: on the DXBC path (both APIs) decode, analysis and translation run on the reading threads' pool too;
  // only taking each result into the cache (the driver's module, the maps) stays on this thread, in file order. Job
  // 387: making 13,513 shaders took 21.9 s on Vulkan (1.2 s on D3D12) - the SPIR-V conversion and the modules.
  const bool spirv = backend_.GetShaderIL() == gpu::ShaderIL::kSpirv;
  const bool dxbc_path = dxbc_ && (backend_.GetShaderIL() == gpu::ShaderIL::kDxil || spirv);
  struct Made {
    std::unique_ptr<GuestShader> s;
    dxbc_gen::DxbcTranslation dt;
    double ms = 0.0;
    uint32_t spv_flags = 0;  // 0.6.2: bit 2 = SPIR-V still to be made (async), bit 0 precise, bit 1 warm
  };
  std::vector<Made> made(dxbc_path ? items.size() : 0);
  // 0.6.5 (job 1975, Vulkan 4x slower): with the SPIR-V store every result (1.2 GB of SPIR-V for Gears 3) was held until
  // all workers finished; the PC sat 29% busy, the workers' kernel time doubled and their DXBC time grew 3.5x while the
  // same work without SPIR-V (D3D12, or async) took 8.4 s. Now this thread takes each result into the cache, in file
  // order, as soon as it is ready (the driver's module is made and the SPIR-V freed at once) while the workers go on.
  // to-do list 25 Nov (P1, #437): adopted in the order the translations FINISH (0.6.9: file order - one slow shader held
  // every finished one behind it, and the driver's modules for them waited). File order is kept only when the batch
  // holds a stage + hash twice (then which translation wins must not depend on timing; the list is de-duplicated above,
  // so in practice never).
  bool ordered = false;
  if (dxbc_path) {
    std::unordered_set<uint64_t> seen[2];
    for (const Item& item : items)
      if (!seen[item.is_vertex ? 1 : 0].insert(item.hash).second) { ordered = true; break; }
  }
  std::unique_ptr<std::atomic<uint8_t>[]> ready(dxbc_path && ordered ? new std::atomic<uint8_t>[items.size()]() : nullptr);
  std::vector<uint8_t> adopted(dxbc_path ? items.size() : 0, 0);
  double stream_make_ms = 0.0;
  const auto t2 = std::chrono::steady_clock::now();
  if (dxbc_path) {
    const uint32_t hw = std::max(1u, XenosUsableProcessors());  // 0.6.5 (affinity)
    const uint32_t n = uint32_t(std::min<size_t>(std::max(1u, hw > 2 ? hw - 2 : 1u), std::max<size_t>(1, items.size() / 32)));
    const ucode::DecodeOptions decode_options = DecodeOptions();
    std::atomic<size_t> next{0};
    WarmCompletions completed(n);  // capacity: one finished result per worker waiting to be taken
    g_warm_split.Reset();
    g_warm_worker_cpu = 0;
    g_warm_worker_kernel = 0;
    uint64_t faults0 = 0;
    double peak0 = 0, priv0 = 0;
    ProcessMemory(&faults0, &peak0, &priv0);
    const uint64_t proc0 = ProcessCpu100ns();
    uint64_t sys_idle0 = 0, sys_total0 = 0;
    const bool sys_ok = SystemTimes100ns(&sys_idle0, &sys_total0);
    const auto wall0 = std::chrono::steady_clock::now();
    auto worker = [&]() {
      uint64_t kern0 = 0;
      const uint64_t cpu0 = ThreadCpu100ns(&kern0);
      t_warm_split = true;
      for (size_t i; (i = next.fetch_add(1)) < items.size();) {
        const Item& it = items[i];
        struct Done {   // every path hands the item to the adopting thread (once)
          WarmCompletions& completed;
          std::atomic<uint8_t>* ordered_slot;
          size_t index;
          ~Done() {
            if (ordered_slot) {
              ordered_slot->store(1, std::memory_order_release);
              ordered_slot->notify_one();
            } else {
              completed.Publish(index);
            }
          }
        } done{completed, ordered ? &ready[i] : nullptr, i};
        if (it.dwords.empty()) continue;
        if (!HlslOverride(it.hash, it.is_vertex).empty()) continue;  // built on first use, from its replacement
        if (!it.is_vertex && PcssOn() && PcssShader(it.hash)) continue;  // built on first use, with the PCSS patch
        const auto tm = std::chrono::steady_clock::now();
        auto s = std::make_unique<GuestShader>();
        s->ucode_hash = it.hash;
        s->is_vertex = it.is_vertex;
        s->drawn = true;  // patch 0045: recorded in an earlier session = drawn before
        const auto td = std::chrono::steady_clock::now();
        const ucode::Program program = ucode::Decode(it.dwords.data(), it.dwords.size(), it.is_vertex, decode_options);
        Analyse(program, *s);
        g_warm_split.decode_ns += NsSince(td);
        ++g_warm_split.items;
        const hlsl::HlslOptions wo = TranslateOptions(it.is_vertex, 0, it.dwords.data(), it.dwords.size());
        const auto tk = std::chrono::steady_clock::now();
        const uint64_t dxbc_key = DxbcStoreKey(it.dwords.data(), it.dwords.size(), it.is_vertex, decode_options, wo);
        g_warm_split.dxbc_key_ns += NsSince(tk);
        bool pending = false;
        made[i].dt = TranslateDxbcFor(program, wo, spirv, &pending, dxbc_key);
        made[i].spv_flags = (pending ? 4u : 0u) | (wo.spirv_precise ? 1u : 0u) | 2u;
        made[i].s = std::move(s);
        made[i].ms = MsSince(tm);
      }
      uint64_t kern1 = 0;
      g_warm_worker_cpu += ThreadCpu100ns(&kern1) - cpu0;
      g_warm_worker_kernel += kern1 - kern0;
    };
    std::vector<std::thread> threads;
    {   // job 1991: async mode's background SPIR-V threads started during this adoption and ran beside the warm-up's
        // workers (PC 100% busy, 40 s of game CPU outside them, 9.0 s vs 8.4 s) - they wait for the warm-up now
      std::lock_guard<std::mutex> lock(mutex_);
      spv_hold_ = true;
    }
    for (uint32_t i = 0; i < n; ++i) threads.emplace_back(worker);
    {   // this thread: adopt results as they finish (only the DXBC results; the rest after the join, in file order, as before)
      const auto tm0 = std::chrono::steady_clock::now();
      for (size_t consumed = 0; consumed < items.size(); ++consumed) {
        size_t i = consumed;
        if (ordered) ready[i].wait(0, std::memory_order_acquire);
        else i = completed.Take();
        Item& it = items[i];
        if (it.dwords.empty() || !made[i].s || !made[i].dt.ok || shaders_[it.is_vertex ? 1 : 0].count(it.hash)) {
          made[i] = Made{};  // (its result, if any, is not used - freed now, not at the end)
          continue;
        }
        ++stats_.lookups;
        ++stats_.translated;
        NoteSlowTranslate(it.hash, it.is_vertex, made[i].ms, it.dwords.size(), "warm", "DXBC");
        stats_.translate_ms += made[i].ms;
        const GuestShader& gs = AdoptDxbc(it.hash, std::move(made[i].s), made[i].dt.bytecode, made[i].dt.meta,
                                          (made[i].spv_flags & 4u) != 0, made[i].spv_flags & 3u);
        if (gs.state == ShaderState::kFailed) ++r.failed;
        if (gs.state == ShaderState::kPending) ++r.queued;
        made[i] = Made{};
        adopted[i] = 1;
      }
      stream_make_ms = MsSince(tm0);
    }
    for (auto& t : threads) t.join();
    {
      std::lock_guard<std::mutex> lock(mutex_);
      spv_hold_ = false;
      if (!spv_warm_queue_.empty() || !spv_queue_.empty()) StartSpvWorkersLocked();
    }
    spv_wake_.notify_all();
    t_warm_split = false;
    REXLOG_INFO("gow2_renderer: shader warm-up: adopted while translating, {:.0f} ms", stream_make_ms);
    {
      const double wall_ms = MsSince(wall0);
      const double proc_ms = double(ProcessCpu100ns() - proc0) / 1e4;
      uint64_t sys_idle1 = 0, sys_total1 = 0;
      double busy_pct = -1.0;
      if (sys_ok && SystemTimes100ns(&sys_idle1, &sys_total1) && sys_total1 > sys_total0)
        busy_pct = 100.0 * (1.0 - double(sys_idle1 - sys_idle0) / double(sys_total1 - sys_total0));
      uint64_t faults1 = 0;
      double peak1 = 0, priv1 = 0;
      ProcessMemory(&faults1, &peak1, &priv1);
      REXLOG_INFO("gow2_renderer: shader warm-up CPU: {:.0f} ms wall, the {} workers {:.0f} ms CPU ({:.0f} ms of it in the "
                  "kernel), the whole game {:.0f} ms CPU ({:.0f} ms outside the workers), the PC {:.0f}% busy ({} logical "
                  "CPUs) | page faults {} | private memory {:.0f} -> {:.0f} MB, peak working set {:.0f} MB",
                  wall_ms, n, double(g_warm_worker_cpu.load()) / 1e4, double(g_warm_worker_kernel.load()) / 1e4, proc_ms,
                  proc_ms - double(g_warm_worker_cpu.load()) / 1e4, busy_pct, std::thread::hardware_concurrency(),
                  faults1 - faults0, priv0, priv1, peak1);
    }
    const auto ms = [](const std::atomic<uint64_t>& a) { return double(a.load()) / 1e6; };
    REXLOG_INFO("gow2_renderer: shader warm-up split ({} threads, {} shaders, thread ms summed): decode+analyse {:.0f}, "
                "DXBC {:.0f} ({:.1f} MB), store key {:.0f}, store read {:.0f} ({} hits), SPIR-V convert {:.0f} ({}), "
                "optimise {:.0f}, store write {:.0f}, SPIR-V copy {:.0f}; SPIR-V {:.1f} MB | DXBC store: key {:.0f}, "
                "read {:.0f} ({} hits), write {:.0f}",
                n, g_warm_split.items.load(), ms(g_warm_split.decode_ns), ms(g_warm_split.dxbc_ns),
                double(g_warm_split.dxbc_bytes.load()) / 1048576.0, ms(g_warm_split.key_ns), ms(g_warm_split.get_ns),
                g_warm_split.hits.load(), ms(g_warm_split.convert_ns), g_warm_split.converted.load(),
                ms(g_warm_split.optimise_ns), ms(g_warm_split.put_ns), ms(g_warm_split.copy_ns),
                double(g_warm_split.spv_bytes.load()) / 1048576.0, ms(g_warm_split.dxbc_key_ns), ms(g_warm_split.dxbc_read_ns),
                g_warm_split.dxbc_hits.load(), ms(g_warm_split.dxbc_put_ns));
  }
  r.translate_ms = MsSince(t2);
  uint64_t noat_warmed = 0;
  {   // review 19 Nov #11: ucode/noat.list - u64 hashes, appended as variants are first drawn
    std::vector<char> b;
    if (ReadWholeFile(dir / "noat.list", b))
      for (size_t at = 0; at + 8 <= b.size(); at += 8) {
        uint64_t h;
        std::memcpy(&h, b.data() + at, 8);
        noat_.insert(h);
      }
  }
  const auto t3 = std::chrono::steady_clock::now();
  for (size_t i = 0; i < items.size(); ++i) {
    Item& it = items[i];
    if (it.dwords.empty()) continue;
    // Prepare Judgment's captured grading program and its matching DXIL vertex
    // during cache loading, before the first gameplay draw needs them.
    if(prepare_native_judgment_) {
      if(!it.is_vertex && native_hdr::IsJudgmentScene(it.hash))
        GetNativeHdr(it.hash,it.dwords.data(),it.dwords.size());
      if(!it.is_vertex && (it.hash==0x8309620DF190ABDFull || it.hash==0x16CBC2E3D5BEC0A5ull))
        GetJudgmentFxaaPair(it.hash,it.dwords.data(),it.dwords.size());
      if(it.is_vertex && (it.hash==0xBE5D572A02B2CFFDull || it.hash==0xDDE732FE7045AADDull ||
          it.hash==0x4B3A7954F2660D9Cull || it.hash==0x6319D531241E72D3ull) && backend_.GetShaderIL()==gpu::ShaderIL::kDxil)
        GetDxilTwin(it.hash,it.dwords.data(),it.dwords.size());
    }
    if(prepare_native_ui_ && !it.is_vertex &&
        (native_hdr::FindUi(it.hash) || it.hash == 0xB695005CAD57407Eull ||
         it.hash == 0xE25008255E17EA26ull ||
         native_hdr::IsJudgmentAdditiveUi(it.hash)) && it.hash!=native_hdr::kSceneUi)
      GetNativeOverlay(it.hash,it.dwords.data(),it.dwords.size(),native_hdr::OverlayMode::kUi,true);
    if (prepare_native_ui_ && !it.is_vertex && it.hash == native_hdr::kGears2Modulation)
      GetNativeOverlay(it.hash, it.dwords.data(), it.dwords.size(), native_hdr::OverlayMode::kModulation, true);
    if(prepare_native_effects_ && !it.is_vertex && native_hdr::FindSceneEffect(it.hash)) {
      GetNativeOverlay(it.hash,it.dwords.data(),it.dwords.size(),native_hdr::OverlayMode::kFilterLinear,true);
      GetNativeOverlay(it.hash,it.dwords.data(),it.dwords.size(),native_hdr::OverlayMode::kFilterPremultiplied,true);
    }
    if (dxbc_path && adopted[i]) {
      // taken while the workers ran (above)
    } else if (dxbc_path && made[i].s && made[i].dt.ok && !shaders_[it.is_vertex ? 1 : 0].count(it.hash)) {
      ++stats_.lookups;
      ++stats_.translated;
      NoteSlowTranslate(it.hash, it.is_vertex, made[i].ms, it.dwords.size(), "warm", "DXBC");
      stats_.translate_ms += made[i].ms;
      const GuestShader& s = AdoptDxbc(it.hash, std::move(made[i].s), made[i].dt.bytecode, made[i].dt.meta,
                                       (made[i].spv_flags & 4u) != 0, made[i].spv_flags & 3u);
      if (s.state == ShaderState::kFailed) ++r.failed;
      if (s.state == ShaderState::kPending) ++r.queued;  // async SPIR-V: converting on the background threads
      made[i] = Made{};
    } else {  // not translatable here (the HLSL path logs and queues it) or not on the DXBC path: as before
      const uint64_t hits = stats_.disk_hits, queued = stats_.queued;
      const GuestShader& s = GetImpl(it.hash, it.dwords.data(), it.dwords.size(), it.is_vertex, 0, true);
      if (stats_.disk_hits != hits) ++r.disk_hits;
      else if (stats_.queued != queued) ++r.queued;
      if (s.state == ShaderState::kFailed) ++r.failed;
    }
    // Review 19 Nov #11: the variant without the alpha test, for shaders an earlier session drew that way
    if (ps_noat_warm_ && !it.is_vertex && noat_.count(it.hash)) {
      GetImpl(it.hash, it.dwords.data(), it.dwords.size(), false, 1, true);
      ++noat_warmed;
    }
    std::vector<uint32_t>().swap(it.dwords);
  }
  if (ps_noat_warm_)
    REXLOG_INFO("gow2_renderer: shader warm-up: {} pixel-shader variants without the alpha test ({} listed)", noat_warmed,
                noat_.size());
  r.make_ms = MsSince(t3);  // (the streaming adoption is inside translate_ms; its own time is logged above)
  r.ms = MsSince(t0);
  return r;
}

void ShaderCache::Poll() {
  if (!in_flight_) return;  // job 175: nothing compiling (every steady-state frame) - no lock per draw
  // 0.6.2: at most ~2 ms of finishing a call (each one creates a back-end shader); thousands of SPIR-V jobs can land
  // together after a start. The rest stays in done_ for the next call (a few thousand a second at 100 fps).
  if (!g_spv_async.load()) {  // as always: everything that is done
    std::deque<std::unique_ptr<Job>> done;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (done_.empty()) return;
      done.swap(done_);
    }
    for (auto& job : done) FinishJob(std::move(job));
    return;
  }
  if (poll_spent_ms_ >= 3.0) return;  // this frame's share is used (NewPollBudget)
  const auto t0 = std::chrono::steady_clock::now();
  for (;;) {
    std::unique_ptr<Job> job;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (done_.empty()) break;
      job = std::move(done_.front());
      done_.pop_front();
    }
    FinishJob(std::move(job));
    if (poll_spent_ms_ + MsSince(t0) >= 3.0) break;
  }
  poll_spent_ms_ += MsSince(t0);
}

// Patch 0068: one place for the options, so a prebuild translation (TranslateDxbcOnly) makes the same bytes as GetImpl.
ucode::DecodeOptions ShaderCache::DecodeOptions() const {
  ucode::DecodeOptions decode_options;
  // Patch 0041: only with --gow2_renderer_canary_decode (off by default after the 0037 regression report).
  decode_options.canary_scalar_operand_z = canary_decode_;
  decode_options.canary_tfetch1d_two_components = canary_decode_;
  return decode_options;
}
hlsl::HlslOptions ShaderCache::TranslateOptions(bool is_vertex, uint32_t tess_quad_segments,
                                                const uint32_t* dwords, size_t dword_count) const {
  hlsl::HlslOptions options;
  // A simple textured shader may also draw scene effects. The UI clamp is
  // selected by GetNativeHdr only while replaying the identified post-tonemap
  // Canvas draws; never clamp all uses of a shader by its hash alone.
  if (is_vertex) options.tess_quad_segments = tess_quad_segments;
  else {  // speed study: pixel-shader variants - bit 0 without the alpha test, bit 1 without the colour outputs
    options.no_alpha_test = (tess_quad_segments & 1u) != 0;
    options.no_color_outputs = (tess_quad_segments & 2u) != 0;
  }
  options.compact_float_constants = compact_float_constants_;
  options.tex_sign_by_swizzle = tex_sign_by_swizzle_;  // patch 0024
  options.canary_r21 = canary_r21_ && (is_vertex || ps_r21_);  // patch 0041; speed study: pixel shaders optional
  options.canary_tfetch1d_xy = canary_decode_;          // patch 0087: the decode's two tfetch1D coordinates, used
  options.mulsc_round_toward_zero = mulsc_toward_zero_;  // patch 0087
  options.vs_round_toward_zero = is_vertex && vs_toward_zero_;  // 0.7.0
  options.vs_round_toward_zero_hw = is_vertex && vs_toward_zero_hw_;          // 0.7.0
  options.vs_round_toward_zero_everywhere = is_vertex && vs_toward_zero_all_;  // 0.7.0 (measurement)
  options.memexport_f16_nan_zero = f16_nan_zero_;        // patch 0087
  options.spirv_precise = spirv_precise_;                // patch 0088
  options.ps_refactoring_allowed = ps_refactoring_;       // patch 0095
  options.tex_num_format = tex_num_format_;  // patch 0040
  options.tex_post_constants = tex_post_constants_;  // patch 0105
  options.tex_post_affine = tex_post_affine_;        // job 634
  options.tex_post_skip_identity = tex_post_affine_ && tex_post_skip_;  // speed study
  options.dxbc_mul_min_abs = mul_min_abs_;           // job 634
  options.dxbc_structured_jumps = lean_.structured_jumps;  // job 636
  options.dxbc_mul_movc = lean_.mul_movc;
  options.dxbc_short_r21 = lean_.short_r21;
  options.dxbc_short_swap = lean_.short_swap;
  options.dxbc_short_degamma = lean_.short_degamma;
  options.dxbc_coalesce_moves = lean_.coalesce_moves;
  options.dxbc_dead_stores = lean_.dead_stores;  // job 637
  options.dxbc_vertex_words_vector = lean_.vertex_words;  // job 638
  options.dxbc_fold_modifiers = lean_.fold_modifiers;
  options.dxbc_merge_movs = lean_.merge_movs;
  options.vertex_index_clamp = vertex_index_clamp_;    // patch 0028
  options.dxbc_direct_operands = options.dxbc_loop_only_if_needed = options.dxbc_slim_prologue = dxbc_slim_;  // 0060
  options.dxbc_canary_minmax = dxbc_canary_maths_;                                                           // 0060
  options.dxbc_salt = dxbc_salt_;  // patch 0063: test only, 0 = unchanged
  // perf 23 Nov (2): Vulkan never gives the DXBC to D3D12 - its MD5 is not needed (part of the store key above)
  options.dxbc_no_checksum = backend_.GetShaderIL() == gpu::ShaderIL::kSpirv;
  return options;
}
bool ShaderCache::TranslateDxbcOnly(const uint32_t* dwords, size_t dword_count, bool is_vertex,
                                    std::vector<uint8_t>& out, uint32_t variant) {
  const gpu::ShaderIL il = backend_.GetShaderIL();
  if (!dxbc_ || (il != gpu::ShaderIL::kDxil && il != gpu::ShaderIL::kSpirv) || !dwords || !dword_count) return false;
  const ucode::Program program = ucode::Decode(dwords, dword_count, is_vertex, DecodeOptions());
  const hlsl::HlslOptions options = TranslateOptions(is_vertex, is_vertex ? 0u : variant, dwords, dword_count);
  dxbc_gen::DxbcTranslation dt = dxbc_gen::TranslateToDxbc(program, options);
  if (!dt.ok) return false;
  if (il == gpu::ShaderIL::kSpirv) {
    // Vulkan (warm libraries): the SPIR-V a draw of this shader gets - the same store, key and optimiser as GetImpl,
    // and put into the store, so the draw later finds exactly these words.
    const uint64_t store_key = SpvKey(dt.bytecode.data(), dt.bytecode.size(), options.spirv_precise, g_spv_store.switches);
    dxbc_spirv::SpirvResult sv;
    if (SpvStoreGet(store_key, sv.words)) {
      sv.ok = true;
    } else {
      sv = dxbc_spirv::ConvertDxbcToSpirv(dt.bytecode.data(), dt.bytecode.size(), options.spirv_precise);
      if (!sv.ok || sv.words.empty()) return false;
      OptimiseSpirv(sv.words);
      SpvStorePut(store_key, sv.words);
    }
    out.resize(sv.words.size() * 4);
    std::memcpy(out.data(), sv.words.data(), out.size());
    return true;
  }
  out = std::move(dt.bytecode);
  return true;
}

bool ShaderCache::PreTranslate(const uint32_t* dwords, size_t dword_count, bool is_vertex,
                               uint32_t variant) {  // 23 Nov, any thread
  const gpu::ShaderIL il = backend_.GetShaderIL();
  if (!dxbc_ || (il != gpu::ShaderIL::kDxil && il != gpu::ShaderIL::kSpirv) || !dwords || !dword_count) return false;
  const ucode::DecodeOptions decode_options = DecodeOptions();
  const ucode::Program program = ucode::Decode(dwords, dword_count, is_vertex, decode_options);
  const hlsl::HlslOptions options = TranslateOptions(is_vertex, is_vertex ? 0u : variant, dwords, dword_count);
  const uint64_t key = DxbcStoreKey(dwords, dword_count, is_vertex, decode_options, options);
  if (!key) return false;  // no store: nothing to hand over, the render thread translates as before
  // The DXBC only (spirv false): on Vulkan GetImpl converts a store miss to SPIR-V on its own background threads.
  const dxbc_gen::DxbcTranslation dt = TranslateDxbcFor(program, options, false, nullptr, key);
  return dt.ok;
}

gpu::ShaderHandle ShaderCache::GetNativeHdr(uint64_t hash, const uint32_t* dwords, size_t count, bool canvas_material) {
  if (!dxbc_ || !dwords ||
      (!native_hdr::IsScene(hash) && !native_hdr::FindUi(hash) && !canvas_material)) return 0;
  if (const auto it = native_hdr_shaders_.find(hash); it != native_hdr_shaders_.end()) return it->second;
  auto program = ucode::Decode(dwords, count, false, DecodeOptions());
  auto options = TranslateOptions(false, 0, dwords, count);
  const auto* ui = native_hdr::FindUi(hash);
  const bool canvas = ui != nullptr || canvas_material;
  if (ui && (count != ui->dwords || Fnv1a64(dwords, count * sizeof(uint32_t)) != ui->fingerprint)) return 0;
  if (native_hdr::IsScene(hash)) {
    const bool gears1 = hash == native_hdr::kGears1Scene;
    const bool gears3 = hash == native_hdr::kGears3Scene;
    const bool judgment = native_hdr::IsJudgmentScene(hash);
    const bool alternate = hash == native_hdr::kJudgmentSceneAlt;
    if (count != (gears1      ? 123u
                  : alternate ? 177u : judgment ? 168u : gears3 ? 150u : 282u) || Fnv1a64(dwords, count * sizeof(uint32_t)) !=
        (gears1      ? 0x39C3567AF689C1F5ull
                                                      : alternate ? 0x670D2E213F1E1DD7ull : judgment ? 0xF61C1939FAF8F0BEull : gears3 ? 0x8BA713A2E446A745ull : 0x3C96315B3ED8D56Dull)) return 0;
    options.native_hdr_linear = true;
    const auto translated = hlsl::TranslateToHlsl(program, options);
    const auto source =
        gears1 ? native_hdr::Gears1SceneSource(translated.hlsl, translated.float_constants_low,
                                               translated.float_constants_high)
        : judgment ? native_hdr::JudgmentSceneSource(translated.hlsl,
        translated.float_constants_low, translated.float_constants_high, alternate) : native_hdr::Psycho35SceneSource(translated.hlsl,
        translated.float_constants_low, translated.float_constants_high, gears3,
                                              REXCVAR_GET(gow3_hdr_compressed_lut));
    const auto shader = source.empty() ? 0 : GetBuiltin(gears1      ? "native_hdr_gears1_psycho35"
                                                    : alternate ? "native_hdr_judgment_alt_psycho35" : judgment ? "native_hdr_judgment_psycho35" :
        gears3 ? "native_hdr_gears3_psycho35" : "native_hdr_gears2_psycho35", source, gpu::ShaderStage::kPixel);
    native_hdr_shaders_[hash] = shader;
    REXLOG_INFO("gow2_native_hdr: {} PsychoV35 scene {:016X}: {}",
                gears1     ? "Gears 1"
                : judgment ? "Judgment" : gears3 ? "Gears 3" : "Gears 2", hash,
                shader ? "ready" : "FAILED (reference-white fallback)");
    return shader;
  }
  options.clamp_ui_output = canvas;
  options.native_hdr_linear = true;
  options.native_hdr_ui = canvas && (!ui || !ui->modulation);
  options.native_hdr_modulation = canvas && ui && ui->modulation;
  const auto translated = TranslateDxbcFor(program, options, backend_.GetShaderIL() == gpu::ShaderIL::kSpirv);
  const auto shader = translated.ok ? backend_.CreateShader(gpu::ShaderStage::kPixel,
      translated.bytecode.data(), translated.bytecode.size()) : 0;
  native_hdr_shaders_[hash] = shader;
  REXLOG_INFO("gow2_native_hdr: {} shader {:016X}: {}", canvas ? "bounded Canvas" : "extended scene", hash,
              shader ? "ready" : "FAILED (reference-white fallback)");
  return shader;
}

gpu::ShaderHandle ShaderCache::GetJudgmentFxaaPair(uint64_t hash,const uint32_t* dwords,size_t count) {
  if(hash!=0x8309620DF190ABDFull && hash!=0x16CBC2E3D5BEC0A5ull)return 0;
  if(const auto it=judgment_fxaa_pairs_.find(hash);it!=judgment_fxaa_pairs_.end())return it->second;
  const auto* profile=native_hdr::FindSceneEffect(hash);
  if(!dwords || !profile || count!=profile->words || Fnv1a64(dwords,count*4)!=profile->fingerprint)return 0;
  const auto program=ucode::Decode(dwords,count,false,DecodeOptions());
  const auto translated=hlsl::TranslateToHlsl(program,TranslateOptions(false,0,dwords,count));
  const bool high=hash==0x16CBC2E3D5BEC0A5ull;
  const auto source=native_hdr::JudgmentFxaaPairSource(translated.hlsl,high,
      translated.float_constants_low,translated.float_constants_high);
  const auto shader=source.empty()?0:GetBuiltin(high?"judgment_fxaa_pair_high":"judgment_fxaa_pair_low",source,gpu::ShaderStage::kPixel);
  judgment_fxaa_pairs_[hash]=shader;
  REXLOG_INFO("gow2_native_hdr: Judgment paired FXAA {:016X}: {}",hash,shader?"ready":"FAILED (replay fallback)");
  return shader;
}

const GuestShader* ShaderCache::FindNativeOverlay(uint64_t hash, native_hdr::OverlayMode mode) const {
  const auto variants = native_hdr_overlays_.find(hash);
  if (variants == native_hdr_overlays_.end()) return nullptr;
  const auto shader = variants->second.find(uint8_t(mode));
  return shader == variants->second.end() ? nullptr : shader->second.get();
}

const GuestShader& ShaderCache::GetNativeOverlay(uint64_t hash,const uint32_t* dwords,size_t count,
                                                native_hdr::OverlayMode mode, bool warm) {
  auto& variants=native_hdr_overlays_[hash];
  const uint8_t key=uint8_t(mode);
  if(const auto found=variants.find(key);found!=variants.end()) {
    auto& shader=*found->second;
    if(!warm && shader.state==ShaderState::kPending) {
      {
        std::lock_guard<std::mutex> lock(mutex_);
        for(auto it=warm_queue_.begin();it!=warm_queue_.end();++it)if((*it)->shader==&shader) {
          auto job=std::move(*it);warm_queue_.erase(it);job->overlay_warm=false;
          if(job->warm) job->warm=false,job->queued_at=std::chrono::steady_clock::now();
          queue_.push_front(std::move(job));wake_.notify_one();break;
        }
      }
      Promote(shader);
    }
    return shader;
  }
  auto shader=std::make_unique<GuestShader>();shader->ucode_hash=hash;shader->is_vertex=false;
  auto& result=*shader;variants[key]=std::move(shader);
  if(!dxbc_ || !dwords || !count || mode==native_hdr::OverlayMode::kNone) {
    result.state=ShaderState::kFailed;result.error="ineligible HDR UI variant";return result;
  }
  const bool filter=mode==native_hdr::OverlayMode::kFilterLinear || mode==native_hdr::OverlayMode::kFilterPremultiplied;
  if(filter) {
    const auto* profile=native_hdr::FindSceneEffect(hash);
    if(!profile || count!=profile->words || Fnv1a64(dwords,count*sizeof(uint32_t))!=profile->fingerprint) {
      result.state=ShaderState::kFailed;result.error="unverified scene filter";return result;
    }
  }
  auto job=std::make_unique<Job>();job->shader=&result;job->overlay_job=true;job->overlay_warm=warm;
  job->name="native-ui-"+std::to_string(hash)+"-"+std::to_string(key);
  job->stage=gpu::ShaderStage::kPixel;job->overlay_decode=DecodeOptions();
  job->overlay_dwords.assign(dwords,dwords+count);
  auto& options=job->overlay_options;options=TranslateOptions(false,0,dwords,count);
  options.clamp_ui_output=options.native_hdr_linear=true;
  options.native_hdr_modulation=mode==native_hdr::OverlayMode::kModulation || mode==native_hdr::OverlayMode::kModulation2x;
  options.native_hdr_ui=!options.native_hdr_modulation;
  options.native_hdr_premultiplied=mode==native_hdr::OverlayMode::kPremultiplied || mode==native_hdr::OverlayMode::kFilterPremultiplied;
  options.native_hdr_modulation_x2=mode==native_hdr::OverlayMode::kModulation2x;
  if(filter) {
    options.native_hdr_filter=true;options.clamp_ui_output=false;options.native_hdr_ui=false;
    options.native_hdr_linear=true;
  }
  result.state=ShaderState::kPending;
  job->warm=warm;
  {std::lock_guard<std::mutex> lock(mutex_);(warm?warm_queue_:queue_).push_back(std::move(job));}
  ++in_flight_;++stats_.queued;wake_.notify_one();return result;
}

gpu::ShaderHandle ShaderCache::GetNativeSceneUi(const uint32_t* dwords, size_t count) {
  if (const auto it = native_hdr_shaders_.find(native_hdr::kSceneUi); it != native_hdr_shaders_.end()) return it->second;
  const auto* profile = native_hdr::FindUi(native_hdr::kSceneUi);
  if (!dwords || count != profile->dwords ||
      Fnv1a64(dwords, count * sizeof(uint32_t)) != profile->fingerprint) return 0;
  auto options = TranslateOptions(false, 0, dwords, count);
  options.entry = "xe_scene_ui_material";
  const auto program = ucode::Decode(dwords, count, false, DecodeOptions());
  const auto source = native_hdr::SceneUiPairSource(hlsl::TranslateToHlsl(program, options).hlsl);
  if (source.empty()) return 0;
  const auto shader = GetBuiltin("native_scene_ui_pair", source, gpu::ShaderStage::kPixel);
  native_hdr_shaders_[native_hdr::kSceneUi] = shader;
  return shader;
}

void ShaderCache::NoteNoAlpha(uint64_t ucode_hash) {
  if (!noat_.insert(ucode_hash).second || !record_ucode_ || !dir_ok_) return;
  if (!noat_file_.is_open()) {
    std::error_code ec;
    std::filesystem::create_directories(dir_ / "ucode", ec);
    noat_file_.open(dir_ / "ucode" / "noat.list", std::ios::binary | std::ios::app);
  }
  if (noat_file_) {
    noat_file_.write(reinterpret_cast<const char*>(&ucode_hash), sizeof(ucode_hash));
    noat_file_.flush();
  }
}

const GuestShader& ShaderCache::GetImpl(uint64_t ucode_hash, const uint32_t* dwords, size_t dword_count,
                                        bool is_vertex, uint32_t tess_quad_segments, bool warm, bool hlsl_path) {
  ++stats_.lookups;
  auto& map = shaders_[is_vertex ? 1 : 0];
  // Quad-patch tessellation variants (notes/51 section 10) live under their own key.
  uint64_t key = (is_vertex && tess_quad_segments) ? ucode_hash ^ (0x7E55ull << 48) ^ (uint64_t(tess_quad_segments) << 40)
                 : (!is_vertex && tess_quad_segments == 1) ? ucode_hash ^ (0xA17Full << 48)  // speed study: no alpha test
                 : (!is_vertex && tess_quad_segments) ? ucode_hash ^ (0xA17Full << 48) ^ (uint64_t(tess_quad_segments) << 40)
                                                    : ucode_hash;
  if (hlsl_path) key ^= 0xD1D1ull << 32;  // GetDxilTwin: the HLSL-path twin under its own key
  auto it = map.find(key);
  if (it != map.end()) {
    // b2399o: made ahead by PrecreateNoAlpha - the first draw that asks for it writes its noat.list record
    if (it->second->noat_note && !warm && !precreating_) {
      it->second->noat_note = false;
      NoteNoAlpha(ucode_hash);
    }
    return *it->second;
  }
  // #536: also the no-alpha pixel variant (1) - the warm-up rebuilds it only from saved ucode
  if (!warm && !hlsl_path && (!tess_quad_segments || (!is_vertex && tess_quad_segments == 1))) SaveUcode(ucode_hash, is_vertex, dwords, dword_count);
  if (!warm && !is_vertex && tess_quad_segments == 1 && !precreating_) NoteNoAlpha(ucode_hash);
  auto s = std::make_unique<GuestShader>();
  s->noat_note = precreating_;
  s->ucode_hash = ucode_hash;
  s->is_vertex = is_vertex;
  s->drawn = warm;  // patch 0045: recorded in an earlier session = drawn before
  const auto t0 = std::chrono::steady_clock::now();
  // Patch 0037 (map group 1): the renderer decodes the Canary way - a two-component scalar operand of a co-issued
  // 3-operand vector op is W and Z (Canary 92ada8e, a fix), and tfetch1D reads two coordinates when its swizzle asks
  // (fbdb1f2). The defaults stay rexglue's for the disassembly checks against the SDK's corpus.
  const ucode::DecodeOptions decode_options = DecodeOptions();
  const ucode::Program program = ucode::Decode(dwords, dword_count, is_vertex, decode_options);
  Analyse(program, *s);
  const hlsl::HlslOptions options = TranslateOptions(is_vertex, tess_quad_segments, dwords, dword_count);
  // Overhaul option B (--gow2_renderer_shader_backend=dxbc): DXBC made here in well under a millisecond, so the shader
  // is ready at once - no compile queue, no disk cache (the driver compiles it with the pipeline, as for DXIL). The
  // DXBC carries the shader cache's text post-processing below natively (precise everywhere; the depth remap).
  // Notes/68 V5a: on Vulkan the same DXBC becomes SPIR-V instruction for instruction (dxbc_spirv.cpp), so both
  // back ends run one translation; a shader the converter doesn't handle goes through the HLSL path as before.
  {  // notes/80 developer diagnostic
    static const std::string dump_list = "," + REXCVAR_GET(gow2_renderer_hlsl_dump_hashes) + ",";
    static const std::string dump_dir = REXCVAR_GET(gow2_renderer_hlsl_dump_dir);
    char hex[17];
    std::snprintf(hex, sizeof(hex), "%016llX", static_cast<unsigned long long>(ucode_hash));
    if (!dump_dir.empty() && dump_list.find("," + std::string(hex) + ",") != std::string::npos) {
      const hlsl::Translation dump = hlsl::TranslateToHlsl(program, options);
      std::error_code ec;
      std::filesystem::create_directories(dump_dir, ec);
      std::ofstream(std::filesystem::path(dump_dir) / ((is_vertex ? "vs-" : "ps-") + std::string(hex) + ".hlsl"),
                    std::ios::binary) << dump.hlsl;
    }
  }
  // Developer: a hand-edited replacement of this shader's HLSL, if the override folder holds one.
  std::string override_hlsl = HlslOverride(ucode_hash, is_vertex);
  const bool pcss = !is_vertex && override_hlsl.empty() && PcssOn() && PcssShader(ucode_hash);
  if (!override_hlsl.empty() || pcss) {  // the preset's quality / radius unless the developer switches were given
    const bool ultra = REXCVAR_GET(gow2_pcss) == "ultra";
    const auto given = [](const char* name) { return rex::cvar::GetFlagSource(name) != rex::cvar::Source::kDefault; };
    const uint32_t quality = given("gow2_pcss_quality") || !PcssOn() ? uint32_t(std::max(0, REXCVAR_GET(gow2_pcss_quality)))
                                                                    : (ultra ? 3u : 2u);
    const float radius = given("gow2_pcss_radius") || !PcssOn() ? float(REXCVAR_GET(gow2_pcss_radius)) : (ultra ? 0.25f : 0.35f);
    XenosPcssSetAvailable(true, uint32_t(std::max(0, REXCVAR_GET(gow2_pcss_mode))), quality, radius);
  }
  if (!override_hlsl.empty())
    REXLOG_INFO("gow2_renderer: {}-{:016X} from the override folder ({} bytes)", is_vertex ? "vs" : "ps", ucode_hash,
                override_hlsl.size());
  const bool spirv = backend_.GetShaderIL() == gpu::ShaderIL::kSpirv;
  // 0.7.0 (Xenia Edge 5845f3437 / 1be1bd269: a draw never translates a pixel shader on its own thread): a game pixel
  // shader the draw thread has not seen is translated on a worker; until then it is pending, and its draws wait or are
  // left out by the existing rules (stand-in budget, exports wait, cosmetic draws deferred, the chapter hold). The
  // analysis above (kills, depth, colour targets, memexport, texture slots) is already set for those rules.
  if ((is_vertex ? (async_vs_ && draw_call_ && !tess_quad_segments) : async_ps_) && !warm && !precreating_ &&
      !workers_.empty() && dxbc_ && override_hlsl.empty() && !pcss &&
      !hlsl_path && (backend_.GetShaderIL() == gpu::ShaderIL::kDxil || spirv)) {
    auto job = std::make_unique<Job>();
    job->dxbc_job = true;
    job->shader = s.get();
    job->stage = is_vertex ? gpu::ShaderStage::kVertex : gpu::ShaderStage::kPixel;
    char nm[24];
    std::snprintf(nm, sizeof(nm), "%s-%016llX", is_vertex ? "vs" : "ps", static_cast<unsigned long long>(ucode_hash));
    job->name = nm;
    job->dxbc_dwords.assign(dwords, dwords + dword_count);
    job->dxbc_options = options;
    job->dxbc_decode = decode_options;
    job->dxbc_key = DxbcStoreKey(dwords, dword_count, is_vertex, decode_options, options);
    job->dxbc_tess = tess_quad_segments;
    job->dxbc_spirv = spirv;
    job->dxbc_seq = dxbc_next_seq_++;
    s->dxbc = !spirv;
    s->state = ShaderState::kPending;
    GuestShader& ref = *s;
    map.emplace(key, std::move(s));
    {
      std::lock_guard<std::mutex> lock(mutex_);
      queue_.push_back(std::move(job));
    }
    wake_.notify_one();
    ++in_flight_;
    ++stats_.queued;
    ++async_ps_queued_;
    return ref;
  }
  if (dxbc_ && override_hlsl.empty() && !pcss && !hlsl_path && (backend_.GetShaderIL() == gpu::ShaderIL::kDxil || spirv)) {
    bool spv_pending = false;  // 0.6.2: on Vulkan a store miss is converted on a background thread, not here
    dxbc_gen::DxbcTranslation dt = TranslateDxbcFor(program, options, spirv, &spv_pending,   // patch 0084: shared with the warm-up
        DxbcStoreKey(dwords, dword_count, is_vertex, decode_options, options));             // 0.6.5: the DXBC store
    NoteSlowTranslate(ucode_hash, is_vertex, MsSince(t0), dword_count, warm ? "warm" : "game", spirv ? "DXBC->SPIR-V" : "DXBC");
    stats_.translate_ms += MsSince(t0);
    ++stats_.translated;
    if (dt.ok) return AdoptDxbc(key, std::move(s), dt.bytecode, dt.meta, spv_pending, options.spirv_precise ? 1u : 0u);
    ++stats_.dxbc_fallbacks;
    REXLOG_WARN("gow2_renderer: DXBC back end: {}-{:016X} goes through the HLSL path ({})", is_vertex ? "vs" : "ps",
                ucode_hash, dt.unsupported);
  }
  GuestShader& ref = *s;
  HlslTail(ref, program, options, std::move(override_hlsl), pcss, tess_quad_segments, warm, t0, dword_count);
  map.emplace(key, std::move(s));
  return ref;
}

void ShaderCache::HlslTail(GuestShader& ref, const ucode::Program& program, const hlsl::HlslOptions& options,
                           std::string override_hlsl, bool pcss, uint32_t tess_quad_segments, bool warm,
                           std::chrono::steady_clock::time_point t0, size_t dword_count) {
  const uint64_t ucode_hash = ref.ucode_hash;
  const bool is_vertex = ref.is_vertex;
  hlsl::Translation tr = hlsl::TranslateToHlsl(program, options);
  if (!override_hlsl.empty()) tr.hlsl = std::move(override_hlsl);  // the translation's resource / constant layout stays
  if (pcss) {
    if (ApplyPcss(ucode_hash, tr.hlsl))
      REXLOG_INFO("gow2_pcss: ps-{:016X} has PCSS", ucode_hash);
    else
      REXLOG_WARN("gow2_pcss: ps-{:016X} is not the shape the PCSS patch expects - it keeps the game's filter", ucode_hash);
  }
  NoteSlowTranslate(ucode_hash, is_vertex, MsSince(t0), dword_count, warm ? "warm" : "game", "HLSL");
  stats_.translate_ms += MsSince(t0);
  ++stats_.translated;
  ref.texture_slots |= tr.texture_slots_2d | tr.texture_slots_3d | tr.texture_slots_cube;
  ref.texture_slots_2d = tr.texture_slots_2d;
  ref.texture_slots_cube = tr.texture_slots_cube;
  ref.texture_slots_3d = tr.texture_slots_3d;
  ref.float_constants = std::max<uint32_t>(tr.float_constants, 1);
  // An empty read set still uploads c0 (as before); a compacted layout keeps its own bounds.
  ref.float_constants_low = tr.float_constants_low == tr.float_constants_high ? ref.float_constants : tr.float_constants_low;
  ref.float_constants_high = tr.float_constants_low == tr.float_constants_high ? ref.float_constants : tr.float_constants_high;
  for (int i = 0; i < 4; ++i) ref.float_constants_read[i] = tr.float_constants_read[i];
  ref.float_constants_relative = tr.float_constants_relative;
  ref.memexport_stream_constants = tr.memexport_stream_constants;
  if (is_vertex) {
    // Bit-identical clip-space positions between shaders that draw the same geometry (prepass vs base pass, notes/42
    // "Depth"): mark the register file and the position output precise, so DXC keeps every operation feeding them as
    // written (no reassociation, no fused multiply-add). hlsl.cpp is unchanged; this is a text post-process.
    const auto mark = [&](const std::string& from, const std::string& to) {
      const size_t at = tr.hlsl.find(from);
      if (at == std::string::npos) return false;
      tr.hlsl.replace(at, from.size(), to);
      return true;
    };
    const bool a = mark("\n  float4 r[", "\n  precise float4 r[");
    const bool b = mark("\n  float4 xe_opos = ", "\n  precise float4 xe_opos = ");
    ref.precise_positions = a && b;
  }
  if (!is_vertex) {
    // D24FS8 targets keep guest depth * 0.5 on the host (system flag 64, the reference's full_float24_in_0_to_1
    // remap): a shader-written depth is saturated and halved, and the initial value (the host depth) doubled back.
    const std::string init = "  float4 xe_odepth = float4(xe_in.position.z, ";
    const size_t at_init = tr.hlsl.find(init);
    if (at_init != std::string::npos)
      tr.hlsl.replace(at_init, init.size(),
                      "  float4 xe_odepth = float4(((xe_sys0.x & 64u) != 0u) ? xe_in.position.z * 2.0 : "
                      "xe_in.position.z, ");
    const std::string out = "  o.depth = xe_odepth.x;\n";
    const size_t at_out = tr.hlsl.find(out);
    if (at_out != std::string::npos)
      tr.hlsl.replace(at_out, out.size(),
                      "  o.depth = ((xe_sys0.x & 64u) != 0u) ? saturate(xe_odepth.x) * 0.5 : xe_odepth.x;\n");
    ref.depth_remap_ready = !ref.writes_depth || at_out != std::string::npos;
  }
  ref.uses_textures = ref.texture_slots != 0;
  ref.simplifications = uint32_t(tr.simplifications.size());
  char stem[48];
  if (is_vertex && tess_quad_segments)
    std::snprintf(stem, sizeof(stem), "vs-tess%u-%016llX", tess_quad_segments, static_cast<unsigned long long>(ucode_hash));
  else if (tess_quad_segments)
    std::snprintf(stem, sizeof(stem), "ps-noat-%016llX", static_cast<unsigned long long>(ucode_hash));
  else
    std::snprintf(stem, sizeof(stem), "%s-%016llX", is_vertex ? "vs" : "ps", static_cast<unsigned long long>(ucode_hash));
  const gpu::ShaderStage stage = is_vertex ? gpu::ShaderStage::kVertex : gpu::ShaderStage::kPixel;
  const std::string name = FileName(stem, tr.hlsl);
  std::vector<uint8_t> bytecode;
  const auto disk_t0 = std::chrono::steady_clock::now();
  bool from_pack = false;
  const bool on_disk = LoadFromDisk(name, bytecode, &from_pack);
  stats_.disk_ms += MsSince(disk_t0);  // patch 0014
  if (on_disk) {
    ++stats_.disk_hits;
    if (from_pack) ++stats_.pack_hits;
    ref.handle = backend_.CreateShader(stage, bytecode.data(), bytecode.size());
    ref.state = ref.handle ? ShaderState::kReady : ShaderState::kFailed;
  } else if (workers_.empty()) {
    ref.state = ShaderState::kFailed;
    ref.error = "no shader compiler (dxcompiler.dll not loaded)";
  } else {
    auto job = std::make_unique<Job>();
    job->shader = &ref;
    job->name = name;
    job->hlsl = std::move(tr.hlsl);
    job->stage = stage;
    {
      // A live miss goes before the start-up warm-up backlog, so what is on screen compiles first.
      std::lock_guard<std::mutex> lock(mutex_);
      job->warm = warm;
      (warm ? warm_queue_ : queue_).push_back(std::move(job));
    }
    wake_.notify_one();
    ++in_flight_;
    ++stats_.queued;
  }
  if (ref.state == ShaderState::kFailed) {
    ++stats_.errors;
    REXLOG_WARN("gow2_renderer: SHADER-FAIL {}: {}", name, ref.error);
  }
}

gpu::ShaderHandle ShaderCache::GetBuiltin(const std::string& name, const std::string& hlsl_in, gpu::ShaderStage stage) {
  auto it = builtins_.find(name);
  if (it != builtins_.end()) return it->second;
  // The EDRAM transfer shaders wrap at the tile count in use (edram::Tiles(): 2048, or 8192 extended); the define is
  // part of the source, so the cached file's name follows it.
  const std::string hlsl = hlsl_in.find("XE_EDRAM_TILES") == std::string::npos
                               ? hlsl_in
                               : "#define XE_EDRAM_TILES " + std::to_string(::xenos::edram::Tiles()) + "u\n" + hlsl_in;
  const std::string file = FileName(std::string("builtin-") + StageProfile(stage) + "-" + name, hlsl);
  std::vector<uint8_t> bytecode;
  gpu::ShaderHandle h = 0;
  std::string messages;
  bool ok = LoadFromDisk(file, bytecode);
  if (ok) {
    ++stats_.disk_hits;
  } else if (sync_compiler_) {
    const auto t0 = std::chrono::steady_clock::now();
    ok = sync_compiler_->Compile(hlsl, stage, backend_.GetShaderIL(), bytecode, messages);
    stats_.compile_ms += MsSince(t0);
    SaveToDisk(file, bytecode, hlsl, messages, ok);
    if (ok) ++stats_.compiled;
  } else {
    messages = "no shader compiler (dxcompiler.dll not loaded)";
  }
  if (ok) h = backend_.CreateShader(stage, bytecode.data(), bytecode.size());
  if (!h) {
    ++stats_.errors;
    REXLOG_ERROR("gow2_renderer: SHADER-FAIL built-in {}: {}", name, messages.substr(0, messages.find('\n')));
  }
  builtins_.emplace(name, h);
  return h;
}

// 0.7.0 step 6: the vertex-shader interpreter (see the header).
gpu::ShaderHandle ShaderCache::VsInterpreter() {
  if (vs_interp_tried_) return vs_interp_;
  vs_interp_tried_ = true;
  const gpu::ShaderIL il = backend_.GetShaderIL();
  if (!vs_interp_on_ || !dxbc_ || (il != gpu::ShaderIL::kDxil && il != gpu::ShaderIL::kSpirv)) return 0;
  const auto t0 = std::chrono::steady_clock::now();
  // The vertex-shader translation options of this session, so each opcode does what its translation does.
  const hlsl::HlslOptions options = TranslateOptions(true, 0, nullptr, 0);
  std::vector<uint8_t> bytecode = dxbc_gen::VsInterpreterShader(options);
  const size_t dxbc_bytes = bytecode.size();
  if (il == gpu::ShaderIL::kSpirv) {  // as TranslateDxbcFor: the store, else converted, optimised and stored
    const uint64_t key = SpvKey(bytecode.data(), bytecode.size(), options.spirv_precise, g_spv_store.switches);
    dxbc_spirv::SpirvResult sv;
    sv.ok = SpvStoreGet(key, sv.words);
    if (!sv.ok) {
      sv = dxbc_spirv::ConvertDxbcToSpirv(bytecode.data(), bytecode.size(), options.spirv_precise);
      if (sv.ok) {
        OptimiseSpirv(sv.words);
        SpvStorePut(key, sv.words);
      }
    }
    if (!sv.ok) {
      REXLOG_WARN("gow2_renderer: vertex-shader interpreter: SPIR-V conversion failed ({}) - pending vertex shaders "
                  "leave their draws out, as before", sv.error);
      return 0;
    }
    bytecode.resize(sv.words.size() * 4);
    std::memcpy(bytecode.data(), sv.words.data(), bytecode.size());
  }
  vs_interp_ = backend_.CreateShader(gpu::ShaderStage::kVertex, bytecode.data(), bytecode.size());
  if (vs_interp_)
    REXLOG_INFO("gow2_renderer: vertex-shader interpreter ready (0.7.0; {} bytes of DXBC{}, {:.1f} ms)", dxbc_bytes,
                il == gpu::ShaderIL::kSpirv ? " -> " + std::to_string(bytecode.size()) + " of SPIR-V" : std::string(),
                MsSince(t0));
  else
    REXLOG_WARN("gow2_renderer: vertex-shader interpreter: CreateShader failed - pending vertex shaders leave their "
                "draws out, as before");
  return vs_interp_;
}

const ShaderCache::VsInterp* ShaderCache::VsInterpProgram(const GuestShader& s, const uint32_t* dwords,
                                                          size_t dword_count) {
  if (!s.is_vertex || !dwords || !dword_count) return nullptr;
  auto it = vs_interp_programs_.find(s.ucode_hash);
  if (it != vs_interp_programs_.end()) return it->second.get();
  const ucode::Program program = ucode::Decode(dwords, dword_count, true, DecodeOptions());
  auto p = std::make_unique<VsInterp>();
  std::string why;
  // 0.7.0: the interpreter has no per-instruction rounding marks. With the narrowed software rounding toward zero
  // (D3D12, or Vulkan without the hardware mode) a program with any marked result is left to its translation, so its
  // positions never differ from the translated shader's; the hardware mode and the "everywhere" form do match.
  const bool narrowed_rtz = vs_toward_zero_ && !vs_toward_zero_hw_ && !vs_toward_zero_all_;
  if (narrowed_rtz && ucode::MarkRoundingSensitive(program).Any()) why = "rounds toward zero (software, per result)";
  if (why.empty() && dxbc_gen::EncodeVsInterpreterProgram(program, p->words, why) &&
      p->words.size() / dxbc_gen::kVsInterpRecordDwords < (1u << 14)) {
    p->records = uint32_t(p->words.size() / dxbc_gen::kVsInterpRecordDwords);
  } else {
    if (why.empty()) why = "program too long";
    if (++vs_interp_rejected_ <= 8)
      REXLOG_INFO("gow2_renderer: vertex-shader interpreter: vs-{:016X} not interpretable ({}){}", s.ucode_hash, why,
                  vs_interp_rejected_ == 8 ? " - no more of these lines" : "");
    p.reset();
  }
  return vs_interp_programs_.emplace(s.ucode_hash, std::move(p)).first->second.get();
}

}  // namespace xenos::renderer
