/* test_arrows.inc -- included by tests.c (one translation unit with the application); not compiled on its own */

/* glued arrow ends follow the boxes they sit on */
APP_TEST(arrows, glued_ends_follow_moved_and_resized_boxes)
{
    int a, b, r;
    float px, py;
    a = elem_add("UMLClass", 0, 0, 100, 50, "A", 1);
    b = elem_add("UMLClass", 200, 0, 100, 50, "B", 1);
    r = elem_add("Relation", 90, 15, 120, 20, "lt=<-", 5);
    parse_pts(&E[r], "10;10;110;10");                     /* abs (100,25) -> (200,25): A.right to B.left */
    EXPECT_TRUE(ABSX(r, 0) == 100 && ABSY(r, 0) == 25 && ABSX(r, 1) == 200);

    /* move A down: first endpoint follows, second stays */
    E[a].sel = true;
    glue_build();
    EXPECT_TRUE(nglue == 1 && glue[0].rel == r && glue[0].pt == 0 && glue[0].el == a);
    move_selected(0, 40); glue_update(); nglue = 0;
    px = ABSX(r, 0); py = ABSY(r, 0);
    EXPECT_TRUE(px == 100 && py == 65);
    EXPECT_TRUE(ABSX(r, 1) == 200 && ABSY(r, 1) == 25);

    /* resize A wider: the right side moves, the endpoint goes with it and keeps its height */
    glue_build();
    E[a].w = 200; glue_update(); nglue = 0;
    EXPECT_TRUE(ABSX(r, 0) == 200 && ABSY(r, 0) == 65);

    /* everything selected: relation moves once as a whole, nothing is glued */
    E[b].sel = true; E[r].sel = true;
    glue_build();
    EXPECT_TRUE(nglue == 0);
    move_selected(10, 10); glue_update(); nglue = 0;
    EXPECT_TRUE(ABSX(r, 0) == 210 && ABSY(r, 0) == 75 && ABSX(r, 1) == 210 && ABSY(r, 1) == 35);
}

/* a relation inside / on the border of a selected element */
APP_TEST(arrows, glue_with_both_ends_on_one_box)
{
    int c, r2;
    /* relation between two selected elements: both ends glued; interior endpoint is not */
    sel_clear();
    c = elem_add("UMLClass", 400, 400, 100, 50, "C", 1);
    r2 = elem_add("Relation", 440, 415, 20, 20, "lt=<-", 5);
    parse_pts(&E[r2], "10;10;10;10");                     /* both ends at (450,425): interior of C */
    E[c].sel = true;
    glue_build();
    EXPECT_TRUE(nglue == 0);
    E[r2].pts[1].y = 35;                                  /* second end now at (450,450): C's bottom border */
    glue_build();
    EXPECT_TRUE(nglue == 1 && glue[0].pt == 1);
    nglue = 0;
}

