// gow3 - ReXGlue Recompiled Project (from the rexglue init template). Layer 3: Gears of War 3 only.
// Same hook order as Gears 2's Gow2App (layer 0 developer tools and our renderer are installed only when their options
// are set). Not carried over: layer 1 (Gears 2's D3D resource-call watch and resource check - developer diagnostics
// tied to XDK 7645 addresses). The renderer's D3D built-in shader hints ARE the same as Gears 2's (see below).
#pragma once

#include <rex/audio/flags.h>
#include <rex/cvar.h>
#include <rex/rex_app.h>
#include <xenos/utf8_paths.h>
#include "mouse_look.h"
#include "freeze_watchdog.h"
#include "main_menu_exit.h"
void Gow3InstallFourPlayersIfRequested();  // four_players.cpp (GitHub #403: --ue3_four_local_players)
void Gow3InstallVersusBotsIfRequested();  // versus_bots.cpp (GitHub #544: --ue3_bots_cog / _difficulty_*)
void Gow3InstallHordeOpenSessionIfRequested();  // horde_open_session.cpp (GitHub #558: --gow3_horde_open_session)
void Gow3InstallNoExplosionShakeIfRequested();  // explosion_shake.cpp (--gow3_no_explosion_shake)
#include "unlocks.h"
#include "gow3_addresses.h"

namespace rex::ui {
class WindowedAppContext;
}
void XenosSetUiContext(rex::ui::WindowedAppContext* ui);  // layer 0 fps_bar.cpp (0.2.1)
#include <rex/ui/window.h>

#include <ue3/config_bundle.h>
#include <ue3/launch.h>
#include <ue3/script_input.h>
#include <xenos/dev_tools.h>
#include <xenos/social_ingame.h>
#include <xenos/display_size.h>
#include <xenos/gpu_system.h>
#include <xenos/achievements_export.h>
#include <xenos/achievement_popup_assets.h>
#include <xenos/achievement_popup.h>

#include <rex/system/interfaces/graphics.h>

// notes/78 chapter recipes: Gears 2's package shader reader (Gears2-Native src/layer2_ue3/shader_prebuild.cpp, built
// into this game's layer 2). Declared here so Gears 2's ue3/ include folder is not needed. After the renderer.
void Ue3InstallShaderPrebuildIfRequested();

void Gow3ApplyDataPatchesIfRequested(rex::Runtime* runtime);
void Gow3AddBuiltInIniEdits();  // game_patches.cpp: --gow3_trilinear, --gow3_fast_mip_fade
void Gow3StopMemoryGauge();     // game_patches.cpp: --gow3_memory_log_seconds stops before the kernel goes away
void Gow3InstallExtras();       // extras.cpp: --gow3_cheats, --gow3_unlock_mutators, engine console hotkeys
void Gow3InstallFirstPerson();  // first_person.cpp: --gow3_first_person (its hotkey)
void Gow3InstallModChapters();  // mod_chapters.cpp: mods' campaign chapters and content packages
void Gow3InstallSquadCatchUp();  // squad_catch_up.cpp: the SquadCatchUp adapter ([Campaign] in a mod.ini)
void Gow3InstallHordeBotCharacters();  // horde_bot_characters.cpp: --gow3_horde_bot_characters, --gow3_log_bot_classes
void Gow3InstallFpsProbe();  // fps_probe.cpp: GitHub #414 (--fps_probe, --kismet_min_delay)
void Gow3InstallKismetTraceIfRequested();  // kismet_trace.cpp: developer mode, --mod_kismet_trace
void Gow3InstallPropLogIfRequested();      // prop_log.cpp: developer mode, --mod_log_props
REXCVAR_DECLARE(bool, gow3_mute_unfocused);  // extras.cpp

class Gow3App : public rex::ReXApp {
 public:
  using rex::ReXApp::ReXApp;

  static std::unique_ptr<rex::ui::WindowedApp> Create(rex::ui::WindowedAppContext& ctx) {
    return std::unique_ptr<Gow3App>(new Gow3App(ctx, "gow3", PPCImageConfig));
  }

