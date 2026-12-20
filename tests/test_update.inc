/* test_update.inc -- included by tests.c (one translation unit with the application); not compiled on its own */

APP_TEST(update, version_order)
{
    EXPECT_TRUE(version_cmp("0.1.0", "0.1.0") == 0);
    EXPECT_TRUE(version_cmp("v0.1.0", "0.1.0") == 0);                 /* a leading v is ignored */
    EXPECT_TRUE(version_cmp("0.1.0", "0.1.1") < 0);
    EXPECT_TRUE(version_cmp("0.2.0", "0.1.9") > 0);
    EXPECT_TRUE(version_cmp("0.10.0", "0.9.0") > 0);                  /* numbers, not text: 10 is more than 9 */
    EXPECT_TRUE(version_cmp("1.0", "0.9.9") > 0);
    EXPECT_TRUE(version_cmp("1.0", "1.0.0") == 0);                    /* a missing number is 0 */
    EXPECT_TRUE(version_cmp("1.2.3-rc1", "1.2.3") == 0);              /* a suffix is ignored */
    EXPECT_TRUE(version_cmp("v2", "1.99.99") > 0);
}

APP_TEST(update, tag_from_github_answer)
{
    char t[48];
    EXPECT_TRUE(json_tag("{\"url\":\"x\",\"tag_name\":\"v1.2.3\",\"name\":\"n\"}", t, sizeof t) && !strcmp(t, "v1.2.3"));
    EXPECT_TRUE(json_tag("{\"tag_name\" : \"0.5\"}", t, sizeof t) && !strcmp(t, "0.5"));          /* blanks around the colon */
    EXPECT_TRUE(!json_tag("{\"message\":\"Not Found\"}", t, sizeof t));
    EXPECT_TRUE(!json_tag("{\"tag_name\":\"\"}", t, sizeof t));
    EXPECT_TRUE(!json_tag("{\"tag_name\":\"unterminated", t, sizeof t));
}

APP_TEST(update, answer_becomes_state)
{
    char latest[48], why[120];
    UpdState s;
    s = upd_classify("{\"tag_name\":\"v" UMLEC_VERSION "\"}\n200", latest, sizeof latest, why, sizeof why);
    EXPECT_TRUE(s == UPD_CURRENT && !strcmp(latest, "v" UMLEC_VERSION));                                    /* the same version: green */
    s = upd_classify("{\"tag_name\":\"v0.0.1\"}\n200", latest, sizeof latest, why, sizeof why);
    EXPECT_TRUE(s == UPD_AVAILABLE && !strcmp(latest, "v0.0.1"));                                  /* an older release that GitHub marks as latest is offered too (downgrade) */
    s = upd_classify("{\"tag_name\":\"v9.0.0\"}\n200", latest, sizeof latest, why, sizeof why);
    EXPECT_TRUE(s == UPD_AVAILABLE && !strcmp(latest, "v9.0.0"));                                  /* newer: red */
    s = upd_classify("{\"message\":\"Not Found\"}\n404", latest, sizeof latest, why, sizeof why);
    EXPECT_TRUE(s == UPD_NO_RELEASE);                                                              /* nothing published yet */
    s = upd_classify("{}\n403", latest, sizeof latest, why, sizeof why);
    EXPECT_TRUE(s == UPD_OFFLINE && strstr(why, "refused"));
    s = upd_classify("curl: (6) Could not resolve host: api.github.com\n000", latest, sizeof latest, why, sizeof why);
    EXPECT_TRUE(s == UPD_OFFLINE && strstr(why, "no connection"));                                   /* not connected: plain words */
    s = upd_classify("sh: 1: curl: not found", latest, sizeof latest, why, sizeof why);
    EXPECT_TRUE(s == UPD_OFFLINE && strstr(why, "curl is not installed"));
    s = upd_classify("curl: (28) Operation timed out after 10001 milliseconds\n000", latest, sizeof latest, why, sizeof why);
    EXPECT_TRUE(s == UPD_OFFLINE && strstr(why, "did not answer"));
    s = upd_classify("{\"x\":1}\n200", latest, sizeof latest, why, sizeof why);
    EXPECT_TRUE(s == UPD_OFFLINE);                                                                 /* 200 without a tag */
}
