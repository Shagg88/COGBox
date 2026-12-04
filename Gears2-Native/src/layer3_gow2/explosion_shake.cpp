// Layer 3 (Gears of War 2): GitHub #546 - explosions without the camera shake. Our code (MIT).
//
// The camera options already turn off the walking / roadie-run / firing shakes, but every explosion still jolts the
// view (it tilts up and comes back), god mode or not. From the player's own decompiled GearGame:
// GearExplosionActor.Explode does, when its template asks for it, `if (ExplosionTemplate.bDoExploCameraShake)
// GearPlayerCamera.PlayWorldCameraShake(...)` and `if (ExplosionTemplate.bDoExploCameraAnimShake)
// GearPlayerCamera.PlayWorldCameraShakeAnim(...)` - a shake for every local player in its radius. Every grenade,
// rocket, Boomer shot, mortar and barrel goes through it; the Hammer of Dawn beam, the Kantus scream and a Reaver's
// landing have their own shakes and are left as they are.
// With --gow2_no_explosion_shake, both tests' EX_JumpIfNot (07) become EX_Jump (06) in guest memory: one byte each,
// in place, the jump's target unchanged, so the two calls are always stepped over. Found by shape: `07 hh ll 19 01
// <ExplosionTemplate> <4 bytes> 2D 01 <flag> 12 20 <class GearPlayerCamera>`, twice, the first jumping to the second.
// Nothing is changed when the shape is not there. Gears 2's object references are 4 bytes in memory.

#include <chrono>
#include <cstring>
#include <thread>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/kernel/xam/net/ue3_script.h>

REXCVAR_DEFINE_BOOL(gow2_no_explosion_shake, false, "Gears2",
                    "GitHub #546: explosions no longer shake the camera (grenades, rockets, Boomers, mortars, barrels)");

namespace {

constexpr uint32_t kRef = 4;
constexpr uint8_t kJump = 0x06, kJumpIfNot = 0x07, kContext = 0x19, kInstance = 0x01, kBoolVar = 0x2D,
                  kClassContext = 0x12, kObjConst = 0x20;
constexpr uint32_t kSite = 3 + 2 + kRef + 4 + 2 + kRef + 2 + kRef;   // the statement head we compare

bool SiteAt(const uint8_t* c, uint32_t n, uint32_t i) {
  if (i + kSite > n) return false;
  const uint32_t ctx = i + 3, flag = ctx + 2 + kRef + 4, cls = flag + 2 + kRef;
  return (c[i] == kJumpIfNot || c[i] == kJump) && c[ctx] == kContext && c[ctx + 1] == kInstance &&
         c[flag] == kBoolVar && c[flag + 1] == kInstance && c[cls] == kClassContext && c[cls + 1] == kObjConst;
}

// The two tests: the first's jump target is the second; same ExplosionTemplate and same class GearPlayerCamera.
bool FindSites(const uint8_t* c, uint32_t n, uint32_t* a, uint32_t* b) {
  for (uint32_t i = 0; i + kSite <= n; ++i) {
    if (!SiteAt(c, n, i)) continue;
    const uint32_t j = uint32_t(c[i + 1]) << 8 | c[i + 2];
    if (j <= i || !SiteAt(c, n, j)) continue;
    if (std::memcmp(c + i + 5, c + j + 5, kRef) != 0) continue;                                   // ExplosionTemplate
    const uint32_t cls = 3 + 2 + kRef + 4 + 2 + kRef + 2;
    if (std::memcmp(c + i + cls, c + j + cls, kRef) != 0) continue;                               // GearPlayerCamera
    *a = i;
    *b = j;
    return true;
  }
  return false;
}

bool AcceptExplode(const uint8_t* c, uint32_t n) {
  uint32_t a = 0, b = 0;
  return n > 1000 && FindSites(c, n, &a, &b);
}

}  // namespace

void Gow2InstallNoExplosionShakeIfRequested() {
  if (!REXCVAR_GET(gow2_no_explosion_shake)) return;
  std::thread([] {
    uint8_t* code = nullptr;
    uint32_t n = 0;
    for (int tries = 0; tries < 300 && !code; ++tries) {   // GearGame is loaded with the front end
      code = rex::kernel::xam::net::FindUe3FunctionMatching("Explode", AcceptExplode, &n);
      if (!code) std::this_thread::sleep_for(std::chrono::seconds(2));
    }
    uint32_t a = 0, b = 0;
    if (!code || !FindSites(code, n, &a, &b)) {
      REXLOG_WARN("gow2_no_explosion_shake: GearExplosionActor.Explode not found as expected - unchanged (GitHub #546)");
      return;
    }
    code[a] = kJump;   // one byte each, the target bytes untouched
    code[b] = kJump;
    REXLOG_INFO("gow2_no_explosion_shake: explosions no longer shake the camera (GearExplosionActor.Explode tests at "
                "{:X} / {:X}; GitHub #546)", a, b);
  }).detach();
}
