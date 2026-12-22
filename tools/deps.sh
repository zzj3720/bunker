#!/bin/sh
# Fetch the desktop suite and its exact Invar revision.
set -e
REV=f07ad4c7153d392b544f82e151d8f72a4b16563f
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
DIR="$ROOT/pion/deps/invar"
REPO="${INVAR_REPO:-https://github.com/AFK-surf/invar.git}"
mkdir -p "$ROOT/pion/deps"
if [ -L "$DIR" ] || [ ! -d "$DIR/.git" ]; then
  rm -rf "$DIR"
  git init -q "$DIR"
  git -C "$DIR" remote add origin "$REPO"
  git -C "$DIR" fetch -q --depth 1 origin "$REV"
elif [ "$(git -C "$DIR" rev-parse HEAD 2>/dev/null)" != "$REV" ]; then
  git -C "$DIR" fetch -q origin "$REV" || git -C "$DIR" fetch -q origin
fi
git -C "$DIR" checkout -q "$REV"
case "$(uname -s)" in MINGW*|MSYS*) sh "$DIR/packages/host/tools/fetch-webview2.sh" ;; esac
echo "deps: pion/deps/invar at $(git -C "$DIR" rev-parse --short HEAD)"

# Resolve the suite against the same local Invar packages as the host (including WebView2).
SUITE=f4129000f5771a5e1e0c2ab0eb09b5f63e01d7ba
UI="$(dirname "$DIR")/invar-component"
if [ ! -d "$UI/.git" ]; then
  git init -q "$UI"
  git -C "$UI" remote add origin https://github.com/AFK-surf/invar-component.git
fi
if [ "$(git -C "$UI" rev-parse HEAD 2>/dev/null || true)" != "$SUITE" ]; then
  git -C "$UI" fetch -q --depth 1 origin "$SUITE"
  git -C "$UI" checkout -q "$SUITE"
fi
git -C "$UI" show HEAD:pion.toml | sed -E 's@\{ git = "https://github.com/AFK-surf/invar.git", rev = "'$REV'", subdir = "packages/([^"]+)" \}@{ path = "../invar/packages/\1" }@g' > "$UI/pion.toml.tmp"
mv "$UI/pion.toml.tmp" "$UI/pion.toml"

if [ "$(uname -s)" = Darwin ] && [ ! -f "$ROOT/pion/deps/json.hpp" ]; then
  file="$ROOT/pion/deps/json.hpp"
  curl -fsSL https://raw.githubusercontent.com/nlohmann/json/v3.12.0/single_include/nlohmann/json.hpp -o "$file.tmp"
  echo "aaf127c04cb31c406e5b04a63f1ae89369fccde6d8fa7cdda1ed4f32dfc5de63  $file.tmp" | shasum -a 256 -c -
  mv "$file.tmp" "$file"
fi
