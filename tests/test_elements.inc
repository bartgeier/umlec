/* test_elements.inc -- included by tests.c (one translation unit with the application); not compiled on its own */

/* palettes: every item is a valid element; placing copies it faithfully */
APP_TEST(palettes, items_are_valid_and_placing_copies)
{
    int c;
    palettes_init();
    int pi, ii, inh = -1, dec = -1, ini = -1, act = -1, n;
    EXPECT_TRUE(npal == 6);
    for (pi = 0; pi < npal; pi++) {
        EXPECT_TRUE(PAL[pi].n > 0);
        for (ii = 0; ii < PAL[pi].n; ii++) {
            const Elem *t = &PAL[pi].it[ii].e;
            EXPECT_TRUE(t->parsed && t->w > 0 && t->h > 0);
            if (t->kind == K_REL) EXPECT_TRUE(t->npts >= 2);
            if (!strcmp(PAL[pi].it[ii].name, "Inheritance")) inh = ii;
            if (!strcmp(PAL[pi].it[ii].name, "Decision")) dec = ii;
            if (!strcmp(PAL[pi].it[ii].name, "Initial")) ini = ii;
            if (!strcmp(PAL[pi].it[ii].name, "Actor")) act = ii;
        }
    }
    EXPECT_TRUE(PAL[0].it[inh].e.ltok == 2 && PAL[0].it[inh].e.rtok == 0);       /* lt=<<- : hollow head at the start */
    EXPECT_TRUE(PAL[1].it[dec].e.stype == ST_DECISION && PAL[1].it[ini].e.stype == ST_INITIAL);
    EXPECT_TRUE(PAL[2].it[act].e.shape == SH_ACTOR);
    n = nE;
    c = place_template(&PAL[0].it[inh].e, 100, 200);
    EXPECT_TRUE(nE == n + 1 && E[c].kind == K_REL && E[c].npts == 2 && E[c].sel && E[c].x == 100 && E[c].y == 200);
    EXPECT_TRUE(E[c].pts != PAL[0].it[inh].e.pts && E[c].pts[1].x == 110);       /* deep copy, not shared */
    E[c].parsed = false;
    parse_style(&E[c]);
    EXPECT_TRUE(E[c].ltok == 2);
    c = place_template(&PAL[0].it[0].e, 0, 0);                              /* class: text copied */
    EXPECT_TRUE(E[c].kind == K_BOX && !strncmp(E[c].text, "ClassName", 9) && E[c].text != PAL[0].it[0].e.text);
}

