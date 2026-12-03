// COGBox - a problem report in one zip (adapted from Athelas' report.cpp, same author; see report.h)
#include "report.h"
#include "net_scrub.h"
#include "util.h"

#include <windows.h>
#include <dxgi.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <vector>
#if defined(__GNUC__) && (defined(__x86_64__) || defined(__i386__))
#include <cpuid.h>
#endif

#include "../third_party/miniz/miniz.h"

// ---- the PC ----------------------------------------------------------------------------------------------
static std::string reg_string(HKEY root, const char *key, const char *value)
{
    char b[512];
    DWORD n = sizeof b;
    if (RegGetValueA(root, key, value, RRF_RT_REG_SZ, NULL, b, &n) != ERROR_SUCCESS) return "";
    return b;
}

static std::string trim(std::string s)
{
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.pop_back();
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) i++;
    return s.substr(i);
}

static std::string windows_text()
{
    // RtlGetVersion tells the truth where GetVersionEx says "Windows 8" to programs without a manifest entry
    typedef LONG(WINAPI * RtlGetVersionFn)(OSVERSIONINFOW *);
    HMODULE nt = GetModuleHandleA("ntdll.dll");
    OSVERSIONINFOW v = {};
    v.dwOSVersionInfoSize = sizeof v;
    if (RtlGetVersionFn f = nt ? (RtlGetVersionFn)(void *)GetProcAddress(nt, "RtlGetVersion") : nullptr) f(&v);
    const char *cv = "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
    std::string product = reg_string(HKEY_LOCAL_MACHINE, cv, "ProductName");
    // Windows 11 still calls itself Windows 10 in ProductName: the build number decides
    if (v.dwBuildNumber >= 22000 && product.rfind("Windows 10", 0) == 0) product.replace(0, 10, "Windows 11");
    std::string display = reg_string(HKEY_LOCAL_MACHINE, cv, "DisplayVersion");
    char b[64];
    snprintf(b, sizeof b, "%lu.%lu.%lu", v.dwMajorVersion, v.dwMinorVersion, v.dwBuildNumber);
    std::string s = (product.empty() ? "Windows" : product) + (display.empty() ? "" : " " + display) + " (" + b + ")";
    // Wine and Proton (Linux, Steam Deck) say which version they are
    typedef const char *(CDECL * WineVersionFn)();
    if (WineVersionFn w = nt ? (WineVersionFn)(void *)GetProcAddress(nt, "wine_get_version") : nullptr) s += std::string(", Wine ") + w();
    return s;
}

static std::string machine_text()
{
    typedef BOOL(WINAPI * Wow64Fn)(HANDLE, USHORT *, USHORT *);
    USHORT proc = 0, native = 0;
    Wow64Fn f = (Wow64Fn)(void *)GetProcAddress(GetModuleHandleA("kernel32.dll"), "IsWow64Process2");
    if (f && f(GetCurrentProcess(), &proc, &native))
        return native == 0xAA64 ? "ARM64" : native == 0x8664 ? "x64" : native == 0x14C ? "x86" : "unknown";
    BOOL wow = FALSE;
    IsWow64Process(GetCurrentProcess(), &wow);
    return wow ? "x64" : "x86";
}

static std::string wide_utf8(const wchar_t *w)
{
    char b[512];
    if (!WideCharToMultiByte(CP_UTF8, 0, w, -1, b, sizeof b, NULL, NULL)) return "";
    return b;
}

// Each graphics adapter with its memory and driver version, through DXGI (loaded only here)
static std::vector<std::string> adapters_text()
{
    std::vector<std::string> out;
    HMODULE dx = LoadLibraryA("dxgi.dll");
    if (!dx) return out;
    typedef HRESULT(WINAPI * CreateFn)(REFIID, void **);
    CreateFn create = (CreateFn)(void *)GetProcAddress(dx, "CreateDXGIFactory1");
    IDXGIFactory1 *fac = nullptr;
    if (create && SUCCEEDED(create(__uuidof(IDXGIFactory1), (void **)&fac))) {
        IDXGIAdapter1 *ad = nullptr;
        for (UINT i = 0; i < 8 && SUCCEEDED(fac->EnumAdapters1(i, &ad)) && ad; i++) {   // r35: any failure ends the walk (no null use)
            DXGI_ADAPTER_DESC1 d;
            if (SUCCEEDED(ad->GetDesc1(&d)) && !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
                std::string s = wide_utf8(d.Description);
                char b[96];
                snprintf(b, sizeof b, " (%u MB, vendor %04X device %04X", (unsigned)(d.DedicatedVideoMemory >> 20),
                         d.VendorId, d.DeviceId);
                s += b;
                LARGE_INTEGER umd;
                if (SUCCEEDED(ad->CheckInterfaceSupport(__uuidof(IDXGIDevice), &umd))) {
                    snprintf(b, sizeof b, ", driver %u.%u.%u.%u", HIWORD(umd.HighPart), LOWORD(umd.HighPart),
                             HIWORD(umd.LowPart), LOWORD(umd.LowPart));
                    s += b;
                }
                s += ")";
                if (std::find(out.begin(), out.end(), s) == out.end()) out.push_back(s);
            }
            ad->Release();
        }
        fac->Release();
    }
    FreeLibrary(dx);
    return out;
}

