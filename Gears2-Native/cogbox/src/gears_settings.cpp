// COGBox - the Gears of War settings. See gears_settings.h; "PS1 nnn" = a line of Gears2-Native's tools\launcher.ps1.
#include "gears_settings.h"
#include "input_devices.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <locale>
#include <regex>
#include <sstream>
#include <cstring>

namespace cogbox {
namespace gears {

// 0.6.1: Judgment's Brightness setting (GitHub #185, 0.4.8 - 0.6.0) is gone. It bent the display ramp to hide a picture
// one stop too bright; the cause was the game's exposure never reaching it (the renderer now hands Judgment's resolves
// back to the game's memory, XenosRendererHints::exposure_readback). A saved "Brightness" / "BrightnessDefault" is read
// and dropped, and --gow2_present_gamma is no longer passed.


namespace {

// Index = Game (Gears 1 last: it was added after the others).
const char* const k_gameNames[kGameCount] = { "Gears of War 2", "Gears of War 3", "Gears of War: Judgment", "Gears of War" };   // PS1 95
const char* const k_gameShort[kGameCount] = { "Gears 2", "Gears 3", "Judgment", "Gears 1" };                               // PS1 96
const char* const k_procNames[kGameCount] = { "gow2", "gow3", "gowj", "gow1" };                                           // PS1 98
// Shagg 23 Nov: the game's own audio menu sliders - launcher option, the game's key in --<game>_audio_<key> and in its
// "<game>_audio_menu: now <key>=<v>" log line. kAudioMenuIdsKnown: the game's ids are in its build (ue3/audio_menu.h's
// table) - false greys the sliders ("not found yet") so they never promise what the game would skip.
const char* const k_audioMenuIds[3] = { "AudioMusic", "AudioEffects", "AudioDialogue" };
const char* const k_audioMenuKeys[3] = { "music", "effects", "dialogue" };
constexpr bool kAudioMenuIdsKnown[kGameCount] = { false, false, false, true };   // 2378e: only Gears 1 applies them (G2 / J never read the volumes through the hooked getter; G3 read them but could not save) - greyed until traced   // Gears2, Gears3, Judgment, Gears1
// Gears 1 (UE3 2006) has one flat Coalesced.ini; --ue3_ini_edits goes to it when gow1.exe has gow1_ini_edits (can() "iniedit").
const char* const k_engineIni[kGameCount] = { "Xe-GearEngine.ini", "Xbox360-GearEngine.ini", "Xbox360-GearEngine.ini", "Xe-WarEngine.ini" };   // PS1 101

struct Gears1Chapter { const char* map; int point; const char* name; };
const Gears1Chapter k_gears1Chapters[] = {
    { "sp_prison_p", 37, "Act 1 - Time off for good behavior" },
    { "sp_embry_p", 38, "Act 1 - Begin the mission to find Alpha Squad" },
    { "sp_embry_p", 39, "Act 1 - Taking heat in Embry Square" },
    { "sp_embry_p", 40, "Act 1 - Delta Squad divides and conquers in Embry" },
    { "sp_hos_p", 41, "Act 1 - Infiltrate the House of Sovereigns" },
    { "sp_hos_p", 42, "Act 1 - Drop the Hammer on the House of Sovereigns" },
    { "sp_hos_p", 43, "Act 1 - A bloody reunion with Alpha Squad" },
    { "sp_tomb_p", 44, "Act 1 - Berserker bait" },
    { "sp_ephyrastreets_p", 45, "Act 2 - Locust counterattack" },
    { "sp_ephyrastreets_p", 46, "Act 2 - Heavy weapons in close quarters" },
    { "sp_oldephyra_p", 48, "Act 2 - A \"helping\" hand from the Stranded" },
    { "sp_oldephyra_p", 49, "Act 2 - Stay in the light or be consumed" },
    { "sp_oldephyra_p", 50, "Act 2 - Light your way to salvation" },
    { "sp_oldephyra_p", 51, "Act 2 - Shootout at Aspho Gas Station" },
    { "sp_viaducts_p", 52, "Act 2 - Burn Kryll... while burning rubber" },
    { "sp_alamo_p", 69, "Act 2 - Fight alongside the Stranded" },
    { "sp_factory_p", 53, "Act 3 - Enter Lethia Imulsion Facility" },
    { "sp_factoryinterior_p", 54, "Act 3 - Keep your distance from Dark Wretches" },
    { "sp_factoryinterior_p", 55, "Act 3 - Mechanized death ride" },
    { "sp_caves_p", 57, "Act 3 - Traverse the caves before the Kryll come home" },
    { "sp_caves_p", 58, "Act 3 - David versus Goliath" },
    { "sp_caves_p", 59, "Act 3 - More mysteries found" },
    { "sp_eba_p", 60, "Act 4 - Bullies on the playground" },
    { "sp_eba_p", 61, "Act 4 - Enjoy the local flora and fauna" },
    { "SP_EBA_RiverWalk_P", 62, "Act 4 - Surprise encore" },
    { "SP_EBA_RiverWalk_P", 63, "Act 4 - Academy campus uprising" },
    { "sp_adams_p", 64, "Act 4 - Storm the House!" },
    { "sp_adams_p", 65, "Act 4 - Evict the Locust from Adam's House" },
    { "sp_station_p", 66, "Act 5 - Secure the platform and catch the train" },
    { "sp_tyro_p", 67, "Act 5 - All aboard" },
    { "sp_tyro_p", 68, "Act 5 - A dish best served cold" },
};
// PS1 131-140: where Play can start.
std::vector<std::string> start_names(Game g) {
    std::vector<std::string> v{ "Main menu (normal)" };
    if (g == Game::Gears2) {
        for (int i = 1; i <= 29; ++i) v.push_back("Chapter " + std::to_string(i));
    } else if (g == Game::Gears3) {
        const char* n[] = { "Act I - Nightmare (prologue)", "Act I - Raven's Nest 1", "Act I - Raven's Nest 2", "Act II - Hanover 1",
            "Act II - Hanover 2", "Act II - Hanover 3", "Act II - Bridge", "Act II - Wreckage", "Act III - Badlands 1",
            "Act III - Badlands 2", "Act III - Badlands 3", "Act III - Badlands 4", "Act III - Blimp 1", "Act III - Blimp 2",
            "Act III - Fort 1", "Act III - Fort 2", "Act IV - Convoy", "Act IV - Mercy 1", "Act IV - Mercy 2", "Act IV - Char 1",
            "Act IV - Char 2", "Act IV - Char 3", "Act IV - Shipyard 1", "Act IV - Shipyard 2", "Act V - Maelstrom",
            "Act V - Coast 1", "Act V - Coast 2", "Act V - Azura 1", "Act V - Azura 2", "Act V - Tower 1", "Act V - Tower 2" };
        v.insert(v.end(), std::begin(n), std::end(n));
    } else if (g == Game::Judgment) {
        const char* n[] = { "Prologue (museum / trial)", "Sera University", "Onyx Mansion", "Onyx Mansion (part 3)",
            "Halvo Bay military base", "Halvo Bay - to the rooftops", "Rooftops", "Rooftops (part 2)", "Courthouse",
            "Courthouse (transition)", "Courthouse - boss", "Aftermath 1", "Aftermath 2", "Aftermath 2 - oil rig", "Aftermath 3",
            "Aftermath 3 - outro", "Aftermath 4", "Aftermath 5" };
        v.insert(v.end(), std::begin(n), std::end(n));
    }
    else if (g == Game::Gears1) {   // the game's own chapter table (Coalesced.ini [*-ChapN UIDataProvider_WarfareMaps], its
        // SelectMap descriptions): 31 chapters, each a level file plus its start point (job 703b)
        for (const auto& c : k_gears1Chapters) v.push_back(c.name);
    }
    return v;
}
const char* const k_aaNames[6] = { "Off", "SMAA", "FSR", "DLSS (NVIDIA RTX)", "", "SMAA T2x" };   // 4: a dropped upscaler (never chosen: Store::view)   // PS1 150; 5: notes/80 s.7
// Job 638: saved as "FrameCap", in order; the old "Fps" (30 / 60 / 120 / Unlimited) is read once and moved over
// (Store::load_ini). Shagg: 30, 40, 45, 60, 90, 120, 144, 165, 180, Unlimited (list 2; 40 / 45 for the Steam Deck; list 1 had no 40 / 180 -
// files without "FrameCapList=2" are moved over once in Store::load_ini).
const int k_fpsCaps[10] = { 0, 40, 45, 60, 90, 120, 144, 165, 180, -1 };                               // PS1 159
const int k_fpsCapCount = 10;
const char* const k_drawScale[3] = { "1", "1.5", "2" };                                      // PS1 163
const int k_bodyCap[3] = { 0, 16, 32 }, k_bodyCapG2[3] = { 0, 12, 20 };   // GitHub #306 (Gears 2 lower: its memory)
const int k_bodyLife[3] = { 0, 60, 300 }, k_bodyUnseen[3] = { 0, 20, 60 };  // #306, seconds (game: 20 / 8; Gears 1 5)
const char* const k_shakeValue[3] = { "", "*=0.5", "=0" };   // 0.2.0 (#12): the factor scales the shake - Less halves the game's own, Off is 0                                    // PS1 167
const int k_poolMb[3] = { 0, -1, 256 };   // PS1 171; 0.6.9 (Shagg): 256 MB is the most, 320 taken out (GitHub #458)
const int k_winSizes[7][2] = { { 0, 0 }, { 1280, 720 }, { 1600, 900 }, { 1920, 1080 }, { 2560, 1440 }, { 3840, 2160 }, { 1366, 768 } };   // PS1 174
const double k_deadValue[6] = { 0, 0.05, 0.10, 0.15, 0.20, 0.25 };                          // PS1 177

std::string not_yet(int g, const std::string& what = "") {   // PS1 262
    return std::string("Not yet in ") + k_gameShort[g] + (what.empty() ? "" : " (" + what + ")") + ".";
}

bool icase_search(const std::string& text, const char* pattern) {   // PowerShell -match (case-insensitive regex)
    return std::regex_search(text, std::regex(pattern, std::regex::ECMAScript | std::regex::icase));
}

// [double].ToString(InvariantCulture) on .NET Core: the shortest text that reads back as the same double.
std::string fmt_double(double x) {
    char buf[64];
    for (int p = 1; p <= 17; ++p) {
        std::snprintf(buf, sizeof buf, "%.*g", p, x);
        for (char* c = buf; *c; ++c) if (*c == ',') *c = '.';
        std::istringstream in(buf); in.imbue(std::locale::classic());
        double back = 0; in >> back;
        if (back == x) break;
    }
    return buf;
}
std::string fmt_bool(bool b) { return b ? "true" : "false"; }   // $x.ToString().ToLower()

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

Option make(const char* id, const char* label, Tab tab, Kind kind, Scope scope, double def, const char* tip, int line) {
    Option o; o.id = id; o.label = label; o.tab = tab; o.kind = kind; o.scope = scope; o.def = def; o.tooltip = tip;
    o.ps1_line = line;
    return o;
}
Option choice(const char* id, const char* label, Tab tab, Scope scope, std::vector<std::string> items, int def, const char* tip, int line) {
    Option o = make(id, label, tab, Kind::Choice, scope, def, tip, line);
    o.choices = std::move(items); o.min = 0; o.max = static_cast<double>(o.choices.size()) - 1;
    return o;
}
Option number(const char* id, const char* label, Tab tab, Kind kind, Scope scope, double mn, double mx, double step, double def,
              const char* tip, int line, int dec = 0) {
    Option o = make(id, label, tab, kind, scope, def, tip, line);
    o.min = mn; o.max = mx; o.step = step; o.decimals = dec;
    return o;
}

std::vector<Option> make_options(Game g) {
    const int gi = static_cast<int>(g);
    std::vector<Option> v;
    auto add = [&](Option o, const char* feature = "", const char* depends = "", bool preset = false) {
        o.feature = feature; o.depends_on = depends; o.in_preset = preset; v.push_back(std::move(o));
    };
    const Scope SH = Scope::Shared, PG = Scope::PerGame, OWN = Scope::GameOwn;

    // ---- Display -------------------------------------------------------------------------------------------------
    // Shagg 29 Oct 14:06: one display mode box (windowed / borderless / exclusive). The id stays "Fullscreen" so saved
    // settings keep working: 0 and 1 mean what they did; the old "Exclusive" box becomes 2 (Store::view).
    add(choice("Fullscreen", "Display mode", Tab::Display, PG,
               { "Windowed", "Borderless fullscreen", "Exclusive fullscreen" }, 1,   // Shagg 11-06: borderless by default
               "Windowed: a normal window (set its size below). Borderless fullscreen: a window without borders that covers "
               "the whole screen (quick alt-tab). Exclusive fullscreen: real fullscreen mode (lower latency on some PCs; "
               "alt-tab is slower; on Steam Deck / Linux this is borderless).", 330));
    add(choice("WindowSize", "Window size", Tab::Display, PG,
               { "Default", "1280 x 720", "1600 x 900", "1920 x 1080", "2560 x 1440", "3840 x 2160", "1366 x 768" }, 0,   /* GitHub #436: 1366 x 768 last (saved numbers keep their meaning) */
               "The window's size when not fullscreen. Default = the game's own.", 332), "", "!Fullscreen");
    // Monitor: no PS1 tooltip (59-how-to-play: "Which monitor fullscreen uses"). Entries 1..N: monitor_label().
    add(choice("Monitor", "Monitor", Tab::Display, SH, { "Default (main screen)" }, 0,
               "Which screen the game uses. Default = the main screen.", 334), "", "screens>=2");
    add(make("HDR", "HDR (experimental)", Tab::Display, Kind::Bool, PG, 0,
             "Experimental in all four games - colours and brightness are not checked yet. Needs HDR turned on in Windows "
             "display settings.", 363));   // 0.4.6 (Shagg 4 Nov): HDR experimental
    add(number("PaperWhite", "HDR paper white (nits)", Tab::Display, Kind::Int, PG, 80, 400, 10, 203,
               "How bright normal scenes are. 203 is the reference; raise it in a bright room.", 364), "", "HDR");
    add(number("Peak", "HDR peak (nits)", Tab::Display, Kind::Int, PG, 400, 4000, 100, 1000,
               "Your screen's peak brightness (see its specs or Windows HDR calibration).", 365), "", "HDR");
    // 0.6.2 (PR #294, legoliamneeson's PsychoV35 HDR): how hard Gears 2 / Gears 3 push highlights above normal white
    add(choice("HdrHighlights", "HDR highlights", Tab::Display, PG, { "Off", "Subtle", "Default", "Strong" }, 2,
               "Gears 2 and Gears 3: how much brighter than normal white explosions, muzzle flashes and lights get. "
               "Default is the tuned look; Off keeps highlights at the plain tone-mapped level.", 0), "hdrhighlights", "HDR");
    add(make("HdrCompressedLut", "Improved HDR LUT sampling", Tab::Display, Kind::Bool, PG, 1,
             "Gears 3 native HDR: improved sampling of the game's colour grading. Off uses the previous sampling. "
             "Restart the game after changing this setting.", 0), "hdrcompressedlut", "HDR");
    add(make("Vsync", "Vsync (no tearing)", Tab::Display, Kind::Bool, SH, 0,
             "Each frame waits for your screen's next refresh, so the picture never tears. With G-Sync / FreeSync the screen "
             "follows the game below its refresh rate. A frame-rate limit above your screen's refresh rate is lowered to the "
             "refresh rate (half of it with frame generation). Off = frames are shown at once (lowest lag, may tear).", 344), "vsync");
    // Frame rate limit: no PS1 tooltip; text from 59-how-to-play ("The game itself asks for 30 fps").
    add(choice("FrameCap", "Frame rate limit", Tab::Display, PG,
               { "30 (original)", "40", "45", "60", "90", "120", "144", "165", "180", "Unlimited" }, 0,
               "The game itself asks for 30 frames per second, as on the console. 40 to 180 lift the limit to that (40 / 45 are for the Steam Deck: its LCD at 40 Hz, half of the OLED's 90 Hz); Unlimited "
               "removes it. With V-Sync on, a limit above your monitor's refresh rate is lowered to the refresh rate. The quality "
               "presets leave it as it is.", 341), "framecap", "", false);   // 0.4.6: not part of the presets
    add(choice("FpsMode", "FPS counter", Tab::Display, OWN, { "Off", "Bar at the top", "Bar at the bottom", "Game's own (column)" }, 0,
               "Bar: one line (FPS, frame time, slowest frame) drawn by the port itself, nothing in the game changed. Game's own: "
               "the game's built-in FPS / frame-time column.", 336));
    // GitHub #516 (Mr. Jericho): what the game really renders, under the FPS bar
    add(make("FpsDetails", "Show render details", Tab::Display, Kind::Bool, OWN, 0,
             "One bar over the game with everything: frame rate, the graphics API and card, the picture size the game draws against your screen, the anti-aliasing or upscaler really in use, and CPU / GPU / video memory / memory use - from the game itself, not the settings. Turns the FPS bar on by itself (at the top unless you chose the bottom).", 0), "fpsdetails");
    add(make("ShowPing", "Show ping", Tab::Display, Kind::Bool, OWN, 0,
             "Online: your ping to the host of the match or party, in the FPS bar (or in a bar of its own at the top when "
             "the FPS counter is off). When you host, the worst ping among your players.", 0));
    // GitHub #121: the port's own notes over the game (shader building / loading) off. Achievement popups have their own
    // setting below (achievements part 2).
    add(make("HideNotes", "Hide on-screen notes", Tab::Display, Kind::Bool, OWN, 0,
             "Draws none of the port's notes over the game: no shader-building note and no shader-loading indicator. "
             "The FPS counter above and achievement popups are separate.", 0));
    // Achievements part 2: one value for every game ([General]). Part 4: on the ACHIEVEMENTS tab.
    add(choice("AchievementStyle", "Popup style", Tab::Achievements, SH, { "Xbox 360", "Xbox", "PlayStation" }, 0,
               "The look of the popup when an achievement unlocks. PlayStation shows a trophy grade worked out from the "
               "gamerpoints; the gamerpoints are always recorded.", 0), "achpopups");
    add(choice("AchievementColour", "Popup colour (Xbox style)", Tab::Achievements, SH,
               { "Dark", "Red", "Green", "Blue", "Purple", "Orange", "Pink", "Teal", "Grey", "Gold" }, 0,
               "The Xbox style popup's colour.", 0), "achpopups");
    add(choice("AchievementPosition", "Popup position", Tab::Achievements, SH,
               { "Default", "Top left", "Top centre", "Top right", "Bottom left", "Bottom centre", "Bottom right" }, 0,
               "Where the popup shows. Default: bottom centre (Xbox 360, Xbox), top right (PlayStation).", 0), "achpopups");
    add(make("AchievementSound", "Popup sound", Tab::Achievements, Kind::Bool, SH, 1,
             "Plays a sound with each popup.", 0), "achpopups");
    add(make("HideAchievementPopups", "Hide achievement popups", Tab::Achievements, Kind::Bool, SH, 0,
             "No popup and no sound when an achievement unlocks. Achievements still unlock and are saved.", 0), "achpopups");
    // GitHub #52 (Gears 3 native mouse look; Gears 2 too since sweep 21)
    // GitHub #125 (SDK patch 60): the Walk key (KEYBOARD KEYS, below) is held or pressed once to switch walking on / off
    add(choice("WalkMode", "Walk key", Tab::Controls, PG, { "Hold to walk", "Press to switch walking on / off" }, 0,
               "With Keyboard and mouse: how the Walk key works (choose the key in KEYBOARD KEYS). Walking moves at half "
               "speed. No key is set at first.", 0), "walkkey");
    // SDK patch 143 (mnk_wheel_weapon_cycle): the wheel steps through the weapon keys 1-4 (Gears 1, 2, 3; from the one
    // last chosen) or presses Switch weapon (Judgment, mnk_wheel_weapon_slots=y). Off by default: the wheel is a key then.
    add(make("WheelCycle", "Mouse wheel switches weapons", Tab::Controls, Kind::Bool, SH, 0,
             "With Keyboard and mouse: scroll up for the next weapon and down for the previous one, in the 1, 2, 3, 4 "
             "order from the weapon last chosen (Judgment: either way switches weapon). Mouse wheel up / down keys do "
             "nothing while this is on.", 0), "wheelcycle");
    if (g == Game::Gears3 || g == Game::Gears2) add(choice("AimTurn", "Mouse turn when aiming", Tab::Controls, OWN, { "Same as moving around", "Game's (slower)" }, 1,
               "Same: the mouse turns the view by the same angle per inch in every camera mode - running, roadie run, cover, "
               "aiming and zoom. Game's (default, GitHub #169): aiming and zoom keep the console game's slower turn. Native mouse look only.", 0));
    // 0.5.0 (Reddit: zoomed aiming too fast): extra mouse speed while aiming and while zoomed through a scope, in % -
    // the games that tell COGBox their camera's field of view (Gears 2 and 3 now; Gears 1 and Judgment when hooked)
    // Discord #suggestions (23 Nov 2026, two players): an option to cap mouse turning at the controller's top turn rate,
    // as on the Xbox 360 (ue3/mouse_look.h --ue3_mouse_turn_cap). All four games; off = uncapped, as before.
    add(make("MouseTurnCap", "Limit mouse turning to controller speed (as on Xbox 360)", Tab::Controls, Kind::Bool, SH, 0,
             "With Keyboard and mouse: the mouse never turns the view faster than the right stick pushed all the way, as "
             "on the Xbox 360 (aiming slows it like the stick). Off: no limit. Native mouse look only.", 0), "mouseturncap");
    if (g == Game::Gears3 || g == Game::Gears2 || g == Game::Gears1 || g == Game::Judgment) {
        add(number("AimSens", "Aim sensitivity (%)", Tab::Controls, Kind::Int, OWN, 10, 200, 5, 100,
                   "Mouse speed while aiming, as a percentage of the normal speed. 100 = unchanged. Native mouse look only.", 0));
        add(number("ZoomSens", "Zoom sensitivity (%)", Tab::Controls, Kind::Int, OWN, 10, 200, 5, 100,
                   "Mouse speed while zoomed through a scope (Longshot, Hammer of Dawn targeting), as a percentage of the "
                   "normal speed. 100 = unchanged. Native mouse look only.", 0));
    }
    add(make("Ultrawide", "Ultrawide", Tab::Display, Kind::Bool, PG, 0,
             "A wider view that matches an ultrawide monitor (21:9 or 32:9); black bars on other shapes.", 362), "ultrawide");
    // 0.4.9: 4:3 screens (SDK patch 70 --video_mode_widescreen=false): the game is told it is on a 4:3 TV and lays
    // itself out for 4:3 (a 960x720 picture, x the resolution scale), as on the console. Not with Ultrawide.
    // 0.6.5 (Shagg 16 Nov: 16:10 for the Steam Deck / 16:10 laptops): the same path with a 1152x720 mode - the games
    // size their picture from a non-widescreen mode (720 x w / h, jobs 1965 / 1966: Gears 2 / 3 / Judgment draw a full
    // 1152x720 picture, HUD laid out by the game). Added LAST so a saved index keeps its meaning.
    add(choice("AspectRatio", "Aspect ratio", Tab::Display, PG, { "Auto", "16:9", "4:3", "16:10" }, 0,
               "16:10 and 4:3 tell the game the screen's shape, so it makes a picture of that shape and lays out its HUD "
               "itself (16:10: a taller view, for a Steam Deck or a 16:10 laptop). Auto = 16:10 on a 16:10 screen, else "
               "16:9 (4:3 is untested: choose it yourself). Not with Ultrawide.", 0), "aspect43", "!Ultrawide");

    // ---- Graphics ------------------------------------------------------------------------------------------------
    add(choice("Preset", "Quality preset", Tab::Graphics, PG, { "Original (as on the console)", "High", "Ultra", "Custom" }, 3,
               "Sets the graphics boxes in one go. Original = the game as on the console. Change any box afterwards and the "
               "preset shows Custom.", 316));
    // Job 521 (Shagg 19:02): Vulkan opened for testing - the play exes have the full Vulkan renderer.
    // Shagg 3 Nov: experimental again in Gears 3 and Judgment (Gears 3: black eyes on Vulkan, fine on DirectX 12)
    // 0.4.7 (Shagg 6 Nov): not experimental any more - the Vulkan texture fix (#202 / #213 / #131) tested in both games
    // 0.7.0 (Shagg 29 Nov 20:12): DirectX 12 is the default everywhere and Vulkan is labelled experimental again in every
    // game and on Proton / Wine (DirectX 12 is the tested renderer and gets every fix first)
    static const char* const kVkTipExp =
               "Experimental - DirectX 12 is the tested renderer and gets every fix first. Vulkan stays for testing, and on "
               "Proton / Wine COGBox falls back to it when DirectX 12 can't start.\n"
               "On Vulkan, DLSS is not available and FSR is experimental (\"FSR on Vulkan (experimental)\"); otherwise SMAA is used, "
               "frame generation is AMD FSR only (experimental), "
               "and Reflex / Anti-Lag are off. If something looks wrong, make a problem report and send it to us.";
    add(choice("Api", "Graphics API", Tab::Graphics, PG, { "DirectX 12 (recommended)", "Vulkan (experimental)" }, 0,
               kVkTipExp, 0));
    // Shagg 13:16: Vulkan is no longer forced under Proton / Wine - this box lets Steam Deck / Linux / CrossOver
    // players run DirectX 12 there (off = Vulkan, which is known to get in game there).
    // Job 643 (Shagg: "the default for SteamOS / Mac should be the currently better API"): was the WineD3D12 box (on =
    // DirectX 12); a saved WineD3D12=1 becomes DirectX 12 here (Store::load_ini).
    add(choice("WineApi", "Graphics API on Proton / Wine", Tab::Graphics, PG,
               { "Automatic", "Vulkan (experimental)", "DirectX 12" }, 0,
               "Steam Deck, Linux and Mac (CrossOver) only. Automatic = DirectX 12: smoother on Steam Deck and it gets "
               "every upscaler and frame generation (0.6.8, GitHub #443); a Mac always uses DirectX 12 (D3DMetal). If DirectX "
               "12 closes as the game starts, COGBox starts it again on Vulkan and keeps Vulkan for that game. If the game "
               "closes or looks wrong, make a problem report and send it to us.", 0));
    // 0.6.2 (GitHub #304): the graphics card, by name. Automatic (empty) = the game picks (the most video memory of its own,
    // then the one a monitor is on); a name = --gow2_graphics_card=<name>, which every game's renderer reads. Kept as the
    // adapter's name, not a list position, so it survives a card being added or removed; the Graphics tab draws it as a list.
    {
        Option o = make("GraphicsCard", "Graphics card", Tab::Graphics, Kind::Text, SH, 0,
                        "Which graphics card the game uses on a PC with more than one (a laptop's built-in graphics and its "
                        "own card, or two cards). Automatic picks the card with the most video memory of its own, and "
                        "between cards with about as much, the one your monitor is plugged into - the same card for "
                        "DirectX 12 and Vulkan. Choose a card to use that one instead. If the card you chose is not in "
                        "this PC any more, Automatic is used.", 0);
        o.max_len = 160;
        add(std::move(o), "gpucard");
    }
    // Render resolution: no PS1 tooltip; text from 59-how-to-play's Picture table.
    // 0.6.6 (Shagg 20 Nov: "we need to get rid of the match my monitor option. It causes too many problems. People can
    // select their own resolution"): choice 4 stays in the list so saved numbers keep their meaning (5 = 1080p), but it
    // is no longer offered (page.cpp) and a saved 4 becomes the scale it used to pick (Store::view).
    add(choice("Resolution", "Render resolution", Tab::Graphics, PG,
               { "720p (original)", "1440p", "4K (2160p)", "5K (2880p, supersampling - heavy)", "Match my monitor (native)", "1080p",
                 "768p", "900p", "800p (Steam Deck)" }, 0,   /* GitHub #436: 768p / 900p (1366x768, 1600x900 screens) after the old choices; 0.7.0 (Shagg 28 Nov): 800p for the Deck's 1280x800 */
               // TODO 24 Nov item 3 (Shagg 27 Nov): named by their height, not 1x-4x; the indexes (saved values) are unchanged
               "How much detail the game draws: 720p: 1280x720 as on the console, 1440p: 2560x1440, 4K: 3840x2160, "
               "5K: 5120x2880. Real detail, not an upscale. A resolution above your screen's is shrunk to fit it "
               "(supersampling): on a 1080p screen 1440p draws four times the pixels of 720p (GitHub #388). 1080p: the game itself draws 1920x1080 - real detail, between 720p and 1440p in cost. 768p / 900p: the same for 1366x768 and 1600x900 screens. (In Judgment and Gears of War "
               "with Ultrawide on, 1080p is still 720p upscaled with sharpening.)"
               " 800p: the Steam Deck's own 800 lines (1280x800, with the 16:10 picture) - about a quarter more work than 720p.", 340), "", "", true);
    // GitHub #59: the 1080p mode's RCAS sharpen made text and some textures look wrong under Wine / Proton (Linux,
    // NVIDIA). Automatic = on in Windows, off under Wine; On / Off override it everywhere.
    add(choice("Sharpen", "Upscale sharpening (1080p)", Tab::Graphics, PG, { "Automatic", "On", "Off" }, 0,
               "With the 1080p render resolution: sharpen the upscaled picture. Automatic = on, except on Steam Deck / "
               "Linux (Wine / Proton), where it can make text and some textures look wrong.", 0));
    // GitHub #496: the same RCAS pass (--gow2_present_sharpen, run on the shown picture at every render resolution, HDR
    // included) as its own choice. Off sends nothing (as before); any other choice also decides the 1080p upscale's
    // sharpening, so "Upscale sharpening" is greyed then. Saved by index - add new strengths at the end.
    add(choice("Sharpening", "Sharpening (AMD CAS)", Tab::Graphics, PG, { "Off", "Low", "Medium", "High" }, 0,
               "Sharpens the whole picture, HUD and text included, with AMD's contrast-adaptive sharpening (RCAS, from "
               "FidelityFX FSR 1): less texture blur, with any anti-aliasing. Light on performance. Off by default. "
               "Strongest with the 720p, 1080p, 768p, 900p and 800p render resolutions, which sharpen the picture at your "
               "screen's size; at 1440p, 4K and 5K on a smaller screen the game's own picture is sharpened and then resized, "
               "so it looks milder. On Steam Deck / Linux / Mac (Wine / Proton) it can make text and "
               "some textures look wrong (GitHub #59) - if so, turn it off.", 0), "presentsharpen");
    // COGBox-linux: AMD FSR 1.0 (EASU + RCAS) for every enlarging to the window - the shared renderer's resize pass with
    // --gow2_present_upscale_filter=fsr. Saved by index: 0 = Lanczos (as before), 1 = FSR 1.0.
    // 0.7.2 merge review: only offered in the native Linux build until it is tested on Windows (DirectX 12 / Vulkan)
    {
    Option o = choice("UpscaleFilter", "Upscaling filter", Tab::Graphics, PG, { "Lanczos", "AMD FSR 1.0" }, 0,
               "How the picture is enlarged to your screen when the game draws fewer lines than the screen has (720p on a "
               "1080p or 1440p screen, the upscaled 1080p / 768p / 900p): Lanczos (as before) or AMD FidelityFX FSR 1.0 - "
               "edge-adaptive upscaling (EASU) followed by its sharpening (RCAS; Sharpening's strength, Medium if Off). "
               "Any GPU, light on performance. Not a temporal upscaler: no effect when the game draws at your screen's size or above.",
               0);
#ifndef COGBOX_WIN32_SHIM
    o.hidden = true;
#endif
    add(std::move(o), "fsr1");
    }
    add(choice("AAMode", "Anti-aliasing", Tab::Graphics, PG, { "Off", "SMAA (recommended)", "FSR (FSR 4 on RX 6000 or newer, FSR 3.1 otherwise)", "DLSS (NVIDIA RTX, experimental)", "(no longer offered)",   /* fsr049 */   /* 0.4.7: DLSS tested clean in G2/G3/GJ; 0.6.4 (Shagg 16 Nov, GitHub #345): experimental again - scene scaling in Gears 3 / Judgment */
                 "SMAA T2x (temporal)" }, 1,   /* Shagg 11-06: SMAA by default */
               "SMAA: light, sharp, any GPU. FSR: AMD's temporal anti-aliasing / upscaler for the 3D scene - FSR 4 on RX 6000 or "
               "newer, FSR 3.1 otherwise (any graphics card), DirectX 12 or Vulkan. DLSS: the same on "
               "NVIDIA RTX cards.\nSMAA T2x: SMAA plus a temporal pass - smoother edges and much less shimmer, at little cost, any graphics card, DirectX 12 or Vulkan. Gears 2 and Gears 3 for now.", 346), "", "", true);
    // Review (fsr049): FSR on Vulkan is opt-in while it is new - without this box, FSR on Vulkan becomes SMAA as before.
    add(make("FsrVulkan", "FSR on Vulkan (experimental)", Tab::Graphics, Kind::Bool, PG, 0,
             "With Vulkan as the Graphics API: use AMD FSR (AMD FSR SDK 2.4 Vulkan upscaler) instead of SMAA when "
             "Anti-aliasing is FSR. New - if something looks wrong, turn it off and make a problem report.", 0));
    add(choice("SceneMode", "Scene resolution", Tab::Graphics, SH,
               { "Native (same as render resolution)", "Quality (scene at 2/3)", "Performance (scene at 1/2)",
                 "Ultra performance (scene at 1/3)" }, 0,
               "With FSR or DLSS: draw the 3D scene at a lower resolution and let the upscaler fill in the detail - more "
               "frames per second, a little softer. HUD and menus stay at the full resolution.\nPerformance needs render "
               "resolution 2x (1440p) or 4x; Quality and Ultra performance need 3x (4K).", 351), "scenescale", "AAMode>=2");
    // 0.4.9: the DLSS Super Resolution model (renderer/dlss_upscaler.cpp --gow2_dlss_preset; NGX render-preset hints,
    // the same values as Streamline's sl::DLSSPreset ePresetJ..M in sl_dlss.h 2.14.16). DLSS only; index = the letter.
    add(choice("DlssModel", "DLSS model", Tab::Graphics, PG,
               { "Automatic (NVIDIA's choice for each mode)", "J - transformer (a little less ghosting, more shimmer)",
                 "K - transformer (best all-round quality)", "L - newest transformer (sharpest, heaviest)",
                 "M - newest transformer (sharp, lighter than L)" }, 0,
               "Which NVIDIA DLSS model draws the picture when Anti-aliasing is DLSS. Automatic: NVIDIA's own choice for "
               "each mode - K for DLAA, Quality and Balanced, M for Performance, L for Ultra performance. On RTX 20 and 30 cards "
               "Automatic uses K for every mode: M and L are slow there (0.6.6).\n"
               "J and K: the first transformer models - every RTX card (20, 30, 40 and 50 series).\n"
               "L and M: the newest models (DLSS 4.5). They also run on every RTX card, but are made for RTX 40 / 50: on "
               "RTX 20 / 30 they cost clearly more frames per second - try K there if the game gets slower.\n\n"
               "Which to pick: RTX 40 / 50 - Automatic. RTX 20 / 30 - K (or Automatic, which already uses K there). "
               "Fast motion leaves trails - try J. Want it sharper and have frames to spare - L, or M if L is too slow.\n"
               "Every model looks and runs a little differently on each card and driver: if the frame rate drops or the "
               "picture looks wrong after a change, go back to Automatic.", 352), "dlssmodel");
    // NVIDIA DLSS frame generation (Streamline, renderer/dlss_framegen.cpp): choices 2-5, listed only when the exe has
    // it and NVIDIA's DLLs are next to it (framegen_choice_hidden); greyed without an RTX 40 / 50 card
    add(choice("FrameGen", g == Game::Gears1 ? "Frame generation (experimental)" : "Frame generation", Tab::Graphics, SH,   // Shagg 7 Nov: experimental only in Gears 1
               { "Off", "AMD FSR frame generation", "NVIDIA DLSS frame generation 2x (RTX 40/50, experimental)",
                 "NVIDIA DLSS frame generation 3x (RTX 50, experimental)", "NVIDIA DLSS frame generation 4x (RTX 50, experimental)",
                 "NVIDIA DLSS frame generation dynamic (RTX 50, experimental)",
                 "NVIDIA DLSS frame generation 6x (RTX 50, experimental)",   /* 0.4.9: DLSS 4.5's 6x, after the others so saved choices keep their meaning */
                 "(no longer offered)" }, 0,   /* 7: a dropped choice, kept so the others keep their numbers */
               "Shows a generated frame between each two the game draws: smoother motion on a fast monitor, about one frame more "
               "input lag. Works best when the game already runs at 60 fps or more. Any DirectX 12 graphics card. In Gears 1 "
               "(experimental) characters can ghost slightly in dark areas.\nNVIDIA DLSS frame generation "
               "(RTX 40/50 only, experimental): 2x, 3x, 4x or 6x the frames the game draws (3x / 4x / 6x / dynamic: RTX 50; "
               "dynamic picks the multiplier to match your monitor); needs NVIDIA's "
               "Streamline files next to the game. If it can't run, the game uses AMD's instead (or none).", 356), "framegen");
    // Aniso: no PS1 tooltip; text from 59-how-to-play ("16x anisotropic filtering").
    add(make("Aniso", "Sharper textures (16x anisotropic)", Tab::Graphics, Kind::Bool, OWN, g == Game::Gears2 ? 1 : 0,
             "16x anisotropic filtering: textures seen at an angle (floors, walls) stay sharp.", 357), "aniso", "", true);
    add(make("Trilinear", "Smooth texture detail steps (trilinear)", Tab::Graphics, Kind::Bool, PG, 1,
             "Texture detail levels blend instead of showing a line where they step down (the game uses point filtering "
             "between levels).", 358), "trilinear", "", true);
    // 0.4.5 (Shagg 3 Nov, to-do 22: every graphics / display option the same in all four games): the settings Gears 1's
    // 2006 engine doesn't have are in its list too, greyed with the reason (0.3.0 left them out).
    add(make("MipFade", "Sharp textures show at once (fast mip fade)", Tab::Graphics, Kind::Bool, PG, 1,
             "A newly loaded sharper texture shows at once instead of fading in over 0.3-2 seconds.", 359), "mipfade", "", true);
    // GitHub #105: Gears 3's depth of field (its half-size 640-pitch targets) at the render scale, not the console's 720p;
    // 0.4.8: Judgment too (the same 640 targets plus a quarter-size 320 chain, 185-rdc.log)
    // TODO 24 Nov item 4 (Shagg 27 Nov): merged into Depth of field's third choice ("On - sharp"). Kept, hidden, so its
    // feature check stays and a saved 1 can be read once (Store::view turns it into DoF 2 and clears it).
    {
        Option o = make("DofScale", "Depth of field at the render resolution", Tab::Graphics, Kind::Bool, PG, 0,
                        "Replaced by Depth of field: On - sharp (render resolution).", 0);
        o.hidden = true;
        add(std::move(o), "dofscale");
    }
    add(choice("Pool", "Texture memory", Tab::Graphics, PG,
               { "Game's own (smallest)", "Standard (196 MB)", "Large (256 MB)" }, 2,   // 0.7.1 (Shagg 30 Nov 10:26): Large the default
               "The texture streaming pool. Bigger = fewer blurry textures waiting to sharpen and less stutter while textures "
               "load (Gears 2 especially). Large is the default. The larger sizes leave less memory for the rest of the game. "
               "Gears 2: Standard and Large can crash while the Riftworm chapter loads (GitHub #507) - switch to Game's own for "
               "that chapter.", 360), "pool", "", true);
    // 0.6.4 (GitHub #341): the renderer's host texture cache (--gow2_renderer_texture_cache_mb, 512 MB by default) - the
    // video memory the PC keeps textures in, not the game's own pool. A 4x texture pack fills 512 MB quickly; evicted pack
    // textures are read from disk again when the game draws them, which stutters.
    add(choice("TexCache", "Texture cache (video memory)", Tab::Graphics, PG,
               { "Auto", "512 MB", "1 GB", "2 GB", "4 GB" }, 0,
               "How much video memory the PC side keeps the game's textures in before the least recently used ones are "
               "freed. Texture packs need more: a freed pack texture is read from disk again when it is next drawn, which "
               "stutters. Auto: 1 GB on cards with 4 GB or more (512 MB below that or when the size is unknown); with a "
               "texture pack on, 2 GB (1 GB on cards with less than 6 GB). Keep it well under your graphics card's memory.",
               0), "texcache");
    add(choice("DrawDist", "Draw distance", Tab::Graphics, PG, { "Original", "Far (1.5x)", "Farthest (2x)" }, 0,
               "How far away detail and objects are still drawn.", 361), "drawdist", "", true);
    // 0.6.4 (Shagg 16 Nov: boma's "Smart Shadow Cuts" done our own way): the engine's own shadow-size limits
    // ([SystemSettings] MinShadowResolution / ShadowFadeResolution and the pre-shadow pair). A shadow's size comes from how
    // big its caster is on screen; below the minimum it isn't drawn and up to the fade size it fades in. Raising both
    // drops small and far shadows first, with the game's own fade - large and close ones (characters, cutscenes) stay.
    // 0.7.0 (to-do A.2b): Performance+ adds boma's Canary "Smart Shadow Cuts", made our own way (game hooks): a cap on
    // the shadows drawn a frame (Gears 2: 12 per view + the per-light value cap 400; Gears 3 / Judgment: 20 per-object
    // shadows), and in Gears 3 the patch's shadow-cache part (no pre-allocated shadow caching). Review C R2-2: its
    // OneFrameThreadLag=False part makes the game thread wait for the render thread - not in a frame-rate preset until
    // the A/B (--gow3_one_frame_thread_lag stays as a switch).
    add(choice("ShadowDetail", "Shadow detail", Tab::Graphics, PG, { "Full (original)", "Balanced", "Performance", "Performance+" }, 0,
               "Fewer small and distant shadows for a higher frame rate where shadows slow the game down (busy fights). "
               "Close and large shadows, characters and cutscenes keep theirs; the rest fade out with the game's own fade. "
               "Balanced: twice the game's minimum shadow size. Performance: three times, and slightly softer shadows. "
               "Performance+: as Performance, and at most 12 to 20 object shadows drawn a frame (boma's Smart Shadow Cuts; "
               "in Gears 3 also its shadow-cache part) - can lift the frame rate a lot in busy scenes, some objects lose their "
               "shadow. Experimental.", 362),
        "shadowdetail");
    // Shagg 24 Nov 18:07 (a player: 900p Vulkan "rock solid" 60 with --gow3_patch_no_dynamic_shadows): no dynamic
    // (projected) shadows at all: [SystemSettings] DynamicShadows=False in Gears 2 / 3 / Judgment (job b2397d), plus
    // Canary's "Performance Patch A" (Sowa_95) on Gears 3 TU6. Gears 1: not yet (no [SystemSettings]). Appended id.
    add(make("DynamicShadows", "Dynamic shadows", Tab::Graphics, Kind::Bool, PG, 1,
             "The moving shadows of characters and objects. Off: none at all - a large frame-rate gain where shadows slow the "
             "game down (weak graphics cards, Steam Deck), with a flatter look. The fixed shadows of the levels stay.", 0),
        "dynshadows");
    // 0.7.3 (atlas, Gears 1's full decompile): Gears 1's engine reads [Engine.Engine] AllowShadowVolumes - its only
    // shadow switch (it has no [SystemSettings]). Off writes it False. What it removes in play (stencil shadow volumes
    // only, or more) is not checked yet: an A/B screenshot pair comes first.
    if (g == Game::Gears1)
        add(choice("G1Shadows", "Shadows (Gears 1)", Tab::Graphics, PG, { "Original", "Off" }, 0,
                   "Off turns off Gears 1's shadow volumes (its engine's own switch). Untested: what it removes and what "
                   "it gains are not known yet.", 0),
            "iniedit");
    // GitHub #113's "Character detail (LOD)" (SkeletalMeshLODBias) was removed in 0.6.0 (Shagg): Highest (-3) halved Gears 3's
    // frame rate (every character animated and skinned at full detail) for detail only seen far away. 0.7.0 (Shagg 29 Nov:
    // "Research LOD for 0.7.0, if it's too costly then we'll just leave it out"): back with ONE step only (-1, never
    // measured before), off by default, Gears 2 / 3 / Judgment; a saved 2 (Highest) counts as 1. Kept only if the
    // test round's busy-scene A/B costs little.
    add(choice("MeshLod", "Character detail (LOD)", Tab::Graphics, PG, { "Original", "Higher (one step)" }, 0,
               "Keeps characters' more detailed models (hair, faces, armour) one step further away, for high resolutions. Experimental: costs CPU time in crowded scenes (0.5's Highest halved Gears 3's frame rate). Original = the game's own.", 0), "meshlod");
    // Motion blur: no PS1 tooltip.
    // GitHub #179: Gears 1 through Canary's TU5 patches (illusion, boma) - gow1_no_motion_blur / gow1_no_gaussian_blur
    add(make("MotionBlur", "Motion blur", Tab::Graphics, Kind::Bool, PG, 1, "The blur of fast movement (the game's own setting).", 370),
        "blurfx", "", true);
    // TODO 24 Nov item 4: Off / On as before (0 / 1, so saved values keep their meaning), plus GitHub #105's sharp depth
    // of field (was its own box, DofScale) as 2
    add(choice("DoF", "Depth of field", Tab::Graphics, PG, { "Off", "On", "On - sharp (render resolution)", "On - no blur" }, 1,
               "The blur of distant / out-of-focus areas (cutscenes, aiming). On - sharp (Gears 3 and Judgment): the blur is "
               "drawn at the render resolution instead of the console's half or quarter of 720p enlarged - it only "
               "changes anything above 720p. On - no blur (GitHub #525): nothing is blurred, but the game's dark colour "
               "grading and bloom stay (Off drops them too, as they are one effect with depth of field).", 371), "doffx", "", true);
    // Canary game-patches (boma): Bloom off is the same GSystemSettings field the patch zeroes (G2 TU6 +56, G3 TU6 /
    // Judgment TU4 +72 - next to MotionBlur / DepthOfField, which the [SystemSettings] edits already set), so it goes
    // through the game's own [SystemSettings] Bloom. Film grain: Judgment's post-process amount (gowj_no_film_grain).
    add(make("Bloom", "Bloom", Tab::Graphics, Kind::Bool, PG, 1,
             "The glow around bright lights and surfaces (the game's own setting). Off: no glow.", 0), "bloom");
    add(make("FilmGrain", "Film grain", Tab::Graphics, Kind::Bool, PG, 1,
             "Judgment's film grain noise over the picture. Off: a clean picture.", 0), "filmgrain");
    // GitHub #102 (Shagg): no Lens flares option any more - the launcher decides per game at launch (below): on where the
    // game's occlusion queries are answered (Real occlusion; under Wine / Proton too since perf072), off where they can't
    // be, since every flare would show through the scenery there.
    // Notes/80 (Gears2-Native): XeGTAO screen-space ambient occlusion in place of the game's own (Gears 2), or added
    // where a level has none (Gears 3 s.9: opt-in there, default "Game's own").
    // 0.6.6 (Shagg 20 Nov: "Off should be = Default and On should be = whatever looks the best but costs the least"):
    // two choices are offered, Default (1) and On (2). The five keep their numbers so saved settings keep their meaning;
    // Store::view turns a saved Off into Default and a saved Ultra / CACAO into On. Job 2169 (Gears 2, RTX 3080 Ti,
    // 1440p): no AO 4.86 ms a frame, high 5.36-5.46, high at half resolution 5.11, ultra 5.90, CACAO high 6.08.
    add(choice("AO", "Ambient occlusion", Tab::Graphics, PG, { "Off", "Default", "On", "XeGTAO (ultra)", "CACAO" },
                        1,   // Default: the game as it shipped
               "The soft shadowing in corners, creases and where things touch. Default: the game's own, as it shipped. "
               "Off: none - a little faster.", 0), "ao");
    // Shagg 26 Nov 14:24 ("I think we should just remove XEGTAO"): XeGTAO (On, 2) is no longer offered - its cost at
    // high render resolutions became a problem. Store::view turns a saved On / Ultra / CACAO into Default; the indexes
    // keep their meaning. Indirect lighting (SSIL) ran on XeGTAO's depth pyramid and goes with it.
    // Notes/80 s.16 (Gears2-Native): PCSS for Gears 3's dynamic shadows (--gow2_pcss), Gears 3 only, opt-in.
    add(choice("SoftShadows", "Soft shadows", Tab::Graphics, PG, { "Game's own", "PCSS High (experimental)", "PCSS Ultra (experimental)" }, 0,
               "Contact-hardening soft shadows (PCSS) for the dynamic shadows of characters and moving objects: sharp where a "
               "shadow touches what casts it, softer further away, instead of the game's same small blur everywhere. Ultra "
               "takes more samples and draws the shadow maps at the render resolution for finer edges. Experimental: about "
               "0.4 ms (High) / 0.7 ms (Ultra) a frame at 4K on an RTX 5090 in our tests, more on slower cards. "
               "Game's own: the original.", 0), "pcss");
    add(choice("Shake", "Camera shake (roadie run)", Tab::Graphics, PG, { "Original", "Less", "Off" }, 0,
               "The camera shake while roadie-running. Less halves the game's own shake; Off removes it.", 373), "iniedit", "", true);
    // GitHub #474: the walking / ambient camera-bone shake, a sibling of the roadie-run one (appended, own id). The camera
    // bone's weight (GetTargetAlpha, native; read in the Gears 2 TU6 and Gears 3 TU6 code) is, off roadie run,
    // OXMShakyCamDampeningFactor x (AlphaWhenIdle up to 1 with the pawn's speed) + InCombatAlphaBonus, so the factor
    // is the share of the bone's motion kept (smaller = less shake). Less halves both terms (half the shake); Off zeroes
    // them. The combat bonus is also added on roadie run, so this nudges that shake in combat a little too. The keys
    // are in the camera bone's own section in all four games (factor 0.15 and bonus 0.1 in Gears 1 / 2, 0.125 and 0.05
    // in Gears 3 / Judgment, whose roadie-run factor moved to GearPawn); Gears 1's and Judgment's code was not read
    // (same keys, same class).
    add(choice("ShakeWalk", "Camera shake (walking)", Tab::Graphics, PG, { "Original", "Less", "Off" }, 0,
               "The camera sway while walking or standing still (the camera follows the character's body), and the "
               "small extra shake in combat (also while roadie-running). Less halves the game's own; Off removes it. "
               "Roadie run has its own option.", 0), "iniedit");
    // GitHub #546 (Gears 2): explosions' camera shake (explosion_shake.cpp: GearExplosionActor.Explode's two shake calls
    // are stepped over). 0.7.3 parity: Gears 3 / Judgment (their explosion_shake.cpp: GearExplosionActor.ChooseCameraShake
    // returns None)
    add(choice("ShakeExplosion", "Camera shake (explosions)", Tab::Graphics, PG, { "Original", "Off" }, 0,
               "The jolt of the camera when something explodes near you (grenades, rockets, Boomers, mortar"
               "s, barrels). Off removes it; other shakes keep their own options.", 0), "g2explosionshake");
    // GitHub #483: steps of 1 (were 5) - the launcher's slider and the in-game menu's move by the step with the pad
    add(number("Fov", "Field of view (%)", Tab::Graphics, Kind::Int, PG, 80, 130, 1, 100,
               "100 = the original. Widens (or narrows) every camera view by this much.", 374), "iniedit", "", true);
    // PR #43 (legoliamneeson): strict occlusion queries (--gow2_renderer_queries=strict), off by default in every game.
    // Per game, Gears 3 and Judgment only (where it was tried: walls hiding light flares); not in the preset.
    // Job 620 (PR #43 bbb7cee: batched result copies, early submits, wake on GPU completion - Judgment Museum 93 fps
    // with it vs 94 off, Gears 3 Gridlock steadier): on by default in Gears 3 and Judgment, where light showed through
    // walls (GitHub #30, #41). Gears 2 keeps it off by default, as in the PR.
    // GitHub #75 (report 28b2db29): Gears 2 shows flares through walls for the same reason (every ZPass query answered
    // with the fake count 1000). Now offered and on by default there too, as in Gears 3 / Judgment. If distant surfaces
    // flicker (jobs 139-140, the old late-answer path), turn it off; Lens Flares off is the other workaround.
    // 0.4.5 (Shagg 3 Nov, to-do 23): Real occlusion is no longer a player setting - the launcher sends a fixed value per
    // game at launch (real_occlusion() below): on in Gears 2, Gears 3 and Judgment on DirectX 12 (not under Wine /
    // Proton), off in Gears 1 (froze its title screen) and wherever the answers can't be had.

    // ---- Controls ------------------------------------------------------------------------------------------------
    add(make("Mnk", "Keyboard and mouse (Gears layout)", Tab::Controls, Kind::Bool, SH, 0,
             "WASD move, mouse look, left click fire, right click aim, Space cover/roll, F melee, E use, Q look at, R reload, "
             "Tab Tac/Com, 1-4 weapons, middle click / Z zoom, C left-stick click, Esc / Enter pause, Backspace back. A "
             "controller still works.", 378));
    // GitHub #104: keep the controller's button prompts with Keyboard and mouse on (Steam Input gyro players)
    add(make("PadPrompts", "Controller button prompts", Tab::Controls, Kind::Bool, SH, 0,
             "With Keyboard and mouse on, keep the game's controller button prompts instead of the key caps "
             "(for example when Steam Input sends a controller as keyboard and mouse).", 0));
    // GitHub #249: a manual button-prompt style (the runtime's --gow_button_prompts; auto could pick PlayStation for an
    // Xbox pad when a Sony device was also connected). GitHub #464: Steam Deck / Steam Controller (one style for both).
    // PR #492: Xbox One = the drawn Xbox glyphs ("xbox"); Original = the game's own Xbox 360 prompts, nothing drawn over
    // them ("original"). Original is last: the saved value is the index.
    // GitHub #543 (Gears 3 / Judgment): the game's own view acceleration (GearPlayerInput.bViewAccelEnabled=TRUE in their
    // Xbox360-GearInput.ini; ViewAcceleration ramps the turn rate up past a stick threshold) - Off = a linear stick
    if (g == Game::Gears3 || g == Game::Judgment)
        add(choice("LookAccel", "Look acceleration", Tab::Controls, OWN, { "Original", "Off" }, 0,
                   "Gears 3 and Judgment: holding the right stick fully over speeds the camera up after a moment, which "
                   "makes aiming feel uneven. Off turns at one steady speed for each stick position (GitHub #543).", 0), "iniedit");
    // GitHub #543 (videos: the turn slows down over an enemy): the game's aim friction. GearWeapon.FrictionMultiplierRange
    // (X=0.125,Y=0.55) in Xbox360-GearWeapon/-MP/-FFA.ini scales the turn rate while the crosshair is over a target
    // (vehicle and mounted guns override it with 0.55..0.55); (X=1,Y=1) = no slowdown. Adhesion (the pull) is left as is.
    if (g == Game::Gears3 || g == Game::Judgment)
        add(choice("AimFriction", "Aim friction", Tab::Controls, OWN, { "Original", "Off" }, 0,
                   "Gears 3 and Judgment: the camera turns slower while the crosshair is over an enemy (the game's aim "
                   "assist). Off keeps the same turn speed on and off a target. Also applies online (GitHub #543).", 0), "iniedit");
    add(choice("PromptStyle", "Button prompt style", Tab::Controls, SH,
               { "Automatic", "Xbox One", "PlayStation", "Nintendo Switch", "Steam Deck / Steam Controller", "Original" }, 0,
               "Which controller's buttons the game shows. Automatic follows the controller in use; Original keeps "
               "the game's own Xbox 360 prompts.", 0));
    // 0.2.0 (GitHub #2): up to 20 (was 5) - the mouse drives the right stick, so slow moves sat inside the game's stick
    // dead zone at 5. True mouse look (no stick limits) is planned.
    // 0.2.1: native mouse look - the value is the multiplier on the mouse counts (Shagg 15:59: 1.0 far too fast, 0.5
    // better at 1600 DPI); the old right-stick way gets twice it (its old default 1.0 at 0.5)
    // GitHub #195: steps of 0.01 (were 0.05) for fine tuning; the slider moves one step per key / pad press
    add(number("Sens", "Mouse sensitivity", Tab::Controls, Kind::Float, SH, 0.01, 2, 0.01, 0.5,
               "How fast the mouse turns the camera. 0.5 is a good start; lower it for a high-DPI mouse, raise it for a "
               "low-DPI one.", 381, 2));
    // 0.6.5 (Shagg 16 Nov 22:22: "simple thumbstick deadzones like those found in popular emulators"): one slider per
    // stick, 0-50 % in 1 % steps (was one 6-step choice for both). The old saved "DeadZone" choice is read into both
    // (Store::load). Same runtime switches as before (left_ / right_stick_deadzone_percentage, a fraction), read per poll.
    // GitHub #377 (Shagg 19 Nov: "Joystick deadzone settings are a staple ... One slider for each stick"): from 1 up the
    // slider is the stick's WHOLE dead zone - round, rescaled from its edge - and the game's own (30 % on movement in
    // every game; on the camera 20-30 % in Gears 1, 30 % in Gears 2, 20 % in Judgment, none in Gears 3's binding) is
    // taken out of its bindings (build_args), so 5 means 5 %. 0 = the game's own, unchanged. Replaces the anti-dead
    // zone sliders of c0db23a and the "Radial stick dead zone" choice (GitHub #95; a saved one moves to the right slider).
    add(number("DeadZoneL", "Left stick dead zone (%)", Tab::Controls, Kind::Int, SH, 0, 50, 1, 0,
               "How far the left stick moves before you start walking. 0 = the game's own (about 30). From 1 up it "
               "replaces the game's own: lower for quicker response, higher if the stick drifts. With keyboard and "
               "mouse on, it is added to the game's own instead.", 382));
    add(number("DeadZoneR", "Right stick dead zone (%)", Tab::Controls, Kind::Int, SH, 0, 50, 1, 0,
               "How far the right stick moves before the camera turns. 0 = the game's own (20 to 30; Gears 3 has its "
               "own). From 1 up it replaces the game's own: lower for finer aiming, higher if the camera drifts.", 0));
    // GitHub #97: controller layouts (SDK patch 55, pad_remap). Custom = CogBox.ini [Pad] Remap=, e.g. "a=b,b=a" - 0.6.3:
    // edited on the Controls tab (page.cpp pad_layout_section, PadMap in the header).
    add(choice("PadLayout", "Controller layout", Tab::Controls, SH,
               { "Game's own", "Southpaw (sticks swapped)", "A and B swapped", "Bumpers and triggers swapped",
                 "Custom (choose below)" }, 0,
               "Moves the controller's buttons and sticks before the game sees them; the button prompts then show the "
               "controller button that does each action (with the Original prompt style: the game's own buttons). Custom: choose the button for each of the game's buttons in the list "
               "below (one layout for all four games, kept in CogBox.ini under [Pad] Remap=).", 0), "padlayout");
    // Shagg 24 Nov: Judgment moved its buttons (Coalesced_INT.bin, job 1921: LB grenades, Y switch weapon, D-pad up point
    // of interest, D-pad down tactical display) and has no option to bring the old ones back (Epic, Engadget 12 Dec 2012).
    // This moves them back with pad_remap (src=dst: the controller's button -> the game's): D-pad up throws a grenade,
    // LB opens the tactical display, Y looks at the point of interest, D-pad down switches weapon (Judgment carries two
    // weapons, no pistol slot). Only with Controller layout = Game's own (one remap at a time).
    add(make("ClassicButtons", "Original Gears buttons", Tab::Controls, Kind::Bool, PG, 0,
             "Judgment's controller buttons laid out as in Gears of War 1, 2 and 3: D-pad up throws a grenade, LB opens the "
             "tactical display, Y looks at the point of interest and D-pad down switches weapon (Judgment has no pistol "
             "slot). The button prompts show these buttons too. Needs Controller layout: Game's own.", 0),
        "classicbuttons");
    add(make("Vibration", "Controller vibration", Tab::Controls, Kind::Bool, SH, 1, "The controller's rumble.", 383));   // no PS1 tooltip
    // GitHub #245 (SDK patch 98, --pad_adaptive_triggers): the game sets the DualSense's trigger feel per weapon. All
    // four games, each when its exe has the weapon table; per game, off by default.
    add(make("AdaptiveTriggers", "DualSense adaptive triggers", Tab::Controls, Kind::Bool, PG, 0,
             "PS5 DualSense controllers only (USB or Bluetooth): the triggers push back, click or buzz to match the weapon "
             "in your hands, and shake while the chainsaw revs. Other controllers are not affected. If Steam Input is on "
             "for the controller, Steam keeps the triggers.", 0), "adaptivetriggers");
    // 0.6.3 (GitHub #245, SDK patch 104, --pad_trigger_rumble): Xbox One / Series impulse triggers, from the same weapon
    // table. Shared (one controller, one choice for every game); off by default: the runtime switches SDL to its raw
    // input controller driver for it, which SDL itself turned off by default in May 2025 ("Disable
    // SDL_HINT_JOYSTICK_RAWINPUT by default": Windows could stop delivering raw controller input until a reboot).
    add(make("TriggerRumble", "Trigger rumble (Xbox controllers)", Tab::Controls, Kind::Bool, SH, 0,
             "Xbox One and Series controllers over USB or the Xbox Wireless Adapter (Bluetooth may give none), with Steam"
             " Input off for the controller: the motors in the triggers kick with each shot (harder for shotguns and "
             "heavy weapons) and buzz while the chainsaw revs or a minigun or flamethrower fires. Nothing while "
             "Controller vibration is off, here or in the game's options. While this is on, every Xbox-style controller "
             "(Xbox 360 and pads in XInput mode too) is read through Windows raw input: until its first button press the "
             "triggers, the Guide button and rumble may not work right, split-screen players may get their controllers in"
             " another order, and rarely Windows stops sending controller input until the PC restarts - untick this if a "
             "controller misbehaves. PlayStation controllers are not affected.", 0), "triggerrumble",
        "Vibration");
    add(make("LowLag", "Lower input lag", Tab::Controls, Kind::Bool, SH, 1,
             "Fewer frames waiting in line between the game and your screen, so the controller feels quicker. May cost a few "
             "fps on a busy graphics card; untick to compare.", 385), "lowlag");


    // ---- Gameplay ------------------------------------------------------------------------------------------------
    // 0.3.0 (Shagg 13:43): no "Start at" chapter option in any game - a level opened by its URL skips the game's own
    // chapter start (checkpoint, scripting), so a chapter could look broken that plays fine from the game's Chapter
    // Select. A player's older saved "Start" value is ignored (below).
    add(choice("Version", "Game version", Tab::Gameplay, OWN, { "Title Update (latest)", "(no longer offered)" },   // 0.6.6: one version; the option is not shown
               0,   // COGBox (Shagg 19:46): the PGO build is the default - Gears 2's and Gears 3's title-update builds
                    // (the PS1 has G3Version = 1, the disc; Gears 3's chat built both its exes with PGO, job 143)
               "Title updates are now required: every game runs with its last patch from Epic (Gears 2 and 3: TU6, Judgment: "
               "TU4, Gears 1: TU5). Disc-only versions are no longer supported.", 324), "version");
    // cg050: no "Faster game code" option. 0.6.3 (Shagg 11-15): the faster build is the only one shipped - no -normal
    // exe, no crash fallback (CogBox.ini [FastCode] of 0.5.0-0.6.2 is ignored; upgrade_cleanup.cpp drops it)
    // GitHub #443 / #403: the games themselves allow two local players ("Only two signed-in gamer profiles..."). 0.7.2
    // (Shagg 3 Dec, #403): 3 and 4 come back where the game's exe lifts that limit (max_local_players: the exe has
    // ue3_four_local_players); with an older exe they stay greyed.
    add(choice("Players", "Players", Tab::Gameplay, PG, { "1", "2 (split-screen)", "3 (split-screen)", "4 (split-screen)" }, 0,
               "Local split-screen co-op, one controller each. In the game, choose Campaign > Play Split-Screen; player 2 is "
               "signed in automatically. If a controller shows up twice, turn off Steam Input or DS4Windows.", 325), "players");
    // GitHub #136 (ebercr): two-player split side by side, a --<game>_split_vertical cvar in all four games.
    add(choice("SplitLayout", "Two-player split", Tab::Gameplay, PG, { "Top and bottom (game's)", "Side by side" }, 0,
               "How the screen is split for 2 players. Side by side suits ultrawide monitors and stays for the whole session. "
               "3 and 4 players keep the game's own split.", 325), "splitlayout");
    // SDK patches 117 + 128 (GitHub #420): which controller or keyboard and mouse each split-screen player uses. One
    // dropdown per player, shown only with 2 or more players (page.cpp); each keeps "<device key> ## <name last seen>"
    // (input_devices.h). Empty = Auto: the devices nobody chose, keyboard and mouse first, then controllers in order.
    for (int k = 1; k <= 4; k++) {
        const std::string id = "PlayerDevice" + std::to_string(k), label = "Player " + std::to_string(k) + " input";
        Option o = make(id.c_str(), label.c_str(), Tab::Gameplay, Kind::Text, SH, 0,
                        "What this player uses in split-screen: a controller, or the keyboard and mouse. Auto takes what "
                        "nobody chose - keyboard and mouse first, then controllers in order - and shows what it will be "
                        "(Player 1 on Auto gets the keyboard and mouse; pick a controller for Player 1 and the next Auto "
                        "player gets them). A device can drive one player: choosing it again takes it from the earlier "
                        "player. Your choice is kept if a controller is unplugged; plug it in again and it is used.", 325);
        o.max_len = 400;
        add(std::move(o), "playerdevice");
    }
    // 0.3.5 (GitHub #72, SDK patch 49b): System Link over a LAN or a LAN VPN (Radmin VPN, ZeroTier, Hamachi). Off = the
    // runtime behaves exactly as before ("No Network Connection").
    add(make("SystemLink", "System Link - LAN play", Tab::Gameplay, Kind::Bool, PG, 0,
             "Lets the game's System Link find and join games on other PCs on your network (or on a LAN VPN "
             "such as Radmin VPN, ZeroTier or Hamachi; not internet VPNs like NordVPN). Title Update versions only. "
             "Voice chat is not supported yet. Windows may ask about the firewall: "
             "allow Private networks.", 325), "syslink");
    // 0.4.8 (GitHub #229, clovis-junior): the other players' addresses, as the reporter's extra-args.txt line
    // --net_peer_ip=... did (SDK patch 49b / 50) - typed here instead. IPv4 only (Radmin VPN 26.x, ZeroTier, Hamachi).
    {
        Option o = make("PeerIps", "Friends' IP addresses", Tab::Gameplay, Kind::Text, SH, 0,
                        "Optional - for System Link over a VPN such as Radmin VPN when the other player's game doesn't show "
                        "up. Type the OTHER players' IPv4 addresses (Radmin VPN shows them, e.g. 26.10.20.30), commas between "
                        "several. With 3 or more PCs every player lists all the others. Empty = find games on the network "
                        "as usual.", 325);
        o.max_len = 255;
        add(std::move(o), "syslinkpeers");
    }
    // GitHub #306: keep fallen enemies longer - the game's corpse count cap (ini) and, where the script has them, its
    // corpse timers (console 'set'); "Game's own" sends nothing. Cutscenes still clear bodies.
    add(choice("DeadBodies", "Dead bodies", Tab::Gameplay, PG, { "Game's own", "More", "Many" }, 0,
               "How many fallen enemies stay on the ground, and for how long. More and Many keep more bodies for longer; "
               "this costs some performance and memory. Bodies are still cleared at cutscenes.", 0), "iniedit");
    // In-match chat (PR #421): Y / U, the keys in KEYBOARD KEYS
    add(make("MatchChat", "In-match chat", Tab::Gameplay, Kind::Bool, SH, 1,
             "In a match, Y opens chat to everyone and U chat to your team; messages show on the left of the screen. "
             "Off: the keys do nothing and no messages are shown.", 0));
    add(choice("MatchChatBackground", "Chat background", Tab::Gameplay, SH, { "Dark see-through", "None" }, 0,
               "Dark see-through: the messages sit on a dark panel with a red edge. None: just the text, outlined so it "
               "stays readable, so less of the game is covered.", 0));
    add(make("SkipLogos", "Skip the intro logos", Tab::Gameplay, Kind::Bool, PG, 0,
             "Starts at the title screen without the publisher / studio logo films. The loading film and cutscenes still play.", 326),
        "skiplogos");
    // Xe-GearUI.ini [Engine.UIScreenObject] AnimationDebugMultiplier=8.0 - the engine's UI animation
    // time multiplier, so the menus' animations play 8 times faster and every screen feels snappier
    add(make("UiAnimSpeed", "Fast menu animations", Tab::Gameplay, Kind::Bool, PG, 0,
             "Menu animations play 8 times faster (the game's own UI animation multiplier), so screens, lists and "
             "pop-ups feel snappier. Original: the game as it shipped.", 0), "uianimspeed");
    // insane050 (Shagg, 0.5.0): Insane is unlocked from the start in all four games; this setting (off) brings back the
    // original rule. GitHub #174 (Flippage's Gears 3 recomp, 26d6448): the menus see Insane unlocked; the profile is untouched
    add(make("OriginalUnlocks", "Original unlock rules", Tab::Gameplay, Kind::Bool, OWN, 0,
             "On: Insane difficulty unlocks only after you finish the campaign, as in the original game. Off: Insane can be "
             "chosen from the start. Achievements work as usual.", 0),
        "originalunlocks");
    // GitHub #89 (francoissubke-blip's tip): bots in Horde. 0.6.3 fix: Back is "GBA_Scoreboard | Friends" (no NetMode
    // change, no cheat flag), so it is safe to leave on in every mode
    add(make("HordeBots", "Horde bots", Tab::Gameplay, Kind::Bool, OWN, 0,
             "Back / View shows the scoreboard as usual and, in a Horde game you host, also fills your team to five with bots "
             "(they respawn every wave). It does nothing in Versus, in the lobbies or in someone else's game. For bots in Versus "
             "use the lobby's own bot setting.", 0),
        "hordebots");
    // GitHub #558 (Gears 3): a hosted public Horde session keeps its open slots (horde_open_session.cpp)
    add(make("HordeOpenSession", "Public Horde stays open (experimental)", Tab::Gameplay, Kind::Bool, OWN, 0,
             "In a public Horde match you host, the free places stay open so other players can still find and join it (the game otherwise closes the match to the players already in it). Untested with several players; turn it off if joining fails.", 0),
        "hordeopen");
    // GitHub #544 (Gears 3): Versus bots - uneven teams and a difficulty per team (versus_bots.cpp, in the game's own
    // AddBot). The lobby's bot count still decides how many bots there are.
    add(choice("VersusBotsCog", "Versus bots on COG", Tab::Gameplay, OWN,
               { "Game's own (even teams)", "0", "1", "2", "3", "4", "5", "6", "7", "8", "9" }, 0,
               "In a Versus match you host with bots: how many of the lobby's bots join COG; the rest join Locust. "
               "Example: 2 bots on COG + you against 5 Locust bots = set the lobby to 7 bots and this to 2. Versus only: Horde, "
               "Beast (Gears 3), Wingman and Training Grounds keep their own teams.", 0),
        "versusbots");
    // GitHub #308 (Gears 1): Versus bots - the game has none; versus_bots.cpp adds them at the start of the match.
    add(choice("G1VersusBots", "Versus bots (Gears 1)", Tab::Gameplay, OWN,
               { "Off", "1", "2", "3", "4", "5", "6", "7", "8" }, 0,
               "Gears 1 has no bots of its own: in a Versus match you host (Warzone, Execution, Assassination), this many bots"
               " join the smaller team at the start of the match, played by the campaign's Locust AI. A private match can then start with just you. Experimental.", 0),
        "g1versusbots");
    add(choice("VersusBotsDiffCog", "COG bots' difficulty", Tab::Gameplay, OWN,
               { "Game's own", "Casual", "Normal", "Hardcore", "Insane" }, 0,
               "In a Versus match you host: the difficulty of the bots on COG. Game's own = the lobby's bot difficulty. "
               "Not Horde, Beast, Wingman or Training Grounds.", 0),
        "versusbots");
    add(choice("VersusBotsDiffLocust", "Locust bots' difficulty", Tab::Gameplay, OWN,
               { "Game's own", "Casual", "Normal", "Hardcore", "Insane" }, 0,
               "In a Versus match you host: the difficulty of the bots on Locust. Game's own = the lobby's bot difficulty. "
               "Not Horde, Beast, Wingman or Training Grounds.", 0),
        "versusbots");
    // GitHub #342 (Shagg 16 Nov: "the F keys are stupid"): the cheats you pick are simply on - no keys. The game applies
    // them whenever you have a body, again after every level start, checkpoint and respawn (ue3/auto_cheats.h), never in
    // Versus. The text shared by the four options' tips:
#define CHEAT_RULES " Campaign and the wave modes (Horde, Beast, Survival) only - never in Versus. Gears 1 and 2: games on " \
                    "this PC only. Gears 3 and Judgment: also a System Link or online game you host - please keep it to " \
                    "your own games. Achievements and saves are your own business."
    add(make("CheatGod", "God mode", Tab::Gameplay, Kind::Bool, SH, 0,
             "Cheat: you take no damage." CHEAT_RULES, 0), "cheatauto");
    add(make("CheatWeapons", "All weapons and ammo", Tab::Gameplay, Kind::Bool, SH, 0,
             "Cheat: every weapon and full ammo, given again at every level start, checkpoint and respawn." CHEAT_RULES, 0),
        "cheatweapons");
    add(choice("CheatSpeed", "Game speed", Tab::Gameplay, SH, { "Normal", "Slow motion (3/4)", "Slow motion (1/2)",
               "Slow motion (1/4)" }, 0,
               "Cheat: the whole game runs slower (in a game you host, for every player). The game's own slow-motion "
               "moments still play as made." CHEAT_RULES, 0), "cheatauto");
    add(make("CheatHud", "Hide the HUD", Tab::Gameplay, Kind::Bool, SH, 0,
             "No HUD while you play - for screenshots and videos. With Cheat keys on, F11 shows it again." CHEAT_RULES, 0),
        "cheatauto");
    add(make("Cheats", "Cheat keys (F9-F11)", Tab::Gameplay, Kind::Bool, SH, 0,
             "The developers' keys in game: F9 free camera (Gears 1: fly through walls), F10 freeze the world, F11 hide / "
             "show the HUD." CHEAT_RULES, 327), "cheats");
#undef CHEAT_RULES
    // Shagg 23 Nov (docs/logging.md): how much the game writes to its log for a bug report - one value for all four games,
    // the same switches in each (log_switches(), one table). Everything is for one play: it goes back to Detailed after it.
    add(choice("LogLevel", "Logging for bug reports", Tab::Gameplay, SH,
               { "Normal", "Detailed (for a bug report)", "Everything (hard bugs, short plays)" }, 0,
               "Normal: the usual log. Detailed: extra lines that help us find a bug - frame time spikes, slow texture "
               "loads, renderer reports every 300 frames, mouse input, weapon and gameplay state - for a few MB more per "
               "hour and no visible slowdown. Everything: all of that plus heavy traces, a screenshot every 15 seconds "
               "(for the first 10 minutes), a bigger crash dump and a per-frame timing file - slower, and it writes up "
               "to a few hundred MB. Everything lasts for one play, then goes back to Detailed. Then press "
               "\"Collect logs for a bug report\" (BUG REPORTS, on this tab).", 0),
        "loglevel");
    add(make("Mutators", "Unlock all mutators", Tab::Gameplay, Kind::Bool, SH, 0,
             "Every mutator (gameplay modifier) available from the start. Writes nothing to your profile.", 328), "mutators");
    // First-person camera (Gears 3, Gears 2, Judgment; layer3 first_person.cpp): the game's own camera moved to the
    // eyes for the walking / crouching / aiming modes (roadie run stays third person); every other camera mode keeps its third-person view
    if (kOfferFirstPerson) add(make("FirstPerson", "First-person camera (experimental)", Tab::Gameplay, Kind::Bool, PG, 0,
             "Experimental - the game's own camera moves to your character's eyes while you walk, crouch and aim. In "
             "roadie run, cover, executions, vehicles, turrets and cutscenes it goes back to the usual over-the-shoulder "
             "view. Page Up switches it off and on in the game. Gears 2, Gears 3 and Judgment.", 0), "firstperson");
    // Shagg 31 Oct: the level select menu is no longer offered (the port's --gowj_level_select stays for testing)
    // 0.2.0 (GitHub #4): the game's own language - the runtime's user_language (Xbox language IDs, issue #4's table)
    add(choice("Lang", "Game language", Tab::Gameplay, PG,
               { "Default (English)", "English (US)", "English (UK)", "French", "German", "Italian", "Spanish (Spain)",
                 "Spanish (Latin America)", "Portuguese (Brazil)", "Polish", "Russian", "Czech", "Hungarian", "Dutch",
                 "Danish", "Finnish", "Norwegian", "Swedish", "Japanese", "Korean", "Chinese (Traditional)",
                 "Chinese (Simplified)" }, 0,
               "The language of the game's own text and voices - every language the US and European releases have. Only "
               "the languages on your copy of the game are there; the others fall back to English. European copies have "
               "the most. Takes effect when the game starts.", 0), "lang");
    // GitHub #87: voices in another language than the text (layer 2 --ue3_voice_language: the game's localised packages
    // *_LOC_<lang>.xxx are served from the voice language's twins). Only languages whose packages are on the copy work.
    add(choice("VoiceLang", "Voice language", Tab::Gameplay, PG,
               { "Same as the game language", "English", "French", "German", "Italian", "Spanish (Spain)",
                 "Spanish (Latin America)", "Polish", "Russian", "Japanese" }, 0,
               "The language of the spoken dialogue, separately from the menus and text (Game language). Needs that "
               "language's voice files on your copy (European copies have English, French, German, Italian, Spanish). "
               "Subtitles stored with the voices may follow them.", 0), "voicelang");
    // ---- Audio (GitHub #425) -------------------------------------------------------------------------------------
    // The runtime's sound output (SDK patch 126): every game's, so one value for all four. The id "Mute" is kept from
    // when it was the only sound option (on Gameplay), so saved settings keep it.
    {
        Option o = make("AudioDevice", "Output device", Tab::Audio, Kind::Text, SH, 0,
                        "Which speakers or headphones the game plays its sound on. System default follows the device "
                        "Windows uses for sound, also when you change it while playing. Choose a device to always use "
                        "that one. If the device you chose is not plugged in, the system default is used.", 0);
        o.max_len = 160;
        add(std::move(o), "audiodevice");
    }
    add(choice("AudioChannels", "Speaker setup", Tab::Audio, SH,
               { "Automatic", "Mono", "Stereo", "5.1 surround", "7.1 surround" }, 0,
               "How the game's 5.1 sound is laid out for your speakers. Automatic plays 5.1 on a surround device and "
               "folds it to stereo otherwise. Stereo also suits headphones. Mono puts everything on both sides, for one "
               "speaker or one ear. 7.1 surround is for 7.1 speakers: the surround channels play on both the side and "
               "back speakers.", 0),
        "audiochannels");
    add(make("NightMode", "Night mode", Tab::Audio, Kind::Bool, SH, 0,
             "Evens out the volume: quiet dialogue comes up and explosions and gunfire are softer, so you can play at a "
             "low volume without missing speech or waking anyone.", 0),
        "nightmode");
    add(make("Mute", "Mute when the game is not the active window", Tab::Audio, Kind::Bool, SH, 0,
             "Silences the game while another window is in front; the sound comes back when you click back into the game.", 386),
        "mute");
    // Shagg 23 Nov: each game's own audio menu sliders (ue3/audio_menu.h, --<game>_audio_music / _effects / _dialogue),
    // now on #441's Audio tab. First choice sends nothing (the game keeps its own value); a change made in the game's
    // menu comes back here when the game closes (audio_menu_readback). docs/audio.md.
    {
        std::vector<std::string> steps = { "Game's own" };
        for (int i = 0; i <= kAudioMenuMax; ++i) steps.push_back(std::to_string(i));
        add(choice("AudioMusic", "Music volume", Tab::Audio, OWN, steps, 0,
                   "The game's own Music volume slider (its Options > Audio), set when the game starts. Game's own: "
                   "leave it as the game has it. A change you make in the game's menu shows here after the game closes.", 0),
            "audiomenu");
        add(choice("AudioEffects", "Effects volume", Tab::Audio, OWN, steps, 0,
                   "The game's own Effects volume slider (its Options > Audio), set when the game starts. Game's own: "
                   "leave it as the game has it. A change you make in the game's menu shows here after the game closes.", 0),
            "audiomenu");
        add(choice("AudioDialogue", "Dialogue volume", Tab::Audio, OWN, steps, 0,
                   "The game's own Dialogue volume slider (its Options > Audio), set when the game starts. Game's own: "
                   "leave it as the game has it. A change you make in the game's menu shows here after the game closes.", 0),
            "audiomenu");
    }
    (void)gi;
    return v;
}

double clamp_value(const Option& o, double x, const Environment* env) {
    switch (o.kind) {
    case Kind::Bool: return x != 0 ? 1 : 0;
    case Kind::Choice: {
        double mx = o.max;
        if (o.id == "Monitor" && env) mx = std::max(0, env->screen_count);   // PS1 147, 300: 1 + N entries
        return std::max(0.0, std::min(mx, std::nearbyint(x)));
    }
    case Kind::Int: return std::max(o.min, std::min(o.max, std::nearbyint(x)));
    case Kind::Float: return std::max(o.min, std::min(o.max, x));
    case Kind::Text: return 0;   // the text is in Settings::t
    }
    return x;
}

bool cap_exe(const Environment& e, const std::string& n) {
    // 0.3.0 (Shagg 14:02, Gears 1's Graphics tab greyed): the compiler builds some short option names inside the code a
    // few letters at a time ("gow1_ani" ...), so a text search misses them. Every Gears 1 build COGBox ships has these.
    static const char* const k_gears1_has[] = { "gow1_aniso16", "gow1_trilinear", "gow1_ini_edits", "gow1_skip_logos",
                                                "gow1_texture_pool_mb", "gow1_max_fps" };
    for (const char* h : k_gears1_has)
        if (n == h && e.cap.exe_has && e.cap.exe_has("gow1_tiling_off")) return true;   // any Gears 1 exe since job 697
    // 0.3.0 (job 733): --gow2_aspect / --gowj_aspect are short enough to be split the same way (job 730's gow2.exe: no
    // "gow2_aspect" text) - their description, a long literal, is searched instead
    if ((n == "gow2_aspect" || n == "gowj_aspect" || n == "gow1_aspect") && e.cap.exe_has &&
        e.cap.exe_has("the shape. Empty = 21:9")) return true;
    // Discord 16 Nov (Horde bots greyed in Gears 2 on 0.6.3): 0.6.3's gow2.exe has no "gow2_horde_bots" text either - the
    // start of its description is searched (the 0.6.3 exe has it)
    if (n == "gow2_horde_bots" && e.cap.exe_has && e.cap.exe_has("GitHub #237 (francoissubke-blip's tip")) return true;
    // GitHub #485: the social pop-up switches by their descriptions as well (the same in all four games)
    if (n == "cogbox_social_notify_online" && e.cap.exe_has && e.cap.exe_has("Social: a pop-up when a friend comes online")) return true;
    if (n == "cogbox_social_notify_playing" && e.cap.exe_has && e.cap.exe_has("Social: a pop-up when a friend starts a game")) return true;
    // Shagg 24 Nov: Gears 3's no-dynamic-shadows switch by its description as well
    if (n == "gow3_patch_no_dynamic_shadows" && e.cap.exe_has && e.cap.exe_has("no dynamic (projected) shadows at all (Canary Performance A")) return true;
    // review 20 Nov: "gow2_ao_half" is as short as those - the start of its description is searched as well
    if (n == "gow2_ao_half" && e.cap.exe_has && e.cap.exe_has("XeGTAO at half resolution (test, Shagg 20 Nov)")) return true;
    // review 20 Nov: the native HDR switches of Judgment and Gears 1 are 15-letter names too
    if (n == "gowj_hdr_native" && e.cap.exe_has && e.cap.exe_has("Opt in to experimental native HDR grading and post-scene FXAA")) return true;
    if (n == "gow1_hdr_native" && e.cap.exe_has && e.cap.exe_has("Opt in to experimental native HDR grading and motion blur")) return true;
    // 0.6.6: --gowN_native_lines (true 1080p) by the start of its description, the same in all four games
    if (n.size() > 13 && n.compare(n.size() - 13, 13, "_native_lines") == 0 && e.cap.exe_has &&
        e.cap.exe_has("Experiment (true 1080p): the game's own screen height in lines")) return true;
    return e.cap.exe_has && e.cap.exe_has(n);
}
bool cap_rt(const Environment& e, const std::string& n) { return e.cap.runtime_has && e.cap.runtime_has(n); }
bool cap_file(const Environment& e, const std::string& n) { return e.cap.file_next_to_exe && e.cap.file_next_to_exe(n); }
}  // namespace (rel049: fsr_vulkan / fsr_vulkan_on are declared in gears_settings.h and used by page.cpp)
// fsr049: FSR upscaling on Vulkan - the exe has the AMD FSR SDK 2.4 Vulkan upscaler (its switch's description, a long
// literal, is searched: short names can be split by the compiler) and AMD's Vulkan loader + upscaler DLLs are there.
bool fsr_vulkan(const Environment& e) {
#ifdef COGBOX_WIN32_SHIM
    // COGBox-linux: the native games carry AMD FSR 3.1 built for Linux (libamd_fidelityfx_vk.so in their lib folder)
    if (e.native) return cap_exe(e, "AMD FSR 3.1 for Linux upscaling");
#endif
    return cap_exe(e, "AMD FSR SDK 2.4 Vulkan upscaler") && cap_file(e, "amd_fidelityfx_loader_vk.dll") &&
           cap_file(e, "amd_fidelityfx_upscaler_vk.dll");
}
// Review: and the player turned "FSR on Vulkan (experimental)" on (--gow2_fsr_vulkan defaults to false)
bool fsr_vulkan_on(const Settings& s, const Environment& e) {
#ifdef COGBOX_WIN32_SHIM
    if (e.native) return fsr_vulkan(e);   // COGBox-linux: no "FSR on Vulkan (experimental)" box natively - Vulkan is all there is
#endif
    return s.b("FsrVulkan") && fsr_vulkan(e);
}
int ultrawide_sharp_scale(Game g, const Settings& s, const Environment& e) {
    const Option* uw = find_option(g, "Ultrawide");   // as build_args' on(): only when Ultrawide is really sent
    const bool wide = uw && s.b("Ultrawide") && available(*uw, g, effective_version(g, s, e), s, e).ok;
    if (!wide || e.monitor_w <= 0 || e.monitor_h <= 0) return 0;
    // (review) only an exe that takes the monitor's shape (build_args sends --gowN_aspect only then; else Canary's 21:9)
    if (!cap_exe(e, g == Game::Gears3 ? "gow3_aspect" : g == Game::Judgment ? "gowj_aspect" : g == Game::Gears1 ? "gow1_aspect" : "gow2_aspect")) return 0;
    if (!(double(e.monitor_w) / e.monitor_h > 16.0 / 9.0 + 0.01)) return 0;   // the games keep 16:9 / Canary's 21:9 then
    return std::clamp(static_cast<int>(std::ceil(e.monitor_w / 1280.0 - 1e-9)), 1, 4);
}
// the scene rows each game makes for the monitor's shape (wider than 16:9): Gears 2 an even number (gow2
// game_patches.cpp), Gears 3 / Gears 1 a multiple of 8 (ue3/aspect.h SceneRows), Judgment an even number then the next
// multiple of 8 (gowj uwshape::Height, then GowjWideHeight (h + 4) / 8 * 8, GitHub #396); 240-720 in all four
static long ultrawide_rows(Game g, const Environment& e) {
    const double rows = 1280.0 * e.monitor_h / e.monitor_w;
    if (g == Game::Judgment) {   // 0.7.0 review: the game's two steps exactly
        const long even = std::clamp(std::lround(rows / 2.0) * 2, 240L, 720L);
        return std::clamp((even + 4) / 8 * 8, 240L, 720L);
    }
    const long step = g == Game::Gears2 ? 2 : 8;
    return std::clamp(std::lround(rows / step) * step, 240L, 720L);
}
std::string ultrawide_picture_size(Game g, int index, const Settings& s, const Environment& e, bool* sharpest) {
    if (sharpest) *sharpest = false;
    const int sharp = ultrawide_sharp_scale(g, s, e);
    if (!sharp || index < 0 || index > 3) return std::string();
    const int k = index + 1;
    const long h = ultrawide_rows(g, e);   // 3440x1440 -> scene 1280x536 in all four
    if (sharpest) *sharpest = k == sharp;
    return std::to_string(1280 * k) + "x" + std::to_string(h * k);
}
int expected_render_scale(Game g, const Settings& s, const Environment& e) {
    const int r = s.i("Resolution") + 1;   // 1-4 = 1x-4x, 5 = Match my monitor, 6 = 1080p (drawn at 1x)
    if (r >= 1 && r <= 4) return r;
    if (r != 5) return 1;
    if (e.monitor_w <= 0 || e.monitor_h <= 0) return 2;   // as the game does without a monitor size
    // as shadow_renderer.cpp's "Match my monitor": by width for a wider game image, else the 16:9 shape
    // review r1953: Ultrawide counts only when it is really sent (an available option, as build_args' on())
    const Option* uw = find_option(g, "Ultrawide");
    const bool wide = uw && s.b("Ultrawide") && available(*uw, g, effective_version(g, s, e), s, e).ok;
    const double need = wide ? e.monitor_w / 1280.0 : std::min(e.monitor_w / 1280.0, e.monitor_h / 720.0);
    return std::clamp(static_cast<int>(std::ceil(need - 1e-9)), 1, 4);
}
bool performance_1080_base(Game g, const Settings& s, const Environment& e) {
    static const char* const k_lines[kGameCount] = { "gow2_native_lines", "gow3_native_lines", "gowj_native_lines",
                                                     "gow1_native_lines" };
    if (!cap_exe(e, k_lines[static_cast<int>(g)]) || !cap_exe(e, "gow2_renderer_edram_extended") ||
        !cap_exe(e, "_native_lines: UI scene viewport"))
        return false;
    // with Ultrawide really sent: only an exe that scales the wide picture too (as the 1080p render resolution)
    const Option* uw = find_option(g, "Ultrawide");
    const bool wide = uw && s.b("Ultrawide") && available(*uw, g, effective_version(g, s, e), s, e).ok;
    return !wide || cap_exe(e, "the wide picture is scaled the same way");
}
int output_lines(Game g, const Settings& s, const Environment& e) {
    const int r = s.i("Resolution");
    if (r == 5) return 1080;   // the 1080p choice (true lines or upscaled 720p: the picture is 1080 lines either way)
    if (r == 6) return 768;
    if (r == 7) return 900;
    if (r == 8) return 800;   // 0.7.0: 800p (Steam Deck)
    return 720 * expected_render_scale(g, s, e);
}
// 0.7.0 (Steam Deck, Shagg 28 Nov): the picture is 16:10 (1152x720 at 720 lines) - Aspect ratio 16:10, or Auto on a
// 16:10 screen, without Ultrawide; the same rule as build_args' --video_mode_width=1152.
static bool picture_16_10(Game g, const Settings& s, const Environment& e) {
    if (s.b("Ultrawide")) return false;
    // (review) only when the launcher really sends the 16:10 mode: the option must be available (build_args' avail())
    const Option* o = find_option(g, "AspectRatio");
    if (!o || !available(*o, g, effective_version(g, s, e), s, e).ok) return false;
    const int ar = s.i("AspectRatio");
    const bool screen1610 = e.monitor_w > 0 && e.monitor_h > 0 && e.monitor_w * 100 >= e.monitor_h * 155 &&
                            e.monitor_w * 100 <= e.monitor_h * 165;
    return ar == 3 || (ar == 0 && screen1610);
}
TrueUpscale true_upscale_plan(Game g, int m, const Settings& s, const Environment& e) {
    TrueUpscale t;
    if (m < 1 || m > 3) return t;
    // an exe whose game screen goes below 720 lines (its native-lines description says so), with what 1080 lines need
    if (!cap_exe(e, "a smaller screen for a true upscale") || !performance_1080_base(g, s, e)) return t;
    const int out_scale = expected_render_scale(g, s, e);
    const bool plain = s.i("Resolution") <= 3 && scene_mode_fits(m, out_scale, m == 2 && out_scale == 3);
    if (plain) return t;   // the existing whole-number pair (or 4K Performance from 1080 lines) already upscales
    t.in = m == 1 ? 2 : 1;
    t.out = m == 1 ? 3 : m == 2 ? 2 : 3;
    t.output_lines = output_lines(g, s, e);
    // Job b2397e (1080p Performance, 540 lines): the games round the screen's lines up to a multiple of 8 (544) and only
    // keep a 16:9 screen when its width is exactly 16/9 of that (968x544 is not: Gears 2's UI went 4:3, 736x544, and
    // the upscaler never found the scene). Both hold only for multiples of 72 (360, 432, 504 ...). So the game draws
    // the first such count whose picture (lines x out) is at least the output - the upscaler still gets its exact pair
    // (1080p Performance: 576 lines, scene 1024x576 -> 2048x1152) and the presenter resamples the last few per cent to
    // the window (--gow2_present_native_size): 1152 -> 1080.
    // 0.7.0 (Steam Deck): a 16:10 picture's width is 1.6 x the lines, a whole multiple of 8 only when the lines are a
    // multiple of 40 (360 -> 576x360; 288 would give 460.8) - so 16:10 takes multiples of 40 (and 8), 16:9 of 72.
    const int step = picture_16_10(g, s, e) ? 40 : 72;
    t.lines = ((t.output_lines + t.out - 1) / t.out + step - 1) / step * step;
    if (t.lines < 240 || t.lines >= 720) return t;   // (720: the plain pair; more is no smaller screen)
    t.ok = true;
    return t;
}
bool scene_mode_real(Game g, int m, const Settings& s, const Environment& e) {
    if (m < 1 || m > 3) return false;
    const int out = expected_render_scale(g, s, e);
    return (s.i("Resolution") <= 3 && scene_mode_fits(m, out, performance_1080_base(g, s, e))) || true_upscale_plan(g, m, s, e).ok;
}
Availability scene_mode_choice_available(Game g, int m, const Settings& s, const Environment& e) {
    if (scene_mode_real(g, m, s, e)) return Availability{};
    return scene_mode_choice_available(m, expected_render_scale(g, s, e), performance_1080_base(g, s, e));
}
namespace {

std::vector<std::string> gpu_list(const Environment& env) {
    if (env.gpus.empty() && !env.gpu_name.empty()) return { env.gpu_name };
    return env.gpus;
}
std::string gpu_main(const Environment& env) { return env.gpu_name.empty() ? main_gpu(env.gpus) : env.gpu_name; }

const char* section_name(int g) { return g == 0 ? "Gears2" : g == 1 ? "Gears3" : g == 2 ? "Judgment" : "Gears1"; }
int section_game(const std::string& s) {
    for (int g = 0; g < kGameCount; ++g) if (s == section_name(g)) return g;
    return -1;
}

// Gears 1's disc has Coalesced.<lang> for chi deu esm esn fra int ita jpn kor (Gears1-Native notes/01-release): the
// Lang choices it can show (indices into the Lang list; 20 = Chinese (Traditional) for "chi" - the 2006 Asian release).
bool gears1_lang(int idx) {
    switch (idx) {
    case 0: case 1: case 2: case 3: case 4: case 5: case 6: case 7: case 18: case 19: case 20: return true;
    default: return false;
    }
}

}  // namespace

// NVIDIA DLSS frame generation: the exe has --gow2_dlss_fg_mode and NVIDIA's Streamline files are next to it (shipped
// with COGBox since 0.4.8)
bool dlss_fg_present(const Environment& env) {
    if (!cap_exe(env, "gow2_dlss_fg_mode") && !cap_exe(env, "NVIDIA DLSS frame generation multiplier")) return false;
    static const char* const k_files[] = { "sl.interposer.dll", "sl.common.dll", "sl.dlss_g.dll", "sl.reflex.dll",
                                           "sl.pcl.dll", "nvngx_dlssg.dll" };
    for (const char* f : k_files) if (!cap_file(env, f)) return false;
    return true;
}

bool framegen_choice_hidden(int index, const Environment& env) {
    if (index == k_fgDropped) return true;   // 0.6.6: a dropped choice - never listed
    return framegen_is_dlss(index) && !dlss_fg_present(env);
}

// Notes/83: the game runs on Vulkan - chosen, or Proton / Wine's Automatic / Vulkan (as in the arguments below)
bool runs_vulkan(const Settings& s, const Environment& env) {
    if (env.native) return true;   // Linux port: the native build has only the Vulkan renderer
    if (env.mac) return false;   // r4 bug 1: never Vulkan on a Mac (CrossOver's Vulkan 1.2; the renderer needs 1.3)
    const int wapi = s.i("WineApi");
    // 0.6.8 (GitHub #443, Shagg 24 Nov): Automatic is DirectX 12 under Proton / Wine too (smoother than Vulkan on Steam
    // Deck); a machine where it closes at start (exit code 3) is moved to Vulkan by play_poll (WineApi 1, remembered)
    const bool wineDx = env.wine && s.i("Api") == 0 && (wapi == 2 || wapi == 0);
    return s.i("Api") == 1 || (env.wine && !wineDx);
}

// vkwarn2-049: Shagg's RC2-7 (3 runs, NVIDIA overlay off) did not freeze; with it on every run froze (jobs 1463-1471).
// The launcher can't see the game's process, and the overlay's on / off setting has no documented place to read, so
// the warning shows on every Vulkan + NVIDIA + AMD frame generation choice; the game log says whether the hook loaded.
const char* const k_fgVkNvidiaWarning =
    "Can freeze on NVIDIA cards with Vulkan while the NVIDIA overlay (NVIDIA App / Alt+Z) is on. Turn the overlay off, or use DirectX 12 for frame generation.";
bool fg_vk_nvidia_warning(const Settings& s, const Environment& env) {
    return s.i("FrameGen") == 1 && runs_vulkan(s, env) && icase_search(gpu_main(env), "NVIDIA|GeForce|Quadro");
}

Availability framegen_choice_available(int index, const Environment& env, bool vulkan) {
    Availability a;
    if (env.native) {   // COGBox-linux: AMD FidelityFX and NVIDIA Streamline are Windows libraries (and the engine cap
        a.ok = false;    // would still be halved for frames nobody generates)
        a.why = "Native Linux build: frame generation isn't available (its AMD / NVIDIA libraries are Windows-only).";
        return a;
    }
    // GitHub #397: AMD FSR frame generation on a Ryzen 5 3500U's Vega 8 (2 GB of its own, Windows) - slow, late
    // controls, and the game ended (0xC0000409) inside AMD's library as the frame-generation context was made. Frame
    // generation needs spare GPU time and video memory that such graphics do not have (AMD lists RX 5000 and up), so
    // on Windows it is not offered below 3.5 GB of the card's own memory. Unknown size (0) and Proton / Wine (the
    // Steam Deck runs it, notes/83) are left alone; DLSS has its own hardware check.
    if (index == 1 && !env.wine && env.vram_mb && env.vram_mb < 3500) {
        a.ok = false;
        a.why = "Needs a graphics card with 4 GB or more of its own video memory.";
        return a;
    }
    if (vulkan) {   // notes/83: AMD FSR frame generation only (DLSS-G is DirectX 12 only); experimental
        if (index >= 2) { a.ok = false; a.why = "DirectX 12 only."; }
        else if (index == 1 && (!cap_file(env, "amd_fidelityfx_framegeneration_vk.dll") ||
                                !cap_file(env, "amd_fidelityfx_loader_vk.dll"))) {
            a.ok = false;
            a.why = "This build has no AMD frame generation files for Vulkan.";
        } else if (index == 1 && !cap_exe(env, "Vulkan: AMD frame-generation swap chain made")) {
            a.ok = false;
            a.why = "On Vulkan this needs the game's next build.";
        } else if (index == 1 && !cap_rt(env, "SDK patch 69")) {
            a.ok = false;
            a.why = "On Vulkan this needs the next runtime (SDK patch 69).";
        }
        return a;
    }
    if (index == 1 && !cap_file(env, "amd_fidelityfx_framegeneration_dx12.dll")) {
        a.ok = false;
        a.why = "This build has no AMD frame generation files.";
    } else if (index == k_fgDropped) {
        a.ok = false; a.why = "No longer offered.";
    } else if (framegen_is_dlss(index)) {
        const std::string gpu = gpu_main(env);
        const bool rtx50 = icase_search(gpu, "RTX ?50[0-9]0|RTX PRO [0-9]+ Blackwell");
        const bool rtx40 = icase_search(gpu, "RTX ?40[0-9]0|RTX [0-9]+ Ada");
        // Shagg 7 Nov: the third-party MFG Unlocker (github.com/dashdogy/MFG-Unlocker, its DLL beside the game as
        // dxgi.dll) runs DLSS frame generation on RTX 20 / 30 - tested 2x / 3x on an RTX 3080 Ti. Unofficial.
        // 0.4.8 AMD / SteamOS review: a dxgi.dll beside the game is also ReShade, Special K or a DXVK copy, so only an
        // NVIDIA GeForce RTX name on Windows proper counts (under Wine frame generation is off anyway).
        // 0.4.8 launcher review: and only the unlocker's own DLL - its version resource says ProductName "MFG Unlocker"
        // (source/native/single_version.rc upstream, since v1.5.0); any other dxgi.dll keeps the RTX 40 / 50 rules.
        const bool unlocker = !env.wine && env.cap.file_product_has && env.cap.file_product_has("dxgi.dll", "MFG Unlocker") &&
                              icase_search(gpu, "NVIDIA|GeForce") && icase_search(gpu, "RTX");
        if (!dlss_fg_present(env)) { a.ok = false; a.why = "Needs NVIDIA's Streamline files next to the game."; }
        else if (unlocker) { /* every multiplier: the unlocker reports what the card can do */ }
        else if (index == 2 && !rtx40 && !rtx50) { a.ok = false; a.why = "Needs an NVIDIA RTX 40 or 50 series graphics card."; }
        else if (index >= 3 && !rtx50) { a.ok = false; a.why = "Needs an NVIDIA RTX 50 series graphics card."; }
    }
    return a;
}

// ---- The model ------------------------------------------------------------------------------------------------------
const std::vector<Option>& options(Game g) {
    static const std::vector<Option> all[kGameCount] = { make_options(Game::Gears2), make_options(Game::Gears3), make_options(Game::Judgment),
                                                         make_options(Game::Gears1) };
    return all[static_cast<int>(g)];
}
const char* option_since(const std::string& id) {   // 0.7.3 (#564): add a line here with each new option
    static const std::pair<const char*, const char*> k[] = {
        { "ShakeExplosion", "0.7.2" }, { "LookAccel", "0.7.2" }, { "UiAnimSpeed", "0.7.2" }, { "HordeOpenSession", "0.7.2" },
        { "VersusBotsCog", "0.7.2" }, { "VersusBotsDiffCog", "0.7.2" }, { "VersusBotsDiffLocust", "0.7.2" },
        { "AimFriction", "0.7.3" }, { "G1Shadows", "0.7.3" } };
    for (const auto& [i, v] : k) if (id == i) return v;
    return "";
}
bool version_newer(const std::string& a, const std::string& b) {
    if (a.empty()) return false;
    if (b.empty()) return true;
    auto parts = [](const std::string& s) { std::vector<int> v; int n = 0; bool any = false;
        for (char ch : s) { if (ch >= '0' && ch <= '9') { n = n * 10 + (ch - '0'); any = true; } else if (ch == '.') { v.push_back(n); n = 0; any = false; } else break; }
        if (any || !v.empty()) v.push_back(n); return v; };
    const std::vector<int> x = parts(a), y = parts(b);
    for (size_t i = 0; i < std::max(x.size(), y.size()); ++i) {
        const int p = i < x.size() ? x[i] : 0, q = i < y.size() ? y[i] : 0;
        if (p != q) return p > q;
    }
    return false;
}

const Option* find_option(Game g, const std::string& id) {
    for (const Option& o : options(g)) if (o.id == id) return &o;
    return nullptr;
}
const char* tab_name(Tab t) {
    switch (t) {
    case Tab::Display: return "Display";
    case Tab::Graphics: return "Graphics";
    case Tab::Controls: return "Controls";
    case Tab::Gameplay: return "Gameplay";
    case Tab::Audio: return "Audio";   // GitHub #425
    case Tab::Achievements: return "Achievements";   // achievements part 4
    }
    return "?";
}

// PS1 263-285
Availability can(Game g, const std::string& f, Version ver, const Environment& env) {
    const int gi = static_cast<int>(g);
    auto no = [](const std::string& why) { Availability a; a.ok = false; a.why = why; return a; };
    if (f == "version") {
        // Title updates required (0.4.0): the disc-only version is no longer supported in any game
        if (g == Game::Gears2 || g == Game::Gears3) return no("Title updates are now required - this game always runs with its Title Update 6.");
        else if (g == Game::Gears1) return no("Gears 1 always runs with its Title Update 5.");
        else return no("Judgment always runs with its Title Update 4.");
    } else if (f == "start" || f == "prebuild") {
        if ((g == Game::Judgment || g == Game::Gears1) && start_names(g).size() < 2)
            return no(not_yet(gi, f == "start" ? "its chapter list is coming" : "needs its chapter list"));
    } else if (f == "presentsharpen") {   // GitHub #496: the shared renderer's present RCAS
        if (!cap_exe(env, "gow2_present_sharpen")) return no(not_yet(gi, "needs its next build"));
    } else if (f == "fsr1") {   // COGBox-linux: the resize pass's FSR 1 EASU (its cvar's description names it)
#ifndef COGBOX_WIN32_SHIM
        return no("Native Linux build only for now.");   // 0.7.2 merge review: a saved 1 never reaches a Windows game
#endif
        if (!cap_exe(env, "AMD FidelityFX FSR 1's edge-adaptive EASU")) return no(not_yet(gi, "needs its next build"));
    } else if (f == "fpsdetails") {   // GitHub #516: 0.7.0 review - greyed for an exe without the details line
        if (!cap_exe(env, "gow2_fps_bar_details")) return no(not_yet(gi, "needs its next build"));
    } else if (f == "loglevel") {   // docs/logging.md: the shared renderer's frame log (layer 0) marks an exe that has the switches
        if (!cap_exe(env, "Frame log: every frame's time and its cause")) return no(not_yet(gi, "needs its next build"));
    } else if (f == "achpopups") {   // achievements part 2: the text is in cogbox_ach_style's description
        if (!cap_exe(env, "COGBox achievement popups")) return no(not_yet(gi, "needs its next build"));
    } else if (f == "hdrhighlights") {   // 0.6.2: the native HDR scene (PsychoV35) of Gears 2 and Gears 3 only
        if (g != Game::Gears2 && g != Game::Gears3) return no("Gears 2 and Gears 3 only (their native HDR).");
        if (!cap_exe(env, "gow2_hdr_highlights")) return no(not_yet(gi, "needs its next build"));
    } else if (f == "hdrcompressedlut") {
        if (g != Game::Gears3) return no("Gears 3 native HDR only.");
        if (!cap_exe(env, "gow3_hdr_compressed_lut")) return no(not_yet(gi, "needs its next build"));
    } else if (f == "gamefps") {
        if (g == Game::Judgment || g == Game::Gears1) return no(not_yet(gi, "game's own counter"));
    } else if (f == "ultrawide") {   // 0.2.0: Judgment too (--gowj_ultrawide, a new build); Gears 1 when gow1.exe has it
        if (g == Game::Judgment && !cap_exe(env, "gowj_ultrawide")) return no(not_yet(2));
        if (g == Game::Gears1 && !cap_exe(env, "gow1_ultrawide")) return no(not_yet(gi, "needs its next build"));
        // 23 Nov parity pass: Gears 1's --gow1_ultrawide is written from the generated code and has not been run yet
        // (its menus / HUD at a non-720 height are unknown) - greyed until a run has looked; it works from the command line
        if (g == Game::Gears1) return no("Experimental in Gears 1 - not tested yet.");
    } else if (f == "aspect43") {   // 0.4.9: SDK patch 70; Gears 1's video-mode code is not checked yet
        // 0.6.5: Gears 1 letterboxed a 16:10 mode to 16:9 (job 1969) until --gow1_no_aspect_lock (its view's constrain flag)
        if (g == Game::Gears1 && !cap_exe(env, "gow1_no_aspect_lock")) return no(not_yet(gi, "needs its next build"));
        if (!cap_rt(env, "video_mode_widescreen")) return no(not_yet(gi, "needs the next runtime (SDK patch 70)"));
    } else if (f == "cheatauto" || f == "cheatweapons") {   // GitHub #342: console.cpp's --ue3_cheat_* (a long literal: cap_exe)
        if (!cap_exe(env, "GitHub #342: the HUD hidden whenever a player exists")) return no(not_yet(gi, "needs its next build"));
        // all weapons needs the game's cheat manager: Gears 3 only makes one with its patched script package (below)
        if (f == "cheatweapons" && g == Game::Gears3 && ver == Version::TitleUpdate && env.update_ready)
            return no("Gears 3: not with Title Update 6 yet (it shows a dirty-disc error with it).");
    } else if (f == "cheats" && (g == Game::Gears2 || g == Game::Judgment || g == Game::Gears1)) {   // GitHub #264: --gow2_cheats / --gowj_cheats / --gow1_cheats (no package patch, so no TU check)
        // the option's description, a long literal (a short name can be built a few letters at a time - cap_exe)
        // (0.6.5, #342: the description was rewritten - either text)
        if (!cap_exe(env, "GitHub #264: developer cheats on hotkeys") && !cap_exe(env, "GitHub #264 / #342: the developers' cheat keys"))
            return no(not_yet(gi, "needs its next build"));
    } else if (f == "cheats" || f == "mutators") {
        if (g != Game::Gears3) return no(not_yet(gi));
        if (ver == Version::TitleUpdate && env.update_ready)
            return no("Gears 3: not with Title Update 6 yet (it shows a dirty-disc error with it).");
    } else if (f == "splitlayout") {   // GitHub #136: every game has its own cvar (load-time script patch)
        if (!cap_exe(env, std::string(k_procNames[gi]) + "_split_vertical")) return no(not_yet(gi, "needs its next build"));
    } else if (f == "levelsel") {
        if (g != Game::Judgment) return no(not_yet(gi));
    } else if (f == "bloom") {   // Canary: Gears 2 / 3 / Judgment; Gears 1's bloom shares its blur (DoF option there)
        if (g == Game::Gears1) return no("Gears 1: its bloom is drawn with the depth-of-field blur - Depth of field off softens it.");
    } else if (f == "dynshadows") {   // job b2397d: [SystemSettings] DynamicShadows=False - Gears 2 / 3 / Judgment
        // Gears 1 has no [SystemSettings]; its A/B added keys the game may not read and stayed inconclusive.
        if (g == Game::Gears1) return no("Gears 1 has its own: Shadows (Gears 1).");
    } else if (f == "filmgrain") {
        if (g != Game::Judgment) return no("Judgment only.");
        if (!cap_exe(env, "gowj_no_film_grain")) return no(not_yet(gi, "needs its next build"));
    } else if (f == "blurfx" || f == "doffx") {   // GitHub #179: Gears 1 by Canary's TU5 patches, the others by ini
        if (g == Game::Gears1 && !cap_exe(env, f == "blurfx" ? "gow1_no_motion_blur" : "gow1_no_gaussian_blur"))
            return no(not_yet(gi, "needs its next build"));
    } else if (f == "inifx") {   // motion blur, depth of field, lens flares: [SystemSettings] switches
        if (g == Game::Gears1) return no("Gears 1's engine (2006) has no setting for this.");
    } else if (f == "shadowdetail") {   // 0.6.4: [SystemSettings] shadow sizes (Gears 1's 2006 engine has none there)
        if (g == Game::Gears1) return no("Gears 1's engine (2006) has no shadow-size setting - see Shadows (Gears 1).");
    } else if (f == "meshlod") {   // 0.7.0: GitHub #113 again, one step
        if (g == Game::Gears1) return no("Gears 1's engine (2006) is not offered this (its character LOD was never tested).");
    } else if (f == "drawdist") {
        if (g == Game::Gears2) return no(not_yet(0, "its config has no draw-distance setting"));
        if (g == Game::Gears1) return no("Gears 1's engine (2006) has no draw-distance setting.");
    } else if (f == "iniedit") {   // the options sent through --ue3_ini_edits; Gears 1 (flat Coalesced.ini) when gow1.exe edits it
        if (g == Game::Gears1 && !cap_exe(env, "gow1_ini_edits")) return no(not_yet(gi, "needs its next build"));
    } else if (f == "skiplogos" || f == "trilinear") {
        if (g == Game::Gears2 && !env.g2_disc_ini_edits) return no(not_yet(0, "needs the next Gears 2 build"));
        if (g == Game::Gears1 && !cap_exe(env, f == "skiplogos" ? "gow1_skip_logos" : "gow1_trilinear")) return no(not_yet(gi, "needs its next build"));
    } else if (f == "uianimspeed") {
        if (g != Game::Gears2) return no("Gears 2 only.");
    } else if (f == "originalunlocks") {   // insane050: the exe must have the unlock (else the game's own rule applies anyway)
        // 0.6.1 (GitHub #284): Gears 1's unlock works since 0.5.0 (UIAction_IsInsaneUnlocked hook, checked by Shagg) but
        // the launcher still hid it from job 1519's first try - offered when the exe has that hook (its log text names it)
        if (g == Game::Gears1 && !cap_exe(env, "UIAction_IsInsaneUnlocked"))
            return no(not_yet(gi, "its Insane check isn't hooked in this build - the game's own rule applies"));
        if (!cap_exe(env, "Unlock Insane difficulty from the start")) return no(not_yet(gi, "needs its next build"));
    } else if (f == "firstperson") {   // --gow3_ / --gow2_ / --gowj_first_person: its option's description (a long
        // literal - a short name can be built a few letters at a time, cap_exe), the same text in all three exes
        if (g != Game::Gears3 && g != Game::Gears2 && g != Game::Judgment) return no(not_yet(gi));
        if (!cap_exe(env, "First-person camera (experimental): the game's own camera at eye level"))
            return no(not_yet(gi, "needs its next build"));
    } else if (f == "versusbots") {   // GitHub #544
        if (g != Game::Gears3 && g != Game::Judgment && g != Game::Gears2) return no("Gears 1 has its own: Versus bots (Gears 1).");
        if (!cap_exe(env, "ue3_bots_cog")) return no(not_yet(gi, "needs its next build"));
    } else if (f == "g2explosionshake") {   // GitHub #546
        if (!cap_exe(env, g == Game::Gears2 ? "GitHub #546: explosions no longer shake the camera" : g == Game::Gears3
                         ? "gow3_no_explosion_shake" : g == Game::Judgment ? "gowj_no_explosion_shake" : "gow1_no_explosion_shake"))
            return no(not_yet(gi, "needs its next build"));
    } else if (f == "g1versusbots") {   // GitHub #308
        if (g != Game::Gears1) return no("Gears 1 only - the other games have the lobby's own bots.");
        if (!cap_exe(env, "GitHub #308: Versus (Warzone, Execution, Assassination)")) return no(not_yet(gi, "needs its next build"));
    } else if (f == "hordeopen") {   // GitHub #558
        if (g != Game::Gears3 && g != Game::Judgment) return no("Gears 3 and Judgment only.");   // 0.7.3: Judgment's Survival / Overwhelm
        if (!cap_exe(env, g == Game::Gears3 ? "GitHub #558: a public Horde match you host keeps its free slots open"
                                            : "gowj_horde_open_session")) return no(not_yet(gi, "needs its next build"));
    } else if (f == "hordebots") {   // GitHub #89 (Gears 3), #237 (Gears 2)
        if (g != Game::Gears3 && g != Game::Gears2) return no("Gears 2 and 3 only.");
        if (!cap_exe(env, g == Game::Gears2 ? "gow2_horde_bots" : "gow3_horde_bots")) return no(not_yet(gi, "needs its next build"));
    } else if (f == "ssil") {   // screen-space indirect lighting: every game whose exe has it
        if (!cap_exe(env, "screen-space indirect lighting (SSILVB")) return no(not_yet(gi, "needs its next build"));
    } else if (f == "pcss") {   // notes/80 s.16; Judgment draws its dynamic shadows with the same three shaders as Gears 3
        if (g != Game::Gears3 && g != Game::Judgment) return no("Gears 3 and Judgment only.");
        if (!cap_exe(env, "soft shadows (PCSS) for the dynamic shadows")) return no(not_yet(gi, "needs its next build"));
    } else if (f == "dofscale") {   // GitHub #105
        if (g != Game::Gears3 && g != Game::Judgment) return no("Gears 3 and Judgment only.");
        if (!cap_exe(env, "GitHub #105: surface pitches")) return no(not_yet(gi, "needs its next build"));
    } else if (f == "mipfade") {
        if (g == Game::Gears2) return no(not_yet(0, "its config has no mip-fade setting"));
        if (g == Game::Gears1) return no("Gears 1's engine (2006) has no mip-fade setting - its sharper textures already show at once.");
    } else if (f == "aniso") {
        if (g == Game::Gears1 && !cap_exe(env, "gow1_aniso16")) return no(not_yet(gi, "needs its next build"));
    } else if (f == "texcache") {   // 0.6.4 (GitHub #341): layer 0's cvar, in every game's exe
        if (!cap_exe(env, "gow2_renderer_texture_cache_mb")) return no(not_yet(gi, "needs its next build"));
    } else if (f == "pool") {
        if (g == Game::Gears1 && !cap_exe(env, "gow1_texture_pool_mb")) return no(not_yet(gi, "needs its next build"));
    } else if (f == "syslink") {   // 0.3.5: SDK patch 49b (the runtime's net_system_link); Gears 2 first
        if (!cap_rt(env, "net_system_link")) return no(not_yet(gi, "needs its next build"));
        if (ver != Version::TitleUpdate) return no("System Link is for the Title Update version only.");   // Shagg 15:53
    } else if (f == "syslinkpeers") {   // 0.4.8 (GitHub #229): the runtime's net_peer_ip (SDK patch 49b / 50)
        if (!cap_rt(env, "net_peer_ip")) return no(not_yet(gi, "needs its next build"));
        if (ver != Version::TitleUpdate) return no("System Link is for the Title Update version only.");
    } else if (f == "framecap") {
        if (g == Game::Gears1 && !cap_exe(env, "gow1_max_fps")) return no(not_yet(gi, "needs its next build"));
    } else if (f == "lang") {   // the SDK runtime's --user_language / --user_country
        if (g == Game::Gears1 && !cap_rt(env, "user_language") && !cap_exe(env, "user_language")) return no(not_yet(gi, "needs its next build"));
    } else if (f == "voicelang") {   // GitHub #87: layer 2's ue3_voice_language
        if (!cap_exe(env, "ue3_voice_language")) return no(not_yet(gi, "needs its next build"));
        // GitHub #176 (job 1212): Gears 1's packages can't be checked by the export reader yet, so the swap now changes
        // nothing there (an unchecked swap crashed the game while loading) - greyed until the reader knows Gears 1
        if (g == Game::Gears1) return no(not_yet(gi, "its voice files can't be checked yet (GitHub #176)"));
    } else if (f == "adaptivetriggers") {   // GitHub #245: the runtime's pad_adaptive_triggers (SDK patch 98) and the
        // game's weapon table (its log line, a long literal; short names can be split - cap_exe). Gears 3, then Gears 2,
        // then Judgment and Gears 1.
        static const char* const k_weaponFeel[kGameCount] = {
            "Gears 2 weapon feel for DualSense pads", "Gears 3 weapon feel for DualSense pads",
            "Judgment weapon feel for DualSense pads", "Gears 1 weapon feel for DualSense pads"};
        if (!cap_rt(env, "DualSense adaptive triggers: games that support it") || !cap_exe(env, k_weaponFeel[gi]))
            return no(not_yet(gi, "needs its next build"));
    } else if (f == "triggerrumble") {   // 0.6.3 (GitHub #245): the runtime's pad_trigger_rumble (SDK patch 104) and the
        // game's trigger pulses (its log line, a long literal - cap_exe). Windows only: under Wine / Proton the raw input
        // driver it switches to is not Windows' own.
        static const char* const k_pulses[kGameCount] = {
            "Gears 2 trigger pulses for Xbox pads", "Gears 3 trigger pulses for Xbox pads",
            "Judgment trigger pulses for Xbox pads", "Gears 1 trigger pulses for Xbox pads"};
        if (!cap_rt(env, "Xbox impulse triggers: games that support it") || !cap_exe(env, k_pulses[gi]))
            return no(not_yet(gi, "needs its next build"));
        if (env.wine) return no(env.native ? "Not on Linux." : "Not under Proton / Wine.");
    } else if (f == "classicbuttons") {   // Shagg 24 Nov: Judgment only, through pad_remap (SDK patch 55)
        if (g != Game::Judgment) return no("Judgment only - the other games already use this layout.");
        if (!cap_rt(env, "pad_remap")) return no(not_yet(gi, "needs the next runtime (SDK patch 55)"));
    } else if (f == "padlayout") {   // GitHub #95 / #97: SDK patch 55
        if (!cap_rt(env, "pad_remap")) return no(not_yet(gi, "needs the next runtime (SDK patch 55)"));
    } else if (f == "gpucard") {   // 0.6.2 (GitHub #304): every game's renderer reads --gow2_graphics_card (layer 0)
        if (!cap_exe(env, "gow2_graphics_card") && !cap_exe(env, "the graphics card to use, by (part of) its name"))
            return no(not_yet(gi, "needs its next build"));
    } else if (f == "lowlag") {
        if (!cap_exe(env, "gow2_renderer_frames_in_flight")) return no(not_yet(gi, "needs its next build"));
    } else if (f == "scenescale") {
        if (!cap_exe(env, "gow2_upscale_mode")) return no(not_yet(gi, "needs its next build"));
    } else if (f == "dlssmodel") {   // 0.4.9
        if (!cap_exe(env, "gow2_dlss_preset")) return no(not_yet(gi, "needs its next build"));
        if (!cap_file(env, "nvngx_dlss.dll")) return no(not_yet(gi, "this build has no DLSS file"));
    } else if (f == "framegen") {
        if (!cap_exe(env, "gow2_frame_generation")) return no(not_yet(gi, "needs its next build"));
        if (!cap_file(env, "amd_fidelityfx_framegeneration_dx12.dll") && !dlss_fg_present(env))
            return no(not_yet(gi, "this build has no AMD or NVIDIA frame generation files"));
    } else if (f == "audiodevice" || f == "audiochannels" || f == "nightmode") {
        // GitHub #425: the runtime's switches (SDK patch 126), by the start of each one's description (a long literal;
        // in the runtime DLL, or in the exe of a game linked with the runtime)
        const char* needle = f == "audiodevice" ? "The sound output device, by its name as Windows lists it"
                             : f == "audiochannels" ? "Speaker setup: 0 = automatic"
                                                    : "Night mode: a gentle compressor on the game's sound";
        if (!cap_rt(env, needle) && !cap_exe(env, needle)) return no("Needs a newer COGBox build.");
    } else if (f == "audiomenu") {   // ue3/audio_menu.h (the ids cvar's description, the same literal in all four exes)
        if (!cap_exe(env, "Profile setting ids of the audio menu's music,effects,dialogue sliders")) return no(not_yet(gi, "needs its next build"));
        if (!kAudioMenuIdsKnown[gi]) return no(not_yet(gi, "the game's slider ids are not found yet"));
    } else if (f == "mute") {
        if (!cap_exe(env, std::string(k_procNames[gi]) + "_mute_unfocused")) return no(not_yet(gi, "needs its next build"));
    } else if (f == "ao") {   // 26 Nov: Off / Default only (XeGTAO removed) - the game's own [SystemSettings] AmbientOcclusion
        if (g == Game::Gears1) return no("Gears 1 has no ambient occlusion of its own.");
    } else if (f == "realocclusion") {   // PR #43: Gears 3 and Judgment; GitHub #75: Gears 2 too
        // an older Gears 2 exe without strict queries would only warn - keep the box greyed out for it
        if (g == Game::Gears2 && !cap_exe(env, "gow2_renderer_queries")) return no(not_yet(0, "needs its next build"));
        // 0.3.0: with Gears 1's shader pack it froze the title screen (frame 183, 14:10 runs) - off until that is fixed
        if (g == Game::Gears1) return no(not_yet(gi, "freezes Gears 1's title screen with its shader pack - off for now"));
    } else if (f == "mouseturncap") {   // --ue3_mouse_turn_cap (ue3/mouse_look.h): its option's description, a long literal
        if (!cap_exe(env, "limit mouse turning to controller speed (as on Xbox 360)")) return no(not_yet(gi, "needs its next build"));
    } else if (f == "wheelcycle") {   // SDK patch 143: the mouse wheel (binds and weapon cycling)
        if (!cap_rt(env, "mnk_wheel_weapon_cycle")) return no(not_yet(gi, "needs its next build (SDK patch 143)"));
    } else if (f == "walkkey") {   // GitHub #125: SDK patch 60 (the 0.4.5 runtime)
        if (!cap_rt(env, "keybind_walk")) return no(not_yet(gi, "needs its next build (SDK patch 60)"));
    } else if (f == "vsync") {   // launcher patch 0155
#ifdef COGBOX_WIN32_SHIM
        // COGBox-linux: the native runtime has no DirectX 12 (so no d3d12_present_vsync) and the option was hidden as
        // "needs its next build"; on Vulkan vsync is the present mode (IMMEDIATE switched off, below)
        if (!cap_rt(env, "vulkan_allow_present_mode_immediate")) return no(not_yet(gi, "needs its next build"));
#else
        if (!cap_rt(env, "d3d12_present_vsync")) return no(not_yet(gi, "needs its next build (SDK patch 37)"));
#endif
    }
    return Availability();
}

const std::vector<KeyAction> &key_actions(Game g)
{
    // The Gears layout COGBox has always sent (PS1 930-937), now one row each so the player can change them.
    static const std::vector<KeyAction> v = {
        { "keybind_right_trigger", "RT", "Fire", "LMB" },
        { "keybind_left_trigger", "LT", "Aim", "RMB" },
        { "keybind_a", "A", "Cover / roadie run / evade", "Space" },
        { "keybind_b", "B", "Melee / chainsaw", "F" },
        { "keybind_x", "X", "Use / pick up", "E" },
        { "keybind_y", "Y", "Look at / point of interest", "Q" },
        { "keybind_right_shoulder", "RB", "Reload (active reload)", "R" },
        { "keybind_left_shoulder", "LB", "Tactical display", "Tab" },
        { "keybind_dpad_left", "D-pad left", "Weapon (left)", "1" },
        { "keybind_dpad_right", "D-pad right", "Weapon (right)", "2" },
        // GitHub #350 (the games' own bindings, Coalesced_INT.bin: Gears 2 / 3 DPad_Up = GBA_Grenades, DPad_Down =
        // GBA_Pistols; Gears 1 the same per its manual): the rows said "Weapon (up)" on 3 and "Grenades" on 4, so 3 threw a
        // grenade and 4 drew the pistol. Shagg 16 Nov: 4 = grenade, 3 = pistol (as the labels promised; Judgment's too).
        { "keybind_dpad_up", "D-pad up", "Grenades", "4" },
        { "keybind_dpad_down", "D-pad down", "Pistol", "3" },
        { "keybind_rstick_press", "Right stick click", "Zoom", "MMB,Z" },
        { "keybind_lstick_press", "Left stick click", "Left stick click", "C" },
        { "keybind_start", "Start", "Pause menu", "Escape,Return" },
        { "keybind_back", "Back", "Back / scores", "Backspace" },
        { "keybind_walk", "-", "Walk", "None" },   // SDK patch 60: no key until chosen
    };
    // Judgment's own bindings (its Coalesced_INT.bin): LB = GBA_Grenades, Y = GBA_SwitchWeapon, D-pad up = GBA_POI, D-pad
    // down = GBA_Taccom, D-pad left / right = GBA_Weap2 / GBA_Weap1 (as the other games). GitHub #208 / #350: each key
    // keeps its meaning - 4 grenade, Q point of interest, Tab tactical display, 1 / 2 the weapons; Y (switch weapon) gets
    // 3 (Shagg 16 Nov).
    static const std::vector<KeyAction> judgment = [] {
        std::vector<KeyAction> j = v;
        for (KeyAction &k : j) {
            if (!strcmp(k.cvar, "keybind_left_shoulder")) { k.what = "Grenades"; k.def = "4"; }
            else if (!strcmp(k.cvar, "keybind_dpad_down")) { k.what = "Tactical display"; k.def = "Tab"; }
            else if (!strcmp(k.cvar, "keybind_y")) { k.what = "Switch weapon"; k.def = "3"; }
            else if (!strcmp(k.cvar, "keybind_dpad_up")) { k.what = "Look at / point of interest"; k.def = "Q"; }
        }
        return j;
    }();
    if (g == Game::Judgment) return judgment;
    return v;
}

std::string window_key(const Environment& env)
{
    static const std::string pre = "--bind_cogbox_fullscreen=";
    std::string key = kWindowKeyDefault;
    for (const std::string& raw : env.extra_args_lines) {   // as build_args reads extra-args.txt: one switch per line, # = comment
        const std::string l = trim(raw);
        if (l.compare(0, pre.size(), pre) != 0) continue;
        std::string v = trim(l.substr(pre.size()));
        if (v.size() >= 2 && v.front() == '"' && v.back() == '"') v = trim(v.substr(1, v.size() - 2));
        key = v.empty() ? std::string("None") : v;   // no value: the game has no key then
    }
    return key;
}

void sync_shared(const Store& st, const Environment* envs, Settings* pages, const bool* dirty, int prefer, bool* changed)
{
    std::map<std::string, double> v;        // the edits, merged: a later page overwrites, `prefer` goes last
    std::map<std::string, std::string> t;
    auto collect = [&](int g) {
        const Settings stored = st.view(static_cast<Game>(g), envs[g]);
        const Settings& s = pages[g];
        for (const Option& o : options(static_cast<Game>(g))) {
            if (o.scope == Scope::GameOwn) continue;
            if (o.kind == Kind::Text) {
                auto it = s.t.find(o.id);
                if (it != s.t.end() && it->second != stored.str(o.id)) t[o.id] = it->second;
            } else if (o.scope == Scope::Shared && s.has(o.id)) {
                // review r51 #1: compared as view() would show it - a stale Monitor above the screen count isn't an edit
                const double x = clamp_value(o, s.f(o.id), &envs[g]);
                if (!stored.has(o.id) || stored.f(o.id) != x) v[o.id] = x;
            }
        }
    };
    for (int g = 0; g < kGameCount; ++g) if (dirty[g] && g != prefer) collect(g);
    if (prefer >= 0 && prefer < kGameCount && dirty[prefer]) collect(prefer);
    for (int g = 0; g < kGameCount; ++g) {
        changed[g] = false;
        for (const Option& o : options(static_cast<Game>(g))) {
            if (o.scope == Scope::GameOwn) continue;
            if (o.kind == Kind::Text) {
                auto it = t.find(o.id);
                if (it != t.end() && pages[g].str(o.id) != it->second) { pages[g].t[o.id] = it->second; changed[g] = true; }
            } else if (o.scope == Scope::Shared) {
                auto it = v.find(o.id);
                if (it == v.end()) continue;
                const double x = clamp_value(o, it->second, &envs[g]);   // r51 #3: as this game's view() would hold it
                if (!pages[g].has(o.id) || pages[g].f(o.id) != x) { pages[g].v[o.id] = x; changed[g] = true; }
            }
        }
    }
}

// ---- 0.6.3: the Custom controller layout (see the header; the runtime's reader is input_system.cpp CurrentPadRemap) ----
namespace {
struct PadName { const char* token; const char* label; };
const PadName k_padNames[kPadInputs] = {
    { "a", "A" }, { "b", "B" }, { "x", "X" }, { "y", "Y" }, { "lb", "LB" }, { "rb", "RB" }, { "lt", "LT" }, { "rt", "RT" },
    { "ls", "Left stick click" }, { "rs", "Right stick click" }, { "back", "Back" }, { "start", "Start" },
    { "up", "D-pad up" }, { "down", "D-pad down" }, { "left", "D-pad left" }, { "right", "D-pad right" } };
}  // namespace

const char* pad_input_token(int i) { return i >= 0 && i < kPadInputs ? k_padNames[i].token : nullptr; }
const char* pad_input_label(int i) { return i >= 0 && i < kPadInputs ? k_padNames[i].label : nullptr; }

PadGlyphs pad_glyphs(int promptStyle, bool playStationPad)
{
    return pad_glyphs(promptStyle, playStationPad ? PadGlyphs::PlayStation : PadGlyphs::Xbox);
}

PadGlyphs pad_glyphs(int promptStyle, PadGlyphs connectedPad)
{
    switch (promptStyle) {
    case 1: return PadGlyphs::Xbox;
    case 2: return PadGlyphs::PlayStation;
    case 3: return PadGlyphs::Switch;
    case 4: return PadGlyphs::SteamDeck;
    case 5: return PadGlyphs::Xbox;   // PR #492 Original: the game's own Xbox 360 prompts
    default: return connectedPad;
    }
}

const char* pad_glyph_name(PadGlyphs s, const char* x)
{
    static const char* const k[][4] = {   // Xbox, PlayStation, Switch, Steam Deck
        { "A", "Cross", "B", "A" }, { "B", "Circle", "A", "B" }, { "X", "Square", "Y", "X" }, { "Y", "Triangle", "X", "Y" },
        { "LB", "L1", "L", "L1" }, { "RB", "R1", "R", "R1" }, { "LT", "L2", "ZL", "L2" }, { "RT", "R2", "ZR", "R2" },
        { "LS", "L3", "LS", "L3" }, { "RS", "R3", "RS", "R3" }, { "Back", "Share", "-", "View" }, { "Start", "Options", "+", "Menu" } };
    for (auto& m : k) if (std::strcmp(m[0], x) == 0) return m[static_cast<int>(s)];
    return x;
}

int pad_input_from_token(const std::string& token)
{
    std::string t;
    for (char c : token) t += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (int i = 0; i < kPadInputs; ++i) if (t == k_padNames[i].token) return i;
    return -1;
}

bool PadMap::same_layout(const PadMap& o) const
{
    if (sticks_swapped != o.sticks_swapped) return false;
    for (int i = 0; i < kPadInputs; ++i) if (to[i] != o.to[i]) return false;
    return true;
}

std::string pad_remap_clean(const std::string& spec)
{
    std::string clean;
    for (char c : spec) if (std::isalnum(static_cast<unsigned char>(c)) || c == '=' || c == ',') clean += c;
    return clean;
}

PadMap parse_pad_remap(const std::string& spec)
{
    PadMap m;
    const std::string clean = pad_remap_clean(spec);   // what the runtime is given
    size_t at = 0;
    while (at <= clean.size()) {
        size_t end = clean.find(',', at);
        if (end == std::string::npos) end = clean.size();
        const std::string item = clean.substr(at, end - at);
        at = end + 1;
        if (item.empty()) continue;   // ",," or a trailing comma: nothing to keep
        std::string low;
        for (char c : item) low += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (low == "sticks=swap") { m.sticks_swapped = true; continue; }
        const size_t eq = low.find('=');
        const int src = eq == std::string::npos ? -1 : pad_input_from_token(low.substr(0, eq));
        const int dst = eq == std::string::npos ? -1 : pad_input_from_token(low.substr(eq + 1));
        if (src >= 0 && dst >= 0) m.to[src] = dst;   // a later pair for the same button wins, as in the runtime
        else m.unknown.push_back(item);
    }
    return m;
}

std::string format_pad_remap(const PadMap& m)
{
    std::string out;
    auto put = [&](const std::string& s) { out += (out.empty() ? "" : ",") + s; };
    for (int i = 0; i < kPadInputs; ++i)
        if (m.to[i] != i && m.to[i] >= 0 && m.to[i] < kPadInputs) put(std::string(k_padNames[i].token) + "=" + k_padNames[m.to[i]].token);
    if (m.sticks_swapped) put("sticks=swap");
    for (const std::string& u : m.unknown) put(u);
    return out;
}

const char* pad_layout_preset(int layout)
{
    static const char* const k_layouts[4] = { "", "sticks=swap", "a=b,b=a", "lb=lt,lt=lb,rb=rt,rt=rb" };
    return layout >= 0 && layout < 4 ? k_layouts[layout] : "";
}

std::vector<int> pad_sources(const PadMap& m, int game_button)
{
    std::vector<int> v;
    for (int i = 0; i < kPadInputs; ++i) if (m.to[i] == game_button) v.push_back(i);
    return v;
}

PadAssign pad_assign(PadMap& m, int game, int pad)
{
    PadAssign r;
    if (game < 0 || game >= kPadInputs || pad < 0 || pad >= kPadInputs || m.to[pad] == game) return r;
    r.changed = true;
    r.took_from = m.to[pad];
    const std::vector<int> before = pad_sources(m, game);   // the buttons that pressed `game` until now
    m.to[pad] = game;
    if (!pad_sources(m, r.took_from).empty()) return r;     // something else still presses it
    // a swap: the button that pressed `game` takes over took_from - the game button's own first (the usual case)
    int q = -1;
    for (int b : before) if (b == game) q = b;
    if (q < 0 && !before.empty()) q = before.front();
    if (q >= 0) { m.to[q] = r.took_from; r.swapped = q; }
    else r.left_empty = true;
    return r;
}

// GitHub #496: the Sharpening (AMD CAS) choice really used - 0 (Off) also where the exe has no present sharpening
static int sharpening_level(Game g, Version ver, const Settings& s, const Environment& env) {
    const Option* o = find_option(g, "Sharpening");
    const int v = s.i("Sharpening");
    return o && v >= 1 && v <= 3 && can(g, o->feature, ver, env).ok ? v : 0;
}

static std::string native_why(const Environment& env, std::string why);   // COGBox-linux (below, beside wine_note)
static std::string native_why(const Environment& env, std::string why);   // COGBox-linux (below, beside wine_note)
Availability available(const Option& o, Game g, Version ver, const Settings& s, const Environment& env) {
    Availability a;
    if (!o.feature.empty()) a = can(g, o.feature, ver, env);
    if (!a.ok) return a;
    bool on = true;
    if (o.id == "WindowSize") on = s.i("Fullscreen") == 0;                             // PS1 333: windowed only
    else if (o.id == "PaperWhite" || o.id == "Peak" || o.id == "HdrHighlights" || o.id == "HdrCompressedLut") on = s.b("HDR");   // PS1 366; 0.6.2
    else if (o.id == "PadPrompts") on = s.b("Mnk");                                  // GitHub #104
    else if (o.id == "WalkMode") on = s.b("Mnk");                                    // GitHub #125
    else if (o.id == "WheelCycle") on = s.b("Mnk");                                  // SDK patch 143
    else if (o.id == "MouseTurnCap") on = s.b("Mnk");                                // --ue3_mouse_turn_cap
    else if (o.id == "TriggerRumble") on = s.b("Vibration");                         // 0.6.3: no rumble, no trigger rumble
    else if (o.id == "AimSens") on = s.b("Mnk") && cap_exe(env, "ue3_mouse_aim_scale");    // 0.5.0: games whose exe knows the camera FOV
    else if (o.id == "ZoomSens") on = s.b("Mnk") && cap_exe(env, "ue3_mouse_zoom_scale");
    else if (o.id == "SceneMode") on = s.i("AAMode") >= 2 && s.i("AAMode") <= 4 && (s.i("Api") == 0 || env.mac ||   /* r5: a Mac runs DX12 whatever Api says */ (s.i("AAMode") == 2 && fsr_vulkan_on(s, env)));   // PS1 352, 473; job 521; T2x: no scene scale; fsr049: FSR on Vulkan (opt-in)
    else if (o.id == "DlssModel") on = s.i("AAMode") == 3 && !runs_vulkan(s, env);      // 0.4.9: DLSS only (DirectX 12)
    else if (o.id == "FrameGen" && runs_vulkan(s, env)) {   // job 521; notes/83: AMD FSR frame generation on Vulkan
        const Availability v = framegen_choice_available(1, env, true);
        if (!v.ok) { a.ok = false; a.why = "DirectX 12 only for now. " + v.why; return a; }
    } else if (o.id == "FrameGen" && env.wine) { a.ok = false; a.why = env.mac ? "Not on a Mac (CrossOver)." : native_why(env, "Vulkan only on Proton / Wine."); return a; }
    else if (o.id == "FsrVulkan") on = runs_vulkan(s, env) && fsr_vulkan(env);      // review: opt-in, Vulkan builds with AMD's VK DLLs
    else if (o.id == "Sharpen" && sharpening_level(g, ver, s, env) > 0) {   // GitHub #496: the new option decides
        a.ok = false; a.why = "Set by Sharpening (AMD CAS)."; return a;
    }
    else if (o.id == "Sharpen") {   // GitHub #59: the UPSCALED 1080p only (0.6.6: with Ultrawide, or an exe without true 1080p)
        static const char* const k_nl[kGameCount] = { "gow2_native_lines", "gow3_native_lines", "gowj_native_lines", "gow1_native_lines" };
        const bool trueLines = cap_exe(env, k_nl[static_cast<int>(g)]) && cap_exe(env, "gow2_renderer_edram_extended") &&
                               cap_exe(env, "_native_lines: UI scene viewport") &&
                               (!s.b("Ultrawide") || cap_exe(env, "the wide picture is scaled the same way"));
        // PR #440 review: 768p / 900p (6 / 7) take the same upscaled fallback, which sends this sharpening too
        const int r = s.i("Resolution");
        const bool linesChoice = r == 5 || r == 6 || r == 7 || r == 8;   // 0.7.0: 800p
        on = linesChoice && !trueLines;
        if (linesChoice && trueLines) { a.ok = false; a.why = "Not needed: this resolution is drawn by the game itself."; return a; }
    }
    else if (o.id.compare(0, 12, "PlayerDevice") == 0 && o.id.size() == 13)       // per-player devices, from 2 players (as played)
        on = played_players(g, s, env) >= 1 && o.id[12] - '0' <= played_players(g, s, env) + 1;
    else if (o.id == "SplitLayout") on = played_players(g, s, env) == 1;   // GitHub #136: 2 players only (#443: as played)
    else if (o.id == "PeerIps") on = s.b("SystemLink");                              // GitHub #229
    else if (o.id == "Monitor") on = env.screen_count >= 2;                           // PS1 335
    else if (o.id == "AspectRatio") on = !s.b("Ultrawide");                          // 0.4.9: 4:3 not with ultrawide
    else if (o.id == "WineApi") on = env.wine && !env.native && s.i("Api") == 0;   // COGBox-linux: no such choice natively                     // Shagg 13:16, job 643
    if ((o.id == "Api" || o.id == "WineApi") && env.native) {                          // Linux port
        a.ok = false; a.why = "Native Linux build: it always runs on Vulkan."; return a;
    }
    else if (o.id == "HDR" && env.wine && env.deck_lcd) {                            // proton049
        a.ok = false; a.why = "The Steam Deck LCD's screen has no HDR."; return a;
    }
    a.ok = on;
    return a;
}

// --gowj_show_fps / --gow1_show_fps: the option's description (a long literal; a short name can be built a few letters
// at a time, cap_exe), the same text in both exes - searched in the game's own exe
static bool own_show_fps(const Environment& env) { return cap_exe(env, "(its own stat fps / stat unit)"); }

Availability fps_own_choice_available(Game g, int index, const Environment& env) {
    Availability a;
    if (index == 3 && (g == Game::Judgment || g == Game::Gears1) && !own_show_fps(env)) { a.ok = false; a.why = not_yet(static_cast<int>(g), "game's own counter"); }
    return a;
}

// GitHub #525: "On - no blur" needs an exe with the hook (its option's description is in the exe).
Availability dof_choice_available(Game g, int index, const Environment& env) {
    Availability a;
    if (index == 3 && !cap_exe(env, "GitHub #525: depth of field stays on")) {
        a.ok = false;
        a.why = not_yet(static_cast<int>(g), "needs its next build");
    }
    return a;
}

Availability choice_available(const Option& o, Game g, int index) {
    Availability a;
    // PS1 267, 475; 23 Nov: Judgment's and Gears 1's are fps_own_choice_available (the exe decides)
    if (o.id == "Lang" && g == Game::Gears1 && !gears1_lang(index)) { a.ok = false; a.why = "Not in Gears 1 - it would show English."; }
    if (o.id == "AAMode" && index == 5 && g != Game::Gears2 && g != Game::Gears3) { a.ok = false; a.why = "Gears 2 and Gears 3 for now."; }   // notes/80 s.7
    if (o.id == "DoF" && index == 2 && g != Game::Gears3 && g != Game::Judgment) { a.ok = false; a.why = "Gears 3 and Judgment only."; }   // TODO 24 Nov item 4
    // 0.7.1 (Shagg 30 Nov 09:39 / 10:26): Gears 2 offers all three again, Large (256 MB) the default in every game - the
    // 140 MB pool stutters (#519 / #522); a player hitting the Riftworm load crash (#507) can pick Game's own
    return a;
}

int max_local_players(Game g, const Environment& e) {
    // GitHub #443 (Steam Deck tester): with 3 or 4 the games refuse at their menus - Gears 1 and 2 "Only two signed-in
    // gamer profiles can play on one Xbox 360 console" (Coalesced TwoPlayersOnly_Message), Gears 3 "Only two active
    // players can play on one Xbox 360 console"; Judgment's Coalesced_INT has the same TwoPlayersOnly_Message.
    // 0.7.2 (#403): an exe that lifts the limit (and lays out 3 / 4 views) carries the switch ue3_four_local_players.
    (void)g;
    return cap_exe(e, "ue3_four_local_players") ? 4 : 2;
}

int played_players(Game g, const Settings& s, const Environment& e) {
    return std::max(0, std::min(s.i("Players"), max_local_players(g, e) - 1));
}

bool native_hidden(const Option& o, const Environment& env) {
    if (!env.native) return false;
    // GraphicsCard: the list comes from DXGI (Windows); on Linux the system picks the card (DRI_PRIME / prime-run) and
    // the renderer takes the one with the most video memory, as Automatic does
    static const char* const k_ids[] = { "Api", "WineApi", "FsrVulkan", "DlssModel", "FrameGen", "TriggerRumble",
                                         "GraphicsCard" };
    if (o.id == "SceneMode") return !fsr_vulkan(env);   // COGBox-linux: FSR 3.1's scene resolution, where the game has it
    for (const char* id : k_ids)
        if (o.id == id) return true;
    return false;
}

std::vector<int> choice_order(const Option& o, size_t count) {
    std::vector<int> ord;
    for (int i = 0; i < static_cast<int>(count); i++) ord.push_back(i);
    // 0.2.1: Render resolution lists 1080p in size order; the saved value is still the original index
    if (o.id == "Resolution" && count == 9) ord = { 0, 6, 8, 7, 5, 1, 2, 3 };   // 0.6.6: Match my monitor (4) no longer offered; #436: 768p / 900p by size; 0.7.0: 800p
    if (o.id == "WindowSize" && count == 7) ord = { 0, 1, 6, 2, 3, 4, 5 };   // GitHub #436: 1366 x 768 by size
    if (o.id == "AO" && count == 5) ord = { 0, 1 };   // 0.6.7: Off is back (GitHub #406); 26 Nov: On (XeGTAO) removed
    if (o.id == "AAMode" && count == 6) ord = { 0, 1, 2, 3, 5 };       // 0.6.6: choice 4 dropped
#ifdef COGBOX_WIN32_SHIM   // COGBox-linux: the native games have neither FSR nor DLSS (Windows libraries), nor exclusive fullscreen
    if (o.id == "AAMode" && count == 6) ord = { 0, 1, 2, 5 };   // FSR: AMD FSR 3.1 built for Linux (greyed where the game lacks it)
    if (o.id == "Fullscreen" && count == 3) ord = { 0, 1 };
#endif
    return ord;
}

std::string menu_order_line(const Option& o, size_t count) {
    const std::vector<int> ord = choice_order(o, count);
    bool plain = ord.size() == count;
    for (size_t i = 0; plain && i < ord.size(); i++) plain = ord[i] == static_cast<int>(i);
    std::string line;
    if (!plain) for (size_t i = 0; i < ord.size(); i++) line += (i ? "|" : "") + std::to_string(ord[i]);
    return line;
}

std::string tooltip_for(const Option& o, Game g, const Availability& a, const Environment& env) {
    std::string base = o.tooltip;
    if (o.id == "Api" && env.mac)   // 0.6.2 review: CrossOver runs DirectX 12 through D3DMetal; Vulkan does not start there
        return "On a Mac (CrossOver) the games run DirectX 12 through D3DMetal (Apple Silicon). Vulkan does not start there.";
    // 0.7.0: the old Proton note ("Vulkan is the usual choice there") is gone - DirectX 12 is the default there too (0.6.8)
    if (o.id == "DoF" && g == Game::Gears1)   // GitHub #179
        base += "\nGears 1: off turns off the game's blur pass, which the bloom uses too - the glow is softer.";
    if (o.id == "SoftShadows")   // notes/80 s.16
        base += "\nUltra's finer shadow maps follow the scene's render size: with DLSS Ultra Performance the scene is drawn at "
                "720p and Ultra only adds samples; with DLAA or Quality it pays off.";
    if (o.id == "AAMode") {   // PS1 345
        std::string gpu = gpu_main(env);
        base += "\nYour graphics card: " + (gpu.empty() ? std::string("not detected") : gpu);
    }
    if (g == Game::Judgment && o.id == "FpsMode" && !own_show_fps(env)) return not_yet(2, "game's own counter") + " " + base;   // PS1 476
    if (g == Game::Judgment && o.id == "Players") return "Untested in Judgment. " + base;
    if (o.id == "SystemLink" && g != Game::Gears2 && a.ok)   // Shagg 16:07: all four games' title updates; Gears 2 tested
        return std::string("Untested in ") + (g == Game::Gears3 ? "Gears 3" : g == Game::Judgment ? "Judgment" : "Gears 1") + " - please tell us in #72. " + base;                 // PS1 477
    if (g == Game::Gears1 && o.id == "FpsMode" && !own_show_fps(env)) return not_yet(3, "game's own counter") + " " + base;
    if (g == Game::Gears1 && o.id == "Players" && a.why.empty()) return "Untested in Gears 1. " + base;
    if (g == Game::Judgment && o.id == "FrameCap")   // GitHub #38: as on Xenia Canary, unlimited can leave a loading screen endless
        return base + "\nJudgment: Unlimited can leave the loading screen after some chapters (Monroe Commons) running for "
                      "ever. 60 is the recommended limit.";
    if (!a.why.empty()) return trim(a.why + " " + base);                                                  // PS1 415
    return base;
}

// COGBox-linux: a native game under the native launcher - the Proton / Wine wording doesn't apply, say Linux instead
static std::string native_why(const Environment& env, std::string why) {
    if (!env.native) return why;
    static const std::pair<const char*, const char*> k[] = {
        {"Not under Proton / Wine in COGBox: ", "Native Linux build: "},
        {"Not under Proton / Wine: the Linux desktop", "On Linux the desktop"},
        {"Not under Proton / Wine.", "Not on Linux."},
        {"Vulkan only on Proton / Wine.", "Native Linux build: Vulkan only."}};
    for (const auto& r : k) {
        const size_t at = why.find(r.first);
        if (at != std::string::npos) why.replace(at, std::strlen(r.first), r.second);
    }
    return why;
}

// proton049: the line added under a row's description under Proton / Wine ("" on Windows and for other rows)
std::string wine_note(const Option& o, const Environment& env) {
    if (!env.wine) return "";
    if (env.native) {   // COGBox-linux: the Proton advice (NVAPI, Proton's HDR, launch options) is not about this build
        if (o.id == "SystemLink" && env.low_port_start > 1000)
            return "On Linux: other PCs can't join a game you host yet - the games host on port 1000, and Linux keeps the "
                   "ports below 1024 for administrator programs (games on this PC work). To allow it: "
                   "sudo sysctl net.ipv4.ip_unprivileged_port_start=1000";
        if (o.id == "FrameCap" && env.steam_deck)
            return "Steam Deck: 60 is the recommended limit. 40 on the LCD Deck (screen at 40 Hz) or 45 on the OLED Deck (screen at 45 Hz), set in Steam's Performance menu, saves battery and stays smooth. Leave Steam's own frame limit off when you use this one.";
        return "";
    }
    // 0.6.2 review: the notes below are about Proton; on a Mac (CrossOver, D3DMetal) these are untested
    if (env.mac && (o.id == "AAMode" || o.id == "HDR"))
        return "On a Mac (CrossOver): untested with D3DMetal. If the game doesn't start or looks wrong, use SMAA and leave HDR off.";
    if (o.id == "AAMode")
        return "On Linux / Steam Deck: DLSS needs an NVIDIA RTX card with NVIDIA's own Linux driver and DirectX 12 as the Graphics API on Proton (testing). Proton 9 and newer turn NVIDIA's NVAPI on for most games; if DLSS still doesn't start, add PROTON_ENABLE_NVAPI=1 %command% to the game's launch options in Steam.";
    if (o.id == "HDR")
        return "On Linux / Steam Deck: only where Proton can show HDR - the Steam Deck OLED in Game Mode with HDR on in Steam's display settings, or a desktop running HDR through gamescope. Otherwise leave it off.";
    if (o.id == "LowLag")
        return "Under Proton / Wine fewer frames wait in line as usual; NVIDIA Reflex and AMD Anti-Lag 2 are not used there.";
    if (o.id == "SystemLink" && !env.mac && env.low_port_start > 1000)   // 0.6.2 Proton review R4
        return "On Linux / Steam Deck: a game you host can't be joined yet - the games host on port 1000, and this PC keeps "
               "the low ports for administrator programs. Joining others should work. A possible fix (not confirmed yet) is in "
               "the README (\"Hosting from Linux / Steam Deck\").";
    if (o.id == "FrameCap" && env.steam_deck)
        return "Steam Deck: 60 is the recommended limit. 40 on the LCD Deck (screen at 40 Hz) or 45 on the OLED Deck (screen at 45 Hz), set in Steam's Performance menu, saves battery and stays smooth. Leave Steam's own frame limit off when you use this one.";
    return "";
}

// proton049
Availability wine_choice_available(const Option& o, int index, const Environment& env) {
    Availability a;
    if (o.id == "Players" && index + 1 > max_local_players(Game::Gears2, env)) {   // GitHub #443 / 0.7.2 #403: the exe decides
        a.ok = false;
        a.why = "This game's build allows two local players - 3 and 4 need its 0.7.2 build or newer.";
        return a;
    }
#ifdef COGBOX_WIN32_SHIM
    if (o.id == "AAMode" && index == 2 && env.native && !fsr_vulkan(env)) {   // COGBox-linux: FSR 3.1 for Linux
        a.ok = false;
        a.why = "Needs a newer native build (AMD FSR 3.1 for Linux).";
        return a;
    }
#endif
    if (!env.wine) return a;   // Windows: nothing changes
    if (o.id == "Fullscreen" && index == 2) {
        a.ok = false;
        a.why = native_why(env, "Not under Proton / Wine: the Linux desktop or the Steam Deck's Game Mode owns the screen, so borderless fullscreen is used.");
    } else if (o.id == "FrameGen" && index == k_fgDropped) {   // review 20 Nov: a dropped choice is never available
        a.ok = false;
        a.why = "No longer offered.";
    } else if (o.id == "AAMode" && index == 3 && !icase_search(gpu_main(env), "RTX")) {
        a.ok = false;
        a.why = "Needs an NVIDIA RTX graphics card with NVIDIA's own driver.";
    } else if (o.id == "FrameGen" && framegen_is_dlss(index)) {
        a.ok = false;
        a.why = native_why(env, "Not under Proton / Wine in COGBox: NVIDIA DLSS frame generation needs NVIDIA's driver, DirectX 12 and Streamline, untested on Linux.");
    } else if (env.mac && ((o.id == "Api" && index == 1) || (o.id == "WineApi" && index == 1))) {
        // independent review (r4) bug 1: on a Mac Vulkan can't start (CrossOver offers Vulkan 1.2, the renderer needs 1.3,
        // GitHub #36 / #40), yet it could be picked - or arrive in a settings.ini copied from Windows
        a.ok = false;
        a.why = "Not on a Mac: CrossOver's Vulkan is 1.2 and the games need 1.3. DirectX 12 (D3DMetal) is used there.";
    }
    return a;
}

Version effective_version(Game g, const Settings& s, const Environment& env) {   // PS1 459
    if (g == Game::Judgment || g == Game::Gears1) return Version::TitleUpdate;   // one build (disc + its title update)
    if (!env.update_ready) return Version::Disc;
    // Title updates required (0.4.0): an older saved choice 1 (the disc version) is no longer followed.
    (void)s;
    return Version::TitleUpdate;
}
bool exe_for_update(Game g, Version ver, const Environment& env) {   // PS1 442-445, 804, 809, 821
    if (g == Game::Judgment || g == Game::Gears1) return env.update_ready;
    return env.update_ready && ver == Version::TitleUpdate;
}

// ---- Presets (PS1 573-592) ------------------------------------------------------------------------------------------
void apply_preset(Settings& s, int p) {
    if (p < 0 || p >= 3) return;   // PS1 576: Custom changes nothing
    // to-do list 25 Nov: no frame-rate field - the cap is its own setting and a preset never sets it
    struct P { int res, aa; bool aniso, tri, mip; int pool, draw; bool blur, dof, flare; int shake, fov; };
    static const P v[3] = {        // PS1 579-581
        { 0, 0, false, false, false, 0, 0, true, true, true, 0, 100 },
        { 1, 1, true, true, true, 2, 1, true, true, true, 0, 100 },   // 0.7.1: High = Large texture memory (the default)
        { 1, 1, true, true, true, 2, 2, true, true, true, 0, 100 },   // 0.6.6: 2x (was Match my monitor)
    };
    const P& x = v[p];
    s.set("Preset", p);
    // 0.4.6 (Shagg 4 Nov): the frame-rate limit is its own setting - the presets leave it alone
    s.set("Resolution", x.res); s.set("AAMode", x.aa); s.set("Aniso", x.aniso);
    s.set("Trilinear", x.tri); s.set("MipFade", x.mip); s.set("Pool", x.pool); s.set("DrawDist", x.draw);
    s.set("MotionBlur", x.blur); s.set("Shake", x.shake); s.set("Fov", x.fov);
    s.set("DoF", x.dof ? (s.i("DoF") >= 2 ? s.i("DoF") : 1) : 0);   // TODO 24 Nov item 4 / #525: a preset keeps sharp / no blur
}

void set_value(Game g, Settings& s, const std::string& id, double value) {
    const Option* o = find_option(g, id);
    if (o) value = clamp_value(*o, value, nullptr);
    if (id == "Preset") { s.set("Preset", value); apply_preset(s, static_cast<int>(value));
        return; }   // PS1 592
    double old = s.f(id);
    s.set(id, value);
    const bool dofSharpOnly = id == "DoF" && old != 0 && value != 0;   // TODO 24 Nov item 4: On <-> On - sharp is no preset change
    if (o && o->in_preset && old != value && !dofSharpOnly && s.i("Preset") != PresetCustom) s.set("Preset", PresetCustom);   // PS1 588
}

// ---- Kind::Text (0.4.8, GitHub #229) -----------------------------------------------------------------------------------
// One IPv4 address, dotted decimal: four parts of 1-3 digits, each 0-255, no leading zeros (an "010" could be read as
// octal elsewhere). Nothing else - no ports, names or IPv6: the runtime's ParseIpv4 skips those anyway.
static bool parse_ipv4(const std::string& t, unsigned char out[4]) {
    int part = 0; size_t i = 0;
    while (part < 4) {
        size_t st = i; unsigned v = 0;
        while (i < t.size() && t[i] >= '0' && t[i] <= '9' && i - st < 3) { v = v * 10 + unsigned(t[i] - '0'); ++i; }
        const size_t len = i - st;
        if (len == 0 || v > 255 || (len > 1 && t[st] == '0')) return false;
        out[part++] = static_cast<unsigned char>(v);
        if (part < 4) { if (i >= t.size() || t[i] != '.') return false; ++i; }
    }
    return i == t.size();
}

bool text_char_ok(const Option& o, unsigned c) {
    if (o.id == "PeerIps") return (c >= '0' && c <= '9') || c == '.' || c == ',' || c == ' ';
    if (o.id == "GraphicsCard" || o.id == "AudioDevice" || o.id.compare(0, 12, "PlayerDevice") == 0) return c >= 0x20 && c != 0x7f && c != '"';
    return false;   // no other text option: nothing typed is accepted
}

std::string sanitize_text(const Option& o, const std::string& in, int* dropped) {
    if (dropped) *dropped = 0;
    // 0.6.2 (GitHub #304): an adapter's name, kept as the game reads it; GitHub #425: a sound device's name, the same way;
    // GitHub #420: a controller's name
    if (o.kind == Kind::Text && (o.id == "GraphicsCard" || o.id == "AudioDevice" || o.id.compare(0, 12, "PlayerDevice") == 0)) {
        std::string out;
        for (unsigned char ch : in) if (ch >= 0x20 && ch != 0x7f && ch != '"') out += static_cast<char>(ch);
        out = trim(out);
        if (o.max_len > 0 && static_cast<int>(out.size()) > o.max_len) {
            size_t cut = static_cast<size_t>(o.max_len);
            while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0) == 0x80) --cut;   // not inside a UTF-8 character
            out = trim(out.substr(0, cut));
        }
        return out;
    }
    if (o.kind != Kind::Text || o.id != "PeerIps") return std::string();
    const std::string src = in.size() > 4096 ? in.substr(0, 4096) : in;   // never walk an absurd value
    std::vector<std::string> keep;
    size_t at = 0;
    while (at <= src.size()) {
        size_t end = src.find_first_of(", ;\t", at);
        if (end == std::string::npos) end = src.size();
        const std::string tok = src.substr(at, end - at);
        at = end + 1;
        if (tok.empty()) continue;
        unsigned char b[4];
        const bool ok = parse_ipv4(tok, b) && !(b[0] == 0 && b[1] == 0 && b[2] == 0 && b[3] == 0) &&
                        !(b[0] == 255 && b[1] == 255 && b[2] == 255 && b[3] == 255);
        if (!ok || keep.size() >= 16) { if (dropped) ++*dropped; continue; }
        if (std::find(keep.begin(), keep.end(), tok) == keep.end()) keep.push_back(tok);
    }
    std::string out;
    for (const std::string& k : keep) {
        const std::string next = out.empty() ? k : out + ", " + k;
        if (o.max_len > 0 && static_cast<int>(next.size()) > o.max_len) { if (dropped) ++*dropped; continue; }
        out = next;
    }
    return out;
}

