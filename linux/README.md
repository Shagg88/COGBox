# Linux build guide

How to build and install the native Linux builds of Gears of War, Gears of War 2 and Gears of War 3, plus the technical notes behind
them. Read the [main README](../README.md) first for an overview.

## Requirements

- **podman.** Everything builds inside a container: Void Linux with glibc 2.41, clang 21, DXC and MinGW. Pinning
  glibc to 2.41 keeps the binaries running on distributions older than the build host.
- **A COGBox install that already works under Proton** (launcher, games set up, title updates installed). The native
  builds go next to it.
- **Your own game executables, for the build only.** The recompiler generates the game's code from them. They are
  git-ignored and never committed:

  | Game | Put `default.xex` + `default.xexp` in | Version |
  |---|---|---|
  | Gears of War 2 | `Gears2-Native/game/tu6/patched/` | Title Update 6 |
  | Gears of War | `Gears1-Native/game/tu5/patched/` | disc 0.0.0.1 (title `4D5307D5`, media `76E9DF5B`) + Title Update 5 |
  | Gears of War 3 | `Gears3-Native/game/tu6/patched/` | disc 0.0.0.11 + Title Update 6 |

## Build

```bash
podman build -t cogbox-void-build -f linux/Containerfile.void linux/   # once
linux/setup-sdk.sh                                                      # once: rexglue SDK into linux/work/
linux/build.sh all                                                      # SDK + Gears 2
linux/build.sh gow1                                                     # Gears 1
linux/build.sh gow3                                                     # Gears 3
```

