// Layer 0 (game-free): save finished frames as PNG from inside the process, using the per-swap readback of SDK patch 3.
// --gow2_frame_shots=N saves every Nth frame; --gow2_frame_dir=<folder> (default: <exe dir>\frames). PNG encoding runs on
// a background thread so the GPU thread only copies the pixels; --gow2_frame_shots_first / _last limit it to a window.
// Image: the guest output after the game's gamma ramp, before window scaling and overlays (notes/33).
#include <xenos/dev_tools.h>

#include <rex/filesystem.h>
#include <rex/cvar.h>
#include <rex/graphics/draw_observer.h>
#include <rex/logging/macros.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"  // from third_party/flip/src/cpp/tool (public domain / MIT), see CMakeLists.txt

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifdef _WIN32
#include <windows.h>   // GetModuleFileNameA (the screenshot's game name)
#else
#include <unistd.h>
#include <xenos/win_compat.h>
#endif

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>
#include <memory>

// 0.6.6 (review 20 Nov): a path for the log as UTF-8. path.string() converts through the ANSI code page on Windows and
// THROWS for a letter outside it - on the worker thread that ended the game right after the picture was saved.
static std::string PathUtf8(const std::filesystem::path& path) {
  const auto u8 = path.u8string();
  return std::string(u8.begin(), u8.end());
}
// 0.6.6: PNG through a wide-path FILE (stb's own writer opens a narrow path, which fails for names outside the code page).
static bool WritePngWide(const std::filesystem::path& path, int w, int h, const uint8_t* rgb) {
#ifdef _WIN32
  FILE* f = _wfopen(path.c_str(), L"wb");
#else
  FILE* f = std::fopen(path.string().c_str(), "wb");
#endif
  if (!f) return false;
  // to-do list 25 Nov (P2): a short write (disk full) was ignored - a broken PNG reported as saved
  struct Out { FILE* file; bool complete; } out{f, true};
  const int ok = stbi_write_png_to_func(
      [](void* c, void* d, int n) {
        Out& o = *static_cast<Out*>(c);
        if (o.complete && std::fwrite(d, 1, size_t(n), o.file) != size_t(n)) o.complete = false;
      },
      &out, w, h, 3, rgb, w * 3);
  const bool stream_ok = std::ferror(f) == 0;
  const bool closed = std::fclose(f) == 0;
  if (ok && out.complete && stream_ok && closed) return true;
  std::error_code ec;
  std::filesystem::remove(path, ec);  // no half-written picture left behind
  return false;
}

REXCVAR_DEFINE_INT32(gow2_frame_shots, 0, "Gears2", "Save every Nth finished frame as PNG (0 = off)");
REXCVAR_DEFINE_STRING(gow2_frame_dir, "", "Gears2", "Folder for --gow2_frame_shots (default: <exe dir>\\frames)");
REXCVAR_DEFINE_INT32(gow2_frame_shots_first, 0, "Gears2",
                     "With --gow2_frame_shots: first frame saved (job 277: catching a one-frame glitch while a chapter loads)");
REXCVAR_DEFINE_INT32(gow2_frame_shots_last, 0, "Gears2",
                     "With --gow2_frame_shots: last frame saved (0 = no limit). With a window, up to 16 frames may be in "
                     "flight at once instead of 2, so consecutive frames are not dropped");

namespace {

using namespace rex::graphics;

class FrameCapture final : public DrawObserver {
 public:
  FrameCapture(int every, std::filesystem::path dir, uint64_t first, uint64_t last)
      : every_(every), dir_(std::move(dir)), first_(first), last_(last) {
    std::error_code ec;
    std::filesystem::create_directories(dir_, ec);
  }
  void OnDraw(const RegisterFile&, xenos::PrimitiveType, uint32_t, const ObservedIndexBuffer*, bool) override {}
  void OnSwap(const RegisterFile&, uint32_t, uint32_t, uint32_t) override {}
  bool WantsFrameImages() const override { return true; }
  void OnFrameImage(const uint8_t* src, uint32_t width, uint32_t height, uint32_t row_pitch, uint64_t frame) override {
    if (frame < first_ || (last_ && frame > last_)) return;
    if (frame % uint64_t(every_) != 0 || in_flight_->load() > (last_ ? 16 : 2)) return;
    // R10G10B10A2_UNORM -> RGB8 (top 8 bits of each 10-bit channel).
    std::vector<uint8_t> rgb(size_t(width) * height * 3);
    for (uint32_t y = 0; y < height; ++y) {
      const uint8_t* row = src + size_t(y) * row_pitch;
      uint8_t* out = rgb.data() + size_t(y) * width * 3;
      for (uint32_t x = 0; x < width; ++x) {
        uint32_t p;
        std::memcpy(&p, row + size_t(x) * 4, 4);
        out[x * 3 + 0] = uint8_t((p >> 2) & 0xFF);
        out[x * 3 + 1] = uint8_t((p >> 12) & 0xFF);
        out[x * 3 + 2] = uint8_t((p >> 22) & 0xFF);
      }
    }
    char name[64];
    std::snprintf(name, sizeof(name), "frame-%06llu.png", static_cast<unsigned long long>(frame));
    // 0.6.6 (review #14 / #29): the counter is shared with the worker (it outlives this object at exit), and the file is
    // opened by its wide path (a Pictures folder with letters outside the code page).
    const std::filesystem::path path = dir_ / name;
    ++*in_flight_;
    std::thread([count = in_flight_, rgb = std::move(rgb), width, height, path]() {
      if (!WritePngWide(path, int(width), int(height), rgb.data()))
        REXLOG_WARN("gow2_frame_shots: could not write {}", PathUtf8(path));
      --*count;
    }).detach();
  }