/* circles at points, a square in the middle, a click on the line adds a joint */
APP_TEST(arrows, joints_can_be_added_dragged_removed)
{
    int rl, k;
    RelHit h;
    Pt mid;
    float save_x = cam.x, save_y = cam.y, save_z = cam.zoom;
    clear_all(); nglue = 0; sel_clear();
    cam.x = 0; cam.y = 0; cam.zoom = 1;
    rl = elem_add("Relation", 90, 90, 220, 20, "lt=->", 5);
    parse_pts(&E[rl], "10;10;210;10");                           /* absolute (100,100) -> (300,100) */
    h = rel_hit(&E[rl], (Vector2){ 102, 103 }); EXPECT_TRUE(h.kind == RH_POINT && h.idx == 0);           /* start circle */
    h = rel_hit(&E[rl], (Vector2){ 298, 98 });  EXPECT_TRUE(h.kind == RH_POINT && h.idx == 1);           /* end circle */
    h = rel_hit(&E[rl], (Vector2){ 205, 96 });  EXPECT_TRUE(h.kind == RH_MID);                            /* middle square */
    h = rel_hit(&E[rl], (Vector2){ 150, 104 }); EXPECT_TRUE(h.kind == RH_LINE && h.idx == 0 && fabsf(h.at.x - 150) < 0.01f && fabsf(h.at.y - 100) < 0.01f);
    h = rel_hit(&E[rl], (Vector2){ 150, 130 }); EXPECT_TRUE(h.kind == RH_NONE);                           /* too far from the line */
    mid = rel_mid(&E[rl]); EXPECT_TRUE(mid.x == 200 && mid.y == 100);
    cam.zoom = 2; cam.x = 50; cam.y = 50;                                                           /* hit areas are in SCREEN pixels */
    h = rel_hit(&E[rl], (Vector2){ (100 - 50)*2 + 3, (100 - 50)*2 - 3 }); EXPECT_TRUE(h.kind == RH_POINT && h.idx == 0);
    h = rel_hit(&E[rl], (Vector2){ (150 - 50)*2, (100 - 50)*2 + 4 });      EXPECT_TRUE(h.kind == RH_LINE && fabsf(h.at.x - 150) < 0.01f && fabsf(h.at.y - 100) < 0.01f);
    cam.zoom = 1; cam.x = 0; cam.y = 0;

    /* clicking the line adds a joint at that spot; the rest of the arrow stays where it was */
    EXPECT_TRUE(rel_insert_point(&E[rl], 0, (Pt){ 150, 100 }) && E[rl].npts == 3);
    EXPECT_TRUE(rel_abs_pt(&E[rl], 0).x == 100 && rel_abs_pt(&E[rl], 0).y == 100 && rel_abs_pt(&E[rl], 1).x == 150 &&
          rel_abs_pt(&E[rl], 1).y == 100 && rel_abs_pt(&E[rl], 2).x == 300 && rel_abs_pt(&E[rl], 2).y == 100);
    h = rel_hit(&E[rl], (Vector2){ 151, 99 }); EXPECT_TRUE(h.kind == RH_POINT && h.idx == 1);              /* the new joint has its own circle */
    /* dragging the joint up gives the arrow an angle; the middle square moves to the longest segment */
    {
        Pt a[3];
        a[0] = rel_abs_pt(&E[rl], 0); a[1].x = 150; a[1].y = 60; a[2] = rel_abs_pt(&E[rl], 2);
        rel_set_abs(&E[rl], a, 3);
    }
    EXPECT_TRUE(rel_abs_pt(&E[rl], 1).x == 150 && rel_abs_pt(&E[rl], 1).y == 60);
    mid = rel_mid(&E[rl]); EXPECT_TRUE(mid.x == 225 && mid.y == 80);
    /* a joint can be removed; end points and the last two points cannot */
    EXPECT_TRUE(!rel_remove_point(&E[rl], 0) && !rel_remove_point(&E[rl], 2) && !rel_remove_point(&E[rl], 7));
    EXPECT_TRUE(rel_remove_point(&E[rl], 1) && E[rl].npts == 2);
    EXPECT_TRUE(rel_abs_pt(&E[rl], 0).x == 100 && rel_abs_pt(&E[rl], 1).x == 300 && rel_abs_pt(&E[rl], 1).y == 100);
    EXPECT_TRUE(!rel_remove_point(&E[rl], 1) && !rel_remove_point(&E[rl], 0));
    /* the number of points is bounded */
    for (k = 0; k < 200 && E[rl].npts < REL_MAX_PTS; k++) rel_insert_point(&E[rl], 0, (Pt){ 101 + (float)k*0.5f, 100 });
    EXPECT_TRUE(E[rl].npts == REL_MAX_PTS && !rel_insert_point(&E[rl], 0, (Pt){ 100.2f, 100 }));
    cam.x = save_x; cam.y = save_y; cam.zoom = save_z;
    clear_all();
}

/* left/top handles move the element origin: glued arrows still follow */
APP_TEST(arrows, glued_ends_follow_resize_from_any_handle)
{
    int ba, rr;
    Rectangle nr;
    clear_all(); nglue = 0; sel_clear();
    ba = elem_add("UMLClass", 100, 100, 100, 50, "A", 1);
    rr = elem_add("Relation", 40, 115, 70, 20, "lt=<-", 5);
    parse_pts(&E[rr], "10;10;60;10");                        /* abs (50,125) -> (100,125): ends on A's LEFT edge, mid height */
    E[ba].sel = true;
    glue_build();
    EXPECT_TRUE(nglue == 1 && glue[0].pt == 1 && glue[0].ax == 100 && glue[0].ay == 125);
    nr = resize_rect((Rectangle){ E[ba].x, E[ba].y, E[ba].w, E[ba].h }, -1, -1, (Vector2){ 70, 80 });   /* drag top-left corner */
    E[ba].x = nr.x; E[ba].y = nr.y; E[ba].w = nr.width; E[ba].h = nr.height;
    glue_update(); nglue = 0;
    EXPECT_TRUE(E[ba].x == 70 && E[ba].y == 80 && E[ba].w == 130 && E[ba].h == 70);
    EXPECT_TRUE(E[rr].x + E[rr].pts[1].x == 70 && E[rr].y + E[rr].pts[1].y == 125);                              /* follows the left edge to x=70, but STAYS at y=125: a stretched side leaves its ends where they are (UMLet) */
    EXPECT_TRUE(E[rr].x + E[rr].pts[0].x == 50 && E[rr].y + E[rr].pts[0].y == 125);                              /* free end did not move */
    clear_all();
}

