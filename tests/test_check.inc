/* test_check.inc -- included by tests.c (one translation unit with the application); not compiled on its own */

/* two boxes A (0,0,100,50) and B (200,0,100,50) and an arrow whose first end is at (ax, ay) and last end at (bx, by) */
static int ck_arrow(float ax, float ay, float bx, float by)
{
    char pts[80];
    int r;
    elem_add("UMLClass", 0, 0, 100, 50, "A", 1);
    elem_add("UMLClass", 200, 0, 100, 50, "B", 1);
    r = elem_add("Relation", 0, 0, 300, 100, "lt=->", 5);
    snprintf(pts, sizeof pts, "%g;%g;%g;%g", ax, ay, bx, by);
    parse_pts(&E[r], pts);
    return r;
}
static int ck_count(CkKind k, CkIssue *a, int n) { int i, c = 0; for (i = 0; i < n; i++) c += a[i].kind == k; return c; }

APP_TEST(check, ends_exactly_on_the_borders_are_fine)
{
    CkIssue *a = NULL;
    int n;
    ck_arrow(100, 25, 200, 25);
    n = check_document(&a);
    EXPECT_EQ(n, 0);
    free(a);
}

APP_TEST(check, an_end_that_floats_next_to_a_box_is_reported_with_its_distance)
{
    CkIssue *a = NULL;
    int r = ck_arrow(104, 25, 200, 25), n = check_document(&a);
    ASSERT_EQ(n, 1);
    EXPECT_TRUE(a[0].kind == CK_OFF_BORDER && a[0].rel == r && a[0].end == 0 && a[0].el == 0);
    EXPECT_TRUE(fabsf(a[0].dist - 4) < 0.01f);
    free(a);
}

APP_TEST(check, an_end_inside_a_box_is_off_the_border_too)
{
    CkIssue *a = NULL;
    int n;
    ck_arrow(100, 25, 195, 25);             /* the last end is 5 px inside B */
    n = check_document(&a);
    ASSERT_EQ(n, 1);
    EXPECT_TRUE(a[0].kind == CK_OFF_BORDER && a[0].end == 1 && a[0].el == 1 && fabsf(a[0].dist - 5) < 0.01f);
    free(a);
}

APP_TEST(check, nine_pixels_is_too_far_for_UMLet_to_stick_eight_is_not)
{
    CkIssue *a = NULL;
    int n;
    ck_arrow(108, 25, 200, 25);             /* 8 px away: UMLet sticks it (less than 9) */
    n = check_document(&a);
    EXPECT_TRUE(n == 1 && a[0].kind == CK_OFF_BORDER);
    free(a); a = NULL;
    reset_world();
    ck_arrow(109, 25, 200, 25);             /* 9 px away: it does not stick */
    n = check_document(&a);
    EXPECT_TRUE(n == 1 && a[0].kind == CK_NOT_STUCK && fabsf(a[0].dist - 9) < 0.01f);
    free(a);
}

APP_TEST(check, an_end_far_from_everything_is_a_free_end_and_not_reported)
{
    CkIssue *a = NULL;
    int n;
    ck_arrow(100, 25, 250, 200);
    n = check_document(&a);
    EXPECT_EQ(n, 0);
    free(a);
}

APP_TEST(check, UMLet_cuts_the_points_of_an_arrow_to_whole_numbers)
{
    CkIssue *a = NULL;
    int n;
    ck_arrow(100.9f, 25.9f, 200.9f, 25.9f);        /* UMLet reads 100;25 and 200;25: on the borders */
    n = check_document(&a);
    EXPECT_EQ(n, 0);
    free(a);
}

APP_TEST(check, a_use_case_has_an_octagon_as_its_border)
{
    CkIssue *a = NULL;
    int n;
    elem_add("UMLUseCase", 0, 0, 100, 40, "uc", 2);
    {   int r = elem_add("Relation", 0, 0, 200, 100, "lt=->", 5);
        parse_pts(&E[r], "50;0;150;50");           /* first end: the middle of the top edge; last end: nowhere */
    }
    n = check_document(&a);
    EXPECT_EQ(n, 0);
    EXPECT_TRUE(fabsf(stick_dist(&E[0], 100, 10)) < 0.01f);         /* the corner between top-right slant: (3w/4=75,0) .. (100,10) */
    EXPECT_TRUE(stick_dist(&E[0], 100, 0) > 5.0f);                  /* the corner of the bounding box is NOT on the octagon */
    free(a);
}

