# How umlec works

A note for a new project that wants to learn from umlec: a small, fast, native C99 editor for UMLet diagrams (`.uxf` files),
built on raylib 6.5.0 (RGFW backend) and raygui, shipped as ONE generated C file (`dist/umlec.c`). The details are in `DESIGN.md`
(numbered sections), the commands in `README.md`. This note is the short version, with pointers.

## The idea in one paragraph

umlec reads a `.uxf` file into a list of elements, draws them with raylib primitives, lets a person edit them, and writes the
file back. The same code runs without a window: `--export` draws to a PNG, `--check` and `--fix` repair a diagram, so a program
or an AI can produce a diagram, repair it and look at the result without a person. The editor is the smallest part of the value;
the file format knowledge and the checks are the largest.

## The pieces (src/, in dependency order, see `src/MODULES`)

Everything without a window lives in modules with a header and a `.c` file. Only `main_umlec.c` (about 4000 lines) uses raylib for
the window, fonts, menus, dialogs and the main loop.

- util, model, style, uxf: the data. `Elem` is one element: kind (box, note, relation), shape, x y w h, text, points for arrows.
  `uxf.c` reads and writes the file, `style.c` reads the lines in an element's text (`bg=`, `lw=`, `lt=->`, `valign=`).
- view, order, glue, pick, edit: the camera, drawing order (layers), arrows that follow their boxes, hit testing, moving and deleting.
- undo, textedit, clipboard, palette: history, text editing, copy and paste, the templates in the right panel.
- update: the update check and the self-update (see below).
- check, fix: the repair tools (see below).
- icon, install: the embedded icon, `--install` and `--uninstall`.

A module that has no window code can be tested without a window. That is why umlec has 109 unit tests and 88 UI scenarios.

## What raylib gives you, and what it does not

raylib: a window with an OpenGL context, 2D drawing (rectangles, rounded rectangles, lines, triangles, text, textures), input,
render to a texture and save it as PNG. raygui: buttons and dropdowns. It has NO diagram shapes: umlec draws every class box, state,
actor, note and arrow itself. It also does its own text layout (fonts, word wrap, bold and italic lines) because UMLet's text rules
decide where the first line starts and how a divider line `--` is spaced.

## How a diagram is drawn

1. `load_uxf` reads `<element>` blocks: `<id>` (UMLClass, UMLState, Relation, UMLNote, ...), `<coordinates>` (x y w h at the file's zoom
   level; umlec converts everything to zoom 100% and always saves at 100%), `<panel_attributes>` (the text, with style lines)
   and `<additional_attributes>` (the points of an arrow, relative to the element's x and y, always stored at 100%).
2. `draw_elem` picks the shape (`SH_RECT`, `SH_ROUND`, `SH_ELLIPSE`, `SH_ACTOR`, `SH_SPECIAL`), fills it, draws the border with the line
   width and type, lays out the text, and draws the divider lines.
3. An arrow is a polyline. The arrow heads (`lt=->`, `<<-`, `->>>`, `<<<->>>`, dashed `.`, and so on) are drawn by `draw_head` at the first
   and last point; the labels `m1= m2= r1= r2=` sit near the ends.
4. A whole picture is drawn into a render texture and saved: `umlec file.uxf --export out.png --export-scale 2`.

## The rules UMLet applies, and why they matter (the hard-won part)

UMLet reads a `.uxf` file strictly, and a diagram that only looks right is not enough:

- Boxes sit on a grid of 10 (at 100% zoom). A file saved at zoom 80% has multiples of 8.
- Only the FIRST and LAST point of an arrow can stick to an element. An end sticks to every element whose border is LESS than 9 px
  away (distance to the sticking polygon: the rectangle for most elements, an octagon for use cases, own shapes for actors and packages).
  A stuck end follows its element when that element is moved. An end that is 9 or more away does not, and nothing on screen says so.
- UMLet cuts decimals instead of rounding (`int(x of the arrow) + int(point)`), and it converts at other zoom levels with integer
  division, so 667.5 + 12.5 is 679 for UMLet, not 680. This is the cause of the 1 px gaps and the slightly crooked arrows in real files.
- A program (or an AI) writing coordinates by hand gets these rules wrong. That is why `--check` and `--fix` exist.

## The loop for an AI (the thing to copy)

    write file.uxf  ->  umlec --fix file.uxf  ->  umlec --check file.uxf  ->  umlec file.uxf --export out.png  ->  look at the picture

- `--check` prints what UMLet would read differently from what was meant, one line each; exit 0 nothing, 1 something found, 2 unreadable.
- `--fix` puts it right: boxes (position and size, each to a multiple of 10), arrow points onto the grid, almost-straight arrows exactly
  straight, arrow ends onto the borders. It never touches the text of an element (scripts such as `customelement=` survive). It prints
  every change and writes the file (or a copy with `--out`). Running it twice changes nothing.
- The same functions power the **Check** button in the window; **Fix all** there is one undo step.
- Lesson learned: examples of a diagram drawn with exact coordinates (`examples/garage_door.uxf`), a sloppy copy and the fixed one
  (`garage_door_sloppy.uxf`, `garage_door_fixed.uxf`) are the best test and the best demo.

## How the app updates itself (`src/update.c`)

- The "Check for update" button asks GitHub's releases API which release is marked **Latest** (a unique address every time, because
  GitHub caches). Green = same version, red = a different one, gray = unknown or not connected. It offers whatever is Latest, also an
  older one, so a release can be rolled back by marking another release Latest.
