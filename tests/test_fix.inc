/* test_fix.inc -- included by tests.c (one translation unit with the application); not compiled on its own */

static int fx_count(void) { CkIssue *a = NULL; int n = check_document(&a); free(a); return n; }
#define FIXED(var) (fix_document(&(var)))

APP_TEST(fix, a_gap_is_closed_and_the_arrow_stays_horizontal)
{
    FixChange *c = NULL;
    int r = ck_arrow(104, 25, 200, 25), n = fix_document(&c);
    EXPECT_EQ(n, 1);
    EXPECT_TRUE(ABSX(r, 0) == 100 && ABSY(r, 0) == 25 && ABSX(r, 1) == 200 && ABSY(r, 1) == 25);
    EXPECT_EQ(fx_count(), 0);
    free(c);
}

APP_TEST(fix, an_overlap_is_pulled_out_to_the_border)
{
    FixChange *c = NULL;
    int r = ck_arrow(100, 25, 195, 25), n = fix_document(&c);
    EXPECT_EQ(n, 1);
    EXPECT_TRUE(ABSX(r, 1) == 200 && ABSY(r, 1) == 25);
    EXPECT_EQ(fx_count(), 0);
    free(c);
}

APP_TEST(fix, a_vertical_arrow_stays_vertical)
{
    FixChange *c = NULL;
    int r;
    elem_add("UMLClass", 0, 0, 100, 50, "A", 1);
    r = elem_add("Relation", 0, 0, 100, 100, "lt=->", 5);
    parse_pts(&E[r], "50;57;50;120");               /* the first end is 7 px below A: the border is at y=50 */
    fix_document(&c);
    EXPECT_TRUE(ABSX(r, 0) == 50 && ABSY(r, 0) == 50 && ABSX(r, 1) == 50 && ABSY(r, 1) == 120);
    EXPECT_EQ(fx_count(), 0);
    free(c);
}

APP_TEST(fix, a_slanted_arrow_keeps_its_direction)
{
    FixChange *c = NULL;
    int r;
    elem_add("UMLClass", 100, 0, 100, 50, "A", 1);
    r = elem_add("Relation", 0, 0, 300, 300, "lt=->", 5);
    parse_pts(&E[r], "110;60;60;110");              /* from below A, going down-left: the first end is 10 px under the bottom border */
    fix_document(&c);
    EXPECT_TRUE(fabsf(stick_dist(&E[0], ABSX(r, 0), ABSY(r, 0))) <= ON_BORDER);
    EXPECT_TRUE(ABSX(r, 1) == 60 && ABSY(r, 1) == 110);                 /* the other end is nowhere near: untouched */
    EXPECT_EQ(fx_count(), 0);
    free(c);
}

APP_TEST(fix, the_end_slides_along_its_last_segment_and_the_arrow_keeps_its_direction)
{
    FixChange *c = NULL;
    int r;
    elem_add("UMLClass", 0, 0, 100, 50, "A", 1);
    r = elem_add("Relation", 0, 0, 200, 200, "lt=->", 5);
    parse_pts(&E[r], "90;60;60;100");               /* going up-right from (60,100) through (90,60): it meets the bottom border at x=97.5 */
    fix_document(&c);
    EXPECT_TRUE(ABSX(r, 0) == 98 && ABSY(r, 0) == 50);        /* not (90,50), the nearest point of the border */
    EXPECT_EQ(fx_count(), 0);
    free(c);
}

APP_TEST(fix, the_position_and_the_size_are_rounded_not_the_two_edges)
{
    FixChange *c = NULL;
    int r;
    elem_add("UMLClass", 204, 0, 144, 50, "B", 1);             /* meant: x=200 w=140; the right edge is at 348 (the edges would give 200..350 = 150) */
    r = elem_add("Relation", 0, 0, 400, 100, "lt=->", 5);
    parse_pts(&E[r], "348;25;400;25");                         /* the first end is on the right border */
    fix_document(&c);
    EXPECT_TRUE(E[0].x == 200 && E[0].w == 140);
    EXPECT_TRUE(ABSX(r, 0) == 340 && ABSY(r, 0) == 25);        /* the end follows the border to x=340 */
    EXPECT_EQ(fx_count(), 0);
    free(c);
}

APP_TEST(fix, a_size_halfway_between_two_grid_lines_does_not_grow_the_box_by_the_position)
{
    FixChange *c = NULL;
    elem_add("UMLClass", 59, 201, 141, 64, "A", 1);            /* the edges 200 and 265 would give a height of 70 */
    fix_document(&c);
    EXPECT_TRUE(E[0].x == 60 && E[0].y == 200 && E[0].w == 140 && E[0].h == 60);
    free(c);
}

APP_TEST(fix, elements_go_onto_the_grid_and_the_ends_at_their_borders_follow)
{
    FixChange *c = NULL;
    int r;
    elem_add("UMLClass", 0, 0, 100, 50, "A", 1);
    elem_add("UMLClass", 203, 0, 100, 50, "B", 1);              /* off the grid: 203..303 */
    r = elem_add("Relation", 0, 0, 300, 100, "lt=->", 5);
    parse_pts(&E[r], "100;25;203;25");                          /* the last end sits on B's left border */
    fix_document(&c);
    EXPECT_TRUE(E[1].x == 200 && E[1].w == 100);
    EXPECT_TRUE(ABSX(r, 1) == 200 && ABSY(r, 1) == 25);
    EXPECT_EQ(fx_count(), 0);
    free(c);
}