/* m1 m2 r1 r2, their displacements and cbase */
APP_TEST(arrows, end_texts_are_parsed)
{
    int r;
    const char *t = "lt=->\nm1=1..*\nm2=0..1 \nr1=role\nr2=a\\nb\nm1pos=3,-2\nr2pos=-4,5\ncpos=7,8\ncbase=ru\nmiddle";
    clear_all(); nglue = 0; sel_clear();
    r = elem_add("Relation", 0, 0, 100, 10, t, (int)strlen(t)); parse_pts(&E[r], "0;0;100;0"); parse_style(&E[r]);
    EXPECT_TRUE(E[r].nln == 1 && !strncmp(E[r].text + E[r].ln[0].off, "middle", 6));                    /* only the middle text is a text line */
    EXPECT_TRUE(E[r].etx_len[0] == 4 && !strncmp(E[r].text + E[r].etx_off[0], "1..*", 4) && E[r].etx_len[1] == 5);
    EXPECT_TRUE(E[r].etx_len[2] == 4 && E[r].etx_len[3] == 4 && !strncmp(E[r].text + E[r].etx_off[3], "a\\nb", 4));
    EXPECT_TRUE(E[r].epx[0] == 3 && E[r].epy[0] == -2 && E[r].epx[3] == -4 && E[r].epy[3] == 5 && E[r].epx[4] == 7 && E[r].epy[4] == 8);
    EXPECT_TRUE(E[r].cbase == (4 | 1));
}

/* UMLet's formulas for the four directions */
APP_TEST(arrows, end_texts_are_placed_like_umlec)
{
    int r; float tx, ty; const float H = TEXT_HMAX, S = TEXT_HSP;
    r = elem_add("Relation", 0, 0, 100, 10, "lt=->", 5); parse_pts(&E[r], "0;0;100;0"); parse_style(&E[r]);
    /* horizontal arrow going right, (0,0) -> (100,0): m1 sits 4 right of the point 15 along, below the line; r1 above it */
    {   const char *t2 = "lt=->\nm1=1..*\nm2=0..1\nr1=role\nr2=x"; text_set(&E[r], t2, (int)strlen(t2)); parse_style(&E[r]); }    /* no displacements below */
    EXPECT_TRUE(end_text_pos(&E[r], 0, 0, 1, 30, &tx, &ty) && fabsf(tx - 19) < 0.01f && fabsf(ty - (H + 1)) < 0.01f);
    EXPECT_TRUE(end_text_pos(&E[r], 2, 0, 1, 30, &tx, &ty) && fabsf(tx - 19) < 0.01f && fabsf(ty - (H + 1 - H - 5)) < 0.01f);
    /* the arrow end: right-aligned 5 before the point 15 from the end (x = 85 - w - 5), below for messages, above for roles */
    EXPECT_TRUE(end_text_pos(&E[r], 1, 0, 1, 30, &tx, &ty) && fabsf(tx - (85 - 30 - 5)) < 0.01f && fabsf(ty - (H + 1)) < 0.01f);
    EXPECT_TRUE(end_text_pos(&E[r], 3, 1, 2, 30, &tx, &ty) && fabsf(ty - (H + H + 1 - 2*H - 5)) < 0.01f);   /* second of two role lines */
    /* vertical arrow going down, (0,0) -> (0,100): the start faces up, text to the right and below the point 15 along */
    parse_pts(&E[r], "0;0;0;100"); parse_style(&E[r]);
    EXPECT_TRUE(end_text_pos(&E[r], 0, 0, 1, 30, &tx, &ty) && fabsf(tx - 4) < 0.01f && fabsf(ty - (15 + H + 1)) < 0.01f);
    EXPECT_TRUE(end_text_pos(&E[r], 2, 0, 1, 30, &tx, &ty) && fabsf(ty - (15 + H + 1 + S)) < 0.01f);           /* roles one line further in */
    EXPECT_TRUE(end_text_pos(&E[r], 1, 0, 1, 30, &tx, &ty) && fabsf(tx - 4) < 0.01f && fabsf(ty - (85 + H - H - 1)) < 0.01f);   /* the end: block above the point */
    EXPECT_TRUE(end_text_pos(&E[r], 3, 0, 1, 30, &tx, &ty) && fabsf(ty - (85 + H - H - 1 - S)) < 0.01f);
    /* arrow going up, (0,100) -> (0,0): start faces down */
    parse_pts(&E[r], "0;100;0;0"); parse_style(&E[r]);
    EXPECT_TRUE(end_text_pos(&E[r], 0, 0, 1, 30, &tx, &ty) && fabsf(ty - (100 - 15 + H - H - 1)) < 0.01f);
    /* leftwards arrow, (100,0) -> (0,0): start faces right: text right-aligned before the point */
    parse_pts(&E[r], "100;0;0;0"); parse_style(&E[r]);
    EXPECT_TRUE(end_text_pos(&E[r], 0, 0, 1, 30, &tx, &ty) && fabsf(tx - (85 - 30 - 5)) < 0.01f);
    clear_all(); cam.zoom = 1; cam.x = cam.y = 0;
}

