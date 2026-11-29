# Tests

## Unit tests (this folder)

    ./build.sh test                          # build and run all
    ./build.sh test --filter=undo.*          # some of them
    ./build.sh test --list-tests             # their names
    ./build.sh test single                   # the same tests against dist/umlet.c

No window is opened. The tests that need files make a temporary folder `umlet_test_tmp` in the working directory and remove it.

- Framework: [utest.h](https://github.com/sheredom/utest.h) (public domain), copied unchanged from commit `fc4715d`.
- `tests.c` is one translation unit with the application (its functions are `static`): it includes `../umlet.c` with `main` renamed,
  then the `test_*.inc` files. Those are not compiled on their own.
- Write a test with `APP_TEST(set, name) { ... }`: it starts with one empty untitled tab, nothing selected, no dialog open
  (`reset_world()` in `tests.c`; add any new global state there). Use `EXPECT_TRUE`, `EXPECT_EQ`, `EXPECT_STREQ`, `ASSERT_*`.
- New topic file: add its `#include` in `tests.c`.

## UI tests (real window, scripted events)

    python3 tools/test_files_ui.py [scenario ...]

They start the program and send events to its own window only. Linux with X11 / Xwayland; about 3 minutes for all. After a script the helper stops the program with SIGTERM.
