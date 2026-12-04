// COGBox - one page per game: its box and name, status lamps, the settings in tabs (built from gears_settings'
// option list, so a new option there shows up here), the About tab, and a bar with Library, a summary, Save and Play.
#include <cctype>
#include "app.h"
#include "profiles.h"
#include "input_devices.h"   // SDK patch 117: per-player input devices
#include "social_net.h"   // social step 3: the multiplayer server
#include "theme.h"
#include "i18n.h"   // 0.2.0
#include "update.h"
#include "report.h"   // report_gpu_names (report_share)
#include "dlss_custom.h"   // 0.4.9: Custom DLSS file
#include "save_import.h"   // 0.6.1: Import saves
#include "fabricator_state.h"   // the MODS tab's "More in FABRICATOR" (the LIBRARY opens on this game)
#include "mod_conflicts.h"   // the MODS tab's note under a mod that shares files with another
#include "checkpoint_map.h"   // r070 cold start: the saved chapter's shaders first
#include <filesystem>
#include "imgui_internal.h"

#include <windows.h>
#ifdef COGBOX_WIN32_SHIM
#include <sys/stat.h>
#endif
#include <shlobj.h>     // 0.2.0: desktop shortcuts
#include <shobjidl.h>
#include <objbase.h>
#include <dxgi.h>
#include <cmath>
#include <cwctype>
#include <cstdio>
#include <algorithm>
#include <functional>

// ---- the PC, for the settings ---------------------------------------------------------------------------------------
// Searching a 100 MB exe for a word takes a moment, so each (file, word) answer is kept.
// Shagg 31 Oct: the About tab's HELP US TEST list - what this release needs players to confirm. Update it with every
// release (games: bit per GameId - 1 Gears 2, 2 Gears 3, 4 Judgment, 8 Gears 1; 15 = all).
struct HelpTest { unsigned games; const char *text; };
static const HelpTest k_helpTest[] = {
    // Shagg 6 Nov: never ask players to do extra work to find data for us - at most "press Report a problem".
    { 2,  "Sudden death / \"cursed\" save, or a teammate killing you (#55, #68, #79, #80): if it happens to you, press Report a problem afterwards - the report has what we need." },
    { 2,  "Raam's Shadow DLC not found (#79): if the game doesn't see your DLC, press Report a problem after that start." },
    { 15, "Other versions of the game (regional discs, other title updates): if yours isn't the one COGBox expects, tell us whether it works." },
};


// legal2-050: issues live in GitLab's tickets now, which can't be pre-filled from a link - the details go on the
// clipboard and the new-ticket page opens; the player pastes them.
// 0.7.2 (Shagg): the native Linux build ships from COGBox's own repository - its tickets go here too
static const char *const kTicketsUrl = "https://github.com/Shagg88/COGBox/issues";   // 0.6.0: GitHub (GitLab is the backup)
static void open_ticket(const std::string &title, const std::string &body)
{
    SDL_SetClipboardText((title + "\n\n" + body).c_str());
    shell_open(std::string(kTicketsUrl) + "/new");   // GitHub: .../issues/new
}

// Shagg 2 Nov: "Report a problem" in one go - the ticket page can't take a file from COGBox (that needs the player's
// sign-in), so the zip's folder opens with it selected and a new issue opens pre-filled; the player drags the zip in.
void report_share(App &a, int g, const std::string &zip, const std::string &what)
{
    const GameDef &d = game_def(g);
    std::string gpus;
    for (const std::string &n : report_gpu_names()) gpus += (gpus.empty() ? "" : ", ") + n;
    const std::string title = std::string(d.name) + ": " + (what.empty() ? "describe the problem here" : what.substr(0, 80));
    const std::string body = std::string("**What happened:** \n\n**Where in the game (chapter / menu / loading):** \n\n**Does it happen every time?** \n\n---\n") +
        "Game: " + d.name + "\nCOGBox: " COGBOX_VERSION "\nGraphics: " + (gpus.empty() ? "unknown" : gpus) +
#ifdef COGBOX_WIN32_SHIM
        std::string("\nCOGBox-linux: native launcher and game") +
#else
        (a.wine ? std::string(a.mac ? "\nmacOS / Wine: " : "\nLinux / Steam Deck: ") + proton::summary(a.proton) : std::string()) +   // proton049
#endif
        (what.empty() ? "" : "\nThe launcher's reading: " + what) +
        "\n\nPlease attach the report zip (" + zip.substr(zip.find_last_of("\\/") + 1) + ") before you submit.\n";
    shell_select(zip);
    open_ticket(title, body);
    if (a.wine) set_message(a, "Report saved in COGBox's reports folder: " + shown_path(a, zip) + ". " + tr("A GitHub ticket page opened and the details are on the clipboard - paste them, attach the zip and submit."), false);   // proton049 path + legal2-050 GitHub
    else set_message(a, "Report saved: " + zip.substr(zip.find_last_of("\\/") + 1) + ". " + tr("A GitHub ticket page opened and the details are on the clipboard - paste them, attach the zip and submit."), false);
}

// Shagg 31 Oct: the About tab's problem report (also after the experimental-settings prompt, main.cpp "reportexp")
bool untested_version(const App &a, int g)
{
    const GameState &st = a.st[g];
    return (st.xexKnown && !st.xexMatch && !st.xexConfirmed) || (st.useUpdate && st.xexpKnown && !st.xexpMatch && !st.xexpConfirmed);
}

void report_now(App &a, int g, const std::string &session, bool versionOk)
{
    if (!versionOk && untested_version(a, g)) {   // Shagg 2 Nov: allowed to play, but no bug reports from the wrong update
        const GameDef &d = game_def(g);
        ask(a, "reportver", g, "Untested game version or title update",
            std::string("Your copy of ") + d.name + " or its " + d.updateName + " isn't the one COGBox is made for, so problems with it "
            "are expected and usually can't be fixed on our side.\n\nPlease don't report a problem you get with it. Use the "
            "expected version first (the About tab shows which file is different); if the problem happens there too, report it.",
            { "Make the report anyway", "Cancel" });
        a.modal.data = session;
        return;
    }
    std::string zip, err;
    if (make_report(a, g, session, "", zip, err)) report_share(a, g, zip, "");
    else set_message(a, "Couldn't make the report: " + err, true);
}

// ProductName or FileDescription in the file's version resource contains text (case-insensitive). 0.4.8 review: tells
// the MFG Unlocker's dxgi.dll from ReShade / Special K / DXVK, which use the same file name.
static bool file_product_has(const std::string &path, const std::string &text)
{
    DWORD dummy = 0, size = GetFileVersionInfoSizeW(widen(path).c_str(), &dummy);
    if (!size || text.empty()) return false;
    std::vector<char> info(size);
    if (!GetFileVersionInfoW(widen(path).c_str(), 0, size, info.data())) return false;
    struct Lang { WORD lang, cp; } *langs = nullptr;
    UINT n = 0;
    std::vector<std::wstring> blocks;
    if (VerQueryValueW(info.data(), L"\\VarFileInfo\\Translation", (void **)&langs, &n) && langs)
        for (UINT i = 0; i < n / sizeof(Lang); i++) {
            wchar_t b[16];
            swprintf(b, 16, L"%04x%04x", langs[i].lang, langs[i].cp);
            blocks.push_back(b);
        }
    blocks.push_back(L"040904b0");
    blocks.push_back(L"040904e4");
    std::wstring want = widen(text);
    for (wchar_t &c : want) c = (wchar_t)towlower(c);
    for (const std::wstring &b : blocks)
        for (const wchar_t *key : { L"ProductName", L"FileDescription" }) {
            std::wstring q = L"\\StringFileInfo\\" + b + L"\\" + key;
            wchar_t *val = nullptr;
            UINT len = 0;
            if (!VerQueryValueW(info.data(), q.c_str(), (void **)&val, &len) || !val || !len) continue;
            std::wstring v(val, wcsnlen(val, len));
            for (wchar_t &c : v) c = (wchar_t)towlower(c);
            if (v.find(want) != std::wstring::npos) return true;
        }
    return false;
}

