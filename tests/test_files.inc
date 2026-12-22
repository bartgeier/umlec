/* test_files.inc -- included by tests.c (one translation unit with the application); not compiled on its own */

/* The folder: sub folders, .uxf files in mixed case, a hidden file, a non-.uxf file and a FOLDER named like a diagram. `base` gets its absolute path. */
static void tree_make(char *base, size_t cap)
{
    char cwd[1024], f[1100];
    tree_remove();                                 /* left over from an interrupted run */
    cwd_slashes(cwd, sizeof cwd);
    path_resolve(base, cap, cwd, TREE);
    MakeDirectory(TREE);
    /* a folder with: folders, .uxf files in mixed case, a hidden file, a non-.uxf file, and a FOLDER named like a diagram */
    snprintf(f, sizeof f, "%s/adir", TREE); MakeDirectory(f);
    snprintf(f, sizeof f, "%s/Zdir", TREE); MakeDirectory(f);
    snprintf(f, sizeof f, "%s/sub1", TREE); MakeDirectory(f);
    snprintf(f, sizeof f, "%s/weird.uxf", TREE); MakeDirectory(f);
    snprintf(f, sizeof f, "%s/A.uxf", TREE); put_file(f, "<diagram program=\"umlet\"><zoom_level>10</zoom_level></diagram>");
    snprintf(f, sizeof f, "%s/b.uxf", TREE); put_file(f, "<diagram program=\"umlet\"><zoom_level>10</zoom_level><element><id>UMLClass</id><coordinates><x>0</x><y>0</y><w>100</w><h>50</h></coordinates><panel_attributes>FromFile</panel_attributes><additional_attributes/></element></diagram>");
    snprintf(f, sizeof f, "%s/c.txt", TREE); put_file(f, "not a diagram");
    snprintf(f, sizeof f, "%s/.hidden.uxf", TREE); put_file(f, "hidden");
    snprintf(f, sizeof f, "%s/bad.uxf", TREE); put_file(f, "this is not a diagram");
    snprintf(f, sizeof f, "%s/sub1/inner.uxf", TREE); put_file(f, "<diagram></diagram>");
}

/* resolving typed paths and cleaning Save As names */
APP_TEST(files, paths_and_file_names)
{
    char o[1024];
    path_resolve(o, sizeof o, "/home/u/dir", "sub/../x.uxf");   EXPECT_TRUE(!strcmp(o, "/home/u/dir/x.uxf"));
    path_resolve(o, sizeof o, "/a/b", "/c/./d//e/..");           EXPECT_TRUE(!strcmp(o, "/c/d"));
    path_resolve(o, sizeof o, "/a/b", "..");                     EXPECT_TRUE(!strcmp(o, "/a"));
    path_resolve(o, sizeof o, "/", "..");                        EXPECT_TRUE(!strcmp(o, "/"));
    path_resolve(o, sizeof o, "/a", "../../..");                 EXPECT_TRUE(!strcmp(o, "/"));
    path_resolve(o, sizeof o, "/x", "C:\\Users\\me\\d.uxf");     EXPECT_TRUE(!strcmp(o, "C:/Users/me/d.uxf"));
    path_resolve(o, sizeof o, "C:/a", "../..");                  EXPECT_TRUE(!strcmp(o, "C:/"));
    path_join(o, sizeof o, "/a", "b");                           EXPECT_TRUE(!strcmp(o, "/a/b"));
    path_join(o, sizeof o, "/", "b");                            EXPECT_TRUE(!strcmp(o, "/b"));
    path_join(o, 6, "/abcdef", "gh");                            EXPECT_TRUE(strlen(o) == 5);                 /* never overflows */
    EXPECT_TRUE(dlg_clean_name("foo", o, sizeof o) && !strcmp(o, "foo.uxf"));
    EXPECT_TRUE(dlg_clean_name("Foo.UXF", o, sizeof o) && !strcmp(o, "Foo.UXF"));                           /* extension kept as typed */
    EXPECT_TRUE(dlg_clean_name("  a b  ", o, sizeof o) && !strcmp(o, "a b.uxf"));
    EXPECT_TRUE(!dlg_clean_name("", o, sizeof o) && !dlg_clean_name("   ", o, sizeof o) && !dlg_clean_name("..", o, sizeof o) &&
          !dlg_clean_name("a/b", o, sizeof o) && !dlg_clean_name("a\\b", o, sizeof o) && !dlg_clean_name("a:b", o, sizeof o) &&
          !dlg_clean_name("x?", o, sizeof o) && !dlg_clean_name("a|b", o, sizeof o));
    {   char longname[400]; memset(longname, 'x', 300); longname[300] = 0; EXPECT_TRUE(!dlg_clean_name(longname, o, sizeof o)); }
}

