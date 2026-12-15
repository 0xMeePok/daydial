#!/usr/bin/env bash
# Renders the DayDial face on your computer: tools/preview/out/*.png
# Needs: a C++17 compiler, SDL2 headers (macOS: brew install sdl2), and the
# firmware libraries (run `pio pkg install` in firmware/ once).
set -euo pipefail
cd "$(dirname "$0")"
ROOT=../..
LGFX=$ROOT/firmware/.pio/libdeps/esp32dev/LovyanGFX/src
if [ ! -d "$LGFX" ]; then
  echo "LovyanGFX not found. Run: (cd firmware && pio pkg install)" >&2
  exit 1
fi
SDL_CFLAGS=$(sdl2-config --cflags 2>/dev/null || echo "-I/opt/homebrew/include/SDL2 -I/opt/homebrew/include -D_THREAD_SAFE")
SDL_LIBS=$(sdl2-config --libs 2>/dev/null || echo "-L/opt/homebrew/lib -lSDL2")
BUILD=build
mkdir -p "$BUILD" out

objs=()
for c in "$LGFX"/lgfx/utility/*.c "$LGFX"/lgfx/Fonts/*/*.c; do
  o="$BUILD/$(basename "${c%.c}").o"
  [ "$o" -nt "$c" ] || cc -O2 -c "$c" -I"$LGFX" -o "$o"
  objs+=("$o")
done
for c in "$LGFX"/lgfx/v1/*.cpp; do
  o="$BUILD/$(basename "${c%.cpp}").o"
  [ "$o" -nt "$c" ] || c++ -std=c++17 -O2 -DLGFX_SDL $SDL_CFLAGS -I"$LGFX" -c "$c" -o "$o"
  objs+=("$o")
done

c++ -std=c++17 -O2 -DLGFX_SDL $SDL_CFLAGS -I"$LGFX" -I"$ROOT/firmware/src" \
  preview.cpp "$ROOT/firmware/src/scene.cpp" "${objs[@]}" $SDL_LIBS -o "$BUILD/preview"
"$BUILD/preview" out
mkdir -p "$ROOT/docs"
python3 compose.py out "$ROOT/docs/ui-preview.png"