std::string report_graphics_fingerprint()
{
    std::vector<std::string> ads = adapters_text();
    std::sort(ads.begin(), ads.end());   // (review r91897: DXGI lists the adapter driving the main display first - that changes)
    std::string s;
    for (const std::string &a : ads) s += a + "; ";
    return s;
}

std::vector<std::string> report_gpu_names()
{
    std::vector<std::string> out;
    HMODULE dx = LoadLibraryA("dxgi.dll");
    if (!dx) return out;
    typedef HRESULT(WINAPI * CreateFn)(REFIID, void **);
    CreateFn create = (CreateFn)(void *)GetProcAddress(dx, "CreateDXGIFactory1");
    IDXGIFactory1 *fac = nullptr;
    if (create && SUCCEEDED(create(__uuidof(IDXGIFactory1), (void **)&fac))) {
        IDXGIAdapter1 *ad = nullptr;
        for (UINT i = 0; i < 8 && SUCCEEDED(fac->EnumAdapters1(i, &ad)) && ad; i++) {   // r35: any failure ends the walk (no null use)
            DXGI_ADAPTER_DESC1 d;
            if (SUCCEEDED(ad->GetDesc1(&d)) && !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
                std::string s = wide_utf8(d.Description);
                if (!s.empty() && std::find(out.begin(), out.end(), s) == out.end()) out.push_back(s);
            }
            ad->Release();
        }
        fac->Release();
    }
    FreeLibrary(dx);
    return out;
}

std::vector<GpuCard> report_gpu_cards()
{
    std::vector<GpuCard> out;
    HMODULE dx = LoadLibraryA("dxgi.dll");
    if (!dx) return out;
    // r35: the games only use cards that run DirectX 12 at feature level 11_0 (gpu_system.cpp): list only those.
    // D3D12CreateDevice with no device pointer only answers whether it could be made. No d3d12.dll: no filter.
    typedef HRESULT(WINAPI * D3D12CreateFn)(IUnknown *, int, REFIID, void **);
    HMODULE d12 = LoadLibraryA("d3d12.dll");
    D3D12CreateFn d12create = d12 ? (D3D12CreateFn)(void *)GetProcAddress(d12, "D3D12CreateDevice") : nullptr;
    typedef HRESULT(WINAPI * CreateFn)(REFIID, void **);
    CreateFn create = (CreateFn)(void *)GetProcAddress(dx, "CreateDXGIFactory1");
    IDXGIFactory1 *fac = nullptr;
    if (create && SUCCEEDED(create(__uuidof(IDXGIFactory1), (void **)&fac))) {
        IDXGIAdapter1 *ad = nullptr;
        for (UINT i = 0; i < 8 && SUCCEEDED(fac->EnumAdapters1(i, &ad)) && ad; i++) {   // r35: any failure ends the walk (no null use)
            DXGI_ADAPTER_DESC1 d;
            if (SUCCEEDED(ad->GetDesc1(&d)) && !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
                // r35: the name as the settings keep it (sanitize_text for GraphicsCard: no control characters or
                // quotes, trimmed), so a saved choice always equals its list entry
                std::string s;
                for (unsigned char ch : wide_utf8(d.Description)) if (ch >= 0x20 && ch != 0x7f && ch != '"') s += (char)ch;
                while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.pop_back();
                while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.erase(s.begin());
                // 0x0000b000 = D3D_FEATURE_LEVEL_11_0; IID of ID3D12Device {189819f1-1db6-4b57-be54-1821339b85f7}
                static const GUID kIidD3D12Device = { 0x189819f1, 0x1db6, 0x4b57, { 0xbe, 0x54, 0x18, 0x21, 0x33, 0x9b, 0x85, 0xf7 } };
                const bool d12ok = !d12create || SUCCEEDED(d12create(ad, 0xb000, kIidD3D12Device, nullptr));
                std::string low = s;
                for (char &c : low) c = (char)tolower((unsigned char)c);
                const bool basic = low.find("microsoft basic") != std::string::npos;   // Basic Render Driver / Display Adapter
                bool dup = false;
                for (const GpuCard &c : out) dup |= c.name == s;
                if (!s.empty() && !basic && !dup && d12ok) out.push_back({ s, (unsigned)(d.DedicatedVideoMemory >> 20) });
            }
            ad->Release();
        }
        fac->Release();
    }
    if (d12) FreeLibrary(d12);
    FreeLibrary(dx);
    return out;
}