  // Our own graphics system in place of the SDK's GPU plugin, when asked (layer 0 option).
  void OnPreSetup(rex::RuntimeConfig& config) override {
    if (auto ours = XenosCreateOurGpuSystemIfRequested()) config.graphics = std::move(ours);
  }
  // GitHub #389: path switches with non-ASCII letters, read as UTF-8 (xenos/utf8_paths.h)
  void OnConfigurePaths(rex::PathConfig& paths) override { xenos::Utf8PathArguments(paths); }
  void OnPostInitLogging() override {
    XenosInstallCrashHandler();
    XenosLogSystemReport("Gears of War 3");  // PC description for problem reports (Gears 2 launcher patch 0131)
    XenosLatencyInstall();  // NVIDIA Reflex / AMD Anti-Lag 2 when --gow2_reflex / --gow2_antilag2 (Gears 2 patches 0135/0136)
  }
  void OnPostSetup() override {
    CogMouseLookInstall(window());  // 0.2.1: native mouse look (mouse_look.cpp)
    XenosAddScriptPadIfRequested(runtime());
    Gow3StartFreezeWatchdog();  // 23 Nov: --gow3_freeze_watchdog_seconds (developer, log-only; off by default)
    Gow3AddBuiltInIniEdits();  // before the bundle is edited
    Gow3InstallExtras();       // its package patches too
    Gow3InstallFirstPerson();  // --gow3_first_person: only its hotkey here (the camera is set from the engine tick)
    Ue3InstallConfigEditsIfRequested(runtime());  // --ue3_ini_edits (job 050): before the game reads its config
    // p20: the input script after the config / package edits - building a patched GearGame.xxx (--gow3_cheats, mutators)
    // takes many seconds on a fresh user folder, and the script's times count from here (its A presses were spent
    // before the level and its paused start, so test runs with cheats sat on PAUSED)
    Ue3InstallScriptInputIfRequested(runtime(), gow3::addr::kGNamesVar, gow3::addr::kGObjectsVar);  // developer mode: --cogbox_input_script (ue3/script_input.h)
    Gow3InstallMainMenuExitIfRequested();  // Exit Game: front-end tracking, before the game opens a level
    Gow3InstallFourPlayersIfRequested();  // GitHub #403: 3 / 4 local players
    Gow3InstallVersusBotsIfRequested();  // GitHub #544: Versus bots per team
    Gow3InstallHordeOpenSessionIfRequested();   // GitHub #558
    Gow3InstallNoExplosionShakeIfRequested();   // explosions without the camera shake
    Gow3InstallHordeBotCharacters();       // --gow3_horde_bot_characters / --gow3_log_bot_classes (horde_bot_characters.cpp)
    Gow3InstallUnlocks();      // GitHub #174: --gow3_unlock_insane (base disc build)
    Gow3InstallModChapters();  // mods' chapters 32-49 and content packages (mod_chapters.cpp), after their config
    Gow3InstallSquadCatchUp();
    Gow3InstallKismetTraceIfRequested();
    Gow3InstallFpsProbe();   // GitHub #414: off unless --fps_probe / --kismet_min_delay
    Gow3InstallPropLogIfRequested();
    XenosInstallDrawStatsIfRequested();
    XenosInstallFrameCaptureIfRequested();
    XenosInstallFrameTimesIfRequested();
    XenosInstallProfilerIfRequested();
    XenosInstallDrawLogIfRequested();
    XenosInstallResolveLogIfRequested();
    XenosInstallShaderDumpIfRequested();
    // D3D built-in shaders (fast-clear pair, no-op single-point VS): the same microcode hashes as Gears 2's XDK 7645 -
    // all three appear in Gears 3's shader cache after job 014 run B (vs-1E6883FCCDE1F688, ps-A4A965C189287B99,
    // vs-B6C9863F710683EC), so XDK 20500's D3D kept them byte-identical. Without them, clears weren't recognised
    // (job 014 B: "clears 0").
    // Gears 3's settings for the shared renderer (Gears 2's layer 0), each set only while it still has its compiled-in
    // default, so a command line, config file or environment variable always wins:
    //  - DLSS / FSR camera move (job 055 probe): an object's object-to-world rows in c7-c10 (Gears 2: c5-c8) and the
    //    camera's world position in c5 on every scene draw;
    //  - memexport (notes/11): Gears 3's vertex shaders write guest memory (particles, DXT copies, job 041);
    //  - resolution scale threshold 1120 (notes/53b): targets with a pitch at or below it stay 1x when scaled.
    const auto game_default = [](const char* name, const char* value) {
      if (rex::cvar::GetFlagSource(name) == rex::cvar::Source::kDefault) rex::cvar::SetFlagByName(name, value);
    };
    game_default("gow2_upscale_object_constants", "7");
    game_default("gow2_upscale_camera_constant", "5");
    game_default("gow2_renderer_memexport", "true");
    game_default("gow2_renderer_resolution_scale_threshold", "1120");
    //  - per-object motion vectors for DLSS / FSR (#147 / #150): on (Shagg 11-06, tested clean); Gears 1 keeps it off
    game_default("gow2_upscale_object_motion", "true");
    //  - GitHub #526: menu / subtitle text stair-stepped at 2x (glyphs magnified with point sampling): linear magnification
    //    of 8-bit / DXT4_5 textures at scale > 1 (job b2476b: 2x text = 720p text enlarged 2x2, threshold or not)
    game_default("gow2_renderer_scaled_point_mag_linear", "true");
    //  - GitHub #212: the 1344-wide outdoor sun shadow map (pitch 1360) stays 1x - drawn at 2x its shadows were pixelated
    game_default("gow2_renderer_resolution_unscaled_pitches", "1360");
    //  - the upscalers' scene colour: Gears 3's lit scene is 10:10:10:2 UNORM (job 055), not 16-bit float as Gears 2's
    //    (the shared renderer's default, 1, would never find it).
    game_default("gow2_upscale_scene_formats", "2");
    //  - the upscalers' late draws (Gears 3 jobs 117-120b, Gears 2 patch 0106): ch8 cutscenes draw ~170 camera draws
    //    per frame into the scene depth AFTER the scene colour resolve that runs the upscaler (later lighting passes);
    //    unjittered, whole character triangles lost their lighting under DLSS / FSR. Jittered, the frames are clean.
    game_default("gow2_upscale_jitter_late", "true");
    // The scene copy is the first 10:10:10:2 UNORM copy (guest format 2) after the camera: the finished scene. The
    // float scene's mid-frame copies (format 10, for translucency) came first, ~170 lighting passes before the end
    // (chapter 8's cutscenes); upscaled there, those passes ran at the output scale in Quality / Ultra Performance
    // against a resampled scene depth and failed their depth-equal test (firelit shadows switching on and off).
    game_default("gow2_upscale_scene_guest_formats", "2");
    // At Gears 3's scene copy the scene depth is already overwritten in places (chapter 1: all far plane), so the
    // upscaler takes it from the frame's last scene-depth copy before it instead (as Judgment does).
    game_default("gow2_upscale_depth_at_resolve", "true");
    game_default("gow2_upscale_depth_last_copy", "true");   // the last of its two scene-depth copies
    // Chapter 1's planar reflection (a mirrored camera, determinant < 0) is never the camera; the real one is > 0.
    game_default("gow2_upscale_camera_handedness", "1");
    // Objects are paired with last frame's by their own rows (rotation + translation), not the nearest origin: on
    // chapter 12's airship the mountains and deck travel with the camera and "danced" under DLSS with real depth
    // (tested 7 and 18 Nov with --gow2_upscale_depth_at_resolve).
    game_default("gow2_upscale_object_motion_match", "256");
    //  - XeGTAO (Gears 2 notes/80 s.9, with --gow2_ao=gtao): some Gears 3 levels draw Gears 2's real-time AO chain
    //    (half-res 16_16_FLOAT, ch12) - XeGTAO replaces it at Gears 2's strength; most bake their AO into the lightmaps
    //    and draw none (ch8) - there XeGTAO is added just before the fog pass (this pixel shader, the anchor of
    //    --gow2_ao_everywhere), small and gentle: contact and character shading, not a second darkening of the baked AO.
    game_default("gow2_ao_fog_ps", "724AB5F143DBBFD4");
    game_default("gow2_ao_add_radius", "35");
    game_default("gow2_ao_add_power", "1.6");
    XenosInstallRendererIfRequested(runtime(), {0x1E6883FCCDE1F688ull, 0xA4A965C189287B99ull, 0xB6C9863F710683ECull,
                                                true /* native HDR profiles (PR #267) */, false, false, false,
                                                true /* native HDR scene blend */});
    Ue3InstallShaderPrebuildIfRequested();  // notes/78: after the renderer (it asks whether the renderer wants them)
    XenosInstallPm4ShadowIfRequested(runtime());
  }
  void OnPostLoadXexImage() override {
    XenosDumpImageIfRequested(runtime());
    Gow3ApplyDataPatchesIfRequested(runtime());
  }
  // Achievements part 2: the popups' fonts (Segoe UI from the PC; CJK from the cached achievement lists).
  void OnConfigureFonts(ImFontAtlas* atlas) override { XenosConfigureAchievementFonts(atlas); }
  void OnPreLaunchModule() override {
    XenosExportAchievements(runtime());  // achievements part 1: the shared catalog + icons
    Ue3SetLaunchCommandLineIfRequested();
  }
  void OnPostLaunchModule(rex::system::XThread* thread) override { XenosHoldGuestIfRequested(thread); }
  // --gow2_fps_bar (job 052, Gears 2 b3a16da): our frame-rate bar on the SDK's overlay layer.
  // Achievements part 3: no SDK achievements window; F7 opens COGBox's in-game menu on its Achievements page.
  std::unique_ptr<rex::ui::ImGuiDialog> CreateAchievementsOverlay() override { return nullptr; }
  void OnCreateDialogs(rex::ui::ImGuiDrawer* drawer) override {
    // "Match my monitor" (Gears 2 0086, same lines as Gow2App): layer 0 learns the window and its size, for the
    // renderer's auto scale and exact-size present, and for --gow3_aspect=auto.
    if (rex::ui::Window* w = window()) {
      xenos::display::SetWindow(w->GetNativeWindowHandle());
      xenos::display::SetSurfaceSize(w->GetActualPhysicalWidth(), w->GetActualPhysicalHeight());
    }
    if (rex::ui::Window* uw = window()) XenosSetUiContext(&uw->app_context());  // 0.2.1: the shader note's UI thread
    XenosCreateFpsBarIfRequested(drawer);
    XenosInstallAoDebugKeys(drawer);  // Gears 2 notes/80 s.12: F9 / F10 / F11 (--gow2_ao_debug_keys)
    XenosSetPromptGame(0x4D5308AB);  // GitHub #223: build only Gears 3's button-prompt atlases
    XenosInstallInGameMenu(drawer, immediate_drawer(), window(), runtime());  // patch 0163: COGBox's in-game menu (Back + Start or F1)
    XenosSocialStart();  // social step 5: friends, invites and pop-ups when the game runs online
  }
  void OnWindowPixelSizeChanged(uint32_t pixel_width, uint32_t pixel_height) override {
    xenos::display::SetSurfaceSize(pixel_width, pixel_height);
  }
  // --gow3_mute_unfocused (launcher "Mute when the game isn't the active window"; same code as Gears 2's launcher patch
  // 0130): the SDK's audio driver reads audio_mute for every buffer, so flipping it here takes effect at once. A
  // player's own --audio_mute=true is left alone.
  void OnWindowFocusChanged(bool focused) override {
    if (!REXCVAR_GET(gow3_mute_unfocused)) return;
    if (!focused) {
      if (REXCVAR_GET(audio_mute)) return;
      we_muted_ = rex::cvar::SetFlagByName("audio_mute", "true");
    } else if (we_muted_) {
      rex::cvar::SetFlagByName("audio_mute", "false");
      we_muted_ = false;
    }
  }
  // Shagg 2026-11-10 (crash when quitting with frame generation): the window's close ends the process the way the
  // main menu's Exit Game does - no DLL unload, so NVIDIA Streamline cannot crash in it. See XenosQuitWithoutDllUnload.
  void OnClosing(rex::ui::UIEvent& e) override {
    (void)e;
    XenosQuitWithoutDllUnload(runtime());
  }
  void OnShutdown() override {
    Gow3StopFreezeWatchdog();
    Gow3StopMemoryGauge();
    XenosShutdownInGameMenu();  // patch 0163
    XenosDestroyFpsBar();  // before the SDK drops its drawer
    XenosShutdownAoDebugKeys();  // Gears 2 notes/80
  }
  // 0054 (Gears 2): the achievement toast is built only when one is shown, so the SDK's always-on toast window no longer
  // counts as a second presented surface (the NVIDIA overlay showed 2x fps). Same lines as Gow2App.
  std::unique_ptr<rex::ui::AchievementNotificationDialog> CreateAchievementNotificationDialog() override {
    // Achievements part 2: COGBox's own popups (Xbox 360 / Xbox / PS5); "Hide achievement popups" is checked per
    // unlock, so "Hide on-screen notes" no longer hides them.
    if (!imgui_drawer() || !immediate_drawer() || !runtime()) return nullptr;
    return std::make_unique<xenos::AchievementPopup>(imgui_drawer(), immediate_drawer(), runtime(), &app_context());
  }

 private:
  bool we_muted_ = false;  // audio_mute was set by us (focus lost), not by the player
};
