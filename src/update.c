/* update.c -- is a newer umlec published on GitHub, and downloading and installing it. (The wizard dialog and the toolbar button are in main_umlec.c.) */
/* ------------------------------------------------------------- update check
 * A button in the toolbar says whether a newer umlec is published on GitHub: green = this is the newest, red = a newer release
 * exists, gray = not known (not checked yet, still checking, not connected, no release yet). A click always opens the wizard (a
 * dialog) and asks again, so what it says is never stale; for a newer version it offers the download page. Nothing is downloaded or
 * replaced yet. The check also starts with --check-updates, and by itself at every normal start unless --no-update-check; it asks GitHub's releases API through the system's `curl` on a helper thread, so the window never waits.
 * UMLEC_UPDATE_URL and UMLEC_OPEN_CMD replace the address and the browser command (for the tests). */
#include "update.h"
#include "view.h"
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define UPDATE_API  "https://api.github.com/repos/bartgeier/umlec/releases/latest"
UpdState upd_state = UPD_UNKNOWN;
char upd_latest[48], upd_why[120];

/* "v1.2.3", "1.2", "1.2.3-rc1": up to four numbers (a suffix is ignored); negative when a is older than b */
int version_cmp(const char *a, const char *b)
{
    int va[4], vb[4], i, k;
    const char *s[2] = { a, b };
    int *v[2] = { va, vb };
    for (k = 0; k < 2; k++) {
        const char *p = s[k];
        if (*p == 'v' || *p == 'V') p++;
        for (i = 0; i < 4; i++) {
            v[k][i] = 0;
            if (*p >= '0' && *p <= '9') { v[k][i] = atoi(p); while (*p >= '0' && *p <= '9') p++; if (*p == '.') p++; }
        }
    }
    for (i = 0; i < 4; i++) if (va[i] != vb[i]) return va[i] < vb[i] ? -1 : 1;
    return 0;
}
/* the value of "tag_name" in GitHub's answer */
bool json_tag(const char *body, char *out, size_t n)
{
    const char *p = strstr(body, "\"tag_name\"");
    size_t i = 0;
    if (!p) return false;
    p += 10;
    while (*p == ' ' || *p == '\t' || *p == ':') p++;
    if (*p != '"') return false;
    for (p++; *p && *p != '"' && i + 1 < n; p++) out[i++] = *p;
    out[i] = 0;
    return i > 0 && *p == '"';
}
/* curl's output (the body, a newline and the HTTP code from -w) -> the state; *latest is the newest tag if there is one */
UpdState upd_classify(const char *out, char *latest, size_t ln, char *why, size_t wn)
{
    const char *nl = strrchr(out, '\n');
    int code = nl ? atoi(nl + 1) : 0;
    latest[0] = 0; why[0] = 0;
    if (code == 200) {
        if (json_tag(out, latest, ln)) return version_cmp(latest, UMLEC_VERSION) != 0 ? UPD_AVAILABLE : UPD_CURRENT;      /* a different release, newer OR older, is offered: GitHub's "Latest" decides */
        snprintf(why, wn, "GitHub answered without a version number");
        return UPD_OFFLINE;
    }
    if (code == 404) return UPD_NO_RELEASE;
    if (code == 403 || code == 429) snprintf(why, wn, "GitHub refused the request (too many checks?)");
    else if (code > 0) snprintf(why, wn, "GitHub answered with error %d", code);
    else {                                                  /* curl itself failed: its first line says why (or the shell: curl not found) */
        int i = 0;
        while (out[i] && out[i] != '\n' && i < (int)wn - 1) { why[i] = out[i]; i++; }
        why[i] = 0;
        if (!why[0]) snprintf(why, wn, "no connection to GitHub");
        else if (strstr(why, "not found")) snprintf(why, wn, "the program curl is not installed");
        else if (strstr(why, "(6)") || strstr(why, "(7)")) snprintf(why, wn, "no connection to GitHub");
        else if (strstr(why, "(28)")) snprintf(why, wn, "GitHub did not answer in time");
    }
    return UPD_OFFLINE;
}
const char *upd_state_name(void)
{
    static const char *const N[] = { "unknown", "checking", "current", "available", "offline", "no_release", "unsupported" };
    return N[upd_state];
}
/* ---- the pieces of an installation that need no network (unit-tested) ---- */

