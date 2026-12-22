#!/bin/sh
# Build libraries once in the ignored dependency tree. Match clang's dynamic CRT.
set -eu
cd "$(dirname "$0")/../pion/deps"
rev=0cd8f102740ded67d1f23db399054666f3b95c90
if [ ! -d vcpkg/.git ]; then
  git init -q vcpkg
  git -C vcpkg remote add origin https://github.com/microsoft/vcpkg.git
fi
cd vcpkg
if [ "$(git rev-parse HEAD 2>/dev/null || true)" != "$rev" ]; then
  git fetch -q --depth 1 origin "$rev"
  git checkout -q "$rev"
fi
if [ ! -f vcpkg.exe ]; then cmd.exe //c bootstrap-vcpkg.bat -disableMetrics; fi
lib=installed/x64-windows-static-md
if [ -f "$lib/lib/archive.lib" ] && [ -f "$lib/lib/lzma.lib" ] && [ -f "$lib/lib/libzs.lib" ] && [ -f "$lib/include/nlohmann/json.hpp" ]; then exit 0; fi
short=$(mktemp -d "$HOME/bk.XXXXXXXX")
./vcpkg.exe install 'libarchive[core,lzma]:x64-windows-static-md' nlohmann-json:x64-windows-static-md --disable-metrics --x-buildtrees-root="$(cygpath -w "$short")" --clean-buildtrees-after-build