// PF_AVX2_INSTRUCTIONS_AVAILABLE first. 0.6.2 Proton / CrossOver review (R2): older Wine / CrossOver builds don't fill that
// flag, so a real AVX2 CPU (or Rosetta on macOS 15+, which has AVX2) was refused. Then ask the CPU itself: CPUID leaf 7 EBX
// bit 5 (AVX2), with leaf 1's OSXSAVE + AVX bits and XGETBV saying the system saves the YMM registers.
bool cpu_has_avx2()
{
    if (IsProcessorFeaturePresent(40)) return true;
#if defined(__GNUC__) && (defined(__x86_64__) || defined(__i386__))
    unsigned a = 0, b = 0, c = 0, d = 0;
    if (!__get_cpuid(0, &a, &b, &c, &d) || a < 7) return false;
    if (!__get_cpuid(1, &a, &b, &c, &d)) return false;
    if (!(c & (1u << 27)) || !(c & (1u << 28))) return false;   // OSXSAVE, AVX
    unsigned lo = 0, hi = 0;
    __asm__ volatile("xgetbv" : "=a"(lo), "=d"(hi) : "c"(0));
    if ((lo & 6) != 6) return false;                             // XMM and YMM state saved by the system
    __cpuid_count(7, 0, a, b, c, d);
    return (b & (1u << 5)) != 0;
#else
    return false;
#endif
}

// 0.7.0 (one download for every CPU, x86-64-v2): SSE3, SSSE3, SSE4.1, SSE4.2, POPCNT, CMPXCHG16B (leaf 1 ECX) and
// LAHF/SAHF in 64-bit mode (leaf 0x80000001 ECX bit 0) - the same bits the game's own cpu_check.cpp HasV2 reads.
bool cpu_has_v2()
{
#if defined(__GNUC__) && (defined(__x86_64__) || defined(__i386__))
    unsigned a = 0, b = 0, c = 0, d = 0;
    if (!__get_cpuid(1, &a, &b, &c, &d)) return false;
    const unsigned need = (1u << 0) | (1u << 9) | (1u << 13) | (1u << 19) | (1u << 20) | (1u << 23);
    if ((c & need) != need) return false;
    if (!__get_cpuid(0x80000001u, &a, &b, &c, &d)) return false;
    return (c & 1u) != 0;
#else
    return true;
#endif
}

std::string report_system_text(const std::string &displays)
{
    std::string s;
    s += "Windows: " + windows_text() + "\r\n";
    s += "Processor: " + trim(reg_string(HKEY_LOCAL_MACHINE, "HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", "ProcessorNameString"));
    SYSTEM_INFO si;
    GetNativeSystemInfo(&si);
    char b[160];
    snprintf(b, sizeof b, " (%lu threads, %s, AVX2 %s, SSE4.2 %s)\r\n", si.dwNumberOfProcessors, machine_text().c_str(),
             cpu_has_avx2() ? "yes" : "no", cpu_has_v2() ? "yes" : "no");
    s += b;
    MEMORYSTATUSEX m = {};
    m.dwLength = sizeof m;
    if (GlobalMemoryStatusEx(&m)) {
        snprintf(b, sizeof b, "Memory: %.1f GB (%.1f GB free)\r\n", m.ullTotalPhys / 1073741824.0, m.ullAvailPhys / 1073741824.0);
        s += b;
    }
    for (auto &g : adapters_text()) s += "Graphics: " + g + "\r\n";
    s += displays;
    UINT dpi = 96;
    typedef UINT(WINAPI * DpiFn)();
    if (DpiFn f = (DpiFn)(void *)GetProcAddress(GetModuleHandleA("user32.dll"), "GetDpiForSystem")) dpi = f();
    snprintf(b, sizeof b, "Display scale: %u%%\r\n", dpi * 100 / 96);
    s += b;
    return s;
}