/* SHA-256 (FIPS 180-4): a downloaded file is only installed when it matches the checksum that is published with the release */
static const uint32_t SHA_K[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,
    0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,
    0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,
    0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2 };
static uint32_t rotr32(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
void sha_init(Sha256 *s)
{
    static const uint32_t H0[8] = { 0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19 };
    memcpy(s->h, H0, sizeof H0); s->len = 0; s->n = 0;
}
static void sha_block(Sha256 *s, const unsigned char *p)
{
    uint32_t w[64], a, b, c, d, e, f, g, h;
    int i;
    for (i = 0; i < 16; i++) w[i] = ((uint32_t)p[4*i] << 24) | ((uint32_t)p[4*i+1] << 16) | ((uint32_t)p[4*i+2] << 8) | (uint32_t)p[4*i+3];
    for (i = 16; i < 64; i++) {
        uint32_t s0 = rotr32(w[i-15], 7) ^ rotr32(w[i-15], 18) ^ (w[i-15] >> 3);
        uint32_t s1 = rotr32(w[i-2], 17) ^ rotr32(w[i-2], 19) ^ (w[i-2] >> 10);
        w[i] = w[i-16] + s0 + w[i-7] + s1;
    }
    a = s->h[0]; b = s->h[1]; c = s->h[2]; d = s->h[3]; e = s->h[4]; f = s->h[5]; g = s->h[6]; h = s->h[7];
    for (i = 0; i < 64; i++) {
        uint32_t S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25), ch = (e & f) ^ (~e & g), t1 = h + S1 + ch + SHA_K[i] + w[i];
        uint32_t S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22), mj = (a & b) ^ (a & c) ^ (b & c), t2 = S0 + mj;
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}
void sha_update(Sha256 *s, const void *data, size_t n)
{
    const unsigned char *d = (const unsigned char *)data;
    s->len += n;
    while (n) {
        size_t k = 64 - s->n;
        if (k > n) k = n;
        memcpy(s->buf + s->n, d, k); s->n += k; d += k; n -= k;
        if (s->n == 64) { sha_block(s, s->buf); s->n = 0; }
    }
}
void sha_hex(Sha256 *s, char hex[65])
{
    static const char HX[] = "0123456789abcdef";
    uint64_t bits = s->len * 8;
    unsigned char pad = 0x80, zero = 0, L[8];
    int i;
    sha_update(s, &pad, 1);
    while (s->n != 56) sha_update(s, &zero, 1);
    for (i = 0; i < 8; i++) L[i] = (unsigned char)(bits >> (56 - 8*i));
    sha_update(s, L, 8);
    for (i = 0; i < 32; i++) { unsigned char v = (unsigned char)(s->h[i/4] >> (24 - 8*(i % 4))); hex[2*i] = HX[v >> 4]; hex[2*i+1] = HX[v & 15]; }
    hex[64] = 0;
}
bool sha256_file(const char *path, char hex[65])
{
    FILE *f = fopen(path, "rb");
    Sha256 s;
    unsigned char buf[16384];
    size_t got;
    if (!f) return false;
    sha_init(&s);
    while ((got = fread(buf, 1, sizeof buf, f)) > 0) sha_update(&s, buf, got);
    fclose(f);
    sha_hex(&s, hex);
    return true;
}
/* GitHub's answer lists the files of a release ("browser_download_url", and before it the "size"): the address of the file called
 * `name` (and its size, 0 if unknown) */
