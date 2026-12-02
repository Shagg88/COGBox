// CogBox - the SOCIAL tab's model (see social_model.h)
#include "social_model.h"

#include "../third_party/nlohmann/json.hpp"

#include <algorithm>
#include <cctype>
#include <iterator>

using json = nlohmann::json;

namespace {
std::string str(const json& j, const char* key) {
    return j.is_object() && j.contains(key) && j[key].is_string() ? j[key].get<std::string>() : std::string();
}
std::string upper(std::string s) {
    for (char& c : s) c = (char)std::toupper((unsigned char)c);
    return s;
}
struct Title {
    const char* id;
    const char* name;
};
// In the launcher's GameId order (games.h: G_GEARS2, G_GEARS3, G_JUDGMENT, G_GEARS1): game_for_title's answer is
// what Join hands to play_start. Release order here once made a Gears 3 join start Judgment.
const Title kTitles[] = {
    { "4D53082D", "Gears of War 2" }, { "4D5308AB", "Gears of War 3" }, { "4D530A26", "Judgment" }, { "4D5307D5", "Gears of War" },
};
}  // namespace

std::optional<SocialLists> parse_friends(const std::string& body) {
    const json j = json::parse(body, nullptr, false);
    if (!j.is_object() || !j.contains("friends") || !j["friends"].is_array()) return std::nullopt;
    SocialLists out;
    for (const json& f : j["friends"]) {
        SocialFriend x;
        x.uuid = str(f, "uuid");
        x.tag = str(f, "tag");
        x.xuid = str(f, "xuid");
        x.icon = str(f, "icon");
        if (f.contains("presence") && f["presence"].is_object()) {
            const json& p = f["presence"];
            if (!str(p, "state").empty()) x.state = str(p, "state");
            x.title_id = upper(str(p, "title_id"));
            x.lobby_id = str(p, "lobby_id");
        }
        if (!x.uuid.empty()) out.friends.push_back(x);
    }
    for (const char* key : { "incoming", "outgoing" }) {
        if (!j.contains(key) || !j[key].is_array()) continue;
        for (const json& r : j[key]) {
            SocialRequest x{ str(r, "uuid"), str(r, "tag"), str(r, "icon") };
            if (!x.uuid.empty()) (key[0] == 'i' ? out.incoming : out.outgoing).push_back(x);
        }
    }
    return out;
}

std::vector<SocialInvite> parse_invites(const std::string& body) {
    std::vector<SocialInvite> out;
    const json j = json::parse(body, nullptr, false);
    if (!j.is_object() || !j.contains("invites") || !j["invites"].is_array()) return out;
    for (const json& i : j["invites"]) {
        SocialInvite x;
        x.id = str(i, "id");
        if (i.contains("from")) {
            x.from_uuid = str(i["from"], "uuid");
            x.from_tag = str(i["from"], "tag");
            x.from_icon = str(i["from"], "icon");
        }
        x.title_id = upper(str(i, "title_id"));
        x.room_code = str(i, "room_code");
        if (!safe_room_code(x.room_code)) x.room_code.clear();
        if (!x.id.empty()) out.push_back(x);
    }
    return out;
}

int game_for_title(const std::string& title_id) {
    const std::string t = upper(title_id);
    for (int i = 0; i < 4; i++)
        if (t == kTitles[i].id) return i;
    return -1;
}

const char* game_name_for_title(const std::string& title_id) {
    const int g = game_for_title(title_id);
    return g < 0 ? "" : kTitles[g].name;
}

std::string presence_text(const SocialFriend& f) {
    const std::string game = game_name_for_title(f.title_id);
    if (f.state == "joinable") return (game.empty() ? std::string("In a game") : game) + " - joinable";
    if (f.state == "playing") return game.empty() ? std::string("Playing") : "Playing " + game;
    if (f.state == "online") return "Online - In Launcher";
    return "Offline";
}

bool valid_tag(const std::string& tag) {
    const size_t hash = tag.rfind('#');
    if (hash == std::string::npos || tag.size() - hash != 5) return false;
    for (size_t i = hash + 1; i < tag.size(); i++)
        if (!std::isdigit((unsigned char)tag[i])) return false;
    const std::string name = tag.substr(0, hash);
    if (name.size() < 3 || name.size() > 15 || name.front() == ' ' || name.back() == ' ') return false;
    for (char c : name)
        if (!std::isalnum((unsigned char)c) && c != ' ') return false;
    return true;
}

