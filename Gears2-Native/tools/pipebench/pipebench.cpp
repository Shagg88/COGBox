// gn_pipebench (patch 0059, MIT): how long the graphics driver takes to build a pipeline from our DXBC shaders, for
// several translator variants, on this PC's GPU. No game runs: it reads recorded guest shaders (<shader cache>\ucode,
// game-derived, local only), translates each one per variant with a unique salt (one dead instruction, so the driver's
// own shader cache cannot answer), builds one pipeline per VS/PS pair on one thread and times CreateGraphicsPipelineState.
// Usage: gn_pipebench <ucode dir> <out.csv> [pairs = 150] [reuse]
// 0.6.1 (Vulkan first-run cost): gn_pipebench <ucode dir> <out.csv> <pairs> vulkan [dump dir] [replace dir] - the same
// pairs through the Vulkan back end: each DXBC shader converted to SPIR-V (dxbc_spirv, as the game does) and the
// driver's vkCreateGraphicsPipelines timed. "bytes" is then the SPIR-V size. With a dump dir every module is written
// as <pair>-<variant>-<vs|ps>.spv; with a replace dir a file of that name there (e.g. the dump after spirv-opt) is
// used in place of the converter's output, so the driver's time for a smaller module can be measured.
#include <xenos/dxbc_gen.h>
#include <xenos/dxbc_spirv.h>
#include <xenos/hlsl.h>
#include <xenos/renderer/gpu.h>
#include <xenos/renderer/shader_cache.h>
#include <xenos/ucode.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace xenos;
namespace gpu = xenos::renderer::gpu;

struct Variant {
  const char* name;
  bool slim, canary_minmax;  // patch 0060: slim = direct operands + loop only if needed + slim prologue
};

static std::vector<uint32_t> ReadUcode(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  std::vector<char> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  std::vector<uint32_t> d(b.size() / 4);
  if (!d.empty()) std::memcpy(d.data(), b.data(), d.size() * 4);
  return d;
}