bool json_asset(const char *body, const char *name, char *url, size_t un, long *size)
{
    char suffix[80];
    const char *p = body;
    size_t sl;
    snprintf(suffix, sizeof suffix, "/%s", name);
    sl = strlen(suffix);
    while ((p = strstr(p, "\"browser_download_url\"")) != NULL) {
        const char *q = p + 22, *e;
        size_t n;
        while (*q == ' ' || *q == ':' || *q == '\t') q++;
        if (*q != '"') { p = q; continue; }
        q++;
        e = strchr(q, '"');
        if (!e) return false;
        n = (size_t)(e - q);
        if (n > sl && n < un && !memcmp(e - sl, suffix, sl)) {
            const char *s;
            memcpy(url, q, n); url[n] = 0;
            *size = 0;
            for (s = p; s > body && p - s < 2000; s--)
                if (!strncmp(s, "\"size\"", 6)) { const char *v = s + 6; while (*v == ' ' || *v == ':') v++; *size = atol(v); break; }
            return true;
        }
        p = e;
    }
    return false;
}
/* a SHA256SUMS file ("<64 hex digits>  <name>" per line, as sha256sum writes it): the checksum of `name`, in lower case */
bool sums_find(const char *sums, const char *name, char hex[65])
{
    size_t nl = strlen(name);
    const char *s = sums;
    while (*s) {
        const char *e = strchr(s, '\n');
        size_t ll = e ? (size_t)(e - s) : strlen(s), i;
        if (ll > 0 && s[ll-1] == '\r') ll--;
        if (ll == 66 + nl && (s[64] == ' ') && (s[65] == ' ' || s[65] == '*') && !memcmp(s + 66, name, nl)) {
            for (i = 0; i < 64 && isxdigit((unsigned char)s[i]); i++) hex[i] = (char)tolower((unsigned char)s[i]);
            if (i == 64) { hex[64] = 0; return true; }
        }
        if (!e) break;
        s = e + 1;
    }
    return false;
}

/* ---- child processes: curl does all the network work (Linux, macOS and Windows 10+ have it), as a child process without a shell ----
 * The same code runs on every system; only the three proc_* functions differ (fork / exec, or CreateProcess in the amalgamation). */
static int upd_asked = 0;                                     /* counts the checks: part of the address that gets round GitHub's cache */

/* a Windows command line from an argument list, quoted the way CommandLineToArgvW reads it back (unit-tested; only Windows uses it) */
bool win_cmdline(char *const argv[], char *out, size_t n)
{
    size_t o = 0;
    int i, k;
#define WPUT(c) do { if (o + 1 >= n) return false; out[o++] = (c); } while (0)
    for (i = 0; argv[i]; i++) {
        const char *a = argv[i];
        bool q = !*a || strpbrk(a, " \t\"") != NULL;
        if (i) WPUT(' ');
        if (q) WPUT('"');
        while (*a) {
            int bs = 0;
            while (*a == '\\') { bs++; a++; }
            if (!*a) { for (k = 0; k < bs * (q ? 2 : 1); k++) WPUT('\\'); break; }       /* before the closing quote: doubled */
            if (*a == '"') { for (k = 0; k < bs * 2 + 1; k++) WPUT('\\'); WPUT('"'); }
            else { for (k = 0; k < bs; k++) WPUT('\\'); WPUT(*a); }
            a++;
        }
        if (q) WPUT('"');
    }
    out[o] = 0;
#undef WPUT
    return true;
}
#if defined(_WIN32)
#define CURL_EXE "curl.exe"
#define PSEP "\\"
extern void *amalgam_ProcStart(const char *cmdline);          /* the amalgamation (it can include windows.h) */
extern int amalgam_ProcPoll(void *h, int *code);
extern void amalgam_ProcKill(void *h);
extern int amalgam_ExePath(char *buf, int n);
ProcH proc_spawn(char *const argv[]) { char cl[4096]; return win_cmdline(argv, cl, sizeof cl) ? (ProcH)amalgam_ProcStart(cl) : 0; }
static int proc_poll(ProcH p, int *code) { return amalgam_ProcPoll((void *)p, code); }          /* 0 running, 1 finished */
static void proc_kill(ProcH p) { amalgam_ProcKill((void *)p); }
#else
#define CURL_EXE "curl"
#define PSEP "/"
extern int fork(void);                                          /* POSIX; strict C99 headers do not declare them */
extern int execv(const char *, char *const[]);
extern int execvp(const char *, char *const[]);
extern int waitpid(int, int *, int);
extern int kill(int, int);
extern long readlink(const char *, char *, size_t);
extern int chmod(const char *, unsigned int);
extern void _exit(int);
ProcH proc_spawn(char *const argv[])
{
    int pid = fork();
    if (pid == 0) { execvp(argv[0], argv); _exit(127); }          /* 127: the program could not be started */
    return pid > 0 ? (ProcH)pid : 0;
}
static int proc_poll(ProcH p, int *code)
{
    int st = 0, r = waitpid((int)p, &st, 1);                      /* WNOHANG */
    if (r == 0) return 0;
    *code = r < 0 ? 1 : (st & 0x7f) ? 128 + (st & 0x7f) : (st >> 8) & 0xff;
    return 1;
}
static void proc_kill(ProcH p) { int st; kill((int)p, 15); waitpid((int)p, &st, 0); }
#endif

