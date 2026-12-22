# umlec — Design Document

Status: draft, 2026-11-22

## 1. Goal

A lightweight, native re-implementation of [UMLet](https://www.umlet.com/) in C.

Motivation: UMLet is written in Java and needs a JRE, which uses a lot of memory
for a simple diagram editor. The target is a small native binary for Linux
(Omarchy), Windows and macOS, with a memory footprint of roughly 20-50 MB.

## 2. Decisions

| # | Decision | Rationale |
|---|----------|-----------|
| D1 | Language: **C99** for all application code | raylib and raygui are C99; widest compiler support (gcc, clang, tcc, MSVC 2013+). |
| D2 | GUI/rendering: **raylib** + **raygui** | Built-in 2D drawing, text, Camera2D, input, PNG export. Much faster to build than a sokol + stb stack. |
| D3 | **Amalgamate raylib first** into `raylib_amalgam.c/.h`, using the **RGFW** backend (pending test build) | Close to "one file, any OS". Drops `raudio` and `rmodels`. RGFW avoids the Objective-C requirement of GLFW on macOS. |
| D4 | Application code in a single source file, `src/main_umlec.c` (`umlec.c` until 2026-12-19), that `#include`s the amalgam | Build stays one `cc` command (`./build.sh app`; the single file `dist/umlec.c` builds with `cc umlec.c -o umlec <system libs>`). |
| D5 | Native file format: UMLet `.uxf` (XML) | Compatibility with existing UMLet diagrams. |
| D6 | MVP first, parity is a non-goal | Full UMLet markup, custom Java elements and PDF export are out of scope. |

Rejected alternative: sokol_app/sokol_gfx + stb_truetype. Truly single-file and
smaller, but needs a hand-written 2D and text layer. Can be revisited later because
the drawing layer is kept thin.

## 3. Language standard

- Application code: `-std=c99 -Wall -Wextra -pedantic`.
- Allowed: designated initializers, compound literals, `<stdint.h>`, `<stdbool.h>`.
- Avoided: C11/C17/C23-only features, GNU extensions (`typeof`, statement
  expressions) unless wrapped in macros, variable-length arrays (MSVC lacks them).
- The raylib amalgam may need `-std=gnu99` on Linux for POSIX feature macros.
  If so, isolate that to the amalgam translation unit; do not loosen the rest.

## 4. raylib amalgamation

### 4.0 Findings from fetching sources (2026-11-22)

- raylib: master `f5994221`, version **6.5.0**, in `third_party/raylib-src`.
- raygui: master `2a3c4790`, single header (`raygui.h`, ~6.5k lines), in `third_party/raygui-src`.
- raylib 6.5 has no `utils.c`; it has four desktop backends: GLFW, SDL, **RGFW**, native **Win32**.
- GLFW needs Objective-C `.m` files on macOS (`cocoa_*.m`) -> cannot be pure C.
- **RGFW** (`src/external/RGFW/RGFW.h`, one 16k-line header) drives macOS through the
  Objective-C runtime (`objc_msgSend`) from plain C, so it needs no `.m` file and
  no `-x objective-c`. It also supports X11 and Wayland on Linux and Win32 on Windows.
- Candidate amalgam backend: **RGFW on all desktops** (to be verified by a test build).
  Fallback: native Win32 backend on Windows, GLFW only if RGFW fails.
- Dropped modules: `raudio`, `rmodels` (and their deps miniaudio, dr_*, tinyobj, cgltf, ...).

Sources to merge: `rcore.c` (which includes its platform backend), `rshapes.c`,
`rtextures.c`, `rtext.c`, `utils.c`, `rglfw.c` (already a unity build of GLFW).

Known problems:
- **macOS**: avoided by choosing RGFW (GLFW's Cocoa backend would need Objective-C).
- **Static name/macro collisions** between modules must be found and renamed.
- **Platform selection** via `#ifdef _WIN32 / __APPLE__ / __linux__`.
- **System libraries remain external**:
  - Linux: `-lGL -lX11` (plus Wayland libs if enabled), `-lm -lpthread -ldl`
  - Windows: `-lgdi32 -lwinmm`
  - macOS: `-framework Cocoa -framework OpenGL -framework IOKit`
- Expected size: roughly 40-60k lines.

Tooling: `amalgamate.sh` (or Python) generates the amalgam from a raylib source
checkout. The checkout is downloaded into its own directory and treated as untrusted
data; scripts live elsewhere.

### 4.1 Amalgamation results (2026-11-22, Linux only)

- `tools/amalgamate.py <raylib-src> <raygui-src> amalgam` generates `amalgam/raylib_amalgam.{c,h}` + `raygui.h` (~84.6k lines).
- Builds warning-free with `gcc` and `clang`, **even with `-std=c99`** (no `gnu99` needed on Linux).
- Smoke test `demo/hello.c` (`./build.sh app`) opens a window via RGFW/X11, OpenGL 4.6, runs at 60 FPS.
- Measured memory: ~52 MB RSS for a window + raygui (the 20-50 MB estimate was slightly low).
- Two upstream workarounds, both applied by the script:
  - `stb_image_resize2.h` re-includes itself and cannot be inlined -> replaced by a small bilinear `stbir_resize_uint8_linear` (only used by `ImageResize()`).
  - minigamepad (bundled with RGFW) has an infinite loop in `mg_gamepads_free()` -> `CloseWindow()` hung at 100% CPU. Patched (exact-match assert, fails loudly if raylib changes it). Should be reported upstream.
- Not yet verified: Windows and macOS builds.

## 5. MVP scope

- Canvas with pan and zoom (`Camera2D`), grid.
- Elements: class, note, relation (lines with arrowheads).
- UMLet-style text markup in a properties panel (e.g. `Name`, `--`, fields, `--`, methods).
- Select, move, resize, delete, multi-select.
- Load/save `.uxf`.
- PNG export.

Later: sequence, use case, activity diagrams; SVG export; more markup.
Non-goals: full UMLet parity, Java custom elements, PDF/EPS export.

## 5.1 Performance requirement

UMLet gets slow with many boxes (user report). umlec must stay smooth with
thousands of elements. Design consequences:

- Elements are plain structs in a contiguous array; no per-element objects or widgets.
- **Draw culling**: skip elements whose bounds are outside the camera view.
- **Cache rendered text/layout**: parse markup and measure text only when an element's
  text changes, never per frame.
- **Spatial index** (uniform grid) for hit-testing and relation snapping, instead of scanning all elements.
- **Redraw on demand**: render only when input or state changed (`EnableEventWaiting()`),
  so an idle diagram costs little (measured ~9% of one core at 60 FPS, mostly the toolbar/panel/palette redrawn every frame; could be cut by caching the UI or lowering the idle frame rate).
- Batch draw calls (raylib batches shapes automatically; keep draw order texture/state-friendly).
- Benchmark: a generated test file with 1k / 5k / 20k boxes; target 60 FPS pan/zoom at 5k on this machine.

### 5.2 MVP status (2026-11-22)

`src/main_umlec.c` (~1000 lines when this was written, C99, `-Wall -Wextra -pedantic` clean) implements:
- `.uxf` load/save with UMLet's zoom-level rescaling; ids and unknown elements preserved.
  Verified by round-trip on all 40 `.uxf` files in the UMLet repo (ids, coordinates, text,
  relation points identical; second save is byte-stable).
- Elements: class (sections, `--` dividers, `_underline_`), note, use case (ellipse), state
  (rounded), text, generic rect; relations as polylines with open/hollow/filled arrowheads,
  diamonds, dashed lines; markup keys `lt bg fg lw halign` (other keys parsed and ignored).
- Canvas: pan (right/middle drag, Space+drag), zoom to cursor, grid snap, fit view, rubber-band
  and shift multi-select, move, resize, relation endpoint drag, delete, duplicate, arrow-key nudge.
- Properties panel with hand-written multi-line editor; toolbar (Class, Note, Relation, Del, Save, Fit);
  drop a `.uxf` file on the window to open it.
- Rendering: scene is drawn into a texture only when something changed; idle frames just
  blit it. Off-screen culling; text skipped below 40% zoom.

Benchmark (`./umlec bench/bN.uxf --bench [--zoom Z]`, whole scene redrawn *every* frame,
small ~940x500 window, Intel HD 630, no vsync):

| elements | zoom 1.0 | zoom 0.5 | fit (all visible) |
|---|---|---|---|
| ~10k (5k classes + relations) | 1.05 ms | 1.5 ms | 2.1 ms |
| ~40k (20k classes + relations) | 2.1 ms | 2.4 ms | 3.9 ms |

Glued relations (done): UMLet's `.uxf` has no attachment field, so attachment is derived from
geometry. An endpoint (first/last point) within 5 world units of an element's border counts as attached.
On move, resize and arrow-key nudge the endpoint is re-placed from its fractional position on the
element (`glue_build` / `glue_update`); relations that are themselves selected move as a whole and
are not glued. Covered by `./umlec --selftest` (mutation-checked). The 5-unit tolerance is only
validated on synthetic data and grid-snapped placement, not on real user diagrams (UMLet's repo has none).
Not done: endpoints do not snap to a border when dropped near one; ellipse/rounded shapes use their
bounding rectangle as the border; glue is not shown visually.

Palettes (done): the right panel is split into a palette (dropdown + scrollable 2-column grid of live
previews) and the Properties editor. Like UMLet: a single click only selects/highlights an item, a double-click places it at the
view centre, and dragging it onto the canvas places it at the (grid-snapped) drop point (ghost preview).
On the sheet, double-clicking an element makes a copy of it (of the whole selection if it is part of one). Four original palettes (UML Class, State Machine, Use Case,
Generic) defined in `palettes_init()`; items are ordinary `Elem` templates, so previews use the normal
renderer and placing is a deep copy. New shapes: actor stick figure (`UMLActor`) and `UMLSpecialState`
(`type=initial|final|decision|termination|flow_final`, history drawn as a plain circle).
Palette items are our own content, compatible with UMLet ids/markup; UMLet's palette files are not used.
Not done: user-defined palettes / loading palette `.uxf` files, sequence/activity/component palettes
(need UMLet's `UMLSequenceAllInOne`-style custom elements), palette preview caching (redrawn each frame).

Testing: `./umlec --selftest` (glue + palette logic, no window). `tools/xtest_drive.c` injects real
pointer events through XTest (build: `gcc tools/xtest_drive.c -o xtest_drive -lX11 -lXtst`; run
`./xtest_drive drag|click|dblclick|sheetdbl|move <outdir>` from the project root) and the app's `--exit-save` /
`--shot-frame` hooks capture the result. Verified this way: single click places nothing, palette double-click places at the view centre,
drag places at the exact snapped drop point, sheet double-click copies the element, and dragging a class
moves its glued arrow end while the other end stays. The first version of the driver was flaky (3 misses in
~14 runs, cause not pinned down; likely pointer focus right after the tiling window manager resizes the
window); after adding a longer wait and a pointer wiggle it passed 10/10 plus the final 5-scenario run.
The driver is Linux/X11 only.

After adding the palette the redraw-everything benchmark rose (fit view: ~10k elements 2.1 -> 3.0 ms,
~40k 3.9 -> 5.5 ms/frame), still far under 16 ms.

Undo/redo (done): Ctrl+Z, Ctrl+Y / Ctrl+Shift+Z and toolbar buttons (greyed out when unavailable).
- All document changes go through `touch()`; at the end of a frame in which the document changed and no
  drag is in progress, `undo_commit()` records a history state (so a whole drag/resize = one step).
- A state is an array of pointers to immutable ref-counted element records (`Rec`). Unchanged elements
  share their record with the previous state; matching uses a 64-slot look-ahead so deleting elements
  does not shift-and-copy everything after them. Bounded: 200 states and 192 MB of records.
- Typing bursts (gaps < 1 s) merge into one step; any other action ends the burst.
- After undo/redo the elements that differ from the state being left are selected (undo of a delete
  selects what came back). The window-title `*` follows "differs from the last saved state".
- Saving or loading resets/anchors history (`undo_reset`, `save_doc`).
- Measured (`./umlec --undobench file.uxf`, ~40k elements): snapshot 8 ms / 5.7 MB; commit after moving
  one element 3.5 ms, +0 MB; after deleting element 0, +0 MB; worst case "move everything" 19 ms / 11 MB
  per step (so ~17 such steps fit the budget); undo/redo 7-13 ms.
- Not undoable: selection, view (pan/zoom), and the palette choice. The history is not saved to disk.
- Tested by `./umlec --selftest` (mutation-checked: 4 deliberately broken variants all fail it) and by
  real key/mouse input via `tools/xtest_drive.c` modes `undo`, `redo`, `type`, `undotype`.

Embedded font (done): "cUmlet Sans", a 23.5 KB subset (375 glyphs: Latin, Latin-1, Latin Extended-A, typographic
punctuation, arrows, a few math symbols) of Liberation Sans 2.1.5, generated by `tools/make_font.py`
(needs `pip install fonttools`) into `font_data.h` (121 KB of source). Liberation Sans is SIL OFL 1.1;
"Liberation" is a Reserved Font Name and a subset counts as modified, so the family is renamed and the
copyright/licence strings are kept; the licence text is in `assets/LICENSE-LiberationSans-OFL.txt`.
Text is rasterised lazily at 26 pixel-size buckets (6..64 px) and drawn with the nearest one (<= ~8 %
scaling); a precomputed table maps pixel size -> bucket so choosing a font costs nothing per text line.
Positions are snapped to whole pixels. raygui widgets use the same font. If loading ever fails the app
falls back to raylib's built-in font. No bold/italic yet (`*bold*`, `/italic/` markup is parsed but not styled).

PNG export (done): toolbar "PNG" button or Ctrl+E (Shift / Ctrl+Shift+E = 2x). Renders the whole diagram
(all elements, 10 units margin, white background, no grid, selection hidden) into an off-screen texture and
writes `<diagram>.png` / `<diagram>@2x.png` next to the `.uxf` (`diagram.png` in the current directory for an
unsaved diagram). At scale > 1 stroke widths scale too. The scale is reduced automatically past 16384 px per
side or 64 Mpx (the status line says so); below 40 % scale, text is not drawn (same level-of-detail rule as
the canvas). CLI: `./umlec file.uxf --export out.png [--export-scale 2]`. No file dialog yet (fixed name).
Tested with the CLI on UMLet's palette files, and with real input (`xtest_drive` modes `export`,
`export2x`, `exportbtn`) including a check (`tools/png_info.py`) that a selected element leaves no selection
colour in the image.

Rubber-band selection (done): like CAD tools and the original UMLet, the horizontal drag direction decides.
Dragging left -> right selects only elements completely inside the rectangle (a relation when all its
points are inside); dragging right -> left selects everything the rectangle touches. The rectangle is solid
blue for "inside" and dashed green for "touching". A zero-size drag (a plain click) selects nothing.
`rubber_select()` is unit-tested in `--selftest` (mutation-checked against the old always-touching rule) and
by real mouse input (`xtest_drive` modes `rubberlr`, `rubberrl`, `holdlr`, `holdrl`). Assumption: the two
mixed diagonals (upper-right -> lower-left, lower-left -> upper-right) follow the horizontal direction.

Test-harness note: an earlier version of `xtest_drive` left the mouse button logically pressed after the
`hold*` modes, which made the NEXT run's press get lost (looked like random flakiness, 1 in 3 runs). The driver
now always releases the button and modifiers on exit.

Selection modifiers (done): Ctrl (Cmd on macOS) and Shift behave the same: clicking an element adds it to the
selection and keeps everything already selected; clicking an already selected element removes it (toggle).
They also keep the existing selection when starting a rubber band on empty canvas, and a modifier+click is never
treated as a double-click copy. Verified with real input (`xtest_drive` modes `ctrlclick`, `shiftclick`,
`plainclick`). The app prints `events: keys=N clicks=M` next to the history line when `--exit-save` is used, so a
failed injected-input run can be told apart (events never arrived = harness/focus problem) from a real bug.
Open question: in 2 early batches 5 of 15 injected-input runs lost an event ("nothing deleted") and I could not
attribute them (traced runs were always correct; 27 consecutive later runs passed). Not reproduced since.

Clipboard (done): Ctrl+C / Ctrl+X / Ctrl+V (Cmd on macOS) on elements.
- Copy serialises the selected elements as `.uxf` text (same writer as Save, `uxf_to_string(true)`) into an
  internal buffer and the OS clipboard, so it also works between two umlec windows, and a `.uxf` snippet from a
  text editor can be pasted. Paste parses that text (`uxf_parse`, which handles UMLet's zoom-level rescaling),
  appends the elements shifted by 20 units (growing by 20 per repeated paste since the last copy) and selects
  only them. Cut = copy + delete. Everything goes through `touch()`, so each is one undo step.
- Text editor focus: Ctrl+C always copies elements; Ctrl+X is ignored (with a status hint) while the text
  editor has focus so a habitual keypress cannot delete a whole element; Ctrl+V pastes elements when the
  clipboard holds diagram text, otherwise plain text goes into the editor. (The editor has no text selection
  yet, so there is no text copy/cut.)
- Refactor: `load_uxf`/`save_uxf` now sit on `uxf_parse` (appends, offset, optional selection) and
  `uxf_to_string`; verified byte-identical output against the previous build on 42 files.
- Tests: `--selftest` (copy only the selection, escaping of `< > &`, offsets/cascade, relation geometry,
  zoom-level rescale on paste, garbage rejected, undo of paste/cut; 5 deliberately broken variants all fail it)
  and `./umlec --clip-test` (OS clipboard round trip through the window layer; it opens a small window and
  overwrites the user's clipboard). The key handling in the main loop (Ctrl+C/X/V) has NOT been exercised with
  real key events: the user asked not to inject input into the live desktop (see test-harness notes).

Keyboard layouts (done): raylib/RGFW report keys by PHYSICAL position (a US-QWERTY name for each position). On a
QWERTZ keyboard (Swiss/German) the key labelled Z therefore arrives as KEY_Y, which made Ctrl+Z redo and Ctrl+Y
undo. All letter shortcuts (Z Y X C V S D A E F) now go through `key_for(letter)`: it asks `GetKeyName()` which
physical key currently produces that letter, falls back to the US position if unknown (e.g. non-Latin layouts),
and refreshes about once a second so a layout switch while running works. raylib's `GetKeyName()` is not
implemented for the RGFW backend, so `tools/amalgamate.py` patches it in using RGFW's own
`RGFW_physicalToMappedKey()` (X11: `XkbKeycodeToKeysym`, group 0; Windows: `ToUnicodeEx`). Text typed into the
editor was never affected (it uses character events). `./umlec --keymap` prints the active bindings. Verified on
this machine's Swiss layout (Ctrl+Z -> physical Y position, Ctrl+Y -> physical Z position) but NOT with a real
key press (no input injection into the live desktop). Caveats: only X11 group 0 is consulted (a second layout
group with a different letter arrangement is not tracked); macOS (RGFW Cocoa) and Windows paths are untested.
Test-harness note: `xtest_drive` picks keycodes with `XKeysymToKeycode`, i.e. it follows the current layout, and
the earlier injected-key tests passed because the X keymap was still US-style when they ran.

Typing AltGr characters (done, Linux/X11): RGFW creates characters in one of two ways. With an X input-method
context it uses `Xutf8LookupString` (correct). Without one - typical on Xwayland, and the case on the author's
Swiss-keyboard session - it falls back to `XkbKeycodeToKeysym` at levels 0 and 1 only, so AltGr+key typed the plain
character (AltGr+a-umlaut gave a-umlaut, not `{`; `[ ] \ @ # | ~` were unreachable). `tools/amalgamate.py` now patches
that fallback to call a new helper `amalgam_x11_keychar()` which uses `XLookupString` with the complete key state
(modifiers + layout group; Latin-1 bytes, Unicode keysyms, EuroSign; Ctrl combinations produce no character). It also
no longer queues a bogus code point 0 for non-printable keys. `./umlec --keychar` feeds synthetic key states to that
helper against the real keymap (no key events involved) and lists what plain/Shift/AltGr produce: on the Swiss
layout AltGr+a-umlaut = `{` and AltGr yields `} [ ] \ @ # | ~ EUR << >>` etc., all inside the embedded font subset.
On Windows AltGr is reported as Ctrl+RightAlt, so "ctrl" is now ignored while RightAlt is down (otherwise AltGr
typing would trigger shortcuts and be dropped) - not testable here.
Limitations: dead keys (^ ` ~ acute, diaeresis followed by a letter) and compose sequences are not composed in this
fallback path (no `XComposeStatus`); IME input (CJK) is untouched. Verified with synthetic states, NOT with a real
key press (no input injection into the live desktop).

Held keys (done): raylib's RGFW backend clears `keyRepeatInFrame[]` every poll but never sets it (the GLFW, SDL,
Win32, web and DRM backends do), so `IsKeyPressedRepeat()` was always false and a held Backspace / Delete / arrow key /
Ctrl+Z acted as a single press (typed letters still repeated: they arrive via character events). RGFW itself detects
repeats (release+press pair at the same time -> `repeat` flag), the backend just dropped it. `tools/amalgamate.py` now
sets `keyRepeatInFrame[key]` when the event carries the repeat flag or the key was already down. System repeat delay
and rate are respected because the OS generates the repeats. Consequence handled: a burst of arrow-key nudges is
merged into one undo step (`UC_NUDGE`, like typing bursts with `UC_TYPE`; 1 s gap ends a burst). Verified: selftest
(mutation-checked); the repeat path itself is NOT tested with real held keys (no input injection into the live
desktop) - hold Backspace in the text editor / an arrow key with a selection to see it.

Dead keys (done, Linux/X11): the key-press fallback patch now lives in `tools/x11_keychar.inc` (generated by
`tools/make_x11_keychar.py`; 161 accent+letter pairs derived from Unicode canonical compositions, restricted to what
the embedded font covers) and is spliced into RGFW by `tools/amalgamate.py`. A dead key produces nothing and is
remembered; the next character is combined with it. Dead key + space, or the same dead key twice, gives the accent
itself; an impossible pair gives the accent followed by the letter (`~` `e` -> `~e`); keys that produce no character
(Backspace, Enter, arrows) cancel a pending dead key, pure modifiers do not. `./umlec --keychar` lists the dead keys
of the current layout and runs "dead key, then a / e / dead key again" through the real keymap (Swiss layout verified:
`^`+a = a-circumflex, `"`+a = a-umlaut, acute+e = e-acute, `~`+a = a-tilde ...). The accent table is also unit-tested
in `--selftest`. Not covered: compose sequences (Multi_key), IME input, accents whose stand-alone form is not in the
embedded font are dropped when the combination does not exist. Verified with synthetic key states, not real presses.

Undo granularity (changed): typing was merged into one undo step while no pause exceeded 1 s, so typing a whole line
and pressing Ctrl+Z removed everything. Now a space or Enter/Tab ends a word: the next typing starts a new undo step
(each word, with its trailing space, is one step); a pause > 1 s, any other action, and deleting also separate steps
as before. Selftest covers it (mutation-checked).

Selection after undo/redo (changed): the first rule ("select every element whose stored data differs") was wrong - moving
Circle also changes its glued arrow, so undo selected the arrow too, and it re-selected things after the user had
deselected. Now every element has a stable `uid` (runtime only, not in `.uxf`; records carry it and only match the same
element), and undo/redo keep each element's selection state; only elements that were NOT in the document before the step
(a deleted class that comes back, a redone paste/add) become selected, so you can see what returned. Selftest covers move
+ glued arrow, deselected state, and reappearing elements (two deliberately broken variants fail it).

Idle CPU (done): before, the app redrew the whole UI 60 times a second even when nothing changed (~8.4 % of one core).
Now, after 0.25 s without activity (mouse movement/buttons/wheel, a held key or key press, resize, drop, a redraw,
a drag) the main loop stops drawing and blocks until the next window/input event, or until something must be redrawn
by itself: the text-cursor blink (next on/off switch), the status message expiring, or a 1 s safety repaint (covers
a window that was uncovered on a non-compositing X server). Whatever wakes the loop is ingested with
`PollInputEvents()` before the frame logic reads input, so no event is lost or delayed by a frame.
- raylib's RGFW backend only polls (`EnableEventWaiting` is not implemented), so `tools/amalgamate.py` patches in
  `amalgam_WaitForEvents(seconds)`: RGFW's `RGFW_waitForEvent` (X11: `poll()` on the display connection) on
  X11/Wayland/Windows; elsewhere a short sleep, because RGFW's macOS wait passes milliseconds to a seconds API.
- Idle mode is off for scripted runs (`--frames`, `--shot`, `--bench`) so they keep counting frames.
- The toolbar fps figure is only refreshed while busy (it would otherwise show a meaningless low number).
- Measured (`./umlec --run-seconds N`; CPU of a 3 s vs a 13 s idle run): sample diagram 0.08 % of one core
  (was 8.4 %), 40k-element diagram 0.9 % (the remainder is a few O(n) selection scans per repaint).
- Wake-up verified with synthetic pointer events sent to the app's own window only (`tools/xsend_motion.c`, XSendEvent,
  no XTest): 0 event-ended waits without events, 2 with three events (the third arrived inside the busy window).
  NOT verified with real input (cursor blink needs a focused editor; macOS/Windows paths untested).

Single-file build (done): `python3 tools/make_single.py` (or `./build.sh single`) writes `dist/umlec.c`, one 4.5 MB / ~97k-line
C file that needs nothing but a C compiler and the system graphics libraries (build commands for Linux, Windows/MinGW and
macOS are in its header comment). Order inside the file: licence notices, `_GNU_SOURCE` (before any system header),
raylib public header, the application with raygui and the embedded font inlined at their `#include`s, and the raylib
implementation LAST so none of its macros or helpers can leak into the application code. No name collisions turned up:
it compiled on the first attempt. The generated file carries the notices for raylib (zlib), raygui (zlib) and the OFL
text of the font; RGFW/stb notices stay inline in their code. umlec's own code is under the MIT licence (file `LICENSE`; the header of `dist/umlec.c` says so).
- Verified on Linux: compiles with gcc and clang, `-std=c99` and `-std=gnu99`, `-O0` and `-O2` (92 warnings under
  `-Wall -Wextra`, all in bundled third-party code, hence `-w`); `--selftest` passes in all four variants; screenshots
  match the multi-file build pixel for pixel except the live fps digits; PNG exports and saved files are byte-identical;
  `--keymap`, `--keychar`, `--clip-test` work; idle CPU 0.07 % of one core; binary 1.3 MB.
- NOT verified: Windows and macOS (no such system or cross-compiler here: no mingw, zig or macOS SDK). The Windows
  and macOS command lines in the header are the library lists raylib/RGFW document; MSVC is untried. Expect to fix
  small things the first time it is built there.
- Rebuilding everything from scratch needs the pinned sources (not in the repo, `third_party/` is ignored): raylib commit
  `f5994221b4a1b57cae9e2f8871503cd309e12f14` (6.5.0), raygui `2a3c4790c6a887075ee192e44892916ed210c2e6`, Liberation Sans 2.1.5
  and `pip install fonttools`; then `tools/amalgamate.py`, `tools/make_font.py`, `tools/make_x11_keychar.py` (only when the
  accent table changes), `tools/make_single.py`. `dist/umlec.c` is committed so that a fresh checkout can build without any of that.

Resize handles (done): a single selected box now shows eight handles - the four corners and the middle of each side - and
any of them can be dragged. A side handle changes one dimension only; a left/top handle moves that edge while the opposite
edge stays fixed; moved edges snap to the 10-unit grid (absolute grid lines) and a box keeps a minimum size of 2 grid
cells. Boxes smaller than 28 px (on screen) in one direction drop the side handles of that direction, where they would
only overlap the corners. The grab area is +-8 px (square, nearest handle wins). Hovering a handle shows the matching
resize cursor (raylib's cursor numbers match RGFW's for 0..8, checked); the cursor only changes when the mouse moves.
Glued arrows follow a resize from any handle (the fractional-position glue handles origin changes). Multi-selections show
only the outline (no handles); relations keep their own endpoint handles. The geometry lives in pure functions
(`handle_hit`, `resize_rect`, `handle_cursor`) covered by `--selftest` (4 deliberately broken variants all fail it), including
a glued arrow on the LEFT edge while the top-left corner is dragged. `--select N` pre-selects element N (screenshots).
Not verified with a real mouse drag (no input injection into the live desktop) nor the cursor shapes on screen.

Resize cursors (fixed): with raylib's cursor names, top-left/bottom-right used RESIZE_NWSE and top-right/bottom-left
RESIZE_NESW. On X11 RGFW maps those two to the single-arrow core cursors `top_left_corner` / `top_right_corner`, which
point UP at the bottom corners (reported by the user). Each corner now uses its own directional cursor via
`amalgam_SetMouseCursorRGFW()` (an amalgam patch that sets RGFW's standard cursor by RGFW number, since raylib's
`MOUSE_CURSOR_*` has no NW/NE/SE/SW); the patch carries compile-time checks that RGFW's numbering is still 9/11/13/15, so a
renumbering upstream breaks the build instead of showing wrong cursors. Side handles keep the double-headed arrows.
`handle_cursor()` is unit-tested; `./umlec --cursor-test` sets every cursor on a real window (smoke test). What the cursor
LOOKS like cannot be captured by a screenshot: checked by reading RGFW's X11 table (SE -> bottom_right_corner etc.), and by the user.

Arrow editing (done, modelled on UMLet): a single selected arrow shows a filled circle at each end and at each joint, and a
square in the middle of its longest segment. Dragging a circle moves only that point (grid-snapped; end circles as before);
dragging the square moves the whole arrow; clicking another spot on the line of the selected arrow inserts a joint there and
starts dragging it at once (so click-and-drag bends the line); a double-click on a joint removes it (my addition: UMLet's rule
for removal is not known to me; end points and the last two points are never removed; at most 128 points). An unselected
arrow behaves as before (the first click selects it; dragging its line moves it). In a multi-selection an arrow only marks its
two ends. Hit areas are in screen pixels (+-8 for circles/square, 6 for the line); priority: circle, square, line. The geometry
is in pure functions (`rel_hit`, `rel_mid`, `rel_insert_point`, `rel_remove_point`) covered by `--selftest` (5 deliberately
broken variants all fail it). Not verified with a real mouse (no input injection into the live desktop), only with unit
tests and screenshots (`--select N` pre-selects element N).

Files: dialog, prompts, menu (done). Decision: an in-app dialog (same on every OS, testable here, nothing extra to install) instead of
OS dialogs - Linux has no standard one here (no zenity/kdialog/portal installed) and Windows/macOS native code could not be tried by the
author. A native Windows dialog could be added later as an option with this one as the fallback.
- Dialog (`dlg_*`): modal Open / Save As with an editable folder field, an Up button, a list (".." first, folders, then `*.uxf`, case-insensitive,
  hidden entries left out), a name field, Open/Save + Cancel. Enter accepts (in the folder field it navigates), Esc cancels, Up/Down/PgUp/PgDn/Home/End
  move the selection, Backspace goes up, double-click opens a folder / a file, the wheel scrolls. Paths use '/' everywhere and are made canonical
  (`path_resolve`: no `.`/`..`, drive letters kept); typed relative folders are relative to the dialog's folder. File names are cleaned
  (`dlg_clean_name`: ".uxf" appended when missing, no separators or reserved characters). The dialog opens in the folder of the current file, else
  the last folder used this session, else the working directory (not remembered across runs).
- raygui's text box has no selection, so a field that just got focus is "fresh": its text counts as selected and the first edit (typing, pasting,
  Backspace) replaces it - typing a new name over the suggested `diagram.uxf` works as expected (found by the end-to-end test: it first produced
  `diagram.uxfmytest.uxf`).
- Prompts (`MSG_*`): "Save changes?" (Save / Discard / Cancel) before New, opening a file (dialog, drop) and closing the window; "File exists - Replace?"
  when saving over a file (Enter never means Replace); an error box for unreadable files. "Save" without a file name goes through Save As and then
  continues with what was pending. **Save on an unsaved diagram no longer writes `diagram.uxf` into the working directory silently**: it opens Save As.
- File menu (toolbar "File"): New, Open..., Save, Save As..., Export PNG, Export PNG 2x, Quit, with shortcuts Ctrl+N / O / S / Shift+S / E. The PNG
  button left the toolbar for the menu to make room.
- Closing the window: the close request is captured right after the poll that delivers it, because raylib clears its flag at EVERY poll. This also
  fixes a bug introduced by the idle mode: a click on the close button while the app was idle could be wiped by EndDrawing()'s poll and ignored
  (reproduced with the previous build: it kept running after the close message; the new one exits at once).
- While a dialog/menu with a text cursor is open the app keeps redrawing; a plain prompt lets it idle.
- Tests: `--selftest` covers the pure logic against real temporary folders (paths incl. Windows-style, listing/sorting/filtering, accept rules for Open and
  Save As, overwrite confirmation, the whole unsaved-changes state machine incl. Save-without-name -> Save As -> continue, error boxes, cleanup);
  `tools/test_files_ui.py` drives the real program end to end with synthetic key/mouse/close events sent to ITS WINDOW ONLY (`tools/xsend_script.c`,
  XSendEvent; the real pointer, keyboard focus and other windows are never touched): Save As by typing, Open by double-click and by typed name, folder
  navigation, New with Cancel/Discard/no prompt, Open with Save-then-open, overwrite Cancel/Replace, close with Save/Discard/Cancel, File menu.
  Test hooks: `--dialog open|save`, `--dialog-dir`, `--msg unsaved|overwrite|error`, `--menu`, `--modify`.
- Not verified: Windows and macOS (drive-letter switching works only by typing a path in the folder field); a real mouse/keyboard session.

Known gaps / next steps:
- No SVG/PDF export, no export dialog (fixed file name), no export of a selection only; no native file-open dialog (CLI arg or drop).
- Only the regular weight is embedded: no bold/italic text styling, no non-Latin scripts.
- Special UMLet elements not drawn specially (`UMLSpecialState`, actor, package tab, sequence, ...).
- Culling is a linear scan (cost grows with total element count even if few are visible);
  add the spatial grid when needed. Hit-testing is also linear (only on click).
- Markup keys such as `m1/m2/r1/r2` (relation labels) are ignored.
- Only Linux/X11 verified. `src/main_umlec.c` now includes `font_data.h` and the amalgam headers; a single-file distribution (everything inlined) is still to do.

## 6. Architecture (rewritten 2026-12-20, replaces the 2026-11-22 sketch)

### 6.1 Build units

| Path | Role |
|---|---|
| `src/*.h` + `src/*.c` (a pair per module) | The parts of the program, listed in dependency order in `src/MODULES`; each is compiled on its own. See 6.2. |
| `src/main_umlec.c`, `src/font_data.h` | What is not yet a module: the window, the main loop, drawing, dialogs, tabs, update. Includes the module headers and `../amalgam/...`. |
| `amalgam/` | raylib + raygui as one generated file (`tools/amalgamate.py`). Not in git. |
| `dist/umlec.c` | GENERATED single file for others (`./build.sh single`). Never edited. |
| `tests/` | `tests.c` includes `src/main_umlec.c` (main renamed) and the `test_*.inc` files; utest.h. |
| `tools/` | Generators, UI-test helpers (Xvfb, XSendEvent), release check. |

### 6.2 Modules (started 2026-12-21)

A module is a header with the interface and a `.c` file with the implementation; what the header does not declare is `static` in the `.c`.
`src/MODULES` lists them, dependencies first; `build.sh`, `tools/release_check.py` and `tools/make_single.py` read that list.
The single file `dist/umlec.c` has every header once (where it is first included) followed by the `.c` files in that order, then `main_umlec.c`.

| Module | Holds | Knows |
|---|---|---|
| `util` | checked allocation, `clampf`, `snap`/`GRID`, the trace log (`TRACE`, `tq`), `ui_now` | libc |
| `model` | `Elem`, the document globals (`E`, `nE`, `help`, `cur_path`, `modified`, `rev`, `order_dirty`), text buffers, arrow point editing | util; raylib's header for the types `Color` and `Rectangle` only |
| `style` | `parse_style`, `style_ensure`: UMLet's markup of the text | model |
| `uxf` | reading and writing `.uxf` files, `Str` | model |
| `view` | the camera `cam`, the "draw again" flag `dirty`, `sxf`/`syf`/`to_world` | util; raylib's `Vector2` |
| `order` | the stacking order `ord[]`: by layer, then by z | model, style |
| `glue` | arrow ends that lie on an element's border and follow it (`glue_build`, `glue_update`) | model |
| `pick` | what is under the mouse (`hit_test`, `rel_hit`), the selection, rubber band | model, view, order |
| `edit` | move, delete, duplicate the selected elements | model, view |
| `undo` | the history of states, undo/redo, the saved baseline (`save_doc`) | model, uxf |
| `textedit` | the text cursor and selection of the Properties box (`ed_pos`, `ed_move`, word and character steps, `ed_target`) | model |
| `palette` | the element templates of the palettes (`PAL[]`, `palettes_init`) and `place_template` | pick, style, textedit, view |
| `update` | the check against GitHub, download, SHA-256, install, restart; curl as a child process (Linux and Windows) | util, view |
| `clipboard` | `clip_store` / `clip_insert`: elements as `.uxf` text and back | model, uxf, view, textedit |

The update wizard and the toolbar button (raygui) stay in `main_umlec.c`; so do the palette drawing and the keyboard and mouse side of the editor (`editor_input`, `key_for`) and the calls of the operating system clipboard (`clip_copy_ui`, `clip_paste_ui`) stay in `main_umlec.c` until the input and rendering parts become modules.
What the window does after an undo (leave the editor, end a drag) is `do_undo`/`do_redo` in `main_umlec.c`; the module only moves the document (`undo_back`/`undo_forward`).
None of them opens a window, so a command line tool (`--check`, `--fix`) can use them. The rest of `main_umlec.c` is cut out of it module by module, bottom-up.
Exported names that are not obviously a module's own carry its prefix (`style_ensure`, `elem_classify`); the others keep their old names for now.

The application is compiled BEFORE `windows.h` and cannot include it. The few Windows calls it needs
live in the amalgam: `amalgam_ProcStart`, `amalgam_ProcPoll`, `amalgam_ProcKill`, `amalgam_ExePath`.

### 6.2 Parts of `src/main_umlec.c` (file order; each starts with a banner comment)

1. model (`Elem`, `E[]`, undo identity) and tracing (`--trace`)
2. text buffer and element lifecycle; style parsing (`parse_style`: the markup of an element)
3. relation editing, view helpers
4. UXF I/O (hand-written XML reader/writer, zoom-level rescaling)
5. rendering: fonts, strokes, smooth edges, word wrap, resize handles, draw order (layer, then z)
6. PNG export
7. hit testing, glued relation endpoints
8. properties editor (own multi-line editor; raygui text boxes are too basic) and text selection
9. undo/redo, clipboard
10. palettes
11. files: dialogs, paths, folder listing; documents and tabs
12. Help (keys and mouse table, keywords for element text)
13. update: check, installation pieces without network, child processes, install, wizard
14. right-click menu, scroll bars, tab bar
15. undo benchmark, `main()` (the frame loop)

### 6.3 How the parts work together

- State is file-level `static` data: `E[]`/`nE`, `cam`, `modified`, `rev`, `dirty`, `order_dirty`.
  Every change goes through `touch()` (bumps `rev`); an undo step is committed when `rev` has moved
  after a finished action, not during a drag.
- Parsed text and layout are cached per element (`parsed`); markup is parsed only when the text changes.
- Redraw on demand: the frame loop sleeps until an event arrives (`EnableEventWaiting`), and renders only when `dirty`.
- Network and processes: `curl` runs as a CHILD process, never through a shell. Download addresses must
  start with the project's GitHub release URL; the SHA-256 from `SHA256SUMS` must match. No signature yet (section 55).
- Platform differences: only where needed (`proc_spawn`/`proc_poll`/`proc_kill`, `dir_writable`, install
  rename). Linux tests simulate Windows with `UMLEC_INSTALL_ASIDE`, `UMLEC_RESTART_SPAWN`, `UMLEC_TMP`.
- Tests: unit tests (`./build.sh test`), UI scenarios (`tools/test_files_ui.py`, Xvfb), `./build.sh release`.

### 6.4 Known weak points

- `main()` is about 700 lines: input, mouse, palette, drawing and the undo commit are in one function;
  platform special cases (AltGr as Ctrl+RightAlt, dozing between events) sit inside it.
- Several state flags for undo merging (`pending_kind`, `type_break_after`, `break_next`).
- One file of about 5800 lines; the update code (about 800 lines) shares it with the editor.

### 6.5 Rules for changes

1. A new feature gets its own banner section in `main_umlec.c` and its own section in this document.
2. A platform special case gets a comment in the code, an entry here, and a test hook if it can be simulated.
3. No new global flag when the information can be derived from existing state.
4. New input handling goes into a function called from `main()`, not into `main()` itself.

## 7. Plan

1. ~~Fetch raylib source into its own directory.~~ Done, plus raygui.
2. ~~Write the amalgamation script; produce `raylib_amalgam.c/.h`.~~ Done.
3. ~~Test-build a demo window on Linux.~~ Done.
4. ~~Add raygui.~~ Done (in the demo).
5. ~~Implement `src/main_umlec.c` MVP.~~ Done (see 5.2).
6. ~~Add `build.sh`~~ Done (Linux verified; macOS/Windows branches untested).
7. ~~Sample `.uxf` files~~ Done: `tools/gen_bench.py`, plus UMLet's own palettes (in `third_party/`, GPL, test use only).

## 8. Risks / open items

- Only Linux can be tested locally; Windows and macOS builds need confirmation on real systems.
- Collisions in the amalgamation may take several iterations.
- `.uxf` compatibility depends on matching UMLet's element attributes; verify against real files.
- Memory estimate (20-50 MB) is unmeasured; confirm after MVP.

## 9. Next steps (written 2026-11-22)

State: `diagrams.uxf` vs UMLet's `diagrams.png` differs in 0.72 % of pixels (mostly glyph shapes). Linux/X11 only is tested.

### 9.1 Fidelity work (found while comparing with UMLet's export)
Findings to record in this document: layer/z-order (first file element on top, `layer=` wins), alpha rules (default bg alpha 125,
`transparency=` percent), colour table, state radius 20, thick borders drawn inside (lw=3 -> 2 px, lw=2 -> 1-2 px), text calibration
(`FONT_W 17`, `LINE_H 15.4`, divider rules), whole-line `*bold*` `/italic/` `_underline_` markup, four embedded font styles.

1. Arrow end texts `m1/m2/q1/q2/r1/r2` — check placement against UMLet.
2. `cbase=` label positions, special-state shapes, diagonal-relation labels.
3. Re-run `png_diff` (also `png_diff ... 20 N 4` block-averaged mode) on the remaining hot tiles, e.g. pixel (1000,1500), (1000,800), (400,5700), (3000,0).
4. Add selftests for relation label placement and divider rules where feasible.

### 9.2 Features
1. Right-click context menu: Layer +1 / Layer -1 (edit the `layer=` line of the selection). Right-drag must keep panning; a click without movement opens the menu.
2. Text selection inside the property editor.
3. More palettes (sequence, activity).
4. SVG export.
5. Optional native Windows file dialog.

### 9.3 Housekeeping
1. Update the sections above into the main text of this document; regenerate `dist/umlec.c` after each change (`./build.sh single`).
2. Verify on Windows and macOS (currently untested; the build lines in `dist/umlec.c` are unverified).
3. Keep the rule: no real mouse/keyboard injection into the live desktop (window-only XSendEvent tests or selftest only).
4. ~~Choose a licence for the umlec code.~~ Done: MIT (`LICENSE`).

### 9.4 Suggested order
Right-click layer menu (small, requested) -> arrow end texts / `cbase` (fidelity) -> text selection -> palettes -> SVG -> cross-platform verification.

## 10. Tabs: several diagrams at once (2026-11-23)

Like UMLet, every open diagram has a tab; a tab whose diagram differs from its file shows ` *` after the name ("untitled" until saved).

- **Design:** the diagram being edited still lives in the ordinary globals (`E`, `cam`, undo history, path, modified flag, ...), so none of
  the editing code changed. `tabs[]` (struct `Doc`) holds the other diagrams; `tab_switch()` stashes the globals into the leaving tab and
  loads the entering one (pointer swaps). Each tab has its own undo history, zoom/scroll and selection.
- **Layout:** `TB_H` is now toolbar (`TOOL_H` 44) + tab bar (`TAB_H` 28). Tabs are 60..220 px wide, squeezed evenly when they do not fit, long
  names are shortened; `x` closes, `+` adds an empty diagram, middle click closes.
- **Behaviour:** File > New and Open always use a NEW tab, so they ask nothing (opening replaces an untouched empty "untitled" tab; opening
  a file that is already open shows its tab; a file that cannot be read leaves everything as it was). Closing a modified tab asks
  Save / Discard / Cancel. Quitting asks about every modified tab in turn (Discard closes that tab, Cancel stops the quit). Dropping
  several files opens one tab each; extra command-line files do too. Max 16 tabs.
- **Keys:** Ctrl+W close tab, Ctrl+Tab / Ctrl+PageDown next, Ctrl+Shift+Tab / Ctrl+PageUp previous.
- **Tests:** selftest covers tab state isolation, labels, close/quit flows; `tools/test_files_ui.py` has 11 tab scenarios (window-only events).
- **Not done:** reordering tabs by dragging; remembering open tabs between runs; a tab context menu.

## 11. Scroll bars (2026-11-23)

A vertical and a horizontal scroll bar (`SB_W` 14 px) at the right and bottom edge of the canvas, like UMLet.
- Range = extent of all elements + 100 units slack, joined with the current view (so after panning far away the bar still has a thumb).
  Thumb length = visible share of the range (min 24 px). Computed per frame from the element bounds (O(n), no cache).
- Drag the thumb (the range is frozen during the drag so the thumb does not jump); click the track beside the thumb = one page (90 % of the view).
- Wheel (changed later the same day, like UMLet): the wheel SCROLLS the sheet vertically, Shift+wheel sideways, Ctrl+wheel zooms around the
  pointer; a horizontal wheel/trackpad scrolls sideways; right/middle drag still pans. 60 px per notch. Tested with window-only wheel events
  (`wheel up|down [ctrl|shift]` in `tools/xsend_script.c`).
- Scrolling switches off auto-fit, like any manual pan.
- Tests: selftest (range/thumb maths), `tools/test_files_ui.py` scrollbar_drag_* (window-only events; `--view X Y ZOOM` starts with a view,
  `--exit-save F` also writes `F.view`). Not tested: the page-click on the track, the wheel variants, a real touchpad.

### 11.1 Dragging the empty sheet (2026-11-23)
Like UMLet: a plain left-drag on empty sheet PANS the sheet (a plain click there deselects); Ctrl or Shift + left-drag draws the selection
rectangle (left-to-right: fully inside, right-to-left: touching; the earlier selection is kept). Right/middle drag and Space+drag still pan.
Tests: `drag_empty_sheet_pans`, `ctrl_drag_empty_sheet_does_not_pan` (`drag ... [ctrl|shift]` in `tools/xsend_script.c`).
Seen once: the very first scenario of a test run failed and passed on rerun (twice now, with different scenarios); cause not found.

## 12. Right-click layer menu (2026-11-23)

Right-click (press and release without moving) on an element opens a small menu: a header ("Layer: N", or "N elements" for a multi-selection)
and **Layer +1** / **Layer -1**. The element under the pointer becomes selected if it was not; the choice applies to the whole selection.
- The layer is stored the UMLet way: in a `layer=N` line of the element text (`elem_set_layer`): an existing line is replaced in place (a
  repeated one dropped), otherwise a line is appended. Effective current value = parsed layer (0, arrows 1). One undo step.
- Right-DRAG still pans (a right click that moves < 4 px does not nudge the sheet). A right click on empty sheet opens nothing.
- Esc or a click elsewhere closes the menu (that click does nothing else).
- A RIGHT click elsewhere while the menu is open closes it and acts at once: on another element the menu moves there (one click, not two);
  on empty sheet it just closes. A left click elsewhere only closes.
- Found on the way: the built-in sample elements were created with a text length that included the terminating NUL; `elem_add` now drops
  trailing NULs from the length.
- Tests: selftest (text edits, defaults, multi-selection) and 5 UI scenarios (`rightclick_*`, `rightdrag_pans_no_menu`; `rclick`/`rdrag` in the helper).
- Not done: other UMLet context entries (copy/paste/delete/...), a menu for several different layers shows the first element's layer.

## 13. Arrow end texts (2026-11-23)

UMLet relations take `m1=` / `m2=` (messages at the start / end), `r1=` / `r2=` (roles), displacements `m1pos=dx,dy` (also m2pos, r1pos, r2pos,
and `cpos=` for the middle text, each |value| <= 200) and `cbase=` (u d r l, two at most, no opposite pair) for the middle text.
(There is no q1/q2 in UMLet 15.1; an earlier remark of mine about it was wrong.) Placement follows UMLet's source (`LineDescriptionUtils`):
- Point 15 units from the end along the first (m1, r1) or last (m2, r2) segment; the segment's direction comes from UMLet's angle test
  (4 quadrants of 90 degrees), inverted for the arrow end. Text height `H` = `LINE_H` - 3 (UMLet: textHeightMax; ...WithSpace = H + 3).
- Direction "RIGHT" (end text left of the point): x = px - w - 5; "LEFT"/"UP": x = px + 4, y = py + H + line*H + 1; "DOWN": y = py + H - block + line*H - 1.
- Roles are moved above a horizontal line (y -= block + 5), or one line further in on a vertical one (UP: +LINE_H, DOWN: -LINE_H).
- `\n` in the value starts a new line; leading/trailing blanks are ignored (UMLet measures the trimmed text: verified, the right edge of
  `m2=me node == preproc_arg ` then matches UMLet's PNG to the pixel; our font is ~2.6 % wider, so the left edge is ~4 px off).
- `cbase=` and `cpos=` move the middle text as in `processBasePositionCommand`.
- `elem_extent()` (bounds + end texts) is used for fit-to-view, the export area and the scroll range; picking/rubber band keep the plain bounds.
  The middle text is still not part of the extent.
- Verified against UMLet's own export only for one case (horizontal arrow going right, m2, in `diagrams.uxf`); the other directions, roles,
  `cbase` and the `pos` keys follow the source and are covered by selftests of the formulas, not by a reference image.
- Not done: the middle text's arrow characters (`< text`, `text >` become triangles in UMLet; our font subset has no such glyphs), `c=`.

## 14. Text alignment: halign and valign (2026-11-23)

From UMLet's source (`HorizontalAlignFacet`, `VerticalAlignFacet`, `TextPrintFacet`, `Settings*`):
- `halign=left|center|right`, `valign=top|center|bottom` on any element (unknown values are ignored).
- Defaults: states, use cases, special states: centered both ways; notes and text: left/top; classes: top, header centered.
- Classes and states switch to LEFT after the first `--` separator unless `halign=` is given (then it holds for the whole element). Before this
  change classes did this by a hard-coded rule and states did not; `halign_set` in `Elem` now decides. Verified on `diagrams.uxf`: the
  `entry:` line of a state is left-aligned in UMLet and now in ours (x/y of the glyphs equal to the pixel).
- Vertical: first baseline at Hmax + 5 (top), Hmax + (h - block)/2 (center), Hmax + h - block - Hmax/4 (bottom); `text_block_top()` is that
  in our line-box terms (top: 5.5 below the edge). `block` = lines at LINE_H plus 5 per divider (10 for a leading one).
- Tests: selftest (defaults, explicit values, formula). The center default was already right; `valign=top` on a state in the sample matches UMLet's rule lines;
  `valign=bottom` follows the formula and is not compared with a UMLet picture.
- Not done: word wrap, `fontsize=` and the other text keys.

## 15. Files saved by UMLet at another zoom level (2026-11-24)

Bug found by the user: `diagrams.uxf` re-saved by UMLet (after renaming a state) showed up garbled in umlec. UMLet had saved it with
`<zoom_level>2</zoom_level>` (its view was at 20 %). In such a file `x y w h` are at the file's zoom (we scale them by 10/zoom_level, as before),
but the points of a relation (`additional_attributes`) are ALWAYS at 100 % (UMLet `Relation.toDefaultZoom`: "ignoring zoom-level from now
on") - we multiplied them by 5 as well, so every arrow came out five times too long. Fixed in `uxf_parse`; selftest with a zoom-2 file
(mutation-checked). Result: the re-saved file renders at 4460x7630 like the original, 385 px of 34 M differ (the renamed text).
UMLet rounds sizes to whole units at its zoom, so a few elements differ by up to ~25 % in w/h from the original file; that is in the file itself.
Our own saves always write zoom_level 10.

## 16. Which element does a click pick? (2026-11-24)

Bug found by the user: in `diagrams.uxf` the small initial state (10x10 at zoom 2, i.e. 50x50) lies inside the big `IDLE_ABC` state. UMLet
selects the initial state when you click it, umlec selected the state. I had picked "the element drawn on top"; UMLet does not
(`ElementUtils.checkForOverlap`): of the elements under the pointer, the one with the HIGHEST LAYER wins; inside a layer the SMALLEST
one by area; only then stacking. `hit_test()` now does that; an arrow counts only within 6 px of its line, and an arrow that is the
only selected element keeps the click against other arrows (UMLet issue #260). Drawing order is unchanged (layer, then file order).
Tests: selftest (small on big, layer beats size, arrow stays selected; mutation-checked). The ctrl+click / rubber band code paths use hit_test too.

## 17. Text selection in the properties editor (2026-11-24)

The editor (right panel) now has a real selection: `ed_anchor` + `ed_pos` (either order); `ed_anchor < 0` = none. Because other code sets
`ed_pos` directly (focus, new element, undo), a selection only counts while `ed_pos` still equals the position it was made at, it belongs to the same
element (`uid`) and the editor has focus (`ed_sel()`); anything else silently drops it.
- Mouse: drag selects; double click = word (letters/digits/_/non-ASCII run, or a run of blanks/punctuation), triple click = line; Shift+click extends.
- Keys: Shift+Left/Right/Up/Down/Home/End extend; Ctrl+Left/Right move by word, Ctrl+Home/End to the text start/end (also with Shift); Ctrl+A selects all
  the text while the editor has focus; plain Left/Right collapse to the start/end of a selection; Ctrl+Backspace / Ctrl+Delete delete a word.
- Typing, Enter, Tab, Backspace, Delete and paste replace/remove the selection; Ctrl+C / Ctrl+X copy / cut the selected TEXT (without selected text,
  Ctrl+C keeps copying the selected elements as before). Cutting, pasting and deleting a selection are their own undo steps; typing bursts still merge.
- Drawing: light-blue highlight per line behind the text (a selected line break gets a small stub).
- Found on the way: raylib/RGFW's `GetClipboardText()` returned an UNTERMINATED string when our own program owns the clipboard (text copied inside
  the app and pasted back showed garbage after it). Fixed with an amalgam patch (`tools/amalgamate.py`, `RGFW_readClipboard`): +1 byte and a NUL.
  The amalgam was regenerated; the single file `dist/umlec.c` contains the fix.
- Tests: selftest (selection model, word rules, UTF-8 moves, deleting) and 5 UI scenarios (`editor_*`). Not done: scrolling a long text inside the
  editor, the vertical position memory of Up/Down, undo of a selection (selection is simply dropped), drag-and-drop of selected text.
- Test-harness note: scenarios with a long script need `FRL` (more frames): with `--frames 520` the program could already have exited when the last
  steps arrived (the likely cause of the occasional unexplained failures seen earlier in `dialog_folder_navigation` and `scrollbar_drag_horizontal`;
  not verified).

### 17.1 Tab menu: copy the tab's name or path (2026-11-24)
Right click on a tab opens the same kind of small menu as the layer menu (`ctx_kind` 1): header = the tab's file name, rows **Copy name**
(file name) and **Copy path** (absolute path, resolved against the working directory). An unsaved diagram has neither: the rows are greyed out.
The menu opens on the mouse PRESS here, so `ctx_fresh` stops that same press from closing it again. Tests: `tab_menu_copy_name`, `tab_menu_copy_path`
(copy, then paste into the element text and check the saved text); `tab_menu_unsaved_has_nothing_to_copy` only shows that nothing is pasted (weak).
Not done: selecting text inside the tab itself.

## 18. Building the single file (2026-11-25)

The user compiled `dist/umlec.c` with a bare `gcc umlec.c -o umlec` and got ~1000 "undefined reference" errors (math, X11, GLX): the library flags
were missing, not a code problem. Changes: `dist/build.sh` (picks the right line for Linux / macOS / MSYS2), a clearer note at the top of the
file, and amalgam patches that remove the 6 warnings a plain compile used to print (MIN / BIT_CHECK / COLOR_EQUAL redefinitions guarded with
`#ifndef`, three `strstr` results cast). A plain `gcc umlec.c ... -l...` now prints no warnings on gcc 16 (clang prints a few of its own).
Still untested on Windows and macOS.

## 19. Unit tests in tests/ with utest.h (2026-11-29)

The tests left `src/main_umlec.c`: the single `selftest()` function and `--selftest` are gone. `./build.sh test [single] [--filter=...]` runs 40 named
tests (see `tests/README.md`). Earlier sections of this document that say "selftest" refer to these tests.
- Framework utest.h (public domain, commit fc4715d), vendored unchanged. It must be included BEFORE `src/main_umlec.c` (it uses names that raylib
  defines as macros). One translation unit: `tests/tests.c` includes `src/main_umlec.c` (main renamed) and `test_*.inc`.
- Migration: the old blocks were sliced by a script into topic files; all 312 old checks are there (the old "temp folder removed" check is
  now `tree_remove()`), and a line comparison found one lost setup call (`palettes_init`), fixed. Each test starts from `reset_world()`.
  Verified: all pass alone, in random orders, under AddressSanitizer + UBSan (including raylib), and 5 deliberate breakages are each caught
  by the expected test.
- Found by the sanitizer / the follow-up scan: a test passed a wrong text length (read past the string), and the APPLICATION had the same
  kind of bug: the toolbar "Class" button created "+method(): vo" (length 41 for 43 characters). `elem_add` now accepts -1 = strlen; test added.
- UI tests: the editor scenarios assumed a 508 px high window; `tools/xsend_script.c` now computes the editor position (`ed1`).

`./build.sh` without arguments only prints the help (the user's convention for scripts); building the app is `./build.sh app`, an unknown word
prints the help and fails. `dist/build.sh` (one job) still builds when started without arguments.

## 20. Faster UI tests (2026-11-29)

The UI suite took 522 s: every scenario ran until a frame limit although its script was long done. Now the helper stops the program with
SIGTERM after the last step (the app treats it like the frame limit: save `--exit-save`, exit; handler installed only with `--frames` /
`--exit-save`), `--frames 3600` is only a safety net, and the helper reports whether the app had already exited by itself or crashed (a crash now
fails the scenario). Quit scenarios check "exited by itself" instead of a duration (verified: they fail if the app no longer quits).
Result: 191-192 s, three full runs with 43/43. Remaining overhead: start-up, fixed pauses (96 s of scripted waits in total).

## 21. Release check (2026-11-29)

`./build.sh release` (`tools/release_check.py`, steps in tests/README.md): the thorough counterpart of the fast `./build.sh test`. Verified to
fail on a stale dist/umlec.c, on a compiler warning and on a 0.5-unit change of the text line spacing (it also found a stale amalgam on its first
run). Reference pictures in tests/pictures/ are our own exports (`tools/png_same.c`, tolerance 2 per channel). (The empty history circles first seen in the reference
picture are fixed: section 26.)

## 22. Tracing (2026-11-29)

`--trace FILE|-` writes one line per decision (event list in tests/README.md). `TRACE()` at decision points; `trace_watch()` once per frame for
state changes. UI tests attach a trace to every scenario, show its tail on failure, and `proof()` requires the actions of "nothing happens"
scenarios to appear (verified: those fail when the menus are broken; the tab-menu case needed `menu.close`, because the old open-and-close-in-
one-frame bug emits `menu.open` but is never seen open). Motivated by the weak "unsaved tab" test and by the release run disturbed by typing.

## 23. Virtual display for the UI tests (2026-11-29)

Step 4 of the UI-test speed plan. `tools/virtual_display.py` starts Xvfb for the UI suite (and for the release check's pictures), so
nothing appears on the desktop, typing cannot disturb a run and the window is always 1280x800. 43/43 passed on it at the first run, same 191 s.
- **Accident while trying it out:** `Xvfb -displayfd` picked display 0 although Xwayland owns :0 (Hyprland), replaced the socket
  `/tmp/.X11-unix/X0` and removed it on exit: new X programs could not connect (repaired with a link to `X0_` until the next login).
  Therefore: explicit numbers 99-129 only, only if no lock file / socket / abstract socket refers to the number, never the current $DISPLAY,
  the server dies with its parent (PR_SET_PDEATHSIG), and the real display's socket files are compared before and after.
- Reference pictures are now drawn with `LIBGL_ALWAYS_SOFTWARE=1`; identical on the real and the virtual display (13 px differed from the
  graphics card's drawing, so the references were regenerated once).
- Open: step 3 (several scenarios at once, one display each) and step 2 (shorter pauses).

## 24. UI scenarios side by side (2026-11-29)

Step 3 of the speed plan: `tools/test_files_ui.py` runs up to 4 scenarios at once, one forked worker per virtual display (`start_many`).
Times on 8 cores: 1 at a time 190 s, 2: 97 s, 4: 50 s, 6: 36 s, 8: 27 s (all 43 passed), 12: 3 failures (events lost under load).
Default 4. Found by repeating: `close_unsaved_save_quits` failed in 3 of 8 runs - the program quits on the Return PRESS and the helper's
release then hit a vanished window (BadWindow aborted the helper); the helper now ignores that error (a crash is still seen in the exit
status). After the fix: 40/40 for that scenario, 10 full runs and 5 more with four compilers loading the machine (load 23): all 43/43.
On the real display the suite still runs one at a time. Open: step 2 (shorter pauses).

## 25. Arrows: joints on drag, double-click copies (2026-11-29)

Reported: a double-click copies a graphic but not an arrow - the first click made a joint. UMLet creates a point only while DRAGGING a line
(`RelationPointHandler.getSelectionAndMovePointsIfNecessary`, called from `drag`). Now a press on a selected arrow's line is a pending joint
(`DM_JOINT`) that is inserted once the mouse has moved 4 px; a click only selects. A double-click on the line, the middle square or an end
point copies the arrow; a double-click on an inner joint still removes it. Five UI scenarios (four fail with the previous build).
Follow-up (same day, confirmed by the user for UMLet): an arrow that is NOT selected reacts the same way. The press selects it first, then
dragging its line makes a joint, the middle square (shown only once selected, but grabbable at once) moves the whole arrow, and an end point
moves only that end. Before, any drag on an unselected arrow moved all of it. A handle of the already selected element keeps precedence;
an arrow that is part of a multi-selection still moves the selection.

## 26. History states (2026-11-29)

`type=history_shallow` / `history_deep` draw a bold H / H* in the circle (UMLet `SpecialStateTypeFacet`); both are in the State Machine
palette ("History", "Deep history", 20x20). Unit test for the palette and types; the picture is part of `tests/pictures/features`.

## 27. Line styles: dashed and dotted (2026-11-29)

Reported: `lt=<..` is a fine dotted line in UMLet; ours was dashed (only the first dot was read). `Elem.dashed` is now the style 0/1/2
(`-`, `.`, `..`, UMLet `LineType`) for arrows and box borders. Strokes: UMLet's {8,5} and {1,2}; the dashed one is matched to its PNG
export pixel for pixel (8 on, then 6 off / 7 on); the dotted one follows the source (no UMLet picture to compare). Dash lengths scale with
the export scale. Ellipses and rounded boxes are still drawn solid; the double styles (`=`, `:`, `::`) are not implemented.

## 28. The "Arrows" palette (2026-11-29)

A fifth palette: every arrow we can draw (heads `<` `<<` `<<<` `<<<<` `<<<<<`, solid / dashed / dotted), then one example per keyword of an
arrow - `m1 m2 r1 r2`, middle text, `\n`, `m1pos m2pos r1pos r2pos cpos`, `cbase`, `fg`, `lw` - and one with several together. The
labels name the keyword; the placed arrow shows its text in the Properties box. Unit test (every head, style and keyword present) and a UI
scenario. UMLet also has arrow ends we cannot draw yet and therefore do not offer: `|` `||` `o` `x` `()` `(+)` `[text]` box ends,
ball/socket and crow's-foot forms, and the double lines `=` `:` `::`.

## 29. The "Colors" palette (2026-11-29; UMLet: "Generic Colors", renamed here on the user's wish)

As in UMLet: 14 use cases `bg=<colour>` (red, white, green, light_gray, blue, gray, yellow, dark_gray, orange, black with `fg=white`,
magenta, pink, cyan, #3c7a00) in UMLet's two columns, plus "cyan opaque" (`transparency=0`, `layer=1`). 110x40 (UMLet stores 88x32 at
zoom 8). Written from the list of settings, not copied code. Unit test. UMLet's other generic palettes ("Layers", "Text and Alignment")
are not provided.

## 30. File settings in the Properties box (2026-11-30)

The user's decision: with nothing selected, the Properties panel shows the diagram's FILE SETTINGS (persistent program settings come later).
These are UMLet's `<help_text>`: free text with lines such as `fontfamily=` / `fontsize=` and notes.
- Loaded, saved where UMLet writes it (before `<zoom_level>`; omitted when empty), CR removed, XML entities. Before this change the section
  was dropped on save (data loss with UMLet files).
- Edited with the normal property editor: `help` is an `Elem` that is never in `E[]`; `ed_target()` = the one selected element, else
  (nothing selected) the file settings, else NULL. If the selection changes while the editor has focus, it loses focus (`ed_on_help`), so
  typing never goes somewhere else. Part of undo (copied into each snapshot), of the unsaved marker, and per tab. Copy / paste of
  elements neither carries nor changes it.
- While empty and unfocused, the box shows the key help in grey.
- NOT yet: the settings have no effect on the drawing (`fontsize=` / `fontfamily=` are stored only).
- Tests: 6 unit tests (`settings.*`) and 4 UI scenarios (`file_settings_*`).

## 31. The diagram's font: fontsize= and fontfamily= (2026-11-30)

The two lines in the file settings now change the drawing. Rules as in UMLet (`HelpPanelChanged`): only whole lines (not after `//` or a
blank), the first matching line decides; `fontfamily=` exactly `SansSerif`, `Serif` or `Monospaced`; defaults SansSerif 14 (sizes clamped 4..100).
- Fonts built in: subsets of Liberation Sans, Serif and Mono, four styles each, renamed "cUmlet Sans / Serif / Mono" (OFL);
  `tools/make_font.py` generates all twelve. `font_data.h` grew from 0.5 to 1.5 MB, `dist/umlec.c` from 4.9 to 5.9 MB.
- Scaling: size/14 times the calibrated measures; line pitch = UMLet's height + 3, dividers and border distances stay fixed; families are
  placed so that baselines match the sans-serif (`doc_*` functions). With no settings the exports are pixel-identical to before.
- Palette thumbnails and the user interface always use the default font. Elements are not resized: big fonts overflow, as in UMLet.
- Per tab, undoable, immediate while typing. Reference pictures `fonts_mono` / `fonts_serif`; 4 unit tests (`font.*`).
- NOT verified against UMLet's own rendering with these settings (no reference picture yet). Per-element `fontsize=` is still ignored.
  At very small sizes the letter spacing is uneven (the rasteriser rounds each glyph's advance to whole pixels).

## 32. Smaller toolbar and a Help table (2026-11-30)

Toolbar is now File, Fit, Undo, Redo, Help. Removed Class, Note, Relation (the palette does that), Del (Del key) and Save (File menu,
Ctrl+S); `new_element()` went with them. Help opens a menu with one entry, "Keyboard and mouse" (also F1): a two-column table (`HELP[]`)
that replaces the grey key help in the empty File settings box. While it is open nothing behind it reacts; Close, Esc, Enter or a click
outside closes it. A new shortcut or mouse action needs its line in `HELP[]`.

## 33. The default file settings text (2026-11-30)

A diagram without `<help_text>` (a new one, or such a file) shows comment lines to uncomment (`SETTINGS_DEFAULT`), one choice per line:
`// fontsize=14`, then `// fontfamily=` SansSerif, Serif and Monospaced. UMLet's own default puts the
choices behind `//possible:` on one line, which did not fit the box; its longer welcome text is left out too.
As in UMLet it is not saved while unchanged, so files stay as they were; an emptied box is saved as an empty section.
The text box does not scroll or wrap sideways: long lines are cut off at its right edge.

## 34. Lost clicks when the program dozed off (2026-11-30)

Symptom (user): sometimes the first click did nothing. Cause: raylib keeps "pressed" only until the next `PollInputEvents()`.
`EndDrawing()` polls, and the idle code polled again after waiting, so input arriving while the last frame was drawn (about 17 ms) was
discarded: clicks, keys and wheel steps, mostly right at the 0.25 s doze-off point (about 1 in 4 there).
Fix: `amalgam_HasUnreadInput()` (amalgam patch); the loop does not doze while it is true.
No UI test had seen it because `--frames` switches dozing off: the `doze_loses_no_*` scenarios run without it. Any new call of
`PollInputEvents()` needs the same care. Not covered: a press and release both inside one frame is still not seen as a click (raylib).

## 35. Monospaced size checked against UMLet (2026-12-02)

`examples/font_setting_from_original_umlet.uxf/.png` (the user's UMLet, `fontfamily=Monospaced`): umlec's text was about 9 % too wide.
UMLet's em is 14 there (8.4 units per character); ours followed the sans-serif calibration (15.2). Monospaced now uses 14; baselines stay.
Sans-serif and serif are unchanged (no new export to measure them). UMLet used the system's monospaced font (JetBrains Mono here), so the
letter shapes differ; the advance (0.6 em) is the same.
The rasteriser cuts advances to whole pixels, so `face_spacing()` restores the exact monospaced advance. Line pitch with several lines is not verified.
Also seen in that picture, not yet changed: state corners (UMLet radius = min(20, min(w,h)/5), ours always 20) and arrow heads
(UMLet length 13 at 30 degrees, ours 10 and narrower).

## 36. State corners and arrow heads like UMLet (2026-12-02)

State radius = min(20, min(w,h)/5) (`StateTypeFacet`); arrow heads: wings of 13 at 30 degrees, diamond twice that depth (`RelationDrawer`).
Checked against the three `examples/*_setting_from_original_umlet` pictures.

Finding, not yet changed: UMLet's em is 14 for SansSerif and Serif too (note line 264 / 242 units; ours is 15.2 em). Width hides it at
100 % because the rasteriser cuts advances to whole pixels (270 / 238), but glyphs are 9 % taller and widths grow when zoomed in or
exported larger (Sans 278, Serif 258 at 4x). Fix: em 14 plus exact advances for all families; changes every diagram's look.

## 37. Trial: --line-width on screen (2026-12-02)

The user finds lines thinner than UMLet's (UMLet runs with `GDK_SCALE=2` there). `--line-width N` (1..6, default 1) widens diagram lines
on screen at every zoom, thick `lw=` borders and dash patterns with them; exports are byte-identical. Includes palette thumbnails, not the
grid or the user interface. Timing (308 elements): 8.5 -> 8.7 ms per frame. A trial: the user decides whether to keep it.

## 38. Smooth edges (2026-12-02)

Slanted lines, ellipses, circles, state corners and arrow heads are anti-aliased: `aa_strip()` draws triangles with a 1 px fading fringe
(raylib's multisampling does not reach render textures). Horizontal and vertical lines stay hard, so they stay sharp.
Also fixed: soft edges (text already before) left alpha < 1 in the sheet texture, which washed them out on screen and made exported PNGs
partly transparent. The screen copy now takes the colours as they are; exports are written as RGB, like UMLet's.
Curves use `curve_steps()` pieces (chord error <= 0.15 px), far fewer than before.
Timing on the virtual display (software rendering), before -> after: diagrams.uxf 8.5 -> 9.0 ms, 5000 mixed 46 -> 46 ms,
2000 ellipses 14 -> 32 ms. Not measured on a real graphics card. Text sharpness (glyph stretching) is a separate, open item.

## 39. Lettering like UMLet (2026-12-02)

Diagram text: em 14 in all three fonts (was 15.2 for sans and serif); glyph images made at the whole pixel size shown (up to 48 px,
`font_exact`), each glyph on a whole pixel, positions from the font's own advances (`amalgam_FontAdvances`, amalgam patch), so widths
are exact at every zoom (264 / 242 / 343 units for the example sentence, as in UMLet's exports). Replaces the monospaced spacing trick.
Menus and the text box keep the old drawing. A new letter size costs about 1.6 ms once; redraw time unchanged. User approved.

## 40. Two small differences (2026-12-02)

Left / right aligned text is 5 units inside its box (`DrawHandler.getDistanceBorderToText`), not 6. A note with a thick border now has
the slanted line of its folded corner.

## 41. Line width 2 is the default (2026-12-02)

The user tried section 37 and chose 2 for the screen. `--line-width 1` gives the thin lines; exports are not affected.

## 42. Box text on UMLet's baseline; state outline on the edge (2026-12-02)

The user saw note text too low. Cause: section 39 shrank the letters but kept the old baseline (19.3 below the top at 14). UMLet's is
5 + Hmax (letter height of "Hy"): 18 / 17 / 18 in its SansSerif / Serif / Monospaced exports (`text_baseline_fix`; centred and bottom
text use the same Hmax). Line boxes and dividers did not move. `doc_text_draw` rounds the baseline (raylib cuts the ascent to whole
pixels). State outlines were 1 unit outside their box, which made their text look low; they now lie on the edge.
The earlier "positions match" check had only compared 100 % exports, where rounding hid the 1.3 units.

## 43. The project is called umlec (2026-12-06)

Renamed from cUmlet: the program is `./umlec`, the source is `src/main_umlec.c` (and, generated from it, `dist/umlec.c`), the environment variables are
`UMLEC` / `UMLEC_BIN` / `UMLEC_SINGLE`, the window title starts with "umlec". Test helpers find the window by that title.
Unchanged on purpose: `program="umlet"` in `.uxf` files (UMLet's file format), every mention of the original UMLet, and the
embedded font family names "cUmlet Sans / Serif / Mono" (the font tools are not installed here; renaming them would need
`tools/make_font.py` to be run again). Old binaries `./umlet`, `dist/umlet_single` are no longer built.

## 44. Thick borders like UMLet (2026-12-06)

Measured on `examples/linewidth_from_original_umlet.png` (UMLet's export of `examples/linewidth_from_umlec.uxf`, lw = 1, 2, 3):
the border of a class, note, state and use case is 1, 1.5 and 2 units wide, i.e. (lw+1)/2 times a normal line; an arrow is lw times
(1, 2, 3). umlec drew states 1, 2, 3 (too bold), and ignored lw on use cases. `edge_width()` / `border_px()` now give (lw+1)/2 for all four,
the same on screen (times `--line-width`) and in an export (times the scale); it no longer grows with the zoom. After the change umlec's 2x
export matches UMLet's widths to 0.01 units for every graphic.

Follow-up (2026-12-07): arrow heads (open, triangle, diamond) are as thick as their line (`lw`). A state border uses whole pixels
(`border_px()`): the 1.5 px of lw=2 in a 1x export left gaps between the straight sides and the corner arcs.

## 45. lw= on every line of an element (2026-12-07)

The user: lw had no effect on class dividers, decision, actor, flow final and more. UMLet strokes every line of an element lw units
wide and cuts off what reaches outside the element; (lw+1)/2 (section 44) is only what is left of a border that lies on the edge. The use
case of `linewidth_from_original_umlet.png` is lw units wide on its diagonals, so section 44 had made its curves too thin. Now `ink()`
(lw times a normal line) is used for dividers, actor, the special states, note fold, use case and state corners; thick outlines are cut at
the element (`aa_clip`). The cut moves vertices only, so it is off for the decision and the termination cross. Text underlines keep the
normal width. NOT compared with UMLet: dividers, actor and special states (`examples/linewidth_shapes.uxf` is the file to export).

## 46. One line width per element: nicer than UMLet on purpose (2026-12-07)

The user: with UMLet's cutting (section 45) the rounded corners and ellipses look bolder than the straight sides, as in UMLet itself;
before it looked nicer. Decided: do NOT copy that. All lines of an element (border, corners, curves, dividers, fold, actor, special
states) have the same width, (lw+1)/2 of a normal line; filled discs keep their size. Arrows and their heads stay lw times. The cutting
(`aa_clip`) is gone. This is an intended difference from UMLet.
The trace now also records window focus and Ctrl / Right Alt at each wheel step (open: Ctrl+wheel after moving the window on Hyprland).

## 47. The keyboard stuck on another window (2026-12-07)

The user (Hyprland, XWayland): after moving umlec to a workspace with the original UMLet, Ctrl+wheel did not zoom and Ctrl+A went to
UMLet: the X input focus stayed on UMLet although umlec was under the pointer. On a wheel step or button press umlec now asks the
server which modifiers are held and takes the input focus (`amalgam_HeldModifiers`, `amalgam_TakeKeyboard`, X11 only). Keys pressed
before the first mouse action still go to the other window. `tools/xfocus_test.c` reproduces it on a virtual display (XTest, refuses to
run elsewhere); the scenario `keyboard_at_other_window` fails without the fix. Not yet confirmed on the user's desktop.

Follow-up the same day: Ctrl+A as the first action still went to UMLet. A read-only watch on the user's desktop showed the state at that
moment: Hyprland and `_NET_ACTIVE_WINDOW` name umlec, the X input focus is at UMLet. umlec now looks for exactly this contradiction
(`amalgam_KeyboardStranded`, at most every 50 ms and about once a second when idle) and takes the focus when it has lasted 0.2 s.
It leaves the focus alone when another window is named active or when an override-redirect window (menu, launcher) holds it. The
scenario `keyboard_at_other_window` covers all three cases.

## 48. No OpenGL 3.3 (2026-12-19)

In the Windows 11 VM (OpenGL 1.1 only, Microsoft's opengl32.dll) umlec closed without a word: raylib went on after the context was
created and crashed in its shader loader. `InitWindow()` is now patched (`tools/amalgamate.py`): without `GLAD_GL_VERSION_3_3` it logs a
warning, clears `CORE.Window.ready` and returns; `main()` then shows a message (stderr, and a message box on Windows, where a program
without a console prints nothing) and exits with 1. Scenario `no_opengl_says_so` forces Mesa to offer 3.0. The cross-compiled
`umlec.exe` was started in the VM with Mesa's DLLs and `GALLIUM_DRIVER=llvmpipe`; see `WINDOWS-TEST.md`.

## 49. Ctrl+C also copies a picture (2026-12-19)

Like UMLet, Ctrl+C / Ctrl+X put a PICTURE of the selected elements on the system clipboard, to paste into Word, LibreOffice, mails
and chats. (UMLet's own paste ignores the system clipboard and uses an internal list, so elements still cannot be pasted between
UMLet and umlec; the picture is for other programs.)
- The picture: only the selected elements, cropped with the export margin, opaque white, 2x ("@2x" quality), PNG with a `pHYs` chunk
  of 192 dpi so that Word/LibreOffice place it at its natural size and use the extra pixels for sharpness. `render_png()` is the
  old `export_png()` split in two (it can render only the selection); `export_png()` and the file export are unchanged.
- The `.uxf` text stays on the clipboard as before (copy between two umlec windows); the picture is added next to it as target
  `image/png`.
- X11 (the only tested system): `tools/amalgamate.py` patches RGFW's selection handler to list and serve `image/png`
  (`amalgam_SetClipboardPNG()`, called after `SetClipboardText()`, which clears an older picture). A picture larger than one X request
  (about 16 MB) is not offered (no INCR transfer). Wayland-native and macOS: no picture yet. Windows: not yet (needs CF_DIB/PNG).
- Test: scenario `copy_puts_picture_on_clipboard`; the helper's new step `clip FILE` asks the clipboard for `image/png` like a word
  processor would, and the test checks size, 192 dpi and that it is opaque.

## 50. Text is cut at the border of its element (2026-12-19)

UMLet paints every element through Swing inside the element's own rectangle (screen and export alike), so a line that is too long or
more lines than the box is high are CUT at the border; they do not run out of it. umlec now does the same for the text block of
boxes (states, classes, notes, use cases, generic): `text_sticks_out()` is a cheap pre-check in the layout and only an element whose
text really sticks out gets a scissor (a scissor flushes the draw batch, so not every element). Palette thumbnails are not
clipped by the element (the palette has its own scissor; a second one would switch it off). Borders, ellipses and arrows are not
clipped (see section 46). `style=wordwrap` (done, same day): the element's long lines are wrapped like UMLet's TextSplitter: whole words while they fit
(leading blanks stay with the first word, blanks at a break are dropped), a word wider than the line is cut by characters, and
the usable width is the element's width - 2*5 - the width of an "n" (UMLet keeps one letter free so nothing is hidden). In a use case
the width is that of the ellipse at the top and bottom of each line. Measured in world units (zoom 1), so the breaks do not
change with the zoom or between screen and export. Each wrapped line keeps the alignment (`halign=`), `valign=` counts the wrapped
lines, and nothing is printed below the element (UMLet does the same). Reference picture `text_wrap`. Not done: `style=autoresize`
and `style=noresize` (read, ignored); the palette states do not carry `style=wordwrap` (as in UMLet). Test: reference picture `text_cut` (a long state line, a class with more lines than fit, a note).

## 51. Help > Keywords for elements (2026-12-19)

The Help button now has two entries: "Keyboard and mouse" (F1, as before) and "Keywords for elements". The second opens a scrollable
list (wheel, scroll bar) of the lines that can go into the text of an element: text formats (`--`, `*bold*`, `/italic/`, `_underlined_`,
`// comment`), colours (`bg=`, `fg=`, `transparency=`, the colour names), lines (`lw=`, `lt=` for boxes and arrows, the arrow
heads, `m1= m2= r1= r2=`), text position (`halign=`, `valign=`, `style=wordwrap`), special states (`type=`), `layer=` and the file
settings (`fontsize=`, `fontfamily=`). Only keywords umlec really understands are listed (`group=`, `template=`, `autoresize` etc. are
read but ignored, so they are not offered). ONE click on a line copies its text to the system clipboard (as plain text), shows
it in the status line and closes the list; then Ctrl+V in the text of an element (a line of its own) pastes it. Lines without
text to copy are notes (the colour names). The data is the table `KEYWORDS` in src/main_umlec.c: add a keyword there when one is implemented.
- While a table is open the wheel no longer scrolls the sheet behind it (`in_canvas` excludes `help_open`).
- Fix found by the test: the X11 clipboard text was served WITH its terminating NUL byte (RGFW counts it), so other programs could
  paste a stray character; the amalgam patch serves `clipboard_len - 1` bytes.
- Tests: scenario `help_keyword_copies` (menu, click the `--` line, read the clipboard through the new helper step `cliptext FILE`).

## 52. Update button, step 1: look only (2026-12-19)

A button "Check for update" at the right end of the toolbar (hidden in a window narrower than 760 px; the label is the same in every
state, the colour and the tooltip say what the check found) tells whether a newer umlec is published
on GitHub: GREEN = this is the newest release, RED = a newer release exists, GRAY = not known (not checked yet, checking, not
connected, no release yet, or Windows). A hover tooltip says which, in words; a click does this: gray -> check now and say the
result in the status line; red -> open the release page in the browser; green -> say so and look again quietly.
- It only LOOKS. Nothing is downloaded or replaced (steps 2 and 3 of the plan: download with a SHA-256 check next to the program,
  then a real self-update; see the discussion of the per-system rules: Linux renames over the old file, Windows renames the running
  exe aside, macOS needs a signature).
- Privacy (changed 2026-12-20, on the user's wish: first version checked only on a click): the check starts by itself at every normal
  start, so the button is coloured without a click; a click checks again. A check shows the IP address to GitHub and nothing else is
  sent (the user agent is `umlec/<version>`). Off switches: `--no-update-check`, or `UMLEC_NO_UPDATE_CHECK` set to a non-empty value
  (the UI tests set it, so they never touch the network). `--check-updates` forces a check even then. No automatic check in the
  `--shot`, `--bench` and `--export` modes (a network answer would change the picture). Still nothing is downloaded or replaced.
- The check: the system's `curl` on a helper thread (`pthread` + `popen`), so the window never waits (10 s limit); the frame loop
  stays awake while it runs. GitHub's releases API `.../releases/latest` (public repo, no token; 60 anonymous requests per hour per
  IP). The answer is read with `json_tag()` (no JSON library), `upd_classify()` maps (body, HTTP code) to a state: 200 + tag newer
  than `UMLEC_VERSION` = red, 200 + same or older = green, 404 = no release yet, 403/429 or a curl failure = not connected (curl's
  own first line, or "curl: not found", is shown as the reason).
- The version is `UMLEC_VERSION` (in `src/util.h`; default "0.1.16", bumped in the commit before a release is tagged, so a local build is green when it is the newest release; a release build passes `-DUMLEC_VERSION=\"x.y.z\"`); `umlec --version` prints it.
  `version_cmp()` compares up to four numbers, ignores a leading v and a suffix such as -rc1.
- Windows: the check is not available yet (a GUI exe has no usable `popen`); the button stays gray and says so. WinHTTP would be the way.
- Test hooks: `UMLEC_UPDATE_URL` replaces the API address, `UMLEC_OPEN_CMD` the browser command (`xdg-open` / `open`). Both only
  accept plain characters (they go into a shell command line).
- Tests: unit tests `update.*` (version order, tag, answer -> state); UI scenarios `update_current`, `update_newer_opens_page`,
  `update_no_release`, `update_not_connected`, `update_click_starts_check`, against a local fake of the API.
- Still to do before the button can turn green or red in practice: publish a release (tag `vX.Y.Z`; until then GitHub answers 404 =
  "no release yet"), ideally with GitHub Actions building the binaries.

## 53. Project layout and names (2026-12-19)

The same file name `umlec.c` used to mean two things (the source in the root and the generated single file in `dist/`), next to the
program `./umlec`. Now every name is unique:
- `./umlec` the program (build output, not in git); `src/main_umlec.c` + `src/font_data.h` the source (moved with `git mv`, history kept;
  its includes are `../amalgam/...`); `dist/umlec.c` the GENERATED single file that is handed to others (never edited; its name is kept
  because it is what people download and build, and what the README, `dist/build.sh`, the Windows notes and a future release use).
- Cleaned out of the root: `diagram.uxf`, `abc.uxf` and `diagrams.png` (leftovers nothing used), `diagrams.uxf` moved to
  `examples/diagrams.uxf` (the sample for `--bench`; older notes above that say `diagrams.uxf` mean this file).
- Folders: `src/` source, `dist/` single file + its build script, `tests/` unit tests and reference pictures, `tools/` generators and
  test helpers, `examples/` sample diagrams (some saved by the original UMLet for comparison), `assets/` font licences, `demo/` the
  raylib smoke test, `amalgam/` `third_party/` `build/` `bench/` generated or fetched (not in git).

## 54. Update wizard (2026-12-20)

A click on "Check for update" (any colour) opens a modal wizard and starts a fresh check (a check that is already running is not
started twice). Reason (the user): the old status-line sentence for a green button was the OLD answer, and a change showed only as a
colour change. The wizard has no sentence until its own check has answered. Pages by state: looking (Cancel); up to date + newest
release (OK); version X is available + "You are using Y" (Open download page, Cancel); could not look + a plain reason (Try again,
Close); no release published yet (OK); not available on this system (OK). Enter = main button, Escape = close. The status-line
messages of the check are gone; the button colour and its tooltip stay. Failures are put in plain words (no connection / no answer in
time / curl not installed) instead of curl's own text. Test hook `--update-wizard` opens it at start (screenshots); `UMLEC_NO_UPDATE_CHECK`
still applies to the automatic check only. UI scenarios: `update_click_asks_again` (a fake server whose answer changes from the second
request on: current at start, available after the click), `update_wizard_closes` (Escape closes, the toolbar works again).
Next steps (not done): download + progress + Cancel + SHA-256 check (needs `latest.json` in the release), then Install + restart.

Rule change the same day (the user): the wizard offers the release GitHub marks as "Latest" whenever its version DIFFERS from this
program's, newer or older. So moving the "Latest" mark (`gh release edit vX --latest`) to an older release makes a program offer the
older one (a downgrade; the wizard says "The current release is X. You are using Y, which is newer."). Without it a test of the
update path would need a new release every time. Side effect: a local build of an unreleased newer version shows red until the next
release; the default `UMLEC_VERSION` is therefore bumped in the commit before a release is tagged. The tests take the expected
version from the source (`CUR` in `tools/test_files_ui.py`, `UMLEC_VERSION` in `tests/test_update.inc`), so a bump breaks nothing.

## 55. Download and install (2026-12-20)

The wizard's "Download" (Linux x86-64; elsewhere or when the program's folder is not writable it stays "Open download page"):
- Addresses come from GitHub's own answer for the release (`browser_download_url` of `umlec-linux-x86_64` and `SHA256SUMS`, `json_asset`);
  they must start with `https://github.com/bartgeier/umlec/releases/download/` (`upd_url_allowed`; the tests' local server
  `http://127.0.0.1:` is allowed only while `UMLEC_UPDATE_URL` is set). No `latest.json`: "Latest" on GitHub is the control (section 52 / 54).
- curl runs as a CHILD process (`fork` + `execvp`, no shell, so a name can never be misread as a command; Cancel = `kill` + `waitpid`),
  first the checksum file, then the program into `<program>.new` (next to the running file: a rename is atomic only on one filesystem).
  Progress = the size of the half-written file against the `size` from GitHub's answer. `dl_poll()` follows the child every frame.
- The program's own SHA-256 (FIPS 180-4, tested with all four standard vectors incl. a million `a`) must equal the line in `SHA256SUMS`;
  otherwise the file is deleted and the wizard says so. This protects against a damaged download, NOT against a release that was changed
  on GitHub itself (no signature yet).
- Install = `chmod 755` + `rename(<program>.new, <program>)`: Linux allows replacing the file of a running program, the old one lives
  on until it exits. Restart = the normal quit (it asks about unsaved diagrams first) and `execv` of the new file at the very end of
  `main()`, only when the wizard asked for it (`restart_wanted`; File > Quit and the window's close button clear it, so a later normal
  quit never restarts).
- `UMLEC_INSTALL_TARGET` replaces the program's own path: the UI tests install over a dummy file and can never touch a real program.
- Tests: unit (`sha256_known_values`, `sha256_of_a_file_in_pieces`, `files_of_a_release`, `checksum_of_a_name`); UI `update_installs_and_restarts`
  (download, check, install, restart; the "new program" is a script that leaves a marker file), `update_damaged_download` (wrong checksum:
  nothing installed, nothing left), `update_cancel_download` (a slow download is stopped, the partial file is gone),
  `update_folder_not_writable` (falls back to the download page).
- Not done: Windows and macOS installation (macOS needs a signature), a signature check, release notes in the wizard, delta updates.

## 56. GitHub answers from a cache for up to 60 seconds (2026-12-20)

Found by the user: after an update the button was green; the user marked another release as "Latest" on GitHub; a click on the button
said "up to date" (wrong), and a click a little later showed the new release. Not a bug of the click handling (it always asks again) but
GitHub's cache: `curl -I https://api.github.com/repos/bartgeier/umlec/releases/latest` says `cache-control: public, max-age=60, s-maxage=60`,
and two requests 3 s apart carried the SAME `date` header (a cached copy), while a request with a changing `?t=...` got a fresh one.
Fix: the check asks for `<address>?t=<unix time>-<counter>` (`&` if the address has a query already), so no check is ever answered from
that cache. Cost: every check counts against the unauthenticated limit of 60 requests per hour per IP address (a cached answer would
probably not); one per start and one per click is far below that. The UI scenario `update_click_asks_again` checks that the fake server
saw two different addresses.

## 57. Version beside the button, quieter wizard (2026-12-20)

On the user's wish: the program's version is written at the left of the button (`umlec vX.Y.Z`, gray, only when the window is at least
920 px wide; the statistics text at the left of the toolbar ends near x = 640 and must not be overlapped); the tooltip of section 52 is
gone (colour + one click on the wizard say everything; what is lost: the reason for a gray button on hover). The wizard names only the
target: "Latest release: vX" and one verdict line ("You are up to date." / "A newer version is available." / "It is older than the version
you are running."), no longer the running version (it is beside the button). A 9 px edge at the left of the dialog is green (up to date,
downloaded and checked, installed), red (a different release is the current one, failure) or gray (neutral: looking, no connection, no
release yet, downloading), the same colours as the button; the words say the same, so colour is never the only carrier. The wizard traces
every page it shows (`update.page`), so the scenarios check the texts.

## 58. Update check and installation on Windows (2026-12-20)

Windows 10 / 11 ship `curl.exe`, so the SAME code as on Linux does the work: curl as a child process, no shell, no WinHTTP. Only three
functions differ (`proc_spawn` / `proc_poll` / `proc_kill`: `fork` + `execvp` on POSIX, `CreateProcessA` without a console window in the
amalgamation on Windows; the application is compiled before `windows.h` and cannot include it). The Windows part of the amalgamation is
four small functions (`amalgam_ProcStart`, `amalgam_ProcPoll`, `amalgam_ProcKill`, `amalgam_ExePath`).
- The CHECK now also runs this way on Linux (it used a thread and `popen`): `curl -D <headers> -o <body>`, the temporary files in
  `$UMLEC_TMP / $XDG_RUNTIME_DIR / $TMPDIR / %TEMP%`, the HTTP status from the last status line at the START of a line (`http_status`;
  found by the UI tests: `Server: BaseHTTP/0.6` contains "HTTP/"), curl's exit code for "no connection" (6, 7), "too slow" (28), "not
  found" (127 / spawn failed). A check that is still running at exit is killed and its files removed (`upd_cleanup`).
- INSTALL: Linux renames the new file over the running one; Windows cannot, but may rename the running file ASIDE: `<program>.old`
  is removed, `<program>` is renamed to it, `<program>.new` is renamed to `<program>` (rolled back if the second rename fails). The
  new program deletes `<program>.old` at its start (`dl_cleanup_old`; tried at every start, it fails quietly while the old process
  still runs). RESTART: Linux `execv`; Windows starts the new file as a new process with the same arguments, then ends.
- "Is the folder writable?" is tried for real (`dir_writable` makes and removes a small file), which also covers permissions.
- "Open download page" on Windows uses raylib's `OpenURL`.
- Test hooks that make Linux behave like Windows: `UMLEC_INSTALL_ASIDE` (rename aside), `UMLEC_RESTART_SPAWN` (start a new process),
  `UMLEC_TMP` (temporary folder). So the Windows way is tested on Linux by the scenarios `update_installs_the_windows_way` and
  `update_old_file_removed`; `update_curl_missing` (PATH without curl). Unit tests: `windows_command_line` (quoting as
  CommandLineToArgvW reads it), `folder_of_a_path` (both separator kinds), `http_status_of_the_headers`.
- NOT tested on a real Windows when this was written (no Wine here): `CreateProcessA` / `GetModuleFileNameA` / renaming a running exe,
  curl.exe's behaviour, antivirus / SmartScreen reactions. A test in the Windows VM with two releases is needed.

## 59. Clearer install failures; the update button in a narrow window (2026-12-20)

- Install failures name the STEP and the system's own reason, read from `errno` before anything else can change it: "could not move the
  running program aside: Permission denied", "could not put the new program in place: ...", "could not replace the program: ...". The first
  Windows test (the program ran from a network share, where Windows refuses to rename a running file) only said "could not replace the
  program (is its folder writable?)", which hid the cause. UI scenario `update_install_failure_named` (a non-empty folder where
  `<program>.old` should go).
- The toolbar: the update button disappeared below a window width of 760 px (found on Hyprland, where tiled windows get narrow). Now it
  never disappears. As the window gets narrower the toolbar gives up, in this order (`tb_layout`, one function that statistics, version and
  button all ask): 1. everything (statistics, `umlec vX.Y.Z`, "Check for update"); 2. the button gets smaller ("Update"); 3. the version
  goes; 4. the statistics go. The statistics width is rounded up to 20 px so that changing numbers do not make the layout flicker.
  The window has a minimum width of 480 px (`SetWindowMinSize`; File ... Help end at x=342). Checked by screenshots at nine widths
  (1280 ... 480 px); the user's own screenshots of the first version showed that the order matters ("button smaller, then version, then
  statistics").

## 60. Windows: Ctrl+Z and Ctrl+Y swapped on a German layout (2026-12-20)

Found in the Windows VM (layout DEU; Linux/Hyprland was fine). Cause: on Windows `RGFW_physicalToMappedKey` (behind `GetKeyName`, which
`key_for()` uses to bind shortcuts to the LETTER on the key cap) called `ToUnicodeEx` with the LIVE keyboard state. With Ctrl held, which is
exactly the moment Ctrl+Z is pressed, that returns control characters (Z -> 0x1A), not the letter. `key_for()` refreshes its table about
once a second, so the refresh happened during the shortcut; the table fell back to US positions and Z / Y were swapped. X11 does not
look at modifiers for this lookup, so Linux never showed it. Fix (two patches in `tools/amalgamate.py`): no `GetKeyboardState` (an empty
state: the key WITHOUT modifiers on the active layout) and `ToUnicodeEx` flag 4 (Windows 10 1607+: do not change the keyboard state, so a dead
key is not swallowed). Not testable on Linux; to be confirmed in the VM (Ctrl+Z undoes, Ctrl+Y redoes, on a DEU layout).

## 61. Windows: black strip when the window is enlarged (2026-12-20)

Found in the VM. The Windows window class had no background brush (`hbrBackground` empty), and while a window is dragged by its edge Windows
runs its own message loop, so the program's frame loop does not run until the drag ends. The strip that the enlargement exposes was painted by
nobody (the OpenGL buffer for it is undefined: black under Mesa). Fix (amalgam patch): a light gray brush (245, the colour of the properties
panel), so the strip is gray while dragging; the program redraws at the final size as soon as the drag ends. NOT used: CS_HREDRAW / CS_VREDRAW
(they repaint the WHOLE window gray at every step). A live redraw during the drag would need the drawing block of the main loop (which also
handles the buttons: `GuiButton` returns clicks) to be callable from the window procedure; not done, because a second call could trigger an
action twice. To be confirmed in the VM.

## 62. `umlec --check`: does the diagram connect the way UMLet reads it (2026-12-21, branch check-fix)

Why: a `.uxf` drawn by a program (an AI) showed arrows that moved with their boxes but did not touch them. UMLet's file has no field for
"this arrow end belongs to that box": it works it out from the coordinates, so a program must put every end exactly where UMLet looks.

What UMLet does (read in `third_party/umlet-src`, `Stickables.java`, `StickingPolygon.java`, `RelationPointList.java`):
- Only the FIRST and the LAST point of an arrow can stick.
- A point sticks to an element when its distance to the element's *sticking polygon* is LESS than 9 (`DEFAULT_GRID_SIZE - 1`). The distance is
  the one to the nearest line segment of that polygon, inside or outside. A point that sticks to two elements follows both.
- The polygon is the rectangle of the element, except for a use case (an octagon: `w/4, w*3/4, h/4, h*3/4`), an actor, a package, an interface,
  a timer and the sync bars (their own shapes). The check knows the rectangle and the use case octagon; the others use the rectangle (approximate).
- The position of a point is `int(x of the arrow) + int(x of the point)`: a decimal part is cut off (towards zero), not rounded.
- Elements are 10-grid objects: UMLet computes with whole numbers and the 9 px reach assumes a grid of 10.

What `--check` reports (`src/check.c`, headless; unit tests `tests/test_check.inc`, two mutations checked: 10 instead of 9, rounding instead of cutting):
- an end that sticks (less than 9) but is not ON the border (more than half a pixel off): a gap or an overlap, with the distance;
- an end that is 9 to 20 px from an element: too far to stick, it will not follow the element;
- an end that sticks to two elements at once;
- an element whose x, y, width or height is not a multiple of 10;
- a point between the two ends of an arrow that is not on the grid of 10 (UMLet puts every point it draws there);
- a segment of an arrow that is almost horizontal or vertical but not quite (1 to 9 px off, at least 20 px long). This came from the real files in `examples/abc`
  (the user: "it is not horizontal and seems not to match the raster ... I had to create a new arrow often"): `hub_connected / report` ran from (2350, 1356) to (2640, 1360).
Ends that are far from everything are free ends and are not reported. `umlec --check a.uxf b.uxf`: 0 nothing found, 1 found, 2 unreadable.
On `examples/diagrams.uxf` (a real diagram, 309 elements) it lists 21 arrow ends 10 to 40 px from a box (before the 20 px limit was set).

Known difference, not changed: the EDITOR's own glue (`src/glue.c`, section 5) keeps ends within 5 of the bounding rectangle, UMLet within 9 of
the sticking polygon. Moving a box in umlec therefore carries fewer arrow ends than in UMLet (6 to 8 px away, and ends near the slanted
sides of a use case). To be decided: make `glue` follow UMLet exactly.

`umlec --fix FILE [--out FILE2]` (`src/fix.c`, headless, tests `tests/test_fix.inc`, three mutations checked):
1. every non-arrow element goes onto the grid of 10: its position and its size are rounded, each to a multiple of 10 (at least 10 big). Rounding the two
   EDGES instead was the first version; the sloppy copy of the garage door showed it growing boxes (edges at 265 and 685 round up: 60 high became 70, 140 wide became 150),
   because a program aims at positions and sizes of 10, so an error of 4 in each adds up to 8 at the far edge;
1b. before that, every arrow point is read the way UMLet reads it: whole part of the arrow's position + whole part of the point (a file at zoom 80% has half pixels:
   667.5 + 12.5 = 680 in umlec's floats, 667 + 12 = 679 for UMLet). The file we write holds whole numbers, so this is what the arrow means afterwards; without it
   step 3 worked in floats and put an end on a border by 1 px that was then 1 px off again after saving (it made 6 arrows in `State_Machine_Target` crooked);
1c. the points between the ends go onto the grid of 10, and a segment that is almost horizontal or vertical (`STRAIGHT_MAX` 10, `STRAIGHT_LEN` 20) is made exactly so:
   both its points get the grid line nearest to their mean. Slants of 10 or more are drawn on purpose and stay. The ends are put back on their borders by the next step;
2. every arrow end that is close to an element (more than `ON_BORDER` = 0.75 and at most 20 px from its sticking polygon, so it also covers what
   step 1 moved: 5 px at most) is put ON the border of the nearest element. It slides along its last segment (the line through the end and its
   neighbour) to where that line cuts the polygon, so a horizontal or vertical arrow stays so and a slanted one keeps its angle; if the line does
   not reach the element within 30 px the nearest point of the border is used. The result is a whole number, so UMLet's cutting changes nothing;
3. the text of an element is never touched (scripts such as `customelement=` survive), neither are ends farther than 20 px (free ends).
It prints every change, writes FILE back (or the copy), then runs `--check` on the result: exit 0 nothing left, 1 something is left (an end stuck to two
elements at once is left to a person), 2 the file could not be read or written. A second run changes nothing.
First version of step "stuck ends follow their element" was removed: the border snapping already does it and the proportional move bent straight arrows
(two tests passed with it removed, which showed it was redundant).
On a copy of `examples/diagrams.uxf`: 9 ends moved by 10 to 20 px, 1 ambiguous end left (two class boxes 10 px apart).

Scripting in UMLet files (asked 2026-12-21; nothing is closed by `--check`): UMLet has two kinds. (1) `customelement=` in the text of an element, followed by
drawing commands (`drawLine(..)`, `drawRectangle(..)` ... with fg, bg, lt, lw): a small language read by `CustomDrawingParserImpl`, nothing is compiled.
umlec lists the key as known but does not draw the commands yet (they show as text). (2) Java classes compiled at run time (`CustomElementCompiler`):
not possible here. Both live only in the text of an element, which umlec keeps unchanged. Rule for `--fix`: it changes coordinates, sizes and arrow points,
never the text. Open idea: draw the `customelement=` commands in the renderer; an AI could use them for any shape.

## 63. `umlec --help` and Help > Command line (2026-12-21)

`umlec --help` (and `-h`) used to open a file called `--help` ("cannot open --help"). Now it prints the options and quits (exit 0), and an
unknown option starting with `--` is an error (`umlec: unknown option --foo (umlec --help lists them)`, exit 2) instead of a file name.
The same table, `CMDLINE` in src/main_umlec.c, feeds `--help` and a third Help entry, **Command line**: click a line to copy a ready-made
command (`umlec --fix file.uxf`) and paste it into a terminal. The README option table is kept in step by hand; add an option to all three
when one is added. The page is the keywords page with another table: `kw_draw` got the table, the title, the hint and the column
positions as parameters. Descriptions have to fit 440 px (about 55 characters), the rest of the window is cut off. A test-only option
`--help-page N` opens page N (0 keys, 1 keywords, 2 command line) at start, for screenshots. Test: scenario `help_commandline_copies`.

## 64. The Check button (2026-12-21)

A toolbar button **Check** (x=346, next to Help; the statistics moved right by 74 px, `UPD_MIN_W` 480 -> 520) opens page 3 of the Help window, `chk_draw`:
the lines of `check_document()` for the OPEN diagram (the same text as `umlec --check`), or "Nothing found". A click on a line selects the element
(for an arrow end: the arrow) and centres the sheet on it, then closes the window. **Fix all** runs `fix_document()` on the open diagram, calls
`touch()`, and the end of the frame commits ONE undo step (`rev != committed_rev`), so Ctrl+Z restores everything; the list is rebuilt, and it
says how many changes were made and what is left for a person. There is deliberately NO button that runs `--fix` on the file: that overwrites the file
and cannot be undone. The page reuses `help_open` (so the sheet behind is blocked like for the other Help pages) and `kw_scroll`; the
test option `--help-page 3` opens it. Tests: `check_button_fix_all`, `check_fix_is_one_undo_step`, `check_line_selects_element`.

## 65. `umlec --install` and `--uninstall` (2026-12-21)

`src/install.c`, Linux only (elsewhere it says so, exit 2; the whole body is under `#if defined(__linux__)` so the Windows cross build is unchanged). `--install` copies
the running program (`/proc/self/exe`) to `~/.local/bin/umlec` through `umlec.new` and a rename (not when it IS that file: then only the entry is rewritten) and writes
`$XDG_DATA_HOME/applications/umlec.desktop` (default `~/.local/share`) with `Exec=<the installed path> %f`, `Categories=Development;` (one main category,
else the menus show it twice), no MimeType (`.uxf` has no registered type) and no Icon yet. It notes when `~/.local/bin` is not on the PATH (the entry
works anyway). Why `~/.local/bin` and not `/usr/local/bin`: the self-update replaces the file by a rename in the same folder, which needs a folder the
user owns. A path with `" \ $ `` ` `` or a line break is refused (the `Exec=` line cannot hold it); a space gets quotes. `--uninstall` removes both files and says so
when there is nothing. The functions take the home folder and the data folder as parameters, so the tests (`tests/test_install.inc`, 6) never touch the real
home: **a manual test must set BOTH `HOME` and `XDG_DATA_HOME`** (a fake HOME alone overwrote and then deleted the real launcher entry once, because the
desktop session sets `XDG_DATA_HOME`; it was restored). Not done: an icon (idea: embedded for the window, `Icon=` needs a file under `~/.local/share/icons`).

## 66. The icon (2026-12-21)

Two white UML class boxes joined by an inheritance arrow on a rounded blue square: `assets/umlec.svg` is the source. `python3 tools/make_icon.py` (needs
`rsvg-convert`; the results are committed, a normal build needs nothing) makes `assets/umlec-256.png`, `assets/umlec.ico` (16-256 px as PNG pictures, 10 KB;
ImageMagick's own .ico was 300 KB) and `src/icon.c`, the 256 px PNG as a C array (`ICON_PNG`, module `icon`, before `install` in `src/MODULES`). So the
single file carries its icon, in three places:
- **the window**: `SetWindowIcon` from the embedded PNG right after the window opens (RGFW sets `_NET_WM_ICON` on X11 and the icon of the window class on
  Windows; a Wayland desktop takes the icon from the launcher entry instead). Not verified by eye: a virtual display has no window manager to show it;
- **`--install`** writes `$XDG_DATA_HOME/icons/hicolor/256x256/apps/umlec.png` and `Icon=umlec` into the entry; `--uninstall` removes it. A program that was
  installed before has no icon: run `umlec --install` once more (it rewrites the entry, and does not copy the program onto itself);
- **`umlec.exe`**: `assets/umlec.rc` is compiled with `x86_64-w64-mingw32-windres` and linked in (release workflow; the object file is written outside `out/`,
  that folder is what gets published). Checked locally: the .exe has a `.rsrc` section.

## 67. Bug: Ctrl+S made the tab "untitled" (2026-12-22)

`save_cmd` calls `save_doc(cur_path, ...)`, and `save_doc` ended with `snprintf(cur_path, sizeof cur_path, "%s", path)`: the source and the destination were the
same buffer. That is undefined behaviour, and glibc answers it with an empty string, so after a Ctrl+S the diagram had no file name (tab "untitled", the next Ctrl+S
opened Save As). Save As never showed it (its path is another buffer). Fix: `if (path != cur_path)` in `save_doc`. Tests: unit `files.saving_to_the_current_path_keeps_the_file_name`
(fails on the old code) and UI scenario `save_keeps_the_file_name` (two Ctrl+S: two saves, no Save As; fails on the old code with "Save As opened 1 times"). Lesson: a
string function never gets the same buffer as source and destination; a pointer comparison before the copy is enough.

## 68. Stretching a box leaves the arrow ends where they are (2026-12-22)

Reported: stretch a class or a state and an arrow attached to it loses the grid; in UMLet the arrow stays where it is. `glue.c` kept every glued end at the same
FRACTION of the box (an end at 35 of 70, the box 70 -> 90 high: 45), which is off the grid. UMLet's rule (`Stickables.moveStickPointsBasedOnPolygonChanges`,
read from the source) is different and now implemented: the four sides of the rectangle (top, right, bottom, left) before and after are compared; the nearest
CHANGED side within 10 px of the end decides. A side that has the same length (the box moved, or only this side moved) takes the end along; a side that got
longer or shorter leaves an end that is still on it where it is; an end that is no longer on a shortened side goes to its nearer corner. `Glue` keeps the box
rectangle and the end's position from the moment the drag started, so the result does not depend on the path of the mouse. Tests: `arrows.stretching_...`,
`..._takes_the_ends_on_it_along_...`, `an_end_that_is_left_off_a_shorter_side_goes_to_its_corner`, `moving_a_box_moves_its_ends_...`; the test that dragged
the top-left corner now expects the end at y=125 (it stays), not 115. Mutation-checked. Not changed: WHICH ends are glued is still umlec's own test (within 5 px of the
border of a selected box, section 62) and not UMLet's (< 9 px from the sticking polygon); and the sides of a use case are treated like those of its rectangle.
