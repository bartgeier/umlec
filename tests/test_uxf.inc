/* test_uxf.inc -- included by tests.c (one translation unit with the application); not compiled on its own */

/* x y w h are zoomed in such a file, the points of a relation are not */
APP_TEST(uxf, file_saved_at_another_zoom_level)
{
    const char *z2 = "<diagram program=\"umlet\" version=\"15.1\"><zoom_level>2</zoom_level>"
        "<element><id>UMLClass</id><coordinates><x>100</x><y>50</y><w>20</w><h>10</h></coordinates><panel_attributes>A</panel_attributes><additional_attributes/></element>"
        "<element><id>Relation</id><coordinates><x>40</x><y>30</y><w>46</w><h>20</h></coordinates><panel_attributes>lt=-></panel_attributes><additional_attributes>10;10;10;80</additional_attributes></element></diagram>";
    int ra;
    clear_all(); nglue = 0; sel_clear();
    EXPECT_TRUE(uxf_parse(z2, 0, 0, false) == 2);
    ra = E[1].kind == K_REL ? 1 : 0;
    EXPECT_TRUE(E[0].x == 500 && E[0].y == 250 && E[0].w == 100 && E[0].h == 50);                      /* zoomed back to 100 % */
    EXPECT_TRUE(E[ra].x == 200 && E[ra].y == 150 && E[ra].w == 230 && E[ra].h == 100);
    EXPECT_TRUE(E[ra].npts == 2 && E[ra].pts[0].x == 10 && E[ra].pts[0].y == 10 && E[ra].pts[1].x == 10 && E[ra].pts[1].y == 80);   /* points as written */
    clear_all();
}

/* a length that counts the terminating NUL leaves no NUL in the text */
APP_TEST(uxf, trailing_nul_is_not_part_of_the_text)
{
    {   int z = elem_add("UMLClass", 0, 0, 10, 10, "A\nB", 4);                                  /* length including the NUL: no NUL stays in the text */
        EXPECT_TRUE(E[z].tlen == 3 && strlen(E[z].text) == 3); clear_all(); }
}
