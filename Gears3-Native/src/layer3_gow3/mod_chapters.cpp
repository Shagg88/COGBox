// Layer 3 (Gears of War 3, disc XEX or Title Update 6): new campaign chapters and the content packages mods need. From
// KiltedKernel's Gears 3 port (runtime/ue3/campaign_chapters.cpp and content_packages.cpp there), where the trilogy
// (Gears 1 and 2 campaigns converted into Gears 3 mods) runs on them. Our code (MIT).
//
// Chapters 32-49. Gears 3 starts a chapter as GearGame_P?chapter=N (the launcher's --ue3_launch, or the Select Chapter
// menu), and native code loads the map named by Default__GearTypes.ChapterLevelNames[N]: 31 FNames in GearGame.xxx, up
// to CHAP_Gameover. The menu lists chapters from config ([ChapterN GearCampaignChapterData] in Xbox360-GearGame.ini;
// their MapName is shown, not loaded). EChapterPoint reserves CHAP_DLC_1..18 (32..49) for downloadable campaigns. So a
// chapter N >= 32 a mod declares in config (a config fragment, ue3/mod_extras.h) gets its MapName put into
// ChapterLevelNames[N] here, on the game thread: GearGame.xxx stays the disc's. FName construction: the game's own
// FName::FName(FName* out r3, const TCHAR* name r4 (UTF-16BE), EFindName r5 = 1 FNAME_Add), run through the dispatcher.
// While a new chapter's map is loaded:
//  - its number is kept in GearGameSP_Base.CurrentChapter and GearGRI_SP.ChapterNum (a load from a checkpoint has none:
//    Restart Chapter loaded the prologue);
//  - a checkpoint load streams back the sections the map had loaded at the save (a converted chapter streams by its
//    Kismet alone, and every LevelStreamingKismet is unloaded by the load);
//  - objects the chapter lists in Kismet object lists named Trilogy* join the root set (garbage collection over a
//    checkpoint load otherwise dropped shared textures and character classes).
// Content packages (mod.ini content = MPCH_COGMarcusG2MP_SF, ...): the game's own seekfree packages a mod's levels import
// but the game would not load there (a multiplayer character in the campaign), loaded once the engine is up through
// UObject::LoadPackageAsync(const FString& r3, callback r4, user data r5, const FGuid* r6, FName type r7) and kept: the
// package's own objects (Outer = the package) join the root set.
// --gow3_mod_chapters=false turns all of it off.
#include <climits>
#include <cmath>
#include <cstdint>
#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/logging/macros.h>
#include <rex/runtime.h>
#include <rex/system/function_dispatcher.h>
#include <rex/system/thread_state.h>
#include <rex/system/xmemory.h>

#include <ue3/mod_extras.h>
#include <ue3/objects.h>

#include "gow3_addresses.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

// Which rule UIScene_Pause.ShouldOptionBeDisabled's squad-slot check uses now (read by checkpoint_stream.cpp's #309
// log): 0 the game's own (TU6: every slot needs a pawn class and an owner), 1 the mods' (only slots with a pawn class
// need an owner), 2 no squad-slot check in the function (the base disc).
std::atomic<int> g_gow3ReloadRule{0};

REXCVAR_DEFINE_BOOL(gow3_mod_chapters, true, "Gears3",
                    "Mods' campaign chapters (32-49) and content packages (KiltedKernel's mod support)");
REXCVAR_DEFINE_BOOL(gow3_mod_content_packages, true, "Gears3",
                    "Load the content packages mods name (mod.ini content = ...); false to test without them");
REXCVAR_DEFINE_BOOL(gow3_mod_file_log, false, "Gears3",
                    "Developers: log every package and texture cache the game opens (to see where a mod's chapter stops loading)");

// layer 2 shader_prebuild.cpp: the one file-open observer, with a listener chained after it
void Ue3ShaderPrebuildChainFileOpened(void (*listener)(std::string_view, const std::filesystem::path*));

