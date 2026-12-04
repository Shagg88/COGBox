// Layer 2 (all four games): frame-rate probe and Kismet minimum delay (fps_probe.cpp; GitHub #405 / #413 / #414).
// ONE copy; each game's layer 3 fps_probe.cpp keeps its options (--fps_probe, --kismet_min_delay, in its own group)
// and says how its object tables are opened. Our code (MIT).
#pragma once

#include <cstdint>
#include <string>

namespace ue3 {

struct FpsProbeConfig {
  bool probe = false;                       // --fps_probe
  float min_delay = 0.0f;                   // --kismet_min_delay (0 = off)
  bool (*open_objects)() = nullptr;         // ue3::obj::Init with the game's tables / layout; true once ready
  uint32_t (*outer_offset)() = nullptr;     // UObject.Outer's offset (0 or nullptr: +40)
};

// OnPostSetup: starts the worker thread; nothing without one of the two switches.
void StartFpsProbe(const FpsProbeConfig& config);

}  // namespace ue3

// A dump of the active Kismet ops and streaming levels now (any thread; returns at once). Only with --fps_probe.
void FpsProbeDump(const char* why);

namespace ue3 {
// GitHub #556: the engine's pending map change, for a loading screen that does not end. UGameEngine::PrepareMapChange
// refuses a new map change while LevelsToLoadForPendingMapChange still holds the levels of an earlier one (it then sets
// PendingMapChangeFailureDescription and loads nothing - Judgment TU4 0x8255CA50). Returns e.g.
// "pending map change (...): 1 level(s) pending, 0 loaded [SP_01_Transition_P], failure 'Current map change still
// in progress'", or why it
// could not read it. Needs the object tables open (ue3::obj::Ready); `fallback_*` are the byte offsets in the
// GameEngine object when the two are not found as script properties (0: none).
std::string MapChangeState(uint32_t fallback_levels_offset = 0, uint32_t fallback_failure_offset = 0);
}  // namespace ue3