std::string monitor_label(int i, int w, int h, bool primary) {   // PS1 147
    return std::to_string(i) + ": " + std::to_string(w) + "x" + std::to_string(h) + (primary ? " (main)" : "");
}
bool graphics_card_present(const Environment& env, const std::string& name) {   // 0.6.2 (GitHub #304)
    auto low = [](std::string t) { for (char& c : t) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return t; };
    if (name.empty()) return false;
    const std::string want = low(name);
    for (const std::string& n : env.graphics_cards) if (low(n) == want) return true;
    return false;
}

bool audio_device_present(const Environment& env, const std::string& name) {   // GitHub #425
    // both sides as they would be saved (review: a listed name with a quote or a tab is kept without it)
    const Option* o = find_option(Game::Gears2, "AudioDevice");
    if (!o) return false;
    auto low = [&](const std::string& t) {
        std::string c = sanitize_text(*o, t);
        for (char& ch : c) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        return c;
    };
    const std::string want = low(name);
    if (want.empty()) return false;
    for (const std::string& n : env.audio_devices) if (low(n) == want) return true;
    return false;
}

std::string main_gpu(const std::vector<std::string>& gpus) {     // PS1 152
    for (const std::string& n : gpus) if (icase_search(n, "NVIDIA|GeForce|Quadro|AMD|Radeon|Intel.*Arc")) return n;
    for (const std::string& n : gpus) if (!n.empty()) return n;
    return "";
}

