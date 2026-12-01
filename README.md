# COGBox-linux

**Native Linux builds of Gears of War, Gears of War 2 and Gears of War 3**, based on [COGBox](https://github.com/Shagg88/COGBox) by
Shagg: static recompilations of the Xbox 360 games, running on Vulkan with no Wine or Proton between the game and
your system.

| Game | Status |
|---|---|
| Gears of War | Native Linux, 60 FPS with real occlusion culling |
| Gears of War 2 | Native Linux, 60 FPS, no new-area texture stutter |
| Gears of War 3 | Native Linux, about 55 FPS on the test PC (same as through Proton; investigation open) |
| Judgment | Not ported yet (runs through Proton with the stock COGBox) |

Tested on an AMD FX-6300 + Radeon RX 580 (Mesa RADV, no ReBAR) on Void Linux. Other hardware hasn't been tested yet.

> [!IMPORTANT]
> Unofficial fork, **not supported by Shagg or the COGBox team**: please don't report Linux problems upstream.
> Open an [issue here](https://github.com/deadlynch/COGBox-linux/issues) instead.
> You need your own copy of each game and its title update. No game files are in this repository, ever.

## Download

**New: [AppImage pre-release](https://github.com/deadlynch/COGBox-linux/releases/tag/v0.7.0-linux.2)**. The COGBox
launcher ported to Linux plus native Gears 1, 2 and 3 in one file: no Proton, no Wine. It's experimental, so read its
notes first.


**[Latest release](https://github.com/deadlynch/COGBox-linux/releases/latest)**: a `.tar.zst` add-on that you extract
into an existing COGBox 0.7.0 folder that already runs through Proton. `install.sh` (in the archive) checks the
requirements and installs (`--check`, `--uninstall`); `INSTALL.md` has the details. It needs glibc 2.41+ and a CPU with
AVX/FMA.

> This add-on is a **stopgap**: setup still goes through the Windows launcher under Proton. A self-contained
> **AppImage** with the COGBox launcher ported to Linux (no Proton, no Wine) is planned and will replace it.

## How it works

COGBox has two parts: the **launcher**, which sets each game up (game files, title update, settings, saves, mods),
and the **game** itself. This fork changes them like this:

- **The game runs natively on Linux.** The recompiled game, the renderer and the rexglue runtime are built as Linux
  ELF binaries, so they talk to Vulkan and your GPU driver directly.
- **The launcher is still COGBox's own launcher.** It's a Windows program, so it starts under Proton. When it finds
  a native build in `<game folder>/native/`, it starts that build directly through Wine's `__wine_unix_spawnvp` and
  hands over all the settings it prepared. Proton is only there for the launcher: once the game starts, Proton is no
  longer involved.

## What this fork adds

- **Linux port** of the shared renderer (`Gears2-Native/src/layer0_xenos`) and the Gears 1 / 2 / 3 game code:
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
- **The launcher starts the native builds** and greys out the DirectX 12 options for them, since they only run on
  Vulkan.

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
