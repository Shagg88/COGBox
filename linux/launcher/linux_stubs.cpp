// COGBox-linux: the launcher modules that have no Linux counterpart, as "not here" answers.
//  - crash_dump.cpp: Windows minidumps (on Linux: coredumpctl / the game's own log).
//  - update.cpp: the Windows self-update; the AppImage has its own below (0.7.2).
//  - dlss_custom.cpp: swapping the game's nvngx_dlss.dll (a Windows DLL).
#include <windows.h>

#include <memory>
#include <string>

#include <curl/curl.h>
#include <openssl/evp.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

#include "app.h"   // COGBOX_VERSION
#include "util.h"  // exe_dir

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

// ---- updates (0.7.2, Shagg 3 Dec: the native Linux build updates itself) ---------------------------------------------
// The AppImage is COGBox's own release asset now (github.com/Shagg88/COGBox). At start (CogBox.ini [Updates] Check, as on
// Windows) the latest release's tag is read from the redirect of /releases/latest (no API, nothing about the player sent)
// and, if it is newer, the release must also carry COGBox-linux-<tag>-x86_64.AppImage and its .sha256 (a Windows-only
// release offers nothing here). Update downloads both, checks the SHA-256, and replaces the AppImage the player started
// ($APPIMAGE) in place - same path, so their shortcut keeps working - keeping the previous one as <file>.old; the
// running image stays mounted from the old file. Restart runs the new AppImage, whose AppRun installs the new program
// files on start. Run without an AppImage (a build folder), Update only points to the releases page.
static const char *kReleases = "https://github.com/Shagg88/COGBox/releases";
static const char *kLatest = "https://github.com/Shagg88/COGBox/releases/latest";
static std::mutex g_updMu;
static std::atomic<int> g_updStarted{0}, g_updDone{0}, g_updUnreached{0}, g_updState{0};   // state: 0 idle 1 download 3 done -1 failed
static std::atomic<float> g_updProgress{0};
static std::string g_updCurrent, g_updLatest, g_updError;

