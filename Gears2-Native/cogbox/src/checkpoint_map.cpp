// COGBox - see checkpoint_map.h.
#include "checkpoint_map.h"
#include "util.h"

#include <cctype>
#include <filesystem>
#include <algorithm>
#include <map>
#include <vector>
#include <system_error>

std::string checkpoint_map_from_bytes(const std::string &bytes)
{
    std::map<std::string, int> seen;
    std::string best;
    int bestN = 0;
    auto word = [](unsigned char c) { return std::isalnum(c) || c == '_'; };
    for (size_t i = 0; i + 4 < bytes.size(); i++) {
        if (i > 0 && word((unsigned char)bytes[i - 1])) continue;   // a name starts here, not inside another word
        if (std::tolower((unsigned char)bytes[i]) != 's' || std::tolower((unsigned char)bytes[i + 1]) != 'p') continue;
        size_t j = i + 2;
        if (std::tolower((unsigned char)bytes[j]) == 'e') j++;
        if (j >= bytes.size() || bytes[j] != '_') continue;
        size_t k = j + 1;
        while (k < bytes.size() && k - i < 64 && word((unsigned char)bytes[k])) k++;
        if (k - i < 6 || k - i >= 64) continue;
        std::string n;
        for (size_t x = i; x < k; x++) n += (char)std::tolower((unsigned char)bytes[x]);
        if (n.size() < 6 || n.compare(n.size() - 2, 2, "_p") != 0) continue;
        const int c = ++seen[n];
        if (c > bestN) { bestN = c; best = n; }   // ties: the one seen first
    }
    return best;
}

std::string newest_checkpoint_map(const std::string &user_dir, const char *title_id)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path root = fs::u8path(user_dir) / "B13EBABEBABEBABE" / title_id;
    if (!fs::is_directory(root, ec)) return "";
    struct Cand { fs::path p; fs::file_time_type t; uintmax_t size; };
    std::vector<Cand> cands;
    for (auto it = fs::recursive_directory_iterator(root, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        const std::string rel = it->path().lexically_relative(root).u8string();
        std::string low;
        for (char c : rel) low += (char)std::tolower((unsigned char)c);
        if (low.find("checkpoint") == std::string::npos || low.find("headers") != std::string::npos ||
            (low.size() >= 7 && low.compare(low.size() - 7, 7, ".header") == 0))
            continue;
        const auto size = it->file_size(ec);
        if (ec || size == 0 || size > (8u << 20)) { ec.clear(); continue; }
        const auto t = it->last_write_time(ec);
        if (ec) { ec.clear(); continue; }
        cands.push_back({it->path(), t, size});
    }
    std::sort(cands.begin(), cands.end(), [](const Cand &x, const Cand &y) { return x.t > y.t; });
    // (review) env_refresh runs often (every Play refreshes all four games): a file is read again only when it changed
    static std::map<std::string, std::string> cache;
    for (const Cand &c : cands) {   // (review) the newest checkpoint that names a map, not only the newest file
        const std::string key = c.p.u8string() + "|" + std::to_string(c.size) + "|" +
                                std::to_string((long long)c.t.time_since_epoch().count());
        auto hit = cache.find(key);
        std::string map;
        if (hit != cache.end()) map = hit->second;
        else {
            std::string bytes;
            if (read_file(c.p.u8string(), bytes, 8u << 20)) map = checkpoint_map_from_bytes(bytes);
            if (cache.size() > 64) cache.clear();
            cache[key] = map;
        }
        if (!map.empty()) return map;
    }
    return "";
}

const char *first_chapter_map(int g)
{
    // Shagg 12:00: Gears 1 sp_prison_p, Gears 2 sp_hospital_p, Judgment sp_00_museum_p are chapter 1; Gears 3's is not
    // sp_ravens_p - its campaign opens with the prologue "Troubled Past", Marcus' dream (cell, battlefield) - sp_nightmare_p (the prologue "Troubled Past"; Shagg 12:08: correct)
    static const char *const k[] = { "sp_hospital_p", "sp_nightmare_p", "sp_00_museum_p", "sp_prison_p" };   // G2, G3, J, G1
    return g >= 0 && g < 4 ? k[g] : "";
}