- The wizard downloads the right file (Linux or Windows), checks its SHA-256 against `SHA256SUMS` from the same release, writes
  `umlec.new` next to the program and renames it over the old file (Linux can rename over a running program; Windows renames the running
  file aside to `umlec.exe.old` first). Then it restarts. The program's folder must be writable by the user: that is why `--install`
  uses `~/.local/bin`, not `/usr/local/bin`.
- The curl program runs as a child process (no HTTP library in the program). Tests replace the address and the browser command with
  environment variables and a tiny local web server.
- A release is made by pushing a tag `vX.Y.Z`: `.github/workflows/release.yml` builds the Linux and Windows files from `dist/umlec.c`
  and publishes them with `SHA256SUMS`.

## How it is built and tested

- `tools/amalgamate.py` puts raylib and raygui into one C file; `tools/make_single.py` puts raylib's amalgam, all modules and the main
  file into `dist/umlec.c`. One file to compile: `cc dist/umlec.c -o umlec -lGL -lX11 ...`. Private (`static`) names of different
  modules must differ, because they end up in one file.
- `./build.sh release --ui-runs 1` is the release check (10 steps): generated files up to date, gcc and clang without warnings under
  `-std=c99 -Wall -Wextra -pedantic`, the single file builds, the unit tests (gcc, clang, single file, sanitizers), 7 reference
  pictures, and the UI tests on a private virtual X display (Xvfb) with events sent to the program's own window only.
- Mutation checks: after writing a test, break the code on purpose (change a constant, a rounding) and see that a test fails.
- The UI tests are timing-sensitive under machine load: a failure that goes away on a rerun with `-j 2` is load, not a bug.

## Pitfalls we met

- A manual test of `--install` must set BOTH `HOME` and `XDG_DATA_HOME`: a fake HOME alone wrote into the real launcher folder.
- The X11 clipboard text was served with its terminating NUL byte until the amalgam was patched.
- A Windows window that is enlarged showed a black strip until the background was painted.
- On a German Windows keyboard Ctrl+Z and Ctrl+Y were swapped until keys were read by the key's position, not its letter.
- A wizard that says "up to date" from a cached answer is worse than no wizard: ask again on every click.

## Ideas that fit a code generator

- A state machine described in text (or an existing `.uxf` state diagram such as `examples/garage_door.uxf`) could produce both the
  diagram (through the `uxf.c` rules and `--fix`) and the C code.
- The one-table pattern (`CMDLINE` feeds `--help` and the Help window) works for any list of commands or keywords.
- The self-install (`--install`, one command, no sudo) and the embedded icon make a single downloaded file feel like an installed app.
