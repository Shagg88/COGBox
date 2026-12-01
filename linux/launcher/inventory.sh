#!/bin/bash
# Compila cada fonte do launcher só para checar sintaxe com a camada win32 e lista os identificadores que faltam.
cd "$(dirname "$0")/../../Gears2-Native/cogbox"
SRCS="src/*.cpp ../src/layer2_ue3/prebuild_lzx.cpp ../src/layer0_xenos/ui/achievements_data.cpp ../../Gears3-Native/src/layer2_ue3/modcore/modcore.cpp ../src/layer0_xenos/ui/achievements_browser_model.cpp ../src/layer0_xenos/ui/achievements_popup_logic.cpp"
FLAGS="-std=c++17 -DCOGBOX_WIN32_SHIM -fsyntax-only -ferror-limit=0 -w -DUNICODE -D_UNICODE -DNOMINMAX -DCOGBOX_NO_FFMPEG -I../../linux/launcher/win32 -Ithird_party/imgui -Ithird_party -Isrc -I../src/layer2_ue3/include -I../src/layer0_xenos/include -I../../Gears3-Native/src/layer2_ue3"
for f in $SRCS; do clang++ $FLAGS "$f" 2>&1 | sed "s#^#$(basename $f): #"; done
