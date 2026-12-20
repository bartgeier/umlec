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

static void sha256_buf(const void *data, size_t n, char hex[65]) { Sha256 s; sha_init(&s); sha_update(&s, data, n); sha_hex(&s, hex); }

APP_TEST(update, sha256_known_values)
{
    char hex[65];
    unsigned char *big;
    size_t i;
    sha256_buf("", 0, hex);
    EXPECT_STREQ(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");           /* the empty message */
    sha256_buf("abc", 3, hex);
    EXPECT_STREQ(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");           /* FIPS 180-4 example 1 */
    sha256_buf("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56, hex);
    EXPECT_STREQ(hex, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");           /* example 2: two blocks */
    big = (unsigned char *)malloc(1000000);
    for (i = 0; i < 1000000; i++) big[i] = 'a';
    sha256_buf(big, 1000000, hex);
    EXPECT_STREQ(hex, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");           /* example 3: a million 'a' */
    free(big);
}

APP_TEST(update, sha256_of_a_file_in_pieces)
{
    char hex[65], path[] = "umlec_sha_test.tmp";
    FILE *f = fopen(path, "wb");
    int i;
    EXPECT_TRUE(f != NULL);
    if (!f) return;
    for (i = 0; i < 40000; i++) fputc('a' + (i % 7), f);                    /* longer than the 16 KB read buffer */
    fclose(f);
    {   char text[40001], expect[65];
        for (i = 0; i < 40000; i++) text[i] = (char)('a' + (i % 7));
        sha256_buf(text, 40000, expect);
        EXPECT_TRUE(sha256_file(path, hex));
        EXPECT_STREQ(hex, expect);
    }
    remove(path);
    EXPECT_TRUE(!sha256_file(path, hex));                                   /* a missing file is an error, not a checksum */
}

static const char *RELEASE_JSON =
    "{\"url\":\"https://api.github.com/repos/o/r/releases/1\",\"tag_name\":\"v0.2.0\",\"assets\":[\n"
    "{\"url\":\"https://api.github.com/repos/o/r/releases/assets/11\",\"id\":11,\"name\":\"SHA256SUMS\",\"uploader\":{\"login\":\"x\",\"site_admin\":false},"
    "\"content_type\":\"application/octet-stream\",\"state\":\"uploaded\",\"size\":250,\"download_count\":0,"
    "\"browser_download_url\":\"https://github.com/o/r/releases/download/v0.2.0/SHA256SUMS\"},\n"
    "{\"url\":\"https://api.github.com/repos/o/r/releases/assets/12\",\"id\":12,\"name\":\"umlec-linux-x86_64\",\"uploader\":{\"login\":\"x\"},"
    "\"state\":\"uploaded\",\"size\":1659616,\"download_count\":3,"
    "\"browser_download_url\":\"https://github.com/o/r/releases/download/v0.2.0/umlec-linux-x86_64\"},\n"
    "{\"id\":13,\"name\":\"umlec-windows-x86_64.exe\",\"size\":2362767,"
    "\"browser_download_url\":\"https://github.com/o/r/releases/download/v0.2.0/umlec-windows-x86_64.exe\"}]}";

APP_TEST(update, files_of_a_release)
{
    char url[400];
    long size = -1;
    EXPECT_TRUE(json_asset(RELEASE_JSON, "umlec-linux-x86_64", url, sizeof url, &size));
    EXPECT_STREQ(url, "https://github.com/o/r/releases/download/v0.2.0/umlec-linux-x86_64");
    EXPECT_TRUE(size == 1659616);                                           /* ITS size, not the neighbour's */
    EXPECT_TRUE(json_asset(RELEASE_JSON, "SHA256SUMS", url, sizeof url, &size));
    EXPECT_STREQ(url, "https://github.com/o/r/releases/download/v0.2.0/SHA256SUMS");
    EXPECT_TRUE(size == 250);
    EXPECT_TRUE(json_asset(RELEASE_JSON, "umlec-windows-x86_64.exe", url, sizeof url, &size) && size == 2362767);
    EXPECT_TRUE(!json_asset(RELEASE_JSON, "umlec-macos", url, sizeof url, &size));                   /* not in this release */
    EXPECT_TRUE(!json_asset(RELEASE_JSON, "linux-x86_64", url, sizeof url, &size));                  /* a name is not a tail of another name */
    EXPECT_TRUE(!json_asset("{\"message\":\"Not Found\"}", "SHA256SUMS", url, sizeof url, &size));
    EXPECT_TRUE(!json_asset("{\"browser_download_url\":\"https://x/unterminated", "x", url, sizeof url, &size));
}

APP_TEST(update, checksum_of_a_name)
{
    static const char *SUMS =
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad  umlec-linux-x86_64\n"
        "E3B0C44298FC1C149AFBF4C8996FB92427AE41E4649B934CA495991B7852B855 *umlec.c\r\n"
        "0123456789012345678901234567890123456789012345678901234567890123  umlec-windows-x86_64.exe";
    char hex[65];
    EXPECT_TRUE(sums_find(SUMS, "umlec-linux-x86_64", hex));
    EXPECT_STREQ(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    EXPECT_TRUE(sums_find(SUMS, "umlec.c", hex));                           /* binary-mode marker, CR LF, capitals */
    EXPECT_STREQ(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    EXPECT_TRUE(sums_find(SUMS, "umlec-windows-x86_64.exe", hex));          /* the last line has no newline */
    EXPECT_TRUE(!sums_find(SUMS, "umlec-linux", hex));                      /* the whole name must match */
    EXPECT_TRUE(!sums_find(SUMS, "other", hex));
    EXPECT_TRUE(!sums_find("zz16bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015adzz  a\n", "a", hex));   /* not hex digits */
    EXPECT_TRUE(!sums_find("", "a", hex));
}

APP_TEST(update, http_status_of_the_headers)
{
    EXPECT_TRUE(http_status("HTTP/1.0 200 OK\r\nServer: BaseHTTP/0.6 Python/3.14\r\nContent-Length: 5\r\n\r\n") == 200);   /* "BaseHTTP/" is not a status line */
    EXPECT_TRUE(http_status("HTTP/2 404 \r\ncontent-type: x\r\n\r\n") == 404);
    EXPECT_TRUE(http_status("HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 301 Moved\r\nLocation: y\r\n\r\nHTTP/2 200\r\n\r\n") == 200);   /* the last one counts */
    EXPECT_TRUE(http_status("") == 0);
    EXPECT_TRUE(http_status("garbage\nHTTP/ \n") == 0);
}

APP_TEST(update, windows_command_line)
{
    char out[300];
    char *a1[] = { "curl.exe", "-A", "umlec/0.1.6", "-o", "C:\\Users\\me\\AppData\\Local\\Temp\\x.json", NULL };
    char *a2[] = { "curl.exe", "-H", "Accept: application/vnd.github+json", "-o", "C:\\Users\\Jane Doe\\x y.exe", NULL };
    char *a3[] = { "p", "say \"hi\"", "", "dir with space\\", "back\\\\\"q", NULL };
    char *a4[] = { NULL };
    EXPECT_TRUE(win_cmdline(a1, out, sizeof out));
    EXPECT_STREQ(out, "curl.exe -A umlec/0.1.6 -o C:\\Users\\me\\AppData\\Local\\Temp\\x.json");                   /* plain words stay plain */
    EXPECT_TRUE(win_cmdline(a2, out, sizeof out));
    EXPECT_STREQ(out, "curl.exe -H \"Accept: application/vnd.github+json\" -o \"C:\\Users\\Jane Doe\\x y.exe\"");   /* blanks: quotes */
    EXPECT_TRUE(win_cmdline(a3, out, sizeof out));
    EXPECT_STREQ(out, "p \"say \\\"hi\\\"\" \"\" \"dir with space\\\\\" \"back\\\\\\\\\\\"q\"");                           /* quotes escaped, backslashes before them doubled */
    EXPECT_TRUE(win_cmdline(a4, out, sizeof out));
    EXPECT_STREQ(out, "");
    EXPECT_TRUE(!win_cmdline(a2, out, 20));                                                                        /* too small: refused, not cut */
}

APP_TEST(update, folder_of_a_path)
{
    char d[100];
    EXPECT_TRUE(path_dir_seps("/home/me/bin/umlec", d, sizeof d, "/") && !strcmp(d, "/home/me/bin"));
    EXPECT_TRUE(path_dir_seps("/umlec", d, sizeof d, "/") && !strcmp(d, "/"));
    EXPECT_TRUE(path_dir_seps("C:\\Tools\\umlec.exe", d, sizeof d, "/\\") && !strcmp(d, "C:\\Tools"));
    EXPECT_TRUE(path_dir_seps("C:/Tools\\sub/umlec.exe", d, sizeof d, "/\\") && !strcmp(d, "C:/Tools\\sub"));     /* the LAST separator of either kind */
    EXPECT_TRUE(!path_dir_seps("umlec", d, sizeof d, "/\\"));                                                    /* no folder part */
    EXPECT_TRUE(!path_dir_seps("/a/b/c/d", d, 4, "/"));                                                          /* too small */
    EXPECT_TRUE(path_dir_seps("/a\\b/umlec", d, sizeof d, "/") && !strcmp(d, "/a\\b"));                         /* on Linux a backslash is a letter */
}