// ---- taking the user's name out -----------------------------------------------------------------------------

static void replace_all_ci(std::string &s, const std::string &from, const std::string &to)
{
    if (from.empty()) return;
    std::string low = s, f = from;
    for (char &c : low) c = (char)tolower((unsigned char)c);
    for (char &c : f) c = (char)tolower((unsigned char)c);
    std::string out;
    size_t at = 0, hit;
    while ((hit = low.find(f, at)) != std::string::npos) {
        out.append(s, at, hit - at);
        out += to;
        at = hit + f.size();
    }
    if (!at) return;
    out.append(s, at, std::string::npos);
    s.swap(out);
}

// 0.2.2: names Windows gives by default - they say nothing about the player, and as words they appear in our own text
static bool generic_name(const std::string &n)
{
    static const char *g[] = { "user", "users", "admin", "administrator", "owner", "guest", "default", "public", "player", "pc",
                               "steamuser", "crossover", "root", "deck", "steam", "gamer", "linux", "mac" };   // 0.6.2: the Deck's account is "deck"
    for (const char *x : g) if (_stricmp(n.c_str(), x) == 0) return true;
    return false;
}
// 0.6.2 (Proton / CrossOver review): under Wine the Windows USERNAME is "steamuser" (Proton) or the bottle's user, not
// the player's own account. Their Linux / Mac name is in the paths Wine shows (Z:\home\<name>, /Users/<name>) and in the
// host variables Wine passes through: HOME, WINEHOMEDIR (an NT form of Z:\home\<name>), USER, LOGNAME. On Windows these are
// normally unset, or hold the same name as USERNAME (Git's HOME), so nothing changes there.
static std::vector<std::wstring> host_user_names()
{
    std::vector<std::wstring> out;
    wchar_t own[256] = L"";
    GetEnvironmentVariableW(L"USERNAME", own, 256);
    auto add = [&](std::wstring n) {
        while (!n.empty() && (n.back() == L'/' || n.back() == L'\\')) n.pop_back();
        if (n.size() < 3 || _wcsicmp(n.c_str(), own) == 0) return;
        char u8[1024] = "";
        WideCharToMultiByte(CP_UTF8, 0, n.c_str(), -1, u8, sizeof u8, NULL, NULL);
        if (generic_name(u8)) return;
        for (const std::wstring &o : out) if (_wcsicmp(o.c_str(), n.c_str()) == 0) return;
        out.push_back(n);
    };
    for (const wchar_t *var : { L"HOME", L"WINEHOMEDIR" }) {
        wchar_t w[1024] = L"";
        if (!GetEnvironmentVariableW(var, w, 1024)) continue;
        std::wstring h = w;
        while (!h.empty() && (h.back() == L'/' || h.back() == L'\\')) h.pop_back();
        // only a home folder's own name: /home/<name>, /Users/<name>, /var/home/<name> (Fedora Atomic / Bazzite)
        size_t cut = h.find_last_of(L"/\\");
        if (cut == std::wstring::npos || cut == 0) continue;
        std::wstring parent = h.substr(0, cut);
        size_t pcut = parent.find_last_of(L"/\\");
        std::wstring pname = pcut == std::wstring::npos ? parent : parent.substr(pcut + 1);
        if (_wcsicmp(pname.c_str(), L"home") == 0 || _wcsicmp(pname.c_str(), L"Users") == 0) add(h.substr(cut + 1));
    }
    for (const wchar_t *var : { L"USER", L"LOGNAME" }) {
        wchar_t w[256] = L"";
        if (GetEnvironmentVariableW(var, w, 256)) add(w);
    }
    return out;
}
// replace_all_ci for a whole word: not inside a longer word (letters / digits either side) and not inside a %NAME%
static void replace_word_ci(std::string &s, const std::string &from, const std::string &to)
{
    if (from.empty()) return;
    auto lower = [](std::string x) { for (char &c : x) c = (char)tolower((unsigned char)c); return x; };
    const std::string ls = lower(s), lf = lower(from);
    std::string out;
    size_t at = 0, pos;
    while ((pos = ls.find(lf, at)) != std::string::npos) {
        const size_t end = pos + lf.size();
        const bool word = (pos == 0 || !isalnum((unsigned char)s[pos - 1])) && (end >= s.size() || !isalnum((unsigned char)s[end]));
        const bool inPlaceholder = (pos > 0 && s[pos - 1] == '%') || (end < s.size() && s[end] == '%');
        out.append(s, at, pos - at);
        out += (word && !inPlaceholder) ? to : s.substr(pos, lf.size());
        at = end;
    }
    out.append(s, at, std::string::npos);
    s.swap(out);
}

