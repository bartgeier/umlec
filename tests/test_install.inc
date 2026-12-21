/* test_install.inc -- included by tests.c (one translation unit with the application); not compiled on its own */
#if defined(__linux__)
#include <sys/stat.h>

static char in_root[200];
static void in_new_home(void)                                   /* an empty home folder with a fake program file in it */
{
    static int n = 0;
    FILE *f;
    snprintf(in_root, sizeof in_root, "/tmp/umlec_install_test_%ld_%d", (long)getpid(), ++n);
    { char cmd[512]; snprintf(cmd, sizeof cmd, "rm -rf %s && mkdir -p %s/dl", in_root, in_root); if (system(cmd)) abort(); }
    { char p[512]; snprintf(p, sizeof p, "%s/dl/umlec-linux", in_root); f = fopen(p, "wb"); fputs("#!fake program\n", f); fclose(f); }
}
static void in_done(void) { char cmd[512]; snprintf(cmd, sizeof cmd, "rm -rf %s", in_root); if (system(cmd)) abort(); }
static void in_path(const char *rel, char *out, size_t n) { snprintf(out, n, "%s/%s", in_root, rel); }
static bool in_has(const char *rel) { char p[512]; FILE *f; in_path(rel, p, sizeof p); f = fopen(p, "rb"); if (f) fclose(f); return f != NULL; }
static char *in_read(const char *rel) { static char buf[4096]; char p[512]; FILE *f; size_t n = 0; in_path(rel, p, sizeof p); f = fopen(p, "rb"); if (f) { n = fread(buf, 1, sizeof buf - 1, f); fclose(f); } buf[n] = 0; return buf; }
static int in_run(const char *exe_rel, const char *data_rel, bool remove_it, char *report, size_t rn)
{
    char exe[512], data[512]; FILE *o = tmpfile(); int r; size_t n;
    in_path(exe_rel, exe, sizeof exe); in_path(data_rel ? data_rel : "x", data, sizeof data);
    r = install_run(exe, in_root, data_rel ? data : NULL, remove_it, o);
    rewind(o); n = fread(report, 1, rn - 1, o); report[n] = 0; fclose(o);
    return r;
}

APP_TEST(install, copies_the_program_and_writes_the_launcher_entry)
{
    char rep[1000], p[512]; struct stat st;
    in_new_home();
    EXPECT_EQ(in_run("dl/umlec-linux", NULL, false, rep, sizeof rep), 0);
    EXPECT_TRUE(strstr(in_read(".local/bin/umlec"), "#!fake program") != NULL);
    in_path(".local/bin/umlec", p, sizeof p);
    EXPECT_TRUE(stat(p, &st) == 0 && (st.st_mode & 0111) == 0111);       /* executable */
    EXPECT_TRUE(strstr(in_read(".local/share/applications/umlec.desktop"), "Name=umlec") != NULL);
    { char want[700]; snprintf(want, sizeof want, "Exec=%s/.local/bin/umlec %%f", in_root); EXPECT_TRUE(strstr(in_read(".local/share/applications/umlec.desktop"), want) != NULL); }
    EXPECT_TRUE(strstr(rep, "copied the program") != NULL);
    EXPECT_TRUE(strstr(in_read(".local/share/applications/umlec.desktop"), "Icon=umlec\n") != NULL);
    {   /* the icon: the PNG that is part of the program, where a launcher looks for Icon=umlec */
        char ip[512]; FILE *f; unsigned char head[8]; long size = 0;
        in_path(".local/share/icons/hicolor/256x256/apps/umlec.png", ip, sizeof ip);
        f = fopen(ip, "rb");
        EXPECT_TRUE(f != NULL);
        if (f) { EXPECT_EQ((int)fread(head, 1, 8, f), 8); fseek(f, 0, SEEK_END); size = ftell(f); fclose(f); EXPECT_TRUE(memcmp(head, "\x89PNG\r\n\x1a\n", 8) == 0); }
        EXPECT_EQ((int)size, (int)ICON_PNG_LEN);
    }
    in_done();
}

