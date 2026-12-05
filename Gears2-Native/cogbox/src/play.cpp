// COGBox - starting a game, waiting for it, and saying in plain words what happened when it ends badly; the problem
// report. The exit-code meanings and the report's contents follow Gears2-Native's launcher (tools\launcher.ps1,
// patch 0131).
#include "app.h"
#include "report.h"
#include "theme.h"
#include "i18n.h"
#include "x360fs.h"
#include "crash_dump.h"
#include "social_model.h"   // kPreferLobbyPrefix (0.6.4)
#include "mod_conflicts.h"   // the mods' folders listed again when a game closes
#include "crash_hints.h"   // GitHub #456: out of memory read from the log

#include <windows.h>
#ifdef COGBOX_WIN32_SHIM
#include <spawn.h>
#include <sys/wait.h>
#include <cerrno>
extern char **environ;
#endif
#include <cstdio>
#include <cstring>
#include <algorithm>

static std::string hex32(DWORD c) { char b[16]; snprintf(b, sizeof b, "0x%08lX", (unsigned long)c); return b; }

static const char *exit_meaning(DWORD code)
{
    switch (code) {
    case 0xC0000005: return "it crashed (a memory access error, 0xC0000005)";
    case 0xC0000409: return "it stopped itself after a fatal error (0xC0000409)";
    case 0xC0000374: return "its memory got corrupted (0xC0000374)";
    case 0xC000001D: return "this CPU lacks an instruction the build needs (0xC000001D) - the ports are built for CPUs with SSE4.2 (about 2009 and newer)";
    case 0xC0000135: return "a file it needs next to it is missing (0xC0000135) - unzip the COGBox release again, keeping every file";
    case 0xC0000139: return "the game's exe and a DLL next to it are from different COGBox versions (0xC0000139) - unzip the COGBox release again over the old files, keeping every file";   // GitHub #382
    case 0xC0000142: return "a DLL it needs failed to start (0xC0000142)";
    case 0xC0000017: return "Windows ran out of memory for it (0xC0000017)";   // GitHub #456: STATUS_NO_MEMORY
    case 0xC000012D: return "Windows ran out of memory for it - the page file is full or too small (0xC000012D)";   // STATUS_COMMITMENT_LIMIT
    case 0x887A0005: return "the graphics card stopped responding or its driver was reset (0x887A0005)";
    case 0x887A0006: return "the graphics card stopped responding (0x887A0006)";
    case 0x887A0007: return "the graphics driver was reset (0x887A0007)";
    case 1: return "it ended with an error, or was ended from outside (Task Manager)";
    case 0xE0C0B009: return "its renderer couldn't start (the game said why) - try the other Graphics API (Vulkan / DirectX 12) on the Graphics tab, and update Windows and the graphics driver";   // 0.2.0 (#9)
    }
    return nullptr;
}