// 0.5.0 review (Gears 3 Play hang): every capability question used to re-read and lowercase the whole exe (77 MB for
// Gears 3) - dozens of misses at Play froze COGBox for many seconds ("Not Responding"). Now the exe is read and
// lowercased once (one file kept, keyed by path + size + time) and each question is a search in memory.
static bool file_has(const std::string &path, const std::string &needle)
{
    static std::map<std::string, bool> cache;
    struct Held { std::string key, data; };
    static Held slots[2];               // the exe and the runtime DLL, kept in memory lowercased (review: not one slot)
    static int nextSlot = 0;
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    const bool st = GetFileAttributesExW(widen(path).c_str(), GetFileExInfoStandard, &fa) != 0;
    const std::string fkey = path + "|" + std::to_string(fa.nFileSizeLow) + "|" + std::to_string(fa.nFileSizeHigh) + "|" +
                             std::to_string(fa.ftLastWriteTime.dwLowDateTime) + "|" + std::to_string(fa.ftLastWriteTime.dwHighDateTime);
    const std::string key = fkey + "|" + needle;
    auto it = cache.find(key);
    if (it != cache.end()) return it->second;
    if (!st || needle.empty()) return cache[key] = false;
    Held *hs = nullptr;
    for (Held &x : slots) if (x.key == fkey) hs = &x;
    if (!hs) {
        hs = &slots[nextSlot]; nextSlot = (nextSlot + 1) % 2;
        std::string &held = hs->data;
        held.clear(); held.shrink_to_fit(); hs->key.clear();
        HANDLE h = CreateFileW(widen(path).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (h == INVALID_HANDLE_VALUE) return cache[key] = false;
        LARGE_INTEGER sz{};
        if (GetFileSizeEx(h, &sz) && sz.QuadPart > 0 && sz.QuadPart < (1LL << 30)) {
            held.resize((size_t)sz.QuadPart);
            size_t off = 0;
            DWORD got = 0;
            while (off < held.size() && ReadFile(h, &held[off], (DWORD)std::min<size_t>(held.size() - off, 1u << 24), &got, nullptr) && got) off += got;
            held.resize(off);
            for (char &c : held) c = (char)tolower((unsigned char)c);
            hs->key = fkey;
        }
        CloseHandle(h);
    }
    std::string lo = needle;
    for (char &c : lo) c = (char)tolower((unsigned char)c);
    const bool found = hs->key == fkey && hs->data.find(lo) != std::string::npos;
    cache[key] = found;
    return found;
}

static std::string runtime_dll(const std::string &exe)
{
    std::string dir = exe.substr(0, exe.find_last_of("\\/"));
    for (const char *n : { "rexruntimerd.dll", "rexruntime.dll" })
        if (file_exists(join(dir, n))) return join(dir, n);
#ifdef COGBOX_WIN32_SHIM
    // COGBox-linux: a native game's runtime is <game>\native\lib\librexruntime.so (port\gowN.exe links to native\gowN).
    // Without it every runtime option (gamertag, online play, System Link...) was taken as missing and left out.
    const std::string so = join(dir, "..\\native\\lib\\librexruntime.so");
    if (file_exists(so)) return so;
#endif
    return "";
}

// GitHub #154: keyboard keys per game - CogBox.ini [Keys.<game>] (e.g. [Keys.judgment]). A key the player never set for
// a game falls back to the old shared [Keys] (what 0.2.0 - 0.4.3 saved for all the games), then to the Gears layout.
static std::string keys_section_name(int g) { return std::string("Keys.") + game_def(g).key; }
static std::string key_get(App &a, int g, const char *cvar)
{
    std::string v = a.ini.get(keys_section_name(g), cvar);
    return v.empty() ? a.ini.get("Keys", cvar) : v;
}

static bool lang_on_copy(const std::string &root, int g, int idx);
static bool voice_on_copy(const std::string &root, int g, int idx);

static void main_gpu_memory(std::string &name, unsigned &mb);   // (below, with auto_plan)

void env_refresh(App &a, int g)
{
    GameState &st = a.st[g];
    gs::Environment &e = a.env[g];
    // a folder path ending in a backslash ("E:\") would end its quoted argument as \" - which Windows reads as a quote
    auto safe = [](std::string p) { if (!p.empty() && (p.back() == '\\' || p.back() == '/')) p += "."; return p; };
    e.game_data_root = safe(st.dataDir);
    e.update_data_root = safe(st.updateDir);
    e.user_data_root = game_user_dir(g);
    {   // GitHub #439 (SDK patch 127): Gears 2 reads Gears 1's unlocks (Carmine, RAAM, Kim) - every other game's file
        static const char *const k_tid[G_COUNT] = { "4D53082D", "4D5308AB", "4D530A26", "4D5307D5" };   // G2, G3, J, G1
        e.other_achievements.clear();
        for (int o = 0; o < G_COUNT; o++) {
            if (o == g) continue;
            const std::string f = join(join(game_user_dir(o), "achievements"), std::string(k_tid[o]) + ".toml");
            if (file_exists(f)) e.other_achievements += (e.other_achievements.empty() ? "" : ";") + std::string(k_tid[o]) + "=" + f;
        }
        // GitHub #548 (SDK patch 154): the other games' content folders - Gears 3 looks for Gears 2's gold weapon DLC
        // (review: only Gears 3 asks for another game's content - the other three keep the listing they had until tested)
        e.other_content.clear();
        for (int o = 0; o < G_COUNT && g == G_GEARS3; o++) {
            if (o == g) continue;
            const std::string d = game_user_dir(o);
            if (dir_exists(d)) e.other_content += (e.other_content.empty() ? "" : ";") + std::string(k_tid[o]) + "=" + safe(d);
        }
    }
    e.identity_dir = profile_dir(exe_dir(), std::to_string(current_profile()));
    // social step 3: online only when the player enabled the multiplayer server in the SOCIAL tab
    e.online_server = a.ini.get("Online", "Enabled") == "1" ? a.ini.get("Online", "Server", kCogboxServer) : std::string();
    e.online_stun = stun_address(e.online_server);
    e.online_region = e.online_server.empty() ? std::string() : region_or_default(a.ini.get("Online", "Region"), local_utc_minutes());
    e.social_notify_online = a.ini.get("Online", "NotifyOnline", "1") == "1";     // GitHub #485
    e.social_notify_playing = a.ini.get("Online", "NotifyPlaying", "1") == "1";
    e.shader_cache_dir = game_shader_dir(g);
    {   // 0.6.4 (GitHub #341): the texture cache's Auto size depends on the card's video memory (read once)
        static unsigned s_vram = ~0u;
        if (s_vram == ~0u) { std::string n; main_gpu_memory(n, s_vram); }
        e.vram_mb = s_vram;
    }
    e.mods.clear();                              // (env_refresh runs again on the same Environment)
    e.texture_pack_mods.clear();
    for (const ModItem &m : mods_list(a, g)) {   // 0.2.0 (the enabled mods, plus the texture packs among them)
        if (!m.enabled) continue;
        e.mods.push_back(m.path);
        if (m.textures) e.texture_pack_mods.push_back(m.path);   // r95 L1: only mods with pack textures
    }
    {   // job 620 (#45), GitHub #159: the Lang / VoiceLang choices not on this copy (greyed, and not passed at launch)
        const gs::Option *lo = gs::find_option((gs::Game)g, "Lang"), *vo = gs::find_option((gs::Game)g, "VoiceLang");
        e.lang_missing.assign(lo ? lo->choices.size() : 0, false);
        e.voice_missing.assign(vo ? vo->choices.size() : 0, false);
        for (size_t i = 0; i < e.lang_missing.size(); i++) e.lang_missing[i] = !lang_on_copy(e.game_data_root, g, (int)i);
        for (size_t i = 0; i < e.voice_missing.size(); i++) e.voice_missing[i] = !voice_on_copy(e.game_data_root, g, (int)i);
    }
    // 0.7.1: no recipe packs (removed with the rest of what was stacked on top of Canary / Edge)
    e.recipe_pack.clear();
    e.likely_maps.clear();
    e.prompt_dir = dir_exists(join(exe_dir(), "prompts\\keyboard")) ? join(exe_dir(), "prompts\\keyboard") : "";   // job 629
    e.update_ready = !st.updateDir.empty() && (game_def(g).updateNeeded ? !st.portExeTu.empty() : true);
    e.g2_disc_ini_edits = g == G_GEARS2 && !st.portExeDisc.empty() && file_has(st.portExeDisc, "~=");
    e.gpus = a.gpus;
    e.gpu_name = gs::main_gpu(a.gpus);
    e.graphics_cards.clear();   // 0.6.2 (GitHub #304)
    for (const GpuCard &c : a.gpuCards) e.graphics_cards.push_back(c.name);
    e.audio_devices = a.audioDevices;   // GitHub #425
    int n = 0;
    SDL_DisplayID *ids = SDL_GetDisplays(&n);
    e.screen_count = std::max(1, n);
    // the screen the game will use: Monitor 1..N when set and present, else the main one
    int mon = a.cur[g].i("Monitor");
    SDL_DisplayID use = SDL_GetPrimaryDisplay();
    if (ids && mon >= 1 && mon <= n) use = ids[mon - 1];
    const SDL_DisplayMode *dm = use ? SDL_GetDesktopDisplayMode(use) : nullptr;
    e.refresh_hz = dm && dm->refresh_rate > 0 ? (int)lroundf(dm->refresh_rate) : 0;
    // 0.7.0 frame pacing: the exact rate (SDL gives 59.94 as 60000 / 1001); the game paces caps near it at that rate
    e.refresh_exact = !dm ? 0.0
        : dm->refresh_rate_numerator > 0 && dm->refresh_rate_denominator > 0
            ? double(dm->refresh_rate_numerator) / double(dm->refresh_rate_denominator)
            : (dm->refresh_rate > 0 ? double(dm->refresh_rate) : 0.0);
    e.monitor_w = dm ? dm->w : 0;   // 0.4.9: Aspect ratio Auto
    e.monitor_h = dm ? dm->h : 0;
    const char *dn = use ? SDL_GetDisplayName(use) : nullptr;
    e.monitor_device = dn ? dn : "";
    if (ids) SDL_free(ids);
    e.has_avx2 = a.hasAvx2;
    e.has_v2 = a.hasV2;
    e.wine = a.wine;   // job 523
    e.mac = a.mac;     // job 643
    {   // Linux port: <game folder>\\native\\cogbox-native.sh (the native build play_start starts through Wine)
        const std::string ex = !a.st[g].portExeTu.empty() ? a.st[g].portExeTu : a.st[g].portExeDisc;
        const size_t s1 = ex.find_last_of("\\/");
        const size_t s2 = s1 == std::string::npos ? std::string::npos : ex.substr(0, s1).find_last_of("\\/");
        e.native = a.wine && !a.mac && s2 != std::string::npos &&
                   file_exists(join(join(ex.substr(0, s2), "native"), "cogbox-native.sh"));
    }
    e.steam_deck = a.proton.steamDeck;   // proton049
    e.low_port_start = a.proton.lowPortStart;   // 0.6.2 R4
    e.deck_lcd = a.proton.deckLcd;
    // GitHub #350: Judgment's keys saved before 0.6.4 hold the old layout (Y = Q, D-pad up = 3), which now meets the new
    // defaults (D-pad up = Q, Y = 3) - Q or 3 would press two buttons. Once: a Y / D-pad up pair that is the old layout
    // (each either saved as it was or not saved) is moved to the new one; anything the player chose is left alone.
    if (g == G_JUDGMENT && a.ini.get("Notices", "JudgmentKeys064") != "1") {
        const std::string y = key_get(a, g, "keybind_y"), up = key_get(a, g, "keybind_dpad_up");
        if ((y == "Q" || y.empty()) && (up == "3" || up.empty()) && !(y.empty() && up.empty())) {
            a.ini.set(keys_section_name(g), "keybind_y", "3");
            a.ini.set(keys_section_name(g), "keybind_dpad_up", "Q");
        }
        a.ini.set("Notices", "JudgmentKeys064", "1");
        a.ini.save();
    }
    // Review r1952: 0.6.4's new defaults (Gears 1-3: 4 = grenade, 3 = pistol; Judgment: Y = 3, D-pad up = Q) must never land
    // on a key the player already gave another action (a row the key was taken from is saved as "None"). Once per game: a
    // row with no saved key whose default key is one of the player's saved keys gets "None" saved (as the Controls page
    // does when a key moves).
    {
        const std::string flag = std::string("KeyDefaults064_") + game_def(g).key;
        if (a.ini.get("Notices", flag) != "1") {
            const auto &acts = gs::key_actions((gs::Game)g);
            auto split = [](const std::string &v) { std::vector<std::string> out; size_t at = 0;
                while (at <= v.size()) { size_t c = v.find(',', at); std::string k = v.substr(at, c == std::string::npos ? std::string::npos : c - at);
                    while (!k.empty() && k.front() == ' ') k.erase(0, 1); while (!k.empty() && k.back() == ' ') k.pop_back();
                    if (!k.empty()) out.push_back(k); if (c == std::string::npos) break; at = c + 1; } return out; };
            std::vector<std::string> used;   // keys the player saved, any row
            for (const gs::KeyAction &k : acts) { const std::string v = key_get(a, g, k.cvar); if (!v.empty()) for (const std::string &x : split(v)) used.push_back(x); }
            for (const gs::KeyAction &k : acts) {
                if (!key_get(a, g, k.cvar).empty()) continue;
                std::string keep; bool dropped = false;   // (a two-key default keeps the key that is still free)
                for (const std::string &x : split(k.def)) {
                    bool clash = false;
                    for (const std::string &u : used) if (x != "None" && SDL_strcasecmp(u.c_str(), x.c_str()) == 0) clash = true;
                    if (clash) dropped = true; else keep += (keep.empty() ? "" : ",") + x;
                }
                if (dropped) a.ini.set(keys_section_name(g), k.cvar, keep.empty() ? std::string("None") : keep);
            }
            a.ini.set("Notices", flag, "1");
            a.ini.save();
        }
    }
    e.keys.clear();    // 0.2.0: the player's own keyboard keys (Controls tab); GitHub #154: this game's own
    for (const gs::KeyAction &k : gs::key_actions((gs::Game)g)) {
        std::string v = key_get(a, g, k.cvar);
        if (!v.empty()) e.keys[k.cvar] = v;
    }
    e.gamertag = a.ini.get(profile_section(), "Gamertag");   // 0.5.0: the current profile's name
    for (int k = 0; k < 3; k++) e.gamertags[k] = a.ini.get("Profile", "Gamertag" + std::to_string(k + 2));   // 0.4.9
    e.pad_remap = a.ini.get("Pad", "Remap");   // GitHub #97 (SDK patch 55)   // GitHub #119 (SDK patch 54)
    e.extra_args_lines.clear();
    std::string extra;
    if (read_file(join(exe_dir(), "extra-args.txt"), extra, 1 << 20)) {
        size_t at = 0;
        while (at < extra.size()) {
            size_t nl = extra.find('\n', at);
            std::string l = extra.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
            if (!l.empty() && l.back() == '\r') l.pop_back();
            e.extra_args_lines.push_back(l);
            if (nl == std::string::npos) break;
            at = nl + 1;
        }
    }
    // what the exe Play would start can do
    gs::Version ver = gs::effective_version((gs::Game)g, a.cur[g], e);
    std::string exe = gs::exe_for_update((gs::Game)g, ver, e) ? st.portExeTu : st.portExeDisc;
    if (exe.empty()) exe = st.portExeDisc.empty() ? st.portExeTu : st.portExeDisc;
    st.useUpdate = !st.portExeTu.empty() && exe == st.portExeTu && !st.updateDir.empty();
    if (game_update_required(g)) st.useUpdate = !st.updateDir.empty() && (!game_def(g).updateNeeded || !st.portExeTu.empty());   // title updates required
    // 0.5.0 (Play took 2+ minutes in Gears 2 / 3 / Judgment): writing the in-game menu file asks these ~10,000-12,000
    // times (live_lines runs build_args for every value of every live option). Each answer is now worked out once per
    // env (the files are checked when the env is built) and then read from memory - no file-system call per question.
    auto memo = [](std::string path) {
        auto m = std::make_shared<std::unordered_map<std::string, bool>>();
        return [path, m](const std::string &s) {
            if (path.empty()) return false;
            auto it = m->find(s);
            if (it != m->end()) return it->second;
            return (*m)[s] = file_has(path, s);
        };
    };
    e.cap.exe_has = memo(exe);
    e.cap.runtime_has = memo(runtime_dll(exe));
    // beside the exe, or in the release's shared folder (<COGBox>\shared), which play.cpp puts on the game's PATH: the
    // FSR / frame generation DLLs live there in the release zip
    e.cap.file_next_to_exe = [exe, m = std::make_shared<std::unordered_map<std::string, bool>>()](const std::string &name) {
        if (exe.empty()) return false;
        auto it = m->find(name);
        if (it != m->end()) return it->second;
        bool r = file_exists(join(exe.substr(0, exe.find_last_of("\\/")), name));
        if (!r) { std::string shared = join(exe_dir(), "shared"); r = dir_exists(shared) && file_exists(join(shared, name)); }
        return (*m)[name] = r;
    };
    e.cap.file_product_has = [exe](const std::string &name, const std::string &text) {
        if (exe.empty()) return false;
        std::string beside = join(exe.substr(0, exe.find_last_of("\\/")), name);
        if (file_exists(beside) && file_product_has(beside, text)) return true;
        std::string shared = join(join(exe_dir(), "shared"), name);
        return file_exists(shared) && file_product_has(shared, text);
    };
}

bool settings_save(App &a, int prefer)
{
    // 0.6.3 (reviews r49 / r50): the values all games share - each unsaved page's edits go to every page first (on the same
    // option the page being saved wins), so they show everywhere and committing one page can't put another's back
    {
        static_assert(G_COUNT == gs::kGameCount, "one page per game");
        bool changed[G_COUNT] = {};
        gs::sync_shared(a.store, a.env, a.cur, a.dirty, prefer >= 0 ? prefer : a.page, changed);
        for (int g = 0; g < G_COUNT; g++) if (changed[g]) env_refresh(a, g);   // (Monitor is Shared)
    }
    bool was[G_COUNT] = {};
    for (int g = 0; g < G_COUNT; g++)
        if (a.dirty[g]) { a.store.commit((gs::Game)g, a.cur[g], a.env[g]); a.dirty[g] = false; was[g] = true; }
    a.store.last_game = a.page;
    bool ok = write_file(join(exe_dir(), "settings.ini"), a.store.save_ini());
    // 0.6.6 (review #20): a failed write leaves the pages unsaved, so the next save (and the one on exit) tries again
    if (!ok) for (int g = 0; g < G_COUNT; g++) if (was[g]) a.dirty[g] = true;
    if (!ok) set_message(a, "The settings couldn't be saved - is the COGBox folder read-only?", true);
    if (ok) a.saves++;   // 0.6.3 r48: the controller layout's Undo lasts until a save (0.7.2: a failed one keeps it)
    return ok;
}

// ---- rows ------------------------------------------------------------------------------------------------------------
static float g_labelW, g_ctrlW, g_rowX1;
// GitHub #123: g_rowX1 is a screen x, but PushTextWrapPos takes a window-local x (Dear ImGui adds the window's
// position), so the rows' descriptions wrapped that far past the right edge and were cut off. This converts it.
static float row_wrap_x() { return g_rowX1 - ImGui::GetWindowPos().x + ImGui::GetScrollX(); }
static const float k_rowText = 1.1f;    // the rows' text, bigger than the body font (Shagg 21:44: hard to read)

// 0.6.5 (Shagg, the two-column tabs): a label longer than the room before its control (g_labelW) wraps onto more
// lines there - never under the control - and the control sits in the middle of those lines.
static float g_labelBottom;   // the last row label's bottom (screen y): a row's hover area reaches it (option_row)
static void row_label(const char *label, const std::string &desc, bool enabled)
{
    label = tr(label);   // 0.2.0
    const float y0 = ImGui::GetCursorPosY();
    ImGui::AlignTextToFramePadding();
    const float room = g_labelW - S(12);
    const bool wrap = room > S(80);   // a very narrow window: one line as before, not one word per line
    if (wrap) ImGui::PushTextWrapPos(room);
    ImGui::PushStyleColor(ImGuiCol_Text, enabled ? col::text : col::faint);
    ImGui::TextUnformatted(label);
    ImGui::PopStyleColor();
    if (wrap) ImGui::PopTextWrapPos();
    if (!desc.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", desc.c_str());
    g_labelBottom = ImGui::GetItemRectMax().y;
    const float h = ImGui::GetItemRectSize().y, frame = ImGui::GetFrameHeight();
    ImGui::SameLine(g_labelW);
    // more than one line: the control in the middle of them (the text starts FramePadding.y down, as a control's does)
    if (h > frame + 1.0f) ImGui::SetCursorPosY(y0 + ImGui::GetStyle().FramePadding.y + (h - frame) * 0.5f);
}

// ---- 0.4.6 (Shagg 5 Nov 18:07: "the whole launcher aesthetically streamlined and simple") - one visual system for
// every tab: a section is a gap and one heading style; explanations are hover tooltips (ui_tip), never paragraphs;
// buttons share one height (and a minimum width, so a row of them lines up).
void ui_note(const std::string &text_en, ImVec4 c = col::dim);
static int g_sections;   // sections drawn so far in this tab (no gap above the first)

void ui_tip(const std::string &text_en)   // (also achievements_tab.cpp) a hover / controller-focus tooltip for the last item
{
    if (text_en.empty() || !ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) return;
    ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(S(460), FLT_MAX));
    ImGui::BeginTooltip();
    ImGui::PushTextWrapPos(S(440));
    ImGui::TextUnformatted(tr(text_en).c_str());
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
}

static void ui_gap() { ImGui::Dummy(ImVec2(0, S(10))); }

void ui_section(const char *title_en)   // (also achievements_tab.cpp)
{
    if (g_sections++) ui_gap();
    th_heading(title_en, g_rowX1);
    ImGui::Dummy(ImVec2(0, S(2)));
}

// 0.6.5 (Shagg: the bigger window): a tab's sections in two columns side by side when the page is wide enough, else in
// one. body(0) draws the left column's sections, body(1) the right's; body(-1) all of them (the one-column case). Each
// column is its own child window, so a row's label / SameLine(g_labelW) / control works in it as in the page.
// GitHub #443: the room a vertical scrollbar takes when the rows window has none now - kept free all the same, so the
// columns and right-hand buttons stay put between a tab that scrolls and one that doesn't (they moved by ~12 px)
static float scrollbar_room()
{
    const ImGuiWindow *w = ImGui::GetCurrentWindow();
    return w->ScrollbarY || (w->Flags & ImGuiWindowFlags_NoScrollbar) ? 0.0f : ImGui::GetStyle().ScrollbarSize;
}

void ui_columns(const std::function<void(int)> &body)   // (also achievements_tab.cpp, social_tab.cpp)
{
    const float avail = ImGui::GetContentRegionAvail().x - scrollbar_room() - S(16), gap = S(40);
    if (avail < S(1060)) { body(-1); return; }
    const float colW = std::floor((avail - gap) * 0.5f);
    const float keepLabel = g_labelW, keepX1 = g_rowX1;
    const int keepSections = g_sections;
    float bottom = ImGui::GetCursorScreenPos().y;
    // each pair of columns on a page its own child windows: the same names twice in one window would be the same
    // windows, so a second block (the Achievements tab's Sort / Show) would be drawn into the first (its popup settings)
    static int frame = -1, block = 0;
    if (frame != ImGui::GetFrameCount()) { frame = ImGui::GetFrameCount(); block = 0; }
    ImGui::PushID(block++);
    for (int side = 0; side < 2; side++) {
        if (side) ImGui::SameLine(0, gap);
        ImGui::BeginChild(side ? "##colR" : "##colL", ImVec2(colW, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_NavFlattened,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        g_labelW = std::max(S(160), colW - g_ctrlW - S(4));
        g_rowX1 = ImGui::GetCursorScreenPos().x + colW - S(4);
        g_sections = keepSections;
        body(side);
        ImGui::Dummy(ImVec2(0, S(3)));   // room under the last row: a child sized to its content clips that row's border
        ImGui::EndChild();
        bottom = std::max(bottom, ImGui::GetItemRectMax().y);
    }
    ImGui::PopID();
    g_labelW = keepLabel; g_rowX1 = keepX1;
    g_sections = keepSections + 1;
    ImGui::SetCursorScreenPos(ImVec2(ImGui::GetWindowPos().x + ImGui::GetStyle().WindowPadding.x - ImGui::GetScrollX(), bottom));
    ImGui::Dummy(ImVec2(0, 0));
}
float ui_label_w() { return g_labelW; }   // (achievements_tab.cpp / social_tab.cpp, inside a column)
float ui_row_x1() { return g_rowX1; }
// The FABRICATOR screen (fabricator_ui.cpp): its rows child gets the metrics page_draw gives a page's rows, so
// ui_section / ui_note / ui_columns work there as on a page
void ui_rows_begin()
{
    g_ctrlW = T(270);   // 0.6.5 (Shagg): 10% narrower than the first two-column build
    g_labelW = std::min(S(500), ImGui::GetContentRegionAvail().x - scrollbar_room() - g_ctrlW - S(40));
    g_rowX1 = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x - scrollbar_room() - S(16);   // GitHub #443
    g_sections = 0;
}

// 0.6.5: after a SameLine, the next item (w wide) goes to the next line when the window has no room left for it.
static void wrap_if_no_room(float w)
{
    const float x = ImGui::GetCursorPosX();
    if (x > ImGui::GetCursorStartPos().x + 1.0f && x + w > row_wrap_x()) ImGui::NewLine();   // not at the start of a line
}

static bool small_button(const char *label_en)
{
    const char *label = tr(label_en);
    const float w = std::max(T(90), F_BODY->CalcTextSizeA(FS(F_BODY), FLT_MAX, 0, label).x + S(28));
    wrap_if_no_room(w);   // 0.6.5: a row of buttons wraps in a column instead of running past its edge
    return th_button(label, ImVec2(w, T(26)), true, F_BODY);
}

// one short line of feedback or status, small and dim (instead of a paragraph)
static void ui_note_shown(const std::string &text, ImVec4 c);
void ui_note(const std::string &text_en, ImVec4 c)   // (also achievements_tab.cpp)
{
    ui_note_shown(tr(text_en), c);
}
// ui_note for a text already in the player's language (put together from translated pieces)
static void ui_note_shown(const std::string &text, ImVec4 c)
{
    ImGui::PushFont(F_SMALL, FS(F_SMALL) * k_rowText);
    ImGui::PushStyleColor(ImGuiCol_Text, c);
    ImGui::PushTextWrapPos(row_wrap_x());
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

std::vector<std::string> monitor_choices()
{
    std::vector<std::string> v = { "Default (main screen)" };
    int n = 0;
    SDL_DisplayID *ids = SDL_GetDisplays(&n);
    for (int i = 0; ids && i < n; i++) {
        const SDL_DisplayMode *m = SDL_GetDesktopDisplayMode(ids[i]);
        v.push_back(gs::monitor_label(i + 1, m ? m->w : 0, m ? m->h : 0, ids[i] == SDL_GetPrimaryDisplay()));
    }
    if (ids) SDL_free(ids);
    return v;
}

// One option: its label, its control, its description (the reason first when greyed).
// ---- 0.2.0: keyboard keys (Controls tab) -----------------------------------------------------------------------------
// The SDK's key names (rexglue ui/keybinds.cpp) for the keys Dear ImGui reports.
static const char *sdk_key_name(ImGuiKey k)
{
    static char one[2];
    if (k >= ImGuiKey_A && k <= ImGuiKey_Z) { one[0] = char('A' + (k - ImGuiKey_A)); one[1] = 0; return one; }
    if (k >= ImGuiKey_0 && k <= ImGuiKey_9) { one[0] = char('0' + (k - ImGuiKey_0)); one[1] = 0; return one; }
    static char fk[8];
    if (k >= ImGuiKey_F1 && k <= ImGuiKey_F24) { snprintf(fk, sizeof fk, "F%d", 1 + (k - ImGuiKey_F1)); return fk; }
    static char np[10];
    if (k >= ImGuiKey_Keypad0 && k <= ImGuiKey_Keypad9) { snprintf(np, sizeof np, "Numpad%d", k - ImGuiKey_Keypad0); return np; }
    switch (k) {
    case ImGuiKey_Space: return "Space"; case ImGuiKey_Enter: return "Return"; case ImGuiKey_KeypadEnter: return "NumpadEnter";
    case ImGuiKey_Tab: return "Tab"; case ImGuiKey_Backspace: return "Backspace"; case ImGuiKey_Delete: return "Delete";
    case ImGuiKey_Insert: return "Insert"; case ImGuiKey_Home: return "Home"; case ImGuiKey_End: return "End";
    case ImGuiKey_PageUp: return "PageUp"; case ImGuiKey_PageDown: return "PageDown";
    case ImGuiKey_LeftArrow: return "Left"; case ImGuiKey_RightArrow: return "Right"; case ImGuiKey_UpArrow: return "Up"; case ImGuiKey_DownArrow: return "Down";
    case ImGuiKey_LeftShift: case ImGuiKey_RightShift: return "Shift";
    case ImGuiKey_LeftCtrl: case ImGuiKey_RightCtrl: return "Control";
    case ImGuiKey_LeftAlt: case ImGuiKey_RightAlt: return "Alt";
    case ImGuiKey_Apostrophe: return "Quote"; case ImGuiKey_Comma: return "Comma"; case ImGuiKey_Minus: return "Minus";
    case ImGuiKey_Period: return "Period"; case ImGuiKey_Slash: return "Slash"; case ImGuiKey_Semicolon: return "Semicolon";
    case ImGuiKey_Equal: return "Plus"; case ImGuiKey_LeftBracket: return "LBracket"; case ImGuiKey_Backslash: return "Backslash";
    case ImGuiKey_RightBracket: return "RBracket"; case ImGuiKey_GraveAccent: return "Backtick"; case ImGuiKey_CapsLock: return "CapsLock";
    case ImGuiKey_KeypadAdd: return "NumpadPlus"; case ImGuiKey_KeypadSubtract: return "NumpadMinus";
    case ImGuiKey_KeypadMultiply: return "NumpadStar"; case ImGuiKey_KeypadDivide: return "NumpadSlash";
    default: return nullptr;
    }
}

// The game's keyboard driver (rexglue ui/sdl_virtual_key.cpp) identifies keys by SDL scancode, i.e. by their position on
// a US layout, while Dear ImGui names them by the character they type (SDL keycode). On AZERTY / QWERTZ / other layouts
// those differ (AZERTY "A" is the US "Q" position, QWERTZ Y/Z swap, AZERTY ";" sits at the US "," position), so the
// pressed key is named here from its scancode, the same way the driver will see it.
int g_lastKeyScancode = 0;
static const char *sdk_scancode_name(int sc)
{
    static char one[2];
    if (sc >= SDL_SCANCODE_A && sc <= SDL_SCANCODE_Z) { one[0] = char('A' + (sc - SDL_SCANCODE_A)); one[1] = 0; return one; }
    if (sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_9) { one[0] = char('1' + (sc - SDL_SCANCODE_1)); one[1] = 0; return one; }
    switch (sc) {
    case SDL_SCANCODE_0: return "0";
    case SDL_SCANCODE_SEMICOLON: return "Semicolon"; case SDL_SCANCODE_EQUALS: return "Plus"; case SDL_SCANCODE_COMMA: return "Comma";
    case SDL_SCANCODE_MINUS: return "Minus"; case SDL_SCANCODE_PERIOD: return "Period"; case SDL_SCANCODE_SLASH: return "Slash";
    case SDL_SCANCODE_GRAVE: return "Backtick"; case SDL_SCANCODE_LEFTBRACKET: return "LBracket"; case SDL_SCANCODE_BACKSLASH: return "Backslash";
    case SDL_SCANCODE_RIGHTBRACKET: return "RBracket"; case SDL_SCANCODE_APOSTROPHE: return "Quote";
    default: return nullptr;   // everything else: ImGui's name already matches the driver's
    }
}

static std::string key_shown(const std::string &v)   // "MMB,Z" -> "Middle mouse / Z"
{
    std::string out, tok;
    auto add = [&](std::string t) {
        if (t == "LMB") t = "Left mouse"; else if (t == "RMB") t = "Right mouse"; else if (t == "MMB") t = "Middle mouse";
        else if (t == "MB4") t = "Mouse button 4"; else if (t == "MB5") t = "Mouse button 5";   // GitHub #208 (SDK patch 65)
        else if (t == "WheelUp") t = "Mouse wheel up"; else if (t == "WheelDown") t = "Mouse wheel down";   // SDK patch 143
        else if (t == "Return") t = "Enter";
        if (!t.empty()) out += (out.empty() ? "" : " / ") + t;
    };
    for (char c : v) { if (c == ',') { add(tok); tok.clear(); } else tok += c; }
    add(tok);
    return out;
}

// 0.7.1 (Shagg 30 Nov 09:33): Prepare all shaders builds the pipelines THIS player's own play has recorded
// (<shadercache>\pipelines.list) - --gow2_renderer_prepare_only (patch 0061): build them all on every worker, save the
// pipeline library, exit. No recipe packs. Its <shadercache>\prepare-progress.txt ("<done> <total> <state> <seconds>")
// drives the bar here. The game also creates these at every start, so this is for after a graphics driver update or for
// waiting in the launcher instead of at the game's start.

// 0.4.9: Custom DLSS file (dlss_custom.h) - advanced, at the player's own risk; COGBox only checks and copies the file
static void dlss_file_section(App &a, int g)
{
    if (a.env[g].wine) return;   // DLSS is DirectX 12 on Windows only
    const std::string exe = a.st[g].exe();
    if (exe.empty()) return;
    const cogbox::DlssState st = cogbox::dlss_state(exe);
    if (!st.present && st.backupVersion.empty()) return;   // a build without DLSS
    ui_section("DLSS FILE (ADVANCED)");
    std::string line = !st.present ? "No DLSS file beside the game."
                       : st.custom ? "In use: your own DLSS file " + st.version + " (COGBox's " + st.backupVersion + " is backed up)."
                                   : "In use: COGBox's DLSS file " + st.version + ".";
    ui_note(line, st.custom ? col::amber : col::dim);
    const bool busy = a.run.proc && a.run.game == g;
    if (small_button("Custom DLSS file...")) {
        if (busy) set_message(a, "Close the game first.", true);
        else {
            std::string p = pick_file(L"Choose an official NVIDIA nvngx_dlss.dll", L"NVIDIA DLSS (nvngx_dlss.dll)\0nvngx_dlss*.dll\0DLL files\0*.dll\0");
            if (!p.empty()) {
                const cogbox::DlssFileInfo fi = cogbox::dlss_check_file(p);
                if (!fi.ok) set_message(a, "Not used: " + fi.why + ".", true);
                else
                    ask(a, "dlsscustom", g, "Use your own DLSS file?",
                        "NVIDIA DLSS " + fi.version + ", signed by NVIDIA.\n\nAdvanced, at your own risk: COGBox is tested with its own "
                        "DLSS file (" + (st.custom ? st.backupVersion : st.version) + "). Another version can look different, run "
                        "slower or not start DLSS - then the game uses no upscaler. COGBox's file is backed up (not deleted) "
                        "and \"Restore COGBox's DLSS\" puts it back.",
                        { "Use it", "Cancel" }, p);
            }
        }
    }
    if (!st.backupVersion.empty()) {
        ImGui::SameLine();
        if (small_button("Restore COGBox's DLSS")) {
            std::string msg;
            if (busy) set_message(a, "Close the game first.", true);
            else { const bool ok = cogbox::dlss_restore(exe, msg); set_message(a, msg, !ok); }
        }
    }
    ui_note("For the \"DLSS\" anti-aliasing (Super Resolution) of this game only. Use an official NVIDIA file - from NVIDIA's "
            "DLSS SDK release or a game you own. COGBox checks NVIDIA's signature and copies it; nothing is downloaded.");
}

void dlss_custom_answer(App &a, int g, const std::string &path)
{
    if (g < 0 || g >= G_COUNT) return;
    std::string msg;
    const bool ok = cogbox::dlss_install_custom(a.st[g].exe(), path, msg);
    set_message(a, msg, !ok);
}

static void prepare_section(App &a, int g)
{
    const bool exeCan = a.env[g].cap.exe_has && a.env[g].cap.exe_has("gow2_renderer_prepare_only");
    // (review) only a cache of this shader-cache version counts: right after the update the old pipelines.list is still
    // there until the game's first start wipes it
    std::string cv;
    read_file(join(game_shader_dir(g), "cache-version.txt"), cv, 256);
    while (!cv.empty() && (cv.back() == '\n' || cv.back() == '\r' || cv.back() == ' ')) cv.pop_back();
    const bool played = cv == "COGBox shader cache 1 (0.7.1)" && file_exists(join(game_shader_dir(g), "pipelines.list"));
    const bool supported = exeCan && played;
    ui_section("PREPARE ALL SHADERS");
    static const char *k_prepTip = "Builds every shader your own play of this game has saved so far, once, so the graphics "
             "driver keeps them. The game also does this by itself each time it starts, so you only need it after a graphics "
             "driver update, or if you would rather wait here than at the game's start. "
             "The game window opens while it works, then closes by itself.";
    const bool mine = a.run.proc && a.run.prepare && a.run.game == g;
    if (mine) {
        std::string prog;
        uint64_t done = 0, total = 0, secs = 0;
        char state[32] = {};
        if (read_file(join(game_shader_dir(g), "prepare-progress.txt"), prog, 4096))
            sscanf(prog.c_str(), "%llu %llu %31s %llu", (unsigned long long *)&done, (unsigned long long *)&total, state, (unsigned long long *)&secs);
        const float f = total ? std::min(1.0f, float(double(done) / double(total))) : 0.0f;
        const std::string what = tr(!strcmp(state, "reading") ? "reading the game's packages and building"
                                    : !strcmp(state, "saving") ? "saving"
                                    : (!strcmp(state, "done") || !strcmp(state, "deferred") || !strcmp(state, "partial")) ? "done" : "building");   // GitHub #499 (PR #503)
        char line[200];
        snprintf(line, sizeof line, "%s - %llu of %llu (%d%%), %llu min %02llu s", what.c_str(), (unsigned long long)done,
                 (unsigned long long)total, int(f * 100.0f), (unsigned long long)(secs / 60), (unsigned long long)(secs % 60));
        ImGui::ProgressBar(f, ImVec2(g_rowX1 - ImGui::GetCursorScreenPos().x, T(26)), total ? line : tr("starting the game..."));
        ImGui::Dummy(ImVec2(0, S(4)));
        if (small_button("Stop preparing")) TerminateProcess(a.run.proc, 0xC0B05709);   // job 666: stopped on purpose (play_poll)
    } else {
        const bool ok = supported && a.st[g].ready == R_READY && !a.run.proc && a.job.state.load() != 1;
        if (!ok) ImGui::BeginDisabled();
        if (small_button("Prepare all shaders now")) {
            settings_save(a);
            a.prepThenPlay[g] = false;   // (review r91897: a manual run never starts the game afterwards)
            play_start(a, g, true);
        }
        if (!ok) ImGui::EndDisabled();
        ui_tip(supported ? k_prepTip : !exeCan ? "Needs this game's next build."
                                               : "Nothing to prepare yet - play this game first; its shaders are saved as you play.");
    }
}

static void keys_section(App &a, int g)
{
    static int capture = -1, captureFrame = 0;
    static bool captureAdd = false;   // right-click: the key is added as a second key, not instead of the keys
    static std::string keyNote;   // what the last key press changed besides its own action
    static int keysGame = -1;     // review 1186: a key chosen for one game's row never lands on another game's
    if (keysGame != g) { keysGame = g; capture = -1; keyNote.clear(); }
    const auto &acts = gs::key_actions((gs::Game)g);
    ui_section("KEYBOARD KEYS");
    const std::string keysTip = tr(std::string("Used when Keyboard and mouse is on, in ") + game_def(g).shortName +
              " only - each game keeps its own keys. Choose an action, then press its new key or mouse button (Esc cancels).") +
              "\n\n" + tr("Click: set the key. Right-click: add a second key.");
    const std::string sec = keys_section_name(g);
    auto set_all = [&](const char *cvar, const std::string &v) {   // (this game's keys only, GitHub #154)
        a.ini.set(sec, cvar, v);
        a.ini.save();
        env_refresh(a, g);
    };
    // GitHub #281: the keys were shown (and could be changed) with Keyboard and mouse off - the player pressed the key the
    // list showed at the title screen and nothing happened. Say so above the list while it is off.
    if (!a.cur[g].b("Mnk"))
        ui_note("Keyboard and mouse is off - these keys do nothing in the game until it is turned on (Keyboard and mouse, "
                "above).", col::amber);
    if (!keyNote.empty()) ui_note(keyNote, col::amber);
    const bool capturing = capture >= 0;
    if (capturing) ImGui::BeginDisabled();   // while waiting for a key, Space / Enter mustn't press a button
    for (int i = 0; i < (int)acts.size(); i++) {
        const gs::KeyAction &k = acts[i];
        // review 0.4.5: the Walk key only with a runtime that has it (SDK patch 60) - binding it would take the key from
        // another action and send nothing
        if (!strcmp(k.cvar, "keybind_walk") && !(a.env[g].cap.runtime_has && a.env[g].cap.runtime_has("keybind_walk"))) continue;
        ImGui::PushID(k.cvar);
        std::string label = std::string(pad_name(a, k.pad)) + "  -  " + k.what;
        row_label(label.c_str(), "", true);
        std::string cur = key_get(a, g, k.cvar);
        if (cur.empty()) cur = k.def;
        std::string shown = capture == i ? std::string("Press a key...") : key_shown(cur);
        if (th_button((shown + "##k").c_str(), ImVec2(g_ctrlW, T(26)), true, F_BODY, capture == i)) { capture = i; captureAdd = false; captureFrame = ImGui::GetFrameCount(); }
        // Two keys per action: right-click adds one beside the current key (the SDK takes a comma list, "MMB,Z").
        if (!capturing && ImGui::IsItemClicked(ImGuiMouseButton_Right)) { capture = i; captureAdd = true; captureFrame = ImGui::GetFrameCount(); }
        if (!capturing) ui_tip(keysTip);
        ImGui::PopID();
    }
    if (capturing) ImGui::EndDisabled();
    ImGui::Dummy(ImVec2(0, S(4)));
    if (small_button("Reset keys to the Gears layout")) {
        for (const gs::KeyAction &k : acts) a.ini.set(sec, k.cvar, k.def);   // the layout itself, not the shared [Keys]
        set_all(acts[0].cvar, acts[0].def);
        capture = -1;
    }
    // Shagg 24 Nov: "Bind all games". Keys are copied by ACTION, not by controller button: Judgment's buttons differ (its
    // Coalesced_INT.bin, job 1921: Y = switch weapon, LB = grenades, D-pad up = point of interest, D-pad down = tactical
    // display; Gears 1-3: D-pad up = grenades, D-pad down = pistol, Y = point of interest, LB = tactical display). An
    // action another game doesn't have (Pistol, Switch weapon) keeps that game's own key; a key the copy would give two
    // actions in that game is taken from the action that didn't get it from here.
    ImGui::SameLine();
    if (small_button("Use these keys in all games")) {
        std::vector<std::string> kept;
        for (int o = 0; o < G_COUNT; o++) {
            if (o == g) continue;
            const auto &oacts = gs::key_actions((gs::Game)o);
            const std::string osec = keys_section_name(o);
            std::vector<std::string> copied;   // the keys given to this game's actions
            for (const gs::KeyAction &ok : oacts) {
                for (const gs::KeyAction &k : acts) {
                    if (strcmp(k.what, ok.what)) continue;
                    std::string v = key_get(a, g, k.cvar);
                    if (v.empty()) v = k.def;
                    a.ini.set(osec, ok.cvar, v);
                    copied.push_back(v);
                }
            }
            for (const gs::KeyAction &ok : oacts) {   // that game's own actions: drop keys the copy now uses
                bool here = false;
                for (const gs::KeyAction &k : acts) if (!strcmp(k.what, ok.what)) here = true;
                if (here) continue;
                std::string cur = key_get(a, o, ok.cvar);
                if (cur.empty()) cur = ok.def;
                std::string out;
                for (size_t p0 = 0; p0 <= cur.size();) {
                    size_t p1 = cur.find(',', p0);
                    if (p1 == std::string::npos) p1 = cur.size();
                    const std::string tok = cur.substr(p0, p1 - p0);
                    p0 = p1 + 1;
                    bool clash = false;
                    for (const std::string &c : copied)
                        for (size_t q0 = 0; q0 <= c.size();) {
                            size_t q1 = c.find(',', q0);
                            if (q1 == std::string::npos) q1 = c.size();
                            if (tok != "None" && SDL_strcasecmp(c.substr(q0, q1 - q0).c_str(), tok.c_str()) == 0) clash = true;
                            q0 = q1 + 1;
                        }
                    if (!tok.empty() && !clash) out += (out.empty() ? "" : ",") + tok;
                }
                a.ini.set(osec, ok.cvar, out.empty() ? std::string("None") : out);
                kept.push_back(std::string(game_def(o).shortName) + ": " + tr(ok.what));
            }
        }
        a.ini.save();
        for (int o = 0; o < G_COUNT; o++) env_refresh(a, o);
        keyNote = tr("Copied to the other games by action.");
        if (!kept.empty()) {
            keyNote += std::string(" ") + tr("Not in this game, so each kept its own key:");
            for (size_t i = 0; i < kept.size(); i++) keyNote += (i ? ", " : " ") + kept[i];
        }
        capture = -1;
    }
    ui_tip("Gives Gears of War 1, 2, 3 and Judgment these keys, matched by what the action does (Judgment's buttons are laid "
           "out differently, so its grenade, weapon switch and point of interest are matched by action, not by button).");
    // the press that sets the key: a frame after the click that chose the row, so that click isn't taken as the key
    if (capture >= 0 && ImGui::GetFrameCount() > captureFrame + 1) {
        const char *name = nullptr;
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) {
            // r48: Esc only cancels - the bar's LIBRARY (Esc) later this frame doesn't see it
            if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::SetKeyOwner(ImGuiKey_Escape, ImGui::GetID("##keycap"), ImGuiInputFlags_LockThisFrame);
            capture = -1;
            return;
        }
        if (ImGui::IsMouseClicked(0)) name = "LMB";
        else if (ImGui::IsMouseClicked(1)) name = "RMB";
        else if (ImGui::IsMouseClicked(2)) name = "MMB";
        else if (ImGui::IsMouseClicked(3) || ImGui::IsMouseClicked(4)) {   // GitHub #208: the side buttons, SDK patch 65
            if (a.env[g].cap.runtime_has && a.env[g].cap.runtime_has("mouse side buttons bindable (MB4")) name = ImGui::IsMouseClicked(3) ? "MB4" : "MB5";
            else { keyNote = "Mouse buttons 4 and 5 need the next COGBox runtime - choose another key."; capture = -1; return; }
        }
        else if (ImGui::GetIO().MouseWheel != 0.0f) {   // SDK patch 143: one notch of the wheel
            if (a.env[g].cap.runtime_has && a.env[g].cap.runtime_has("mnk_wheel_weapon_cycle")) name = ImGui::GetIO().MouseWheel > 0.0f ? "WheelUp" : "WheelDown";
            else { keyNote = "The mouse wheel needs the next COGBox runtime - choose another key."; capture = -1; return; }
        }
        for (int k = ImGuiKey_NamedKey_BEGIN; !name && k < ImGuiKey_NamedKey_END; k++)
            if (ImGui::IsKeyPressed((ImGuiKey)k, false)) name = sdk_key_name((ImGuiKey)k);
        if (name && strcmp(name, "LMB") && strcmp(name, "RMB") && strcmp(name, "MMB") && strcmp(name, "MB4") && strcmp(name, "MB5") &&
            strcmp(name, "WheelUp") && strcmp(name, "WheelDown"))
            if (const char *pos = sdk_scancode_name(g_lastKeyScancode)) name = pos;   // by position, as the driver sees it
        if (name) {
            // Players reported mixed-up binds: one key bound to two actions pressed both. A key now belongs to one action:
            // taken from any other action that had it (an action left with no key says so). WASD and the arrows move and
            // can't be bound to an action.
            const std::string nm = name;
            keyNote.clear();
            for (const char *mv : { "W", "A", "S", "D", "Up", "Down", "Left", "Right" })
                if (nm == mv) { keyNote = nm + " moves (W A S D and the arrow keys) - choose another key."; capture = -1; return; }
            if (nm == "Backslash") { keyNote = "\\ takes a screenshot in every game - choose another key."; capture = -1; return; }
            for (int j = 0; j < (int)acts.size(); j++) {
                if (j == capture) continue;
                std::string cur = key_get(a, g, acts[j].cvar);
                if (cur.empty()) cur = acts[j].def;
                std::string kept, tok;
                bool removed = false;
                for (size_t p0 = 0; p0 <= cur.size();) {
                    size_t p1 = cur.find(',', p0);
                    if (p1 == std::string::npos) p1 = cur.size();
                    tok = cur.substr(p0, p1 - p0);
                    p0 = p1 + 1;
                    if (tok.empty()) continue;
                    if (tok == nm) { removed = true; continue; }
                    kept += (kept.empty() ? "" : ",") + tok;
                }
                if (!removed) continue;
                a.ini.set(sec, acts[j].cvar, kept.empty() ? std::string("None") : kept);
                keyNote += std::string(keyNote.empty() ? "" : " ") + key_shown(nm) + " was taken from \"" + acts[j].what + "\"" +
                           (kept.empty() ? " - that action has no key now." : ".");
            }
            std::string value = name;
            if (captureAdd) {   // keep the action's first key that isn't this one: at most two keys
                std::string cur = key_get(a, g, acts[capture].cvar);
                if (cur.empty()) cur = acts[capture].def;
                const std::string first = cur.substr(0, cur.find(','));
                if (!first.empty() && first != "None" && first != nm) value = first + "," + nm;
            }
            set_all(acts[capture].cvar, value);
            capture = -1;
        }
    }
}

// 0.6.3 (GitHub #316): the game window's own key - windowed <-> borderless full screen, in every game and whatever
// Keyboard and mouse says (it is the window's, not an action of the game). Shown here; changed with a
// --bind_cogbox_fullscreen=<key> line in extra-args.txt, like the game's other system keys.
static void window_key_section(App &a, int g)
{
    ui_section("GAME WINDOW");
    row_label("Windowed / full screen key", "", true);
    // "Alt+Return" -> "Alt + Enter", each part in the launcher's language (the key names the Keys list uses)
    std::string shown, tok;
    const std::string key = gs::window_key(a.env[g]);
    for (size_t i = 0; i <= key.size(); i++) {
        if (i < key.size() && key[i] != '+') { tok += key[i]; continue; }
        if (!tok.empty()) {
            // "Ctrl" is shown as the Keys list's "Control", the name the lang files translate (r40)
            shown += (shown.empty() ? "" : " + ") +
                     tr(tok == "None" ? std::string("Off") : tok == "Ctrl" || tok == "ctrl" ? std::string("Control") : key_shown(tok));
        }
        tok.clear();
    }
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(shown.c_str());
    ui_tip("Switches the game window between a window and full screen (borderless, or exclusive if you chose that) on the "
           "monitor it is on, and back to its window size and place. Works in the game window in all four games, with or "
           "without Keyboard and mouse. To use another key, add a line such as --bind_cogbox_fullscreen=F12 to "
           "extra-args.txt (a key name, with Alt+, Ctrl+ or Shift+ in front if you like; None turns the key off).");
}

// ---- 0.6.3: the Custom controller layout (Controller layout = Custom) --------------------------------------------------
// One layout for all four games, as the Controller layout choice itself (Shared): CogBox.ini [Pad] Remap=, the runtime's
// pad_remap text (gs::PadMap). Each row is one of the game's buttons; its box shows the controller button(s) that press
// it. With a controller connected the box waits for a press (SDL's gamepad events, main.cpp pad_press_event); without one
// it is a list. A controller button belongs to one game button: taking it leaves the old one to the button it replaced
// (a swap, gs::pad_assign), and the note under the list says what moved.
static void pad_remap_save(App &a, const std::string &spec)
{
    a.ini.set("Pad", "Remap", spec);
    a.ini.save();
    for (int k = 0; k < G_COUNT; k++) a.env[k].pad_remap = spec;   // (env_refresh reads the same line)
}

// A controller button's name: the pad's own (A / Cross, LB / L1 ... - pad_name), the stick clicks and D-pad translated
static std::string pad_button_name(const App &a, int i)
{
    const char *l = gs::pad_input_label(i);
    if (!l) return "?";
    if (i <= gs::PadRT || i == gs::PadBack || i == gs::PadStart) return pad_name(a, l);
    if (i == gs::PadLS || i == gs::PadRS) {   // r48: PlayStation names; GitHub #464: Steam Deck's too
        const char *k = i == gs::PadLS ? "LS" : "RS", *n = pad_name(a, k);
        if (strcmp(n, k)) return n;
    }
    return tr(l);
}

// "{1} now does the game's {2}." with the pieces put in after the translation (word order is the language's)
static std::string fill_in(std::string t, const std::vector<std::string> &v)
{
    for (size_t i = 0; i < v.size(); i++) {
        const std::string k = "{" + std::to_string(i + 1) + "}";
        for (size_t p = t.find(k); p != std::string::npos; p = t.find(k, p + v[i].size())) t.replace(p, k.size(), v[i]);
    }
    return t;
}

static void pad_layout_section(App &a, int g)
{
    const gs::Game G = (gs::Game)g;
    const gs::Option *o = gs::find_option(G, "PadLayout");
    if (!o || !gs::available(*o, G, gs::effective_version(G, a.cur[g], a.env[g]), a.cur[g], a.env[g]).ok) return;
    static int capture = -1, captureFrame = 0, padGame = -1, lastDrawn = -10;
    static unsigned captureSeq = 0, savesSeen = 0;
    static double captureAt = 0;
    static std::string note;   // what the last change moved besides its own button
    // r48: Customise can be undone - its Remap and layout choice from before - until the player leaves the Controls tab
    // (or this page) or saves
    static struct { bool on = false; std::string remap; int layout = 0; bool replaced = false; } undo;
    const int frame = ImGui::GetFrameCount();
    if (padGame != g || frame > lastDrawn + 1 || a.saves != savesSeen) {
        padGame = g; capture = -1; note.clear(); undo.on = false; savesSeen = a.saves;
    }
    lastDrawn = frame;
    // r48: the layout choice is saved together with Remap (no Custom-without-its-layout or the other way round)
    auto save_layout = [&](int l) {
        gs::set_value(G, a.cur[g], "PadLayout", l);
        a.dirty[g] = true;
        settings_save(a);
        savesSeen = a.saves;   // (our own save keeps the Undo)
    };
    auto end_capture = [&]() { capture = -1; a.padCaptureHold = true; a.padCaptureHoldAt = ImGui::GetTime(); };   // the launcher's pad stays off while held (main.cpp)
    const int layout = std::max(0, std::min(4, a.cur[g].has("PadLayout") ? a.cur[g].i("PadLayout") : (int)o->def));
    if (layout != 4) {   // a ready-made layout: Customise starts the Custom one from it
        capture = -1;
        undo.on = false;   // r49: a layout chosen in the list ends the Undo (it can't come back with Custom later)
        a.padCaptureActive = false;
        ImGui::Dummy(ImVec2(0, 0));
        ImGui::SameLine(g_labelW);
        if (small_button("Customise...")) {
            const std::string before = a.ini.get("Pad", "Remap"), start = gs::pad_layout_preset(layout);
            const gs::PadMap was = gs::parse_pad_remap(before);
            undo.on = true; undo.remap = before; undo.layout = layout;
            undo.replaced = !before.empty() && (!was.same_layout(gs::parse_pad_remap(start)) || !was.unknown.empty());
            pad_remap_save(a, start);
            save_layout(4);
            note.clear();
        }
        ui_tip("Choose the controller button for each of the game's buttons yourself, starting from the layout chosen above.");
        return;
    }
    gs::PadMap m = gs::parse_pad_remap(a.ini.get("Pad", "Remap"));
    auto apply = [&](const gs::PadMap &nm) { pad_remap_save(a, gs::format_pad_remap(nm)); };
    auto said = [&](int game, int pad, const gs::PadAssign &r) {
        std::string t = fill_in(tr("{1} now does the game's {2}."), { pad_button_name(a, pad), pad_button_name(a, game) });
        if (r.swapped >= 0)
            t += " " + fill_in(tr("{1} does the game's {2} instead."), { pad_button_name(a, r.swapped), pad_button_name(a, r.took_from) });
        else if (r.left_empty)
            t += " " + fill_in(tr("No button does the game's {1} now."), { pad_button_name(a, r.took_from) });
        return t;
    };
    const bool capturing = capture >= 0;
    if (undo.on) {
        if (undo.replaced) ui_note("Your earlier custom layout was replaced.", col::amber);
        if (capturing) ImGui::BeginDisabled();
        const bool back = small_button("Undo Customise");
        if (capturing) ImGui::EndDisabled();
        if (!capturing) ui_tip("Undoes every change since Customise: back to the layout chosen before it (and its CogBox.ini line).");
        if (back) {
            pad_remap_save(a, undo.remap);
            save_layout(undo.layout);
            undo.on = false; note.clear();
            return;
        }
    }
    if (!m.unknown.empty()) {   // a hand-written Remap= with parts the game ignores: kept, and said
        std::string list;
        for (const std::string &u : m.unknown) list += (list.empty() ? "" : ", ") + u;
        ui_note_shown(std::string(tr("In CogBox.ini but not understood by the game (kept, spaces and symbols removed):")) + " " + list, col::amber);
    }
    ui_note("Left: the game's buttons. Right: the controller button that does each one.");
    if (!note.empty()) ui_note_shown(note, col::amber);
    const bool pad = a.padConnected;
    const char *tip = pad ? "Choose one of the game's buttons, then press the controller button that should do it (Esc cancels). "
                            "A controller button does one thing: if it already did another, the two swap."
                          : "No controller connected - choose the controller button from the list. A controller button does "
                            "one thing: if it already did another, the two swap.";
    // while waiting, a press mustn't work the page - but the rows aren't dimmed (the waiting one is lit)
    ImGui::PushStyleVar(ImGuiStyleVar_DisabledAlpha, 1.0f);
    if (capturing) ImGui::BeginDisabled();
    auto choose_list = [&](int i, const char *id, const char *preview, ImGuiComboFlags flags) {
        if (!ImGui::BeginCombo(id, preview, flags)) return;
        for (int b = 0; b < gs::kPadInputs; b++) {
            ImGui::PushID(b);
            if (ImGui::Selectable(pad_button_name(a, b).c_str(), m.to[b] == i)) {
                const gs::PadAssign r = gs::pad_assign(m, i, b);
                if (r.changed) { note = said(i, b, r); apply(m); }
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    };
    for (int i = 0; i < gs::kPadInputs; i++) {
        ImGui::PushID(i);
        row_label(pad_button_name(a, i).c_str(), "", true);
        std::string shown;
        for (int b : gs::pad_sources(m, i)) shown += (shown.empty() ? "" : " / ") + pad_button_name(a, b);
        if (shown.empty()) shown = tr("Nothing");
        if (capture == i) shown = tr("Press a button...");
        if (pad) {   // press to set; the arrow beside it is the list, for the mouse
            const float arrow = ImGui::GetFrameHeight();
            if (th_button((shown + "##b").c_str(), ImVec2(g_ctrlW - arrow - S(4), T(26)), true, F_BODY, capture == i)) {
                capture = i;
                captureFrame = frame;
                captureSeq = a.padPressSeq;   // (the press that chose the row is already counted)
                captureAt = ImGui::GetTime();
                note.clear();
            }
            if (!capturing) ui_tip(tip);
            ImGui::SameLine(0, S(4));
            choose_list(i, "##l", "", ImGuiComboFlags_NoPreview);
            if (!capturing) ui_tip("Or choose it from the list.");
        } else {
            ImGui::SetNextItemWidth(g_ctrlW);
            choose_list(i, "##b", shown.c_str(), 0);
            if (!capturing) ui_tip(tip);
        }
        ImGui::PopID();
    }
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(tr("Swap sticks"));
    ImGui::SameLine(g_labelW);
    bool sticks = m.sticks_swapped;
    if (ImGui::Checkbox("##sticks", &sticks)) { m.sticks_swapped = sticks; note.clear(); apply(m); }
    if (!capturing) ui_tip("The left stick moves the camera and the right stick moves you (southpaw).");
    ImGui::Dummy(ImVec2(0, S(4)));
    if (small_button("Reset to the game's own")) { apply(gs::PadMap()); note.clear(); }
    if (capturing) ImGui::EndDisabled();
    ImGui::PopStyleVar();
    ImGui::Dummy(ImVec2(0, S(4)));
    // the press: a controller button pressed after the row was chosen, in this window. Esc, a mouse click (which does
    // nothing else - main.cpp takes it), the controller going away, the window losing focus, a question box opening or
    // 10 seconds with no press cancel (B can't: it is a button to choose).
    if (capture >= 0) {
        a.padCaptureFrame = frame;   // the launcher's own controller uses are off (pad_capturing)
        const bool late = frame > captureFrame + 1;
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            ImGui::SetKeyOwner(ImGuiKey_Escape, ImGui::GetID("##padcap"), ImGuiInputFlags_LockThisFrame);   // not also LIBRARY
            end_capture();
        } else if (!a.padConnected || !SDL_GetKeyboardFocus() || a.modal.open || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) ||
                   ImGui::GetTime() - captureAt > 10.0 || (late && a.padCaptureClickFrame == frame))
            end_capture();
        else if (a.padPressSeq != captureSeq && a.padPress >= 0) {
            const gs::PadAssign r = gs::pad_assign(m, capture, a.padPress);
            if (r.changed) { note = said(capture, a.padPress, r); apply(m); }
            end_capture();
        }
    }
    a.padCaptureActive = capture >= 0;
}

// Job 620 (GitHub #45): a game language whose text isn't on the player's copy can't be chosen - the game would fall
// back to English (the US Judgment disc has 11 languages, not German, Italian, Spanish (Spain), Russian, Portuguese
// or Japanese). Decided by the copy's Coalesced_<code>.bin; a code we don't know, or an unknown folder, stays allowed.
static bool lang_on_copy(const std::string &root, int g, int idx)
{
    static const char *code[22] = { "", "INT", "INT", "FRA", "DEU", "ITA", "ESN", "ESM", "PTB", "POL", "RUS", "CZE", "HUN",
                                    "DUT", "DAN", "FIN", "NOR", "", "JPN", "KOR", "", "CHN" };
    if (idx <= 0 || idx >= 22 || !code[idx][0]) return true;
    if (root.empty()) return true;
    if (g == G_GEARS1) {   // UE3 2006: WarGame\Localization\Coalesced.<code> (chi deu esm esn fra int ita jpn kor)
        // the codes Gears 1 has (gears_settings choice_available limits the list to these); Chinese (Traditional) = chi
        static const char *g1code[22] = { "", "INT", "INT", "FRA", "DEU", "ITA", "ESN", "ESM", "", "", "", "", "", "", "", "", "",
                                          "", "JPN", "KOR", "CHI", "" };
        if (!g1code[idx][0]) return false;
        const std::string dir = root + "\\WarGame\\Localization\\";
        if (GetFileAttributesW(widen(dir + "Coalesced.INT").c_str()) == INVALID_FILE_ATTRIBUTES) return true;   // unknown layout: allow
        return GetFileAttributesW(widen(dir + "Coalesced." + g1code[idx]).c_str()) != INVALID_FILE_ATTRIBUTES;
    }
    bool any = false;
    for (const char *sub : { "\\GearGame\\CookedXenon\\", "\\GearGame\\CookedXbox360\\" }) {
        const std::string dir = root + sub;
        if (GetFileAttributesW(widen(dir + "Coalesced_INT.bin").c_str()) == INVALID_FILE_ATTRIBUTES) continue;
        any = true;
        if (GetFileAttributesW(widen(dir + "Coalesced_" + code[idx] + ".bin").c_str()) != INVALID_FILE_ATTRIBUTES) return true;
    }
    return !any;   // no Coalesced_INT.bin found: not a layout we know, allow
}

// GitHub #159: a voice language (VoiceLang, GitHub #87) needs that language's localised packages on the copy
// (<base>_LOC_<code>.xxx, the voices' twins the runtime swaps in); with none, the swap finds nothing. Gears 2, 3 and
// Judgment; Gears 1, a code we don't know or an unknown folder stay allowed.
static bool voice_on_copy(const std::string &root, int g, int idx)
{
    static const char *code[10] = { "", "INT", "FRA", "DEU", "ITA", "ESN", "ESM", "POL", "RUS", "JPN" };
    if (idx <= 0 || idx >= 10 || root.empty() || g == G_GEARS1) return true;
    bool any = false;
    for (const char *sub : { "\\GearGame\\CookedXenon\\", "\\GearGame\\CookedXbox360\\" }) {
        const std::string dir = root + sub;
        if (GetFileAttributesW(widen(dir + "Coalesced_INT.bin").c_str()) == INVALID_FILE_ATTRIBUTES) continue;
        any = true;
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW(widen(dir + "*_LOC_" + code[idx] + ".xxx").c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) { FindClose(h); return true; }
    }
    return !any;
}

// GitHub #479: D-pad / arrow left or right from a row whose neighbour in the other column is greyed did nothing. Greyed
// rows stay out of reach (Shagg: by design), but Dear ImGui only takes a left / right step to an item level with the
// current one (NavScoreItem: any vertical gap puts a candidate in the up / down quadrant), so there was no stop at all.
// Each frame the enabled option controls are noted (option_row); when a left / right move has found nothing by the end
// of the rows, the focus goes to the nearest noted control wholly on that side - the other column's closest row.
struct SideStop { ImGuiID id; ImGuiWindow *win; ImRect r; };
static std::vector<SideStop> g_sideStops;
static int g_sideStopsFrame = -1;
static void side_stop_note()   // after an enabled option's control (the last item)
{
    const ImGuiContext &gc = *ImGui::GetCurrentContext();
    if (g_sideStopsFrame != ImGui::GetFrameCount()) { g_sideStops.clear(); g_sideStopsFrame = ImGui::GetFrameCount(); }
    const ImGuiLastItemData &it = gc.LastItemData;
    if (it.ID && !(it.ItemFlags & (ImGuiItemFlags_Disabled | ImGuiItemFlags_NoNav)) && (g_sideStops.empty() || g_sideStops.back().id != it.ID))
        g_sideStops.push_back({ it.ID, gc.CurrentWindow, it.NavRect });
}
static void side_stop_fallback(bool modal)   // after the rows: a left / right move that found no item
{
    ImGuiContext &gc = *ImGui::GetCurrentContext();
    const ImGuiDir dir = gc.NavMoveDir;
    if (g_sideStopsFrame != ImGui::GetFrameCount() || g_sideStops.empty() || !gc.NavWindow || (dir != ImGuiDir_Left && dir != ImGuiDir_Right) ||
        !ImGui::NavMoveRequestButNoResultYet())
        return;
    // review: only a move on the page's own rows - not in an open list, a question box (a.modal, drawn after the page)
    // or any other popup, whose focus must stay where it is
    if (modal || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) || (gc.NavWindow->Flags & ImGuiWindowFlags_Popup) ||
        gc.NavWindow->RootWindowForNav != g_sideStops.front().win->RootWindowForNav)
        return;
    const ImRect cur = ImGui::WindowRectRelToAbs(gc.NavWindow, gc.NavWindow->NavRectRel[gc.NavLayer]);
    const SideStop *best = nullptr;
    float bestD = FLT_MAX;
    for (const SideStop &s : g_sideStops) {
        const float dx = dir == ImGuiDir_Right ? s.r.Min.x - cur.Max.x : cur.Min.x - s.r.Max.x;
        if (s.id == gc.NavId || dx < 0) continue;
        const float d = dx + fabsf((s.r.Min.y + s.r.Max.y) - (cur.Min.y + cur.Max.y)) * 0.5f;
        if (d < bestD) { bestD = d; best = &s; }   // a tie (one row above, one below) keeps the first noted: the upper one
    }
    if (!best) return;
    ImGui::SetFocusID(best->id, best->win);
    ImGui::SetNavCursorVisible(true);
    ImGui::ScrollToRectEx(best->win, best->r, ImGuiScrollFlags_KeepVisibleEdgeX | ImGuiScrollFlags_KeepVisibleEdgeY);
}

// GitHub #483: the slider just drawn moved from v to x - put x on the option's step grid (from mn). A D-pad / key
// nudge (smaller than a step: 100 -> 101) goes on to the next step that way; a drag or a typed value (Ctrl+click,
// Enter) to the nearest step, as before (a drag snapped toward its move would flip between two steps every frame).
static double step_snap(double x, double v, double mn, double mx, double st)
{
    const ImGuiContext &gc = *ImGui::GetCurrentContext();
    const ImGuiID id = ImGui::GetItemID();
    const bool nudge = gc.ActiveId == id && gc.ActiveIdSource != ImGuiInputSource_Mouse && !ImGui::TempInputIsActive(id);
    const double at = (x - mn) / st;
    const double k = !nudge ? std::round(at) : x > v ? std::ceil(at - 1e-9) : std::floor(at + 1e-9);
    return std::max(mn, std::min(mx, mn + k * st));
}

struct AutoPlan { std::string gpu; unsigned vramMB = 0; int tier = 0; std::vector<std::pair<std::string, int>> set; std::string text; };
static AutoPlan auto_plan(App &a, int g);   // below (Detect best settings: its own section, GitHub #493)

static void option_row(App &a, int g, const gs::Option &o)
{
    gs::Game G = (gs::Game)g;
    gs::Version ver = gs::effective_version(G, a.cur[g], a.env[g]);
    gs::Availability av = gs::available(o, G, ver, a.cur[g], a.env[g]);
    std::string tip = tr(gs::tooltip_for(o, G, av, a.env[g]));   // 0.2.0
    if (o.id == "Resolution" && gs::ultrawide_sharp_scale(G, a.cur[g], a.env[g]) > 0)   // 0.7.0 (GitHub #438)
        tip += std::string("\n\n") + tr("With Ultrawide on, each choice draws a wider but shorter picture than its name - its real size is shown next to it. Pick the one marked \"sharpest for your screen\": a smaller one is stretched up and looks blurry.");
    if (!gs::wine_note(o, a.env[g]).empty()) tip += "\n" + tr(gs::wine_note(o, a.env[g]));   // proton049 (Proton / Wine only)
    ImGui::PushID(o.id.c_str());
    ImVec2 rowA = ImGui::GetCursorScreenPos();
    row_label(o.label.c_str(), "", av.ok);
    if (!av.ok) ImGui::BeginDisabled();
    ImGui::SetNextItemWidth(g_ctrlW);
    double v = a.cur[g].has(o.id) ? a.cur[g].f(o.id) : o.def;
    bool changed = false;
    double nv = v;
    switch (o.kind) {
    case gs::Kind::Bool: {
        bool b = v != 0;
        if (ImGui::Checkbox("##v", &b)) { nv = b ? 1 : 0; changed = true; }
        break;
    }
    case gs::Kind::Choice: {
        std::vector<std::string> items = o.id == "Monitor" ? monitor_choices() : o.choices;
        int idx = std::max(0, std::min((int)items.size() - 1, (int)v));
        // 0.7.0 (Shagg 29 Nov): Vulkan is shown as experimental on Proton / Wine too (DirectX 12 is the default there since 0.6.8)
        for (std::string &it : items) it = tr(it);   // 0.2.0
        // notes/83: AMD FSR frame generation runs on Vulkan too, experimental there
        // 0.7.0 (Shagg 29 Nov, GitHub #438): with Ultrawide on, "1440p" etc. draw a shorter picture than their name
        // (2560x1072 on a 3440x1440 screen) - each whole-scale choice shows the size it really draws, and the sharp one
        if (o.id == "Resolution")
            for (int i = 0; i < 4 && i < (int)items.size(); ++i) {
                bool sharp = false;
                const std::string sz = gs::ultrawide_picture_size((gs::Game)g, i, a.cur[g], a.env[g], &sharp);
                static const char *const k_short[4] = { "720p", "1440p", "4K", "5K" };   // the long names' notes are for 16:9
                if (!sz.empty()) items[i] = std::string(k_short[i]) + " - " + sz + (sharp ? std::string(" - ") + tr("sharpest for your screen") : std::string());
            }
        if (o.id == "FrameGen" && items.size() > 1 && gs::runs_vulkan(a.cur[g], a.env[g])) items[1] += std::string(" ") + tr("(experimental on Vulkan)");
        // #345 / GitHub #98: a Scene resolution with no whole-number scene size at the render resolution (Match my monitor
        // included: 4K picks 3x) only anti-aliases - said in the list and the closed box
        if (o.id == "SceneMode" && items.size() == 4) {
            // to-do list 25 Nov: with an exe that draws fewer lines, every output has a real scene (scene_mode_real)
            for (int i = 1; i < 4; ++i)
                if (!gs::scene_mode_real((gs::Game)g, i, a.cur[g], a.env[g])) items[i] += std::string(" - ") + tr("anti-aliasing only at this render resolution");
        }
        // 0.6.2 Proton review (R11): settings from Windows say DirectX 12, but "Graphics API on Proton / Wine" = Automatic
        // runs Vulkan - the closed box says what the game will actually run
        std::string preview = items.empty() ? std::string() : items[idx];   // (the closed box; Scene resolution's note shows in both)
        if (o.id == "Api" && a.env[g].wine && a.proton.proton && !a.env[g].mac && idx == 0 && gs::runs_vulkan(a.cur[g], a.env[g]))
            preview += std::string(" ") + tr("(Proton runs Vulkan)");
        if (ImGui::BeginCombo("##v", preview.c_str())) {
            // 0.2.1: Render resolution lists 1080p in size order; the saved value is still the original index
            // (GitHub #443: the same order in the in-game menu - gs::choice_order)
            const std::vector<int> ord = gs::choice_order(o, items.size());
            for (int i : ord) {
                if (o.id == "FrameGen" && i != idx && gs::framegen_choice_hidden(i, a.env[g])) continue;   // NVIDIA DLSS FG: only with its DLLs
                gs::Availability ca = gs::choice_available(o, G, i);
                if (ca.ok && o.id == "FpsMode") ca = gs::fps_own_choice_available(G, i, a.env[g]);
                if (ca.ok && o.id == "DoF") ca = gs::dof_choice_available(G, i, a.env[g]);   // GitHub #525   // 23 Nov: Judgment's exe decides
                if (ca.ok) ca = gs::wine_choice_available(o, i, a.env[g]);   // proton049: what can't work under Proton (ok on Windows)
                if (ca.ok && o.id == "FrameGen") ca = gs::framegen_choice_available(i, a.env[g], gs::runs_vulkan(a.cur[g], a.env[g]));
                // 0.6.6: a Scene resolution with no whole-number scene size here is greyed, with the reason (hover)
                if (ca.ok && o.id == "SceneMode" && i != idx)
                    ca = gs::scene_mode_choice_available((gs::Game)g, i, a.cur[g], a.env[g]);   // to-do list 25 Nov
                // 0.3.0 (Shagg 14:18): FSR / DLSS are DirectX 12 only - greyed while Vulkan is the Graphics API
                if (ca.ok && o.id == "AAMode" && i >= 2 && i <= 4 && gs::runs_vulkan(a.cur[g], a.env[g]) && !(i == 2 && gs::fsr_vulkan_on(a.cur[g], a.env[g]))) {   // 5 SMAA T2x: both APIs; fsr049: FSR on Vulkan (opt-in)
                    ca.ok = false;
                    ca.why = i == 2 ? (gs::fsr_vulkan(a.env[g]) ? "FSR on Vulkan is experimental - turn on \"FSR on Vulkan (experimental)\" to use it; otherwise the launcher uses SMAA."
                                                                : "FSR on Vulkan needs a newer game build - with Vulkan the launcher uses SMAA. Choose DirectX 12 as the Graphics API to use it.")
                                   : "DirectX 12 only - with Vulkan the launcher uses SMAA. Choose DirectX 12 as the Graphics API to use it.";
                }
                const std::vector<bool> &miss = o.id == "Lang" ? a.env[g].lang_missing : a.env[g].voice_missing;
                if (ca.ok && (o.id == "Lang" || o.id == "VoiceLang") && i < (int)miss.size() && miss[i]) {   // job 620 (#45), #159
                    ca.ok = false;
                    ca.why = o.id == "Lang" ? "Not on your copy of the game - it would show English. Copies from other regions have other languages."
                                            : "Not on your copy of the game - it has no voice files in this language. Copies from other regions have other languages.";
                }
                if (!ca.ok) ImGui::BeginDisabled();
                ImGui::PushID(i);   // translations can make two choices read the same
                if (ImGui::Selectable(items[i].c_str(), i == idx)) { nv = i; changed = true; }
                ImGui::PopID();
                if (!ca.ok) { ImGui::EndDisabled(); if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && !ca.why.empty()) ImGui::SetTooltip("%s", tr(ca.why).c_str()); }   // #499: translated everywhere (was only under Wine)
                if (i == idx) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        break;
    }
    case gs::Kind::Int: {
        // GitHub #483: a slider over the values themselves (so a typed value - Ctrl+click, Enter - is the value), put on
        // the option's step by step_snap. It used to snap to the nearest step: a D-pad / key nudge moved it by 1 (100 ->
        // 101), which the snap put straight back, so a stepped one (sensitivities, HDR nits) never moved with the pad.
        int iv = (int)lround(v);
        if (ImGui::SliderInt("##v", &iv, (int)o.min, (int)o.max)) { nv = step_snap(iv, v, o.min, o.max, std::max(1.0, o.step)); changed = true; }
        break;
    }
    case gs::Kind::Float: {
        // 0.2.1 (Shagg 16:41): moves in the option's own steps (0.05 for the mouse), with the mouse, keys and pad.
        // GitHub #483 review: a slider over the values (it was an integer slider over the steps, so a typed value was
        // read as a step number), put on the step by step_snap.
        double x = v;
        char fmt[16];
        snprintf(fmt, sizeof fmt, "%%.%df", std::max(0, o.decimals));
        if (ImGui::SliderScalar("##v", ImGuiDataType_Double, &x, &o.min, &o.max, fmt)) {
            nv = step_snap(x, v, o.min, o.max, o.step > 0 ? o.step : 0.1); changed = true;
        }
        break;
    }
    case gs::Kind::Text: {
        if (o.id.compare(0, 12, "PlayerDevice") == 0) {
            // SDK patch 117: this player's controller or keyboard and mouse. Kept as "<key> ## <name last seen>"; a saved pad that
            // is not plugged in stays in the list as "<name> (not connected)" and is still sent.
            std::string key, name;
            cogbox::UnpackPlayerDevice(a.cur[g].str(o.id), key, name);
            const auto detected = cogbox::DetectControllers();
            const auto items = cogbox::PlayerDeviceChoices(detected, key, name);
            // GitHub #420: Auto says what it will give this player (SDK patch 129's order: keyboard and mouse first, then pads)
            std::string auto_label = tr("Auto");
            {
                const int players = gs::played_players((gs::Game)g, a.cur[g], a.env[g]) + 1;   // as played (a saved 4 in Gears 3: 2)
                const int me = o.id[12] - '1';
                std::vector<std::string> chosen;
                for (int k = 1; k <= players && k <= 4; k++) {
                    std::string ck, cn;
                    cogbox::UnpackPlayerDevice(a.cur[g].str("PlayerDevice" + std::to_string(k)), ck, cn);
                    chosen.push_back(ck);
                }
                const auto eff = cogbox::EffectiveDevices(cogbox::ResolvePlayerDevices(chosen, players), detected, a.cur[g].b("Mnk"));
                if (me >= 0 && me < (int)eff.size()) {
                    const std::string& k = eff[(size_t)me];
                    const std::string got = k == cogbox::KbmKey() ? std::string(tr(cogbox::KbmLabel())) : cogbox::DeviceLabel(items, k);
                    auto_label += " (" + (got.empty() ? std::string(tr("nothing left")) : got) + ")";
                }
            }
            std::string preview = auto_label;
            for (const auto &c : items) if (!key.empty() && c.key == key) preview = c.key == cogbox::KbmKey() ? std::string(tr(c.label.c_str())) : c.label;
            if (ImGui::BeginCombo("##v", preview.c_str())) {
                for (const auto &c : items) {
                    ImGui::PushID(c.key.c_str());
                    const bool sel = c.key == key;
                    const std::string lbl = c.key.empty() ? auto_label : c.key == cogbox::KbmKey() ? std::string(tr(c.label.c_str())) : c.label;
                    if (ImGui::Selectable(lbl.c_str(), sel) && !sel) {
                        std::string nm;   // the pad's own name (not "#2"), for "(not connected)" later
                        for (const auto &d : detected) if (d.key == c.key) nm = d.name;
                        a.cur[g].t[o.id] = cogbox::PackPlayerDevice(c.key, nm);
                        // One device, one player: another player who had it goes back to Auto (else the later player
                        // would keep it and this choice would do nothing - ResolvePlayerDevices).
                        if (!c.key.empty())
                            for (int k = 1; k <= 4; k++) {
                                const std::string other = "PlayerDevice" + std::to_string(k);
                                if (other == o.id) continue;
                                std::string ok, on;
                                cogbox::UnpackPlayerDevice(a.cur[g].str(other), ok, on);
                                if (ok == c.key) a.cur[g].t[other] = "";
                            }
                        a.dirty[g] = true;
                    }
                    ImGui::PopID();
                    if (sel) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }
            break;
        }
        if (o.id == "GraphicsCard") {
            // 0.6.2 (GitHub #304): a list of the PC's graphics cards, by name. Automatic = nothing saved (the game picks).
            // A saved card this PC doesn't have (any more) shows as missing and is not sent - Automatic is used instead.
            const std::string cur = a.cur[g].str(o.id);
            auto label = [](const GpuCard &c) {
                char b[48];
                if (c.mb >= 1024) snprintf(b, sizeof b, " (%.0f GB)", c.mb / 1024.0); else snprintf(b, sizeof b, " (%u MB)", c.mb);
                return c.name + b;
            };
            std::string preview = tr("Automatic");
            bool known = cur.empty();
            for (const GpuCard &c : a.gpuCards)
                if (!cur.empty() && gs::graphics_card_present(a.env[g], cur) && _stricmp(c.name.c_str(), cur.c_str()) == 0) { preview = label(c); known = true; }
            if (!known) preview = cur + " " + tr("(not found - Automatic is used)");
            if (ImGui::BeginCombo("##v", preview.c_str())) {
                if (ImGui::Selectable(tr("Automatic"), cur.empty())) { if (!cur.empty()) { a.cur[g].t[o.id] = std::string(); a.dirty[g] = true; } }
                for (const GpuCard &c : a.gpuCards) {
                    ImGui::PushID(c.name.c_str());
                    const bool sel = !cur.empty() && _stricmp(c.name.c_str(), cur.c_str()) == 0;
                    if (ImGui::Selectable(label(c).c_str(), sel)) { if (c.name != cur) { a.cur[g].t[o.id] = c.name; a.dirty[g] = true; } }
                    ImGui::PopID();
                    if (sel) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }
            break;
        }
        if (o.id == "AudioDevice") {
            // GitHub #425: a list of the PC's sound output devices, by name. System default = nothing saved (the game follows
            // Windows' default device). A saved device that isn't plugged in shows as missing and is not sent.
            const std::string cur = a.cur[g].str(o.id);
            std::string preview = tr("System default");
            if (!cur.empty())   // an empty list (SDL's audio didn't start) says nothing about the device
                preview = a.env[g].audio_devices.empty() || gs::audio_device_present(a.env[g], cur)
                              ? cur : cur + " " + tr("(not found - the system default is used)");
            if (ImGui::BeginCombo("##v", preview.c_str())) {
                if (ImGui::Selectable(tr("System default"), cur.empty())) { if (!cur.empty()) { a.cur[g].t[o.id] = std::string(); a.dirty[g] = true; } }
                for (const std::string &name : a.audioDevices) {
                    ImGui::PushID(name.c_str());
                    const std::string clean = gs::sanitize_text(o, name);   // as it is saved
                    const bool sel = !cur.empty() && _stricmp(clean.c_str(), cur.c_str()) == 0;
                    if (ImGui::Selectable(name.c_str(), sel)) {
                        if (clean != cur) { a.cur[g].t[o.id] = clean; a.dirty[g] = true; }
                    }
                    ImGui::PopID();
                    if (sel) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }
            break;
        }
        // 0.4.8 (GitHub #229): a one-line text box. Only the option's characters can be typed (gs::text_char_ok) and at
        // most max_len; the value kept is gs::sanitize_text's (what isn't valid is dropped and said so under the row).
        static char buf[512];
        static ImGuiID editing = 0;
        static int dropped = 0;
        static std::string droppedFor;
        const ImGuiID me = ImGui::GetID("##t");
        const std::string cur = a.cur[g].str(o.id);
        if (editing != me) snprintf(buf, sizeof buf, "%s", cur.c_str());
        const int cap = std::max(1, std::min((int)sizeof buf, (o.max_len > 0 ? o.max_len : 255) + 1));
        auto filter = [](ImGuiInputTextCallbackData *d) -> int {
            const gs::Option *op = (const gs::Option *)d->UserData;
            return gs::text_char_ok(*op, (unsigned)d->EventChar) ? 0 : 1;
        };
        ImGui::InputTextWithHint("##t", "e.g. 26.10.20.30, 26.10.20.31", buf, (size_t)cap, ImGuiInputTextFlags_CallbackCharFilter,
                                 filter, (void *)&o);
        if (av.ok) side_stop_note();   // GitHub #479: the box itself (a note may follow it)
        if (ImGui::IsItemActive()) editing = me;
        if (ImGui::IsItemDeactivated()) {
            editing = 0;
            int drop = 0;
            const std::string clean = gs::sanitize_text(o, buf, &drop);
            dropped = drop; droppedFor = o.id;
            if (clean != cur) { a.cur[g].t[o.id] = clean; a.dirty[g] = true; }
            snprintf(buf, sizeof buf, "%s", clean.c_str());
        }
        if (droppedFor == o.id && dropped > 0)
            ui_note(std::to_string(dropped) + " entr" + (dropped == 1 ? "y was" : "ies were") +
                    " left out - only IPv4 addresses like 26.10.20.30 work (16 at most).", col::amber);
        break;
    }
    }
    if (av.ok) side_stop_note();   // GitHub #479
    if (!av.ok) ImGui::EndDisabled();
    if (o.id == "FrameGen" && av.ok && gs::fg_vk_nvidia_warning(a.cur[g], a.env[g]))   // vkfreeze049
        ui_note(gs::k_fgVkNvidiaWarning, col::amber);
    // #345 (Shagg 17 Nov): a Scene resolution the render resolution can't divide only anti-aliases - say so under the
    // setting, with what to pick instead (4K "Match my monitor" draws at 3x, where Performance runs as DLAA)
    if (o.id == "SceneMode" && av.ok && v >= 1 && v <= 3) {
        const int aa = a.cur[g].i("AAMode");
        const int out = gs::expected_render_scale((gs::Game)g, a.cur[g], a.env[g]);
        if (aa >= 2 && aa <= 4 && !gs::scene_mode_real((gs::Game)g, (int)v, a.cur[g], a.env[g]))
            ui_note(v == 2 ? (out == 3 ? "At this render resolution (3x) Performance keeps the scene at full size, so the upscaler only "
                                         "anti-aliases (no extra frames). Pick Quality or Ultra performance, or a 2x render resolution."
                                       : "At this render resolution Performance keeps the scene at full size, so the upscaler only "
                                         "anti-aliases (no extra frames). Performance needs a 2x or 4x render resolution.")
                           : "At this render resolution this choice keeps the scene at full size, so the upscaler only anti-aliases "
                             "(no extra frames). Quality and Ultra performance need a 3x render resolution (4K).",
                    col::amber);
    }
    if (changed && nv != v) {
        // 0.6.3: Custom chosen with no custom layout saved yet starts from the layout that was chosen (Southpaw ...)
        const bool seed = o.id == "PadLayout" && (int)nv == 4 && v >= 1 && v <= 3 && a.ini.get("Pad", "Remap").empty();
        if (seed) pad_remap_save(a, gs::pad_layout_preset((int)v));
        gs::set_value(G, a.cur[g], o.id, nv);
        a.dirty[g] = true;
        if (seed) settings_save(a);   // r48: the choice is saved with the Remap it wrote
        if (o.id == "Version" || o.id == "Monitor") env_refresh(a, g);
    }
    // the description as a tooltip: the mouse resting on the row (label or control) for a second (greyed rows lead with why)
    ImVec2 rowB(g_rowX1, std::max(ImGui::GetItemRectMax().y, g_labelBottom));   // 0.6.5: a wrapped label's last line too
    static ImGuiID tipRow = 0;
    static double tipSince = 0;
    ImGuiID id = ImGui::GetID("row");
    bool over = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::IsMouseHoveringRect(rowA, rowB) &&
                !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
    if (over) {
        if (tipRow != id || ImGui::GetIO().MouseDelta.x != 0 || ImGui::GetIO().MouseDelta.y != 0) { if (tipRow != id) tipSince = ImGui::GetTime(); tipRow = id; }
        if (ImGui::GetTime() - tipSince > 1.0 && !tip.empty()) {
            ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(S(460), FLT_MAX));
            ImGui::BeginTooltip();
            ImGui::PushTextWrapPos(S(440));
            ImGui::TextUnformatted(tip.c_str());
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
    } else if (tipRow == id) tipRow = 0;
    // 0.6.2 (GitHub #304): a card saved before that this PC doesn't have now (removed, or a different PC) - say so, and what happens
    if (av.ok && o.id == "GraphicsCard") {
        const std::string cur = a.cur[g].str(o.id);
        if (!cur.empty() && !gs::graphics_card_present(a.env[g], cur))
            ui_note("The graphics card you chose is not in this PC at the moment - the game picks its card itself (Automatic).", col::amber);
    }
    // GitHub #425: a device saved before that isn't plugged in now (or another PC's) - say so, and what happens
    if (av.ok && o.id == "AudioDevice") {
        const std::string cur = a.cur[g].str(o.id);
        if (!cur.empty() && !a.env[g].audio_devices.empty() && !gs::audio_device_present(a.env[g], cur))
            ui_note("The output device you chose is not plugged in at the moment - the game uses the system default device.", col::amber);
    }
    // GitHub #90: a language saved before (or from another copy) that this copy doesn't have - say so before the launch,
    // with what the game uses instead (the launcher doesn't pass it, gears_settings build_args)
    if (av.ok && (o.id == "Lang" || o.id == "VoiceLang")) {
        const int cur = (int)lround(a.cur[g].has(o.id) ? a.cur[g].f(o.id) : o.def);
        const std::vector<bool> &miss = o.id == "Lang" ? a.env[g].lang_missing : a.env[g].voice_missing;
        if (cur > 0 && cur < (int)miss.size() && miss[cur])
            ui_note(o.id == "Lang" ? "Not on your copy of the game - it will show English."
                                   : "Not on your copy of the game - the voices will be in the game language instead.",
                    col::amber);
    }
    ImGui::PopID();
}

// ---- the About tab ---------------------------------------------------------------------------------------------------
static void lamp_line(int state, const std::string &text_en, const std::string &tip_en = "")
{
    const std::string text = tr(text_en);   // 0.2.0
    ImVec2 p = ImGui::GetCursorScreenPos();
    float h = ImGui::GetTextLineHeight();
    // GitHub #443: the lamp's glow (twice its radius) was cut off on the left at +6 - in by 4, the text with it
    th_lamp(ImGui::GetWindowDrawList(), ImVec2(p.x + S(10), p.y + h * 0.55f), S(4.5f), state);
    ImGui::SetCursorScreenPos(ImVec2(p.x + S(24), p.y));
    ImGui::PushTextWrapPos(row_wrap_x());   // GitHub #123
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopTextWrapPos();
    if (!tip_en.empty()) {   // a tip may reuse a "  -  ..." line piece: shown without the dash
        std::string t = tr(tip_en);
        t.erase(0, t.find_first_not_of(" -"));
        ui_tip(t);
    }
}

// 0.2.0: a shortcut on the player's desktop to CogBox.exe with these arguments (an existing one of the same name is replaced)
static bool make_shortcut(const std::string &name, const std::string &args, const std::string &desc, std::string &err)
{
#ifdef COGBOX_WIN32_SHIM   // COGBox-linux: a .desktop launcher on the desktop and in the applications menu
    {
        // the AppImage when started from one (its path stays valid), else this program
        std::string exe;
        if (const char *ai = getenv("APPIMAGE"); ai && *ai) exe = ai;
        else {
            wchar_t w[4096] = L"";
            GetModuleFileNameW(nullptr, w, 4096);
            exe = narrow(w);
        }
        std::string safe = name;
        for (char &c : safe) if (strchr("\\/:*?\"<>|", c)) c = '-';
        std::string icon = join(exe_dir(), "assets/cogbox-256.png");
        if (!file_exists(icon)) icon = "applications-games";
        const std::string text = "[Desktop Entry]\nType=Application\nName=" + name + "\nComment=" + desc + "\nExec=\"" + exe +
                                 "\" " + args + "\nIcon=" + icon + "\nTerminal=false\nCategories=Game;\n";
        const char *home = getenv("HOME");
        const std::string apps = std::string(home ? home : "/tmp") + "/.local/share/applications";
        make_dirs(apps);
        std::string file = "cogbox-linux-" + safe + ".desktop";
        for (char &c : file) if (c == ' ') c = '-';
        bool ok = write_file(apps + "/" + file, text);
        wchar_t desk[MAX_PATH] = L"";
        if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_DESKTOPDIRECTORY, nullptr, 0, desk)) && dir_exists(narrow(desk))) {
            const std::string d = narrow(desk) + "/" + file;
            if (write_file(d, text)) chmod(d.c_str(), 0755); else ok = false;
        }
        if (!ok) err = "the .desktop file couldn't be written";
        return ok;
    }
#endif
    wchar_t desk[MAX_PATH] = L"";
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_DESKTOPDIRECTORY, nullptr, 0, desk))) { err = "no desktop folder"; return false; }
    const HRESULT ci = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IShellLinkW *sl = nullptr;
    bool ok = SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void **)&sl));
    if (ok) {
        wchar_t exe[MAX_PATH] = L"";
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        sl->SetPath(exe);
        sl->SetArguments(widen(args).c_str());
        sl->SetWorkingDirectory(widen(exe_dir()).c_str());
        sl->SetDescription(widen(desc).c_str());
        sl->SetIconLocation(exe, 0);
        IPersistFile *pf = nullptr;
        ok = SUCCEEDED(sl->QueryInterface(IID_IPersistFile, (void **)&pf));
        if (ok) {
            std::string safe = name;
            for (char &c : safe) if (strchr("\\/:*?\"<>|", c)) c = '-';
            ok = SUCCEEDED(pf->Save((std::wstring(desk) + L"\\" + widen(safe) + L".lnk").c_str(), TRUE));
            pf->Release();
        }
        sl->Release();
    }
    if (SUCCEEDED(ci)) CoUninitialize();
    if (!ok) err = "Windows refused it";
    return ok;
}