APP_TEST(check, an_end_stuck_to_two_boxes_is_ambiguous)
{
    CkIssue *a = NULL;
    int n;
    elem_add("UMLClass", 0, 0, 100, 50, "A", 1);
    elem_add("UMLClass", 104, 0, 100, 50, "B", 1);          /* only 4 px between the boxes */
    {   int r = elem_add("Relation", 0, 0, 300, 100, "lt=->", 5);
        parse_pts(&E[r], "100;25;250;25");
    }
    n = check_document(&a);
    EXPECT_TRUE(ck_count(CK_AMBIGUOUS, a, n) == 1);
    free(a);
}

APP_TEST(check, elements_off_the_grid_are_reported)
{
    CkIssue *a = NULL;
    int n;
    elem_add("UMLClass", 0, 0, 100, 50, "on the grid", 11);
    elem_add("UMLClass", 203, 0, 100, 50, "off the grid", 12);
    n = check_document(&a);
    ASSERT_EQ(n, 1);
    EXPECT_TRUE(a[0].kind == CK_OFF_GRID && a[0].el == 1);
    free(a);
}

APP_TEST(check, a_description_names_the_arrow_and_the_box)
{
    CkIssue *a = NULL;
    char line[300];
    int n;
    ck_arrow(104, 25, 200, 25);
    n = check_document(&a);
    ASSERT_EQ(n, 1);
    check_describe(&a[0], line, sizeof line);
    EXPECT_TRUE(strstr(line, "#3 first end") && strstr(line, "4.0 px") && strstr(line, "#1 UMLClass \"A\""));
    free(a);
}

APP_TEST(check, the_command_line_check_gives_an_exit_status)
{
    char *file = "umlec_check_tmp.uxf", *none = "umlec_check_missing.uxf";
    int status;
    ck_arrow(100, 25, 200, 25);
    ASSERT_TRUE(save_uxf(file));
    status = check_files(1, &file);
    EXPECT_EQ(status, 0);
    reset_world();
    ck_arrow(104, 25, 200, 25);
    ASSERT_TRUE(save_uxf(file));
    status = check_files(1, &file);
    EXPECT_EQ(status, 1);
    status = check_files(1, &none);
    EXPECT_EQ(status, 2);
    remove(file);
}

APP_TEST(check, an_almost_horizontal_segment_is_reported_with_how_far_it_is_off)
{
    CkIssue *a = NULL;
    int r = elem_add("Relation", 0, 0, 400, 100, "lt=->", 5), n;
    parse_pts(&E[r], "10;20;300;24");
    n = check_document(&a);
    EXPECT_EQ(n, 1);
    EXPECT_TRUE(a[0].kind == CK_NOT_STRAIGHT && a[0].rel == r && a[0].end == 0 && a[0].dist == 4.0f);
    free(a);
}

APP_TEST(check, a_slanted_segment_of_10_or_more_or_a_short_one_is_left_alone)
{
    CkIssue *a = NULL;
    int r = elem_add("Relation", 0, 0, 400, 100, "lt=->", 5);
    parse_pts(&E[r], "10;20;300;30");                          /* 10 px: a slant someone drew */
    EXPECT_EQ(check_document(&a), 0); free(a); a = NULL;
    parse_pts(&E[r], "10;20;25;24");                           /* only 15 long: too short to say */
    EXPECT_EQ(check_document(&a), 0); free(a);
}

APP_TEST(check, a_point_between_the_ends_must_be_on_the_grid)
{
    CkIssue *a = NULL;
    int r = elem_add("Relation", 0, 0, 400, 200, "lt=->", 5), n;
    parse_pts(&E[r], "10;20;153;60;300;100");                  /* the middle point (153, 60) */
    n = check_document(&a);
    EXPECT_EQ(n, 1);
    EXPECT_TRUE(a[0].kind == CK_POINT_OFF_GRID && a[0].rel == r && a[0].end == 1);
    free(a);
}
