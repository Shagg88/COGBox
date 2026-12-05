#!/bin/bash
# Monta o AppDir do COGBox-linux (launcher nativo + Gears 1/2/3 nativos) e a imagem squashfs.
# Uso: linux/appimage/build.sh <versão> <pasta do COGBox 0.7.0 oficial extraído>
#   Saída: linux/appimage/work/AppDir (roda com ./AppRun) e work/COGBox-linux.squashfs.
#   O AppImage final = runtime type2 do projeto AppImage + a squashfs (ver README).
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$HERE/../.." && pwd)"
VER=${1:?versão}; UP=${2:?pasta do COGBox 0.7.0 extraído}
W="$HERE/work"; A="$W/AppDir"; P="$A/usr/share/cogbox"
rm -rf "$A"; mkdir -p "$P" "$A/usr/lib"
# arquivos do COGBox oficial (sem nada de Windows: exes, DLLs, shared/, SHA256SUMS)
for f in assets lang prompts licenses README.txt LEGAL.md PRIVACY.md LICENSE.txt CONTRIBUTING.md stale_known.txt; do
  cp -a "$UP/$f" "$P/"
done
cp "$REPO/Gears2-Native/cogbox/build-linux/CogBox" "$P/CogBox"
cp "$REPO/Gears2-Native/cogbox/art/cogbox-256.png" "$P/assets/cogbox-256.png"   # o ícone dos atalhos .desktop
# os jogos nativos; port/gowN.exe aponta para o binário nativo (o launcher lê dele as opções que o jogo tem)
add_game() {   # $1 pasta, $2 port, $3 nome, $4 binário
  local G="$P/$1"; mkdir -p "$G/native/lib" "$G/$2"
  cp -a "$UP/$1/licenses" "$G/"
  cp "$4" "$G/native/$3"
  cp "$REPO/linux/runtime/cogbox-native.sh" "$REPO/linux/runtime/native-extra-args.txt" "$G/native/"
  cp -a "$W/lib/." "$G/native/lib/"
  ln -s "../native/$3" "$G/$2/$3.exe"
  chmod +x "$G/native/cogbox-native.sh" "$G/native/$3"
}
add_game Gears1 port gow1 "$REPO/Gears1-Native/build/linux/gow1"
add_game Gears2 port-tu6 gow2 "$REPO/Gears2-Native/build/linux-tu6/gow2"
add_game Gears3 port-tu6 gow3 "$REPO/Gears3-Native/build/linux-tu6/gow3"
add_game Judgment port gowj "$REPO/GearsJ-Native/build/linux/gowj"
cp -a "$W/libsdl/." "$A/usr/lib/"
# o SDL3 liga a libdecor direto (NEEDED, não dlopen): sem ela no sistema (NixOS, distros mínimas) o launcher nem abre.
# Vai junto, do container (a mesma glibc 2.41 dos binários); só depende de libwayland-client, que todo desktop tem.
podman run --rm -v "$A/usr/lib:/out:z" --userns=keep-id cogbox-void-build cp -L /usr/lib/libdecor-0.so.0 /out/
# 0.7.3 hotfix: APPIMAGE_REV makes a rebuilt AppImage of the same release a new VERSION, so AppRun copies its program
# files over a broken install of that release (the file name and the updater keep the release tag)
echo "$VER${APPIMAGE_REV:+-$APPIMAGE_REV}" > "$P/VERSION"
cp "$HERE/AppRun" "$A/AppRun"
cp "$REPO/Gears2-Native/cogbox/recomplauncher.json" "$A/recomplauncher.json"   # 0.7.2: RecompLauncher reads it from the image's root
cp "$HERE/cogbox-linux.desktop" "$A/"
cp "$REPO/Gears2-Native/cogbox/art/cogbox-256.png" "$A/cogbox-linux.png"
ln -sf cogbox-linux.png "$A/.DirIcon"
# binários sem símbolos e a squashfs, no container (llvm-strip, mksquashfs)
podman run --rm -v "$W:$W:z" --userns=keep-id cogbox-void-build sh -c \
  "llvm-strip --strip-unneeded $P/CogBox $P/*/native/gow* $P/*/native/lib/librex*.so 2>/dev/null;
   rm -f $W/COGBox-linux.squashfs; mksquashfs $A $W/COGBox-linux.squashfs -root-owned -noappend -comp zstd -Xcompression-level 19 -quiet"
du -sh "$A" "$W/COGBox-linux.squashfs"
