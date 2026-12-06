/* test_text.inc -- included by tests.c (one translation unit with the application); not compiled on its own */

/* defaults per shape, explicit values, the vertical start of the text block */
APP_TEST(text, halign_valign)
{
    int c, st, bx; const char *t;
    clear_all(); nglue = 0; sel_clear();
    t = "S"; st = elem_add("UMLState", 0, 0, 100, 60, t, 1); parse_style(&E[st]);
    EXPECT_TRUE(E[st].valign == 1 && E[st].halign == 1);                                              /* states: centered both ways */
    t = "C"; c = elem_add("UMLClass", 0, 0, 100, 60, t, 1); parse_style(&E[c]);
    EXPECT_TRUE(E[c].valign == 0 && E[c].halign == 0);                                                /* classes: top-left */
    t = "N"; bx = elem_add("UMLNote", 0, 0, 100, 60, t, 1); parse_style(&E[bx]);
    EXPECT_TRUE(E[bx].valign == 0 && E[bx].halign == 0);
    EXPECT_TRUE(!E[st].halign_set);
    t = "S\nhalign=center"; text_set(&E[st], t, (int)strlen(t)); parse_style(&E[st]);
    EXPECT_TRUE(E[st].halign_set && E[st].halign == 1);                                               /* explicit: holds after the separators too */
    t = "S\nvalign=top\nhalign=left"; text_set(&E[st], t, (int)strlen(t)); parse_style(&E[st]);
    EXPECT_TRUE(E[st].valign == 0 && E[st].halign == 0 && E[st].nln == 1);                            /* the lines are properties, not text */
    t = "S\nvalign=bottom\nhalign=right"; text_set(&E[st], t, (int)strlen(t)); parse_style(&E[st]);
    EXPECT_TRUE(E[st].valign == 2 && E[st].halign == 2);
    t = "C\nvalign=center"; text_set(&E[c], t, (int)strlen(t)); parse_style(&E[c]);
    EXPECT_TRUE(E[c].valign == 1 && E[c].halign == 0);                                                /* works on any element */
    t = "C\nvalign=sideways"; text_set(&E[c], t, (int)strlen(t)); parse_style(&E[c]);
    EXPECT_TRUE(E[c].valign == 0);                                                                    /* unknown value: ignored */
    EXPECT_TRUE(fabsf(text_block_top(0, 100, 60, 30, 1) - 105.5f) < 0.01f);
    EXPECT_TRUE(fabsf(text_block_top(1, 100, 60, 30, 1) - 115.0f) < 0.01f);
    EXPECT_TRUE(fabsf(text_block_top(2, 100, 60, 30, 1) - (100 + 60 - 30 - (LINE_H - 3)/4)) < 0.01f);
    EXPECT_TRUE(fabsf(text_block_top(2, 100, 60, 30, 2) - (100 + 60 - 30 - (LINE_H - 3)/2)) < 0.01f);   /* scales with the zoom */
    clear_all();
}

/* bold / italic / underline like UMLet */
APP_TEST(text, markup_only_on_whole_lines)
{
    int d;
    {   const char *mk = "/*x*/\n_u_\n*b*\n/i/\na * b\nchar *p\n**\n//c\n_*/all/*_\n* x\n*x *";
        d = elem_add("UMLClass", 0, 0, 10, 10, mk, (int)strlen(mk)); parse_style(&E[d]); }
    EXPECT_TRUE(E[d].nln == 10);                                                                    /* "//c" is a comment line */
    EXPECT_TRUE(E[d].ln[0].bold && E[d].ln[0].italic && !E[d].ln[0].underline && E[d].ln[0].len == 1 && E[d].text[E[d].ln[0].off] == 'x');   /* slash-star-x-star-slash = italic + bold */
    EXPECT_TRUE(E[d].ln[1].underline && !E[d].ln[1].bold && E[d].ln[1].len == 1);
    EXPECT_TRUE(E[d].ln[2].bold && !E[d].ln[2].italic && E[d].ln[2].len == 1);
    EXPECT_TRUE(E[d].ln[3].italic && !E[d].ln[3].bold && E[d].ln[3].len == 1);
    EXPECT_TRUE(!E[d].ln[4].bold && !E[d].ln[4].italic && E[d].ln[4].len == 5);                       /* "a * b": markers in the middle are text */
    EXPECT_TRUE(!E[d].ln[5].bold && E[d].ln[5].len == 7);                                            /* "char *p" */
    EXPECT_TRUE(!E[d].ln[6].bold && E[d].ln[6].len == 2);                                            /* "**" has nothing between the markers */
    EXPECT_TRUE(E[d].ln[7].underline && E[d].ln[7].bold && E[d].ln[7].italic && E[d].ln[7].len == 3);   /* all three, nested */
    EXPECT_TRUE(!E[d].ln[8].bold && E[d].ln[8].len == 3);                                            /* "* x" does not end with a marker */
    EXPECT_TRUE(E[d].ln[9].bold && E[d].ln[9].len == 2);                                             /* "*x *" starts and ends with one: bold "x " */
    clear_all();
}