SocialCall call_for(SocialAction action, const std::string& arg) {
    switch (action) {
    case SocialAction::Add: return { "POST", "/api/v1/friends/requests", json{ { "tag", arg } }.dump() };
    case SocialAction::Accept: return { "POST", "/api/v1/friends/" + arg + "/accept", "" };
    case SocialAction::Decline: return { "POST", "/api/v1/friends/" + arg + "/decline", "" };
    case SocialAction::Block: return { "POST", "/api/v1/friends/" + arg + "/block", "" };
    case SocialAction::Remove: return { "DELETE", "/api/v1/friends/" + arg, "" };
    case SocialAction::Join: return { "POST", "/api/v1/friends/" + arg + "/join", "" };
    case SocialAction::Invite: return { "POST", "/api/v1/invites", json{ { "to_uuid", arg } }.dump() };
    case SocialAction::InviteAccept: return { "POST", "/api/v1/invites/" + arg + "/accept", "" };
    case SocialAction::InviteDecline: return { "POST", "/api/v1/invites/" + arg + "/decline", "" };
    case SocialAction::Rename: return { "POST", "/api/v1/auth/rename", json{ { "display_name", arg } }.dump() };
    case SocialAction::SetIcon: return { "POST", "/api/v1/auth/icon", json{ { "icon", arg } }.dump() };
    case SocialAction::DeleteAccount: return { "DELETE", "/api/v1/auth/account", "" };
    case SocialAction::JoinMatch: return { "POST", "/api/v1/matches/" + arg + "/join", "" };
    case SocialAction::JoinMatchSearch: return { "POST", "/api/v1/matches/" + arg + "/join?via=matchmaking", "" };
    }
    return {};
}

std::optional<SocialJoin> join_from_answer(int status, const std::string& body) {
    if (status != 409 && status != 200) return std::nullopt;
    const json j = json::parse(body, nullptr, false);
    SocialJoin out{ game_for_title(str(j, "title_id")), str(j, "room_code") };
    out.search = str(j, "via") == "matchmaking";
    if (out.search && j.is_object() && j.contains("playlist") && j["playlist"].is_number_integer()) out.playlist = j["playlist"].get<int>();
    // 200: only a matchmaking answer ({status:'search'}) is for the launcher - the game was told, a note is shown
    if (status == 200) {
        if (!out.search || str(j, "status") != "search") return std::nullopt;
        out.told = true;
    }
    if (out.game < 0 || !safe_room_code(out.room_code)) return std::nullopt;
    return out;
}

std::string server_error(const std::string& body) {
    return str(json::parse(body, nullptr, false), "error");
}

std::vector<SocialEvent> social_events(const SocialLists& before, const std::vector<SocialInvite>& inv_before,
                                       const SocialLists& after, const std::vector<SocialInvite>& inv_after,
                                       int64_t now_ms, SocialEventState& st) {
    std::vector<SocialEvent> out;
    if (!st.primed) {
        st.primed = true;
        return out;
    }
    for (const SocialInvite& i : inv_after) {
        const bool had = std::any_of(inv_before.begin(), inv_before.end(), [&](const SocialInvite& o) { return o.id == i.id; });
        if (!had) out.push_back({ SocialEventKind::Invite, i.from_tag, i.title_id, i.id });
    }
    for (const SocialRequest& r : after.incoming) {
        const bool had = std::any_of(before.incoming.begin(), before.incoming.end(), [&](const SocialRequest& o) { return o.uuid == r.uuid; });
        if (!had) out.push_back({ SocialEventKind::Request, r.tag, "", "" });
    }
    const auto in_game = [](const std::string& s) { return s == "playing" || s == "joinable"; };
    for (const SocialFriend& f : after.friends) {
        const auto was = std::find_if(before.friends.begin(), before.friends.end(), [&](const SocialFriend& o) { return o.uuid == f.uuid; });
        if (was == before.friends.end()) {   // a new friend: a pop-up only when it answers this player's request
            const bool asked = std::any_of(before.outgoing.begin(), before.outgoing.end(), [&](const SocialRequest& o) { return o.uuid == f.uuid; });
            if (asked) out.push_back({ SocialEventKind::RequestAccepted, f.tag, "", "" });
            continue;
        }
        if (was->state == "offline" && f.state != "offline") {
            const auto last = st.last_online_notice.find(f.uuid);
            if (last != st.last_online_notice.end() && now_ms - last->second < 300000) continue;
            st.last_online_notice[f.uuid] = now_ms;
            out.push_back({ SocialEventKind::CameOnline, f.tag, "", "" });
        } else if (was->state == "online" && in_game(f.state)) {
            out.push_back({ SocialEventKind::StartedPlaying, f.tag, f.title_id, "" });
        }
    }
    return out;
}