namespace {
namespace obj = ue3::obj;
constexpr int kFirstChapter = 32, kLastChapter = 49;

std::map<int, std::string> g_chapters;      // chapter number -> map name
std::atomic<uint32_t> g_types{0};           // Default__GearTypes, once found
std::atomic<bool> g_tableDone{false};
std::atomic<uint32_t> g_chapterGame{0};     // the GearGameSP_Base while a new chapter's map is loaded
std::atomic<int> g_chapterCap{0};           // its campaign's MaxPlayers (0: the game's 4)
std::atomic<bool> g_restore{false};         // a checkpoint has loaded: its sections back, on the game thread
std::atomic<bool> g_started{false};
int g_maxAct = -1;                          // the highest ActNum a mod's config declares (acts count from 0)
std::atomic<bool> g_actCapDone{false};

rex::memory::Memory* Mem() { return rex::Runtime::instance()->memory(); }
uint32_t Alloc(uint32_t size) { return Mem()->SystemHeapAlloc(size); }
void Put16(uint32_t a, uint16_t v) { *Mem()->TranslateVirtual<uint16_t*>(a) = __builtin_bswap16(v); }

// a guest function on this (guest) thread, its registers restored after
uint64_t CallGuest(uint32_t address, std::initializer_list<uint64_t> args) {
  auto* ts = rex::runtime::ThreadState::Get();
  auto* fd = rex::Runtime::instance()->function_dispatcher();
  if (!ts || !fd) return 0;
  std::vector<uint64_t> a(args);
  return fd->ExecuteTrap(ts, address, a.data(), a.size());
}

// ---- the chapters mods declare --------------------------------------------------------------------------------------

// the packed config the game reads: the mods' merged copy when there is one (ue3/mod_extras.h), else the game's
void ReadChapters() {
  auto* rt = rex::Runtime::instance();
  std::filesystem::path path = rt->user_data_root() / "mod-config" / "Coalesced_INT.bin";
  std::error_code ec;
  if (!std::filesystem::is_regular_file(path, ec)) return;   // no mod has config fragments: no new chapters
  std::ifstream f(path, std::ios::binary);
  const std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), {});
  size_t p = 0;
  bool ok = true;
  auto i32 = [&]() -> int32_t {
    if (p + 4 > d.size()) { ok = false; return 0; }
    const int32_t v = int32_t(uint32_t(d[p]) << 24 | uint32_t(d[p + 1]) << 16 | uint32_t(d[p + 2]) << 8 | d[p + 3]);
    p += 4;
    return v;
  };
  auto str = [&]() -> std::string {
    const int32_t n = i32();
    std::string s;
    if (n > 0) {
      if (p + size_t(n) > d.size()) { ok = false; return s; }
      s.assign(reinterpret_cast<const char*>(&d[p]), size_t(n) - 1);
      p += size_t(n);
    } else if (n < 0) {
      const size_t units = size_t(-int64_t(n));
      if (p + 2 * units > d.size()) { ok = false; return s; }
      for (size_t i = 0; i + 1 < units; i++) {
        const uint16_t c = uint16_t(d[p + 2 * i] | d[p + 2 * i + 1] << 8);
        s += c < 128 ? char(c) : '?';
      }
      p += 2 * units;
    }
    return s;
  };
  const int32_t files = i32();
  for (int32_t fi = 0; fi < files && ok; fi++) {
    str();
    const int32_t sections = i32();
    for (int32_t si = 0; si < sections && ok; si++) {
      const std::string sec = str();
      const int32_t keys = i32();
      int num = -1;
      if (sec.rfind("Chapter", 0) == 0 && sec.find(" GearCampaignChapterData") != std::string::npos) num = atoi(sec.c_str() + 7);
      const bool act = sec.rfind("Act", 0) == 0 && sec.find(" GearCampaignActData") != std::string::npos;
      for (int32_t k = 0; k < keys && ok; k++) {
        const std::string key = str(), value = str();
        if (num >= kFirstChapter && num <= kLastChapter && key == "MapName" && !value.empty()) g_chapters[num] = value;
        if (act && key == "ActNum" && !value.empty()) g_maxAct = std::max(g_maxAct, atoi(value.c_str()));
      }
    }
  }
  if (!ok) REXLOG_WARN("mod chapters: {} unreadable", rex::path_to_utf8(path));
  for (auto& [n, m] : g_chapters) REXLOG_INFO("mod chapters: chapter {} -> {}", n, m);
}

// an FName (index, number) for a string, through the game's own constructor (game thread)
void MakeName(const std::string& s, uint32_t& index, uint32_t& number) {
  static uint32_t out = 0, text = 0;
  if (!out) { out = Alloc(8); text = Alloc(256); }
  const size_t n = std::min<size_t>(s.size(), 120);
  for (size_t i = 0; i < n; i++) Put16(text + 2 * uint32_t(i), uint16_t(uint8_t(s[i])));
  Put16(text + 2 * uint32_t(n), 0);
  CallGuest(gow3::addr::kFNameCtor, {out, text, 1});
  index = obj::Read32(out);
  number = obj::Read32(out + 4);
}

// ChapterLevelNames grown to the last new chapter, the new chapters' maps in it (game thread, once). False while the
// class isn't ready yet (its properties are linked a little after its default object exists): asked again later.
bool FillChapterTable() {
  const uint32_t types = g_types;
  const int off = obj::PropertyOffset(obj::ClassOf(types), "ChapterLevelNames");
  if (off < 0) return false;
  const uint32_t arr = types + uint32_t(off);
  const uint32_t oldData = obj::Read32(arr), oldCount = obj::Read32(arr + 4);
  const uint32_t count = std::max<uint32_t>(oldCount, uint32_t(g_chapters.rbegin()->first + 1));
  const uint32_t data = Alloc(8 * count);
  for (uint32_t k = 0; k < count; k++) {
    const bool old = k < oldCount && oldData;
    obj::Write32(data + 8 * k, old ? obj::Read32(oldData + 8 * k) : 0);  // 'None' in the gap (CHAP_Gameover...)
    obj::Write32(data + 8 * k + 4, old ? obj::Read32(oldData + 8 * k + 4) : 0);
  }
  for (auto& [n, map] : g_chapters) {
    uint32_t index = 0, number = 0;
    MakeName(map, index, number);
    obj::Write32(data + 8 * uint32_t(n), index);
    obj::Write32(data + 8 * uint32_t(n) + 4, number);
    REXLOG_INFO("mod chapters: ChapterLevelNames[{}] = {} (name {} {})", n, obj::Name(index), index, number);
  }
  obj::Write32(arr, data);
  obj::Write32(arr + 4, count);
  obj::Write32(arr + 8, count);
  REXLOG_INFO("mod chapters: {} chapter maps (was {})", count, oldCount);
  return true;
}

// ---- [ClassDefaults]: class defaults a campaign's chapters play with ----------------------------------------------
// mod.ini `[ClassDefaults] Class.Property = value` (bool true/false, int, float with a '.', byte 0-255): written into
// Default__Class (and every live instance of the class) when one of the campaign's chapter maps loads, and the old
// values put back when another map loads. Spawned actors copy their class default, so the next spawn has it.
// The trilogy: GearPawn_COGMarcusG2MP.bForceStretchToMarcusSkeleton = false - the multiplayer base forces
// AnimRotationOnly 2 (every animation rotation only, for skeletons other than Marcus's) where the campaign classes use
// 1 (each AnimSet's own setting); the classic Marcus is Marcus's skeleton, and his arms twitched in the radio stance.
// 0.6.0 review: only the class default is put back - live instances die with their map (their memory may hold
// something else by then); restored newest first, so two edits of one word come back right.
struct Applied { uint32_t at; uint32_t mask; uint32_t old; bool byte; uint32_t def; std::string cls; };   // mask 0: the whole word / byte
std::vector<Applied> g_applied;