APP_TEST(install, the_entry_goes_to_xdg_data_home_when_it_is_given)
{
    char rep[1000];
    in_new_home();
    EXPECT_EQ(in_run("dl/umlec-linux", "elsewhere/share", false, rep, sizeof rep), 0);
    EXPECT_TRUE(in_has("elsewhere/share/applications/umlec.desktop"));
    EXPECT_TRUE(!in_has(".local/share/applications/umlec.desktop"));
    in_done();
}

APP_TEST(install, installing_from_the_installed_copy_copies_nothing_and_is_repeatable)
{
    char rep[1000], exe[512], p[512]; FILE *f;
    in_new_home();
    EXPECT_EQ(in_run("dl/umlec-linux", NULL, false, rep, sizeof rep), 0);
    in_path(".local/bin/umlec", p, sizeof p);
    f = fopen(p, "wb"); fputs("#!newer\n", f); fclose(f);                 /* the installed file changed: running it must not overwrite it */
    EXPECT_EQ(in_run(".local/bin/umlec", NULL, false, rep, sizeof rep), 0);
    EXPECT_TRUE(strstr(rep, "already at") != NULL);
    EXPECT_TRUE(strstr(in_read(".local/bin/umlec"), "#!newer") != NULL);
    EXPECT_EQ(in_run("dl/umlec-linux", NULL, false, rep, sizeof rep), 0);   /* a second install from the download replaces it */
    EXPECT_TRUE(strstr(in_read(".local/bin/umlec"), "#!fake program") != NULL);
    (void)exe;
    in_done();
}

APP_TEST(install, uninstall_removes_both_and_says_so_when_there_is_nothing)
{
    char rep[1000];
    in_new_home();
    in_run("dl/umlec-linux", NULL, false, rep, sizeof rep);
    EXPECT_EQ(in_run("dl/umlec-linux", NULL, true, rep, sizeof rep), 0);
    EXPECT_TRUE(!in_has(".local/bin/umlec") && !in_has(".local/share/applications/umlec.desktop") && !in_has(".local/share/icons/hicolor/256x256/apps/umlec.png"));
    EXPECT_TRUE(in_has("dl/umlec-linux"));                                    /* the download stays */
    EXPECT_EQ(in_run("dl/umlec-linux", NULL, true, rep, sizeof rep), 0);
    EXPECT_TRUE(strstr(rep, "nothing to remove") != NULL);
    in_done();
}

APP_TEST(install, an_unreadable_program_is_an_error_and_writes_nothing)
{
    char rep[1000];
    in_new_home();
    EXPECT_EQ(in_run("dl/missing", NULL, false, rep, sizeof rep), 2);
    EXPECT_TRUE(!in_has(".local/bin/umlec") && !in_has(".local/share/applications/umlec.desktop"));
    in_done();
}

APP_TEST(install, a_home_folder_with_a_space_is_quoted_and_one_with_a_dollar_sign_is_refused)
{
    char exe[512], rep[1000], home[512], d[900]; FILE *o, *f; char *c;
    in_new_home();
    in_path("dl/umlec-linux", exe, sizeof exe);
    snprintf(home, sizeof home, "%s/my home", in_root); { char cmd[700]; snprintf(cmd, sizeof cmd, "mkdir -p '%s'", home); if (system(cmd)) abort(); }
    o = tmpfile(); EXPECT_EQ(install_run(exe, home, NULL, false, o), 0); fclose(o);
    snprintf(d, sizeof d, "%s/.local/share/applications/umlec.desktop", home);
    f = fopen(d, "rb"); c = in_read("x"); (void)c;
    { char buf[2000]; size_t n = f ? fread(buf, 1, sizeof buf - 1, f) : 0; if (f) fclose(f); buf[n] = 0; { char want[800]; snprintf(want, sizeof want, "Exec=\"%s/.local/bin/umlec\" %%f", home); EXPECT_TRUE(strstr(buf, want) != NULL); } }
    snprintf(home, sizeof home, "%s/a$b", in_root);
    o = tmpfile(); EXPECT_EQ(install_run(exe, home, NULL, false, o), 2); rewind(o); { size_t n = fread(rep, 1, sizeof rep - 1, o); rep[n] = 0; } fclose(o);
    EXPECT_TRUE(strstr(rep, "cannot hold") != NULL);
    in_done();
}
#endif