/* folders first, only .uxf files, nothing hidden, entering and leaving folders */
APP_TEST(files, dialog_lists_and_navigates)
{
    char o[1024], base[1024];
    const char *B = TREE;
    int i, idx_sub = -1, idx_a = -1;
    tree_make(base, sizeof base);
    dlg.mode = DLG_OPEN; dlg.dir[0] = 0; last_dir[0] = 0; cur_path[0] = 0;
    EXPECT_TRUE(dlg_set_dir(base) && dlg.nent == 8);
    EXPECT_TRUE(!strcmp(dlg.ent[0].name, "..") && dlg.ent[0].dir);                                           /* parent first */
    EXPECT_TRUE(!strcmp(dlg.ent[1].name, "adir") && !strcmp(dlg.ent[2].name, "sub1") && !strcmp(dlg.ent[3].name, "weird.uxf") &&
          !strcmp(dlg.ent[4].name, "Zdir") && dlg.ent[1].dir && dlg.ent[4].dir);                       /* folders, case-insensitive */
    EXPECT_TRUE(!strcmp(dlg.ent[5].name, "A.uxf") && !strcmp(dlg.ent[6].name, "b.uxf") && !strcmp(dlg.ent[7].name, "bad.uxf") &&
          !dlg.ent[5].dir);                                                                            /* then files; no c.txt / hidden */
    for (i = 0; i < dlg.nent; i++) { if (!strcmp(dlg.ent[i].name, "sub1")) idx_sub = i; if (!strcmp(dlg.ent[i].name, "A.uxf")) idx_a = i; }
    for (i = 0; i < dlg.nent; i++) EXPECT_TRUE((strcmp(dlg.ent[i].name, "c.txt") && dlg.ent[i].name[0] != '.') || !strcmp(dlg.ent[i].name, ".."));   /* no other files, nothing hidden */
    EXPECT_TRUE(idx_sub > 0 && idx_a > 0);
    EXPECT_TRUE(!dlg_set_dir("no_such_folder_xyz") && dlg.err[0] && strstr(dlg.dir, B));                      /* bad folder: stays, with an error */
    EXPECT_TRUE(dlg_set_dir(base));

    EXPECT_TRUE(!dlg_activate(idx_sub, o, sizeof o) && strstr(dlg.dir, "/sub1") && dlg.nent == 2 && !strcmp(dlg.ent[1].name, "inner.uxf"));
    EXPECT_TRUE(!dlg_activate(0, o, sizeof o) && strstr(dlg.dir, B) && !strstr(dlg.dir, "/sub1"));            /* ".." goes back up */
    EXPECT_TRUE(dlg_activate(idx_a, o, sizeof o) && strstr(o, "/A.uxf") != NULL);                            /* a file returns its path */
    EXPECT_TRUE(tree_remove());
}

APP_TEST(files, open_accepts_typed_and_clicked_names)
{
    char o[1024], base[1024];
    int r, i, idx_a = -1;
    tree_make(base, sizeof base);
    dlg.mode = DLG_OPEN; dlg.sel = -1;
    dlg_set_dir(base); snprintf(last_dir, sizeof last_dir, "%s", base);
    for (i = 0; i < dlg.nent; i++) if (!strcmp(dlg.ent[i].name, "A.uxf")) idx_a = i;
    EXPECT_TRUE(idx_a > 0);
    /* Open: typed names, clicked names, folders */
    dlg.mode = DLG_OPEN; dlg.sel = -1;
    snprintf(dlg.name, sizeof dlg.name, "b");        r = dlg_accept(o, sizeof o); EXPECT_TRUE(r == DR_OPEN && strstr(o, "/b.uxf"));    /* extension is optional */
    snprintf(dlg.name, sizeof dlg.name, "A.uxf");    r = dlg_accept(o, sizeof o); EXPECT_TRUE(r == DR_OPEN && strstr(o, "/A.uxf"));
    snprintf(dlg.name, sizeof dlg.name, "zzz");      r = dlg_accept(o, sizeof o); EXPECT_TRUE(r == DR_NONE && dlg.err[0]);
    snprintf(dlg.name, sizeof dlg.name, "adir");     r = dlg_accept(o, sizeof o); EXPECT_TRUE(r == DR_NONE && strstr(dlg.dir, "/adir"));  /* a folder name enters it */
    EXPECT_TRUE(dlg_set_dir(base));
    dlg.name[0] = 0; dlg.sel = -1;                   r = dlg_accept(o, sizeof o); EXPECT_TRUE(r == DR_NONE && dlg.err[0]);                /* nothing chosen */
    dlg_select(idx_a); EXPECT_TRUE(!strcmp(dlg.name, "A.uxf"));                                                                           /* a click fills the name */
    EXPECT_TRUE(tree_remove());
}

