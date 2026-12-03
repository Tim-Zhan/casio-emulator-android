#!/bin/bash
# Builds the headless (Windows) driver around the shared emulator core + SDL
# shim. Same translation units as the Android build, so a frame produced here
# is the frame the phone will show.
set -e

ROOT="$(cd "$(dirname "$0")/.." && pwd)"            # work/
AD="$ROOT/android"
EMU="$AD/build/core"
LUA="$ROOT/../adtools/lua-5.3.6/src"
ZIG="$ROOT/tools/zig/ziglang/zig.exe"
OUT="$ROOT/build-headless"

mkdir -p "$OUT"
cd "$OUT"

if [ ! -f lua.o.done ]; then
  echo "[lua] compiling"
  for f in "$LUA"/*.c; do
    b=$(basename "$f" .c)
    case "$b" in lua|luac|onelua) continue;; esac
    "$ZIG" cc -target x86_64-windows-gnu -O2 -c "$f" -o "$b.o"
  done
  touch lua.o.done
fi

echo "[core] compiling + linking"
"$ZIG" c++ -target x86_64-windows-gnu -O2 -std=c++17 \
  -Wno-unused-parameter -Wno-missing-field-initializers \
  -I "$AD/jni/shim" -I "$EMU" -I "$LUA" \
  -o headless.exe \
  "$AD/jni/headless_main.cpp" \
  "$AD/jni/shim/sdl_shim.cpp" \
  "$EMU/Emulator.cpp" "$EMU/Logger.cpp" "$EMU/utils.cpp" \
  "$EMU/Chipset/"*.cpp \
  "$EMU/Data/ModelInfo.cpp" \
  "$EMU/Peripheral/"*.cpp \
  *.o \
  -Wl,--subsystem,console -lshlwapi

echo "[ok] $OUT/headless.exe"
