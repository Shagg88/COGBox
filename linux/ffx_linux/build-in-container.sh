#!/bin/bash
# COGBox-linux: builds libamd_fidelityfx_vk.so (AMD FSR 3.1 for Linux) in the cogbox-void-build container, so it needs
# the same glibc as the games, and puts:
#   the library        -> linux/appimage/work/lib/  (the AppImage copies it into each game's native/lib)
#   the ffx-api headers -> Gears2-Native/third_party/fidelityfx-sdk-1.1.4/  (cmake/fsr_linux.cmake builds FSR in)
# The container runs as root to install glslang, curl, unzip and patch into itself (it is thrown away afterwards).
#   linux/ffx_linux/build-in-container.sh [download cache folder]
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$HERE/../.." && pwd)"
CACHE="${1:-$HERE/.cache}"
LIB="$REPO/linux/appimage/work/lib"
HDR="$REPO/Gears2-Native/third_party/fidelityfx-sdk-1.1.4"
mkdir -p "$CACHE" "$LIB" "$HDR"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
podman run --rm -v "$HERE":/kit:ro,z -v "$OUT":/out:z -v "$CACHE":/cache:z -v "$HDR":/hdr:z cogbox-void-build bash -c '
set -euo pipefail
xbps-install -Sy glslang curl unzip patch >/tmp/xbps.log 2>&1 || { tail -5 /tmp/xbps.log; exit 1; }
cp -r /kit /tmp/kit && chmod +x /tmp/kit/*.sh
CC=clang CXX=clang++ FFX_HEADERS_OUT=/hdr /tmp/kit/build.sh /out /cache
chown -R 0:0 /out /cache /hdr'   # rootless podman: the container's root is the user running it
cp "$OUT/libamd_fidelityfx_vk.so" "$OUT/libamd_fidelityfx_vk-LICENSE.txt" "$LIB/"
echo "libamd_fidelityfx_vk.so -> $LIB; headers -> $HDR"
