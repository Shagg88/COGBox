// Layer 2 (Unreal Engine 3, all four games): the game's file opens (SDK patch 32's file-open observer). Our code (MIT).
//
// One observer for the whole process: the games' own listeners (checkpoint streaming, mod chapters, the main-menu
// exit, localisation logging - Ue3ShaderPrebuildChainFileOpened) and the package log below.
// 0.7.3 (Shagg 5 Dec: remove dead code): the package shader reader that used to live here (patch 0068's prebuild, the
// start-up package reading, the done-list, chapter recipes and recipe packs) has been off by default and not passed by
// the launcher since 0.7.1, and is removed. The names of this file and its header are kept for the games' includes.
#include <ue3/shader_prebuild.h>

#include <rex/cvar.h>
#include <rex/filesystem/vfs.h>
#include <rex/logging/macros.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// 0.7.3: see LogPackageOpen
REXCVAR_DEFINE_BOOL(ue3_package_log, true, "UE3",
                    "Log the first open of each game package (level / streaming area) with the time since start");

namespace {

std::string Lower(std::string s) {
  for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

// COGBox job 659: file-open listeners of the games, called for every open.
using FileOpenListener = void (*)(std::string_view, const std::filesystem::path*);
std::mutex g_chain_mutex;
std::vector<FileOpenListener> g_chain_listeners;

// 0.7.3 (Shagg 5 Dec: diagnostics without asking players again): the first open of each game package (.xxx), with the
// time since start - which level / streaming area every hitch, freeze or crash line below it belongs to. Localised
// packages (_LOC_) are left out; at most 800 lines a session. Read-only, one line per package name.
void LogPackageOpen(const std::filesystem::path* host_path) {
  if (!host_path || !REXCVAR_GET(ue3_package_log)) return;
  static std::mutex m;
  static std::set<std::string> seen;
  static const auto t0 = std::chrono::steady_clock::now();
  const std::string name = Lower(host_path->filename().string());
  if (name.size() <= 4 || !name.ends_with(".xxx") || name.find("_loc_") != std::string::npos) return;
  {
    std::lock_guard<std::mutex> lock(m);
    if (seen.size() >= 800 || !seen.insert(name).second) return;
  }
  const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  REXLOG_INFO("ue3_package: opened {} at {:.1f} s", host_path->filename().string(), s);
}

// The opening thread (the game's loader).
[[maybe_unused]] void OnFileOpened(std::string_view guest_path, const std::filesystem::path* host_path) {
  LogPackageOpen(host_path);
  std::vector<FileOpenListener> listeners;
  {
    std::lock_guard<std::mutex> lock(g_chain_mutex);
    listeners = g_chain_listeners;
  }
  for (auto* listener : listeners)
    if (listener) listener(guest_path, host_path);
}

}  // namespace

void Ue3ShaderPrebuildChainFileOpened(void (*listener)(std::string_view, const std::filesystem::path*)) {
#ifdef REX_FILESYSTEM_FILE_OPEN_OBSERVER
  if (listener) {
    std::lock_guard<std::mutex> lock(g_chain_mutex);
    if (std::find(g_chain_listeners.begin(), g_chain_listeners.end(), listener) == g_chain_listeners.end())
      g_chain_listeners.push_back(listener);
  }
  rex::filesystem::SetFileOpenObserver(&OnFileOpened);
#else
  (void)listener;
#endif
}

void Ue3InstallShaderPrebuildIfRequested() {
#ifdef REX_FILESYSTEM_FILE_OPEN_OBSERVER
  // 0.7.3: the package log needs the observer even when no game listener is chained; every game calls this at start
  if (REXCVAR_GET(ue3_package_log)) rex::filesystem::SetFileOpenObserver(&OnFileOpened);
#endif
}