/* the folder of a path (the separators are a parameter so that both kinds can be tested); false if there is no folder part */
bool path_dir_seps(const char *p, char *dir, size_t n, const char *seps)
{
    const char *cut = NULL, *q;
    size_t k;
    for (q = p; *q; q++) if (strchr(seps, *q)) cut = q;
    if (!cut) return false;
    k = (size_t)(cut - p);
    if (k == 0) k = 1;                                            /* "/file": the folder is "/" */
    if (k >= n) return false;
    memcpy(dir, p, k); dir[k] = 0;
    return true;
}
static bool path_dir(const char *p, char *dir, size_t n)
{
#if defined(_WIN32)
    return path_dir_seps(p, dir, n, "/\\");
#else
    return path_dir_seps(p, dir, n, "/");
#endif
}
static bool file_exists(const char *p) { FILE *f = fopen(p, "rb"); if (f) fclose(f); return f != NULL; }
static size_t read_file(const char *p, char *buf, size_t cap)
{
    FILE *f = fopen(p, "rb");
    size_t n;
    if (!f) { buf[0] = 0; return 0; }
    n = fread(buf, 1, cap - 1, f);
    fclose(f);
    buf[n] = 0;
    return n;
}
static const char *tmp_dir(void)
{
    static const char *const V[] = { "UMLEC_TMP", "XDG_RUNTIME_DIR", "TMPDIR", "TEMP", "TMP" };
    unsigned i;
    for (i = 0; i < sizeof V/sizeof V[0]; i++) { const char *d = getenv(V[i]); if (d && *d) return d; }
    return "/tmp";
}
/* an empty file with a name that did not exist yet, in the temporary folder */
static bool tmp_file(const char *ext, char *out, size_t n)
{
    int k;
    for (k = 0; k < 20; k++) {
        FILE *f;
        snprintf(out, n, "%s%sumlec-%ld-%d.%s", tmp_dir(), PSEP, (long)time(NULL), ++upd_asked, ext);
        if (file_exists(out)) continue;
        f = fopen(out, "wb");
        if (!f) return false;
        fclose(f);
        return true;
    }
    return false;
}

/* the HTTP status in the headers that curl wrote (-D): the LAST status line counts (redirects, "100 Continue"); 0 if there is none.
 * A status line STARTS a line: "Server: BaseHTTP/0.6" contains "HTTP/" as well. */
int http_status(const char *head)
{
    const char *line;
    int http = 0;
    for (line = head; line && *line; line = strchr(line, '\n') ? strchr(line, '\n') + 1 : NULL)
        if (!strncmp(line, "HTTP/", 5) && strchr(line, ' ')) http = atoi(strchr(line, ' ') + 1);
    return http;
}

/* ---- the check ---- */
static char upd_out[256*1024];                                /* curl's answer: the body, a newline and the HTTP code (see upd_classify) */
static ProcH upd_proc = 0;
static char upd_hdr[1100], upd_body[1100];
void upd_start(bool user)
{
    const char *url = getenv("UMLEC_UPDATE_URL");
    char full[700], ua[48];
    char *av[16];
    int i = 0;
    if (upd_state == UPD_CHECKING) return;
    if (!url || !*url) url = UPDATE_API;
    /* GitHub may answer from its cache for up to 60 s ("cache-control: max-age=60"): a release that was just marked "Latest" would not
     * show yet. A different address every time (?t=...) is never in that cache. */
    snprintf(full, sizeof full, "%s%ct=%ld-%d", url, strchr(url, '?') ? '&' : '?', (long)time(NULL), ++upd_asked);
    snprintf(ua, sizeof ua, "umlec/%s", UMLEC_VERSION);
    if (!tmp_file("hdr", upd_hdr, sizeof upd_hdr) || !tmp_file("json", upd_body, sizeof upd_body)) {
        remove(upd_hdr);
        upd_state = UPD_OFFLINE; snprintf(upd_why, sizeof upd_why, "no temporary file could be made");
        return;
    }
    av[i++] = CURL_EXE; av[i++] = "-sS"; av[i++] = "-m"; av[i++] = "10"; av[i++] = "-A"; av[i++] = ua;
    av[i++] = "-H"; av[i++] = "Accept: application/vnd.github+json"; av[i++] = "-D"; av[i++] = upd_hdr; av[i++] = "-o"; av[i++] = upd_body;
    av[i++] = full; av[i] = NULL;
    upd_proc = proc_spawn(av);
    if (!upd_proc) {
        remove(upd_hdr); remove(upd_body);
        upd_state = UPD_OFFLINE; snprintf(upd_why, sizeof upd_why, "the program curl is not installed");
        return;
    }
    upd_state = UPD_CHECKING;
    TRACE("update.start", "user=%d", user ? 1 : 0);
}

