# COGBox-linux AppImage

One file with the **COGBox launcher ported to Linux** and the native Gears of War 1, 2 and 3. No Proton, no Wine.

## How the launcher was ported

The launcher (`Gears2-Native/cogbox/src`, ~29k lines) is written against the Win32 API. Instead of rewriting it, it is
built on Linux against a small Win32 layer, `linux/launcher/win32/`, the way Wine works but only for what the launcher
uses:

- **Files.** Paths are converted at the API boundary: `\` becomes `/` and `Z:\` becomes `/`. A path that doesn't exist
  is looked up case-insensitively, as Wine does. Junctions become symbolic links.
- **Processes and threads.** `posix_spawn`, `/proc` and pthreads.
- **Network and hashing.** WinHTTP goes through libcurl, bcrypt through OpenSSL.
- **`ntdll.dll`.** The layer answers `wine_get_version` and `__wine_unix_spawnvp` the way Proton does, so the launcher
  takes the same Linux path it already takes under Proton, the one the native games were tested with.
- **What isn't there.** Registry, Authenticode, DXGI and COM fail the way they would on a Windows without them, and the
  launcher's own fallbacks take over.

The changes to upstream code are few and sit behind `COGBOX_WIN32_SHIM`:

- `join()` builds Linux paths;
- `cogbox_fspath()` builds the paths passed to `std::filesystem`;
- the folder and file dialogs use zenity or kdialog;
- shortcuts are `.desktop` files.

These modules are replaced by stubs in `linux_stubs.cpp`:

- crash minidumps (Windows-only);
- self-update (it would install the Windows launcher);
- the custom DLSS DLL (a Windows DLL).

## Build

```bash
MOUNT_ROOT=$HOME/Projetos/cogbox-linux linux/launcher/build.sh             # -> Gears2-Native/cogbox/build-linux/CogBox
linux/appimage/build.sh 0.7.1-linux.10 <COGBox 0.7.1 release, extracted>  # -> work/AppDir + work/COGBox-linux.squashfs
linux/appimage/package.sh 0.7.1-linux.10                                  # runtime + squashfs -> the .AppImage
```

`build.sh` takes the upstream COGBox release files (0.7.1). It leaves out everything Windows-specific: the exes, the DLLs,
`shared/` and `SHA256SUMS.txt`. Each `port/gowN.exe` is a link to the native binary, because the launcher reads from it
which options the game has. `package.sh` downloads AppImage's official type2 runtime and puts it in front of the image.

The bundled `libSDL3.so.0` links `libdecor-0.so.0` directly, so `build.sh` ships that too (from the build container).

## Requirements

- **glibc 2.38 or newer** and libstdc++ from GCC 13.2 or newer (`GLIBCXX_3.4.32`): Ubuntu 24.04, Fedora 39, Debian 13,
  SteamOS 3.7 (Steam Deck) or newer, and current Arch-based distributions. Ubuntu 22.04, Debian 12, openSUSE Leap 15
  and RHEL 9 are too old.
- A Vulkan driver (Mesa or NVIDIA).
- **NixOS:** run it with `appimage-run`, or set `programs.appimage.enable = true;` and `programs.appimage.binfmt = true;`.
  NixOS needs this for every AppImage.

## At run time

`AppRun` copies the program files once per version into `~/.local/share/COGBox-linux` (or `$COGBOX_HOME`) and starts the
launcher from there, since the launcher keeps settings, saves and installed games beside itself. The libraries in
`usr/lib` (SDL3, libdecor) are copied on every start, so a fix that keeps the version number still reaches existing
installs.

- On a new version, the program files are replaced. Saves, settings, games and an edited `native-extra-args.txt` are
  kept.
- `COGBOX_HOME=~/Games/COGBox ./COGBox-linux.AppImage` uses an existing COGBox folder. The Windows game exes there are
  never replaced, so Proton keeps working with that folder too.

## Status (0.7.1-linux.10, 2026-12-02)

New in linux.10:

- **Ultrawide works on Linux.** Gears 2 and Gears 3 crashed on start with Ultrawide on (`Unhandled guest access
  violation: write of guest 0x821D55A0`): the aspect constant in `.rdata` was unlocked only with `VirtualProtect`.
  Judgment kept 16:9 silently (`mprotect` needs a page-aligned start). All four games now go through
  `rex::memory::Protect` with a page-aligned range; tested at 3440:1440 in each.
- **libdecor bundled.** The launcher failed to start where `libdecor` isn't installed (reported on NixOS).

Tested up to linux.9:

Tested on an FX-6300 + RX 580 PC and a Ryzen laptop with a Radeon 680M:

- the launcher UI in pt-BR, with covers and play time, and the first-run screen in a fresh folder;
- all four games start from the launcher and play: Gears 1, 2, 3 and Judgment;
- online play through the COGBox server: a Gears 2 match between two Linux PCs (one hosting, one joining from the
  Social tab), and joining a public match with the DLC;
- adding DLC from a `.zip` (Gears 2's All Fronts Collection);
- updating over an existing folder, with the launcher running, keeping saves, settings and edited options;
- a COGBox folder copied to another PC and another GPU: it keeps its recorded shader pipelines.
- AMD FSR 1.0 (upscaling filter) and FSR 3.1 (`libamd_fidelityfx_vk.so`, built with `linux/ffx_linux`), Gears 3 on
  the Ryzen laptop (Radeon 680M);
- Vsync in the launcher natively (Vulkan present mode without tearing), Gears 2 on the Ryzen laptop;
- all four games after the Windows-only-path audit (runtime timers, events, thread priorities), on the Ryzen laptop;
- Gears 3 movement without the twice-a-second judder, measured with the engine tick log (`--gow3_tick_log`, now on
  Linux too).

Not tested yet:

- adding a game from scratch (ISO / title update) through the UI;
- online play against a Windows player, and System Link between two PCs;
- mods / Fabricator;
- the problem report.

Not done yet:

- **DLSS** on Linux, through NVIDIA's Linux NGX SDK (to be tested by an NVIDIA user);
- **Reflex** (`VK_NV_low_latency2`);
- launcher music (FFmpeg XMA);
- hosting System Link for another PC without allowing port 1000 (`net.ipv4.ip_unprivileged_port_start`).
