/* test_view.inc -- included by tests.c (one translation unit with the application); not compiled on its own */

/* range = diagram + slack joined with the view; the thumb follows the view */
APP_TEST(view, scroll_bar_range_and_thumb)
{
    SbAxis ha, va; float ts, tlen, tl = 1280.0f - PANEL_W - SB_W;
    clear_all(); nglue = 0; sel_clear();
    elem_add("UMLClass", 0, 0, 2000, 1000, "Big", 3);
    cam.zoom = 1; cam.x = -100; cam.y = -(float)TB_H - 100;                                   /* view starts at the slack edge */
    sb_axes(1280, 800, &ha, &va);
    EXPECT_TRUE(fabsf(ha.r0 - (-100)) < 0.01f && fabsf(ha.rlen - 2200) < 0.01f && fabsf(ha.vlen - tl) < 0.01f);
    sb_thumb(&ha, tl, &ts, &tlen);
    EXPECT_TRUE(ts == 0 && fabsf(tlen - tl*tl/2200.0f) < 0.5f);                                       /* at the start; size = visible share */
    cam.x = ha.r0 + ha.rlen - ha.vlen;                                                          /* scrolled to the far end */
    sb_axes(1280, 800, &ha, &va); sb_thumb(&ha, tl, &ts, &tlen);
    EXPECT_TRUE(fabsf(ts + tlen - tl) < 0.5f);
    cam.x = 50000;                                                                              /* panned far away: the range grows, a thumb remains */
    sb_axes(1280, 800, &ha, &va); sb_thumb(&ha, tl, &ts, &tlen);
    EXPECT_TRUE(ha.r0 <= -100 && ha.r0 + ha.rlen >= 50000 + ha.vlen - 0.01f && tlen >= SB_MIN_THUMB && fabsf(ts + tlen - tl) < 0.5f);
    cam.zoom = 0.1f; cam.x = -500; cam.y = -500;                                                /* diagram smaller than the view: nothing to scroll */
    sb_axes(1280, 800, &ha, &va); sb_thumb(&ha, tl, &ts, &tlen);
    EXPECT_TRUE(ha.rlen >= ha.vlen && tlen <= tl + 0.01f && tlen >= SB_MIN_THUMB);
    clear_all(); cam.zoom = 1; cam.x = cam.y = 0;
}

/* --line-width: wider lines on screen, thick borders grow with them; an export is not affected */
APP_TEST(view, screen_line_width_scales_thick_borders_too)
{
    EXPECT_TRUE(screen_line == 2.0f && line_mul == 2.0f);          /* the default */
    screen_line = 1.0f; use_screen_lines();
    EXPECT_TRUE(line_mul == 1.0f && border_px(3, 1) == 2.0f);
    screen_line = 2.0f; use_screen_lines();
    EXPECT_TRUE(line_mul == 2.0f && border_px(3, 1) == 4.0f);
    EXPECT_TRUE(border_px(2, 1) >= line_mul);             /* lw=2 is never thinner than a normal line */
}

/* smooth curves: enough pieces to look round, and not many more (they set the drawing speed of ellipses) */
APP_TEST(view, curves_use_just_enough_pieces)
{
    float r;
    for (r = 2.0f; r <= 3000.0f; r *= 1.5f) {
        int n = curve_steps(r);
        EXPECT_TRUE(n >= 12 && n <= AA_MAXPTS);
        if (n < AA_MAXPTS) EXPECT_TRUE(r*(1.0f - cosf(PI_F/(float)n)) <= 0.16f);       /* distance of a chord from the arc */
    }
    EXPECT_TRUE(curve_steps(75) < 75);
}
