// COGBox - small helpers (see util.h)
#include "util.h"

#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <bcrypt.h>
#include <mutex>
#include <cstdlib>
#include <atomic>
#include <ctime>
#include <cstdio>
#include <cstring>
#include <algorithm>

std::wstring widen(const std::string &s)
{
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

std::filesystem::path cogbox_fspath(const std::string &utf8)
{
#ifdef COGBOX_WIN32_SHIM
    return std::filesystem::path(cogbox_posix_path(utf8));
#else
    return std::filesystem::path(widen(utf8));
#endif
}

std::string narrow(const std::wstring &w)
{
    if (w.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

std::wstring exe_dir_w()
{
    static std::wstring dir;
    if (dir.empty()) {
        std::wstring buf(32768, L'\0');
        DWORD n = GetModuleFileNameW(nullptr, &buf[0], (DWORD)buf.size());
        buf.resize(n);
        size_t slash = buf.find_last_of(L"\\/");
        dir = slash == std::wstring::npos ? L"." : buf.substr(0, slash);
    }
    return dir;
}

std::string exe_dir() { return narrow(exe_dir_w()); }

bool file_exists(const std::string &p)
{
    DWORD a = GetFileAttributesW(widen(p).c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

bool dir_exists(const std::string &p)
{
    DWORD a = GetFileAttributesW(widen(p).c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

bool make_dirs(const std::string &p)
{
    if (p.empty() || dir_exists(p)) return true;
    size_t slash = p.find_last_of("\\/");
    if (slash != std::string::npos && slash > 2) make_dirs(p.substr(0, slash));
    return CreateDirectoryW(widen(p).c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS;
}

bool read_file(const std::string &p, std::string &out, size_t limit)
{
    out.clear();
    HANDLE h = CreateFileW(widen(p).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz;
    if (!GetFileSizeEx(h, &sz) || (uint64_t)sz.QuadPart > limit) { CloseHandle(h); return false; }
    out.resize((size_t)sz.QuadPart);
    DWORD got = 0;
    bool ok = out.empty() || (ReadFile(h, &out[0], (DWORD)out.size(), &got, nullptr) && got == out.size());
    CloseHandle(h);
    return ok;
}

bool write_file(const std::string &p, const std::string &data)
{
    std::wstring w = widen(p), tmp = w + L".tmp-cogbox";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wrote = 0;
    bool ok = data.empty() || (WriteFile(h, data.data(), (DWORD)data.size(), &wrote, nullptr) && wrote == data.size());
    CloseHandle(h);
    if (!ok || !MoveFileExW(tmp.c_str(), w.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

uint64_t file_size(const std::string &p)
{
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExW(widen(p).c_str(), GetFileExInfoStandard, &d)) return 0;
    return ((uint64_t)d.nFileSizeHigh << 32) | d.nFileSizeLow;
}

std::string join(const std::string &a, const std::string &b)
{
#ifdef COGBOX_WIN32_SHIM   // COGBox-linux: Linux paths ("Gears2\\native" literals included)
    std::string x = a, y = b;
    for (char &c : x) if (c == '\\') c = '/';
    for (char &c : y) if (c == '\\') c = '/';
    if (x.empty()) return y;
    if (x.back() == '/') return x + y;
    return x + "/" + y;
#else
    if (a.empty()) return b;
    if (a.back() == '\\' || a.back() == '/') return a + b;
    return a + "\\" + b;
#endif
}

std::string now_stamp()
{
    SYSTEMTIME t;
    GetLocalTime(&t);
    char b[32];
    snprintf(b, sizeof b, "%04u%02u%02u-%02u%02u%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    return b;
}

std::string today_text()
{
    SYSTEMTIME t;
    GetLocalTime(&t);
    char b[16];
    snprintf(b, sizeof b, "%04u-%02u-%02u", t.wYear, t.wMonth, t.wDay);
    return b;
}

int64_t unix_now() { return (int64_t)time(nullptr); }

std::string human_duration(int64_t s)
{
    if (s < 60) return "under a minute";
    int64_t m = s / 60, h = m / 60;
    m %= 60;
    char b[48];
    if (h == 0) snprintf(b, sizeof b, "%d min", (int)m);
    else if (m == 0) snprintf(b, sizeof b, "%d h", (int)h);
    else snprintf(b, sizeof b, "%d h %d min", (int)h, (int)m);
    return b;
}

std::string human_bytes(uint64_t n)
{
    char b[32];
    if (n >= (1ull << 30)) snprintf(b, sizeof b, "%.1f GB", n / 1073741824.0);
    else if (n >= (1ull << 20)) snprintf(b, sizeof b, "%.0f MB", n / 1048576.0);
    else snprintf(b, sizeof b, "%.0f KB", n / 1024.0);
    return b;
}

// ---- Ini -------------------------------------------------------------------------------------------------------------
static std::string trim(const std::string &s)
{
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

static bool is_section(const std::string &line, std::string *name)
{
    std::string t = trim(line);
    if (t.size() < 2 || t[0] != '[' || t.back() != ']') return false;
    if (name) *name = trim(t.substr(1, t.size() - 2));
    return true;
}

static bool split_kv(const std::string &line, std::string &k, std::string &v)
{
    std::string t = trim(line);
    if (t.empty() || t[0] == ';' || t[0] == '#') return false;
    size_t eq = t.find('=');
    if (eq == std::string::npos) return false;
    k = trim(t.substr(0, eq));
    v = trim(t.substr(eq + 1));
    return !k.empty();
}

static bool ieq(const std::string &a, const std::string &b)
{
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) { return tolower((unsigned char)x) == tolower((unsigned char)y); });
}

bool Ini::load(const std::string &p)
{
    path = p;
    lines.clear();
    std::string data;
    if (!read_file(p, data, 8u << 20)) return false;
    if (data.size() >= 3 && (unsigned char)data[0] == 0xEF && (unsigned char)data[1] == 0xBB && (unsigned char)data[2] == 0xBF) data.erase(0, 3);
    size_t at = 0;
    while (at <= data.size()) {
        size_t nl = data.find('\n', at);
        std::string l = data.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        lines.push_back(l);
        if (nl == std::string::npos) break;
        at = nl + 1;
    }
    while (!lines.empty() && trim(lines.back()).empty()) lines.pop_back();
    return true;
}

bool Ini::save() const
{
    std::string out;
    for (auto &l : lines) out += l + "\r\n";
    return write_file(path, out);
}

std::string Ini::get(const std::string &sec, const std::string &key, const std::string &def) const
{
    std::string cur, k, v;
    for (auto &l : lines) {
        if (is_section(l, &cur)) continue;
        if (ieq(cur, sec) && split_kv(l, k, v) && ieq(k, key)) return v;
    }
    return def;
}

int Ini::geti(const std::string &sec, const std::string &key, int def) const
{
    std::string v = get(sec, key, "");
    if (v.empty()) return def;
    char *e = nullptr;
    long n = strtol(v.c_str(), &e, 10);
    return e && *e == 0 ? (int)n : def;
}

int64_t Ini::geti64(const std::string &sec, const std::string &key, int64_t def) const
{
    std::string v = get(sec, key, "");
    if (v.empty()) return def;
    char *e = nullptr;
    long long n = strtoll(v.c_str(), &e, 10);
    return e && *e == 0 ? (int64_t)n : def;
}

void Ini::set(const std::string &sec, const std::string &key, const std::string &value)
{
    std::string cur, k, v;
    int secEnd = -1;
    for (size_t i = 0; i < lines.size(); i++) {
        if (is_section(lines[i], &cur)) { if (ieq(cur, sec)) secEnd = (int)i + 1; continue; }
        if (ieq(cur, sec)) {
            if (split_kv(lines[i], k, v) && ieq(k, key)) { lines[i] = key + " = " + value; return; }
            if (!trim(lines[i]).empty()) secEnd = (int)i + 1;
        }
    }
    if (secEnd < 0) {
        if (!lines.empty()) lines.push_back("");
        lines.push_back("[" + sec + "]");
        lines.push_back(key + " = " + value);
        return;
    }
    lines.insert(lines.begin() + secEnd, key + " = " + value);
}

void Ini::remove(const std::string &sec, const std::string &key)
{
    std::string cur, k, v;
    for (size_t i = 0; i < lines.size(); i++) {
        if (is_section(lines[i], &cur)) continue;
        if (ieq(cur, sec) && split_kv(lines[i], k, v) && ieq(k, key)) { lines.erase(lines.begin() + i); return; }
    }
}

std::vector<std::pair<std::string, std::string>> Ini::section(const std::string &sec) const
{
    std::vector<std::pair<std::string, std::string>> out;
    std::string cur, k, v;
    for (auto &l : lines) {
        if (is_section(l, &cur)) continue;
        if (ieq(cur, sec) && split_kv(l, k, v)) out.push_back({k, v});
    }
    return out;
}

void Ini::clear_section(const std::string &sec)
{
    std::string cur, k, v;
    for (size_t i = 0; i < lines.size();) {
        if (is_section(lines[i], &cur)) { i++; continue; }
        if (ieq(cur, sec) && split_kv(lines[i], k, v)) lines.erase(lines.begin() + i);
        else i++;
    }
}

void Ini::remove_section(const std::string &sec)
{
    std::string cur;
    bool in = false;
    for (size_t i = 0; i < lines.size();) {
        if (is_section(lines[i], &cur)) in = ieq(cur, sec);
        if (in) lines.erase(lines.begin() + i);
        else i++;
    }
}

// ---- Windows' own boxes ---------------------------------------------------------------------------------------------
// 0.6.2 review R7: under Wine (Proton, CrossOver) ShellExecute opens a folder or a local file in Wine's own Explorer or
// Notepad. Wine's winebrowser turns a Windows path (Z:\home\..., or one in the prefix) into its Linux / Mac path and
// hands it to xdg-open (Linux) or /usr/bin/open (Mac): the player's own file manager or Finder. Web pages keep going
// through ShellExecute (Wine sends them to winebrowser by itself).
static bool under_wine()
{
    static const bool w = GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") != nullptr;
    return w;
}

void shell_open(const std::string &target)
{
    const bool url = target.find("://") != std::string::npos || target.rfind("mailto:", 0) == 0;
    if (under_wine() && !url) {
        std::string t = target;   // review r10: a trailing \ would escape the closing quote
        while (t.size() > 3 && (t.back() == '\\' || t.back() == '/')) t.pop_back();
        const std::wstring arg = L"\"" + widen(t) + L"\"";
        if ((INT_PTR)ShellExecuteW(nullptr, L"open", L"winebrowser.exe", arg.c_str(), nullptr, SW_SHOWNORMAL) > 32) return;
    }
    ShellExecuteW(nullptr, L"open", widen(target).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void shell_select(const std::string &file)
{
    if (under_wine()) {   // Linux file managers and Finder have no "/select": the file's folder
        const size_t sl = file.find_last_of("\\/");
        if (sl != std::string::npos) shell_open(file.substr(0, sl));
        return;
    }
    const std::wstring args = L"/select,\"" + widen(file) + L"\"";
    ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
}

#ifdef COGBOX_WIN32_SHIM
// COGBox-linux: the desktop's own file dialog through zenity or kdialog (Windows' COM dialogs don't exist here)
static std::string shq(const std::string &s)
{
    std::string o = "'";
    for (char c : s) { if (c == '\'') o += "'\\''"; else o += c; }
    return o + "'";
}
static std::string linux_dialog(const wchar_t *title, const wchar_t *filter, bool folder, bool save, const std::string &def)
{
    std::vector<std::pair<std::string, std::string>> specs;   // "ISO images", "*.iso;*.god"
    if (filter)
        for (const wchar_t *p = filter; *p;) {
            const wchar_t *name = p; p += wcslen(p) + 1;
            if (!*p) break;
            const wchar_t *spec = p; p += wcslen(p) + 1;
            specs.push_back({narrow(name), narrow(spec)});
        }
    const std::string t = title ? narrow(title) : std::string("COGBox");
    const char *home = getenv("HOME");
    std::string cmd;
    // KDE's own dialog on KDE (zenity there can open behind the launcher on Wayland, and the launcher, waiting for it,
    // looks frozen); zenity elsewhere, kdialog when it's the only one
    const char *desk = getenv("XDG_CURRENT_DESKTOP");
    const bool kde = desk && strstr(desk, "KDE") && system("command -v kdialog >/dev/null 2>&1") == 0;
    if (!kde && system("command -v zenity >/dev/null 2>&1") == 0) {
        cmd = "zenity --file-selection --title=" + shq(t);
        if (folder) cmd += " --directory";
        if (save) cmd += " --save --confirm-overwrite" + (def.empty() ? std::string() : " --filename=" + shq(def));
        for (auto &sp : specs) {
            std::string pat = sp.second;
            for (char &c : pat) if (c == ';') c = ' ';
            cmd += " --file-filter=" + shq(sp.first + " | " + pat);
        }
    } else if (system("command -v kdialog >/dev/null 2>&1") == 0) {
        std::string pats;
        for (auto &sp : specs) {
            std::string pat = sp.second;
            for (char &c : pat) if (c == ';') c = ' ';
            pats += (pats.empty() ? "" : "\n") + pat + "|" + sp.first;
        }
        const std::string start = save && !def.empty() ? def : std::string(home ? home : "/");
        cmd = std::string("kdialog --title ") + shq(t) + (folder ? " --getexistingdirectory " : save ? " --getsavefilename " : " --getopenfilename ") +
              shq(start) + (folder || pats.empty() ? "" : " " + shq(pats));
    } else {
        return "";   // no dialog program: dropping files on the window still works
    }
    std::string out;
    if (FILE *f = popen((cmd + " 2>/dev/null").c_str(), "r")) {
        char buf[4096];
        while (fgets(buf, sizeof buf, f)) out += buf;
        pclose(f);
    }
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    return out;
}
#endif

static std::string pick(const wchar_t *title, const wchar_t *filter, bool folder)
{
#ifdef COGBOX_WIN32_SHIM
    return linux_dialog(title, filter, folder, false, "");
#endif
    std::string result;
    HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    IFileOpenDialog *d = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_IFileOpenDialog, (void **)&d))) {
        DWORD opts = 0;
        d->GetOptions(&opts);
        d->SetOptions(opts | FOS_FORCEFILESYSTEM | (folder ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST));
        d->SetTitle(title);
        std::vector<COMDLG_FILTERSPEC> specs;
        if (filter && !folder)
            for (const wchar_t *p = filter; *p;) {
                const wchar_t *name = p; p += wcslen(p) + 1;
                if (!*p) break;
                const wchar_t *spec = p; p += wcslen(p) + 1;
                specs.push_back({name, spec});
            }
        if (!specs.empty()) d->SetFileTypes((UINT)specs.size(), specs.data());
        if (SUCCEEDED(d->Show(nullptr))) {
            IShellItem *it = nullptr;
            if (SUCCEEDED(d->GetResult(&it))) {
                PWSTR p = nullptr;
                if (SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p))) { result = narrow(p); CoTaskMemFree(p); }
                it->Release();
            }
        }
        d->Release();
    }
    if (SUCCEEDED(init)) CoUninitialize();
    return result;
}

std::string pick_folder(const wchar_t *title) { return pick(title, nullptr, true); }
std::string pick_file(const wchar_t *title, const wchar_t *filter) { return pick(title, filter, false); }

std::string pick_save_file(const wchar_t *title, const wchar_t *filter, const std::string &default_name, const wchar_t *default_ext)
{
#ifdef COGBOX_WIN32_SHIM
    return linux_dialog(title, filter, false, true, default_name);
#endif
    std::string result;
    HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    IFileSaveDialog *d = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_IFileSaveDialog, (void **)&d))) {
        DWORD opts = 0;
        d->GetOptions(&opts);
        d->SetOptions(opts | FOS_FORCEFILESYSTEM | FOS_OVERWRITEPROMPT);
        d->SetTitle(title);
        std::vector<COMDLG_FILTERSPEC> specs;
        if (filter)
            for (const wchar_t *p = filter; *p;) {
                const wchar_t *name = p; p += wcslen(p) + 1;
                if (!*p) break;
                const wchar_t *spec = p; p += wcslen(p) + 1;
                specs.push_back({name, spec});
            }
        if (!specs.empty()) d->SetFileTypes((UINT)specs.size(), specs.data());
        if (default_ext) d->SetDefaultExtension(default_ext);
        if (!default_name.empty()) d->SetFileName(widen(default_name).c_str());
        if (SUCCEEDED(d->Show(nullptr))) {
            IShellItem *it = nullptr;
            if (SUCCEEDED(d->GetResult(&it))) {
                PWSTR p = nullptr;
                if (SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &p))) { result = narrow(p); CoTaskMemFree(p); }
                it->Release();
            }
        }
        d->Release();
    }
    if (SUCCEEDED(init)) CoUninitialize();
    return result;
}

std::string desktop_dir()
{
    PWSTR p = nullptr;
    std::string r;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &p))) r = narrow(p);
    if (p) CoTaskMemFree(p);
    return r.empty() ? exe_dir() : r;
}

