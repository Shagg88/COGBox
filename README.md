# Gears of War Native - PC ports of Gears of War, Gears of War 2, Gears of War 3 and Gears of War: Judgment

Hello all, I'm Shagg. These are my personal **native Windows versions** of the four Xbox 360 Gears of War games, made by static
recompilation, with a launcher called **COGBox** that sets up your own copy of each game and starts it. This franchise
is one of my favourites, so the project is near and dear to my heart.

**Fully playable** with a few hiccups - if you hit one, please send a problem report (see below).

**COGBox is back on GitHub!** This is our home again, and we're keeping [GitLab](https://gitlab.com/shagg88/cogbox) as a full backup
with the same releases.

**[Download the latest release](https://github.com/Shagg88/COGBox/releases)** · You need your own copy of each game
and its title update. No game files are included, ever.

**Online multiplayer is here (0.6.0):** play Gears of War online with friends again, peer to peer through COGBox's own
matchmaking - no Xbox Live needed. Off until you turn it on in the launcher's Social tab. **Everyone in a match should
be on the latest COGBox release - the same release - for a smooth game;** mixed versions can fail to connect or fall
out of sync.

**[Join the COGBox Discord](https://discord.gg/Y6qGbzBKQZ)** - find people to play with, get help, share feedback.

<a href="https://recomplauncher.com/game/cogbox"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

COGBox is on RecompLauncher, the free home for recompiled PC games. Get it straight from its developer:
https://recomplauncher.com/game/cogbox

## Always start the games from COGBox

**COGBox is not just a menu in front of the games - it is the machine that runs them.** The four games are recompiled
from the Xbox 360 code, and they only work properly with the set-up COGBox gives them every time they start:

- your game files, title update and save folders;
- the renderer and its settings (DirectX 12 or Vulkan, resolution, frame-rate limit, occlusion, upscalers, AO ...);
- the fixes and patches for each game, controllers, online play, achievements and mods.

Starting a game's exe any other way (another launcher, a shortcut to the exe, a script) skips that set-up. The game
may then not work as intended: wrong settings, crashes, missing features or broken online play. Since 0.6.8 the game
shows a warning when it was started by something other than COGBox, and its log says which program started it.

**Please always start the games from COGBox.** We can only support games started from COGBox. Getting COGBox itself
from RecompLauncher is fine - just play through COGBox.

> An unofficial fan project, not affiliated with Microsoft, Epic Games or The Coalition. "Gears of War", "Xbox" and
> "Xbox 360" are trademarks of Microsoft.

---

## The games

| Game | Tested disc | Tested title update | Status |
|---|---|---|---|
| Gears of War | Game version 0.0.0.1 | Title Update 5 (version 0.0.5.1) | Playable |
| Gears of War 2 | US disc, game version 0.0.0.5 | Title Update 6 (version 0.0.6.5) | Every chapter plays in testing |
| Gears of War 3 | Game version 0.0.0.11 | Title Update 6 (version 0.0.6.11) | Playable |
| Gears of War: Judgment | Game version 0.0.0.9 | Title Update 4 (version 0.0.4.9) | Playable |

Title updates are required; disc-only copies aren't supported. The versions are the ones the game itself reports
(with the title update applied, the third number is the update's).

Players have also reported other copies working, most likely other regions' releases: Gears of War, 2 copies of the
disc; Gears of War 2, 1 of the title update; Gears of War 3, 5 of the title update; Judgment, 1 of the disc and 4 of
the title update. COGBox checks your copy when you add it: a tested or reported copy is accepted as it is, any other
copy is marked "untested" - it may work, but please try a tested one before reporting a problem. Each game's page in
the launcher shows the same versions.

## Features

The games' Xbox 360 code is translated ahead of time into ordinary Windows programs - no emulator runs while you play -
and our own renderer draws every frame on Direct3D 12 (or Vulkan).

- **Any resolution** up to 5K, or matched to your monitor, with real extra detail; **ultrawide** up to 48:9 (three
  screens) and **HDR10** (experimental).
- **Modern lighting extras** (off by default): experimental PCSS soft shadows (Gears 3 and Judgment).
- **Upscaling and anti-aliasing:** SMAA, AMD FSR and NVIDIA DLSS (experimental).
- **High frame rates:** the 30 fps limit lifted, frame-rate caps from 30 to 180 (and 40 / 45 for the Steam Deck), and
  frame generation (AMD FSR, NVIDIA DLSS on RTX 40/50; experimental).
- **Lower input lag:** NVIDIA Reflex and AMD Anti-Lag 2 where your GPU has them.
- **Keyboard and mouse** or **Xbox / PlayStation controllers**, with button prompts that follow what you use, and
  DualSense adaptive triggers in all four games (experimental, off by default). One click gives every game the same
  keys (matched by action), and Judgment can use the original Gears button layout.
- **Audio options:** output device, speaker setup (stereo, 5.1, 7.1) and night mode.
- **Split-screen co-op** for 2 players in all four games, and 3 or 4 players since 0.7.2 (experimental; Gears 2's
  Horde, Gears 3 and Judgment - Gears 2's campaign and Gears 1 stay at 2 for now), plus **System Link** LAN co-op (experimental).
- **Online multiplayer** (0.6.0, off by default): peer to peer through COGBox's own matchmaking. All players need the
  latest COGBox release (the same one) for a smooth game.
- **Versus bots:** uneven teams and a difficulty per team (Gears 1 too since 0.7.3). **Public Horde stays open** for players to join (Gears 3, experimental).
- **Your choice of the original's rough edges:** depth of field without the blur, no camera shake from explosions
  (Gears 2), look acceleration off (Gears 3, Judgment), fast menu animations (Gears 2).
- **Insane from the start**, **achievements** in all four games, chapter select, and an **in-game menu**
  (Back + Start, or F1) to change settings or quit.
- **DLC and mods**, every language your copy has, and screenshots with **\\**.

## What you need

- **Windows 10 or 11, 64-bit** (or Linux / Steam Deck through Proton, or a Mac with Apple Silicon through CrossOver -
  both experimental).
- **A 64-bit CPU with SSE4.2** (roughly 2009 or newer; since 0.7.0 no AVX2 needed).
- **A graphics card with DirectX 12 (Shader Model 6.2 or newer) or Vulkan 1.3** (under Proton or the native Linux build:
  a recent Mesa or NVIDIA driver).
- **Your own copy of each game** - a disc image (.iso), a Games on Demand copy or the disc's extracted files - and its
  **title update**, copied from your console's `Content\0000000000000000\<title ID>\000B0000\` folder
  (Gears of War `4D5307D5`, Gears 2 `4D53082D`, Gears 3 `4D5308AB`, Judgment `4D530A26`).
- About 8-16 GB of free space per game.

## How to play

1. Download `COGBox-<version>.7z` from [Releases](https://github.com/Shagg88/COGBox/releases) and unpack the whole
   folder - right-click it, **Extract All...** (Windows 11; on Windows 10 use [7-Zip](https://www.7-zip.org)) - somewhere you can write to, e.g.
   `C:\Games\COGBox`. Not Program Files, and not a OneDrive / Dropbox folder; COGBox tells you if it's somewhere it
   can't work.
2. Start `CogBox.exe`. If Windows says "Windows protected your PC", choose **More info > Run anyway** (the programs
   aren't code-signed).
3. Drag your game copy onto the COGBox window, then its title update - or, where dragging doesn't work (for example the
   Steam Deck), use **Choose a file...**, **Choose a folder...** or **Paste a path** (under Proton: **Paste a Linux path**) in the
   launcher. COGBox checks and
   unpacks them.
4. Press **PLAY**. **SETTINGS** has graphics, controls and gameplay options; rest the mouse on any option to see what
   it does.

**In COGBox:** the D-pad or arrow keys pick a game, LB / RB pick a button, A presses it. The bar at the bottom shows
the buttons for your controller or keyboard.

**DLC:** drop the DLC's folder or package onto COGBox (or use **Choose a file...** / **Choose a folder...** on the
game's About tab). The DLC you have is listed on the About tab, under your copy.

**Players and profiles:** click the **PLAYER** plate to set your name and picture. Each person can have their own
profile with their own saves; player 2 can be signed out from their card.

**Saves from Xenia or an Xbox 360:** on a game's **Gameplay** tab, **Import saves...** brings in your own saves of that game
from Xenia (choose its `content` folder) or from an Xbox 360 (the `Content` folder copied from the console's USB stick
or hard drive). Whatever it replaces - saves and saved game progress - is moved to a `_saves-before-import-...`
folder in the game's saves folder (the **Saves** button opens it), never deleted.

**Box art:** press **UPDATE ART** to download HD box art and backgrounds.

**New in 0.7.3 and where to find it** (rest the mouse on any option in COGBox to see what it does):
- **The \\ key records a diagnostic snapshot**: press it the moment something looks wrong, then **Make a problem
  report** - see "If something goes wrong" below.
- **Shadows (Gears 1)** (new, untested): Gears 1's **Graphics** tab.
- **Versus bots, players 3 / 4 and Camera shake (explosions)** now work in Gears 1 too (#308 / #403).
- **Texture cache: Auto** is now 1 GB on graphics cards with 4 GB or more (fewer stutters from textures loaded again).
- Fixes: Judgment's purple textures on AMD (#561), Gears 3 split-screen saves per player (#523), a Gears 2 crash when
  a texture pool had no object (#519, RTX 3050 report).

**New in 0.7.2:**
- **Depth of field: On - no blur** (all four games): a game's **Graphics** tab > **Depth of field**.
- **Camera shake (explosions): Off** (Gears 2): **Graphics** tab.
- **Look acceleration: Off** (Gears 3, Judgment): **Controls** tab.
- **Aim friction: Off** (Gears 3, Judgment, 0.7.3): **Controls** tab.
- **Versus bots on COG**, **COG bots' difficulty**, **Locust bots' difficulty** (Gears 2, 3, Judgment): **Gameplay**
  tab. Set the bot count in the game's lobby as usual; this says how many of them join COG (the rest join Locust).
  Versus matches you host only.
- **Public Horde stays open** (Gears 3, experimental, off by default): turn it on on the **Gameplay** tab.
- **Players: 3 or 4** (split screen, experimental; Gears 2's Horde, Gears 3, Judgment): **Gameplay** tab, one
  controller each. For Gears 1, choose 1 or 2 players for now.
- **Fast menu animations** (Gears 2): **Gameplay** tab.
- **Gold Lancer and Gold Hammerburst in Gears 3**: automatic when Gears 2's gold weapon download is installed in
  COGBox's Gears 2.

**Updating:** use the update button in COGBox, or unpack a new release over the old folder - your games, saves and
settings are kept.

## Linux and Steam Deck (experimental)

1. Unpack the COGBox `.7z` into your home folder (on a Steam Deck, in Desktop Mode).
2. In Steam: **Games > Add a Non-Steam Game**, set the file type to **All Files**, and pick `CogBox.exe`.
3. In its **Properties > Compatibility**, force **Proton Experimental** (or a recent Proton such as 11.0, or GE-Proton).
4. Start COGBox. It greys out what can't work under Proton, with the reason. On a Steam Deck, see
   **Recommended settings for Steam Deck** below.
   **Renderer:** since 0.6.8 the games run **DirectX 12** under Proton by default (through vkd3d-proton - smoother on
   the Steam Deck, and it gets every fix first). If DirectX 12 can't start on your PC, COGBox switches that game to
   Vulkan and starts it again by itself. You can choose either under **Graphics > Graphics API on Proton / Wine**.
5. Add your games with **Look for my games** or **Choose a folder...** (your Linux files are under `Z:`).

### Native Linux build (AppImage, experimental)

Since 0.7.2 there is also a native Linux build: `COGBox-linux-<version>-x86_64.AppImage` on the releases page. It has
the COGBox launcher and native Linux builds of the four games (Vulkan), so no Proton is needed. It needs **glibc 2.38
or newer**, **libstdc++ from GCC 13.2 or newer**, the system's **libcurl** and **OpenSSL (libcrypto)**, and **Vulkan
1.3**; we have only run this release's build in WSL so far, so treat it as experimental. Not in the Linux
build yet: frame generation, choosing the graphics card, controller rumble, crash reports and automatic router port opening (UPnP). Hosting needs the port
setting under **Hosting from Linux / Steam Deck** below. Start it from anywhere: it installs its program files, games and saves in
`~/.local/share/COGBox-linux`, or in the folder it sits in when that is a COGBox folder (to share its games and saves),
or where `COGBOX_HOME` points. It checks for updates at start (Settings: Check for
updates) and **Update** on the About tab replaces the AppImage with the new one. Settings in a game's
`native-extra-args.txt` take precedence over the launcher's. Problems: report them on GitHub as for Windows.

### Recommended settings for Steam Deck

COGBox no longer changes settings by itself on a Steam Deck (0.7.0). These are the settings we recommend. Set them on
each game's Graphics, Display and Controls tabs: Button prompt style, Keyboard and mouse and Frame generation count for
every game, the rest is kept per game.

| Setting | Recommended | Why |
|---|---|---|
| Graphics API | DirectX 12 | (needed for the next row) |
| Graphics API on Proton / Wine | Automatic (= DirectX 12) | smoother on the Deck; COGBox moves a game to Vulkan by itself if DirectX 12 can't start |
| Display mode | Borderless fullscreen | the Deck's own 1280x800 screen |
| Render resolution | 800p (Steam Deck) | the whole 1280x800 screen in its 16:10 shape (Aspect ratio: Auto) |
| Anti-aliasing | SMAA (or FSR) | |
| Frame generation | Off | |
| Shadow detail | Performance | wins back the extra work of 800p in busy scenes (Gears 2, Gears 3, Judgment) |
| Frame rate limit | 60 (or 40 / 45) | 40 on the LCD Deck with its screen at 40 Hz, 45 on the OLED Deck with its screen at 45 Hz (Steam's Performance menu); leave Steam's own frame limiter off |
| Button prompt style | Steam Deck / Steam Controller | |
| Keyboard and mouse (Gears layout) | Off | play with the Deck's controls |

For longer battery life: 720p (original) instead of 800p, 40 / 45 fps, and Dynamic shadows off (Gears 2, Gears 3, Judgment).

Shaders are built as each game first draws them and kept; after a graphics driver update, **Prepare all shaders now**
on the Graphics tab builds the ones your play has saved in one go.

**Hosting from Linux / Steam Deck:** the games host System Link on network port 1000, and Linux only lets
administrator programs use ports below 1024, so without the step below a game hosted on Linux can't be joined (joining
a game hosted elsewhere works either way). Players have confirmed that this command lets Linux / Proton host (GitHub
#434). In a terminal (on a Steam Deck: Desktop Mode, Konsole; `sudo` needs a password set with `passwd` first):

    sudo sysctl -w net.ipv4.ip_unprivileged_port_start=1000

This lasts until the next restart. It lets any program on the PC use ports 1000-1023 without administrator rights.
To keep it after a restart, save it as a setting file (once):

    echo 'net.ipv4.ip_unprivileged_port_start=1000' | sudo tee /etc/sysctl.d/99-cogbox-hosting.conf

## Mac (CrossOver, experimental)

Players run COGBox on a Mac with Apple Silicon through CrossOver (community-tested; we have no Mac to test on). The
games need DirectX 12 (leave COGBox's Graphics API on DirectX 12 - Vulkan does not work there). In CrossOver 26, if a game doesn't start with the bottle's Graphics set to Auto, set it to D3DMetal and start it again; please include your CrossOver version and that setting in a report. If you hear a constant heavy bass hum (in the games and the launcher's music), open
**Audio MIDI Setup** on the Mac and set your output device to **96,000 Hz** (or 88,200 Hz): at 44,100 or 48,000 Hz
CrossOver's audio adds the hum (found by L33tRonin, GitHub #261).

## If something goes wrong

When a game closes unexpectedly, COGBox explains what happened and offers a **problem report** - one zip with the log,
your settings and your PC's specs (no saves or game files, and your Windows user name removed). Nothing is sent by
itself: open a [ticket on GitHub](https://github.com/Shagg88/COGBox/issues), say what you were doing and attach the
zip.

For a stutter, a wrong picture or anything else that doesn't close the game: press **\\** (the screenshot key) the
moment it happens, keep playing or quit, then use **Make a problem report** in the launcher. Each press saves what the
game was doing over the last few seconds, so we can usually find the cause without asking you for more.

Common causes: a CPU older than about 2009 (no SSE4.2), an old graphics driver, or a different release of the game than the port is made for
(COGBox warns you when you add it).

**A game says its program is missing** (for example "gow2.exe is missing"): the game's program file is gone from its
folder - usually an antivirus quarantined it, or the unzip stopped early. Restore it from your antivirus's quarantine
(Windows Security > Virus & threat protection > Protection history), or unzip the same COGBox release again over the
folder; your games, saves and settings are kept.

**The game uses the wrong graphics card** (PCs with two or more): COGBox picks the card with the most video memory of
its own, and between cards with about as much, the one your monitor is plugged into - the same card for DirectX 12 and
Vulkan. To choose one yourself, open a game's **Graphics** tab and pick the card in the **Graphics card** list
(**Automatic** is the default); it applies to all four games. If the card you picked is no longer in the PC, COGBox says
so and the game picks automatically. If you prefer a file (or the list doesn't show your card), add a line naming part of
the card's name to `extra-args.txt` next to CogBox.exe (create the file if it isn't there), for example
`--gow2_graphics_card=4090`; remove the line to go back to automatic. The game's log lists every card it found.

**Gears 3 DLC missing at the main menu** (GitHub #283): with several DLC packages, Gears 3 sometimes opened only the
first one at start-up, so characters, skins or RAAM's Shadow didn't show. 0.6.2 changes what caused it, but it isn't
confirmed on a big DLC folder yet - if it still happens to you, please tell us on #283. Meanwhile:
- At the main menu, open **Options > Storage Location** and pick the storage: the game checks the DLC again and it all
  appears (needed after each start).
- Or load into anything, go back to the main menu and wait about 20 seconds.
- Remove duplicate packages: COGBox marks a DLC package whose contents are all in another one you have ("duplicate of
  ... - can be removed" on the game's About tab), and **Remove duplicates** removes them. Duplicates only give the game
  the same items twice (for example the same skin twice).

## Legal

- **No game files are included** - not in the download or the source. COGBox never downloads games.
- **Use your own, legally obtained copy**, copied from your own hardware. We don't help with or support pirated copies,
  cracks, repacks or copy-protection bypasses.
- COGBox is provided **as is, without warranty**; you're responsible for following the laws and licences that apply to
  you, including each game's licence agreement.

The full text, including takedown requests, is in [`LEGAL.md`](LEGAL.md); what COGBox stores and sends is in
[`PRIVACY.md`](PRIVACY.md). Want to help? See [`CONTRIBUTING.md`](CONTRIBUTING.md).

## Help us test

We need players to try COGBox on as many setups as possible, and to tell us what works as well as what doesn't:
- **Systems:** native Linux (the AppImage), Steam Deck / SteamOS, other Linux distributions through Proton, Mac
  (CrossOver), AMD and Intel graphics cards, Vulkan, older or low-end PCs, laptops, and ultrawide or high-refresh
  monitors.
- **Play:** whole campaigns in each game (does every chapter play to the end?), split screen with 2, 3 and 4 players,
  online matches (hosting and joining, Versus and Horde), System Link, and long sessions (sound, stutter, crashes
  after an hour or more).
- **Options:** anything marked experimental (Public Horde stays open, 3-4 player split screen,
  HDR, frame generation, DLSS / FSR), controllers (PlayStation, Switch, Steam Deck, keyboard and mouse) and mods / DLC.
- **Your own copy:** if your disc or title update shows as "untested", tell us whether it works.

Report on our [Discord](https://discord.gg/Y6qGbzBKQZ) or in a [GitHub issue](https://github.com/Shagg88/COGBox/issues),
with **Make a problem report** from the launcher if something went wrong.

## What's coming

Plans, not promises: upscaling at every render resolution (with a new Balanced mode), shader packs that cover every
chapter so first plays stutter less, better frame generation, multi-core rendering, more controllers and accessibility
options, and tested Linux / Steam Deck support.

## Community translations

- **Gears of War 2 in Brazilian Portuguese** - menus, subtitles and a full campaign dub by HubertFer and the
  Gears2-PTBR team: <https://github.com/Gears2-PTBR/Gears2-PTBR/releases> (their project; check that its version
  matches your COGBox version).

## Contributors

Thank you to everyone who has contributed code, translations, testing and tips (what each did is in the release notes):

- **Flippage**
- **KiltedKernel**
- **gmihaic**
- **legoliamneeson**
- **HubertFer**
- **Hevesi J.**
- **LenzTRO**
- **francoissubke-blip**
- **ripdajacker**

## Thank you

This project stands on the work of many open-source projects and communities:

- **[Xenia](https://xenia.jp)** and its **Canary** and **Edge** forks - years of open Xbox 360 research our renderer
  follows - and the **rexglue SDK**, the recompilation toolchain and runtime the ports are built with.
- **[SDL3](https://libsdl.org)**, **[Dear ImGui](https://github.com/ocornut/imgui)**,
  **[SMAA](https://github.com/iryoku/smaa)**, **[xxHash](https://github.com/Cyan4973/xxHash)**,
  **[miniz](https://github.com/richgel999/miniz)**, **[stb](https://github.com/nothings/stb)**, the
  **[DirectX Shader Compiler](https://github.com/microsoft/DirectXShaderCompiler)**, the
  **[Vulkan Headers](https://github.com/KhronosGroup/Vulkan-Headers)**, the **DirectX 12 Agility SDK** and
  **[NVIDIA FLIP](https://github.com/NVlabs/flip)**.
- **AMD FidelityFX** and **NVIDIA DLSS, Streamline and Reflex**.
- The **[LaunchBox Games Database](https://gamesdb.launchbox-app.com/)** and
  **[x360db](https://github.com/xenia-manager/x360db)** for box art and backgrounds.
- The **Gears community patches** (ultrawide by boma and TudorHorse) and
  **[Xenia Canary's game patches](https://github.com/xenia-canary/game-patches)** (illusion, boma), ported as switches.
- **PsychoV35** and **[RenoDX](https://github.com/clshortfuse/renodx)** by ShortFuse (with mqhaji's PsychoV35 edition),
  which Gears 2 and Gears 3's native HDR is built on.
- The **Anton**, **Barlow**, **Inter** and **Noto** fonts, the **[Font Awesome Free](https://fontawesome.com)** Discord / GitHub icons and **[Kenney Input Prompts](https://kenney.nl/assets/input-prompts)**.

If we've missed anyone, please open an issue and we'll add them.

## For developers

The ports are built with the rexglue SDK and clang, in four layers shared by every game: the Xbox 360 GPU (our
renderer), the console's D3D library, Unreal Engine 3, and each game. Each game has its own folder (`Gears1-Native`,
`Gears2-Native`, `Gears3-Native`, `GearsJ-Native`); `Gears2-Native` also holds the shared layers and the COGBox launcher
(`Gears2-Native/cogbox`). Building needs your own game copy - see [`docs/building.md`](docs/building.md).

## Licences

COGBox and the ports' own code are under the **MIT licence** ([`LICENSE`](LICENSE)).

**Using our code?** You're welcome to. If you use COGBox's code in your own project, please credit
**"COGBox by Shagg"** and link to <https://github.com/Shagg88/COGBox> in your readme or credits. (The MIT licence
already asks you to keep the copyright notice in copies of the code.)

Also used, each under its own licence: Xenia / Canary / Edge (BSD-3), the rexglue SDK (BSD-style), FFmpeg (LGPL-2.1+,
for XMA music and in-game audio), SDL3 (zlib), Dear ImGui (MIT), SMAA (MIT), PsychoV35 and RenoDX's HDR grading (MIT), xxHash (BSD-2), miniz (MIT), stb (MIT), the DirectX
Shader Compiler, the Vulkan Headers, AMD FidelityFX and Anti-Lag 2, NVIDIA DLSS, DLSS Frame Generation, Streamline (MIT) and
Reflex (NVIDIA RTX SDKs License / Reflex SDK licence), and the
Anton / Barlow / Inter fonts and the Font Awesome Free brands font (SIL OFL). Full texts are in [`THIRD_PARTY_NOTICES.md`](Gears2-Native/THIRD_PARTY_NOTICES.md)
and the release's `licenses` folder.

**Upscaling and frame generation credits** (text only, no vendor logos):
- NVIDIA® DLSS — Uses NVIDIA DLSS technology (the NVIDIA DLSS SDK, the NVIDIA Streamline SDK and the NVIDIA Reflex SDK).
  NVIDIA, GeForce RTX, DLSS and Reflex are trademarks of NVIDIA Corporation.
- AMD FidelityFX™ Super Resolution (FSR) — Uses AMD FidelityFX FSR technology (AMD FidelityFX SDK).
  AMD, FidelityFX and FSR are trademarks of Advanced Micro Devices, Inc.

What ships in the download, and under which terms (the last column is the path inside the release download; in this
repository the texts are in `Gears2-Native/THIRD_PARTY_NOTICES.md` and `Gears2-Native/cogbox/licenses/`):

| Component (shipped in the download) | Version | Licence | Text in the download |
|---|---|---|---|
| COGBox launcher and the ports' own code | 0.7.3.1 | MIT | `LICENSE.txt` |
| rexglue SDK runtime (`rexruntime.dll`, `rexgpu-xenos.dll`), derived from Xenia | 0.10.0-dev (bd833a2 + our patches) | BSD-3-Clause | `licenses\rexglue-sdk\` (+ its bundled libraries' licences) |
| Xenia / Canary / Edge code ported into the renderer | Canary a4ef31cdf, Edge f61c88877 | BSD-3-Clause | `licenses\Xenia-LICENSE.txt` |
| FFmpeg XMA decoder (`avcodec-63.dll`, `avutil-61.dll`; also linked into `rexruntime.dll`) | 9.0.2 (launcher); Xenia fork (runtime) | LGPL-2.1-or-later (not a GPL build) | `licenses\FFmpeg-NOTICE.txt`, `FFmpeg-LGPL-2.1.txt` |
| SDL3 (`SDL3.dll`) | 3.4.20 | zlib | `licenses\SDL3-LICENSE.txt` |
| Dear ImGui, miniz, stb (stb_image, stb_dxt), LZMA SDK 7z decoder | - | MIT / MIT / MIT or public domain / public domain | `licenses\` |
| SMAA, XeGTAO, modcore (KiltedKernel), native mouse look (gow2/gow3-recomp) | - | MIT / MIT / MIT / BSD-3-Clause | `licenses\Gears2-Native-THIRD_PARTY_NOTICES.md`, `licenses\modcore-LICENSE.txt` (in this repository: `Gears2-Native/THIRD_PARTY_NOTICES.md`) |
| PsychoV35 HDR tone mapping (Carlos Lopez / ShortFuse; self-contained edition by mqhaji) and RenoDX grading code (ShortFuse and the RenoDX contributors) - Gears 2 and Gears 3 native HDR | - | MIT / MIT | `PsychoV35-LICENSE.txt`, `RenoDX-Grading-LICENSE.txt` in the Gears 2 and Gears 3 folders' `licenses` |
| NVIDIA DLSS Super Resolution and Frame Generation (`nvngx_dlss.dll`, `nvngx_dlssg.dll`) | 310.9.16 | NVIDIA RTX SDKs License (v. March 14, 2024), proprietary | `licenses\NVIDIA-Streamline-DLSS-G-NOTICE.txt`, `licenses\dlss-sdk\` |
| NVIDIA Streamline (`sl.*.dll`) and Reflex | 2.14.16 | MIT (Streamline); NVIDIA Reflex SDK licence | `licenses\streamline-sdk\`, `licenses\streamline-release\` |
| AMD FidelityFX SDK: FSR upscaler, frame generation, loaders (DX12 and Vulkan) | SDK 2.4.0 (upscaler 4.1.2, FG 4.0.2) | AMD FidelityFX licence (binary-only redistribution) | `licenses\AMD-FidelityFX-SDK-LICENSE.md`, `licenses\fidelityfx-sdk\` |
| AMD Anti-Lag 2 (header only, no DLL) | 2.0.0a | MIT | `licenses\antilag2-sdk\` |
| Microsoft DirectX 12 Agility SDK (`D3D12Core.dll`) | 1.620.2 | Microsoft Software License Terms (redistributable) | `licenses\Microsoft-DirectX-redist-NOTICE.txt`, `licenses\agility-sdk-1.620.2\` |
| Microsoft DirectX Shader Compiler (`dxcompiler.dll`, `dxil.dll`) | 1.9.2609 | Microsoft Software License Terms (redistributable); LLVM / MIT parts | `licenses\Microsoft-DirectX-redist-NOTICE.txt`, `licenses\dxc-1.9.2609\` |
| Fonts: Anton, Barlow, Barlow Condensed, Inter 4.1, Noto Sans | - | SIL Open Font License 1.1 | `licenses\*-OFL.txt`, `assets\fonts\` |
| Font Awesome Free brands font (the launcher's Discord / GitHub icons, built into `CogBox.exe`) | 6.7.2 | SIL Open Font License 1.1 (font); icons CC BY 4.0 | `licenses\FontAwesome-Free-LICENSE.txt` |
| Kenney Input Prompts (button glyphs) | 1.5A | CC0 1.0 | `licenses\Kenney-Input-Prompts-LICENSE.txt` |
| Achievement chime (`assets\sounds\achievement.wav`) | - | made for COGBox, MIT | `LICENSE.txt` |

Not shipped: box art and backgrounds are downloaded by COGBox from the LaunchBox Games Database and the x360db archive only when you press UPDATE ART (see `licenses\LaunchBox-Games-Database-NOTICE.txt`); no game files are included.

This list is not legal advice; the licence texts in the `licenses` folder are what count.

No game content is included. "Gears of War" and "Xbox" are trademarks of Microsoft; this is an unofficial fan project.