- `setup-sdk.sh` checks out rexglue-sdk at `bd833a2a` (the nightly COGBox 0.7.0 is built on). It then applies
  `sdk/rexglue-sdk.diff` (COGBox's 129 SDK patches plus the Linux changes, in one diff) and `sdk/ffmpeg.diff`. It
  also links `Gears2-Native/third_party/{rexglue-sdk,stb}`; Gears 1 shares that folder.
- The binaries end up in `Gears2-Native/build/linux-tu6/gow2` and `Gears1-Native/build/linux/gow1`.
- `MARCH_FLAGS` changes the CPU target. The default (`x86-64-v2 + AVX/FMA/F16C/BMI`) runs on AMD Piledriver and
  Zen.

### Launcher (`CogBox.exe`)

The launcher is built in the same container with MinGW. You also need the SDL3 MinGW development package
(`SDL3-devel-*-mingw`):

```bash
SDL3_DIR=<sdl3>/x86_64-w64-mingw32 COGBOX_NO_FFMPEG=1 Gears2-Native/cogbox/build-lf.sh
```

`COGBOX_NO_FFMPEG=1` leaves the launcher's library music out, because the XMA FFmpeg build isn't included here.

## Install

Copy the files into your existing COGBox folder:

```
<COGBox>/CogBox.exe                        <- Gears2-Native/cogbox/build/CogBox.exe
<COGBox>/Gears2/native/gow2                <- Gears2-Native/build/linux-tu6/gow2
<COGBox>/Gears2/native/lib/                <- librexruntime.so, librexgpu-xenos.so (from the SDK build), libdxcompiler.so
<COGBox>/Gears2/native/cogbox-native.sh    <- linux/runtime/cogbox-native.sh
<COGBox>/Gears2/native/native-extra-args.txt <- linux/runtime/native-extra-args.txt
<COGBox>/Gears1/native/...                 <- the same, with gow1 in place of gow2
<COGBox>/Gears3/native/...                 <- the same, with Gears3-Native/build/linux-tu6/gow3
```

Start COGBox as usual and press Play. If a game folder has `native/`, the launcher starts the native build; without
that folder nothing changes. `cogbox-native.sh` does the following before starting the game:

- runs whichever game binary is in its folder;
- clears the Proton environment and puts `lib/` on `LD_LIBRARY_PATH`;
- turns off the lsfg-vk layer (`FG_ON=1` keeps it on);
- adds the options from `native-extra-args.txt`;
- uses `gamemoderun` when it's installed.

## Technical notes

### Texture streaming

Measured with `perf` (on a frame-pointer build) on the render thread, during bursts of 100–260 new textures in one
frame:

- About 60% of the time went to copying guest memory into the upload ring, done only by the render thread.
- About 29% went to `CreateTexture` walking the free list (a `std::map`) of every 64 MB texture block.

Fixes:

- **`gow2_renderer_vulkan_copy_threads=N`.** Copies of 16 KB or more are split into 64 KB pieces and handed to N
  worker threads (`VkGuestCopyN`). `Submit()` waits for all of them before `vkQueueSubmit2`.
- **`max_free` per block.** The allocator skips blocks that can't fit the texture without walking their free list.
- **`gow2_renderer_vulkan_ring_sysmem`.** Puts the upload ring in cached system RAM instead of the 256 MB BAR. It made
  no measurable difference on its own.

Results on the FX-6300, same route: in-game frames over 33 ms went from 159 to 4, frames over 50 ms from 75 to 0, and
texture bursts longer than a frame from 129 to 0 (out of 2,823 loads).

Tried and dropped: **`VK_EXT_external_memory_host`** (`tools/hostimport.c`). RADV won't import the guest memory,
because it's a shared `shm` mapping. Even with anonymous memory, every `mprotect` after the import costs about
0.1 ms.

### Gears 1 occlusion queries

Upstream never passes `--gow2_renderer_queries=strict` to Gears 1 because the game froze on its title screen. The
cause:

- Gears 1's older XDK marks an end report as pending in its **first** half: Total and ZFail hold `EDFEFFFF`, ZPass
  holds 0.
- `SampleCounts::Pending()` only looked at ZPass, so the strict path never wrote an answer.
- The game then waited for that answer forever, in `sub_825BA700`.

The fix in `layer0_xenos/include/xenos/renderer/queries.h`:

- `Pending()` also accepts the first-half marker.
- `WriteAnswer()` writes the half that held the marker last, so the game sees the full answer when it wakes.

The launcher now turns strict queries on for the native Gears 1. Heavy scenes drop from about 3,900 draws per frame
to 500–1,600, and renderer CPU time from 19–20 ms to 5–12 ms per frame.

### Gears 3 frame rate (open)

On the FX-6300 + RX 580 test PC, Gears 3 settles at about 18.2 ms per frame (about 55 FPS), and the stock COGBox
under Proton does the same. Changing the settings doesn't move it:

| Settings | Frame time | GPU | Renderer CPU |
|---|---|---|---|
| 1080p, everything on | 18.2–18.6 ms | 15.6–17.7 ms | 12–13 ms |
| 900p, no dynamic shadows | 18.1 ms | 9.7 ms | 8 ms |

No thread is saturated: the renderer works about 59% of the time and the game's main thread about 43%. The likely
limit is the chain of waits between the game's threads and the renderer. These were tried and didn't help:
`--gow2_renderer_frames_in_flight=2`, `--gow2_pm4_swap_ahead=1`, and 900p (900p costs more because EDRAM transfers
almost double at that scale). The FSR frame generation option has no effect on the native build: it needs the
Windows FidelityFX DLLs, and the launcher still halves the engine cap expecting it, so keep it off.

## Measuring

| What | How |
|---|---|
| Measurement build | `EXTRA_FLAGS="-fno-omit-frame-pointer -mno-omit-leaf-frame-pointer" BUILD_SUFFIX=-fp linux/build.sh game` (or `gow1`) |
| Diagnostics | Add `--gow2_hitch_report_ms=30 --gow2_renderer_cpu_split=1 --gow2_texture_phase_log_ms=15` to `native-extra-args.txt` |
| Profile | `perf record -e cpu-clock -F 1999 --call-graph fp -k CLOCK_REALTIME -t <tid>`. Use the busiest thread named "GPU Commands". |
| Texture bursts | `tools/texperf.py <game log> <perf.data>` lines the samples up with the texture bursts in the log. |
| Per-function timing | `tools/frida-hitch*.js` (Frida). The addresses only match the exact binary they were taken from. |