// ---- Store (PS1 103-123, 418-464, 759-774) --------------------------------------------------------------------------
Store::Store() { reset(); }

void Store::reset() {
    top.clear();
    for (int g = 0; g < kGameCount; ++g) { per[g].clear(); own[g].clear(); }
    last_game = 0;
    texts.clear();
    for (const Option& o : options(Game::Gears2)) if (o.kind == Kind::Text) texts[o.id] = std::string();
    for (const Option& o : options(Game::Gears2)) if (o.scope != Scope::GameOwn && o.kind != Kind::Text) top[o.id] = o.def;
    for (int g = 0; g < kGameCount; ++g)
        for (const Option& o : options(static_cast<Game>(g))) if (o.scope == Scope::GameOwn) own[g][o.id] = o.def;
    // PS1 104-105 / 154 / 157-158: AAMode and the FPS counters start at -1 and are worked out from the older boxes.
    // Shagg 11-06 (GitHub #212: jagged shadow edges at 2x with anti-aliasing off): SMAA by default. AAMode still starts at
    // -1 so a saved settings file that only has the old AA box keeps its choice (migrate); a new install gets AA = 1 -> SMAA.
    top["AAMode"] = -1; top["AA"] = 1; top["ShowFps"] = 0; top["G3ShowFps"] = 0;
    own[0]["FpsMode"] = -1; own[1]["FpsMode"] = -1;
    migrate();
}

