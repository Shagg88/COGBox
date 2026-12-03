// COGBox-linux: the launcher modules that have no Linux counterpart, as "not here" answers.
//  - crash_dump.cpp: Windows minidumps (on Linux: coredumpctl / the game's own log).
//  - update.cpp: COGBox's self-update would install the Windows launcher; this fork's releases are on GitHub.
//  - dlss_custom.cpp: swapping the game's nvngx_dlss.dll (a Windows DLL).
#include <windows.h>

#include <memory>
#include <string>

#include "crash_dump.h"
#include "dlss_custom.h"
#include "update.h"

// ---- crash dumps ----------------------------------------------------------------------------------------------------
std::shared_ptr<CrashDumpStatus> crash_dump_watch(HANDLE, DWORD, const std::string &, DWORD)
{
    return std::make_shared<CrashDumpStatus>();   // kWatching for ever: no dump is ever asked for
}
int crash_dump_write(HANDLE, DWORD, const std::wstring &, HANDLE, DWORD *error, DWORD)
{
    if (error) *error = ERROR_NOT_SUPPORTED;
    return 0;
}
bool crash_dump_path_ok(const wchar_t *, const std::wstring &) { return false; }
std::wstring crash_dump_folder(const std::string &logDir) { return cogbox_win_path(logDir); }

// ---- updates --------------------------------------------------------------------------------------------------------
static const char *kReleases = "https://github.com/Shagg88/COGBox/releases";   // 0.7.2 (Shagg): COGBox's own releases
int update_check_only(const std::string &, const std::wstring &) { return 0; }
bool update_managed_elsewhere() { return true; }   // "kept up to date elsewhere": the launcher shows no update offer
bool update_managed_by_folder() { return false; }
void update_check_start(const std::string &) {}
std::string update_newer() { return ""; }
bool update_checked() { return true; }
const char *update_page() { return kReleases; }
void update_install_start(const std::string &) {}
int update_install_state(float *progress, std::string *error)
{
    if (progress) *progress = 0;
    if (error) *error = std::string("Updates come from ") + kReleases;
    return -1;
}
int update_tidy() { return 0; }
bool update_restart(bool) { return false; }

// ---- custom DLSS DLL ------------------------------------------------------------------------------------------------
namespace cogbox {
DlssFileInfo dlss_check_file(const std::string &)
{
    DlssFileInfo i;
    i.why = "The native Linux build doesn't load nvngx_dlss.dll (a Windows DLL).";
    return i;
}
DlssState dlss_state(const std::string &) { return DlssState{}; }
bool dlss_install_custom(const std::string &, const std::string &, std::string &msg)
{
    msg = "Not available in the native Linux build.";
    return false;
}
bool dlss_restore(const std::string &, std::string &msg)
{
    msg = "Not available in the native Linux build.";
    return false;
}
}  // namespace cogbox

// ---- entry point: main.cpp's WinMain reads its arguments through GetCommandLineW --------------------------------
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int);
int main() { return WinMain(nullptr, nullptr, nullptr, 1); }
