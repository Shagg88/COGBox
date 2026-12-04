// Layer 3 (Gears of War 1): explosions without the camera shake (the Gears 2 option of GitHub #546, for Gears 1; 0.7.3
// parity). Our code (MIT).
//
// From the player's own decompiled WarfareGame: an explosion's shake goes through the static
// WarCamMod_ScreenShake.PlayWorldCameraShake(Shake, ShakeInstigator, Epicenter, InnerRadius, OuterRadius) (274 bytes),
// which scales the shake by distance for each local player and calls PC.PlayCameraShake. Its first statement is
//   0000 if !(ShakeInstigator != None) goto 010F      (010F = the return at the end)
// With --gow1_no_explosion_shake that test becomes a plain jump to its own target (07 -> 06, one byte in place, the
// target untouched - as Gears 2's explosion_shake.cpp), so no world shake is played. Shakes played directly
// (PlayCameraShake: roadie run into cover, Kismet's scripted shakes, the active-reload flash) don't go through it and
// are left as they are. Nothing is changed when the function is not exactly this shape.

#include <chrono>
#include <thread>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/kernel/xam/net/ue3_script.h>

REXCVAR_DEFINE_BOOL(gow1_no_explosion_shake, false, "Gears 1",
                    "Explosions no longer shake the camera (WarCamMod_ScreenShake.PlayWorldCameraShake; the Gears 2 option "
                    "of GitHub #546)");

namespace {

constexpr uint8_t kJump = 0x06, kJumpIfNot = 0x07, kEnd = 0x53;
constexpr uint32_t kSize = 274, kEndOfBody = 0x10F;

bool AcceptWorldShake(const uint8_t* c, uint32_t n) {
  return n == kSize && c[0] == kJumpIfNot && (uint32_t(c[1]) << 8 | c[2]) == kEndOfBody && c[n - 1] == kEnd;
}

}  // namespace

void Gow1InstallNoExplosionShakeIfRequested() {
  if (!REXCVAR_GET(gow1_no_explosion_shake)) return;
  std::thread([] {
    uint8_t* code = nullptr;
    uint32_t n = 0;
    for (int tries = 0; tries < 300 && !code; ++tries) {   // WarfareGame is loaded with the front end
      code = rex::kernel::xam::net::FindUe3FunctionMatching("PlayWorldCameraShake", AcceptWorldShake, &n);
      if (!code) std::this_thread::sleep_for(std::chrono::seconds(2));
    }
    if (!code) {
      REXLOG_WARN("gow1_no_explosion_shake: WarCamMod_ScreenShake.PlayWorldCameraShake not found as expected - unchanged");
      return;
    }
    code[0] = kJump;   // one byte, the target bytes untouched
    REXLOG_INFO("gow1_no_explosion_shake: explosions no longer shake the camera (WarCamMod_ScreenShake.PlayWorldCameraShake "
                "steps over its players)");
  }).detach();
}