bool social_event_wanted(const SocialEvent& e, bool came_online, bool started_playing) {
    if (e.kind == SocialEventKind::CameOnline) return came_online;
    if (e.kind == SocialEventKind::StartedPlaying) return started_playing;
    return true;
}

bool friends_changed(const SocialLists& before, const SocialLists& after) {
    if (before.friends.size() != after.friends.size()) return true;
    for (size_t i = 0; i < after.friends.size(); ++i) {
        const SocialFriend& a = before.friends[i];
        const SocialFriend& b = after.friends[i];
        if (a.uuid != b.uuid || a.state != b.state || a.title_id != b.title_id || a.lobby_id != b.lobby_id) return true;
    }
    return false;
}

std::map<std::string, int> parse_region_counts(const std::string& body) {
    std::map<std::string, int> out;
    const auto j = nlohmann::json::parse(body, nullptr, false);
    if (!j.is_object()) return out;
    for (const SocialRegion& r : kSocialRegions) {
        if (j.contains(r.id) && j[r.id].is_number_integer()) out[r.id] = j[r.id].get<int>();
    }
    return out;
}

std::string default_region_for_utc(int minutes_east) {
    if (minutes_east < -3 * 60) return "us";
    if (minutes_east <= -2 * 60) return "samerica";
    if (minutes_east < 5 * 60) return "europe";
    return "oceania";
}

std::string region_or_default(const std::string& saved, int minutes_east) {
    if (saved == "us-w" || saved == "us-e") return "us";  // US-W and US-E were merged into US
    for (const SocialRegion& r : kSocialRegions) {
        if (saved == r.id) return saved;
    }
    return default_region_for_utc(minutes_east);
}

std::string region_label(const SocialRegion& r, const std::map<std::string, int>& counts, const std::string& players) {
    const auto it = counts.find(r.id);
    return it == counts.end() ? std::string(r.name) : std::string(r.name) + ": ~" + std::to_string(it->second) + " " + players;
}

bool safe_icon_name(const std::string& n) {
    const std::string pre = "icons/", suf = ".png";
    if (n.size() < pre.size() + 8 + 1 + 1 + suf.size() || n.compare(0, pre.size(), pre) != 0) return false;
    size_t i = pre.size();
    for (size_t k = 0; k < 8; ++k, ++i)
        if (!((n[i] >= '0' && n[i] <= '9') || (n[i] >= 'A' && n[i] <= 'F'))) return false;
    if (n[i++] != '/') return false;
    const size_t digits_at = i;
    while (i < n.size() && n[i] >= '0' && n[i] <= '9') ++i;
    const size_t digits = i - digits_at;
    return digits >= 1 && digits <= 6 && n.compare(i, std::string::npos, suf) == 0;
}

bool safe_room_code(const std::string& c) {
    if (c.size() != 8 || c.compare(0, 4, "COG-") != 0) return false;
    for (size_t i = 4; i < 8; ++i)
        if (!((c[i] >= 'A' && c[i] <= 'Z') || (c[i] >= '0' && c[i] <= '9'))) return false;
    return true;
}