void RestoreClassDefaults() {
  for (auto it = g_applied.rbegin(); it != g_applied.rend(); ++it) {
    const Applied& a = *it;
    // the class default still where it was (a chapter's own class may have been unloaded and its memory reused)
    if (obj::FindObject(("Default__" + a.cls).c_str()) != a.def) continue;
    if (a.mask) obj::Write32(a.at, (obj::Read32(a.at) & ~a.mask) | (a.old & a.mask));
    else if (a.byte) obj::Write8(a.at, uint8_t(a.old));
    else obj::Write32(a.at, a.old);
  }
  if (!g_applied.empty()) REXLOG_INFO("mod_api: class defaults: {} restored", g_applied.size());
  g_applied.clear();
}

// the whole text a number (no "1.5abc")
template <class F>
bool ParseAll(const std::string& v, F parse) {
  try {
    size_t pos = 0;
    parse(v, &pos);
    while (pos < v.size() && std::isspace(uint8_t(v[pos]))) pos++;
    return pos == v.size() && !v.empty();
  } catch (const std::exception&) {
    return false;
  }
}

void ApplyClassDefaults(const std::string& map) {
  RestoreClassDefaults();
  for (const ue3::ClassDefaultEdit& e : ue3::ModClassDefaultsForMap(map)) {
    const uint32_t cls = obj::FindClass(e.cls.c_str());
    const uint32_t def = obj::FindObject(("Default__" + e.cls).c_str());
    const int off = cls ? obj::PropertyOffset(cls, e.prop.c_str()) : -1;
    if (!cls || !def || off < 0) {
      REXLOG_WARN("mod_api: class defaults: {}.{} - {} not found", e.cls, e.prop, !cls || !def ? "class" : "property");
      continue;
    }
    // the property's own type decides (an object reference or a name is never written)
    const std::string type = obj::PropertyType(cls, e.prop.c_str());
    const uint32_t mask = type == "BoolProperty" ? obj::BoolMask(cls, e.prop.c_str()) : 0;
    std::string low = e.value;
    for (char& c : low) c = char(std::tolower(uint8_t(c)));
    while (!low.empty() && std::isspace(uint8_t(low.back()))) low.pop_back();
    uint32_t word = 0;
    bool ok = true;
    if (type == "BoolProperty") {
      ok = mask != 0 && (low == "true" || low == "1" || low == "false" || low == "0");
      word = (low == "true" || low == "1") ? mask : 0;
    } else if (type == "ByteProperty") {
      long v = -1;
      ok = ParseAll(e.value, [&](const std::string& s, size_t* p) { v = std::stol(s, p); }) && v >= 0 && v <= 255;
      word = uint32_t(v);
    } else if (type == "IntProperty") {
      long long v = 0;
      ok = ParseAll(e.value, [&](const std::string& s, size_t* p) { v = std::stoll(s, p); }) && v >= INT32_MIN && v <= INT32_MAX;
      word = uint32_t(int32_t(v));
    } else if (type == "FloatProperty") {
      float f = 0;
      ok = ParseAll(e.value, [&](const std::string& s, size_t* p) { f = std::stof(s, p); }) && std::isfinite(f);
      std::memcpy(&word, &f, 4);
    } else {
      REXLOG_WARN("mod_api: class defaults: {}.{} is a {} - only bool, byte, int and float properties can be set", e.cls, e.prop,
                  type.empty() ? "property of unknown type" : type);
      continue;
    }
    if (!ok) {
      REXLOG_WARN("mod_api: class defaults: {}.{} = {} - not a valid {}", e.cls, e.prop, e.value, type);
      continue;
    }
    std::vector<uint32_t> targets{def};
    for (uint32_t o : obj::FindInstancesOf(cls)) targets.push_back(o);
    int written = 0;
    for (uint32_t o : targets) {
      const uint32_t at = o + uint32_t(off);
      const uint32_t old = obj::Read32(at);
      bool w;
      if (mask) w = obj::Write32(at, (old & ~mask) | word);
      else if (type == "ByteProperty") w = obj::Write8(at, uint8_t(word));
      else w = obj::Write32(at, word);
      if (w) written++;
      if (w && o == def) g_applied.push_back({at, mask, type == "ByteProperty" ? old >> 24 : old, type == "ByteProperty", def, e.cls});
    }
    REXLOG_INFO("mod_api: class defaults: {}.{} = {} ({} of {} objects)", e.cls, e.prop, e.value, written, targets.size());
  }
}

// ---- while a new chapter's map is loaded ----------------------------------------------------------------------------