void Store::migrate() {
    if (top["AAMode"] < 0) top["AAMode"] = top["AA"] != 0 ? 1 : 0;                      // PS1 154
    if (own[0]["FpsMode"] < 0) own[0]["FpsMode"] = top["ShowFps"] != 0 ? 3 : 0;          // PS1 157
    if (own[1]["FpsMode"] < 0) own[1]["FpsMode"] = top["G3ShowFps"] != 0 ? 3 : 0;        // PS1 158
}

Settings Store::view(Game g, const Environment& env) const {
    const int gi = static_cast<int>(g);
    Settings s;
    for (const Option& o : options(g)) {
        if (o.kind == Kind::Text) {   // 0.4.8: Shared text, sanitised again on the way out
            auto t = texts.find(o.id);
            s.t[o.id] = t == texts.end() ? std::string() : sanitize_text(o, t->second);
            continue;
        }
        double x = o.def;
        const std::map<std::string, double>* src = &top;
        if (o.scope == Scope::GameOwn) src = &own[gi];
        else if (o.scope == Scope::PerGame && per[gi].count(o.id)) src = &per[gi];   // PS1 429: else the top-level value
        auto it = src->find(o.id);
        if (it != src->end()) x = it->second;
        if (o.id == "Fullscreen" && x == 1.0) {   // 29 Oct: the old "Exclusive fullscreen instead" box (same scope rules)
            const auto ex = src->find("Exclusive");
            if (ex != src->end() && ex->second != 0.0) x = 2.0;
        }
        s.set(o.id, clamp_value(o, x, &env));   // PS1 300 / 431 / 437-438 clamping
    }
    s.set("Version", static_cast<int>(effective_version(g, s, env)));   // PS1 459
    // 0.6.6: "Match my monitor" (4) is gone - a saved 4 is the whole-number scale it picked on this screen (1x-4x)
    if (s.i("Resolution") == 4) s.set("Resolution", std::clamp(expected_render_scale(g, s, env), 1, 4) - 1);
    // 0.6.6 (Shagg 20 Nov): the dropped upscaler (AAMode 4) and its frame generation (FrameGen 7) keep their numbers so the others keep their
    // meaning, but they are no longer offered; a saved 4 becomes SMAA, a saved frame generation 7 AMD's (what the
    // game fell back to when Intel's could not run).
    if (s.i("AAMode") == 4) s.set("AAMode", 1);
    if (s.i("FrameGen") == k_fgDropped) s.set("FrameGen", 1);
#ifdef COGBOX_WIN32_SHIM   // COGBox-linux: a native game's choices only (settings brought over from Windows / Proton)
    if (env.native) {
        if (s.i("AAMode") == 3 || (s.i("AAMode") == 2 && !fsr_vulkan(env))) s.set("AAMode", 1);   // DLSS (and FSR where the game lacks it) -> SMAA
        if (s.i("Fullscreen") == 2) s.set("Fullscreen", 1);                // exclusive -> borderless, as it ran
        if (s.i("FrameGen") != 0) s.set("FrameGen", 0);
    }
#endif
    // GitHub #443 / #403: 0.7.0 / 0.7.1 turned a saved 3 or 4 players into 2 here. 0.7.2 (#403): the saved choice is kept -
    // played_players / build_args play it as 2 (with a note) when the exe lacks ue3_four_local_players, so 3 / 4 survive
    // a view made before the exe is known and work once it lifts the limit.
    // 0.6.6: Ambient occlusion was Default / On. 0.6.7 (GitHub #406, Shagg 21 Nov): Off (0) is offered again, so a
    // saved Off stays Off. 26 Nov (Shagg): XeGTAO removed - a saved On / Ultra / CACAO becomes Default (the game's own)
    if (s.i("AO") >= 2) s.set("AO", 1);
    // TODO 24 Nov item 4 (Shagg 27 Nov): the old "Depth of field at the render resolution" box is Depth of field's
    // third choice now - a saved box that was on becomes On - sharp (if depth of field was on), and the box is cleared
    if (s.i("DofScale") == 1) {
        if (s.i("DoF") == 1 && choice_available(*find_option(g, "DoF"), g, 2).ok) s.set("DoF", 2);
        s.set("DofScale", 0);
    }
    if (s.i("DoF") == 2 && !choice_available(*find_option(g, "DoF"), g, 2).ok) s.set("DoF", 1);
    if ((g == Game::Gears1 || g == Game::Judgment) && !own_show_fps(env) && s.i("FpsMode") == 3) s.set("FpsMode", 0); // PS1 475
    if (g == Game::Gears1 && !gears1_lang(s.i("Lang"))) s.set("Lang", 0);   // a language Gears 1 has no text for
    return s;
}

