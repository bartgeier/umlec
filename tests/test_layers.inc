/* test_layers.inc -- included by tests.c (one translation unit with the application); not compiled on its own */

/* right-click menu: Layer +1 / -1 edits the layer= line */
APP_TEST(layers, menu_edits_the_layer_line)
{
    int d, rl; const char *t1 = "A\n--\nx", *t2 = "A\nlayer=3\n--\nx";
    clear_all(); nglue = 0; sel_clear();
    d = elem_add("UMLClass", 0, 0, 100, 50, t1, (int)strlen(t1)); parse_style(&E[d]);
    EXPECT_TRUE(E[d].layer == 0 && E[d].nln == 3);
    layer_shift(0); EXPECT_TRUE(E[d].layer == 0);                                                    /* nothing selected: nothing happens */
    E[d].sel = true;
    layer_shift(1);
    parse_style(&E[d]);
    EXPECT_TRUE(!strcmp(E[d].text, "A\n--\nx\nlayer=1") && E[d].layer == 1 && E[d].nln == 3);        /* appended; no visible text line added */
    layer_shift(1); parse_style(&E[d]);
    EXPECT_TRUE(!strcmp(E[d].text, "A\n--\nx\nlayer=2") && E[d].layer == 2);                          /* replaced, not repeated */
    layer_shift(-1); layer_shift(-1); layer_shift(-1); parse_style(&E[d]);
    EXPECT_TRUE(E[d].layer == -1 && strstr(E[d].text, "layer=-1") && !strstr(E[d].text, "layer=0"));  /* below the default layer */
    text_set(&E[d], t2, (int)strlen(t2)); parse_style(&E[d]); EXPECT_TRUE(E[d].layer == 3);
    layer_shift(-3); parse_style(&E[d]);
    EXPECT_TRUE(!strcmp(E[d].text, "A\nlayer=0\n--\nx") && E[d].layer == 0);                          /* replaced in place */
    {   const char *t3 = "A\nlayer=1\nlayer=2\nx\n"; text_set(&E[d], t3, (int)strlen(t3));
        layer_shift(1); parse_style(&E[d]);
        EXPECT_TRUE(!strcmp(E[d].text, "A\nlayer=3\nx\n") && E[d].layer == 3); }                       /* a repeated line is dropped (UMLet uses the last: 2 -> 3) */
    text_set(&E[d], "", 0); layer_shift(2); EXPECT_TRUE(!strcmp(E[d].text, "layer=2"));                /* empty text: just the line */
    rl = elem_add("Relation", 0, 100, 50, 20, "lt=->", 5); parse_pts(&E[rl], "0;10;50;10"); parse_style(&E[rl]);
    EXPECT_TRUE(E[rl].layer == 1);
    sel_clear(); E[rl].sel = true; layer_shift(1); parse_style(&E[rl]);
    EXPECT_TRUE(E[rl].layer == 2 && strstr(E[rl].text, "layer=2"));                                    /* arrows start at layer 1 */
    sel_clear(); E[d].sel = E[rl].sel = true; layer_shift(-1); parse_style(&E[d]); parse_style(&E[rl]);
    EXPECT_TRUE(E[d].layer == 1 && E[rl].layer == 1);                                                  /* the whole selection moves together */
    clear_all();
}