static bool any_files(const std::string &dir)
{
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileW(widen(join(dir, "*")).c_str(), &fd);
    if (f == INVALID_HANDLE_VALUE) return false;
    bool any = false;
    do { std::wstring n = fd.cFileName; if (n != L"." && n != L"..") any = true; } while (!any && FindNextFileW(f, &fd));
    FindClose(f);
    return any;
}

// Shagg 29 Oct: "This version works" - the player says an untested game version or title update runs fine. Remembered
// by its fingerprint (no more warning for that exact file), and a pre-filled GitHub issue opens in the browser so the
// player can tell the developer by submitting it. Nothing is sent by COGBox itself.
static void confirm_works(App &a, int g, bool update)
{
    const GameDef &d = game_def(g);
    GameState &st = a.st[g];
    const std::string file = update ? join(st.updateDir, "default.xexp") : join(st.dataDir, "default.xex");
    const std::string h = cached_sha1(a.ini, file);
    if (h.empty()) { set_message(a, "The file couldn't be read - nothing was changed.", true); return; }
    a.ini.set(d.key, update ? "WorksXexp" : "WorksXex", h);
    a.ini.save();
    if (update) st.xexpConfirmed = true; else st.xexConfirmed = true;
    const std::string what = update ? std::string(d.updateName) + " (a different title update)" : std::string("a different game version");
    const std::string title = std::string("Version works: ") + d.name + " - " + (update ? "title update" : "game version") + " " + h.substr(0, 12);
    const std::string body = std::string("This version runs for me in COGBox ") + COGBOX_VERSION + ".\n\nGame: " + d.name + "\nWhat: " + what +
                             "\nFile: " + (update ? "default.xexp" : "default.xex") + "\nSHA-1: " + h + "\nSize: " + std::to_string(file_size(file)) +
                             " bytes\n\nWhere it came from (region, disc / Games on Demand / update), and anything that didn't work:\n";
    open_ticket(title, body);
    set_message(a, "Thanks - this version won't be flagged again. A GitHub ticket page opened and its details are on the clipboard: paste them and submit to let the developer know.", false);
}