/* ---- the installation: download -> check -> install -> restart (Linux and Windows, x86-64; elsewhere the wizard opens the download page) ----
 * The program's own file is replaced by a rename: the new file is written next to it (<program>.new). Linux allows to rename over the
 * file of a running program; Windows does not, but it allows to rename the running file ASIDE (<program>.old, deleted at the next start)
 * and the new one takes its place. curl runs as a child process (no shell), so Cancel really stops it; the progress is the size of
 * the half-written file. Nothing is installed unless its SHA-256 equals the one in the release's SHA256SUMS (that protects against a
 * damaged download, not against a release that was tampered with on GitHub itself).
 * Test hooks (Linux behaving like Windows, so that the Windows way is tested here): UMLEC_INSTALL_TARGET replaces the program's own path
 * (the tests must never replace a real program), UMLEC_INSTALL_ASIDE = rename aside, UMLEC_RESTART_SPAWN = start the new program as a
 * new process instead of exec. */
DlState dl_state = DL_IDLE;
bool dl_ok = false;                       /* this release has a file for this system and the program's folder can be written */
static char dl_bin_url[420], dl_sums_url[420], dl_new[1040], dl_sums[1040], dl_hash[65];
char dl_target[1024], dl_msg[160], dl_note[120];     /* where the program is, the failure, the note */
long dl_size = 0, dl_got = 0;
static ProcH dl_proc = 0;
#define UPD_RELEASE_URL "https://github.com/bartgeier/umlec/releases/download/"
static bool upd_url_allowed(const char *u)
{
    const char *hook = getenv("UMLEC_UPDATE_URL");
    const char *p;
    for (p = u; *p; p++) if (*p == '\'' || *p == '\\' || *p == '`' || *p == '$' || *p == '\n' || *p == '\r' || *p == '"' || *p == ' ') return false;
    if (!strncmp(u, UPD_RELEASE_URL, strlen(UPD_RELEASE_URL))) return true;
    return hook && *hook && !strncmp(u, "http://127.0.0.1:", 17);                      /* the tests' own little server */
}
static bool hook_set(const char *name) { const char *e = getenv(name); return e && *e; }
static bool inst_aside(void)  { return hook_set("UMLEC_INSTALL_ASIDE")  || (
#if defined(_WIN32)
    true
#else
    false
#endif
    ); }
bool restart_spawn(void) { return hook_set("UMLEC_RESTART_SPAWN") || (
#if defined(_WIN32)
    true
#else
    false
#endif
    ); }
