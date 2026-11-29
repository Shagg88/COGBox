// save_import: console profile packages in the dry scan (0.7.0 review S8, bf2c60ae) - with real STFS packages made by
// x360fs_test.cpp's builder (save_import_test.cpp covers the Xenia layouts only: "packages need real files").
// Three console profiles in one Content folder: A = a save package + a profile package without this game's GPD,
// B = only a profile package holding the game's GPD (progress, no saves), C = a profile package with neither.
// list_profiles must list A (1 save, no progress) and B (progress, no saves) and not C; an import of one profile must
// take only that profile's files.
// Build (Linux): clang++ -std=c++20 -Isrc test/save_import_profile_test.cpp src/save_import.cpp src/x360fs.cpp
#define main x360fs_test_main
#include "x360fs_test.cpp"
#undef main
#include "../src/save_import.h"

static Bytes make_gpd(uint32_t id, const std::string &data) {
    auto be32 = [](std::string &s, uint32_t v) { for (int i = 3; i >= 0; --i) s.push_back(char(v >> (8 * i))); };
    std::string entry;
    be32(entry, id); be32(entry, 0); entry.push_back(6); entry.append(7, '\0'); be32(entry, uint32_t(data.size())); be32(entry, 0); entry += data;
    std::string g = "XDBF";
    be32(g, 0x10000); be32(g, 4); be32(g, 2); be32(g, 1); be32(g, 1);
    auto ent = [&](uint16_t ns, uint64_t eid, uint32_t off, uint32_t len) {
        g.push_back(char(ns >> 8)); g.push_back(char(ns)); be32(g, uint32_t(eid >> 32)); be32(g, uint32_t(eid)); be32(g, off); be32(g, len); };
    ent(1, 5, 0, 4);
    ent(3, id, 4, uint32_t(entry.size()));
    g.append(18 * 2, '\0'); g.append(8, '\0'); g += "ACHV"; g += entry;
    return Bytes(g.begin(), g.end());
}
static void package(const fs::path &p, std::vector<SFile> files, uint32_t type, uint32_t title) {
    StfsOpts o; o.magic = "CON "; o.content_type = type; o.title_id = title; o.female = false; o.display = "x";
    Stfs s = build_stfs(files, o);
    fs::create_directories(p.parent_path());
    write_sparse(p, s.chunks, s.length);
}
static std::set<std::string> files_under(const fs::path &d) {
    std::set<std::string> out;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(d, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
        if (it->is_regular_file(ec)) out.insert(fs::relative(it->path(), d).generic_string());
    return out;
}

int main() {
    const fs::path t = fs::temp_directory_path() / "cogbox_save_import_profile_test";
    fs::remove_all(t);
    const uint32_t title = 0x4D5308AB;
    const std::string A = "E00012345678AAAA", B = "E00012345678BBBB", C = "E00012345678CCCC";
    package(t / "Content" / A / "4D5308AB" / "00000001" / "GearsCheckpoint", { { "GearsCheckpoint0.sav", Bytes{ 'A', 's', 'a', 'v', 'e' } } }, 1, title);
    package(t / "Content" / A / "FFFE07D1" / "00010000" / A, { { "4D53082D.gpd", make_gpd(0x63E83FFF, "OTHERGAME") }, { "FFFE07D1.gpd", Bytes(100, 1) } }, 0x10000, 0xFFFE07D1);
    package(t / "Content" / B / "FFFE07D1" / "00010000" / B, { { "4D5308AB.gpd", make_gpd(0x63E83FFF, "B-PROGRESS") } }, 0x10000, 0xFFFE07D1);
    package(t / "Content" / C / "FFFE07D1" / "00010000" / C, { { "FFFE07D1.gpd", Bytes(50, 2) } }, 0x10000, 0xFFFE07D1);

    const auto profiles = save_import::list_profiles(t / "Content", title);
    CHECK(profiles.size() == 2);
    for (const auto &p : profiles) {
        if (p.id == A) CHECK(p.saves.size() == 1 && !p.progress);
        else if (p.id == B) CHECK(p.saves.empty() && p.progress);
        else CHECK(false);   // C (or anything else) must not be listed
    }
    CHECK(files_under(t / "Content").size() == 4);   // the dry scan wrote nothing beside the four packages

    {   // only A: its save, no progress
        save_import::Result r;
        CHECK(save_import::import(t / "Content", title, t / "userA", "20261129-000000", r, {}, {}, A));
        CHECK(r.saves == 1 && r.settings == 0);
        CHECK(files_under(t / "userA") == std::set<std::string>{ "B13EBABEBABEBABE/4D5308AB/00000001/GearsCheckpoint/GearsCheckpoint0.sav" });
    }
    {   // only B: its progress, no save
        save_import::Result r;
        CHECK(save_import::import(t / "Content", title, t / "userB", "20261129-000001", r, {}, {}, B));
        CHECK(r.saves == 0 && r.settings == 1);
        CHECK(files_under(t / "userB") == std::set<std::string>{ "4D5308AB/profile/User/63E83FFF" });
    }
    fs::remove_all(t);
    std::printf("save_import_profile_test: %s (%d checks, %d failed)\n", g_fail ? "FAILED" : "OK", g_pass + g_fail, g_fail);
    return g_fail ? 1 : 0;
}
