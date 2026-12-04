// Layer 3 (Gears of War: Judgment): explosions without the camera shake (the Gears 2 option of GitHub #546, for Judgment). Our
// code (MIT).
//
// Gears 2 shakes the camera from GearExplosionActor.Explode; Judgment (as Gears 3) does not (no shake call there). From the player's
// own decompiled GearGame: GameExplosionActor.DoExplosionCameraEffects asks ChooseCameraShake(Epicenter, PC) for each
// local player and plays what it returns (ClientPlayCameraShake); GearExplosionActor.ChooseCameraShake (150 bytes) is
//   0000 GearExplosionTemplate = GearExplosion(ExplosionTemplate)
//   001C if !(GearExplosionTemplate == None || GearExplosionTemplate.ContentTemplate == None) goto 006E
//   0051 return Super.ChooseCameraShake(Epicenter, PC)
//   006E return ChooseCameraShake_Native(Epicenter, PC)
// With --gowj_no_explosion_shake it returns None, so no explosion shakes the camera; the rumble (GearExplosionActor.
// DoExplosionCameraEffects' force feedback) and every other shake (footsteps, melee and the rest)
// are left as they are.
// How (SDK patch 148, as horde_open_session.cpp): `return None` (04 2A) is appended after the old code (it ends in 53),
// then the test at 001C becomes a jump to it - its two target bytes first, then the opcode (07 -> 06), so a thread
// running the function at that moment sees either the old test or the jump. Nothing is changed when the shape is not
// exactly this one.

#include <atomic>
#include <chrono>
#include <thread>
#include <vector>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/kernel/xam/net/ue3_script.h>

REXCVAR_DEFINE_BOOL(gowj_no_explosion_shake, false, "Judgment",
                    "Explosions no longer shake the camera (grenades, rockets, Boomshots, barrels; the Gears 2 option of "
                    "GitHub #546). The rumble stays");

namespace {

constexpr uint8_t kLet = 0x0F, kLocal = 0x00, kReturn = 0x04, kJump = 0x06, kJumpIfNot = 0x07, kNone = 0x2A, kEnd = 0x53;
constexpr uint32_t kSize = 150, kTest = 0x1C, kNative = 0x6E;

uint16_t Be16(const uint8_t* p) { return uint16_t(p[0] << 8 | p[1]); }

bool AcceptChoose(const uint8_t* c, uint32_t n) {
  return n == kSize && c[0] == kLet && c[1] == kLocal && c[kTest] == kJumpIfNot && Be16(c + kTest + 1) == kNative &&
         c[n - 1] == kEnd;
}

}  // namespace

void GowjInstallNoExplosionShakeIfRequested() {
  if (!REXCVAR_GET(gowj_no_explosion_shake)) return;
  std::thread([] {
    namespace net = rex::kernel::xam::net;
    uint8_t* code = nullptr;
    uint32_t n = 0;
    for (int tries = 0; tries < 300 && !code; ++tries) {   // GearGame is loaded with the front end
      code = net::FindUe3FunctionMatching("ChooseCameraShake", AcceptChoose, &n);
      if (!code) std::this_thread::sleep_for(std::chrono::seconds(2));
    }
    if (!code) {
      REXLOG_WARN("gowj_no_explosion_shake: GearExplosionActor.ChooseCameraShake not found as expected - unchanged");
      return;
    }
    std::vector<uint8_t> v(code, code + n);   // the old code (ends in 53), then `return None` and the end
    const uint32_t block = uint32_t(v.size());
    v.push_back(kReturn); v.push_back(kNone); v.push_back(kEnd);
    uint8_t* now = net::ReplaceUe3FunctionScript(code, v.data(), uint32_t(v.size()));
    if (!now) {
      REXLOG_WARN("gowj_no_explosion_shake: the script could not be replaced - unchanged");
      return;
    }
    now[kTest + 1] = uint8_t(block >> 8);   // the jump: target first, then the opcode
    now[kTest + 2] = uint8_t(block);
    std::atomic_thread_fence(std::memory_order_seq_cst);
    now[kTest] = kJump;
    REXLOG_INFO("gowj_no_explosion_shake: explosions no longer shake the camera (GearExplosionActor.ChooseCameraShake "
                "returns None; the rumble stays)");
  }).detach();
}
