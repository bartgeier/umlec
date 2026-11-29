/* test_editor.inc -- included by tests.c (one translation unit with the application); not compiled on its own */

/* selection in the property editor: anchor, validity, deleting */
APP_TEST(editor, selection_model)
{
    int e1, e2, a, b; const char *t = "Hello big_world, x.y\nsecond line";
    clear_all(); nglue = 0; sel_clear();
    e1 = elem_add("UMLClass", 0, 0, 10, 10, t, (int)strlen(t)); e2 = elem_add("UMLClass", 0, 0, 10, 10, "other", 5);
    ed_anchor = -1; ed_pos = 3; ed_focus = true;
    EXPECT_TRUE(!ed_sel(&E[e1], &a, &b));                                                              /* no selection */
    ed_move(&E[e1], 8, true);                                                                    /* Shift+move from 3 to 8 */
    EXPECT_TRUE(ed_sel(&E[e1], &a, &b) && a == 3 && b == 8 && ed_pos == 8);
    ed_move(&E[e1], 1, true);                                                                    /* grows the other way round the same anchor */
    EXPECT_TRUE(ed_sel(&E[e1], &a, &b) && a == 1 && b == 3 && ed_anchor == 3);
    ed_move(&E[e1], 4, false);                                                                   /* a plain move drops it */
    EXPECT_TRUE(!ed_sel(&E[e1], &a, &b) && ed_pos == 4);
    ed_select(&E[e1], 2, 5);
    EXPECT_TRUE(ed_sel(&E[e1], &a, &b) && a == 2 && b == 5);
    ed_pos = 7;                                                                                  /* somebody else moved the cursor: no selection any more */
    EXPECT_TRUE(!ed_sel(&E[e1], &a, &b));
    ed_select(&E[e1], 2, 5); EXPECT_TRUE(!ed_sel(&E[e2], &a, &b));                                     /* it belongs to one element */
    { char *tx = ed_sel_text(&E[e1]); EXPECT_TRUE(tx && !strcmp(tx, "llo")); free(tx); }
    EXPECT_TRUE(ed_del_sel(&E[e1]) && !strcmp(E[e1].text, "He big_world, x.y\nsecond line") && ed_pos == 2 && E[e1].tlen == (int)strlen(E[e1].text));
    EXPECT_TRUE(!ed_del_sel(&E[e1]));                                                                  /* nothing selected: nothing removed */
    ed_anchor = -1;
}

/* word movement, double-click ranges, UTF-8 */
APP_TEST(editor, words_and_utf8)
{
    int e1, a, b; const char *t = "Hello big_world, x.y\nsecond line";
    e1 = elem_add("UMLClass", 0, 0, 10, 10, t, (int)strlen(t));
    text_set(&E[e1], t, (int)strlen(t));
    ed_word_range(&E[e1], 7, &a, &b); EXPECT_TRUE(a == 6 && b == 15);                                   /* "big_world": _ belongs to a word */
    ed_word_range(&E[e1], 15, &a, &b); EXPECT_TRUE(a == 15 && b == 16);                                 /* the comma */
    ed_word_range(&E[e1], 16, &a, &b); EXPECT_TRUE(a == 16 && b == 17);                                 /* the blank */
    ed_word_range(&E[e1], 20, &a, &b); EXPECT_TRUE(a == 19 && b == 20);                                 /* on the line break: the word before it */
    ed_word_range(&E[e1], 22, &a, &b); EXPECT_TRUE(a == 21 && b == 27);                                 /* "second" on the next line */
    EXPECT_TRUE(ed_word_right(&E[e1], 0) == 6 && ed_word_right(&E[e1], 6) == 15 && ed_word_right(&E[e1], 15) == 17);   /* skips the run and the blanks after it */
    EXPECT_TRUE(ed_word_left(&E[e1], 15) == 6 && ed_word_left(&E[e1], 6) == 0 && ed_word_left(&E[e1], 17) == 15);
    EXPECT_TRUE(ed_prev_char(&E[e1], 0) == 0 && ed_next_char(&E[e1], E[e1].tlen) == E[e1].tlen);
    text_set(&E[e1], "a\xc3\xa4" "b", 4);                                                         /* UTF-8: moves by characters */
    EXPECT_TRUE(ed_next_char(&E[e1], 1) == 3 && ed_prev_char(&E[e1], 3) == 1);
    ed_anchor = -1; ed_focus = false; ed_pos = 0;
    clear_all();
}