/* which handle is hit, and the rectangle it produces */
APP_TEST(boxes, resize_handles)
{
    Rectangle sr = { 100, 100, 200, 100 }, r;
    int hx = 9, hy = 9;
    EXPECT_TRUE(handle_hit(sr, (Vector2){ 100, 100 }, &hx, &hy) && hx == -1 && hy == -1);      /* top-left corner */
    EXPECT_TRUE(handle_hit(sr, (Vector2){ 200, 100 }, &hx, &hy) && hx == 0 && hy == -1);       /* top middle */
    EXPECT_TRUE(handle_hit(sr, (Vector2){ 300, 100 }, &hx, &hy) && hx == 1 && hy == -1);       /* top-right */
    EXPECT_TRUE(handle_hit(sr, (Vector2){ 300, 150 }, &hx, &hy) && hx == 1 && hy == 0);        /* right middle */
    EXPECT_TRUE(handle_hit(sr, (Vector2){ 300, 200 }, &hx, &hy) && hx == 1 && hy == 1);        /* bottom-right */
    EXPECT_TRUE(handle_hit(sr, (Vector2){ 200, 200 }, &hx, &hy) && hx == 0 && hy == 1);        /* bottom middle */
    EXPECT_TRUE(handle_hit(sr, (Vector2){ 100, 200 }, &hx, &hy) && hx == -1 && hy == 1);       /* bottom-left */
    EXPECT_TRUE(handle_hit(sr, (Vector2){ 100, 150 }, &hx, &hy) && hx == -1 && hy == 0);       /* left middle */
    EXPECT_TRUE(handle_hit(sr, (Vector2){ 106, 94 }, &hx, &hy) && hx == -1 && hy == -1);       /* within 8 px counts */
    EXPECT_TRUE(!handle_hit(sr, (Vector2){ 200, 150 }, &hx, &hy));                             /* the centre is not a handle */
    EXPECT_TRUE(!handle_hit(sr, (Vector2){ 120, 120 }, &hx, &hy));                             /* too far from any handle */
    {   /* small boxes: no edge-middle handles where they would sit on top of the corners */
        Rectangle tiny = { 100, 100, 20, 20 };
        EXPECT_TRUE(!handle_hit(tiny, (Vector2){ 110, 100 }, &hx, &hy) || (hx != 0 || hy != -1));
        EXPECT_TRUE(handle_hit(tiny, (Vector2){ 120, 120 }, &hx, &hy) && hx == 1 && hy == 1);
        EXPECT_TRUE(!handle_exists(tiny, 0, -1) && !handle_exists(tiny, -1, 0) && handle_exists(sr, 0, -1) && !handle_exists(sr, 0, 0));
    }
    /* resizing: the opposite edge stays put, moved edges snap to the 10-unit grid, minimum size 20 */
    r = resize_rect((Rectangle){ 100, 100, 100, 50 }, 1, 1, (Vector2){ 253, 171 });      /* bottom-right */
    EXPECT_TRUE(r.x == 100 && r.y == 100 && r.width == 150 && r.height == 70);
    r = resize_rect((Rectangle){ 100, 100, 100, 50 }, -1, 0, (Vector2){ 63, 999 });      /* left middle: only x changes */
    EXPECT_TRUE(r.x == 60 && r.width == 140 && r.y == 100 && r.height == 50);
    r = resize_rect((Rectangle){ 100, 100, 100, 50 }, -1, -1, (Vector2){ 71, 58 });      /* top-left: right and bottom fixed */
    EXPECT_TRUE(r.x == 70 && r.y == 60 && r.x + r.width == 200 && r.y + r.height == 150);
    r = resize_rect((Rectangle){ 100, 100, 100, 50 }, 0, 1, (Vector2){ 5000, 200 });     /* bottom middle: width untouched */
    EXPECT_TRUE(r.x == 100 && r.width == 100 && r.height == 100);
    r = resize_rect((Rectangle){ 100, 100, 100, 50 }, 0, -1, (Vector2){ -5000, 80 });    /* top middle: x untouched */
    EXPECT_TRUE(r.x == 100 && r.width == 100 && r.y == 80 && r.height == 70);
    r = resize_rect((Rectangle){ 100, 100, 100, 50 }, -1, 0, (Vector2){ 400, 0 });       /* dragged past the other edge: min 20 */
    EXPECT_TRUE(r.width == 20 && r.x + r.width == 200);
    r = resize_rect((Rectangle){ 100, 100, 100, 50 }, 1, 1, (Vector2){ 0, 0 });          /* dragged past the origin: min 20 */
    EXPECT_TRUE(r.x == 100 && r.y == 100 && r.width == 20 && r.height == 20);
    EXPECT_TRUE(handle_cursor(1, 1) == CUR_SE && handle_cursor(-1, -1) == CUR_NW &&         /* each corner gets its OWN direction: */
          handle_cursor(1, -1) == CUR_NE && handle_cursor(-1, 1) == CUR_SW &&         /* bottom corners point down, top corners up */
          handle_cursor(1, 0) == CUR_EW && handle_cursor(-1, 0) == CUR_EW &&
          handle_cursor(0, -1) == CUR_NS && handle_cursor(0, 1) == CUR_NS);
}

