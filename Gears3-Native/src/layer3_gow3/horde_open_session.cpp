// Layer 3 (Gears of War 3): GitHub #558 - a public Horde match you host stays open to other players. Our code (MIT).
//
// Public matchmaking (GearPartyGame_Base, from the player's own decompiled GearGame): Horde needs no minimum
// (LobbyHasEnoughPlayers is true for Horde), and when the short search finds no partial party the host creates its own
// session with room for the playlist's team (CreatePlayerVersusMatch: NumPublicConnections = team size x count). But
// right after the session is created (OnCreatePlayerVersusMatchComplete, and the co-op path's OnCreateCoopMatchComplete)
// ShrinkSessionSizeToPartyMembers('Game') sets its public slots to the players already in it - one for a solo player.
// The session then has no open slot: searches skip it, and Horde's AtCapacity (players >= public + private slots)
// refuses anyone who would join. With --gow3_horde_open_session, that shrink is skipped while the game type is Horde,
// so the slots the game created stay open (GearGameHorde_Base.PostLogin already puts a newcomer on the COG team).
//
// How (SDK patch 148, as versus_bots.cpp): the function gets a longer bytecode. Its `if !(GameSettings != None &&
// GameSettings.NumPublicConnections != PRIArray.Length) goto end` becomes a jump to new statements appended after the
// old code: `if (IsHordeGametype()) goto end`, then the original test (copied), then a jump back into the body.
// IsHordeGametype()'s call is copied from GearPartyGame_Base.LobbyHasEnoughPlayers. Nothing is changed when a shape
// is not found. Gears 3's object references and names are 8 bytes in memory.

#include <atomic>
#include <chrono>
#include <cstring>
#include <thread>
#include <vector>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/kernel/xam/net/ue3_script.h>

REXCVAR_DEFINE_BOOL(gow3_horde_open_session, false, "Gears3",
                    "GitHub #558: a public Horde match you host keeps its free slots open, so others can find and join "
                    "it (the game shrinks the session to the players already in it). Experimental");

namespace {

constexpr uint32_t kRef = 8, kName = 8;
constexpr uint8_t kLocal = 0x00, kInstance = 0x01, kJump = 0x06, kJumpIfNot = 0x07, kEndParms = 0x16, kSkip = 0x18,
                  kVirtual = 0x1B, kBoolVar = 0x2D, kNone = 0x2A, kEnd = 0x53, kNeObj = 0x77, kNot = 0x81,
                  kAndAnd = 0x82, kOrOr = 0x84;

uint16_t Be16(const uint8_t* p) { return uint16_t(p[0] << 8 | p[1]); }
void PutBe16(std::vector<uint8_t>& v, uint32_t x) { v.push_back(uint8_t(x >> 8)); v.push_back(uint8_t(x)); }

// LobbyHasEnoughPlayers: `07 hh ll 84 2D 01 <bIsTrainingGrounds> 18 <len> 1B <IsHordeGametype> 16 16`.
bool FindIsHorde(const uint8_t* c, uint32_t n, uint8_t name[kName]) {
  for (uint32_t i = 0; i + 4 + kRef + 3 + 1 + kName + 2 <= n; ++i) {
    if (c[i] != kJumpIfNot || c[i + 3] != kOrOr || c[i + 4] != kBoolVar || c[i + 5] != kInstance) continue;
    const uint32_t s = i + 6 + kRef;
    if (c[s] != kSkip || c[s + 3] != kVirtual || c[s + 4 + kName] != kEndParms || c[s + 5 + kName] != kEndParms) continue;
    if (name) std::memcpy(name, c + s + 4, kName);
    return true;
  }
  return false;
}
bool AcceptLobby(const uint8_t* c, uint32_t n) { return FindIsHorde(c, n, nullptr); }

// ShrinkSessionSizeToPartyMembers: the test `07 <end> 82 77 00 <GameSettings> 2A 16 18 <len> <len bytes> 16`.
struct Test { uint32_t at = 0, cond_end = 0; };
bool FindTest(const uint8_t* c, uint32_t n, Test* out) {
  for (uint32_t i = 0; i + 7 + kRef + 3 <= n; ++i) {
    if (c[i] != kJumpIfNot || c[i + 3] != kAndAnd || c[i + 4] != kNeObj || c[i + 5] != kLocal) continue;
    const uint32_t k = i + 6 + kRef;
    if (c[k] != kNone || c[k + 1] != kEndParms || c[k + 2] != kSkip) continue;
    const uint32_t e = k + 5 + Be16(c + k + 3);   // after the second operand
    if (e >= n || c[e] != kEndParms || Be16(c + i + 1) > n) continue;
    if (out) { out->at = i; out->cond_end = e + 1; }
    return true;
  }
  return false;
}
bool AcceptShrink(const uint8_t* c, uint32_t n) { return n < 400 && FindTest(c, n, nullptr); }

}  // namespace

void Gow3InstallHordeOpenSessionIfRequested() {
  if (!REXCVAR_GET(gow3_horde_open_session)) return;
  std::thread([] {
    namespace net = rex::kernel::xam::net;
    uint8_t* code = nullptr;
    uint8_t* lobby = nullptr;
    uint32_t n = 0, ln = 0;
    for (int tries = 0; tries < 300 && (!code || !lobby); ++tries) {   // GearGame is loaded with the front end
      if (!lobby) lobby = net::FindUe3FunctionMatching("LobbyHasEnoughPlayers", AcceptLobby, &ln);
      if (!code) code = net::FindUe3FunctionMatching("ShrinkSessionSizeToPartyMembers", AcceptShrink, &n);
      if (!code || !lobby) std::this_thread::sleep_for(std::chrono::seconds(2));
    }
    uint8_t is_horde[kName];
    Test t;
    if (!code || !lobby || !FindIsHorde(lobby, ln, is_horde) || !FindTest(code, n, &t)) {
      REXLOG_WARN("gow3_horde_open_session: GearPartyGame_Base scripts not found as expected - unchanged (GitHub #558)");
      return;
    }
    const uint32_t end = Be16(code + t.at + 1);
    std::vector<uint8_t> v(code, code + n);   // the old code (ends in 53), then:
    const uint32_t block = uint32_t(v.size());
    // if (IsHordeGametype()) goto end   ==  if !(!IsHordeGametype()) goto end
    v.push_back(kJumpIfNot); PutBe16(v, end);
    v.push_back(kNot); v.push_back(kVirtual); v.insert(v.end(), is_horde, is_horde + kName);
    v.push_back(kEndParms); v.push_back(kEndParms);
    // the original test, then back into the body
    v.insert(v.end(), code + t.at, code + t.cond_end);
    v.push_back(kJump); PutBe16(v, t.cond_end);
    v.push_back(kEnd);
    uint8_t* now = net::ReplaceUe3FunctionScript(code, v.data(), uint32_t(v.size()));
    if (!now) {
      REXLOG_WARN("gow3_horde_open_session: the script could not be replaced - unchanged");
      return;
    }
    // the jump: target first, then the token (the game thread may run this function at any time)
    now[t.at + 1] = uint8_t(block >> 8);
    now[t.at + 2] = uint8_t(block);
    std::atomic_thread_fence(std::memory_order_seq_cst);
    now[t.at] = kJump;
    REXLOG_INFO("gow3_horde_open_session: a hosted public Horde session keeps its free slots (GitHub #558; "
                "ShrinkSessionSizeToPartyMembers test at {:X})", t.at);
  }).detach();
}
