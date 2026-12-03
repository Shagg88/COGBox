// COGBox 0.6.1: "Import saves" (see save_import.h). Our code (MIT).
//
// Rules (Shagg: never delete the player's files): nothing outside our own work folder (<user>\_import-<stamp>) is ever
// removed; whatever an import replaces is moved to <user>\_saves-before-import-<stamp>[-N] first; if putting the new
// files in place fails, what was moved away is moved back. The source is only read.
#include "save_import.h"

#include "x360fs.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <system_error>
#ifdef _WIN32
#include <windows.h>
#endif

namespace save_import {
namespace fs = std::filesystem;

namespace {

// The SDK's one profile: every save lives under this XUID (rex user_profile.cpp; patch 79's online XUID is off by default).
constexpr const char *kProfileXuid = "B13EBABEBABEBABE";
constexpr uint64_t kMaxEntries = 200000;  // directory entries looked at, at most (a whole drive is not searched)

std::string lower(std::string s) {
    for (char &c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string upper(std::string s) {
    for (char &c : s) c = char(std::toupper(static_cast<unsigned char>(c)));
    return s;
}
std::string name_of(const fs::path &p) {
    const auto u = p.filename().u8string();
    return std::string(reinterpret_cast<const char *>(u.c_str()), u.size());
}
bool is_hex(const std::string &s, size_t n) {
    if (s.size() != n) return false;
    for (char c : s) if (!std::isxdigit(static_cast<unsigned char>(c))) return false;
    return true;
}
uint32_t be32(const uint8_t *p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
uint64_t be64(const uint8_t *p) { return uint64_t(be32(p)) << 32 | be32(p + 4); }
bool is_title_setting(uint32_t id) { return id == 0x63E83FFFu || id == 0x63E83FFEu || id == 0x63E83FFDu; }
// The size the game reserves for a setting (XUSER profile setting IDs: bits 16-27), so a damaged file can't overflow it.
size_t setting_max(uint32_t id) { return size_t((id >> 16) & 0xFFFu); }

// Directory listing without exceptions (a pulled USB stick or a locked folder ends the listing, not the launcher).
template <class F> void each_entry(const fs::path &dir, F &&f) {
    std::error_code ec;
    fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec);
    for (; !ec && it != fs::directory_iterator(); it.increment(ec)) f(*it);
}
bool is_folder(const fs::path &p) { std::error_code ec; return fs::is_directory(p, ec); }
bool is_plain_file(const fs::path &p) { std::error_code ec; return fs::is_regular_file(p, ec); }
bool there(const fs::path &p) { std::error_code ec; return fs::exists(p, ec); }

bool read_file(const fs::path &p, std::string &out, uint64_t max) {
    std::error_code ec;
    const uint64_t size = fs::file_size(p, ec);
    if (ec || size > max) return false;
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    out.resize(size_t(size));
    return size == 0 || bool(f.read(out.data(), std::streamsize(size)));
}
bool write_file(const fs::path &p, const std::string &data) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    if (!f || (!data.empty() && !f.write(data.data(), std::streamsize(data.size()))) || !f.flush()) return false;
    f.close();   // 0.7.2: a write error that shows only when the file is closed also counts
    return !f.fail();
}
bool package_magic(const fs::path &p) {
    std::ifstream f(p, std::ios::binary);
    char m[4] = {};
    return f.read(m, 4) && (!std::memcmp(m, "CON ", 4) || !std::memcmp(m, "LIVE", 4) || !std::memcmp(m, "PIRS", 4));
}
bool copy_tree(const fs::path &from, const fs::path &to) {
    std::error_code ec;
    fs::create_directories(to, ec);
    if (ec) return false;
    fs::copy(from, to, fs::copy_options::recursive, ec);
    return !ec;
}
bool has_files(const fs::path &dir) {
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
        if (it->is_regular_file(ec)) return true;
    return false;
}
fs::path canon(const fs::path &p) {
    std::error_code ec;
    fs::path c = fs::weakly_canonical(p, ec);
    return ec ? p : c;
}
std::string path_str(const fs::path &p) {
    const auto u = p.u8string();
    return std::string(reinterpret_cast<const char *>(u.c_str()), u.size());
}
// a is b or inside b (case-insensitive, as Windows paths are)
bool within(const fs::path &a, const fs::path &b) {
    const std::string sa = lower(path_str(canon(a)));
    std::string sb = lower(path_str(canon(b)));
    while (!sb.empty() && (sb.back() == '\\' || sb.back() == '/')) sb.pop_back();
    if (sb.empty()) return false;
    return sa == sb || (sa.size() > sb.size() && sa.compare(0, sb.size(), sb) == 0 && (sa[sb.size()] == '\\' || sa[sb.size()] == '/'));
}

struct Work {
    uint32_t title = 0;
    std::string title_hex;          // lower case
    std::vector<uint32_t> from_titles;      // title IDs whose saves are taken: the game's own + its regional copies
    std::vector<std::string> from_hex;      // the same, lower-case hex
    fs::path stage;                 // <user dir>\_import-<stamp>: saves\<name>\..., settings\<ID>, tmp\...
    std::vector<fs::path> skip;     // COGBox's own user folders (never a source)
    Result *r = nullptr;
    int tmp_n = 0;
    uint64_t seen = 0;
    bool capped = false;
    // 0.7.2 (review of 0.7.1): a staged file or save that failed to write - and could not be removed again - must not be
    // imported: the stage is read back by listing its folders, which would take the partial copy over good progress
    bool stage_failed = false;
    bool loose_top = false;         // import_misplaced: files right in the source folder are packages the player dropped there
    std::vector<std::string> taken_settings;
    // to-do list 25 Nov: list_profiles' dry scan (nothing staged, what is found is noted per profile) / import's filter
    bool dry = false;
    std::string only;
    bool filter = false;
    std::vector<SourceProfile> *found = nullptr;
};
// The source profile a found file or folder belongs to: the nearest folder above it (or, for a folder, itself) named by 16
// hex digits - Xenia's <XUID>\<TITLE>, the console's Content\<profile>\<TITLE> and Content\<profile>\FFFE07D1\00010000 -
// except DLC's 0000000000000000; "-" when there is none (older Xenia's <TITLE>\00000001).
std::string profile_of(const fs::path &p, bool include_self) {
    fs::path cur = include_self ? p : p.parent_path();
    for (int i = 0; i < 12 && !cur.empty() && cur.has_relative_path(); ++i, cur = cur.parent_path()) {
        const std::string n = upper(name_of(cur));
        if (is_hex(n, 16) && n != "0000000000000000") return n;
    }
    return "-";
}
SourceProfile &profile_entry(Work &w, const std::string &id) {
    for (SourceProfile &e : *w.found) if (e.id == id) return e;
    w.found->push_back(SourceProfile{id, {}, false});
    return w.found->back();
}
// true: take it. Dry: noted (save name, or progress when name is empty), never taken. Filter: only the chosen profile.
bool wanted(Work &w, const fs::path &p, bool include_self, const std::string &save_name) {
    if (!w.dry && !w.filter) return true;
    const std::string id = profile_of(p, include_self);
    if (w.dry) {
        SourceProfile &e = profile_entry(w, id);
        if (save_name.empty()) e.progress = true;
        else if (std::find(e.saves.begin(), e.saves.end(), save_name) == e.saves.end()) e.saves.push_back(save_name);
        return false;
    }
    return id == w.only;
}

// <TITLE>.gpd of the game or of one of its regional copies
bool is_from_gpd(const Work &w, const std::string &file_name) {
    const std::string n = lower(file_name);
    for (const std::string &h : w.from_hex) if (n == h + ".gpd") return true;
    return false;
}
void note_once(Work &w, const std::string &n) {
    if (std::find(w.r->notes.begin(), w.r->notes.end(), n) == w.r->notes.end()) w.r->notes.push_back(n);
}
// A save of this name is staged already (two profiles, or two layouts in one folder): the first one found is kept.
bool save_taken(Work &w, const std::string &name) {
    if (!there(w.stage / "saves" / name)) return false;
    note_once(w, "A second save named " + name + " was found and left out (only the first one is imported).");
    return true;
}
void put_setting(Work &w, uint32_t id, const std::string &data, const std::string &from) {
    char nm[16];
    std::snprintf(nm, sizeof(nm), "%08X", id);
    if (data.size() > setting_max(id)) { note_once(w, std::string("Game progress ") + nm + " in " + from + " is too large - left out."); return; }
    if (std::find(w.taken_settings.begin(), w.taken_settings.end(), nm) != w.taken_settings.end()) {
        note_once(w, "Game progress was found in more than one profile; the first one found is imported.");
        return;
    }
    const fs::path out = w.stage / "settings" / nm;
    if (write_file(out, data)) { w.taken_settings.push_back(nm); return; }
    std::error_code ec;
    fs::remove(out, ec);
    if (ec || there(out)) w.stage_failed = true;   // a partial file stays in the stage
    note_once(w, std::string("Game progress ") + nm + " from " + from + " could not be written - left out.");
}
void take_gpd(Work &w, const fs::path &gpd) {
    std::string b;
    std::vector<std::pair<uint32_t, std::string>> set;
    if (!read_file(gpd, b, 64ull << 20) || !gpd_title_settings(reinterpret_cast<const uint8_t *>(b.data()), b.size(), set)) {
        note_once(w, "The profile file " + name_of(gpd) + " could not be read.");
        return;
    }
    for (const auto &[id, data] : set) put_setting(w, id, data, name_of(gpd));
}
void take_package(Work &w, const fs::path &file) {
    x360fs::PackageInfo info;
    std::string err;
    if (!x360fs::read_package_info(file, info, err) || info.is_svod()) return;
    const bool save = info.content_type == x360fs::kContentSavedGame &&
        std::find(w.from_titles.begin(), w.from_titles.end(), info.title_id) != w.from_titles.end();
    const bool profile = info.content_type == 0x00010000u;  // a profile: its <TITLE>.gpd is what we want
    if (!save && !profile) return;
    if (w.dry && !save) {
        // 0.7.0 review S8: every console profile has a profile package, so it lists the profile only when the package
        // holds this game's <TITLE>.gpd (its progress) - read from the package's file list, nothing unpacked or written.
        // Before, a profile with progress and no saves was never listed, so no choice was offered and the unfiltered
        // import could pair one profile's saves with another's progress.
        std::vector<x360fs::Entry> list;
        if (!x360fs::list_stfs(file, list, err)) return;
        for (const x360fs::Entry &e : list) {
            const size_t slash = e.path.find_last_of('/');
            if (!e.is_dir && is_from_gpd(w, slash == std::string::npos ? e.path : e.path.substr(slash + 1))) {
                wanted(w, file, false, std::string());   // notes the profile's progress
                return;
            }
        }
        return;
    }
    if (!wanted(w, file, false, save ? name_of(file) : std::string())) return;   // to-do list 25 Nov (dry scan / one profile)
    if (save) {
        if (save_taken(w, name_of(file))) return;
        const fs::path out = w.stage / "saves" / file.filename();
        if (x360fs::extract_stfs(file, out, nullptr, nullptr, err, true) && has_files(out)) {
            ++w.r->packages;
        } else {
            std::error_code ec;
            fs::remove_all(out, ec);  // (our own work folder)
            if (ec || there(out)) w.stage_failed = true;   // 0.7.2: a partial unpack stays in the stage
            note_once(w, "The save package " + name_of(file) + " could not be unpacked: " + err);
        }
        return;
    }
    const fs::path out = w.stage / "tmp" / std::to_string(w.tmp_n++);
    if (!x360fs::extract_stfs(file, out, nullptr, nullptr, err, true)) {
        note_once(w, "The profile package " + name_of(file) + " could not be unpacked: " + err);
        return;
    }
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(out, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
        if (it->is_regular_file(ec) && is_from_gpd(w, name_of(it->path()))) {
            take_gpd(w, it->path());
            ++w.r->packages;
        }
}
// <TITLE>: its 00000001 folder's save folders (Xenia, COGBox) and its profile\<user>\<setting id> files.
void take_title_dir(Work &w, const fs::path &dir) {
    each_entry(dir / "00000001", [&](const fs::directory_entry &e) {
        if (!is_folder(e.path()) || !has_files(e.path())) return;
        const std::string n = name_of(e.path());
        if (!wanted(w, dir, true, n)) return;   // to-do list 25 Nov
        if (save_taken(w, n)) return;
        const fs::path to = w.stage / "saves" / n;
        if (!copy_tree(e.path(), to)) {
            std::error_code ec;
            fs::remove_all(to, ec);  // (our own work folder)
            if (ec || there(to)) w.stage_failed = true;   // 0.7.2: a partial copy stays in the stage
            note_once(w, "The save " + n + " could not be read completely - left out.");
        }
    });
    each_entry(dir / "profile", [&](const fs::directory_entry &u) {
        if (!is_folder(u.path())) return;
        each_entry(u.path(), [&](const fs::directory_entry &f) {
            const std::string n = name_of(f.path());
            if (!is_plain_file(f.path()) || !is_hex(n, 8)) return;
            const uint32_t id = uint32_t(std::stoul(n, nullptr, 16));
            std::string b;
            if (is_title_setting(id) && wanted(w, dir, true, "") && read_file(f.path(), b, 1 << 20)) put_setting(w, id, b, n);
        });
    });
}
void scan(Work &w, const fs::path &p, int depth, bool chosen) {
    if (++w.seen > kMaxEntries) { w.capped = true; return; }
    for (const fs::path &s : w.skip) if (within(p, s)) return;  // COGBox's own saves are never a source
    if (is_plain_file(p)) {
        // Packages are only looked into where the console keeps them (00000001 saves, 00010000 profiles) or when the
        // player chose the file itself (or, for hand-copied saves, dropped it loose in the saves folder: review r1946) -
        // an installed game or DLC folder is not opened file by file.
        const std::string parent = upper(name_of(p.parent_path()));
        if (is_from_gpd(w, name_of(p))) { if (wanted(w, p, false, "")) take_gpd(w, p); }
        else if ((chosen || (depth == 1 && w.loose_top) || parent == "00000001" || parent == "00010000") && package_magic(p)) take_package(w, p);
        return;
    }
    if (!is_folder(p)) return;
    if (std::find(w.from_hex.begin(), w.from_hex.end(), lower(name_of(p))) != w.from_hex.end()) take_title_dir(w, p);
    if (depth >= 8) return;
    each_entry(p, [&](const fs::directory_entry &e) {
        const std::string n = name_of(e.path());
        if (n.rfind("_import-", 0) == 0 || n.rfind("_saves-before-import-", 0) == 0) return;
        scan(w, e.path(), depth + 1, false);
    });
}

struct Moved { fs::path from, to; };  // done moves, to undo
// a junction / symbolic link (review r1945: libstdc++ does not report a Windows junction as a symlink)
bool is_reparse(const fs::path &p) {
#ifdef _WIN32
    const DWORD a = GetFileAttributesW(p.c_str());
    if (a == INVALID_FILE_ATTRIBUTES || !(a & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
    // review r1946: only a junction or a symbolic link - a OneDrive / cloud file is a reparse point too, and is a
    // real file or folder here
    WIN32_FIND_DATAW fd;
    const HANDLE h = FindFirstFileW(p.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    FindClose(h);
    return fd.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT || fd.dwReserved0 == IO_REPARSE_TAG_SYMLINK;
#else
    std::error_code ec;
    return fs::is_symlink(p, ec);
#endif
}
// review r1946: a junction / link anywhere between `root` and `p` (or `p` itself)
bool reparse_on_way(const fs::path &root, const fs::path &p) {
    fs::path cur = root;
    for (const fs::path &c : p.lexically_relative(root)) {
        cur /= c;
        if (is_reparse(cur)) return true;
    }
    return false;
}
// removes `dir` and the folders under it when they hold no file at all (bottom-up); never removes a file
bool remove_empty_dirs(const fs::path &dir) {
    std::error_code ec;
    if (!is_folder(dir) || is_reparse(dir)) return false;
    bool empty = true;
    std::vector<fs::path> kids;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) kids.push_back(it->path());
    if (ec) return false;
    for (const fs::path &k : kids) if (!(is_folder(k) && remove_empty_dirs(k))) empty = false;
    return empty && fs::remove(dir, ec) && !ec;
}
// to-do list 25 Nov (P0): tests make a chosen rename fail (set_rename_hook_for_tests); null = the real one
std::function<bool(const fs::path &, const fs::path &)> g_rename_hook;
void do_rename(const fs::path &from, const fs::path &to, std::error_code &ec) {
    if (g_rename_hook && !g_rename_hook(from, to)) { ec = std::make_error_code(std::errc::permission_denied); return; }
    fs::rename(from, to, ec);
}
bool move(const fs::path &from, const fs::path &to, std::vector<Moved> &done) {
    std::error_code ec;
    fs::create_directories(to.parent_path(), ec);
    do_rename(from, to, ec);
    if (ec) return false;
    done.push_back({from, to});
    return true;
}
// to-do list 25 Nov (P0): 0.6.9's undo ignored a move that could not be made back and the callers then said "Nothing was
// changed" (and removed the work folder). Now it stops at the first one (an earlier move may depend on its place) and
// says so; the moves not undone stay listed, and the callers keep every folder involved and say where the files are.
bool undo(std::vector<Moved> &done) {
    while (!done.empty()) {
        std::error_code ec;
        do_rename(done.back().to, done.back().from, ec);
        if (ec) return false;
        done.pop_back();
    }
    return true;
}

}  // namespace

void set_rename_hook_for_tests(std::function<bool(const std::filesystem::path &, const std::filesystem::path &)> hook) {
    g_rename_hook = std::move(hook);
}

static bool import_from(const fs::path &source, uint32_t title_id, const fs::path &user_dir, const std::string &stamp, Result &r,
                        const std::vector<fs::path> &own_dirs, const std::vector<uint32_t> &region_titles, bool loose_top,
                        const std::string &only_profile = "", bool filter = false);

std::vector<fs::path> find_misplaced(const fs::path &user_dir, const std::vector<uint32_t> &title_ids) {
    std::vector<fs::path> out;
    if (!is_folder(user_dir)) return out;
    std::vector<std::string> hex;
    for (uint32_t t : title_ids) { char h[16]; std::snprintf(h, sizeof(h), "%08X", t); hex.push_back(h); }
    auto is_title = [&](const std::string &n) { return std::find(hex.begin(), hex.end(), upper(n)) != hex.end(); };
    auto gpd = [&](const fs::path &p) {
        const std::string n = upper(name_of(p));
        return n.size() == 12 && n.compare(8, 4, ".GPD") == 0 && is_title(n.substr(0, 8)) && is_plain_file(p);
    };
    // review r1945: a package counts only when it is one Import can use - a saved game of this game (or a regional
    // copy) or a profile; a DLC or title-update package dropped in is not flagged (it would be flagged for ever)
    auto save_package = [&](const fs::path &p) {
        if (!is_plain_file(p) || !package_magic(p)) return false;
        x360fs::PackageInfo info;
        std::string err;
        if (!x360fs::read_package_info(p, info, err) || info.is_svod()) return false;
        return info.content_type == 0x00010000u ||
               (info.content_type == x360fs::kContentSavedGame && std::find(title_ids.begin(), title_ids.end(), info.title_id) != title_ids.end());
    };
    auto any_save = [&](const fs::path &d) {   // a save folder with files, or a save package
        bool any = false;
        each_entry(d, [&](const fs::directory_entry &e) { if (!any && !is_reparse(e.path())) any = (is_folder(e.path()) && has_files(e.path())) || save_package(e.path()); });
        return any;
    };
    each_entry(user_dir, [&](const fs::directory_entry &e) {
        const fs::path p = e.path();
        const std::string n = name_of(p), un = upper(n);
        if (is_reparse(p)) return;   // a link the player made (e.g. to a Xenia folder): never moved out of its place
        if (is_plain_file(p)) {
            if (gpd(p) || save_package(p)) out.push_back(p);
            return;
        }
        if (!is_folder(p) || n.rfind("_", 0) == 0) return;   // _saves-before-import-..., _import-...
        if (is_hex(n, 16)) {   // a profile (XUID) folder
            if (un == kProfileXuid) {   // COGBox's own: only packages dropped into its 00000001 folders
                each_entry(p, [&](const fs::directory_entry &t) {
                    if (!is_folder(t.path()) || !is_title(name_of(t.path()))) return;
                    each_entry(t.path() / "00000001", [&](const fs::directory_entry &f) { if (save_package(f.path())) out.push_back(f.path()); });
                });
                return;
            }
            if (un == "0000000000000000") return;   // DLC (content), not saves
            // review r1945: split-screen players 2-4 (the profile's XUID + 1..3, xam_user.cpp) - the runtime's own
            if (un == "B13EBABEBABEBABF" || un == "B13EBABEBABEBAC0" || un == "B13EBABEBABEBAC1") return;
            each_entry(p, [&](const fs::directory_entry &t) {
                if (is_folder(t.path()) && is_title(name_of(t.path())) && (any_save(t.path() / "00000001") || is_folder(t.path() / "profile"))) out.push_back(t.path());
                else if (gpd(t.path())) out.push_back(t.path());
            });
            return;
        }
        if (is_title(n)) {   // <TITLE>: COGBox keeps the game's progress in profile\User; older Xenia kept saves in 00000001
            if (any_save(p / "00000001")) out.push_back(p / "00000001");
            each_entry(p / "profile", [&](const fs::directory_entry &u) { if (is_folder(u.path()) && name_of(u.path()) != "User" && has_files(u.path())) out.push_back(u.path()); });
            return;
        }
        each_entry(p, [&](const fs::directory_entry &f) { if (gpd(f.path())) out.push_back(f.path()); });   // a folder with a .gpd in it
    });
    // review r1946: nothing reached through a link the player made (a junction to a Xenia folder, say) - it is never
    // moved out of its place
    out.erase(std::remove_if(out.begin(), out.end(), [&](const fs::path &f) { return reparse_on_way(user_dir, f); }), out.end());
    return out;
}

bool import_misplaced(const fs::path &user_dir, uint32_t title_id, const std::string &stamp, Result &r,
                      const std::vector<fs::path> &own_dirs, const std::vector<uint32_t> &region_titles) {
    r = Result{};
    std::vector<uint32_t> ids{title_id};
    for (uint32_t t : region_titles) if (t != title_id) ids.push_back(t);
    const std::vector<fs::path> found = find_misplaced(user_dir, ids);
    if (found.empty()) { r.error = "No saves to bring in were found in the saves folder."; return false; }
    fs::path hold = user_dir.parent_path() / ("_saves-found-" + name_of(user_dir) + "-" + stamp);
    for (int n = 2; there(hold); ++n) hold = user_dir.parent_path() / ("_saves-found-" + name_of(user_dir) + "-" + stamp + "-" + std::to_string(n));
    std::vector<Moved> done;
    for (const fs::path &f : found) {
        const fs::path rel = f.lexically_relative(user_dir);
        if (rel.empty() || *rel.begin() == "..") continue;
        if (!move(f, hold / rel, done)) {
            if (!undo(done)) {   // to-do list 25 Nov (P0): nothing is deleted - the files not moved back are in `hold`
                r.error = "The saves could not be moved, and some could not be moved back (is the game or another program "
                          "using them?). Nothing was deleted - they are in " + name_of(hold) + ", beside the saves folder.";
                return false;
            }
            remove_empty_dirs(hold);  // review r1945: the folders the moves made
            r.error = "The saves could not be moved (is the game or another program using them?). Nothing was changed.";
            return false;
        }
    }
    if (!import_from(hold, title_id, user_dir, stamp, r, own_dirs, region_titles, true)) {
        const std::string why = r.error;
        if (!undo(done)) {   // to-do list 25 Nov (P0)
            r.error = why + " Some of your saves could not be moved back - nothing was deleted, they are in " + name_of(hold) +
                      ", beside the saves folder.";
            return false;
        }
        remove_empty_dirs(hold);  // the folders the moves made (empty again); a file left in it keeps it
        r.error = why;
        return false;
    }
    r.notes.push_back("The files as you put them are kept in " + name_of(hold) + ", beside the saves folder.");
    return true;
}

bool gpd_title_settings(const uint8_t *d, size_t n, std::vector<std::pair<uint32_t, std::string>> &out) {
    // XDBF: "XDBF", version, entry table length, entry count, free table length, free count (all big-endian u32);
    // entries of 18 bytes (namespace u16, id u64, offset u32, length u32); the data follows the two tables.
    if (n < 24 || std::memcmp(d, "XDBF", 4) != 0) return false;
    const uint64_t table_len = be32(d + 8), count = be32(d + 12), free_len = be32(d + 16);
    const uint64_t base = 24 + table_len * 18 + free_len * 8;
    if (count > table_len || base > n) return false;
    for (uint64_t i = 0; i < count; ++i) {
        const uint8_t *e = d + 24 + i * 18;
        const uint32_t ns = uint32_t(e[0]) << 8 | e[1];
        const uint64_t id = be64(e + 2), off = be32(e + 10), len = be32(e + 14);
        if (ns != 3 || (id >> 32) || !is_title_setting(uint32_t(id)) || base + off + len > n || len < 0x18) continue;
        // A setting: id u32, 4 bytes, type u8 (6 = binary), 7 bytes, then for binary: size u32, 4 bytes, the data.
        const uint8_t *s = d + base + off;
        if (be32(s) != uint32_t(id) || s[8] != 6) continue;
        const uint64_t size = be32(s + 0x10);
        if (0x18 + size > len) continue;
        out.emplace_back(uint32_t(id), std::string(reinterpret_cast<const char *>(s + 0x18), size_t(size)));
    }
    return true;
}

bool import(const fs::path &source, uint32_t title_id, const fs::path &user_dir, const std::string &stamp, Result &r,
            const std::vector<fs::path> &own_dirs, const std::vector<uint32_t> &region_titles, const std::string &only_profile) {
    return import_from(source, title_id, user_dir, stamp, r, own_dirs, region_titles, false, upper(only_profile), !only_profile.empty());
}

std::vector<SourceProfile> list_profiles(const fs::path &source, uint32_t title_id, const std::vector<fs::path> &own_dirs,
                                         const std::vector<uint32_t> &region_titles) {
    std::vector<SourceProfile> out;
    if (!there(source)) return out;
    Result r;
    Work w;
    w.title = title_id;
    char hex[16];
    w.from_titles.push_back(title_id);
    for (uint32_t t : region_titles) if (t != title_id) w.from_titles.push_back(t);
    for (uint32_t t : w.from_titles) { std::snprintf(hex, sizeof(hex), "%08x", t); w.from_hex.push_back(hex); }
    std::snprintf(hex, sizeof(hex), "%08x", title_id);
    w.title_hex = hex;
    w.r = &r;
    w.skip = own_dirs;
    w.dry = true;
    w.found = &out;
    scan(w, source, 0, true);
    return out;
}

static bool import_from(const fs::path &source, uint32_t title_id, const fs::path &user_dir, const std::string &stamp, Result &r,
                        const std::vector<fs::path> &own_dirs, const std::vector<uint32_t> &region_titles, bool loose_top,
                        const std::string &only_profile, bool filter) {
    std::error_code ec;
    r = Result{};
    if (!there(source)) { r.error = "That file or folder does not exist."; return false; }
    Work w;
    w.title = title_id;
    char hex[16];
    std::snprintf(hex, sizeof(hex), "%08x", title_id);
    w.title_hex = hex;
    // 0.6.2: saves of the game's regional copies (the Japanese Gears 2 disc, 4D5308C8) go in under the game's own ID,
    // as the same port plays both discs.
    w.from_titles.push_back(title_id);
    for (uint32_t t : region_titles) if (t != title_id) w.from_titles.push_back(t);
    for (uint32_t t : w.from_titles) { std::snprintf(hex, sizeof(hex), "%08x", t); w.from_hex.push_back(hex); }
    w.r = &r;
    w.loose_top = loose_top;
    w.only = only_profile;
    w.filter = filter;
    w.skip = own_dirs;
    w.skip.push_back(user_dir);
    for (const fs::path &s : w.skip) {
        if (within(source, s)) {
            r.error = "That is inside COGBox's own saves folder - choose the Xenia or Xbox 360 folder to import from.";
            return false;
        }
    }
    // to-do list 25 Nov: a work folder of its own - 0.6.9 reused an existing _import-<stamp> (an import cut off earlier
    // with the same stamp), took the files left in it as this import's and removed them at the end
    fs::create_directories(user_dir, ec);
    if (ec) { r.error = "The game's saves folder could not be written to."; return false; }
    bool made_stage = false;
    for (unsigned attempt = 0; attempt < 1000 && !made_stage; ++attempt) {
        w.stage = user_dir / ("_import-" + stamp + (attempt ? "-" + std::to_string(attempt) : std::string()));
        made_stage = fs::create_directory(w.stage, ec);
        if (!made_stage && ec) { r.error = "The game's saves folder could not be written to."; return false; }
    }
    if (!made_stage) { r.error = "The game's saves folder could not be written to."; return false; }
    scan(w, source, 0, true);
    if (w.capped) note_once(w, "The search stopped after " + std::to_string(kMaxEntries) + " files and folders - choose the content folder itself, not a whole drive.");
    if (w.stage_failed) {   // 0.7.2: nothing is moved - the saves in use stay exactly as they were
        r.error = "Some saves could not be copied completely (is the disk full?). Nothing was imported - your current "
                  "saves are unchanged. The partial copies are in " + name_of(w.stage) + " in the saves folder.";
        return false;
    }
    std::vector<fs::path> saves, settings;
    each_entry(w.stage / "saves", [&](const fs::directory_entry &e) { if (is_folder(e.path()) && has_files(e.path())) saves.push_back(e.path()); });
    each_entry(w.stage / "settings", [&](const fs::directory_entry &e) { if (is_plain_file(e.path())) settings.push_back(e.path()); });
    if (saves.empty() && settings.empty()) {
        fs::remove_all(w.stage, ec);  // (our own work folder)
        r.error = r.notes.empty() ? "No saves of this game were found there."
                                  : "No saves of this game could be read there.";
        return false;
    }
    const std::string up = upper(w.title_hex);
    fs::path backup = user_dir / ("_saves-before-import-" + stamp);
    for (int n = 2; there(backup); ++n) backup = user_dir / ("_saves-before-import-" + stamp + "-" + std::to_string(n));
    const fs::path title_root = user_dir / kProfileXuid / up;
    const fs::path save_root = title_root / "00000001";
    const fs::path header_root = title_root / "Headers" / "00000001";
    const fs::path set_root = user_dir / up / "profile" / "User";
    std::vector<Moved> done;
    bool ok = true;
    for (const fs::path &s : saves) {
        const std::string n = name_of(s);
        const fs::path dest = save_root / n, header = header_root / (n + ".header");
        // the old save and its header go to the backup (the header describes the old one), then the new save goes in
        if (there(dest) && !move(dest, backup / "00000001" / n, done)) { ok = false; break; }
        if (there(header) && !move(header, backup / "Headers" / (n + ".header"), done)) { ok = false; break; }
        if (!move(s, dest, done)) { ok = false; break; }
        r.names.push_back(n);
    }
    for (size_t i = 0; ok && i < settings.size(); ++i) {
        const fs::path &s = settings[i];
        const fs::path dest = set_root / s.filename();
        if (there(dest) && !move(dest, backup / "profile" / s.filename(), done)) { ok = false; break; }
        if (!move(s, dest, done)) { ok = false; break; }
        ++r.settings;
    }
    if (!ok) {
        r.names.clear();
        r.settings = 0;
        if (!undo(done)) {   // to-do list 25 Nov (P0): keep both folders, say where things are
            if (there(backup)) r.backup_dir = backup;
            r.error = "The saves could not be put in place, and some files could not be moved back (is the game or another "
                      "program using them?). Nothing was deleted - what was there before is in " + name_of(backup) +
                      " and the imported copies are in " + name_of(w.stage) + ", both in the saves folder.";
            return false;
        }
        fs::remove_all(w.stage, ec);
        remove_empty_dirs(backup);  // (the folders the moves made, empty again)
        r.error = "The saves could not be put in place (is the game or another program using them?). Nothing was changed.";
        return false;
    }
    r.saves = int(r.names.size());
    if (there(backup)) r.backup_dir = backup;
    fs::remove_all(w.stage, ec);  // (our own work folder: what is left are temporary copies)
    return true;
}

}  // namespace save_import
