// Layer 3 (Gears of War 2): GitHub #544 - Versus bots: uneven teams and a difficulty per team. Our code (MIT).
//
// GearGameMP_Base.AddBot(TeamIdx, CharIdx) (Gears 2's Title Update 6 version, decompiled from its ScriptPatch, job b2460 - a copy of Gears3-Native
// layer3_gow3/versus_bots.cpp with 4-byte references and its own Versus check) adds every Versus
// bot: with TeamIdx -1 it asks GetForcedTeam (the smallest team), then gives the bot ONE difficulty for the match -
// DifficultyLevels[RecBotDifficulty / SocialBotDifficulty / game setting 13]. Two options change that, in guest memory
// only (the packages are never touched):
//  --ue3_bots_cog=N           the first N bots added join team 0 (COG), the rest team 1 (Locust); -1 = the game's own
//  --ue3_bots_difficulty_cog / _locust = 0-3 (Casual, Normal, Hardcore, Insane); -1 = the game's own setting
// How: the function gets a longer bytecode (SDK patch 148, ReplaceUe3FunctionScript). Each changed statement's first
// bytes become a jump to a new statement appended after the old code, which jumps back:
//  - `TeamIdx = GetForcedTeam(Bot, 0)` -> `TeamIdx = (BotIndex < N) ? 0 : 1`
//  - each `GearPRI(...).Difficulty = DifficultyLevels[<setting>]` -> `... = DifficultyLevels[(TeamIdx == 0) ? cog :
//    locust]`, where a team left at -1 keeps the original <setting> expression.
// Every piece is found by its shape (EX_ tokens around object references that are taken from the function itself), so
// the same code serves Gears 2 (4-byte references in memory) and Judgment; nothing is changed when a shape is missing.
// Training Grounds' and ranked matches' own difficulty statements (DifficultyLevels[1], [Length - 1]) are left alone,
// and the changes are switched on only while a Versus game runs (not Horde, Beast, Wingman or Training Grounds).

#include <atomic>
#include <chrono>
#include <cstring>
#include <thread>
#include <vector>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/kernel/xam/net/ue3_script.h>
#include <ue3/objects.h>

#include "gow2_addresses.h"

REXCVAR_DEFINE_INT32(ue3_bots_cog, -1, "Gears2",
                     "GitHub #544: Versus - the first N bots join COG (team 0), the rest Locust. -1 = the game's own "
                     "team balance");
REXCVAR_DEFINE_INT32(ue3_bots_difficulty_cog, -1, "Gears2",
                     "GitHub #544: Versus - COG bots' difficulty 0-3 (Casual, Normal, Hardcore, Insane); -1 = the game's");
REXCVAR_DEFINE_INT32(ue3_bots_difficulty_locust, -1, "Gears2",
                     "GitHub #544: Versus - Locust bots' difficulty 0-3 (Casual, Normal, Hardcore, Insane); -1 = the game's");