/* UMLet's line styles: "-" solid, "." dashed, ".." dotted - between any arrow heads, and for the border of a box */
APP_TEST(arrows, line_styles_solid_dashed_dotted)
{
    static const struct { const char *text; int style, ltok, rtok; } CASE[] = {
        { "lt=-", 0, 0, 0 }, { "lt=.", 1, 0, 0 }, { "lt=..", 2, 0, 0 }, { "lt=<-", 0, 1, 0 }, { "lt=<.", 1, 1, 0 }, { "lt=<..", 2, 1, 0 },
        { "lt=..>", 2, 0, 1 }, { "lt=<<..", 2, 2, 0 }, { "lt=<<.>>", 1, 2, 2 } };
    int i;
    for (i = 0; i < (int)(sizeof CASE/sizeof CASE[0]); i++) {
        int r = elem_add("Relation", 0, 0, 100, 10, CASE[i].text, -1);
        parse_style(&E[r]);
        EXPECT_EQ((int)E[r].dashed, CASE[i].style);
        EXPECT_EQ(E[r].ltok, CASE[i].ltok);
        EXPECT_EQ(E[r].rtok, CASE[i].rtok);
    }
    i = elem_add("UMLClass", 0, 0, 100, 50, "lt=..", -1); parse_style(&E[i]); EXPECT_EQ((int)E[i].dashed, 2);
    i = elem_add("UMLClass", 0, 0, 100, 50, "lt=.", -1);  parse_style(&E[i]); EXPECT_EQ((int)E[i].dashed, 1);
    i = elem_add("UMLClass", 0, 0, 100, 50, "A", -1);     parse_style(&E[i]); EXPECT_EQ((int)E[i].dashed, 0);
}

/* UMLet (Stickables.java): stretching a box leaves the arrow ends on its sides where they are; only a side that MOVES takes its ends along */
static int gl_box_and_arrow(const char *pts)
{
    int a, r;
    clear_all(); nglue = 0; sel_clear();
    a = elem_add("UMLClass", 0, 0, 100, 50, "A", 1);
    r = elem_add("Relation", 0, 0, 300, 100, "lt=->", 5);
    parse_pts(&E[r], pts);
    E[a].sel = true;
    glue_build();
    return a;
}
APP_TEST(arrows, stretching_the_bottom_leaves_an_end_in_the_middle_of_the_right_side_where_it_is)
{
    int a = gl_box_and_arrow("100;20;250;20"), r = nE - 1;                    /* the first end is on the right side, 20 below the top */
    EXPECT_TRUE(nglue == 1);
    E[a].h = 80; glue_update(); nglue = 0;                                    /* the bottom goes down by 30: the right side gets longer */
    EXPECT_TRUE(ABSX(r, 0) == 100 && ABSY(r, 0) == 20);                      /* the end did not move (proportional would have given 32) */
}
APP_TEST(arrows, stretching_the_right_side_takes_the_ends_on_it_along_and_keeps_their_height)
{
    int a = gl_box_and_arrow("100;30;250;30"), r = nE - 1;
    E[a].w = 140; glue_update(); nglue = 0;
    EXPECT_TRUE(ABSX(r, 0) == 140 && ABSY(r, 0) == 30);
}
APP_TEST(arrows, an_end_that_is_left_off_a_shorter_side_goes_to_its_corner)
{
    int a = gl_box_and_arrow("100;40;250;40"), r = nE - 1;                    /* 10 above the bottom corner */
    E[a].h = 30; glue_update(); nglue = 0;                                    /* the bottom comes up by 20: (100, 40) is below the box now */
    EXPECT_TRUE(ABSX(r, 0) == 100 && ABSY(r, 0) == 30);                      /* the nearest end of the shortened right side */
}
APP_TEST(arrows, moving_a_box_moves_its_ends_by_the_same_amount)
{
    int a = gl_box_and_arrow("100;20;250;20"), r = nE - 1;
    E[a].x += 30; E[a].y += 40; glue_update(); nglue = 0;
    EXPECT_TRUE(ABSX(r, 0) == 130 && ABSY(r, 0) == 60 && ABSX(r, 1) == 250 && ABSY(r, 1) == 20);
}
