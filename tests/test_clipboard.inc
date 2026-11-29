/* test_clipboard.inc -- included by tests.c (one translation unit with the application); not compiled on its own */

/* elements travel as .uxf text */
APP_TEST(clipboard, copy_paste_cut)
{
    int ca, cb, cr, n0, cnt; double t = 500;
    clear_all(); nglue = 0; sel_clear(); paste_n = 0; free(clip_buf); clip_buf = NULL;
    ca = elem_add("UMLClass", 0, 0, 100, 50, "A <&> x\n--\n-f: int", -1);
    cb = elem_add("UMLClass", 200, 0, 100, 50, "B", 1);
    cr = elem_add("Relation", 90, 15, 120, 20, "lt=<<-", 6);
    parse_pts(&E[cr], "10;10;110;10");
    undo_reset();
    EXPECT_TRUE(clip_store() == 0 && clip_buf == NULL);                           /* nothing selected: nothing copied */
    E[ca].sel = true; E[cr].sel = true;
    EXPECT_TRUE(clip_store() == 2 && clip_buf != NULL);
    EXPECT_TRUE(strstr(clip_buf, "A &lt;&amp;&gt; x") && !strstr(clip_buf, "<panel_attributes>B<"));   /* escaped; B not included */
    n0 = nE;
    {
        unsigned r0 = rev;
        modified = false;
        cnt = clip_insert(clip_buf);
        EXPECT_TRUE(rev != r0 && modified);                                                   /* paste marks the document changed (=> undo step) */
    }
    EXPECT_TRUE(cnt == 2 && nE == n0 + 2 && paste_n == 1);
    EXPECT_TRUE(!E[ca].sel && !E[cb].sel && !E[cr].sel && E[n0].sel && E[n0 + 1].sel);        /* pasted ones are the selection */
    EXPECT_TRUE(!strcmp(E[n0 + 1].text, E[ca].text) && E[n0 + 1].x == 20 && E[n0 + 1].y == 20 && E[n0 + 1].w == 100);  /* text intact, +20 offset; top-first order: arrow, then class */
    EXPECT_TRUE(E[n0].kind == K_REL && E[n0].x == E[cr].x + 20 && E[n0].npts == 2 &&
          E[n0].pts[1].x == E[cr].pts[1].x);                                            /* relation geometry kept */
    undo_commit(UC_ACTION, t += 5);
    cnt = clip_insert(clip_buf);                                                        /* second paste cascades */
    EXPECT_TRUE(cnt == 2 && E[n0 + 3].x == 40 && E[n0 + 3].y == 40 && paste_n == 2);
    undo_commit(UC_ACTION, t += 5);
    do_undo(t); EXPECT_TRUE(nE == n0 + 2);                                                     /* paste is undoable */
    do_undo(t); EXPECT_TRUE(nE == n0);
    /* a diagram from UMLet at zoom 8 is rescaled; shifted by the next cascade step (paste_n is still 2) */
    n0 = nE;
    cnt = clip_insert("<diagram program=\"umlet\" version=\"13.3\"><zoom_level>8</zoom_level><element><id>UMLClass</id>"
                      "<coordinates><x>8</x><y>16</y><w>80</w><h>40</h></coordinates><panel_attributes>Z</panel_attributes>"
                      "<additional_attributes/></element></diagram>");
    EXPECT_TRUE(cnt == 1 && E[n0].x == 10 + 60 && E[n0].y == 20 + 60 && E[n0].w == 100 && E[n0].h == 50);   /* 8*1.25 = 10, +60 (3rd paste) */
    /* garbage is rejected and changes nothing */
    n0 = nE; cnt = paste_n;
    EXPECT_TRUE(clip_insert("hello world") == 0 && clip_insert("<diagram></diagram>") == 0 && nE == n0 && paste_n == cnt);
    EXPECT_TRUE(clip_has_diagram(clip_buf) && !clip_has_diagram("plain text") && !clip_has_diagram(NULL));
    /* cut = copy + delete, restored by undo */
    undo_reset();
    sel_clear(); E[1].sel = true;
    n0 = nE;
    EXPECT_TRUE(clip_store() == 1);
    delete_selected(); undo_commit(UC_ACTION, t += 5);
    EXPECT_TRUE(nE == n0 - 1);
    do_undo(t); EXPECT_TRUE(nE == n0);
    free(clip_buf); clip_buf = NULL; paste_n = 0;
    clear_all();
}
