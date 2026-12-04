// Layer 2 (all four games; ONE copy, from Judgment's - each game's layer 3 fps_probe.cpp keeps only its options and how
// it opens the object tables, ue3/fps_probe.h): frame-rate probe and Kismet minimum delay - GitHub #405 / #413 (Judgment, Monroe Commons: endless
// loading after the last door) and #414 (Gears 3, RAAM's Shadow "Under the Shadow": a drone dies, the scene does not go
// on). Both only above 30 fps [reporters]. A frame-rate cap was turned down: the goal is to find the game logic that
// counts frames and make it count time. Our code (MIT).
//
// --fps_probe (developer; off): a worker thread reads the engine's objects through UE3 reflection (ue3/objects.h):
//   * Kismet rates: every 10 s, the sequence ops that were activated most often (ActivateCount / TriggerCount
//     deltas per second, with package, path, class, and a SeqAct_Delay's Duration). An op whose rate grows with the
//     frame rate (compare a 30 fps and a 120 fps run of the same scene) is a per-frame loop:
//       fps_probe: kismet 10 s: 118.4/s [SPE_E2_P] Main_Sequence.Door.SeqAct_Delay_12 (SeqAct_Delay, Duration 0.000)
//   * Pawn damage: every 100 ms each pawn's Health; damage per second by damage type and pawn class every 10 s, and
//     each death with its HitDamageType and LastHitBy. Damage dealt per frame (not per second) shows as a rate that
//     grows with the frame rate.
//   * A dump of the active (latent) Kismet ops and the streaming levels' state, at each pawn death of a non-player
//     pawn (at most one per 30 s) and when the game calls FpsProbeDump (Judgment's loading-screen watchdog: a load that
//     does not end; the other games do not call it yet).
// --kismet_min_delay=S (experimental; 0 = off): every SeqAct_Delay whose Duration / DefaultDuration is below S (and not
//   negative) is set to S, re-checked every 2 s (levels stream in). On the Xbox at 30 fps a Delay of 0 lasted one frame
//   (33 ms); above 30 fps it lasts one shorter frame, so a Kismet loop through a short Delay runs (and counts) faster.
//   S = 0.0333 gives such loops the Xbox's timing at any frame rate. Each change is logged once per op.
#include <ue3/fps_probe.h>
#include <ue3/objects.h>

#include <rex/logging/macros.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {
namespace obj = ue3::obj;
using Clock = std::chrono::steady_clock;

ue3::FpsProbeConfig g_cfg;              // set once before the worker starts
std::atomic<bool> g_probe_on{false};

bool OpenObjects() { return obj::Ready() || (g_cfg.open_objects && g_cfg.open_objects()); }
uint32_t OuterOff() {   // UObject.Outer: the game's (its object layout's), else +40 (Gears 1 / 3 / Judgment's)
  const uint32_t o = g_cfg.outer_offset ? g_cfg.outer_offset() : 0;
  return o ? o : 40u;
}
std::string PackageOf(uint32_t o) {
  uint32_t top = o;
  for (int k = 0; k < 24 && obj::Read32(top + OuterOff()); k++) top = obj::Read32(top + OuterOff());
  return obj::ObjectName(top);
}
std::string PathOf(uint32_t o) {
  std::string path = obj::ObjectName(o);
  uint32_t outer = obj::Read32(o + OuterOff());
  for (int k = 0; k < 16 && outer; k++) {
    const std::string n = obj::ObjectName(outer);
    if (n == "PersistentLevel") break;
    path = n + "." + path;
    outer = obj::Read32(outer + OuterOff());
  }
  return path;
}
float AsFloat(uint32_t bits) {
  float f;
  std::memcpy(&f, &bits, 4);
  return f;
}
uint32_t FloatBits(float f) {
  uint32_t b;
  std::memcpy(&b, &f, 4);
  return b;
}

// per class: a property offset (-1: none), looked up once
struct OffCache {
  std::unordered_map<uint64_t, int> map;
  int Get(uint32_t cls, const char* prop, uint32_t tag) {
    const uint64_t key = (uint64_t(cls) << 8) | tag;
    auto it = map.find(key);
    if (it == map.end()) it = map.emplace(key, obj::PropertyOffset(cls, prop)).first;
    return it->second;
  }
};

struct Classes {
  uint32_t op = 0, event = 0, delay = 0, pawn = 0, streaming = 0, controller = 0;
};