void ChapterKeeper() {
  uint32_t lastGame = 0;
  int chapter = -1;
  for (;;) {
    std::this_thread::sleep_for(std::chrono::seconds(2));
    if (!g_tableDone || g_chapters.empty() || !obj::Ready()) continue;
    if (static int t = 0; ++t % 5 == 0 && !g_chapterGame)   // (every 10 s until a chapter map is seen)
      for (auto& [n, map] : g_chapters) {
        const uint32_t p = obj::FindObject(map.c_str());
        REXLOG_INFO("mod chapters: chapter {} map {} {}", n, map, p ? "in memory (class " + obj::ObjectName(obj::ClassOf(p)) + ")" : "not loaded");
      }
    static uint32_t gameClass = 0, griClass = 0;   // (looked up until found: GearGame's classes load after boot)
    if (!gameClass) gameClass = obj::FindClass("GearGameSP_Base");
    if (!griClass) griClass = obj::FindClass("GearGRI_SP");
    if (!gameClass) continue;
    const auto games = obj::FindInstancesOf(gameClass);
    const uint32_t game = games.empty() ? 0 : games.front();
    if (!game) {
      if (lastGame) RestoreClassDefaults();
      lastGame = 0; g_chapterGame = 0; g_chapterCap = 0;
      continue;
    }
    if (game != lastGame) {  // a new map: which chapter's (its package loaded)
      lastGame = game;
      chapter = -1;
      for (auto& [n, map] : g_chapters)
        if (const uint32_t p = obj::FindObject(map.c_str()); p && obj::ObjectName(obj::ClassOf(p)) == "Package") chapter = n;
      g_chapterGame = chapter >= 0 ? game : 0;
      g_chapterCap = chapter >= 0 ? ue3::ModMaxPlayersForMap(g_chapters[chapter]) : 0;
      ApplyClassDefaults(chapter >= 0 ? g_chapters[chapter] : std::string());
      uint32_t top = game;
      for (int k = 0; k < 8 && obj::Read32(top + 40); k++) top = obj::Read32(top + 40);
      REXLOG_INFO("mod chapters: map {} loaded{}", obj::ObjectName(top), chapter >= 0 ? " (chapter " + std::to_string(chapter) + "'s)" : "");
    }
    if (chapter < 0) continue;
    static const int off = obj::PropertyOffset(gameClass, "CurrentChapter"), size = obj::PropertySize(gameClass, "CurrentChapter");
    if (off < 0 || (size != 1 && size != 4)) continue;
    const uint32_t at = game + uint32_t(off);
    const uint32_t cur = size == 4 ? obj::Read32(at) : obj::Read32(at) >> 24;
    if (cur != uint32_t(chapter)) {
      REXLOG_INFO("mod chapters: the game's chapter {} -> {} (the map is chapter {}'s)", cur, chapter, chapter);
      if (size == 4) obj::Write32(at, uint32_t(chapter));
      else obj::Write8(at, uint8_t(chapter));
    }
    if (griClass)
      for (uint32_t gri : obj::FindInstancesOf(griClass)) {
        static const int goff = obj::PropertyOffset(griClass, "ChapterNum"), gsize = obj::PropertySize(griClass, "ChapterNum");
        if (goff < 0) continue;
        if (gsize == 4) obj::Write32(gri + uint32_t(goff), uint32_t(chapter));
        else if (gsize == 1) obj::Write8(gri + uint32_t(goff), uint8_t(chapter));
      }
  }
}

struct Section { bool loaded = false, visible = false; };
using Sections = std::map<uint32_t, Section>;  // by LevelStreamingKismet
std::mutex g_sectionsMutex;
Sections g_atSave, g_beforeLoad;
bool g_atStart = true;  // no checkpoint saved since the chapter started

struct StreamingProps {
  uint32_t cls = 0;
  int name = -1, loaded = -1, visible = -1, block = -1;
  uint32_t loadedMask = 0, visibleMask = 0, blockMask = 0;
  bool Find() {
    if (cls) return name >= 0 && loaded >= 0 && visible >= 0 && loadedMask && visibleMask;
    cls = obj::FindClass("LevelStreamingKismet");
    if (!cls) return false;
    name = obj::PropertyOffset(cls, "PackageName");
    loaded = obj::PropertyOffset(cls, "bShouldBeLoaded");
    loadedMask = obj::BoolMask(cls, "bShouldBeLoaded");
    visible = obj::PropertyOffset(cls, "bShouldBeVisible");
    visibleMask = obj::BoolMask(cls, "bShouldBeVisible");
    block = obj::PropertyOffset(cls, "bShouldBlockOnLoad");
    blockMask = obj::BoolMask(cls, "bShouldBlockOnLoad");
    return name >= 0 && loaded >= 0 && visible >= 0 && loadedMask && visibleMask;
  }
  Section Read(uint32_t ls) const {
    return {(obj::Read32(ls + uint32_t(loaded)) & loadedMask) != 0, (obj::Read32(ls + uint32_t(visible)) & visibleMask) != 0};
  }
  std::string NameOf(uint32_t ls) const { return obj::Name(obj::Read32(ls + uint32_t(name))); }
} g_sp;

std::string List(const Sections& sections) {
  std::string list;
  for (auto& [ls, s] : sections)
    if (s.loaded || s.visible) list += " " + g_sp.NameOf(ls) + (s.visible ? "" : "(hidden)");
  return list;
}

void CheckpointStreaming() {
  uint32_t lastGame = 0, lastVisMan = 0, pc = 0;
  float lastSave = 0;
  std::vector<uint32_t> streams;
  int ticks = 0;
  for (;;) {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    const uint32_t game = g_chapterGame;
    if (!game) { lastGame = 0; continue; }
    static const uint32_t gameClass = obj::FindClass("GearGameSP_Base"), pcClass = obj::FindClass("GearPC");
    static const int visManOff = obj::PropertyOffset(gameClass, "AIVisMan");
    static const int saveTimeOff = pcClass ? obj::PropertyOffset(pcClass, "LastCheckpointSaveTime") : -1;
    if (visManOff < 0 || saveTimeOff < 0 || !g_sp.Find()) {
      static bool warned = false;
      if (!warned) REXLOG_WARN("mod chapters: checkpoint streaming off (properties not found)");
      warned = true;
      continue;
    }
    const bool start = game != lastGame;
    if (start || ++ticks % 20 == 0) {
      const auto pcs = obj::FindInstancesOf(pcClass);
      pc = pcs.empty() ? 0 : pcs.front();
      streams = obj::FindInstancesOf(g_sp.cls);
    }
    const uint32_t visMan = obj::Read32(game + uint32_t(visManOff));
    const float saveTime = pc ? obj::ReadFloat(pc + uint32_t(saveTimeOff)) : 0.f;
    Sections now;
    bool anyVisible = false;
    for (uint32_t ls : streams) {
      now[ls] = g_sp.Read(ls);
      anyVisible |= now[ls].visible;
    }
    std::lock_guard lock(g_sectionsMutex);
    if (start) {
      lastGame = game;
      lastVisMan = visMan;
      g_beforeLoad.clear();
      g_atSave = now;
      g_atStart = true;
      lastSave = saveTime;
      REXLOG_INFO("mod chapters: {} sections; at the start:{}", streams.size(), List(now));
    } else if (pc && saveTime != lastSave && saveTime > 0) {
      lastSave = saveTime;
      g_atSave = now;
      g_atStart = false;
      REXLOG_INFO("mod chapters: checkpoint saved with{}", List(now));
    }
    if (visMan && visMan != lastVisMan) {  // a checkpoint loaded (GearGameSP_Base makes a new AIVisMan)
      lastVisMan = visMan;
      g_restore = true;
    } else if (anyVisible) {
      g_beforeLoad = now;  // (not once the load has cleared them)
    }
  }
}

