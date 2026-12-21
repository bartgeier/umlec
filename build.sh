#!/bin/sh
# Build umlec.  Start without arguments to see the help.
set -e
cd "$(dirname "$0")"

usage() {
  cat <<'HELP'
umlec build script

  ./build.sh app            build raylib, the app and a small demo      -> ./umlec, ./hello
  ./build.sh test           build and run the unit tests                -> tests/run_tests
  ./build.sh test single    the same tests against dist/umlec.c         -> tests/run_tests
  ./build.sh single         regenerate dist/umlec.c and compile it      -> dist/umlec_single
  ./build.sh release        slow, thorough check before a release (about 4 min) -> build/release/
  ./build.sh help           show this help (also: no arguments)

Examples
  ./build.sh app && ./umlec                    build and start the program
  ./build.sh app && ./umlec examples/diagrams.uxf       ... and open a diagram
  ./umlec --trace trace.log examples/diagrams.uxf       record what the program does ("--trace -" prints it)
  ./umlec --line-width 1 examples/diagrams.uxf          line width on screen (1..6, default 2; exports stay as they are)
  ./build.sh test --list-tests                 names of all unit tests
  ./build.sh test --filter=undo.*              only the undo tests
  CC=clang ./build.sh app                      another compiler
  ./build.sh release --ui-runs 1               shorter release check (reports itself as incomplete)
  ./build.sh release --update-pictures         accept an intended change of the drawing

UI tests (they use ./umlec, so build the app first; Linux; with Xvfb installed invisible, 4 at a time, about 1 minute; else about 3)
  ./build.sh app && python3 tools/test_files_ui.py
  python3 tools/test_files_ui.py tab_menu_copy_name        one scenario
  python3 tools/test_files_ui.py -j 1                      one after the other (also: UI_JOBS=1)
  UI_DISPLAY=real python3 tools/test_files_ui.py ...       watch it on your desktop (then: hands off)

Fresh copy (third_party/ and amalgam/ are not in git): fetch the sources, then generate amalgam/
(generate it again whenever tools/amalgamate.py changes):
  git clone https://github.com/raysan5/raylib.git third_party/raylib-src && git -C third_party/raylib-src checkout f599422
  git clone https://github.com/raysan5/raygui.git third_party/raygui-src && git -C third_party/raygui-src checkout 2a3c479
  python3 tools/amalgamate.py third_party/raylib-src/src third_party/raygui-src amalgam

Only Linux is tested (macOS / MSYS2 are prepared but untried).
HELP
}

case "$1" in
  app|single|test|release) ;;
  ""|help|-h|--help) usage; exit 0 ;;
  *) echo "build.sh: unknown command '$1'" >&2; echo >&2; usage >&2; exit 1 ;;
esac

case "$(uname -s)" in
  Linux)  LIBS="-lGL -lX11 -lXrandr -lXinerama -lXi -lXcursor -lm -lpthread -ldl -lrt" ;;
  Darwin) LIBS="-framework Cocoa -framework OpenGL -framework IOKit -framework CoreVideo" ;;
  MINGW*|MSYS*|CYGWIN*) LIBS="-lgdi32 -lwinmm -lopengl32" ;;
esac
CC=${CC:-cc}
MODS=$(sed 's|^|src/|;s|$|.c|' src/MODULES | tr '\n' ' ')     # the parts of the program (header + .c each), see src/MODULES

if [ "$1" = "release" ]; then
  shift
  exec python3 tools/release_check.py "$@"
fi
if [ "$1" = "single" ]; then
  # Single-file distribution: regenerate dist/umlec.c from the project sources and compile it on its own.
  python3 tools/make_single.py
  ${CC} -std=gnu99 -O2 -w dist/umlec.c -o dist/umlec_single $LIBS
  echo "built dist/umlec_single from the single file dist/umlec.c"
  exit 0
fi
if [ "$1" = "test" ]; then
  # Unit tests:  ./build.sh test [single] [utest options, e.g. --filter=undo.*]
  shift
  if [ "$1" = "single" ]; then      # the same tests against the amalgamated dist/umlec.c
    shift
    python3 tools/make_single.py
    ${CC} -std=gnu99 -O1 -w -D_GNU_SOURCE -DUMLEC_SINGLE tests/tests.c -o tests/run_tests $LIBS
  else
    [ build_raylib.o -nt amalgam/raylib_amalgam.c ] || $CC -std=gnu99 -O2 -w -c amalgam/raylib_amalgam.c -o build_raylib.o
    $CC -std=gnu99 -O1 -g -Wall -Wextra tests/tests.c $MODS build_raylib.o -o tests/run_tests $LIBS
  fi
  exec ./tests/run_tests "$@"
fi
$CC -std=gnu99 -O2 -w -c amalgam/raylib_amalgam.c -o build_raylib.o
$CC -std=c99 -O2 -Wall -Wextra -pedantic src/main_umlec.c $MODS build_raylib.o -o umlec $LIBS
$CC -std=c99 -O2 -w demo/hello.c build_raylib.o -o hello $LIBS
echo "built ./umlec and ./hello"