int main(int argc, char** argv) {
  if (argc < 3) {
    std::printf("usage: gn_pipebench <ucode dir> <out.csv> [pairs]\n");
    return 2;
  }
  const fs::path dir = argv[1];
  const uint32_t want = argc > 3 ? uint32_t(std::stoul(argv[3])) : 150u;
  std::vector<fs::path> vss, pss;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(dir, ec)) {
    const std::string n = e.path().filename().string();
    if (n.size() != 25 || n.substr(19) != ".ucode") continue;
    (n[0] == 'v' ? vss : pss).push_back(e.path());
  }
  std::sort(vss.begin(), vss.end());
  std::sort(pss.begin(), pss.end());
  std::printf("pipebench: %zu vertex and %zu pixel shaders in %s\n", vss.size(), pss.size(), dir.string().c_str());
  if (vss.empty() || pss.empty()) return 3;

  const bool vulkan_opt = argc > 4 && std::string(argv[4]) == "vulkan-opt";  // through the optimiser the game uses
  // 0.6.2: "vulkan-gpl" = through graphics pipeline libraries (BackendOptions::vk_pipeline_libraries); after each
  // pair's first pipeline, four more of the same two shaders with other state are timed (links only, if it works).
  const bool vulkan_gpl = argc > 4 && std::string(argv[4]) == "vulkan-gpl";
  const bool vulkan_more = argc > 4 && std::string(argv[4]) == "vulkan-more";  // the same five pipelines, built whole
  const bool vulkan = vulkan_opt || vulkan_gpl || vulkan_more || (argc > 4 && std::string(argv[4]) == "vulkan");
  std::vector<double> more_ms;
  uint64_t opt_ok = 0, opt_no = 0;
  const fs::path spv_dump = vulkan && argc > 5 ? fs::path(argv[5]) : fs::path();
  const fs::path spv_replace = vulkan && argc > 6 ? fs::path(argv[6]) : fs::path();
  if (!spv_dump.empty()) fs::create_directories(spv_dump, ec);
  auto backend = vulkan ? gpu::CreateVulkanBackend() : gpu::CreateD3D12Backend();
  gpu::BackendOptions bo;
  bo.upload_ring_mb = 16;
  bo.guest_memory_bytes = 16ull << 20;
  bo.vk_pipeline_libraries = vulkan_gpl;
  std::string err;
  if (!backend || !backend->Init(bo, err)) {
    std::printf("pipebench: %s init failed: %s\n", vulkan ? "Vulkan" : "D3D12", err.c_str());
    return 4;
  }
  std::printf("pipebench: %s\n", backend->Describe().c_str());

  // Patch 0065: "reuse" mode - does the driver reuse its shader work across pipelines that share the same VS / PS?
  // Per pair (unique salts; two fresh VS/PS pairs a, b): A = (VSa, PSa) opaque, cold; B = (VSa, PSa) blended and
  // C = (VSa, PSa) two targets / other depth state - the same shaders; D = (VSb, PSa): PSa already through the driver,
  // VSb new; E = (VSa, PSb): VSa known, PSb new; F = (VSb, PSb): both stages known, only as parts of other pipelines.
  // B, C ~ 0 = the cost is per shader pair, not per state. F ~ 0 = the driver keeps each STAGE (so a pixel shader built
  // once with any vertex shader is cheap with every other one - what building at shader-load time needs).
  if (argc > 4 && std::string(argv[4]) == "reuse") {
    ucode::DecodeOptions rdop;
    rdop.canary_scalar_operand_z = true;
    rdop.canary_tfetch1d_two_components = true;
    uint32_t salt = uint32_t(std::chrono::system_clock::now().time_since_epoch().count()) | 1u;
    constexpr int kR = 6;
    const char* labels[kR] = {"A cold opaque", "B same shaders, blended", "C same shaders, 2 targets",
                              "D PS known, VS new", "E VS known, PS new", "F both known separately"};
    std::vector<double> ms[kR];
    std::ofstream rcsv(argv[2]);
    rcsv << "pair,vs,ps,bytes,a_ms,b_ms,c_ms,d_ms,e_ms,f_ms\n";
    const uint32_t rpairs = std::min<uint32_t>(want, uint32_t(pss.size()));
    for (uint32_t i = 0; i < rpairs; ++i) {
      const fs::path& pp = pss[size_t(i) * pss.size() / rpairs];
      const fs::path& vp = vss[i % vss.size()];
      const std::vector<uint32_t> vd = ReadUcode(vp), pd = ReadUcode(pp);
      const ucode::Program vprog = ucode::Decode(vd.data(), vd.size(), true, rdop);
      const ucode::Program pprog = ucode::Decode(pd.data(), pd.size(), false, rdop);
      auto make = [&](gpu::ShaderHandle& vs, gpu::ShaderHandle& ps, size_t& bytes) {
        hlsl::HlslOptions o;
        o.tex_sign_by_swizzle = o.canary_r21 = o.compact_float_constants = o.vertex_index_clamp = true;
        o.dxbc_loop_only_if_needed = o.dxbc_direct_operands = o.dxbc_slim_prologue = true;  // the default (0060)
        o.dxbc_salt = salt++;
        const auto vt = dxbc_gen::TranslateToDxbc(vprog, o);
        o.dxbc_salt = salt++;
        const auto pt = dxbc_gen::TranslateToDxbc(pprog, o);
        if (!vt.ok || !pt.ok) return false;
        vs = backend->CreateShader(gpu::ShaderStage::kVertex, vt.bytecode.data(), vt.bytecode.size());
        ps = backend->CreateShader(gpu::ShaderStage::kPixel, pt.bytecode.data(), pt.bytecode.size());
        bytes = vt.bytecode.size() + pt.bytecode.size();
        return true;
      };
      auto state = [](int which, gpu::ShaderHandle vs, gpu::ShaderHandle ps) {
        gpu::GraphicsPipelineDesc d;
        d.vs = vs;
        d.ps = ps;
        d.topology = gpu::Topology::kTriangleList;
        d.depth_format = gpu::Format::kD24UnormS8;
        if (which == 0) {  // opaque scene geometry
          d.cull = gpu::CullMode::kBack;
          d.depth_enable = d.depth_write = true;
          d.depth_func = gpu::CompareFunc::kLess;
          d.color_count = 1;
          d.color_formats[0] = gpu::Format::kR8G8B8A8Unorm;
          d.color_write_masks[0] = 0xF;
        } else if (which == 1) {  // alpha blended, depth test only, float target
          d.depth_enable = true;
          d.depth_func = gpu::CompareFunc::kLessEqual;
          d.color_count = 1;
          d.color_formats[0] = gpu::Format::kR16G16B16A16Float;
          d.color_write_masks[0] = 0xF;
          d.color_blend[0].enable = true;
          d.color_blend[0].src = gpu::BlendFactor::kSrcAlpha;
          d.color_blend[0].dst = gpu::BlendFactor::kInvSrcAlpha;
        } else {  // two targets, other depth state and write masks
          d.cull = gpu::CullMode::kFront;
          d.depth_enable = true;
          d.depth_func = gpu::CompareFunc::kEqual;
          d.color_count = 2;
          d.color_formats[0] = gpu::Format::kR8G8B8A8Unorm;
          d.color_formats[1] = gpu::Format::kR16G16B16A16Float;
          d.color_write_masks[0] = 0x7;
          d.color_write_masks[1] = 0xF;
        }
        return d;
      };
      auto timed = [&](const gpu::GraphicsPipelineDesc& d) {
        const auto t0 = std::chrono::steady_clock::now();
        const gpu::PipelineHandle h = backend->GetGraphicsPipeline(d, false, nullptr);
        const double t = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        return h ? t : -1.0;
      };
      gpu::ShaderHandle vs = 0, ps = 0, vs2 = 0, ps2 = 0;
      size_t bytes = 0, bytes2 = 0;
      if (!make(vs, ps, bytes) || !make(vs2, ps2, bytes2)) continue;
      const double t[kR] = {timed(state(0, vs, ps)),  timed(state(1, vs, ps)),   timed(state(2, vs, ps)),
                            timed(state(0, vs2, ps)), timed(state(0, vs, ps2)),  timed(state(0, vs2, ps2))};
      rcsv << i << ',' << vp.filename().string() << ',' << pp.filename().string() << ',' << bytes;
      bool all = true;
      for (int k = 0; k < kR; ++k) {
        rcsv << ',' << t[k];
        all = all && t[k] >= 0;
      }
      rcsv << '\n';
      if (all)
        for (int k = 0; k < kR; ++k) ms[k].push_back(t[k]);
      if ((i + 1) % 25 == 0) std::printf("pipebench reuse: %u / %u pairs\n", i + 1, rpairs);
    }
    for (int k = 0; k < kR; ++k) {
      std::vector<double>& v = ms[k];
      std::sort(v.begin(), v.end());
      double sum = 0;
      for (double x : v) sum += x;
      const size_t n = v.size();
      std::printf("pipebench REUSE %-26s pairs %zu | ms each: mean %.1f median %.1f p90 %.1f max %.1f\n", labels[k], n,
                  n ? sum / double(n) : 0.0, n ? v[n / 2] : 0.0, n ? v[std::min(n - 1, n * 9 / 10)] : 0.0,
                  n ? v.back() : 0.0);
    }
    return 0;
  }

  // 0.7.0 "threads" mode (TODO doc: shaders stuck behind a large one; Unreal forum: NVIDIA's driver serialises PSO
  // creation on a heap lock, 4 threads as fast as 95): gn_pipebench <ucode dir> <out.csv> <pairs> threads [1,2,4,8,12]
  // For each worker count, a new backend whose own pipeline workers (as in the game, pipeline_threads = N) build the same
  // pairs - the games' variant (slim + canary), freshly salted so the driver's cache cannot answer - queued largest
  // first. Reported: the time until all are ready, the driver's time per pipeline (in the workers), and how many builds
  // really ran at once (driver time / wall time). If the driver serialises them, the time per pipeline climbs with N.
  if (argc > 4 && std::string(argv[4]) == "threads") {
    std::vector<uint32_t> counts;
    {
      std::string list = argc > 5 ? argv[5] : "1,2,4,8,12";
      size_t at = 0;
      while (at < list.size()) {
        const size_t c = list.find(',', at);
        counts.push_back(uint32_t(std::stoul(list.substr(at, c == std::string::npos ? std::string::npos : c - at))));
        if (c == std::string::npos) break;
        at = c + 1;
      }
    }
    backend.reset();
    ucode::DecodeOptions tdop;
    tdop.canary_scalar_operand_z = true;
    tdop.canary_tfetch1d_two_components = true;
    const uint32_t tpairs = std::min<uint32_t>(want, uint32_t(pss.size()));
    std::vector<ucode::Program> vprogs, pprogs;
    for (uint32_t i = 0; i < tpairs; ++i) {
      const std::vector<uint32_t> vd = ReadUcode(vss[i % vss.size()]), pd = ReadUcode(pss[size_t(i) * pss.size() / tpairs]);
      vprogs.push_back(ucode::Decode(vd.data(), vd.size(), true, tdop));
      pprogs.push_back(ucode::Decode(pd.data(), pd.size(), false, tdop));
    }
    std::ofstream tcsv(argv[2]);
    tcsv << "threads,pairs,ready_ms,driver_ms_mean,driver_ms_max,parallel,bytes_kb_mean,failed\n";
    uint32_t salt = uint32_t(std::chrono::system_clock::now().time_since_epoch().count()) | 1u;
    // (review) a throwaway first round: the driver's one-time start-up (first device, its compiler) is not charged to
    // whichever count comes first. Give the counts in mixed order (e.g. 4,12,1,8,2) to rule out drift as well.
    counts.insert(counts.begin(), 0u);   // 0 = the warm-up round (4 workers, its numbers not kept)
    for (uint32_t n_in : counts) {
      const bool warmup = n_in == 0;
      const uint32_t n = warmup ? 4u : n_in;
      auto be = gpu::CreateD3D12Backend();
      gpu::BackendOptions tbo;
      tbo.upload_ring_mb = 16;
      tbo.guest_memory_bytes = 16ull << 20;
      tbo.pipeline_threads = int(n);
      tbo.pipeline_thread_priority = 0;   // normal priority, as a pipeline a draw waits for
      std::string terr;
      if (!be || !be->Init(tbo, terr)) {
        std::printf("pipebench: D3D12 init failed: %s\n", terr.c_str());
        return 4;
      }
      struct Item { gpu::GraphicsPipelineDesc d; size_t bytes; };
      std::vector<Item> items;
      for (uint32_t i = 0; i < tpairs; ++i) {
        hlsl::HlslOptions o;
        o.tex_sign_by_swizzle = o.canary_r21 = o.compact_float_constants = o.vertex_index_clamp = true;
        o.dxbc_loop_only_if_needed = o.dxbc_direct_operands = o.dxbc_slim_prologue = true;
        o.dxbc_canary_minmax = true;
        o.dxbc_salt = salt++;
        auto vt = dxbc_gen::TranslateToDxbc(vprogs[i], o);
        o.dxbc_salt = salt++;
        auto pt = dxbc_gen::TranslateToDxbc(pprogs[i], o);
        if (!vt.ok || !pt.ok) continue;
        Item it;
        it.d.vs = be->CreateShader(gpu::ShaderStage::kVertex, vt.bytecode.data(), vt.bytecode.size());
        it.d.ps = be->CreateShader(gpu::ShaderStage::kPixel, pt.bytecode.data(), pt.bytecode.size());
        it.d.topology = gpu::Topology::kTriangleList;
        it.d.depth_enable = it.d.depth_write = true;
        it.d.depth_func = gpu::CompareFunc::kLess;
        it.d.depth_format = gpu::Format::kD24UnormS8;
        it.d.color_count = 1;
        it.d.color_formats[0] = gpu::Format::kR8G8B8A8Unorm;
        it.d.color_write_masks[0] = 0xF;
        it.bytes = vt.bytecode.size() + pt.bytecode.size();
        items.push_back(it);
      }
      std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.bytes > b.bytes; });   // largest first
      double kb = 0;
      for (const Item& it : items) kb += double(it.bytes) / 1024.0;
      const auto t0 = std::chrono::steady_clock::now();
      for (Item& it : items) {
        bool pending = false;
        (void)be->GetGraphicsPipeline(it.d, true, &pending);
      }
      uint32_t failed = 0;
      for (Item& it : items) {
        if (!be->WaitGraphicsPipeline(it.d, 600000.0)) ++failed;
      }
      const double wall = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
      be->SavePipelinesNow();   // refreshes the worker counters
      const gpu::BackendStats& st = be->Stats();
      const double built = double(std::max<uint64_t>(st.pipelines_built_async, 1));
      const double mean = st.pipeline_async_ms / built;
      if (warmup) { std::printf("pipebench: warm-up round done (%.1f s, not kept)\n", wall / 1000.0); continue; }
      std::printf("pipebench THREADS %2u: %zu pipelines ready in %.1f s | driver %.1f ms each on average (longest %.1f ms), "
                  "%.1f KB bytecode each | builds really at once %.2f | not ready %u\n",
                  n, items.size(), wall / 1000.0, mean, st.pipeline_async_max_ms, items.empty() ? 0.0 : kb / double(items.size()),
                  wall > 0 ? st.pipeline_async_ms / wall : 0.0, failed);
      tcsv << n << ',' << items.size() << ',' << wall << ',' << mean << ',' << st.pipeline_async_max_ms << ','
           << (wall > 0 ? st.pipeline_async_ms / wall : 0.0) << ',' << (items.empty() ? 0.0 : kb / double(items.size())) << ','
           << failed << '\n';
      tcsv.flush();
    }
    return 0;
  }

  const Variant variants[] = {{"base", false, false}, {"slim", true, false}, {"canary", false, true}, {"slim+canary", true, true}};
  constexpr size_t kV = sizeof(variants) / sizeof(variants[0]);
  ucode::DecodeOptions dop;
  dop.canary_scalar_operand_z = true;
  dop.canary_tfetch1d_two_components = true;
  const uint32_t salt0 = uint32_t(std::chrono::system_clock::now().time_since_epoch().count()) | 1u;
  struct Row {
    uint32_t pair, variant;
    std::string vs, ps;
    size_t bytes, instr;
    double ms;
    bool ok;
  };
  std::vector<Row> rows;
  const uint32_t pairs = std::min<uint32_t>(want, uint32_t(pss.size()));
  for (uint32_t i = 0; i < pairs; ++i) {
    const fs::path& pp = pss[size_t(i) * pss.size() / pairs];  // spread over the whole set
    const fs::path& vp = vss[i % vss.size()];
    const std::vector<uint32_t> vd = ReadUcode(vp), pd = ReadUcode(pp);
    const ucode::Program vprog = ucode::Decode(vd.data(), vd.size(), true, dop);
    const ucode::Program pprog = ucode::Decode(pd.data(), pd.size(), false, dop);
    for (uint32_t v = 0; v < kV; ++v) {  // interleaved: drift over the run hits every variant alike
      hlsl::HlslOptions o;
      o.tex_sign_by_swizzle = true;
      o.canary_r21 = true;
      o.compact_float_constants = true;
      o.vertex_index_clamp = true;
      o.dxbc_loop_only_if_needed = o.dxbc_direct_operands = o.dxbc_slim_prologue = variants[v].slim;
      o.dxbc_canary_minmax = variants[v].canary_minmax;
      o.dxbc_salt = salt0 + (i * kV + v) * 2u;
      auto vt = dxbc_gen::TranslateToDxbc(vprog, o);
      o.dxbc_salt += 1u;
      auto pt = dxbc_gen::TranslateToDxbc(pprog, o);
      if (vulkan) {  // as ShaderCache's TranslateDxbcFor: the SPIR-V words take the bytecode's place
        int stage = 0;
        for (auto* t : {&vt, &pt}) {
          const char* tag = stage++ ? "ps" : "vs";
          if (!t->ok) continue;
          dxbc_spirv::SpirvResult sv = dxbc_spirv::ConvertDxbcToSpirv(t->bytecode.data(), t->bytecode.size(), true);
          if (!sv.ok) {
            t->ok = false;
            continue;
          }
          if (vulkan_opt) (xenos::renderer::ShaderCache::OptimiseSpirvModule(sv.words) ? opt_ok : opt_no)++;
          const std::string name = std::to_string(i) + "-" + variants[v].name + "-" + tag + ".spv";
          if (!spv_dump.empty()) {
            std::ofstream f(spv_dump / name, std::ios::binary);
            f.write(reinterpret_cast<const char*>(sv.words.data()), std::streamsize(sv.words.size() * 4));
          }
          if (!spv_replace.empty()) {
            std::ifstream f(spv_replace / name, std::ios::binary);
            std::vector<char> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
            if (b.size() >= 20 && b.size() % 4 == 0) {
              sv.words.resize(b.size() / 4);
              std::memcpy(sv.words.data(), b.data(), b.size());
            }
          }
          t->bytecode.resize(sv.words.size() * 4);
          std::memcpy(t->bytecode.data(), sv.words.data(), t->bytecode.size());
        }
      }
      Row r{i, v, vp.filename().string(), pp.filename().string(), vt.bytecode.size() + pt.bytecode.size(), 0, 0.0, false};
      if (!vt.ok || !pt.ok) {
        rows.push_back(r);
        continue;
      }
      gpu::GraphicsPipelineDesc d;
      d.vs = backend->CreateShader(gpu::ShaderStage::kVertex, vt.bytecode.data(), vt.bytecode.size());
      d.ps = backend->CreateShader(gpu::ShaderStage::kPixel, pt.bytecode.data(), pt.bytecode.size());
      d.topology = gpu::Topology::kTriangleList;
      d.depth_enable = d.depth_write = true;
      d.depth_func = gpu::CompareFunc::kLess;
      d.depth_format = gpu::Format::kD24UnormS8;
      d.color_count = 1;
      d.color_formats[0] = gpu::Format::kR8G8B8A8Unorm;
      d.color_write_masks[0] = 0xF;
      const auto t0 = std::chrono::steady_clock::now();
      const gpu::PipelineHandle h = backend->GetGraphicsPipeline(d, false, nullptr);
      r.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
      r.ok = h != 0;
      rows.push_back(r);
      if ((vulkan_gpl || vulkan_more) && h) {  // the same shaders, other state: what a game's further combinations cost
        for (int k = 0; k < 4; ++k) {
          gpu::GraphicsPipelineDesc e = d;
          if (k == 0) e.depth_func = gpu::CompareFunc::kLessEqual, e.depth_write = false;
          if (k == 1) e.cull = gpu::CullMode::kBack;
          if (k == 2) e.color_blend[0].enable = true, e.color_blend[0].src = gpu::BlendFactor::kSrcAlpha, e.color_blend[0].dst = gpu::BlendFactor::kInvSrcAlpha;
          if (k == 3) e.depth_enable = false, e.depth_write = false, e.color_formats[0] = gpu::Format::kR16G16B16A16Float;
          const auto t1 = std::chrono::steady_clock::now();
          const gpu::PipelineHandle h2 = backend->GetGraphicsPipeline(e, false, nullptr);
          if (h2) more_ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count());
        }
      }
    }
    if ((i + 1) % 25 == 0) std::printf("pipebench: %u / %u pairs\n", i + 1, pairs);
  }
  if (vulkan_opt) std::printf("pipebench: SPIR-V optimiser: %llu modules optimised, %llu left as converted\n", (unsigned long long)opt_ok, (unsigned long long)opt_no);
  if (!more_ms.empty()) {
    std::sort(more_ms.begin(), more_ms.end());
    double sum = 0;
    for (double x : more_ms) sum += x;
    const size_t n = more_ms.size();
    std::printf("pipebench RESULT further state combinations of the same shaders (%s): %zu pipelines | ms each: mean %.2f "
                "median %.2f p90 %.2f max %.2f | %.1f s in all\n",
                vulkan_gpl ? "pipeline libraries asked for - see the report line below" : "built whole", n, sum / double(n), more_ms[n / 2],
                more_ms[std::min(n - 1, n * 9 / 10)], more_ms.back(), sum / 1000.0);
  }
  if (vulkan) std::printf("pipebench: %s\n", backend->PipelineLibraryReport().c_str());
  std::ofstream csv(argv[2]);
  csv << "pair,variant,vs,ps,bytes,ms,ok\n";
  for (const Row& r : rows)
    csv << r.pair << ',' << variants[r.variant].name << ',' << r.vs << ',' << r.ps << ',' << r.bytes << ',' << r.ms << ','
        << (r.ok ? 1 : 0) << '\n';
  for (uint32_t v = 0; v < kV; ++v) {
    std::vector<double> ms;
    double kb = 0;
    uint32_t failed = 0;
    for (const Row& r : rows)
      if (r.variant == v) {
        if (r.ok) {
          ms.push_back(r.ms);
          kb += double(r.bytes) / 1024.0;
        } else {
          ++failed;
        }
      }
    std::sort(ms.begin(), ms.end());
    double sum = 0;
    for (double x : ms) sum += x;
    const size_t n = ms.size();
    std::printf("pipebench RESULT %-11s pipelines %zu failed %u | ms each: mean %.1f median %.1f p90 %.1f max %.1f | "
                "%.1f KB bytecode each | %.1f s in all\n",
                variants[v].name, n, failed, n ? sum / double(n) : 0.0, n ? ms[n / 2] : 0.0,
                n ? ms[std::min(n - 1, n * 9 / 10)] : 0.0, n ? ms.back() : 0.0, n ? kb / double(n) : 0.0, sum / 1000.0);
  }
  return 0;
}