void RestoreSections() {  // game thread
  Sections sections;
  {
    std::lock_guard lock(g_sectionsMutex);
    sections = g_atSave;
    if (g_atStart)  // the chapter's first checkpoint: its start again, shown (its opening then plays again)
      for (auto& [ls, s] : sections) s.visible |= s.loaded;
    else
      for (auto& [ls, s] : g_beforeLoad) {
        sections[ls].loaded |= s.loaded;
        sections[ls].visible |= s.visible;
      }
  }
  auto set = [](uint32_t ls, int off, uint32_t mask, bool on) {
    if (off < 0 || !mask) return;
    const uint32_t v = obj::Read32(ls + uint32_t(off));
    obj::Write32(ls + uint32_t(off), on ? (v | mask) : (v & ~mask));
  };
  for (auto& [ls, s] : sections) {
    if (!s.loaded && !s.visible) continue;
    if (!obj::IsA(ls, g_sp.cls)) continue;  // (gone)
    set(ls, g_sp.loaded, g_sp.loadedMask, true);
    set(ls, g_sp.visible, g_sp.visibleMask, s.visible);
    set(ls, g_sp.block, g_sp.blockMask, true);
  }
  REXLOG_INFO("mod chapters: checkpoint loaded: streamed back in:{}", List(sections));
}

constexpr uint32_t kFlagsLow = 12, kRootSet = 0x4000, kClassDefault = 0x200, kOuter = 40;

void SetRoot(uint32_t o, bool on) {
  if (!obj::Readable(o + kFlagsLow, 4)) return;
  const uint32_t v = obj::Read32(o + kFlagsLow);
  obj::Write32(o + kFlagsLow, on ? (v | kRootSet) : (v & ~kRootSet));
}

void TrilogyRoots() {
  std::set<uint32_t> rooted;
  for (;;) {
    std::this_thread::sleep_for(std::chrono::seconds(1));
    if (!g_chapterGame) {
      if (!rooted.empty()) {
        for (uint32_t o : rooted) SetRoot(o, false);
        REXLOG_INFO("mod chapters: {} objects out of the root set", rooted.size());
        rooted.clear();
      }
      continue;
    }
    static const uint32_t listClass = obj::FindClass("SeqVar_ObjectList");
    static const int listOff = listClass ? obj::PropertyOffset(listClass, "ObjList") : -1;
    if (!listClass || listOff < 0) continue;
    const size_t before = rooted.size();
    for (uint32_t list : obj::FindInstancesOf(listClass)) {
      if (obj::ObjectName(list).rfind("Trilogy", 0) != 0) continue;
      const uint32_t data = obj::Read32(list + uint32_t(listOff)), count = obj::Read32(list + uint32_t(listOff) + 4);
      if (!data || count > 100000) continue;
      for (uint32_t k = 0; k < count; k++) {
        const uint32_t o = obj::Read32(data + 4 * k);
        if (o && rooted.insert(o).second) SetRoot(o, true);
      }
    }
    if (rooted.size() != before) REXLOG_INFO("mod chapters: {} objects in the root set (+{})", rooted.size(), rooted.size() - before);
  }
}

// ---- content packages -----------------------------------------------------------------------------------------------

struct Request {
  std::string name;
  bool sent = false;
  uint32_t package = 0;
  std::chrono::steady_clock::time_point seen{};
  std::set<uint32_t> rooted;
  bool done = false;
};
std::vector<Request> g_requests;
std::mutex g_scanMutex;
std::vector<std::pair<size_t, uint32_t>> g_scanFound;  // (request, object)
std::atomic<bool> g_scanBusy{false}, g_scanDone{false};
bool g_contentOff = false, g_engineUp = false;
int g_frame = 0;

bool FlagsLayoutOk() {
  static int ok = -1;
  if (ok < 0) {
    const uint32_t cdo = obj::FindObject("Default__GearTypes");
    ok = cdo && (obj::Read32(cdo + kFlagsLow) & kClassDefault) ? 1 : 0;
    if (!ok) REXLOG_WARN("content packages: object flags not where expected; packages are loaded but not kept");
  }
  return ok == 1;
}

void Send(Request& r) {  // game thread
  r.sent = true;
  const uint32_t units = uint32_t(r.name.size()) + 1;
  const uint32_t str = Alloc(12), data = Alloc(2 * units);
  for (uint32_t i = 0; i < units; i++) Put16(data + 2 * i, uint16_t(i + 1 < units ? uint8_t(r.name[i]) : 0));
  obj::Write32(str, data);
  obj::Write32(str + 4, units);
  obj::Write32(str + 8, units);
  CallGuest(gow3::addr::kLoadPackageAsync, {str, 0, 0, 0, 0});
  REXLOG_INFO("content packages: loading {}", r.name);
}

