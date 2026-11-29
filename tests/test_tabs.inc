/* test_tabs.inc -- included by tests.c (one translation unit with the application); not compiled on its own */

/* every diagram has its own tab; closing a modified one asks */
APP_TEST(tabs, new_switch_and_close)
{
    /* tabs: every diagram has its own; unsaved changes are asked about only when a tab is closed or the program quits */
    clear_all(); nglue = 0; sel_clear(); mbox.kind = MSG_NONE; quit_now = false; cur_path[0] = 0;
    elem_add("UMLClass", 0, 0, 100, 50, "X", 1); elem_add("UMLClass", 200, 0, 100, 50, "Y", 1);
    undo_reset();
    EXPECT_TRUE(ntabs == 1 && cur_tab == 0);
    request_action(AFTER_NEW, NULL);                                                                   /* New: a new tab, nothing asked, nothing lost */
    EXPECT_TRUE(mbox.kind == MSG_NONE && ntabs == 2 && cur_tab == 1 && nE == 0 && !modified);
    elem_add("UMLClass", 0, 0, 100, 50, "Z", 1); touch();
    tab_switch(0);
    EXPECT_TRUE(cur_tab == 0 && nE == 2 && !modified && !strcmp(E[0].text, "X"));                             /* the first diagram is as it was left */
    tab_switch(1);
    EXPECT_TRUE(nE == 1 && modified && tab_is_modified(1) && !tab_is_modified(0) && !strcmp(E[0].text, "Z"));
    {   char l[300];
        tab_label(1, l, sizeof l); EXPECT_TRUE(!strcmp(l, "untitled *"));                                     /* unsaved changes: an asterisk */
        tab_label(0, l, sizeof l); EXPECT_TRUE(!strcmp(l, "untitled"));
    }
    request_action(AFTER_CLOSE_TAB, NULL);                                                              /* closing a modified tab asks */
    EXPECT_TRUE(mbox.kind == MSG_UNSAVED && ntabs == 2);
    msg_choose(MB_CANCEL, 0);
    EXPECT_TRUE(mbox.kind == MSG_NONE && ntabs == 2 && nE == 1 && modified);
    request_action(AFTER_CLOSE_TAB, NULL);
    msg_choose(MB_SECOND, 0);                                                                           /* Discard */
    EXPECT_TRUE(mbox.kind == MSG_NONE && ntabs == 1 && cur_tab == 0 && nE == 2 && !modified);
    request_action(AFTER_CLOSE_TAB, NULL);                                                              /* unmodified: no question; the last tab becomes empty */
    EXPECT_TRUE(mbox.kind == MSG_NONE && ntabs == 1 && nE == 0 && !modified && cur_path[0] == 0);
}

APP_TEST(tabs, open_in_new_tab_and_quit_saves)
{
    char base[1024];
    const char *B = TREE;
    char pa[1100], pb[1100];
    tree_make(base, sizeof base);
    dlg.mode = DLG_OPEN; dlg.sel = -1;
    dlg_set_dir(base); snprintf(last_dir, sizeof last_dir, "%s", base);
    dlg.mode = DLG_NONE;
    snprintf(pa, sizeof pa, "%s/cur.uxf", B); snprintf(pb, sizeof pb, "%s/b.uxf", B);
    elem_add("UMLClass", 0, 0, 100, 50, "Edited", 6); undo_reset(); snprintf(cur_path, sizeof cur_path, "%.1023s", pa); touch();
    request_action(AFTER_OPEN_PATH, pb);                                                                /* Open: a new tab, the modified one stays as it is */
    EXPECT_TRUE(mbox.kind == MSG_NONE && ntabs == 2 && cur_tab == 1 && nE == 1 && !strcmp(E[0].text, "FromFile") && !modified && strstr(cur_path, "/b.uxf"));
    EXPECT_TRUE(tab_is_modified(0) && !strcmp(tabs[0].path, pa));
    tab_switch(0);
    request_action(AFTER_OPEN_PATH, pb);                                                                /* already open: that tab is shown */
    EXPECT_TRUE(ntabs == 2 && cur_tab == 1 && strstr(cur_path, "/b.uxf"));
    tab_switch(0);
    request_action(AFTER_QUIT, NULL);                                                                   /* the modified tab is shown and asked about */
    EXPECT_TRUE(mbox.kind == MSG_UNSAVED && !quit_now && cur_tab == 0);
    msg_choose(MB_FIRST, 0);                                                                            /* Save (it has a name): saved, quitting goes on */
    EXPECT_TRUE(FileExists(pa) && quit_now && mbox.kind == MSG_NONE && !tab_is_modified(0));
    quit_now = false;
    while (ntabs > 1) tab_remove_current();
    EXPECT_TRUE(tree_remove());
}

APP_TEST(tabs, quit_asks_about_every_unsaved_diagram)
{
    char o[1024], base[1024];
    int r;
    tree_make(base, sizeof base);
    dlg.mode = DLG_OPEN; dlg.sel = -1;
    dlg_set_dir(base); snprintf(last_dir, sizeof last_dir, "%s", base);
    dlg.mode = DLG_NONE;
    clear_all(); cur_path[0] = 0; elem_add("UMLClass", 0, 0, 100, 50, "NoName", 6); undo_reset(); touch();
    request_action(AFTER_QUIT, NULL);                                                                   /* "Save" without a name: Save As, then quit */
    EXPECT_TRUE(mbox.kind == MSG_UNSAVED && !quit_now);
    msg_choose(MB_FIRST, 0);
    EXPECT_TRUE(dlg.mode == DLG_SAVE && dlg.after == AFTER_QUIT && !quit_now);
    snprintf(dlg.name, sizeof dlg.name, "q"); r = dlg_accept(o, sizeof o); EXPECT_TRUE(r == DR_SAVE);
    EXPECT_TRUE(dlg_commit_save(o, 0) && FileExists(o) && quit_now && dlg.mode == DLG_NONE && !modified);
    quit_now = false;
    request_action(AFTER_QUIT, NULL);                                                                   /* saved: quitting needs no question */
    EXPECT_TRUE(quit_now && mbox.kind == MSG_NONE);
    quit_now = false;
    touch(); request_action(AFTER_QUIT, NULL);                                                          /* closing a modified diagram asks first */
    EXPECT_TRUE(mbox.kind == MSG_UNSAVED && !quit_now);
    msg_choose(MB_CANCEL, 0);
    EXPECT_TRUE(!quit_now && mbox.kind == MSG_NONE);
    tab_add_empty(); elem_add("UMLClass", 0, 0, 100, 50, "Second", 6); touch();                           /* two modified diagrams: each is asked about */
    request_action(AFTER_QUIT, NULL);
    EXPECT_TRUE(mbox.kind == MSG_UNSAVED && cur_tab == 0 && !quit_now);
    msg_choose(MB_SECOND, 0);                                                                           /* Discard the first: it is closed, the second is asked */
    EXPECT_TRUE(mbox.kind == MSG_UNSAVED && ntabs == 1 && !strcmp(E[0].text, "Second") && !quit_now);
    msg_choose(MB_CANCEL, 0);
    EXPECT_TRUE(mbox.kind == MSG_NONE && !quit_now && ntabs == 1 && modified);
    modified = false;
    EXPECT_TRUE(tree_remove());
}
