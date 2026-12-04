#!/bin/bash
# Compila o SDK e/ou o Gears 2 nativo dentro do container cogbox-void-build (ver Containerfile.void).
# Uso: linux/build.sh [sdk|game|gow1|gow3|gowj|all]   (game = Gears 2; gow1 = Gears 1; gow3 = Gears 3; gowj = Judgment; all = sdk + Gears 2)
#   MOUNT_ROOT=<pasta>  monta outra pasta no container (quando WORK ou os links de third_party apontam para fora do repo)
#   EXTRA_FLAGS="-fno-omit-frame-pointer -mno-omit-leaf-frame-pointer" BUILD_SUFFIX=-fp  -> build de medição (perf)
#   MARCH_FLAGS=...  troca o alvo de CPU (padrão: o que um FX/Piledriver e um Ryzen têm em comum)
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$HERE/.." && pwd)"
WORK=${WORK:-$HERE/work}
WHAT=${1:-all}
if [ -z "${IN_CONTAINER:-}" ]; then
  exec podman run --rm -e IN_CONTAINER=1 -e EXTRA_FLAGS -e BUILD_SUFFIX -e MARCH_FLAGS -e WORK \
    -v "${MOUNT_ROOT:-$REPO}:${MOUNT_ROOT:-$REPO}:z" -w "$REPO" --userns=keep-id cogbox-void-build bash "$HERE/build.sh" "$WHAT"
fi
# x86-64-v2 + AVX/FMA/F16C/BMI: roda em Piledriver (FX-6300) e em Zen (sem FMA4/XOP, que o Zen não tem)
FLAGS="${MARCH_FLAGS:--march=x86-64-v2 -mavx -mfma -mf16c -mbmi -mtune=bdver2} ${EXTRA_FLAGS:-}"
LD="-fuse-ld=lld"
SDK=$WORK/rexglue-sdk
SDK_INSTALL=$WORK/sdk-install
if [ "$WHAT" = sdk ] || [ "$WHAT" = all ]; then
  cd "$SDK"
  cmake --preset linux-amd64 -B out/build/void -DREXGLUE_USE_VULKAN=ON -DREXGLUE_ENABLE_TRACY=OFF \
    -DCMAKE_INSTALL_PREFIX="$SDK_INSTALL" "-DCMAKE_C_FLAGS=$FLAGS" "-DCMAKE_CXX_FLAGS=$FLAGS" \
    -DCMAKE_EXE_LINKER_FLAGS=$LD -DCMAKE_SHARED_LINKER_FLAGS=$LD -DCMAKE_MODULE_LINKER_FLAGS=$LD
  cmake --build out/build/void --config Release -- -j"$(nproc)"
  rm -rf "$SDK_INSTALL"
  cmake --install out/build/void --config Release
fi
if [ "$WHAT" = game ] || [ "$WHAT" = all ]; then
  cd "$REPO/Gears2-Native"
  cmake -S . -B build/linux-tu6${BUILD_SUFFIX:-} -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang \
    -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_PREFIX_PATH="$SDK_INSTALL" -Drexglue_DIR="$(ls -d "$SDK_INSTALL"/lib64/cmake/rexglue "$SDK_INSTALL"/lib/cmake/rexglue 2>/dev/null | head -1)" \
    -DGN_GAME_VERSION=tu6 -DGN_BUILD_TESTS=OFF "-DCMAKE_C_FLAGS=$FLAGS" "-DCMAKE_CXX_FLAGS=$FLAGS" \
    -DCMAKE_EXE_LINKER_FLAGS=$LD -DCMAKE_SHARED_LINKER_FLAGS=$LD
  # num clone novo o código gerado ainda não existe no configure: gera primeiro e configura de novo (como o build.ps1)
  ninja -C build/linux-tu6${BUILD_SUFFIX:-} gow2_codegen
  cmake build/linux-tu6${BUILD_SUFFIX:-} > /dev/null
  ninja -C build/linux-tu6${BUILD_SUFFIX:-} gow2
  echo "Jogo: $REPO/Gears2-Native/build/linux-tu6${BUILD_SUFFIX:-}/gow2"
fi
if [ "$WHAT" = gow1 ]; then
  cd "$REPO/Gears1-Native"
  cmake -S . -B build/linux${BUILD_SUFFIX:-} -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang \
    -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_PREFIX_PATH="$SDK_INSTALL" -Drexglue_DIR="$(ls -d "$SDK_INSTALL"/lib64/cmake/rexglue "$SDK_INSTALL"/lib/cmake/rexglue 2>/dev/null | head -1)" \
    -DGN_BUILD_TESTS=OFF "-DCMAKE_C_FLAGS=$FLAGS" "-DCMAKE_CXX_FLAGS=$FLAGS" \
    -DCMAKE_EXE_LINKER_FLAGS=$LD -DCMAKE_SHARED_LINKER_FLAGS=$LD
  ninja -C build/linux${BUILD_SUFFIX:-} gow1_codegen
  cmake build/linux${BUILD_SUFFIX:-} > /dev/null
  ninja -C build/linux${BUILD_SUFFIX:-} gow1
  echo "Jogo: $REPO/Gears1-Native/build/linux${BUILD_SUFFIX:-}/gow1"
fi
if [ "$WHAT" = gow3 ]; then
  cd "$REPO/Gears3-Native"
  cmake -S . -B build/linux-tu6${BUILD_SUFFIX:-} -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang \
    -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_PREFIX_PATH="$SDK_INSTALL" -Drexglue_DIR="$(ls -d "$SDK_INSTALL"/lib64/cmake/rexglue "$SDK_INSTALL"/lib/cmake/rexglue 2>/dev/null | head -1)" \
    -DGN_GAME_VERSION=tu6 -DGN_BUILD_TESTS=OFF "-DCMAKE_C_FLAGS=$FLAGS" "-DCMAKE_CXX_FLAGS=$FLAGS" \
    -DCMAKE_EXE_LINKER_FLAGS=$LD -DCMAKE_SHARED_LINKER_FLAGS=$LD
  ninja -C build/linux-tu6${BUILD_SUFFIX:-} gow3_codegen
  cmake build/linux-tu6${BUILD_SUFFIX:-} > /dev/null
  ninja -C build/linux-tu6${BUILD_SUFFIX:-} gow3
  echo "Jogo: $REPO/Gears3-Native/build/linux-tu6${BUILD_SUFFIX:-}/gow3"
fi
if [ "$WHAT" = gowj ]; then
  cd "$REPO/GearsJ-Native"
  cmake -S . -B build/linux${BUILD_SUFFIX:-} -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang \
    -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_PREFIX_PATH="$SDK_INSTALL" -Drexglue_DIR="$(ls -d "$SDK_INSTALL"/lib64/cmake/rexglue "$SDK_INSTALL"/lib/cmake/rexglue 2>/dev/null | head -1)" \
    -DGN_BUILD_TESTS=OFF "-DCMAKE_C_FLAGS=$FLAGS" "-DCMAKE_CXX_FLAGS=$FLAGS" \
    -DCMAKE_EXE_LINKER_FLAGS=$LD -DCMAKE_SHARED_LINKER_FLAGS=$LD
  ninja -C build/linux${BUILD_SUFFIX:-} gowj_codegen
  cmake build/linux${BUILD_SUFFIX:-} > /dev/null
  ninja -C build/linux${BUILD_SUFFIX:-} gowj
  echo "Jogo: $REPO/GearsJ-Native/build/linux${BUILD_SUFFIX:-}/gowj"
fi
