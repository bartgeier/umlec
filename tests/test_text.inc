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