std::string report_anonymise(const std::string &text)
{
    std::string s = text;
    char pc[256] = "";
    GetEnvironmentVariableA("COMPUTERNAME", pc, sizeof pc);
    if (strlen(pc) >= 3) replace_all_ci(s, pc, "%COMPUTERNAME%");
    char prof[MAX_PATH] = "", user[256] = "";
    GetEnvironmentVariableA("USERPROFILE", prof, sizeof prof);
    GetEnvironmentVariableA("USERNAME", user, sizeof user);
    std::string p = prof;
    if (p.size() > 3) {
        replace_all_ci(s, p, "%USERPROFILE%");
        std::string fwd = p;
        std::replace(fwd.begin(), fwd.end(), '\\', '/');
        replace_all_ci(s, fwd, "%USERPROFILE%");
    }
    // the name in other users-folder paths too (another drive, a moved profile, a short 8.3 name is left)
    std::string u = user;
    if (!u.empty()) {
        replace_all_ci(s, "\\Users\\" + u, "\\Users\\%USERNAME%");
        replace_all_ci(s, "/Users/" + u, "/Users/%USERNAME%");
        replace_all_ci(s, "/home/" + u, "/home/%USERNAME%");   // Wine shows Linux paths as Z:\home\name
        replace_all_ci(s, "\\home\\" + u, "\\home\\%USERNAME%");
    }
    // 0.6.6 (review #7): under Wine / Proton the Linux account name can differ from USERNAME - the folder after
    // /home/ (or \home\) is replaced whatever it is called
    for (const char *home : { "/home/", "\\home\\" }) {
        const size_t hl = strlen(home);
        auto find_ci = [](const std::string &h, const char *n, size_t from) {
            auto it = std::search(h.begin() + std::min(from, h.size()), h.end(), n, n + strlen(n),
                                  [](char x, char y) { return std::tolower((unsigned char)x) == std::tolower((unsigned char)y); });
            return it == h.end() ? std::string::npos : size_t(it - h.begin());
        };
        for (size_t at = 0; (at = find_ci(s, home, at)) != std::string::npos; at += hl) {
            const size_t b = at + hl, e = s.find_first_of("/\\\"'\r\n ", b);
            const size_t end = e == std::string::npos ? s.size() : e;
            if (end > b && s.compare(b, end - b, "%USERNAME%") != 0) s.replace(b, end - b, "%USERNAME%");
        }
    }
    // Outside review: a name with non-English letters - the logs are UTF-8, the A calls above give the ANSI form.
    for (const wchar_t *var : { L"USERNAME", L"COMPUTERNAME" }) {
        wchar_t w[256] = L"";
        GetEnvironmentVariableW(var, w, 256);
        char u8[1024] = "";
        WideCharToMultiByte(CP_UTF8, 0, w, -1, u8, sizeof u8, NULL, NULL);
        // 0.2.2: whole words only, outside the %...% placeholders already written, and not for the generic Windows names
        // ("User", "Admin" ...) that identify nobody - a player called "User" got "%%USERNAME%PROFILE%" and
        // "Your Windows %USERNAME% name" in the report
        if (strlen(u8) >= 3 && !generic_name(u8)) replace_word_ci(s, u8, var[0] == L'U' ? "%USERNAME%" : "%COMPUTERNAME%");
    }
    // 0.6.2: the Linux / Mac account name under Proton / CrossOver (see host_user_names)
    for (const std::wstring &w : host_user_names()) {
        char u8[1024] = "";
        WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, u8, sizeof u8, NULL, NULL);
        const std::string n = u8;
        replace_all_ci(s, "/home/" + n, "/home/%USERNAME%");
        replace_all_ci(s, "\\home\\" + n, "\\home\\%USERNAME%");
        replace_all_ci(s, "/Users/" + n, "/Users/%USERNAME%");
        replace_all_ci(s, "\\Users\\" + n, "\\Users\\%USERNAME%");
        replace_word_ci(s, n, "%USERNAME%");
    }
    // Outside review: other folder paths (another drive, a games folder) say where the player keeps things. Keep only
    // the last part (a file or folder name and what follows it): C:\Games\Gears 2\default.xex -> <path>\default.xex.
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        auto drive_at = [&](size_t k) {
            return k + 2 < s.size() && isalpha((unsigned char)s[k]) && s[k + 1] == ':' && (s[k + 2] == '\\' || s[k + 2] == '/') &&
                   (k == 0 || !isalnum((unsigned char)s[k - 1]));
        };
        if (!drive_at(i)) { out += s[i++]; continue; }
        size_t end = i + 3;
        while (end < s.size() && s[end] != '\r' && s[end] != '\n' && s[end] != '"' && s[end] != '\'' && !drive_at(end)) end++;
        size_t last = i + 2;
        for (size_t k = i + 2; k < end; k++) if (s[k] == '\\' || s[k] == '/') last = k;
        out += "<path>";
        i = last;   // the separator and the name after it are kept
    }
    // 0.4.8 (GitHub #229): friends' IP addresses (Friends' IP addresses setting, or an extra-args.txt line) are not
    // theirs to publish - reports go on public GitHub issues. The list after these keys is replaced by how many there were.
    for (const char *key : { "--net_peer_ip=", "PeerIps=" }) {
        const size_t kl = strlen(key);
        for (size_t at = out.find(key); at != std::string::npos; at = out.find(key, at + kl)) {
            size_t b = at + kl, e = b;
            while (e < out.size() && out[e] != '\r' && out[e] != '\n' && out[e] != '"' && out[e] != '\'') e++;
            int n = 0;
            bool inTok = false;
            for (size_t k = b; k < e; k++) {
                const bool sep = out[k] == ',' || out[k] == ' ' || out[k] == ';' || out[k] == '\t';
                if (!sep && !inTok) n++;
                inTok = !sep;
            }
            out.replace(b, e - b, n ? "<" + std::to_string(n) + " address(es)>" : std::string());
        }
    }
    // 0.6.0 review: online play - other players' public addresses and the account token never go in a report
    return scrub_network(out);
}

