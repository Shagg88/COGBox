// Layer 3 (Gears of War 2): GitHub #403 - three and four local players (split screen). Our code (MIT).
//
// The engine lays out 3 and 4 views itself (GameViewportClient's eSST_3P / eSST_4P) and the runtime signs in up to four
// local profiles (--local_players). What stops a third player is the game's front end, which shows "Only two signed-in
// gamer profiles can play on one Xbox 360 console" (TwoPlayersOnly_Message) as soon as more than two are signed in
// (decompiled from the player's own GearGame package, work\ue3script, job b2453):
//  - GearUIScene_Base.UpdateScenePlayerState: `if (NumActiveProfiles > 2) { DisplayErrorMessage("TwoPlayersOnly_
//    Message", ...); return; }` - the constant 2 (EX_IntConstByte 2C 02) becomes 4;
//  - GearGameUISceneClient.SynchronizePlayers(optional int MaxPlayersAllowed = 2, ...), called without that argument
//    by GearPC: its default (EX_DefaultParmValue 49 <size> 2C 02 15) becomes 4.
// The bytes are changed in guest memory once the engine has loaded GearGame (rex::kernel::xam::net::FindUe3Function),
// never in the package file (Title Update 6 checks the packages' hashes), and only after the expected bytes - and the
// TwoPlayersOnly_Message string right behind them - are found. Horde already takes five players (AtCapacity is
// NumPlayers >= MaxPlayers / 2); the campaign stays at two (GearGameSP_Base.AtCapacity is NumPlayers == 2, and the
// script has no body for a third COG).
//
// --ue3_four_local_players (the launcher sends it with 3 or 4 players; its name is also what the launcher looks for in
// the exe before it offers 3 and 4).

#include <chrono>
#include <cstring>
#include <thread>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/kernel/xam/net/ue3_script.h>

REXCVAR_DEFINE_BOOL(ue3_four_local_players, false, "Gears2",
                    "GitHub #403: lift the front end's two-player limit (TwoPlayersOnly_Message) so 3 or 4 local "
                    "players can play split screen (Horde, Versus; the campaign stays at two). The launcher sets it "
                    "with Players 3 or 4");

namespace {

constexpr uint8_t kJumpIfNot = 0x07, kGreater = 0x97, kLocal = 0x00, kIntByte = 0x2C, kEndParms = 0x16,
                  kDefaultParm = 0x49, kEndParm = 0x15;
constexpr char kTwoOnly[] = "TwoPlayersOnly_Message";

bool HasTwoOnlyAfter(const uint8_t* code, uint32_t from, uint32_t count, uint32_t window) {
  const uint32_t n = sizeof(kTwoOnly) - 1;
  for (uint32_t i = from; i + n <= count && i < from + window; ++i)
    if (std::memcmp(code + i, kTwoOnly, n) == 0) return true;
  return false;
}

// `if !(Local > 2) goto X` right before the TwoPlayersOnly_Message call: 07 hh ll 97 00 <ref> 2C 02 16
int PatchUpdateScenePlayerState() {
  uint32_t count = 0;
  uint8_t* code = rex::kernel::xam::net::FindUe3Function("UpdateScenePlayerState", &count);
  if (!code) return -1;  // not loaded yet
  for (uint32_t i = 0; i + 12 <= count; ++i) {
    if (code[i] != kJumpIfNot || code[i + 3] != kGreater || code[i + 4] != kLocal || code[i + 9] != kIntByte ||
        code[i + 11] != kEndParms)
      continue;
    if (!HasTwoOnlyAfter(code, i + 12, count, 48)) continue;
    if (code[i + 10] == 4) return 1;  // already done
    if (code[i + 10] != 2) continue;
    code[i + 10] = 4;
    return 1;
  }
  return 0;  // loaded, but not the expected script
}

// The first statement: 49 <u16 size> 2C 02 15 (MaxPlayersAllowed's default), the function later names the message
int PatchSynchronizePlayers() {
  uint32_t count = 0;
  uint8_t* code = rex::kernel::xam::net::FindUe3Function("SynchronizePlayers", &count);
  if (!code) return -1;
  if (count < 8 || code[0] != kDefaultParm || code[3] != kIntByte || code[5] != kEndParm ||
      !HasTwoOnlyAfter(code, 6, count, count))
    return 0;
  if (code[4] == 2) code[4] = 4;
  return code[4] == 4 ? 1 : 0;
}

}  // namespace

void Gow2InstallFourPlayersIfRequested() {
  if (!REXCVAR_GET(ue3_four_local_players)) return;
  std::thread([] {
    int scene = -1, sync = -1;
    // GearGame is loaded with the front end; the object scan runs on this worker thread, never the game's
    for (int tries = 0; tries < 120 && (scene < 0 || sync < 0); ++tries) {
      if (scene < 0) scene = PatchUpdateScenePlayerState();
      if (sync < 0) sync = PatchSynchronizePlayers();
      if (scene < 0 || sync < 0) std::this_thread::sleep_for(std::chrono::seconds(2));
    }
    REXLOG_INFO("four_players: GearUIScene_Base.UpdateScenePlayerState {}, GearGameUISceneClient.SynchronizePlayers "
                "{} (GitHub #403: up to four local profiles in the front end)",
                scene > 0 ? "limit 2 -> 4" : scene == 0 ? "NOT the expected script - unchanged" : "never loaded",
                sync > 0 ? "default 2 -> 4" : sync == 0 ? "NOT the expected script - unchanged" : "never loaded");
  }).detach();
}