static FILE *upd_log()
{
    static FILE *f = nullptr;
    if (!f) {
        std::string dir = exe_dir();
        f = fopen((dir + "/update-check.log").c_str(), "a");
    }
    return f;
}
static void ulog_linux(const std::string &line)
{
    if (FILE *f = upd_log()) { fprintf(f, "%s\n", line.c_str()); fflush(f); }
}
static bool version_newer_linux(const std::string &a, const std::string &b)   // a > b, dotted numbers
{
    std::vector<long> x, y;
    auto split = [](const std::string &s, std::vector<long> &v) {
        size_t i = 0;
        while (i < s.size()) {
            if (!isdigit((unsigned char)s[i])) { ++i; continue; }
            long n = 0;
            while (i < s.size() && isdigit((unsigned char)s[i])) n = n * 10 + (s[i++] - '0');
            v.push_back(n);
            if (i < s.size() && s[i] != '.') break;   // "0.7.2-beta": compare the numbers only
        }
    };
    split(a, x); split(b, y);
    for (size_t i = 0; i < std::max(x.size(), y.size()); ++i) {
        const long p = i < x.size() ? x[i] : 0, q = i < y.size() ? y[i] : 0;
        if (p != q) return p > q;
    }
    return false;
}
static size_t upd_sink(char *d, size_t s, size_t n, void *u) { ((std::string *)u)->append(d, s * n); return s * n; }
static CURL *upd_curl(const std::string &url)
{
    CURL *c = curl_easy_init();
    if (!c) return nullptr;
    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(c, CURLOPT_USERAGENT, "COGBox-linux/" COGBOX_VERSION);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    return c;
}
// 0 = no answer; else the HTTP status. body / location filled when asked for.
static long upd_get(const std::string &url, bool follow, std::string *body, std::string *location, long timeout_s)
{
    CURL *c = upd_curl(url);
    if (!c) return 0;
    std::string sink;
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, follow ? 1L : 0L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, timeout_s);
    if (!body) curl_easy_setopt(c, CURLOPT_NOBODY, 1L);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, upd_sink);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, body ? body : &sink);
    long code = 0;
    if (curl_easy_perform(c) == CURLE_OK) {
        curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
        char *loc = nullptr;
        if (location && curl_easy_getinfo(c, CURLINFO_REDIRECT_URL, &loc) == CURLE_OK && loc) *location = loc;
    }
    curl_easy_cleanup(c);
    return code;
}
static std::string upd_asset(const std::string &tag, const char *ext)
{
    return std::string(kReleases) + "/download/" + tag + "/COGBox-linux-" + tag + "-x86_64.AppImage" + ext;
}
static void upd_check_thread()
{
    std::string loc;
    const long code = upd_get(kLatest, false, nullptr, &loc, 30);
    std::string tag;
    const size_t at = loc.rfind("/tag/");
    if (at != std::string::npos) tag = loc.substr(at + 5);
    if (!tag.empty() && tag[0] == 'v') tag = tag.substr(1);
    if (tag.empty()) {
        g_updUnreached = 1;
        ulog_linux("update check: no answer from " + std::string(kLatest) + " (HTTP " + std::to_string(code) + ")");
    } else if (!version_newer_linux(tag, g_updCurrent)) {
        ulog_linux("update check: latest " + tag + ", this is " + g_updCurrent + " - no update");
    } else {
        // a release without the Linux AppImage (a Windows-only hotfix) is no update here
        const long a = upd_get(upd_asset(tag, ""), true, nullptr, nullptr, 30);
        const long h = upd_get(upd_asset(tag, ".sha256"), true, nullptr, nullptr, 30);
        if (a == 200 && h == 200) {
            std::lock_guard<std::mutex> l(g_updMu);
            g_updLatest = tag;
            ulog_linux("update check: " + tag + " is out, with its Linux AppImage - UPDATE AVAILABLE");
        } else {
            ulog_linux("update check: " + tag + " is out but has no Linux AppImage (HTTP " + std::to_string(a) + " / " +
                       std::to_string(h) + ") - no update here");
        }
    }
    g_updDone = 1;
}
int update_check_only(const std::string &, const std::wstring &) { return 0; }
// RecompLauncher installs and updates the game itself (its DEVELOPERS.md: every self-update off with RECOMPLAUNCHER=1)
bool update_managed_elsewhere() { const char *v = getenv("RECOMPLAUNCHER"); return v && strcmp(v, "1") == 0; }
bool update_managed_by_folder() { return false; }
void update_check_start(const std::string &current)
{
    if (g_updStarted.exchange(1)) return;
    g_updCurrent = current;
    if (update_managed_elsewhere()) {   // no request; About says RecompLauncher keeps it up to date
        ulog_linux("RecompLauncher keeps COGBox up to date (RECOMPLAUNCHER=1) - no update check");
        g_updDone = 1;
        return;
    }
    curl_global_init(CURL_GLOBAL_DEFAULT);
    std::thread(upd_check_thread).detach();
}
std::string update_newer()
{
    if (!g_updDone) return "";
    std::lock_guard<std::mutex> l(g_updMu);
    return g_updLatest;
}
bool update_checked() { return g_updDone != 0; }
bool update_unreached() { return g_updDone != 0 && g_updUnreached != 0; }
const char *update_page() { return kReleases; }

