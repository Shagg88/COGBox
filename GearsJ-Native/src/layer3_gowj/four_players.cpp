// Layer 3 (Gears of War: Judgment): GitHub #403 - three and four local players (split screen). Our code (MIT).
//
// As in Gears 2 (Gears2-Native layer3_gow2/four_players.cpp): the engine lays out 3 / 4 views itself and the runtime
// signs in up to four profiles (--local_players); the front end refuses a third. In Judgment (as in Gears 3) that is
// UIScene_FrontEnd.PerformLoggedInPlayerCheck: `if (GetLocalPlayerCount() > 2)` shows TwoPlayersOnly_Message and
// returns false (from the player's own decompiled GearGame package, job b2457, Judgment: the same function). Its constant 2 (EX_IntConstByte 2C 02,
// right before the call's end 16) becomes 4 in guest memory - found by FindUe3Function on a worker thread, changed only
// when the comparison and the TwoPlayersOnly_Message string behind it are where they should be, never in the package
// (Title Update 6 checks the packages' hashes). Judgment's object references, like Gears 3's, are 8 bytes in memory, so the bytes are
// searched for rather than taken at fixed offsets. Horde, Beast and the campaign then take what their own rules allow
// (the campaign and Horde are four- / five-player modes in Gears 3).

#include <chrono>
#include <cstring>
#include <thread>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/kernel/xam/net/ue3_script.h>

REXCVAR_DEFINE_BOOL(ue3_four_local_players, false, "Judgment",
                    "GitHub #403: lift the front end's two-player limit (TwoPlayersOnly_Message) so 3 or 4 local "
                    "players can play split screen. The launcher sets it with Players 3 or 4");

namespace {

constexpr uint8_t kJumpIfNot = 0x07, kGreater = 0x97, kIntByte = 0x2C, kEndParms = 0x16;
constexpr char kTwoOnly[] = "TwoPlayersOnly_Message";

// The function's first statement: 07 <u16> 97 <the GetLocalPlayerCount() call> 2C 02 16, then the message.
int PatchPerformLoggedInPlayerCheck() {
  uint32_t count = 0;
  uint8_t* code = rex::kernel::xam::net::FindUe3Function("PerformLoggedInPlayerCheck", &count);
  if (!code) return -1;
  if (count < 40 || code[0] != kJumpIfNot || code[3] != kGreater) return 0;
  const uint32_t n = sizeof(kTwoOnly) - 1;
  for (uint32_t i = 4; i + 3 <= count && i < 40; ++i) {
    if (code[i] != kIntByte || code[i + 2] != kEndParms) continue;
    bool msg = false;
    for (uint32_t j = i + 3; j + n <= count && j < i + 64; ++j)
      if (std::memcmp(code + j, kTwoOnly, n) == 0) { msg = true; break; }
    if (!msg) return 0;
    if (code[i + 1] == 2) code[i + 1] = 4;
    return code[i + 1] == 4 ? 1 : 0;
  }
  return 0;
}

}  // namespace

void GowjInstallFourPlayersIfRequested() {
  if (!REXCVAR_GET(ue3_four_local_players)) return;
  std::thread([] {  // off the game thread: an object scan on it froze the games
    int r = -1;
    for (int tries = 0; tries < 120 && r < 0; ++tries) {
      r = PatchPerformLoggedInPlayerCheck();
      if (r < 0) std::this_thread::sleep_for(std::chrono::seconds(2));
    }
    REXLOG_INFO("four_players: UIScene_FrontEnd.PerformLoggedInPlayerCheck {} (GitHub #403: up to four local profiles)",
                r > 0 ? "limit 2 -> 4" : r == 0 ? "NOT the expected script - unchanged" : "never loaded");
  }).detach();
}