// Open matches. Playlist ids from each game's GearPlaylist.ini (base and title update): social, ranked, private and
// DLC playlists of one mode share a name. Gears 3's Guardian runs on the Warzone settings, so it goes by id.
namespace {
struct Mode { int playlist; const char* name; };
const Mode kGears2Modes[] = {
    { 40, "Warzone" }, { 50, "Warzone" }, { 41, "Execution" }, { 51, "Execution" }, { 17, "Execution" },
    { 42, "Annex" }, { 52, "Annex" }, { 43, "KOTH" }, { 53, "KOTH" }, { 18, "KOTH" },
    { 44, "Guardian" }, { 54, "Guardian" }, { 45, "Submission" }, { 55, "Submission" }, { 13, "Submission" }, { 19, "Submission" },
    { 5, "Horde" }, { 20, "Horde" }, { 56, "Horde" }, { 6, "Wingman" }, { 21, "Wingman" }, { 57, "Wingman" },
};
const Mode kGears3Modes[] = {
    { 11, "Casual (under level 3)" }, { 21, "Casual (under level 3)" }, { 30, "Casual (under level 3)" },
    { 100, "Casual (under level 3)" },   // "Newbie": Casual Versus, which the game closes to players at level 3 and up
    { 12, "Warzone" }, { 22, "Warzone" }, { 31, "Warzone" }, { 13, "Execution" }, { 23, "Execution" }, { 32, "Execution" },
    { 14, "Capture the Leader" }, { 24, "Capture the Leader" }, { 33, "Capture the Leader" },
    { 15, "KOTH" }, { 25, "KOTH" }, { 34, "KOTH" }, { 16, "Horde" }, { 26, "Horde" }, { 35, "Horde" },
    { 17, "Beast" }, { 27, "Beast" }, { 36, "Beast" }, { 18, "Wingman" }, { 28, "Wingman" }, { 37, "Wingman" },
    { 70, "Guardian" }, { 80, "Guardian" },
};
// Judgment: by the tens digit-free mode (x1 FFA, x2 Domination, x3 TDM, x4 OverRun, x5 Execution, x8 Gun Game,
// x9 Domination CTF) over playlists 11-39, 71-89 and 101-115; 4-6 Survival; 100 FFA.
const char* judgment_mode(int p) {
    if (p >= 4 && p <= 6) return "Survival";
    if (p == 100) return "Free for All";
    if (!((p >= 11 && p <= 39) || (p >= 71 && p <= 89) || (p >= 101 && p <= 115))) return nullptr;
    switch (p % 10) {
    case 1: return "Free for All";
    case 2: return "Domination";
    case 3: return "Team Deathmatch";
    case 4: return "OverRun";
    case 5: return "Execution";
    case 8: return "Master at Arms";
    case 9: return "Domination CTF";
    }
    return nullptr;
}
bool plain_id(const std::string& s) {
    if (s.empty() || s.size() > 64) return false;
    for (char c : s)
        if (!std::isalnum((unsigned char)c) && c != '-') return false;
    return true;
}
}  // namespace

std::vector<SocialMatch> parse_matches(const std::string& body) {
    std::vector<SocialMatch> out;
    const json j = json::parse(body, nullptr, false);
    if (!j.is_object() || !j.contains("matches") || !j["matches"].is_array()) return out;
    auto num = [](const json& o, const char* k, int def) { return o.contains(k) && o[k].is_number_integer() ? o[k].get<int>() : def; };
    for (const json& e : j["matches"]) {
        SocialMatch m;
        m.lobby_id = str(e, "lobby_id");
        m.region = str(e, "region");
        m.game = game_for_title(upper(str(e, "title_id")));
        m.players = num(e, "current_players", 0);
        m.max = num(e, "max_players", 0);
        m.playlist = num(e, "playlist", -1);
        m.map = !e.contains("map") ? -1 : std::max(0, num(e, "map", 0));   // null (no map yet) = 0
        m.in_progress = e.is_object() && e.contains("in_progress") && e["in_progress"].is_boolean() && e["in_progress"].get<bool>();
        if (!plain_id(m.lobby_id) || m.game < 0 || m.game > 2) continue;   // Gears 2, Gears 3, Judgment
        out.push_back(m);
    }
    return out;
}