APP_TEST(fix, a_use_case_end_lands_on_the_octagon)
{
    FixChange *c = NULL;
    int r;
    elem_add("UMLUseCase", 100, 100, 100, 40, "uc", 2);
    r = elem_add("Relation", 0, 0, 300, 300, "lt=->", 5);
    parse_pts(&E[r], "145;90;145;60");                          /* 10 px above the top edge, going up */
    fix_document(&c);
    EXPECT_TRUE(ABSX(r, 0) == 145 && ABSY(r, 0) == 100);
    EXPECT_EQ(fx_count(), 0);
    free(c);
}

APP_TEST(fix, far_ends_and_the_text_of_elements_are_left_alone)
{
    FixChange *c = NULL;
    char before[64];
    int r = ck_arrow(100, 25, 250, 200), n;
    snprintf(before, sizeof before, "%s", E[r].text);
    E[0].text[0] = 'A';                                          /* text is not touched even if it looks like a script */
    text_set(&E[0], "customelement=\ndrawLine(0,0,5,5)", 32);
    n = fix_document(&c);
    EXPECT_EQ(n, 0);
    EXPECT_STREQ(E[0].text, "customelement=\ndrawLine(0,0,5,5)");
    EXPECT_STREQ(E[r].text, before);
    EXPECT_TRUE(ABSX(r, 1) == 250 && ABSY(r, 1) == 200);
    free(c);
}

APP_TEST(fix, a_second_fix_changes_nothing)
{
    FixChange *c = NULL;
    int n;
    ck_arrow(104, 25, 195, 25);
    elem_add("UMLClass", 3, 500, 100, 50, "off", 3);
    n = fix_document(&c); free(c); c = NULL;
    EXPECT_TRUE(n >= 3);
    n = fix_document(&c);
    EXPECT_EQ(n, 0);
    free(c);
}

APP_TEST(fix, the_command_line_fix_writes_the_file_or_a_copy_and_gives_an_exit_status)
{
    char *file = "umlec_fix_tmp.uxf", *copy = "umlec_fix_copy.uxf";
    int status;
    ck_arrow(104, 25, 200, 25);
    ASSERT_TRUE(save_uxf(file));
    reset_world();
    status = fix_file(file, copy);                 /* a copy: the original stays */
    EXPECT_EQ(status, 0);
    status = check_files(1, &file);
    EXPECT_EQ(status, 1);                          /* the original is still wrong */
    status = check_files(1, &copy);
    EXPECT_EQ(status, 0);                          /* the copy is right */
    status = fix_file(file, NULL);                 /* in place */
    EXPECT_EQ(status, 0);
    status = check_files(1, &file);
    EXPECT_EQ(status, 0);
    status = fix_file("umlec_fix_missing.uxf", NULL);
    EXPECT_EQ(status, 2);
    remove(file); remove(copy);
}

APP_TEST(fix, an_almost_horizontal_arrow_is_made_horizontal_on_a_grid_line)
{
    FixChange *c = NULL;
    int r = elem_add("Relation", 0, 0, 400, 100, "lt=->", 5);
    parse_pts(&E[r], "10;16;300;20");                          /* the arrow of State_Machine_Target: 4 px off */
    fix_document(&c);
    EXPECT_TRUE(ABSY(r, 0) == 20 && ABSY(r, 1) == 20 && ABSX(r, 0) == 10 && ABSX(r, 1) == 300);
    EXPECT_EQ(fx_count(), 0);
    free(c);
}

APP_TEST(fix, a_middle_point_goes_onto_the_grid_and_the_slant_beside_it_goes_too)
{
    FixChange *c = NULL;
    int r = elem_add("Relation", 0, 0, 400, 300, "lt=->", 5), n;
    parse_pts(&E[r], "10;20;153;22;151;200");                  /* the middle point is 3 and 2 px off; its segments are 3 px off horizontal / 2 px off vertical */
    n = fix_document(&c);
    EXPECT_TRUE(ABSX(r, 1) == 150 && ABSY(r, 1) == 20);
    EXPECT_TRUE(ABSX(r, 2) == 150 && ABSY(r, 2) == 200);       /* the last point follows its vertical segment */
    EXPECT_TRUE(n >= 2);
    EXPECT_EQ(fx_count(), 0);
    free(c);
}

APP_TEST(fix, a_real_slant_of_ten_or_more_is_not_touched)
{
    FixChange *c = NULL;
    int r = elem_add("Relation", 0, 0, 400, 100, "lt=->", 5);
    parse_pts(&E[r], "10;20;300;60");
    EXPECT_EQ(fix_document(&c), 0);
    EXPECT_TRUE(ABSY(r, 0) == 20 && ABSY(r, 1) == 60);
    free(c);
}

APP_TEST(fix, an_end_that_is_straightened_is_still_put_on_its_border)
{
    FixChange *c = NULL;
    int r;
    elem_add("UMLClass", 0, 0, 100, 60, "A", 1);              /* the right border is x=100 */
    r = elem_add("Relation", 0, 0, 400, 100, "lt=->", 5);
    parse_pts(&E[r], "100;26;300;30");                         /* on the border, but 4 px off horizontal */
    fix_document(&c);
    EXPECT_TRUE(ABSX(r, 0) == 100 && ABSY(r, 0) == 30 && ABSY(r, 1) == 30);
    EXPECT_EQ(fx_count(), 0);
    free(c);
}