// GitHub #556: the transition state of the game, engine, world and local controllers - every bool / int / byte / float /
// name / object property whose name speaks of travel, loading, movies, chapters, saving or waiting (the Kismet ops and
// streaming levels alone showed nothing pending when Judgment's loading screen hung).
void DumpState() {
  static const char* const kWords[] = {"Travel", "Transition", "Pending", "Loading", "Movie", "Chapter", "Checkpoint", "Save",
                                       "Wait", "Cine", "Matinee", "Seamless", "URL", "MapChange", "Prepar", "Commit", "Gating",
                                       "Result", "Valor", "Scoreboard", "Fade", "Profile", "Storage", "Async", "Block"};
  auto wanted = [](const std::string& n) {
    for (const char* w : kWords) if (n.find(w) != std::string::npos) return true;
    return false;
  };
  for (const char* cname : {"GameEngine", "GameInfo", "WorldInfo", "PlayerController", "GameViewportClient"}) {
    const uint32_t cls = obj::FindClass(cname);
    if (!cls) continue;
    int shown = 0;
    for (uint32_t o : obj::FindInstancesOf(cls)) {
      if (shown++ >= 4) break;
      const uint32_t oc = obj::ClassOf(o);
      std::string line;
      for (uint32_t p : obj::PropertiesOf(oc)) {
        const std::string pn = obj::ObjectName(p), pt = obj::ObjectName(obj::ClassOf(p));
        if (!wanted(pn)) continue;
        const int off = obj::PropertyOffset(oc, pn.c_str());
        if (off < 0) continue;
        const uint32_t a = o + uint32_t(off), w = obj::Read32(a);
        std::string v;
        if (pt == "BoolProperty") v = (w & obj::BoolMask(oc, pn.c_str())) ? "1" : "0";
        else if (pt == "IntProperty") v = std::to_string(int32_t(w));
        else if (pt == "FloatProperty") v = std::to_string(AsFloat(w));
        else if (pt == "ByteProperty") v = std::to_string(w >> 24);
        else if (pt == "NameProperty") v = obj::Name(w);
        else if (pt == "ObjectProperty" || pt == "ClassProperty") v = w ? obj::ObjectName(w) : "None";
        else if (pt == "StrProperty") { const uint32_t d = w, c = obj::Read32(a + 4); v = d && c ? "<str " + std::to_string(c) + ">" : "\"\""; }
        else continue;
        line += " " + pn + "=" + v;
        if (line.size() > 1800) { line += " ..."; break; }
      }
      REXLOG_INFO("fps_probe:   state {} ({}):{}", obj::ObjectName(o), obj::ObjectName(oc), line.empty() ? " -" : line);
    }
  }
}

std::mutex g_dump_mutex;
std::atomic<int64_t> g_last_dump{0};   // Clock ticks of the last dump (0: none)

// The active Kismet ops (SequenceOp.bActive) and the streaming levels, for a stall or a death.
void Dump(const Classes& c, OffCache& offs, const std::string& why) {
  std::lock_guard<std::mutex> lock(g_dump_mutex);
  g_last_dump = Clock::now().time_since_epoch().count();
  REXLOG_INFO("fps_probe: dump ({}) - active Kismet ops and streaming levels follow", why);
  int shown = 0;
  if (c.op) {
    for (uint32_t o : obj::FindInstancesOf(c.op)) {
      const uint32_t cls = obj::ClassOf(o);
      const uint32_t mask = obj::BoolMask(cls, "bActive");
      const int off = offs.Get(cls, "bActive", 1);
      if (off < 0 || !mask || !(obj::Read32(o + uint32_t(off)) & mask)) continue;
      const std::string pkg = PackageOf(o);
      if (pkg.empty() || pkg == "Transient") continue;
      std::string extra;
      if (c.delay && obj::IsA(o, c.delay)) {
        const int d = offs.Get(cls, "Duration", 2), r = offs.Get(cls, "RemainingTime", 3);
        if (d >= 0) extra += " Duration " + std::to_string(AsFloat(obj::Read32(o + uint32_t(d))));
        if (r >= 0) extra += " RemainingTime " + std::to_string(AsFloat(obj::Read32(o + uint32_t(r))));
      }
      if (shown++ < 200) REXLOG_INFO("fps_probe:   active [{}] {} ({}){}", pkg, PathOf(o), obj::ObjectName(cls), extra);
    }
  }
  REXLOG_INFO("fps_probe:   {} active op(s)", shown);
  if (c.streaming) {
    int n = 0;
    for (uint32_t s : obj::FindInstancesOf(c.streaming)) {
      const uint32_t cls = obj::ClassOf(s);
      std::string flags;
      for (const char* b : {"bShouldBeLoaded", "bShouldBeVisible", "bHasLoadRequestPending", "bIsRequestingUnloadAndRemoval",
                            "bShouldBlockOnLoad", "bHasUnloadRequestPending"}) {
        const uint32_t mask = obj::BoolMask(cls, b);
        const int off = obj::PropertyOffset(cls, b);
        if (mask && off >= 0) flags += std::string(" ") + b + "=" + ((obj::Read32(s + uint32_t(off)) & mask) ? "1" : "0");
      }
      const int pn = obj::PropertyOffset(cls, "PackageName"), ll = obj::PropertyOffset(cls, "LoadedLevel");
      const std::string name = pn >= 0 ? obj::Name(obj::Read32(s + uint32_t(pn))) : std::string("?");
      const bool loaded = ll >= 0 && obj::Read32(s + uint32_t(ll)) != 0;
      if (n++ < 300) REXLOG_INFO("fps_probe:   streaming {} loaded={}{}", name, loaded ? 1 : 0, flags);
    }
    REXLOG_INFO("fps_probe:   {} streaming level object(s)", n);
  }
  DumpState();
}