// the package's own objects (Outer = the package: its ObjectReferencers reference everything it carries) into the root
// set; the object table walk runs on a thread of its own, the game thread only sets the flags found
void StartScan() {
  if (g_scanBusy.exchange(true)) return;
  std::vector<std::pair<size_t, uint32_t>> packages;
  for (size_t k = 0; k < g_requests.size(); k++)
    if (g_requests[k].package && !g_requests[k].done) packages.push_back({k, g_requests[k].package});
  std::thread([packages] {
    std::vector<std::pair<size_t, uint32_t>> found;
    for (uint32_t o : obj::AllObjects()) {
      const uint32_t outer = obj::Read32(o + kOuter);
      for (auto [k, p] : packages)
        if (outer == p) found.push_back({k, o});
    }
    {
      std::lock_guard lock(g_scanMutex);
      g_scanFound = std::move(found);
    }
    g_scanDone = true;
  }).detach();
}

void ApplyScan() {
  if (!g_scanDone.exchange(false)) return;
  std::vector<std::pair<size_t, uint32_t>> found;
  {
    std::lock_guard lock(g_scanMutex);
    found.swap(g_scanFound);
  }
  for (auto [k, o] : found) {
    Request& r = g_requests[k];
    if (r.rooted.count(o) || obj::Read32(o + kOuter) != r.package) continue;
    SetRoot(o, true);
    r.rooted.insert(o);
  }
  for (auto& r : g_requests)
    if (!r.rooted.empty()) REXLOG_INFO("content packages: {}: {} objects kept loaded", r.name, r.rooted.size());
  g_scanBusy = false;
}

// the requests sent at once (game thread): from the boot (FName hook), before any chapter's map can import from them
void SendContentPackages() {
  if (!REXCVAR_GET(gow3_mod_content_packages)) g_contentOff = true;
  if (g_contentOff) return;
  if (g_requests.empty())
    for (const std::string& n : ue3::ModContentPackages()) g_requests.push_back({n});
  if (g_requests.empty()) { g_contentOff = true; return; }
  for (auto& r : g_requests)
    if (!r.sent) Send(r);
}

void ContentPackagesTick() {  // game thread
  if (!REXCVAR_GET(gow3_mod_content_packages)) g_contentOff = true;
  if (g_contentOff) return;
  if (g_requests.empty()) {
    for (const std::string& n : ue3::ModContentPackages()) g_requests.push_back({n});
    if (g_requests.empty()) { g_contentOff = true; return; }
    REXLOG_INFO("content packages: {} requested", g_requests.size());
  }
  ApplyScan();
  if (++g_frame % 30 || !obj::Ready()) return;
  if (!g_engineUp) {
    g_engineUp = obj::FindObject("Default__GearTypes") != 0;
    if (!g_engineUp) return;
  }
  bool pending = false;
  for (auto& r : g_requests) {
    if (r.done) continue;
    pending = true;
    if (!r.sent) { Send(r); continue; }
    if (!r.package) {
      const uint32_t p = obj::FindObject(r.name.c_str());
      if (p && obj::ClassOf(p) == obj::FindClass("Package")) {
        r.package = p;
        r.seen = std::chrono::steady_clock::now();
        REXLOG_INFO("content packages: {} is package {:08X}", r.name, p);
        if (FlagsLayoutOk()) StartScan();   // at once: a chapter started right away must not find it unkept
      }
      continue;
    }
    // every 30 frames until the package has something kept (its ObjectReferencer holds what it carries), then every
    // 120: the next map change's garbage collection drops what is not kept (with the classic Marcus's class gone, the
    // chapter's first spawn read a None class: guest 0xEC)
    if (g_frame % (r.rooted.empty() ? 30 : 120) == 0 && FlagsLayoutOk()) StartScan();
    if (std::chrono::steady_clock::now() - r.seen > std::chrono::seconds(60) && !g_scanBusy) r.done = true;
  }
  if (!pending && !g_scanBusy) g_contentOff = true;
}

}  // namespace

// OnPostSetup, after the mods' config is merged (Ue3InstallConfigEditsIfRequested)
void Gow3InstallModChapters() {
  if (REXCVAR_GET(gow3_mod_file_log))
    Ue3ShaderPrebuildChainFileOpened([](std::string_view guest, const std::filesystem::path* host) {
      if (guest.size() > 4 && (guest.ends_with(".xxx") || guest.ends_with(".XXX") || guest.ends_with(".txt") ||
                                guest.ends_with(".tfc") || guest.ends_with(".TFC")))
        REXLOG_INFO("mod files: opened {}{}", guest, host ? " <- " + rex::path_to_utf8(*host) : std::string());
    });
  if (!REXCVAR_GET(gow3_mod_chapters) || g_started) return;
  // COGBox review (0.4.3): the chapters are read here, before any thread or hook can look at g_chapters (it is never
  // written again), and with no mod chapter and no content package nothing starts: no threads, no tick work, and the
  // FName hook returns at once - a game without mods runs exactly as before.
  ReadChapters();
  if (g_chapters.empty() && ue3::ModContentPackages().empty()) return;
  REXLOG_INFO("mod chapters: {} chapter(s), {} content package(s) from mods", g_chapters.size(), ue3::ModContentPackages().size());
  g_started = true;
  std::thread(ChapterKeeper).detach();
  std::thread(CheckpointStreaming).detach();
  std::thread(TrilogyRoots).detach();
}

// The entry of FName::FName (gow3_manifest*.toml): runs on the game thread from the first moments of the boot, so the
// chapter table is in place before a chapter URL given at start looks its map up (the engine tick, below, only starts
// once the first map has loaded). The table's own names come through the same constructor: not re-entered.
void Gow3ModFName() {
  static thread_local bool busy = false;
  static std::atomic<uint32_t> calls{0};
  if (!g_started || busy || g_tableDone || (g_chapters.empty() && ue3::ModContentPackages().empty()) || (++calls & 255)) return;
  busy = true;
  // the engine's tables and Default__GearTypes looked up here, on the game thread, as the boot goes (cheap once the
  // names read so far are cached): the table is filled the first time GearTypes' default object exists
  if (obj::Init(gow3::addr::kGNamesVar, gow3::addr::kGObjectsVar)) {
    if (!g_types) g_types = obj::FindObject("Default__GearTypes");
    if (g_types && !g_tableDone.exchange(true)) {
      if (g_chapters.empty() || FillChapterTable()) {
        REXLOG_INFO("mod chapters: table filled at FName call {}", calls.load());
        SendContentPackages();
      } else {
        g_tableDone = false;   // (its properties not linked yet)
      }
    }
  }
  busy = false;
}