// Shagg 29 Oct: "Detect best settings" (Graphics tab) - the main graphics card's name and video memory (DXGI), the
// screen's size and refresh rate, and Wine / Proton decide a tier; the changes are listed and applied only on Apply.
// SMAA for every tier (the anti-aliasing that works well today). Gameplay and controls are not touched.

static void main_gpu_memory(std::string &name, unsigned &mb)
{
    name.clear(); mb = 0;
    HMODULE dx = LoadLibraryA("dxgi.dll");
    if (!dx) return;
    typedef HRESULT(WINAPI * CreateFn)(REFIID, void **);
    CreateFn create = (CreateFn)(void *)GetProcAddress(dx, "CreateDXGIFactory1");
    IDXGIFactory1 *fac = nullptr;
    if (create && SUCCEEDED(create(__uuidof(IDXGIFactory1), (void **)&fac))) {
        IDXGIAdapter1 *ad = nullptr;
        for (UINT i = 0; fac->EnumAdapters1(i, &ad) != DXGI_ERROR_NOT_FOUND && i < 8; i++) {
            DXGI_ADAPTER_DESC1 d;
            if (SUCCEEDED(ad->GetDesc1(&d)) && !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
                unsigned m = (unsigned)(d.DedicatedVideoMemory >> 20);
                if (m > mb) {   // the card with the most video memory is the one the game picks
                    mb = m;
                    int n = WideCharToMultiByte(CP_UTF8, 0, d.Description, -1, nullptr, 0, nullptr, nullptr);
                    std::string s(n > 0 ? n - 1 : 0, '\0');
                    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, d.Description, -1, &s[0], n, nullptr, nullptr);
                    name = s;
                }
            }
            ad->Release();
        }
        fac->Release();
    }
    FreeLibrary(dx);
}

