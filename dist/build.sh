#!/bin/sh
# Build umlec from the single file umlec.c next to this script:   ./build.sh   ->   ./umlec
# Linux (X11 / Xwayland), macOS, and MSYS2 / MinGW on Windows.  Needs a C compiler (cc / gcc / clang) and, on Linux, the development
# packages for X11 and OpenGL (Arch: libx11 libxrandr libxinerama libxi libxcursor mesa; Debian/Ubuntu: libx11-dev libxrandr-dev
# libxinerama-dev libxi-dev libxcursor-dev libgl-dev).  Only the Linux build has been tested by the author.
set -e
cd "$(dirname "$0")"
case "$(uname -s)" in
  Linux)                LIBS="-lGL -lX11 -lXrandr -lXinerama -lXi -lXcursor -lm -lpthread -ldl -lrt"; OUT=umlec ;;
  Darwin)               LIBS="-framework Cocoa -framework OpenGL -framework IOKit -framework CoreVideo"; OUT=umlec ;;
  MINGW*|MSYS*|CYGWIN*) LIBS="-lgdi32 -lwinmm -lopengl32 -mwindows"; OUT=umlec.exe ;;
  *) echo "unknown system $(uname -s): see the BUILD lines at the top of umlec.c" >&2; exit 1 ;;
esac
CC=${CC:-cc}
echo "$CC -std=gnu99 -O2 -w umlec.c -o $OUT $LIBS"
$CC -std=gnu99 -O2 -w umlec.c -o "$OUT" $LIBS
echo "built ./$OUT"