void Store::remember(Game g, const Settings& s) {   // PS1 450-455
    const int gi = static_cast<int>(g);
    own[gi]["Start"] = s.f("Start"); own[gi]["Aniso"] = s.f("Aniso"); own[gi]["FpsMode"] = s.f("FpsMode");
    if (g != Game::Judgment && g != Game::Gears1) own[gi]["Version"] = s.f("Version");
    for (const Option& o : options(g)) if (o.scope == Scope::GameOwn && o.id != "Version") own[gi][o.id] = s.f(o.id);   // GitHub #222: AimTurn, HideNotes, UnlockInsane (now OriginalUnlocks), HordeBots were never kept
    for (const Option& o : options(g)) if (o.scope == Scope::PerGame) per[gi][o.id] = s.f(o.id);   // PS1 419-427
}

void Store::set_saved(Game g, const std::string& id, double v) {
    const int gi = static_cast<int>(g);
    if (per[gi].count(id)) per[gi][id] = v;
    else top[id] = v;
}

void Store::commit(Game g, const Settings& s, const Environment& env) {   // PS1 759-774
    const int gi = static_cast<int>(g);
    last_game = gi;
    own[gi]["Start"] = s.f("Start"); own[gi]["Aniso"] = s.f("Aniso"); own[gi]["FpsMode"] = s.f("FpsMode");
    if (g != Game::Judgment && g != Game::Gears1 && env.update_ready) own[gi]["Version"] = s.f("Version");   // PS1 761-762
    for (const Option& o : options(g)) if (o.scope == Scope::GameOwn && o.id != "Version") own[gi][o.id] = s.f(o.id);   // GitHub #222: AimTurn, HideNotes, UnlockInsane (now OriginalUnlocks), HordeBots were never kept
    for (const Option& o : options(g)) {
        if (o.scope == Scope::GameOwn) continue;
        if (o.kind == Kind::Text) { texts[o.id] = sanitize_text(o, s.str(o.id)); continue; }
        top[o.id] = s.f(o.id);
        if (o.scope == Scope::PerGame) per[gi][o.id] = s.f(o.id);
    }
    top["AA"] = s.i("AAMode") == 1 ? 1 : 0;   // PS1 764
}

// Job 638: the old "Fps" index (0 = 30, 1 = 60, 2 = 120, 3 = Unlimited) as a FrameCap index (list 2).
// FrameCap list 1 { 30, 45, 60, 90, 120, 144, 165, Unlimited } -> list 2 { 30, 40, 45, 60, 90, 120, 144, 165, 180, Unlimited }.
static double old_cap_list1_to_2(double x) {
    static const int map[8] = { 0, 2, 3, 4, 5, 6, 7, 9 };
    return map[std::max(0, std::min(7, static_cast<int>(x)))];
}

static double old_fps_to_cap(double x) {
    static const int map[4] = { 0, 3, 5, 9 };
    return map[std::max(0, std::min(3, static_cast<int>(x)))];
}

bool Store::load_ini(const std::string& text) {
    reset();
    top["AAMode"] = -1; own[0]["FpsMode"] = -1; own[1]["FpsMode"] = -1;   // worked out again after reading
    std::istringstream in(text);
    std::string line, section;
    bool any = false;
    // FrameCap list version per section (0 = [General]); only FrameCap values read from a file without
    // "FrameCapList=2" are moved over, once, after reading (values from the old "Fps" are already list 2).
    bool capList2[kGameCount + 1] = {}, capRead[kGameCount + 1] = {};
    // 0.6.5: the old 6-step "DeadZone" choice (both sticks) goes into each slider not saved in the file itself
    int oldDeadZone = -1;
    bool dzRead[2] = {};
    int oldRadial = 0;   // GitHub #377: the "Radial stick dead zone" choice (0.6.x) goes into the right slider when that is 0
    // The PS1's flat keys (launcher-settings.json converted to key=value) are read in [General] too.
    struct Legacy { const char* key; int game; const char* id; };
    static const Legacy legacy[] = {
        { "StartG2", 0, "Start" }, { "StartG3", 1, "Start" }, { "StartGJ", 2, "Start" },
        { "Version", 0, "Version" }, { "G3Version", 1, "Version" },
        { "Aniso", 0, "Aniso" }, { "G3Aniso", 1, "Aniso" }, { "GJAniso", 2, "Aniso" },
        { "FpsMode", 0, "FpsMode" }, { "G3FpsMode", 1, "FpsMode" }, { "GJFpsMode", 2, "FpsMode" } };
    while (std::getline(in, line)) {
        line = trim(line);
        if (line.empty() || line[0] == ';' || line[0] == '#') continue;
        if (line.front() == '[' && line.back() == ']') { section = trim(line.substr(1, line.size() - 2)); continue; }
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = trim(line.substr(0, eq)), val = trim(line.substr(eq + 1));
        if (section_game(section) < 0) {   // 0.4.8: a Kind::Text value ([General] only), kept only as sanitised
            const Option* to = find_option(Game::Gears2, key);
            if (to && to->kind == Kind::Text) { texts[key] = sanitize_text(*to, val); any = true; continue; }
        }
        std::string lv = val;
        for (char& c : lv) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        double x = 0;
        if (lv == "true") x = 1;
        else if (lv == "false") x = 0;
        else {
            std::istringstream num(val); num.imbue(std::locale::classic());
            if (!(num >> x)) continue;
        }
        int gsec = section_game(section);
        if (gsec < 0) {
            if (key == "Game") { last_game = std::max(0, std::min(kGameCount - 1, static_cast<int>(x))); any = true; continue; }
            if (key == "WineD3D12") {   // job 643: the old box; on = DirectX 12, off = the new Automatic
                top["WineApi"] = x != 0 ? 2 : 0;
                any = true;
                continue;
            }
            if (key == "Exclusive") {   // job 666: 0.2.2's "Exclusive fullscreen instead" box, read by Store::view
                top["Exclusive"] = x;
                any = true;
                continue;
            }
            if (key == "FrameCapList") { capList2[0] = x >= 2; continue; }
            if (key == "DeadZone") { oldDeadZone = std::max(0, std::min(5, static_cast<int>(x))); any = true; continue; }
            if (key == "RadialDZ") { oldRadial = std::max(0, std::min(5, static_cast<int>(x))); any = true; continue; }
            if (key == "DeadZoneL") dzRead[0] = true;
            if (key == "DeadZoneR") dzRead[1] = true;
            if (key == "BrightnessDefault") continue;   // 0.6.1: the setting is gone (see the top of this file)
            if (key == "FrameCap") { top["FrameCap"] = x; capRead[0] = true; any = true; continue; }
            if (key == "Fps") {   // job 638: the old 4-step frame rate limit (the shared value)
                top["FrameCap"] = old_fps_to_cap(x);
                any = true;
                continue;
            }
            bool done = false;
            for (const Legacy& l : legacy) if (key == l.key) { own[l.game][l.id] = x; done = true; }
            if (key == "AA" || key == "ShowFps" || key == "G3ShowFps") { top[key] = x; done = true; }
            const Option* o = find_option(Game::Gears2, key);
            if (!done && o && o->scope != Scope::GameOwn) { top[key] = x; done = true; }
            any = any || done;
        } else {
            if (key == "WineD3D12") {   // job 643: the old box of this game
                per[gsec]["WineApi"] = x != 0 ? 2 : 0;
                any = true;
                continue;
            }
            if (key == "Exclusive") {   // job 666: the old box of this game
                per[gsec]["Exclusive"] = x;
                any = true;
                continue;
            }
            if (key == "FrameCapList") { capList2[gsec + 1] = x >= 2; continue; }
            if (key == "FrameCap") { per[gsec]["FrameCap"] = x; capRead[gsec + 1] = true; any = true; continue; }
            if (key == "Fps") {   // job 638: the old 4-step frame rate limit of this game
                per[gsec]["FrameCap"] = old_fps_to_cap(x);
                any = true;
                continue;
            }
            const Option* o = find_option(static_cast<Game>(gsec), key);
            if (!o || o->scope == Scope::Shared) continue;
            if (o->scope == Scope::GameOwn) own[gsec][key] = x; else per[gsec][key] = x;
            any = true;
        }
    }
    if (capRead[0] && !capList2[0]) top["FrameCap"] = old_cap_list1_to_2(top["FrameCap"]);
    if (oldDeadZone >= 0) {
        if (!dzRead[0]) top["DeadZoneL"] = std::round(k_deadValue[oldDeadZone] * 100.0);
        if (!dzRead[1]) top["DeadZoneR"] = std::round(k_deadValue[oldDeadZone] * 100.0);
    }
    if (oldRadial > 0) {
        static const int k_radialPct[6] = { 0, 8, 12, 16, 20, 25 };
        auto it = top.find("DeadZoneR");
        if (it == top.end() || it->second < 1) top["DeadZoneR"] = k_radialPct[oldRadial];
    }
    for (int g = 0; g < kGameCount; ++g)
        if (capRead[g + 1] && !capList2[g + 1]) per[g]["FrameCap"] = old_cap_list1_to_2(per[g]["FrameCap"]);
    // 0.6.1: a saved Brightness (shared or per game) is dropped, so it is not written back either.
    top.erase("Brightness");
    for (int g = 0; g < kGameCount; ++g) per[g].erase("Brightness");
    migrate();
    return any;
}

std::string Store::save_ini() const {
    auto val = [](const Option& o, double x) {
        if (o.kind == Kind::Bool) return fmt_bool(x != 0);
        if (o.kind == Kind::Float) return fmt_double(x);
        return std::to_string(static_cast<long long>(std::nearbyint(x)));
    };
    auto get = [](const std::map<std::string, double>& m, const Option& o) { auto it = m.find(o.id); return it == m.end() ? o.def : it->second; };
    std::ostringstream out;
    out << "; COGBox - Gears of War settings. Boxes: true / false; lists: the position from 0.\n";
    out << "[General]\nGame=" << last_game << "\nFrameCapList=2\n";
    for (const Option& o : options(Game::Gears2)) {
        if (o.scope == Scope::GameOwn) continue;
        if (o.kind == Kind::Text) { auto t = texts.find(o.id); out << o.id << "=" << (t == texts.end() ? std::string() : sanitize_text(o, t->second)) << "\n"; continue; }
        out << o.id << "=" << val(o, get(top, o)) << "\n";
    }
    for (int g = 0; g < kGameCount; ++g) {
        out << "\n[" << section_name(g) << "]\nFrameCapList=2\n";
        for (const Option& o : options(static_cast<Game>(g))) {
            if (o.scope == Scope::GameOwn) out << o.id << "=" << val(o, get(own[g], o)) << "\n";
            else if (o.scope == Scope::PerGame && per[g].count(o.id)) out << o.id << "=" << val(o, per[g].at(o.id)) << "\n";
        }
    }
    return out.str();
}

// ---- The command line (PS1 788-961) ---------------------------------------------------------------------------------
PromptComposer g_prompt_composer = nullptr;   // job 661: set by keycaps.cpp

// ---- Logging levels (Shagg 23 Nov, docs/logging.md) ---------------------------------------------------------------
// One table for all four games. {P} = the game's prefix (gow1 / gow2 / gow3 / gowj), {LOG} = this play's folder. A row
// is sent only when the exe (or, `runtime`, the SDK runtime DLL) has its needle - mostly the cvar's description, a long
// literal (short names can be built a few letters at a time, cap_exe) - so an older build just gets fewer switches; the
// skipped ones are named in args.txt. For one cvar the row with the highest level up to the chosen one wins.
// gow2_ names in layer 0 / layer 1 are the shared renderer's: the same name in all four games.
const std::vector<LogSwitch>& log_switches() {
    static const std::vector<LogSwitch> k = {
        // Detailed (1): cheap, bounded, useful in any bug report
        { 1, "gow2_hitch_report_ms", "50", "Patch 0010 diagnostic: log every frame whose renderer time", false },   // first 200 only
        { 1, "gow2_texture_phase_log_ms", "20", "Diagnostic (job 299): log a frame whose texture loads", false },
        { 1, "gow2_renderer_log_every", "300", "Our renderer's summary line every N frames", false },
        { 1, "gow2_frame_log", "true", "Frame log: every frame's time and its cause", false },   // a summary per 600 frames + spikes
        { 1, "gow2_frame_times", "600", "Log swap interval and observer callback time every N swaps", false },
        { 1, "gow2_draw_stats", "600", "Log per-frame draw/copy counts every N frames", false },
        { 1, "{P}_log_weapon_state", "true", "(co-op weapon / turret reports) - log only", false },
        { 1, "cogbox_test_state", "true", "Tests: log once a second whether the first player is in gameplay", false },
        { 1, "ue3_mouse_log", "true", "Native mouse look: log what was sent, once a second", false },
        { 1, "log_flush_interval", "1", "Periodic flush interval in seconds", true },   // the log survives a hard crash
        // Everything (2): heavy or large, for short plays
        { 2, "log_level", "debug", "Global log level: trace, debug, info", true },
        { 2, "gow2_hitch_report_ms", "33", "Patch 0010 diagnostic: log every frame whose renderer time", false },
        { 2, "gow2_texture_phase_log_ms", "8", "Diagnostic (job 299): log a frame whose texture loads", false },
        { 2, "gow2_frame_log_csv", "true", "Frame log: also write the per-frame CSV file", false },   // ~45 MB an hour
        { 2, "gow2_frame_timeline", "true", "Speed study diagnostic: one log line per 600 frames", false },
        { 2, "gow2_frame_times", "60", "Log swap interval and observer callback time every N swaps", false },
        { 2, "gow2_draw_stats", "60", "Log per-frame draw/copy counts every N frames", false },
        { 2, "gow2_d3d_watch", "600", "Log resource-call counts (XG headers, lock/unlock, defrag)", false },   // layer 1: Gears 2 only
        { 2, "gow2_renderer_camera_log", "300", "Diagnostic (GitHub #132): every N frames, the scene camera", false },   // max 2000 lines
        { 2, "gow2_renderer_bc_gpu_page_log", "200", "Diagnostic (#202 / #185): log BC texture loads", false },
        { 2, "gow2_renderer_texture_stale_log", "600", "Job 150 diagnostic: log textures that stayed unchanged", false },   // first 400
        { 2, "gow2_profile", "20", "Sampling profiler: profile S seconds of every busy thread", false },   // once, from frame 600
        { 2, "{P}_profile_log", "true", "{P}_profile_log", false },
        { 2, "xam_stats_log", "true", "Log every stats write and read with its views", true },
        // periodic screenshots (the "scout" idea): every 900th frame (15 s at 60 fps) into <play>\shots, none after frame 36000
        { 2, "gow2_frame_shots", "900", "Save every Nth finished frame as PNG", false },
        { 2, "gow2_frame_shots_last", "36000", "With --gow2_frame_shots: last frame saved", false },
        { 2, "gow2_frame_dir", "\"{LOG}{SEP}shots\"", "Folder for --gow2_frame_shots", false },
    };
    return k;
}

std::vector<std::string> log_level_args(Game g, int level, const Environment& env, std::vector<std::string>* notes) {
    static const char* const k_prefix[kGameCount] = { "gow2", "gow3", "gowj", "gow1" };   // Game's order
    const std::string pre = k_prefix[static_cast<int>(g)];
    auto expand = [&](std::string t) {
        for (size_t p; (p = t.find("{P}")) != std::string::npos;) t.replace(p, 3, pre);
        for (size_t p; (p = t.find("{SEP}")) != std::string::npos;) t.replace(p, 5, std::string(1, env.path_sep));
        for (size_t p; (p = t.find("{LOG}")) != std::string::npos;) t.replace(p, 5, env.log_dir);
        return t;
    };
    level = std::max(0, std::min(kLogLevelMax, level));
    std::vector<std::string> names, values, a;   // in table order, one entry per cvar
    std::string skipped;
    for (const LogSwitch& r : log_switches()) {
        if (r.level > level) continue;
        const std::string name = expand(r.cvar), needle = expand(r.needle);
        if (!(r.runtime ? cap_rt(env, needle) : cap_exe(env, needle))) {
            if (skipped.find(" " + name + ",") == std::string::npos) skipped += " " + name + ",";
            continue;
        }
        auto it = std::find(names.begin(), names.end(), name);
        if (it == names.end()) { names.push_back(name); values.push_back(expand(r.value)); }
        else values[it - names.begin()] = expand(r.value);   // a higher level's value
    }
    for (size_t i = 0; i < names.size(); ++i) a.push_back("--" + names[i] + "=" + values[i]);
    if (notes && level > 0) {
        notes->push_back(std::string("launcher: logging level ") + (level == 2 ? "Everything" : "Detailed") + " (" +
                         std::to_string(a.size()) + " switches, docs/logging.md)");
        if (!skipped.empty()) notes->push_back("launcher: logging switches this build doesn't have:" + skipped.substr(0, skipped.size() - 1));
    }
    return a;
}