#if defined(UPD_ASSET)
/* the path of the program that is replaced: the running one (or the test hook), and the names next to it */
static bool dl_own_path(void)
{
    const char *o = getenv("UMLEC_INSTALL_TARGET");
    if (o && *o) snprintf(dl_target, sizeof dl_target, "%s", o);
    else {
#if defined(_WIN32)
        if (!amalgam_ExePath(dl_target, sizeof dl_target)) return false;
#else
        long n = readlink("/proc/self/exe", dl_target, sizeof dl_target - 1);
        if (n <= 0) return false;
        dl_target[n] = 0;
#endif
    }
    snprintf(dl_new, sizeof dl_new, "%s.new", dl_target);
    snprintf(dl_sums, sizeof dl_sums, "%s.sums", dl_target);
    return true;
}
/* can a file be made in this folder? (tried for real: it also covers permissions and read-only folders) */
static bool dir_writable(const char *dir)
{
    char f[1100];
    FILE *fp;
    int k;
    for (k = 0; k < 20; k++) {
        snprintf(f, sizeof f, "%s%s.umlec-write-test-%d", dir, PSEP, k);
        if (file_exists(f)) continue;
        fp = fopen(f, "wb");
        if (!fp) return false;
        fclose(fp); remove(f);
        return true;
    }
    return false;
}
static bool dl_find_target(void)
{
    char dir[1024];
    if (!dl_own_path() || !path_dir(dl_target, dir, sizeof dir)) return false;
    if (!dir_writable(dir)) { snprintf(dl_note, sizeof dl_note, "umlec cannot replace itself here: its folder is not writable."); return false; }
    return true;
}
/* at the start: a program that was renamed aside by the last update is not needed any more */
void dl_cleanup_old(void)
{
    char old[1100];
    if (!inst_aside() || !dl_own_path()) return;
    snprintf(old, sizeof old, "%s.old", dl_target);
    if (remove(old) == 0) TRACE("update.cleanup", "removed=%s", tq(old));
}
/* GitHub's answer for a newer release: is there a file for this system, and may it be installed? */
static void dl_prepare(const char *body)
{
    long other = 0;
    dl_ok = false; dl_note[0] = 0;
    if (!json_asset(body, UPD_ASSET, dl_bin_url, sizeof dl_bin_url, &dl_size)) return;
    if (!json_asset(body, "SHA256SUMS", dl_sums_url, sizeof dl_sums_url, &other)) return;
    if (!upd_url_allowed(dl_bin_url) || !upd_url_allowed(dl_sums_url)) return;
    dl_ok = dl_find_target();
}
static ProcH dl_spawn(const char *url, const char *out)
{
    const char *hook = getenv("UMLEC_UPDATE_URL");
    char ua[48], *av[20];
    int i = 0;
    snprintf(ua, sizeof ua, "umlec/%s", UMLEC_VERSION);
    av[i++] = CURL_EXE; av[i++] = "-sS"; av[i++] = "-f"; av[i++] = "-L";
    av[i++] = "--proto"; av[i++] = (hook && *hook) ? "=http,https" : "=https";
    av[i++] = "--proto-redir"; av[i++] = (hook && *hook) ? "=http,https" : "=https";
    av[i++] = "-m"; av[i++] = "900"; av[i++] = "-A"; av[i++] = ua;
    av[i++] = "-o"; av[i++] = (char *)out; av[i++] = (char *)url; av[i] = NULL;
    return proc_spawn(av);
}
static long dl_file_size(const char *p)
{
    FILE *f = fopen(p, "rb");
    long n;
    if (!f) return 0;
    fseek(f, 0, SEEK_END); n = ftell(f); fclose(f);
    return n;
}
static void dl_fail(const char *msg)
{
    dl_state = DL_FAILED;
    snprintf(dl_msg, sizeof dl_msg, "%s", msg);
    remove(dl_new); remove(dl_sums);
    TRACE("update.download", "failed why=%s", tq(msg));
    dirty = true;
}
/* a failure with the step and the system's own reason: "<step>: <reason>" (the reason is read FIRST, before anything else can change it) */
static void dl_fail_why(const char *step, int err)
{
    char m[160];
    snprintf(m, sizeof m, "%s: %s", step, strerror(err));
    dl_fail(m);
}
void dl_start(void)
{
    dl_msg[0] = 0; dl_got = 0; dl_hash[0] = 0;
    remove(dl_new); remove(dl_sums);
    dl_proc = dl_spawn(dl_sums_url, dl_sums);
    if (!dl_proc) { dl_fail("the program curl is not installed"); return; }
    dl_state = DL_SUMS;
    TRACE("update.download", "start file=%s", tq(UPD_ASSET));
    dirty = true;
}
/* every frame: follow the child process, and take the next step when it has finished */
void dl_poll(void)
{
    int code = 0;
    if (dl_state != DL_SUMS && dl_state != DL_BIN) return;
    if (!proc_poll(dl_proc, &code)) {
        if (dl_state == DL_BIN) { long g = dl_file_size(dl_new); if (g != dl_got) { dl_got = g; dirty = true; } }
        return;
    }
    dl_proc = 0;
    if (code != 0) {
        dl_fail(code == 127 ? "the program curl is not installed" : dl_state == DL_SUMS ? "the checksum file could not be downloaded" : "the download failed");
        return;
    }
    if (dl_state == DL_SUMS) {
        char text[16384];
        read_file(dl_sums, text, sizeof text);
        if (!sums_find(text, UPD_ASSET, dl_hash)) { dl_fail("the release has no checksum for this file"); return; }
        dl_proc = dl_spawn(dl_bin_url, dl_new);
        if (!dl_proc) { dl_fail("the program curl is not installed"); return; }
        dl_state = DL_BIN; dl_got = 0;
    } else {
        char hex[65];
        if (!sha256_file(dl_new, hex) || strcmp(hex, dl_hash)) { dl_fail("the downloaded file is damaged (wrong checksum); it was deleted"); return; }
        remove(dl_sums);
        dl_state = DL_READY;
        TRACE("update.download", "ready sha256=%s", hex);
    }
    dirty = true;
}
/* Cancel / close: stop a running download and delete what it left (an installed update stays installed) */
void dl_cancel(void)
{
    if (dl_proc) { proc_kill(dl_proc); dl_proc = 0; }
    if (dl_state != DL_INSTALLED && dl_state != DL_IDLE) { remove(dl_new); remove(dl_sums); dl_state = DL_IDLE; TRACE("update.download", "cancelled"); }
}
void dl_install(void)
{
    char old[1100];
#if !defined(_WIN32)
    if (chmod(dl_new, 0755) != 0) { dl_fail_why("could not make the new program executable", errno); return; }
#endif
    if (inst_aside()) {                                           /* Windows: the running file is renamed aside, then the new one takes its place */
        snprintf(old, sizeof old, "%s.old", dl_target);
        remove(old);
        if (rename(dl_target, old) != 0) { dl_fail_why("could not move the running program aside", errno); return; }
        if (rename(dl_new, dl_target) != 0) { int e = errno; rename(old, dl_target); dl_fail_why("could not put the new program in place", e); return; }
    } else if (rename(dl_new, dl_target) != 0) { dl_fail_why("could not replace the program", errno); return; }
    dl_state = DL_INSTALLED;
    TRACE("update.install", "ok target=%s aside=%d", tq(dl_target), inst_aside() ? 1 : 0);
    dirty = true;
}
#else
static void dl_prepare(const char *body) { (void)body; dl_ok = false; }
void dl_cleanup_old(void) {}
void dl_start(void) {}
void dl_poll(void) {}
void dl_cancel(void) {}
void dl_install(void) {}
#endif

