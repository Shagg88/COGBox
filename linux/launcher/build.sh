#!/bin/bash
# Compila o launcher COGBox NATIVO para Linux (SDL3 + ImGui + a camada win32/) dentro do container cogbox-void-build.
# Saída: Gears2-Native/cogbox/build-linux/CogBox   Uso: linux/launcher/build.sh [debug]
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$HERE/../.." && pwd)"
if [ -z "${IN_CONTAINER:-}" ]; then
  exec podman run --rm -e IN_CONTAINER=1 -v "${MOUNT_ROOT:-$REPO}:${MOUNT_ROOT:-$REPO}:z" -w "$REPO" --userns=keep-id \
    cogbox-void-build bash "$HERE/build.sh" "$@"
fi
cd "$REPO/Gears2-Native/cogbox"
OUT=build-linux; mkdir -p $OUT/obj
OPT="-O2"; [ "${1:-}" = debug ] && OPT="-O0 -g"
CPU="-march=x86-64-v2"
DEFS="-DCOGBOX_WIN32_SHIM -DUNICODE -D_UNICODE -DNOMINMAX -DCOGBOX_NO_FFMPEG"
INC="-I$HERE/win32 -Ithird_party/imgui -Ithird_party -Isrc -I../src/layer2_ue3/include -I../src/layer0_xenos/include -I../../Gears3-Native/src/layer2_ue3"
CXX="clang++ $OPT $CPU -std=c++17 -w $DEFS $INC"
CC="clang $OPT $CPU -w"
objs=()
build() {   # $1 source, $2 object name, $3 compiler line
  local o=$OUT/obj/$2.o
  objs+=("$o")
  if [ ! -f "$o" ] || [ "$1" -nt "$o" ] || [ "$HERE/win32/windows.h" -nt "$o" ]; then $3 -c "$1" -o "$o"; fi
}
for f in third_party/imgui/imgui.cpp third_party/imgui/imgui_draw.cpp third_party/imgui/imgui_tables.cpp \
         third_party/imgui/imgui_widgets.cpp third_party/imgui/imgui_impl_sdl3.cpp third_party/imgui/imgui_impl_sdlrenderer3.cpp; do
  build $f imgui_$(basename $f .cpp) "clang++ $OPT $CPU -std=c++17 -w -Ithird_party/imgui"
done
build third_party/miniz/miniz.c miniz "$CC"
for f in third_party/lzma/*.c; do build $f lzma_$(basename $f .c) "$CC -DZ7_EXTRACT_ONLY"; done
build "$HERE/win32/win32.cpp" win32 "$CXX"
build "$HERE/linux_stubs.cpp" linux_stubs "$CXX"
for f in src/*.cpp ../src/layer2_ue3/prebuild_lzx.cpp ../src/layer0_xenos/ui/achievements_data.cpp \
         ../../Gears3-Native/src/layer2_ue3/modcore/modcore.cpp ../src/layer0_xenos/ui/achievements_browser_model.cpp \
         ../src/layer0_xenos/ui/achievements_popup_logic.cpp; do
  case $(basename $f) in crash_dump.cpp|update.cpp|dlss_custom.cpp) continue ;; esac   # linux_stubs.cpp has them
  build $f $(basename $f .cpp) "$CXX"
done
clang++ -fuse-ld=lld -o $OUT/CogBox "${objs[@]}" -lSDL3 -lcurl -lcrypto -lpthread -ldl
ls -la $OUT/CogBox