std::vector<std::string> build_args(Game g, Version ver, const Settings& s, const Environment& env, std::vector<std::string>* notesOut) {
    const int gi = static_cast<int>(g);
    const bool isG3 = g == Game::Gears3, isGJ = g == Game::Judgment, isG1 = g == Game::Gears1;
    std::vector<std::string> a, notes;
    auto q = [](const std::string& p) { return "\"" + p + "\""; };
    auto logf = [&](const char* name) { return env.log_dir + env.path_sep + name; };
    auto avail = [&](const char* id) { const Option* o = find_option(g, id); return o && available(*o, g, ver, s, env).ok; };
    auto on = [&](const char* id) { return avail(id) && s.b(id); };   // PS1 796: a greyed box is never sent
    // TODO 24 Nov item 4: GitHub #105's sharp depth of field is Depth of field's choice 2 (DofScale's feature check stays)
    auto sharpDof = [&]() { return avail("DofScale") && avail("DoF") && s.i("DoF") == 2; };
    const bool useUpdate = exe_for_update(g, ver, env);
    // 0.2.0 mouse look (below): needs SDK patch 38 in the exe and the config edits' text replace ("~=")
    // 0.2.1: native mouse look (the engine's own PC mouse axes, ue3_mouse_look in the exe) replaces 0.2.0's boosted
    // right stick; the old way stays for exes without it
    const bool nativeMouse = s.b("Mnk") && cap_exe(env, "ue3_mouse_look");
    const bool mouseLook = !nativeMouse && (!isG1 || cap_exe(env, "gow1_ini_edits")) && s.b("Mnk") && cap_exe(env, "pad_look_scale") &&
                           !(g == Game::Gears2 && !useUpdate && !env.g2_disc_ini_edits);

    // PS1 800-823: data roots, log, crash folder, renderer, shader cache, title update
    if (g == Game::Gears2) {
        a = { "--game_data_root=" + q(env.game_data_root), "--user_data_root=" + q(env.user_data_root),
              "--log_file=" + q(logf("gow2.log")), "--gow2_crash_dir=" + q(env.log_dir), "--gpu_plugin=xenos",
              // GitHub #58: without this Gears 2 kept its shaders in port\out\shader-cache, so "Prepare all shaders"
              // wrote its progress there and the launcher, reading Gears2\shadercache, said it never finished
              "--gow2_shader_cache_dir=" + q(env.shader_cache_dir) };
        if (useUpdate) a.push_back("--update_data_root=" + q(env.update_data_root));
    } else if (isG3) {
        a = { "--game_data_root=" + q(env.game_data_root), "--user_data_root=" + q(env.user_data_root),
              "--log_file=" + q(logf("gow3.log")), "--gow2_crash_dir=" + q(env.log_dir),
              "--gow2_shader_cache_dir=" + q(env.shader_cache_dir) };
        if (useUpdate) a.push_back("--update_data_root=" + q(env.update_data_root));
    } else {   // Judgment, Gears 1 (the same layout: one build, its title update when present)
        a = { "--game_data_root=" + q(env.game_data_root), "--user_data_root=" + q(env.user_data_root),
              "--log_file=" + q(logf(isG1 ? "gow1.log" : "gowj.log")), "--gow2_crash_dir=" + q(env.log_dir), "--gpu_plugin=xenos",
              "--gow2_shader_cache_dir=" + q(env.shader_cache_dir) };
        if (useUpdate) a.push_back("--update_data_root=" + q(env.update_data_root));
    }
    // 0.7.3 (Shagg 5 Dec: diagnostics without asking players again): every save / profile write with its player and
    // path in the log (SDK patch 56/57's trace; saves are rare, so a few lines a session). #523 needed this.
    if (cap_rt(env, "cogbox_save_trace")) a.push_back("--cogbox_save_trace=true");
    // social step 1: one online account per profile for all four games (only a runtime that has the option)
    if (!env.identity_dir.empty() && cap_rt(env, "net_identity_dir")) a.push_back("--net_identity_dir=" + q(env.identity_dir));
    // social step 3: the COGBox multiplayer server, when the player enabled it in the SOCIAL tab
    if (!env.online_server.empty() && cap_rt(env, "net_master_server")) {
        a.insert(a.end(), { "--net_online=true", "--net_live_emulation=true", "--net_master_server=" + q(env.online_server) });
        if (!env.online_stun.empty()) a.push_back("--net_stun_server=" + env.online_stun);
        if (!env.online_region.empty() && cap_rt(env, "net_region")) {
            // SDK patch 144: a runtime without South America would read it as Any (and host lobbies no S. America search
            // finds): such a game plays in US, the region those players had before.
            const bool known = env.online_region != "samerica" || cap_rt(env, "samerica");
            a.push_back("--net_region=" + (known ? env.online_region : std::string("us")));
        }
        // GitHub #485: the friends' pop-ups the player turned off (only an exe that has the switches)
        if (!env.social_notify_online && cap_exe(env, "cogbox_social_notify_online")) a.push_back("--cogbox_social_notify_online=false");
        if (!env.social_notify_playing && cap_exe(env, "cogbox_social_notify_playing")) a.push_back("--cogbox_social_notify_playing=false");
    }
    // social step 4: Gears 3 TU6's UE3 GNames / GEngine variables, for the runtime's private match fixes (a friend can
    // join the pregame lobby); the runtime checks the script bytecode before it changes anything
    if (isG3 && useUpdate && cap_rt(env, "cogbox_ue3_gnames")) {
        a.push_back("--cogbox_ue3_gnames=8344D918");
        a.push_back("--cogbox_ue3_gengine=8343987C");
    }
    // 0.7.3 (SDK patch 155, GitHub #308 / #403): Gears 1's GNames / GObjObjects variables, for the runtime's UE3 script
    // helpers (Versus bots, players 3/4, explosion shake). Gated on the runtime having patch 155's switch, so an older
    // runtime's command line stays exactly as before.
    if (isG1 && cap_rt(env, "cogbox_ue3_gobjects")) {
        a.push_back("--cogbox_ue3_gnames=82FED4F0");
        a.push_back("--cogbox_ue3_gobjects=82FDD1C4");
    }
    // 0.4.5 (jobs 1198 / 1201): the window's own thread paints and presents the picture, not the game's renderer thread
    // (the presenter waited 0.5-1.4 ms per frame there): Gears 2 1440p 191 -> 195 fps, 1% low 150 -> 160.
    a.push_back("--host_present_from_non_ui_thread=false");
    if (env.wine) notes.push_back(env.native ? "launcher: native Linux launcher" : "launcher: running under Wine / Proton");   // job 523
    // PS1 832-836: start at a chapter
    // 0.3.0: "Start at" removed (see the option list) - the game always opens at its own main menu.
    // PS1 837-842: render resolution ("Match my monitor" = scale 0 + native size; counts as 2x below)
    int scale = s.i("Resolution") + 1;
    // 0.6.6 (Shagg 20 Nov: "I want the 1080p replaced with the true 1080p"): the 1080p choice makes the GAME draw
    // 1920x1080 (--gowN_native_lines=1080 into the extended EDRAM) instead of 720p upscaled. Judgment / Gears 1 with
    // Ultrawide (their wide hooks are not scaled yet) and an exe without the switch keep the old upscaled 1080p below.
    static const char* const k_nativeLines[kGameCount] = { "gow2_native_lines", "gow3_native_lines", "gowj_native_lines",
                                                           "gow1_native_lines" };
    // With Ultrawide: only an exe that scales the wide picture too (Gears 2 / Gears 3 since 0.6.6 - its description says so).
    // Job 2189 (20 Nov): at true 1080p the games' own menus (pause, front end) stayed 1280x720 in the top-left corner
    // in all four games. Only an exe that lays its menus out for the larger screen gets true 1080p - it carries the
    // log text "_native_lines: UI scene viewport" (Gears 2 since 5010144); the others keep the upscaled 1080p.
    // GitHub #436: 768p (choice 6) and 900p (choice 7) take the same true-lines path at their own height
    const int lines = scale == 6 ? 1080 : scale == 7 ? 768 : scale == 8 ? 900 : scale == 9 ? 800 : 0;   // 0.7.0: 800p (Steam Deck)
    // 0.7.0 (review): 800 lines are whole only in the 16:10 picture (1280x800); a 16:9 one would be 1422.2 wide (1424, not
    // 16:9) - there 800p takes the upscaled 720p path below
    const bool lines_ok = lines != 800 || picture_16_10(g, s, env);
    // 0.7.0 (GitHub #510): Gears 1's top-and-bottom split screen draws only the top player at true 1080p (the bottom
    // half black with a strip of garbage; side by side is fine, and so was 0.6.5's upscaled 1080p) - there 2+ players
    // with the game's own split keep the upscaled 720p
    const bool g1_split_rows = g == Game::Gears1 && lines > 0 && played_players(g, s, env) >= 1 &&   // (extra players: 1 = two)
                               !(avail("SplitLayout") && s.i("SplitLayout") == 1);
    if (g1_split_rows) notes.push_back("launcher: Gears 1 split screen top and bottom - " + std::to_string(lines) + "p upscaled (GitHub #510)");
    if (lines == 800 && !lines_ok) notes.push_back("launcher: 800p is for 16:10 screens (Steam Deck) - this 16:9 picture gets 720p upscaled");
    const bool true1080 = lines > 0 && lines_ok && cap_exe(env, k_nativeLines[gi]) && cap_exe(env, "gow2_renderer_edram_extended") &&
                          cap_exe(env, "_native_lines: UI scene viewport") &&
                          (!(avail("Ultrawide") && on("Ultrawide")) || cap_exe(env, "the wide picture is scaled the same way")) &&
                          !g1_split_rows;
    // GitHub #496: Sharpening (AMD CAS) - RCAS strength (the lobe's share, 1 = RCAS at 0 stops): Low 0.25 (about 2
    // stops), Medium 0.5 (1 stop; the 1080p upscale's own value since 0.2.0), High 0.8 (strong, short of the full lobe's
    // edge lines). Off sends nothing here, so a setting without it starts the game exactly as before.
    static const char* const k_cas[4] = { "", "0.25", "0.5", "0.8" };
    const int cas = sharpening_level(g, ver, s, env);
    const Option* fsr1_opt = find_option(g, "UpscaleFilter");   // COGBox-linux: AMD FSR 1.0
    const bool fsr1 = fsr1_opt && s.i("UpscaleFilter") == 1 && can(g, fsr1_opt->feature, ver, env).ok;
    if (true1080) {
        a.insert(a.end(), { "--gow2_renderer_resolution_scale=1", std::string("--") + k_nativeLines[gi] + "=" + std::to_string(lines),
                            "--gow2_renderer_edram_extended=true", "--gow2_present_native_size=true" });
        notes.push_back("launcher: " + std::to_string(lines) + "p - the game draws it itself");
        // COGBox-linux: a screen with more lines than that (1080p on a 1920x1200 laptop) is still enlarged to the window
        if (fsr1) {
            a.push_back("--gow2_present_upscale_filter=fsr");
            if (cas == 0) a.push_back("--gow2_present_sharpen=0.5");
        }
        scale = 1;
    } else if (lines > 0) {   // 0.2.0 "1080p" (#436: also 768p / 900p without true lines): 720p drawn, upscaled to the window (Lanczos) and sharpened (RCAS)
        a.insert(a.end(), { "--gow2_renderer_resolution_scale=1", "--gow2_present_native_size=true",
                            fsr1 ? "--gow2_present_upscale_filter=fsr" : "--gow2_present_upscale_filter=lanczos" });
        // GitHub #59: Automatic sharpens except under Wine; On / Off are the player's
        // GitHub #496: Sharpening (AMD CAS) other than Off decides the strength here too
        const int sh = s.i("Sharpen");
        const bool sharpen = sh == 1 || (sh == 0 && !env.wine);
        if (cas > 0) a.push_back(std::string("--gow2_present_sharpen=") + k_cas[cas]);
        else a.push_back(sharpen || fsr1 ? "--gow2_present_sharpen=0.5" : "--gow2_present_sharpen=0");   // COGBox-linux: FSR 1.0 = EASU + RCAS
        if (env.wine && sh == 0 && cas == 0) notes.push_back("launcher: Wine / Proton - upscale sharpening off (Automatic; GitHub #59)");
        scale = 1;
    } else if (scale >= 5) { a.push_back("--gow2_renderer_resolution_scale=0"); a.push_back("--gow2_present_native_size=true"); scale = 2; }
    else {
        a.push_back("--gow2_renderer_resolution_scale=" + std::to_string(scale));
        // 0.7.0 (research 27 Nov: AMD FSR 1 and Xenia resize first and sharpen at the size shown): with Sharpening on at 1x
        // the picture is resized to the window here (Lanczos, as the upscaled 1080p) and RCAS then runs at the window's
        // size, instead of sharpening the 720p image and letting the swap chain stretch it (milder, blurred again).
        if ((cas > 0 || fsr1) && scale == 1)
            a.insert(a.end(), { "--gow2_present_native_size=true",
                                fsr1 ? "--gow2_present_upscale_filter=fsr" : "--gow2_present_upscale_filter=lanczos" });
        // COGBox-linux: FSR 1.0 is EASU + RCAS - with Sharpening Off its RCAS runs at Medium
        if (fsr1 && scale == 1 && cas == 0) a.push_back("--gow2_present_sharpen=0.5");
    }
    if (fsr1 && scale != 1) notes.push_back("launcher: FSR 1.0 chosen - nothing to enlarge at this render resolution");
    else if (fsr1) notes.push_back("launcher: AMD FSR 1.0 (EASU + RCAS) enlarges the picture to the window when it is bigger");
    // GitHub #496: every other render resolution. With --gow2_present_native_size (true 1080p / 768p / 900p, a saved
    // "Match my monitor", and since 27 Nov 1x with Sharpening on) the present resizes to the window first and sharpens
    // that; at 2x-4x it sharpens the game-size image, which the presenter then shrinks (milder). Native HDR sharpens in its encoder. FSR's own RCAS
    // (--gow2_upscale_sharpness) is never sent and DLSS has none, so with an upscaler this is the only sharpening.
    if (cas > 0 && (true1080 || lines == 0)) a.push_back(std::string("--gow2_present_sharpen=") + k_cas[cas]);
    if (cas > 0 && env.wine) notes.push_back("launcher: Wine / Proton - Sharpening (AMD CAS) is on; if text looks wrong, turn it off (GitHub #59)");
    // PS1 843-849: Gears 3's threshold, memexport, aspect
    if (g == Game::Gears2 && avail("HordeBots") && on("HordeBots")) a.push_back("--gow2_horde_bots=true");   // GitHub #237
    // insane050: Insane from the start unless "Original unlock rules" is on (GitHub #174)
    if (avail("OriginalUnlocks") && !on("OriginalUnlocks")) {
        static const char* const k_unlock[kGameCount] = { "--gow2_unlock_insane=true", "--gow3_unlock_insane=true",
                                                          "--gowj_unlock_insane=true", "--gow1_unlock_insane=true" };
        a.push_back(k_unlock[gi]);
    }
    // SDK patch 147 (GitHub #507): the engine's own Launch.log is kept in the session's game-logs folder. The runtime's
    // default guest folder is GearGame\Logs (Gears 2 / 3 / Judgment); Gears 1's game folder is WarGame.
    if (isG1 && cap_rt(env, "guest_logs_subdir")) a.push_back("--guest_logs_subdir=WarGame\\Logs");
    if (avail("ShakeExplosion") && s.i("ShakeExplosion") == 1)   // GitHub #546 (0.7.3: Gears 3 / Judgment too)
        a.push_back(g == Game::Gears2 ? "--gow2_no_explosion_shake=true" : g == Game::Gears3 ? "--gow3_no_explosion_shake=true"
                    : g == Game::Judgment ? "--gowj_no_explosion_shake=true" : "--gow1_no_explosion_shake=true");
    if (isG1 && avail("G1VersusBots") && s.i("G1VersusBots") > 0)   // GitHub #308: Gears 1 Versus bots
        a.push_back("--gow1_versus_bots=" + std::to_string(s.i("G1VersusBots")));
    if (isG3 || isGJ || g == Game::Gears2) {   // GitHub #544: Versus bots per team (the options are offered only where the exe has them)
        if (avail("VersusBotsCog") && s.i("VersusBotsCog") > 0)   // GitHub #544: index 1 = 0 bots on COG
            a.push_back("--ue3_bots_cog=" + std::to_string(s.i("VersusBotsCog") - 1));
        if (avail("VersusBotsDiffCog") && s.i("VersusBotsDiffCog") > 0)
            a.push_back("--ue3_bots_difficulty_cog=" + std::to_string(s.i("VersusBotsDiffCog") - 1));
        if (avail("VersusBotsDiffLocust") && s.i("VersusBotsDiffLocust") > 0)
            a.push_back("--ue3_bots_difficulty_locust=" + std::to_string(s.i("VersusBotsDiffLocust") - 1));
    }
    if (isGJ && avail("HordeOpenSession") && on("HordeOpenSession")) a.push_back("--gowj_horde_open_session=true");   // 0.7.3 (#558 for Judgment)
    if (isG3) {
        if (scale > 1) a.push_back("--gow2_renderer_resolution_scale_threshold=1120");

        if (avail("HordeOpenSession") && on("HordeOpenSession")) a.push_back("--gow3_horde_open_session=true");   // GitHub #558
        if (avail("HordeBots") && on("HordeBots")) {
            a.push_back("--gow3_horde_bots=true");   // GitHub #89
            // 0.6.5 (Discord: four Horde bots all Marcus): bots added mid-match load the character they're named after
            if (cap_exe(env, "gow3_horde_bot_characters")) a.push_back("--gow3_horde_bot_characters=true");
        }
        // GitHub #105: the depth-of-field chain's half-size targets (pitch 640) follow the scale despite the threshold
        if (scale > 1 && sharpDof()) a.push_back("--gow2_renderer_resolution_scale_pitches=640");
        a.push_back("--gow2_renderer_memexport=true");
        if (s.i("Resolution") >= 4 && !s.b("Ultrawide") && !true1080) {   // PR #440 review: 768p / 900p upscaled too, as 1080p   // (not with true 1080p: --gow3_native_lines excludes it)
            if (cap_exe(env, "gow3_aspect")) a.push_back("--gow3_aspect=auto");
            else notes.push_back("launcher: this Gears 3 build has no --gow3_aspect yet - the picture stays 16:9");
        }
    }
    // PS1 851-855: anti-aliasing; DLSS needs an RTX card, FSR / DLSS their DLL next to the exe, else SMAA
    int aa = s.i("AAMode");
    {
        const std::vector<std::string> gpus = gpu_list(env);
        bool hasRtx = false;
        for (const std::string& n : gpus) if (icase_search(n, "RTX")) hasRtx = true;
        if (aa == 3 && !hasRtx && !gpus.empty()) { notes.push_back("launcher: DLSS needs an NVIDIA RTX card (" + gpu_main(env) + ") - FSR instead"); aa = 2; }
        if (aa == 4) aa = 1;   // review 20 Nov: the dropped upscaler (a raw 4 from the in-game menu) is SMAA
        static const char* const need[5] = { "", "", "amd_fidelityfx_loader_dx12.dll", "nvngx_dlss.dll", "" };
        if (aa == 5 && ((g != Game::Gears2 && g != Game::Gears3) || !cap_exe(env, "smaa_t2x"))) {   // notes/80 s.7: ours, in the Gears 2 exe from 0.3.x
            notes.push_back("launcher: SMAA T2x is not in this game / build - SMAA instead"); aa = 1;
        }
        if (aa >= 2 && aa <= 4 && !cap_file(env, need[aa]) && !(env.native && aa == 2 && fsr_vulkan(env))) {   // COGBox-linux: FSR 3.1 natively needs no DLL
            notes.push_back(std::string("launcher: ") + k_aaNames[aa] + " is not available for this game / build - SMAA instead"); aa = 1;
        }
        // 0.2.1 (GitHub #15, #3, #11): under Proton / Wine (Steam Deck, SteamOS, Linux) DirectX 12 ends the game a few
        // seconds in (exit code 3, right after the renderer starts, every game); Vulkan gets in game there - so there
        // it is always Vulkan, and the log says so
        // Shagg 13:16: no longer forced - Vulkan by default there, DirectX 12 when "DirectX 12 on Proton / Wine" is on
        // Job 643: Automatic = DirectX 12 on a Mac (Vulkan can't start there: CrossOver has 1.2, the renderer needs 1.3,
        // GitHub #36 / #40), Vulkan on SteamOS / Linux (DirectX 12 there still being tested).
        // 0.7.0 (Shagg 29 Nov): DirectX 12 is the default everywhere (Automatic = DirectX 12 since 0.6.8), Vulkan experimental
        const int wapi = s.i("WineApi");
        const bool wineDx = env.wine && !env.native && (env.mac || (s.i("Api") == 0 && (wapi == 2 || wapi == 0)));   // r4 bug 1: a Mac is always DirectX 12; 0.6.8: Automatic = DirectX 12
        const bool vk = runs_vulkan(s, env);
        if (env.native) notes.push_back("launcher: native Linux build - Vulkan");
        else if (env.mac) notes.push_back("launcher: Mac (CrossOver) - DirectX 12 (D3DMetal): Vulkan can't start there");
        else if (env.wine && s.i("Api") != 1) notes.push_back(wineDx ? (s.i("WineApi") == 0 ? "launcher: Proton / Wine - DirectX 12 (Automatic; if it closes at start the launcher moves this game to Vulkan)"
                                                                                : "launcher: Proton / Wine - DirectX 12 (chosen in the launcher)")
                                                               : "launcher: Proton / Wine - Vulkan (Graphics API on Proton / Wine)");
        if (vk) {   // job 521: Vulkan (experimental); the upscalers are DirectX 12 only
            a.push_back("--gow2_renderer_api=vulkan");
            // Notes/80 s.7: SMAA T2x (5) is ours - built-in shaders, both APIs
            // fsr049: FSR has a Vulkan upscaler (AMD FSR SDK 2.4) when the exe and its DLLs are new enough
            // review: opt-in - only with "FSR on Vulkan (experimental)" on; otherwise SMAA as before 0.4.9
            if (aa == 2 && fsr_vulkan_on(s, env)) {
                a.push_back("--gow2_fsr_vulkan=true");
                notes.push_back("launcher: Vulkan - FSR (AMD FSR SDK 2.4 Vulkan upscaler, experimental)");
            } else if (aa >= 2 && aa <= 4) {
                notes.push_back(std::string("launcher: Vulkan - ") + k_aaNames[aa] +
                                (aa == 2 ? (fsr_vulkan(env) ? " on Vulkan is experimental (FSR on Vulkan box off)" : " on Vulkan needs a newer build")
                                         : " is DirectX 12 only") + ", SMAA instead");
                aa = 1;
            }
        }
        switch (aa) {
        case 1: a.push_back("--gow2_present_aa=smaa"); break;
        case 2: a.push_back("--gow2_upscaler=fsr"); break;
        case 3: {
            a.push_back("--gow2_upscaler=dlss");
            // 0.4.9: the DLSS model; Automatic passes nothing (the exe's default = NVIDIA's table)
            static const char* const k_model[5] = { "", "J", "K", "L", "M" };
            const int m = s.i("DlssModel");
            if (m >= 1 && m <= 4 && avail("DlssModel")) a.push_back(std::string("--gow2_dlss_preset=") + k_model[m]);
            break;
        }
        case 5: a.push_back("--gow2_upscaler=smaa_t2x"); break;   // notes/80 s.7
        default: break;
        }
    }
    // PS1 856 (patch 0142): scene resolution, with an upscaler that is really used
    bool perf1080 = false;     // 4K + Performance from the true-1080p base (below)
    bool upscaled_true = false;   // to-do list 25 Nov: true_upscale_plan's lines were sent
    int scene_scale = scale;   // the scale the 3D scene is drawn at: lower than `scale` in an upscaling mode
    (void)scene_scale;   // 26 Nov: only XeGTAO (removed) read it
    {
        static const char* const modes[4] = { "", "--gow2_upscale_mode=quality", "--gow2_upscale_mode=performance", "--gow2_upscale_mode=ultra" };
        int m = s.i("SceneMode");
        if (aa >= 2 && aa <= 4 && avail("SceneMode") && m > 0 && m < 4) a.push_back(modes[m]);
        // 4K + Performance: 3x of 720 lines has no whole-number half, so the upscaler only anti-aliased there. The same
        // 3840x2160 comes out of 2x of the game's own 1080 lines (true 1080p), and Performance is then 2x -> 1x: the
        // upscaler really gets a 1920x1080 scene. Only for an exe the 1080p render resolution is offered for.
        if (aa >= 2 && aa <= 4 && avail("SceneMode") && m == 2 && scale == 3 && performance_1080_base(g, s, env)) {
            for (std::string& x : a)
                if (x == "--gow2_renderer_resolution_scale=3") x = "--gow2_renderer_resolution_scale=2";
            a.insert(a.end(), { std::string("--") + k_nativeLines[gi] + "=1080", "--gow2_renderer_edram_extended=true" });
            notes.push_back("launcher: 4K with Scene resolution Performance - the game draws 1920x1080 itself and the "
                            "picture is 2x of that (3840x2160), so the upscaler gets a 1920x1080 scene");
            perf1080 = true;
            scene_scale = 1;
        } else if (aa >= 2 && aa <= 4 && avail("SceneMode") && s.i("Resolution") <= 3 && scene_mode_fits(m, scale)) {
            scene_scale = m == 1 ? 2 : m == 2 ? scale / 2 : 1;   // Quality 3x -> 2x, Performance 2x -> 1x / 4x -> 2x, Ultra 3x -> 1x
        } else if (aa >= 2 && aa <= 4 && avail("SceneMode")) {
            // to-do list 25 Nov: any other output - the game draws fewer lines, so the pair is whole again (true_upscale_plan)
            const TrueUpscale t = true_upscale_plan(g, m, s, env);
            if (t.ok) {
                const std::string nl = std::string("--") + k_nativeLines[gi] + "=";
                a.erase(std::remove_if(a.begin(), a.end(), [&](const std::string& x) {
                            return x.rfind("--gow2_renderer_resolution_scale=", 0) == 0 || x.rfind(nl, 0) == 0 ||
                                   x.rfind("--gow2_present_native_size=", 0) == 0 || x.rfind("--gow2_present_upscale_filter=", 0) == 0 ||
                                   x.rfind("--gow2_present_sharpen=", 0) == 0 || x.rfind("--gow2_renderer_edram_extended=", 0) == 0;
                        }), a.end());
                a.insert(a.end(), { "--gow2_renderer_resolution_scale=" + std::to_string(t.out), nl + std::to_string(t.lines),
                                    "--gow2_renderer_edram_extended=true", "--gow2_present_native_size=true" });
                // 0.7.0 (review 27 Nov): the erase above also took Sharpening (AMD CAS)'s strength - give it back
                if (cas > 0) a.push_back(std::string("--gow2_present_sharpen=") + k_cas[cas]);
                notes.push_back("launcher: true upscale - the game draws " + std::to_string(t.lines) + " lines; the scene is " +
                                std::to_string(t.in) + "x of that (" + std::to_string(t.lines * t.in) + " lines) and the picture " +
                                std::to_string(t.out) + "x (" + std::to_string(t.lines * t.out) + " lines" +
                                (t.lines * t.out == t.output_lines ? std::string(")") : ", resampled to " + std::to_string(t.output_lines) + ")"));
                scene_scale = t.in;
                upscaled_true = true;
                // 0.7.0 (review): the #105 depth-of-field pitches were sent from the render resolution's scale, which is 1
                // at 720p - 1080p, so a true upscale (the game drawing at 2x-3x) left that chain at 1x. The renderer maps
                // the 1280-screen pitches to the narrower screen itself; they only have to be sent.
                if ((isG3 || isGJ) && sharpDof() &&
                    std::none_of(a.begin(), a.end(), [](const std::string& x) { return x.rfind("--gow2_renderer_resolution_scale_pitches=", 0) == 0; }))
                    a.push_back(isGJ ? "--gow2_renderer_resolution_scale_pitches=640,320" : "--gow2_renderer_resolution_scale_pitches=640");
            }
        }
        // to-do 18 (GitHub #98): with the scene at full size the upscaler only anti-aliases (DLSS = DLAA, FSR =
        // native AA) - say so, so nobody expects more frames from it
        if (aa >= 2 && aa <= 4 && !(avail("SceneMode") && m > 0 && m < 4)) {
            static const char* const aaOnly[5] = { "", "", "FSR native AA", "DLAA", "" };
            notes.push_back(std::string("launcher: ") + k_aaNames[aa] + " with Scene resolution Native runs as " + aaOnly[aa] +
                            " - anti-aliasing only, no extra frames; pick a lower Scene resolution for more frames (GitHub #98)");
        }
        // GitHub #98 (Gears 1 "DLSS" runs were DLAA): the scene scale is a whole number of times smaller than the render
        // resolution only for Performance at 2x / 4x and Quality / Ultra performance at 3x; any other pairing (and every
        // 720p or "1080p" render resolution, both drawn at 1x) runs as native anti-aliasing. Say so before launch.
        // #345: "Match my monitor" too, with the scale the game will pick (4K: 3x, so Performance there was DLAA unsaid).
        if (aa >= 2 && aa <= 4 && avail("SceneMode") && m > 0 && m < 4) {
            const int out = expected_render_scale(g, s, env);
            const bool fits = (s.i("Resolution") <= 3 && scene_mode_fits(m, out, perf1080)) || upscaled_true;
            if (!fits) {
                static const char* const mname[4] = { "", "Quality", "Performance", "Ultra performance" };
                notes.push_back(std::string("launcher: Scene resolution ") + mname[m] + " has no whole-number scene size at render "
                                "resolution " + std::to_string(out) + "x - the scene stays at full size and " + k_aaNames[aa] +
                                " only anti-aliases (Performance needs 2x or 4x; Quality and Ultra performance need 3x) (GitHub #98)");
            }
        }
    }
    // PS1 857 (0146 / 0147): frame generation
    // FrameGen: 1 AMD FSR; 2-5 NVIDIA DLSS 2x / 3x / 4x / dynamic, 6 NVIDIA DLSS 6x (0.4.9); 7 dropped (DLSS fall back to FSR, or off, when not available here)
    // job 521: DirectX 12 (not under Proton / Wine); notes/83: AMD's on Vulkan too, Proton / Wine included (Steam Deck)
    const bool fgVk = runs_vulkan(s, env);
    int fgChoice = avail("FrameGen") && (fgVk || (s.i("Api") == 0 && !env.wine)) ? s.i("FrameGen") : 0;
    if (fgChoice == k_fgDropped) fgChoice = 1;   // (Store::view already does this; a raw 7 is AMD's too)
    if (fgVk && fgChoice >= 2) {
        notes.push_back(std::string("launcher: Vulkan - NVIDIA DLSS") +
                        " frame generation is DirectX 12 only -> AMD FSR frame generation (experimental on Vulkan)");
        fgChoice = 1;
    }
    if (fgChoice >= 2 && !framegen_choice_available(fgChoice, env).ok) {
        const char* what = "NVIDIA DLSS";
        fgChoice = cap_file(env, "amd_fidelityfx_framegeneration_dx12.dll") ? 1 : 0;
        notes.push_back(std::string("launcher: ") + what + " frame generation is not available here -> " + (fgChoice ? "AMD FSR frame generation" : "off"));
    }
    if (fgChoice == 1 && !framegen_choice_available(1, env, fgVk).ok) {
        if (fgVk) notes.push_back("launcher: Vulkan - AMD FSR frame generation is not available here (" +
                                  framegen_choice_available(1, env, true).why + ") -> off");
        fgChoice = 0;
    }
    const bool fgOn = fgChoice >= 1;
    // frames on screen per frame drawn (the frame-rate cap below); dynamic varies - counted as 2x
    const int fgFactor = fgChoice == 3 ? 3 : fgChoice == 4 ? 4 : fgChoice == 6 ? 6 : 2;
    if (fgOn) {
        if (framegen_is_dlss(fgChoice)) {
            static const char* const k_dlssMode[5] = { "2x", "3x", "4x", "dynamic", "6x" };   // 0.4.9: 6x
            a.push_back("--gow2_frame_generation=dlss");
            a.push_back(std::string("--gow2_dlss_fg_mode=") + k_dlssMode[fgChoice - 2]);
        } else {
            a.push_back("--gow2_frame_generation=fsr");
            // Judgment on Vulkan froze inside AMD's swap chain with its own composition (FG-off and compose=game
            // runs did not freeze, Shagg 2026-11-07) - the game composes the HUD there
            if (fgVk && g == Game::Judgment && cap_exe(env, "gow2_fg_vk_compose")) a.push_back("--gow2_fg_vk_compose=game");
        }
        // 237f736 (Shagg: no smearing in Gears 2): generation from the HUD-less colour, with per-object motion; the
        // character-motion pass reads Gears 2's velocity-pass layout (c5-c12), so it is turned on for Gears 2 only
        if (cap_exe(env, "gow2_frame_generation_hudless")) a.push_back("--gow2_frame_generation_hudless=true");  // notes/83: Vulkan too
        // notes/83 (job 1385): on Vulkan the object-motion re-draw cost ~17 ms a frame and gave bad vectors (31 resets,
        // 393 px/frame centre motion; off: 7.5 ms, 0 resets) - off there for now, also over Gears 3 / Judgment's default
        if (cap_exe(env, "gow2_upscale_object_motion"))
            a.push_back(fgVk ? "--gow2_upscale_object_motion=false" : "--gow2_upscale_object_motion=true");
        if (g == Game::Gears2 && cap_exe(env, "gow2_upscale_character_motion"))
            a.push_back("--gow2_upscale_character_motion=true");
    }
    // PR #43 / to-do 23: real (strict) occlusion queries, a fixed value per game (no player setting any more): on in
    // all four games on DirectX 12 and not under Wine / Proton; off for a Gears 2 exe without strict queries. The exe's own
    // default is off. Gears 1 was off (title-screen freeze, 0.3.0) until the cause was found: its older XDK marks the end
    // report pending in Total/ZFail instead of ZPass, so strict never answered it (queries.h SampleCounts::Pending()).
    // 0.6.1: also on Vulkan on Windows - its backend runs the game's queries on the GPU now (they were stubs: strict
    // there meant "everything visible"), measured in Judgment at 2x: 20.1 -> 14.6 ms a frame, the same 78 % of queries
    // hidden as DirectX 12. Only with an exe that has them (told by an option new in 0.6.1), and not under Wine /
    // Proton, where it is not tested yet.
    const bool vkQueries = s.i("Api") != 0 && runs_vulkan(s, env) && cap_exe(env, "gow2_renderer_resolve_readback_max_kb");
    // perf072 (Shagg 27 Nov: "make the fix"): also under Wine / Proton (not a Mac: CrossOver's D3DMetal is untested) with
    // an exe that can poll the answers instead of waiting on the completion event - without strict queries the games
    // draw ~3x as much there (Gears 2 ~4,630 vs ~1,365 draws a frame). The poll needs no Win32-event bridge.
    // 0.7.0 (28 Nov reviews: never run on Linux / a Deck yet, and no player setting): COGBOX_WINE_OCCLUSION=0 in the
    // environment (Steam: launch options "COGBOX_WINE_OCCLUSION=0 %command%") turns it off again under Wine / Proton.
    const char* wineOccEnv = std::getenv("COGBOX_WINE_OCCLUSION");
    const bool wineOccOff = wineOccEnv && wineOccEnv[0] == '0';
    const bool wineQueries = env.wine && !env.mac && !wineOccOff && cap_exe(env, "gow2_renderer_query_wake_event");
    const bool realOcclusion = (s.i("Api") == 0 || vkQueries) && (!env.wine || wineQueries) &&
                               (g != Game::Gears2 || cap_exe(env, "gow2_renderer_queries"));
    if (realOcclusion) a.push_back("--gow2_renderer_queries=strict");
    // how-audit (Shagg: "the same way as on Windows"): under Wine / Proton the renderer now sleeps on the GPU's completion
    // event as on Windows (D3D12: ID3D12Fence::SetEventOnCompletion with a Win32 event - vkd3d-proton is a PE DLL and
    // signals it with Wine's own SetEvent, the path every D3D12 game's frame pacing uses; Vulkan: our own waiter thread,
    // vkWaitSemaphores then SetEvent). The renderer never registers one (value, event) pair twice, so vkd3d-proton's
    // duplicate-registration bug (fixed on its master Oct 2026, PR #3409) cannot bite, and its 100 ms timeout still
    // catches a lost signal. COGBOX_WINE_OCCLUSION_POLL=1 in the environment goes back to the ~1 ms poll of 0.7.0.
    const char* winePollEnv = std::getenv("COGBOX_WINE_OCCLUSION_POLL");
    const bool winePoll = winePollEnv && winePollEnv[0] == '1';
    if (realOcclusion && env.wine && winePoll) a.push_back("--gow2_renderer_query_wake_event=false");
    // 0.6.6 speed set (Shagg 20 Nov: "all four gears games need to have the same speed up gears 2 has"): the speed
    // study's renderer switches, which took Gears 2 chapter 9 at 1440p from about 8 ms a frame to about 5 (jobs 2146 /
    // 2161: 5.04 / 4.96 ms). Since 0.6.6 they are also the renderer's own defaults; passing them keeps an exe built
    // before that fast too. Each is passed only when the exe has it. (Not the fused scaled resolve: Shagg, 14 Nov.) Pictures were checked in Gears 2 (pause menu and gameplay); Gears 1,
    // Gears 3 and Judgment still need their picture check in a gameplay run before a release.
    {
        const bool vk = runs_vulkan(s, env);
        static const char* const k_speed[][2] = {
            { "gow2_renderer_ps_no_alpha_variant", "--gow2_renderer_ps_no_alpha_variant=true" },
            { "gow2_renderer_tex_post_skip", "--gow2_renderer_tex_post_skip=true" },
            { "gow2_renderer_tex_frac16", "--gow2_renderer_tex_frac16=false" },
            { "gow2_renderer_ps_r21", "--gow2_renderer_ps_r21=false" },
            { "gow2_renderer_vertex_watch_min_bytes", "--gow2_renderer_vertex_watch_min_bytes=256" },
            { "gow2_renderer_front_copy_lean", "--gow2_renderer_front_copy_lean=true" },
        };
        for (const auto& k : k_speed) if (cap_exe(env, k[0])) a.push_back(k[1]);
        if (!vk && cap_exe(env, "gow2_present_gamma_to_smaa")) a.push_back("--gow2_present_gamma_to_smaa=true");   // D3D12 only
    }
    // 26 Nov (Shagg): XeGTAO (notes/80) and SSIL are no longer turned on by the launcher - Ambient occlusion is the game's
    // own (Default) or none (Off, through [SystemSettings] below); the exes keep their switches for tests
    // Notes/80 s.16: PCSS presets (Gears 3)
    if (avail("SoftShadows") && s.i("SoftShadows") >= 1) a.push_back(s.i("SoftShadows") == 2 ? "--gow2_pcss=ultra" : "--gow2_pcss=high");
    // PS1 858: 16x anisotropic
    if (on("Aniso")) a.push_back(gi == 0 ? "--gow2_patch_aniso16=true" : gi == 1 ? "--gow3_patch_aniso16=true" : isG1 ? "--gow1_aniso16=true" : "--gowj_aniso16=true");
    // (0.6.6: no "Skip Coalesced*.bin check" box - --gow2_patch_skip_coalesced_check is on by default in the game, so
    // the box changed nothing whether ticked or not; edited Coalesced files load in Gears 2 either way.)
    // PS1 860-864: texture pool
    if (avail("Pool")) {
        int mb = k_poolMb[std::max(0, std::min(2, s.i("Pool")))];   // a saved 320 MB (3) is sent as 256 now
        // 0.7.1 (Shagg 30 Nov 09:42): Standard is 196 MB in all four games (Gears 3 / Judgment were 200), always sent;
        // Gears 2 sends the player's choice again (0 = the game's own 140 MB)
        if (mb < 0) mb = 196;
        if (mb >= 0) {
            static const char* const sw[kGameCount] = { "--gow2_patch_texture_pool_mb=", "--gow3_texture_pool_mb=", "--gowj_texture_pool_mb=",
                                                        "--gow1_texture_pool_mb=" };
            a.push_back(sw[gi] + std::to_string(mb));
        }
    }
    // 0.6.4 (GitHub #341): the host texture cache; Auto = the renderer's 512 MB (0.7.3: 1 GB on 4 GB+ cards), 2 GB with a texture pack on. Sent only
    // when it is not 512 (the renderer's default)
    if (avail("TexCache")) {
        static const int k_cacheMb[5] = { 0, 512, 1024, 2048, 4096 };
        int mb = k_cacheMb[std::max(0, std::min(4, s.i("TexCache")))];
        // review r1937: 2 GB only on cards with 6 GB or more (or unknown size: 1 GB) - Vulkan stops on a failed texture
        // allocation, D3D12 slows down
        // 0.7.3 (Discord RTX 3050 log: stutter from evictions out of the 512 MB cache): Auto without a pack is 1 GB on
        // cards with 4 GB or more (reported sizes run a little under: 3800)
        if (!mb) mb = !env.texture_pack_mods.empty() && cap_exe(env, "gow2_texture_pack_dirs") ? (env.vram_mb >= 5800 ? 2048 : 1024)
                      : env.vram_mb >= 3800 ? 1024 : 512;
        if (mb != 512) a.push_back("--gow2_renderer_texture_cache_mb=" + std::to_string(mb));
    }
    // PS1 866-867: Gears 3 / Judgment trilinear and fast mip fade (on by default there, so always sent)
    if (isG3) { a.push_back("--gow3_trilinear=" + fmt_bool(s.b("Trilinear"))); a.push_back("--gow3_fast_mip_fade=" + fmt_bool(s.b("MipFade"))); }
    // 0.3.0 (GitHub #54, soldiermxdeath: Monroe Commons' loading screen ends at 30 fps, not at 60): loading screens at 30
    if (isGJ) a.push_back("--gowj_loading_fps=30");
    // GitHub #105 (0.4.8): Judgment's post chain has Gears 3's half-size 640-pitch targets and a quarter-size 320-pitch
    // set (colour, 16-bit and its depth); both stay 1x under the renderer's default 1120 threshold otherwise
    if (isGJ && scale > 1 && sharpDof() &&   // (0.7.0 review: not twice with a true upscale)
        std::none_of(a.begin(), a.end(), [](const std::string& x) { return x.rfind("--gow2_renderer_resolution_scale_pitches=", 0) == 0; }))
        a.push_back("--gow2_renderer_resolution_scale_pitches=640,320");
    if (isGJ) { a.push_back("--gowj_trilinear=" + fmt_bool(s.b("Trilinear"))); a.push_back("--gowj_fast_mip_fade=" + fmt_bool(s.b("MipFade"))); }
    if (isG1) {   // only when gow1.exe has the switch (can(): trilinear; Gears 1 has no fast mip fade - its dead line went in 0.7.0)
        if (avail("Trilinear")) a.push_back("--gow1_trilinear=" + fmt_bool(s.b("Trilinear")));
    }
    // PS1 869-871: cheats, mutators (level select removed, Shagg 31 Oct)
    if (on("Cheats")) a.push_back(g == Game::Gears2 ? "--gow2_cheats=true" : g == Game::Judgment ? "--gowj_cheats=true" :
                                  g == Game::Gears1 ? "--gow1_cheats=true" : "--gow3_cheats=true");   // #264: Gears 2, Judgment, Gears 1 too
    if (on("Mutators")) a.push_back("--gow3_unlock_mutators=true");
    // GitHub #342: the cheats that are simply on (console.cpp --ue3_cheat_*, every game)
    if (on("CheatGod")) a.push_back("--ue3_cheat_god=true");
    if (on("CheatWeapons")) a.push_back("--ue3_cheat_weapons=true");
    if (avail("CheatSpeed") && s.i("CheatSpeed") > 0) {
        static const char* const k_speed[4] = { "1", "0.75", "0.5", "0.25" };
        a.push_back(std::string("--ue3_cheat_speed=") + k_speed[std::max(0, std::min(3, s.i("CheatSpeed")))]);
    }
    if (on("CheatHud")) a.push_back("--ue3_cheat_hide_hud=true");
    if (kOfferFirstPerson && on("FirstPerson")) a.push_back(g == Game::Gears2 ? "--gow2_first_person=true" : g == Game::Judgment ? "--gowj_first_person=true" :
                                       "--gow3_first_person=true");
    // GitHub #377: can this start replace binding text (as mouseLook's condition), and which sticks' sliders are on
    const bool dzBind = (!isG1 || cap_exe(env, "gow1_ini_edits")) && !(g == Game::Gears2 && !useUpdate && !env.g2_disc_ini_edits);
    const bool dzLeft = s.i("DeadZoneL") > 0 && !s.b("Mnk"), dzRight = s.i("DeadZoneR") > 0;
    // PS1 873-898: the game's own engine settings through --ue3_ini_edits
    {
        const std::string ei = k_engineIni[gi];
        std::vector<std::string> ini;
        // 0.6.0: Gears 1's network ticks are capped for a 30 fps console (NetServerMaxTickRate=30,
        // LanServerMaxTickRate=35, small client rates, bDynamicNetSpeed). At 90+ fps a System Link client froze at
        // "Match begins in 1 seconds" and nobody respawned; these values made 120 fps and unlimited work. Sent whenever
        // the game can play with others here (System Link or the COGBox online server).
        const bool netPlay = on("SystemLink") || (!env.online_server.empty() && cap_rt(env, "net_master_server"));
        if (isG1 && netPlay && cap_exe(env, "gow1_ini_edits"))
            for (const char* e : { "IpDrv.TcpNetDriver|NetServerMaxTickRate=120", "IpDrv.TcpNetDriver|LanServerMaxTickRate=120",
                                   "IpDrv.TcpNetDriver|MaxClientRate=30000", "IpDrv.TcpNetDriver|MaxInternetClientRate=30000",
                                   "Engine.Player|ConfiguredLanSpeed=30000", "Engine.Player|ConfiguredInternetSpeed=30000",
                                   "Engine.PlayerController|bDynamicNetSpeed=False" })
                ini.push_back(ei + "|" + e);
        // Gears 2, 3 and Judgment ship Xbox Live 2008-era limits: 7000 B/s per player each way (MaxInternetClientRate and
        // the client's own ConfiguredInternetSpeed; the lower one wins) and a 45 Hz host. A traced Gears 3 1v1 stayed
        // under ~6300 B/s with those and spent ~40% of the round above it once raised, in both directions; both players
        // found it smoother. Busy seconds used ~5.5 KB/s and peaked near 18 KB/s, so 100000 is headroom, not usage
        // (a full lobby's host sends at most ~7 Mbit/s).
        if (!isG1 && netPlay)
            for (const char* e : { "IpDrv.TcpNetDriver|NetServerMaxTickRate=60", "IpDrv.TcpNetDriver|LanServerMaxTickRate=60",
                                   "IpDrv.TcpNetDriver|MaxClientRate=100000", "IpDrv.TcpNetDriver|MaxInternetClientRate=100000",
                                   "Engine.Player|ConfiguredLanSpeed=100000", "Engine.Player|ConfiguredInternetSpeed=100000" })
                ini.push_back(ei + "|" + e);
        if (isG1) {   // GitHub #179: no [SystemSettings] in Gears 1 - Canary's patches as switches
            if (avail("MotionBlur") && !s.b("MotionBlur")) a.push_back("--gow1_no_motion_blur=true");
            if (avail("DoF") && !s.b("DoF")) a.push_back("--gow1_no_gaussian_blur=true");
        } else {
            if (avail("MotionBlur") && !s.b("MotionBlur")) ini.push_back(ei + "|SystemSettings|MotionBlur=False");
            if (avail("DoF") && !s.b("DoF")) ini.push_back(ei + "|SystemSettings|DepthOfField=False");
            if (avail("Bloom") && !s.b("Bloom")) ini.push_back(ei + "|SystemSettings|Bloom=False");
        }
        if (avail("FilmGrain") && !s.b("FilmGrain")) a.push_back("--gowj_no_film_grain=true");
        // GitHub #525: depth of field on (grading and bloom kept), its blur limits zeroed in the game's DOF shader values
        if (avail("DoF") && s.i("DoF") == 3 && dof_choice_available(g, 3, env).ok)
            a.push_back(g == Game::Gears1 ? "--gow1_dof_no_blur=true" : g == Game::Gears2 ? "--gow2_dof_no_blur=true"
                        : g == Game::Gears3 ? "--gow3_dof_no_blur=true" : "--gowj_dof_no_blur=true");
        // GitHub #102: lens flares are not a player setting. Flares are hidden behind walls only by the game's occlusion
        // queries, which only Real occlusion answers (also under Wine / Proton since perf072); without them every flare shows
        // through the scenery, so they are off for that launch. Gears 1's engine has no lens-flare switch.
        if (!isG1) {
            const bool occlusion = realOcclusion;   // to-do 23: the fixed per-game value above
            if (!occlusion) {
                ini.push_back(ei + "|SystemSettings|LensFlares=False");
                notes.push_back("launcher: lens flares off for this launch - no Real occlusion (DirectX 12) to hide them behind walls (GitHub #102)");
            }
        }
        // Notes/80; notes/81: Judgment's own AO goes whenever ours is on - ours is added, not swapped in
        if (avail("AO") && g != Game::Gears1 && s.i("AO") == 0)  // Gears 1 has none
            ini.push_back(ei + "|SystemSettings|AmbientOcclusion=False");
        if (avail("Fov") && s.i("Fov") != 100) {
            std::string k = fmt_double(static_cast<double>(s.i("Fov")) / 100);
            ini.push_back(std::string(isG1 ? "WarCamera.ini" : "GearCamera.ini") + "|*|FOVAngle*=" + k);
            if (g == Game::Gears2) ini.push_back("GearPawn.ini|*|DefaultFOV*=" + k);
        }
        if (on("SkipLogos")) {   // PS1 882-887: only the logo films; Judgment has its own switch
            if (g == Game::Gears2) { ini.push_back(ei + "|FullScreenMovie|-StartupMovies=EpicLogo"); ini.push_back(ei + "|FullScreenMovie|-StartupMovies=MGSLogo"); }
            else if (isG3) ini.push_back(ei + "|FullScreenMovie|-StartupMovies=Open_Logos");
            else if (isG1) a.push_back("--gow1_skip_logos=true");
            else a.push_back("--gowj_skip_logos=true");
        }
        if (g == Game::Gears2 && on("UiAnimSpeed"))   // the menus' animations 8x faster
            ini.push_back("Xe-GearUI.ini|Engine.UIScreenObject|AnimationDebugMultiplier=8.0");
        // 0.6.4 Shadow detail: the engine's own minimum and fade-in sizes for per-object shadows and pre-shadows, scaled
        // (the games' values: Gears 2 64 / 128; Gears 3 and Judgment 64 / 128 and pre-shadows 8 / 16). Missing keys are
        // left alone (a scale only changes a key the game has).
        // Job b2397d (same route, Off vs on, draws per frame): Gears 2 -14%, Gears 3 -6% (Canary's patch alone -4%),
        // Judgment -27% - the games' own key, 'True' -> 'False' in every Coalesced file. Gears 3 also gets the patch.
        if (isG1 && avail("G1Shadows") && s.i("G1Shadows") == 1)   // 0.7.3: Gears 1's own shadow switch (untested)
            ini.push_back(ei + "|Engine.Engine|AllowShadowVolumes=False");
        if (!isG1 && avail("DynamicShadows") && !s.b("DynamicShadows")) {
            ini.push_back(ei + "|SystemSettings|DynamicShadows=False");
            if (isG3 && cap_exe(env, "gow3_patch_no_dynamic_shadows")) a.push_back("--gow3_patch_no_dynamic_shadows=true");
        }
        const int sd = std::max(0, std::min(3, s.i("ShadowDetail")));
        if (avail("ShadowDetail") && sd > 0) {
            const char* f = sd == 1 ? "2" : "3";
            for (const char* k : { "MinShadowResolution", "ShadowFadeResolution", "MinPreShadowResolution", "PreShadowFadeResolution" })
                ini.push_back(ei + "|SystemSettings|" + k + "*=" + f);
            if (sd >= 2) ini.push_back(ei + "|SystemSettings|ShadowTexelsPerPixel*=0.75");
            if (sd == 3) {   // 0.7.0 Performance+: Smart Shadow Cuts (each switch only for an exe that has it)
                if (g == Game::Gears2) {
                    if (cap_exe(env, "gow2_shadow_cap")) a.push_back("--gow2_shadow_cap=12");
                    if (cap_exe(env, "gow2_shadow_value_cap")) a.push_back("--gow2_shadow_value_cap=400");
                } else if (isG3) {
                    if (cap_exe(env, "gow3_shadow_cap")) a.push_back("--gow3_shadow_cap=20");
                    // 0.7.0 review: the cache-skip hook ran for the first time with 2762537f and is untested - not sent
                    // until a Gears 3 run has checked it (--gow3_shadow_cache_skip stays as a switch)
                } else if (cap_exe(env, "gowj_shadow_cap")) a.push_back("--gowj_shadow_cap=20");
            }
        }
        int dd = std::max(0, std::min(2, s.i("DrawDist")));
        if (avail("DrawDist") && dd > 0) ini.push_back(ei + "|SystemSettings|MaxDrawDistanceScale=" + k_drawScale[dd]);
        if (avail("MeshLod") && s.i("MeshLod") > 0)   // GitHub #113, 0.7.0: one step only (a saved Highest = one step)
            ini.push_back(ei + "|SystemSettings|SkeletalMeshLODBias=-1");
        int sh = std::max(0, std::min(2, s.i("Shake")));
        if (avail("Shake") && sh > 0) {   // PS1 889-896
            std::string v = k_shakeValue[sh];
            if (g == Game::Gears2) ini.push_back("GearCamera.ini|GearGame.GearCamMod_CameraBone|RoadieRunShakyCamDampeningFactor" + v);
            else if (isG1) ini.push_back("WarCamera.ini|WarfareGame.WarCamMod_CameraBone|RoadieRunShakyCamDampeningFactor" + v);
            else if (isG3) { for (const char* pf : { "GearPawn.ini", "GearPawnMP.ini" }) ini.push_back(std::string(pf) + "|GearGame.GearPawn|RoadieRunShakyCamDampeningFactor" + v); }
            else { for (const char* pf : { "GearPawn.ini", "GearPawnMP.ini", "GearPawnFFA.ini" }) ini.push_back(std::string(pf) + "|GearGame.GearPawn|RoadieRunShakyCamDampeningFactor" + v); }
        }
        const int sw = std::max(0, std::min(2, s.i("ShakeWalk")));
        if (avail("ShakeWalk") && sw > 0) {   // GitHub #474: the camera bone's own section in every game (Gears 1: WarCamera.ini)
            const std::string sec = isG1 ? "WarCamera.ini|WarfareGame.WarCamMod_CameraBone|" : "GearCamera.ini|GearGame.GearCamMod_CameraBone|";
            ini.push_back(sec + "bOXMShakyCamDampening=true");
            ini.push_back(sec + "OXMShakyCamDampeningFactor" + k_shakeValue[sw]);
            ini.push_back(sec + "InCombatAlphaBonus" + k_shakeValue[sw]);   // the extra in combat (also on roadie run)
        }
        const int db = std::max(0, std::min(2, s.i("DeadBodies")));
        if (avail("DeadBodies") && db > 0) {   // GitHub #306: the corpse count cap (a config property in every game)
            const std::string n = std::to_string(g == Game::Gears2 ? k_bodyCapG2[db] : k_bodyCap[db]);
            if (isG1) {   // one flat Coalesced.ini: wherever the key already is, and WarPawn.ini's section if that file is there
                ini.push_back(".ini|*|MaxAllowedDeadRagDollPawns=" + n);
                ini.push_back("WarPawn.ini|WarfareGame.WarPawn|MaxAllowedDeadRagDollPawns=" + n);
            } else if (g == Game::Gears2 || isG3) {
                for (const char* pf : { "GearPawn.ini", "GearPawnMP.ini" }) ini.push_back(std::string(pf) + "|GearGame.GearPawn|MaxAllowedDeadRagDollPawns=" + n);
            } else {
                for (const char* pf : { "GearPawn.ini", "GearPawnMP.ini", "GearPawnFFA.ini" }) ini.push_back(std::string(pf) + "|GearGame.GearPawn|MaxAllowedDeadRagDollPawns=" + n);
            }
        }
        if (g == Game::Gears2 && on("Trilinear")) ini.push_back(ei + "|SystemSettings|~=MipFilter=point>MipFilter=linear");   // PS1 897
        // 0.2.0 mouse look (GitHub #2): the mouse reaches the game as the right stick. The game's look binding has a dead
        // zone (Gears 2 30 %, Judgment 20 %) that swallows small mouse movements, and its Speed caps the turn rate at a
        // full stick. With keyboard and mouse on, the binding gets no dead zone and k_lookBoost x the speed; the mouse is
        // scaled down by the same factor (same feel, 4x the ceiling) and a controller used alongside gets both undone by
        // the SDK (patch 38: pad_look_scale / pad_look_deadzone). Each game's own binding text, from its Coalesced_int.
        // GitHub #377 (was #95's radial choice): with a stick's slider at 1 or more, the game's own per-axis dead zone
        // leaves that stick's bindings, so the slider's round one (sent below) is the only one. Each game's own binding
        // text (job 2121b, 19 Nov, from its Coalesced; Speed unchanged). Camera: not with mouseLook, whose edits below
        // do it too; Gears 3's camera binding has none. Movement: not with keyboard and mouse on (the walk key's stick
        // values were tuned against the game's own dead zone).
        if ((isG3 || isGJ) && avail("LookAccel") && s.i("LookAccel") == 1)   // GitHub #543: no view acceleration
            ini.push_back("GearInput.ini|GearGame.GearPlayerInput|bViewAccelEnabled=FALSE");
        if ((isG3 || isGJ) && avail("AimFriction") && s.i("AimFriction") == 1)   // GitHub #543: no aim friction
            for (const char* wf : { "GearWeapon.ini", "GearWeaponMP.ini", "GearWeaponFFA.ini" })
                if (isGJ || std::string(wf) != "GearWeaponFFA.ini")   // (review) the FFA ini exists only in Judgment
                    ini.push_back(std::string(wf) + "|GearGame.GearWeapon|FrictionMultiplierRange=(X=1.f,Y=1.f)");
        if (dzBind) {
            const std::string fi = std::string(isG1 ? "WarInput.ini" : "GearInput.ini") + "|Engine.PlayerInput|~=";
            auto zero = [&](const char* axis, const char* speed, const char* dz) {
                ini.push_back(fi + "Axis " + axis + " Speed=" + speed + " DeadZone=" + dz + ">Axis " + axis + " Speed=" + speed + " DeadZone=0.0");
            };
            if (dzRight && !mouseLook) {
                if (g == Game::Gears2) { zero("aTurn", "1.0", "0.3"); zero("aLookup", "0.75", "0.3"); zero("aLookup", "-0.75", "0.3"); }
                else if (isG1) { zero("aTurn", "1.0", "0.2"); zero("aLookup", "0.8", "0.2"); zero("aTurn", "1.0", "0.3"); zero("aLookup", "0.75", "0.3"); }
                else if (isGJ) { zero("aTurn", "1.0", "0.2"); zero("aLookup", "1.0", "0.2"); zero("aLookup", "-1.0", "0.2"); }
            }
            if (dzLeft) { zero("aBaseY", "1.0", "0.3"); zero("aBaseY", "-1.0", "0.3"); zero("aStrafe", "1.0", "0.3"); }
        }
        if (mouseLook) {
            const std::string fi = "GearInput.ini|Engine.PlayerInput|~=";
            if (g == Game::Gears2) {
                ini.push_back(fi + "Axis aTurn Speed=1.0 DeadZone=0.3>Axis aTurn Speed=4.0 DeadZone=0.0");
                ini.push_back(fi + "Axis aLookup Speed=0.75 DeadZone=0.3>Axis aLookup Speed=3.0 DeadZone=0.0");
                ini.push_back(fi + "Axis aLookup Speed=-0.75 DeadZone=0.3>Axis aLookup Speed=-3.0 DeadZone=0.0");
            } else if (isG1) {   // WarInput.ini / Xe-WarInput.ini: two sets (0.2 and 0.3 dead zones)
                ini.push_back("WarInput.ini|Engine.PlayerInput|~=Axis aTurn Speed=1.0 DeadZone=0.2>Axis aTurn Speed=4.0 DeadZone=0.0");
                ini.push_back("WarInput.ini|Engine.PlayerInput|~=Axis aLookup Speed=0.8 DeadZone=0.2>Axis aLookup Speed=3.2 DeadZone=0.0");
                ini.push_back("WarInput.ini|Engine.PlayerInput|~=Axis aTurn Speed=1.0 DeadZone=0.3>Axis aTurn Speed=4.0 DeadZone=0.0");
                ini.push_back("WarInput.ini|Engine.PlayerInput|~=Axis aLookup Speed=0.75 DeadZone=0.3>Axis aLookup Speed=3.0 DeadZone=0.0");
            } else if (isG3) {
                ini.push_back(fi + "Axis aTurn Speed=1.0 DeadZone=0.0>Axis aTurn Speed=4.0 DeadZone=0.0");
                ini.push_back(fi + "Axis aLookup Speed=1.0 DeadZone=0.0>Axis aLookup Speed=4.0 DeadZone=0.0");
                ini.push_back(fi + "Axis aLookup Speed=-0.75 DeadZone=0.3>Axis aLookup Speed=-3.0 DeadZone=0.0");
            } else {
                ini.push_back(fi + "Axis aTurn Speed=1.0 DeadZone=0.2>Axis aTurn Speed=4.0 DeadZone=0.0");
                ini.push_back(fi + "Axis aLookup Speed=1.0 DeadZone=0.2>Axis aLookup Speed=4.0 DeadZone=0.0");
                ini.push_back(fi + "Axis aLookup Speed=-1.0 DeadZone=0.2>Axis aLookup Speed=-4.0 DeadZone=0.0");
            }
        }
        // GitHub #118: with native mouse look the turn speed changed with the frame rate (an RTSS cap changed in game
        // turned faster or slower; one set before start-up did not). UE3's PlayerInput.SmoothMouse scales each frame's
        // aMouseX/Y by DeltaTime / (MouseSamplingTotal / MouseSamples) - the average frame time since start-up - so a
        // frame rate different from the history's average turns by the ratio. Mouse smoothing off (as the PC games
        // allow in their Input.ini, and as Judgment's own KBM work did) passes the counts through unscaled.
        if (nativeMouse && (!isG1 || cap_exe(env, "gow1_ini_edits"))) {
            const std::string pi = isG1 ? "WarInput.ini" : "GearInput.ini";
            ini.push_back(pi + "|*|bEnableMouseSmoothing=FALSE");                 // wherever the game's own ini sets it
            ini.push_back(pi + "|Engine.PlayerInput|bEnableMouseSmoothing=FALSE");  // and added when it does not
        }
        if (!ini.empty()) {
            std::string j;
            for (size_t i = 0; i < ini.size(); ++i) j += (i ? ";" : "") + ini[i];
            a.push_back("--ue3_ini_edits=" + q(j));
        }
    }
    // PS1 899: ultrawide
    // GitHub #60: the picture widens to the monitor's own shape (21:9, 32:9...), not a fixed 21:9, when the build can
    if (on("Ultrawide")) {
        const char *k = isG3 ? "gow3_aspect" : isGJ ? "gowj_aspect" : isG1 ? "gow1_aspect" : "gow2_aspect";
        // 0.6.6 (review #24): "auto" in the game measures the main monitor (the window doesn't exist yet); the launcher
        // knows the monitor chosen in Display > Monitor, so its own shape is passed ("3440:1440"). auto when unknown.
        const std::string shape = env.monitor_w > 0 && env.monitor_h > 0
                                      ? std::to_string(env.monitor_w) + ":" + std::to_string(env.monitor_h) : std::string("auto");
        if (cap_exe(env, k)) a.push_back(std::string("--") + k + "=" + shape);
    }
    if (on("Ultrawide")) a.push_back(isG3 ? "--gow3_ultrawide=true" : isGJ ? "--gowj_ultrawide=true" : isG1 ? "--gow1_ultrawide=true" : "--gow2_ultrawide=true");
    // 0.4.9: 4:3 (SDK patch 70). Gears 2 / 3 / Judgment make a 4:3 back buffer (720 x w / h wide) only for a mode that is
    // not widescreen and at most 720 lines, so the runtime reports a 960x720 4:3 mode; the presenter fits it to the screen.
    if (avail("AspectRatio") && !on("Ultrawide")) {
        const int ar = s.i("AspectRatio");
        // Review: while 4:3 is untested, Auto means 16:9 - 4:3 only on an explicit choice. When it is trusted, Auto can
        // pick it from the monitor: kAuto43 = true, a landscape screen (w >= h) of at most 1.4:1 (4:3 / 5:4); a portrait
        // screen never counts. env.monitor_w / monitor_h are kept for that.
        constexpr bool kAuto43 = false;
        const bool screen43 = kAuto43 && env.monitor_w > 0 && env.monitor_h > 0 && env.monitor_w >= env.monitor_h &&
                              env.monitor_w * 10 <= env.monitor_h * 14;   // landscape, <= 1.4:1
        // 0.6.5: 16:10 = a landscape screen between 1.55:1 and 1.65:1 (1280x800, 1440x900, 1680x1050, 1920x1200, 2560x1600)
        const bool screen1610 = env.monitor_w > 0 && env.monitor_h > 0 && env.monitor_w * 100 >= env.monitor_h * 155 &&
                                env.monitor_w * 100 <= env.monitor_h * 165;
        if (ar == 2 || (ar == 0 && screen43)) {
            a.push_back("--video_mode_width=960");
            a.push_back("--video_mode_height=720");
            a.push_back("--video_mode_widescreen=false");
            if (ar == 0) notes.push_back("launcher: Aspect ratio Auto: " + std::to_string(env.monitor_w) + "x" + std::to_string(env.monitor_h) + " screen -> 4:3");
        } else if (ar == 3 || (ar == 0 && screen1610)) {
            a.push_back("--video_mode_width=1152");
            a.push_back("--video_mode_height=720");
            a.push_back("--video_mode_widescreen=false");
            if (ar == 0) notes.push_back("launcher: Aspect ratio Auto: " + std::to_string(env.monitor_w) + "x" + std::to_string(env.monitor_h) + " screen -> 16:10");
        }
        if (isG1 && (ar == 2 || ar == 3 || (ar == 0 && (screen43 || screen1610)))) a.push_back("--gow1_no_aspect_lock=true");
    }
    // PS1 900: HDR
    if (s.b("HDR")) {
        a.push_back("--present_hdr=true");
        // Judgment and Gears 1's native scene paths are opt-in; HDR output alone uses legacy expansion.
        if (isGJ || isG1) {
            const std::string native = isGJ ? "gowj_hdr_native" : "gow1_hdr_native";
            if (cap_exe(env, native)) {
                a.push_back("--" + native + "=true");
                if (cap_exe(env, "gow2_hdr_ui_automatic")) a.push_back("--gow2_hdr_ui_automatic=true");
            } else {
                notes.push_back(std::string("launcher: ") + (isGJ ? "Judgment" : "Gears 1") +
                                " native HDR needs a game build with " + native + " support - legacy HDR output instead");
            }
        }
        a.push_back("--gow2_hdr_paper_white=" + std::to_string(s.i("PaperWhite")));
        a.push_back("--gow2_hdr_peak=" + std::to_string(s.i("Peak")));
        if ((g == Game::Gears2 || g == Game::Gears3) && cap_exe(env, "gow2_hdr_highlights") && s.i("HdrHighlights") != 2) {
            static const char* const k_strength[] = { "0", "0.5", "1", "1.5" };
            a.push_back(std::string("--gow2_hdr_highlights=") + k_strength[std::max(0, std::min(3, s.i("HdrHighlights")))]);
        }
    }
    if (s.b("HDR") && g == Game::Gears3 && cap_exe(env, "gow3_hdr_compressed_lut"))
        a.push_back(std::string("--gow3_hdr_compressed_lut=") + (s.b("HdrCompressedLut") ? "true" : "false"));
    // PS1 901-902: fullscreen / window size
    // job 523: under Wine / Proton the compositor (gamescope on a Steam Deck) owns the screen - no exclusive fullscreen
    if (s.i("Fullscreen") >= 1) { a.push_back("--fullscreen=true"); if (s.i("Fullscreen") == 2 && !env.wine) a.push_back("--fullscreen_exclusive=true"); }
    else {
        a.push_back("--fullscreen=false");   // GitHub #81/#67: the ports default to full screen; windowed must say so
        int w = std::max(0, std::min(6, s.i("WindowSize")));
        if (w > 0) { a.push_back("--window_width=" + std::to_string(k_winSizes[w][0])); a.push_back("--window_height=" + std::to_string(k_winSizes[w][1])); }
    }
    // PS1 904-908: stick dead zone, vibration
    {
        const int l = std::max(0, std::min(50, s.i("DeadZoneL"))), r = std::max(0, std::min(50, s.i("DeadZoneR")));
        if (l > 0) a.push_back("--left_stick_deadzone_percentage=" + fmt_double(l / 100.0));
        if (r > 0) a.push_back("--right_stick_deadzone_percentage=" + fmt_double(r / 100.0));
    }
    if (!env.other_achievements.empty() && cap_rt(env, "xam_other_title_achievements"))   // GitHub #439 (patch 127)
        a.push_back("--xam_other_title_achievements=" + env.other_achievements);
    if (!env.other_content.empty() && cap_rt(env, "xam_other_title_content"))   // GitHub #548 (patch 154): Gears 3 sees Gears 2's gold weapon DLC
        a.push_back("--xam_other_title_content=" + env.other_content);
    if (!s.b("Vibration")) a.push_back("--vibration=false");
    if (on("AdaptiveTriggers")) a.push_back("--pad_adaptive_triggers=true");   // GitHub #245 (greyed: never sent)
    if (on("TriggerRumble")) a.push_back("--pad_trigger_rumble=true");         // 0.6.3, GitHub #245 (greyed: never sent)
    // GitHub #97 (SDK patch 55): controller layout (#95's radial dead zone is the right stick's slider now, #377)
    if (avail("PadLayout")) {
        const int l = std::max(0, std::min(4, s.i("PadLayout")));
        const std::string clean = pad_remap_clean(l < 4 ? std::string(pad_layout_preset(l)) : env.pad_remap);   // 0.6.3: shared
        if (!clean.empty()) a.push_back("--pad_remap=" + clean);
        else if (l == 0 && g == Game::Judgment && on("ClassicButtons"))   // Original Gears buttons (above)
            a.push_back("--pad_remap=up=lb,lb=down,y=up,down=y");
    }
    // PS1 911-925 (patches 0133 / 0135 / 0136 / 0152): lower input lag; Reflex / Anti-Lag 2 by the main card's maker
    if (avail("LowLag")) {
        const std::string gpu = gpu_main(env);
        if (s.b("LowLag")) {
            a.push_back("--gow2_renderer_frames_in_flight=1");
            const bool dx = s.i("Api") == 0 && !env.wine;   // job 521: Reflex / Anti-Lag 2 are DirectX 12 here; job 523: not under Wine
            if (dx && icase_search(gpu, "NVIDIA|GeForce|Quadro") && cap_exe(env, "gow2_reflex")) a.push_back("--gow2_reflex=true");
            if (dx && icase_search(gpu, "AMD|Radeon") && cap_exe(env, "gow2_antilag2")) a.push_back("--gow2_antilag2=true");
        } else {
            if (cap_exe(env, "gow2_renderer_frames_in_flight")) a.push_back("--gow2_renderer_frames_in_flight=2");
            if (cap_rt(env, "d3d12_max_frame_latency")) a.push_back("--d3d12_max_frame_latency=0");
        }
    }
    // PS1 926-928: mute, monitor, players
    if (on("Mute")) a.push_back(std::string("--") + k_procNames[gi] + "_mute_unfocused=true");
    // GitHub #425 (SDK patch 126): the Audio tab - only what differs from the runtime's default (system default device,
    // Automatic, night mode off), and only to a runtime that has the switch. A chosen device is sent even when the
    // launcher doesn't see it now (review: it may be plugged in by the time the game starts, and the runtime falls back
    // to the default device itself when it isn't there); only the AUDIO tab says it is missing.
    if (avail("AudioDevice")) {
        const Option* ao = find_option(g, "AudioDevice");
        const std::string dev = ao ? sanitize_text(*ao, s.str("AudioDevice")) : std::string();
        if (!dev.empty()) a.push_back("--audio_output_device=" + q(dev));
    }
    if (avail("AudioChannels")) {
        static const int k_channels[5] = { 0, 1, 2, 6, 8 };   // Automatic, Mono, Stereo, 5.1, 7.1
        const int c = std::max(0, std::min(4, s.i("AudioChannels")));
        if (c > 0) a.push_back("--audio_channels=" + std::to_string(k_channels[c]));
    }
    if (on("NightMode")) a.push_back("--audio_night_mode=true");
    // Shagg 23 Nov: the game's own sliders (0 = the game's own value: nothing sent)
    for (int k = 0; k < 3; ++k)
        if (avail(k_audioMenuIds[k]) && s.i(k_audioMenuIds[k]) > 0)
            a.push_back(std::string("--") + k_procNames[gi] + "_audio_" + k_audioMenuKeys[k] + "=" +
                        std::to_string(s.i(k_audioMenuIds[k]) - 1));
    {   // 0.2.0 (#4, Shagg 12:55: every language the US and European releases use): the console's language AND country.
        // UE3 picks the game's language files from both - Spain vs Latin American Spanish by country, and the languages
        // the Xbox had no system language for (Czech, Hungarian, Danish, Finnish) from English + that country.
        // Xbox language IDs: 1 en, 2 ja, 3 de, 4 fr, 5 es, 6 it, 7 ko, 8 zh-Hant, 9 pt, 11 pl, 12 ru, 13 sv, 15 nb, 16 nl,
        // 17 zh-Hans. Country IDs (the SDK's user_country table): 13 BR, 20 CN, 23 CZ, 24 DE, 25 DK, 31 ES, 32 FI, 34 FR,
        // 35 GB, 42 HU, 50 IT, 53 JP, 56 KR, 71 MX, 74 NL, 75 NO, 82 PL, 88 RU, 90 SE, 101 TW, 103 US.
        static const int lang[22] = { 0, 1, 1, 4, 3, 6, 5, 5, 9, 11, 12, 1, 1, 16, 1, 1, 15, 13, 2, 7, 8, 10 };   // job 666: Chinese = 10 (job 664)
        static const int country[22] = { 0, 103, 35, 34, 24, 50, 31, 71, 13, 82, 88, 23, 42, 74, 25, 32, 75, 90, 53, 56, 101, 20 };
        const int l = std::max(0, std::min(21, s.i("Lang")));
        const Option* lo = find_option(g, "Lang");
        const bool missing = l < static_cast<int>(env.lang_missing.size()) && env.lang_missing[l];   // GitHub #159
        if (l > 0 && avail("Lang") && lo && choice_available(*lo, g, l).ok && missing)
            notes.push_back("launcher: Game language " + lo->choices[l] + " is not on this copy of the game - the game's own default instead");
        if (l > 0 && avail("Lang") && lo && choice_available(*lo, g, l).ok && !missing) {
            a.push_back("--user_language=" + std::to_string(lang[l]));
            a.push_back("--user_country=" + std::to_string(country[l]));
            // GitHub #76: Gears 1 plays Latin American Spanish only for a North American game region (SDK patch 47)
            if (isG1 && l == 7 && cap_rt(env, "user_game_region")) a.push_back("--user_game_region=255");
        }
    }
    if (avail("VoiceLang") && s.i("VoiceLang") > 0) {   // GitHub #87
        static const char* k_voice[10] = { "", "INT", "FRA", "DEU", "ITA", "ESN", "ESM", "POL", "RUS", "JPN" };
        const int v = std::max(0, std::min(9, s.i("VoiceLang")));
        if (v < static_cast<int>(env.voice_missing.size()) && env.voice_missing[v]) {   // GitHub #159
            const Option* vo = find_option(g, "VoiceLang");
            if (vo) notes.push_back("launcher: Voice language " + vo->choices[v] + " is not on this copy of the game - the game language's voices instead");
        } else {
            a.push_back(std::string("--ue3_voice_language=") + k_voice[v]);
        }
    }
    // 0.6.2 (GitHub #304): the graphics card chosen on the Graphics tab, by its name. Automatic (empty) sends nothing, and so
    // does a card that is not in this PC any more (the game then picks the card itself). The game matches part of the name,
    // case-insensitively; the whole name is sent. Every game (the renderer is shared).
    if (avail("GraphicsCard") && !env.native) {   // COGBox-linux: a Windows card name saved earlier is not passed on
        const Option* co = find_option(g, "GraphicsCard");
        const std::string card = co ? sanitize_text(*co, s.str("GraphicsCard")) : std::string();
        if (!card.empty()) {
            if (!graphics_card_present(env, card)) {
                notes.push_back("launcher: Graphics card " + card + " is not in this PC (or not found) - the game picks its card itself");
            } else {
                a.push_back("--gow2_graphics_card=" + q(card));
                // the game takes the first card whose name CONTAINS this text: a card whose name is part of another card's
                // name ("RTX 3080" and "RTX 3080 Ti") may not be the one it takes
                std::string lc = card;
                for (char& c : lc) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                for (const std::string& n : env.graphics_cards) {
                    std::string ln = n;
                    for (char& c : ln) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    if (ln != lc && ln.find(lc) != std::string::npos)
                        notes.push_back("launcher: Graphics card " + card + " is part of the name of " + n + " - the game may take that one");
                }
            }
        }
    }
    if (s.i("Monitor") > 0) a.push_back("--monitor=" + std::to_string(s.i("Monitor")));
    // Gears 3 Horde ribbon / attribute-modifier progress (Discord): the title keeps it in Live stats, which the SDK dropped.
    // SDK patch 123 keeps them in <user>\stats\<title>.txt (only when the runtime has the switch). All four games
    // (Shagg 23 Nov: every fix for all four; Judgment's stats reset on relaunch, GitHub #416, may be the same loss).
    if (cap_rt(env, "xam_stats_store")) a.push_back("--xam_stats_store=true");
    // GitHub #443: a saved count above what the game allows (Gears 1-3: two) is played as that many, with a note
    const int players = played_players(g, s, env);
    if (avail("Players") && s.i("Players") > players)
        notes.push_back("launcher: Players " + std::to_string(s.i("Players") + 1) + " - this game allows " +
                        std::to_string(players + 1) + " local players - started with " + std::to_string(players + 1));
    if (avail("Players") && players > 0) a.push_back("--local_players=" + std::to_string(players + 1));
    // 0.7.2 (#403): 3 or 4 players - the exe lifts the front end's two-player limit (played_players already capped
    // the count at what this exe allows)
    if (avail("Players") && players >= 2 && cap_exe(env, "ue3_four_local_players")) a.push_back("--ue3_four_local_players=true");
    if (avail("Players") && players > 0) {   // GitHub #420: the device of each player (the later pick of a device wins)
        const int count = players + 1;
        std::vector<std::string> chosen;
        for (int k = 1; k <= count && k <= 4; k++) {
            std::string key, name;
            const Option* po = find_option(g, "PlayerDevice" + std::to_string(k));
            cogbox::UnpackPlayerDevice(po ? sanitize_text(*po, s.str(po->id)) : std::string(), key, name);
            chosen.push_back(key);
        }
        const std::string arg = cogbox::PlayerDevicesArg(cogbox::ResolvePlayerDevices(chosen, count));
        if (!arg.empty()) a.push_back(arg.substr(0, arg.find('=') + 1) + q(arg.substr(arg.find('=') + 1)));
    }
    // Side by side for 2 players, all four games: a load-time script patch in each exe, so the layout stays for the whole session
    // (GitHub #136, #237, #269, #420). avail() holds the cap_exe check; no console command is needed any more.
    if (avail("SplitLayout") && s.i("SplitLayout") == 1)
        a.push_back(std::string("--") + k_procNames[gi] + "_split_vertical=true");
    // Pause over the whole window: always with 2 or more players, in every layout (Gears 1 needs nothing)
    if (!isG1 && players >= 1) {
        const std::string pf = std::string(k_procNames[gi]) + "_pause_fullscreen";
        if (cap_exe(env, pf)) a.push_back("--" + pf + "=true");
    }
    // One --ue3_exec(_each_level) for every console command (a second flag of the same name would replace the first).
    std::vector<std::string> exec;
    {   // GitHub #306: the corpse timers, as class defaults (Gears 3 / Judgment; Gears 1 only has the not-seen timer)
        const int db = std::max(0, std::min(2, s.i("DeadBodies")));
        if (avail("DeadBodies") && db > 0 && (isG3 || isGJ || isG1) && cap_exe(env, "ue3_exec")) {
            const std::string life = std::to_string(k_bodyLife[db]), unseen = std::to_string(k_bodyUnseen[db]);
            if (isG1) {   // the count cap again as a class default: Gears 1's ini file for it is not confirmed (review r14)
                exec.push_back("set WarPawn MaxAllowedDeadRagDollPawns " + std::to_string(k_bodyCap[db]));
                exec.push_back("set WarPawn DurationBeforeDestroyingDueToNotBeingSeen " + unseen);
            }
            else {
                exec.push_back("set GearPawn CorpseMaxLifeSpan " + life);
                exec.push_back("set GearPawn DurationBeforeDestroyingDueToNotBeingSeen " + unseen);
            }
        }
    }
    if (!exec.empty()) {
        std::string j;
        for (size_t i = 0; i < exec.size(); ++i) j += (i ? ";" : "") + exec[i];
        a.push_back((cap_exe(env, "ue3_exec_each_level") ? "--ue3_exec_each_level=" : "--ue3_exec=") + q(j));
    }
    if (on("SystemLink")) a.push_back("--net_system_link=true");
    // GitHub #229: the friends' addresses (sanitised: digits, dots and commas only - nothing that needs quoting)
    if (on("SystemLink") && avail("PeerIps")) {
        const Option* po = find_option(g, "PeerIps");
        std::string peers = po ? sanitize_text(*po, s.str("PeerIps")) : std::string();
        peers.erase(std::remove(peers.begin(), peers.end(), ' '), peers.end());
        if (!peers.empty()) a.push_back("--net_peer_ip=" + peers);
    }
    // GitHub #119: the gamertag the games show for player 1 (CogBox.ini [Profile] Gamertag=). Only with a runtime that
    // has SDK patch 54; it keeps 15 letters / digits / spaces. The profile's save folder is not renamed.
    // 0.4.0: the same rules as the runtime's Player1Gamertag - ASCII letters / digits and single spaces, trimmed, 15 max.
    auto clean_tag = [](const std::string& in) {
        std::string t;
        for (char c : in) {
            const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == ' ';
            if (ok && !(c == ' ' && (t.empty() || t.back() == ' '))) t += c;
            if (t.size() == 15) break;
        }
        while (!t.empty() && t.back() == ' ') t.pop_back();
        return t;
    };
    if (!env.gamertag.empty() && cap_rt(env, "user_gamertag")) {
        const std::string t = clean_tag(env.gamertag);
        if (!t.empty()) a.push_back("--user_gamertag=" + q(t));
    }   // 0.3.5: off = not sent (the runtime's default)
    // 0.4.9 split-screen: players 2-4's names ([Profile] Gamertag2..4), only for the players this play has and only with
    // a runtime that has SDK patch 71; empty = not sent (the runtime's "Player N")
    if (avail("Players") && players > 0 && cap_rt(env, "user_gamertag2"))
        for (int k = 0; k < players && k < 3; k++) {
            const std::string t = clean_tag(env.gamertags[k]);
            if (!t.empty()) a.push_back("--user_gamertag" + std::to_string(k + 2) + "=" + q(t));
        }
    // GitHub #121: only an exe whose layer 0 has the switch (an older one would refuse the unknown flag)
    if (s.b("HideNotes") && cap_exe(env, "gow2_hide_onscreen_notes")) a.push_back("--gow2_hide_onscreen_notes=true");
    // Achievements part 2: the popups (only an exe that has them; an older one would refuse the unknown options)
    if (cap_exe(env, "COGBox achievement popups")) {
        static const char* const styles[] = { "x360", "xbox", "ps5" };
        static const char* const colours[] = { "dark", "red", "green", "blue", "purple", "orange", "pink", "teal", "grey", "gold" };
        static const char* const positions[] = { "default", "top_left", "top_centre", "top_right", "bottom_left",
                                                 "bottom_centre", "bottom_right" };
        auto pick = [&](const char* id, const char* const* names, int count) {
            const int i = s.i(id);
            return names[i >= 0 && i < count ? i : 0];
        };
        a.push_back(std::string("--cogbox_ach_style=") + pick("AchievementStyle", styles, 3));
        a.push_back(std::string("--cogbox_ach_colour=") + pick("AchievementColour", colours, 10));
        a.push_back(std::string("--cogbox_ach_position=") + pick("AchievementPosition", positions, 7));
        a.push_back(std::string("--cogbox_ach_sound=") + (s.b("AchievementSound") ? "true" : "false"));
        a.push_back(std::string("--cogbox_ach_hide=") + (s.b("HideAchievementPopups") ? "true" : "false"));
    }
    if (s.b("ShowPing") && cap_exe(env, "cogbox_show_ping")) a.push_back("--cogbox_show_ping=true");   // SDK patch 93
    if (cap_exe(env, "cogbox_match_chat"))   // in-match chat
        a.push_back(std::string("--cogbox_match_chat=") + (s.b("MatchChat") ? "true" : "false"));
    if (cap_exe(env, "cogbox_match_chat_background"))
        a.push_back(std::string("--cogbox_match_chat_background=") + (s.i("MatchChatBackground") == 1 ? "none" : "dark"));
    // GitHub #516 (Shagg 22:06: the overlay should include the frame rate and everything in one bar): "Show render
    // details" turns our FPS bar on (top, or bottom if chosen) and adds the details to it; the game's own column (3) stays
    const bool details = s.b("FpsDetails") && cap_exe(env, "gow2_fps_bar_details");
    if (details) a.push_back("--gow2_fps_bar_details=true");
    if (details && s.i("FpsMode") != 1 && s.i("FpsMode") != 2) a.push_back("--gow2_fps_bar=top");
    // PS1 929: FPS counter
    switch (s.i("FpsMode")) {
    case 1: a.push_back("--gow2_fps_bar=top"); break;
    case 2: a.push_back("--gow2_fps_bar=bottom"); break;
    case 3:
        if (isGJ || isG1) { if (own_show_fps(env)) a.push_back(isGJ ? "--gowj_show_fps=true" : "--gow1_show_fps=true"); }   // 23 Nov: the engine's stat fps
        else a.push_back(isG3 ? "--gow3_patch_show_fps=true" : "--gow2_patch_show_fps=true");
        break;
    default: break;
    }
    // GitHub #249: manual prompt style (Automatic = the runtime's auto, nothing passed). GitHub #443: a controller-only
    // player's choice too - it was sent with Keyboard and mouse on only, so without it every style showed Xbox's.
    if (s.i("PromptStyle") > 0 && s.i("PromptStyle") <= 5 && cap_exe(env, "gow_button_prompts")) {
        // 0.6.8: Xbox One = "xbox" (drawn Xbox glyphs, starts the prompt monitor); Original = "original" (the game's own
        // prompts: the prompt monitor is never started)
        static const char* const k_prompt[6] = { "auto", "xbox", "playstation", "switch", "steamdeck", "original" };
        a.push_back(std::string("--gow_button_prompts=") + k_prompt[s.i("PromptStyle")]);
    }
    // PS1 930-937: keyboard and mouse with the Gears layout
    if (s.b("Mnk")) {
        // 0.2.0 mouse look: with the look binding boosted (above), the mouse is scaled down by the same factor and a
        // controller gets the game's own dead zone back (SDK patch 38)
        const double boost = mouseLook ? 4.0 : 1.0;
        a.insert(a.end(), { "--mnk_mode=true", "--mnk_mouse=true", "--mnk_sensitivity=" + fmt_double(s.f("Sens") * 2.0 / boost) });
        if (nativeMouse) a.insert(a.end(), { "--ue3_mouse_look=true", "--ue3_mouse_scale=" + fmt_double(s.f("Sens")) });
        // GitHub #420: split screen with keyboard + mouse and a pad - the keyboard / mouse is player 1, pads from player 2
        // (SDK patch 122; before, the first pad also drove player 1)
        if (avail("Players") && s.i("Players") > 0 && cap_rt(env, "mnk_own_player")) a.push_back("--mnk_own_player=true");
        // GitHub #52: keep the turn speed per count the same whatever Field of view (%) is (UE3 scales the mouse by the
        // FOV). Only the FOV % here: the ultrawide patch (gow3_aspect) widens the projection, not FOVAngle, so
        // PlayerInput's FOVScale does not see it - check that in the aspect code before adding its factor.
        // GitHub #52: Gears 3 - the mouse turns the same angle per count in every camera mode unless the player keeps the
        // game's slower aiming / zoom turn ("Mouse turn when aiming": Same as running around / Game's (slower))
        if (nativeMouse && (isG3 || g == Game::Gears2) && s.i("AimTurn") == 1 && cap_exe(env, "ue3_mouse_fov_constant")) a.push_back("--ue3_mouse_fov_constant=false");
        if (nativeMouse && s.i("AimSens") != 100 && cap_exe(env, "ue3_mouse_aim_scale"))
            a.push_back("--ue3_mouse_aim_scale=" + fmt_double(s.i("AimSens") / 100.0));
        if (nativeMouse && s.i("ZoomSens") != 100 && cap_exe(env, "ue3_mouse_zoom_scale"))
            a.push_back("--ue3_mouse_zoom_scale=" + fmt_double(s.i("ZoomSens") / 100.0));
        if (nativeMouse && on("MouseTurnCap")) a.push_back("--ue3_mouse_turn_cap=true");   // greyed without the exe's option
        // SDK patch 143: Judgment has two weapons and a Switch weapon button (Y), so every notch presses Y; the other
        // games step through the d-pad weapon slots (the runtime's default). Sent whenever the runtime has it, so the
        // box can be changed live.
        if (avail("WheelCycle")) {
            if (g == Game::Judgment) a.push_back("--mnk_wheel_weapon_slots=y");
            if (s.b("WheelCycle")) a.push_back("--mnk_wheel_weapon_cycle=true");
        }
        if (nativeMouse && avail("Fov") && s.i("Fov") != 100 && cap_exe(env, "ue3_mouse_fov_comp"))
            a.push_back("--ue3_mouse_fov_comp=" + fmt_double(100.0 / static_cast<double>(s.i("Fov"))));
        if (mouseLook) {
            a.push_back("--pad_look_scale=0.25");
            // GitHub #377: with the right slider on, that is the controller's whole camera dead zone
            a.push_back(std::string("--pad_look_deadzone=") + (dzRight ? "0" : g == Game::Gears2 ? "0.3" : isG3 ? "0" : "0.2"));
        }
        bool defaultKeys = true;
        for (const KeyAction &k : key_actions(g)) {   // 0.2.0: the Gears layout, or the player's own keys (Controls tab)
            auto it = env.keys.find(k.cvar);
            const std::string v = it != env.keys.end() && !it->second.empty() ? it->second : k.def;
            if (v != k.def) defaultKeys = false;
            if (std::string(k.cvar) == "keybind_walk") {   // GitHub #125: a runtime with SDK patch 60 only
                if (v != "None" && cap_rt(env, "keybind_walk")) {
                    a.push_back("--keybind_walk=" + v);
                    // 0.4.6 (Shagg 5 Nov, Gears 3): the runtime's 0.5 was a jog and 0.3 sat inside the game's stick dead
                    // zone (no movement); 0.4 walks ("works perfectly")
                    a.push_back("--mnk_walk_scale=0.4");
                    if (s.i("WalkMode") == 1) a.push_back("--mnk_walk_toggle=true");
                }
                continue;
            }
            a.push_back(std::string("--") + k.cvar + "=" + v);
        }
        // Job 629 (GitHub #41): keyboard button prompts - our key caps drawn over the game's controller-button sheet.
        // Job 661: drawn by the launcher at 4x for whatever keys are set (keycaps.cpp).
        // Gears 1 (GitHub #214): its button font and HUD sheets are in the runtime's prompt catalog now, so the game
        // switches them to PlayStation / Switch / Steam / key-cap art itself; the launcher's own 4x key caps (below) are
        // still Gears 2 / 3 / Judgment only (keycaps.cpp has no Gears 1 sheet).
        // GitHub #104 with PR #117's auto button prompts: keep the pad's prompts there too (no switch to key caps).
        // GitHub #249: manual prompt style - sent above, with or without keyboard and mouse (GitHub #443)
        if (s.b("PadPrompts") && cap_exe(env, "gow_button_prompts_keep_pad"))
            a.push_back("--gow_button_prompts_keep_pad=true");
        // GitHub #443: the Xbox One and Original styles get no key caps either - they were laid over the game's prompts
        // from the start, so those styles showed the keyboard's (Original: the game's own Xbox 360 prompts)
        const bool xboxStyle = (s.i("PromptStyle") == 1 || s.i("PromptStyle") == 5) && cap_exe(env, "gow_button_prompts");
        if (!isG1 && !s.b("PadPrompts") && !xboxStyle && !env.prompt_dir.empty() && cap_exe(env, "gow2_texture_overlay_dir")) {
            // Job 661 (Shagg 30 Oct: "make those prompts higher resolution"): the launcher draws the key caps itself, 4x the
            // sheet's size and for the player's own keys too (job 660); without it, the shipped default-key overlays.
            std::string dir;
            if (g_prompt_composer) {
                std::map<std::string, std::string> keys;
                for (const KeyAction &k : key_actions(g)) {
                    auto it = env.keys.find(k.cvar);
                    keys[k.cvar] = it != env.keys.end() && !it->second.empty() ? it->second : k.def;
                }
                static const char* const kGameDir[kGameCount] = { "gears2", "gears3", "judgment", "gears1" };
                // 0.5.0 Play hang: live_lines runs build_args ~460 times, and each run drew the 4x key caps again
                // (~280 ms each, ~130 s per Play with keyboard and mouse on). Drawn again only when the keys change:
                // the composer always writes the same folder (hires-<game>), so only the last keys drawn there count
                // (review: a key set changed and changed back must be drawn again).
                struct Drawn { std::string keys, dir; };
                static std::map<std::string, Drawn> s_drawn;   // prompt dir + game -> what that folder holds now
                const std::string folder = env.prompt_dir + "|" + kGameDir[gi];
                std::string ks;
                for (const auto &kv : keys) ks += kv.first + "=" + kv.second + "|";
                auto hit = s_drawn.find(folder);
                if (hit != s_drawn.end() && hit->second.keys == ks && !hit->second.dir.empty()) dir = hit->second.dir;
                else { dir = g_prompt_composer(env.prompt_dir, kGameDir[gi], keys); s_drawn[folder] = { ks, dir }; }
                notes.push_back(dir.empty() ? "launcher: key caps could not be drawn - the shipped ones"
                                            : "launcher: key caps drawn (4x) in " + dir);
            }
            if (dir.empty() && defaultKeys) dir = env.prompt_dir;
            if (!dir.empty()) a.push_back("--gow2_texture_overlay_dir=" + q(dir));
        }
        // 0.2.1 (quick win): move with WASD and the arrow keys alike; the arrows used to turn the camera (the mouse does)
        for (const char* m : { "keybind_lstick_up=W,Up", "keybind_lstick_down=S,Down", "keybind_lstick_left=A,Left", "keybind_lstick_right=D,Right",
                               "keybind_rstick_up=None", "keybind_rstick_down=None", "keybind_rstick_left=None", "keybind_rstick_right=None" })
            a.push_back(std::string("--") + m);
    }
    // 0.7.1 (Shagg 30 Nov 08:50 / 09:32): no recipe packs, no start-up package reading, no done-list - removed like
    // everything else stacked on top of what Canary / Edge do (play tests: the same or smoother play, Gears 3 +21% fps).
    // 0.2.0: mods - the enabled ones in load order (layer 2's --ue3_mods folder overlay)
    if (!env.mods.empty()) {
        std::string j;
        for (const std::string &m : env.mods) j += (j.empty() ? "" : ";") + m;
        a.push_back("--ue3_mods=" + q(j));
    }
    // KiltedKernel: texture packs - the enabled mods that hold pack textures, the one loaded last first (it wins, as its
    // files do); the renderer takes the DDS files named by texture hash in them (layer0_xenos/renderer/texture_pack.cpp).
    // r95 L1: only those mods, not every enabled one (a long mod list would make the command line too long).
    if (!env.texture_pack_mods.empty() && cap_exe(env, "gow2_texture_pack_dirs")) {
        std::string j;
        for (auto m = env.texture_pack_mods.rbegin(); m != env.texture_pack_mods.rend(); ++m) j += (j.empty() ? "" : ";") + *m;
        a.push_back("--gow2_texture_pack_dirs=" + q(j));
    }
    // PS1 940-958 (launcher patches 0155 / 0158): frame rate. 0.4.6 (Shagg 5 Nov: "FPS cap needs to be 60"): the cap the
    // player picks is the cap. With vsync, only a cap ABOVE the refresh rate (or Unlimited) is brought down - to the refresh
    // rate itself (half of it with frame generation), no longer to 3 under it (60 on a 60 Hz screen stays 60; 120 on a
    // 60 Hz screen becomes 60, not 57).
    {
        // Gears 1: no frame-rate limit until gow1.exe has gow1_max_fps (can() "framecap") - then the game's own rate
        const int fps = avail("FrameCap") ? std::max(0, std::min(k_fpsCapCount - 1, s.i("FrameCap"))) : 0;
        int cap = k_fpsCaps[fps];
        const int selected_cap = cap;   // to-do list 25 Nov: logged below with what the game is given
        const bool vsync = on("Vsync");
        if (vsync && fps >= 1) {
            const int hz = env.refresh_hz;
            const int top = hz;   // the cap is on-screen fps (frame generation is halved below)
            // review 0.4.6: 60 on a 59 Hz mode (59.94 Hz TVs) is "at the refresh rate" too (GitHub #106) - kept
            if (hz >= 50 && (cap < 0 || cap > top + 1)) cap = top;
            // GitHub #225: Gears 3's 60 stays 60 with vsync too (62 on a 60 Hz screen ran at 62 with uneven pacing)
            notes.push_back("launcher: vsync on; " + env.monitor_device + " at " + std::to_string(hz) + " Hz (0 = unknown)" +
                            (fgOn ? ", frame generation on" : "") + " -> frame-rate cap " + std::to_string(cap));
        }
        // Shagg 7 Nov: with frame generation the cap is what's ON SCREEN - the game renders half of it (120 -> 60 + 60 generated);
        // a third / a quarter with DLSS 3x / 4x
        if (fgOn && cap > 0) {
            cap = std::max(1, cap / fgFactor);
            notes.push_back("launcher: frame generation on -> the game renders at most " + std::to_string(cap) + " fps (" +
                            std::to_string(cap * fgFactor) + " on screen)");
        }
        // to-do list 25 Nov (pacing reports): every launch records the chosen cap and what the game is given, with
        // vsync off too - the args (extra-args.txt comes later) stay what was really passed
        notes.push_back("launcher: frame pacing selected_cap=" + std::to_string(selected_cap) + " launch_engine_cap=" +
                        std::to_string(cap) + " refresh_hz=" + std::to_string(env.refresh_hz) + " vsync=" + (vsync ? "1" : "0") +
                        " framegen_multiplier=" + std::to_string(fgOn ? fgFactor : 1));
        // 0.7.0 frame pacing (Shagg 29 Nov): the option still reads "60"; the game is told the screen's exact rate and
        // paces a cap near it (or near a half / double of it) at that rate - 59.94 on a 59.94 Hz screen
        if (cap > 0 && env.refresh_exact > 1.0 && cap_exe(env, "gow2_frame_cap_exact_hz")) {
            char hz[32];
            std::snprintf(hz, sizeof(hz), "%.4f", env.refresh_exact);
            a.push_back(std::string("--gow2_frame_cap_exact_hz=") + hz);
            notes.push_back(std::string("launcher: frame pacing at the screen's exact rate ") + hz + " Hz");
        }
        if (vsync) {
            if (cap_rt(env, "d3d12_present_vsync")) a.push_back("--d3d12_present_vsync=true");   // COGBox-linux: not in the native runtime
            // 0.3.0 (Shagg 14:09, Gears 1 on Vulkan ran past its cap): the SDK's Vulkan presenter picks IMMEDIATE (no vsync)
            // whenever the driver offers it, and MAILBOX next - only FIFO waits for the screen. With vsync on, those two are
            // switched off so Vulkan gets FIFO like DirectX 12's vsync. (Runtime cvars; DirectX 12 ignores them.)
            // 0.6.8 (Shagg 24 Nov, job 2380d: a 179 Hz screen ran Vulkan at 150 / 75 fps with vsync, 0.6.7 the same): FIFO
            // halves the rate whenever a frame misses the refresh. MAILBOX doesn't tear either and never waits a whole
            // refresh - with the frame-rate cap at the refresh rate (above) it is vsync without the drop. Only IMMEDIATE
            // (tearing) is switched off now; a driver without MAILBOX still gets FIFO.
            if (cap_rt(env, "vulkan_allow_present_mode_immediate"))
                a.push_back("--vulkan_allow_present_mode_immediate=false");
        }
        if (g == Game::Gears2 && fps > 0) { a.push_back("--gow2_gpu_vsync=false"); a.push_back("--gow2_max_fps=" + std::to_string(cap)); }
        if (isG3 && fps > 0) {
            a.push_back("--gow2_gpu_vsync=false");
            // GitHub #225: always passed - the game's own limit is 62 (MaxSmoothedFrameRate), not 60, so "60" gave 62 fps
            // and uneven frame pacing on a 60 Hz screen.
            a.push_back("--gow3_max_fps=" + std::to_string(cap));
        }
        if (isGJ && fps > 0) { a.push_back("--gow2_gpu_vsync=false"); a.push_back("--gowj_max_fps=" + std::to_string(cap)); }
        if (isG1 && fps > 0) { a.push_back("--gow2_gpu_vsync=false"); a.push_back("--gow1_max_fps=" + std::to_string(cap)); }
    }
    // GitHub #530 (0.7.3.1): Judgment's decal offset minimum (0.01, job 713) made rubble and other decals show through
    // desks and sandbags (the reporter's 0.7.3 log: the game's offset 1008 raised to 167776). Off from here, as in
    // Gears 2 / 3; before extra-args.txt, so a player's own --gow2_renderer_decal_min_bias line still wins.
    if (isGJ) a.push_back("--gow2_renderer_decal_min_bias=0");
    // Shagg 23 Nov (docs/logging.md): the logging level's switches - before extra-args.txt, so a player's own line wins
    if (avail("LogLevel") && s.i("LogLevel") > 0) {
        const std::vector<std::string> la = log_level_args(g, s.i("LogLevel"), env, &notes);
        a.insert(a.end(), la.begin(), la.end());
    }
    // PS1 960-961: out\extra-args.txt, one switch per line (# = comment, {LOG} = this session's folder)
    for (const std::string& raw : env.extra_args_lines) {
        std::string l = trim(raw);
        if (l.empty() || l[0] == '#') continue;
        for (size_t p = 0; (p = l.find("{LOG}", p)) != std::string::npos; p += env.log_dir.size()) l.replace(p, 5, env.log_dir);
        a.push_back(l);
    }
    if (notesOut) notesOut->insert(notesOut->end(), notes.begin(), notes.end());
    return a;
}