/* window (inside only) vs crossing (touching) */
APP_TEST(selection, rubber_band)
{
    int ba, bb, rl, cnt;
    clear_all(); nglue = 0; sel_clear(); cam.zoom = 1;
    ba = elem_add("UMLClass", 0, 0, 100, 50, "A", 1);
    bb = elem_add("UMLClass", 200, 0, 100, 50, "B", 1);
    rl = elem_add("Relation", 90, 15, 120, 20, "lt=<-", 5);
    parse_pts(&E[rl], "10;10;110;10");                    /* abs (100,25) -> (200,25) */
    /* rectangle around A only */
    cnt = rubber_select((Rectangle){ -10, -10, 130, 80 }, false);
    EXPECT_TRUE(cnt == 1 && E[ba].sel && !E[bb].sel && !E[rl].sel);            /* inside: A (relation's far end is outside) */
    sel_clear();
    cnt = rubber_select((Rectangle){ -10, -10, 130, 80 }, true);
    EXPECT_TRUE(E[ba].sel && !E[bb].sel && E[rl].sel);                          /* touching: A and the relation that starts at A */
    /* rectangle that cuts through A and B */
    sel_clear();
    cnt = rubber_select((Rectangle){ 50, 10, 200, 20 }, false);
    EXPECT_TRUE(cnt == 1 && E[rl].sel && !E[ba].sel && !E[bb].sel);            /* only the relation is completely inside; A and B are cut */
    sel_clear();
    cnt = rubber_select((Rectangle){ 50, 10, 200, 20 }, true);
    EXPECT_TRUE(cnt == 3 && E[ba].sel && E[bb].sel && E[rl].sel);               /* everything touched */
    /* rectangle containing everything */
    sel_clear();
    cnt = rubber_select((Rectangle){ -20, -20, 400, 120 }, false);
    EXPECT_TRUE(cnt == 3);
    /* a click (zero-size rectangle) selects nothing, even right next to a relation */
    sel_clear();
    EXPECT_TRUE(rubber_select((Rectangle){ 150, 28, 0, 0 }, true) == 0 && rubber_select((Rectangle){ 150, 28, 0, 0 }, false) == 0);
    /* exactly touching the edge counts as inside (>= / <=) */
    sel_clear();
    EXPECT_TRUE(rubber_select((Rectangle){ 0, 0, 100, 50 }, false) == 1 && E[ba].sel);
    clear_all();
}

/* both history states are read, drawn differently, and offered in the state machine palette */
APP_TEST(palettes, state_machine_offers_both_history_states)
{
    int i, h = -1, d = -1, sm = -1;
    palettes_init();
    for (i = 0; i < npal; i++) if (!strcmp(PAL[i].name, "State Machine")) sm = i;
    ASSERT_TRUE(sm >= 0);
    for (i = 0; i < PAL[sm].n; i++) {
        if (!strcmp(PAL[sm].it[i].name, "History")) h = i;
        if (!strcmp(PAL[sm].it[i].name, "Deep history")) d = i;
    }
    ASSERT_TRUE(h >= 0 && d >= 0);
    EXPECT_EQ((int)PAL[sm].it[h].e.stype, (int)ST_HISTORY);
    EXPECT_EQ((int)PAL[sm].it[d].e.stype, (int)ST_HISTORY_DEEP);
    EXPECT_STREQ(PAL[sm].it[h].e.text, "type=history_shallow");
    EXPECT_STREQ(PAL[sm].it[d].e.text, "type=history_deep");
}

/* the Arrows palette: every arrow we draw, and an example of every keyword of an arrow */
APP_TEST(palettes, arrows_shows_every_head_and_keyword)
{
    static const char *KEY[] = { "m1=", "m2=", "r1=", "r2=", "m1pos=", "m2pos=", "r1pos=", "r2pos=", "cpos=", "cbase=", "fg=", "lw=", "\\n" };
    int i, k, ar = -1, head[6] = { 0 }, style[3] = { 0 };
    palettes_init();
    for (i = 0; i < npal; i++) if (!strcmp(PAL[i].name, "Arrows")) ar = i;
    ASSERT_TRUE(ar >= 0);
    for (i = 0; i < PAL[ar].n; i++) {
        const Elem *e = &PAL[ar].it[i].e;
        EXPECT_EQ((int)e->kind, (int)K_REL);
        EXPECT_TRUE(e->npts >= 2 && !strncmp(e->text, "lt=", 3));
        head[e->ltok] = 1; style[e->dashed] = 1;
        if (strchr(e->text, '<') && e->ltok == 0) EXPECT_TRUE(!"an arrow head that is written but not drawn");
    }
    for (i = 0; i < 6; i++) EXPECT_TRUE(head[i]);
    for (i = 0; i < 3; i++) EXPECT_TRUE(style[i]);
    for (k = 0; k < (int)(sizeof KEY/sizeof KEY[0]); k++) {
        int found = 0;
        for (i = 0; i < PAL[ar].n; i++) if (strstr(PAL[ar].it[i].e.text, KEY[k])) found = 1;
        EXPECT_TRUE_MSG(found, KEY[k]);
    }
    for (i = 0; i < PAL[ar].n; i++) {                                   /* each one can be placed and keeps its text */
        int c = place_template(&PAL[ar].it[i].e, 0, 0);
        parse_style(&E[c]);
        EXPECT_STREQ(E[c].text, PAL[ar].it[i].e.text);
    }
}

