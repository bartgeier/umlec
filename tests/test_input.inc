/* test_input.inc -- included by tests.c (one translation unit with the application); not compiled on its own */

/* dead-key accent table of the X11 text input patch (tools/x11_keychar.inc) */
#if defined(__linux__)
APP_TEST(input, dead_keys_compose_accents)
{
    extern unsigned amalgam_compose_test(unsigned dead, unsigned base);
    EXPECT_TRUE(amalgam_compose_test(0xfe52, 'a') == 0xE2 && amalgam_compose_test(0xfe52, 'E') == 0xCA);   /* ^ a -> a-circumflex, ^ E */
    EXPECT_TRUE(amalgam_compose_test(0xfe57, 'u') == 0xFC && amalgam_compose_test(0xfe57, 'a') == 0xE4 &&
          amalgam_compose_test(0xfe57, 'O') == 0xD6);                                                    /* diaeresis: u-uml, a-uml, O-uml */
    EXPECT_TRUE(amalgam_compose_test(0xfe51, 'e') == 0xE9 && amalgam_compose_test(0xfe50, 'e') == 0xE8);   /* acute, grave */
    EXPECT_TRUE(amalgam_compose_test(0xfe53, 'n') == 0xF1 && amalgam_compose_test(0xfe5b, 'c') == 0xE7);   /* tilde n, cedilla c */
    EXPECT_TRUE(amalgam_compose_test(0xfe52, 'x') == 0 && amalgam_compose_test(0xfe52, '1') == 0);          /* no such combination */
    EXPECT_TRUE(amalgam_compose_test(0x1234, 'a') == 0);                                                    /* not a dead key */
}
#endif