static AutoPlan auto_plan(App &a, int g)
{
    AutoPlan p;
    main_gpu_memory(p.gpu, p.vramMB);
    std::string n = p.gpu;
    for (char &c : n) c = (char)tolower((unsigned char)c);
    const bool integrated = n.find("uhd") != std::string::npos || n.find("iris") != std::string::npos ||
                            n.find("radeon(tm) graphics") != std::string::npos || n.find("radeon graphics") != std::string::npos ||
                            n.find("vangogh") != std::string::npos || n.find("custom gpu 0405") != std::string::npos || p.vramMB < 2048;
    const bool modern = n.find("rtx 30") != std::string::npos || n.find("rtx 40") != std::string::npos || n.find("rtx 50") != std::string::npos ||
                        n.find("rx 6") != std::string::npos || n.find("rx 7") != std::string::npos || n.find("rx 9") != std::string::npos ||
                        n.find("arc") != std::string::npos;
    const bool deck = a.env[g].wine && (integrated || n.find("amd custom") != std::string::npos);
    p.tier = integrated || deck ? 0 : (p.vramMB >= 10240 || (p.vramMB >= 8000 && modern)) ? 2 : p.vramMB >= 5800 ? 1 : 0;
    const int hz = a.env[g].refresh_hz;
    const int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    // Render resolution: 0 = 1x, 1 = 2x, 2 = 3x, 5 = 1080p (720p upscaled). 0.6.6: no "Match my monitor" - a whole
    // scale is named. High end: 2x up to a 1440p screen, 3x above. Mid range: the 1080p mode on a 1080p screen (2x there
    // is 1440p drawn and shrunk - GitHub #388, an RTX 2070 at 46 fps), else 2x.
    int res = p.tier == 2 ? (sh <= 1440 ? 1 : 2) : p.tier == 1 ? (sh <= 1080 ? 5 : 1) : (sw >= 1920 ? 5 : 0);
    // 0.7.0 (GitHub #438, Shagg: "all the way up through 32:9"): with Ultrawide on, a high-end card gets the first scale as
    // wide as the screen - 3440x1440: 4K = 3840x1608 (not 1440p = 2560x1072 stretched up); 5120x1440 (32:9): 5K = 5120x1440
    if (p.tier == 2) { const int k = gs::ultrawide_sharp_scale((gs::Game)g, a.cur[g], a.env[g]); if (k >= 2) res = k - 1; }
    // Frame rate limit (FrameCap indices): 0 = 30, 2 = 45, 3 = 60, 5 = 120. Job 638: the Steam Deck gets 45.
    int fps = p.tier == 2 ? (hz >= 115 ? 5 : 3) : p.tier == 1 ? (hz >= 115 ? 5 : 3) : (deck ? 2 : 3);
    if (p.tier == 1 && res == 1 && sh > 1080) fps = 3;   // mid cards at 1440p: 60
    int pool = 2;                                          // 0.7.1: Large (256 MB) - the default, smoothest in every game
    // 0.7.1: Gears 2 too (0.7.0 kept it at its own 140 MB for #507 - that stuttered, #519 / #522)
    // to-do list 25 Nov: the frame-rate limit is the player's own setting, as with the presets - suggested, not applied
    p.set = { { "AAMode", 1 }, { "Resolution", res }, { "Vsync", 1 }, { "Pool", pool },
              { "Aniso", p.tier >= 1 ? 1 : 0 }, { "Trilinear", 1 }, { "FrameGen", 0 }, { "Preset", 3 } };
    if (!a.env[g].wine) p.set.push_back({ "Api", 0 });     // DirectX 12; under Wine / Proton the API is left as it is
    if (const auto *ro = gs::find_option((gs::Game)g, "RealOcclusion")) p.set.push_back({ "RealOcclusion", (int)ro->def });   // job 666: the game's default (on in Gears 3 / Judgment)
    static const char *tierName[] = { "entry level / integrated / Steam Deck", "mid range", "high end" };
    static const char *resName[] = { "720p", "1440p", "4K (2160p)", "5K (2880p)", "Match my monitor (native)", "1080p" };   // TODO 24 Nov item 3
    // the Frame rate limit option's own names (a separate list here had no "40" and was off by one from 45 up)
    std::string fpsText = std::to_string(fps);
    if (const auto *fc = gs::find_option((gs::Game)g, "FrameCap"); fc && fps >= 0 && fps < (int)fc->choices.size()) fpsText = fc->choices[fps];
    char b[512];
    snprintf(b, sizeof b, "Found: %s (%u MB video memory), screen %dx%d at %d Hz%s - %s.\n\n", p.gpu.empty() ? "an unknown graphics card" : p.gpu.c_str(),
             p.vramMB, sw, sh, hz, a.env[g].wine ? ", Wine / Proton" : "", tierName[p.tier]);
    p.text = b;
    p.text += std::string("Render resolution: ") + resName[res] + "\nAnti-aliasing: SMAA\nVsync: on\nTexture memory: " + (pool == 2 ? "Large (256 MB)" : "Standard") + "\nSharper textures (16x anisotropic): " +
              (p.tier >= 1 ? "on" : "off") + "\nSmooth texture detail steps (trilinear): on\nFrame generation: off" +
              (a.env[g].wine ? "" : "\nGraphics API: DirectX 12") + "\n\nSuggested frame rate limit: " + fpsText +
              " (not changed - it stays your own choice).\nGameplay and controls are not changed. Apply?";
    return p;
}