bool audio_menu_readback(Game g, const std::string& log, Settings& s) {
    const int gi = static_cast<int>(g);
    bool changed = false;
    for (int k = 0; k < 3; ++k) {
        const int mine = s.i(k_audioMenuIds[k]);
        if (mine <= 0) continue;   // "Game's own": nothing was sent, nothing to keep in step
        const std::string tag = std::string(k_procNames[gi]) + "_audio_menu: now " + k_audioMenuKeys[k] + "=";
        const size_t at = log.rfind(tag);
        if (at == std::string::npos) continue;   // the slider was never read (the game closed early): keep ours
        const char* p = log.c_str() + at + tag.size();
        char* end = nullptr;
        const long v = std::strtol(p, &end, 10);
        if (end == p || v < 0 || v > kAudioMenuMax) continue;   // not a value the launcher can show: keep ours
        if (v + 1 != mine) { s.set(k_audioMenuIds[k], double(v + 1)); changed = true; }
    }
    return changed;
}

bool blocked_by_cpu(Game g, const Environment& env, std::string* message) {   // PS1 966-972
    // 0.7.0 (Shagg 29 Nov: one download for every CPU): the games are built for x86-64-v2 (SSE4.2); an AVX2 build
    // (x86-64-v3 / v4, a developer's own) still needs AVX2
    const bool v3 = cap_exe(env, "gn_cpu_level=x86-64-v3") || cap_exe(env, "gn_cpu_level=x86-64-v4");
    const bool v2 = !v3 && cap_exe(env, "gn_cpu_level=x86-64-v2");
    if (!(v3 && !env.has_avx2) && !(v2 && !env.has_v2)) return false;
    // review round 5: whole sentences (each a lang key), so a translation never mixes two languages
    static const char* const kTail[2][2] = {
        {" needs a CPU with SSE4.2 (Intel Core i 1st generation / AMD Bulldozer, about 2009 and newer), and this PC's CPU "
         "does not report it.\n\nIf this is a virtual machine, turn on passing the host CPU's features through to it.",
         " needs a CPU with SSE4.2 (Intel Core i 1st generation / AMD Bulldozer, about 2009 and newer), and this PC's CPU "
         "does not report it.\n\nOn a Mac this needs an up-to-date CrossOver."},
        {" needs a CPU with AVX2 (Intel Haswell / AMD Ryzen, about 2013 and newer), and this PC's CPU does not report it."
         "\n\nIf this is a virtual machine, turn on passing the host CPU's features through to it.",
         " needs a CPU with AVX2 (Intel Haswell / AMD Ryzen, about 2013 and newer), and this PC's CPU does not report it."
         "\n\nOn a Mac this needs macOS 15 (Sequoia) or newer, whose Rosetta runs AVX2, and an up-to-date CrossOver."}};
    if (message)
        *message = std::string("This build of ") + k_gameNames[static_cast<int>(g)] + kTail[v3 ? 1 : 0][env.mac ? 1 : 0];
    return true;
}