bool any_game_exe_running()   // review r369 (util.h)
{
    static std::atomic<uint64_t> checked_at{0};
    static std::atomic<bool> running{false};
    const uint64_t now = GetTickCount64();
    const uint64_t at = checked_at.load(std::memory_order_acquire);
    if (at && now - at < 1000) return running.load(std::memory_order_relaxed);
    bool found = false;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe;
        pe.dwSize = sizeof pe;
        for (BOOL ok = Process32FirstW(snap, &pe); ok && !found; ok = Process32NextW(snap, &pe)) {
            for (const wchar_t *n : { L"gow1.exe", L"gow2.exe", L"gow3.exe", L"gowj.exe",
                                      L"gow1", L"gow2", L"gow3", L"gowj" })   // COGBox-linux: the native builds
                if (_wcsicmp(pe.szExeFile, n) == 0) { found = true; break; }
        }
        CloseHandle(snap);
    }
    running.store(found, std::memory_order_relaxed);
    checked_at.store(now ? now : 1, std::memory_order_release);
    return found;
}

// ---- review r369 F1 (util.h) ----
// The real path of a file or folder (links followed; "" when it can't be opened). Review r369 F1: Wine shows a Unix
// symlink as a plain folder (no reparse-point attribute), so the attribute alone can't tell a link; the real path can.
std::wstring real_path(const std::wstring &p)
{
    HANDLE h = CreateFileW(p.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) return L"";
    std::wstring out(1024, L'\0');
    DWORD n = GetFinalPathNameByHandleW(h, &out[0], (DWORD)out.size(), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (n >= out.size()) { out.resize(n + 1); n = GetFinalPathNameByHandleW(h, &out[0], (DWORD)out.size(), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS); }
    CloseHandle(h);
    if (n == 0 || n >= out.size()) return L"";
    out.resize(n);
    return out;
}
static bool same_path_u(const std::wstring &a, const std::wstring &b)
{
    return !a.empty() && CompareStringOrdinal(a.c_str(), (int)a.size(), b.c_str(), (int)b.size(), TRUE) == CSTR_EQUAL;
}
// dir's real path is real_parent\name: a folder in its place, not a link to somewhere else
bool is_plain_child(const std::wstring &real_parent, const std::wstring &child_path, const std::wstring &name)
{
    return same_path_u(real_path(child_path), real_parent + L"\\" + name);
}


// ---- review r369 audit F1 (util.h): folders COGBox made itself ----
// A claim is a random token in <dir>\.cogbox-owned and a line "token volume index" in <COGBox>\fabricator\owned.txt:
// the folder's own identity (volume serial and file index - an inode on Wine), so a marker copied or linked into
// another folder doesn't make that folder COGBox's. A rename on the same volume keeps the identity.
static std::mutex g_owned_mutex;
static std::string owned_registry() { return join(join(exe_dir(), "fabricator"), "owned.txt"); }
static std::string owned_marker(const std::string &dir) { return join(dir, ".cogbox-owned"); }
static std::string trim_ws(std::string s)
{
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ')) s.pop_back();
    return s;
}
bool file_identity(const std::string &path, uint64_t *volume, uint64_t *index, uint32_t *links)
{
    HANDLE h = CreateFileW(widen(path).c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    BY_HANDLE_FILE_INFORMATION fi;
    const bool ok = GetFileInformationByHandle(h, &fi) != 0;
    CloseHandle(h);
    if (!ok) return false;
    if (volume) *volume = fi.dwVolumeSerialNumber;
    if (index) *index = ((uint64_t)fi.nFileIndexHigh << 32) | fi.nFileIndexLow;
    if (links) *links = fi.nNumberOfLinks;
    return true;
}
static std::string hex64(uint64_t v) { char b[20]; snprintf(b, sizeof b, "%llx", (unsigned long long)v); return b; }
static std::string identity_text(const std::string &path)
{
    uint64_t v = 0, i = 0;
    if (!file_identity(path, &v, &i, nullptr)) return "";
    return hex64(v) + " " + hex64(i);
}
static bool registry_lines(std::vector<std::string> &out)   // false: the list is there but can't be read
{
    out.clear();
    std::string reg;
    if (!read_file(owned_registry(), reg, 8u << 20))
        return GetFileAttributesW(widen(owned_registry()).c_str()) == INVALID_FILE_ATTRIBUTES;   // none yet: an empty list
    for (size_t at = 0; at < reg.size();) {
        size_t e = reg.find('\n', at);
        if (e == std::string::npos) e = reg.size();
        const std::string l = trim_ws(reg.substr(at, e - at));
        if (!l.empty()) out.push_back(l);
        at = e + 1;
    }
    return true;
}
static bool registry_write(const std::vector<std::string> &lines)
{
    std::string out;
    for (const std::string &l : lines) out += l + "\n";
    return make_dirs(join(exe_dir(), "fabricator")) && write_file(owned_registry(), out);
}
bool dir_claim(const std::string &dir)
{
    unsigned char rnd[16];
    if (BCryptGenRandom(nullptr, rnd, sizeof rnd, BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) return false;
    static const char *hx = "0123456789abcdef";
    std::string tok;
    for (unsigned char c : rnd) { tok += hx[c >> 4]; tok += hx[c & 15]; }
    const std::string id = identity_text(dir);
    if (id.empty()) return false;
    std::lock_guard<std::mutex> lock(g_owned_mutex);
    std::vector<std::string> lines;
    if (!registry_lines(lines)) return false;   // there but unreadable: never rewritten as a shorter list
    lines.push_back(tok + " " + id);
    if (!registry_write(lines)) return false;
    return write_file(owned_marker(dir), tok + "\n");
}
// the marker's lines (the token first), read only from a plain file really inside dir (not a link to another folder's)
static bool marker_lines(const std::string &dir, std::vector<std::string> &out)
{
    out.clear();
    const std::string m = owned_marker(dir);
    const DWORD at = GetFileAttributesW(widen(m).c_str());
    if (at == INVALID_FILE_ATTRIBUTES || (at & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) return false;
    const std::wstring realDir = real_path(widen(dir));
    if (realDir.empty() || !is_plain_child(realDir, widen(m), L".cogbox-owned")) return false;
    uint32_t links = 0;
    if (!file_identity(m, nullptr, nullptr, &links) || links != 1) return false;   // a hard link to another's marker
    std::string t;
    if (!read_file(m, t, 16u << 20)) return false;
    for (size_t p = 0; p < t.size();) {
        size_t e = t.find('\n', p);
        if (e == std::string::npos) e = t.size();
        out.push_back(trim_ws(t.substr(p, e - p)));
        p = e + 1;
    }
    return !out.empty();
}
static std::string owned_token(const std::string &dir)
{
    std::vector<std::string> l;
    if (!marker_lines(dir, l)) return "";
    const std::string &t = l[0];
    return t.size() == 32 && t.find_first_not_of("0123456789abcdef") == std::string::npos ? t : "";
}
bool dir_owned(const std::string &dir)
{
    const std::string tok = owned_token(dir);
    if (tok.empty()) return false;
    const std::string id = identity_text(dir);
    if (id.empty()) return false;
    std::lock_guard<std::mutex> lock(g_owned_mutex);
    std::vector<std::string> lines;
    if (!registry_lines(lines)) return false;
    return std::find(lines.begin(), lines.end(), tok + " " + id) != lines.end();
}
void dir_disown_token(const std::string &tok)
{
    if (tok.empty()) return;
    std::lock_guard<std::mutex> lock(g_owned_mutex);
    std::vector<std::string> lines, keep;
    if (!registry_lines(lines)) return;
    for (const std::string &l : lines) if (l.compare(0, tok.size() + 1, tok + " ") != 0) keep.push_back(l);
    if (keep.size() != lines.size()) registry_write(keep);
}
std::string dir_owned_token(const std::string &dir) { return owned_token(dir); }

// After COGBox unpacked into dir: every file and folder in it with its identity, in the marker after the token, so a
// removal later deletes exactly these and nothing a link or a swapped-in name points at.
static void list_contents(const std::string &dir, const std::wstring &realDir, const std::string &rel, std::string &out, size_t &n)
{
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileW(widen(join(dir, "*")).c_str(), &fd);
    if (f == INVALID_HANDLE_VALUE) return;
    do {
        const std::wstring nm = fd.cFileName;
        if (nm == L"." || nm == L".." || (rel.empty() && nm == L".cogbox-owned")) continue;
        const std::string p = join(dir, narrow(nm)), r = rel.empty() ? narrow(nm) : rel + "\\" + narrow(nm);
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) || !is_plain_child(realDir, widen(p), nm)) continue;
        const std::string id = identity_text(p);
        if (id.empty() || ++n > 200000) continue;
        const bool isDir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        out += std::string(isDir ? "D " : "F ") + id + " " + r + "\n";
        if (isDir) list_contents(p, realDir + L"\\" + nm, r, out, n);
    } while (FindNextFileW(f, &fd));
    FindClose(f);
}
bool dir_record_contents(const std::string &dir)
{
    const std::string tok = owned_token(dir);
    if (tok.empty()) return false;
    const std::wstring realDir = real_path(widen(dir));
    if (realDir.empty()) return false;
    std::string out = tok + "\n";
    size_t n = 0;
    list_contents(dir, realDir, "", out, n);
    return write_file(owned_marker(dir), out);
}
// The marker's list: (is folder, volume, index, relative path); false when there is no list (an unpacking cut short)
bool dir_recorded_contents(const std::string &dir, std::vector<OwnedEntry> &out)
{
    out.clear();
    std::vector<std::string> l;
    if (!marker_lines(dir, l) || l.size() < 2) return false;
    for (size_t i = 1; i < l.size(); i++) {
        const std::string &x = l[i];
        if (x.size() < 7 || (x[0] != 'F' && x[0] != 'D') || x[1] != ' ') continue;
        const size_t a = x.find(' ', 2), b = a == std::string::npos ? a : x.find(' ', a + 1);
        if (b == std::string::npos) continue;
        OwnedEntry e;
        e.folder = x[0] == 'D';
        e.volume = strtoull(x.substr(2, a - 2).c_str(), nullptr, 16);
        e.index = strtoull(x.substr(a + 1, b - a - 1).c_str(), nullptr, 16);
        e.rel = x.substr(b + 1);
        if (e.rel.empty() || e.rel.find(':') != std::string::npos || e.rel.find("..") != std::string::npos || e.rel[0] == '\\') continue;
        out.push_back(e);
    }
    return true;
}
bool running_under_wine() { return under_wine(); }
// 0.7.3: Wine's host system (ntdll's wine_get_host_version: "Linux" under Proton / Wine on Linux, "Darwin" under
// CrossOver on a Mac); false on Windows
bool wine_host_is_linux()
{
    static const bool l = [] {
        typedef void(__cdecl *HostFn)(const char **sysname, const char **release);
        auto fn = reinterpret_cast<HostFn>(reinterpret_cast<void *>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_host_version")));
        if (!fn) return false;
        // 0.7.3 hotfix: the native Linux launcher answers these Wine calls itself (linux/launcher/win32) with
        // wine_get_version = "native" - it is not running through Proton / Wine, so no "native build exists" notice
        typedef const char *(__cdecl *VerFn)();
        auto ver = reinterpret_cast<VerFn>(reinterpret_cast<void *>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version")));
        if (ver && ver() && std::string(ver()) == "native") return false;
        const char *sys = nullptr, *rel = nullptr;
        fn(&sys, &rel);
        return sys && std::string(sys) == "Linux";
    }();
    return l;
}
