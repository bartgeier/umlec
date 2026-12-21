/* tests.c -- the unit tests of umlec, run with utest.h.   Build and run:  ./build.sh test      (see tests/README.md)
 *
 * The part of the application that is not a module yet keeps its functions `static`, so the tests are ONE translation unit with it: src/main_umlec.c is
 * included here (its main() renamed out of the way) and the topic files test_*.inc follow. The modules of src/MODULES are linked in (see build.sh).  No window is opened; everything tested is plain logic.
 *
 * Define UMLEC_SINGLE to run the same tests against the amalgamated single file dist/umlec.c (which contains raylib itself). */
#include "utest.h"                 /* FIRST: it uses names such as GREEN and RESET that raylib defines as macros */

#define main umlec_app_main
#ifdef UMLEC_SINGLE
#include "../dist/umlec.c"
#else
#include "../src/main_umlec.c"
#endif
#undef main

/* Every test starts (and leaves) the program as it is right after start-up: one empty untitled tab, nothing selected, no dialog. */
static void reset_world(void)
{
    while (ntabs > 1) tab_remove_current();
    free(dlg.ent); memset(&dlg, 0, sizeof dlg); dlg.sel = -1;
    memset(&mbox, 0, sizeof mbox);
    last_dir[0] = 0; quit_now = false; win_w = 1280; win_h = 800; ui_now = 0; status[0] = 0;
    nglue = 0; paste_n = 0; free(clip_buf); clip_buf = NULL;
    ed_anchor = -1; ed_sel_pos = -1; ed_pos = 0; ed_focus = false; ed_drag = false;
    style_default = false;
    rb_on = false; ctx_open = false; file_menu_open = false; help_menu_open = false; help_open = false; sb_drag = 0; screen_line = DEFAULT_LINE_WIDTH; use_screen_lines(); export_rect_on = false;
    if (trace_f && trace_f != stderr) fclose(trace_f);
    trace_f = NULL;
    doc_free_current();
    doc_fresh();                                   /* empty diagram with a fresh undo history */
    cam.x = 0; cam.y = 0; cam.zoom = 1;
}

/* APP_TEST(set, name) { ... }  is  UTEST(set, name)  with a clean program around the body. EXPECT_* and ASSERT_* work inside. */
#define APP_TEST(SET, NAME)                                                                  \
    static void body_##SET##_##NAME(int *utest_result);                                      \
    UTEST(SET, NAME) { reset_world(); body_##SET##_##NAME(utest_result); reset_world(); }    \
    static void body_##SET##_##NAME(int *utest_result)

#define ABSX(i, k) (E[i].x + E[i].pts[k].x)        /* absolute position of point k of relation i */
#define ABSY(i, k) (E[i].y + E[i].pts[k].y)

/* a temporary folder (in the working directory) for the tests of the file dialog and of opening / saving */
#define TREE "umlec_test_tmp"
static void put_file(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");
    if (f) { fputs(text, f); fclose(f); }
}
static bool tree_remove(void)
{
    static const char *junk[] = { "A.uxf", "b.uxf", "c.txt", ".hidden.uxf", "bad.uxf", "cur.uxf", "q.uxf", "newfile.uxf", "sub1/inner.uxf",
                                  "sub1", "adir", "Zdir", "weird.uxf" };
    char f[1100]; int i;
    for (i = 0; i < (int)(sizeof junk/sizeof junk[0]); i++) { snprintf(f, sizeof f, "%s/%s", TREE, junk[i]); remove(f); }
    remove(TREE);
    return !DirectoryExists(TREE);                 /* nothing left behind */
}
static void tree_make(char *base, size_t cap);

/* two classes "A" and "B" with a fresh undo history: the start of the undo tests */
static void undo_setup(void)
{
    elem_add("UMLClass", 0, 0, 100, 50, "A", 1);
    elem_add("UMLClass", 200, 0, 100, 50, "B", 1);
    undo_reset();
}

#include "test_uxf.inc"
#include "test_text.inc"
#include "test_elements.inc"
#include "test_arrows.inc"
#include "test_layers.inc"
#include "test_editor.inc"
#include "test_input.inc"
#include "test_view.inc"
#include "test_undo.inc"
#include "test_clipboard.inc"
#include "test_files.inc"
#include "test_tabs.inc"
#include "test_trace.inc"
#include "test_update.inc"
#include "test_check.inc"
#include "test_fix.inc"
#include "test_install.inc"

UTEST_STATE();
int main(int argc, const char *const argv[])
{
    SetTraceLogLevel(LOG_NONE);                    /* some tests provoke warnings on purpose (unreadable files) */
    return utest_main(argc, argv);
}