// GitHub #488: "Detect best settings" in its own section at the top of the right column (it was a lone button above
// the Graphics tab's first heading, out of line with the rest of the page)
static void detect_section(App &a, int g)
{
    ui_section("DETECT BEST SETTINGS");
    if (small_button("Detect best settings")) {   // Shagg 29 Oct
        AutoPlan p = auto_plan(a, g);
        ask(a, "autoset", g, "Detect best settings", p.text, { "Apply", "Cancel" });
    }
    ui_tip("Picks graphics settings for this PC's graphics card and screen. The changes are listed first and made only if "
           "you choose Apply; gameplay and controls are not touched.");
}

void auto_settings_apply(App &a, int g)
{
    if (g < 0 || g >= G_COUNT) return;
    AutoPlan p = auto_plan(a, g);
    for (const auto &kv : p.set)
        if (gs::find_option((gs::Game)g, kv.first)) a.cur[g].set(kv.first, kv.second);
    a.dirty[g] = true;
    set_message(a, "Settings detected and applied. Change any of them as you like.", false);
}

// 0.4.6 (Shagg 5 Nov): mods have their own tab (they were a section of About)
static void mods_tab(App &a, int g)
{
    bool running = a.run.proc != nullptr || any_game_exe_running();   // review r369: a game started outside COGBox too
    // 0.2.0: mods - <Game>\mods\<mod>\, laid out like the game's data folder; a later one wins
    ui_section("MODS");
    {
        static const char *k_modsTip = "Ticked mods are used, top to bottom - where two change the same file, the lower one wins. Changes apply the next time the game starts.";
        static const char *k_noModsTip = "No mods. Add a mod's .zip, or put its folder in this game's mods folder - laid out like the game's own files (GearGame\\...).";
        static std::vector<ModItem> ml[G_COUNT];
        static Uint64 mlAt[G_COUNT] = {};
        if (!mlAt[g] || SDL_GetTicks() - mlAt[g] > 2000) { ml[g] = mods_list(a, g); mlAt[g] = SDL_GetTicks(); }
        if (ml[g].empty()) { lamp_line(0, "No mods yet"); ui_tip(k_noModsTip); }
        bool changed = false;
        const float bw = T(90);   // Up / Down: one column at the right, the same size
        {   // review: the tab opened (or another game's) - the mods' folders listed again for the conflicts
            static int s_frame = -10, s_game = -1;
            if (ImGui::GetFrameCount() - s_frame > 1 || g != s_game) mod_conflicts_refresh(g);
            s_frame = ImGui::GetFrameCount();
            s_game = g;
        }
        const std::shared_ptr<const ModConflictSet> conflicts = mod_conflicts_get(g);
        for (size_t i = 0; i < ml[g].size(); i++) {
            const ModItem &m = ml[g][i];
            ImGui::PushID((int)i + 8000);
            if (running) ImGui::BeginDisabled();
            bool on = m.enabled;
            if (ImGui::Checkbox("##on", &on)) { mods_set_enabled(a, g, m.folder, on); changed = true; }
            ui_tip(k_modsTip);
            ImGui::SameLine();
            std::string line = m.name + (m.version.empty() ? "" : "  " + m.version) + (m.author.empty() ? "" : "  -  " + m.author);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(line.c_str());
            if (!m.description.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", m.description.c_str());
            const float colX = g_rowX1 - ImGui::GetWindowPos().x + ImGui::GetScrollX() - bw * 2 - S(8);
            if (i > 0) { ImGui::SameLine(colX); if (th_button(tr("Up"), ImVec2(bw, T(26)), true, F_BODY)) { mods_move(a, g, m.folder, -1); changed = true; } }
            if (i + 1 < ml[g].size()) {
                ImGui::SameLine(colX + bw + S(8));
                if (th_button(tr("Down"), ImVec2(bw, T(26)), true, F_BODY)) { mods_move(a, g, m.folder, 1); changed = true; }
            }
            if (running) ImGui::EndDisabled();
            // Gears 3: what the game will make of it (mods.cpp apply_mod_rules)
            // 0.6.4: built from translated texts with gaps (trf); lamp_line's own tr() then finds no key and leaves them
            if (m.enabled && !m.problem.empty()) lamp_line(3, trf("Left out by the game: {1}", { m.problem }));
            else if (m.enabled && !m.campaign.empty()) lamp_line(1, m.campaign);
            if (m.textures) lamp_line(m.enabled ? 1 : 0, m.textures == 1 ? tr(std::string("Texture pack: 1 texture"))
                                                                         : trf("Texture pack: {1} textures", { std::to_string(m.textures) }));
            for (const std::string &n : m.notes) ui_note("mod.ini: " + n, col::amber);
            // KiltedKernel: the files it shares with other ticked mods (mod_conflicts.h) - the first, how many more, and
            // all of them with their paths on hover (the FABRICATOR's LIBRARY has a line each)
            if (const ModConflicts *c = m.enabled && conflicts ? conflicts->find(m.folder) : nullptr) {
                std::vector<std::pair<const ModConflictPair *, int>> v;
                for (const ModConflictPair &p : c->replaced_by) v.push_back({ &p, 0 });
                for (const ModConflictPair &p : c->tex_loses) v.push_back({ &p, 2 });
                for (const ModConflictPair &p : c->replaces) v.push_back({ &p, 1 });
                for (const ModConflictPair &p : c->tex_wins) v.push_back({ &p, 3 });
                if (!v.empty()) {
                    std::string t = mod_conflict_text(*v[0].first, v[0].second);
                    if (v.size() > 1) t += "  " + trf("(+{1} more)", { std::to_string(v.size() - 1) });
                    lamp_line(2, t);   // (an amber lamp, as the tab's other lines about a mod)
                    if (ImGui::IsItemHovered()) {   // file names: TextUnformatted only
                        ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(S(640), FLT_MAX));
                        ImGui::BeginTooltip();
                        const size_t kMax = 6;   // (then "and N more": the LIBRARY has a line each)
                        for (size_t k = 0; k < v.size() && k < kMax; k++) {
                            if (k) ImGui::Dummy(ImVec2(0, S(4)));
                            ImGui::TextUnformatted(mod_conflict_text(*v[k].first, v[k].second).c_str());
                            for (const std::string &x : mod_conflict_tip(*v[k].first, v[k].second)) ImGui::TextUnformatted(x.c_str());
                        }
                        if (v.size() > kMax) {
                            ImGui::Dummy(ImVec2(0, S(4)));
                            ImGui::TextUnformatted(trf("and {1} more - see the FABRICATOR's LIBRARY", { std::to_string(v.size() - kMax) }).c_str());
                        }
                        ImGui::EndTooltip();
                    }
                }
            }
            ImGui::PopID();
        }
        ImGui::Dummy(ImVec2(0, S(4)));
        if (running) ImGui::BeginDisabled();
        if (small_button("Add a mod (.zip)...")) {
            std::string p = pick_file(L"Choose a mod's .zip", L"Zip files\0*.zip\0All files\0*.*\0");
            std::string err;
            std::vector<std::string> left;
            if (!p.empty()) {
                if (mods_add_zip(a, g, p, err, &left)) {
                    std::string msg = "The mod is added and ticked.";
                    if (!left.empty()) {   // the program files not unpacked: the first 5 names, then how many more
                        msg += " Left out: ";
                        for (size_t i = 0; i < left.size() && i < 5; i++) {
                            const size_t cut = left[i].find_last_of("\\/");
                            msg += (i ? ", " : "") + (cut == std::string::npos ? left[i] : left[i].substr(cut + 1));
                        }
                        if (left.size() > 5) msg += " and " + std::to_string(left.size() - 5) + " more";
                    }
                    set_message(a, msg, false);
                }
                else set_message(a, err, true);
                changed = true;
            }
        }
        ui_tip(ml[g].empty() ? k_noModsTip : k_modsTip);
        if (running) ImGui::EndDisabled();
        ImGui::SameLine();
        if (small_button("Mods folder")) { make_dirs(mods_dir(g)); open_folder(a, mods_dir(g)); }
        ui_tip(k_noModsTip);
        ImGui::SameLine();
        if (small_button("More in FABRICATOR")) {   // the local mod manager: add a folder, update, uninstall, package
            if (std::any_of(a.dirty, a.dirty + G_COUNT, [](bool x) { return x; })) settings_save(a);
            fab_library_set_game(g);
            a.fabTab = 0; a.zoomTo = SCR_FABRICATOR; a.zoomStart = ImGui::GetTime(); a.barSel = -1;
        }
        ui_tip("Update, uninstall and package mods, and add a mod's folder.");
        if (changed) { mlAt[g] = 0; env_refresh(a, g); }
    }
}

// 0.6.4 (Shagg 16 Nov: "the saves button should be under the gameplay tab"): import, back up and open the saves, and a
// line when saves copied in by hand are waiting (save_import::find_misplaced) with a button that brings them in.
// Shagg 23 Nov (docs/logging.md): the logging level (option LogLevel, one value for all games) and the bug-report zip -
// the last play's log, args / options, system report, crash files and screenshots in one zip under <COGBox>\reports,
// with user names, PC name, gamertags and public IP addresses masked. Nothing is uploaded.
static void bug_report_section(App &a, int g)
{
    const GameDef &d = game_def(g);
    const gs::Option *lv = gs::find_option((gs::Game)g, "LogLevel");
    ui_section("BUG REPORTS");
    if (lv) option_row(a, g, *lv);
    if (lv && a.cur[g].i("LogLevel") == 2 && gs::available(*lv, (gs::Game)g, gs::effective_version((gs::Game)g, a.cur[g], a.env[g]),
                                                           a.cur[g], a.env[g]).ok)
        ui_note("Everything: the game runs slower and writes large files (up to a few hundred MB). Keep the play short - "
                "just long enough to show the bug. It goes back to Detailed after one play.");
    if (small_button("Collect logs for a bug report")) {
        const std::string s = newest_session(g);
        std::string zip, err;
        if (a.run.proc && a.run.game == g) set_message(a, std::string(d.name) + " is running - close it first, then collect the logs.", true);
        else if (s.empty()) set_message(a, std::string("No play of ") + d.name + " yet - play once, then collect the logs.", false);
        else if (make_report(a, g, s, "", zip, err, true)) {
            shell_select(zip);
            set_message(a, "Logs collected: " + shown_path(a, zip) + ". Nothing was sent - attach the zip to your GitHub ticket.", false);
        } else set_message(a, "Couldn't collect the logs: " + err, true);
    }
    ui_tip("One zip in COGBox's reports folder with the last play's log, arguments, settings, PC description, crash files "
           "and screenshots. Your user name, PC name, gamertags and internet addresses are masked; no saves, no game files. "
           "Nothing is uploaded.");
}

static void saves_section(App &a, int g)
{
    const GameDef &d = game_def(g);
    const bool busy = a.job.state.load() == 1, running = a.run.proc != nullptr;
    ui_section("SAVES");
    // 0.6.1 (Shagg 13 Nov): the player's own saves from Xenia or an Xbox 360 (save_import.cpp)
    if (small_button("Import saves...")) {
        if (running || busy) set_message(a, running ? std::string(d.name) + " is running - close it first." : std::string("COGBox is busy - try again when it's done."), true);
        else {
            const std::string from = pick_folder(L"Choose your Xenia content folder, or the Content folder copied from your Xbox 360 (not a whole drive)");
            if (!from.empty()) import_saves_from(a, g, from);
        }
    }
    ui_tip("Brings your own saves of this game in from Xenia (its content folder) or from an Xbox 360 (the Content folder "
           "copied from the console's USB stick or hard disk). Saves it replaces are kept in a folder beside them.");
    ImGui::SameLine();
    if (small_button("Back up saves")) {
        if (running) set_message(a, std::string(d.name) + " is running - close it first, so the save is complete.", true);
        else if (!any_files(game_user_dir(g))) set_message(a, std::string(d.name) + " has no saves here yet.", false);
        else ask(a, "backup", g, "Back up saves", std::string("Put a copy of ") + d.name + (a.wine ? "'s saves in a zip in COGBox's backups folder?" : "'s saves in a zip on your desktop?"), { "Back up", "Cancel" });
    }
    ImGui::SameLine();
    if (small_button("Open saves folder")) { make_dirs(game_user_dir(g)); open_folder(a, game_user_dir(g)); }
    const std::vector<std::filesystem::path> found = misplaced_saves(a, g);
    if (!found.empty()) {
        lamp_line(2, trf("Saves copied into the saves folder by hand that the game can't use as they are: {1}.", { std::to_string(found.size()) }));
        if (small_button("Bring them in")) {
            if (running || busy) set_message(a, running ? std::string(d.name) + " is running - close it first." : std::string("COGBox is busy - try again when it's done."), true);
            else import_misplaced_saves(a, g);
        }
        ui_tip("Moves them into place the way Import saves does (Xbox 360 packages unpacked, the game's progress taken "
               "from a profile). What you copied is kept as it was, in a folder beside the saves folder.");
    }
}

