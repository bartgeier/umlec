/* test_undo.inc -- included by tests.c (one translation unit with the application); not compiled on its own */

/* undo / redo keep the selection per element */
APP_TEST(undo, selection_follows_the_element)
{
    int ca, cb, cr; double t = 900;
    clear_all(); nglue = 0; sel_clear();
    ca = elem_add("UMLClass", 0, 0, 100, 50, "A", 1);
    cb = elem_add("UMLClass", 0, 200, 100, 50, "Circle", 6);
    cr = elem_add("Relation", 40, 40, 20, 170, "lt=<<-", 6);
    parse_pts(&E[cr], "10;10;10;160");                       /* arrow from A's bottom (50) to Circle's top (200) */
    undo_reset();
    /* move Circle; its glued arrow end moves with it, so BOTH records change */
    sel_clear(); E[cb].sel = true;
    glue_build();
    E[cb].y += 40; glue_update(); nglue = 0;
    touch(); undo_commit(UC_ACTION, t += 5);
    EXPECT_TRUE(E[cb].y == 240 && E[cr].pts[1].y > 160);          /* the arrow really changed too */
    /* Circle still selected: undo keeps exactly that selection - the arrow is NOT selected */
    do_undo(t);
    EXPECT_TRUE(E[cb].y == 200 && E[cb].sel && !E[cr].sel && !E[ca].sel);
    do_redo(t);
    EXPECT_TRUE(E[cb].y == 240 && E[cb].sel && !E[cr].sel && !E[ca].sel);
    /* click elsewhere (nothing selected): undo and redo select nothing */
    sel_clear();
    do_undo(t);
    EXPECT_TRUE(E[cb].y == 200 && !E[ca].sel && !E[cb].sel && !E[cr].sel);
    do_redo(t);
    EXPECT_TRUE(E[cb].y == 240 && !E[ca].sel && !E[cb].sel && !E[cr].sel);
    /* but an element that REAPPEARS is selected: delete Circle, undo */
    sel_clear(); E[cb].sel = true; delete_selected(); undo_commit(UC_ACTION, t += 5);
    EXPECT_TRUE(nE == 2);
    do_undo(t);
    EXPECT_TRUE(nE == 3 && E[cb].sel && !E[ca].sel && !E[cr].sel);
    do_redo(t);                                              /* redo of the delete: nothing reappears */
    EXPECT_TRUE(nE == 2 && !E[0].sel && !E[1].sel);
    do_undo(t);
    clear_all();
    undo_reset();
}

/* a step per change; unchanged elements are shared; undo, redo, add, delete */
APP_TEST(undo, steps_share_records_and_restore)
{
    int i0, i1; double t = 100;
    i0 = elem_add("UMLClass", 0, 0, 100, 50, "A", 1);
    i1 = elem_add("UMLClass", 200, 0, 100, 50, "B", 1);
    (void)i1;
    undo_reset();
    EXPECT_TRUE(nhist == 1 && hcur == 0 && !can_undo() && !can_redo() && !modified);

    E[i0].x = 10; touch(); undo_commit(UC_ACTION, t += 5);
    EXPECT_TRUE(nhist == 2 && hcur == 1 && can_undo() && modified);
    EXPECT_TRUE(hist[1].r[1] == hist[0].r[1] && hist[1].r[0] != hist[0].r[0]);   /* unchanged element is shared */
    undo_commit(UC_ACTION, t += 5);                                         /* nothing changed -> no new step */
    EXPECT_TRUE(nhist == 2);
    do_undo(t);
    EXPECT_TRUE(E[0].x == 0 && hcur == 0 && can_redo() && !modified);              /* back at the loaded state */
    do_redo(t);
    EXPECT_TRUE(E[0].x == 10 && hcur == 1 && modified);

    elem_add("UMLNote", 50, 50, 80, 40, "hello", 5); touch(); undo_commit(UC_ACTION, t += 5);
    EXPECT_TRUE(nE == 3);
    do_undo(t); EXPECT_TRUE(nE == 2);
    do_redo(t); EXPECT_TRUE(nE == 3 && !strcmp(E[2].text, "hello") && E[2].kind == K_NOTE);

    sel_clear(); E[0].sel = true; delete_selected(); undo_commit(UC_ACTION, t += 5);   /* delete, then undo */
    EXPECT_TRUE(nE == 2 && !strcmp(E[0].text, "B"));
    do_undo(t);
    EXPECT_TRUE(nE == 3 && !strcmp(E[0].text, "A") && E[0].x == 10 && E[0].sel && !E[1].sel);   /* restored element selected */
}

