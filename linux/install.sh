#!/bin/bash
# COGBox-linux installer: adds the native Linux builds in this package to an existing COGBox folder.
#   ./install.sh [COGBox folder]     check requirements, back up CogBox.exe, install
#   ./install.sh --check [folder]    only check requirements and the COGBox folder
#   ./install.sh --uninstall [folder] restore CogBox.exe.orig and remove the native folders
set -uo pipefail
HERE="$(cd "$(dirname "$(readlink -f "$0")")" && pwd)"
MODE=install
case "${1:-}" in
  --check) MODE=check; shift ;;
  --uninstall) MODE=uninstall; shift ;;
  -h|--help) sed -n '2,5p' "$0"; exit 0 ;;
esac
DEST="${1:-}"
GAMES=(Gears1 Gears2 Gears3)
red() { printf '\033[31m%s\033[0m\n' "$*"; }
grn() { printf '\033[32m%s\033[0m\n' "$*"; }
ylw() { printf '\033[33m%s\033[0m\n' "$*"; }
FAIL=0
bad() { red "  ✗ $*"; FAIL=1; }
ok() { grn "  ✓ $*"; }
warn() { ylw "  ! $*"; }

# --- the COGBox folder: given, or found where it usually is
find_cogbox() {
  local c
  for c in "$HOME/Games/COGBox" "$HOME/Games/cogbox" "$HOME/COGBox" "$HOME/.local/share/COGBox" \
           "$HOME/Games/Heroic/COGBox" "$HOME/Games/lutris/COGBox"; do
    [ -f "$c/CogBox.exe" ] && { echo "$c"; return; }
  done
  # a few levels under $HOME (Steam compatdata, Lutris / Heroic prefixes, Downloads...)
  find "$HOME" -maxdepth 6 -name CogBox.exe -not -path "*/COGBox-linux-native/*" 2>/dev/null | head -1 | xargs -r dirname
}
if [ -z "$DEST" ]; then
  DEST="$(find_cogbox)"
  [ -n "$DEST" ] || { red "COGBox folder not found. Run: $0 /path/to/COGBox"; exit 1; }
fi
DEST="$(cd "$DEST" 2>/dev/null && pwd)" || { red "Folder not found: ${1:-}"; exit 1; }
[ -f "$DEST/CogBox.exe" ] || { red "$DEST has no CogBox.exe - give the folder COGBox is installed in."; exit 1; }
echo "COGBox folder: $DEST"

if [ "$MODE" = uninstall ]; then
  if [ -f "$DEST/CogBox.exe.orig" ]; then mv -f "$DEST/CogBox.exe.orig" "$DEST/CogBox.exe" && ok "CogBox.exe restored"
  else warn "no CogBox.exe.orig - CogBox.exe left as it is"; fi
  for g in "${GAMES[@]}"; do [ -d "$DEST/$g/native" ] && rm -rf "$DEST/$g/native" && ok "$g/native removed"; done
  echo "Done: COGBox is back to the Windows builds."
  exit 0
fi