 private:
  int every_;
  std::filesystem::path dir_;
  uint64_t first_ = 0, last_ = 0;
  std::shared_ptr<std::atomic<int>> in_flight_ = std::make_shared<std::atomic<int>>(0);
};

// To-do 8: the renderer reads the presented image back for the screenshot (XenosScreenshotSetPresented); a global, so
// the order in which the renderer and the screenshot observer are set up doesn't matter.
std::atomic<bool> g_presented{false};

// Shagg 3 Nov: the official screenshot key, \ (Backslash), in all four games. One press saves the next finished frame
// as Pictures\COGBox\<game>\<game>-YYYYMMDD-HHMMSS.png (the game's output after its gamma ramp, as
// --gow2_frame_shots). Frame images are asked for only while a shot is pending, so the key costs nothing until pressed.
class Screenshot final : public DrawObserver {
 public:
  void OnDraw(const RegisterFile&, xenos::PrimitiveType, uint32_t, const ObservedIndexBuffer*, bool) override {}
  void OnSwap(const RegisterFile&, uint32_t, uint32_t, uint32_t) override {}
  bool WantsFrameImages() const override { return pending_.load() && !g_presented.load(); }
  void Request() {
    pending_.store(true);
    // 0.7.3 (Shagg 5 Dec: "make the screenshot \\ key actually record pertinent information"): the same press marks
    // the log and saves a diagnostic snapshot into the session's log folder (the problem report takes that folder):
    // the last 600 frames with their causes (frame_log.cpp), a copy of the screenshot, and this marker - the
    // renderer's own summary lines (every 300 frames) around it give the texture / pipeline / memory state.
    const uint32_t n = ++snaps_;
    REXLOG_INFO("cogbox_snapshot: ===== \\ key pressed (#{}): screenshot + diagnostic snapshot; the lines around this "
                "one are the state at the moment =====", n);
    XenosFrameLogRequestSnapshot();
  }
  bool Take() { return pending_.exchange(false); }
  void OnFrameImage(const uint8_t* src, uint32_t width, uint32_t height, uint32_t row_pitch, uint64_t) override {
    if (g_presented.load() || !pending_.exchange(false)) return;
    Save(src, width, height, row_pitch);
  }
  void Save(const uint8_t* src, uint32_t width, uint32_t height, uint32_t row_pitch) {
    std::vector<uint8_t> rgb(size_t(width) * height * 3);
    for (uint32_t y = 0; y < height; ++y) {
      const uint8_t* row = src + size_t(y) * row_pitch;
      uint8_t* out = rgb.data() + size_t(y) * width * 3;
      for (uint32_t x = 0; x < width; ++x) {
        uint32_t p;
        std::memcpy(&p, row + size_t(x) * 4, 4);
        out[x * 3 + 0] = uint8_t((p >> 2) & 0xFF);
        out[x * 3 + 1] = uint8_t((p >> 12) & 0xFF);
        out[x * 3 + 2] = uint8_t((p >> 22) & 0xFF);
      }
    }
    std::filesystem::path dir = Folder();
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
    localtime_s(&tm, &now);
    char stamp[32];
    std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &tm);
    std::filesystem::path path = dir / (game_ + "-" + stamp + ".png");
    for (int i = 2; std::filesystem::exists(path, ec) && i < 100; ++i)
      path = dir / (game_ + "-" + stamp + "-" + std::to_string(i) + ".png");
    // 0.7.3: a copy beside the session's log, so "Make a problem report" includes what the player saw
    const std::filesystem::path copy = XenosSessionLogDir() / ("snapshot-" + std::string(stamp) + ".png");
    std::thread([rgb = std::move(rgb), width, height, path, copy]() {
      const bool ok = WritePngWide(path, int(width), int(height), rgb.data());
      REXLOG_INFO("cogbox_screenshot: {} {} ({}x{})", ok ? "saved" : "could not save", PathUtf8(path), width, height);
      std::error_code ec;
      if (ok && !std::filesystem::equivalent(path.parent_path(), copy.parent_path(), ec))
        std::filesystem::copy_file(path, copy, std::filesystem::copy_options::overwrite_existing, ec);
    }).detach();
  }
  std::string game_ = "game";