// A crash dump can't have its length changed: the user and PC names are overwritten with x's of the same length,
// in both the 8-bit and the UTF-16 forms (as Gears2-Native's launcher does).
// Outside review: also names with non-English letters - each name is searched as UTF-16 (as written, lower and upper
// case), UTF-8 and the ANSI code page, ASCII letters matched in any case.
static void blank_pattern(std::string &data, const std::string &pat, size_t unit)
{
    const size_t len = pat.size();
    if (len < 3 * unit) return;
    for (size_t i = 0; i + len <= data.size(); i++) {
        size_t j = 0;
        for (; j < len; j++)
            if (tolower((unsigned char)data[i + j]) != tolower((unsigned char)pat[j])) break;
        if (j == len) {
            for (j = 0; j < len; j++) data[i + j] = (unit == 2 && (j & 1)) ? 0 : 'x';
            i += len - 1;
        }
    }
}

static void blank_binary(std::string &data)
{
    std::vector<std::wstring> names;
    for (const wchar_t *var : { L"USERNAME", L"COMPUTERNAME" }) {
        wchar_t w[256] = L"";
        if (GetEnvironmentVariableW(var, w, 256) && wcslen(w) >= 3) names.push_back(w);
    }
    for (const std::wstring &w : host_user_names()) names.push_back(w);   // 0.6.2: Linux / Mac name under Wine
    for (const std::wstring &w : names) {
        std::wstring forms[3] = { w, w, w };
        CharLowerBuffW(&forms[1][0], (DWORD)forms[1].size());
        CharUpperBuffW(&forms[2][0], (DWORD)forms[2].size());
        for (const std::wstring &f : forms) blank_pattern(data, std::string((const char *)f.data(), f.size() * 2), 2);
        for (UINT cp : { (UINT)CP_UTF8, (UINT)CP_ACP }) {
            char b[1024] = "";
            if (WideCharToMultiByte(cp, 0, w.c_str(), -1, b, sizeof b, NULL, NULL)) blank_pattern(data, b, 1);
        }
    }
}