const char* match_map_package(int game, int map) {
    // GearPlaylist.ini MapNamesToContextValues (Gears 2: GearLeaderboardSettings, its live 1-10; Gears 3 / Judgment:
    // GearLeaderboardSettingsBase). Index = ContextValue.
    static const char* const g2[] = { nullptr, "MP_Avalanche", "MP_BloodDrive", "MP_DayOne", "MP_Hail", "MP_Jacinto",
                                      "MP_Pavilion", "MP_River", "MP_Ruins", "MP_Security", "MP_Stasis" };
    static const char* const g3[] = { nullptr, "MP_Checkout", "MP_DryDock", "MP_GridlockG3", "MP_Hotel", "MP_Mercy",
                                      "MP_OldTown", "MP_Overpass", "MP_Sandbar", "MP_Thrashball", "MP_Trenches",
                                      "MP_Azura", "MP_BloodDriveG3", "MP_Rustlung" };
    static const char* const gj[] = { nullptr, "MP_skyline", "MP_Island", "MP_GridlockG3", "MP_Hotel", "MP_Mercy",
                                      "MP_OldTown", "MP_Overpass", "MP_Sandbar", "MP_Thrashball", "MP_Trenches",
                                      "MP_Azura", "MP_BloodDriveG3", "MP_Rustlung", "MP_Estate", "MP_junkyard",
                                      "MP_Gondola_FFA", "MP_Library_FFA", "MP_streets_FFA", "MP_Rig_FFA", "MP_Haven_ALT" };
    auto at = [map](const char* const* t, size_t n) -> const char* { return map > 0 && size_t(map) < n ? t[map] : nullptr; };
    return game == 0 ? at(g2, std::size(g2)) : game == 1 ? at(g3, std::size(g3)) : game == 2 ? at(gj, std::size(gj)) : nullptr;
}

MapLight match_map_light(const SocialMatch& m, const std::function<bool(const std::string&)>& has_package) {
    if (m.map < 0 || m.game == 0) return MapLight::Unknown;
    if (m.map == 0) return MapLight::None;
    const char* p = match_map_package(m.game, m.map);
    if (!p) return MapLight::Missing;
    std::string low(p);
    for (char& c : low) c = char(std::tolower(static_cast<unsigned char>(c)));
    return has_package && has_package(low) ? MapLight::Have : MapLight::Missing;
}

const char* match_mode(const SocialMatch& m) {
    auto find = [&](const Mode* b, const Mode* e) -> const char* {
        for (const Mode* x = b; x != e; ++x) if (x->playlist == m.playlist) return x->name;
        return nullptr;
    };
    const char* n = m.game == 0 ? find(std::begin(kGears2Modes), std::end(kGears2Modes))
                  : m.game == 1 ? find(std::begin(kGears3Modes), std::end(kGears3Modes))
                  : m.game == 2 ? judgment_mode(m.playlist) : nullptr;
    return n ? n : "Match";
}

std::string match_label(const SocialMatch& m) {
    static const char* const kShort[] = { "Gears 2", "Gears 3", "Judgment" };
    const char* dot = " \xC2\xB7 ";
    std::string region = m.region;
    for (const SocialRegion& r : kSocialRegions) if (m.region == r.id) region = r.name;
    std::string s = std::string(match_mode(m)) + dot + std::to_string(m.players) + "/" + std::to_string(m.max);
    if (m.game >= 0 && m.game <= 2) s += std::string(dot) + kShort[m.game];
    if (!region.empty()) s += dot + region;
    return s;
}

std::vector<SocialRecent> parse_recent(const std::string& body) {
    std::vector<SocialRecent> out;
    const json j = json::parse(body, nullptr, false);
    if (!j.is_object() || !j.contains("recent") || !j["recent"].is_array()) return out;
    for (const json& e : j["recent"]) {
        SocialRecent r;
        r.uuid = str(e, "uuid");
        const std::string name = str(e, "display_name"), disc = str(e, "discriminator");
        if (!plain_id(r.uuid) || name.empty() || disc.empty()) continue;
        r.tag = name + "#" + disc;
        r.icon = str(e, "icon");
        r.title_id = upper(str(e, "title_id"));
        r.relation = str(e, "relation");
        r.seen_at = e.is_object() && e.contains("seen_at") && e["seen_at"].is_number() ? e["seen_at"].get<long long>() : 0;
        out.push_back(r);
    }
    return out;
}

std::string recent_when(long long when_ms, long long now_ms) {
    const long long s = std::max(0LL, (now_ms - when_ms) / 1000);
    if (s < 60) return "just now";
    if (s < 3600) return std::to_string(s / 60) + " min ago";
    if (s < 86400) return std::to_string(s / 3600) + " h ago";
    if (s < 2 * 86400) return "yesterday";
    return std::to_string(s / 86400) + " days ago";
}