/* UMLet's colour names and alpha rules */
APP_TEST(text, colours_and_transparency)
{
    int d;
    /* colours: UMLet's names (case/underscore-insensitive) and its alpha rules */
    d = elem_add("UMLClass", 0, 0, 10, 10, "bg=light_gray", 13); parse_style(&E[d]);
    EXPECT_TRUE(E[d].hasbg && E[d].bg.r == 200 && E[d].bg.g == 200 && E[d].bg.a == 125);                  /* alone: alpha 125/255 */
    d = elem_add("UMLClass", 0, 0, 10, 10, "bg=lightGray", 12); parse_style(&E[d]);
    EXPECT_TRUE(E[d].bg.r == 200 && E[d].bg.a == 125);
    d = elem_add("UMLClass", 0, 0, 10, 10, "bg=white\ntransparency=0", 23); parse_style(&E[d]);
    EXPECT_TRUE(E[d].hasbg && E[d].bg.r == 255 && E[d].bg.a == 255);                                      /* transparency=0: opaque */
    d = elem_add("UMLClass", 0, 0, 10, 10, "transparency=0", 14); parse_style(&E[d]);
    EXPECT_TRUE(E[d].hasbg && E[d].bg.r == 255 && E[d].bg.b == 255 && E[d].bg.a == 255);                  /* ...even with no bg=: opaque white */
    d = elem_add("UMLClass", 0, 0, 10, 10, "transparency=50\nbg=red", 22); parse_style(&E[d]);
    EXPECT_TRUE(E[d].bg.r == 255 && E[d].bg.g == 0 && E[d].bg.a == 127);                                  /* order of the two lines does not matter */
    d = elem_add("UMLClass", 0, 0, 10, 10, "bg=red\ntransparency=50", 22); parse_style(&E[d]);
    EXPECT_TRUE(E[d].bg.a == 127);
    d = elem_add("UMLClass", 0, 0, 10, 10, "bg=red\ntransparency=100", 23); parse_style(&E[d]);
    EXPECT_TRUE(!E[d].hasbg);                                                                             /* 100 %: fully transparent */
    d = elem_add("UMLClass", 0, 0, 10, 10, "bg=nonsense", 11); parse_style(&E[d]);
    EXPECT_TRUE(!E[d].hasbg);                                                                             /* unknown colour: default */
    d = elem_add("UMLClass", 0, 0, 10, 10, "bg=#ff8000", 10); parse_style(&E[d]);
    EXPECT_TRUE(E[d].bg.r == 255 && E[d].bg.g == 128 && E[d].bg.b == 0 && E[d].bg.a == 125);
    d = elem_add("UMLClass", 0, 0, 10, 10, "fg=dark_gray\nlayer=-2", 21); parse_style(&E[d]);
    EXPECT_TRUE(E[d].fg.r == 70 && E[d].layer == -2);
    d = elem_add("UMLClass", 0, 0, 10, 10, "bg=orange", 9); parse_style(&E[d]);
    EXPECT_TRUE(E[d].bg.g == 165);                                                                        /* UMLet's orange, not (255,200,0) */
    clear_all();
}

/* ---- the diagram's font: fontsize= / fontfamily= in the file settings ---- */
#define SETTINGS(str) do { const char *s_ = str; text_set(help_doc(), s_, (int)strlen(s_)); } while (0)