 private:
  std::filesystem::path Folder() const {
    // The real Pictures folder (it may be moved, e.g. to OneDrive - job 1187 saved to %USERPROFILE%\Pictures while
    // Explorer's Pictures was elsewhere): SHGetKnownFolderPath(FOLDERID_Pictures), looked up at run time so no
    // game needs to link shell32 / ole32; %USERPROFILE%\Pictures if that fails.
    std::filesystem::path base;
#ifndef _WIN32  // Linux port: $XDG_PICTURES_DIR is not parsed; ~/Pictures (or ~/Imagens) is enough
    {
      const char* home = std::getenv("HOME");
      const std::filesystem::path h = home && *home ? home : ".";
      base = std::filesystem::exists(h / "Imagens") ? h / "Imagens" : h / "Pictures";
      return base / "COGBox" / game_;
    }
#else
    using KnownFolderFn = HRESULT(WINAPI*)(const GUID&, DWORD, HANDLE, PWSTR*);
    using FreeFn = void(WINAPI*)(LPVOID);
    static const GUID kPictures = {0x33E28130, 0x4E1E, 0x4676, {0x83, 0x5A, 0x98, 0x39, 0x5C, 0x3B, 0xC3, 0xBB}};
    if (HMODULE sh = LoadLibraryA("shell32.dll")) {
      auto known = reinterpret_cast<KnownFolderFn>(GetProcAddress(sh, "SHGetKnownFolderPath"));
      HMODULE ole = LoadLibraryA("ole32.dll");
      auto free_mem = ole ? reinterpret_cast<FreeFn>(GetProcAddress(ole, "CoTaskMemFree")) : nullptr;
      PWSTR w = nullptr;
      if (known && known(kPictures, 0, nullptr, &w) == S_OK && w) base = std::filesystem::path(w);
      if (w && free_mem) free_mem(w);
    }
    if (base.empty()) {
      const char* up = std::getenv("USERPROFILE");
      base = up && *up ? std::filesystem::path(up) / "Pictures" : std::filesystem::current_path();
    }
    return base / "COGBox" / game_;
#endif
  }
  std::atomic<bool> pending_{false};
  std::atomic<uint32_t> snaps_{0};
};

Screenshot* g_screenshot = nullptr;
}  // namespace

void XenosRequestScreenshot() { if (g_screenshot) g_screenshot->Request(); }
void XenosScreenshotSetPresented(bool on) { g_presented.store(on); }
bool XenosTakeScreenshotRequest() { return g_screenshot && g_screenshot->Take(); }
void XenosSaveScreenshot(const uint8_t* rgb10a2, uint32_t width, uint32_t height, uint32_t row_pitch) {
  if (g_screenshot && rgb10a2 && width && height) g_screenshot->Save(rgb10a2, width, height, row_pitch);
}

void XenosInstallFrameCaptureIfRequested() {
  {  // Shagg 3 Nov: the screenshot key, every game, always
    static Screenshot shot;
    char exe[260] = {};
#ifdef _WIN32
    if (GetModuleFileNameA(nullptr, exe, sizeof(exe))) {
#else
    if (readlink("/proc/self/exe", exe, sizeof(exe) - 1) > 0) {
#endif
      const std::string stem = std::filesystem::path(exe).stem().string();
      shot.game_ = stem == "gow1" ? "Gears1" : stem == "gow2" ? "Gears2" : stem == "gow3" ? "Gears3" : stem == "gowj" ? "Judgment" : stem;
    }
    XenosRegisterDrawObserver(&shot);
    g_screenshot = &shot;   // the key itself is bound with the window (ingame_menu.cpp, XenosInstallInGameMenu)
    REXLOG_INFO("cogbox_screenshot: \\ saves a screenshot to Pictures\\COGBox\\{}", shot.game_);
  }
  const int every = REXCVAR_GET(gow2_frame_shots);
  if (every <= 0) return;
  std::filesystem::path dir = rex::to_path(REXCVAR_GET(gow2_frame_dir));  // UTF-8 (#409)
  if (dir.empty()) dir = std::filesystem::current_path() / "frames";
  const uint64_t first = uint64_t(std::max(REXCVAR_GET(gow2_frame_shots_first), 0));
  const uint64_t last = uint64_t(std::max(REXCVAR_GET(gow2_frame_shots_last), 0));
  static FrameCapture capture(every, dir, first, last);  // lives until exit, as the observer contract requires
  XenosRegisterDrawObserver(&capture);
  REXLOG_INFO("gow2_frame_shots: every {} frames into {}{}", every, PathUtf8(dir),
              last ? " (frames " + std::to_string(first) + "-" + std::to_string(last) + ")" : std::string());
}
