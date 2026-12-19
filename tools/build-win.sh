#!/bin/sh
# Builds standalone Bunker.exe on Windows (Git Bash) using official AFK-surf/invar + LLVM clang MSVC + Rust bunker_core.lib.
set -e
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
OUT="$ROOT/out"
mkdir -p "$OUT"
LLVM_BIN="${LLVM_BIN:-/c/Users/3720/Apps/llvm/bin}"
export PATH="$LLVM_BIN:$PATH"

if [ -z "${PION_SRC:-}" ]; then
  for cand in /c/Users/3720/Apps/pionws/pion-8ae636cf/pion-*-windows-x86_64 /c/Users/3720/Apps/pionws/pion-8ae636cf /c/Users/3720/Apps/pionws/pion; do
    if [ -f "$cand/bin/pionc.exe" ] || [ -f "$cand/out/pionc.exe" ]; then
      PION_SRC="$cand"
      break
    fi
  done
fi
PION_SRC="${PION_SRC:-/c/Users/3720/Apps/pionws/pion}"

if [ -f "$PION_SRC/bin/pionc.exe" ]; then
  PIONC="${PIONC:-$PION_SRC/bin/pionc.exe}"
  export PION_QBE="${PION_QBE:-$PION_SRC/bin/qbe.exe}"
  RT_DIR="${RT_DIR:-$PION_SRC/share/pion/runtime}"
else
  PIONC="${PIONC:-$PION_SRC/out/pionc.exe}"
  export PION_QBE="${PION_QBE:-$PION_SRC/out/qbe.exe}"
  RT_DIR="${RT_DIR:-$PION_SRC/runtime}"
fi

echo "build-win: PION_SRC=$PION_SRC PIONC=$PIONC RT_DIR=$RT_DIR"

sh "$ROOT/tools/deps.sh"

cd "$ROOT"
echo "=== Building Rust bunker_core (x86_64-pc-windows-msvc) ==="
(cd "$ROOT/core" && cargo build --release)

echo "=== Compiling Windows resources (icon #1 + INVAR_ENV/MBUI_ENV) ==="
"$LLVM_BIN/llvm-rc.exe" -I "$(cygpath -w "$ROOT/assets")" -fo "$(cygpath -w "$OUT/app.res")" "$(cygpath -w "$ROOT/assets/app.rc")"

export CC="$(cygpath -w "$LLVM_BIN/clang.exe")"
export CXX="$(cygpath -w "$LLVM_BIN/clang++.exe")"
export PION_WIN_ABI=msvc
export PION_RT_LIB=""
export CPATH="$(cygpath -w "$RT_DIR")"
export PION_TARGET=amd64_win

echo "=== Building Bunker.exe with pionc + official AFK-surf/invar ==="
"$PIONC" build --release -o "$OUT/Bunker.exe" pion/cmd/app
ls -lh "$OUT/Bunker.exe"