APP_TEST(files, save_as_checks_names)
{
    char o[1024], base[1024];
    int r;
    tree_make(base, sizeof base);
    dlg.mode = DLG_OPEN; dlg.sel = -1;
    dlg_set_dir(base); snprintf(last_dir, sizeof last_dir, "%s", base);
    /* Save As: names are cleaned, existing files need confirmation, folders and bad names are refused */
    dlg.mode = DLG_SAVE;
    snprintf(dlg.name, sizeof dlg.name, "newfile");  r = dlg_accept(o, sizeof o); EXPECT_TRUE(r == DR_SAVE && strstr(o, "/newfile.uxf"));
    snprintf(dlg.name, sizeof dlg.name, "A");        r = dlg_accept(o, sizeof o); EXPECT_TRUE(r == DR_CONFIRM && strstr(o, "/A.uxf"));
    snprintf(dlg.name, sizeof dlg.name, "weird");    r = dlg_accept(o, sizeof o); EXPECT_TRUE(r == DR_NONE && dlg.err[0]);                 /* a FOLDER weird.uxf exists */
    snprintf(dlg.name, sizeof dlg.name, "a/b");      r = dlg_accept(o, sizeof o); EXPECT_TRUE(r == DR_NONE && dlg.err[0]);
    snprintf(dlg.name, sizeof dlg.name, "%s", "");   r = dlg_accept(o, sizeof o); EXPECT_TRUE(r == DR_NONE && dlg.err[0]);
    EXPECT_TRUE(tree_remove());
}

APP_TEST(files, overwrite_asks_first)
{
    char base[1024];
    const char *B = TREE;
    char pa[1100]; int r;
    tree_make(base, sizeof base);
    dlg.mode = DLG_OPEN; dlg.sel = -1;
    dlg_set_dir(base); snprintf(last_dir, sizeof last_dir, "%s", base);
    elem_add("UMLClass", 0, 0, 100, 50, "Mine", 4);
    /* overwriting asks; the default (Enter) is never "Replace" - here: the logic only */
    snprintf(pa, sizeof pa, "%s/A.uxf", B);
    dlg.mode = DLG_SAVE; dlg.after = AFTER_NONE; dlg.after_path[0] = 0;
    r = DR_CONFIRM; dlg_apply(r, pa, 0);
    EXPECT_TRUE(mbox.kind == MSG_OVERWRITE && strstr(mbox.text, "A.uxf"));
    msg_choose(MB_CANCEL, 0);
    EXPECT_TRUE(mbox.kind == MSG_NONE && dlg.mode == DLG_SAVE && GetFileLength(pa) < 100);                   /* declined: file untouched, dialog still open */
    dlg_apply(r, pa, 0); msg_choose(MB_FIRST, 0);
    EXPECT_TRUE(mbox.kind == MSG_NONE && dlg.mode == DLG_NONE && GetFileLength(pa) > 100);                   /* confirmed: file written, dialog closed */
    EXPECT_TRUE(tree_remove());
}

APP_TEST(files, unreadable_file_leaves_the_diagram)
{
    char base[1024];
    const char *B = TREE;
    char pa[1100]; int n_before;
    tree_make(base, sizeof base);
    dlg.mode = DLG_OPEN; dlg.sel = -1;
    dlg_set_dir(base); snprintf(last_dir, sizeof last_dir, "%s", base);
    dlg.mode = DLG_NONE; elem_add("UMLClass", 0, 0, 100, 50, "Mine", 4); undo_reset();
    /* opening something that is not a diagram: error box, document untouched */
    n_before = nE;
    snprintf(pa, sizeof pa, "%s/bad.uxf", B);
    EXPECT_TRUE(!doc_open(pa) && mbox.kind == MSG_ERROR && nE == n_before);
    mbox.kind = MSG_NONE;
    EXPECT_TRUE(!doc_open("no/such/file.uxf") && mbox.kind == MSG_ERROR);
    mbox.kind = MSG_NONE;
    snprintf(pa, sizeof pa, "%s/b.uxf", B);
    EXPECT_TRUE(doc_open(pa) && nE == 1 && !strcmp(E[0].text, "FromFile") && !modified && !can_undo());       /* history starts fresh */
    EXPECT_TRUE(tree_remove());
}

/* Ctrl+S saves to cur_path and passes cur_path itself to save_doc: copying a string onto itself with snprintf is undefined, and glibc empties it
 * (the tab was called "untitled" after the save). */
APP_TEST(files, saving_to_the_current_path_keeps_the_file_name)
{
    char want[128];
    snprintf(want, sizeof want, "/tmp/umlec_save_same_%ld.uxf", (long)getpid());
    elem_add("UMLClass", 0, 0, 100, 60, "A", 1);
    snprintf(cur_path, sizeof cur_path, "%s", want);
    EXPECT_TRUE(save_doc(cur_path, 0.0));
    EXPECT_TRUE(!strcmp(cur_path, want));                  /* the name is still there */
    EXPECT_TRUE(save_doc(cur_path, 1.0));                  /* and a second Ctrl+S works the same */
    EXPECT_TRUE(!strcmp(cur_path, want));
    remove(want);
    cur_path[0] = 0;
}
