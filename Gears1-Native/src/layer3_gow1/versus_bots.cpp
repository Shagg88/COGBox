// Layer 3 (Gears of War 1): GitHub #308 - Versus bots. Our code (MIT). Design: docs/gears1-bots.md.
//
// Gears 1 has no AddBot, but its engine already starts bots: at match start GameInfo.StartBots restarts every
// controller that is a player and not a PlayerController, and the campaign's drone AI (WarAI_Drone) can possess a
// Versus pawn (it takes the TDM loadout and picks enemies by PRI team). What is missing is creating them. With
// --gow1_versus_bots > 0, all in guest memory (the packages are never touched), with no new allocations:
//  - while a Versus game (WarfareGameContent.WarGameTDM: Warzone, Execution, Assassination) is loaded, WarAI_Drone's
//    class default gets bIsPlayer, so Controller.PostBeginPlay gives a new drone a player replication info (set back
//    as soon as no Versus game is loaded: the campaign's drones are never players);
//  - GameInfo.StartBots restarts a bot only in a standalone game and otherwise sends it to a state label (MPStart) that
//    no Gears 1 class has, so a hosted match's bots would stay dead: its `if NetMode == standalone` jump becomes a jump
//    straight to RestartPlayer (Engine package: stays loaded);
//  - the bots are added by WarGame.SetPlayerChar, a developers' console command (exec, nothing calls it, 2,437 bytes,
//    in WarfareGame, which is never unloaded), whose bytecode is overwritten in place with:
//      if (!IsA('WarGameTDM')) return; AutoSeedTeams(); if (!bFirstRound) return;
//      ChangeTeam(Spawn(class'WarAI_Drone', self), <smaller team>, false)  x N;  return
//    and WarGameTDM.StartMatch's first statement `AutoSeedTeams()` calls it instead (the call's 8-byte name, in place:
//    the map's WarfareGameContent functions keep their own memory). bFirstRound is true until the first StartMatch
//    clears it, so this runs once per match; ChangeTeam gives each bot a team and a character (SetPlayerClass picks a
//    free one for a non-player controller), StartBots spawns it every round.
// Shapes checked against the player's TU5 packages (WarfareGame, Engine; WarfareGameContent in MP_WarMachine). Every
// piece is copied from the session's own bytecode (the Spawn call from WarGame.InitializeTeams, the "smaller team"
// expression and the ChangeTeam call from WarGameTDM.AutoSeedTeams, bFirstRound from StartMatch, IsA from StartMatch);
// the new references are the class WarAI_Drone and the names WarGameTDM / SetPlayerChar, read from their objects.
// Nothing is changed when a shape is not found. --gow1_versus_bots_solo also lets a private match start with one human
// (the game's MinPlayers -> 1).

#include <atomic>
#include <chrono>
#include <cstring>
#include <thread>
#include <vector>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/kernel/xam/net/ue3_script.h>

#include <ue3/objects.h>

REXCVAR_DEFINE_INT32(gow1_versus_bots, 0, "Gears1",
                     "GitHub #308: Versus (Warzone, Execution, Assassination) - this many bots join the smaller team at "
                     "the start of the match (0-8; the campaign's Locust drone AI). 0 = none, the game's own");
REXCVAR_DEFINE_BOOL(gow1_versus_bots_solo, true, "Gears1",
                    "GitHub #308: with bots, a private match may start with one player");