/* every frame: pick up the result of the check */
void upd_poll(void)
{
    int code = 0;
    if (upd_state == UPD_CHECKING && proc_poll(upd_proc, &code)) {
        char head[2048];
        int http;
        size_t n;
        upd_proc = 0;
        read_file(upd_hdr, head, sizeof head);
        http = http_status(head);
        n = read_file(upd_body, upd_out, sizeof upd_out - 16);
        remove(upd_hdr); remove(upd_body);
        if (code == 0 && http > 0) snprintf(upd_out + n, 16, "\n%d", http);
        else if (code == 127) snprintf(upd_out, sizeof upd_out, "sh: curl: not found");
        else if (code == 6 || code == 7 || code == 28) snprintf(upd_out, sizeof upd_out, "curl: (%d) failed", code);
        else snprintf(upd_out, sizeof upd_out, "curl failed (code %d)", code);
        upd_state = upd_classify(upd_out, upd_latest, sizeof upd_latest, upd_why, sizeof upd_why);
        if (upd_state == UPD_AVAILABLE) dl_prepare(upd_out); else dl_ok = false;
        TRACE("update.state", "state=%s latest=%s why=%s", upd_state_name(), tq(upd_latest), tq(upd_why));
        dirty = true;
    }
}
/* the program ends: nothing may be left behind */
void upd_cleanup(void)
{
    if (upd_proc) { proc_kill(upd_proc); upd_proc = 0; remove(upd_hdr); remove(upd_body); }
    dl_cancel();
}

/* The new program takes over: Windows starts it as a new process with the same arguments, elsewhere it replaces this one (exec). Called at the very end. */
void dl_exec_new(int argc, char **argv)
{
#if defined(UPD_ASSET)
    TRACE("update.restart", "%s target=%s", restart_spawn() ? "spawn" : "exec", tq(dl_target));
    if (trace_f) fflush(trace_f);
    if (restart_spawn()) {
        char *av[64];
        int i, n = 0;
        av[n++] = dl_target;
        for (i = 1; i < argc && n < 62; i++) av[n++] = argv[i];
        av[n] = NULL;
        proc_spawn(av);
    }
#if !defined(_WIN32)
    else execv(dl_target, argv);
#endif
#else
    (void)argc; (void)argv;
#endif
}