/* draw order, which element a click picks, saved order, copies, undo */
APP_TEST(layers, stacking_picking_saving_order)
{
    int a, b, c, r, d, k;
    char *out;
    const char *xml =
        "<diagram program=\"umlet\" version=\"15.1\"><zoom_level>10</zoom_level>"
        "<element><id>UMLClass</id><coordinates><x>0</x><y>0</y><w>100</w><h>100</h></coordinates><panel_attributes>A</panel_attributes><additional_attributes/></element>"
        "<element><id>UMLClass</id><coordinates><x>0</x><y>0</y><w>100</w><h>100</h></coordinates><panel_attributes>B\nlayer=-1</panel_attributes><additional_attributes/></element>"
        "<element><id>UMLClass</id><coordinates><x>0</x><y>0</y><w>100</w><h>100</h></coordinates><panel_attributes>C</panel_attributes><additional_attributes/></element>"
        "<element><id>Relation</id><coordinates><x>0</x><y>0</y><w>100</w><h>20</h></coordinates><panel_attributes>lt=-&gt;</panel_attributes><additional_attributes>10.0;10.0;90.0;10.0</additional_attributes></element>"
        "</diagram>";
    clear_all(); nglue = 0; sel_clear(); cam.x = cam.y = 0; cam.zoom = 1;
    EXPECT_TRUE(uxf_parse(xml, 0, 0, false) == 4);
    a = 0; b = 1; c = 2; r = 3;
    ensure_order();
    EXPECT_TRUE(E[a].layer == 0 && E[b].layer == -1 && E[r].layer == 1);                                 /* arrows default to layer 1 */
    EXPECT_TRUE(nord == 4 && ord[0] == b && ord[1] == c && ord[2] == a && ord[3] == r);                  /* layer -1; layer 0: C below A (A listed first = on top); arrow on top */
    EXPECT_TRUE(E[a].z > E[b].z && E[b].z > E[c].z && E[c].z > E[r].z);                                  /* first in the file = highest z */
    EXPECT_TRUE(hit_test((Vector2){ 50, 80 }) == a);                                                     /* the top-most element is picked */
    EXPECT_TRUE(hit_test((Vector2){ 50, 10 }) == r);                                                     /* the arrow is above the boxes */
    {   /* UMLet's pick rule: highest layer, then the smallest element, then the one on top */
        int sm = elem_add("UMLClass", 20, 40, 10, 10, "small", 5), big;
        ensure_order();
        EXPECT_TRUE(hit_test((Vector2){ 25, 45 }) == sm);                                                  /* a small element on big ones: the small one, though it is below A in the list */
        E[sm].z = 0;                                                                                  /* ...whatever its stacking */
        EXPECT_TRUE(hit_test((Vector2){ 25, 45 }) == sm && hit_test((Vector2){ 80, 80 }) == a);
        text_set(&E[a], "A\nlayer=0", 9); parse_style(&E[a]);
        text_set(&E[sm], "small\nlayer=-2", 14); parse_style(&E[sm]); touch();
        big = hit_test((Vector2){ 25, 45 });
        EXPECT_TRUE(big == a);                                                                              /* a higher layer beats size */
        text_set(&E[sm], "small", 5); parse_style(&E[sm]); touch();
        EXPECT_TRUE(hit_test((Vector2){ 25, 45 }) == sm);
        E[sm].sel = true;                                                                             /* an arrow that is the only selected one keeps the click */
        E[sm].sel = false; E[r].sel = true;
        EXPECT_TRUE(hit_test((Vector2){ 50, 10 }) == r);
        sel_clear();
        text_set(&E[a], "A", 1); parse_style(&E[a]);
        elem_free(&E[sm]); memmove(&E[sm], &E[sm + 1], (size_t)(nE - sm - 1)*sizeof(Elem)); nE--; touch(); ensure_order();
    }
    d = elem_add("UMLClass", 0, 0, 100, 100, "D", 1);                                              /* a new element goes on top of its layer */
    ensure_order();
    EXPECT_TRUE(ord[nord - 2] == d && ord[nord - 1] == r && hit_test((Vector2){ 50, 80 }) == d);
    out = uxf_to_string(false).s;
    EXPECT_TRUE(strstr(out, ">D<") && strstr(out, ">A<") && strstr(out, ">B") && strstr(out, ">C<"));
    EXPECT_TRUE(strstr(out, ">D<") < strstr(out, ">A<") && strstr(out, ">A<") < strstr(out, ">C<"));       /* saved top-first, like UMLet */
    free(out);
    sel_clear(); E[a].sel = true; E[c].sel = true;                                                 /* copies keep the stacking of the originals */
    k = nE;
    duplicate_selected();
    EXPECT_TRUE(nE == k + 2);
    {   int ca2 = -1, cc2 = -1, i;
        for (i = k; i < nE; i++) { if (!strcmp(E[i].text, "A")) ca2 = i; if (!strcmp(E[i].text, "C")) cc2 = i; }
        EXPECT_TRUE(ca2 > 0 && cc2 > 0 && E[ca2].z > E[cc2].z && E[ca2].z > E[d].z);
    }
    undo_reset(); k = (int)E[a].z; E[a].x = 5; touch(); undo_commit(UC_ACTION, 1);
    do_undo(2); do_redo(3);
    EXPECT_TRUE((int)E[a].z == k);                                                                       /* stacking survives undo/redo */
    clear_all();
}