namespace {

namespace obj = ue3::obj;
using rex::kernel::xam::net::FindUe3Function;
using rex::kernel::xam::net::FindUe3FunctionMatching;

constexpr uint32_t kGNamesVar = 0x82FED4F0u;    // as cheats.cpp / adaptive_triggers.cpp
constexpr uint32_t kGObjectsVar = 0x82FDD1C4u;
constexpr const char* kLayout = "4,40,44,52,60,76,64,72,96,124,16,1,1";
constexpr uint32_t kRef = 4;    // Gears 1: object references in memory are 4 bytes (four_players.cpp)
constexpr uint32_t kName = 8;   // and names 8 (index, number) - checked on each shape
constexpr uint8_t kLocal = 0x00, kInstance = 0x01, kReturn = 0x04, kJump = 0x06, kJumpIfNot = 0x07, kNothing = 0x0B,
                  kLet = 0x0F, kLetBool = 0x14, kEndParms = 0x16, kSelf = 0x17, kVirtual = 0x1B, kObjConst = 0x20,
                  kNameConst = 0x21, kFalse = 0x28, kBoolVar = 0x2D, kEmptyParm = 0x50, kEnd = 0x53, kSpawnHi = 0x61,
                  kSpawnLo = 0x16, kIsA = 0xC5;
constexpr uint32_t kHostSize = 2437;   // WarGame.SetPlayerChar's bytecode

void Put16(std::vector<uint8_t>& v, size_t at, uint32_t x) { v[at] = uint8_t(x >> 8); v[at + 1] = uint8_t(x); }
void Put32(uint8_t* p, uint32_t x) { p[0] = uint8_t(x >> 24); p[1] = uint8_t(x >> 16); p[2] = uint8_t(x >> 8); p[3] = uint8_t(x); }

// WarGameTDM.AutoSeedTeams: `0F 00 <DesiredTeam> <rhs>` then `1B <ChangeTeam> 00 <C> 00 <DesiredTeam> 28 16`.
struct Seed { std::vector<uint8_t> rhs, change_team_name; };
bool FindSeed(const uint8_t* c, uint32_t n, Seed* out) {
  for (uint32_t i = 0; i + 1 + kName + 2 * (1 + kRef) + 2 <= n; ++i) {
    if (c[i] != kVirtual) continue;
    const uint32_t a = i + 1 + kName, b = a + 1 + kRef, e = b + 1 + kRef;
    if (c[a] != kLocal || c[b] != kLocal || c[e] != kFalse || c[e + 1] != kEndParms) continue;
    for (uint32_t l = i; l-- > 0 && i - l <= 96;) {   // the Let of DesiredTeam before it
      if (c[l] == kLet && l + 2 + kRef < i && c[l + 1] == kLocal && std::memcmp(c + l + 2, c + b + 1, kRef) == 0) {
        if (out) {
          out->rhs.assign(c + l + 2 + kRef, c + i);
          out->change_team_name.assign(c + i + 1, c + i + 1 + kName);
        }
        return true;
      }
    }
  }
  return false;
}
bool AcceptSeed(const uint8_t* c, uint32_t n) { return FindSeed(c, n, nullptr); }

// WarGame.InitializeTeams: `61 16 20 <class> 17 50 50 50 50 50 16` - Spawn is native 278 (extended native token
// 0x61 0x16), then the class, self as owner and five empty optional parameters (EX_EmptyParmValue 0x50).
bool FindSpawn(const uint8_t* c, uint32_t n, std::vector<uint8_t>* out) {
  for (uint32_t i = 0; i + 4 + kRef + 6 <= n; ++i) {
    if (c[i] != kSpawnHi || c[i + 1] != kSpawnLo || c[i + 2] != kObjConst || c[i + 3 + kRef] != kSelf) continue;
    uint32_t e = i + 4 + kRef;
    while (e < n && c[e] == kEmptyParm) ++e;
    if (e >= n || c[e] != kEndParms || e - (i + 4 + kRef) != 5) continue;
    if (out) out->assign(c + i, c + e + 1);
    return true;
  }
  return false;
}
bool AcceptSpawn(const uint8_t* c, uint32_t n) { return FindSpawn(c, n, nullptr); }

// WarGameTDM.StartMatch: `1B <AutoSeedTeams> 16` then `14 2D 01 <bFirstRound> 28`.
bool AcceptStartMatch(const uint8_t* c, uint32_t n) {
  const uint32_t s = 1 + kName;
  return n > s + 5 + kRef && c[0] == kVirtual && c[s] == kEndParms && c[s + 1] == kLetBool && c[s + 2] == kBoolVar &&
         c[s + 3] == kInstance && c[s + 4 + kRef] == kFalse;
}
// WarGame.SetPlayerChar (the game's own): `07 hh ll 7C ...` (if !(Type ~= "baird")), 2,437 bytes; or ours.
bool AcceptHost(const uint8_t* c, uint32_t n) { return n == kHostSize && (c[0] == kJumpIfNot || c[0] == kIsA); }

// GameInfo.StartBots: at 0x49 `07 00 74` (if !(NetMode == standalone)), at 0x62 `1B <RestartPlayer> 00 <P> 16 06 ..`.
int PatchStartBots() {
  uint32_t n = 0;
  uint8_t* c = FindUe3Function("StartBots", &n);
  if (!c) return -1;
  constexpr uint32_t kIf = 0x49, kRestart = 0x62;
  if (n != 152) return 0;
  if (c[kIf] == kJump && c[kIf + 1] == 0 && c[kIf + 2] == kRestart) return 1;   // ours already
  if (c[kIf] != kJumpIfNot || c[kIf + 1] != 0 || c[kIf + 2] != 0x74) return 0;
  if (c[kRestart] != kVirtual || c[kRestart + 1 + kName] != kLocal || c[kRestart + 2 + kName + kRef] != kEndParms ||
      c[kRestart + 3 + kName + kRef] != kJump)
    return 0;
  c[kIf + 2] = kRestart;                          // target first,
  std::atomic_thread_fence(std::memory_order_seq_cst);
  c[kIf] = kJump;                                 // then the token
  return 1;
}

bool OpenObjects() {
  if (obj::Ready()) return true;
  obj::Layout layout;
  obj::ParseLayout(kLayout, &layout);
  return obj::Init(kGNamesVar, kGObjectsVar, &layout);
}

// The 8-byte FName of an object (its name field), as it appears in bytecode.
bool NameOf(uint32_t object, uint8_t out[kName]) {
  if (!object || !obj::CurrentLayout().name_number) return false;
  const uint32_t at = object + obj::CurrentLayout().name;
  Put32(out, obj::Read32(at));
  Put32(out + 4, obj::Read32(at + 4));
  return true;
}

// WarAI_Drone's default bIsPlayer on / off; true when it is as asked.
bool SetDroneIsPlayer(bool on) {
  const uint32_t controller = obj::FindClass("Controller");
  const uint32_t def = obj::FindObject("Default__WarAI_Drone");
  if (!controller || !def) return false;
  const int off = obj::PropertyOffset(controller, "bIsPlayer");
  const uint32_t mask = obj::BoolMask(controller, "bIsPlayer");
  if (off < 0 || !mask) return false;
  const uint32_t w = obj::Read32(def + uint32_t(off));
  const uint32_t want = on ? (w | mask) : (w & ~mask);
  return w == want || obj::Write32(def + uint32_t(off), want);
}

// Builds the host body and points StartMatch at it. 1 done (or already), 0 shape not found, -1 not loaded yet.
int PatchStartMatch(int bots, uint32_t tdm_class) {
  uint32_t n = 0;
  uint8_t* code = FindUe3FunctionMatching("StartMatch", AcceptStartMatch, &n);
  if (!code) return -1;
  uint8_t host_name[kName], tdm_name[kName];
  const uint32_t host_fn = obj::FindObject("SetPlayerChar");
  if (!NameOf(host_fn, host_name) || !NameOf(tdm_class, tdm_name)) return 0;
  if (std::memcmp(code + 1, host_name, kName) == 0) return 1;   // ours already
  uint8_t* seed_code = FindUe3FunctionMatching("AutoSeedTeams", AcceptSeed, &n);
  Seed seed;
  if (!seed_code || !FindSeed(seed_code, n, &seed)) return seed_code ? 0 : -1;
  uint8_t* teams = FindUe3FunctionMatching("InitializeTeams", AcceptSpawn, &n);
  std::vector<uint8_t> spawn;
  if (!teams || !FindSpawn(teams, n, &spawn)) return teams ? 0 : -1;
  const uint32_t drone = obj::FindClass("WarAI_Drone");
  if (!drone) return -1;
  Put32(spawn.data() + 3, drone);   // 61 16 20 <class> ...: the class becomes WarAI_Drone
  uint32_t hn = 0;
  uint8_t* host = FindUe3FunctionMatching("SetPlayerChar", AcceptHost, &hn);
  if (!host) return 0;

  code = FindUe3FunctionMatching("StartMatch", AcceptStartMatch, &n);   // still unpatched, still that shape
  if (!code) return -1;
  const uint8_t* first_round = code + 1 + kName + 4;   // 14 2D 01 <bFirstRound>
  std::vector<uint8_t> v;
  auto ret = [&] { v.push_back(kReturn); v.push_back(kNothing); };
  // if (!IsA('WarGameTDM')) return
  v.push_back(kJumpIfNot); v.push_back(0); v.push_back(0);
  const size_t not_tdm = 1;
  v.push_back(kIsA); v.push_back(kNameConst); v.insert(v.end(), tdm_name, tdm_name + kName); v.push_back(kEndParms);
  // AutoSeedTeams() - the statement StartMatch had
  v.insert(v.end(), code, code + 2 + kName);
  // if (!bFirstRound) return
  v.push_back(kJumpIfNot); v.push_back(0); v.push_back(0);
  const size_t not_first = v.size() - 2;
  v.push_back(kBoolVar); v.push_back(kInstance); v.insert(v.end(), first_round, first_round + kRef);
  for (int b = 0; b < bots; ++b) {   // ChangeTeam(Spawn(WarAI_Drone, self...), smaller team, false)
    v.push_back(kVirtual);
    v.insert(v.end(), seed.change_team_name.begin(), seed.change_team_name.end());
    v.insert(v.end(), spawn.begin(), spawn.end());
    v.insert(v.end(), seed.rhs.begin(), seed.rhs.end());
    v.push_back(kFalse); v.push_back(kEndParms);
  }
  const uint32_t out = uint32_t(v.size());
  ret();
  v.push_back(kEnd);
  Put16(v, not_tdm, out);
  Put16(v, not_first, out);
  if (v.size() > hn) return 0;
  std::memcpy(host, v.data(), v.size());   // nothing runs SetPlayerChar (a console command) - in place
  std::atomic_thread_fence(std::memory_order_seq_cst);
  // StartMatch's `1B <AutoSeedTeams> 16` -> `1B <SetPlayerChar> 16`: the number half first, then the index (one word)
  uint8_t* nm = code + 1;
  std::memcpy(nm + 4, host_name + 4, 4);
  std::atomic_thread_fence(std::memory_order_seq_cst);
  std::memcpy(nm, host_name, 4);
  return 1;
}

}  // namespace