static void about_tab(App &a, int g)
{
    const GameDef &d = game_def(g);
    GameState &st = a.st[g];
    bool busy = a.job.state.load() == 1, running = a.run.proc != nullptr;
    ui_columns([&](int side) {   // 0.6.5: YOUR COPY on the left, the rest on the right (0.7.3: COGBox's own on the COGBOX tab)
    if (side != 1) {

    // ---- YOUR COPY: game files, title update, port (the folders are in the tooltips)
    ui_section("YOUR COPY");
    // 0.7.3 (About tab clean-up, step 2): one status line; the folders, versions and program file are behind Details
    static bool showDetails[G_ALL] = {};
    const bool untested = (!st.dataDir.empty() && !st.xexMatch && !st.xexConfirmed) || (!st.updateDir.empty() && !st.xexpMatch && !st.xexpConfirmed);
    if (!st.dataDir.empty() && !st.updateDir.empty() && !st.exe().empty())
        lamp_line(untested ? 2 : 1, untested ? "Ready to play - untested copy (it may work)" : "Ready to play - tested copy");
    if (st.dataDir.empty()) lamp_line(3, "Not added yet. Use Add your copy below (a disc image, a Games on Demand copy, or an extracted folder).");
    if (small_button(showDetails[g] ? "Hide details" : "Details")) showDetails[g] = !showDetails[g];
    const bool det = showDetails[g] || st.dataDir.empty() || st.updateDir.empty() || st.exe().empty() || untested;   // problems always show
    if (!st.dataDir.empty() && det) {
        // 0.4.6: the path and a two-word state on the line; the explanation is its tooltip
        lamp_line(st.xexMatch || st.xexConfirmed ? 1 : st.xexKnown ? 2 : 0,
                  std::string("Game files: ") + shown_path(a, st.dataDir) + (st.dataOwn ? "  (your own folder)" : "") +
                  (st.xexMatch ? "" : st.xexConfirmed ? "  -  confirmed works" : st.xexKnown ? "  -  untested version" : "  -  not checked yet"),
                  st.xexMatch ? "  -  the release the ports are made for"
                  : st.xexConfirmed ? "  -  an untested version you confirmed works"
                  : st.xexKnown ? "  -  an untested version: it may work, but you may experience problems" : "");
        if (st.xexKnown && !st.xexMatch && !st.xexConfirmed) {
            ImGui::PushID("works_xex");
            if (small_button("This version works")) confirm_works(a, g, false);
            ImGui::PopID();
        }
    }
    if (det) {   // 0.6.1 (Shagg 13 Nov): the versions COGBox is tested with
        const int rd = reported_working_count(g, false), ru = reported_working_count(g, true);
        std::string t = "Tested with " + tested_disc_text(g) + " and " + tested_update_text(g);
        if (rd || ru) {
            t += "; players have also reported ";
            if (rd) t += std::to_string(rd) + (rd == 1 ? " other copy of the game" : " other copies of the game");
            if (rd && ru) t += " and ";
            if (ru) t += std::to_string(ru) + (ru == 1 ? " other copy of the title update" : " other copies of the title update");
            t += " working";
        }
        ui_note(t + ".", col::dim);
    }
    if (st.updateDir.empty())
        lamp_line(2, std::string(d.updateName) + ": not added - required to play");   // title updates required (0.4.0)
    else if (det) {
        lamp_line(st.xexpMatch || st.xexpConfirmed ? 1 : 2, std::string(d.updateName) + ": " + shown_path(a, st.updateDir) +
                  (st.xexpMatch ? "" : st.xexpConfirmed ? "  -  confirmed works" : "  -  untested update"),
                  st.xexpMatch ? "" : st.xexpConfirmed ? "  -  an untested update you confirmed works" : "  -  an untested update: it may work, but problems are likely. Please don't report problems you get with it - use the expected update first");
        if (!st.xexpMatch && !st.xexpConfirmed) {
            ImGui::PushID("works_xexp");
            if (small_button("This update works")) confirm_works(a, g, true);
            ImGui::PopID();
        }
    }
    std::string exe = st.exe();
    // 0.2.0 (#3 / #7): name the file that is missing, so a screenshot says what's wrong
    if (det) lamp_line(exe.empty() ? 3 : 1, exe.empty() ? std::string("The port program is missing: expected ") + shown_path(a, join(join(game_root(g), *d.portTu ? d.portTu : d.portDisc), d.exeName)) +
#ifdef COGBOX_WIN32_SHIM   // COGBox-linux: port\gowN.exe is a link to the native game - name what really runs
                                                     " - open the AppImage again to put the program files back." :
                                                     "Native game: " + shown_path(a, std::filesystem::weakly_canonical(cogbox_fspath(exe)).string()));
#else
                                                     " - unzip the release again, keeping its folders." : "Port: " + shown_path(a, exe));
#endif
    // 0.2.0: downloadable content from the player's own console; one compact list under the copy
    const std::vector<DlcItem> &dl = dlc_list(g);
    int dupes = 0;
    for (size_t i = 0; i < dl.size(); i++) {
        ImGui::PushID((int)i + 7000);
        // GitHub #283: a package another installed one already covers (same files, same contents) is marked
        const bool dup = !dl[i].dupOfName.empty();
        dupes += dup;
        // 0.6.5 (Shagg): the name on one line, its package id under it, and Remove at the right in the middle of the two
        const char *remove = tr("Remove");
        const float bw = std::max(T(90), F_BODY->CalcTextSizeA(FS(F_BODY), FLT_MAX, 0, remove).x + S(28)), bh = T(26);
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        const float lineH = ImGui::GetTextLineHeight();
        th_lamp(ImGui::GetWindowDrawList(), ImVec2(p0.x + S(10), p0.y + lineH * 0.55f), S(4.5f), dup ? 2 : 1);   // GitHub #443: as lamp_line
        ImGui::SetCursorScreenPos(ImVec2(p0.x + S(24), p0.y));
        ImGui::BeginGroup();
        ImGui::PushTextWrapPos(row_wrap_x() - bw - S(12));
        ImGui::TextUnformatted(tr(dl[i].title + (dup ? "  -  duplicate of \"" + dl[i].dupOf + "\" - can be removed" : "")).c_str());
        if (dl[i].title != dl[i].name) {
            ImGui::PushFont(F_SMALL, FS(F_SMALL));
            ImGui::PushStyleColor(ImGuiCol_Text, col::dim);
            ImGui::TextUnformatted(("(" + dl[i].name + ")").c_str());
            ImGui::PopStyleColor();
            ImGui::PopFont();
        }
        ImGui::PopTextWrapPos();
        ImGui::EndGroup();
        if (dup) ui_tip("Everything in this package is also in the other one, with the same contents, so the game gets the same items "
                        "twice (for example the same skin twice). Removing it removes only COGBox's unpacked copy - your package file "
                        "is not touched.");
        const ImVec2 t0 = ImGui::GetItemRectMin(), t1 = ImGui::GetItemRectMax();
        const float by = std::max(p0.y, (t0.y + t1.y) * 0.5f - bh * 0.5f);
        ImGui::SetCursorScreenPos(ImVec2(g_rowX1 - bw, by));
        const bool off = busy || running || dlc_dupes_running();   // r25: not while the duplicate check reads the files
        if (off) ImGui::BeginDisabled();
        if (th_button(remove, ImVec2(bw, bh), true, F_BODY)) dlc_remove_ask(a, g, dl[i]);
        if (off) ImGui::EndDisabled();
        ImGui::SetCursorScreenPos(ImVec2(p0.x, std::max(t1.y, by + bh) + ImGui::GetStyle().ItemSpacing.y));
        ImGui::Dummy(ImVec2(0, 0));
        ImGui::PopID();
    }
    if (dl.size() > 1 && dlc_dupes_checking(g)) lamp_line(0, "Checking for duplicates...");   // r22 R1: on a worker thread
    else if (dupes) {   // GitHub #283: all of them in one go
        if (busy || running) ImGui::BeginDisabled();
        if (small_button("Remove duplicates")) dlc_remove_dupes_ask(a, g);
        if (busy || running) ImGui::EndDisabled();
    }
    // 0.4.6: drag and drop is the only way to add a copy, title update or DLC
    ImGui::Dummy(ImVec2(0, S(2)));
    ui_note("To add or replace your copy or the title update, drag and drop it onto this window.", col::amber);
    ui_tip("To add downloadable content, drag and drop the package onto this window.");
    {   // proton049 / 0.6.1: for everyone - where dragging doesn't work, pick or paste instead
        ImGui::Dummy(ImVec2(0, S(2)));
        linux_copy_buttons(a, g_rowX1);   // GitHub #443: wrapped in the column
    }

    }
    if (side != 0) {
    // ---- FOLDERS: folders, saves, shaders and desktop shortcuts
    ui_section("FOLDERS");
    if (small_button("Saves")) { make_dirs(game_user_dir(g)); open_folder(a, game_user_dir(g)); }
    ImGui::SameLine();
    if (small_button("Logs")) { make_dirs(game_logs_dir(g)); open_folder(a, game_logs_dir(g)); }
    // (0.6.4, Shagg 16 Nov: Back up saves and Import saves are on the Gameplay tab now - saves_section)
    ImGui::SameLine();
    if (small_button("Clear shaders...")) {
        if (!dir_exists(game_shader_dir(g))) set_message(a, std::string(d.name) + " has no saved shaders to clear.", false);
        else ask(a, "clearshaders", g, "Clear shaders",
                 std::string("Clear the saved shaders and pipelines of ") + d.name + "?\n\nThe next start builds them again, so expect "
                 "stutter and pop-in the first time, as on a new PC. The folder is set aside (renamed), not deleted.", { "Clear", "Cancel" });
    }
    // 0.2.0: desktop shortcuts - COGBox itself, and this game (it opens COGBox and starts the game)
    static const char *k_pinTip = "To pin one to the taskbar or Start, right-click the shortcut and choose Pin (Windows doesn't let programs do that themselves).";
    // 0.6.2 Proton / CrossOver review: under Wine a .lnk lands on Wine's own desktop inside the prefix / bottle, which the
    // player never sees - say how to get a one-game entry instead
#ifdef COGBOX_WIN32_SHIM   // COGBox-linux: the shortcut buttons below make .desktop launchers - no Wine advice
    const bool wineShortcutNotes = false;
#else
    const bool wineShortcutNotes = a.wine;
#endif
    if (wineShortcutNotes && a.mac)
        ui_note(std::string("Desktop shortcuts: in CrossOver, use Run Command, add --play ") + d.key + " after CogBox.exe and choose Save Command as a Launcher - it starts this game straight away.");
    else if (wineShortcutNotes)
        ui_note(std::string("Desktop shortcuts: add CogBox.exe to Steam again and set its Launch Options to --play ") + d.key + " - it starts this game straight away.");
    else if (small_button("Desktop shortcut: COGBox")) {
        std::string err;
        if (make_shortcut("COGBox", "", "Gears of War native PC ports - launcher", err)) set_message(a, "A COGBox shortcut is on your desktop.", false);
        else set_message(a, "The shortcut couldn't be made: " + err, true);
    }
    if (!a.wine) {
        ui_tip(k_pinTip);
        ImGui::SameLine();
        const std::string label = std::string("Desktop shortcut: ") + d.name;
        if (small_button(label.c_str())) {
            std::string err;
            if (make_shortcut(d.name, std::string("--play ") + d.key, std::string("Play ") + d.name + " through COGBox", err))
                set_message(a, std::string("A ") + d.name + " shortcut is on your desktop.", false);
            else set_message(a, "The shortcut couldn't be made: " + err, true);
        }
        ui_tip(k_pinTip);
    }

    // ---- PROBLEMS: report, what to test, issues, reset
    ui_section("PROBLEMS");
    if (small_button("Report a problem")) {
        std::string s = newest_session(g);
        if (s.empty()) set_message(a, std::string("No play of ") + d.name + " yet - play once, then make the report.", false);
        else if (!a.ini.geti("Notices", "ReportExperimentalNever", 0)) {   // Shagg 31 Oct: experimental settings off first
            ask(a, "reportexp", g, "Before you make the report",
                "Experimental settings (FSR / DLSS, frame generation and others) are for "
                "testing, not for regular play - for the smoothest play, use settings that aren't marked experimental.\n\n"
                "Please turn every experimental setting off, play again and then make the report - unless the report is "
                "about one of those settings. The report lists the experimental settings that were on.",
                { "Make the report", "Cancel" });
            a.modal.check = "Don't show this again";
            a.modal.data = s;
        } else report_now(a, g, s);
    }
    ui_tip("A problem report is one zip on your desktop with the last play's log, the settings and a description of this PC "
              "(no saves, no game files; your Windows user name is taken out). Nothing is sent - attach it to a GitHub ticket.");
    // Shagg 31 Oct: what this release needs players to test (k_helpTest, top of this file) - now a dialog
    {
        std::string list;
        for (const HelpTest &h : k_helpTest) if (h.games & (1u << g)) list += std::string("\n  -  ") + tr(h.text);
        if (!list.empty()) {
            ImGui::SameLine();
            if (small_button("What to test..."))
                ask(a, "helptest", g, "HELP US TEST",
                    std::string(tr("We're still tracking these down. If one of them happens to you, press Report a problem (below) - that is all "
                                   "we need.")) + "\n" + list, { "Close" });
        }
    }

    }
    });
}


// 0.7.3 (Shagg 12:05: "the About tab is still cluttered and unorganized"): COGBox's own things - the version and the
// update, Discord / GitHub, Linux / Steam Deck / Mac, the launcher's settings, reset, licences - moved off every game's
// ABOUT tab onto their own COGBOX tab, so ABOUT shows only this game (its copy, DLC, folders, problem report).
static void cogbox_tab(App &a, int g)
{
    bool running = a.run.proc != nullptr;
    ui_columns([&](int side) {   // COGBOX and the system on the left, SETTINGS and LICENCES on the right
    if (side != 1) {

    // ---- COGBOX: the version and the update
    ui_section("COGBOX");
    std::string newer = update_newer();
    if (!newer.empty()) {
        lamp_line(2, "COGBox " + newer + " is out (this is " COGBOX_VERSION ").");
        float p = 0; std::string err;
        int s = update_install_state(&p, &err);
        if (s == 1 || s == 2) ImGui::ProgressBar(p, ImVec2(g_rowX1 - ImGui::GetCursorScreenPos().x, 0), tr(s == 1 ? "Downloading..." : "Unpacking..."));
        else if (s == 3) { static bool rs = false; if (!rs) { rs = true; if (update_restart()) a.quit = true; } else if (small_button("Restart COGBox")) { if (update_restart()) a.quit = true; } }   // 0.2.2: by itself
        else {
            if (s == -1) lamp_line(3, err);
            if (small_button("Update")) {
                if (running) set_message(a, "Close the game first.", true); else update_install_start(newer);
            }
            ImGui::SameLine();
            if (small_button("Release page")) shell_open(update_page());
        }
#ifdef COGBOX_WIN32_SHIM   // 0.7.2 (Shagg): the native Linux build updates its AppImage itself (linux_stubs.cpp)
    } else if (true) {
        if (update_managed_elsewhere()) lamp_line(1, "COGBox " COGBOX_VERSION " (native Linux) - RecompLauncher keeps it up to date.");
        else if (!a.ini.geti("Updates", "Check", 1)) lamp_line(0, "COGBox " COGBOX_VERSION " (native Linux) - checking for updates is off.");
        else if (!update_checked()) lamp_line(0, "COGBox " COGBOX_VERSION " (native Linux) - checking for updates...");
        else if (update_unreached()) lamp_line(2, "COGBox " COGBOX_VERSION " (native Linux) - couldn't check for updates (GitHub didn't answer).");
        else lamp_line(1, "COGBox " COGBOX_VERSION " (native Linux) - the latest version.");
        if (small_button("Releases")) shell_open(update_page());
        ImGui::SameLine();
#endif
    } else if (update_managed_elsewhere()) {   // 0.7.0: RECOMPLAUNCHER=1 or a recompdata folder
        lamp_line(1, "COGBox " COGBOX_VERSION " - RecompLauncher keeps it up to date.");
        // safety audit: a player who left RecompLauncher still has its folder - say how to get COGBox's own updates back
        if (update_managed_by_folder()) lamp_line(1, "Not using RecompLauncher any more? Delete the recompdata folder beside CogBox.exe and COGBox updates itself again.");
    }
    else if (!a.ini.geti("Updates", "Check", 1)) lamp_line(0, "COGBox " COGBOX_VERSION " - checking for updates is off.");
    // 0.7.2 (review): a failed check no longer reads as "the latest"
    else if (!update_checked()) lamp_line(0, "COGBox " COGBOX_VERSION " - checking for updates...");
    else if (update_unreached()) lamp_line(2, "COGBox " COGBOX_VERSION " - couldn't check for updates (no update server answered). The log has the details.");
    else lamp_line(1, "COGBox " COGBOX_VERSION " - the latest version.");
    // to-do list 25 Nov (Discord, first step): the community link the README has, in one place (no account, no SDK)
    if (small_button("Discord community")) shell_open("https://discord.gg/Y6qGbzBKQZ");
    ui_tip("The COGBox Discord: people to play with, help and news. Opens in your web browser.");
    ImGui::SameLine();
    if (small_button("Open the tickets on GitHub")) shell_open(kTicketsUrl);


    // ---- proton049: LINUX / STEAM DECK - what COGBox found
    if (a.wine) {
        ui_section(a.proton.steamDeck ? "STEAM DECK" : a.mac ? "MAC (CROSSOVER)" : "LINUX");   // 0.6.2 review: not "LINUX" on a Mac
#ifdef COGBOX_WIN32_SHIM   // COGBox-linux: the launcher and the games run natively (the Win32 layer only answers as Wine)
        lamp_line(1, std::string("Native Linux build - no Wine or Proton") +
                     (a.proton.distro.empty() ? std::string() : ", " + a.proton.distro) + (a.proton.gamescope ? ", Game Mode (gamescope)" : ""));
#else
        lamp_line(a.proton.proton || a.mac ? 1 : 2, std::string(tr("Running through")) + " " + proton::summary(a.proton),
                  a.proton.proton || a.mac ? "" : "plain Wine: COGBox is tested with Steam's Proton (see the README's Linux and Steam Deck section)");
#endif
        // 0.7.0 (Shagg): the "Use recommended Steam Deck / Proton settings" button is gone - the README lists them
    }


    }
    if (side != 0) {
    // ---- SETTINGS: COGBox's own (the explanations are tooltips on the labels)
    ui_section("SETTINGS");
    {   // 0.2.0: COGBox's language
        const auto &L = languages();
        const std::string cur = a.ini.get("Launcher", "Language").empty() ? "auto" : a.ini.get("Launcher", "Language");
        std::string shown = std::string(tr("Automatic")) + " (" + tr("Windows' language") + ")";
        for (const Language &l : L) if (l.code == cur) shown = l.name;
        row_label("Language", tr("Translations are written by the project; corrections are welcome in a GitHub ticket."), true);
        ImGui::SetNextItemWidth(g_ctrlW);
        if (ImGui::BeginCombo("##lang", shown.c_str())) {
            if (ImGui::Selectable((std::string(tr("Automatic")) + " (" + tr("Windows' language") + ")").c_str(), cur == "auto")) {
                a.ini.set("Launcher", "Language", "auto"); a.ini.save(); i18n_load("auto");
            }
            for (const Language &l : L)
                if (ImGui::Selectable(l.name.c_str(), cur == l.code)) { a.ini.set("Launcher", "Language", l.code); a.ini.save(); i18n_load(l.code); }
            ImGui::EndCombo();
        }
    }
    static const char *k_winTip = "COGBox draws its own minimise, maximise and close buttons in the top-right corner; drag the strip beside them to move the window.";
    bool fs = a.fullscreen;   // job 523
    if (ImGui::Checkbox(tr("Fullscreen (F11, or LT + RT together)"), &fs)) set_fullscreen(a, fs);
    ImGui::SameLine(0, S(24));
    wrap_if_no_room(ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x +
                    ImGui::CalcTextSize(tr("Borderless window (no title bar)")).x);   // 0.6.5: else on its own line
    bool bl = a.borderless;   // job 523
    if (ImGui::Checkbox(tr("Borderless window (no title bar)"), &bl)) set_borderless(a, bl);
    ui_tip(k_winTip);
    if (!update_managed_elsewhere()) {   // review E (L1): RecompLauncher keeps COGBox up to date - the box would do nothing
        bool chk = a.ini.geti("Updates", "Check", 1) != 0;
        if (ImGui::Checkbox(tr("Check GitHub for a newer COGBox at start"), &chk)) { a.ini.seti("Updates", "Check", chk ? 1 : 0); a.ini.save(); }
        ui_tip("Only the release page's address is asked for; nothing about you or this PC is sent.");
    }
    bool askq = ask_before_closing(a.ini);   // GitHub #443 ([Launcher] AskQuit; PR #444's text)
    if (ImGui::Checkbox(tr("Ask before closing COGBox"), &askq)) { a.ini.seti("Launcher", "AskQuit", askq ? 1 : 0); a.ini.save(); }
    ui_tip("EXIT, Esc and Start on the library ask \"Close COGBox?\" first. Off: they close COGBox at once. While a game is running "
           "COGBox can't be closed from there either way.");

    // 0.7.3 (Shagg 12:05, About tab clean-up): resets every game, so it sits with COGBox's own settings, not under PROBLEMS
    if (small_button("Reset settings to defaults...")) ask(a, "reset", g, "Reset to defaults", "Put every setting of every game back to its default? Your saves are not touched.", { "Reset", "Cancel" });

    // ---- LICENCES (0.4.8): the third-party terms, and NVIDIA's attribution for DLSS / DLSS Frame Generation / Reflex
    // (NVIDIA RTX SDKs License 7.1(b): attribute the SDK in the application's about box)
    ui_section("LICENCES");
    ui_note("COGBox is MIT-licensed. Libraries, fonts and vendor SDKs come under their own terms, in the licenses folder.");
    // 0.4.9: credits for the vendor upscaler / frame-generation SDKs (NVIDIA RTX SDKs License 6.1(b) / 7.1(b): text only,
    // no logos). The label is translated (lang files); the credit and trademark sentences stay English on purpose: they are
    // not in the lang files, so tr() returns them as they are.
    ui_note("Upscaling and frame generation technology:");
    ui_note("NVIDIA\u00AE DLSS \u2014 Uses NVIDIA DLSS technology (the NVIDIA DLSS SDK, the NVIDIA Streamline SDK and the NVIDIA Reflex SDK). "
            "NVIDIA, GeForce RTX, DLSS and Reflex are trademarks of NVIDIA Corporation.");
    ui_note("AMD FidelityFX\u2122 Super Resolution (FSR) \u2014 Uses AMD FidelityFX FSR technology (AMD FidelityFX SDK). "
            "AMD, FidelityFX and FSR are trademarks of Advanced Micro Devices, Inc.");
    if (small_button("Licences folder")) {
        const std::string ld = join(exe_dir(), "licenses");
        if (dir_exists(ld)) open_folder(a, ld); else set_message(a, "The licenses folder is missing - unzip the release again.", true);
    }
    }
    });
}

// ---- the settings tabs' groups (presentation only: which heading an option shows under) -------------------------------
struct TabGroups { const char *heading[5]; const char *const *ids[5]; int column[5]; };   // 5: AUDIO (23 Nov)   // column: 0.6.5, two-column page
static const char *const k_dispScreen[] = { "Fullscreen", "WindowSize", "Monitor", "Ultrawide", "AspectRatio", "HideNotes", nullptr };
static const char *const k_dispFrames[] = { "Vsync", "FrameCap", "FpsMode", nullptr };
static const char *const k_dispPicture[] = { "HDR", "PaperWhite", "Peak", nullptr };
static const char *const k_gfxQuality[] = { "GraphicsCard", "Api", "WineApi", "Preset", "Resolution", "AAMode", "DlssModel", "Sharpening", "UpscaleFilter", "Sharpen", "SceneMode", "FrameGen", nullptr };   // GitHub #496: Sharpening
static const char *const k_gfxDetail[] = { "Aniso", "Trilinear", "MipFade", "Pool", "TexCache", "DrawDist", "MeshLod", "ShadowDetail", "DynamicShadows", "AO", nullptr };
static const char *const k_gfxCamera[] = { "MotionBlur", "DoF", "Bloom", "FilmGrain", "Shake", "ShakeWalk", "Fov", nullptr };
static const char *const k_ctlPad[] = { "PadLayout", "ClassicButtons", "Vibration", "AdaptiveTriggers", "TriggerRumble", "PadPrompts", "PromptStyle", "DeadZoneL", "DeadZoneR", "LowLag", nullptr };
static const char *const k_ctlMouse[] = { "Mnk", "Sens", "AimTurn", "WalkMode", nullptr };
static const char *const k_playGame[] = { "Lang", "VoiceLang", "SkipLogos", nullptr };
static const char *const k_playPlayers[] = { "Players", "SplitLayout", "PlayerDevice1", "PlayerDevice2", "PlayerDevice3", "PlayerDevice4", "SystemLink", "PeerIps", nullptr };
static const char *const k_playExtras[] = { "OriginalUnlocks", "Mutators", nullptr };
static const char *const k_playCheats[] = { "CheatGod", "CheatWeapons", "CheatSpeed", "CheatHud", "Cheats", nullptr };   // GitHub #342
static const char *const k_audOutput[] = { "AudioDevice", "AudioChannels", nullptr };   // GitHub #425
static const char *const k_audVolume[] = { "AudioMusic", "AudioEffects", "AudioDialogue", "NightMode", "Mute", nullptr };   // Shagg 23 Nov: the game's own sliders here too
static const char *const k_achPopups[] = { "AchievementStyle", "AchievementColour", "AchievementPosition", "AchievementSound",
                                           "HideAchievementPopups", nullptr };   // PR #187
static const char *const k_none[] = { nullptr };
static const TabGroups k_groups[6] = {   // one per gs::Tab, in its order
    { { "SCREEN", "FRAME RATE", "PICTURE", nullptr }, { k_dispScreen, k_dispFrames, k_dispPicture, k_none }, { 0, 1, 1, 0 } },
    { { "QUALITY", "DETAIL", "CAMERA AND EFFECTS", nullptr }, { k_gfxQuality, k_gfxDetail, k_gfxCamera, k_none }, { 0, 1, 0, 0 } },
    { { "CONTROLLER", "KEYBOARD AND MOUSE", nullptr, nullptr }, { k_ctlPad, k_ctlMouse, k_none, k_none }, { 0, 0, 0, 0 } },
    { { "GAME", "PLAYERS", "EXTRAS", "CHEATS" }, { k_playGame, k_playPlayers, k_playExtras, k_playCheats }, { 0, 0, 1, 1 } },
    { { "OUTPUT", "VOLUME", nullptr, nullptr }, { k_audOutput, k_audVolume, k_none, k_none }, { 0, 0, 0, 0 } },
    { { "ACHIEVEMENT POPUPS", nullptr, nullptr, nullptr }, { k_achPopups, k_none, k_none, k_none }, { 0, 0, 0, 0 } },
};

// ---- the page --------------------------------------------------------------------------------------------------------
// the tabs before SOCIAL are gs::Tab's, in its order (GitHub #425: AUDIO); app.h names the ones after (kTabSocial ...)
static const char *k_tabs[] = { "DISPLAY", "GRAPHICS", "CONTROLS", "GAMEPLAY", "AUDIO", "ACHIEVEMENTS", "SOCIAL", "MODS", "ABOUT", "COGBOX" };
static const int k_tabCount = kTabCount;
static const int k_tabSocial = kTabSocial;   // social step 3
static const int k_tabMods = kTabMods;       // ABOUT is the last
static_assert(sizeof k_tabs / sizeof k_tabs[0] == kTabCount, "a tab name for each tab");

