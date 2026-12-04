// Layer 3 (Gears of War 1): GitHub #403 - three and four local players (split screen). Our code (MIT).
//
// As in Gears 2 / 3 / Judgment (their four_players.cpp): the engine lays out 3 and 4 views itself
// (GameViewportClient.SetSplitscreenConfiguration has the 3- and 4-player cases) and the runtime signs in up to four
// profiles (--local_players). Gears 1 stops at two in WarPC.CreatePlayerForNewlyLoggedInController, which only makes a
// player for a newly signed-in controller while `NumLocalPlayers < 2` (from the player's own decompiled WarfareGame,
// job b2460). Its constant (EX_IntConstByte 2C 02 right before the call's end 16, after EX_LessThan_IntInt 96 and the
// local variable) becomes 4 in guest memory once the engine has loaded the script (FindUe3Function, worker thread),
// only when the shape is the expected one. Gears 1's object references are 4 bytes in memory.

#include <chrono>
#include <thread>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/kernel/xam/net/ue3_script.h>

REXCVAR_DEFINE_BOOL(ue3_four_local_players, false, "Gears1",
                    "GitHub #403: lift the two-player limit for newly signed-in controllers so 3 or 4 local players "
                    "can play split screen. The launcher sets it with Players 3 or 4");

namespace {

constexpr uint8_t kJumpIfNot = 0x07, kLessIntInt = 0x96, kLocal = 0x00, kIntByte = 0x2C, kEndParms = 0x16;
constexpr uint32_t kRef = 4;

// 07 hh ll 96 00 <ref> 2C 02 16 - the first such test in the function
int PatchCreatePlayerForNewlyLoggedInController() {
  uint32_t count = 0;
  uint8_t* code = rex::kernel::xam::net::FindUe3Function("CreatePlayerForNewlyLoggedInController", &count);
  if (!code) return -1;
  for (uint32_t i = 0; i + 8 + kRef <= count; ++i) {
    if (code[i] != kJumpIfNot || code[i + 3] != kLessIntInt || code[i + 4] != kLocal) continue;
    const uint32_t k = i + 5 + kRef;
    if (code[k] != kIntByte || code[k + 2] != kEndParms) continue;
    if (code[k + 1] == 2) code[k + 1] = 4;
    return code[k + 1] == 4 ? 1 : 0;
  }
  return 0;
}

}  // namespace

void Gow1InstallFourPlayersIfRequested() {
  if (!REXCVAR_GET(ue3_four_local_players)) return;
  std::thread([] {  // off the game thread: the object scan
    int r = -1;
    for (int tries = 0; tries < 120 && r < 0; ++tries) {
      r = PatchCreatePlayerForNewlyLoggedInController();
      if (r < 0) std::this_thread::sleep_for(std::chrono::seconds(2));
    }
    REXLOG_INFO("four_players: WarPC.CreatePlayerForNewlyLoggedInController {} (GitHub #403: up to four local players)",
                r > 0 ? "limit 2 -> 4" : r == 0 ? "NOT the expected script - unchanged" : "never loaded");
  }).detach();
}