// TU6 greys the pause menu's "Reload last checkpoint" in the mods' chapters: its patched
// UIScene_Pause.ShouldOptionBeDisabled disables it when any GearGameSP_Base.PlayerSlots entry has
// `PawnClass == None || Owner == None` - Gears 3's campaign fills all four squad slots, Gears 1's squad is two (slots 3
// and 4 empty: {None, None}), so it was always off. (Dom's slot gets its owner once he is spawned.) What the check is for - a squad member who should be there is missing - is
// `PawnClass != None && Owner == None`: the same length in bytecode, 84 (OrOr) -> 82 (AndAnd) and the first
// 72 (EqualEqual_ObjectObject) -> 77 (NotEqual_ObjectObject):
//   84 72 35 <PawnClass> <PlayerSlotInfo> 00 00 10 ... 18 <skip, 2> 72 35 <Owner> <PlayerSlotInfo> 00 00 10
// (object references are 8 bytes in memory, the 32-bit pointer in the low half) found by that shape (both member accesses on the same struct), exactly once in the function's script, else nothing
// is changed. Game thread, once the function is loaded.
std::atomic<bool> g_reloadDone{false};

void AllowCheckpointReload() {
  // UIScene_Pause's own (other scenes have a ShouldOptionBeDisabled too): found by its owner, once UIScene_Pause is loaded
  const uint32_t pause = obj::FindClass("UIScene_Pause");
  if (!pause) return;   // not loaded yet
  g_reloadDone = true;
  uint32_t fn = 0;
  for (uint32_t o : obj::AllObjects())
    if (obj::Read32(o + kOuter) == pause && obj::ObjectName(o) == "ShouldOptionBeDisabled") { fn = o; break; }
  if (!fn) { REXLOG_WARN("mod chapters: UIScene_Pause.ShouldOptionBeDisabled not found - Reload last checkpoint left as it is"); return; }
  for (uint32_t off = 0x20; off < 0x100; off += 4) {
    const uint32_t data = obj::Read32(fn + off), num = obj::Read32(fn + off + 4), cap = obj::Read32(fn + off + 8);
    if (num < 0x80 || num > 0x2000 || cap < num || !obj::Readable(data, num)) continue;
    const uint8_t* s = Mem()->TranslateVirtual<const uint8_t*>(data);
    auto be32 = [&](uint32_t i) { return uint32_t(s[i]) << 24 | uint32_t(s[i + 1]) << 16 | uint32_t(s[i + 2]) << 8 | s[i + 3]; };
    std::vector<uint32_t> found;
    for (uint32_t i = 0; i + 104 <= num; i++) {
      if (s[i] != 0x84 || s[i + 1] != 0x72 || s[i + 2] != 0x35 || s[i + 21] != 0x10) continue;
      const uint32_t info = be32(i + 15);   // the struct both member accesses read
      for (uint32_t j = i + 22; j + 24 <= num && j < i + 80; j++)
        if (s[j] == 0x18 && s[j + 3] == 0x72 && s[j + 4] == 0x35 && be32(j + 17) == info && s[j + 23] == 0x10) {
          found.push_back(i);
          break;
        }
    }
    if (found.size() != 1) continue;
    obj::Write8(data + found[0], 0x82);
    obj::Write8(data + found[0] + 1, 0x77);
    REXLOG_INFO("mod chapters: Reload last checkpoint needs only the squad slots that have a pawn class (TU6 wanted all four)");
    g_gow3ReloadRule = 1;
    return;
  }
  REXLOG_INFO("mod chapters: ShouldOptionBeDisabled has no squad-slot check here (the base disc) - left as it is");
#if !(defined(GOW3_TU6) && GOW3_TU6)
  g_gow3ReloadRule = 2;   // r25: on TU6 a pattern not found means the game's own check is still there (rule 0)
#endif
}

// [Campaign] MaxPlayers: GearGameSP_Base.AtCapacity is `return NumPlayers >= 4;` (the four squad slots; MaxPlayers is
// not read), which the game's PreLogin asks before a co-op player joins. While a capped campaign's chapter is loaded
// its constant (2C 04 16: IntConstByte 4, end of parameters, exactly once in the script) is that campaign's number,
// and 4 again otherwise. A campaign whose squad is two (Gears 1's: no third and fourth squad member to play) declares
// MaxPlayers = 2. Game thread, once a second.
uint32_t g_capByte = 0;                     // the constant's guest address, once found (0xFFFFFFFF: not found)

void ApplyPlayerCap() {
  if (!g_capByte) {
    const uint32_t sp = obj::FindClass("GearGameSP_Base");
    if (!sp) return;   // not loaded yet
    g_capByte = 0xFFFFFFFF;
    uint32_t fn = 0;
    for (uint32_t o : obj::AllObjects())
      if (obj::Read32(o + kOuter) == sp && obj::ObjectName(o) == "AtCapacity") { fn = o; break; }
    for (uint32_t off = 0x20; fn && off < 0x100 && g_capByte == 0xFFFFFFFF; off += 4) {
      const uint32_t data = obj::Read32(fn + off), num = obj::Read32(fn + off + 4), cap = obj::Read32(fn + off + 8);
      if (num < 8 || num > 0x80 || cap < num || !obj::Readable(data, num)) continue;
      const uint8_t* s = Mem()->TranslateVirtual<const uint8_t*>(data);
      std::vector<uint32_t> found;
      for (uint32_t i = 0; i + 3 <= num; i++)
        if (s[i] == 0x2C && s[i + 1] == 0x04 && s[i + 2] == 0x16) found.push_back(i);
      if (found.size() == 1) g_capByte = data + found[0] + 1;
    }
    if (g_capByte == 0xFFFFFFFF) { REXLOG_WARN("mod chapters: GearGameSP_Base.AtCapacity not as expected - MaxPlayers not applied"); return; }
  }
  if (g_capByte == 0xFFFFFFFF) return;
  const int want = g_chapterGame && g_chapterCap > 0 ? g_chapterCap.load() : 4;
  const uint8_t now = uint8_t(obj::Read32(g_capByte) >> 24);
  if (now == want) return;
  obj::Write8(g_capByte, uint8_t(want));
  REXLOG_INFO("mod chapters: co-op players {} ({})", want, want == 4 ? "the game's" : "the campaign's MaxPlayers");
}

