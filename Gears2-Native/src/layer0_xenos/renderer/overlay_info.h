// Layer 0 (game-free): what the renderer is really doing, for the FPS bar's details line (GitHub #516, Mr. Jericho:
// "an overlay ... that tells the user ... current game resolution, graphics API in use, GPU being used, AA method").
// The renderer publishes it a few times a second (render thread); the FPS bar reads it (UI thread). Our code (MIT).
#pragma once

#include <rex/cvar.h>

#include <cstdint>
#include <mutex>
#include <string>

struct XenosOverlayInfo {
  std::string renderer;          // backend_->Describe(): "D3D12 NVIDIA GeForce RTX 4080, Shader Model 6.6" / "Vulkan 1.3 on ..."
  std::string aa;                // the upscaler's status ("DLSS DLAA 2560x1072 -> 2560x1072 ...") or "SMAA" / "no anti-aliasing"
  uint32_t scene_w = 0, scene_h = 0;   // the largest colour copy of the game's picture (the scene as drawn, at the render scale)
  uint32_t scale = 0;                  // the render scale (1-4)
  double gpu_busy = -1.0;              // our GPU work's share of wall time since the last publish, 0-1 (-1 = unknown)
  uint64_t vram_used = 0, vram_budget = 0;   // this process's video memory and the OS budget (D3D12; 0 = unknown)
};

REXCVAR_DECLARE(bool, gow2_fps_bar_details);   // ui/fps_bar.cpp: the renderer publishes only while it is on

inline std::mutex g_xenos_overlay_mutex;
inline XenosOverlayInfo g_xenos_overlay;

inline void XenosOverlaySet(const XenosOverlayInfo& info) {
  std::lock_guard<std::mutex> lock(g_xenos_overlay_mutex);
  g_xenos_overlay = info;
}
inline XenosOverlayInfo XenosOverlayGet() {
  std::lock_guard<std::mutex> lock(g_xenos_overlay_mutex);
  return g_xenos_overlay;
}