/* "Colors", as UMLet's "Generic Colors": every colour is understood and fills its element */
APP_TEST(palettes, generic_colors_fill_their_elements)
{
    int i, gc = -1;
    palettes_init();
    for (i = 0; i < npal; i++) if (!strcmp(PAL[i].name, "Colors")) gc = i;
    ASSERT_TRUE(gc >= 0);
    ASSERT_TRUE(PAL[gc].n == 15);
    for (i = 0; i < PAL[gc].n; i++) {
        const Elem *e = &PAL[gc].it[i].e;
        EXPECT_EQ((int)e->shape, (int)SH_ELLIPSE);
        EXPECT_TRUE_MSG(e->hasbg && e->bg.a > 0, e->text);
        EXPECT_EQ((int)e->nln, 1);                                              /* only the colour name is shown */
    }
    EXPECT_TRUE(PAL[gc].it[0].e.bg.r == 255 && PAL[gc].it[0].e.bg.g == 0 && PAL[gc].it[0].e.bg.a == 125);        /* red, half transparent */
    EXPECT_TRUE(PAL[gc].it[9].e.bg.r == 0 && PAL[gc].it[9].e.fg.r == 255);                                      /* black with white text */
    EXPECT_TRUE(PAL[gc].it[13].e.bg.r == 0x3c && PAL[gc].it[13].e.bg.g == 0x7a && PAL[gc].it[13].e.bg.b == 0);   /* #3c7a00 */
    EXPECT_TRUE(PAL[gc].it[14].e.bg.a == 255 && PAL[gc].it[14].e.layer == 1);                                   /* opaque, above */
}

/* the help table has two columns of about equal length, headings and complete rows */
APP_TEST(help, table_is_complete)
{
    int i, split = 0, headings = 0;
    for (i = 0; i < HELP_N; i++) {
        EXPECT_TRUE(HELP[i][0] && HELP[i][0][0]);
        if (!HELP[i][1]) { headings++; if (!strcmp(HELP[i][0], "Arrows")) split = i; }
        else EXPECT_TRUE(HELP[i][1][0]);
    }
    EXPECT_EQ(headings, 6);
    EXPECT_TRUE(split > 0 && abs(split - (HELP_N - split)) <= 4);       /* the second column starts at "Arrows" */
    help_show(true);  EXPECT_TRUE(help_open);
    file_menu_open = true; help_show(false); help_show(true); EXPECT_TRUE(!file_menu_open);     /* opening it closes the menus */
    help_show(false); EXPECT_TRUE(!help_open);
}

/* state corners as in UMLet: radius = min(20, min(w,h)/5) in whole units, at every zoom */
APP_TEST(boxes, state_corner_radius_follows_the_size)
{
    static const struct { float w, h, rad; } C[] = { { 90, 40, 8 }, { 40, 90, 8 }, { 100, 100, 20 }, { 300, 200, 20 }, { 90, 44, 8 } };
    int i; float z;
    for (z = 0.5f; z <= 2.0f; z += 0.5f)
        for (i = 0; i < (int)(sizeof C/sizeof C[0]); i++) {
            Rectangle r = { 0, 0, C[i].w*z, C[i].h*z };
            cam.zoom = z;
            EXPECT_TRUE(fabsf(round_amount(r)*fminf(r.width, r.height)/2 - C[i].rad*z) < 0.01f);
        }
    cam.zoom = 1;
}