// TU6 hides the mods' acts: its patched UIWidget_MainMenu.ConstructActList (ScriptPatch_GearGame.bin) lists at most
// five - a row is added `if (I < 5)` (bytecode 2C 05 16: IntConstByte 5) and after the loop
// `CurrentList.SetFloat('length', 5.0)` (1E 40 A0 00 00) cuts the list; the base disc builds it from every act in
// config. Both constants are raised to the mods' act count (acts are numbered 0, 1, 2 ... with no gaps) in the
// function's script, once, found by pattern (each exactly once in a script buffer of the function object, else
// nothing is changed). Game thread, before the menu is built.
//
// The act row a mod's campaign sits in must also be reachable: every act is added with
// `CurrentOption.SetBool("bHaltProgression", true)`, and the menu's carousel does not move past a locked act, so on a
// profile that has not unlocked Acts II-V the mods' act could not be reached at all. That `true` (StringConst
// 1F "bHaltProgression" 00, then 27 = True) becomes `false` (28): locked acts stay locked (their chapters still cannot
// be started), the carousel only moves past them.
void RaiseActCap() {
  const uint32_t fn = obj::FindObject("ConstructActList");
  if (!fn) return;   // not loaded yet
  g_actCapDone = true;
  const int acts = std::min(g_maxAct + 1, 255);  // #205 review: IntConstByte holds one byte
  static const char kHalt[] = "" "bHaltProgression";   // StringConst, then the NUL and the bool (sizeof: 18)
  bool capped = false, passable = false;
  for (uint32_t off = 0x20; off < 0x100; off += 4) {
    const uint32_t data = obj::Read32(fn + off), num = obj::Read32(fn + off + 4), cap = obj::Read32(fn + off + 8);
    if (num < 0x200 || num > 0x4000 || cap < num || !obj::Readable(data, num)) continue;
    const uint8_t* s = Mem()->TranslateVirtual<const uint8_t*>(data);
    std::vector<uint32_t> ints, floats, halts;
    for (uint32_t i = 0; i + sizeof(kHalt) + 1 <= num; i++) {
      if (s[i] == 0x2C && s[i + 1] == 0x05 && s[i + 2] == 0x16) ints.push_back(i);
      if (s[i] == 0x1E && s[i + 1] == 0x40 && s[i + 2] == 0xA0 && s[i + 3] == 0 && s[i + 4] == 0) floats.push_back(i);
      if (std::memcmp(s + i, kHalt, sizeof(kHalt)) == 0 && s[i + sizeof(kHalt)] == 0x27) halts.push_back(i + sizeof(kHalt));
    }
    if (!capped && ints.size() == 1 && floats.size() == 1) {
      obj::Write8(data + ints[0] + 1, uint8_t(acts));
      const float f = float(acts);
      uint32_t u;
      std::memcpy(&u, &f, 4);
      for (int b = 0; b < 4; b++) obj::Write8(data + floats[0] + 1 + b, uint8_t(u >> (24 - 8 * b)));
      REXLOG_INFO("mod chapters: Select Chapter lists {} acts (TU6's ConstructActList stopped at 5)", acts);
      capped = true;
    }
    if (!passable && halts.size() == 1) {
      obj::Write8(data + halts[0], 0x28);
      REXLOG_INFO("mod chapters: Select Chapter's act carousel moves past locked acts (the mods' act is reachable)");
      passable = true;
    }
  }
  if (!capped)
    REXLOG_INFO("mod chapters: ConstructActList has no five-act cap here (the base disc) - acts come from config as they are");
  if (!passable) REXLOG_WARN("mod chapters: the act carousel's bHaltProgression not found - locked acts may hide the mods' act");
}

// squad_catch_up.cpp: the game info while a mod chapter's map is loaded (0: none)
uint32_t Gow3ModChapterGame() { return g_chapterGame; }

// Every engine tick, on the game thread (game_patches.cpp, the Gow3MaxTickRate hook)
void Gow3ModChaptersTick() {
  if (!g_started) return;
  if (g_restore.exchange(false)) RestoreSections();
  if (!obj::Ready() && !obj::Init(gow3::addr::kGNamesVar, gow3::addr::kGObjectsVar)) return;
  if (!g_tableDone && !g_chapters.empty()) {
    if (!g_types) g_types = obj::FindObject("Default__GearTypes");
    if (g_types && !g_tableDone.exchange(true)) {
      if (FillChapterTable()) SendContentPackages();   // (before a chapter's map, which imports from them, can load)
      else g_tableDone = false;
    }
  }
  // (looked for once a second until the menu's script is loaded: each look searches every object)
  if (static int tick = 0; !g_actCapDone && g_maxAct >= 5 && ++tick % 60 == 1) RaiseActCap();
  if (static int tick = 0; !g_reloadDone && !g_chapters.empty() && ++tick % 60 == 2) AllowCheckpointReload();
  if (static int tick = 0; !g_chapters.empty() && ++tick % 60 == 3) ApplyPlayerCap();
  ContentPackagesTick();
}
