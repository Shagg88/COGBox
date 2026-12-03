// Layer 0 (game-free), COGBox-linux: AMD FSR 3.1 on the Linux build, behind upscale::Upscaler (upscaler.h), Vulkan only.
// Windows (fsr_upscaler.cpp) loads AMD's signed amd_fidelityfx_loader_vk.dll + amd_fidelityfx_upscaler_vk.dll (SDK 2.4:
// FSR 4 / 3.1); AMD ships those for Windows only. Here the game loads libamd_fidelityfx_vk.so from its lib folder: the
// same ffx-api entry points (ffxCreateContext / ffxDestroyContext / ffxConfigure / ffxQuery / ffxDispatch), built for
// Linux from AMD's FidelityFX SDK v1.1.4 sources (MIT) with the FSR 3.1 upscaler and its Vulkan backend
// (linux/ffx_linux, from NX2navi's tools/ffx_linux and xplane-fsr3). Built with GN_HAVE_FSR_LINUX: the SDK 1.1.4 ffx-api
// headers in third_party/fidelityfx-sdk-1.1.4 at build time.
// What differs from Windows: no version list or pin (the library holds FSR 3.1 only), the 1.1.4 Vulkan backend
// description (the device fields directly, not a VkDeviceContext), dlopen, and no structured-exception guard around the
// dispatch (a fault in the driver ends the game as any other crash would). Our code (MIT).
#if defined(GN_HAVE_FSR_LINUX)

#include "xenos/renderer/upscaler.h"

#include <dlfcn.h>
#include <limits.h>
#include <unistd.h>

#include <vulkan/vulkan.h>

#include <ffx_api.h>
#include <ffx_api_types.h>
#include <ffx_upscale.h>
#include <vk/ffx_api_vk.h>

#include <rex/cvar.h>
#include "shadow_renderer_cvars.h"  // perf072: gow2_upscale_record_native
#include <rex/logging/macros.h>

#include <atomic>
#include <filesystem>
#include <format>
#include <memory>
#include <string>
#include <vector>

// The launcher looks for this description in the exe (gears_settings.cpp fsr_vulkan, natively): "AMD FSR 3.1 for Linux".
REXCVAR_DEFINE_BOOL(gow2_fsr_vulkan, false, "Gears2",
                    "AMD FSR 3.1 for Linux upscaling on the Vulkan renderer (libamd_fidelityfx_vk.so, FidelityFX SDK "
                    "1.1.4 built for Linux); false = FSR off");

