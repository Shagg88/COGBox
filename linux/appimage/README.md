# COGBox-linux AppImage (work in progress, branch `launcher`)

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
linux/appimage/build.sh 0.7.1-linux.1 <COGBox 0.7.1 release, extracted>   # -> work/AppDir + work/COGBox-linux.squashfs
linux/appimage/package.sh 0.7.1-linux.1                                   # runtime + squashfs -> the .AppImage
```

`build.sh` takes the upstream COGBox release files (0.7.1). It leaves out everything Windows-specific: the exes, the DLLs,
`shared/` and `SHA256SUMS.txt`. Each `port/gowN.exe` is a link to the native binary, because the launcher reads from it
which options the game has. `package.sh` downloads AppImage's official type2 runtime and puts it in front of the image.

## At run time

`AppRun` copies the program files once per version into `~/.local/share/COGBox-linux` (or `$COGBOX_HOME`) and starts the
launcher from there, since the launcher keeps settings, saves and installed games beside itself.

- On a new version, the program files are replaced. Saves, settings, games and an edited `native-extra-args.txt` are
  kept.
- `COGBOX_HOME=~/Games/COGBox ./COGBox-linux.AppImage` uses an existing COGBox folder. The Windows game exes there are
  never replaced, so Proton keeps working with that folder too.

## Status (2026-12-01)

Tested on the FX-6300 + RX 580 PC:

- the launcher UI in pt-BR, with covers and play time;
- the first-run screen in a fresh folder;
- `--play` for Gears 1, 2 and 3, from the binary and from the AppDir: the native game starts and renders, and the
  launcher sees it end;
- an existing folder keeps its Windows exes.

Not tested yet:

- adding a game from scratch (ISO / title update) through the UI;
- the folder dialogs;
- downloading box art and achievements (HTTP through curl);
- online play;
- mods / Fabricator;
- the problem report.

Not done yet:

- **DLSS** on Linux, through NVIDIA's Linux NGX SDK (to be tested by an NVIDIA user);
- **Reflex** (`VK_NV_low_latency2`);
- launcher music (FFmpeg XMA);
- Judgment.
