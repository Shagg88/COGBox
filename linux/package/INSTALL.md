# COGBox-linux: native Linux builds for COGBox

This package adds **native Linux builds** of Gears of War, Gears of War 2 and Gears of War 3 to an existing **COGBox
0.7.0** install that already works through Proton. The COGBox launcher keeps running under Proton; when you press
Play, it starts the native Linux game directly, with no Wine or Proton in between.

> **This package is a stopgap.** It still needs the Windows COGBox launcher running under Proton. A self-contained
> **AppImage** with a native Linux launcher (no Proton, no Wine) is planned and will replace it.

Source and releases: https://github.com/Shagg88/COGBox (the native Linux build was started by deadlynch in
https://github.com/deadlynch/COGBox-linux and is now part of COGBox; pull requests are welcome there).

## Requirements

- **COGBox 0.7.0 working through Proton**, with your games added (your own discs and title updates). This package has
  no game files.
- **CPU with AVX, FMA, F16C and BMI**: AMD FX (Piledriver) / Ryzen, Intel Haswell (4th gen) or newer.
- **glibc 2.41 or newer** (`ldd --version`): Arch, CachyOS, Fedora 42+, Ubuntu 25.04+, Void, current SteamOS. Ubuntu
  24.04 / Debian 12 are too old.
- A **Vulkan** driver. Tested on Mesa RADV (Radeon RX 580). Not tested on NVIDIA or Intel yet.

## Install with the script (recommended)

```bash
./install.sh --check      # requirements and your COGBox folder, changes nothing
./install.sh              # finds your COGBox folder, backs up CogBox.exe and installs
./install.sh /path/to/COGBox   # if it can't find the folder
./install.sh --uninstall  # back to the Windows builds (restores CogBox.exe.orig)
```

It checks glibc, the CPU, Vulkan, gamemode and the COGBox version, and it refuses to install while COGBox or a game is
running. If you changed `native-extra-args.txt`, your copy is kept as `native-extra-args.txt.yours`.

## Install by hand

1. Close COGBox.
2. Back up your COGBox folder's `CogBox.exe` (for example, rename it to `CogBox.exe.orig`).
3. Extract this archive **into your COGBox folder**, so that `CogBox.exe` and the `Gears1`, `Gears2` and `Gears3`
   folders merge with the ones already there. Only `CogBox.exe` is replaced; the rest is new (`<game>/native/`).
4. Start COGBox through Proton as usual and press Play. The game's log (`<game>/logs/<date>/args.txt`) shows
   `launcher: native Linux build`.

To go back to the Windows builds, delete the `native` folder inside the game folder (or all three) and restore
`CogBox.exe.orig`.

## Notes

- **The update check is off** in this launcher, because an update from upstream would replace it and turn the
  native builds off. New versions of this package come from the releases page above.
- **Frame generation isn't available** in the native builds (its AMD and NVIDIA libraries are Windows-only); the
  launcher greys it out.
- **DLSS and Reflex** aren't in the native builds yet.
- **Gears of War 3** holds at about 55 FPS on the test PC (FX-6300 + RX 580), the same as through Proton. Gears 1 and
  2 hold at 60.
- The first launch of each game builds its shader cache, so expect some stutter for the first minutes.
- Per-game options for the native build are in `<game>/native/native-extra-args.txt`. `FG_ON=1` in the environment
  turns the lsfg-vk layer back on.

## Licenses

COGBox and the recompilations are by Shagg and the COGBox contributors (MIT, `licenses/COGBox-LICENSE.txt`). The DirectX
Shader Compiler (`libdxcompiler.so`) is under its own license in `licenses/`. *Gears of War* is a trademark of
Microsoft. This is an unofficial fan project, not affiliated with Microsoft, Epic Games or The Coalition.
