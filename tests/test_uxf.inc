/* test_uxf.inc -- included by tests.c (one translation unit with the application); not compiled on its own */

/* x y w h are zoomed in such a file, the points of a relation are not */
APP_TEST(uxf, file_saved_at_another_zoom_level)
{
    const char *z2 = "<diagram program=\"umlet\" version=\"15.1\"><zoom_level>2</zoom_level>"
        "<element><id>UMLClass</id><coordinates><x>100</x><y>50</y><w>20</w><h>10</h></coordinates><panel_attributes>A</panel_attributes><additional_attributes/></element>"
        "<element><id>Relation</id><coordinates><x>40</x><y>30</y><w>46</w><h>20</h></coordinates><panel_attributes>lt=-></panel_attributes><additional_attributes>10;10;10;80</additional_attributes></element></diagram>";
    int ra;
    clear_all(); nglue = 0; sel_clear();
    EXPECT_TRUE(uxf_parse(z2, 0, 0, false) == 2);
    ra = E[1].kind == K_REL ? 1 : 0;
    EXPECT_TRUE(E[0].x == 500 && E[0].y == 250 && E[0].w == 100 && E[0].h == 50);                      /* zoomed back to 100 % */
    EXPECT_TRUE(E[ra].x == 200 && E[ra].y == 150 && E[ra].w == 230 && E[ra].h == 100);
    EXPECT_TRUE(E[ra].npts == 2 && E[ra].pts[0].x == 10 && E[ra].pts[0].y == 10 && E[ra].pts[1].x == 10 && E[ra].pts[1].y == 80);   /* points as written */
    clear_all();
}

/* a length that counts the terminating NUL leaves no NUL in the text */
APP_TEST(uxf, trailing_nul_is_not_part_of_the_text)
{
    {   int z = elem_add("UMLClass", 0, 0, 10, 10, "A\nB", 4);                                  /* length including the NUL: no NUL stays in the text */
        EXPECT_TRUE(E[z].tlen == 3 && strlen(E[z].text) == 3); clear_all(); }
}

/* ---- the file settings (<help_text>) ---- */
static const char *WITH_SETTINGS = "<diagram program=\"umlet\" version=\"15.1\">\r\n"
    "  <help_text>fontfamily=Monospaced\r\n// a note with &lt;brackets&gt; &amp; \"quotes\"\r\n\r\n  indented</help_text>\r\n"
    "  <zoom_level>10</zoom_level><element><id>UMLClass</id><coordinates><x>0</x><y>0</y><w>100</w><h>50</h></coordinates>"
    "<panel_attributes>A</panel_attributes><additional_attributes/></element></diagram>";
#define SETTINGS_TEXT "fontfamily=Monospaced\n// a note with <brackets> & \"quotes\"\n\n  indented"

APP_TEST(settings, are_loaded_saved_and_reloaded_unchanged)
{
    Str s;
    put_file("umlec_test_settings.uxf", WITH_SETTINGS);
    ASSERT_TRUE(load_uxf("umlec_test_settings.uxf"));
    EXPECT_STREQ(help_doc()->text, SETTINGS_TEXT);                      /* entities decoded, CRLF becomes LF */
    EXPECT_EQ(nE, 1);
    s = uxf_to_string(false);
    EXPECT_TRUE(strstr(s.s, "<help_text>fontfamily=Monospaced\n// a note with &lt;brackets&gt; &amp; \"quotes\"\n\n  indented</help_text>") != NULL);
    EXPECT_TRUE(strstr(s.s, "<help_text>") < strstr(s.s, "<zoom_level>"));                                /* where UMLet puts it */
    ASSERT_TRUE(save_uxf("umlec_test_settings.uxf"));
    free(s.s); clear_all();
    EXPECT_STREQ(help_doc()->text, SETTINGS_DEFAULT);
    ASSERT_TRUE(load_uxf("umlec_test_settings.uxf"));
    EXPECT_STREQ(help_doc()->text, SETTINGS_TEXT);
    remove("umlec_test_settings.uxf");
}