APP_TEST(undo, typing_burst_is_one_step)
{
    double t = 100;
    undo_setup();
    int n;
    n = hcur + 1;                                                           /* typing burst = one step */
    text_set(&E[0], "AB", 2); touch(); undo_commit(UC_TYPE, t += 0.2);
    text_set(&E[0], "ABC", 3); touch(); undo_commit(UC_TYPE, t += 0.2);
    EXPECT_TRUE(nhist == n + 1 && !strcmp(E[0].text, "ABC"));
    do_undo(t);
    EXPECT_TRUE(!strcmp(E[0].text, "A"));
    text_set(&E[0], "AX", 2); touch(); undo_commit(UC_TYPE, t += 0.2);
    text_set(&E[0], "AXY", 3); touch(); undo_commit(UC_TYPE, t += 3.0);     /* pause > 1s -> separate step */
    EXPECT_TRUE(!strcmp(E[0].text, "AXY"));
    do_undo(t); EXPECT_TRUE(!strcmp(E[0].text, "AX"));
    do_undo(t); EXPECT_TRUE(!strcmp(E[0].text, "A"));
}

APP_TEST(undo, nudges_merge_into_one_step)
{
    double t = 100;
    undo_setup();
    int n;
    n = hcur + 1;                                                           /* arrow-key nudges: a burst is one step */
    E[0].x = 1; touch(); undo_commit(UC_NUDGE, t += 5);
    E[0].x = 2; touch(); undo_commit(UC_NUDGE, t += 0.05);
    E[0].x = 3; touch(); undo_commit(UC_NUDGE, t += 0.05);
    EXPECT_TRUE(nhist == n + 1 && E[0].x == 3);
    do_undo(t); EXPECT_TRUE(E[0].x != 1 && E[0].x != 2 && E[0].x != 3);            /* all three nudges undone together */
    do_redo(t); EXPECT_TRUE(E[0].x == 3);
    text_set(&E[0], "AQ", 2); touch(); undo_commit(UC_TYPE, t += 0.05);      /* typing right after nudging is its own step */
    EXPECT_TRUE(nhist == n + 2);
    do_undo(t); EXPECT_TRUE(E[0].x == 3 && !strcmp(E[0].text, "A"));
    do_undo(t);
}

APP_TEST(undo, typing_is_one_step_per_word)
{
    double t = 100;
    undo_setup();
    int n;
    n = hcur + 1;                                                           /* typing: one undo step per word */
    text_set(&E[0], "h", 1); touch(); undo_commit(UC_TYPE, t += 5);
    text_set(&E[0], "hi", 2); touch(); undo_commit(UC_TYPE, t += 0.1);
    type_break_after = true;                                                /* the space ends the word "hi " */
    text_set(&E[0], "hi ", 3); touch(); undo_commit(UC_TYPE, t += 0.1);
    text_set(&E[0], "hi y", 4); touch(); undo_commit(UC_TYPE, t += 0.1);    /* new word => new step */
    text_set(&E[0], "hi yo", 5); touch(); undo_commit(UC_TYPE, t += 0.1);
    EXPECT_TRUE(nhist == n + 2);
    do_undo(t); EXPECT_TRUE(!strcmp(E[0].text, "hi "));                           /* removes only the second word */
    do_undo(t); EXPECT_TRUE(!strcmp(E[0].text, "A"));                             /* then the first one (with its space) */
    text_set(&E[0], "A", 1);
}

APP_TEST(undo, new_change_drops_the_redo_branch)
{
    double t = 100;
    undo_setup();
    E[0].x = 1; touch(); undo_commit(UC_ACTION, t += 5); do_undo(t);
    EXPECT_TRUE(can_redo());
    E[0].x = 99; touch(); undo_commit(UC_ACTION, t += 5);                   /* new change drops the redo branch */
    EXPECT_TRUE(!can_redo());
}

APP_TEST(undo, relation_points_survive)
{
    double t = 100;
    undo_setup();
    int k;
    k = elem_add("Relation", 0, 100, 120, 20, "lt=<-", 5);                   /* relation points survive */
    parse_pts(&E[k], "10;10;110;10"); touch(); undo_commit(UC_ACTION, t += 5);
    E[k].pts[1].x = 60; touch(); undo_commit(UC_ACTION, t += 5);
    do_undo(t); EXPECT_TRUE(E[k].pts[1].x == 110);
    do_redo(t); EXPECT_TRUE(E[k].pts[1].x == 60 && E[k].npts == 2);
}

APP_TEST(undo, unsaved_marker_follows_the_saved_state)
{
    double t = 100;
    undo_setup();
    saved_id = hist[hcur].id; modified = false;                              /* unsaved marker follows the saved state */
    E[0].x = 5; touch(); undo_commit(UC_ACTION, t += 5);
    EXPECT_TRUE(modified);
    do_undo(t); EXPECT_TRUE(!modified);
    do_redo(t); EXPECT_TRUE(modified);
}

APP_TEST(undo, history_is_bounded)
{
    double t = 100;
    undo_setup();
    int n;
    for (n = 0; n < 250; n++) { E[0].x = (float)n; touch(); undo_commit(UC_ACTION, t += 5); }
    EXPECT_TRUE(nhist == UNDO_MAX && hcur == nhist - 1 && E[0].x == 249);         /* history is bounded */
    for (n = 0; n < UNDO_MAX - 1; n++) do_undo(t);
    EXPECT_TRUE(!can_undo() && E[0].x == 50);
    undo_reset();
}
