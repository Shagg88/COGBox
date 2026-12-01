#!/bin/bash
# Compila e roda os testes da camada win32 (no container, como o launcher).
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
if [ -z "${IN_CONTAINER:-}" ]; then
  exec podman run --rm -e IN_CONTAINER=1 -v "$HERE:$HERE:z" -w "$HERE" --userns=keep-id cogbox-void-build bash "$HERE/test.sh"
fi
clang++ -std=c++17 -O1 -w -DCOGBOX_WIN32_SHIM -I"$HERE/win32" "$HERE/test_win32.cpp" "$HERE/win32/win32.cpp" -o /tmp/test_win32 -lcurl -lcrypto -lpthread -ldl
/tmp/test_win32