// ---- 0.4.9 live settings (the in-game menu applies these at once; see gears_settings.h) ---------------------------------
namespace {
struct LiveCvar { std::string name, def; };   // def: the game's own default, set when build_args leaves the cvar out
                                               // 0.4.9 batch 2: "" = not set when build_args leaves it out (the game
                                               // keeps what it has - for cvars whose default the launcher can't know)
struct LiveSpec { const char* id; std::vector<LiveCvar> cvars; };

// "--name=value" -> value (quotes dropped); false when `arg` is not that cvar
bool live_arg_value(const std::string& arg, const std::string& name, std::string* value) {
    const std::string pre = "--" + name + "=";
    if (arg.compare(0, pre.size(), pre) != 0) return false;
    std::string v = arg.substr(pre.size());
    if (v.size() >= 2 && v.front() == '"' && v.back() == '"') v = v.substr(1, v.size() - 2);
    if (value) *value = v;
    return true;
}
bool is_live_arg(const std::string& arg, const std::vector<LiveCvar>& cvars) {
    for (const LiveCvar& c : cvars) if (live_arg_value(arg, c.name, nullptr)) return true;
    return false;
}
}  // namespace

std::map<std::string, std::vector<std::string>> live_lines(Game g, Version ver, const Settings& s, const Environment& env) {
    const int gi = static_cast<int>(g);
    const std::string p = k_procNames[gi];
    // Every cvar below is read on each use in the game (per tick / frame / poll / unlock), checked for 0.4.9:
    // max_fps per tick (Judgment's cap no longer leans on the start-up ini), gamma via XenosPresentGammaChanged,
    // HDR levels per present, sharpening per present (only when its pass was made at start - see below), the FPS bar
    // and the shader note made again (XenosRefreshOverlays), mute per focus change, and the SDK's mnk_sensitivity,
    // stick dead zones, vibration and mnk_walk_toggle per poll / SetState (rexglue-sdk src/input).
    const std::vector<LiveSpec> specs = {
        { "FrameCap", { { p + "_max_fps", "0" } } },
        { "PaperWhite", { { "gow2_hdr_paper_white", "203" } } },
        { "Peak", { { "gow2_hdr_peak", "1000" } } },
        { "HdrHighlights", { { "gow2_hdr_highlights", "1" } } },   // 0.6.2: read per HDR scene draw
        { "Sens", { { "mnk_sensitivity", "1" }, { "ue3_mouse_scale", "1" } } },
        { "AimTurn", { { "ue3_mouse_fov_constant", "true" } } },
        { "AimSens", { { "ue3_mouse_aim_scale", "1" } } },
        { "ZoomSens", { { "ue3_mouse_zoom_scale", "1" } } },
        { "Sharpen", { { "gow2_present_sharpen", "0" } } },
        { "Sharpening", { { "gow2_present_sharpen", "0" } } },   // GitHub #496: the same cvar, the same rule
        { "FpsMode", { { "gow2_fps_bar", "off" } } },
        { "ShowPing", { { "cogbox_show_ping", "false" } } },
        { "FpsDetails", { { "gow2_fps_bar_details", "false" }, { "gow2_fps_bar", "off" } } },   // GitHub #516 (review: the bar follows)
        { "MatchChat", { { "cogbox_match_chat", "true" } } },
        { "MatchChatBackground", { { "cogbox_match_chat_background", "dark" } } },
        { "HideNotes", { { "gow2_hide_onscreen_notes", "false" } } },
        { "Mute", { { p + "_mute_unfocused", "false" } } },
        { "NightMode", { { "audio_night_mode", "false" } } },   // GitHub #425: SDK patch 126 reads it per sound callback
        { "Vibration", { { "vibration", "true" } } },
        { "DeadZoneL", { { "left_stick_deadzone_percentage", "0" } } },
        { "DeadZoneR", { { "right_stick_deadzone_percentage", "0" } } },
        { "WalkMode", { { "mnk_walk_toggle", "false" } } },
        { "WheelCycle", { { "mnk_wheel_weapon_cycle", "false" } } },   // SDK patch 143: read at every wheel notch
        { "AchievementStyle", { { "cogbox_ach_style", "x360" } } },
        { "AchievementColour", { { "cogbox_ach_colour", "dark" } } },
        { "AchievementPosition", { { "cogbox_ach_position", "default" } } },
        { "AchievementSound", { { "cogbox_ach_sound", "true" } } },
        { "HideAchievementPopups", { { "cogbox_ach_hide", "false" } } },
        // 0.4.9 batch 2 (each checked in the game / SDK for 0.4.9):
        // - Vsync: DirectX 12 only - the SDK's D3D12 presenter reads d3d12_present_vsync at every Present (patch 37);
        //   Vulkan's present mode is fixed when its swap chain is made (skipped below). The cap moves with it.
        { "Vsync", { { "d3d12_present_vsync", "false" }, { "vulkan_allow_present_mode_immediate", "" },
                     { "vulkan_allow_present_mode_mailbox", "" }, { p + "_max_fps", "0" } } },
        // - Display mode windowed <-> borderless and the window size: the in-game menu calls the SDK window's
        //   SetFullscreen / SetDesiredLogicalSize (the same path as Alt+Enter or dragging the window). Exclusive full
        //   screen adds --fullscreen_exclusive, so it stays a restart.
        { "Fullscreen", { { "fullscreen", "" }, { "window_width", "" }, { "window_height", "" } } },
        { "WindowSize", { { "window_width", "" }, { "window_height", "" } } },
        // - SMAA on / off: the present makes SMAA's textures when first needed; the menu tells the renderer
        //   (XenosPresentAaChanged). FSR / DLSS / T2x change other cvars, so they stay a restart.
        { "AAMode", { { "gow2_present_aa", "off" } } },
        // - Button prompt style: the prompt monitor reads its mode again (GlobalPromptDeviceMonitor().ReloadMode()).
        { "PromptStyle", { { "gow_button_prompts", "auto" } } },
        // - Frame generation: AMD FSR on DirectX 12, when it was on at start - the menu pauses / resumes generation
        //   (the swap chain stays AMD's) and the frame cap goes to / from the halved one. DLSS and Vulkan: restart.
        { "FrameGen", { { "gow2_frame_generation", "off" }, { "gow2_frame_generation_hudless", "" },
                        { "gow2_upscale_object_motion", "" }, { "gow2_upscale_character_motion", "" },
                        { p + "_max_fps", "0" } } },
    };
    std::map<std::string, std::vector<std::string>> out;
    const std::vector<std::string> base = build_args(g, ver, s, env);
    for (const LiveSpec& spec : specs) {
        const Option* o = find_option(g, spec.id);
        if (!o || o->kind == Kind::Text) continue;
        // Sharpening: the present makes its RCAS pass only when the cvar is above 0 at start, so it is live only then.
        // GitHub #496: "Upscale sharpening" is greyed while Sharpening (AMD CAS) decides - not live then.
        if (std::string(spec.id) == "Sharpen" && sharpening_level(g, ver, s, env) > 0) continue;
        // review: one in-game control per cvar - Sharpening only when it decides (Off: the pass exists only in the
        // upscaled 1080p, where "Upscale sharpening" is the live one); never for an exe without it
        if (std::string(spec.id) == "Sharpening" && sharpening_level(g, ver, s, env) == 0) continue;
        if (std::string(spec.id) == "Sharpen" || std::string(spec.id) == "Sharpening") {
            bool made = false;
            std::string v;
            for (const std::string& arg : base)
                if (live_arg_value(arg, "gow2_present_sharpen", &v)) made = std::atof(v.c_str()) > 0.0;
            if (!made) continue;
        }
        // 0.4.9 batch 2: Vsync live on DirectX 12 only; frame generation only when AMD FSR's swap chain was made at start
        // (DirectX 12). Both read build_args' own result, so a fallback (no DLL, Vulkan) counts as what really runs.
        if (std::string(spec.id) == "Vsync" && runs_vulkan(s, env)) continue;
        // the prompt monitor isn't started at all with "original" (the Original choice): from there it needs the restart
        if (std::string(spec.id) == "PromptStyle") {
            bool original = false;
            std::string v;
            for (const std::string& arg : base)
                if (live_arg_value(arg, "gow_button_prompts", &v)) original = v == "original";
            if (original) continue;
        }
        if (std::string(spec.id) == "FrameGen") {
            bool fsr = false;
            std::string v;
            for (const std::string& arg : base)
                if (live_arg_value(arg, "gow2_frame_generation", &v)) fsr = v == "fsr";
            if (!fsr || runs_vulkan(s, env)) continue;
        }
        std::vector<std::string> baseRest;
        for (const std::string& arg : base) if (!is_live_arg(arg, spec.cvars)) baseRest.push_back(arg);
        // the values the menu can give: every choice / both states / each slider step (the menu snaps to the step)
        std::vector<double> values;
        if (o->kind == Kind::Bool) values = { 0, 1 };
        else if (o->kind == Kind::Choice) for (size_t k = 0; k < o->choices.size(); k++) values.push_back(static_cast<double>(k));
        else {
            const double st = o->step > 0 ? o->step : (o->kind == Kind::Int ? 1.0 : 0.1);
            const int n = static_cast<int>(std::lround((o->max - o->min) / st));
            for (int k = 0; k <= n && k <= 2000; k++) values.push_back(std::min(o->max, o->min + k * st));
        }
        for (double val : values) {
            Settings s2 = s;
            set_value(g, s2, spec.id, val);
            const std::vector<std::string> args = build_args(g, ver, s2, env);
            std::vector<std::string> rest;
            for (const std::string& arg : args) if (!is_live_arg(arg, spec.cvars)) rest.push_back(arg);
            if (rest != baseRest) continue;   // something else changes with it (vsync, a patch, an ini edit): restart
            char num[32];
            std::snprintf(num, sizeof num, "%.6g", val);
            std::string line = std::string(num) + ":", sets;
            for (size_t c = 0; c < spec.cvars.size(); c++) {
                std::string v = spec.cvars[c].def;
                for (const std::string& arg : args) live_arg_value(arg, spec.cvars[c].name, &v);   // the last one wins, as in the game
                if (v.empty()) continue;   // 0.4.9 batch 2: left out and no known default - the game keeps its value
                sets += (sets.empty() ? "" : ";") + spec.cvars[c].name + "=" + v;
            }
            if (sets.empty()) continue;   // nothing to set: restart
            out[spec.id].push_back(line + sets);
        }
    }
    return out;
}

}  // namespace gears
}  // namespace cogbox
