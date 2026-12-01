#!/bin/bash
# Junta o runtime type2 oficial do AppImage (github.com/AppImage/type2-runtime) com a squashfs de build.sh:
#   AppImage = runtime (ELF pequeno que monta a imagem) + COGBox-linux.squashfs
# Uso: linux/appimage/package.sh <versão> [runtime já baixado]
# Sem o segundo argumento, baixa o runtime da release "continuous" do projeto AppImage.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
W="$HERE/work"
VER=${1:?versão}
RT=${2:-$W/runtime-x86_64}
if [ ! -f "$RT" ]; then
  curl -fL -o "$RT" https://github.com/AppImage/type2-runtime/releases/download/continuous/runtime-x86_64
fi
[ -f "$W/COGBox-linux.squashfs" ] || { echo "rode linux/appimage/build.sh primeiro" >&2; exit 1; }
OUT="$W/COGBox-linux-$VER-x86_64.AppImage"
cat "$RT" "$W/COGBox-linux.squashfs" > "$OUT"
chmod +x "$OUT"
sha256sum "$OUT" | sed "s#$W/##" > "$OUT.sha256"
ls -la "$OUT"
