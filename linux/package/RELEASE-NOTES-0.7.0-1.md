> [!WARNING]
> **This release is a stopgap.** The games run natively, but setup still goes through the **Windows COGBox launcher
> under Proton**. Coming next: a self-contained **AppImage** with the COGBox launcher **ported to Linux**: the same
> launcher, NVIDIA options kept, no Proton, no Wine. It will replace this add-on.

First release of **COGBox-linux**: native Linux builds (Vulkan, no Wine or Proton for the game) of **Gears of War**, **Gears of War 2** and **Gears of War 3**, as an add-on for an existing **COGBox 0.7.0** install that runs through Proton.

### What's in it
- `CogBox.exe`: the COGBox launcher with native-build support. It starts `<game>/native/` directly. The update check is off, and so is frame generation (its libraries are Windows-only).
- `Gears1/native`, `Gears2/native`, `Gears3/native`: the native games, the rexglue runtime and `libdxcompiler.so`.
- `install.sh`: checks the requirements, finds your COGBox folder, backs up `CogBox.exe` and installs (`--check`, `--uninstall`).
- `INSTALL.md`: requirements and how to install, with or without the script. **Read it first.**

### Highlights
- **Gears of War 2**: 60 FPS, no new-area texture stutter. Frames over 50 ms went from 75 to 0 on the test PC.
- **Gears of War**: 60 FPS with real occlusion culling. Upstream left it off because the title screen froze; the cause is fixed here and sent upstream as Shagg88/COGBox#532.
- **Gears of War 3**: about 55 FPS on the test PC, the same as through Proton. The cause is still being investigated.

### Quick start
```bash
tar -xf COGBox-linux-native-0.7.0-1.tar.zst
cd COGBox-linux-native
./install.sh --check    # look first
./install.sh            # then install
```

### Requirements (short)
- COGBox 0.7.0 already working through Proton, with your own games and title updates. **No game files are included.**
- A CPU with AVX, FMA, F16C and BMI, and **glibc 2.41+**.
- A Vulkan driver.

### Known limits
- **DLSS, Reflex and frame generation** aren't in the native builds yet. Frame generation (AMD and NVIDIA) needs Windows-only libraries; DLSS (NVIDIA ships a Linux SDK) and Reflex (`VK_NV_low_latency2`) are planned for the AppImage.
- **The update check is off**: an upstream update would replace this launcher. New versions come from this releases page.
- **Gears of War: Judgment** isn't ported yet.

Tested only on an AMD FX-6300 + Radeon RX 580 (Mesa RADV) on Void Linux. NVIDIA and Intel are untested.

Unofficial fan project, not supported by Shagg or the COGBox team. Please report problems in this repository's issues.

🤖 Generated with [Claude Code](https://claude.com/claude-code)