namespace {

constexpr uint32_t kRef = 4;  // object references in memory (Gears 2; Gears 3 / Judgment: 8)
constexpr uint8_t kLocal = 0x00, kInstance = 0x01, kJump = 0x06, kJumpIfNot = 0x07, kLet = 0x0F, kDynEl = 0x10,
                  kLetBool = 0x14, kEndParms = 0x16, kIntConst = 0x1D, kIntZero = 0x25, kTrue = 0x27, kIntOne = 0x26,
                  kIntConstByte = 0x2C, kBoolVar = 0x2D, kPrimCast = 0x38, kByteToInt = 0x3A, kConditional = 0x45,
                  kEnd = 0x53, kLessIntInt = 0x96, kEqualIntInt = 0x9A;

uint16_t Be16(const uint8_t* p) { return uint16_t(p[0] << 8 | p[1]); }
void PutBe16(std::vector<uint8_t>& v, uint32_t x) { v.push_back(uint8_t(x >> 8)); v.push_back(uint8_t(x)); }

struct Plan {
  // `if !(TeamIdx == -1) goto teams_end`, then `TeamIdx = GetForcedTeam(...)` = [teams_at, teams_end)
  uint32_t team_ref = 0, teams_at = 0, teams_end = 0;
  uint32_t bot_ref = 0;  // BotIndex: the (BotIndex)++ right before `bSkipForcedTeamCallHack = true`
  struct Site { uint32_t start, dynel, index, array; };  // Let .. 10 <index> 01 <DifficultyLevels> 06 <end>
  std::vector<Site> sites;
  uint32_t diff_end = 0;
};

bool FindPlan(const uint8_t* c, uint32_t n, Plan* out) {
  Plan p;
  // TeamIdx: 07 hh ll 9A 00 <TeamIdx> 1D FF FF FF FF 16, followed by the Let 0F 00 <TeamIdx> ...
  for (uint32_t i = 0; i + 11 + 2 * kRef + 2 <= n; ++i) {
    if (c[i] != kJumpIfNot || c[i + 3] != kEqualIntInt || c[i + 4] != kLocal) continue;
    const uint32_t k = i + 5 + kRef;
    if (c[k] != kIntConst || std::memcmp(c + k + 1, "\xFF\xFF\xFF\xFF", 4) != 0 || c[k + 5] != kEndParms) continue;
    const uint32_t s = k + 6;
    if (c[s] != kLet || c[s + 1] != kLocal || std::memcmp(c + s + 2, c + i + 5, kRef) != 0) continue;
    const uint32_t end = Be16(c + i + 1);
    if (end <= s || end > n) continue;
    p.team_ref = i + 5;
    p.teams_at = s;
    p.teams_end = end;
    break;
  }
  if (!p.teams_at) return false;
  // BotIndex: <inc> 01 <BotIndex> 16 | 14 2D 01 <bSkipForcedTeamCallHack> 27
  for (uint32_t i = 3 + kRef; i + 4 + kRef <= n; ++i) {
    if (c[i] != kLetBool || c[i + 1] != kBoolVar || c[i + 2] != kInstance || c[i + 3 + kRef] != kTrue) continue;
    if (c[i - 1] != kEndParms || c[i - 2 - kRef] != kInstance) continue;
    p.bot_ref = i - 1 - kRef;
    break;
  }
  // DifficultyLevels sites: 10 <index> 01 <D> 06 <end>, index = 00 <local> or 38 3A 01 <instance> (ByteToInt)
  for (uint32_t a = 4 + kRef; a + kRef + 4 <= n; ++a) {
    if (c[a] != kInstance || c[a + 1 + kRef] != kJump) continue;
    uint32_t idx = 0;
    if (c[a - 1 - kRef] == kLocal && c[a - 2 - kRef] == kDynEl) idx = a - 1 - kRef;
    else if (c[a - 3 - kRef] == kPrimCast && c[a - 2 - kRef] == kByteToInt && c[a - 1 - kRef] == kInstance &&
             c[a - 4 - kRef] == kDynEl)
      idx = a - 3 - kRef;
    if (!idx) continue;
    const uint32_t end = Be16(c + a + 2 + kRef);
    if (!p.sites.empty() && (end != p.diff_end || std::memcmp(c + a + 1, c + p.sites[0].array + 1, kRef) != 0))
      continue;  // another array / another join point: not one of these
    p.diff_end = end;
    p.sites.push_back({0, idx - 1, idx, a});
  }
  // A second statement with the same left side, for the comparison below when only one site is patched (Gears 2's
  // AddBot has one; the Training Grounds statement `... = DifficultyLevels[1]` - 10 26 01 <D> 06 <end> - is never patched)
  uint32_t ref_q = 0;
  if (!p.sites.empty()) {
    for (uint32_t a = 2; a + kRef + 4 <= n && !ref_q; ++a)
      if (c[a] == kInstance && c[a - 1] == kIntOne && c[a - 2] == kDynEl && c[a + 1 + kRef] == kJump &&
          Be16(c + a + 2 + kRef) == p.diff_end && std::memcmp(c + a + 1, c + p.sites[0].array + 1, kRef) == 0)
        ref_q = a - 2;
  }
  // each site's statement start: the bytes before the 10 are the same Let + left side in every such statement
  if (p.sites.size() >= 2 || (p.sites.size() == 1 && ref_q)) {
    const uint32_t q0 = p.sites[0].dynel, q1 = p.sites.size() >= 2 ? p.sites[1].dynel : ref_q;
    uint32_t k = 0;
    while (k < q0 && k < q1 && k < 256 && c[q0 - 1 - k] == c[q1 - 1 - k]) ++k;
    while (k && c[q0 - k] != kLet) --k;  // the common part from its Let on
    for (auto& s : p.sites) {
      if (!k || s.dynel < k || std::memcmp(c + s.dynel - k, c + q0 - k, k) != 0) { p.sites.clear(); break; }
      s.start = s.dynel - k;
    }
  } else {
    p.sites.clear();
  }
  *out = p;
  return true;
}

// Gears 2: the SDK's GEngine path reads Gears 3's layout, so the running GameInfo comes from the object tables (ue3::obj,
// as Gears 2's cheats.cpp opens them): found by a scan when the one kept is gone (a map change), else reused.
// (review) a GameInfo that was destroyed (seamless travel) stays in the table until garbage collection: bDeleteMe skips it
bool Destroyed(uint32_t o) {
  const uint32_t cls = ue3::obj::ClassOf(o);
  const uint32_t mask = ue3::obj::BoolMask(cls, "bDeleteMe");
  const int off = ue3::obj::PropertyOffset(cls, "bDeleteMe");
  return mask && off >= 0 && (ue3::obj::Read32(o + uint32_t(off)) & mask) != 0;
}

std::vector<std::string> CurrentGameClasses(uint32_t* game_out) {
  static uint32_t game = 0;
  static auto next_scan = std::chrono::steady_clock::time_point{};
  std::vector<std::string> out;
  if (!ue3::obj::Ready() && !ue3::obj::Init(gow2::addr::kGNamesVar, gow2::addr::kGObjectsVar)) return out;
  if (game && (!ue3::obj::IsLive(game) || Destroyed(game))) game = 0;
  if (!game && std::chrono::steady_clock::now() >= next_scan) {
    if (const uint32_t gi = ue3::obj::FindClass("GameInfo"))
      for (uint32_t o : ue3::obj::FindInstancesOf(gi))
        if (!Destroyed(o)) { game = o; break; }
    // (review) none (a client in someone else's game): the next full scan only after 5 s
    if (!game) next_scan = std::chrono::steady_clock::now() + std::chrono::seconds(5);
  }
  if (!game) return out;
  for (uint32_t c = ue3::obj::ClassOf(game), g = 0; c && g < 16; c = ue3::obj::SuperOf(c), ++g) out.push_back(ue3::obj::ObjectName(c));
  *game_out = game;
  return out;
}

bool LooksLikeAddBot(const uint8_t* c, uint32_t n) {
  Plan p;
  return n > 64 && FindPlan(c, n, &p) && !p.sites.empty();
}

}  // namespace