// GitHub #194: 0xC0000135 (STATUS_DLL_NOT_FOUND) doesn't say which DLL. The exe's import table does: each DLL it
// names is looked for where Windows looks (the exe's folder, COGBox's shared folder that goes first on the game's PATH,
// System32, Windows, PATH), and the imports of the DLLs found outside Windows (ours, the runtime's) are checked too.
// The file is mapped, not read, so only the header and import pages are touched. Delay-loaded DLLs don't stop a start
// and are left out; api-ms-win-* / ext-ms-* names are API sets Windows resolves itself.
// GitHub #382: with `syms`, also each DLL's functions imported by name (ordinal imports are left out).
typedef std::vector<std::pair<std::string, std::vector<std::string>>> ImportSyms;
static std::vector<std::string> pe_imports(const std::string &path, ImportSyms *syms = nullptr)
{
    std::vector<std::string> out;
    HANDLE f = CreateFileW(widen(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return out;
    LARGE_INTEGER sz = {};
    HANDLE m = GetFileSizeEx(f, &sz) && sz.QuadPart >= 4096 ? CreateFileMappingW(f, nullptr, PAGE_READONLY, 0, 0, nullptr) : nullptr;
    const uint8_t *b = m ? (const uint8_t *)MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0) : nullptr;
    const uint64_t n = (uint64_t)sz.QuadPart;
    if (b) {
        {   // every read below is checked against the file's size: a damaged file gives no names, not a crash
            const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)b;
            const uint64_t pe = dos->e_magic == IMAGE_DOS_SIGNATURE ? (uint32_t)dos->e_lfanew : n;
            if (pe + sizeof(IMAGE_NT_HEADERS64) <= n && *(const DWORD *)(b + pe) == IMAGE_NT_SIGNATURE) {
                const IMAGE_FILE_HEADER *fh = (const IMAGE_FILE_HEADER *)(b + pe + 4);
                const uint8_t *opt = b + pe + 4 + sizeof(IMAGE_FILE_HEADER);
                const WORD magic = *(const WORD *)opt;
                const IMAGE_DATA_DIRECTORY *dd = nullptr;
                DWORD ndd = 0;
                if (magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
                    const IMAGE_OPTIONAL_HEADER64 *o = (const IMAGE_OPTIONAL_HEADER64 *)opt; dd = o->DataDirectory; ndd = o->NumberOfRvaAndSizes;
                } else if (magic == IMAGE_NT_OPTIONAL_HDR32_MAGIC) {
                    const IMAGE_OPTIONAL_HEADER32 *o = (const IMAGE_OPTIONAL_HEADER32 *)opt; dd = o->DataDirectory; ndd = o->NumberOfRvaAndSizes;
                }
                const IMAGE_SECTION_HEADER *sec = (const IMAGE_SECTION_HEADER *)(opt + fh->SizeOfOptionalHeader);
                const uint64_t secEnd = (uint64_t)((const uint8_t *)(sec + fh->NumberOfSections) - b);
                auto off = [&](DWORD rva) -> uint64_t {   // file offset of an RVA, n when it's in no section
                    for (WORD i = 0; i < fh->NumberOfSections; i++) {
                        const DWORD va = sec[i].VirtualAddress, len = std::max(sec[i].Misc.VirtualSize, sec[i].SizeOfRawData);
                        if (rva >= va && rva - va < len) {
                            const uint64_t o = (uint64_t)sec[i].PointerToRawData + (rva - va);
                            return o < n ? o : n;
                        }
                    }
                    return n;
                };
                if (dd && ndd > IMAGE_DIRECTORY_ENTRY_IMPORT && secEnd <= n && dd[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress) {
                    uint64_t at = off(dd[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
                    for (int k = 0; k < 512 && at + sizeof(IMAGE_IMPORT_DESCRIPTOR) <= n; k++, at += sizeof(IMAGE_IMPORT_DESCRIPTOR)) {
                        const IMAGE_IMPORT_DESCRIPTOR *d = (const IMAGE_IMPORT_DESCRIPTOR *)(b + at);
                        if (!d->Name) break;
                        const uint64_t s = off(d->Name);
                        std::string name;
                        for (uint64_t i = s; i < n && i < s + 260 && b[i]; i++) name += (char)b[i];
                        if (!name.empty()) out.push_back(name);
                        if (syms && !name.empty()) {
                            std::vector<std::string> fns;
                            const bool is64 = magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC;
                            const uint64_t step = is64 ? 8 : 4;
                            uint64_t th = off(d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk);
                            for (int j = 0; j < 20000 && th + step <= n; j++, th += step) {
                                const uint64_t v = is64 ? *(const uint64_t *)(b + th) : *(const uint32_t *)(b + th);
                                if (!v) break;
                                if (v >> (is64 ? 63 : 31)) continue;   // by ordinal
                                const uint64_t ns = off((DWORD)v);
                                std::string fn;
                                for (uint64_t i = ns + 2; ns < n && i < n && i < ns + 2 + 512 && b[i]; i++) fn += (char)b[i];
                                if (!fn.empty()) fns.push_back(fn);
                            }
                            syms->push_back({ name, fns });
                        }
                    }
                }
            }
        }
        UnmapViewOfFile(b);
    }
    if (m) CloseHandle(m);
    CloseHandle(f);
    return out;
}

static std::string lower_ascii(std::string s) { for (char &c : s) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a'); return s; }

// The folders Windows looks in for the game's DLLs, in its order; [0] is the exe's own folder.
static std::vector<std::string> dll_dirs(const std::string &exe)
{
    std::vector<std::string> v = { exe.substr(0, exe.find_last_of("\\/")) };
    const std::string shared = join(exe_dir(), "shared");
    if (dir_exists(shared)) v.push_back(shared);
    wchar_t w[MAX_PATH];
    UINT k = GetSystemDirectoryW(w, MAX_PATH);
    if (k && k < MAX_PATH) v.push_back(narrow(w));
    k = GetWindowsDirectoryW(w, MAX_PATH);
    if (k && k < MAX_PATH) v.push_back(narrow(w));
    DWORD len = GetEnvironmentVariableW(L"PATH", nullptr, 0);
    if (len > 1 && len < (1u << 16)) {
        std::wstring p(len, L'\0');
        p.resize(GetEnvironmentVariableW(L"PATH", &p[0], len));
        size_t at = 0;
        while (at <= p.size()) {
            size_t e = p.find(L';', at);
            if (e == std::wstring::npos) e = p.size();
            std::wstring d = p.substr(at, e - at);
            d.erase(std::remove(d.begin(), d.end(), L'"'), d.end());
            if (!d.empty()) v.push_back(narrow(d));
            at = e + 1;
        }
    }
    return v;
}

// The DLLs the game needs at start that are in none of those folders (lower case, each once). Empty when all are there
// or the exe couldn't be read.
static std::vector<std::string> missing_dlls(const std::string &exe)
{
    const std::vector<std::string> dirs = dll_dirs(exe);
    const size_t own = dir_exists(join(exe_dir(), "shared")) ? 2 : 1;   // the exe's folder and shared: our files
    std::vector<std::string> missing, seen, todo = { exe };
    for (size_t t = 0; t < todo.size() && t < 24; t++) {   // the exe, then the DLLs of ours it pulls in (a few)
        for (const std::string &raw : pe_imports(todo[t])) {
            const std::string name = lower_ascii(raw);
            if (name.rfind("api-ms-", 0) == 0 || name.rfind("ext-ms-", 0) == 0) continue;
            if (std::find(seen.begin(), seen.end(), name) != seen.end()) continue;
            seen.push_back(name);
            size_t i = 0;
            while (i < dirs.size() && !file_exists(join(dirs[i], raw))) i++;
            if (i == dirs.size()) missing.push_back(name);
            else if (i < own) todo.push_back(join(dirs[i], raw));
        }
    }
    return missing;
}

// GitHub #382 (0xC0000139, STATUS_ENTRYPOINT_NOT_FOUND): the exe (or a DLL of ours it loads) imports a function that
// the DLL found for it doesn't have - files from different COGBox versions side by side (a release unzipped partly, a
// file the antivirus put back from an older copy). Checked for our own files only (the exe's folder and shared): each
// such DLL is mapped without running its code and asked for every function its importer names. Empty = nothing found.
static std::string mismatched_imports(const std::string &exe)
{
    const std::vector<std::string> dirs = dll_dirs(exe);
    const size_t own = dir_exists(join(exe_dir(), "shared")) ? 2 : 1;
    std::vector<std::string> seen, todo = { exe };
    std::string out;
    int found = 0;
    for (size_t t = 0; t < todo.size() && t < 24 && found < 4; t++) {
        ImportSyms syms;
        pe_imports(todo[t], &syms);
        const std::string importer = todo[t].substr(todo[t].find_last_of("\\/") + 1);
        for (const auto &ds : syms) {
            const std::string name = lower_ascii(ds.first);
            if (name.rfind("api-ms-", 0) == 0 || name.rfind("ext-ms-", 0) == 0) continue;
            size_t i = 0;
            while (i < own && i < dirs.size() && !file_exists(join(dirs[i], ds.first))) i++;
            if (i >= own || i >= dirs.size()) continue;   // not one of ours
            const std::string dll = join(dirs[i], ds.first);
            if (std::find(seen.begin(), seen.end(), name) == seen.end()) { seen.push_back(name); todo.push_back(dll); }
            HMODULE h = LoadLibraryExW(widen(dll).c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
            if (!h) continue;
            int miss = 0;
            std::string first;
            for (const std::string &fn : ds.second)
                if (!GetProcAddress(h, fn.c_str())) { if (!miss++) first = fn; }
            FreeLibrary(h);
            if (miss && found++ < 4)
                out += (out.empty() ? "" : "; ") + importer + " needs " + std::to_string(miss) + " function(s) that " + ds.first +
                       " doesn't have (first: " + first.substr(0, 80) + ")";
        }
    }
    return out;
}

// What usually brings a missing DLL back (English: appended after the translated message, like the DLL names).
static std::string dll_fix(const std::string &name)
{
    if (name.rfind("vcruntime140", 0) == 0 || name.rfind("msvcp140", 0) == 0 || name.rfind("concrt140", 0) == 0 ||
        name.rfind("vcomp140", 0) == 0 || name.rfind("ucrtbase", 0) == 0)
        return "install the Microsoft Visual C++ 2015-2022 Redistributable (x64) from Microsoft (aka.ms/vs/17/release/vc_redist.x64.exe)";
    if (name == "d3d12core.dll" || name == "d3d12sdklayers.dll" || name == "dxcompiler.dll" || name == "dxil.dll")
        return "it ships in the COGBox zip - unzip the release again keeping every file (and check the antivirus didn't remove it)";
    if (name == "d3d12.dll" || name == "dxgi.dll" || name == "vulkan-1.dll" || name.rfind("d3dcompiler_", 0) == 0 || name.rfind("xinput", 0) == 0)
        return "part of Windows / the graphics driver - update Windows and the graphics driver";
    return "unzip the COGBox release again keeping every file, and check the antivirus didn't remove it";
}

static std::string missing_dlls_text(const std::vector<std::string> &m)
{
    std::string s;
    for (size_t i = 0; i < m.size() && i < 8; i++) s += (i ? "; " : "") + m[i] + " (" + dll_fix(m[i]) + ")";
    return s;
}

static std::vector<std::string> crash_files(const std::string &dir)
{
    std::vector<std::string> out;
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileW(widen(join(dir, "crash-*")).c_str(), &fd);
    if (f == INVALID_HANDLE_VALUE) return out;
    do { if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) out.push_back(join(dir, narrow(fd.cFileName))); } while (FindNextFileW(f, &fd));
    FindClose(f);
    return out;
}

static void append_line(const std::string &file, const std::string &line)
{
    std::string have;
    read_file(file, have, 4 << 20);
    write_file(file, have + line + "\r\n");
}

// ---- the in-game menu (patch 0163 in the ports): Back + Start or F1 in the game shows these settings ----------------
// The menu file lists every setting of this game as the settings page shows it now; the game writes the ones the player
// changed to menu-changes.txt and, for "Restart to apply", menu-restart.flag, all in this play's log folder. When the
// game has closed, play_poll applies the changes to the settings and starts the game again if the flag is there.
static std::string one_line(std::string s)
{
    for (char &c : s) if (c == '\n' || c == '\r') c = ' ';
    return s;
}

static void write_menu_file(App &a, int g, gs::Version ver, const std::string &logDir)
{
    gs::Game G = (gs::Game)g;
    std::string t = "; COGBox's in-game menu for this play (written by COGBox " COGBOX_VERSION ")\r\n[menu]\r\n";
    t += std::string("game=") + game_def(g).name + "\r\n";
    t += "changes=" + join(logDir, "menu-changes.txt") + "\r\nrestart=" + join(logDir, "menu-restart.flag") + "\r\n";
    // 0.4.9 live settings: the values each option can take while the game runs, with the cvars to set (gs::live_lines)
    const std::map<std::string, std::vector<std::string>> live = gs::live_lines(G, ver, a.cur[g], a.env[g]);
    for (const gs::Option &o : gs::options(G)) {
        if (o.kind == gs::Kind::Text) continue;   // 0.4.8: typed in the launcher only (the in-game menu has no text field)
        if (o.id == "Version") continue;          // 0.6.6: one version (the title update) - nothing to choose
        if (o.hidden) continue;                   // TODO 24 Nov item 4: kept for saved settings only (DofScale)
        if (gs::native_hidden(o, a.env[g])) continue;   // COGBox-linux: never usable by a native game
        gs::Availability av = gs::available(o, G, ver, a.cur[g], a.env[g]);
        double v = a.cur[g].has(o.id) ? a.cur[g].f(o.id) : o.def;
        if (o.id == "Players") v = gs::played_players(G, a.cur[g], a.env[g]);   // GitHub #443: the count this play has (a saved 4 in Gears 3: 2)
        std::vector<std::string> choices = o.id == "Monitor" ? monitor_choices() : o.choices;
        const char *kind = o.kind == gs::Kind::Bool ? "bool" : o.kind == gs::Kind::Choice ? "choice" : o.kind == gs::Kind::Int ? "int" : "float";
        char nums[160];
        snprintf(nums, sizeof nums, "value=%.6g\r\nmin=%.6g\r\nmax=%.6g\r\nstep=%.6g\r\ndecimals=%d\r\n", v, o.min, o.max, o.step, o.decimals);
        // the texts in the launcher's language (the game shows them as given); the tab stays English - the game matches
        // "Achievements" by it and translates its button itself (--cogbox_ui_lang)
        t += "[option]\r\nid=" + o.id + "\r\ntab=" + gs::tab_name(o.tab) + "\r\nlabel=" + one_line(tr(o.label)) + "\r\nkind=" + kind + "\r\n" + nums;
        if (!choices.empty()) {
            t += "choices=";
            // 0.6.6: a choice that is no longer offered keeps its place (the value is the index) but goes out empty -
            // the in-game menu leaves empty choices out of its list (AO: Off / Default / On; no dropped upscaler; no Match my monitor)
            auto offered = [&](size_t i) {
                if (o.id == "AO") return i <= 1;   // 0.6.7: Off is offered again (GitHub #406); 26 Nov: no XeGTAO (On)
                if (o.id == "AAMode" || o.id == "Resolution") return i != 4;
                if (o.id == "FrameGen") return (int)i != gs::k_fgDropped;   // review 20 Nov: the dropped frame generation too
                if (o.id == "Players") return (int)i == (int)v || gs::wine_choice_available(o, (int)i, a.env[g]).ok;   // GitHub #443: not 3 / 4 where refused
                if (o.id == "DoF") return gs::choice_available(o, G, (int)i).ok;   // TODO 24 Nov item 4: On - sharp in Gears 3 / Judgment only
                return true;
            };
            for (size_t i = 0; i < choices.size(); i++)
                t += (i ? "|" : "") + (!offered(i) ? std::string() : one_line(o.id == "Monitor" ? choices[i] : tr(choices[i])));
            t += "\r\n";
            // GitHub #443: the order the launcher lists them in (Render resolution and Window size by size), as indexes;
            // the values stay the indexes. A menu without order= support lists them in index order as before.
            const std::string ord = gs::menu_order_line(o, choices.size());
            if (!ord.empty()) t += "order=" + ord + "\r\n";
        }
        if (auto it = live.find(o.id); it != live.end())
            for (const std::string &l : it->second) t += "live=" + l + "\r\n";
        t += std::string("enabled=") + (av.ok ? "1" : "0") + "\r\nwhy=" + one_line(tr(av.why)) + "\r\ntip=" + one_line(tr(gs::tooltip_for(o, G, av, a.env[g]))) + "\r\n";
    }
    write_file(join(logDir, "menu.txt"), t);
}

// After a play: the in-game menu's changes into the settings; true when it asked for a restart.
static bool apply_menu_changes(App &a, int g, const std::string &logDir)
{
    std::string text;
    if (read_file(join(logDir, "menu-changes.txt"), text, 1 << 20)) {
        int n = 0;
        size_t at = 0;
        while (at < text.size()) {
            size_t nl = text.find('\n', at);
            std::string l = text.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
            at = nl == std::string::npos ? text.size() : nl + 1;
            while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back();
            size_t eq = l.find('=');
            if (eq == std::string::npos || !gs::find_option((gs::Game)g, l.substr(0, eq))) continue;
            gs::set_value((gs::Game)g, a.cur[g], l.substr(0, eq), atof(l.c_str() + eq + 1));
            n++;
        }
        if (n) {
            a.dirty[g] = true;
            settings_save(a, g);   // r50: this game's in-game changes win over another page's unsaved ones
            append_line(join(logDir, "args.txt"), "launcher: the in-game menu changed " + std::to_string(n) + " setting(s)");
        }
    }
    return file_exists(join(logDir, "menu-restart.flag"));
}

// 0.6.5: what the shaders were prepared for - the graphics API this game starts with and the adapters' drivers
// (prepared-for.txt in the game's shader cache, written when Prepare all shaders finishes)
static std::string prepared_key(App &a, int g)
{
    // Review B: the key also names this COGBox version (a new release changes the shaders and the upgrade moves the old
    // pipeline files away - without it a player who had prepared was never asked again and played into a cold driver
    // cache), and the Wine / Proton versions only by major.minor (proton.cpp prepared_key).
    return proton::prepared_key(report_graphics_fingerprint(), gs::runs_vulkan(a.cur[g], a.env[g]), COGBOX_VERSION, a.proton);
}

// 0.7.2 (Discord, a Gears 3 player kept fetching the same ISO after "the title update doesn't match"): which of the
// two files is the odd one out, from the checks the About tab shows (the game's default.xex and the title update
// against the releases COGBox is made for), and so which one to replace. Empty when that can't be told.
static std::string tu_mismatch_advice(const App &a, int g)
{
    const GameState &st = a.st[g];
    const bool gameOk = st.xexKnown && st.xexMatch, tuOk = st.xexpKnown && st.xexpMatch;
    if (gameOk && !tuOk)
        return "Your game files are the release COGBox is made for, so your disc image is fine - getting it again won't help. "
               "The title update is the file that doesn't fit: use the title update from the console this disc was played on, "
               "or another copy of the one the About tab names.";
    if (tuOk && !gameOk)
        return "The title update is the one COGBox is made for; your game files are from another print or release of the "
               "game, so the disc image is the file that doesn't fit this title update.";
    return "";
}

void play_start(App &a, int g, bool prepare)
{
    if (a.run.proc) return;
    if (a.updateBroken) {   // 0.7.0 (review A S10): a half-updated COGBox folder mixes two releases
        set_message(a, "An earlier COGBox update didn't finish. Download COGBox from its page and unpack it over the COGBox "
                       "folder, then start COGBox again.", true);
        return;
    }
    // 0.6.0: a Join's room code is for this one start only - taken now, so a start that stops early (port missing,
    // update, a question) doesn't leave it for the next ordinary Play, which would then join an old lobby
    const std::string joinCode = a.joinLobby[g];
    a.joinLobby[g].clear();
    const GameDef &d = game_def(g);
    refresh_games(a, false);
    GameState &st = a.st[g];
    if (st.ready != R_READY) { set_message(a, std::string(d.name) + " isn't ready to play yet - add your copy first.", true); return; }
    if (!a.cur[g].str("AudioDevice").empty()) audio_devices_refresh(a);   // GitHub #425: a headset plugged in since
    env_refresh(a, g);
    gs::Game G = (gs::Game)g;
    gs::Version ver = gs::effective_version(G, a.cur[g], a.env[g]);
    std::string exe = gs::exe_for_update(G, ver, a.env[g]) ? st.portExeTu : st.portExeDisc;
    if (exe.empty()) exe = st.portExeDisc.empty() ? st.portExeTu : st.portExeDisc;
    if (exe.empty() || !file_exists(exe)) { set_message(a, "The port program is missing - unzip the COGBox release again.", true); return; }
    std::string why;
    if (gs::blocked_by_cpu(G, a.env[g], &why)) {
        ask(a, "info", g, "CPU too old for this build", why, { "OK" });
        return;
    }
    // Title-update preflight (#183 / #184, 0xC0000409 class): a title update made for another disc release than these
    // game files - its execution info's base version (the version it patches) or title isn't the default.xex's - makes
    // the game stop itself at start. Asked before the launch instead of letting it crash.
    if (gs::exe_for_update(G, ver, a.env[g]) && !st.updateDir.empty() && !a.tuMismatchOk[g]) {
        x360fs::XexInfo xi, pi;
        // (the runtime takes a default.xexp next to default.xex first, then the update folder's - review r1949)
        const std::string besideXexp = join(st.dataDir, "default.xexp");
        const bool both = x360fs::read_xex_info(widen(join(st.dataDir, "default.xex")), xi) &&
                          x360fs::read_xex_info(widen(file_exists(besideXexp) ? besideXexp : join(st.updateDir, "default.xexp")), pi);
        // GitHub #346: same version, but the title update was made for another default.xex (another print of the disc,
        // or a default.xex a tool changed) - the runtime only warns and the game crashes while patching
        if (both && pi.title_id == xi.title_id && pi.base_version == xi.version && pi.has_patch_source && xi.has_signature &&
            std::memcmp(pi.patch_source_sha1, xi.signature_sha1, 20) != 0) {
            ask(a, "tumismatch", g, tr("The title update doesn't match your game files"),
                std::string(tr("This title update was made for another copy of the game's default.xex (another print or "
                               "release of the game), and the game would most likely crash at start.")) +
                    " " + tr("Use your game files as they came off the disc (or your Games on Demand copy), with a title update made for them.") +
                    (tu_mismatch_advice(a, g).empty() ? std::string() : "\n\n" + tr(tu_mismatch_advice(a, g))),
                { tr("Play anyway"), tr("Cancel") });
            a.joinLobby[g] = joinCode;
            return;
        }
        if (both && pi.base_version && (pi.title_id != xi.title_id || pi.base_version != xi.version)) {
            ask(a, "tumismatch", g, tr("The title update doesn't match your game files"),
                std::string(tr("This title update is for another release of the game, and the game would most likely stop at start.")) +
                    " " + tr("Add the title update that matches your copy.") +
                    "\n\n" + tr("Game files") + ": " + x360fs::xbox_version_string(xi.version) + "   " + tr("Title update for") +
                    ": " + x360fs::xbox_version_string(pi.base_version) +
                    (tu_mismatch_advice(a, g).empty() ? std::string() : "\n\n" + tr(tu_mismatch_advice(a, g))),
                { tr("Play anyway"), tr("Cancel") });   // Shagg: no disc-version button
            a.joinLobby[g] = joinCode;   // "Play anyway" starts again and still joins; main.cpp clears it on Cancel
            return;
        }
    }
    // 0.6.4 (Shagg 16 Nov): saves the player copied into the saves folder by hand, which the game would not see - asked
    // once per set of them (a "Not now" is kept in CogBox.ini until what is there changes)
    if (!prepare) {   // review r1945: never before a "Prepare all shaders" run (an answer would start the real game)
        const std::vector<std::filesystem::path> found = misplaced_saves(a, g);
        if (!found.empty()) {
            std::string sig;
            const std::filesystem::path ud = std::filesystem::u8path(game_user_dir(g));
            for (const auto &f : found) sig += f.lexically_relative(ud).generic_u8string() + "|";   // (review r1946: no throw on odd names)
            sig = std::to_string(found.size()) + ":" + std::to_string(std::hash<std::string>{}(sig));
            if (a.ini.get("Saves", found_not_now_key(g)) != sig && !a.misplacedAsked[g]) {
                a.misplacedAsked[g] = true;
                ask(a, "foundsaves", g, tr("Saves COGBox can't use yet"),
                    std::string(tr("Saves were copied into the saves folder by hand, and the game can't use them as they are "
                                   "(another profile's folder, Xbox 360 packages that aren't unpacked, or another layout).")) +
                        "\n\n" + tr("Bring them in now? They are put in place as Import saves does; what you copied is kept as it was, "
                                      "in a folder beside the saves folder."),
                    { tr("Bring them in"), tr("Not now") }, sig);
                a.joinLobby[g] = joinCode;   // the answer starts the game again (main.cpp)
                return;
            }
        }
        // 0.6.5 (job 2025: a start with nothing built - a new graphics driver, a new card or a first play - spends minutes
        // compiling pipelines while the game is played, ~200 ms each): when this PC's graphics driver isn't the one the
        // shaders were last prepared with, offer Prepare all shaders first (then the game starts by itself). Not for a
        // Join (the lobby would be gone), not when the game can't prepare, and never again after "Don't ask again".
        // 0.7.1: no longer asked - the game creates the saved pipelines itself at every start (as Canary / Edge); the
        // button on the game's page stays for a manual run (prepare_only, the player's own pipelines)
        const bool canPrepare = false;
        if (canPrepare && joinCode.empty() && !a.coldPrepOk[g] && a.ini.geti("Graphics", "AutoPrepareAsk", 1) != 0) {
            std::string was;
            read_file(join(game_shader_dir(g), "prepared-for.txt"), was, 8192);
            const std::string now = prepared_key(a, g);
            if (!now.empty() && was != now) {
                ask(a, "coldprep", g, tr("Prepare the shaders first?"),
                    std::string(tr(was.empty() ? "The shaders haven't been prepared for this PC yet."
#ifdef COGBOX_WIN32_SHIM   // COGBox-linux: no Proton / Wine natively
                                               : a.wine ? "Your graphics driver, graphics card or Graphics API has changed since the shaders were prepared."
#else
                                               : a.wine ? "Your graphics driver, graphics card, Graphics API, COGBox or Proton / Wine version has changed since the shaders were prepared."
#endif
                                                        : "Your graphics driver, graphics card or Graphics API has changed since the shaders were prepared."   /* (also after a COGBox update; the translated text is kept) */)) +
                        " " + tr("Without them, the first minutes of play stutter while the graphics driver builds them.") + "\n\n" +
                        tr("Prepare all shaders now? It takes a few minutes, once; the game opens to build them, closes, then starts again to play."),
                    { tr("Prepare now"), tr("Play now"), tr("Don't ask again") });
                return;
            }
        }
    }
    // this play's own folder: the log, the arguments, any crash report
    // 0.7.2 (review of 0.7.1): two starts in the same second (a failed D3D12 start retried on Vulkan, Prepare then Play)
    // shared one folder - each start gets its own (-2, -3 ...), and a Prepare run is marked so "Report a problem"
    // takes the last real play
    const std::string stamp = now_stamp();
    std::string logDir = join(game_logs_dir(g), stamp);
    for (int n = 2; n < 100 && dir_exists(logDir); ++n) logDir = join(game_logs_dir(g), stamp + "-" + std::to_string(n));
    make_dirs(logDir);
    write_file(join(logDir, "args.txt"), "launcher: preparing the start (COGBox " COGBOX_VERSION ")\r\n");
    if (prepare) write_file(join(logDir, "prepare-run.txt"), "Prepare all shaders\r\n");
    const Uint64 prep0 = SDL_GetTicks();   // 0.5.0: how long the start took to prepare (the Gears 2 / 3 / J key-cap hang)   // 0.5.0 review: shows how far a stuck start got
    // P0-2: a real fail-fast (__fastfail, 0xC0000409) ends the game before any handler of its own runs. Windows Error
    // Reporting's LocalDumps writes a minidump for it - asked for this exe, into this play's folder. HKCU (no admin).
    // Review r75: Microsoft documents LocalDumps as HKLM only ("not supported in the HKEY_CURRENT_USER hive"), so this
    // probably does nothing; kept because it costs nothing. The game's own crashes get their dump from
    // crash_dump_watch below (GitHub #286), not from this.
    {
        const std::wstring key = L"Software\\Microsoft\\Windows\\Windows Error Reporting\\LocalDumps\\" +
                                 widen(exe.substr(exe.find_last_of("\\/") + 1));
        HKEY k = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) == ERROR_SUCCESS) {
            const std::wstring dir = widen(logDir);
            const DWORD count = 2, type = 1;   // two dumps at most, mini dumps
            RegSetValueExW(k, L"DumpFolder", 0, REG_EXPAND_SZ, reinterpret_cast<const BYTE *>(dir.c_str()), DWORD((dir.size() + 1) * sizeof(wchar_t)));
            RegSetValueExW(k, L"DumpCount", 0, REG_DWORD, reinterpret_cast<const BYTE *>(&count), sizeof(count));
            RegSetValueExW(k, L"DumpType", 0, REG_DWORD, reinterpret_cast<const BYTE *>(&type), sizeof(type));
            RegCloseKey(k);
        }
    }
    make_dirs(game_user_dir(g));
    profile_link_content(g);   // 0.5.0: profile 2+ sees the shared downloaded content
    make_dirs(game_shader_dir(g));
    if (g == G_GEARS2) {   // GitHub #58: shaders Gears 2 built before 0.3.0 sit next to the port; move them once
        const std::string to = game_shader_dir(g);
        const std::string from = join(exe.substr(0, exe.find_last_of("\\/")), "out\\shader-cache");
        if (dir_exists(from) && !file_exists(join(to, "pipelines-d3d12.bin"))) {
            WIN32_FIND_DATAW fd;
            HANDLE h = FindFirstFileW(widen(join(from, "*")).c_str(), &fd);
            if (h != INVALID_HANDLE_VALUE) {
                do {
                    if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
                    MoveFileExW(widen(join(from, narrow(fd.cFileName))).c_str(), widen(join(to, narrow(fd.cFileName))).c_str(),
                                MOVEFILE_COPY_ALLOWED);
                } while (FindNextFileW(h, &fd));
                FindClose(h);
            }
        }
    }
    a.env[g].log_dir = logDir;
    std::vector<std::string> notes;
    // A "Prepare all shaders" run never goes online (Shagg): building shaders needs no network, and signed in as the
    // profile it was a second copy of the player on the COGBox server for minutes - no --net_online,
    // --net_live_emulation, --net_master_server or --net_identity_dir for it.
    gs::Environment runEnv = a.env[g];
    if (prepare) {
        runEnv.online_server.clear();
        runEnv.identity_dir.clear();
    }
    // Shagg 23 Nov (docs/logging.md): the logging level. A "Prepare all shaders" run logs normally. Everything needs room:
    // with under 4 GB free where the logs go it starts as Detailed, and says so.
    gs::Settings runSet = a.cur[g];
    int logLevel = prepare ? 0 : std::max(0, std::min(gs::kLogLevelMax, runSet.i("LogLevel")));
    if (logLevel == 2) {
        ULARGE_INTEGER freeBytes{};
        if (GetDiskFreeSpaceExW(widen(logDir).c_str(), &freeBytes, nullptr, nullptr) && freeBytes.QuadPart < (4ull << 30)) {
            logLevel = 1;
            notes.push_back("launcher: logging level Everything -> Detailed (under 4 GB free for the logs)");
        }
    }
    runSet.set("LogLevel", logLevel);
    if (prepare) runEnv.likely_maps.clear();   // r070 (review): Prepare all builds everything - no order needed
    std::vector<std::string> args = gs::build_args(G, ver, runSet, runEnv, &notes);
    if (logLevel > 0) {   // options.txt: every setting of this play by its id, for the bug report
        std::string ot = "COGBox " COGBOX_VERSION " - " + std::string(d.name) + " - logging level " + std::to_string(logLevel) + "\r\n";
        for (const gs::Option &o : gs::options(G))
            ot += o.id + "=" + (o.kind == gs::Kind::Text ? runSet.str(o.id) : std::to_string(runSet.f(o.id))) + "\r\n";
        write_file(join(logDir, "options.txt"), ot);
    }
    std::string shared = join(exe_dir(), "shared");
    bool useShared = dir_exists(shared);
    if (useShared) args.push_back("--gow2_dxc_dir=\"" + shared + "\"");
    // social step 3: Join friend from the SOCIAL tab - the game joins that lobby once it is at its menus (SDK patch 79, --net_join_lobby)
    if (!joinCode.empty() && !a.env[g].online_server.empty()) {
        // 0.6.4 (Gears 3 Open matches, SDK patch 112): "prefer:<code>" = the game's own matchmaking finds that match
        const std::string pre = kPreferLobbyPrefix;
        if (joinCode.compare(0, pre.size(), pre) == 0) args.push_back("--net_prefer_lobby=" + joinCode.substr(pre.size()));
        else args.push_back("--net_join_lobby=" + joinCode);
    }
    if (prepare) {   // 0.7.1: build the player's own recorded pipelines (pipelines.list), save the library, exit
        args.push_back("--gow2_renderer_prepare_only=true");
        DeleteFileW(widen(join(game_shader_dir(g), "prepare-progress.txt")).c_str());
    }
    if (a.env[g].cap.exe_has && a.env[g].cap.exe_has("cogbox_menu")) {   // ports with the in-game menu (patch 0163)
        write_menu_file(a, g, ver, logDir);
        args.push_back("--cogbox_menu=\"" + join(logDir, "menu.txt") + "\"");
        // job 523: PlayStation names in the in-game menu; GitHub #464: for this game's Button prompt style (Automatic: the pad)
        if (gs::pad_glyphs(a.cur[g].i("PromptStyle"), a.padPs) == gs::PadGlyphs::PlayStation && a.env[g].cap.exe_has("Circle: back to the game"))
            args.push_back("--cogbox_menu_ps=true");
    }
    // Achievements (part 1): the game caches its achievement list in <COGBox>\achievements. The capability text is the
    // setting's description: a short name like "cogbox_dir" is built in code, not stored as text in the exe.
    // Part 4: the popups' text stands for both (every exe with the popups has the folder setting, and the launcher looks
    // for that text anyway), so the 82 MB exe is searched once for achievements instead of twice (~0.3 s each).
    if (a.env[g].cap.exe_has && a.env[g].cap.exe_has("COGBox achievement popups"))
        args.push_back("--cogbox_dir=\"" + exe_dir() + "\"");
    // The in-game text (menu, Achievements page, popups, shader notes) in the launcher's language, from lang\<code>.txt
    // beside CogBox.exe - only an exe that has the option (an older one would refuse it)
    if (a.env[g].cap.exe_has && i18n_current() != "en" && a.env[g].cap.exe_has("COGBox in-game language"))
        args.push_back("--cogbox_ui_lang=" + i18n_current());
    std::string argText;
    for (auto &s : args) argText += s + "\r\n";
    argText += "launcher: COGBox " COGBOX_VERSION ", game " + std::string(d.name) + ", exe " + exe + "\r\n";
    argText += "launcher: graphics card(s): ";
    for (size_t i = 0; i < a.gpus.size(); i++) argText += (i ? " / " : "") + a.gpus[i];
    argText += "\r\n";
    for (auto &n : notes) argText += n + "\r\n";
    {   // GitHub #194: a DLL the game can't start without, said before it fails with 0xC0000135
        const std::vector<std::string> miss = missing_dlls(exe);
        if (!miss.empty()) argText += "launcher: DLL(s) the game imports that aren't in its folder, shared, System32 or PATH: " + missing_dlls_text(miss) + "\r\n";
        const std::string mism = mismatched_imports(exe);   // GitHub #382: said before it fails with 0xC0000139
        if (!mism.empty()) argText += "launcher: files from different versions side by side: " + mism + "\r\n";
    }
    argText += "launcher: start prepared in " + std::to_string(SDL_GetTicks() - prep0) + " ms\r\n";
    write_file(join(logDir, "args.txt"), argText);

    // The upscaler and shader-compiler DLLs every game uses are kept once, in <COGBox>\shared (Shagg 20:27, option 1):
    // the game gets that folder at the front of its PATH (FSR's loader is loaded by name) and --gow2_dxc_dir
    // (the renderer loads dxcompiler.dll from there). DLSS (NGX looks only beside the exe), dxil.dll and the runtime
    // stay in each game folder. Checked by starting every game with FSR from that layout (job 487).
    std::wstring cmd = L"\"" + widen(exe) + L"\"";
    for (auto &s : args) cmd += L" " + widen(s);
    std::wstring envBlock;   // this process's environment with PATH = shared;PATH (empty = inherit as is)
    // Proton / Wine: vkd3d-proton (DirectX 12 there) writes its own errors to vkd3d.log in the session folder, so a
    // problem report carries them (a player's own VKD3D_LOG_FILE wins).
    const bool vkd3dLog = a.env[g].wine;
    const bool newEnv = useShared || vkd3dLog;
    if (newEnv) {
        wchar_t *e = GetEnvironmentStringsW();
        bool hadPath = false, hadVkd3d = false, hadVkd3dCache = false;
        for (wchar_t *v = e; v && *v; v += wcslen(v) + 1) {
            std::wstring kv = v;
            if (useShared && _wcsnicmp(kv.c_str(), L"PATH=", 5) == 0) { kv = L"Path=" + widen(shared) + L";" + kv.substr(5); hadPath = true; }
            if (_wcsnicmp(kv.c_str(), L"VKD3D_LOG_FILE=", 15) == 0) hadVkd3d = true;
            if (_wcsnicmp(kv.c_str(), L"VKD3D_SHADER_CACHE_PATH=", 24) == 0) hadVkd3dCache = true;
            envBlock += kv;
            envBlock.push_back(L'\0');
        }
        if (e) FreeEnvironmentStringsW(e);
        if (useShared && !hadPath) { envBlock += L"Path=" + widen(shared); envBlock.push_back(L'\0'); }
        if (vkd3dLog && !hadVkd3d) { envBlock += L"VKD3D_LOG_FILE=" + widen(join(logDir, "vkd3d.log")); envBlock.push_back(L'\0'); }
        // proton049: vkd3d-proton's own shader cache (DirectX 12 on Proton) in the game's shadercache folder, kept with
        // COGBox's and cleared with it (Clear shaders); without this it goes to the game's folder. Proton's own setting
        // (Steam's shader pre-caching folder) or the player's launch option wins.
        if (vkd3dLog && !hadVkd3dCache) {
            const std::string vc = join(game_shader_dir(g), "vkd3d-proton");
            make_dirs(vc);
            envBlock += L"VKD3D_SHADER_CACHE_PATH=" + widen(vc);
            envBlock.push_back(L'\0');
            append_line(join(logDir, "args.txt"), "launcher: Proton / Wine - vkd3d-proton shader cache: " + vc);
        }
        envBlock.push_back(L'\0');
    }
    // Linux port: under Proton / Wine, a native Linux build of the game in <game folder>\native (cogbox-native.sh, the
    // native gow2 beside it) runs instead of the exe, started through Wine's own __wine_unix_spawnvp (ntdll) - no Wine
    // in between. Windows paths (Z:\...) in the arguments become Linux paths. Without that folder nothing changes.
    if (a.env[g].wine && !a.env[g].mac) {
        const std::string gameDir = exe.substr(0, exe.substr(0, exe.find_last_of("\\/")).find_last_of("\\/"));
        const std::string natWin = join(join(gameDir, "native"), "cogbox-native.sh");
        typedef LONG(__cdecl * spawnvp_t)(char *const argv[], int wait);
        HMODULE nt = GetModuleHandleA("ntdll.dll");
        spawnvp_t spawn = nt ? (spawnvp_t)(void *)GetProcAddress(nt, "__wine_unix_spawnvp") : nullptr;
#ifdef COGBOX_WIN32_SHIM   // COGBox-linux: a Linux program starts the native build itself
        if (!spawn) spawn = [](char *const argv[], int wait) -> LONG {
            pid_t pid = 0;
            if (posix_spawn(&pid, argv[0], nullptr, nullptr, argv, environ) != 0) return -1;
            if (!wait) return 0;
            int st = 0;
            while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
            return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
        };
#endif
        if (file_exists(natWin) && spawn) {
            auto unixPath = [](std::string s) {   // Z:\home\x -> /home/x (each ';'-separated part); other text as is
                std::string out;
                size_t i = 0;
                while (i <= s.size()) {
                    size_t j = s.find(';', i);
                    if (j == std::string::npos) j = s.size();
                    std::string part = s.substr(i, j - i);
                    if (part.size() >= 3 && (part[0] == 'Z' || part[0] == 'z') && part[1] == ':' && (part[2] == '\\' || part[2] == '/')) {
                        part = part.substr(2);
                        for (char &c : part) if (c == '\\') c = '/';
                    }
#ifdef COGBOX_WIN32_SHIM   // COGBox-linux: the launcher's own Linux paths can still hold '\\' from Windows-style joins
                    else if (!part.empty() && part[0] == '/') for (char &c : part) if (c == '\\') c = '/';
#endif
                    out += (out.empty() && i == 0 ? "" : ";") + part;
                    i = j + 1;
                }
                return out;
            };
            struct Spawn { spawnvp_t fn; std::vector<std::string> argv; };
            auto *sp = new Spawn{spawn, {}};
            sp->argv.push_back(unixPath(natWin));
            for (std::string s : args) {
                s.erase(std::remove(s.begin(), s.end(), '"'), s.end());
                const size_t eq = s.find('=');
                if (eq != std::string::npos) s = s.substr(0, eq + 1) + unixPath(s.substr(eq + 1));
                sp->argv.push_back(s);
            }
            std::string line = "launcher: native Linux build " + natWin + " (__wine_unix_spawnvp)";
            append_line(join(logDir, "args.txt"), line);
            HANDLE th = CreateThread(nullptr, 0, [](LPVOID p) -> DWORD {
                    auto *s = static_cast<Spawn *>(p);
                    std::vector<char *> v;
                    for (std::string &x : s->argv) v.push_back(x.data());
                    v.push_back(nullptr);
                    const LONG st = s->fn(v.data(), 1);
                    delete s;
                    return st == 0 ? 0u : 1u;
                }, sp, 0, nullptr);
            if (!th) {
                delete sp;
                set_message(a, std::string(d.name) + " (native) couldn't be started.", true);
                return;
            }
            a.run.proc = th;
            a.run.native = true;
            a.run.game = g;
            a.run.started = unix_now();
            a.run.logDir = logDir;
            a.run.exe = natWin;
            a.run.prepare = prepare;
            a.run.logLevel = logLevel;
            a.run.autoWineDx = false;
            a.run.joinCode = prepare ? std::string() : joinCode;
            if (prepare) return;
            a.ini.seti("LastPlayed", d.key, a.run.started);
            a.ini.save();
            a.playWasMax = (SDL_GetWindowFlags(a.win) & SDL_WINDOW_MAXIMIZED) != 0;
            SDL_MinimizeWindow(a.win);
            return;
        }
    }
    std::wstring dir = widen(exe.substr(0, exe.find_last_of("\\/")));
    STARTUPINFOW si = {};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(widen(exe).c_str(), &cmd[0], nullptr, nullptr, FALSE, newEnv ? CREATE_UNICODE_ENVIRONMENT : 0,
                        newEnv ? (LPVOID)envBlock.data() : nullptr, dir.c_str(), &si, &pi)) {
        DWORD e = GetLastError();
        append_line(join(logDir, "args.txt"), "launcher: not started, Windows error " + std::to_string(e));
        set_message(a, std::string(d.name) + " couldn't be started (Windows error " + std::to_string(e) + ").", true);
        return;
    }
    CloseHandle(pi.hThread);
    // GitHub #286: a crash's minidump written from out here (only into this play's folder)
    // docs/logging.md: the Everything level asks for a fuller dump (crash_dump.h kDumpTypeExtraAllowed)
    a.run.crashDump = crash_dump_watch(pi.hProcess, pi.dwProcessId, logDir, logLevel == 2 ? kDumpTypeExtraAllowed : 0);
    if (!a.run.crashDump)
        append_line(join(logDir, "args.txt"), "launcher: the crash minidump watcher couldn't be started (the game writes its own)");
    a.run.proc = pi.hProcess;
    a.run.game = g;
    a.run.started = unix_now();
    a.run.logDir = logDir;
    a.run.exe = exe;
    a.run.prepare = prepare;
    a.run.logLevel = logLevel;
    a.run.autoWineDx = !prepare && a.env[g].wine && !a.env[g].mac && a.cur[g].i("Api") == 0 && a.cur[g].i("WineApi") == 0;   // 0.6.8 (#443)
    a.run.joinCode = prepare ? std::string() : joinCode;
    if (prepare) return;   // job 641: the launcher stays up and shows the progress
    a.ini.seti("LastPlayed", d.key, a.run.started);
    a.ini.save();
    a.playWasMax = (SDL_GetWindowFlags(a.win) & SDL_WINDOW_MAXIMIZED) != 0;   // job 526
    SDL_MinimizeWindow(a.win);
}

// job 528 / to-do 20: bring the launcher's window to the front after a game closed. Windows won't let a background
// program take the front (it only flashes its taskbar button). A tap of Alt counts as this program's own input,
// joining the foreground thread's input for a moment lets SetForegroundWindow through, and a moment as a topmost
// window lifts it over anything left behind.
// true when the launcher is already in front (then the 3-second retry stops, so a click elsewhere is left alone)
static bool launcher_to_front(App &a)
{
    HWND h = (HWND)SDL_GetPointerProperty(SDL_GetWindowProperties(a.win), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
    if (!h || GetForegroundWindow() == h) return true;
    if (IsIconic(h)) ShowWindow(h, SW_RESTORE);
    const DWORD me = GetCurrentThreadId();
    const HWND fgw = GetForegroundWindow();
    const DWORD fg = fgw ? GetWindowThreadProcessId(fgw, nullptr) : 0;
    if (fg && fg != me) AttachThreadInput(me, fg, TRUE);
    INPUT in[2] = {};
    in[0].type = in[1].type = INPUT_KEYBOARD;
    in[0].ki.wVk = in[1].ki.wVk = VK_MENU;
    in[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, in, sizeof(INPUT));
    SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    SetWindowPos(h, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    SetForegroundWindow(h);
    BringWindowToTop(h);
    SetFocus(h);
    if (fg && fg != me) AttachThreadInput(me, fg, FALSE);
    return GetForegroundWindow() == h;
}

void play_poll(App &a)
{
    if (a.raiseUntil) {   // to-do 20
        // review 0.4.5: at most every 250 ms, and given up once another program has the front (the player chose it)
        static uint64_t next = 0;
        HWND fg = GetForegroundWindow();
        DWORD pid = 0;
        if (fg) GetWindowThreadProcessId(fg, &pid);
        // 0.6.0 (Shagg: COGBox didn't come back after quitting in game): for the first 1.5 s after the game ends, a
        // window that grabs the front (the desktop, an overlay, the closing game's helper) doesn't count as the player's
        // choice; after that a click on another program still stops the retry.
        const bool settling = SDL_GetTicks() + 1500 < a.raiseUntil;   // raiseUntil = game end + 3000 ms
        const bool other = !settling && fg && pid != GetCurrentProcessId() && pid != a.raisePid;
        if (a.run.proc || SDL_GetTicks() >= a.raiseUntil || other) a.raiseUntil = 0;
        else if (SDL_GetTicks() >= next) { next = SDL_GetTicks() + 250; if (launcher_to_front(a)) a.raiseUntil = 0; }
    }
    if (!a.run.proc || WaitForSingleObject(a.run.proc, 0) != WAIT_OBJECT_0) return;
    DWORD code = 0;
    bool known = a.run.native ? GetExitCodeThread(a.run.proc, &code) != 0 : GetExitCodeProcess(a.run.proc, &code) != 0;
    a.raisePid = a.run.native ? 0 : GetProcessId(a.run.proc);
    a.run.native = false;   // review 0.4.5: the closing game's windows don't count as "another program"
    CloseHandle(a.run.proc);
    a.run.proc = nullptr;
    achievements_tab_reload();   // achievements part 4: its new unlocks
    int g = a.run.game;
    mod_conflicts_refresh(g);   // (the mods' folders listed again: a game run can be when files changed)
    const GameDef &d = game_def(g);
    int64_t secs = std::max<int64_t>(0, unix_now() - a.run.started);
    {   // Shagg 23 Nov (docs/audio.md): a slider changed in the game's own audio menu is kept - the launcher takes it back
        std::string glog;
        if (!a.run.prepare && read_file(join(a.run.logDir, d.logName), glog, 64u << 20) &&
            gs::audio_menu_readback((gs::Game)g, glog, a.cur[g])) {
            a.dirty[g] = true;
            settings_save(a, g);
            append_line(join(a.run.logDir, "args.txt"), "launcher: audio menu values taken back from the game's log");
        }
    }
    if (a.run.prepare) {   // job 641: no play time, no window juggling - say how it went
        a.run.prepare = false;
        std::string prog;
        read_file(join(game_shader_dir(g), "prepare-progress.txt"), prog, 4096);
        // GitHub #443: " deferred " = finished with a few pipelines still in the graphics driver (built on the next play);
        // the 5th field says how many. Both count as prepared.
        unsigned long long pDone = 0, pTotal = 0, pSecs = 0, pLeft = 0;
        char pState[32] = {};
        sscanf(prog.c_str(), "%llu %llu %31s %llu %llu", &pDone, &pTotal, pState, &pSecs, &pLeft);
        const bool deferred = !strcmp(pState, "deferred");
        const bool done = !strcmp(pState, "done") || deferred;
        // 0.7.2 (#536): " partial " = every pipeline it could build is built, but the 5th field's count of recorded ones
        // had a shader that is not saved yet - not "ready", and no prepared-for.txt (the question at Play stays).
        const bool partial = !strcmp(pState, "partial");
        append_line(join(a.run.logDir, "args.txt"), "launcher: prepare all shaders ended after " + std::to_string(secs) + " s, exit code " +
                                                        (known ? hex32(code) : std::string("unknown")) + ", progress " + prog);
        const bool thenPlay = a.prepThenPlay[g];
        a.prepThenPlay[g] = false;
        if (done && known && code == 0) {   // 0.6.5: prepared for this driver - the cold-start question stays away until it changes
            const std::string fp = prepared_key(a, g);
            if (!fp.empty()) write_file(join(game_shader_dir(g), "prepared-for.txt"), fp);
        }
        if (done && deferred && known && code == 0)
            append_line(join(a.run.logDir, "args.txt"), "launcher: prepared, " + std::to_string(pLeft) +
                                                            " pipeline(s) left in the graphics driver - built on the next play (GitHub #443)");
        if (partial && known && code == 0 && thenPlay) {   // 0.7.2: asked at Play - the game starts anyway
            refresh_games(a, false);
            a.coldPrepOk[g] = true;
            play_start(a, g);
            return;
        }
        if (done && known && code == 0 && thenPlay) {   // 0.6.5: asked at Play - the game starts now
            refresh_games(a, false);
            a.coldPrepOk[g] = true;
            play_start(a, g);
            return;
        }
        if (done && deferred && known && code == 0)
            ask(a, "info", g, "Shaders prepared",
                trf("{1}'s shaders are ready ({2} min {3} s), except {4} that the graphics driver was still building. They "
                    "finish in the background the first time you play, which can cause a short stutter once. Do this again "
                    "after a graphics driver update or a new COGBox release.",
                    { d.name, std::to_string(secs / 60), std::to_string(secs % 60), std::to_string(pLeft) }), { "OK" });
        else if (done && known && code == 0)
            ask(a, "info", g, "Shaders prepared",
                std::string(d.name) + "'s shaders are ready (" + std::to_string(secs / 60) + " min " + std::to_string(secs % 60) +
                " s). Chapters will now start without building them. Do this again after a graphics driver update or a new "
                "COGBox release.", { "OK" });
        else if (partial && known && code == 0)
            ask(a, "info", g, "Shaders partly prepared",
                trf("{1}: {2} pipelines were prepared ({3} min {4} s). {5} recorded ones could not be prepared yet, because "
                    "their shaders are saved the first time the game draws them. Play the areas you want once, then "
                    "prepare again.",
                    { d.name, std::to_string(pTotal), std::to_string(secs / 60), std::to_string(secs % 60), std::to_string(pLeft) }),
                { "OK" });
        else if ((known && code == 0) || (known && code == 0xC0B05709))   // job 666: 0xC0B05709 = the Stop button
            set_message(a, "Preparing shaders stopped before the end - what was built so far is kept.", false);
        else
            set_message(a, "Preparing shaders stopped (" + (known ? "exit code " + hex32(code) : std::string("unknown exit")) +
                           ") - what was built so far is kept. A problem report from the About tab helps.", true);
        refresh_games(a, false);
        return;
    }
    // 0.6.8 (GitHub #443): Automatic DirectX 12 under Proton / Wine that closed right at start with the renderer's
    // exit code 3 (the October Steam Deck failure, GitHub #15) - this game moves to Vulkan (remembered) and starts again
    // (review r2380: exit code 3 is also abort() / terminate - a crash that wrote a dump is a crash, not a renderer that couldn't start)
    const bool dumped = a.run.crashDump && a.run.crashDump->state == CrashDumpStatus::kWritten;
    // to-do list 25 Nov (Deck): exit code 3 is also any early abort - a game whose renderer already drew frames (its
    // 300-frame summary line is in the log) did start on DirectX 12, so it is not moved to Vulkan for that; the crash keeps
    // its own diagnostics. The Join of the first start (if any) goes with the retry.
    bool drew = false;
    if (a.run.autoWineDx && known && code == 3 && secs < 30 && !dumped) {
        std::string glog;
        drew = read_file(join(a.run.logDir, d.logName), glog, 64u << 20) && glog.find("gow2_renderer: frames ") != std::string::npos;
        // GitHub #542 (0.7.3, RX 9070 XT + vkd3d-proton): DirectX 12 drew a few hundred frames, then closed with exit code 3
        // within seconds, at every start. Once is a crash (kept on DirectX 12); the second time in a row this session, it is
        // moved to Vulkan like a renderer that never started.
        if (drew && ++a.dx12EarlyExits[g] >= 2) {
            drew = false;
            append_line(join(a.run.logDir, "args.txt"), "launcher: exit code 3 after the renderer drew frames, the second start "
                                                        "in a row - treated as DirectX 12 not working here");
        } else if (drew)
            append_line(join(a.run.logDir, "args.txt"), "launcher: exit code 3 after the renderer drew frames - DirectX 12 did start; "
                                                        "kept (not moved to Vulkan; a second time in a row moves it)");
    } else {
        a.dx12EarlyExits[g] = 0;   // any other end of a play starts the count again
    }
    if (a.run.autoWineDx && known && code == 3 && secs < 30 && !dumped && !drew && a.cur[g].i("WineApi") == 0) {
        a.cur[g].set("WineApi", 1);
        a.dirty[g] = true;
        settings_save(a, g);
        append_line(join(a.run.logDir, "args.txt"), "launcher: DirectX 12 (Automatic) closed at start with exit code 3 under Proton / "
                                                    "Wine - this game now uses Vulkan (Graphics API on Proton / Wine) and starts again");
        set_message(a, std::string(d.name) + ": DirectX 12 closed as the game started on this machine - COGBox switched this game "
                       "to Vulkan and started it again. You can change it in Graphics > Graphics API on Proton / Wine.", false);
        a.run.autoWineDx = false;
        a.joinLobby[g] = a.run.joinCode;   // to-do list 25 Nov: the retry joins the same lobby (play_start takes it again)
        a.run.joinCode.clear();
        play_start(a, g);
        return;
    }
    a.run.autoWineDx = false;
    a.run.joinCode.clear();
    // docs/logging.md: Everything is for one play (it is slow and writes a lot) - back to Detailed for every game
    if (a.run.logLevel == 2) {
        for (int k = 0; k < G_COUNT; k++) if (a.cur[k].i("LogLevel") == 2) { a.cur[k].set("LogLevel", 1); a.dirty[k] = true; }
        settings_save(a, g);
        append_line(join(a.run.logDir, "args.txt"), "launcher: logging level Everything ended with this play - back to Detailed");
        set_message(a, "Everything logging was for that one play - it is back to Detailed. Press \"Collect logs for a bug report\" "
                       "on the Gameplay tab to make the zip.", false);
    }
    a.run.logLevel = 0;
    // play time: only plays that got going (a start that fails at once isn't play)
    if (secs >= 20) a.ini.seti("PlayTime", d.key, a.ini.geti64("PlayTime", d.key, 0) + secs);
    a.ini.save();
    refresh_games(a, false);
    // job 526 (Shagg 20:46): back to the window as it was - fullscreen, maximised (borderless) or its normal size
    SDL_RestoreWindow(a.win);
    if (a.fullscreen) SDL_SetWindowFullscreen(a.win, true);
    else if (a.playWasMax) SDL_MaximizeWindow(a.win);
    SDL_RaiseWindow(a.win);
    // job 528 (Shagg 20:57): Windows won't let a background program take the front (it only flashes its taskbar
    // button), and the game that was in front has just closed. A tap of Alt counts as this program's own input, and
    // joining the foreground thread's input for a moment lets SetForegroundWindow through - the usual workaround.
    // to-do 20 (Shagg 3 Nov: the launcher didn't come back after the game closed): the game's window may still be
    // closing in this frame, so the launcher keeps asking for the front for 3 seconds (play_poll, launcher_to_front)
    a.raiseUntil = launcher_to_front(a) ? 0 : SDL_GetTicks() + 3000;

    std::vector<std::string> crash = crash_files(a.run.logDir);
    append_line(join(a.run.logDir, "args.txt"), "launcher: the game ended after " + std::to_string(secs) + " s, exit code " +
                                                    (known ? hex32(code) : std::string("unknown")) + ", crash reports " + std::to_string(crash.size()));
    if (a.run.crashDump && a.run.crashDump->state != CrashDumpStatus::kWatching)   // r76 L4: the watcher's outcome
        append_line(join(a.run.logDir, "args.txt"), a.run.crashDump->state == CrashDumpStatus::kWritten
                                                        ? std::string("launcher: crash minidump written by COGBox")
                                                        : "launcher: COGBox couldn't write the crash minidump, error " +
                                                              hex32(a.run.crashDump->error) + " (the game writes its own)");
    a.run.crashDump.reset();
    bool restart = apply_menu_changes(a, g, a.run.logDir);
    if (known && code == 0 && crash.empty()) {
        if (restart) { append_line(join(a.run.logDir, "args.txt"), "launcher: restarting the game (in-game menu)"); play_start(a, g); }
        else if (a.closeAfterPlay) { append_line(join(a.run.logDir, "args.txt"), "launcher: started with --play - closing"); a.quit = true; }
        return;
    }
    // 0.2.0 (GitHub #6): the game closed because FSR crashed inside the graphics driver - FSR off for this game (SMAA)
    if (known && code == 0xE0C0B00Au) {
        a.cur[g].set("AAMode", 1);
        a.dirty[g] = true;
        settings_save(a, g);
        ask(a, "info", g, "FSR turned off",
            std::string(d.name) + " closed because AMD FSR crashed inside the graphics driver. COGBox has switched its "
            "anti-aliasing to SMAA. A newer graphics driver may fix FSR - you can turn it back on in the Graphics tab.", { "OK" });
        return;
    }
    std::string what;
    if (const char *m = known ? exit_meaning(code) : nullptr) what = m;
    else if (known && code != 0) what = "it ended with exit code " + hex32(code);
    else what = "it crashed";
    if (known && code == 0xC0000135) {   // GitHub #194: which DLL (the names and fixes stay in English)
        const std::vector<std::string> miss = missing_dlls(a.run.exe);
        what += miss.empty() ? std::string(". Missing DLL: none found by COGBox's check of the game's imports")
                             : ". Missing DLL: " + missing_dlls_text(miss);
    }
    if (known && code == 0xC0000139) {   // GitHub #382: which files (English, like the DLL names above)
        const std::string mism = mismatched_imports(a.run.exe);
        if (!mism.empty()) what += ". Mismatch: " + mism;
    }
    std::string log;
    if (read_file(join(a.run.logDir, d.logName), log, 64u << 20) &&
        (log.find("DEVICE_REMOVED") != std::string::npos || log.find("DEVICE_HUNG") != std::string::npos || log.find("DXGI_ERROR_DEVICE") != std::string::npos ||
         log.find("VK_ERROR_DEVICE_LOST") != std::string::npos || log.find("(VkResult -4)") != std::string::npos ||
         log.find("did not finish within 10 s (hang)") != std::string::npos))   // 0.7.2 (#550): Vulkan's device loss / hang
        what += "; its log mentions the graphics card being lost (a driver reset, or an overheating / overclocked card)";
    // 0.4.6 (GitHub #183): a crash early on, right after the runtime warned that the title update is for another
    // version of the game (its base signature doesn't match the game's default.xex), most likely comes from that
    // update - say so plainly. (The warning alone is harmless on some known-good copies, so only with a crash.)
    // GitHub #456: out of memory, read from the log - said first, and then the title update line below is left out
    // (the signature warning is harmless on reported-working updates, and blaming it sent the player the wrong way)
    const int oomLog = code != 0 ? crash_hints::log_out_of_memory(log) : 0;
    // (0.6.9 review: the two out-of-memory exit codes count by themselves; their exit meaning already says "Windows ran
    // out of memory", so only the advice is added then)
    const bool oomCode = known && (code == 0xC0000017 || code == 0xC000012D);
    const bool oom = oomLog == 2 || oomCode || (oomLog == 1 && code == 0xC0000409);
    if (oomCode) what += std::string(" - ") + crash_hints::out_of_memory_advice();
    else if (oom) what += std::string(". ") + crash_hints::out_of_memory_text();
    if (!oom && code != 0 && secs <= 90 && log.find("XEX patch signature hash doesn't match") != std::string::npos) {
        what += ". Its log says the title update doesn't match this copy of the game (it was made for another version of "
                "the game) - add the title update that belongs to your copy (same console and disc) by dropping it onto this window";
        const std::string advice = tu_mismatch_advice(a, g);   // 0.7.2: which file to replace
        if (!advice.empty()) what += ". " + advice;   // (ends with its own '.': the line below adds none then)
    }
    if (!crash.empty()) what += "; it wrote a crash report";
    ask(a, "crash", g, std::string(d.name) + " closed",
        std::string(d.name) + " closed unexpectedly: " + what + (what.empty() || what.back() != '.' ? "." : "") + "\n\n" + (untested_version(a, g) ?
        "Your game version or title update is an untested one, so this may be why. Please don't report problems you get with it - "
        "try the expected version first.\n\n" : "") + "Make a problem report (a zip on your desktop) for it? "
        "It holds the log, the settings, a description of this PC and any crash report - no saves, no game files, and your "
        "Windows user name is taken out. Nothing is sent by itself.",
        { "Make a report", "Open the log folder", "Close" }, a.run.logDir + "\n" + what);
}

void play_answer(App &a, const Modal &m)
{
    std::string dir = m.data.substr(0, m.data.find('\n'));
    std::string what = m.data.find('\n') == std::string::npos ? "" : m.data.substr(m.data.find('\n') + 1);
    if (m.answer == 0) {
        std::string zip, err;
        if (make_report(a, m.game, dir, what, zip, err)) report_share(a, m.game, zip, what);
        else set_message(a, "Couldn't make the report: " + err, true);
    } else if (m.answer == 1) open_folder(a, dir);
}

// 0.7.2: "<stamp>" or "<stamp>-<n>" (two starts in one second); a newer play beats a newer Prepare run
static bool session_newer(const std::string &x, const std::string &y)
{
    if (y.empty()) return true;
    const std::string xs = x.substr(0, 15), ys = y.substr(0, 15);
    if (xs != ys) return xs > ys;
    const int xn = x.size() > 16 ? atoi(x.c_str() + 16) : 1, yn = y.size() > 16 ? atoi(y.c_str() + 16) : 1;
    return xn > yn;
}
std::string newest_session(int g)
{
    std::string best, bestPrep;
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileW(widen(join(game_logs_dir(g), "*")).c_str(), &fd);
    if (f == INVALID_HANDLE_VALUE) return "";
    do {
        std::string n = narrow(fd.cFileName);
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || n.size() < 15 || n[8] != '-') continue;
        if (n.size() > 15 && (n[15] != '-' || n.size() > 18)) continue;
        if (file_exists(join(join(game_logs_dir(g), n), "prepare-run.txt"))) { if (session_newer(n, bestPrep)) bestPrep = n; }
        else if (session_newer(n, best)) best = n;
    } while (FindNextFileW(f, &fd));
    FindClose(f);
    if (best.empty()) best = bestPrep;
    return best.empty() ? "" : join(game_logs_dir(g), best);
}

static std::string displays_text()
{
    std::string s;
    int n = 0;
    SDL_DisplayID *ids = SDL_GetDisplays(&n);
    for (int i = 0; ids && i < n; i++) {
        const SDL_DisplayMode *m = SDL_GetDesktopDisplayMode(ids[i]);
        char b[160];
        snprintf(b, sizeof b, "Display %d: %dx%d at %.0f Hz%s\r\n", i + 1, m ? m->w : 0, m ? m->h : 0, m ? m->refresh_rate : 0.0f,
                 ids[i] == SDL_GetPrimaryDisplay() ? " (main)" : "");
        s += b;
    }
    if (ids) SDL_free(ids);
    return s;
}

bool make_report(App &a, int g, const std::string &session, const std::string &what, std::string &zip, std::string &err, bool collect)
{
    const GameDef &d = game_def(g);
    GameState &st = a.st[g];
    std::vector<ReportFile> files;
    std::vector<std::string> snapPngs;
    // the session's own files (log, args.txt, crash reports and dumps)
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileW(widen(join(session, "*")).c_str(), &fd);
    if (f != INVALID_HANDLE_VALUE) {
        do {
            if (fd.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) continue;   // no links (review 15)
            std::string n = narrow(fd.cFileName), lo = n;
            for (char &c : lo) c = (char)tolower((unsigned char)c);
            bool text = lo.size() > 4 && (lo.rfind(".txt") == lo.size() - 4 || lo.rfind(".log") == lo.size() - 4 || lo.rfind(".toml") == lo.size() - 5 ||
                                          lo.rfind(".csv") == lo.size() - 4);   // .csv: the frame log's per-frame file
            if (lo.rfind("snapshot-", 0) == 0 && lo.size() > 4 && lo.rfind(".png") == lo.size() - 4) {   // 0.7.3: \ key copies
                snapPngs.push_back(n);
                continue;
            }
            files.push_back({ "session/" + n, join(session, n), text });
        } while (FindNextFileW(f, &fd));
        FindClose(f);
    }
    {   // 0.7.3: the \ key's screenshot copies - the newest 8 (names sort by time; each a few MB); their frame text files
        // (snapshot-*-frames.txt) are all taken above
        std::sort(snapPngs.begin(), snapPngs.end());
        const size_t from = snapPngs.size() > 8 ? snapPngs.size() - 8 : 0;
        for (size_t k = from; k < snapPngs.size(); ++k)
            files.push_back({ "session/" + snapPngs[k], join(session, snapPngs[k]), false });
    }
    {   // 0.7.2 (SDK patch 147, GitHub #507): the game engine's own log (Launch.log), which the runtime now lets it write
        HANDLE l = FindFirstFileW(widen(join(join(session, "game-logs"), "*.log")).c_str(), &fd);
        if (l != INVALID_HANDLE_VALUE) {
            do {
                if (!(fd.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
                    files.push_back({ "session/game-logs/" + narrow(fd.cFileName), join(join(session, "game-logs"), narrow(fd.cFileName)), true });
            } while (FindNextFileW(l, &fd));
            FindClose(l);
        }
    }
    if (collect) {   // Shagg 23 Nov (docs/logging.md): the bug-report zip - the Everything level's screenshots too (newest 40)
        std::vector<std::string> shots;
        HANDLE s = FindFirstFileW(widen(join(join(session, "shots"), "*.png")).c_str(), &fd);
        if (s != INVALID_HANDLE_VALUE) {
            do {
                if (!(fd.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) shots.push_back(narrow(fd.cFileName));
            } while (FindNextFileW(s, &fd));
            FindClose(s);
        }
        std::sort(shots.begin(), shots.end());
        for (size_t i = shots.size() > 40 ? shots.size() - 40 : 0; i < shots.size(); i++)
            files.push_back({ "session/shots/" + shots[i], join(join(session, "shots"), shots[i]), false });
        files.push_back({ "launcher/padlog.txt", join(exe_dir(), "padlog.txt"), true });   // COGBOX_PADLOG=1 (front.cpp), when there
    }
    files.push_back({ "settings.ini", join(exe_dir(), "settings.ini"), true });
    std::string sys = "Game: " + std::string(d.name) + "\r\nSession: " + session.substr(session.find_last_of("\\/") + 1) + "\r\n";
    if (!what.empty()) sys += "What happened (the launcher's reading): " + what + "\r\n";
    sys += "COGBox: " COGBOX_VERSION "\r\nPort: " + st.exe() + "\r\n\r\n" + report_system_text(displays_text()) + "\r\n";
    for (const std::string &l : proton::report_lines(a.proton)) sys += l + "\r\n";   // proton049: Proton / Wine version, Steam Deck model
    if (a.wine) sys += "\r\n";
    {   // Shagg 31 Oct: name the experimental settings that were on, so a report shows them at once
        const gs::Settings &cs = a.cur[g];
        std::string exp;
        // 0.7.0 (Shagg 29 Nov): Vulkan is experimental in every game, Proton / Wine included (runs_vulkan: the saved choice,
        // the Proton fallback after a DirectX 12 start failure; never on a Mac)
        if (gs::runs_vulkan(cs, a.env[g])) exp += "Vulkan, ";
        // DLSS experimental again (Shagg 3 Nov: flickering in Gears 1 #147 and Judgment, smearing in Gears 3 #150); SMAA T2x is not
        if (cs.i("AAMode") >= 2 && cs.i("AAMode") <= 3) exp += std::string(cs.i("AAMode") == 2 ? "FSR" : "DLSS") + ", ";
        if (cs.i("FrameGen") > 0) exp += "frame generation, ";
        if (cs.b("HDR")) exp += "HDR, ";   // 0.4.6: experimental in all four games
        sys += "Experimental settings on: " + (exp.empty() ? std::string("none") : exp.substr(0, exp.size() - 2)) + "\r\n\r\n";
    }
    // the game files' fingerprints (never the files)
    sys += std::string("Game files: ") + (st.dataDir.empty() ? "none" : st.xexMatch ? "the expected release" : "a different release (default.xex " +
           cached_sha1(a.ini, join(st.dataDir, "default.xex")) + ", " + std::to_string(file_size(join(st.dataDir, "default.xex"))) + " bytes)") + "\r\n";
    // GitHub #138: always the update's SHA-1 and size, and "expected" only for the port's own update - a file from the
    // reported-working list or one the player confirmed is named as such (#138's TU1 file was listed as "expected").
    const std::string xexpPath = st.updateDir.empty() ? "" : join(st.updateDir, "default.xexp");
    const std::string xexpSha = xexpPath.empty() ? "" : cached_sha1(a.ini, xexpPath);
    sys += std::string(d.updateName) + ": " + (st.updateDir.empty() ? "none" :
           std::string(xexpSha == d.xexp.sha1 ? "the expected update" : st.xexpMatch ? "a reported-working update" :
                       st.xexpConfirmed ? "a different update the player confirmed works" : "a different update") +
           " (default.xexp " + xexpSha + ", " + std::to_string(file_size(xexpPath)) + " bytes)") + "\r\n";
    sys += "\r\nMade by COGBox at " + now_stamp() + ". Your Windows user name and PC name are replaced (x's in crash dumps).\r\n";
    std::string name = std::string(collect ? "CogBox-logs-" : "CogBox-report-") + d.dir + "-" + now_stamp() + ".zip";
    // 0.2.1: under Proton / Wine the "desktop" is hidden inside the game's prefix - use COGBox's own reports folder.
    // The bug-report zip (collect) always goes there (Shagg 23 Nov: "under the COGBox folder").
    std::string dir = (a.wine || collect) ? join(exe_dir(), "reports") : desktop_dir();
    if (a.wine || collect) make_dirs(dir);
    zip = join(dir, name);
    // the profiles' gamertags are taken out too (docs/logging.md)
    const gs::Environment &e = a.env[g];
    return report_write(files, sys, zip, err, { e.gamertag, e.gamertags[0], e.gamertags[1], e.gamertags[2] });
}