static int upd_progress(void *, curl_off_t total, curl_off_t now, curl_off_t, curl_off_t)
{
    if (total > 0) g_updProgress = float(double(now) / double(total));
    return 0;
}
static void upd_fail(const std::string &why)
{
    ulog_linux("update: " + why);
    { std::lock_guard<std::mutex> l(g_updMu); g_updError = why; }
    g_updState = -1;
}
static void upd_install_thread(std::string tag)
{
    const char *img = getenv("APPIMAGE");
    if (!img || !*img) { upd_fail(std::string("Not started from the AppImage - download the new one from ") + kReleases); return; }
    const std::string target = img, part = target + ".cogbox-new";
    std::string sums;
    if (upd_get(upd_asset(tag, ".sha256"), true, &sums, nullptr, 60) != 200 || sums.size() < 64) {
        upd_fail("Couldn't download the update's checksum. Try again later.");
        return;
    }
    std::string want = sums.substr(0, 64);
    for (char &ch : want) ch = (char)tolower((unsigned char)ch);
    FILE *f = fopen(part.c_str(), "wb");
    if (!f) { upd_fail("Can't write beside the AppImage (" + part + ") - is its folder writable?"); return; }
    CURL *c = upd_curl(upd_asset(tag, ""));
    long code = 0;
    CURLcode rc = CURLE_FAILED_INIT;
    if (c) {
        curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, fwrite);
        curl_easy_setopt(c, CURLOPT_WRITEDATA, f);
        curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, upd_progress);
        curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1024L);   // stalled for a minute = failed
        curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 60L);
        rc = curl_easy_perform(c);
        curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
        curl_easy_cleanup(c);
    }
    const bool wrote = fflush(f) == 0 && fsync(fileno(f)) == 0;
    fclose(f);
    if (rc != CURLE_OK || code != 200 || !wrote) {
        unlink(part.c_str());
        upd_fail("The download failed (" + std::string(curl_easy_strerror(rc)) + ", HTTP " + std::to_string(code) + "). Try again later.");
        return;
    }
    // the SHA-256 of what arrived
    std::string got;
    {
        FILE *r = fopen(part.c_str(), "rb");
        EVP_MD_CTX *md = EVP_MD_CTX_new();
        bool ok = r && md && EVP_DigestInit_ex(md, EVP_sha256(), nullptr) == 1;
        std::vector<unsigned char> buf(1 << 20);
        size_t n;
        while (ok && (n = fread(buf.data(), 1, buf.size(), r)) > 0) ok = EVP_DigestUpdate(md, buf.data(), n) == 1;
        unsigned char h[32]; unsigned int hl = 0;
        if (ok && EVP_DigestFinal_ex(md, h, &hl) == 1 && hl == 32) {
            char hex[65];
            for (int i = 0; i < 32; ++i) snprintf(hex + 2 * i, 3, "%02x", h[i]);
            got = hex;
        }
        if (md) EVP_MD_CTX_free(md);
        if (r) fclose(r);
    }
    if (got != want) {
        unlink(part.c_str());
        upd_fail("The download didn't match its checksum - nothing was changed. Try again later.");
        return;
    }
    chmod(part.c_str(), 0755);
    const std::string old = target + ".old";
    unlink(old.c_str());   // the version before last
    if (link(target.c_str(), old.c_str()) != 0) ulog_linux("update: couldn't keep the previous AppImage as " + old);
    if (rename(part.c_str(), target.c_str()) != 0) {
        unlink(part.c_str());
        upd_fail("Couldn't replace " + target + " (" + strerror(errno) + ").");
        return;
    }
    ulog_linux("update: " + target + " is now " + tag + " (sha256 " + got + "); the previous one is " + old);
    g_updProgress = 1;
    g_updState = 3;
}
void update_install_start(const std::string &version)
{
    const int st = g_updState;
    if (version.empty() || st == 1 || st == 3) return;   // a download running, or done (restart pending)
    { std::lock_guard<std::mutex> l(g_updMu); g_updError.clear(); }
    g_updState = 1;
    g_updProgress = 0;
    std::thread(upd_install_thread, version).detach();
}
int update_install_state(float *progress, std::string *error)
{
    if (progress) *progress = g_updProgress;
    if (error) { std::lock_guard<std::mutex> l(g_updMu); *error = g_updError; }
    return g_updState;
}
int update_tidy() { return 0; }
bool update_restart(bool)
{
    const char *img = getenv("APPIMAGE");
    if (!img || !*img) return false;
    const pid_t pid = fork();
    if (pid == 0) {
        setsid();
        unsetenv("APPIMAGE"); unsetenv("APPDIR"); unsetenv("ARGV0");   // the new image's runtime sets its own
        execl(img, img, (char *)nullptr);
        _exit(127);
    }
    return pid > 0;
}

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
