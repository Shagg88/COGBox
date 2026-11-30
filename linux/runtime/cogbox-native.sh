#!/bin/bash
# COGBox -> jogo NATIVO (Linux): gow1 / gow2 / gow3 / gowj, o que estiver nesta pasta. Chamado pelo CogBox.exe (Proton) via __wine_unix_spawnvp com os argumentos do
# launcher já em caminhos Linux. Limpa o ambiente do Proton/Wine, soma native-extra-args.txt e roda o gow2 nativo.
DIR="$(cd "$(dirname "$(readlink -f "$0")")" && pwd)"
# o ambiente vem do processo do Wine: tirar o que é do Proton (bibliotecas, Wine, vkd3d/dxvk)
unset LD_LIBRARY_PATH LD_PRELOAD WINEDLLPATH WINEDLLOVERRIDES WINEPREFIX WINELOADER WINESERVER WINEDEBUG \
      WINEESYNC WINEFSYNC WINE_LARGE_ADDRESS_AWARE VKD3D_CONFIG VKD3D_DEBUG DXVK_LOG_LEVEL DXVK_CONFIG_FILE \
      PROTON_LOG PRESSURE_VESSEL_FILESYSTEMS_RO
export LD_LIBRARY_PATH="$DIR/lib"
# o perfil "Gears 2 recomp" do lsfg-vk casa com o nome do processo: desligado (FG_ON=1 liga)
[ "${FG_ON:-0}" = 1 ] || export VK_LOADER_LAYERS_DISABLE="*lsfg*"
export MESA_SHADER_CACHE_MAX_SIZE=${MESA_SHADER_CACHE_MAX_SIZE:-10G}
EXTRA=()
[ -f "$DIR/native-extra-args.txt" ] && mapfile -t EXTRA < <(grep -vE '^\s*($|#)' "$DIR/native-extra-args.txt")
RUN=()
command -v gamemoderun >/dev/null && RUN=(gamemoderun)
GAME=
for g in gow2 gow1 gow3 gowj; do [ -x "$DIR/$g" ] && { GAME=$g; break; }; done
[ -n "$GAME" ] || { echo "cogbox-native.sh: nenhum binário do jogo em $DIR" >> "$DIR/native-stdout.txt"; exit 1; }
cd "$DIR"
exec "${RUN[@]}" "$DIR/$GAME" "$@" "${EXTRA[@]}" >> "$DIR/native-stdout.txt" 2>&1
