// CogBox - test of the social model (social step 3): server JSON, presence text, tags, server calls. Prints FAIL
// lines; exit code = failures.
//   clang++ -std=c++17 -Isrc -Ithird_party test/social_model_test.cpp src/social_model.cpp -o social_model_test.exe
#include "../src/social_model.h"

#include <cstdio>
#include <string>

static int g_failures = 0;
#define CHECK(cond)                                                      \
    do {                                                                 \
        if (!(cond)) {                                                   \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                \
        }                                                                \
    } while (0)

static bool same(const SocialCall& c, const char* method, const char* path, const char* body) {
    return c.method == method && c.path == path && c.body == body;
}

int main() {
    // GitLab review: a join code from the server goes on the game's command line - only COG-XXXX is taken
    {
        CHECK(join_from_answer(409, R"({"title_id":"4D5308AB","room_code":"COG-AB12"})").has_value());
        CHECK(!join_from_answer(409, R"({"title_id":"4D5308AB","room_code":"COG-AB12 --x=1"})").has_value());
        // valid JSON with a quote inside the code (an invalid body would fail for another reason)
        CHECK(join_from_answer(409, R"({"title_id":"4D5308AB","room_code":"COG-AB12"})")->game >= 0);
        CHECK(!join_from_answer(409, R"({"title_id":"4D5308AB","room_code":"COG-\"B12"})").has_value());
        CHECK(!join_from_answer(409, R"({"title_id":"4D5308AB","room_code":"COG-A\"12 x"})").has_value());
        CHECK(!join_from_answer(409, R"({"title_id":"4D5308AB","room_code":"cog-ab12"})").has_value());
        CHECK(safe_room_code("COG-7Z9Q") && !safe_room_code("COG-7Z9") && !safe_room_code("XYZ-1234") && !safe_room_code(""));
        auto inv = parse_invites(R"({"invites":[{"id":"i1","from":{"uuid":"u","tag":"A#0001"},"title_id":"4D5308AB","room_code":"COG-12 34"}]})");
        CHECK(inv.size() == 1 && inv[0].room_code.empty());
    }
    // profile pictures: a friend's, a request's and an inviter's; only the games' own picture names are drawn
    {
        auto l = parse_friends(R"({"friends":[{"uuid":"u1","tag":"A#0001","icon":"icons/4D5308AB/8000.png","presence":{"state":"online"}}],)"
                               R"("incoming":[{"uuid":"u2","tag":"B#0002","icon":"icons/4D530A26/3.png"}],"outgoing":[]})");
        CHECK(l && l->friends[0].icon == "icons/4D5308AB/8000.png" && l->incoming[0].icon == "icons/4D530A26/3.png");
        auto inv = parse_invites(R"({"invites":[{"id":"i1","from":{"uuid":"u1","tag":"A#0001","icon":"icons/4D5307D5/12.png"},"title_id":"4d5308ab"}]})");
        CHECK(inv.size() == 1 && inv[0].from_icon == "icons/4D5307D5/12.png");
        CHECK(safe_icon_name("icons/4D5308AB/8000.png"));
        CHECK(!safe_icon_name("") && !safe_icon_name("icons/../x.png") && !safe_icon_name("icons/4D5308AB/8000.jpg") &&
              !safe_icon_name("C:/icons/4D5308AB/1.png") && !safe_icon_name("icons/4d5308ab/1.png") && !safe_icon_name("icons/4D5308AB/1234567.png"));
        CHECK(same(call_for(SocialAction::DeleteAccount, ""), "DELETE", "/api/v1/auth/account", ""));
        CHECK(same(call_for(SocialAction::SetIcon, "icons/4D5308AB/8000.png"), "POST", "/api/v1/auth/icon", R"({"icon":"icons/4D5308AB/8000.png"})"));
    }
    // the friends list
    {
        auto l = parse_friends(R"({"friends":[{"uuid":"u1","tag":"Chud Dumpty#7451","xuid":"5","presence":)"
                               R"({"state":"joinable","title_id":"4D530A26","lobby_id":"L"}},)"
                               R"({"uuid":"u3","tag":"Off Line#0001","xuid":"6","presence":{"state":"offline"}}],)"
                               R"("incoming":[{"uuid":"u2","tag":"A Friend#0001"}],"outgoing":[]})");
        CHECK(l.has_value());
        if (l) {
            CHECK(l->friends.size() == 2);
            CHECK(l->incoming.size() == 1);
            CHECK(l->outgoing.empty());
            CHECK(l->friends[0].state == "joinable");
            CHECK(l->friends[0].title_id == "4D530A26");
            CHECK(l->friends[0].tag == "Chud Dumpty#7451");
            CHECK(l->incoming[0].tag == "A Friend#0001");
            CHECK(presence_text(l->friends[0]) == "Judgment - joinable");
            CHECK(presence_text(l->friends[1]) == "Offline");
        }
        CHECK(!parse_friends("not json").has_value());
        SocialFriend playing;
        playing.state = "playing";
        playing.title_id = "4D5308AB";
        CHECK(presence_text(playing) == "Playing Gears of War 3");
        SocialFriend online;
        online.state = "online";
        CHECK(presence_text(online) == "Online - In Launcher");
    }
    // games: the launcher's own numbering (games.h GameId: Gears 2, Gears 3, Judgment, Gears 1)
    CHECK(game_for_title("4D53082D") == 0);   // G_GEARS2
    CHECK(game_for_title("4d5308ab") == 1);   // G_GEARS3
    CHECK(game_for_title("4D530A26") == 2);   // G_JUDGMENT
    CHECK(game_for_title("4D5307D5") == 3);   // G_GEARS1
    CHECK(join_from_answer(409, R"({"title_id":"4D5308AB","room_code":"COG-AB12"})")->game == 1);   // Gears 3
    // 0.6.4 (SDK patch 112): Gears 3's Join through matchmaking
    CHECK(same(call_for(SocialAction::JoinMatchSearch, "0b6f2c1e-1111-4222-8333-944455556666"), "POST",
               "/api/v1/matches/0b6f2c1e-1111-4222-8333-944455556666/join?via=matchmaking", ""));
    {
        auto st = join_from_answer(409, R"({"title_id":"4D5308AB","room_code":"COG-AB12","via":"matchmaking","playlist":20})");
        CHECK(st && st->game == 1 && st->search && st->playlist == 20 && !st->told);
        auto told = join_from_answer(200, R"({"status":"search","title_id":"4D5308AB","room_code":"COG-AB12","via":"matchmaking","playlist":20})");
        CHECK(told && told->told && told->search && told->playlist == 20);
        // an older server answers a matchmaking Join like any Join: 200 = the game was told to join, nothing for us
        CHECK(!join_from_answer(200, R"({"status":"joining","title_id":"4D5308AB","room_code":"COG-AB12"})").has_value());
        auto old = join_from_answer(409, R"({"title_id":"4D5308AB","room_code":"COG-AB12"})");
        CHECK(old && !old->search && old->playlist == -1 && !old->told);
        CHECK(!join_from_answer(200, R"({"status":"search","title_id":"4D5308AB","room_code":"COG-AB12 x","via":"matchmaking"})").has_value());
        CHECK(!join_from_answer(403, R"({"error":"that match is full"})").has_value());
        CHECK(std::string(kPreferLobbyPrefix) == "prefer:");
    }
    CHECK(game_for_title("FFFFFFFF") == -1);
    // tags
    CHECK(valid_tag("Flapper#4293"));
    CHECK(valid_tag("Chud Dumpty#7451"));
    CHECK(!valid_tag("Flapper"));
    CHECK(!valid_tag("Flapper#42a3"));
    CHECK(!valid_tag("Flapper#429"));
    CHECK(!valid_tag("Fl#4293"));
    CHECK(!valid_tag("#4293"));
    CHECK(!valid_tag("Fl@pper#4293"));
    // server calls
    CHECK(same(call_for(SocialAction::Add, "Flapper#4293"), "POST", "/api/v1/friends/requests", R"({"tag":"Flapper#4293"})"));
    CHECK(same(call_for(SocialAction::Accept, "u2"), "POST", "/api/v1/friends/u2/accept", ""));
    CHECK(same(call_for(SocialAction::Decline, "u2"), "POST", "/api/v1/friends/u2/decline", ""));
    CHECK(same(call_for(SocialAction::Block, "u2"), "POST", "/api/v1/friends/u2/block", ""));
    CHECK(same(call_for(SocialAction::Remove, "u2"), "DELETE", "/api/v1/friends/u2", ""));
    // review: a claim is retried only when the server did not answer (no account was made)
    CHECK(claim_retry(0));
    CHECK(!claim_retry(200));
    CHECK(!claim_retry(400));
    CHECK(!claim_retry(429));
    CHECK(!claim_retry(500));
    CHECK(same(call_for(SocialAction::Rename, "Flapper"), "POST", "/api/v1/auth/rename", R"({"display_name":"Flapper"})"));
    CHECK(same(call_for(SocialAction::Join, "u2"), "POST", "/api/v1/friends/u2/join", ""));
    CHECK(same(call_for(SocialAction::Invite, "u2"), "POST", "/api/v1/invites", R"({"to_uuid":"u2"})"));
    CHECK(same(call_for(SocialAction::InviteAccept, "i9"), "POST", "/api/v1/invites/i9/accept", ""));
    CHECK(same(call_for(SocialAction::InviteDecline, "i9"), "POST", "/api/v1/invites/i9/decline", ""));
    // invites
    {
        auto inv = parse_invites(R"({"invites":[{"id":"i9","from":{"uuid":"u1","tag":"Chud Dumpty#7451"},)"
                                 R"("title_id":"4D530A26","room_code":"COG-ABCD"}]})");
        CHECK(inv.size() == 1);
        if (!inv.empty()) {
            CHECK(inv[0].id == "i9");
            CHECK(inv[0].from_uuid == "u1");
            CHECK(inv[0].from_tag == "Chud Dumpty#7451");
            CHECK(inv[0].room_code == "COG-ABCD");
        }
        CHECK(parse_invites("{}").empty());
    }
    // Join / invite accept answers: 409 = that game is not running here, start it with the room code; 200 = told
    {
        auto j = join_from_answer(409, R"({"error":"start the game first","title_id":"4D5308AB","room_code":"COG-ABCD"})");
        CHECK(j.has_value() && j->game == 1 && j->room_code == "COG-ABCD");
        CHECK(!join_from_answer(200, R"({"status":"joining","title_id":"4D5308AB","room_code":"COG-ABCD"})").has_value());
        CHECK(!join_from_answer(404, R"({"error":"no lobby"})").has_value());
        CHECK(!join_from_answer(409, R"({"error":"start the game first","title_id":"FFFFFFFF","room_code":"COG-ABCD"})").has_value());
        CHECK(server_error(R"({"error":"no player with that tag"})") == "no player with that tag");
        CHECK(server_error("x") == "");
    }
    // step 5: pop-up events from two polls
    {
        auto fr = [](const char* uuid, const char* tag, const char* state, const char* title = "") {
            SocialFriend f;
            f.uuid = uuid; f.tag = tag; f.state = state; f.title_id = title;
            return f;
        };
        auto inv = [](const char* id, const char* tag, const char* title) {
            SocialInvite i;
            i.id = id; i.from_tag = tag; i.title_id = title;
            return i;
        };
        SocialEventState st;
        SocialLists a, b;
        a.friends = { fr("f1", "Dom#0002", "offline") };
        a.incoming = { { "r1", "Old#0003" } };
        std::vector<SocialInvite> ia = { inv("i0", "Old#0003", "4D53082D") };
        // first poll: what was already there gives nothing
        CHECK(social_events(a, ia, a, ia, 0, st).empty());
        CHECK(st.primed);
        // a new invite, a new request, a friend coming online in one poll: invite first
        b = a;
        b.friends = { fr("f1", "Dom#0002", "online") };
        b.incoming.push_back({ "r2", "Zo\xC3\xAB#0001" });
        auto ib = ia;
        ib.push_back(inv("i1", "Dom#0002", "4D53082D"));
        auto ev = social_events(a, ia, b, ib, 1000, st);
        CHECK(ev.size() == 3);
        if (ev.size() == 3) {
            CHECK(ev[0].kind == SocialEventKind::Invite && ev[0].tag == "Dom#0002" && ev[0].invite_id == "i1" && ev[0].title_id == "4D53082D");
            CHECK(ev[1].kind == SocialEventKind::Request && ev[1].tag == "Zo\xC3\xAB#0001");   // UTF-8 unchanged
            CHECK(ev[2].kind == SocialEventKind::CameOnline && ev[2].tag == "Dom#0002");
        }
        // online -> playing: started playing, with the game
        SocialLists c = b;
        c.friends = { fr("f1", "Dom#0002", "joinable", "4D53082D") };
        ev = social_events(b, ib, c, ib, 2000, st);
        CHECK(ev.size() == 1 && ev[0].kind == SocialEventKind::StartedPlaying && ev[0].title_id == "4D53082D");
        // offline, then online again within 5 minutes of the last notice: nothing; after: came online
        SocialLists off = c;
        off.friends = { fr("f1", "Dom#0002", "offline") };
        CHECK(social_events(c, ib, off, ib, 3000, st).empty());
        CHECK(social_events(off, ib, b, ib, 1000 + 299999, st).empty());
        CHECK(social_events(b, ib, off, ib, 400000, st).empty());
        ev = social_events(off, ib, b, ib, 1000 + 300000 + 100000, st);
        CHECK(ev.size() == 1 && ev[0].kind == SocialEventKind::CameOnline);
    }
    // GitHub #485: the friends' presence pop-ups can be turned off one by one; the rest always show
    {
        const SocialEvent online{ SocialEventKind::CameOnline, "Dom#0002", "", "" };
        const SocialEvent playing{ SocialEventKind::StartedPlaying, "Dom#0002", "4D53082D", "" };
        CHECK(social_event_wanted(online, true, true) && social_event_wanted(playing, true, true));
        CHECK(!social_event_wanted(online, false, true) && social_event_wanted(playing, false, true));
        CHECK(social_event_wanted(online, true, false) && !social_event_wanted(playing, true, false));
        for (SocialEventKind k : { SocialEventKind::Invite, SocialEventKind::Request, SocialEventKind::RequestAccepted })
            CHECK(social_event_wanted({ k, "Dom#0002", "", "" }, false, false));
    }
    // Flippage 8 Nov: the friend you asked accepted - a pop-up; any other new friend stays quiet
    {
        SocialEventState st;
        SocialLists before, after;
        before.outgoing = { { "t1", "TesterB#4271" } };
        SocialFriend t; t.uuid = "t1"; t.tag = "TesterB#4271"; t.state = "online";
        social_events(before, {}, before, {}, 0, st);   // prime
        after.friends = { t };
        auto ev = social_events(before, {}, after, {}, 1000, st);
        CHECK(ev.size() == 1 && ev[0].kind == SocialEventKind::RequestAccepted && ev[0].tag == "TesterB#4271");
        SocialFriend o2 = t; o2.uuid = "o2";
        SocialLists after2 = after; after2.friends.push_back(o2);
        CHECK(social_events(after, {}, after2, {}, 2000, st).empty());
    }
    // the game's own friends list is told only when the list or someone's presence changed
    {
        SocialFriend a; a.uuid = "a"; a.state = "offline";
        SocialLists l1, l2; l1.friends = { a }; l2 = l1;
        CHECK(!friends_changed(l1, l2));
        l2.friends[0].state = "online";
        CHECK(friends_changed(l1, l2));
        l2 = l1; l2.friends[0].title_id = "4D5308AB";
        CHECK(friends_changed(l1, l2));
        l2 = l1; l2.friends.clear();
        CHECK(friends_changed(l1, l2));
    }
    {
        const auto c = parse_region_counts(R"({"us":600,"oceania":50,"europe":1000,"samerica":40})");
        CHECK(c.size() == 4 && c.at("europe") == 1000 && c.at("us") == 600 && c.at("samerica") == 40);
        CHECK(parse_region_counts(R"({"us":600,"oceania":50,"europe":1000})").size() == 3);   // an older server
        CHECK(region_label(kSocialRegions[3], c, "players") == "S. America: ~40 players");
        CHECK(parse_region_counts("not json").empty());
        CHECK(region_label(kSocialRegions[0], c, "players") == "US: ~600 players");
        CHECK(region_label(kSocialRegions[1], c, "players") == "OCE: ~50 players");
        CHECK(region_label(kSocialRegions[0], {}, "players") == "US");
        CHECK(default_region_for_utc(-8 * 60) == "us");
        CHECK(default_region_for_utc(-5 * 60) == "us");
        CHECK(default_region_for_utc(-4 * 60) == "us");
        CHECK(default_region_for_utc(-3 * 60 - 30) == "us");     // Newfoundland
        CHECK(default_region_for_utc(-3 * 60) == "us");   // Brazil, Argentina: S. America only when chosen
        CHECK(default_region_for_utc(-2 * 60) == "europe");
        CHECK(default_region_for_utc(-1 * 60) == "europe");
        CHECK(default_region_for_utc(1 * 60) == "europe");
        CHECK(default_region_for_utc(10 * 60) == "oceania");
        CHECK(region_or_default("europe", 10 * 60) == "europe");
        CHECK(region_or_default("samerica", 1 * 60) == "samerica");
        CHECK(region_or_default("", 10 * 60) == "oceania");
        CHECK(region_or_default("mars", -5 * 60) == "us");
        CHECK(region_or_default("us-w", 10 * 60) == "us");  // the old US-W / US-E settings become US
        CHECK(region_or_default("us-e", 1 * 60) == "us");
    }
    // open matches: the server's list, the mode from each game's playlist id, the row text and Join
    {
        const auto m = parse_matches(R"({"matches":[)"
            R"({"lobby_id":"0b6f2c1e-1111-4222-8333-944455556666","title_id":"4D5308AB","region":"us","max_players":10,"current_players":6,"playlist":15,"in_progress":true},)"
            R"({"lobby_id":"../../x","title_id":"4D5308AB","region":"us","max_players":10,"current_players":1,"playlist":11,"in_progress":false},)"
            R"({"lobby_id":"aaaaaaaa-1111-4222-8333-944455556666","title_id":"4D5307D5","region":"us","max_players":10,"current_players":1,"playlist":null,"in_progress":false},)"
            R"({"lobby_id":"bbbbbbbb-1111-4222-8333-944455556666","title_id":"4D530A26","region":"europe","max_players":10,"current_players":10,"playlist":null,"in_progress":false}]})");
        CHECK(m.size() == 2);   // an unsafe lobby id and Gears 1 are dropped
        CHECK(m[0].game == 1 && m[0].players == 6 && m[0].max == 10 && m[0].in_progress && m[0].region == "us");
        CHECK(match_mode(m[0]) == std::string("KOTH"));
        CHECK(match_label(m[0]) == "KOTH \xC2\xB7 6/10 \xC2\xB7 Gears 3 \xC2\xB7 US");
        CHECK(match_label(m[1]) == "Match \xC2\xB7 10/10 \xC2\xB7 Judgment \xC2\xB7 Europe");   // no playlist: "Match"
        { SocialMatch sa = m[1]; sa.region = "samerica";
          CHECK(match_label(sa) == "Match \xC2\xB7 10/10 \xC2\xB7 Judgment \xC2\xB7 S. America"); }
        CHECK(m[1].full() && !m[0].full());
        CHECK(parse_matches("not json").empty());
        SocialMatch g2{}; g2.game = 0;
        g2.playlist = 44; CHECK(match_mode(g2) == std::string("Guardian"));
        g2.playlist = 45; CHECK(match_mode(g2) == std::string("Submission"));
        g2.playlist = 99; CHECK(match_mode(g2) == std::string("Match"));
        SocialMatch g3{}; g3.game = 1;
        g3.playlist = 11; CHECK(match_mode(g3) == std::string("Casual (under level 3)"));   // the game refuses graduated players
        g3.playlist = 36; CHECK(match_mode(g3) == std::string("Beast"));
        g3.playlist = 80; CHECK(match_mode(g3) == std::string("Guardian"));
        SocialMatch gj{}; gj.game = 2;
        gj.playlist = 14; CHECK(match_mode(gj) == std::string("OverRun"));
        gj.playlist = 5; CHECK(match_mode(gj) == std::string("Survival"));
        gj.playlist = 112; CHECK(match_mode(gj) == std::string("Domination"));
        CHECK(same(call_for(SocialAction::JoinMatch, "0b6f2c1e-1111-4222-8333-944455556666"), "POST",
                   "/api/v1/matches/0b6f2c1e-1111-4222-8333-944455556666/join", ""));
    }
    // 0.6.5 DLC light: the host's map (context 1) against the player's packages
    {
        const auto ms = parse_matches(R"({"matches":[{"lobby_id":"1","title_id":"4D5308AB","map":11},
            {"lobby_id":"2","title_id":"4D5308AB","map":3},{"lobby_id":"3","title_id":"4D5308AB","map":null},
            {"lobby_id":"4","title_id":"4D5308AB","map":99},{"lobby_id":"5","title_id":"4D5308AB","map":-4}]})");
        CHECK(ms.size() == 5);
        if (ms.size() == 5) {
            auto base = [](const std::string& p) { return p == "mp_gridlockg3"; };   // base maps only, no Azura
            CHECK(ms[0].map == 11 && match_map_light(ms[0], base) == MapLight::Missing);
            CHECK(match_map_light(ms[0], [](const std::string& p) { return p == "mp_azura"; }) == MapLight::Have);
            CHECK(match_map_light(ms[1], base) == MapLight::Have);
            CHECK(ms[2].map == 0 && match_map_light(ms[2], base) == MapLight::None);
            CHECK(match_map_light(ms[3], base) == MapLight::Missing);   // a number not in the table
            CHECK(ms[4].map == 0 && match_map_light(ms[4], base) == MapLight::None);
            CHECK(match_map_light(ms[1], nullptr) == MapLight::Missing);
            const auto old = parse_matches(R"({"matches":[{"lobby_id":"6","title_id":"4D5308AB"},{"lobby_id":"7","title_id":"4D53082D","map":3}]})");
            CHECK(old.size() == 2 && old[0].map == -1 && match_map_light(old[0], base) == MapLight::Unknown);
            CHECK(old.size() == 2 && match_map_light(old[1], base) == MapLight::Unknown);   // Gears 2: not checked yet
        }
        CHECK(std::string(match_map_package(0, 10)) == "MP_Stasis" && !match_map_package(0, 11) && !match_map_package(0, 0));
        CHECK(std::string(match_map_package(2, 20)) == "MP_Haven_ALT" && !match_map_package(2, 21));
        CHECK(!match_map_package(3, 1) && !match_map_package(-1, 1));
    }
    // recent players (0.6.5): the people met in matches, newest first, with what you are to them
    {
        const auto r = parse_recent(R"({"recent":[)"
            R"({"uuid":"0b6f2c1e-1111-4222-8333-944455556666","display_name":"Raven","discriminator":"2210","icon":"4D5308AB/3.png","title_id":"4d5308ab","seen_at":1000,"relation":"none"},)"
            R"({"uuid":"../../x","display_name":"Bad","discriminator":"0001","icon":"","title_id":"4D5308AB","seen_at":900,"relation":"none"},)"
            R"({"uuid":"aaaaaaaa-1111-4222-8333-944455556666","display_name":"Dizzy","discriminator":"5104","icon":"","title_id":"4D5309C9","seen_at":800,"relation":"sent"}]})");
        CHECK(r.size() == 2);   // an unsafe uuid is dropped
        CHECK(r[0].tag == "Raven#2210" && r[0].title_id == "4D5308AB" && r[0].seen_at == 1000 && r[0].relation == "none");
        CHECK(r[0].icon == "4D5308AB/3.png");
        CHECK(r[1].tag == "Dizzy#5104" && r[1].relation == "sent");
        CHECK(parse_recent("not json").empty());
        CHECK(recent_when(1000000, 1000000 + 30000) == "just now");
        CHECK(recent_when(0, 25 * 60000) == "25 min ago");
        CHECK(recent_when(0, 3 * 3600000LL + 5000) == "3 h ago");
        CHECK(recent_when(0, 30 * 3600000LL) == "yesterday");
        CHECK(recent_when(0, 4 * 86400000LL) == "4 days ago");
    }
    if (g_failures == 0) std::printf("social_model_test: all passed\n");
    return g_failures;
}
