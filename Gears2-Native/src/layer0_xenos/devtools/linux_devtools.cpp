// COGBox Linux port: the Windows-only developer tools (crash_report.cpp: SEH + minidumps; save_watch.cpp:
// ReadDirectoryChangesW; system_report.cpp: registry, DXGI, Toolhelp) replaced by small POSIX versions. Same public
// functions (xenos/dev_tools.h) and the same cvars, so the launcher's arguments keep working.
#if !defined(_WIN32)

#include <xenos/dev_tools.h>

#include <rex/cvar.h>
#include <rex/logging/macros.h>

#include <sys/utsname.h>
#include <unistd.h>

#include <atomic>
#include <cstdint>
#include <fstream>
#include <string>

REXCVAR_DEFINE_STRING(gow2_crash_dir, "", "Gears2", "Folder for crash reports (Linux port: unused)");
REXCVAR_DEFINE_INT32(gow2_crash_stack_guarantee_kb, 32, "Gears2", "Linux port: unused");
REXCVAR_DEFINE_STRING(gow2_crash_minidump, "auto", "Gears2", "Linux port: unused (no minidumps)");
REXCVAR_DEFINE_STRING(gow2_crash_test, "", "Gears2", "Linux port: unused");
REXCVAR_DEFINE_BOOL(cogbox_save_log, true, "Gears2", "Linux port: unused (no save-folder watch)");

void XenosCrashNote(const std::string& note) {
  static std::atomic<int> count{0};
  if (count.fetch_add(1) < 64) REXLOG_INFO("crash note: {}", note);
}

void XenosInstallCrashHandler() {
  REXLOG_INFO("crash report: not on Linux (use coredumpctl / gdb)");
}

void XenosInstallSaveWatch() {}

void XenosReportVulkanDevice(uint32_t vendor, uint32_t device, const char* name) {
  REXLOG_INFO("system: Vulkan device {:04X}:{:04X} {}", vendor, device, name ? name : "?");
}

void XenosReportD3D12Device(uint32_t, uint32_t, const char*) {}

void XenosLogSystemReport(const char* game) {
  utsname u{};
  uname(&u);
  std::string cpu = "?";
  std::ifstream ci("/proc/cpuinfo");
  for (std::string line; std::getline(ci, line);)
    if (line.rfind("model name", 0) == 0) { cpu = line.substr(line.find(':') + 2); break; }
  REXLOG_INFO("system: {} on {} {} ({}) | CPU {} x{} | native Linux build", game ? game : "?", u.sysname, u.release,
              u.machine, cpu, sysconf(_SC_NPROCESSORS_ONLN));
}

#endif  // !_WIN32