APP_TEST(settings, a_diagram_without_them_shows_the_comment_lines)
{
    Str s;
    text_set(help_doc(), "old", 3);
    put_file("umlec_test_settings.uxf", "<diagram program=\"umlet\"><zoom_level>10</zoom_level></diagram>");
    ASSERT_TRUE(load_uxf("umlec_test_settings.uxf"));
    EXPECT_STREQ(help_doc()->text, "// fontsize=14\n// fontfamily=SansSerif\n// fontfamily=Serif\n// fontfamily=Monospaced");
    EXPECT_TRUE(doc_k() == 1.0f && doc_family() == FAM_SANS);           /* comments: nothing is set */
    s = uxf_to_string(false);
    EXPECT_TRUE(strstr(s.s, "help_text") == NULL);                      /* unchanged: not written (UMLet's rule) */
    free(s.s);
    text_set(help_doc(), "", 0);                                        /* emptied by the user: that is kept */
    ASSERT_TRUE(save_uxf("umlec_test_settings.uxf"));
    ASSERT_TRUE(load_uxf("umlec_test_settings.uxf"));
    EXPECT_STREQ(help_doc()->text, "");
    text_set(help_doc(), &SETTINGS_DEFAULT[3], (int)strlen(SETTINGS_DEFAULT) - 3);      /* first line uncommented */
    s = uxf_to_string(false);
    EXPECT_TRUE(strstr(s.s, "<help_text>fontsize=14\n// fontfamily=") != NULL);
    free(s.s);
    put_file("umlec_test_settings.uxf", "<diagram program=\"umlet\"><help_text/><zoom_level>10</zoom_level></diagram>");
    ASSERT_TRUE(load_uxf("umlec_test_settings.uxf"));
    EXPECT_STREQ(help_doc()->text, "");
    remove("umlec_test_settings.uxf");
}

APP_TEST(settings, copy_and_paste_of_elements_leaves_them_alone)
{
    text_set(help_doc(), "mine", 4);
    elem_add("UMLClass", 0, 0, 100, 50, "A", 1); E[0].sel = true;
    ASSERT_TRUE(clip_store() == 1);
    EXPECT_TRUE(strstr(clip_buf, "help_text") == NULL);                  /* copied elements do not carry them */
    EXPECT_EQ(clip_insert(WITH_SETTINGS), 1);                            /* ...and pasting a whole file does not import them */
    EXPECT_STREQ(help_doc()->text, "mine");
}

APP_TEST(settings, are_part_of_undo_and_of_the_unsaved_marker)
{
    elem_add("UMLClass", 0, 0, 100, 50, "A", 1); undo_reset();
    text_set(help_doc(), "fontsize=18", 11); touch(); undo_commit(UC_ACTION, 10);
    EXPECT_TRUE(modified && can_undo());
    do_undo(11);
    EXPECT_STREQ(help_doc()->text, SETTINGS_DEFAULT);
    EXPECT_TRUE(!modified && nE == 1);
    do_redo(12);
    EXPECT_STREQ(help_doc()->text, "fontsize=18");
    EXPECT_TRUE(modified);
    E[0].x = 40; touch(); undo_commit(UC_ACTION, 20); do_undo(21);        /* undoing something else keeps them */
    EXPECT_STREQ(help_doc()->text, "fontsize=18");
}

APP_TEST(settings, every_tab_has_its_own)
{
    text_set(help_doc(), "first", 5);
    ASSERT_TRUE(tab_add_empty());
    EXPECT_STREQ(help_doc()->text, SETTINGS_DEFAULT);                   /* a new diagram */
    EXPECT_TRUE(!modified && !can_undo());
    text_set(help_doc(), "second", 6);
    tab_switch(0); EXPECT_STREQ(help_doc()->text, "first");
    tab_switch(1); EXPECT_STREQ(help_doc()->text, "second");
    tab_remove_current(); EXPECT_STREQ(help_doc()->text, "first");
}

APP_TEST(settings, are_edited_when_nothing_is_selected)
{
    int a = elem_add("UMLClass", 0, 0, 100, 50, "A", 1), b = elem_add("UMLClass", 0, 90, 100, 50, "B", 1);
    EXPECT_TRUE(ed_target() == help_doc());
    E[a].sel = true;  EXPECT_TRUE(ed_target() == &E[a]);
    E[b].sel = true;  EXPECT_TRUE(ed_target() == NULL);                  /* several elements: nothing to edit */
    sel_clear();      EXPECT_TRUE(ed_target() == help_doc());
}
