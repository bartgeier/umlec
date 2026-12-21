# Tests

## Unit tests (this folder)

    ./build.sh test                          # build and run all
    ./build.sh test --filter=undo.*          # some of them
    ./build.sh test --list-tests             # their names
    ./build.sh test single                   # the same tests against dist/umlec.c

No window is opened. The tests that need files make a temporary folder `umlec_test_tmp` in the working directory and remove it.

- Framework: [utest.h](https://github.com/sheredom/utest.h) (public domain), copied unchanged from commit `fc4715d`.
- `tests.c` is one translation unit with `src/main_umlec.c` (its remaining functions are `static`): it includes it with `main` renamed,
  then the `test_*.inc` files. Those are not compiled on their own. The modules (`src/MODULES`) are linked in as separate files, so
  their exported names can be used directly and their `static` helpers cannot.
- Write a test with `APP_TEST(set, name) { ... }`: it starts with one empty untitled tab, nothing selected, no dialog open
  (`reset_world()` in `tests.c`; add any new global state there). Use `EXPECT_TRUE`, `EXPECT_EQ`, `EXPECT_STREQ`, `ASSERT_*`.
- New topic file: add its `#include` in `tests.c`.

## UI tests (real window, scripted events)

    python3 tools/test_files_ui.py [scenario ...]

They start the program and send events to its own window only. Linux. After a script the helper stops the program with SIGTERM.

**Several at once:** with virtual displays, 4 scenarios run side by side, each worker on its own display (its own clipboard and
windows): all in about 50 s instead of 190 s. `-j N` or `UI_JOBS=N` changes that (default: half the processor cores, at most 4).
On 8 cores, 8 at a time still passed (27 s) but 12 lost events and failed - more is not safer. Each scenario must therefore not
depend on others or write outside its own folder.

**Virtual display:** with Xvfb installed (Arch: `sudo pacman -S xorg-server-xvfb`) the program runs on a private, invisible X display
(`tools/virtual_display.py`, number 99 or higher): you can keep working, and the window is always 1280x800. `UI_DISPLAY=real` shows the
windows on your desktop instead - then do not type or click while the tests run. Without Xvfb that happens automatically.

## Release check (slow and thorough)

    ./build.sh release                       # everything, about 4 minutes; stops at the first failure
    ./build.sh release --ui-runs 1           # shorter; reports itself as INCOMPLETE (exit code 2)
    ./build.sh release --update-pictures     # accept an intended change of the drawing

Steps (`tools/release_check.py`): amalgam/ and dist/umlec.c up to date; app and tests build with gcc and clang without warnings; the
single file builds; unit tests (gcc, clang, single file; also in 10 random orders); unit tests with AddressSanitizer + UBSan (no leak check);
exported pictures equal the references in `tests/pictures/`; the UI suite 3 times. Output and logs: `build/release/`.

**Reference pictures:** `tests/pictures/*.uxf` (among them `diagrams_zoom2`, saved by UMLet at 20 % zoom) and the PNGs umlec made from them. They catch *changes* of our drawing - they do not say that
the drawing matches UMLet. They are drawn in software (`LIBGL_ALWAYS_SOFTWARE`), so the graphics card does not matter; another Mesa version may still
differ slightly.
After an intended drawing change, look at `build/release/*-diff.png` (changed pixels in red) before updating.

## Tracing

    ./umlec --trace trace.log examples/diagrams.uxf        # or --trace -   to print it

One line per decision: `<seconds> <event> key=value ...`. Off unless asked for. It contains file paths and pieces of diagram text.

| Events | |
|---|---|
| `app.start app.arg app.exit window.size` | the run (`app.exit reason=quit/signal/limit`) |
| `input.press input.key input.wheel` | what arrived (keys include typed letters) |
| `file.open file.open_failed file.already_open file.save file.save_failed export.png` | files |
| `tab.new tab.switch tab.close`, `dialog.open dialog.close`, `prompt.open prompt.choose` | tabs, dialogs, questions |
| `menu.open menu.choose menu.close`, `layer.change` | menus |
| `select elements doc.modified drag.start drag.end view` | the sheet |
| `editor.focus editor.select edit.copy edit.cut edit.paste`, `clipboard.copy clipboard.paste` | text and clipboard |
| `undo.commit undo.undo undo.redo`, `status` | history, status line messages |

In the code: `TRACE("event", "key=%s", tq(text))` at a decision; things that can change in many places are reported once per frame by
`trace_watch()`. The UI tests record a trace for every scenario (`trace.log` in its folder), print the last lines on failure, and use
`proof()` to make sure a "nothing happens" scenario really received and handled the actions.
