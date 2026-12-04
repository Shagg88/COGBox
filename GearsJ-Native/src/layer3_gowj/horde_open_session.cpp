// Layer 3 (Gears of War: Judgment): a public Survival / Overwhelm match you host stays open to other players - the Gears 3
// option of GitHub #558, for Judgment (0.7.3 parity). Our code (MIT).
//
// The same GearPartyGame_Base.ShrinkSessionSizeToPartyMembers as Gears 3 (player's own decompiled GearGame: identical,
// 250 bytes): right after a hosted public session is created it sets the public slots to the players already in it,
// so a solo host's co-op match is closed to everyone. With --gowj_horde_open_session that shrink is skipped while the
// game type is one of Judgment's wave modes. Judgment's LobbyHasEnoughPlayers names two of them - `bIsTrainingGrounds
// || IsOverwhelmGametype() || IsHordeGametype()` (Gears 3: training grounds || Horde) - so both calls are copied from
// there and either one skips the shrink. How (SDK patch 148): as Gears 3's horde_open_session.cpp - the test becomes a
// jump to statements appended after the old code: `if (IsOverwhelmGametype()) goto end`, `if (IsHordeGametype()) goto
// end`, the original test (copied), then a jump back into the body. Nothing is changed when a shape is not found.
// Judgment's object references and names are 8 bytes in memory, as Gears 3's.

#include <atomic>
#include <chrono>
#include <cstring>
#include <thread>
#include <vector>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/kernel/xam/net/ue3_script.h>

REXCVAR_DEFINE_BOOL(gowj_horde_open_session, false, "Judgment",
                    "A public Survival / Overwhelm match you host keeps its free slots open, so others can find and join "
                    "it (the Gears 3 option of GitHub #558). Experimental");

namespace {

constexpr uint32_t kRef = 8, kName = 8;
constexpr uint8_t kLocal = 0x00, kInstance = 0x01, kJump = 0x06, kJumpIfNot = 0x07, kEndParms = 0x16, kSkip = 0x18,
                  kVirtual = 0x1B, kBoolVar = 0x2D, kNone = 0x2A, kEnd = 0x53, kNeObj = 0x77, kNot = 0x81,
                  kAndAnd = 0x82, kOrOr = 0x84;

uint16_t Be16(const uint8_t* p) { return uint16_t(p[0] << 8 | p[1]); }
void PutBe16(std::vector<uint8_t>& v, uint32_t x) { v.push_back(uint8_t(x >> 8)); v.push_back(uint8_t(x)); }

// LobbyHasEnoughPlayers: `07 hh ll 84 84 2D 01 <bIsTrainingGrounds> 18 <len> 1B <IsOverwhelmGametype> 16 16 18 <len> 1B
// <IsHordeGametype> 16 16` (Gears 3: one 84 and only the Horde call).
bool FindIsHorde(const uint8_t* c, uint32_t n, uint8_t overwhelm[kName], uint8_t horde[kName]) {
  for (uint32_t i = 0; i + 7 + kRef + 3 + 1 + kName + 2 + 3 + 1 + kName + 2 <= n; ++i) {
    if (c[i] != kJumpIfNot || c[i + 3] != kOrOr || c[i + 4] != kOrOr || c[i + 5] != kBoolVar || c[i + 6] != kInstance) continue;
    const uint32_t s = i + 7 + kRef;   // 18 <len> 1B <IsOverwhelmGametype> 16 16
    if (c[s] != kSkip || c[s + 3] != kVirtual || c[s + 4 + kName] != kEndParms || c[s + 5 + kName] != kEndParms) continue;
    const uint32_t t = s + 6 + kName;   // 18 <len> 1B <IsHordeGametype> 16 16
    if (c[t] != kSkip || c[t + 3] != kVirtual || c[t + 4 + kName] != kEndParms || c[t + 5 + kName] != kEndParms) continue;
    if (overwhelm) std::memcpy(overwhelm, c + s + 4, kName);
    if (horde) std::memcpy(horde, c + t + 4, kName);
    return true;
  }
  return false;
}
bool AcceptLobby(const uint8_t* c, uint32_t n) { return FindIsHorde(c, n, nullptr, nullptr); }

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

void GowjInstallHordeOpenSessionIfRequested() {
  if (!REXCVAR_GET(gowj_horde_open_session)) return;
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
    uint8_t is_overwhelm[kName], is_horde[kName];
    Test t;
    if (!code || !lobby || !FindIsHorde(lobby, ln, is_overwhelm, is_horde) || !FindTest(code, n, &t)) {
      REXLOG_WARN("gowj_horde_open_session: GearPartyGame_Base scripts not found as expected - unchanged (GitHub #558)");
      return;
    }
    const uint32_t end = Be16(code + t.at + 1);
    std::vector<uint8_t> v(code, code + n);   // the old code (ends in 53), then:
    const uint32_t block = uint32_t(v.size());
    // if (IsOverwhelmGametype()) goto end; if (IsHordeGametype()) goto end   (each == if !(!X()) goto end)
    for (const uint8_t* name : {is_overwhelm, is_horde}) {
      v.push_back(kJumpIfNot); PutBe16(v, end);
      v.push_back(kNot); v.push_back(kVirtual); v.insert(v.end(), name, name + kName);
      v.push_back(kEndParms); v.push_back(kEndParms);
    }
    // the original test, then back into the body
    v.insert(v.end(), code + t.at, code + t.cond_end);
    v.push_back(kJump); PutBe16(v, t.cond_end);
    v.push_back(kEnd);
    uint8_t* now = net::ReplaceUe3FunctionScript(code, v.data(), uint32_t(v.size()));
    if (!now) {
      REXLOG_WARN("gowj_horde_open_session: the script could not be replaced - unchanged");
      return;
    }
    // the jump: target first, then the token (the game thread may run this function at any time)
    now[t.at + 1] = uint8_t(block >> 8);
    now[t.at + 2] = uint8_t(block);
    std::atomic_thread_fence(std::memory_order_seq_cst);
    now[t.at] = kJump;
    REXLOG_INFO("gowj_horde_open_session: a hosted public Survival / Overwhelm session keeps its free slots (as Gears 3, GitHub #558; "
                "ShrinkSessionSizeToPartyMembers test at {:X})", t.at);
  }).detach();
}
