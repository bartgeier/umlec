#!/bin/sh
# Build cUmlet (and the smoke-test demo) against the amalgamated raylib.
# Linux / macOS / MSYS2.  Regenerate the amalgam first with:
#   python3 tools/amalgamate.py third_party/raylib-src/src third_party/raygui-src amalgam
set -e
cd "$(dirname "$0")"
case "$(uname -s)" in
  Linux)  LIBS="-lGL -lX11 -lXrandr -lXinerama -lXi -lXcursor -lm -lpthread -ldl -lrt" ;;
  Darwin) LIBS="-framework Cocoa -framework OpenGL -framework IOKit -framework CoreVideo" ;;
  MINGW*|MSYS*|CYGWIN*) LIBS="-lgdi32 -lwinmm -lopengl32" ;;
esac
CC=${CC:-cc}

if [ "$1" = "single" ]; then
  # Single-file distribution: regenerate dist/umlet.c from the project sources and compile it on its own.
  python3 tools/make_single.py
  ${CC} -std=gnu99 -O2 -w dist/umlet.c -o dist/umlet_single $LIBS
  echo "built dist/umlet_single from the single file dist/umlet.c"
  exit 0
fi
if [ "$1" = "test" ]; then
  # Unit tests:  ./build.sh test [single] [utest options, e.g. --filter=undo.*]
  shift
  if [ "$1" = "single" ]; then      # the same tests against the amalgamated dist/umlet.c
    shift
    python3 tools/make_single.py
    ${CC} -std=gnu99 -O1 -w -D_GNU_SOURCE -DUMLET_SINGLE tests/tests.c -o tests/run_tests $LIBS
  else
    [ build_raylib.o -nt amalgam/raylib_amalgam.c ] || $CC -std=gnu99 -O2 -w -c amalgam/raylib_amalgam.c -o build_raylib.o
    $CC -std=gnu99 -O1 -g -Wall -Wextra tests/tests.c build_raylib.o -o tests/run_tests $LIBS
  fi
  exec ./tests/run_tests "$@"
fi
$CC -std=gnu99 -O2 -w -c amalgam/raylib_amalgam.c -o build_raylib.o
$CC -std=c99 -O2 -Wall -Wextra -pedantic umlet.c build_raylib.o -o umlet $LIBS
$CC -std=c99 -O2 -w demo/hello.c build_raylib.o -o hello $LIBS
echo "built ./umlet and ./hello"