Classes g_classes;
OffCache* g_dump_offs = nullptr;
std::atomic<bool> g_ready{false};

void ApplyMinDelay(const Classes& c, OffCache& offs, std::unordered_set<uint32_t>& changed, float min_s) {
  if (!c.delay) return;
  for (uint32_t o : obj::FindInstancesOf(c.delay)) {
    const uint32_t cls = obj::ClassOf(o);
    bool any = false;
    std::string was;
    for (const char* prop : {"Duration", "DefaultDuration"}) {
      const int off = offs.Get(cls, prop, prop[0] == 'D' && prop[1] == 'u' ? 2 : 4);
      if (off < 0) continue;
      const float v = AsFloat(obj::Read32(o + uint32_t(off)));
      if (v >= 0.0f && v < min_s) {
        obj::Write32(o + uint32_t(off), FloatBits(min_s));
        was += std::string(" ") + prop + " " + std::to_string(v);
        any = true;
      }
    }
    if (any && changed.insert(o).second && changed.size() <= 2000)
      REXLOG_INFO("kismet_min_delay: [{}] {} ({}):{} -> {:.4f}", PackageOf(o), PathOf(o), obj::ObjectName(cls), was, min_s);
  }
}

void Run(bool probe, float min_delay) {
  while (!OpenObjects()) std::this_thread::sleep_for(std::chrono::seconds(1));
  Classes c;
  for (int tries = 0; tries < 900 && !c.op; tries++)
    if (!(c.op = obj::FindClass("SequenceOp"))) std::this_thread::sleep_for(std::chrono::seconds(1));
  if (!c.op) {
    REXLOG_WARN("fps_probe: SequenceOp not found - nothing done");
    return;
  }
  c.event = obj::FindClass("SequenceEvent");
  c.delay = obj::FindClass("SeqAct_Delay");
  c.pawn = obj::FindClass("Pawn");
  c.streaming = obj::FindClass("LevelStreaming");
  c.controller = obj::FindClass("Controller");
  REXLOG_INFO("fps_probe: classes SequenceOp {:08X} SeqAct_Delay {:08X} Pawn {:08X} LevelStreaming {:08X} (probe {}, "
              "kismet_min_delay {:.4f})", c.op, c.delay, c.pawn, c.streaming, probe, min_delay);
  static OffCache dump_offs;
  g_classes = c;
  g_dump_offs = &dump_offs;
  g_ready = true;

  OffCache offs;
  std::unordered_set<uint32_t> delays_changed;
  std::unordered_map<uint32_t, uint32_t> last_count;                    // op -> count
  std::unordered_map<uint32_t, uint64_t> window;                        // op -> activations in this window
  std::unordered_map<uint32_t, int32_t> last_health;                    // pawn -> health
  std::unordered_map<std::string, double> dmg_window;                   // "PawnClass / DamageType" -> damage
  auto win_start = Clock::now(), last_ops = Clock::now() - std::chrono::seconds(5), last_delay = last_ops;
  for (;;) {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    const auto now = Clock::now();
    if (min_delay > 0.0f && now - last_delay >= std::chrono::seconds(2)) {
      last_delay = now;
      ApplyMinDelay(c, offs, delays_changed, min_delay);
    }
    if (!probe) continue;
    // Kismet counts: every 500 ms (a full table walk)
    if (now - last_ops >= std::chrono::milliseconds(500)) {
      last_ops = now;
      for (uint32_t o : obj::FindInstancesOf(c.op)) {
        const uint32_t cls = obj::ClassOf(o);
        const bool ev = c.event && obj::IsA(o, c.event);
        const int off = offs.Get(cls, ev ? "TriggerCount" : "ActivateCount", ev ? 5 : 6);
        if (off < 0) continue;
        const uint32_t n = obj::Read32(o + uint32_t(off));
        auto [it, fresh] = last_count.emplace(o, n);
        if (!fresh) {
          if (n > it->second) window[o] += n - it->second;
          it->second = n;
        }
      }
    }
    // pawns: every 100 ms
    if (c.pawn) {
      for (uint32_t p : obj::FindInstancesOf(c.pawn)) {
        const uint32_t cls = obj::ClassOf(p);
        const int ho = offs.Get(cls, "Health", 7);
        if (ho < 0) continue;
        const int32_t h = static_cast<int32_t>(obj::Read32(p + uint32_t(ho)));
        auto [it, fresh] = last_health.emplace(p, h);
        if (fresh) continue;
        const int32_t before = it->second;
        it->second = h;
        if (h >= before) continue;
        const int dt = offs.Get(cls, "HitDamageType", 8), lh = offs.Get(cls, "LastHitBy", 9);
        const uint32_t dtype = dt >= 0 ? obj::Read32(p + uint32_t(dt)) : 0;
        const std::string type = dtype ? obj::ObjectName(dtype) : std::string("?");
        dmg_window[obj::ObjectName(cls) + " / " + type] += double(before - h);
        if (before > 0 && h <= 0) {
          const uint32_t by = lh >= 0 ? obj::Read32(p + uint32_t(lh)) : 0;
          REXLOG_INFO("fps_probe: death [{}] {} ({}) health {} -> {}, HitDamageType {}, LastHitBy {}", PackageOf(p),
                      obj::ObjectName(p), obj::ObjectName(cls), before, h, type,
                      by ? obj::ObjectName(by) + " (" + obj::ObjectName(obj::ClassOf(by)) + ")" : std::string("none"));
          const std::string cn = obj::ObjectName(cls);
          const bool player = cn.find("Marcus") != std::string::npos || cn.find("Player") != std::string::npos;
          if (!player && (g_last_dump.load() == 0 ||
                          Clock::now() - Clock::time_point(Clock::duration(g_last_dump.load())) >= std::chrono::seconds(30))) Dump(c, dump_offs, "death of " + obj::ObjectName(p));
        }
      }
    }
    // the 10 s summary
    if (now - win_start >= std::chrono::seconds(10)) {
      const double secs = std::chrono::duration<double>(now - win_start).count();
      win_start = now;
      std::vector<std::pair<uint64_t, uint32_t>> top;
      for (auto& [o, n] : window) top.emplace_back(n, o);
      std::sort(top.begin(), top.end(), [](auto& a, auto& b) { return a.first > b.first; });
      for (size_t i = 0; i < top.size() && i < 12; i++) {
        const uint32_t o = top[i].second;
        if (!obj::IsLive(o)) continue;
        const uint32_t cls = obj::ClassOf(o);
        std::string extra;
        if (c.delay && obj::IsA(o, c.delay)) {
          const int d = offs.Get(cls, "Duration", 2);
          if (d >= 0) extra = ", Duration " + std::to_string(AsFloat(obj::Read32(o + uint32_t(d))));
        }
        REXLOG_INFO("fps_probe: kismet {:.0f} s: {:.1f}/s [{}] {} ({}{})", secs, double(top[i].first) / secs, PackageOf(o),
                    PathOf(o), obj::ObjectName(cls), extra);
      }
      for (auto& [k, d] : dmg_window) REXLOG_INFO("fps_probe: damage {:.0f} s: {:.1f}/s {}", secs, d / secs, k);
      window.clear();
      dmg_window.clear();
    }
  }
}

}  // namespace

