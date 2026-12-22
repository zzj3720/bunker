#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
LLVM_BIN="${LLVM_BIN:-/c/Program Files/LLVM/bin}"
if [ ! -x "$LLVM_BIN/clang.exe" ]; then LLVM_BIN="$HOME/Apps/llvm/bin"; fi
sdk="${PION_SRC:-$(echo ~/Apps/pionws/pion-8*/pion-*-windows-x86_64)}"
export PATH="$LLVM_BIN:$PATH" PION_WIN_ABI=msvc CC="$(cygpath -w "$LLVM_BIN/clang.exe")" CXX="$(cygpath -w "$LLVM_BIN/clang++.exe")"
export CPATH="$(cygpath -w "$sdk/share/pion/runtime");C:\Program Files (x86)\Windows Kits\NETFXSDK\4.8\Include\um"
. tools/fixtures.sh
"$sdk/bin/pionc.exe" test pion/packages/corelink