# --- requirements
echo "Requirements:"
GLIBC=$(ldd --version 2>/dev/null | head -1 | grep -oE '[0-9]+\.[0-9]+$')
if [ -n "$GLIBC" ] && [ "$(printf '%s\n2.41\n' "$GLIBC" | sort -V | head -1)" = 2.41 ]; then ok "glibc $GLIBC"
else bad "glibc ${GLIBC:-?}: 2.41 or newer is needed (Arch/CachyOS, Fedora 42+, Ubuntu 25.04+, Void, SteamOS)"; fi
FLAGS=$(grep -m1 '^flags' /proc/cpuinfo)
MISS=""
for f in avx fma f16c bmi1 sse4_2; do grep -qw "$f" <<<"$FLAGS" || MISS="$MISS $f"; done
if [ -z "$MISS" ]; then ok "CPU: $(grep -m1 'model name' /proc/cpuinfo | cut -d: -f2- | sed 's/^ *//')"
else bad "CPU lacks:$MISS (AMD FX Piledriver / Ryzen or Intel Haswell and newer are needed)"; fi
has_vulkan() {
  local f
  for f in /usr/lib/libvulkan.so.1 /usr/lib64/libvulkan.so.1 /usr/lib/*/libvulkan.so.1 /usr/lib32/libvulkan.so.1; do
    [ -e "$f" ] && return 0
  done
  ldconfig -p 2>/dev/null | grep -q libvulkan.so.1
}
if has_vulkan; then
  GPU=$(command -v vulkaninfo >/dev/null && vulkaninfo --summary 2>/dev/null | grep -m1 deviceName | cut -d= -f2- | sed 's/^ *//')
  ok "Vulkan loader${GPU:+ ($GPU)}"
  grep -qi nvidia <<<"${GPU:-}" && warn "NVIDIA: not tested yet - please report how it goes"
else bad "no Vulkan loader (libvulkan.so.1): install your distribution's vulkan loader and GPU driver"; fi
command -v gamemoderun >/dev/null && ok "gamemode (used when present)" || warn "gamemode not installed (optional)"

# --- the COGBox install
echo "COGBox:"
command -v strings >/dev/null || warn "'strings' (binutils) not installed: the COGBox version can't be read"
VER=$(strings "$DEST/CogBox.exe" 2>/dev/null | grep -m1 -E '^0\.[0-9]+\.[0-9]+$')
[ -f "$DEST/CogBox.exe.orig" ] && VER=$(strings "$DEST/CogBox.exe.orig" 2>/dev/null | grep -m1 -E '^0\.[0-9]+\.[0-9]+$')
case "$VER" in
  0.7.0) ok "version 0.7.0" ;;
  "") warn "version not recognised - this package is made for COGBox 0.7.0" ;;
  *) warn "version $VER - this package is made for COGBox 0.7.0 (the native builds may not match its data)" ;;
esac
for g in "${GAMES[@]}"; do
  if [ -d "$DEST/$g/game" ]; then ok "$g: game added"; else warn "$g: no game added yet (add it in COGBox; the native build is used once it is)"; fi
done

[ "$MODE" = check ] && { [ $FAIL = 0 ] && grn "All set." || red "Fix the items marked ✗ first."; exit $FAIL; }
[ $FAIL = 0 ] || { red "Not installed: fix the items marked ✗ first (or run with --check to see them again)."; exit 1; }

# --- install
if [ -z "${COGBOX_SKIP_RUNNING_CHECK:-}" ] && { pgrep -f 'CogBox.exe' >/dev/null || pgrep -x 'gow[123j]' >/dev/null; }; then
  red "Close COGBox and any running game first."; exit 1
fi
echo "Installing:"
if [ ! -f "$DEST/CogBox.exe.orig" ]; then cp -p "$DEST/CogBox.exe" "$DEST/CogBox.exe.orig" && ok "backup: CogBox.exe.orig"
else ok "backup already there: CogBox.exe.orig (kept)"; fi
cp -f "$HERE/CogBox.exe" "$DEST/CogBox.exe" && ok "CogBox.exe (native-build support)"
for g in "${GAMES[@]}"; do
  [ -d "$HERE/$g/native" ] || continue
  mkdir -p "$DEST/$g"
  # keep a player's own native-extra-args.txt
  keep=""; [ -f "$DEST/$g/native/native-extra-args.txt" ] && keep="$(mktemp)" && cp "$DEST/$g/native/native-extra-args.txt" "$keep"
  rm -rf "$DEST/$g/native" && cp -a "$HERE/$g/native" "$DEST/$g/native"
  if [ -n "$keep" ]; then
    cmp -s "$keep" "$DEST/$g/native/native-extra-args.txt" ||
      { cp "$keep" "$DEST/$g/native/native-extra-args.txt.yours" && warn "$g: your old native-extra-args.txt kept as native-extra-args.txt.yours"; }
    rm -f "$keep"
  fi
  chmod +x "$DEST/$g/native/cogbox-native.sh" "$DEST/$g/native/"gow*
  ok "$g/native"
done
mkdir -p "$DEST/licenses" && cp -f "$HERE"/licenses/DirectXShaderCompiler-* "$DEST/licenses/" 2>/dev/null
grn "Done. Start COGBox through Proton as usual and press Play: the game's args.txt log says \"native Linux build\"."
echo "To undo: $0 --uninstall \"$DEST\""