// review C (C6, 0.7.0): a crash .txt lists raw memory near the registers (#505) as rows of hex bytes
// ("    0x<address>  4A 6F ..."), which the text masks can't see. Each block of consecutive rows is decoded, the user
// and PC names (blank_binary) and the gamertags are blanked in it as 8-bit and UTF-16 text, any case, and it is
// written back as hex in the same layout.
static void scrub_hex_rows(std::string &t, const std::vector<std::string> &names)
{
    auto hexv = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
    struct Row { size_t at, len; std::vector<size_t> pos; };   // pos: where each byte's two hex digits are in t
    auto parse = [&](size_t at, size_t end, Row &r) {
        size_t i = at;
        if (end - i < 8 || t.compare(i, 6, "    0x") != 0) return false;
        i += 6;
        size_t a = i;
        while (i < end && hexv(t[i]) >= 0) i++;
        if (i == a || i >= end || t[i] != ' ') return false;
        r.at = at; r.len = end - at; r.pos.clear();
        auto byte_at = [&](size_t k) { return (hexv(t[k]) >= 0 && hexv(t[k + 1]) >= 0) || (t[k] == '?' && t[k + 1] == '?'); };
        while (i + 3 <= end && t[i] == ' ' && t[i + 1] != ' ') {
            if (!byte_at(i + 1)) return false;
            r.pos.push_back(i + 1);   // "??" = a byte the game could not read (kept as it is)
            i += 3;
        }
        // a row may be followed by two spaces (address, then the bytes)
        if (r.pos.empty() && i + 4 <= end && t[i] == ' ' && t[i + 1] == ' ') {
            i += 1;
            while (i + 3 <= end && t[i] == ' ' && byte_at(i + 1)) { r.pos.push_back(i + 1); i += 3; }
        }
        while (i < end && (t[i] == '\r' || t[i] == ' ')) i++;
        return !r.pos.empty() && r.pos.size() <= 16 && i == end;
    };
    std::vector<Row> block;
    auto flush = [&]() {
        if (block.empty()) return;
        std::string bytes;
        for (const Row &r : block) for (size_t p : r.pos) bytes += t[p] == '?' ? '\0' : (char)(hexv(t[p]) * 16 + hexv(t[p + 1]));
        const std::string before = bytes;
        blank_binary(bytes);
        for (const std::string &n : names) {
            if (n.size() < 3 || generic_name(n)) continue;
            blank_pattern(bytes, n, 1);
            std::string w;
            for (char c : n) { w += c; w += '\0'; }
            blank_pattern(bytes, w, 2);
            // review C round 2: guest memory is big-endian - a UE3 FString (TCHAR) holds the gamertag as UTF-16BE
            std::string be;
            for (char c : n) { be += '\0'; be += c; }
            for (size_t i = 0; i + be.size() <= bytes.size(); i++) {
                size_t j = 0;
                for (; j < be.size(); j++)
                    if (tolower((unsigned char)bytes[i + j]) != tolower((unsigned char)be[j])) break;
                if (j == be.size()) { for (j = 1; j < be.size(); j += 2) bytes[i + j] = 'x'; i += be.size() - 1; }
            }
        }
        if (bytes != before) {
            size_t k = 0;
            for (const Row &r : block)
                for (size_t p : r.pos) {
                    const unsigned char b = (unsigned char)bytes[k++];
                    if (t[p] == '?') continue;
                    t[p] = "0123456789ABCDEF"[b >> 4];
                    t[p + 1] = "0123456789ABCDEF"[b & 15];
                }
        }
        block.clear();
    };
    for (size_t at = 0; at < t.size();) {
        size_t end = t.find('\n', at);
        if (end == std::string::npos) end = t.size();
        Row r;
        if (parse(at, end, r)) block.push_back(r); else flush();
        at = end + 1;
    }
    flush();
}