static std::string summary(App &a, int g)
{
    gs::Game G = (gs::Game)g;
    auto choice_text = [&](const char *id) -> std::string {
        const gs::Option *o = gs::find_option(G, id);
        if (!o || o->choices.empty()) return "";
        int i = std::max(0, std::min((int)o->choices.size() - 1, a.cur[g].has(id) ? a.cur[g].i(id) : (int)o->def));
        std::string s = o->choices[i];
        size_t par = s.find(" (");
        return par == std::string::npos ? s : s.substr(0, par);
    };
    std::string s = choice_text("Resolution");
    std::string fps = choice_text("FrameCap"), pr = choice_text("Preset"), aa = choice_text("AAMode");
    if (!fps.empty()) s += "   |   " + fps + (fps == "Unlimited" ? "" : " fps");
    if (!aa.empty() && aa != "Off") s += "   |   " + aa;
    if (!pr.empty()) s += "   |   " + pr;
    return tr(s);   // 0.2.0
}

void page_draw(App &a, ImVec2 size)
{
    int g = a.page;
    const GameDef &d = game_def(g);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    // 0.6.5 (Shagg): the bigger window - the panel reaches to about 40 px from each side (it used to stop at 980 wide)
    float pw = std::min(size.x - S(100), S(1540)), ph = std::min(size.y - S(40), S(940));
    ImVec2 p0((size.x - pw) * 0.5f, (size.y - ph) * 0.5f), p1(p0.x + pw, p0.y + ph);
    // see-through so the game's art shows, dark enough behind the text to read it (Shagg 18:41)
    th_plate(dl, p0, p1, S(18), false, 0.45f);
    th_plate_fill(dl, ImVec2(p0.x + S(6), p0.y + S(6)), ImVec2(p1.x - S(6), p1.y - S(6)), S(14), U(ImVec4(0.02f, 0.025f, 0.03f, 0.30f)));

    // header: the box, the name, the lamps
    float hh = std::max(S(108), S(22) + FS(F_TITLE) + FS(F_BODY) + S(16));
    draw_box(a, g, ImVec2(p0.x + S(60), p0.y + S(64)), S(92), -12, 1.0f, false);
    dl->AddText(F_TITLE, FS(F_TITLE), ImVec2(p0.x + S(112), p0.y + S(22)), U(col::text), d.name);
    std::string sub = a.st[g].ready == R_READY ? (a.st[g].useUpdate ? std::string(d.updateName) : "Disc version") : "Not ready to play";
    if (a.st[g].playSeconds > 0) sub += "   |   " + human_duration(a.st[g].playSeconds) + " " + tr("played");   // GitHub #499: one word is never a piece
    dl->AddText(F_BODY, FS(F_BODY), ImVec2(p0.x + S(114), p0.y + S(22) + FS(F_TITLE) + S(2)), U(col::dim), tr(sub).c_str());
    {
        struct L { int s; const char *t; } lamps[3] = {
            { a.st[g].dataDir.empty() ? 3 : a.st[g].xexMatch ? 1 : 2, "Game" },
            { a.st[g].updateDir.empty() ? (d.updateNeeded ? 2 : 0) : a.st[g].xexpMatch ? 1 : 2, "Update" },
            { a.padConnected ? 1 : 0, "Controller" } };
        float x = p1.x - S(24);
        for (int i = 2; i >= 0; i--) {
            lamps[i].t = tr(lamps[i].t);   // 0.2.0
            float tw = F_SMALL->CalcTextSizeA(FS(F_SMALL), FLT_MAX, 0, lamps[i].t).x;
            x -= tw;
            dl->AddText(F_SMALL, FS(F_SMALL), ImVec2(x, p0.y + S(28)), U(col::dim), lamps[i].t);
            th_lamp(dl, ImVec2(x - S(10), p0.y + S(28) + FS(F_SMALL) * 0.55f), S(4.5f), lamps[i].s);
            x -= S(30);
        }
    }

    // tabs
    float tx = p0.x + S(24), ty = p0.y + hh, tw = (pw - S(48)) / k_tabCount, tabH = T(30);
    for (int i = 0; i < k_tabCount; i++) {
        ImGui::SetCursorScreenPos(ImVec2(tx + i * tw, ty));
        if (th_tab(k_tabs[i], a.tab == i, ImVec2(tw - S(4), tabH))) a.tab = i;
    }
    // The controller and the bottom bar (Shagg 22:23): D-pad down past the last row goes to the bar (Play chosen); there
    // D-pad left / right or LB / RB choose Library, Save or Play, A presses it, D-pad up goes back to the rows. Dear
    // ImGui's own navigation is off while the bar is chosen (main.cpp) and the bar's buttons are not in it.
    // 0.6.3: not while the controller layout list waits for a button (pad_layout_section) - that press only sets the button
    const bool padCap = pad_capturing(a);
    bool padNav = a.padConnected && !a.modal.open && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) && a.zoomTo == SCR_PAGE && !padCap;
    if (!padNav || ImGui::IsMouseClicked(0)) a.barSel = -1;
    // B goes to the bar's Library button (Shagg 22:26), not straight back to the library: A there goes back, or move to
    // Save / Play. (A B that just closed a drop-down list was for the list, so it is left alone.)
    static bool popupLastFrame = false;
    bool padB = ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false);
    if (padNav && padB && !popupLastFrame) { a.barSel = 0; ImGui::SetNavCursorVisible(false); }
    popupLastFrame = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) || a.modal.open;
    {
        static ImGuiID downFrom = 0;
        static int downAt = -1;
        bool down = ImGui::IsKeyPressed(ImGuiKey_GamepadDpadDown) || ImGui::IsKeyPressed(ImGuiKey_GamepadLStickDown);
        if (padNav && a.barSel < 0) {
            // a down press that left the focus where it was: the last row - the next stop is the bar
            if (down) { downFrom = ImGui::GetFocusID(); downAt = ImGui::GetFrameCount(); }
            else if (downAt >= 0 && ImGui::GetFrameCount() >= downAt + 3) {
                if (ImGui::GetFocusID() == downFrom) { a.barSel = 2; ImGui::SetNavCursorVisible(false); }
                downAt = -1;
            }
        } else if (padNav) {
            downAt = -1;
            if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft) || ImGui::IsKeyPressed(ImGuiKey_GamepadLStickLeft) || ImGui::IsKeyPressed(ImGuiKey_GamepadL1)) a.barSel = std::max(0, a.barSel - 1);
            if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight) || ImGui::IsKeyPressed(ImGuiKey_GamepadLStickRight) || ImGui::IsKeyPressed(ImGuiKey_GamepadR1)) a.barSel = std::min(2, a.barSel + 1);
            if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadUp) || ImGui::IsKeyPressed(ImGuiKey_GamepadLStickUp)) { a.barSel = -1; ImGui::SetNavCursorVisible(true); }
        }
    }
    // LB / RB switch tabs while the bar is not chosen
    if (a.barSel < 0 && !padCap && ImGui::IsKeyPressed(ImGuiKey_GamepadL1)) a.tab = (a.tab + k_tabCount - 1) % k_tabCount;
    if (a.barSel < 0 && !padCap && ImGui::IsKeyPressed(ImGuiKey_GamepadR1)) a.tab = (a.tab + 1) % k_tabCount;
    {   // GitHub #425: the sound output devices are listed again whenever the AUDIO tab opens (a headset plugged in since)
        static int lastTab = -1, lastFrame = -10;
        if (ImGui::GetFrameCount() > lastFrame + 1) lastTab = -1;   // the page was closed in between
        if (a.tab == (int)gs::Tab::Audio && lastTab != a.tab) audio_devices_refresh(a);
        lastTab = a.tab; lastFrame = ImGui::GetFrameCount();
    }
    dl->AddLine(ImVec2(p0.x + S(24), ty + tabH), ImVec2(p1.x - S(24), ty + tabH), U(col::redHi, 0.7f), S(2));

    // the rows
    float barH = S(64);
    ImVec2 c0(p0.x + S(30), ty + tabH + S(10)), c1(p1.x - S(24), p1.y - barH - S(8));
    ImGui::SetCursorScreenPos(c0);
    ImGui::BeginChild("rows", ImVec2(c1.x - c0.x, c1.y - c0.y), ImGuiChildFlags_NavFlattened);
    ImGui::PushFont(F_BODY, FS(F_BODY) * k_rowText);
    g_ctrlW = T(270);   // 0.6.5 (Shagg): 10% narrower than the first two-column build
    g_labelW = std::min(S(500), (c1.x - c0.x) - g_ctrlW - S(40));
    g_rowX1 = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x - scrollbar_room() - S(16);   // GitHub #443: the same with or without a scrollbar
    g_sections = 0;
    if (a.tab < k_tabSocial) {
        gs::Tab want = (gs::Tab)a.tab;
        int shown = 0;
        // grouped under a few headings (k_groups). An option not in the table shows in its tab's first group, so a
        // new option in gears_settings is never hidden.
        {   // SDK patch 117: look for controllers again each time the Gameplay tab opens
            static int lastTab = -1;
            if (want == gs::Tab::Gameplay && lastTab != a.tab) cogbox::RefreshControllers();
            lastTab = a.tab;
        }
        std::vector<const gs::Option *> mine;
        for (const gs::Option &o : gs::options((gs::Game)g)) {
            if (o.tab != want) continue;
            if (o.id == "WineApi" && !a.env[g].wine) continue;   // Shagg 13:16: Proton / Wine only
            if (o.id == "LogLevel") continue;   // docs/logging.md: in its own BUG REPORTS section (bug_report_section)
            if (o.hidden) continue;             // TODO 24 Nov item 4: kept for saved settings only (DofScale)
            if (gs::native_hidden(o, a.env[g])) continue;   // COGBox-linux: never usable by a native game
            // SDK patch 117: a "Player N input" list for each player, only with 2 or more players (1 player: the game switches itself)
            if (o.id.compare(0, 12, "PlayerDevice") == 0 &&
                !gs::available(o, (gs::Game)g, gs::effective_version((gs::Game)g, a.cur[g], a.env[g]), a.cur[g], a.env[g]).ok) continue;
            mine.push_back(&o);
        }
        const TabGroups &tg = k_groups[(int)want];
        auto group_of = [&](const std::string &id) {
            for (int k = 0; k < 5 && tg.heading[k]; k++)
                for (const char *const *x = tg.ids[k]; *x; x++) if (id == *x) return k;
            return 0;
        };
        auto groups = [&](int side) {   // 0.6.5: k_groups' column for each heading (0 left, 1 right)
            for (int k = 0; k < 5 && tg.heading[k]; k++) {
                if (side >= 0 && tg.column[k] != side) continue;
                bool any = false;
                for (const gs::Option *o : mine) any |= group_of(o->id) == k;
                if (!any) continue;
                ui_section(tg.heading[k]);
                for (const gs::Option *o : mine) if (group_of(o->id) == k) {
                    option_row(a, g, *o);
                    shown++;
                    if (o->id == "PadLayout") pad_layout_section(a, g);   // 0.6.3: the Custom layout's buttons
                }
            }
        };
        if (want == gs::Tab::Achievements) {
            // 0.6.5 (Shagg): the popup settings at the top in two columns (the lists left, the switches right), the
            // achievements below them across the whole width (achievements_tab.cpp)
            if (tg.heading[0]) ui_section(tg.heading[0]);
            ui_columns([&](int side) {
                for (const gs::Option *o : mine) {
                    const int col = o->kind == gs::Kind::Bool ? 1 : 0;
                    if (side < 0 || col == side) { option_row(a, g, *o); shown++; }
                }
            });
            achievements_tab(a, g, g_labelW, g_ctrlW, g_rowX1);   // achievements part 4
        } else {
            ui_columns([&](int side) {
                groups(side);
                if (side != 0) {   // the tab's own sections go on the right
                    if (want == gs::Tab::Gameplay) saves_section(a, g);   // 0.6.4 (Shagg 16 Nov): saves on the Gameplay tab
                    if (want == gs::Tab::Gameplay) bug_report_section(a, g);   // Shagg 23 Nov: logging levels, docs/logging.md
                    if (want == gs::Tab::Controls) keys_section(a, g);   // 0.2.0; GitHub #154: per game
                    if (want == gs::Tab::Controls) window_key_section(a, g);   // 0.6.3, GitHub #316
                    if (want == gs::Tab::Graphics) detect_section(a, g);   // GitHub #488
                    if (want == gs::Tab::Graphics) dlss_file_section(a, g);   // 0.4.9
                    if (want == gs::Tab::Graphics) prepare_section(a, g);   // job 641
                }
            });
            if (!shown) ui_note("Nothing to set here yet.");
        }
    } else if (a.tab == k_tabSocial) social_tab(a, g, g_labelW, g_ctrlW, g_rowX1);   // social step 3
    else if (a.tab == k_tabMods) mods_tab(a, g);
    else if (a.tab == kTabAbout) about_tab(a, g);
    else cogbox_tab(a, g);   // 0.7.3: kTabCogbox
    side_stop_fallback(a.modal.open);   // GitHub #479: left / right next to a greyed row
    ImGui::PopFont();
    ImGui::EndChild();

    // the bar
    float by = p1.y - barH;
    dl->AddLine(ImVec2(p0.x + S(24), by), ImVec2(p1.x - S(24), by), U(col::edge, 0.35f), S(1));
    ImGui::SetCursorScreenPos(ImVec2(p0.x + S(24), by + S(12)));
    bool barA = a.barSel >= 0 && padNav && ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false);
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);   // the controller reaches the bar through a.barSel, not Dear ImGui
    if (th_button("LIBRARY", ImVec2(S(130), S(40)), true, F_HEAD, a.barSel == 0) || (barA && a.barSel == 0) ||
        (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) && !a.modal.open)) {
        // (r48: an Esc that cancelled a key or controller-button wait was taken for this frame - SetKeyOwner)
        a.barSel = -1;
        if (std::any_of(a.dirty, a.dirty + G_COUNT, [](bool x) { return x; })) settings_save(a);
        a.zoomTo = SCR_FRONT; a.zoomStart = ImGui::GetTime();
    }
    std::string sm = summary(a, g);
    ImVec2 ss = F_SMALL->CalcTextSizeA(FS(F_SMALL), FLT_MAX, 0, sm.c_str());
    float midL = p0.x + S(170), midR = p1.x - S(310);
    if (ss.x < midR - midL) dl->AddText(F_SMALL, FS(F_SMALL), ImVec2(midL + (midR - midL - ss.x) * 0.5f, by + S(24)), U(col::dim), sm.c_str());
    bool anyDirty = std::any_of(a.dirty, a.dirty + G_COUNT, [](bool x) { return x; });
    ImGui::SetCursorScreenPos(ImVec2(p1.x - S(24) - S(280), by + S(12)));
    if (th_button(anyDirty ? "SAVE *" : "SAVE", ImVec2(S(130), S(40)), true, F_HEAD, a.barSel == 1) || (barA && a.barSel == 1)) { if (settings_save(a)) set_message(a, "Saved.", false); }
    ImGui::SameLine(0, S(20));
    bool ready = a.st[g].ready == R_READY && !a.run.proc && a.job.state.load() != 1;
    if (th_button_red("PLAY", ImVec2(S(130), S(40)), ready, F_HEAD, a.barSel == 2) || (ready && ((barA && a.barSel == 2) || (!pad_capturing(a) && ImGui::IsKeyPressed(ImGuiKey_GamepadStart, false))))) {
        settings_save(a);
        play_start(a, g);
    }
    // 0.2.1: say why PLAY is greyed
    if (!ready && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        const GameDef &gd = game_def(g);
        std::string why = a.run.proc ? "The game is already running." : a.job.state.load() == 1 ? "Wait until the copy is finished." :
                          a.st[g].ready == R_NEED_UPDATE ? std::string(tr("Needs")) + " " + gd.updateName + tr(" - add it from your console or its package file") :
                          a.st[g].ready == R_COPY_MISSING ? "Your copy isn't where it was - is its drive connected?" :
                          a.st[g].ready == R_NO_PORT ? std::string(gd.exeName) + " is missing from this game's port folder - an antivirus may have "
                                                       "removed it (check its quarantine / protection history), or the unzip stopped early. Unzip "
                                                       "this COGBox release again over the folder (your settings and saves stay)." : "Add your copy of the game first (Add your copy... above).";
        ImGui::SetTooltip("%s", tr(why).c_str());
    }
    ImGui::PopItemFlag();
}

// 0.6.1: the Import saves button, and a save package dropped onto COGBox (a player drags an Xbox 360 or Xenia save onto
// the window instead of using the button - save_import takes one save package file as well as a folder).
// 0.6.4: what find_misplaced finds in the current saves folder, looked at again at most every 3 s (the Gameplay tab draws
// every frame) and whenever the folder changes game or launcher profile.
static std::string s_misDir;
static double s_misAt = -100.0;
static std::vector<std::filesystem::path> s_misFound;
static void misplaced_forget() { s_misDir.clear(); }   // after an import: look again at once

std::vector<std::filesystem::path> misplaced_saves(App &a, int g)
{
    (void)a;
    std::string &s_dir = s_misDir;
    double &s_at = s_misAt;
    std::vector<std::filesystem::path> &s_found = s_misFound;
    const std::string dir = game_user_dir(g);
    const double now = ImGui::GetCurrentContext() ? ImGui::GetTime() : 0.0;
    if (dir != s_dir || now - s_at > 3.0 || now < s_at) {
        std::vector<uint32_t> ids{ game_def(g).titleId };
        for (uint32_t t : region_title_ids(g)) ids.push_back(t);
        s_found = save_import::find_misplaced(std::filesystem::u8path(dir), ids);
        s_dir = dir;
        s_at = now;
    }
    return s_found;
}

static std::vector<std::filesystem::path> own_user_dirs(int g)   // every launcher profile's saves folder of this game
{
    std::vector<std::filesystem::path> own;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(std::filesystem::u8path(game_root(g)), ec); !ec && it != std::filesystem::directory_iterator(); it.increment(ec))
        if (it->is_directory(ec) && it->path().filename().string().rfind("user", 0) == 0) own.push_back(it->path());
    return own;
}

static void import_message(App &a, int g, bool ok, const save_import::Result &r)
{
    const GameDef &d = game_def(g);
    std::string m;
    if (ok) {
        m = std::string(d.name) + ": imported ";
        if (r.saves) m += std::to_string(r.saves) + (r.saves == 1 ? " save" : " saves");
        if (r.saves && r.settings) m += " and ";
        if (r.settings) m += "the profile's game progress";
        m += ".";
        if (!r.backup_dir.empty()) m += " What they replaced is kept in the saves folder, in " + r.backup_dir.filename().string() + ".";
    } else {
        m = r.error;
    }
    for (const std::string &n : r.notes) m += " " + n;
    set_message(a, m, !ok);
}

std::string found_not_now_key(int g) { return std::string("FoundNotNow-") + game_def(g).dir + (current_profile() <= 1 ? "" : "-p" + std::to_string(current_profile())); }

bool import_misplaced_saves(App &a, int g)
{
    const GameDef &d = game_def(g);
    if (backup_running()) { set_message(a, "A backup of the saves is still being made - try again when it's done.", true); return false; }
    save_import::Result r;
    const bool ok = save_import::import_misplaced(std::filesystem::u8path(game_user_dir(g)), d.titleId, now_stamp(), r,
                                                  own_user_dirs(g), region_title_ids(g));
    import_message(a, g, ok, r);
    misplaced_forget();
    return ok;
}

// to-do list 25 Nov: the source profiles of the last "Import saves" question (ids for save_import::import's only_profile)
static std::vector<std::string> s_importProfiles;

static void import_saves_run(App &a, int g, const std::string &from, const std::string &profile)
{
    const GameDef &d = game_def(g);
    save_import::Result r;
    make_dirs(game_user_dir(g));
    const bool ok = save_import::import(std::filesystem::u8path(from), d.titleId, std::filesystem::u8path(game_user_dir(g)), now_stamp(), r,
                                        own_user_dirs(g), region_title_ids(g), profile);
    import_message(a, g, ok, r);
    misplaced_forget();
}

void import_saves_from(App &a, int g, const std::string &from)
{
    const GameDef &d = game_def(g);
    if (backup_running()) { set_message(a, "A backup of the saves is still being made - try again when it's done.", true); return; }
    // to-do list 25 Nov: saves of more than one profile in the source - the player picks one, so a save and the game
    // progress that goes with it come from the same profile (0.6.9 took the first one found of each, separately)
    std::vector<std::filesystem::path> skip = own_user_dirs(g);
    skip.push_back(std::filesystem::u8path(game_user_dir(g)));
    const auto ps = save_import::list_profiles(std::filesystem::u8path(from), d.titleId, skip, region_title_ids(g));
    if (ps.size() > 1) {
        s_importProfiles.clear();
        ask(a, "importprof", g, tr("Saves from more than one profile"),
            trf("This holds {1} saves or game progress of {2} profiles. Saves and game progress are taken from one profile, so "
                "they belong together - which one?", { d.name, std::to_string(ps.size()) }),
            { tr("Import"), tr("Cancel") }, from);
        for (const auto &p : ps) {
            std::string names;
            for (size_t i = 0; i < p.saves.size() && i < 3; ++i) names += (i ? ", " : "") + p.saves[i];
            if (p.saves.size() > 3) names += ", ...";
            const std::string who = p.id == "-" ? tr("no profile folder (older Xenia)") : trf("Profile {1}", { p.id });
            std::string line = who + ": " + trf("{1} save(s)", { std::to_string(p.saves.size()) });
            if (!names.empty()) line += " (" + names + ")";
            if (p.progress) line += std::string(", ") + tr("game progress");
            a.modal.list.push_back(line);
            s_importProfiles.push_back(p.id);
        }
        a.modal.listSel = 0;
        return;
    }
    import_saves_run(a, g, from, std::string());
}

void import_profile_answer(App &a, const Modal &m)
{
    if (m.answer != 0 || m.game < 0 || m.game >= G_COUNT || m.listSel < 0 || m.listSel >= (int)s_importProfiles.size()) return;
    if (backup_running()) { set_message(a, "A backup of the saves is still being made - try again when it's done.", true); return; }
    import_saves_run(a, m.game, m.data, s_importProfiles[size_t(m.listSel)]);
}
