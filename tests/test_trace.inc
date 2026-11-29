/* test_trace.inc -- included by tests.c (one translation unit with the application); not compiled on its own */

static void trace_read(char *buf, size_t cap)
{
    size_t n;
    rewind(trace_f);
    n = fread(buf, 1, cap - 1, trace_f);
    buf[n] = 0;
    fseek(trace_f, 0, SEEK_END);
}

/* values stay on one line, quotes and backslashes are escaped, long text is cut */
APP_TEST(trace, values_are_quoted_one_line_strings)
{
    char longtext[400];
    EXPECT_STREQ(tq("plain"), "\"plain\"");
    EXPECT_STREQ(tq("a\nb\tc"), "\"a\\nb\\tc\"");
    EXPECT_STREQ(tq("say \"hi\" \\o/"), "\"say \\\"hi\\\" \\\\o/\"");
    EXPECT_STREQ(tq(NULL), "\"\"");
    memset(longtext, 'x', 399); longtext[399] = 0;
    EXPECT_TRUE(strlen(tq(longtext)) < 160 && strstr(tq(longtext), "...\""));
    {   const char *a = tq("one"), *b = tq("two"); EXPECT_STREQ(a, "\"one\""); EXPECT_STREQ(b, "\"two\""); }   /* several in one call */
}

/* off by default; when on, actions are reported in order */
APP_TEST(trace, actions_are_reported)
{
    static char log[8000];
    const char *p1, *p2, *p3;
    EXPECT_TRUE(trace_f == NULL);
    TRACE("never", "x=%d", 1);                                  /* nothing happens while off */
    trace_f = tmpfile();
    ASSERT_TRUE(trace_f != NULL);
    elem_add("UMLClass", 0, 0, 100, 50, "A", 1); undo_reset();
    E[0].sel = true;
    layer_shift(1); undo_commit(UC_ACTION, 1);
    do_undo(2);
    tab_add_empty(); tab_remove_current();
    trace_read(log, sizeof log);
    fclose(trace_f); trace_f = NULL;
    EXPECT_TRUE(!strstr(log, "never"));
    p1 = strstr(log, "layer.change     element=UMLClass from=0 to=1");
    p2 = strstr(log, "undo.undo");
    p3 = strstr(log, "tab.close        index=1 modified=0");
    EXPECT_TRUE(p1 && p2 && p3 && p1 < p2 && p2 < p3);
    EXPECT_TRUE(strstr(log, "tab.new          index=1 tabs=2") != NULL);
}