void Gow2InstallVersusBotsIfRequested() {
  const int cog = REXCVAR_GET(ue3_bots_cog);
  const int dc = REXCVAR_GET(ue3_bots_difficulty_cog), dl = REXCVAR_GET(ue3_bots_difficulty_locust);
  const bool teams = cog >= 0 && cog <= 9, diff = (dc >= 0 && dc <= 3) || (dl >= 0 && dl <= 3);
  if (!teams && !diff) return;
  std::thread([=] {
    uint8_t* code = nullptr;
    uint32_t n = 0;
    for (int tries = 0; tries < 300 && !code; ++tries) {  // GearGame is loaded with the front end
      code = rex::kernel::xam::net::FindUe3FunctionMatching("AddBot", LooksLikeAddBot, &n);
      if (!code) std::this_thread::sleep_for(std::chrono::seconds(2));
    }
    Plan p;
    if (!code || !FindPlan(code, n, &p)) {
      REXLOG_WARN("versus_bots: GearGameMP_Base.AddBot not found as expected - bots unchanged (GitHub #544)");
      return;
    }
    std::vector<uint8_t> v(code, code + n);  // the old code (it ends in EX_EndOfScript), then the new statements
    std::vector<std::pair<uint32_t, uint32_t>> jumps;  // (statement, new statement)
    const bool do_teams = teams && p.bot_ref;
    if (do_teams) {
      jumps.push_back({p.teams_at, uint32_t(v.size())});
      // TeamIdx = (BotIndex < N) ? 0 : 1
      v.push_back(kLet); v.push_back(kLocal); v.insert(v.end(), code + p.team_ref, code + p.team_ref + kRef);
      v.push_back(kConditional);
      v.push_back(kLessIntInt); v.push_back(kInstance); v.insert(v.end(), code + p.bot_ref, code + p.bot_ref + kRef);
      v.push_back(kIntConstByte); v.push_back(uint8_t(cog)); v.push_back(kEndParms);
      PutBe16(v, 1); v.push_back(kIntZero);
      PutBe16(v, 2); v.push_back(kIntConstByte); v.push_back(1);
      v.push_back(kJump); PutBe16(v, p.teams_end);
    }
    const bool do_diff = diff && !p.sites.empty();
    if (do_diff) {
      for (const auto& s : p.sites) {
        jumps.push_back({s.start, uint32_t(v.size())});
        v.insert(v.end(), code + s.start, code + s.index);  // Let, the left side, 10
        // (TeamIdx == 0) ? cog : locust
        v.push_back(kConditional);
        v.push_back(kEqualIntInt); v.push_back(kLocal); v.insert(v.end(), code + p.team_ref, code + p.team_ref + kRef);
        v.push_back(kIntZero); v.push_back(kEndParms);
        for (int d : {dc, dl}) {
          if (d >= 0 && d <= 3) { PutBe16(v, 2); v.push_back(kIntConstByte); v.push_back(uint8_t(d)); }
          else { PutBe16(v, s.array - s.index); v.insert(v.end(), code + s.index, code + s.array); }
        }
        v.insert(v.end(), code + s.array, code + s.array + 1 + kRef);  // 01 <DifficultyLevels>
        v.push_back(kJump); PutBe16(v, p.diff_end);
      }
    }
    v.push_back(kEnd);
    if (jumps.empty() || v.size() > 65535) {
      REXLOG_WARN("versus_bots: nothing to change (BotIndex {}, {} difficulty statements)", p.bot_ref ? "found" : "missing",
                  p.sites.size());
      return;
    }
    // The new bytes start with the old code unchanged (the swap checks that); the jumps are written after it.
    uint8_t* now = rex::kernel::xam::net::ReplaceUe3FunctionScript(code, v.data(), uint32_t(v.size()));
    if (!now) {
      REXLOG_WARN("versus_bots: AddBot's script could not be replaced - bots unchanged");
      return;
    }
    REXLOG_INFO("versus_bots: AddBot extended (GitHub #544): teams {} (COG bots {}), difficulty COG {} / Locust {} at {} "
                "statement(s) {:X}..; switched on in Versus games only",
                do_teams ? "set" : "game's own", cog, dc, dl, p.sites.size(), p.sites.empty() ? 0u : p.sites[0].start);
    // (review) AddBot also adds Horde, Beast, Wingman and Training Grounds bots (they inherit it; Horde / Beast / Wingman
    // choose teams their own way): the jumps into the new statements are written only while the current game is a
    // GearGameMP_Base that is none of those, and the original first bytes are put back otherwise. Changes happen at map
    // loads; AddBot runs later, once the match starts.
    struct Patch { uint32_t at; uint8_t old[3], jump[3]; };
    std::vector<Patch> patches;
    for (const auto& [at, to] : jumps)
      patches.push_back({at, {now[at], now[at + 1], now[at + 2]}, {kJump, uint8_t(to >> 8), uint8_t(to)}});
    // Switching off while AddBot runs that very statement could leave it half-restored; AddBot runs once a match starts,
    // never during the map load where the game changes. Only the host has a GameInfo: on a client this stays off.
    bool on = false, logged = false;
    for (;; std::this_thread::sleep_for(std::chrono::milliseconds(500))) {
      uint32_t game = 0;
      const auto classes = CurrentGameClasses(&game);
      bool versus = false;
      for (const auto& c : classes) {
        if (c == "GearGameHorde_Base" || c == "GearGameSiege_Base" || c == "GearGameWingman_Base" ||
            c == "GearPartyGame_Base" || c == "GearPreGameLobbyGame_Base" || c == "GearGameFFA_Base") {
          versus = false;  // (Judgment's free-for-all has a team per player)
          break;
        }
        if (c == "GearGameMP_Base") versus = true;
      }
      int32_t tg = -1;
      if (versus && game) {
        const int off = ue3::obj::PropertyOffset(ue3::obj::ClassOf(game), "TrainingGroundsID");
        if (off >= 0) tg = int32_t(ue3::obj::Read32(game + uint32_t(off)));
        if (tg >= 0) versus = false;
      }
      if (versus == on) continue;
      on = versus;
      for (const auto& pt : patches) {  // the opcode byte last when switching on, first when switching off
        const uint8_t* b = on ? pt.jump : pt.old;
        if (on) { now[pt.at + 1] = b[1]; now[pt.at + 2] = b[2]; std::atomic_thread_fence(std::memory_order_seq_cst); now[pt.at] = b[0]; }
        else { now[pt.at] = b[0]; std::atomic_thread_fence(std::memory_order_seq_cst); now[pt.at + 1] = b[1]; now[pt.at + 2] = b[2]; }
      }
      if (!logged || on) REXLOG_INFO("versus_bots: {} ({})", on ? "on" : "off", classes.empty() ? "no game" : classes[0]);
      logged = true;
    }
  }).detach();
}