namespace xenos::renderer::upscale {
namespace {

void FfxMessage(uint32_t type, const wchar_t* message) {
  std::string m;
  for (const wchar_t* p = message; p && *p; ++p) m += *p < 128 ? char(*p) : '?';
  if (type == FFX_API_MESSAGE_TYPE_ERROR) REXLOG_WARN("upscale: FSR: {}", m);
  else REXLOG_INFO("upscale: FSR: {}", m);
}

// lib/ beside the game binary (the AppImage's layout: <game>/native/lib), then the loader's own search path.
void* OpenFfxLibrary(std::string* where) {
  char exe[PATH_MAX] = {};
  const ssize_t n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
  if (n > 0) {
    const std::filesystem::path p = std::filesystem::path(std::string(exe, size_t(n))).parent_path() / "lib" / "libamd_fidelityfx_vk.so";
    if (void* h = dlopen(p.c_str(), RTLD_NOW | RTLD_LOCAL)) { *where = p.string(); return h; }
  }
  if (void* h = dlopen("libamd_fidelityfx_vk.so", RTLD_NOW | RTLD_LOCAL)) { *where = "libamd_fidelityfx_vk.so"; return h; }
  *where = dlerror() ? dlerror() : "";
  return nullptr;
}

struct ImageInfo {
  uint32_t format = 0, width = 0, height = 0, usage = 0, flags = 0;
};
uint32_t LayoutFor(bool output) {
  return uint32_t(output ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}
bool Info(gpu::Backend& backend, gpu::TextureHandle texture, ImageInfo* out) {
  return out && backend.NativeTextureVulkanInfo(texture, &out->format, &out->width, &out->height, &out->usage, &out->flags);
}
FfxApiResource Describe(const ImageInfo& info, bool output, void* image) {
  VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  ci.imageType = VK_IMAGE_TYPE_2D;
  ci.format = VkFormat(info.format);
  ci.extent = {info.width, info.height, 1};
  ci.mipLevels = 1;
  ci.arrayLayers = 1;
  ci.samples = VK_SAMPLE_COUNT_1_BIT;
  ci.usage = VkImageUsageFlags(info.usage);
  // as fsr_vulkan.cpp: without the mutable-format flag, else the colour is taken for sRGB (ours is linear)
  ci.flags = VkImageCreateFlags(info.flags) & ~VkImageCreateFlags(VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT);
  return ffxApiGetResourceVK(image, ffxApiGetImageResourceDescriptionVK(reinterpret_cast<VkImage>(image), ci, 0),
                             output ? FFX_API_RESOURCE_STATE_UNORDERED_ACCESS : FFX_API_RESOURCE_STATE_COMPUTE_READ);
}
bool Resource(gpu::Backend& backend, gpu::TextureHandle texture, bool output, FfxApiResource* out) {
  ImageInfo info;
  if (!out || !Info(backend, texture, &info)) return false;
  void* image = backend.NativeTextureVulkan(texture, LayoutFor(output));
  if (!image) return false;
  *out = Describe(info, output, image);
  return true;
}

class FsrUpscalerLinux final : public Upscaler {
 public:
  ~FsrUpscalerLinux() override {
    if (context_ && destroy_) destroy_(&context_, nullptr);
    for (Retired& r : retired_) if (destroy_) destroy_(&r.context, nullptr);   // shutdown: the GPU is idle
    context_ = nullptr;
    if (module_) dlclose(module_);
  }
  Kind kind() const override { return Kind::kFsr; }
  std::string Status() const override { return status_; }
  // As Windows (GitHub #323): padded - every dispatch uses the creation sizes, so the history is kept.
  ResizeMode Resize() const override { return ResizeMode::kPadded; }
  ResizeMode ResizeFallback() const override { return ResizeMode::kPerFrame; }

  bool Configure(gpu::Backend& backend, uint32_t render_width, uint32_t render_height, uint32_t output_width,
                 uint32_t output_height, bool hdr, bool depth_infinite, bool depth_inverted) override {
    if (failed_) return false;
    if (context_ && render_width == rw_ && render_height == rh_ && output_width == ow_ && output_height == oh_ &&
        hdr == hdr_ && depth_infinite == infinite_ && depth_inverted == inverted_)
      return true;
    if (!REXCVAR_GET(gow2_fsr_vulkan)) return Fail("--gow2_fsr_vulkan=false");
    if (!module_) {
      std::string where;
      module_ = OpenFfxLibrary(&where);
      if (!module_) return Fail("libamd_fidelityfx_vk.so not found (" + where + ")");
      create_ = reinterpret_cast<PfnFfxCreateContext>(dlsym(module_, "ffxCreateContext"));
      destroy_ = reinterpret_cast<PfnFfxDestroyContext>(dlsym(module_, "ffxDestroyContext"));
      query_ = reinterpret_cast<PfnFfxQuery>(dlsym(module_, "ffxQuery"));
      dispatch_ = reinterpret_cast<PfnFfxDispatch>(dlsym(module_, "ffxDispatch"));
      if (!create_ || !destroy_ || !query_ || !dispatch_) return Fail("libamd_fidelityfx_vk.so has no ffx-api entry points");
      REXLOG_INFO("upscale: FSR: {} loaded (AMD FidelityFX SDK 1.1.4, FSR 3.1, built for Linux)", where);
    }
    // the 1.1.4 Vulkan backend description: the device, physical device and vkGetDeviceProcAddr
    void* device = nullptr;
    void* cb = nullptr;
    void* physical = nullptr;
    void* gdpa = nullptr;
    if (!backend.BeginNativeVulkan(&device, &cb)) return Fail("the backend gives no native Vulkan access");
    const bool have = backend.NativeVulkanDevice(&physical, &gdpa);
    backend.EndNativeVulkan();   // only the device is needed here
    if (!have || !device || !physical || !gdpa) return Fail("the Vulkan backend gives no native device");
    ffxCreateBackendVKDesc be{};
    be.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_VK;
    be.vkDevice = static_cast<VkDevice>(device);
    be.vkPhysicalDevice = static_cast<VkPhysicalDevice>(physical);
    be.vkDeviceProcAddr = reinterpret_cast<PFN_vkGetDeviceProcAddr>(gdpa);
    if (context_) {
      // as Windows (0.2.0, #6): a context may only go once the GPU has finished with it - destroyed 8 frames later
      retired_.push_back({context_, 8});
      context_ = nullptr;
    }
    ffxCreateContextDescUpscale c{};
    c.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
    c.header.pNext = &be.header;
    c.flags = (hdr ? (FFX_UPSCALE_ENABLE_HIGH_DYNAMIC_RANGE | FFX_UPSCALE_ENABLE_AUTO_EXPOSURE) : 0u) |
              (depth_infinite ? FFX_UPSCALE_ENABLE_DEPTH_INFINITE : 0u) |
              (depth_inverted ? FFX_UPSCALE_ENABLE_DEPTH_INVERTED : 0u);
    c.maxRenderSize = {render_width, render_height};
    c.maxUpscaleSize = {output_width, output_height};
    c.fpMessage = &FfxMessage;
    const ffxReturnCode_t r = create_(&context_, &c.header, nullptr);
    if (r != FFX_API_RETURN_OK || !context_) return Fail(std::format("context creation failed ({})", uint32_t(r)));
    rw_ = render_width, rh_ = render_height, ow_ = output_width, oh_ = output_height, hdr_ = hdr, infinite_ = depth_infinite;
    inverted_ = depth_inverted;
    std::string version = "3.1";
    ffxQueryGetProviderVersion v{};
    v.header.type = FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION;
    if (query_(&context_, &v.header) == FFX_API_RETURN_OK && v.versionName) version = v.versionName;
    status_ = std::format("FSR {} {} {}x{} -> {}x{}{}", version, output_width == render_width ? "native AA" : "upscale",
                          render_width, render_height, output_width, output_height, hdr ? " HDR" : "");
    REXLOG_INFO("upscale: {} - Vulkan, libamd_fidelityfx_vk.so (Linux)", status_);
    return true;
  }

  bool Evaluate(gpu::Backend& backend, const FrameInputs& in) override {
    for (size_t i = 0; i < retired_.size();) {
      if (--retired_[i].frames_left <= 0) {
        destroy_(&retired_[i].context, nullptr);
        retired_.erase(retired_.begin() + ptrdiff_t(i));
      } else ++i;
    }
    if (!context_ || failed_) return false;
    ffxDispatchDescUpscale d{};
    d.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
    d.jitterOffset = {in.jitter.x, in.jitter.y};   // render pixels, as on Windows
    d.motionVectorScale = {1.0f, 1.0f};            // our motion is in render pixels already
    d.renderSize = {in.render_width, in.render_height};
    d.upscaleSize = {in.output_width, in.output_height};
    d.enableSharpening = in.sharpness > 0.0f;
    d.sharpness = in.sharpness;
    d.frameTimeDelta = in.frame_ms;
    d.preExposure = in.pre_exposure > 0.0f ? in.pre_exposure : 1.0f;
    d.reset = in.reset;
    d.cameraNear = in.camera_near;
    d.cameraFar = in.camera_far;
    d.cameraFovAngleVertical = in.vertical_fov;
    d.viewSpaceToMetersFactor = 0.01f;   // Unreal units are centimetres
    d.flags = 0;
    static const bool record_native = REXCVAR_GET(gow2_upscale_record_native);
    if (record_native && !deferred_failed_->load(std::memory_order_relaxed)) {
      // perf072 (as Windows): recorded in order on the Vulkan recording thread
      const gpu::TextureHandle tex[4] = {in.color, in.depth, in.motion, in.output};
      ImageInfo info[4];
      bool have = true;
      for (int i = 0; i < 4 && have; ++i) have = Info(backend, tex[i], &info[i]);
      const uint32_t layouts[4] = {LayoutFor(false), LayoutFor(false), LayoutFor(false), LayoutFor(true)};
      if (have && backend.RecordNativeVulkan(tex, layouts, 4,
                                             [d, dispatch = dispatch_, context = context_, failed = deferred_failed_,
                                              i0 = info[0], i1 = info[1], i2 = info[2], i3 = info[3]](
                                                 void* cmd, void* const* img) mutable {
                                               d.commandList = cmd;
                                               d.color = Describe(i0, false, img[0]);
                                               d.depth = Describe(i1, false, img[1]);
                                               d.motionVectors = Describe(i2, false, img[2]);
                                               d.output = Describe(i3, true, img[3]);
                                               const ffxReturnCode_t res = dispatch(&context, &d.header);
                                               if (res != FFX_API_RETURN_OK && !failed->exchange(true))
                                                 REXLOG_WARN("upscale: FSR dispatch failed ({}); the next frames wait as before",
                                                             uint32_t(res));
                                             })) {
        if (!first_logged_) {
          first_logged_ = true;
          REXLOG_INFO("upscale: FSR: first frame recorded ({}; on the Vulkan recording thread)", status_);
        }
        return true;
      }
    }
    void* dev = nullptr;
    void* cmd = nullptr;
    if (!backend.BeginNativeVulkan(&dev, &cmd)) return false;
    FfxApiResource color{}, depth{}, motion{}, output{};
    bool ok = Resource(backend, in.color, false, &color) && Resource(backend, in.depth, false, &depth) &&
              Resource(backend, in.motion, false, &motion) && Resource(backend, in.output, true, &output);
    if (ok) {
      d.commandList = cmd;
      d.color = color;
      d.depth = depth;
      d.motionVectors = motion;
      d.output = output;
      const ffxReturnCode_t r = dispatch_(&context_, &d.header);
      if (r != FFX_API_RETURN_OK && !eval_error_logged_) {
        eval_error_logged_ = true;
        REXLOG_WARN("upscale: FSR dispatch failed ({})", uint32_t(r));
      }
      ok = r == FFX_API_RETURN_OK;
    }
    backend.EndNativeVulkan();   // the SDK changed our bound pipeline / sets; on the failure path too
    if (ok && !first_logged_) {
      first_logged_ = true;
      REXLOG_INFO("upscale: FSR: first frame upscaled ({})", status_);
    }
    return ok;
  }

 private:
  bool Fail(const std::string& why) {
    failed_ = true;
    status_ = "FSR off: " + why;
    REXLOG_WARN("upscale: {}", status_);
    return false;
  }

  void* module_ = nullptr;
  PfnFfxCreateContext create_ = nullptr;
  PfnFfxDestroyContext destroy_ = nullptr;
  PfnFfxQuery query_ = nullptr;
  PfnFfxDispatch dispatch_ = nullptr;
  struct Retired { ffxContext context; int frames_left; };
  std::vector<Retired> retired_;
  ffxContext context_ = nullptr;
  bool failed_ = false, hdr_ = false, infinite_ = false, inverted_ = false, eval_error_logged_ = false, first_logged_ = false;
  std::shared_ptr<std::atomic<bool>> deferred_failed_ = std::make_shared<std::atomic<bool>>(false);
  uint32_t rw_ = 0, rh_ = 0, ow_ = 0, oh_ = 0;
  std::string status_ = "FSR not started";
};

}  // namespace

std::unique_ptr<Upscaler> CreateFsrUpscaler() { return std::make_unique<FsrUpscalerLinux>(); }

}  // namespace xenos::renderer::upscale

#endif  // GN_HAVE_FSR_LINUX