APP_TEST(font, defaults_are_sans_14_with_the_calibrated_measures)
{
    EXPECT_TRUE(doc_k() == 1.0f && doc_family() == FAM_SANS);
    EXPECT_TRUE(fabsf(doc_px() - 14*FAM_TALL[FAM_SANS]) < 0.001f && fabsf(doc_line() - LINE_H) < 0.001f && fabsf(doc_hmax() - (LINE_H - 3)) < 0.001f);
    EXPECT_TRUE(fabsf(doc_shift(doc_px()) + FAM_RISE[FAM_SANS]*doc_px() - FAM_RISE[FAM_SANS]*FONT_W) < 0.001f);    /* the calibrated baseline */
    EXPECT_TRUE(fabsf(text_block_top(0, 100, 60, 0, 1) - 105.5f) < 0.001f);
    SETTINGS("fontsize=14\nfontfamily=SansSerif");
    EXPECT_TRUE(doc_k() == 1.0f && doc_family() == FAM_SANS && fabsf(doc_px() - 14*FAM_TALL[FAM_SANS]) < 0.001f);
}

APP_TEST(font, only_whole_lines_count_and_the_first_one_wins)
{
    static const struct { const char *settings; float size; int fam; } CASE[] = {
        { "fontsize=18", 18, FAM_SANS }, { "fontsize=12.5", 12.5f, FAM_SANS }, { "fontsize=18 // big", 18, FAM_SANS },
        { "// fontsize=18", 14, FAM_SANS }, { " fontsize=18", 14, FAM_SANS }, { "fontsize=18px", 14, FAM_SANS },
        { "fontsize=", 14, FAM_SANS }, { "fontsize=abc", 14, FAM_SANS }, { "see fontsize=18", 14, FAM_SANS },
        { "fontsize=20\nfontsize=30", 20, FAM_SANS }, { "fontsize=bad\nfontsize=30", 30, FAM_SANS },
        { "fontsize=1", 4, FAM_SANS }, { "fontsize=5000", 100, FAM_SANS },
        { "fontfamily=Monospaced", 14, FAM_MONO }, { "fontfamily=Serif", 14, FAM_SERIF }, { "fontfamily=SansSerif", 14, FAM_SANS },
        { "fontfamily=Monospaced //code", 14, FAM_MONO }, { "// fontfamily=Serif", 14, FAM_SANS },
        { "fontfamily=monospaced", 14, FAM_SANS }, { "fontfamily=Comic", 14, FAM_SANS },        /* the names must be exact */
        { "fontfamily=Comic\nfontfamily=Serif", 14, FAM_SANS },                                  /* UMLet takes the first such line */
        { "notes\n\nfontfamily=Serif\nfontsize=10\nmore", 10, FAM_SERIF } };
    int i;
    for (i = 0; i < (int)(sizeof CASE/sizeof CASE[0]); i++) {
        SETTINGS(CASE[i].settings);
        EXPECT_TRUE_MSG(fabsf(doc_k() - CASE[i].size/14.0f) < 0.001f, CASE[i].settings);
        EXPECT_TRUE_MSG(doc_family() == CASE[i].fam, CASE[i].settings);
    }
}

APP_TEST(font, size_scales_text_but_not_the_fixed_distances)
{
    SETTINGS("fontsize=28");
    EXPECT_TRUE(fabsf(doc_px() - 28*FAM_TALL[FAM_SANS]) < 0.001f);
    EXPECT_TRUE(fabsf(doc_hmax() - 2*(LINE_H - 3)) < 0.001f && fabsf(doc_line() - (2*(LINE_H - 3) + 3)) < 0.001f);  /* UMLet: height + 3 */
    EXPECT_TRUE(fabsf(text_block_top(0, 0, 200, 0, 1) - (5.5f + (LINE_H - 3 - FONT_W*0.8103f))) < 0.001f);
    EXPECT_TRUE(fabsf(text_block_top(2, 0, 200, 40, 1) - (200 - 40 - 2*(LINE_H - 3)/4)) < 0.001f);
}