void Gow1InstallVersusBotsIfRequested() {
  const int bots = REXCVAR_GET(gow1_versus_bots);
  if (bots <= 0) return;
  const int count = bots > 8 ? 8 : bots;
  std::thread([count] {  // off the game thread: the object scans
    bool versus_was = false, bots_patched = false, logged = false;
    uint32_t tdm_default = 0;     // Default__WarGameTDM while a Versus map is loaded
    // (0.7.2 test pass b2481d: no gow1_versus_bots line at all in 100 s of SP_Embry_P - which step never got there is
    // unknown) one line after 30 s for each step that is still waiting, so a log says where it stopped
    int ticks = 0; bool said_objects = false, said_startbots = false;
    REXLOG_INFO("gow1_versus_bots: {} bot(s) requested - waiting for the object tables", count);
    for (;;) {
      std::this_thread::sleep_for(std::chrono::seconds(2));
      ++ticks;
      if (!OpenObjects()) {
        if (ticks >= 15 && !said_objects) {
          said_objects = true;
          REXLOG_WARN("gow1_versus_bots: the object tables are still not readable after 30 s - nothing patched yet");
        }
        continue;
      }
      if (!bots_patched) {
        const int r = PatchStartBots();
        if (r < 0 && ticks >= 15 && !said_startbots) {
          said_startbots = true;
          REXLOG_WARN("gow1_versus_bots: GameInfo.StartBots's script not found yet (object tables open)");
        }
        if (r >= 0) {
          bots_patched = true;
          REXLOG_INFO("gow1_versus_bots: GameInfo.StartBots {}", r ? "restarts bots in hosted games too" :
                                                                      "NOT the expected script - bots stay standalone-only");
        }
      }
      // Versus = WarfareGameContent's class default is loaded (the class is cooked into each Versus map; looked up again
      // after every map change, never from a cache)
      if (!tdm_default || !obj::IsLive(tdm_default)) tdm_default = obj::FindObject("Default__WarGameTDM");
      const bool versus = tdm_default != 0;
      if (versus != versus_was) {
        const bool ok = SetDroneIsPlayer(versus);
        REXLOG_INFO("gow1_versus_bots: {} - WarAI_Drone players {}", versus ? "Versus map" : "no Versus map",
                    ok ? (versus ? "on" : "off") : "NOT found");
        if (!versus) logged = false;
        versus_was = versus;
        if (versus) {
          const uint32_t tdm = obj::ClassOf(tdm_default);
          if (REXCVAR_GET(gow1_versus_bots_solo)) {
            const int off = obj::PropertyOffset(tdm, "MinPlayers");
            for (uint32_t g : obj::FindInstancesOf(tdm))
              if (off >= 0 && int32_t(obj::Read32(g + uint32_t(off))) > 1) obj::Write32(g + uint32_t(off), 1);
          }
          const int r = PatchStartMatch(count, tdm);
          if (r != 0 || !logged) {
            if (r < 0 && logged) { versus_was = false; continue; }
            REXLOG_INFO("gow1_versus_bots: {}", r > 0 ? fmt::format("{} bot(s) join at the start of the match", count)
                                                 : r < 0 ? std::string("StartMatch not loaded yet")
                                                         : std::string("WarGameTDM / WarGame scripts NOT the expected "
                                                                       "shape - no bots (GitHub #308)"));
          }
          logged = true;
          if (r < 0) versus_was = false;   // try again next time
        }
      }
    }
  }).detach();
}
