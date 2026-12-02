# COGBox-linux

**Native Linux builds of Gears of War, Gears of War 2, Gears of War 3 and Judgment**, based on [COGBox](https://github.com/Shagg88/COGBox) by
Shagg: static recompilations of the Xbox 360 games, running on Vulkan with no Wine or Proton between the game and
your system.

| Game | Status |
|---|---|
| Gears of War | Native Linux, 60 FPS with real occlusion culling |
| Gears of War 2 | Native Linux, 60 FPS, no new-area texture stutter |
| Gears of War 3 | Native Linux, about 55 FPS on the test PC (limited by the RX 580 at 1080p) |
| Judgment | Native Linux (new): about 56 FPS in gameplay on the test PC, limited by the GPU at 1080p with high shadows |

Based on COGBox 0.7.1. Tested on an AMD FX-6300 + Radeon RX 580 (Mesa RADV, no ReBAR) on Void Linux. Other hardware
hasn't been tested yet.

> [!IMPORTANT]
> Unofficial fork, **not supported by Shagg or the COGBox team**: please don't report Linux problems upstream.
> Open an [issue here](https://github.com/deadlynch/COGBox-linux/issues) instead.
> You need your own copy of each game and its title update. No game files are in this repository, ever.

## Download

**[Latest release](https://github.com/deadlynch/COGBox-linux/releases/latest)**: `COGBox-linux-…-x86_64.AppImage`, one
file with the COGBox launcher **ported to Linux** and the native Gears 1, 2, 3 and Judgment. No Proton, no Wine.

```bash
chmod +x COGBox-linux-*.AppImage && ./COGBox-linux-*.AppImage
```

- **Already have COGBox (Proton)?** Put the AppImage in your COGBox folder and open it from there. It uses your games,
  saves and settings, and Proton keeps working with that folder.
- Otherwise your data goes to `~/.local/share/COGBox-linux` (or `COGBOX_HOME`).
- It needs glibc 2.41+, an AVX/FMA CPU, Vulkan and libcurl. See the release notes for the details and what's been tested.

## How it works

COGBox has two parts: the **launcher**, which sets each game up (game files, title update, settings, saves, mods),
and the **game** itself. This fork changes them like this:

- **The game runs natively on Linux.** The recompiled game, the renderer and the rexglue runtime are built as Linux
  ELF binaries, so they talk to Vulkan and your GPU driver directly.
- **The launcher runs natively too.** It's COGBox's own launcher, with the same UI, settings and fixes, built on
  Linux against a small Win32 compatibility layer (`linux/launcher/win32`) in the way Wine works, but covering only
  what the launcher uses. It starts the native games directly. Details: [linux/appimage/README.md](linux/appimage/README.md).
- **Proton is still an option.** If you use COGBox through Proton, the Windows launcher in this fork starts the
  native games too (the add-on in [linux/package](linux/package/INSTALL.md); no release ships it now).

## What this fork adds

- **Linux port** of the shared renderer (`Gears2-Native/src/layer0_xenos`) and the Gears 1 / 2 / 3 / Judgment game code:
  Win32 shims, DXC loaded from `libdxcompiler.so`, `/` paths and Linux replacements for the Windows-only developer
  tools.
- **Texture streaming without stutter.** When the game enters a new area it can load 100–260 textures in a single
  frame. Two changes keep that inside a 60 FPS frame:
  - the guest-to-GPU copies run on worker threads (`gow2_renderer_vulkan_copy_threads`) instead of the render thread;
  - the texture-memory allocator skips full blocks instead of scanning all of them.

  Measured on the FX-6300: in-game frames over 50 ms went from 75 to 0.
- **Real occlusion culling in Gears 1.** Upstream turns occlusion queries off for Gears 1 because the game froze on
  the title screen. The cause: Gears 1's older XDK marks a query as pending in a different part of the report than
  the later games do, so the renderer never answered it. With that fixed, heavy scenes drop from about 3,900 draws
  per frame to 500–1,600, and the frame rate stays at 60 FPS where it used to fall to about 45.
- **Networking that works on Linux.** Gears 2 opens a local network session on UDP port 1000 for every campaign, and
  Linux refuses ports below 1024 to normal users. The socket was moved to another port, but the session kept sending
  to 1000, so a new campaign failed with a network error and loaded into a black, empty world. Packets the machine
  sends to itself now reach the real port.

  Also translated:
  - socket errors, to the Winsock codes the games expect;
  - socket options and ioctls, to Linux's numbering.
- **Online play through the COGBox server, natively.** COGBox's online code had only a Windows version. The Linux one
  now covers:
  - the server connection (HTTPS and the signaling WebSocket, over libcurl);
  - the TCP tunnel to other players;
  - the list of this PC's LAN addresses.

  Several Linux-only socket problems kept a match from starting: `select` never saw the game's sockets, a TCP connect
  in progress came back as a failure, SIGPIPE killed the host when a player's handshake connection closed, and the
  replacement for port 1000 changed every time the game reopened the socket. Tested: a Gears 2 match between two Linux
  PCs, one hosting and one joining through the Social tab.

  The launcher sends requests to the server the way Windows does (joining a listed match failed with
  "Unsupported Media Type"), and its links and problem reports point to this fork.
- **Cheaper memory-watch faults on Linux.** The renderer watches guest memory pages, and each access to one is a page
  fault. To recheck a page, the SDK read and parsed the whole `/proc/self/maps` (about 1,700 lines), where Windows
  makes one cheap call. Read faults now go to the watches first, like write faults already did, and the remaining
  lookups use a small parser that stops at the right line. That cost went from about 5% of the game thread to 0.1%.
- **No movement judder in Gears 3.** Moving, sideways above all, the player looked pushed back into place twice a
  second. Gears 3 lets you pick a path at a fork with the mouse; to know when that screen opens, it looks through
  tens of thousands of game objects every 15 frames. On Linux each of those reads was a separate kernel call
  (Windows reads them almost for free), so one frame in 15 took about 30 ms more and the game moved the player a
  double step in it. The reads now go to the kernel up to 1,024 at a time, as safely as before. Measured on a Radeon
  680M: 35–37 slow frames in every 600 went down to 0–2.
- **Less CPU spent waiting in the renderer.** The Linux build had no GPU-completion event, so the renderer checked for
  finished GPU work every millisecond, and Gears 3's and Judgment's game thread spun while it waited for the GPU. Both now
  sleep until the GPU signals. Gears 3 on the FX-6300 went from about 295% to 195% CPU at the same FPS; on the Ryzen
  laptop's APU, which shares its power between the CPU and the GPU, it went from about 27 to about 32 FPS.
- **Windows-only paths audited for Linux.** A review of every Windows-only branch (renderer, games, runtime) found more
  of the same:
  - the runtime's timer queue spun and slept 1 ms at a time (about a quarter of a core in Gears 1 on the Ryzen laptop)
    and now waits for the exact deadline;
  - a guest `Sleep(0)` slept ~150 µs instead of yielding, because of a constant that is -1 on Windows and 8 on Linux;
  - an event or semaphore signal woke every waiting thread instead of one, and every guest clock read could sleep on
    a mutex;
  - the timer slack is 1 ns instead of Linux's 50 µs;
  - thread priorities were Windows-only: the render thread is now raised, and the background shader work is lowered
    while you play, relative to the game's own priority;
  - more object-table scans read in batches: a 200–700 ms hitch when a player joined online (Gears 1/2, Judgment),
    others after a checkpoint and on the first class lookup;
  - a laptop with two GPUs now uses the discrete one, as on Windows;
  - fixed on Linux: the mouse wheel skips empty weapon slots, the split-screen pause gate, button prompts that follow
    the connected pad (PlayStation, Steam Deck), and the freeze watchdog no longer crashes on an unmapped page.
- **AMD FSR on Linux, 1.0 and 3.1.**
  - **FSR 1.0** ("Upscaling filter: AMD FSR 1.0"): edge-adaptive upscaling (EASU) plus its sharpening (RCAS) wherever
    the picture is enlarged to the window, any GPU. On a Ryzen laptop (Radeon 680M), Gears 3 at 720p with FSR 1.0 ran
    at 46 FPS against 29 at 1080p.
  - **FSR 3.1** (Anti-aliasing: FSR): AMD's temporal upscaler, from AMD's FidelityFX SDK 1.1.4 sources (MIT) built for
    Linux as `libamd_fidelityfx_vk.so` — AMD ships that library for Windows only. The build kit is in
    [linux/ffx_linux](linux/ffx_linux) (from NX2navi and xplane-fsr3), with a fix for AMD GPUs: AMD's Vulkan backend
    called functions of extensions the GPU offers but the game didn't enable (a crash on RADV). Tested: Gears 3 on a
    Radeon 680M. FSR 4 and frame generation are not there yet.
- **The launcher is ported to Linux** (AppImage) and starts the native builds. It lists only what works natively:
  the DirectX 12, FSR / DLSS, frame generation and other Windows-only options are left out. Vsync is there: on Vulkan it
  switches off the tearing present mode. It adds games, title
  updates and DLC from a `.zip` too, and the upstream update check is off.

## Build and install

The full guide is in **[linux/README.md](linux/README.md)**: the build container, the patched rexglue SDK, building
each game and the launcher, and where each file goes. In short:

```bash
podman build -t cogbox-void-build -f linux/Containerfile.void linux/
linux/setup-sdk.sh
linux/build.sh all     # SDK + Gears 2
linux/build.sh gow1    # Gears 1
linux/build.sh gow3    # Gears 3
```

## Credits and license

COGBox, the recompilations and the renderer are the work of **Shagg** and the COGBox contributors, released under the
MIT license ([LICENSE](LICENSE)). The original project README is kept in
[docs/README-COGBox-upstream.md](docs/README-COGBox-upstream.md), and [LEGAL.md](LEGAL.md) applies to this fork as
well. Built on the [rexglue SDK](https://github.com/rexglue/rexglue-sdk).

*Gears of War* and *Xbox 360* are trademarks of Microsoft. This is an unofficial, non-commercial fan project. It isn't
affiliated with Microsoft, Epic Games or The Coalition.