// ---- the zip ------------------------------------------------------------------------------------------------
// 0.7.2 (review of 0.7.1): why a file was left out of the zip or came in short, for the zip's own omissions list
static bool read_whole(const std::string &path, std::string &out, size_t limit, bool trim, std::string *why = nullptr)
{
    // shared reading: a log the game still has open can be read
    HANDLE h = CreateFileW(widen(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) { if (why) *why = GetLastError() == ERROR_FILE_NOT_FOUND ? "" : "could not be opened"; return false; }
    LARGE_INTEGER size;
    bool ok = GetFileSizeEx(h, &size) != 0;
    if (ok) {
        // a very long log: its start (the PC, the settings) and its end (what went wrong) are what matter
        unsigned long long n = (unsigned long long)size.QuadPart;
        // 0.7.2: a read that returns fewer bytes than asked (the file shrank, or a read error) is no longer taken as the
        // whole file: a text file says so in the zip, a binary one (a crash dump) is left out - a cut dump looks complete
        bool shortRead = false;
        auto chunk = [&](unsigned long long at, size_t len, std::string &to) {
            to.resize(len);
            LARGE_INTEGER p; p.QuadPart = (LONGLONG)at;
            DWORD got = 0;
            if (!SetFilePointerEx(h, p, NULL, FILE_BEGIN) || !ReadFile(h, &to[0], (DWORD)len, &got, NULL)) return false;
            if (got < len) shortRead = true;
            to.resize(got);
            return true;
        };
        if (n <= limit) ok = chunk(0, (size_t)n, out);
        else if (!trim) { ok = false; if (why) *why = "too large (" + std::to_string(n >> 20) + " MB)"; }   // a crash dump cut in the middle can't be opened: left out
        else {
            std::string head, tail;
            ok = chunk(0, limit / 4, head) && chunk(n - limit * 3 / 4, limit * 3 / 4, tail);
            out = head + "\r\n\r\n[... " + std::to_string(n - limit) + " bytes of the log left out here ...]\r\n\r\n" + tail;
        }
        if (ok && shortRead) {
            if (!trim) { ok = false; if (why) *why = "changed while it was read (incomplete)"; }
            else { out += "\r\n[COGBox: this file changed while the report read it - it may be incomplete]\r\n"; if (why) *why = "may be incomplete (it changed while read)"; }
        } else if (!ok && why && why->empty()) {
            *why = "could not be read";
        }
    }
    CloseHandle(h);
    return ok;
}

bool report_write(const std::vector<ReportFile> &files, const std::string &system, const std::string &zipPath, std::string &err,
                  const std::vector<std::string> &names)
{
    // Shagg 23 Nov (docs/logging.md): the bug-report zip also takes the profiles' gamertags out of the text files
    auto masked = [&](std::string t) {
        scrub_hex_rows(t, names);   // review C (C6): the crash report's memory rows first, while they are still bytes
        t = report_anonymise(t);
        for (const std::string &n : names)
            if (n.size() >= 3 && !generic_name(n)) replace_word_ci(t, n, "<gamertag>");
        return t;
    };
    mz_zip_archive z;
    memset(&z, 0, sizeof z);
    if (!mz_zip_writer_init_heap(&z, 0, 1 << 20)) { err = "The report couldn't be started."; return false; }
    bool ok = true;
    std::string about = masked(system);
    ok &= mz_zip_writer_add_mem(&z, "report.txt", about.data(), about.size(), MZ_DEFAULT_COMPRESSION) != 0;
    std::string omitted;   // 0.7.2: what is missing or incomplete, and why (omitted.txt in the zip)
    for (auto &f : files) {
        std::string data, why;
        if (!read_whole(f.path, data, f.text ? 24u << 20 : 160u << 20, f.text, &why)) {
            if (!why.empty()) omitted += f.name + ": left out - " + why + "\r\n";   // (a file that isn't there: nothing to say)
            continue;
        }
        if (!why.empty()) omitted += f.name + ": " + why + "\r\n";
        if (f.text) data = masked(data); else blank_binary(data);
        ok &= mz_zip_writer_add_mem(&z, f.name.c_str(), data.data(), data.size(), MZ_DEFAULT_COMPRESSION) != 0;
    }
    if (!omitted.empty()) {
        omitted = "Files of this report that are missing or incomplete:\r\n" + omitted;
        ok &= mz_zip_writer_add_mem(&z, "omitted.txt", omitted.data(), omitted.size(), MZ_DEFAULT_COMPRESSION) != 0;
    }
    void *buf = nullptr;
    size_t size = 0;
    ok &= mz_zip_writer_finalize_heap_archive(&z, &buf, &size) != 0;
    if (ok) ok = write_file(zipPath, std::string((const char *)buf, size));
    if (buf) mz_free(buf);
    mz_zip_writer_end(&z);
    if (!ok) { err = "The report couldn't be written to " + zipPath + " (is the disk full?)."; return false; }
    return true;
}