APP_TEST(font, follows_undo_tabs_and_not_the_palette)
{
    undo_reset();
    SETTINGS("fontfamily=Monospaced\nfontsize=21"); touch(); undo_commit(UC_ACTION, 5);
    EXPECT_TRUE(doc_family() == FAM_MONO && doc_k() == 1.5f);
    style_default = true;  EXPECT_TRUE(doc_family() == FAM_SANS && doc_k() == 1.0f);  style_default = false;     /* palette thumbnails */
    ASSERT_TRUE(tab_add_empty());
    EXPECT_TRUE(doc_family() == FAM_SANS && doc_k() == 1.0f);                           /* another diagram, its own settings */
    tab_switch(0);         EXPECT_TRUE(doc_family() == FAM_MONO && doc_k() == 1.5f);
    do_undo(6);            EXPECT_TRUE(doc_family() == FAM_SANS && doc_k() == 1.0f);
    do_redo(7);            EXPECT_TRUE(doc_family() == FAM_MONO && doc_k() == 1.5f);
}

/* UMLet's export of examples/font_setting_from_original_umlet.uxf: monospaced text has an em of 14; the baseline does not move */
APP_TEST(font, monospaced_has_the_size_of_umlec)
{
    SETTINGS("fontfamily=Monospaced");
    EXPECT_TRUE(fabsf(doc_px()/FAM_TALL[FAM_MONO] - 14.0f) < 0.001f);
    EXPECT_TRUE(fabsf(doc_shift(doc_px()) + FAM_RISE[FAM_MONO]*doc_px() - FAM_RISE[FAM_SANS]*FONT_W) < 0.001f);
    SETTINGS("fontfamily=Monospaced\nfontsize=28");
    EXPECT_TRUE(fabsf(doc_px()/FAM_TALL[FAM_MONO] - 28.0f) < 0.001f);
}

/* line widths are those of UMLet's exports (264 / 242 / 343 units for the example sentence) and grow exactly with the size */
APP_TEST(font, line_widths_are_exact_at_every_size)
{
    static const struct { const char *settings; float width; } C[] = {
        { "fontfamily=SansSerif", 264.6f }, { "fontfamily=Serif", 243.0f }, { "fontfamily=Monospaced", 344.4f } };
    const char *t = "Example state machine from original umlet";
    int i; float z;
    for (i = 0; i < 3; i++) {
        SETTINGS(C[i].settings);
        for (z = 0.5f; z <= 4.0f; z *= 2.0f) EXPECT_TRUE(fabsf(doc_text_w(t, doc_px()*z, FS_REGULAR)/z - C[i].width) < 0.3f);
    }
    SETTINGS("fontfamily=SansSerif");
    EXPECT_TRUE(fabsf(doc_text_w("\xc3\xa4", 20, 0) - doc_text_w("a", 20, 0)) < 0.01f);     /* a-umlaut is as wide as a */
}

APP_TEST(font, codepoints_are_ascending)
{
    int i;
    if (!font_cps) font_codepoints();
    for (i = 1; i < font_ncp; i++) EXPECT_TRUE(font_cps[i] > font_cps[i - 1]);
}

/* box text sits on UMLet's baseline: 5 + Hmax below the top (UMLet's export: 18 / 17 / 18 for sans, serif, monospaced) */
APP_TEST(font, box_text_baseline_is_umlets)
{
    static const char *FAMILY[3] = { "fontfamily=SansSerif", "fontfamily=Serif", "fontfamily=Monospaced" };
    static const float AT14[3] = { 17.54f, 17.2f, 18.0f };
    int i;
    for (i = 0; i < 3; i++) {
        float cal = FONT_W*FAM_RISE[FAM_SANS], top, mid;
        SETTINGS(FAMILY[i]);
        top = text_block_top(0, 0, 100, 0, 1) + text_baseline_fix(0) + cal;
        EXPECT_TRUE(fabsf(top - AT14[i]) < 0.01f);
        mid = text_block_top(1, 0, 40, doc_line(), 1) + text_baseline_fix(1) + cal;
        EXPECT_TRUE(fabsf(mid - ((40 - doc_line())/2 + AT14[i] - 5)) < 0.01f);
    }
}