// Judgment's game_patches.cpp (the loading-screen watchdog): a load that has not ended after 20 s (any thread; returns at
// once, the dump runs on its own thread).
void FpsProbeDump(const char* why) {
  if (!g_probe_on.load() || !g_ready.load()) return;
  std::string w = why;
  std::thread([w] { Dump(g_classes, *g_dump_offs, w); }).detach();
}

namespace ue3 {

// OnPostSetup: nothing without one of the two switches.
void StartFpsProbe(const FpsProbeConfig& config) {
  if (!config.probe && config.min_delay <= 0.0f) return;
  g_cfg = config;
  g_probe_on = config.probe;
  std::thread(Run, config.probe, config.min_delay).detach();
}

}  // namespace ue3

namespace ue3 {
std::string MapChangeState(uint32_t fallback_levels_offset, uint32_t fallback_failure_offset) {
  if (!obj::Ready()) return "pending map change: object tables not open";
  const uint32_t cls = obj::FindClass("GameEngine");
  if (!cls) return "pending map change: no GameEngine class";
  static uint32_t cached = 0;   // (review) one object-table scan, not one per call (game thread, every 10 s of a stall)
  if (!cached || !obj::IsLive(cached) || !obj::IsA(cached, cls)) {
    const std::vector<uint32_t> engines = obj::FindInstancesOf(cls);
    cached = engines.empty() ? 0 : engines[0];
  }
  if (!cached) return "pending map change: no GameEngine object";
  const uint32_t eng = cached;
  int lo = obj::PropertyOffset(cls, "LevelsToLoadForPendingMapChange");
  int fo = obj::PropertyOffset(cls, "PendingMapChangeFailureDescription");
  const char* how = "script properties";
  if (lo < 0 || fo < 0) {
    if (!fallback_levels_offset || !fallback_failure_offset) return "pending map change: properties not found";
    lo = int(fallback_levels_offset); fo = int(fallback_failure_offset); how = "known offsets";
  }
  const uint32_t data = obj::Read32(eng + uint32_t(lo)), num = obj::Read32(eng + uint32_t(lo) + 4);
#if defined(GN_UE3_OBJECTS_GOW3)
  const uint32_t fname_size = 8;   // Gears 3's own reader (no Layout): FName = (index, number)
#else
  const uint32_t fname_size = obj::CurrentLayout().name_number ? 8 : 4;   // as the shared reader found it
#endif
  std::string levels;
  for (uint32_t i = 0; data && i < num && i < 16; ++i) {
    const uint32_t at = data + i * fname_size;
    if (!obj::Readable(at, fname_size)) break;
    const uint32_t idx = obj::Read32(at), number = fname_size == 8 ? obj::Read32(at + 4) : 0;
    if (!levels.empty()) levels += ", ";
    levels += obj::Name(idx);
    if (number) levels += "_" + std::to_string(number - 1);
  }
  std::string failure;
  const uint32_t fdata = obj::Read32(eng + uint32_t(fo)), flen = obj::Read32(eng + uint32_t(fo) + 4);
  for (uint32_t i = 0; fdata && i + 1 < flen && i < 200 && obj::Readable(fdata + 2 * i, 4); ++i) {
    const uint32_t w = obj::Read32(fdata + 2 * i) >> 16;   // UTF-16 big-endian
    failure += (w >= 32 && w < 127) ? char(w) : '?';
  }
  // the levels loaded so far (LoadedLevelsForPendingMapChange): the engine commits only when this count equals the
  // pending count (TU4 ConditionalCommitMapChange 0x8255CCF0 / CommitMapChange 0x8255CD90); in Judgment TU4 it sits
  // right after the pending list (+1792 data, +1796 count)
  int ld = obj::PropertyOffset(cls, "LoadedLevelsForPendingMapChange");
  if (ld < 0 && fallback_levels_offset) ld = int(fallback_levels_offset) + 12;
  const long loaded = ld >= 0 ? long(obj::Read32(eng + uint32_t(ld) + 4)) : -1;
  char head[160];
  std::snprintf(head, sizeof(head), "pending map change (GameEngine %08X, %s): %u level(s) pending, %ld loaded [", eng,
                how, num, loaded);
  return std::string(head) + levels + "], failure '" + failure + "'";
}
}  // namespace ue3
