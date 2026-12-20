/* main_umlec.c -- umlec: a small native UMLet-style UML editor.
 * (The single-file distribution dist/umlec.c is GENERATED from this file by tools/make_single.py; never edit that one.)
 * C99, raylib (amalgamated) + raygui.  See DESIGN.md.
 *
 * Reads/writes UMLet .uxf files (element ids, coordinates, panel_attributes,
 * additional_attributes).  Written from the file format and observable
 * behaviour only; no UMLet source code is used.
 *
 * Usage: umlec [file.uxf ...] [--line-width N] [--trace FILE|-] [--frames N] [--shot out.png] [--bench] [--version] [--check-updates] [--no-update-check]
 */
#include "../amalgam/raylib_amalgam.h"
#define RAYGUI_IMPLEMENTATION
#if defined(__GNUC__)                  /* raygui is third-party code: keep its unused-parameter / unused-function warnings out of our -Wall -Wextra build */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#include "../amalgam/raygui.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
#include "font_data.h"                  /* "cUmlet Sans / Serif / Mono": Liberation subsets, SIL OFL 1.1 (see assets/) */

#include <errno.h>
#include <ctype.h>
#include <signal.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef UMLEC_VERSION
#define UMLEC_VERSION "0.1.10"   /* a release build sets it to its git tag without the "v" (-DUMLEC_VERSION=\"0.2.0\") */
#endif
#define PI_F      3.14159265f
#define GRID      10.0f
#define TOOL_H    44            /* toolbar height (px) */
#define TAB_H     28            /* tab bar height (px), directly below the toolbar */
#define TB_H      (TOOL_H + TAB_H)   /* everything above the canvas */
#define PANEL_W   320           /* properties panel width (px) */
#define FONT_W    17.0f         /* element font size (world units): calibrated against UMLet's own export (same text is 1.33x wider than at 13) */
#define LINE_H    15.4f         /* element line pitch (world units): UMLet's lines are closer together than the font size suggests */
#define ED_FS     20.0f         /* editor font size (px) */
#define ED_LH     24.0f         /* editor line height (px) */
#define ZMIN      0.05f
#define ZMAX      4.0f
#define LOD_TEXT  0.40f         /* below this zoom, element text is not drawn */

/* ------------------------------------------------------------------ model */

typedef enum { K_BOX, K_NOTE, K_REL } Kind;
typedef enum { SH_RECT, SH_ELLIPSE, SH_ROUND, SH_NONE, SH_ACTOR, SH_SPECIAL } Shape;
typedef enum { ST_NONE, ST_INITIAL, ST_FINAL, ST_DECISION, ST_TERMINATION, ST_FLOWFINAL, ST_HISTORY, ST_HISTORY_DEEP } SpecialType;
typedef struct { float x, y; } Pt;
typedef struct { int off, len; unsigned char divider, underline, bold, italic; } Ln;

typedef struct {
    char id[40];                 /* UMLet element id, preserved on save */
    Kind kind;
    Shape shape;
    float x, y, w, h;            /* world units (UMLet zoom 100%) */
    char *text; int tlen, tcap;  /* panel_attributes */
    char *extra;                 /* additional_attributes (non-relations, kept raw) */
    Pt *pts; int npts;           /* relations: points relative to (x,y) */
    bool sel;
    unsigned uid;                /* stable identity for undo/redo (never reused, not saved in .uxf) */
    unsigned z;                  /* stacking inside a layer: higher = on top. UMLet files list elements top-first. */
    /* parsed from text (cache) */
    bool parsed;
    Ln *ln; int nln;
    Color fg, bg;
    bool hasbg, classHeader;
    unsigned char dashed;        /* line style, UMLet's lt=: 0 solid, 1 dashed (.), 2 dotted (..) */
    int layer;                   /* UMLet `layer=`: higher layers are drawn on top (default 0, arrows 1) */
    int stype;                   /* SpecialType, from `type=` of UMLSpecialState */
    float lw;
    int halign;                  /* 0 left, 1 center, 2 right */
    bool wrap;                   /* style=wordwrap: long lines are wrapped at the width of the element (UMLet) */
    bool halign_set;             /* halign= was given: it then holds for the whole element (otherwise states and classes switch to left after the first `--`) */
    int valign;                  /* 0 top, 1 center, 2 bottom (UMLet: states / use cases default to center, the rest to top) */
    int etx_off[4], etx_len[4];  /* relation end texts m1 m2 r1 r2: where the value is in `text` (len 0 = none) */
    short epx[5], epy[5];        /* their displacements (m1pos= m2pos= r1pos= r2pos=) and that of the middle text (cpos=) */
    unsigned char cbase;         /* cbase= for the middle text: 1 up, 2 down, 4 right, 8 left */
    int ltok, rtok;              /* relation end symbols: 0 none,1 open,2 hollow tri,3 filled tri,4 hollow dia,5 filled dia */
} Elem;

static Elem *E;
static int nE, capE;
static unsigned uid_counter = 0;
static unsigned z_counter = 0;
/* The "file settings": UMLet's <help_text> section - free text stored in the diagram file (it can hold lines such as
 * fontfamily= / fontsize= and notes). Shown and edited in the Properties box while nothing is selected. It is kept in an Elem
 * only so that the text editor works on it unchanged; it is never part of E[] and never drawn on the sheet. */
#define HELP_UID 0xFFFFFFFFu
/* Shown when a diagram has no <help_text> (UMLet's rule): comment lines to uncomment, one per choice. Unchanged, it is not saved. */
#define SETTINGS_DEFAULT "// fontsize=14\n// fontfamily=SansSerif\n// fontfamily=Serif\n// fontfamily=Monospaced"
static Elem help;
static struct { float x, y, zoom; } cam = { 0, 0, 1 };

static char cur_path[1024] = "";
static bool title_dirty = true;       /* window title needs refreshing */
static bool autofit = false;          /* keep the whole diagram in view when the window resizes */
static double ui_now = 0;             /* time of the current frame (set by main; 0 in the unit tests) */
static bool modified = false;
static unsigned rev = 0;               /* bumped on every document change; undo commits when it moved */
enum { UC_ACTION, UC_TYPE, UC_NUDGE }; /* undo step kinds: a burst of typing, or of arrow-key nudges, merges into one step */
static int pending_kind = UC_ACTION;
static bool type_break_after = false;  /* the last typed character ended a word: the NEXT typing starts a new undo step */
static bool break_next = false;
static bool order_dirty = true;        /* the layer-sorted draw order must be rebuilt */
static void touch(void) { modified = true; rev++; order_dirty = true; }
static bool dirty = true;        /* scene needs re-render */
static int vis_count = 0;
static char status[160] = "";
static double status_until = 0;

static void *xrealloc(void *p, size_t n)
{
    void *q = realloc(p, n ? n : 1);
    if (!q) { fprintf(stderr, "out of memory\n"); exit(1); }
    return q;
}
static char *xstrndup(const char *s, size_t n)
{
    char *r = xrealloc(NULL, n + 1);
    memcpy(r, s, n); r[n] = 0;
    return r;
}
static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
static float snap(float v) { return roundf(v/GRID)*GRID; }
/* ---- tracing (--trace FILE, "-" = stderr): one line for every decision the program takes ----
 *      <seconds> <event> key=value ...      Off unless asked for; then TRACE() costs one test of a pointer.
 * For bug reports and for the UI tests. It contains file paths and pieces of diagram text. */
static FILE *trace_f = NULL;
#if defined(__GNUC__)
__attribute__((format(printf, 2, 3)))
#endif
static void trace_line(const char *event, const char *fmt, ...)
{
    va_list ap;
    if (!trace_f) return;
    fprintf(trace_f, "%9.3f %-16s ", ui_now, event);
    va_start(ap, fmt); vfprintf(trace_f, fmt, ap); va_end(ap);
    fputc('\n', trace_f);
    fflush(trace_f);                                    /* the last lines matter most when something goes wrong */
}
#define TRACE(...) do { if (trace_f) trace_line(__VA_ARGS__); } while (0)
/* a string as a quoted one-line value, long ones cut; several may be used in one TRACE() */
static const char *tq(const char *s)
{
    static char buf[4][200]; static int k = 0;
    char *o = buf[k = (k + 1) % 4]; int n = 0, i;
    o[n++] = '"';
    for (i = 0; s && s[i] && n < 150; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '\n' || c == '\r' || c == '\t') { o[n++] = '\\'; o[n++] = c == '\n' ? 'n' : c == '\r' ? 'r' : 't'; }
        else if (c == '"' || c == '\\') { o[n++] = '\\'; o[n++] = (char)c; }
        else o[n++] = (char)c;
    }
    if (s && s[i]) { while (n > 1 && ((unsigned char)o[n - 1] & 0xC0) == 0x80) n--; if (n > 1 && (unsigned char)o[n - 1] >= 0xC0) n--; o[n++] = '.'; o[n++] = '.'; o[n++] = '.'; }
    o[n++] = '"'; o[n] = 0;
    return o;
}
static void set_status(const char *msg)
{
    snprintf(status, sizeof status, "%.*s", (int)sizeof status - 1, msg);
    status_until = ui_now + 4.0;
    TRACE("status", "msg=%s", tq(msg));
}

/* true if `t` looks like diagram text produced by Copy (or a .uxf file's contents) */
static bool clip_has_diagram(const char *t) { return t && strstr(t, "<diagram") && strstr(t, "<element>"); }

/* ---- text buffer of an element ---- */
static void text_set(Elem *e, const char *s, int n)
{
    if (n + 1 > e->tcap) { e->tcap = n + 17; e->text = xrealloc(e->text, e->tcap); }
    memcpy(e->text, s, n); e->text[n] = 0; e->tlen = n; e->parsed = false;
}
static void text_insert(Elem *e, int pos, const char *s, int n)
{
    if (e->tlen + n + 1 > e->tcap) { e->tcap = (e->tlen + n + 1)*2; e->text = xrealloc(e->text, e->tcap); }
    memmove(e->text + pos + n, e->text + pos, e->tlen - pos + 1);
    memcpy(e->text + pos, s, n);
    e->tlen += n; e->parsed = false;
}
static void text_remove(Elem *e, int pos, int n)
{
    memmove(e->text + pos, e->text + pos + n, e->tlen - pos - n + 1);
    e->tlen -= n; e->parsed = false;
}

static Elem *help_doc(void)
{
    if (!help.text) { text_set(&help, SETTINGS_DEFAULT, (int)strlen(SETTINGS_DEFAULT)); help.uid = HELP_UID; }
    return &help;
}

/* ---- element lifecycle ---- */
static void classify(Elem *e)
{
    e->kind = K_BOX; e->shape = SH_RECT;
    if (!strcmp(e->id, "Relation")) e->kind = K_REL;
    else if (!strcmp(e->id, "UMLNote")) e->kind = K_NOTE;
    else if (!strcmp(e->id, "UMLUseCase")) e->shape = SH_ELLIPSE;
    else if (!strcmp(e->id, "UMLState")) e->shape = SH_ROUND;
    else if (!strcmp(e->id, "Text")) e->shape = SH_NONE;
    else if (!strcmp(e->id, "UMLActor")) e->shape = SH_ACTOR;
    else if (!strcmp(e->id, "UMLSpecialState")) e->shape = SH_SPECIAL;
    e->classHeader = !strcmp(e->id, "UMLClass");
}

static int elem_add(const char *id, float x, float y, float w, float h, const char *txt, int tlen)
{
    Elem *e;
    if (tlen < 0) tlen = (int)strlen(txt);                       /* -1: a NUL-terminated string */
    while (tlen > 0 && txt[tlen - 1] == '\0') tlen--;            /* a length that counts the terminating NUL must not leave one inside the text */
    if (nE == capE) { capE = capE ? capE*2 : 256; E = xrealloc(E, capE*sizeof(Elem)); }
    e = &E[nE];
    memset(e, 0, sizeof *e);
    snprintf(e->id, sizeof e->id, "%s", id);
    e->x = x; e->y = y; e->w = w; e->h = h;
    classify(e);
    order_dirty = true;
    e->uid = ++uid_counter;
    e->z = ++z_counter;                           /* new elements go on top */
    text_set(e, txt, tlen);
    return nE++;
}

static void elem_free(Elem *e)
{
    free(e->text); free(e->extra); free(e->ln); free(e->pts);
}
static void clear_all(void)
{
    int i;
    order_dirty = true;
    for (i = 0; i < nE; i++) elem_free(&E[i]);
    nE = 0;
    if (help.text) text_set(&help, SETTINGS_DEFAULT, (int)strlen(SETTINGS_DEFAULT));
}

static void parse_pts(Elem *e, const char *s)
{
    int cnt = 0; const char *p = s;
    float v[256];
    while (*p && cnt < 256) {
        char *end;
        v[cnt++] = (float)strtod(p, &end);
        if (end == p) break;
        p = end; if (*p == ';') p++;
    }
    e->npts = cnt/2;
    free(e->pts);
    e->pts = xrealloc(NULL, (e->npts ? e->npts : 1)*sizeof(Pt));
    for (cnt = 0; cnt < e->npts; cnt++) { e->pts[cnt].x = v[2*cnt]; e->pts[cnt].y = v[2*cnt + 1]; }
    if (e->npts < 2) {        /* make sure a relation always has a line */
        e->npts = 2;
        e->pts = xrealloc(e->pts, 2*sizeof(Pt));
        e->pts[0] = (Pt){ 10, e->h/2 }; e->pts[1] = (Pt){ e->w - 10, e->h/2 };
    }
}

/* ---------------------------------------------------------- style parsing */

static const char *PROP_KEYS[] = {
    "lt", "bg", "fg", "lw", "type", "halign", "valign", "layer", "group", "transparency",
    "fontsize", "fontfamily", "customelement", "title", "tick", "symbol", "obj", "m1", "m2",
    "m1pos", "m2pos", "r1", "r2", "r1pos", "r2pos", "cpos", "cbase", "template", "colors", "style", "autoresize",
    NULL
};
static bool is_prop(const char *s, int n, int *keylen)
{
    int k, i;
    for (k = 0; k < n && ((s[k] >= 'a' && s[k] <= 'z') || (s[k] >= '0' && s[k] <= '9')); k++) {}
    if (k == 0 || k >= n || s[k] != '=') return false;
    for (i = 0; PROP_KEYS[i]; i++)
        if ((int)strlen(PROP_KEYS[i]) == k && !strncmp(PROP_KEYS[i], s, k)) { *keylen = k; return true; }
    return false;
}

/* UMLet colour names (the RGB values of its default theme).  Matching ignores case, underscores and quotes, so
 * light_gray, lightGray and LIGHT_GRAY are all the same colour.  "transparent" and "none" have alpha 0. */
static bool color_lookup(const char *s, int n, Color *out)
{
    static const struct { const char *name; Color c; } names[] = {
        {"black", {0,0,0,255}}, {"white", {255,255,255,255}}, {"red", {255,0,0,255}}, {"green", {0,255,0,255}},
        {"blue", {0,0,255,255}}, {"yellow", {255,255,0,255}}, {"magenta", {255,0,255,255}}, {"orange", {255,165,0,255}},
        {"cyan", {0,255,255,255}}, {"pink", {255,175,175,255}}, {"gray", {120,120,120,255}}, {"lightgray", {200,200,200,255}},
        {"darkgray", {70,70,70,255}}, {"transparent", {255,255,255,0}}, {"none", {255,255,255,0}}, {NULL, {0,0,0,0}}
    };
    char buf[32]; int i, o = 0;
    while (n > 0 && (s[0] == '\'' || s[0] == ' ')) { s++; n--; }
    while (n > 0 && (s[n - 1] == '\'' || s[n - 1] == ' ' || s[n - 1] == '\r')) n--;
    if (n >= 7 && s[0] == '#') {
        unsigned v = 0;
        for (i = 1; i < 7; i++) {
            char c = s[i]; int d = (c >= '0' && c <= '9') ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
            if (d < 0) return false;
            v = v*16 + (unsigned)d;
        }
        *out = (Color){ (unsigned char)(v >> 16), (unsigned char)(v >> 8), (unsigned char)v, 255 };
        return true;
    }
    for (i = 0; i < n && o < (int)sizeof buf - 1; i++) if (s[i] != '_') buf[o++] = (char)tolower((unsigned char)s[i]);
    buf[o] = '\0';
    for (i = 0; names[i].name; i++) if (!strcmp(names[i].name, buf)) { *out = names[i].c; return true; }
    return false;
}
static void parse_lt(Elem *e, const char *s, int n)
{
    int i0 = -1, i1 = -1, i, cl = 0, cr = 0;
    if (n > 0 && s[0] == '\'') { s++; n--; }
    if (n > 0 && s[n - 1] == '\'') n--;
    for (i = 0; i < n; i++) if (s[i] == '-' || s[i] == '.' || s[i] == '=') { if (i0 < 0) i0 = i; i1 = i; }
    if (i0 < 0) return;
    e->dashed = s[i0] != '.' ? 0 : (i0 + 1 < n && s[i0 + 1] == '.') ? 2 : 1;           /* -   .   .. */
    for (i = 0; i < i0; i++) { if (s[i] == '<') cl++; else { cl = 0; break; } }
    for (i = i1 + 1; i < n; i++) { if (s[i] == '>') cr++; else { cr = 0; break; } }
    e->ltok = cl > 5 ? 5 : cl;
    e->rtok = cr > 5 ? 5 : cr;
}

static void parse_style(Elem *e)
{
    const char *p = e->text;
    int lines = 1, section = 0;
    Color bg_c;                                                 /* background as UMLet builds it: colour + alpha */
    int bg_alpha;
    bool bg_default;                                            /* still the untouched default (transparent white)? */
    (void)section;
    for (const char *q = e->text; *q; q++) if (*q == '\n') lines++;
    free(e->ln);
    e->ln = xrealloc(NULL, lines*sizeof(Ln));
    e->nln = 0;
    e->fg = BLACK; e->bg = WHITE; e->hasbg = false; e->dashed = 0; e->lw = 1;
    e->layer = (e->kind == K_REL) ? 1 : 0;                       /* arrows default to layer 1, everything else to 0 */
    bg_c = WHITE; bg_alpha = 0; bg_default = true;
    e->ltok = e->rtok = 0; e->stype = ST_NONE;
    memset(e->etx_off, 0, sizeof e->etx_off); memset(e->etx_len, 0, sizeof e->etx_len); memset(e->epx, 0, sizeof e->epx); memset(e->epy, 0, sizeof e->epy); e->cbase = 0;
    e->halign = (e->shape == SH_ELLIPSE || e->shape == SH_ROUND) ? 1 : 0;
    e->valign = (e->shape == SH_ELLIPSE || e->shape == SH_ROUND) ? 1 : 0;
    e->halign_set = false;
    e->wrap = false;

    for (;;) {
        const char *nl = strchr(p, '\n');
        int len = nl ? (int)(nl - p) : (int)strlen(p), kl;
        if (len > 0 && p[len - 1] == '\r') len--;
        if (len >= 2 && p[0] == '/' && p[1] == '/') {
            /* comment line: not shown */
        } else if (is_prop(p, len, &kl)) {
            const char *v = p + kl + 1; int vl = len - kl - 1;
            if (!strncmp(p, "lt", kl) && kl == 2) { if (e->kind == K_REL) parse_lt(e, v, vl); else e->dashed = (vl > 0 && v[0] == '.') ? (vl > 1 && v[1] == '.' ? 2 : 1) : 0; }
            else if (kl == 2 && !strncmp(p, "bg", 2)) {
                /* UMLet: a background colour set on the default background gets alpha 125/255; if the background was already
                 * changed (e.g. by transparency=) its alpha is kept, so the order of bg= and transparency= does not matter */
                Color c;
                if (color_lookup(v, vl, &c)) {
                    int a = bg_default ? 125 : bg_alpha;
                    if (c.a == 0) a = 0;                                       /* bg=transparent / none */
                    bg_c = c; bg_alpha = a; bg_default = false;
                } else { bg_c = WHITE; bg_alpha = 0; bg_default = true; }      /* unknown colour: back to the default */
            }
            else if (kl == 12 && !strncmp(p, "transparency", 12)) {
                int t = atoi(v);                                               /* percent: 0 = opaque (even without bg= : opaque white) */
                if (t >= 0 && t <= 100 && vl > 0) { bg_alpha = (int)(255.0 - t*2.55); bg_default = false; }
            }
            else if (kl == 5 && !strncmp(p, "layer", 5)) { if (vl > 0) e->layer = atoi(v); }
            else if (kl == 5 && !strncmp(p, "style", 5)) { e->wrap = e->kind != K_REL && vl >= 8 && !strncmp(v, "wordwrap", 8); }      /* autoresize / noresize are not supported yet */
            else if (e->kind == K_REL && kl == 2 && (p[0] == 'm' || p[0] == 'r') && (p[1] == '1' || p[1] == '2')) {          /* end texts */
                int slot = (p[0] == 'r' ? 2 : 0) + (p[1] - '1');
                e->etx_off[slot] = (int)(v - e->text); e->etx_len[slot] = vl;
            }
            else if (e->kind == K_REL && ((kl == 5 && p[2] == 'p') || (kl == 4 && p[0] == 'c')) && !strncmp(p + kl - 3, "pos", 3)) {   /* m1pos= ... cpos= : "dx,dy", at most 200 */
                int slot = kl == 4 ? 4 : (p[0] == 'r' ? 2 : 0) + (p[1] - '1');
                int dx = atoi(v); const char *cm = memchr(v, ',', (size_t)vl);
                if (cm && abs(dx) <= 200 && abs(atoi(cm + 1)) <= 200) { e->epx[slot] = (short)dx; e->epy[slot] = (short)atoi(cm + 1); }
            }
            else if (e->kind == K_REL && kl == 5 && !strncmp(p, "cbase", 5)) {                                              /* u d r l, at most two, no opposite pairs */
                int k2; unsigned char m = 0;
                for (k2 = 0; k2 < vl; k2++) m |= v[k2] == 'u' ? 1 : v[k2] == 'd' ? 2 : v[k2] == 'r' ? 4 : v[k2] == 'l' ? 8 : 0;
                if (!((m & 3) == 3) && !((m & 12) == 12)) e->cbase = m;
            }
            else if (kl == 2 && !strncmp(p, "fg", 2)) { Color c; e->fg = color_lookup(v, vl, &c) && c.a ? c : BLACK; }
            else if (kl == 2 && !strncmp(p, "lw", 2)) { e->lw = (float)atof(v); if (e->lw < 1) e->lw = 1; }
            else if (kl == 4 && !strncmp(p, "type", 4)) {
                if (!strncmp(v, "initial", 7)) e->stype = ST_INITIAL;
                else if (!strncmp(v, "final", 5)) e->stype = ST_FINAL;
                else if (!strncmp(v, "decision", 8)) e->stype = ST_DECISION;
                else if (!strncmp(v, "termination", 11)) e->stype = ST_TERMINATION;
                else if (!strncmp(v, "flow_final", 10)) e->stype = ST_FLOWFINAL;
                else if (!strncmp(v, "history_deep", 12)) e->stype = ST_HISTORY_DEEP;
                else if (!strncmp(v, "history", 7)) e->stype = ST_HISTORY;
            }
            else if (kl == 6 && !strncmp(p, "halign", 6)) { e->halign = !strncmp(v, "center", 6) ? 1 : (!strncmp(v, "right", 5) ? 2 : 0); e->halign_set = true; }
            else if (kl == 6 && !strncmp(p, "valign", 6)) { if (!strncmp(v, "top", 3)) e->valign = 0; else if (!strncmp(v, "center", 6)) e->valign = 1; else if (!strncmp(v, "bottom", 6)) e->valign = 2; }
        } else {
            Ln *l = &e->ln[e->nln++];
            l->off = (int)(p - e->text); l->len = len; l->divider = 0; l->underline = l->bold = l->italic = 0;
            if (len == 2 && p[0] == '-' && p[1] == '-') l->divider = 1;
            else {
                /* UMLet formats only WHOLE lines: a line that starts and ends with the same marker (_ underline, * bold,
                 * / italic) and has something in between gets that format; repeated, so /text/ inside *...* gives both.
                 * Markers in the middle of a line (a * b, char *p) are ordinary text. */
                int match = 1;
                while (match) {
                    match = 0;
                    if (l->len > 2 && e->text[l->off] == '_' && e->text[l->off + l->len - 1] == '_') { l->off++; l->len -= 2; l->underline = 1; match = 1; }
                    if (l->len > 2 && e->text[l->off] == '*' && e->text[l->off + l->len - 1] == '*') { l->off++; l->len -= 2; l->bold = 1; match = 1; }
                    if (l->len > 2 && e->text[l->off] == '/' && e->text[l->off + l->len - 1] == '/') { l->off++; l->len -= 2; l->italic = 1; match = 1; }
                }
            }
        }
        if (!nl) break;
        p = nl + 1;
    }
    e->bg = (Color){ bg_c.r, bg_c.g, bg_c.b, (unsigned char)bg_alpha };
    e->hasbg = bg_alpha > 0;
    e->parsed = true;
}
static void ensure(Elem *e) { if (!e->parsed) parse_style(e); }

static Rectangle elem_bounds(const Elem *e)
{
    if (e->kind == K_REL && e->npts > 0) {
        float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f; int i;
        for (i = 0; i < e->npts; i++) {
            float px = e->x + e->pts[i].x, py = e->y + e->pts[i].y;
            if (px < x0) x0 = px;
            if (px > x1) x1 = px;
            if (py < y0) y0 = py;
            if (py > y1) y1 = py;
        }
        return (Rectangle){ x0 - 8, y0 - 8, x1 - x0 + 16, y1 - y0 + 16 };
    }
    return (Rectangle){ e->x, e->y, e->w, e->h };
}

/* Recompute x,y,w,h and relative points of a relation from absolute points. */
/* Box used to decide whether an element must be drawn: arrow labels may extend well beyond the arrow itself. */
static Rectangle elem_cull_bounds(const Elem *e)
{
    Rectangle b = elem_bounds(e);
    if (e->kind == K_REL && (e->nln > 0 || e->etx_len[0] || e->etx_len[1] || e->etx_len[2] || e->etx_len[3])) { b.x -= 300; b.y -= 150; b.width += 600; b.height += 300; }
    return b;
}

static void rel_set_abs(Elem *e, const Pt *a, int n)
{
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f; int i;
    for (i = 0; i < n; i++) {
        if (a[i].x < x0) x0 = a[i].x;
        if (a[i].x > x1) x1 = a[i].x;
        if (a[i].y < y0) y0 = a[i].y;
        if (a[i].y > y1) y1 = a[i].y;
    }
    e->x = floorf(x0) - 10; e->y = floorf(y0) - 10;      /* integer origin: save rounds x,y,w,h */
    e->w = ceilf(x1) - floorf(x0) + 20; e->h = ceilf(y1) - floorf(y0) + 20;
    for (i = 0; i < n; i++) { e->pts[i].x = a[i].x - e->x; e->pts[i].y = a[i].y - e->y; }
}


/* ---- relation editing: points are stored relative to (e->x, e->y); these work on absolute world positions ---- */
#define REL_MAX_PTS 128
static Pt rel_abs_pt(const Elem *e, int i) { Pt p = { e->x + e->pts[i].x, e->y + e->pts[i].y }; return p; }

/* The spot of the square handle that moves the whole arrow: the middle of its longest segment. */
static Pt rel_mid(const Elem *e)
{
    int i, best = 0;
    float bl = -1;
    Pt a, b, m;
    for (i = 0; i + 1 < e->npts; i++) {
        float dx = e->pts[i + 1].x - e->pts[i].x, dy = e->pts[i + 1].y - e->pts[i].y, l = dx*dx + dy*dy;
        if (l > bl) { bl = l; best = i; }
    }
    a = rel_abs_pt(e, best); b = rel_abs_pt(e, best + 1);
    m.x = (a.x + b.x)/2; m.y = (a.y + b.y)/2;
    return m;
}

/* Insert a joint p between point k and point k+1. */
static bool rel_insert_point(Elem *e, int k, Pt p)
{
    Pt tmp[REL_MAX_PTS + 1];
    int i, n = e->npts;
    if (n < 2 || n >= REL_MAX_PTS || k < 0 || k > n - 2) return false;
    for (i = 0; i <= k; i++) tmp[i] = rel_abs_pt(e, i);
    tmp[k + 1] = p;
    for (i = k + 1; i < n; i++) tmp[i + 1] = rel_abs_pt(e, i);
    e->pts = xrealloc(e->pts, (size_t)(n + 1)*sizeof(Pt));
    e->npts = n + 1;
    rel_set_abs(e, tmp, n + 1);
    return true;
}

/* Remove a joint (never an end point; an arrow keeps at least two points). */
static bool rel_remove_point(Elem *e, int k)
{
    Pt tmp[REL_MAX_PTS + 1];
    int i, o = 0, n = e->npts;
    if (n <= 2 || k <= 0 || k >= n - 1 || n > REL_MAX_PTS + 1) return false;
    for (i = 0; i < n; i++) if (i != k) tmp[o++] = rel_abs_pt(e, i);
    e->npts = n - 1;
    rel_set_abs(e, tmp, n - 1);
    return true;
}

/* ------------------------------------------------------------ view helpers */

static float sxf(float wx) { return (wx - cam.x)*cam.zoom; }
static float syf(float wy) { return (wy - cam.y)*cam.zoom; }
static Vector2 to_world(Vector2 s) { return (Vector2){ s.x/cam.zoom + cam.x, s.y/cam.zoom + cam.y }; }

static Rectangle elem_extent(Elem *e);
static void fit_all(int W, int H)
{
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f, aw, ah, z; int i;
    if (!nE) { cam.x = -40; cam.y = -(float)TB_H/1 - 40; cam.zoom = 1; dirty = true; return; }
    for (i = 0; i < nE; i++) {
        Rectangle b = elem_extent(&E[i]);
        if (b.x < x0) x0 = b.x;
        if (b.y < y0) y0 = b.y;
        if (b.x + b.width > x1) x1 = b.x + b.width;
        if (b.y + b.height > y1) y1 = b.y + b.height;
    }
    aw = (float)(W - PANEL_W) - 40; ah = (float)(H - TB_H) - 40;
    z = fminf(aw/fmaxf(x1 - x0, 1), ah/fmaxf(y1 - y0, 1));
    cam.zoom = clampf(z, ZMIN, 1.0f);
    cam.x = x0 - (20 + (aw - (x1 - x0)*cam.zoom)/2)/cam.zoom;
    cam.y = y0 - ((float)TB_H + 20 + (ah - (y1 - y0)*cam.zoom)/2)/cam.zoom;
    dirty = true;
}

/* -------------------------------------------------------------- UXF I/O */

static const char *find_tag(const char *s, const char *end, const char *name, int *len)
{
    char open[48], selfc[48], close[48];
    const char *a, *b;
    snprintf(open, sizeof open, "<%s>", name);
    snprintf(selfc, sizeof selfc, "<%s/>", name);
    snprintf(close, sizeof close, "</%s>", name);
    a = strstr(s, open);
    if (a && a < end) {
        const char *sc = strstr(s, selfc);
        (void)sc;
        a += strlen(open);
        b = strstr(a, close);
        if (b && b <= end) { *len = (int)(b - a); return a; }
    }
    *len = 0;
    return NULL;
}

static char *xml_unescape(const char *s, int n)
{
    char *r = xrealloc(NULL, n + 1); int i = 0, o = 0;
    while (i < n) {
        if (s[i] == '&') {
            if (!strncmp(s + i, "&lt;", 4)) { r[o++] = '<'; i += 4; continue; }
            if (!strncmp(s + i, "&gt;", 4)) { r[o++] = '>'; i += 4; continue; }
            if (!strncmp(s + i, "&amp;", 5)) { r[o++] = '&'; i += 5; continue; }
            if (!strncmp(s + i, "&quot;", 6)) { r[o++] = '"'; i += 6; continue; }
            if (!strncmp(s + i, "&apos;", 6)) { r[o++] = '\''; i += 6; continue; }
            if (s[i + 1] == '#') {
                char *end; long cp = (s[i + 2] == 'x') ? strtol(s + i + 3, &end, 16) : strtol(s + i + 2, &end, 10);
                if (*end == ';' && cp > 0 && cp < 128) { r[o++] = (char)cp; i = (int)(end - s) + 1; continue; }
            }
        }
        r[o++] = s[i++];
    }
    r[o] = 0;
    return r;
}

static float tag_num(const char *s, const char *end, const char *name, float def)
{
    int n; const char *v = find_tag(s, end, name, &n);
    return v ? (float)atof(v) : def;
}

/* Parse .uxf text and APPEND its elements to the document, shifted by (dx,dy) world units.
 * Returns the number of elements added.  `select_new` marks the added elements as selected. */
static int uxf_parse(const char *buf, float dx, float dy, bool select_new)
{
    const char *p, *e_end;
    float scale = 1.0f;
    int n, added = 0, first = nE, j;
    {   /* UMLet stores coordinates at the file's zoom level (10 = 100%) */
        const char *z = strstr(buf, "<zoom_level>");
        if (z) { float zl = (float)atof(z + 12); if (zl >= 1) scale = 10.0f/zl; }
    }
    p = buf;
    while ((p = strstr(p, "<element>")) != NULL) {
        const char *idp, *tp, *ap, *cp;
        char id[40]; char *txt; int idl, tl, al;
        e_end = strstr(p, "</element>");
        if (!e_end) break;
        idp = find_tag(p, e_end, "id", &idl);
        cp = find_tag(p, e_end, "coordinates", &n);
        if (idp && cp) {
            float x = tag_num(cp, cp + n, "x", 0)*scale + dx, y = tag_num(cp, cp + n, "y", 0)*scale + dy;
            float w = tag_num(cp, cp + n, "w", 100)*scale, h = tag_num(cp, cp + n, "h", 50)*scale;
            int i;
            if (idl >= (int)sizeof id) idl = (int)sizeof id - 1;
            memcpy(id, idp, idl); id[idl] = 0;
            tp = find_tag(p, e_end, "panel_attributes", &tl);
            txt = tp ? xml_unescape(tp, tl) : xstrndup("", 0);
            i = elem_add(id, x, y, w, h, txt, (int)strlen(txt));
            free(txt);
            ap = find_tag(p, e_end, "additional_attributes", &al);
            if (E[i].kind == K_REL) {
                char *a = ap ? xstrndup(ap, al) : xstrndup("", 0);
                parse_pts(&E[i], a);              /* relation points are always stored at 100 % (UMLet: toDefaultZoom), whatever zoom_level says */
                free(a);
            } else if (ap && al > 0) {
                E[i].extra = xstrndup(ap, al);   /* keep raw (still escaped) */
            }
            E[i].sel = select_new;
            added++;
        }
        p = e_end + 10;
    }
    /* UMLet lists elements top-first (the first one of a layer is drawn on top): give the batch z values that keep
     * that order, all above everything that is already there */
    for (j = 0; j < added; j++) E[first + j].z = z_counter + (unsigned)(added - j);
    z_counter += (unsigned)added;
    return added;
}

static bool load_uxf(const char *path)
{
    FILE *f = fopen(path, "rb");
    long sz; char *buf;
    if (!f) return false;
    fseek(f, 0, SEEK_END); sz = ftell(f); fseek(f, 0, SEEK_SET);
    buf = xrealloc(NULL, (size_t)sz + 1);
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) { fclose(f); free(buf); return false; }
    buf[sz] = 0; fclose(f);
    if (!strstr(buf, "<diagram")) { free(buf); return false; }
    clear_all();
    uxf_parse(buf, 0, 0, false);
    {   /* the file settings (pasting elements never touches them, so this is not part of uxf_parse) */
        int n, i, o = 0;
        const char *v = find_tag(buf, buf + strlen(buf), "help_text", &n);
        if (v) {
            char *t = xml_unescape(v, n);
            for (i = 0; t[i]; i++) if (t[i] != '\r') t[o++] = t[i];
            text_set(help_doc(), t, o);
            free(t);
        } else if (strstr(buf, "<help_text/>")) text_set(help_doc(), "", 0);
    }
    free(buf);
    snprintf(cur_path, sizeof cur_path, "%s", path);
    modified = false;
    return true;
}

typedef struct { char *s; size_t n, cap; } Str;
static void str_put(Str *b, const char *p, size_t len)
{
    if (b->n + len + 1 > b->cap) { b->cap = (b->n + len + 1)*2; b->s = xrealloc(b->s, b->cap); }
    memcpy(b->s + b->n, p, len);
    b->n += len; b->s[b->n] = 0;
}
static void str_printf(Str *b, const char *fmt, ...)
{
    va_list ap; char tmp[512]; int n;
    va_start(ap, fmt); n = vsnprintf(tmp, sizeof tmp, fmt, ap); va_end(ap);
    if (n < 0) return;
    if ((size_t)n < sizeof tmp) { str_put(b, tmp, (size_t)n); return; }
    {
        char *big = xrealloc(NULL, (size_t)n + 1);
        va_start(ap, fmt); vsnprintf(big, (size_t)n + 1, fmt, ap); va_end(ap);
        str_put(b, big, (size_t)n); free(big);
    }
}
static void str_escaped(Str *b, const char *s)
{
    for (; *s; s++) {
        if (*s == '<') str_put(b, "&lt;", 4);
        else if (*s == '>') str_put(b, "&gt;", 4);
        else if (*s == '&') str_put(b, "&amp;", 5);
        else str_put(b, s, 1);
    }
}

/* The whole document (or only the selected elements) as .uxf text; caller frees .s */
typedef struct { unsigned z; int idx; } ZKey;
static int cmp_z_desc(const void *a, const void *b)
{
    const ZKey *x = (const ZKey *)a, *y = (const ZKey *)b;
    if (x->z != y->z) return x->z > y->z ? -1 : 1;
    return x->idx - y->idx;
}

static Str uxf_to_string(bool only_selected)
{
    Str b = { NULL, 0, 0 };
    ZKey *zi;
    int i, k, zk;
    str_put(&b, "", 0);
    str_printf(&b, "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"no\"?>\n");
    str_printf(&b, "<diagram program=\"umlet\" version=\"15.1\">\n");
    if (!only_selected && strcmp(help_doc()->text, SETTINGS_DEFAULT)) {    /* file settings, where UMLet puts them */
        str_printf(&b, "  <help_text>");
        str_escaped(&b, help.text);
        str_printf(&b, "</help_text>\n");
    }
    str_printf(&b, "  <zoom_level>10</zoom_level>\n");
    zi = xrealloc(NULL, ((size_t)nE + 1)*sizeof(ZKey));
    for (i = 0; i < nE; i++) { zi[i].z = E[i].z; zi[i].idx = i; }
    qsort(zi, (size_t)nE, sizeof(ZKey), cmp_z_desc);                 /* top-most first, like UMLet */
    for (zk = 0; zk < nE; zk++) {
        Elem *e = &E[zi[zk].idx];
        if (only_selected && !e->sel) continue;
        str_printf(&b, "  <element>\n    <id>%s</id>\n    <coordinates>\n      <x>%d</x>\n      <y>%d</y>\n"
                       "      <w>%d</w>\n      <h>%d</h>\n    </coordinates>\n    <panel_attributes>",
                   e->id, (int)lroundf(e->x), (int)lroundf(e->y), (int)lroundf(e->w), (int)lroundf(e->h));
        str_escaped(&b, e->text);
        str_printf(&b, "</panel_attributes>\n");
        if (e->kind == K_REL) {
            str_printf(&b, "    <additional_attributes>");
            for (k = 0; k < e->npts; k++) str_printf(&b, "%s%.1f;%.1f", k ? ";" : "", e->pts[k].x, e->pts[k].y);
            str_printf(&b, "</additional_attributes>\n");
        } else if (e->extra) {
            str_printf(&b, "    <additional_attributes>%s</additional_attributes>\n", e->extra);
        } else {
            str_printf(&b, "    <additional_attributes/>\n");
        }
        str_printf(&b, "  </element>\n");
    }
    str_printf(&b, "</diagram>\n");
    free(zi);
    return b;
}

static bool save_uxf(const char *path)
{
    Str b = uxf_to_string(false);
    FILE *f = fopen(path, "wb");
    bool ok;
    if (!f) { free(b.s); return false; }
    ok = fwrite(b.s, 1, b.n, f) == b.n;
    free(b.s);
    return fclose(f) == 0 && ok;
}

/* ------------------------------------------------------------- rendering */

/* ------------------------------------------------------------------ fonts
 * One embedded TTF, rasterised lazily at a handful of pixel sizes (buckets); text is drawn with
 * the nearest bucket and scaled by <= ~8%.  Falls back to raylib's built-in font if loading fails. */

static const int FONT_BUCKETS[] = { 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 20, 22, 24, 26, 28, 30, 32, 36, 40, 44, 48, 52, 56, 64 };   /* 17 = element text at 100 % zoom */
#define NBUCKETS ((int)(sizeof FONT_BUCKETS/sizeof FONT_BUCKETS[0]))
enum { FS_REGULAR = 0, FS_BOLD = 1, FS_ITALIC = 2, FS_BOLDITALIC = 3 };
/* A "face" is family*4 + style (FS_*). Family 0 is the sans-serif that the whole user interface uses. */
enum { FAM_SANS, FAM_SERIF, FAM_MONO, NFACES = 12 };
static const unsigned char *const FONT_DATA[NFACES] = {
    font_ui_ttf, font_ui_bold_ttf, font_ui_italic_ttf, font_ui_bolditalic_ttf,
    font_serif_ttf, font_serif_bold_ttf, font_serif_italic_ttf, font_serif_bolditalic_ttf,
    font_mono_ttf, font_mono_bold_ttf, font_mono_italic_ttf, font_mono_bolditalic_ttf };
static const int FONT_LEN[NFACES] = {
    sizeof font_ui_ttf, sizeof font_ui_bold_ttf, sizeof font_ui_italic_ttf, sizeof font_ui_bolditalic_ttf,
    sizeof font_serif_ttf, sizeof font_serif_bold_ttf, sizeof font_serif_italic_ttf, sizeof font_serif_bolditalic_ttf,
    sizeof font_mono_ttf, sizeof font_mono_bold_ttf, sizeof font_mono_italic_ttf, sizeof font_mono_bolditalic_ttf };
static Font fbucket[NFACES][NBUCKETS];
static bool fbucket_loaded[NFACES][NBUCKETS];
static signed char px_to_bucket[130];                 /* pixel size (rounded) -> nearest bucket index */
static bool pxtab_ready = false;
static bool font_ok = true;
static int *font_cps;
static int font_ncp;

static void font_codepoints(void)
{
    static const int rg[][2] = {                      /* must match the subset made by tools/make_font.py */
        {0x20,0x7E}, {0xA0,0x17F}, {0x2013,0x2014}, {0x2018,0x201E}, {0x2020,0x2022}, {0x2026,0x2026},
        {0x2030,0x2030}, {0x2039,0x203A}, {0x20AC,0x20AC}, {0x2122,0x2122}, {0x2190,0x2195}, {0x2212,0x2212},
        {0x221E,0x221E}, {0x2260,0x2262}, {0x2264,0x2265}, {0x25CF,0x25CF}     /* ascending: searched by halving */
    };
    int i, c, n = 0;
    for (i = 0; i < (int)(sizeof rg/sizeof rg[0]); i++) n += rg[i][1] - rg[i][0] + 1;
    font_cps = xrealloc(NULL, (size_t)n*sizeof(int));
    for (i = 0; i < (int)(sizeof rg/sizeof rg[0]); i++)
        for (c = rg[i][0]; c <= rg[i][1]; c++) font_cps[font_ncp++] = c;
}

static Font font_at_style(float px, int style)
{
    int ip, bi;
    if (!font_ok) return GetFontDefault();
    if (!pxtab_ready) {
        int p, i;
        for (p = 1; p < 130; p++) {
            float bd = 1e9f; int best = 0;
            for (i = 0; i < NBUCKETS; i++) {
                float d = fabsf(logf((float)FONT_BUCKETS[i]/(float)p));
                if (d < bd) { bd = d; best = i; }
            }
            px_to_bucket[p] = (signed char)best;
        }
        pxtab_ready = true;
    }
    ip = (int)(px + 0.5f);
    if (ip < 1) ip = 1;
    if (ip > 129) ip = 129;
    bi = px_to_bucket[ip];
    if (!fbucket_loaded[style][bi]) {
        Font f;
        if (!font_cps) font_codepoints();
        f = LoadFontFromMemory(".ttf", FONT_DATA[style], FONT_LEN[style], FONT_BUCKETS[bi], font_cps, font_ncp);
        if (f.texture.id == 0 || f.glyphCount == 0) {
            if (style != FS_REGULAR) return font_at_style(px, style % 4 ? style - style % 4 : FS_REGULAR);   /* fall back: regular of the family, then sans */
            font_ok = false; return GetFontDefault();
        }
        SetTextureFilter(f.texture, TEXTURE_FILTER_BILINEAR);
        fbucket[style][bi] = f; fbucket_loaded[style][bi] = true;
    }
    return fbucket[style][bi];
}
static Font font_at(float px) { return font_at_style(px, FS_REGULAR); }
static float font_spacing(float px) { return font_ok ? 0.0f : px/10.0f; }
static void text_draw_s(const char *s, Vector2 pos, float px, Color c, int style)
{
    pos.x = roundf(pos.x); pos.y = roundf(pos.y);          /* whole pixels: keeps glyphs crisp */
    DrawTextEx(font_at_style(px, style), s, pos, px, font_spacing(px), c);
}
static float text_w_s(const char *s, float px, int style) { return MeasureTextEx(font_at_style(px, style), s, px, font_spacing(px)).x; }
static void text_draw(const char *s, Vector2 pos, float px, Color c) { text_draw_s(s, pos, px, c, FS_REGULAR); }
static float text_w(const char *s, float px) { return text_w_s(s, px, FS_REGULAR); }

/* ---- the font of the diagram: `fontsize=` and `fontfamily=` in the file settings, as UMLet reads them ----
 * Only whole lines count (a line starting with // or a blank is something else), the first such line decides; families are exactly
 * SansSerif, Serif, Monospaced. Defaults SansSerif 14. All measures of element text follow from these (UMLet: the text height scales,
 * the extra 3 units between lines and the distances to borders and dividers do not). */
#define FONT_DEFAULT_SIZE 14.0f
/* Liberation's metrics: (ascender - descender)/em and the ascender's share of that. Glyphs are sized by the first, placed by the second. */
static const float FAM_TALL[3] = { 1.1172f, 1.1074f, 1.1328f }, FAM_RISE[3] = { 0.8103f, 0.8047f, 0.7349f };
static bool style_default = false;                    /* palette thumbnails use the default font whatever the open file says */

static void file_font_parse(Elem *h)
{
    const char *p = h->text;
    float size = FONT_DEFAULT_SIZE;
    int fam = FAM_SANS;
    bool got_size = false, got_fam = false;
    while (*p) {
        const char *nl = strchr(p, '\n');
        int len = nl ? (int)(nl - p) : (int)strlen(p);
        if (!got_size && len > 9 && !strncmp(p, "fontsize=", 9)) {
            int i = 9, digits = i;
            while (i < len && p[i] >= '0' && p[i] <= '9') i++;
            if (i > digits && i + 1 < len && p[i] == '.' && p[i + 1] >= '0' && p[i + 1] <= '9') { i++; while (i < len && p[i] >= '0' && p[i] <= '9') i++; }
            if (i > digits && (i == len || p[i] == ' ')) { size = (float)atof(p + 9); got_size = true; }
        }
        if (!got_fam && len > 11 && !strncmp(p, "fontfamily=", 11)) {
            static const char *NAME[3] = { "SansSerif", "Serif", "Monospaced" };
            int i = 11, k;
            while (i < len && (p[i] == '_' || (p[i] >= '0' && p[i] <= '9') || (p[i] >= 'a' && p[i] <= 'z') || (p[i] >= 'A' && p[i] <= 'Z'))) i++;
            if (i > 11) {
                got_fam = true;
                for (k = 0; k < 3; k++) if ((int)strlen(NAME[k]) == i - 11 && !strncmp(p + 11, NAME[k], (size_t)(i - 11))) fam = k;
            }
        }
        if (!nl) break;
        p = nl + 1;
    }
    h->lw = clampf(size, 4.0f, 100.0f);               /* cached in the settings' Elem; `parsed` is cleared by every change of its text */
    h->halign = fam;
    h->parsed = true;
}
static float doc_k(void)                              /* font size relative to the default */
{
    Elem *h;
    if (style_default) return 1.0f;
    h = help_doc();
    if (!h->parsed) file_font_parse(h);
    return h->lw/FONT_DEFAULT_SIZE;
}
static int doc_family(void) { (void)doc_k(); return style_default ? FAM_SANS : help.halign; }
/* UMLet's em is 14 units at the default size in every family (measured on its exports). The text positions were calibrated with a
 * sans-serif of height FONT_W; baselines stay there: doc_ratio is that height over the real one. */
static float doc_ratio(int f) { return FONT_W/(FONT_DEFAULT_SIZE*FAM_TALL[f]); }
static float doc_px(void) { int f = doc_family(); return FONT_DEFAULT_SIZE*doc_k()*FAM_TALL[f]; }              /* glyph size, world units */
static float doc_hmax(void) { return (LINE_H - 3.0f)*doc_k(); }                                                /* UMLet's textHeightMax */
static float doc_line(void) { return doc_hmax() + 3.0f; }                                                      /* line pitch */
/* element text of size `px`: how far to move it down so its baseline is where the sans-serif's would be (0 for sans) */
static float doc_shift(float px) { int f = doc_family(); return px*(FAM_RISE[FAM_SANS]*doc_ratio(f) - FAM_RISE[f]); }
/* from a baseline to the top of the text box (calibrated for the sans-serif: 0.79 of the size) */
static float doc_asc(float px) { int f = doc_family(); return px*(FAM_RISE[f] - (FAM_RISE[FAM_SANS] - 0.79f)*doc_ratio(f)); }
/* from the top of the (shifted) text box to the underline: the same distance below the baseline in every family (sans: size + 1) */
static float doc_underline(float px) { int f = doc_family(); return px*(FAM_RISE[f] + (1.0f - FAM_RISE[FAM_SANS])*doc_ratio(f)) + 1; }

/* ---- diagram text is set exactly: glyph images are made at the size shown (no stretching), each one is put on a whole pixel,
 * and the positions add up the font's own advances, so a line has the same width relative to the diagram at every zoom. ---- */
#define EXACT_MAX 48                                 /* larger text uses the size buckets: stretching does not show there */
extern bool amalgam_FontAdvances(const unsigned char *data, const int *codepoints, int count, unsigned short *out);
static Font exact_font[NFACES][EXACT_MAX + 1];
static bool exact_loaded[NFACES][EXACT_MAX + 1];
static unsigned short *face_adv[NFACES];             /* advance of font_cps[i] in font units */
static const float FAM_UNITS[3] = { 2288.0f, 2268.0f, 2320.0f };      /* ascender - descender of the fonts: what `px` spans */
static float glyph_advance(int face, int cp, float px)
{
    int lo = 0, hi, i;
    if (!face_adv[face]) {
        if (!font_cps) font_codepoints();
        face_adv[face] = xrealloc(NULL, sizeof(unsigned short)*(size_t)font_ncp);
        if (!amalgam_FontAdvances(FONT_DATA[face], font_cps, font_ncp, face_adv[face])) memset(face_adv[face], 0, sizeof(unsigned short)*(size_t)font_ncp);
    }
    for (hi = font_ncp - 1; lo <= hi; ) {            /* font_cps is ascending */
        i = (lo + hi)/2;
        if (font_cps[i] == cp) return (float)face_adv[face][i]*px/FAM_UNITS[face/4];
        if (font_cps[i] < cp) lo = i + 1; else hi = i - 1;
    }
    return cp == '?' ? 0.5f*px : glyph_advance(face, '?', px);          /* not in the font: drawn as '?' */
}
static Font font_exact(int face, float px)
{
    int n = (int)(px + 0.5f);
    if (n < 1) n = 1;
    if (n > EXACT_MAX) return font_at_style(px, face);
    if (!exact_loaded[face][n]) {
        Font f;
        if (!font_cps) font_codepoints();
        f = LoadFontFromMemory(".ttf", FONT_DATA[face], FONT_LEN[face], n, font_cps, font_ncp);
        if (f.texture.id == 0 || f.glyphCount == 0) return font_at_style(px, face);
        SetTextureFilter(f.texture, TEXTURE_FILTER_BILINEAR);
        exact_font[face][n] = f; exact_loaded[face][n] = true;
    }
    return exact_font[face][n];
}
static void doc_text_draw(const char *s, Vector2 pos, float px, Color c, int style)
{
    int face = doc_family()*4 + style, i = 0;
    Font f = font_exact(face, px);
    float size = f.baseSize > 0 && px <= (float)EXACT_MAX + 0.5f ? (float)f.baseSize : px, x = pos.x;
    /* round the BASELINE: raylib puts it a whole (cut-off) number of pixels below the glyph image's top */
    float y = roundf(pos.y + FAM_RISE[face/4]*px) - (float)(int)(FAM_RISE[face/4]*size);
    if (!font_ok) { text_draw_s(s, pos, px, c, face); return; }
    while (s[i]) {
        int bytes = 0, cp = GetCodepointNext(s + i, &bytes);
        if (cp != ' ') DrawTextCodepoint(f, cp, (Vector2){ roundf(x), y }, size, c);
        x += glyph_advance(face, cp, px);
        i += bytes > 0 ? bytes : 1;
    }
}
static float doc_text_w(const char *s, float px, int style)
{
    int face = doc_family()*4 + style, i = 0;
    float w = 0;
    while (s[i]) {
        int bytes = 0, cp = GetCodepointNext(s + i, &bytes);
        w += glyph_advance(face, cp, px);
        i += bytes > 0 ? bytes : 1;
    }
    return w;
}

/* ---- strokes: `line_mul` is the width of a normal line. On screen it is `screen_line` (--line-width, default 2, the same at
 * every zoom); an export uses its own scale. `pen` additionally widens the borders whose width is computed from lw= and zoom
 * (border_px): screen_line on screen, 1 in an export. ---- */
#define DEFAULT_LINE_WIDTH 2.0f
static float screen_line = DEFAULT_LINE_WIDTH, line_mul = DEFAULT_LINE_WIDTH, pen = DEFAULT_LINE_WIDTH;
static void use_screen_lines(void) { line_mul = pen = screen_line; }

/* ---- smooth edges. raylib draws hard pixel edges and its multisampling does not reach render textures, so slanted lines and
 * curves are drawn as triangles with a one pixel fringe that fades out. Horizontal and vertical lines stay hard: they are sharp
 * as they are, and a fringe would only turn them grey. ---- */
extern void rlBegin(int mode);
extern void rlSetBlendFactorsSeparate(int srcRGB, int dstRGB, int srcAlpha, int dstAlpha, int eqRGB, int eqAlpha);
extern void rlEnd(void);
extern void rlVertex2f(float x, float y);
extern void rlColor4ub(unsigned char r, unsigned char g, unsigned char b, unsigned char a);
#define AA_TRIANGLES 0x0004                  /* RL_TRIANGLES */
#define AA_MAXPTS 512
static void aa_vertex(Vector2 p, Color c, float a) { rlColor4ub(c.r, c.g, c.b, (unsigned char)((float)c.a*a + 0.5f)); rlVertex2f(p.x, p.y); }
static void aa_tri(Vector2 a, float aa, Vector2 b, float ab, Vector2 d, float ad, Color c)
{
    if ((b.x - a.x)*(d.y - a.y) - (b.y - a.y)*(d.x - a.x) > 0) { Vector2 t = b; float ta = ab; b = d; ab = ad; d = t; ad = ta; }    /* culling */
    aa_vertex(a, c, aa); aa_vertex(b, c, ab); aa_vertex(d, c, ad);
}
/* All lines of one element have the same width: border, corners, curves, dividers and figures. (UMLet strokes lw units and cuts
 * at the element, so its corners and curves look bolder than its straight sides; we do not copy that.) `elem_lw` is the lw
 * of the element being drawn. */
static float elem_lw = 1.0f;
static float border_px(float lw);
static float ink(void) { return border_px(elem_lw); }
/* A line of width w through p[0..n-1] (closed: back to p[0]), mitred at the joints so that nothing is painted twice. */
static void aa_strip(const Vector2 *p, int n, bool closed, float w, Color c)
{
    static Vector2 v[AA_MAXPTS + 1][4];                 /* per point: outer fringe, core, core, outer fringe */
    float core = fmaxf(0.0f, (w - 1.0f)/2), edge = core + 1.0f, shift = ((int)(w + 0.5f) & 1) ? 0.5f : 0.0f;   /* odd widths: pixel centres */
    float peak = w < 1.0f ? w : 1.0f;
    int i, k, segs;
    if (n > AA_MAXPTS) n = AA_MAXPTS;
    if (n < 2) return;
    segs = closed ? n : n - 1;
    for (i = 0; i < n; i++) {
        Vector2 prev = p[i > 0 ? i - 1 : (closed ? n - 1 : 0)], next = p[i < n - 1 ? i + 1 : (closed ? 0 : n - 1)], m;
        float ax = p[i].x - prev.x, ay = p[i].y - prev.y, bx = next.x - p[i].x, by = next.y - p[i].y;
        float al = sqrtf(ax*ax + ay*ay), bl = sqrtf(bx*bx + by*by), ml, k1 = 1.0f;
        if (al < 1e-4f) { ax = bx; ay = by; al = bl; }
        if (bl < 1e-4f) { bx = ax; by = ay; bl = al; }
        if (al < 1e-4f) { al = bl = 1; ax = bx = 1; ay = by = 0; }
        ax /= al; ay /= al; bx /= bl; by /= bl;
        m = (Vector2){ -(ay + by), ax + bx };
        ml = sqrtf(m.x*m.x + m.y*m.y);
        if (ml < 1e-3f) m = (Vector2){ -ay, ax };
        else { m.x /= ml; m.y /= ml; k1 = 1.0f/fmaxf(0.33f, m.x*-ay + m.y*ax); }              /* mitre length, limited */
        for (k = 0; k < 4; k++) {
            float off = (k == 0 ? edge : k == 1 ? core : k == 2 ? -core : -edge)*k1;
            v[i][k] = (Vector2){ p[i].x + m.x*off + shift, p[i].y + m.y*off + shift };
        }
    }
    rlBegin(AA_TRIANGLES);
    for (i = 0; i < segs; i++) {
        int j = (i + 1) % n;
        for (k = 0; k < 3; k++) {                       /* fringe, core, fringe */
            float a0 = k == 0 ? 0.0f : peak, a1 = k == 2 ? 0.0f : peak;
            if (k == 1 && core <= 0) continue;
            aa_tri(v[i][k], a0, v[j][k], a0, v[j][k + 1], a1, c);
            aa_tri(v[i][k], a0, v[j][k + 1], a1, v[i][k + 1], a1, c);
        }
    }
    rlEnd();
}
static void stroke(Vector2 a, Vector2 b, float w, Color c)           /* every straight piece of a diagram line goes through here */
{
    if (fabsf(a.x - b.x) < 0.01f || fabsf(a.y - b.y) < 0.01f) {
        if (w <= 1.01f) DrawLineV(a, b, c); else DrawLineEx(a, b, w, c);
    } else {
        Vector2 p[2]; p[0] = a; p[1] = b;
        aa_strip(p, 2, false, fmaxf(w, 1.0f), c);
    }
}
static void hline(Vector2 a, Vector2 b, Color c) { stroke(a, b, ink(), c); }   /* a line inside an element */
/* pieces for a smooth full turn of radius r: no chord strays more than about 0.15 px from the curve */
static int curve_steps(float r) { return (int)fminf((float)AA_MAXPTS, fmaxf(12.0f, ceilf(PI_F*sqrtf(fmaxf(r, 0.0f)/0.3f)))); }
static void ellipse_outline(float cx, float cy, float rx, float ry, float w, Color c)
{
    Vector2 p[AA_MAXPTS];
    int i, n = curve_steps(fmaxf(rx, ry));
    for (i = 0; i < n; i++) {
        float a = 2.0f*PI_F*(float)i/(float)n;
        p[i] = (Vector2){ cx + rx*cosf(a), cy + ry*sinf(a) };
    }
    aa_strip(p, n, true, w, c);
}
static void circle_outline(float cx, float cy, float r, Color c) { ellipse_outline(cx, cy, r, r, ink(), c); }

static void corner(Vector2 p, float w, Color c)   /* two wide lines meeting at p leave a notch: fill it (screen only, see `pen`) */
{
    if (pen > 1.01f) DrawRectangleRec((Rectangle){ p.x - w/2, p.y - w/2, w, w }, c);
}
static void seg(Vector2 a, Vector2 b, int dashed, float lw, Color c)          /* dashed: 0 solid, 1 dashed, 2 dotted */
{
    lw *= line_mul;
    if (!dashed) {
        stroke(a, b, lw, c);
        return;
    }
    {
        float dx = b.x - a.x, dy = b.y - a.y, d = sqrtf(dx*dx + dy*dy), t;
        /* UMLet's strokes, measured in pixels on its export: dashed = 8 on, then 6 off / 7 on repeating (period 13); dotted = 1 on 2 off */
        float k = fmaxf(line_mul, 1.0f), period = (dashed == 2 ? 3.0f : 13.0f)*k;
        if (d < 1) return;
        dx /= d; dy /= d;
        for (t = 0; t < d; t += period) {
            float from = t + ((dashed == 1 && t > 0) ? k : 0), t2 = fminf(t + (dashed == 2 ? 1.0f : 8.0f)*k, d);
            if (t2 > from) stroke((Vector2){ a.x + dx*from, a.y + dy*from }, (Vector2){ a.x + dx*t2, a.y + dy*t2 }, lw, c);
        }
    }
}

static void tri(Vector2 a, Vector2 b, Vector2 c, Color fill)
{
    DrawTriangle(a, b, c, fill);     /* winding is unknown: draw both orders */
    DrawTriangle(a, c, b, fill);
}

/* Arrow ends measured like UMLet's: wings of length 13 at 30 degrees to the line, a diamond twice as deep. */
#define HEAD_LEN   13.0f
#define HEAD_DEPTH (HEAD_LEN*0.8660254f)      /* along the line */
#define HEAD_HALF  (HEAD_LEN*0.5f)            /* to each side */
static void draw_head(int tok, Vector2 tip, Vector2 from, float lw, Color fg)      /* lw: of the arrow, as thick as its line */
{
    float dx = tip.x - from.x, dy = tip.y - from.y, d = sqrtf(dx*dx + dy*dy), k, depth, half, px, py;
    Vector2 a, b;
    if (tok <= 0 || d < 1e-3f) return;
    dx /= d; dy /= d;
    lw = fmaxf(lw*line_mul, 1.0f);
    k = fmaxf(8.0f, HEAD_LEN*cam.zoom)/HEAD_LEN;          /* never tinier than 8 px on screen */
    depth = HEAD_DEPTH*k; half = HEAD_HALF*k;
    px = -dy; py = dx;
    a = (Vector2){ tip.x - dx*depth + px*half, tip.y - dy*depth + py*half };
    b = (Vector2){ tip.x - dx*depth - px*half, tip.y - dy*depth - py*half };
    if (tok == 1) {
        Vector2 p[3]; p[0] = a; p[1] = tip; p[2] = b;
        aa_strip(p, 3, false, lw, fg);
    } else if (tok <= 3) {
        Vector2 p[3]; p[0] = tip; p[1] = a; p[2] = b;
        tri(tip, a, b, tok == 2 ? WHITE : fg);
        aa_strip(p, 3, true, lw, fg);
    } else {
        Vector2 far = { tip.x - dx*depth*2, tip.y - dy*depth*2 };
        Color fill = tok == 4 ? WHITE : fg;
        tri(tip, a, b, fill); tri(far, a, b, fill);
        {   Vector2 p[4]; p[0] = tip; p[1] = a; p[2] = far; p[3] = b;
            aa_strip(p, 4, true, lw, fg); }
    }
}

#define TEXT_INSET 5.0f                       /* UMLet: distance from a box border to left / right aligned text */
static void draw_text_line(const Elem *e, const Ln *l, float x0, float w, float y, float size, int align)
{
    char buf[512]; int n = l->len < 511 ? l->len : 511;
    float tx = x0 + TEXT_INSET*cam.zoom, mw = 0;
    int style;
    if (!n) return;
    memcpy(buf, e->text + l->off, n); buf[n] = 0;
    style = (l->bold ? FS_BOLD : 0) | (l->italic ? FS_ITALIC : 0);
    if (align || l->underline) mw = doc_text_w(buf, size, style);
    y += doc_shift(size);
    if (align == 1) tx = x0 + (w - mw)/2;
    else if (align == 2) tx = x0 + w - mw - TEXT_INSET*cam.zoom;
    doc_text_draw(buf, (Vector2){ tx, y }, size, e->fg, style);
    if (l->underline) stroke((Vector2){ tx, y + doc_underline(size) }, (Vector2){ tx + mw, y + doc_underline(size) }, fmaxf(line_mul, 1.0f), e->fg);
}

static const Color SELC = { 0, 120, 255, 255 };

/* ---- style=wordwrap: UMLet's TextSplitter. A segment holds whole words while they fit (leading blanks stay with the first word, the
 * blanks between two segments are dropped); a word that is wider than the line is cut by characters. The width is measured in
 * world units (zoom 1), so the wrapping does not change with the zoom or between screen and export. The usable width is the
 * element's width minus 2*5 (distance to the border) minus the width of an "n" (UMLet keeps that free so no letter is hidden); in a
 * use case (ellipse) it is the width of the ellipse at the top and bottom of the line. */
typedef struct { int off, len; } Seg;
#define WRAP_MAX_SEGS 64
static bool is_blank(char c) { return c == ' ' || c == '\t'; }
static float seg_w(const char *s, int b, int e, int style)
{
    char buf[512]; int n = e - b;
    if (n > 511) n = 511;
    memcpy(buf, s + b, (size_t)n); buf[n] = 0;
    return doc_text_w(buf, doc_px(), style);
}
static float wrap_avail(const Elem *e, float y_top)               /* y_top: top of the line box, world units from the element's top */
{
    float full = e->w, n = doc_text_w("n", doc_px(), FS_REGULAR);
    if (e->shape == SH_ELLIPSE) {
        float hh = e->h/2, t = fmaxf(fabsf(y_top - hh), fabsf(y_top + doc_hmax() - hh))/(hh > 0 ? hh : 1);
        full = t >= 1 ? 0 : e->w*sqrtf(1 - t*t);
    }
    return full - 2*TEXT_INSET - n;
}
/* The text of line `l` cut into segments; the first line box starts y_top (world) below the element's top. Returns how many (at least 1). */
static int wrap_line(const Elem *e, const Ln *l, float y_top, Seg *seg, int cap)
{
    const char *s = e->text + l->off;
    int len = l->len, from = 0, ns = 0, style = (l->bold ? FS_BOLD : 0) | (l->italic ? FS_ITALIC : 0);
    if (len <= 0) { seg[0].off = 0; seg[0].len = 0; return 1; }
    while (ns < cap) {
        float maxw = wrap_avail(e, y_top + (float)ns*doc_line());
        int b = from, p, end;
        if (from > 0) while (b < len && is_blank(s[b])) b++;
        if (b >= len) break;
        p = b;
        while (p < len && is_blank(s[p])) p++;                       /* leading blanks belong to the first word */
        while (p < len && !is_blank(s[p])) p++;                      /* the first word */
        end = p;
        if (seg_w(s, b, end, style) > maxw) {                        /* too long: as many characters as fit (at least one) */
            while (end > b + 1) {
                end--;
                while (end > b + 1 && ((unsigned char)s[end] & 0xC0) == 0x80) end--;     /* never inside a UTF-8 character */
                if (seg_w(s, b, end, style) <= maxw) break;
            }
        } else {
            for (;;) {                                               /* more words while they still fit */
                int q = end, r;
                while (q < len && is_blank(s[q])) q++;
                if (q >= len) break;
                r = q;
                while (r < len && !is_blank(s[r])) r++;
                if (seg_w(s, b, r, style) > maxw) break;
                end = r;
            }
        }
        seg[ns].off = b; seg[ns].len = end - b; ns++;
        from = end;
        if (end >= len) break;
    }
    if (!ns) { seg[0].off = 0; seg[0].len = 0; ns = 1; }
    return ns;
}

/* UMLet paints every element inside its own rectangle: text that does not fit (a long line, more lines than the height) is cut at
 * the border. A scissor costs a batch flush, so only an element whose text really sticks out gets one. This is a cheap
 * pre-check in the layout of the text block below (y = top of the first line box, in screen px): the last line box ends below the
 * element, or a line may be wider than it (the width is measured only if the line could be: more than 1 em per character). */
static bool text_sticks_out(const Elem *e, float rw, float top, float bottom, float y, float lh, float size)
{
    int i, seen = 0;
    float avail = rw - TEXT_INSET*cam.zoom;
    for (i = 0; i < e->nln; i++) {
        const Ln *l = &e->ln[i];
        Seg sg[WRAP_MAX_SEGS];
        if (l->divider) { y += seen ? 5.0f*cam.zoom : 10.0f*cam.zoom; continue; }
        seen = 1;
        if (e->wrap) {                                               /* wrapped lines always fit across; only the height can run out */
            int ns = wrap_line(e, l, (y - top)/cam.zoom, sg, WRAP_MAX_SEGS);
            y += lh*(float)(ns - 1);
        }
        if (y + lh > bottom) return true;
        if (!e->wrap && (float)l->len*size > avail && l->len > 0) {
            char buf[512]; int n = l->len < 511 ? l->len : 511;
            memcpy(buf, e->text + l->off, n); buf[n] = 0;
            if (doc_text_w(buf, size, (l->bold ? FS_BOLD : 0) | (l->italic ? FS_ITALIC : 0)) > avail) return true;
        }
        y += lh;
    }
    return false;
}

/* ---- resize handles: 4 corners + 4 edge middles of a single selected box ----
 * A handle is named by (hx,hy): -1 = left/top edge, +1 = right/bottom edge, 0 = middle (that axis is not touched).
 * The edge-middle handles are left out on boxes smaller than 28 px (screen) in that direction, where they would
 * only overlap the corner handles. */
#define HANDLE_R 4.0f          /* half size of a handle square (px) */
#define HANDLE_HIT 8.0f        /* mouse distance that grabs a handle (px) */
static bool sel_handles = false;   /* set by render_scene: draw handles only when exactly one element is selected */
static int sel_count(void);        /* defined with the other selection helpers below */

static bool handle_exists(Rectangle r, int hx, int hy)
{
    if (!hx && !hy) return false;
    if (!hx && r.width < 28) return false;      /* top/bottom middle */
    if (!hy && r.height < 28) return false;     /* left/right middle */
    return true;
}
static Vector2 handle_pos(Rectangle r, int hx, int hy)
{
    return (Vector2){ r.x + (float)(hx + 1)*r.width/2, r.y + (float)(hy + 1)*r.height/2 };
}
/* Which handle of the (screen) rectangle r is under mouse position m?  Returns false if none. */
static bool handle_hit(Rectangle r, Vector2 m, int *hx, int *hy)
{
    int ix, iy;
    float best = 1e30f;
    bool found = false;
    for (iy = -1; iy <= 1; iy++)
        for (ix = -1; ix <= 1; ix++) {
            Vector2 p;
            float dx, dy, d2;
            if (!handle_exists(r, ix, iy)) continue;
            p = handle_pos(r, ix, iy);
            dx = m.x - p.x; dy = m.y - p.y; d2 = dx*dx + dy*dy;
            if (fabsf(dx) <= HANDLE_HIT && fabsf(dy) <= HANDLE_HIT && d2 < best) { best = d2; *hx = ix; *hy = iy; found = true; }   /* square grab area, nearest wins */
        }
    return found;
}
/* The rectangle after dragging handle (hx,hy) to world point w: the opposite edges stay where they are, the moved
 * edges snap to the grid, and the box keeps a minimum size of two grid cells. */
static Rectangle resize_rect(Rectangle r, int hx, int hy, Vector2 w)
{
    float x0 = r.x, y0 = r.y, x1 = r.x + r.width, y1 = r.y + r.height, mn = 2*GRID;
    if (hx > 0) x1 = fmaxf(x0 + mn, snap(w.x));
    else if (hx < 0) x0 = fminf(x1 - mn, snap(w.x));
    if (hy > 0) y1 = fmaxf(y0 + mn, snap(w.y));
    else if (hy < 0) y0 = fminf(y1 - mn, snap(w.y));
    return (Rectangle){ x0, y0, x1 - x0, y1 - y0 };
}
/* Cursor ids: small values are raylib's MOUSE_CURSOR_*; 100 + n means "RGFW's own cursor number n" (the directional
 * corner cursors that raylib's enum lacks).  On X11 the stock raylib NWSE/NESW cursors are the single-arrow
 * top_left_corner / top_right_corner, which point UP at the bottom corners - so each corner gets its own cursor. */
enum { CUR_DEFAULT = MOUSE_CURSOR_DEFAULT, CUR_EW = MOUSE_CURSOR_RESIZE_EW, CUR_NS = MOUSE_CURSOR_RESIZE_NS,
       CUR_NW = 100 + 9, CUR_NE = 100 + 11, CUR_SE = 100 + 13, CUR_SW = 100 + 15 };   /* RGFW_mouseResizeNW/NE/SE/SW */
extern void amalgam_SetMouseCursorRGFW(int icon);        /* amalgam patch in the RGFW backend */
static void set_cursor(int c)
{
    if (c >= 100) amalgam_SetMouseCursorRGFW(c - 100); else SetMouseCursor(c);
}
static int handle_cursor(int hx, int hy)
{
    if (hx && hy) return hy < 0 ? (hx < 0 ? CUR_NW : CUR_NE) : (hx < 0 ? CUR_SW : CUR_SE);
    return hx ? CUR_EW : CUR_NS;
}

/* raylib wants the roundness as radius / (half the shorter side); UMLet's states have a fixed 20-unit corner radius */
static float round_amount(Rectangle r)       /* raylib's "roundness" for a state; UMLet: radius = min(20, min(w,h)/5), whole units */
{
    float side = fminf(r.width, r.height), half = side/2, rad = fminf(20.0f, floorf(side/cam.zoom/5.0f + 0.001f))*cam.zoom;
    return half <= 0 ? 0 : fminf(1.0f, rad/half);
}

/* The width of an element's lines for lw=N: (N+1)/2 of a normal line, UMLet's straight borders (measured in
 * examples/linewidth_from_original_umlet.png: lw=1, 2, 3 give 1, 1.5, 2 units). Arrows are N times (seg()). Not scaled by the zoom. */
static float edge_width(float lw) { return fmaxf(1.0f, (lw + 1.0f)/2)*fmaxf(line_mul, 1.0f); }
static float border_px(float lw) { return fmaxf(1.0f, roundf(edge_width(lw))); }

/* An outline of width t just OUTSIDE `r`: hard straight sides, smooth corner arcs. */
static void round_outline(Rectangle r, float rad, float t, Color c)
{
    float x0 = r.x, y0 = r.y, x1 = r.x + r.width, y1 = r.y + r.height;
    float mid = rad + t/2, shift = ((int)(t + 0.5f) & 1) ? 0.5f : 0.0f;
    int k, i, n = (int)fminf(48.0f, (float)(curve_steps(mid) + 3)/4);       /* a quarter turn */
    DrawRectangleRec((Rectangle){ x0 + rad, y0 - t, r.width - 2*rad, t }, c);
    DrawRectangleRec((Rectangle){ x0 + rad, y1,     r.width - 2*rad, t }, c);
    DrawRectangleRec((Rectangle){ x0 - t, y0 + rad, t, r.height - 2*rad }, c);
    DrawRectangleRec((Rectangle){ x1,     y0 + rad, t, r.height - 2*rad }, c);
    for (k = 0; k < 4; k++) {                           /* top left, top right, bottom right, bottom left */
        float cx = (k == 1 || k == 2) ? x1 - rad : x0 + rad, cy = k >= 2 ? y1 - rad : y0 + rad, from = PI_F*(1.0f + 0.5f*(float)k);
        Vector2 p[50];
        for (i = 0; i <= n; i++) {
            float a = from + 0.5f*PI_F*(float)i/(float)n;
            p[i] = (Vector2){ cx + mid*cosf(a) - shift, cy + mid*sinf(a) - shift };      /* aa_strip adds the shift again */
        }
        aa_strip(p, n + 1, false, fmaxf(t, 1.0f), c);
    }
}

static void draw_sel_box(Rectangle r)
{
    DrawRectangleLinesEx((Rectangle){ r.x - 1, r.y - 1, r.width + 2, r.height + 2 }, 2, SELC);
    if (sel_handles) {
        int ix, iy;
        for (iy = -1; iy <= 1; iy++)
            for (ix = -1; ix <= 1; ix++) {
                Vector2 p;
                if (!handle_exists(r, ix, iy)) continue;
                p = handle_pos(r, ix, iy);
                DrawRectangle((int)(p.x - HANDLE_R), (int)(p.y - HANDLE_R), (int)(2*HANDLE_R), (int)(2*HANDLE_R), SELC);
            }
    }
}

static void draw_special(const Elem *e, Rectangle r)
{
    float cx = r.x + r.width/2, cy = r.y + r.height/2, rad = fminf(r.width, r.height)/2;
    Vector2 top = { cx, r.y }, right = { r.x + r.width, cy }, bot = { cx, r.y + r.height }, left = { r.x, cy };
    switch (e->stype) {
    case ST_INITIAL:
        DrawCircleV((Vector2){ cx, cy }, rad - 0.5f, e->fg);
        ellipse_outline(cx - 0.5f, cy - 0.5f, rad - 0.5f, rad - 0.5f, fmaxf(line_mul, 1.0f), e->fg);          /* smooth rim */
        break;
    case ST_FINAL:
        circle_outline(cx, cy, rad, e->fg);
        DrawCircleV((Vector2){ cx, cy }, rad*0.6f - 0.5f, e->fg);
        ellipse_outline(cx - 0.5f, cy - 0.5f, rad*0.6f - 0.5f, rad*0.6f - 0.5f, fmaxf(line_mul, 1.0f), e->fg);
        break;
    case ST_DECISION:
        if (e->hasbg) { tri(top, right, bot, e->bg); tri(top, bot, left, e->bg); }
        {   Vector2 p[4]; p[0] = top; p[1] = right; p[2] = bot; p[3] = left;
            aa_strip(p, 4, true, ink(), e->fg); }
        break;
    case ST_TERMINATION:
        hline((Vector2){ r.x, r.y }, (Vector2){ r.x + r.width, r.y + r.height }, e->fg);
        hline((Vector2){ r.x + r.width, r.y }, (Vector2){ r.x, r.y + r.height }, e->fg);
        break;
    case ST_FLOWFINAL: {
        float d = rad*0.7071f;
        circle_outline(cx, cy, rad, e->fg);
        hline((Vector2){ cx - d, cy - d }, (Vector2){ cx + d, cy + d }, e->fg);
        hline((Vector2){ cx + d, cy - d }, (Vector2){ cx - d, cy + d }, e->fg);
        break; }
    case ST_HISTORY: case ST_HISTORY_DEEP: {                          /* UMLet: a bold H (shallow) or H* (deep) in the circle */
        const char *t = e->stype == ST_HISTORY ? "H" : "H*";
        float size = doc_px()*cam.zoom;
        circle_outline(cx, cy, rad, e->fg);
        if (cam.zoom >= LOD_TEXT)                                     /* centred on the capital: baseline 0.36 below the middle */
            doc_text_draw(t, (Vector2){ cx - doc_text_w(t, size, FS_BOLD)/2, cy + 0.36f*size - doc_asc(size) }, size, e->fg, FS_BOLD);
        break; }
    default:
        circle_outline(cx, cy, rad, e->fg);
        break;
    }
}

static void draw_actor(const Elem *e, Rectangle r)
{
    float z = cam.zoom, cx = r.x + r.width/2;
    float fh = r.height - ((z >= LOD_TEXT) ? (doc_line() + 2)*z : 0);   /* figure height */
    float hr = fh*0.12f, hy = r.y + hr + 1, hip = r.y + fh*0.62f, arm = r.y + fh*0.38f, aw = fh*0.28f;
    circle_outline(cx, hy, hr, e->fg);
    hline((Vector2){ cx, hy + hr }, (Vector2){ cx, hip }, e->fg);
    hline((Vector2){ cx - aw, arm }, (Vector2){ cx + aw, arm }, e->fg);
    hline((Vector2){ cx, hip }, (Vector2){ cx - aw*0.8f, r.y + fh }, e->fg);
    hline((Vector2){ cx, hip }, (Vector2){ cx + aw*0.8f, r.y + fh }, e->fg);
    if (z >= LOD_TEXT) {
        int i;
        for (i = 0; i < e->nln; i++)
            if (!e->ln[i].divider) { draw_text_line(e, &e->ln[i], r.x, r.width, r.y + fh + 2*z, doc_px()*z, 1); break; }
    }
}

/* The text of an arrow (its non-property lines), placed like UMLet does: at the centre of the line (half of its total length).
 * On a horizontal stretch every line is centred on that point, the first just above the line and the others below it;
 * on a vertical stretch the block starts 4 units to the right and is centred vertically. */
static void draw_relation_text(const Elem *e)
{
    float z = cam.zoom, total = 0, half, acc = 0, cx = 0, cy = 0, size = doc_px()*z, pitch = doc_line()*z, asc = doc_asc(size);
    int i, k, nlines = 0, horizontal = 1, style;
    for (i = 0; i + 1 < e->npts; i++) {
        float dx = e->pts[i + 1].x - e->pts[i].x, dy = e->pts[i + 1].y - e->pts[i].y;
        total += sqrtf(dx*dx + dy*dy);
    }
    half = total/2;
    cx = e->x + e->pts[0].x; cy = e->y + e->pts[0].y;
    for (i = 0; i + 1 < e->npts; i++) {                                   /* the point at half of the total length */
        float dx = e->pts[i + 1].x - e->pts[i].x, dy = e->pts[i + 1].y - e->pts[i].y, l = sqrtf(dx*dx + dy*dy);
        if (acc + l >= half) {
            float t = l > 0 ? (half - acc)/l : 0;
            cx = e->x + e->pts[i].x + dx*t; cy = e->y + e->pts[i].y + dy*t;
            horizontal = fabsf(dx) >= fabsf(dy);
            break;
        }
        acc += l;
    }
    for (i = 0; i < e->nln; i++) if (!e->ln[i].divider) nlines++;
    for (i = 0, k = 0; i < e->nln; i++) {
        const Ln *l = &e->ln[i];
        char buf[512];
        int n = l->len < 511 ? l->len : 511;
        float w, bx, by;
        if (l->divider || !n) { if (!l->divider) k++; continue; }
        memcpy(buf, e->text + l->off, n); buf[n] = 0;
        style = (l->bold ? FS_BOLD : 0) | (l->italic ? FS_ITALIC : 0);
        w = doc_text_w(buf, size, style);
        if (horizontal) { bx = (sxf(cx) - w/2); by = syf(cy) + (float)k*pitch - 4.0f*z; }
        else            { bx = sxf(cx) + 4.0f*z; by = syf(cy) + (float)k*pitch - (float)nlines*pitch/2 + pitch; }
        if (e->cbase) {                                                          /* cbase=: u d r l put the text beside the middle of the line */
            bx = sxf(cx) - w/2;
            if (e->cbase & 4) bx = sxf(cx) + 4.0f*z;
            if (e->cbase & 8) bx = sxf(cx) - 4.0f*z - w;
            if (e->cbase & 1) by = syf(cy) + (float)k*pitch - (float)nlines*pitch/2;
            if (e->cbase & 2) by = syf(cy) + (float)k*pitch + 4.0f*z + pitch;
        }
        bx += (float)e->epx[4]*z; by += (float)e->epy[4]*z;
        doc_text_draw(buf, (Vector2){ bx, by - asc }, size, e->fg, style);     /* (bx,by) is the left end of the BASELINE */
        k++;
    }
}

/* The end texts m1= m2= (messages) and r1= r2= (roles), placed like UMLet: 15 units along the first (m1, r1) or last (m2, r2) segment
 * from its end, beside the line on the side away from the arrow; roles sit above a horizontal line, messages below it. "\n" in the value
 * starts a new line. Directions follow UMLet's angle test (quadrants of 90 degrees around the segment).
 * Returns the left end of the BASELINE of line `ln` (of `lines`) of end text `slot` (0 m1, 1 m2, 2 r1, 3 r2) in world units;
 * `w` is the width of that line. TEXT_HMAX/TEXT_HSP are UMLet's textHeightMax and ...WithSpace (= max + 3). */
#define TEXT_HSP  doc_line()
#define TEXT_HMAX doc_hmax()
static bool end_text_pos(const Elem *e, int slot, int ln, int lines, float w, float *tx, float *ty)
{
    bool start = slot == 0 || slot == 2, role = slot >= 2;
    Pt a, b;                                          /* the segment, in UMLet's order: first segment p0->p1, last segment p(n-2)->p(n-1) */
    float len, deg, px, py, prev = (float)ln*TEXT_HMAX, block = (float)lines*TEXT_HMAX;
    int dir;
    if (e->npts < 2) return false;
    if (start) { a = e->pts[0]; b = e->pts[1]; } else { a = e->pts[e->npts - 2]; b = e->pts[e->npts - 1]; }
    len = sqrtf((b.x - a.x)*(b.x - a.x) + (b.y - a.y)*(b.y - a.y));
    if (len < 0.001f) return false;
    deg = acosf(clampf((a.x - b.x)/len, -1, 1))*180.0f/PI_F;                      /* UMLet's getAngleOfSlope(): angle of the vector end->start */
    if (a.y < b.y) deg = 360.0f - deg;
    dir = (deg > 315 || deg < 45) ? 0 : deg < 135 ? 1 : deg < 225 ? 2 : 3;        /* 0 RIGHT, 1 DOWN, 2 LEFT, 3 UP */
    if (!start) dir = (dir + 2) & 3;                                              /* the end of the arrow faces the other way */
    if (start) { px = a.x + (b.x - a.x)*15.0f/len; py = a.y + (b.y - a.y)*15.0f/len; }
    else       { px = b.x + (a.x - b.x)*15.0f/len; py = b.y + (a.y - b.y)*15.0f/len; }
    px += e->x; py += e->y;
    if (dir == 0)                  { *tx = px - w - 5.0f; *ty = py + TEXT_HMAX + prev + 1.0f; }
    else if (dir == 3 || dir == 2) { *tx = px + 4.0f;     *ty = py + TEXT_HMAX + prev + 1.0f; }
    else                           { *tx = px + 4.0f;     *ty = py + TEXT_HMAX - block + prev - 1.0f; }
    if (role) {
        if (dir == 3) *ty += TEXT_HSP; else if (dir == 1) *ty -= TEXT_HSP; else *ty -= block + 5.0f;
    }
    *tx += (float)e->epx[slot]; *ty += (float)e->epy[slot];
    return true;
}
/* Draws the end texts and/or adds their rectangles (world units) to *ext. */
static void end_texts_run(const Elem *e, bool draw, Rectangle *ext)
{
    float z = cam.zoom, size = doc_px()*z, asc = doc_asc(size);
    int slot;
    for (slot = 0; slot < 4; slot++) {
        int lines = 1, ln, i;
        char buf[512]; const char *v = e->text + e->etx_off[slot]; int vl = e->etx_len[slot];
        if (vl <= 0) continue;
        for (i = 0; i + 1 < vl; i++) if (v[i] == '\\' && v[i + 1] == 'n') lines++;
        for (ln = 0, i = 0; ln < lines; ln++) {
            int n = 0; float w, tx, ty;
            while (i < vl && !(v[i] == '\\' && i + 1 < vl && v[i + 1] == 'n') && n < 511) buf[n++] = v[i++];
            buf[n] = 0;
            if (i + 1 < vl && v[i] == '\\' && v[i + 1] == 'n') i += 2;
            while (n > 0 && (buf[n - 1] == ' ' || buf[n - 1] == '\t')) buf[--n] = 0;        /* UMLet measures the trimmed text */
            { int lead = 0; while (buf[lead] == ' ' || buf[lead] == '\t') lead++; if (lead) { memmove(buf, buf + lead, (size_t)(n - lead + 1)); n -= lead; } }
            if (!n) continue;
            w = doc_text_w(buf, size, FS_REGULAR)/z;
            if (!end_text_pos(e, slot, ln, lines, w, &tx, &ty)) continue;
            if (draw) doc_text_draw(buf, (Vector2){ sxf(tx), syf(ty) - asc }, size, e->fg, FS_REGULAR);
            if (ext) {
                float x1 = fmaxf(ext->x + ext->width, tx + w), y1 = fmaxf(ext->y + ext->height, ty + 4.0f);
                ext->x = fminf(ext->x, tx); ext->y = fminf(ext->y, ty - TEXT_HMAX);
                ext->width = x1 - ext->x; ext->height = y1 - ext->y;
            }
        }
    }
}

/* The area an element occupies when it is drawn or exported: its bounds plus the end texts of an arrow (used for fit-to-view, the
 * export and the scroll range; NOT for picking, which stays on the element's own bounds). */
static Rectangle elem_extent(Elem *e)
{
    Rectangle b = elem_bounds(e);
    if (e->kind == K_REL) {
        ensure(e);
        if (e->etx_len[0] || e->etx_len[1] || e->etx_len[2] || e->etx_len[3]) end_texts_run(e, false, &b);
    }
    return b;
}

/* Top of the text block inside an element for valign (0 top, 1 center, 2 bottom). UMLet: the first baseline is Hmax + 5 (top),
 * Hmax + (h - block)/2 (center) or Hmax + h - block - Hmax/4 (bottom); with our line boxes that is the value returned. */
static float text_block_top(int valign, float ry, float rh, float total, float z)
{
    if (valign == 1) return ry + (rh - total)/2;
    if (valign == 2) return ry + rh - total - doc_hmax()/4.0f*z;
    return ry + (5.5f + (LINE_H - 3.0f - FONT_W*FAM_RISE[FAM_SANS])*(doc_k() - 1.0f))*z;     /* the first baseline moves down with Hmax */
}

/* Where UMLet puts the baseline of box text. Its letter height Hmax (the glyphs of "Hy", per family, at the default size) gives the
 * first baseline: 5 + Hmax below the top, (h - block)/2 + Hmax when centred. The line boxes and dividers laid out above keep their
 * places; this is how far (world units) the text inside them moves from where FONT_W's calibration would put it. */
static float text_baseline_fix(int valign)
{
    static const float HMAX[3] = { 12.54f, 12.2f, 13.0f };      /* sans, serif: Liberation's "Hy"; monospaced: UMLet's export */
    float hm = HMAX[doc_family()], k = doc_k(), cal = FONT_W*FAM_RISE[FAM_SANS];
    if (valign == 0) return (hm - (LINE_H - 3.0f))*k + (5.0f - 5.5f + (LINE_H - 3.0f) - cal);
    return (hm - cal)*k;
}

static void draw_elem(Elem *e)
{
    float z = cam.zoom;
    elem_lw = e->lw;
    if (e->kind == K_REL) {
        int i;
        for (i = 0; i + 1 < e->npts; i++) {
            Vector2 a = { sxf(e->x + e->pts[i].x), syf(e->y + e->pts[i].y) };
            Vector2 b = { sxf(e->x + e->pts[i + 1].x), syf(e->y + e->pts[i + 1].y) };
            seg(a, b, e->dashed, e->lw, e->fg);
        }
        if (e->npts >= 2) {
            Vector2 p0 = { sxf(e->x + e->pts[0].x), syf(e->y + e->pts[0].y) };
            Vector2 p1 = { sxf(e->x + e->pts[1].x), syf(e->y + e->pts[1].y) };
            Vector2 pn = { sxf(e->x + e->pts[e->npts - 1].x), syf(e->y + e->pts[e->npts - 1].y) };
            Vector2 pm = { sxf(e->x + e->pts[e->npts - 2].x), syf(e->y + e->pts[e->npts - 2].y) };
            if (z > 0.15f) { draw_head(e->ltok, p0, p1, e->lw, e->fg); draw_head(e->rtok, pn, pm, e->lw, e->fg); }
        }
        if (z >= LOD_TEXT && e->nln > 0) draw_relation_text(e);
        if (z >= LOD_TEXT) end_texts_run(e, true, NULL);
        if (e->sel) {
            if (sel_handles) {                      /* one arrow selected: circles at the ends and joints, a square in the middle */
                Pt mid = rel_mid(e);
                for (i = 0; i < e->npts; i++) DrawCircleV((Vector2){ sxf(e->x + e->pts[i].x), syf(e->y + e->pts[i].y) }, 5, SELC);
                DrawRectangle((int)(sxf(mid.x) - 5), (int)(syf(mid.y) - 5), 10, 10, SELC);
            } else {                                /* part of a multi-selection: just mark the two ends */
                DrawCircleV((Vector2){ sxf(e->x + e->pts[0].x), syf(e->y + e->pts[0].y) }, 4, SELC);
                DrawCircleV((Vector2){ sxf(e->x + e->pts[e->npts - 1].x), syf(e->y + e->pts[e->npts - 1].y) }, 4, SELC);
            }
        }
        return;
    }

    {
        float rx = sxf(e->x), ry = syf(e->y), rw = e->w*z, rh = e->h*z;
        Rectangle r = { roundf(rx), roundf(ry), roundf(rw), roundf(rh) };
        if (e->shape == SH_SPECIAL || e->shape == SH_ACTOR) {
            if (e->shape == SH_SPECIAL) draw_special(e, r); else draw_actor(e, r);
            if (e->sel) draw_sel_box(r);
            return;
        }
        if (e->hasbg && e->shape != SH_NONE) {
            if (e->shape == SH_ELLIPSE) DrawEllipse((int)(r.x + r.width/2), (int)(r.y + r.height/2), r.width/2, r.height/2, e->bg);
            else if (e->shape == SH_ROUND) DrawRectangleRounded(r, round_amount(r), 8, e->bg);
            else DrawRectangleRec(r, e->bg);
        }
        if (e->kind == K_NOTE && !e->dashed && e->lw > 1.0f) {                /* thick border: drawn inside, like UMLet */
            float c = fminf(10.0f*z, fminf(r.width, r.height)/2), t = border_px(e->lw);
            Vector2 tr = { r.x + r.width - c, r.y }, rt = { r.x + r.width, r.y + c }, fo = { r.x + r.width - c, r.y + c };
            DrawRectangle((int)r.x, (int)r.y, (int)(r.width - c), (int)t, e->fg);                                     /* top (up to the fold) */
            DrawRectangle((int)(r.x + r.width - t), (int)(r.y + c), (int)t, (int)(r.height - c), e->fg);              /* right (below the fold) */
            DrawRectangle((int)r.x, (int)(r.y + r.height - t), (int)r.width, (int)t, e->fg);                          /* bottom */
            DrawRectangle((int)r.x, (int)r.y, (int)t, (int)r.height, e->fg);                                          /* left */
            stroke(tr, fo, ink(), e->fg); stroke(fo, rt, ink(), e->fg);
            stroke((Vector2){ tr.x, tr.y + t/2 }, (Vector2){ rt.x - t/2, rt.y }, ink(), e->fg);                              /* the slanted cut */                                               /* the folded corner */
        } else if (e->kind == K_NOTE) {
            float c = fminf(10.0f*z, fminf(r.width, r.height)/2);
            Vector2 tl = { r.x, r.y }, tr = { r.x + r.width - c, r.y }, rt = { r.x + r.width, r.y + c };
            Vector2 br = { r.x + r.width, r.y + r.height }, bl = { r.x, r.y + r.height }, fo = { r.x + r.width - c, r.y + c };
            seg(tl, tr, e->dashed, e->lw, e->fg); seg(tr, rt, false, e->lw, e->fg); seg(rt, br, e->dashed, e->lw, e->fg);
            seg(br, bl, e->dashed, e->lw, e->fg); seg(bl, tl, e->dashed, e->lw, e->fg);
            seg(tr, fo, false, e->lw, e->fg); seg(fo, rt, false, e->lw, e->fg);
            if (!e->dashed) { corner(tl, e->lw*line_mul, e->fg); corner(br, e->lw*line_mul, e->fg); corner(bl, e->lw*line_mul, e->fg); }
        } else if (e->shape == SH_RECT && !e->dashed && e->lw > 1.0f) {
            DrawRectangleLinesEx(r, border_px(e->lw), e->fg);              /* inside the rectangle */
        } else if (e->shape == SH_RECT) {
            if (!e->dashed && e->lw <= 1.0f && line_mul <= 1.01f) DrawRectangleLines((int)r.x, (int)r.y, (int)r.width, (int)r.height, e->fg);
            else {
                Vector2 a = { r.x, r.y }, b = { r.x + r.width, r.y }, c = { r.x + r.width, r.y + r.height }, d = { r.x, r.y + r.height };
                seg(a, b, e->dashed, e->lw, e->fg); seg(b, c, e->dashed, e->lw, e->fg);
                seg(c, d, e->dashed, e->lw, e->fg); seg(d, a, e->dashed, e->lw, e->fg);
                if (!e->dashed) { corner(a, e->lw*line_mul, e->fg); corner(b, e->lw*line_mul, e->fg); corner(c, e->lw*line_mul, e->fg); corner(d, e->lw*line_mul, e->fg); }
            }
        } else if (e->shape == SH_ELLIPSE) {
            ellipse_outline(r.x + r.width/2, r.y + r.height/2, r.width/2, r.height/2, ink(), e->fg);
        } else if (e->shape == SH_ROUND) {
        {   float t = border_px(e->lw), rad = round_amount(r)*fminf(r.width, r.height)/2;
            /* lw=1: on the edge, where the lines of a class lie; thicker: inside the element */
            float in = e->lw > 1.0f ? t : floorf((t + 1.0f)/2);
            round_outline((Rectangle){ r.x + in, r.y + in, r.width - 2*in, r.height - 2*in }, fmaxf(0.0f, rad - in), t, e->fg);
        }
        }

        if (z >= LOD_TEXT && r.width > 8) {
            /* Layout measured against UMLet's own export: the first line starts 5.5 units below the top; a "--" divider
             * is drawn 3 units below the line above it and leaves 5 units; a "--" with nothing above it draws NO line
             * and just leaves 10 units. */
            float size = doc_px()*z, lh = doc_line()*z, y = text_block_top(0, ry, rh, 0, z);
            int i, section = 0, seen_text = 0;
            bool clip;
            if (e->valign != 0) {                                                 /* valign=center / bottom (UMLet's TextPrintFacet) */
                float total = 0;
                int any = 0;
                for (i = 0; i < e->nln; i++) {
                    if (e->ln[i].divider) total += any ? 5.0f*z : 10.0f*z;
                    else {
                        Seg sg[WRAP_MAX_SEGS];
                        total += lh*(e->wrap ? (float)wrap_line(e, &e->ln[i], 5.5f + total/z, sg, WRAP_MAX_SEGS) : 1.0f);
                        any = 1;
                    }
                }
                y = text_block_top(e->valign, ry, rh, total, z);
            }
            clip = !style_default && text_sticks_out(e, rw, ry, ry + rh, y, lh, size);       /* palette thumbnails have their own scissor */
            if (clip) BeginScissorMode((int)r.x, (int)r.y, (int)r.width, (int)r.height);
            for (i = 0; i < e->nln; i++) {
                const Ln *l = &e->ln[i];
                if (l->divider) {
                    if (seen_text) {
                        hline((Vector2){ r.x, y + 3.0f*z }, (Vector2){ r.x + r.width, y + 3.0f*z }, e->fg);
                        y += 5.0f*z;
                    } else y += 10.0f*z;
                    section++;
                } else {
                    seen_text = 1;
                    int al = e->halign;                           /* UMLet: classes and states are centered until the first `--`, then left, unless halign= is given */
                    if (!e->halign_set) { if (e->classHeader) al = section == 0 ? 1 : 0; else if (e->shape == SH_ROUND && section > 0) al = 0; }
                    if (e->wrap && l->len > 0) {
                        Seg sg[WRAP_MAX_SEGS];
                        int k, ns = wrap_line(e, l, (y - ry)/z, sg, WRAP_MAX_SEGS);
                        for (k = 0; k < ns; k++) {
                            Ln t = *l;
                            t.off = l->off + sg[k].off; t.len = sg[k].len;
                            if (y < ry + rh) draw_text_line(e, &t, rx, rw, y + text_baseline_fix(e->valign)*z, size, al);   /* UMLet prints nothing below the element */
                            y += lh;
                        }
                    } else {
                        draw_text_line(e, l, rx, rw, y + text_baseline_fix(e->valign)*z, size, al);
                        y += lh;
                    }
                }
            }
            if (clip) EndScissorMode();
        }
        if (e->sel) draw_sel_box(r);
    }
}

static void draw_grid(int W, int H)
{
    float step = GRID*cam.zoom;
    if (step < 7.0f) return;
    {
        float x0 = floorf(cam.x/GRID)*GRID, y0 = floorf(cam.y/GRID)*GRID, v;
        Color gc = { 238, 238, 238, 255 };
        for (v = x0; sxf(v) < (float)W; v += GRID) DrawLine((int)sxf(v), 0, (int)sxf(v), H, gc);
        for (v = y0; syf(v) < (float)H; v += GRID) DrawLine(0, (int)syf(v), W, (int)syf(v), gc);
    }
}

/* rubber band, in world coordinates; active when rb_on */
static bool rb_on = false;
static bool rb_cross = false;        /* dragging leftwards: select everything touched (else: only what is fully inside) */
static Rectangle rb;

/* ---- draw order: sorted by layer (higher on top); inside a layer by z (higher on top; the first element of a UMLet
 * file has the highest z) ---- */
static int *ord;
static int nord, capord;
typedef struct { int layer; unsigned z; int idx; } OrdKey;
static int cmp_ord(const void *a, const void *b)
{
    const OrdKey *x = (const OrdKey *)a, *y = (const OrdKey *)b;
    if (x->layer != y->layer) return x->layer < y->layer ? -1 : 1;
    if (x->z != y->z) return x->z < y->z ? -1 : 1;
    return x->idx < y->idx ? -1 : (x->idx > y->idx ? 1 : 0);
}
static void ensure_order(void)
{
    OrdKey *k;
    int i;
    if (!order_dirty && nord == nE) return;
    k = xrealloc(NULL, ((size_t)nE + 1)*sizeof(OrdKey));
    for (i = 0; i < nE; i++) { ensure(&E[i]); k[i].layer = E[i].layer; k[i].z = E[i].z; k[i].idx = i; }
    qsort(k, (size_t)nE, sizeof(OrdKey), cmp_ord);
    if (nE > capord) { capord = nE + 64; ord = xrealloc(ord, (size_t)capord*sizeof(int)); }
    for (i = 0; i < nE; i++) ord[i] = k[i].idx;
    nord = nE;
    free(k);
    order_dirty = false;
}

static void render_scene(RenderTexture2D rt, int W, int H)
{
    float vx0 = cam.x, vy0 = cam.y, vx1 = cam.x + (float)W/cam.zoom, vy1 = cam.y + (float)H/cam.zoom;
    int i;
    sel_handles = (sel_count() == 1);
    BeginTextureMode(rt);
    ClearBackground(WHITE);
    draw_grid(W, H);
    vis_count = 0;
    ensure_order();
    for (i = 0; i < nord; i++) {                       /* bottom layer first */
        Elem *e = &E[ord[i]];
        Rectangle b = elem_cull_bounds(e);
        if (b.x > vx1 || b.y > vy1 || b.x + b.width < vx0 || b.y + b.height < vy0) continue;
        ensure(e);
        vis_count++;
        draw_elem(e);
    }
    if (rb_on) {
        Rectangle s = { sxf(rb.x), syf(rb.y), rb.width*cam.zoom, rb.height*cam.zoom };
        if (rb_cross) {                                   /* leftwards: "touching" mode, green and dashed */
            Color gc = { 0, 160, 80, 255 };
            Vector2 a = { s.x, s.y }, b = { s.x + s.width, s.y }, c = { s.x + s.width, s.y + s.height }, d = { s.x, s.y + s.height };
            DrawRectangleRec(s, (Color){ 0, 160, 80, 40 });
            seg(a, b, true, 1, gc); seg(b, c, true, 1, gc); seg(c, d, true, 1, gc); seg(d, a, true, 1, gc);
        } else {                                          /* rightwards: "fully inside" mode, blue and solid */
            DrawRectangleRec(s, (Color){ 0, 120, 255, 40 });
            DrawRectangleLinesEx(s, 1, SELC);
        }
    }
    EndTextureMode();
}

/* ------------------------------------------------------------- PNG export */

#define EXPORT_MARGIN 20.0f          /* UMLet's exports have a 20 px margin */
#define EXPORT_MAX_SIDE 16384.0f
#define EXPORT_MAX_PIXELS 64.0e6f          /* ~256 MB of RGBA */
static float want_export = 0;
static bool export_rect_on = false;        /* test/diagnostics: export exactly this world rectangle (--export-rect) */
static Rectangle export_rect;              /* requested scale (set by UI, performed at the start of the next frame) */

/* "foo.uxf" -> "foo.png" / "foo@2x.png"; unsaved diagrams use "diagram.png". */
static void export_path(char *out, size_t n, float scale)
{
    const char *src = cur_path[0] ? cur_path : "diagram.uxf";
    size_t len = strlen(src), base = len;
    if (len > 4 && !strcmp(src + len - 4, ".uxf")) base = len - 4;
    snprintf(out, n, "%.*s%s.png", (int)base, src, scale > 1.5f ? "@2x" : "");
}

/* Render the diagram (no grid, no selection marks) at `scale` into an opaque RGB image; `only_sel`: just the selected
 * elements, cropped to them (the picture on the clipboard). The scale is reduced if the image would exceed the GPU
 * texture / memory limits; the scale actually used is returned. The caller unloads the image. */
static bool render_png(Image *out, bool only_sel, float scale, int *out_w, int *out_h, float *used)
{
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f, w, h;
    int i, pw, ph;
    unsigned char *sv;
    RenderTexture2D t;
    Image img;
    float save_x = cam.x, save_y = cam.y, save_z = cam.zoom;
    if (!nE) return false;
    for (i = 0; i < nE; i++) {
        Rectangle b;
        if (only_sel && !E[i].sel) continue;
        b = elem_extent(&E[i]);
        if (b.x < x0) x0 = b.x;
        if (b.y < y0) y0 = b.y;
        if (b.x + b.width > x1) x1 = b.x + b.width;
        if (b.y + b.height > y1) y1 = b.y + b.height;
    }
    if (x1 < x0) return false;                                 /* nothing selected */
    w = x1 - x0 + 2*EXPORT_MARGIN; h = y1 - y0 + 2*EXPORT_MARGIN;
    if (export_rect_on && !only_sel) { x0 = export_rect.x + EXPORT_MARGIN; y0 = export_rect.y + EXPORT_MARGIN; w = export_rect.width; h = export_rect.height; }
    scale = fminf(scale, EXPORT_MAX_SIDE/fmaxf(w, h));
    if (w*h*scale*scale > EXPORT_MAX_PIXELS) scale = sqrtf(EXPORT_MAX_PIXELS/(w*h));
    pw = (int)ceilf(w*scale); ph = (int)ceilf(h*scale);
    if (pw < 1) pw = 1;
    if (ph < 1) ph = 1;
    t = LoadRenderTexture(pw, ph);
    if (t.id == 0) return false;

    sv = xrealloc(NULL, (size_t)nE + 1);                     /* hide the selection while rendering */
    for (i = 0; i < nE; i++) { sv[i] = E[i].sel; E[i].sel = false; }
    cam.zoom = scale; cam.x = x0 - EXPORT_MARGIN; cam.y = y0 - EXPORT_MARGIN;
    line_mul = scale > 1.0f ? scale : 1.0f; pen = 1.0f;
    BeginTextureMode(t);
    ClearBackground(WHITE);
    ensure_order();
    for (i = 0; i < nord; i++) { Elem *e = &E[ord[i]]; if (only_sel && !sv[ord[i]]) continue; ensure(e); draw_elem(e); }   /* same stacking as on screen */
    EndTextureMode();
    use_screen_lines();
    for (i = 0; i < nE; i++) E[i].sel = sv[i] != 0;
    free(sv);
    cam.x = save_x; cam.y = save_y; cam.zoom = save_z;

    img = LoadImageFromTexture(t.texture);
    ImageFlipVertical(&img);
    ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_R8G8B8);       /* opaque, like UMLet's export: see the screen copy above */
    UnloadRenderTexture(t);
    *out = img;
    if (out_w) *out_w = pw;
    if (out_h) *out_h = ph;
    if (used) *used = scale;
    return true;
}

/* Render the whole diagram (no grid, no selection) at `scale` into a PNG file. */
static bool export_png(const char *path, float scale, int *out_w, int *out_h, float *used)
{
    Image img;
    bool ok;
    if (!render_png(&img, false, scale, out_w, out_h, used)) return false;
    ok = ExportImage(img, path);
    UnloadImage(img);
    return ok;
}

/* The same PNG with a pHYs chunk (pixels per metre) behind the header, so that word processors place a 2x picture at its natural size. */
static unsigned png_crc(const unsigned char *p, size_t n)
{
    unsigned c = 0xFFFFFFFFu;
    size_t i; int k;
    for (i = 0; i < n; i++) { c ^= p[i]; for (k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u))); }
    return ~c;
}
static unsigned char *png_with_dpi(const unsigned char *png, int size, double dpi, int *out_size)
{
    unsigned char *o, chunk[21];
    unsigned ppm = (unsigned)(dpi/0.0254 + 0.5), crc;
    int at = 8 + 25;                                                    /* signature + IHDR chunk (12 + 13) */
    if (size < at || memcmp(png, "\x89PNG\r\n\x1a\n", 8) != 0) return NULL;
    memcpy(chunk, "\0\0\0\x09pHYs", 8);
    chunk[8] = (unsigned char)(ppm >> 24); chunk[9] = (unsigned char)(ppm >> 16); chunk[10] = (unsigned char)(ppm >> 8); chunk[11] = (unsigned char)ppm;
    memcpy(chunk + 12, chunk + 8, 4); chunk[16] = 1;                    /* the same both ways; unit: metre */
    crc = png_crc(chunk + 4, 13);
    chunk[17] = (unsigned char)(crc >> 24); chunk[18] = (unsigned char)(crc >> 16); chunk[19] = (unsigned char)(crc >> 8); chunk[20] = (unsigned char)crc;
    o = xrealloc(NULL, (size_t)size + 21);
    memcpy(o, png, (size_t)at); memcpy(o + at, chunk, 21); memcpy(o + at + 21, png + at, (size_t)(size - at));
    *out_size = size + 21;
    return o;
}

/* Ctrl+C also puts a picture of the selection on the clipboard (2x, marked 192 dpi), like UMLet, to paste into documents. */
#define CLIP_PICTURE_SCALE 2.0f
extern void amalgam_SetClipboardPNG(const unsigned char *png, int size);
static void clip_copy_picture(void)
{
    Image img;
    int w = 0, h = 0, sz = 0, sz2 = 0;
    float used = CLIP_PICTURE_SCALE;
    unsigned char *png, *marked;
    if (!IsWindowReady() || !render_png(&img, true, CLIP_PICTURE_SCALE, &w, &h, &used)) return;
    png = ExportImageToMemory(img, ".png", &sz);
    UnloadImage(img);
    if (!png) return;
    marked = png_with_dpi(png, sz, 96.0*used, &sz2);
    if (marked) { amalgam_SetClipboardPNG(marked, sz2); TRACE("clipboard.picture", "size=%dx%d bytes=%d scale=%.2f", w, h, sz2, used); free(marked); }
    MemFree(png);
}

static void do_export(float scale)
{
    char path[1100], msg[1300];
    int pw = 0, ph = 0;
    float used = scale;
    export_path(path, sizeof path, scale);
    if (export_png(path, scale, &pw, &ph, &used)) {
        TRACE("export.png", "path=%s size=%dx%d scale=%.3f", tq(path), pw, ph, used);
        if (used < scale - 0.001f) snprintf(msg, sizeof msg, "exported %s (%dx%d, scaled to %d%% to fit limits)", GetFileName(path), pw, ph, (int)(used*100 + 0.5f));
        else snprintf(msg, sizeof msg, "exported %s (%dx%d)", GetFileName(path), pw, ph);
    } else snprintf(msg, sizeof msg, "export failed (%s)", nE ? path : "empty diagram");
    set_status(msg);
}

/* ----------------------------------------------------------- hit testing */

static float dist_seg(Vector2 p, Vector2 a, Vector2 b)
{
    float dx = b.x - a.x, dy = b.y - a.y, l2 = dx*dx + dy*dy, t = 0;
    if (l2 > 0) t = clampf(((p.x - a.x)*dx + (p.y - a.y)*dy)/l2, 0, 1);
    dx = a.x + t*dx - p.x; dy = a.y + t*dy - p.y;
    return sqrtf(dx*dx + dy*dy);
}

/* Which element does a click at world point `w` pick?  Like UMLet (ElementUtils.checkForOverlap): of all elements under the point
 * the one with the HIGHEST LAYER wins; inside a layer the SMALLEST one (by area of its rectangle - so a small element lying on a big
 * one can always be clicked); on equal areas the one drawn on top.  An arrow counts only near its line.  An arrow that is the only
 * selected element keeps the click against other arrows. */
static int hit_test(Vector2 w)
{
    int k, i, best = -1, only = -1;
    float tol = 6.0f/cam.zoom, best_area = 0;
    ensure_order();
    if (sel_count() == 1) for (i = 0; i < nE; i++) if (E[i].sel) only = i;
    for (k = nord - 1; k >= 0; k--) {                  /* top-most first: on ties the first one found stays */
        Elem *e;
        float area;
        bool hit = false;
        i = ord[k];
        e = &E[i];
        if (e->kind == K_REL) {
            int p;
            for (p = 0; p + 1 < e->npts && !hit; p++) {
                Vector2 a = { e->x + e->pts[p].x, e->y + e->pts[p].y }, b = { e->x + e->pts[p + 1].x, e->y + e->pts[p + 1].y };
                if (dist_seg(w, a, b) <= tol) hit = true;
            }
        } else hit = w.x >= e->x && w.x <= e->x + e->w && w.y >= e->y && w.y <= e->y + e->h;
        if (!hit) continue;
        area = e->w*e->h;
        if (best < 0 || e->layer > E[best].layer || (e->layer == E[best].layer && area < best_area)) { best = i; best_area = area; }
        else if (e->layer == E[best].layer && area == best_area) { /* tie: keep the one on top */ }
    }
    if (best >= 0 && E[best].kind == K_REL && only >= 0 && only != best && E[only].kind == K_REL) {
        Elem *e = &E[only];
        int p;
        for (p = 0; p + 1 < e->npts; p++) {
            Vector2 a = { e->x + e->pts[p].x, e->y + e->pts[p].y }, b = { e->x + e->pts[p + 1].x, e->y + e->pts[p + 1].y };
            if (dist_seg(w, a, b) <= tol) return only;
        }
    }
    return best;
}

/* What is under the mouse on a SELECTED arrow?  m is in screen coordinates.  Order: a point circle, the middle
 * square, then the line itself (clicking the line adds a joint there). */
enum { RH_NONE, RH_POINT, RH_MID, RH_LINE };
typedef struct { int kind, idx; Pt at; } RelHit;     /* idx: point index (RH_POINT) or segment index (RH_LINE); at: world position on the line */

static float seg_project(Vector2 p, Vector2 a, Vector2 b, Vector2 *q)
{
    float dx = b.x - a.x, dy = b.y - a.y, l2 = dx*dx + dy*dy, t = 0;
    if (l2 > 0) t = clampf(((p.x - a.x)*dx + (p.y - a.y)*dy)/l2, 0, 1);
    q->x = a.x + t*dx; q->y = a.y + t*dy;
    dx = q->x - p.x; dy = q->y - p.y;
    return sqrtf(dx*dx + dy*dy);
}

static RelHit rel_hit(const Elem *e, Vector2 m)
{
    RelHit h;
    int i;
    float best = 1e30f;
    Pt mid;
    h.kind = RH_NONE; h.idx = -1; h.at.x = h.at.y = 0;
    for (i = 0; i < e->npts; i++) {
        float dx = m.x - sxf(e->x + e->pts[i].x), dy = m.y - syf(e->y + e->pts[i].y), d2 = dx*dx + dy*dy;
        if (fabsf(dx) <= 8 && fabsf(dy) <= 8 && d2 < best) { best = d2; h.kind = RH_POINT; h.idx = i; }
    }
    if (h.kind != RH_NONE) return h;
    mid = rel_mid(e);
    if (fabsf(m.x - sxf(mid.x)) <= 8 && fabsf(m.y - syf(mid.y)) <= 8) { h.kind = RH_MID; return h; }
    for (i = 0; i + 1 < e->npts; i++) {
        Vector2 a = { sxf(e->x + e->pts[i].x), syf(e->y + e->pts[i].y) }, b = { sxf(e->x + e->pts[i + 1].x), syf(e->y + e->pts[i + 1].y) }, q;
        float d = seg_project(m, a, b, &q);
        if (d <= 6.0f && d < best) { best = d; h.kind = RH_LINE; h.idx = i; h.at.x = q.x/cam.zoom + cam.x; h.at.y = q.y/cam.zoom + cam.y; }
    }
    return h;
}

static int sel_count(void) { int i, n = 0; for (i = 0; i < nE; i++) n += E[i].sel; return n; }
static int sel_first(void) { int i; for (i = 0; i < nE; i++) if (E[i].sel) return i; return -1; }
static void sel_clear(void) { int i; for (i = 0; i < nE; i++) E[i].sel = false; }

/* Rubber-band selection in world coordinates.  cross == false: only elements completely inside `r`
 * (a relation counts when all its points are inside); cross == true: everything `r` touches.
 * A rectangle that is just a click selects nothing.  Returns the number of newly selected elements. */
static int rubber_select(Rectangle r, bool cross)
{
    int i, k, n = 0;
    if (r.width + r.height < 3.0f/cam.zoom) return 0;
    for (i = 0; i < nE; i++) {
        const Elem *e = &E[i];
        bool hit;
        if (cross) {
            hit = CheckCollisionRecs(elem_bounds(e), r);
        } else if (e->kind == K_REL) {
            hit = e->npts > 0;
            for (k = 0; k < e->npts && hit; k++) {
                float px = e->x + e->pts[k].x, py = e->y + e->pts[k].y;
                if (px < r.x || py < r.y || px > r.x + r.width || py > r.y + r.height) hit = false;
            }
        } else {
            hit = e->x >= r.x && e->y >= r.y && e->x + e->w <= r.x + r.width && e->y + e->h <= r.y + r.height;
        }
        if (hit && !E[i].sel) { E[i].sel = true; n++; }
    }
    return n;
}

static void move_selected(float dx, float dy)
{
    int i;
    for (i = 0; i < nE; i++) if (E[i].sel) { E[i].x += dx; E[i].y += dy; }
}

/* ---- glued relation endpoints ----
 * UMLet's file format stores no attachment; an endpoint lying on an element's
 * border counts as attached.  When elements move/resize, such endpoints follow. */
typedef struct { int rel, pt, el; float fx, fy; } Glue;
static Glue *glue;
static int nglue, capglue;
#define STICK_TOL 5.0f

static bool on_border(const Elem *e, float px, float py)
{
    float t = STICK_TOL;
    bool outer = px >= e->x - t && px <= e->x + e->w + t && py >= e->y - t && py <= e->y + e->h + t;
    bool inner = px > e->x + t && px < e->x + e->w - t && py > e->y + t && py < e->y + e->h - t;
    return outer && !inner;
}

static void glue_add(int rel, int pt, int el, float px, float py)
{
    Glue *g;
    if (nglue == capglue) { capglue = capglue ? capglue*2 : 64; glue = xrealloc(glue, capglue*sizeof(Glue)); }
    g = &glue[nglue++];
    g->rel = rel; g->pt = pt; g->el = el;
    g->fx = E[el].w > 0 ? (px - E[el].x)/E[el].w : 0;
    g->fy = E[el].h > 0 ? (py - E[el].y)/E[el].h : 0;
}

/* Collect endpoints of unselected relations that lie on the border of a selected element. */
static void glue_build(void)
{
    int i, j, ns = 0, *selv = xrealloc(NULL, (size_t)(nE + 1)*sizeof(int));
    nglue = 0;
    for (j = 0; j < nE; j++) if (E[j].sel && E[j].kind != K_REL) selv[ns++] = j;
    if (ns) {
        for (i = 0; i < nE; i++) {
            const Elem *r = &E[i];
            int k, s;
            if (r->kind != K_REL || r->sel || r->npts < 2) continue;
            for (k = 0; k < 2; k++) {
                int pi = k ? r->npts - 1 : 0;
                float px = r->x + r->pts[pi].x, py = r->y + r->pts[pi].y;
                for (s = 0; s < ns; s++)
                    if (on_border(&E[selv[s]], px, py)) { glue_add(i, pi, selv[s], px, py); break; }
            }
        }
    }
    free(selv);
}

static void rel_point_abs(Elem *r, int k, float px, float py)
{
    Pt tmp[128]; int i, n = r->npts;
    if (n > 128) return;
    for (i = 0; i < n; i++) { tmp[i].x = r->x + r->pts[i].x; tmp[i].y = r->y + r->pts[i].y; }
    tmp[k].x = px; tmp[k].y = py;
    rel_set_abs(r, tmp, n);
}

/* Re-place glued endpoints from their element's current rectangle. */
static void glue_update(void)
{
    int i;
    for (i = 0; i < nglue; i++) {
        const Glue *g = &glue[i];
        const Elem *e = &E[g->el];
        rel_point_abs(&E[g->rel], g->pt, e->x + g->fx*e->w, e->y + g->fy*e->h);
    }
}

static void delete_selected(void)
{
    int i, o = 0;
    for (i = 0; i < nE; i++) {
        if (E[i].sel) elem_free(&E[i]);
        else E[o++] = E[i];
    }
    nE = o;
    touch(); dirty = true;
}

static int cmp_z_asc_idx(const void *pa, const void *pb)
{
    unsigned za = E[*(const int *)pa].z, zb = E[*(const int *)pb].z;
    return za < zb ? -1 : (za > zb ? 1 : 0);
}

static void duplicate_selected(void)
{
    int n0 = nE, i, k, ns = 0, *src = xrealloc(NULL, ((size_t)nE + 1)*sizeof(int));
    for (i = 0; i < n0; i++) if (E[i].sel) src[ns++] = i;
    qsort(src, (size_t)ns, sizeof(int), cmp_z_asc_idx);                  /* bottom to top: the copies keep the stacking order */
    for (k = 0; k < ns; k++) {
        i = src[k];
        {
            int j = elem_add(E[i].id, E[i].x + 20, E[i].y + 20, E[i].w, E[i].h, E[i].text, E[i].tlen);
            if (E[i].extra) E[j].extra = xstrndup(E[i].extra, strlen(E[i].extra));
            if (E[i].kind == K_REL) {
                E[j].npts = E[i].npts;
                E[j].pts = xrealloc(NULL, E[i].npts*sizeof(Pt));
                memcpy(E[j].pts, E[i].pts, E[i].npts*sizeof(Pt));
            }
            E[j].sel = true;
        }
        E[i].sel = false;     /* E may have been reallocated; index stays valid */
    }
    free(src);
    touch(); dirty = true;
}

/* ------------------------------------------------------- properties editor */

static bool ed_focus = false;
static int ed_pos = 0;

static int line_start(const Elem *e, int pos)
{
    while (pos > 0 && e->text[pos - 1] != '\n') pos--;
    return pos;
}
static int line_end(const Elem *e, int pos)
{
    while (pos < e->tlen && e->text[pos] != '\n') pos++;
    return pos;
}
static int utf8_fix(const Elem *e, int pos)
{
    while (pos > 0 && pos < e->tlen && ((unsigned char)e->text[pos] & 0xC0) == 0x80) pos--;
    return pos;
}
static bool key_rep(int k) { return IsKeyPressed(k) || IsKeyPressedRepeat(k); }

/* ---- text selection in the editor ----
 * The selection is [anchor, ed_pos) in either order.  `ed_anchor` < 0 = none.  Code elsewhere sets ed_pos directly (focus, new
 * element, ...) without knowing about the selection, so a selection only counts while ed_pos still equals the position it was made
 * at AND it belongs to the same element: anything else silently drops it. */
static int ed_anchor = -1, ed_sel_pos = -1;
static unsigned ed_sel_uid = 0;
static bool ed_drag = false;                          /* the left button went down in the editor and is still held */
static bool ed_sel(const Elem *e, int *a, int *b)
{
    if (ed_anchor < 0 || ed_sel_uid != e->uid || ed_sel_pos != ed_pos || ed_anchor > e->tlen || ed_pos > e->tlen || ed_anchor == ed_pos) return false;
    *a = ed_anchor < ed_pos ? ed_anchor : ed_pos; *b = ed_anchor < ed_pos ? ed_pos : ed_anchor;
    return true;
}
/* Move the cursor to `np`; with `extend` the selection grows from where it started, otherwise it is dropped. */
static void ed_move(const Elem *e, int np, bool extend)
{
    int a, b;
    if (extend && ed_anchor >= 0 && ed_sel_uid == e->uid && ed_sel_pos == ed_pos && ed_anchor <= e->tlen) { /* keep the anchor */ }
    else if (extend) ed_anchor = ed_pos;
    else ed_anchor = -1;
    (void)a; (void)b;
    ed_pos = np; ed_sel_pos = np; ed_sel_uid = e->uid;
}
static void ed_select(const Elem *e, int anchor, int pos) { ed_anchor = anchor; ed_pos = pos; ed_sel_pos = pos; ed_sel_uid = e->uid; }
/* Remove the selected text; the cursor goes to where it was. Returns true if something was removed. */
static bool ed_del_sel(Elem *e)
{
    int a, b;
    if (!ed_sel(e, &a, &b)) return false;
    text_remove(e, a, b - a);
    ed_pos = a; ed_anchor = -1; ed_sel_pos = a; ed_sel_uid = e->uid;
    return true;
}
/* character classes for word movement: 0 blank, 1 word (letters, digits, _, anything non-ASCII), 2 punctuation */
static int ed_cls(unsigned char c) { return (c == ' ' || c == '\t' || c == '\n') ? 0 : ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c >= 0x80) ? 1 : 2; }
static int ed_word_left(const Elem *e, int pos)
{
    while (pos > 0 && ed_cls((unsigned char)e->text[pos - 1]) == 0) pos--;
    if (pos > 0) { int c = ed_cls((unsigned char)e->text[pos - 1]); while (pos > 0 && ed_cls((unsigned char)e->text[pos - 1]) == c) pos--; }
    return pos;
}
static int ed_word_right(const Elem *e, int pos)
{
    if (pos < e->tlen) { int c = ed_cls((unsigned char)e->text[pos]); if (c) while (pos < e->tlen && ed_cls((unsigned char)e->text[pos]) == c) pos++; }
    while (pos < e->tlen && ed_cls((unsigned char)e->text[pos]) == 0 && e->text[pos] != '\n') pos++;
    return pos;
}
/* the run of same-class characters around pos (double-click): [*a, *b) */
static void ed_word_range(const Elem *e, int pos, int *a, int *b)
{
    int c;
    if (pos >= e->tlen || e->text[pos] == '\n') { if (pos > 0 && e->text[pos - 1] != '\n') pos--; else { *a = *b = pos; return; } }
    c = ed_cls((unsigned char)e->text[pos]);
    *a = pos; *b = pos + 1;
    while (*a > 0 && e->text[*a - 1] != '\n' && ed_cls((unsigned char)e->text[*a - 1]) == c) (*a)--;
    while (*b < e->tlen && e->text[*b] != '\n' && ed_cls((unsigned char)e->text[*b]) == c) (*b)++;
}
static int ed_prev_char(const Elem *e, int pos) { if (pos > 0) { pos--; while (pos > 0 && ((unsigned char)e->text[pos] & 0xC0) == 0x80) pos--; } return pos; }
static int ed_next_char(const Elem *e, int pos) { if (pos < e->tlen) { pos++; while (pos < e->tlen && ((unsigned char)e->text[pos] & 0xC0) == 0x80) pos++; } return pos; }
/* the selected text as a NUL-terminated copy (caller frees), or NULL */
static char *ed_sel_text(const Elem *e)
{
    int a, b; char *t;
    if (!ed_sel(e, &a, &b)) return NULL;
    t = xrealloc(NULL, (size_t)(b - a) + 1);
    memcpy(t, e->text + a, (size_t)(b - a)); t[b - a] = 0;
    return t;
}
/* Is there selected text in the focused editor right now? (the global Ctrl+C / Ctrl+X then mean "copy / cut this text") */
static bool ed_on_help = false;              /* the editor got the focus on the file settings (nothing selected) */
/* What the Properties box edits: the one selected element; with nothing selected the file settings; NULL for several. */
static Elem *ed_target(void)
{
    int i = -1, k;
    for (k = 0; k < nE; k++) if (E[k].sel) { if (i >= 0) return NULL; i = k; }
    return i >= 0 ? &E[i] : help_doc();
}
static bool ed_text_selected(void)
{
    int a, b;
    Elem *t = ed_target();
    return ed_focus && t && ed_sel(t, &a, &b);
}

/* Shortcut keys are bound to the LETTER on the key cap, not to the physical position: raylib reports
 * physical (US-position) keys, so on a QWERTZ keyboard the key labelled Z arrives as KEY_Y.
 * key_for('z') returns the physical key that currently produces "z" (via GetKeyName, layout aware) and
 * falls back to the US position when the layout cannot be determined (e.g. non-Latin layouts).
 * The table is refreshed about once a second, so switching layouts while running works. */
static int key_for(char letter)
{
    static int tab[26];
    static double stamp = -10;
    double now = GetTime();
    int k, l;
    if (letter < 'a' || letter > 'z') return KEY_NULL;
    if (now - stamp > 1.0) {
        for (l = 0; l < 26; l++) tab[l] = KEY_A + l;                           /* default: US positions */
        for (k = KEY_A; k <= KEY_Z; k++) {
            const char *nm = GetKeyName(k);
            if (nm && nm[0] >= 'a' && nm[0] <= 'z' && nm[1] == '\0') tab[nm[0] - 'a'] = k;
        }
        stamp = now;
    }
    return tab[letter - 'a'];
}

/* right panel: palette on top, properties editor below */
static int pal_h(int H) { return (int)clampf((float)H*0.50f, 150, 420); }
static Rectangle pal_items_rect(int W, int H)
{
    return (Rectangle){ (float)(W - PANEL_W + 6), (float)(TB_H + 40), (float)(PANEL_W - 12), (float)(pal_h(H) - 46) };
}
static Rectangle ed_rect(int W, int H)
{
    float y = (float)(TB_H + pal_h(H) + 36);
    return (Rectangle){ (float)(W - PANEL_W + 10), y, (float)(PANEL_W - 20), (float)H - y - 20 };
}

static int ed_pos_from_mouse(const Elem *e, Rectangle ed, Vector2 m)
{
    int line = (int)((m.y - ed.y - 4)/ED_LH), pos = 0, i;
    char buf[512];
    if (line < 0) line = 0;
    for (i = 0; i < line; i++) {
        int le = line_end(e, pos);
        if (le >= e->tlen) break;
        pos = le + 1;
    }
    {
        int le = line_end(e, pos), best = pos;
        float bestd = 1e30f; int k;
        for (k = pos; k <= le; k++) {
            int n = k - pos; float w, d;
            if (k < le && ((unsigned char)e->text[k] & 0xC0) == 0x80) continue;
            if (n > 511) n = 511;
            memcpy(buf, e->text + pos, n); buf[n] = 0;
            w = text_w(buf, ED_FS);
            d = fabsf(ed.x + 4 + w - m.x);
            if (d < bestd) { bestd = d; best = k; }
        }
        return best;
    }
}

static void editor_input(Elem *e)
{
    int c, ch;
    bool ctrl = (IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL) || IsKeyDown(KEY_LEFT_SUPER)) && !IsKeyDown(KEY_RIGHT_ALT);
    bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
    bool changed = false, big = false;                  /* big: not a typing burst (cut, paste, deleting a selection): its own undo step */
    int sa, sb;
    if (ed_pos > e->tlen) ed_pos = e->tlen;
    while ((c = GetCharPressed()) != 0) {
        if (ctrl || c < 32 || c == 127) continue;
        {
            int n = 0; const char *u = CodepointToUTF8(c, &n);
            if (ed_del_sel(e)) big = true;                                   /* typing replaces the selection */
            text_insert(e, ed_pos, u, n); ed_pos += n; changed = true;
            ed_anchor = -1; ed_sel_pos = ed_pos;
            type_break_after = (c == ' ');                                  /* a space ends the word */
        }
    }
    if (key_rep(KEY_ENTER) || key_rep(KEY_KP_ENTER)) { if (ed_del_sel(e)) big = true; text_insert(e, ed_pos, "\n", 1); ed_pos++; ed_anchor = -1; ed_sel_pos = ed_pos; changed = true; type_break_after = true; }
    if (key_rep(KEY_TAB) && !IsKeyDown(KEY_LEFT_CONTROL) && !IsKeyDown(KEY_RIGHT_CONTROL)) { if (ed_del_sel(e)) big = true; text_insert(e, ed_pos, "  ", 2); ed_pos += 2; ed_anchor = -1; ed_sel_pos = ed_pos; changed = true; type_break_after = true; }
    if (key_rep(KEY_BACKSPACE)) {
        if (ed_del_sel(e)) { changed = true; big = true; }
        else if (ctrl && ed_pos > 0) { int p = ed_word_left(e, ed_pos); text_remove(e, p, ed_pos - p); ed_pos = p; ed_sel_pos = p; changed = true; big = true; }
        else if (ed_pos > 0) {
            int p = ed_prev_char(e, ed_pos);
            text_remove(e, p, ed_pos - p); ed_pos = p; ed_sel_pos = p; changed = true; type_break_after = false;
        }
    }
    if (key_rep(KEY_DELETE)) {
        if (ed_del_sel(e)) { changed = true; big = true; }
        else if (ctrl && ed_pos < e->tlen) { int p = ed_word_right(e, ed_pos); text_remove(e, ed_pos, p - ed_pos); changed = true; big = true; }
        else if (ed_pos < e->tlen) { int p = ed_next_char(e, ed_pos); text_remove(e, ed_pos, p - ed_pos); changed = true; }
    }
    if (ctrl && IsKeyPressed(key_for('a'))) ed_select(e, 0, e->tlen);                                    /* select all text */
    if (ctrl && IsKeyPressed(key_for('c'))) { char *t = ed_sel_text(e); if (t) { SetClipboardText(t); TRACE("edit.copy", "text=%s", tq(t)); free(t); } }
    if (ctrl && IsKeyPressed(key_for('x'))) {
        char *t = ed_sel_text(e);
        if (t) { SetClipboardText(t); TRACE("edit.cut", "text=%s", tq(t)); free(t); ed_del_sel(e); changed = true; big = true; }
    }
    if (ctrl && key_rep(key_for('v'))) {
        const char *clip = GetClipboardText();         /* diagram text is pasted as elements, not typed into the editor */
        if (clip && !clip_has_diagram(clip)) {
            TRACE("edit.paste", "text=%s", tq(clip));
            if (ed_del_sel(e)) big = true;
            for (; *clip; clip++) if (*clip != '\r') { text_insert(e, ed_pos, clip, 1); ed_pos++; changed = true; }
            ed_anchor = -1; ed_sel_pos = ed_pos; big = true;
        }
    }
    if (key_rep(KEY_LEFT)) {
        if (ed_sel(e, &sa, &sb) && !shift && !ctrl) ed_move(e, sa, false);                               /* a selection collapses to its start */
        else ed_move(e, ctrl ? ed_word_left(e, ed_pos) : ed_prev_char(e, ed_pos), shift);
    }
    if (key_rep(KEY_RIGHT)) {
        if (ed_sel(e, &sa, &sb) && !shift && !ctrl) ed_move(e, sb, false);
        else ed_move(e, ctrl ? ed_word_right(e, ed_pos) : ed_next_char(e, ed_pos), shift);
    }
    if (key_rep(KEY_HOME)) ed_move(e, ctrl ? 0 : line_start(e, ed_pos), shift);
    if (key_rep(KEY_END)) ed_move(e, ctrl ? e->tlen : line_end(e, ed_pos), shift);
    if (key_rep(KEY_UP)) {
        int ls = line_start(e, ed_pos), col = ed_pos - ls;
        if (ls > 0) {
            int ps = line_start(e, ls - 1), plen = ls - 1 - ps;
            ed_move(e, utf8_fix(e, ps + (col < plen ? col : plen)), shift);
        } else ed_move(e, 0, shift);
    }
    if (key_rep(KEY_DOWN)) {
        int ls = line_start(e, ed_pos), col = ed_pos - ls, le = line_end(e, ed_pos);
        if (le < e->tlen) {
            int ns = le + 1, nlen = line_end(e, ns) - ns;
            ed_move(e, utf8_fix(e, ns + (col < nlen ? col : nlen)), shift);
        } else ed_move(e, e->tlen, shift);
    }
    (void)ch;
    if (changed) { touch(); pending_kind = big ? UC_ACTION : UC_TYPE; dirty = true; }
}

/* ------------------------------------------------------------------ undo / redo
 * History = list of document states.  A state is an array of pointers to immutable,
 * reference-counted element records; when a state is taken, an element whose content equals
 * the same slot of the previous state shares that record, so a state costs memory only for
 * what changed.  Elements carry a stable uid so selection can follow them across states. */

typedef struct {
    int ref; size_t bytes;
    unsigned uid, z;
    char id[40]; float x, y, w, h;
    char *text; int tlen; char *extra; Pt *pts; int npts;
} Rec;
typedef struct { Rec **r; int n; unsigned id; char *help; int hlen; } Snap;       /* help: the file settings */

#define UNDO_MAX 200
#define UNDO_BUDGET ((size_t)192 << 20)
static Snap *hist;
static int nhist, caphist, hcur = -1;
static size_t undo_bytes = 0;
static unsigned snap_serial = 0, saved_id = 0, committed_rev = 0;
static int last_kind = UC_ACTION;
static double last_t = -100;

static Rec *rec_new(const Elem *e)
{
    Rec *r = xrealloc(NULL, sizeof *r);
    memset(r, 0, sizeof *r);
    r->ref = 1;
    r->uid = e->uid; r->z = e->z;
    memcpy(r->id, e->id, sizeof r->id);
    r->x = e->x; r->y = e->y; r->w = e->w; r->h = e->h;
    r->text = xstrndup(e->text, (size_t)e->tlen); r->tlen = e->tlen;
    if (e->extra) r->extra = xstrndup(e->extra, strlen(e->extra));
    if (e->kind == K_REL && e->npts > 0) {
        r->npts = e->npts;
        r->pts = xrealloc(NULL, (size_t)e->npts*sizeof(Pt));
        memcpy(r->pts, e->pts, (size_t)e->npts*sizeof(Pt));
    }
    r->bytes = sizeof *r + (size_t)e->tlen + 1 + (e->extra ? strlen(e->extra) + 1 : 0) + (size_t)r->npts*sizeof(Pt);
    undo_bytes += r->bytes;
    return r;
}
static void rec_unref(Rec *r)
{
    if (--r->ref > 0) return;
    undo_bytes -= r->bytes;
    free(r->text); free(r->extra); free(r->pts); free(r);
}
static bool rec_same(const Rec *r, const Elem *e)
{
    int np = e->kind == K_REL ? e->npts : 0;
    if (r->uid != e->uid || r->z != e->z) return false;
    if (r->x != e->x || r->y != e->y || r->w != e->w || r->h != e->h || r->tlen != e->tlen) return false;
    if (strcmp(r->id, e->id) || memcmp(r->text, e->text, (size_t)e->tlen)) return false;
    if ((r->extra != NULL) != (e->extra != NULL) || (r->extra && strcmp(r->extra, e->extra))) return false;
    if (r->npts != np || (np && memcmp(r->pts, e->pts, (size_t)np*sizeof(Pt)))) return false;
    return true;
}
static void snap_free(Snap *s)
{
    int i;
    for (i = 0; i < s->n; i++) rec_unref(s->r[i]);
    free(s->r);
    if (s->help) { undo_bytes -= (size_t)s->hlen + 1; free(s->help); }
    memset(s, 0, sizeof *s);
}
/* Snapshot the live document, sharing unchanged records with `prev`; returns true if identical to prev. */
static bool snap_build(Snap *ns, const Snap *prev)
{
    int i, j = 0, d;
    bool same = prev && prev->n == nE && prev->hlen == help_doc()->tlen && !memcmp(prev->help, help.text, (size_t)help.tlen);
    ns->help = xstrndup(help_doc()->text, (size_t)help.tlen); ns->hlen = help.tlen; undo_bytes += (size_t)help.tlen + 1;
    ns->n = nE;
    ns->r = xrealloc(NULL, (size_t)(nE + 1)*sizeof(Rec *));
    ns->id = ++snap_serial;
    for (i = 0; i < nE; i++) {
        Rec *shared = NULL;
        /* Match against the previous state at the aligned slot, or a few slots ahead (elements
         * deleted before this one shift the rest); an unmatched element counts as changed in place. */
        if (prev) {
            for (d = 0; d < 64 && j + d < prev->n; d++)
                if (rec_same(prev->r[j + d], &E[i])) { shared = prev->r[j + d]; if (d) same = false; j += d + 1; break; }
        }
        if (shared) { ns->r[i] = shared; shared->ref++; }
        else { ns->r[i] = rec_new(&E[i]); same = false; j++; }
    }
    return same;
}

/* Record the current document as a new history state (no-op if nothing changed). */
static void undo_commit(int kind, double now)
{
    Snap ns;
    const Snap *prev = hcur >= 0 ? &hist[hcur] : NULL;
    bool same = snap_build(&ns, prev);
    committed_rev = rev;
    if (same) { snap_free(&ns); return; }         /* nothing changed: no new step */
    TRACE("undo.commit", "kind=%s elements=%d", kind == UC_TYPE ? "typing" : kind == UC_NUDGE ? "nudge" : "action", nE);
    if ((kind == UC_TYPE || kind == UC_NUDGE) && last_kind == kind && !break_next && hcur > 0 && hcur == nhist - 1 && now - last_t < 1.0) {
        snap_free(&hist[hcur]);                   /* merge a typing burst into one step */
        hist[hcur] = ns;
    } else {
        while (nhist > hcur + 1) snap_free(&hist[--nhist]);       /* a new change discards the redo branch */
        if (nhist == caphist) { caphist = caphist ? caphist*2 : 64; hist = xrealloc(hist, (size_t)caphist*sizeof(Snap)); }
        hist[nhist++] = ns;
        hcur = nhist - 1;
        while (nhist > 2 && (nhist > UNDO_MAX || undo_bytes > UNDO_BUDGET)) {   /* forget the oldest steps */
            snap_free(&hist[0]);
            memmove(&hist[0], &hist[1], (size_t)(nhist - 1)*sizeof(Snap));
            nhist--; hcur--;
        }
    }
    last_kind = kind; last_t = now;
    break_next = (kind == UC_TYPE) && type_break_after;       /* a finished word: the next typing is a new step */
    type_break_after = false;
}

/* Forget all history; the current document becomes the saved baseline. */
static void undo_reset(void)
{
    while (nhist > 0) snap_free(&hist[--nhist]);
    hcur = -1; last_kind = UC_ACTION; last_t = -100;
    undo_commit(UC_ACTION, 0);
    saved_id = hist[0].id;
    modified = false;
}

static void snap_restore(const Snap *s)
{
    int i;
    clear_all();
    text_set(help_doc(), s->help, s->hlen);
    for (i = 0; i < s->n; i++) {
        const Rec *r = s->r[i];
        int j = elem_add(r->id, r->x, r->y, r->w, r->h, r->text, r->tlen);
        E[j].uid = r->uid; E[j].z = r->z;            /* same element as before: keeps its identity and stacking */
        if (r->extra) E[j].extra = xstrndup(r->extra, strlen(r->extra));
        if (E[j].kind == K_REL && r->npts > 0) {
            E[j].npts = r->npts;
            E[j].pts = xrealloc(NULL, (size_t)r->npts*sizeof(Pt));
            memcpy(E[j].pts, r->pts, (size_t)r->npts*sizeof(Pt));
        }
    }
}

static bool can_undo(void) { return hcur > 0; }
static bool can_redo(void) { return hcur >= 0 && hcur < nhist - 1; }

static int cmp_uint(const void *a, const void *b)
{
    unsigned x = *(const unsigned *)a, y = *(const unsigned *)b;
    return x < y ? -1 : (x > y ? 1 : 0);
}

/* Undo/redo keep each element's selection state (moving Circle and undoing does not select its glued arrow, and a
 * deselected diagram stays deselected).  Only elements that were not in the document before the step, i.e. that the
 * step brings back (a deleted class, a pasted group), become selected so you can see what returned. */
static void undo_goto(int idx)
{
    unsigned *all = xrealloc(NULL, ((size_t)nE + 1)*sizeof(unsigned));
    unsigned *seld = xrealloc(NULL, ((size_t)nE + 1)*sizeof(unsigned));
    int i, nall = 0, nsel = 0;
    for (i = 0; i < nE; i++) { all[nall++] = E[i].uid; if (E[i].sel) seld[nsel++] = E[i].uid; }
    qsort(all, (size_t)nall, sizeof(unsigned), cmp_uint);
    qsort(seld, (size_t)nsel, sizeof(unsigned), cmp_uint);
    snap_restore(&hist[idx]);
    for (i = 0; i < nE; i++) {
        if (bsearch(&E[i].uid, seld, (size_t)nsel, sizeof(unsigned), cmp_uint)) E[i].sel = true;          /* was selected */
        else if (!bsearch(&E[i].uid, all, (size_t)nall, sizeof(unsigned), cmp_uint)) E[i].sel = true;     /* came back */
    }
    free(all); free(seld);
    hcur = idx; last_kind = UC_ACTION;
    committed_rev = rev;
    modified = hist[idx].id != saved_id;
    nglue = 0; rb_on = false; ed_focus = false; ed_pos = 0; dirty = true;
}
static void do_undo(double now) { if (rev != committed_rev) undo_commit(UC_ACTION, now); if (can_undo()) { undo_goto(hcur - 1); TRACE("undo.undo", "at=%d states=%d", hcur, nhist); } }
static void do_redo(double now) { if (rev != committed_rev) undo_commit(UC_ACTION, now); if (can_redo()) { undo_goto(hcur + 1); TRACE("undo.redo", "at=%d states=%d", hcur, nhist); } }

static bool save_doc(const char *path, double now)
{
    if (rev != committed_rev) undo_commit(UC_ACTION, now);
    if (!save_uxf(path)) { TRACE("file.save_failed", "path=%s", tq(path)); return false; }
    snprintf(cur_path, sizeof cur_path, "%s", path);
    TRACE("file.save", "path=%s elements=%d", tq(path), nE);
    modified = false;
    saved_id = hcur >= 0 ? hist[hcur].id : 0;
    return true;
}

/* ------------------------------------------------------------------ clipboard
 * Copy puts the selected elements on the clipboard as .uxf text (so it also works between two umlec
 * windows, or from a text editor); paste adds them back shifted by 20 units, cascading on repeated
 * pastes, and selects them.  Cut = copy + delete.  All changes go through touch(), so they are undoable. */

static char *clip_buf = NULL;      /* our own copy of the last Ctrl+C (used when the OS clipboard holds something else) */
static int paste_n = 0;            /* pastes since the last copy: the offset grows by 20 units each time */

/* Serialise the selection into clip_buf; returns the number of elements copied (0 = nothing selected). */
static int clip_store(void)
{
    int i, n = 0;
    Str b;
    for (i = 0; i < nE; i++) n += E[i].sel;
    if (!n) return 0;
    b = uxf_to_string(true);
    free(clip_buf);
    clip_buf = b.s;
    paste_n = 0;
    return n;
}

/* Insert the elements of .uxf text and make them the selection; returns how many were added. */
static int clip_insert(const char *xml)
{
    int n0 = nE, i, n;
    float off = 20.0f*(float)(paste_n + 1);
    if (!clip_has_diagram(xml)) return 0;
    n = uxf_parse(xml, off, off, true);
    if (!n) return 0;
    paste_n++;
    for (i = 0; i < n0; i++) E[i].sel = false;
    touch(); dirty = true; ed_focus = false;
    return n;
}

static void clip_copy_ui(void)
{
    char msg[64];
    int n = clip_store();
    if (!n) return;
    SetClipboardText(clip_buf);
    clip_copy_picture();
    TRACE("clipboard.copy", "elements=%d", n);
    snprintf(msg, sizeof msg, "copied %d element%s", n, n == 1 ? "" : "s");
    set_status(msg);
}

static void clip_paste_ui(void)
{
    const char *t = GetClipboardText();
    const char *src = clip_has_diagram(t) ? t : clip_buf;
    char msg[64];
    int n;
    if (!src) { set_status("nothing to paste"); return; }
    n = clip_insert(src);
    TRACE("clipboard.paste", "elements=%d", n);
    if (!n) { set_status("clipboard holds no diagram elements"); return; }
    snprintf(msg, sizeof msg, "pasted %d element%s", n, n == 1 ? "" : "s");
    set_status(msg);
}

/* ------------------------------------------------------------------ palettes
 * Our own element templates (not UMLet's palette files).  Each item is a
 * regular Elem, so previews use the normal renderer and placing one is a copy. */

#define PAL_CELL_H 78.0f
typedef struct { char name[24]; Elem e; } PItem;
typedef struct { const char *name; PItem *it; int n; } Palette;
static Palette PAL[6];
static int npal = 0;
static int pal_active = 0;
static bool pal_dd_edit = false;
static float pal_scroll = 0;
static int pal_drag = -1;
static int pal_sel = -1;             /* highlighted item */
static int pal_last_idx = -1;        /* for double-click detection */
static double pal_last_t = 0;
static bool pal_moved = false;
static Vector2 pal_dstart;
static const char *pal_names = "UML Class;State Machine;Use Case;Generic;Arrows;Colors";

static void pal_add(Palette *p, const char *label, const char *id, float w, float h, const char *text, const char *pts)
{
    PItem *pi;
    p->it = xrealloc(p->it, (size_t)(p->n + 1)*sizeof(PItem));
    pi = &p->it[p->n++];
    memset(pi, 0, sizeof *pi);
    snprintf(pi->name, sizeof pi->name, "%s", label);
    snprintf(pi->e.id, sizeof pi->e.id, "%s", id);
    pi->e.w = w; pi->e.h = h;
    classify(&pi->e);
    text_set(&pi->e, text, (int)strlen(text));
    if (pts) parse_pts(&pi->e, pts);
    parse_style(&pi->e);
}

static void palettes_init(void)
{
    Palette *p;
    const char *L = "10;10;110;10";            /* 120x20 horizontal relation */
    if (npal) return;
    p = &PAL[npal++]; p->name = "UML Class";
    pal_add(p, "Class", "UMLClass", 140, 90, "ClassName\n--\n-field: int\n--\n+method(): void", NULL);
    pal_add(p, "Abstract class", "UMLClass", 140, 70, "/AbstractClass/\n--\n+method()", NULL);
    pal_add(p, "Interface", "UMLClass", 140, 70, "<<interface>>\nInterface\n--\n+method()", NULL);
    pal_add(p, "Package", "UMLPackage", 120, 70, "PackageName", NULL);
    pal_add(p, "Note", "UMLNote", 120, 60, "Note", NULL);
    pal_add(p, "Association", "Relation", 120, 20, "lt=-", L);
    pal_add(p, "Directed assoc.", "Relation", 120, 20, "lt=->", L);
    pal_add(p, "Inheritance", "Relation", 120, 20, "lt=<<-", L);
    pal_add(p, "Realization", "Relation", 120, 20, "lt=<<.", L);
    pal_add(p, "Dependency", "Relation", 120, 20, "lt=<.", L);
    pal_add(p, "Aggregation", "Relation", 120, 20, "lt=<<<<-", L);
    pal_add(p, "Composition", "Relation", 120, 20, "lt=<<<<<-", L);

    p = &PAL[npal++]; p->name = "State Machine";
    pal_add(p, "State", "UMLState", 120, 50, "State", NULL);
    pal_add(p, "State + activity", "UMLState", 140, 80, "State\n--\nentry / action\ndo / activity\nvalign=top", NULL);
    pal_add(p, "Initial", "UMLSpecialState", 20, 20, "type=initial", NULL);
    pal_add(p, "Final", "UMLSpecialState", 20, 20, "type=final", NULL);
    pal_add(p, "Decision", "UMLSpecialState", 40, 40, "type=decision", NULL);
    pal_add(p, "Termination", "UMLSpecialState", 20, 20, "type=termination", NULL);
    pal_add(p, "Flow final", "UMLSpecialState", 20, 20, "type=flow_final", NULL);
    pal_add(p, "History", "UMLSpecialState", 20, 20, "type=history_shallow", NULL);
    pal_add(p, "Deep history", "UMLSpecialState", 20, 20, "type=history_deep", NULL);
    pal_add(p, "Transition", "Relation", 120, 20, "lt=->", L);

    p = &PAL[npal++]; p->name = "Use Case";
    pal_add(p, "Actor", "UMLActor", 60, 100, "Actor", NULL);
    pal_add(p, "Use case", "UMLUseCase", 140, 50, "Use Case", NULL);
    pal_add(p, "System", "UMLGeneric", 200, 160, "System", NULL);
    pal_add(p, "Association", "Relation", 120, 20, "lt=-", L);
    pal_add(p, "Include / depend.", "Relation", 120, 20, "lt=<.", L);
    pal_add(p, "Generalization", "Relation", 120, 20, "lt=<<-", L);

    p = &PAL[npal++]; p->name = "Generic";
    pal_add(p, "Rectangle", "UMLGeneric", 100, 60, "", NULL);
    pal_add(p, "Text", "Text", 100, 30, "Text", NULL);
    pal_add(p, "Yellow box", "UMLGeneric", 100, 60, "bg=yellow\nBox", NULL);
    pal_add(p, "Note", "UMLNote", 120, 60, "Note", NULL);
    pal_add(p, "Line", "Relation", 120, 20, "lt=-", L);
    pal_add(p, "Dashed line", "Relation", 120, 20, "lt=.", L);
    pal_add(p, "Arrow", "Relation", 120, 20, "lt=->", L);
    pal_add(p, "Double arrow", "Relation", 120, 20, "lt=<->", L);

    /* every arrow we can draw, then examples of the keywords: place one and read its text in the Properties box */
    p = &PAL[npal++]; p->name = "Arrows";
    {
        static const char *PLAIN[][2] = {
            { "lt=-", "lt=-" }, { "lt=->", "lt=->" }, { "lt=<->", "lt=<->" }, { "lt=<<-", "lt=<<- inheritance" },
            { "lt=<<<-", "lt=<<<- filled" }, { "lt=<<<<-", "lt=<<<<- aggregation" }, { "lt=<<<<<-", "lt=<<<<<- composition" },
            { "lt=.", "lt=. dashed" }, { "lt=<.", "lt=<. dependency" }, { "lt=<<.", "lt=<<. realization" }, { "lt=..", "lt=.. dotted" },
            { "lt=<..", "lt=<.." } };
        static const char *EXAMPLE[][2] = {
            { "lt=-\nm1=1\nm2=0..*", "m1  m2  (ends)" },
            { "lt=-\nr1=owner\nr2=items", "r1  r2  (roles)" },
            { "lt=->\nuses", "middle text" },
            { "lt=->\nm2=two\\nlines", "\\n  (new line)" },
            { "lt=->\nm1=moved\nm1pos=15,12", "m1pos=x,y" },
            { "lt=->\nm2=moved\nm2pos=-15,12", "m2pos=x,y" },
            { "lt=-\nr1=moved\nr1pos=15,-8", "r1pos=x,y" },
            { "lt=-\nr2=moved\nr2pos=-15,-8", "r2pos=x,y" },
            { "lt=->\nshifted\ncpos=0,20", "cpos=x,y  (middle)" },
            { "lt=->\nbelow\ncbase=d", "cbase=u d r l" },
            { "lt=->\nfg=blue\nblue", "fg=colour" },
            { "lt=->\nlw=3\nthick", "lw=width" },
            { "lt=<<<<-\nm1=1\nm2=*\nr1=whole\nr2=part\nhas", "all together" } };
        int k;
        for (k = 0; k < (int)(sizeof PLAIN/sizeof PLAIN[0]); k++) pal_add(p, PLAIN[k][1], "Relation", 120, 20, PLAIN[k][0], L);
        for (k = 0; k < (int)(sizeof EXAMPLE/sizeof EXAMPLE[0]); k++) {
            bool all = k == (int)(sizeof EXAMPLE/sizeof EXAMPLE[0]) - 1;      /* "all together" needs a longer arrow */
            pal_add(p, EXAMPLE[k][1], "Relation", all ? 220 : 160, 50, EXAMPLE[k][0], all ? "10;25;210;25" : "10;25;150;25");
        }
    }

    /* "Colors" (UMLet calls it "Generic Colors"): one use case per colour, in UMLet's two columns */
    p = &PAL[npal++]; p->name = "Colors";
    {
        static const char *COLOR[] = { "red", "white", "green", "light_gray", "blue", "gray", "yellow", "dark_gray",
                                       "orange", "black", "magenta", "pink", "cyan", "#3c7a00" };
        char text[80], label[24];
        int k;
        for (k = 0; k < (int)(sizeof COLOR/sizeof COLOR[0]); k++) {
            snprintf(text, sizeof text, "%s\nbg=%s%s", COLOR[k], COLOR[k], !strcmp(COLOR[k], "black") ? "\nfg=white" : "");
            snprintf(label, sizeof label, "bg=%s", COLOR[k]);
            pal_add(p, label, "UMLUseCase", 110, 40, text, NULL);
        }
        pal_add(p, "transparency=0", "UMLUseCase", 110, 40, "cyan opaque\nbg=cyan\ntransparency=0\nlayer=1", NULL);
    }
}

static int place_template(const Elem *t, float x, float y)
{
    int i;
    sel_clear();
    i = elem_add(t->id, x, y, t->w, t->h, t->text, t->tlen);
    if (t->kind == K_REL) {
        E[i].npts = t->npts;
        E[i].pts = xrealloc(NULL, (size_t)t->npts*sizeof(Pt));
        memcpy(E[i].pts, t->pts, (size_t)t->npts*sizeof(Pt));
    }
    E[i].sel = true;
    touch(); dirty = true;
    ed_on_help = false;
    ed_focus = true; ed_pos = line_end(&E[i], 0);       /* typing edits the first line (the name) */
    return i;
}

static void pal_clamp_scroll(int W, int H)
{
    Rectangle pr = pal_items_rect(W, H);
    float content = (float)((PAL[pal_active].n + 1)/2)*PAL_CELL_H;
    float maxs = content > pr.height ? content - pr.height : 0;
    pal_scroll = clampf(pal_scroll, 0, maxs);
}

static int pal_hit(Vector2 m, Rectangle pr)
{
    int col = (int)((m.x - pr.x)/(pr.width/2)), row = (int)((m.y - pr.y + pal_scroll)/PAL_CELL_H);
    int idx = row*2 + col;
    if (col < 0 || col > 1 || row < 0 || idx >= PAL[pal_active].n) return -1;
    return idx;
}

static void draw_palette(int W, int H)
{
    Rectangle pr = pal_items_rect(W, H);
    const Palette *p = &PAL[pal_active];
    float cw = pr.width/2, save_x = cam.x, save_y = cam.y, save_z = cam.zoom;
    Vector2 m = GetMousePosition();
    int i;
    DrawRectangleRec(pr, WHITE);
    DrawRectangleLinesEx(pr, 1, GRAY);
    BeginScissorMode((int)pr.x, (int)pr.y, (int)pr.width, (int)pr.height);
    style_default = true;
    for (i = 0; i < p->n; i++) {
        float cx = pr.x + (float)(i % 2)*cw, cy = pr.y + (float)(i/2)*PAL_CELL_H - pal_scroll;
        Elem *e = (Elem *)&p->it[i].e;
        Rectangle b = elem_bounds(e);
        float z = fminf(fminf((cw - 14)/b.width, (PAL_CELL_H - 26)/b.height), 1.0f), lw;
        if (cy + PAL_CELL_H < pr.y || cy > pr.y + pr.height) continue;
        if (i == pal_sel)
            DrawRectangle((int)cx + 2, (int)cy + 2, (int)cw - 4, (int)PAL_CELL_H - 4, (Color){ 190, 215, 255, 255 });
        else if (!pal_dd_edit && CheckCollisionPointRec(m, pr) && m.x >= cx && m.x < cx + cw && m.y >= cy && m.y < cy + PAL_CELL_H)
            DrawRectangle((int)cx + 2, (int)cy + 2, (int)cw - 4, (int)PAL_CELL_H - 4, (Color){ 228, 238, 255, 255 });
        cam.zoom = z;
        cam.x = b.x - (cx + (cw - b.width*z)/2)/z;
        cam.y = b.y - (cy + 5 + ((PAL_CELL_H - 26) - b.height*z)/2)/z;
        draw_elem(e);
        cam.x = save_x; cam.y = save_y; cam.zoom = save_z;
        lw = text_w(p->it[i].name, 12);
        text_draw(p->it[i].name, (Vector2){ cx + (cw - lw)/2, cy + PAL_CELL_H - 17 }, 12, DARKGRAY);
    }
    style_default = false;
    EndScissorMode();
    cam.x = save_x; cam.y = save_y; cam.zoom = save_z;
}

static void draw_panel(int W, int H)
{
    Rectangle ed = ed_rect(W, H);
    int sc = sel_count();
    Elem *t = ed_target();
    DrawRectangle(W - PANEL_W, TB_H, PANEL_W, H - TB_H, (Color){ 245, 245, 245, 255 });
    DrawLine(W - PANEL_W, TB_H, W - PANEL_W, H, (Color){ 200, 200, 200, 255 });
    text_draw(sc == 0 ? "File settings" : "Properties", (Vector2){ (float)(W - PANEL_W + 10), (float)(TB_H + pal_h(H) + 8) }, 20, DARKGRAY);
    if (t) {
        Elem *e = t;
        const char *p = e->text; int line = 0;
        DrawRectangleRec(ed, WHITE);
        DrawRectangleLinesEx(ed, ed_focus ? 2 : 1, ed_focus ? SELC : GRAY);
        BeginScissorMode((int)ed.x, (int)ed.y, (int)ed.width, (int)ed.height);
        if (!ed_focus) ed_anchor = -1;
        {   int sa, sb;
            if (ed_sel(e, &sa, &sb)) {                                         /* selection highlight, line by line */
                const char *q = e->text; int ln = 0;
                for (;;) {
                    const char *qn = strchr(q, '\n');
                    int ls = (int)(q - e->text), le = qn ? (int)(qn - e->text) : e->tlen;
                    if (sb > ls && sa <= le) {
                        int from = sa > ls ? sa : ls, to = sb < le ? sb : le; char b1[512], b2[512]; int n1 = from - ls, n2 = to - ls;
                        float x0, x1;
                        if (n1 > 511) n1 = 511;
                        if (n2 > 511) n2 = 511;
                        memcpy(b1, e->text + ls, (size_t)n1); b1[n1] = 0;
                        memcpy(b2, e->text + ls, (size_t)n2); b2[n2] = 0;
                        x0 = text_w(b1, ED_FS); x1 = text_w(b2, ED_FS);
                        if (sb > le && qn) x1 += 7;                           /* the line break is selected too */
                        DrawRectangle((int)(ed.x + 4 + x0), (int)(ed.y + 4 + ln*ED_LH), (int)(x1 - x0), (int)ED_LH - 2, (Color){ 176, 208, 255, 255 });
                    }
                    if (!qn) break;
                    q = qn + 1; ln++;
                }
            }
        }
        for (;;) {
            const char *nl = strchr(p, '\n');
            int n = nl ? (int)(nl - p) : (int)strlen(p);
            char buf[512]; int m = n < 511 ? n : 511;
            memcpy(buf, p, m); buf[m] = 0;
            text_draw(buf, (Vector2){ ed.x + 4, ed.y + 4 + line*ED_LH }, ED_FS, BLACK);
            line++;
            if (!nl) break;
            p = nl + 1;
        }
        if (ed_focus && fmod(GetTime(), 1.0) < 0.6) {
            int ls = line_start(e, ed_pos), l, k = 0; char buf[512]; int n = ed_pos - ls;
            float cx;
            for (l = 0; k < ls; k++) if (e->text[k] == '\n') l++;
            if (n > 511) n = 511;
            memcpy(buf, e->text + ls, n); buf[n] = 0;
            cx = ed.x + 4 + text_w(buf, ED_FS);
            DrawRectangle((int)cx, (int)(ed.y + 4 + l*ED_LH), 2, (int)ED_LH - 2, BLACK);
        }
        EndScissorMode();
        if (sc == 1) text_draw(e->id, (Vector2){ (float)(W - PANEL_W + 140), (float)(TB_H + pal_h(H) + 12) }, 14, GRAY);
    } else {
        text_draw(TextFormat("%d elements selected", sc), (Vector2){ ed.x, ed.y }, 20, DARKGRAY);
    }
}

/* ================================================================ files: dialogs, prompts, menu
 * An in-app Open / Save As dialog (the same on every OS), "unsaved changes" and "overwrite" prompts, and the File
 * menu.  Everything the dialogs DECIDE (paths, listing, accept rules, what happens after a prompt) is plain code
 * with no drawing, so the unit tests (tests/) can run it against real temporary folders. */

static int win_w = 1280, win_h = 800;      /* window size, updated every frame (needed to fit a new document) */
static bool quit_now = false;              /* set when the program should exit */
static bool restart_wanted = false;        /* after an update: start the new program when this one has quit (only set by the wizard's Restart) */
/* Test runs only (--frames / --exit-save): SIGTERM ends the program the same way the frame limit does - without asking, writing
 * --exit-save - so a test script can stop it as soon as its last step is done. In normal use SIGTERM keeps its default. */
static volatile sig_atomic_t stop_requested = 0;
static void on_stop_signal(int sig) { (void)sig; stop_requested = 1; }

enum { AFTER_NONE, AFTER_NEW, AFTER_OPEN_DIALOG, AFTER_OPEN_PATH, AFTER_QUIT, AFTER_CLOSE_TAB };      /* what to do once it is safe */
enum { MSG_NONE, MSG_UNSAVED, MSG_OVERWRITE, MSG_ERROR };
enum { DLG_NONE, DLG_OPEN, DLG_SAVE };
enum { MB_FIRST, MB_SECOND, MB_CANCEL };                                             /* prompt buttons, left to right */
enum { DR_NONE, DR_OPEN, DR_SAVE, DR_CONFIRM };                                      /* result of accepting the dialog */

typedef struct { char name[256]; bool dir; } DEntry;
static struct {
    int mode;
    char dir[1024], pathbuf[1024], name[256];
    DEntry *ent; int nent, capent;
    int sel;                               /* selected row or -1 */
    float scroll;                          /* first visible row */
    char err[200];
    bool path_edit, name_edit;
    bool path_fresh, name_fresh;           /* the field just got focus: its text counts as selected (first edit replaces it) */
    double click_t; int click_idx;
    int after; char after_path[1024];      /* continue with this after a successful Save As */
} dlg;
static struct { int kind; char text[400]; int after; char after_path[1024]; char path[1024]; } mbox;
static char last_dir[1024] = "";           /* the folder used last (this session) */
static bool file_menu_open = false;
static bool ctx_open = false;                           /* the right-click menu */
static bool help_menu_open = false, help_open = false;    /* the Help menu under its button; the table of keys and mouse actions */
static bool help_fresh = false;                          /* the table was opened in this frame: that click must not close it */
static int help_page = 0;                                /* 0 keys and mouse, 1 keywords for the text of elements */
static float kw_scroll = 0;                              /* scroll position of the keyword list (px) */

/* ---- paths: '/' separators everywhere, absolute and canonical ---- */
static void path_slashes(char *p) { for (; *p; p++) if (*p == '\\') *p = '/'; }
static bool path_is_abs(const char *p) { return p[0] == '/' || (isalpha((unsigned char)p[0]) && p[1] == ':' && (p[2] == '/' || p[2] == '\0')); }

/* `in` (absolute, or relative to `base`) -> canonical absolute path: no ".", ".." or "//" parts; "/" or "C:/" is the root */
static void path_resolve(char *out, size_t cap, const char *base, const char *in)
{
    char full[2048], inn[1024], pre[4] = "", *seg[256], *p, *tok;
    int n = 0, i;
    size_t o;
    snprintf(inn, sizeof inn, "%.1023s", in);
    path_slashes(inn);                                            /* before the "absolute?" test: C:\dir is absolute too */
    if (path_is_abs(inn)) snprintf(full, sizeof full, "%.1023s", inn);
    else snprintf(full, sizeof full, "%.1000s/%.1023s", base, inn);
    path_slashes(full);
    p = full;
    if (p[0] == '/') { pre[0] = '/'; p++; }
    else if (isalpha((unsigned char)p[0]) && p[1] == ':') { pre[0] = p[0]; pre[1] = ':'; pre[2] = '/'; p += 2; while (*p == '/') p++; }
    for (tok = p; tok; ) {
        char *slash = strchr(tok, '/');
        if (slash) *slash = '\0';
        if (!strcmp(tok, "..")) { if (n > 0) n--; }
        else if (tok[0] && strcmp(tok, ".") && n < 256) seg[n++] = tok;
        tok = slash ? slash + 1 : NULL;
    }
    o = (size_t)snprintf(out, cap, "%s", pre);
    for (i = 0; i < n && o < cap; i++) o += (size_t)snprintf(out + o, cap - o, "%s%s", i ? "/" : "", seg[i]);
}
static void path_join(char *out, size_t cap, const char *dir, const char *name)
{
    size_t l = strlen(dir), n = strlen(name), o;
    if (cap == 0) return;
    if (l > cap - 1) l = cap - 1;
    memcpy(out, dir, l);
    o = l;
    if (o && out[o - 1] != '/' && o + 1 < cap) out[o++] = '/';
    if (n > cap - 1 - o) n = cap - 1 - o;
    memcpy(out + o, name, n);
    out[o + n] = '\0';
}
static void path_parent(char *out, size_t cap, const char *path) { path_resolve(out, cap, path, ".."); }
static void cwd_slashes(char *out, size_t cap) { snprintf(out, cap, "%s", GetWorkingDirectory()); path_slashes(out); }

static bool name_has_ext_ci(const char *n, const char *ext)
{
    size_t ln = strlen(n), le = strlen(ext), i;
    if (ln < le) return false;
    for (i = 0; i < le; i++) if (tolower((unsigned char)n[ln - le + i]) != tolower((unsigned char)ext[i])) return false;
    return true;
}

/* A file name usable for saving: no folder part or reserved characters; ".uxf" is appended when missing. */
static bool dlg_clean_name(const char *in, char *out, size_t cap)
{
    char tmp[300];
    size_t n, i, start = 0;
    while (in[start] == ' ') start++;
    snprintf(tmp, sizeof tmp, "%.255s", in + start);
    n = strlen(tmp);
    while (n > 0 && tmp[n - 1] == ' ') tmp[--n] = '\0';
    if (n == 0 || n > 200 || !strcmp(tmp, ".") || !strcmp(tmp, "..")) return false;
    for (i = 0; i < n; i++) if ((unsigned char)tmp[i] < 32 || strchr("/\\:*?\"<>|", tmp[i])) return false;
    if (!name_has_ext_ci(tmp, ".uxf")) { memcpy(tmp + n, ".uxf", 5); }
    snprintf(out, cap, "%s", tmp);
    return true;
}

/* ---- listing of the current folder ---- */
static int cmp_entry(const void *pa, const void *pb)
{
    const DEntry *a = (const DEntry *)pa, *b = (const DEntry *)pb;
    const char *x, *y;
    if (a->dir != b->dir) return a->dir ? -1 : 1;                 /* folders first */
    for (x = a->name, y = b->name; *x && *y; x++, y++) {
        int c = tolower((unsigned char)*x) - tolower((unsigned char)*y);
        if (c) return c;
    }
    return (*x != 0) - (*y != 0);
}
static void dlg_add_entry(const char *name, bool dir)
{
    if (dlg.nent == dlg.capent) { dlg.capent = dlg.capent ? dlg.capent*2 : 64; dlg.ent = xrealloc(dlg.ent, (size_t)dlg.capent*sizeof(DEntry)); }
    snprintf(dlg.ent[dlg.nent].name, sizeof dlg.ent[0].name, "%s", name);
    dlg.ent[dlg.nent].dir = dir;
    dlg.nent++;
}
/* Rebuild dlg.ent for `dir`: ".." (unless at the root), folders, then *.uxf files; hidden entries are left out. */
static bool dlg_list(const char *dir)
{
    FilePathList fl;
    char par[1024];
    int i;
    if (!DirectoryExists(dir)) return false;
    dlg.nent = 0;
    fl = LoadDirectoryFiles(dir);
    for (i = 0; i < (int)fl.count; i++) {
        const char *nm = GetFileName(fl.paths[i]);
        if (!nm[0] || nm[0] == '.') continue;
        if (DirectoryExists(fl.paths[i])) dlg_add_entry(nm, true);
        else if (name_has_ext_ci(nm, ".uxf")) dlg_add_entry(nm, false);
    }
    UnloadDirectoryFiles(fl);
    qsort(dlg.ent, (size_t)dlg.nent, sizeof(DEntry), cmp_entry);
    path_parent(par, sizeof par, dir);
    if (strcmp(par, dir)) {                                       /* not at the root: add ".." first */
        dlg_add_entry("..", true);
        memmove(&dlg.ent[1], &dlg.ent[0], (size_t)(dlg.nent - 1)*sizeof(DEntry));
        snprintf(dlg.ent[0].name, sizeof dlg.ent[0].name, "..");
        dlg.ent[0].dir = true;
    }
    return true;
}
static bool dlg_set_dir(const char *typed)
{
    char norm[1024], cwd[1024];
    cwd_slashes(cwd, sizeof cwd);
    path_resolve(norm, sizeof norm, dlg.dir[0] ? dlg.dir : cwd, typed);
    if (!dlg_list(norm)) { snprintf(dlg.err, sizeof dlg.err, "cannot open folder: %.150s", typed); return false; }
    snprintf(dlg.dir, sizeof dlg.dir, "%s", norm);
    snprintf(dlg.pathbuf, sizeof dlg.pathbuf, "%s", norm);
    snprintf(last_dir, sizeof last_dir, "%s", norm);
    dlg.sel = -1; dlg.scroll = 0; dlg.err[0] = '\0';
    return true;
}
static void dlg_close(void) { dlg.mode = DLG_NONE; dlg.path_edit = dlg.name_edit = false; }

/* Open the dialog.  The folder is: the folder of the current file, else the last used one, else the working directory. */
static void dlg_open(int mode, int after, const char *after_path)
{
    char start[1024], cwd[1024];
    cwd_slashes(cwd, sizeof cwd);
    TRACE("dialog.open", "mode=%s", mode == DLG_SAVE ? "save" : "open");
    dlg.mode = mode; dlg.after = after;
    snprintf(dlg.after_path, sizeof dlg.after_path, "%s", after_path ? after_path : "");
    dlg.dir[0] = '\0'; dlg.name[0] = '\0'; dlg.err[0] = '\0'; dlg.click_idx = -1;
    if (cur_path[0]) { char abs[1024]; path_resolve(abs, sizeof abs, cwd, cur_path); path_parent(start, sizeof start, abs); }
    else if (last_dir[0]) snprintf(start, sizeof start, "%s", last_dir);
    else snprintf(start, sizeof start, "%s", cwd);
    if (!dlg_set_dir(start)) dlg_set_dir(cwd);
    if (mode == DLG_SAVE) snprintf(dlg.name, sizeof dlg.name, "%s", cur_path[0] ? GetFileName(cur_path) : "diagram.uxf");
    dlg.path_edit = false; dlg.name_edit = (mode == DLG_SAVE);
    dlg.path_fresh = false; dlg.name_fresh = (mode == DLG_SAVE);
    if (dlg.name_edit) textBoxCursorIndex = (int)strlen(dlg.name);
}

/* Double-click / Enter on a row: folders are entered; for a file the full path is returned (true). */
static bool dlg_activate(int idx, char *out, size_t cap)
{
    const DEntry *e;
    char p[1024];
    if (idx < 0 || idx >= dlg.nent) return false;
    e = &dlg.ent[idx];
    if (e->dir) {
        if (!strcmp(e->name, "..")) path_parent(p, sizeof p, dlg.dir); else path_join(p, sizeof p, dlg.dir, e->name);
        dlg_set_dir(p);
        return false;
    }
    path_join(out, cap, dlg.dir, e->name);
    return true;
}
static void dlg_select(int idx)
{
    dlg.sel = idx;
    if (idx >= 0 && idx < dlg.nent && !dlg.ent[idx].dir) snprintf(dlg.name, sizeof dlg.name, "%s", dlg.ent[idx].name);
}

/* The OK button / Enter.  Returns what to do (DR_*); `path` is filled for DR_OPEN / DR_SAVE / DR_CONFIRM. */
static int dlg_accept(char *path, size_t cap)
{
    char clean[300], cand[1024];
    dlg.err[0] = '\0';
    if (dlg.mode == DLG_OPEN) {
        if (dlg.name[0]) {                                       /* a typed or clicked name */
            path_join(cand, sizeof cand, dlg.dir, dlg.name);
            if (DirectoryExists(cand)) { dlg_set_dir(cand); return DR_NONE; }
            if (FileExists(cand)) { snprintf(path, cap, "%s", cand); return DR_OPEN; }
            if (dlg_clean_name(dlg.name, clean, sizeof clean)) {
                path_join(cand, sizeof cand, dlg.dir, clean);
                if (FileExists(cand)) { snprintf(path, cap, "%s", cand); return DR_OPEN; }
            }
            snprintf(dlg.err, sizeof dlg.err, "no such file: %.150s", dlg.name);
            return DR_NONE;
        }
        if (dlg.sel >= 0) return dlg_activate(dlg.sel, path, cap) ? DR_OPEN : DR_NONE;
        snprintf(dlg.err, sizeof dlg.err, "choose a file first");
        return DR_NONE;
    }
    if (dlg.mode == DLG_SAVE) {
        if (!dlg_clean_name(dlg.name, clean, sizeof clean)) { snprintf(dlg.err, sizeof dlg.err, "that is not a usable file name"); return DR_NONE; }
        path_join(cand, sizeof cand, dlg.dir, clean);
        if (DirectoryExists(cand)) { snprintf(dlg.err, sizeof dlg.err, "a folder with that name exists"); return DR_NONE; }
        snprintf(path, cap, "%s", cand);
        return FileExists(cand) ? DR_CONFIRM : DR_SAVE;
    }
    return DR_NONE;
}

/* ---- documents ---- */
static void msg_open(int kind, const char *text, int after, const char *after_path, const char *path)
{
    TRACE("prompt.open", "kind=%s", kind == MSG_UNSAVED ? "unsaved" : kind == MSG_OVERWRITE ? "overwrite" : "error");
    mbox.kind = kind; mbox.after = after;
    snprintf(mbox.text, sizeof mbox.text, "%.399s", text);
    snprintf(mbox.after_path, sizeof mbox.after_path, "%.1023s", after_path ? after_path : "");
    snprintf(mbox.path, sizeof mbox.path, "%.1023s", path ? path : "");
}

/* ---- tabs: every open diagram has a tab ----
 * The diagram being edited lives in the ordinary globals (E, cam, undo history, ...), so all the editing code stays as it is.
 * The other tabs keep their state in `tabs[]`; switching stashes the globals into the slot of the tab being left and loads
 * those of the tab being entered (pointer swaps, no copying of elements).  The slot of the active tab is stale. */
#define MAX_TABS 16
typedef struct {
    Elem *E; int nE, capE; unsigned uid_counter, z_counter; float cx, cy, cz;
    Elem help;
    char path[1024]; bool autofit, modified; unsigned rev; int pending_kind; bool type_break_after, break_next;
    Snap *hist; int nhist, caphist, hcur; size_t undo_bytes; unsigned snap_serial, saved_id, committed_rev; int last_kind; double last_t;
} Doc;
static Doc tabs[MAX_TABS];
static int ntabs = 1, cur_tab = 0;

static void doc_stash(Doc *d)
{
    d->E = E; d->nE = nE; d->capE = capE; d->uid_counter = uid_counter; d->z_counter = z_counter;
    d->help = help;
    d->cx = cam.x; d->cy = cam.y; d->cz = cam.zoom;
    snprintf(d->path, sizeof d->path, "%s", cur_path);
    d->autofit = autofit; d->modified = modified; d->rev = rev; d->pending_kind = pending_kind;
    d->type_break_after = type_break_after; d->break_next = break_next;
    d->hist = hist; d->nhist = nhist; d->caphist = caphist; d->hcur = hcur; d->undo_bytes = undo_bytes;
    d->snap_serial = snap_serial; d->saved_id = saved_id; d->committed_rev = committed_rev; d->last_kind = last_kind; d->last_t = last_t;
}
static void doc_load(const Doc *d)
{
    E = d->E; nE = d->nE; capE = d->capE; uid_counter = d->uid_counter; z_counter = d->z_counter;
    help = d->help;
    cam.x = d->cx; cam.y = d->cy; cam.zoom = d->cz;
    snprintf(cur_path, sizeof cur_path, "%s", d->path);
    autofit = d->autofit; modified = d->modified; rev = d->rev; pending_kind = d->pending_kind;
    type_break_after = d->type_break_after; break_next = d->break_next;
    hist = d->hist; nhist = d->nhist; caphist = d->caphist; hcur = d->hcur; undo_bytes = d->undo_bytes;
    snap_serial = d->snap_serial; saved_id = d->saved_id; committed_rev = d->committed_rev; last_kind = d->last_kind; last_t = d->last_t;
    nglue = 0; ed_focus = false; ed_pos = 0; rb_on = false;                 /* transient interaction state belongs to no diagram */
    order_dirty = true; dirty = true; title_dirty = true;
}
/* Make the globals an empty, unsaved diagram with a fresh undo history (the previous contents must be stashed or freed). */
static void doc_fresh(void)
{
    E = NULL; nE = capE = 0; uid_counter = z_counter = 0;
    memset(&help, 0, sizeof help);
    cam.x = 0; cam.y = 0; cam.zoom = 1;
    cur_path[0] = '\0'; autofit = false; modified = false; rev = 0; pending_kind = UC_ACTION;
    type_break_after = break_next = false;
    hist = NULL; nhist = caphist = 0; hcur = -1; undo_bytes = 0; snap_serial = saved_id = committed_rev = 0; last_kind = UC_ACTION; last_t = -100;
    nglue = 0; ed_focus = false; ed_pos = 0; rb_on = false;
    undo_reset();
    fit_all(win_w, win_h);
    order_dirty = true; dirty = true; title_dirty = true;
}
static void doc_free_current(void)
{
    clear_all(); free(E); E = NULL; nE = capE = 0;
    free(help.text); free(help.ln); memset(&help, 0, sizeof help);
    while (nhist > 0) snap_free(&hist[--nhist]);
    free(hist); hist = NULL; caphist = 0; hcur = -1; undo_bytes = 0;
}
static bool tab_is_modified(int i) { return i == cur_tab ? modified : tabs[i].modified; }
static const char *tab_path(int i) { return i == cur_tab ? cur_path : tabs[i].path; }
static void tab_label(int i, char *buf, size_t n)
{
    const char *p = tab_path(i);
    snprintf(buf, n, "%s%s", p[0] ? GetFileName(p) : "untitled", tab_is_modified(i) ? " *" : "");
}
static void tab_switch(int i)
{
    if (i < 0 || i >= ntabs || i == cur_tab) return;
    TRACE("tab.switch", "from=%d to=%d path=%s", cur_tab, i, tq(tabs[i].path));
    doc_stash(&tabs[cur_tab]);
    cur_tab = i;
    doc_load(&tabs[i]);
}
/* A new empty tab at the end; it becomes the active one. */
static bool tab_add_empty(void)
{
    if (ntabs >= MAX_TABS) { set_status("too many open diagrams: close a tab first"); return false; }
    doc_stash(&tabs[cur_tab]);
    cur_tab = ntabs++;
    doc_fresh();
    TRACE("tab.new", "index=%d tabs=%d", cur_tab, ntabs);
    return true;
}
/* Close the active tab without asking.  The last tab is never removed: it is replaced by an empty diagram. */
static void tab_remove_current(void)
{
    int i;
    TRACE("tab.close", "index=%d modified=%d path=%s", cur_tab, (int)modified, tq(cur_path));
    doc_free_current();
    if (ntabs == 1) { doc_fresh(); return; }
    for (i = cur_tab; i < ntabs - 1; i++) tabs[i] = tabs[i + 1];
    ntabs--;
    if (cur_tab >= ntabs) cur_tab = ntabs - 1;
    doc_load(&tabs[cur_tab]);
}

static void doc_new(void)
{
    if (!tab_add_empty()) return;
    set_status("new diagram");
}
static bool doc_open(const char *path)
{
    int i, old = cur_tab;
    bool pristine;
    for (i = 0; i < ntabs; i++)
        if (!strcmp(tab_path(i), path)) { TRACE("file.already_open", "path=%s", tq(path)); tab_switch(i); set_status("already open"); return true; }
    pristine = !cur_path[0] && !modified && !can_undo();                 /* an untouched new diagram makes way for the file */
    if (!tab_add_empty()) return false;
    if (!load_uxf(path)) {
        char t[500];
        TRACE("file.open_failed", "path=%s", tq(path));
        tab_remove_current(); tab_switch(old);
        snprintf(t, sizeof t, "Could not open\n%.300s\nIt is not a readable UMLet diagram.", path);
        msg_open(MSG_ERROR, t, AFTER_NONE, NULL, NULL);
        return false;
    }
    TRACE("file.open", "path=%s elements=%d", tq(path), nE);
    undo_reset();
    fit_all(win_w, win_h); autofit = true;
    if (pristine) { tab_switch(old); tab_remove_current(); tab_switch(ntabs - 1); }
    title_dirty = true; dirty = true;
    {
        char t[1100];
        snprintf(t, sizeof t, "opened %.200s (%d elements)", GetFileName(path), nE);
        set_status(t);
    }
    return true;
}
static void prompt_unsaved(int act, const char *path)
{
    char t[400];
    snprintf(t, sizeof t, "Save changes to\n%.200s\nbefore continuing?", cur_path[0] ? GetFileName(cur_path) : "this diagram");
    msg_open(MSG_UNSAVED, t, act, path, NULL);
}
/* Quitting: every diagram with unsaved changes is shown and asked about, one after the other. */
static void quit_step(void)
{
    int i;
    for (i = 0; i < ntabs; i++) if (tab_is_modified(i)) break;
    if (i == ntabs) { quit_now = true; return; }
    tab_switch(i);
    prompt_unsaved(AFTER_QUIT, NULL);
}
static void perform_action(int act, const char *path)
{
    switch (act) {
    case AFTER_NEW: doc_new(); break;
    case AFTER_OPEN_DIALOG: dlg_open(DLG_OPEN, AFTER_NONE, NULL); break;
    case AFTER_OPEN_PATH: doc_open(path); break;
    case AFTER_QUIT: quit_step(); break;
    case AFTER_CLOSE_TAB: tab_remove_current(); break;
    default: break;
    }
}
/* Run `act`; closing a diagram (or the program) first asks what to do with unsaved changes. */
static void request_action(int act, const char *path)
{
    if (act == AFTER_QUIT) { quit_step(); return; }
    if (act == AFTER_CLOSE_TAB && modified) { prompt_unsaved(act, path); return; }
    perform_action(act, path);
}
/* Save to the file of the diagram; a diagram without a file name goes through Save As. */
static void save_cmd(double now)
{
    if (!cur_path[0]) { dlg_open(DLG_SAVE, AFTER_NONE, NULL); return; }
    if (save_doc(cur_path, now)) set_status("saved"); else set_status("save failed");
    title_dirty = true;
}
/* Write the diagram to `path` (chosen in the Save As dialog), then continue with what was pending. */
static bool dlg_commit_save(const char *path, double now)
{
    int after = dlg.after;
    char ap[1024];
    if (!save_doc(path, now)) { snprintf(dlg.err, sizeof dlg.err, "could not write %.150s", path); return false; }
    snprintf(ap, sizeof ap, "%s", dlg.after_path);
    {
        char t[1100];
        snprintf(t, sizeof t, "saved %.200s", GetFileName(path));
        set_status(t);
    }
    title_dirty = true;
    dlg_close();
    if (after != AFTER_NONE) perform_action(after, ap);
    return true;
}
static void dlg_apply(int r, const char *path, double now)
{
    if (r == DR_OPEN) { dlg_close(); request_action(AFTER_OPEN_PATH, path); }
    else if (r == DR_SAVE) dlg_commit_save(path, now);
    else if (r == DR_CONFIRM) {
        char t[1100];
        snprintf(t, sizeof t, "%.200s already exists.\nReplace it?", GetFileName(path));
        msg_open(MSG_OVERWRITE, t, AFTER_NONE, NULL, path);
    }
}
/* A prompt button was chosen (MB_*). */
static void msg_choose(int button, double now)
{
    int kind = mbox.kind, after = mbox.after;
    char ap[1024], pth[1024];
    snprintf(ap, sizeof ap, "%s", mbox.after_path);
    snprintf(pth, sizeof pth, "%s", mbox.path);
    mbox.kind = MSG_NONE;
    TRACE("prompt.choose", "kind=%s button=%s", kind == MSG_UNSAVED ? "unsaved" : kind == MSG_OVERWRITE ? "overwrite" : "error", button == MB_FIRST ? "first" : button == MB_SECOND ? "second" : "cancel");
    if (kind == MSG_UNSAVED) {
        if (button == MB_FIRST) {                                   /* Save */
            if (!cur_path[0]) { dlg_open(DLG_SAVE, after, ap); return; }              /* needs a name: Save As, then continue */
            if (save_doc(cur_path, now)) { title_dirty = true; perform_action(after, ap); }
            else msg_open(MSG_ERROR, "Could not save the diagram.", AFTER_NONE, NULL, NULL);
        } else if (button == MB_SECOND) {                           /* Discard */
            if (after == AFTER_QUIT) tab_remove_current();           /* this diagram is dropped; the next one is asked about */
            perform_action(after, ap);
        }                                                           /* Cancel: nothing happens */
    } else if (kind == MSG_OVERWRITE) {
        if (button == MB_FIRST) dlg_commit_save(pth, now);
    }
}

#define DLG_ROW_H 26.0f

/* raygui's text box has no selection.  A field that has just gained focus is "fresh": its whole text counts as selected,
 * so the first edit replaces it - typed or pasted characters become the new text, Backspace/Delete empties it. */
static void fresh_fix(char *text, const char *before, bool *fresh)
{
    size_t lb, lt, p = 0, ins;
    if (!*fresh || !strcmp(text, before)) return;                    /* nothing edited yet */
    *fresh = false;
    lb = strlen(before); lt = strlen(text);
    if (lt > lb) {                                                   /* characters were inserted somewhere: keep only those */
        ins = lt - lb;
        while (p < lb && text[p] == before[p]) p++;                  /* insertion point = end of the common prefix */
        if (!strcmp(text + p + ins, before + p)) { memmove(text, text + p, ins); text[ins] = '\0'; }
        else text[0] = '\0';
    } else text[0] = '\0';                                          /* a deletion removes the "selection" */
    textBoxCursorIndex = (int)strlen(text);
}

static void dlg_scroll_to(int idx, int rows)
{
    if ((float)idx < dlg.scroll) dlg.scroll = (float)idx;
    if ((float)idx >= dlg.scroll + (float)rows) dlg.scroll = (float)(idx - rows + 1);
}

/* Draw the Open / Save As dialog and handle its input (immediate mode; call between BeginDrawing and EndDrawing). */
static void dlg_draw(int W, int H, double now, bool active)
{
    float dw = fminf(680.0f, (float)W - 40.0f), dh = fminf(430.0f, (float)H - 30.0f);
    Rectangle box = { ((float)W - dw)/2, ((float)H - dh)/2, dw, dh };
    Rectangle pathr = { box.x + 12, box.y + 44, box.width - 24 - 60, 28 };
    Rectangle upr = { box.x + box.width - 12 - 52, box.y + 44, 52, 28 };
    Rectangle listr = { box.x + 12, box.y + 82, box.width - 24, box.height - 82 - 104 };
    Rectangle namer = { box.x + 12 + 64, box.y + box.height - 94, box.width - 24 - 64, 28 };
    Rectangle okr = { box.x + box.width - 12 - 110 - 8 - 110, box.y + box.height - 46, 110, 34 };
    Rectangle cancelr = { box.x + box.width - 12 - 110, box.y + box.height - 46, 110, 34 };
    Vector2 m = GetMousePosition();
    int rows = (int)(listr.height/DLG_ROW_H), i, r = DR_NONE;
    bool enter = active && (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER));
    bool was_path = dlg.path_edit, was_name = dlg.name_edit, editing = was_path || was_name, accept = false, go_up = false;
    char path[1024];

    /* ---- input that does not depend on the widgets ---- */
    if (active) {
        if (IsKeyPressed(KEY_ESCAPE)) { dlg_close(); return; }
        if (enter) { if (was_path) { dlg_set_dir(dlg.pathbuf); dlg.path_edit = false; enter = false; } else accept = true; }
        if (!editing && dlg.nent > 0) {
            int sel = dlg.sel;
            if (key_rep(KEY_DOWN)) sel = sel < 0 ? 0 : (sel + 1 < dlg.nent ? sel + 1 : sel);
            if (key_rep(KEY_UP)) sel = sel < 0 ? 0 : (sel > 0 ? sel - 1 : 0);
            if (key_rep(KEY_PAGE_DOWN)) sel = (sel < 0 ? 0 : sel) + rows - 1 < dlg.nent ? (sel < 0 ? 0 : sel) + rows - 1 : dlg.nent - 1;
            if (key_rep(KEY_PAGE_UP)) sel = (sel < 0 ? 0 : sel) - rows + 1 > 0 ? (sel < 0 ? 0 : sel) - rows + 1 : 0;
            if (IsKeyPressed(KEY_HOME)) sel = 0;
            if (IsKeyPressed(KEY_END)) sel = dlg.nent - 1;
            if (sel != dlg.sel) { dlg_select(sel); dlg_scroll_to(sel, rows); }
        }
        if (!editing && key_rep(KEY_BACKSPACE)) go_up = true;
        if (CheckCollisionPointRec(m, listr)) {
            float wh = GetMouseWheelMove();
            if (wh != 0) dlg.scroll -= wh*3;
        }
    }
    {   float maxs = (float)dlg.nent - (float)rows; if (maxs < 0) maxs = 0; dlg.scroll = clampf(dlg.scroll, 0, maxs); }

    /* ---- drawing ---- */
    DrawRectangle(0, 0, W, H, (Color){ 0, 0, 0, 110 });
    DrawRectangleRec(box, (Color){ 245, 245, 245, 255 });
    DrawRectangleLinesEx(box, 1, (Color){ 110, 110, 110, 255 });
    text_draw(dlg.mode == DLG_OPEN ? "Open diagram" : "Save diagram as", (Vector2){ box.x + 12, box.y + 10 }, 22, BLACK);
    {
        char before[1024];
        snprintf(before, sizeof before, "%s", dlg.pathbuf);
        if (GuiTextBox(pathr, dlg.pathbuf, (int)sizeof dlg.pathbuf, dlg.path_edit)) {
            dlg.path_edit = !dlg.path_edit;
            if (dlg.path_edit) { dlg.name_edit = false; dlg.path_fresh = true; }
        }
        if (dlg.path_edit) fresh_fix(dlg.pathbuf, before, &dlg.path_fresh);
    }
    if (GuiButton(upr, "Up")) go_up = true;

    DrawRectangleRec(listr, WHITE);
    DrawRectangleLinesEx(listr, 1, GRAY);
    BeginScissorMode((int)listr.x + 1, (int)listr.y + 1, (int)listr.width - 2, (int)listr.height - 2);
    for (i = (int)dlg.scroll; i < dlg.nent && i < (int)dlg.scroll + rows + 1; i++) {
        Rectangle row = { listr.x + 1, listr.y + 1 + ((float)i - dlg.scroll)*DLG_ROW_H, listr.width - 2 - (dlg.nent > rows ? 12 : 0), DLG_ROW_H };
        char label[300];
        bool hover = active && !editing && CheckCollisionPointRec(m, row) && CheckCollisionPointRec(m, listr);
        const DEntry *e = &dlg.ent[i];
        if (i == dlg.sel) DrawRectangleRec(row, (Color){ 190, 215, 255, 255 });
        else if (hover) DrawRectangleRec(row, (Color){ 228, 238, 255, 255 });
        if (!strcmp(e->name, "..")) snprintf(label, sizeof label, ".. (parent folder)");
        else snprintf(label, sizeof label, "%s%s", e->name, e->dir ? "/" : "");
        text_draw(label, (Vector2){ row.x + 8, row.y + 4 }, 18, e->dir ? (Color){ 30, 70, 160, 255 } : BLACK);
        if (active && CheckCollisionPointRec(m, row) && CheckCollisionPointRec(m, listr) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            bool dbl = (dlg.click_idx == i && now - dlg.click_t < 0.4);
            dlg_select(i);
            dlg.path_edit = dlg.name_edit = false;
            dlg.click_idx = dbl ? -1 : i; dlg.click_t = now;
            if (dbl) {
                if (e->dir) { dlg_activate(i, path, sizeof path); break; }       /* the list changed: stop drawing this pass */
                accept = true;
            }
        }
    }
    EndScissorMode();
    if (dlg.nent > rows) {                                                       /* scroll bar */
        float track = listr.height - 2, thumb = fmaxf(20, track*(float)rows/(float)dlg.nent);
        float pos = (dlg.nent - rows) > 0 ? dlg.scroll/(float)(dlg.nent - rows) : 0;
        DrawRectangle((int)(listr.x + listr.width - 11), (int)listr.y + 1, 10, (int)track, (Color){ 235, 235, 235, 255 });
        DrawRectangle((int)(listr.x + listr.width - 10), (int)(listr.y + 1 + pos*(track - thumb)), 8, (int)thumb, (Color){ 150, 150, 150, 255 });
    }

    text_draw("Name:", (Vector2){ box.x + 12, box.y + box.height - 90 }, 18, DARKGRAY);
    {
        char before[256];
        snprintf(before, sizeof before, "%s", dlg.name);
        if (GuiTextBox(namer, dlg.name, (int)sizeof dlg.name, dlg.name_edit)) {
            dlg.name_edit = !dlg.name_edit;
            if (dlg.name_edit) { dlg.path_edit = false; dlg.name_fresh = true; }
        }
        if (dlg.name_edit) fresh_fix(dlg.name, before, &dlg.name_fresh);
    }
    if (dlg.err[0]) text_draw(dlg.err, (Vector2){ box.x + 12, box.y + box.height - 58 }, 16, (Color){ 190, 0, 0, 255 });
    else text_draw("Only .uxf files are shown.", (Vector2){ box.x + 12, box.y + box.height - 58 }, 14, GRAY);
    if (GuiButton(okr, dlg.mode == DLG_OPEN ? "Open" : "Save")) accept = true;
    if (GuiButton(cancelr, "Cancel")) { dlg_close(); return; }

    /* ---- results ---- */
    if (go_up) { char p[1024]; path_parent(p, sizeof p, dlg.dir); dlg_set_dir(p); }
    if (accept && active) { r = dlg_accept(path, sizeof path); dlg_apply(r, path, now); }
}

/* Draw a prompt (unsaved changes / overwrite / error) and handle its buttons. */
static void msg_draw(int W, int H, double now)
{
    float bw = fminf(500.0f, (float)W - 40.0f), bh = 210;
    Rectangle box = { ((float)W - bw)/2, ((float)H - bh)/2, bw, bh };
    const char *b1 = "OK", *b2 = NULL, *b3 = NULL, *title = "Problem";
    Rectangle r1, r2, r3;
    char line[400];
    const char *p;
    float y;
    int choice = -1;
    if (mbox.kind == MSG_UNSAVED) { title = "Unsaved changes"; b1 = "Save"; b2 = "Discard"; b3 = "Cancel"; }
    else if (mbox.kind == MSG_OVERWRITE) { title = "File exists"; b1 = "Replace"; b3 = "Cancel"; }
    r3 = (Rectangle){ box.x + box.width - 12 - 100, box.y + bh - 48, 100, 34 };
    r2 = (Rectangle){ r3.x - 8 - 110, r3.y, 110, 34 };
    r1 = (Rectangle){ (b3 ? (b2 ? r2.x : r3.x) : r3.x) - (b2 ? 8 + 100 : (b3 ? 8 + 110 : 0)), r3.y, 100, 34 };
    if (!b3) r1 = r3;
    if (b3 && !b2) { r1 = (Rectangle){ r3.x - 8 - 110, r3.y, 110, 34 }; }
    if (b2) r1 = (Rectangle){ r2.x - 8 - 100, r3.y, 100, 34 };
    DrawRectangle(0, 0, W, H, (Color){ 0, 0, 0, 90 });
    DrawRectangleRec(box, (Color){ 250, 250, 250, 255 });
    DrawRectangleLinesEx(box, 1, (Color){ 90, 90, 90, 255 });
    text_draw(title, (Vector2){ box.x + 14, box.y + 10 }, 22, BLACK);
    y = box.y + 50;
    for (p = mbox.text; *p; ) {                                  /* the text, line by line */
        const char *nl = strchr(p, '\n');
        int n = nl ? (int)(nl - p) : (int)strlen(p);
        snprintf(line, sizeof line, "%.*s", n, p);
        text_draw(line, (Vector2){ box.x + 14, y }, 18, DARKGRAY);
        y += 24;
        p += n; if (*p == '\n') p++;
    }
    if (GuiButton(r1, b1)) choice = MB_FIRST;
    if (b2 && GuiButton(r2, b2)) choice = MB_SECOND;
    if (b3 && GuiButton(r3, b3)) choice = MB_CANCEL;
    if (IsKeyPressed(KEY_ESCAPE)) choice = b3 ? MB_CANCEL : MB_FIRST;
    if ((IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER)) && mbox.kind != MSG_OVERWRITE) choice = MB_FIRST;   /* never "Replace" by Enter */
    if (choice >= 0) msg_choose(choice, now);
}

/* The File menu: a list under the "File" button. Returns after performing the chosen command. */
static const struct { const char *name, *key; } FILE_MENU[] = {
    { "New", "Ctrl+N" }, { "Open...", "Ctrl+O" }, { "Save", "Ctrl+S" }, { "Save As...", "Ctrl+Shift+S" },
    { "Export PNG", "Ctrl+E" }, { "Export PNG  2x", "Ctrl+Shift+E" }, { "Quit", "" } };
#define FILE_MENU_N ((int)(sizeof FILE_MENU/sizeof FILE_MENU[0]))

static void file_command(int idx, double now)
{
    TRACE("menu.choose", "menu=file item=%s", tq(FILE_MENU[idx].name));
    switch (idx) {
    case 0: request_action(AFTER_NEW, NULL); break;
    case 1: request_action(AFTER_OPEN_DIALOG, NULL); break;
    case 2: save_cmd(now); break;
    case 3: dlg_open(DLG_SAVE, AFTER_NONE, NULL); break;
    case 4: want_export = 1.0f; break;
    case 5: want_export = 2.0f; break;
    case 6: restart_wanted = false; request_action(AFTER_QUIT, NULL); break;
    default: break;
    }
}
static void menu_draw(double now)
{
    Rectangle fb = { 8, 7, 58, 30 };
    Rectangle mr = { 8, (float)TOOL_H, 300, (float)FILE_MENU_N*30 + 8 };
    Vector2 m = GetMousePosition();
    int i, pick = -1;
    DrawRectangleRec(mr, (Color){ 250, 250, 250, 255 });
    DrawRectangleLinesEx(mr, 1, (Color){ 110, 110, 110, 255 });
    for (i = 0; i < FILE_MENU_N; i++) {
        Rectangle row = { mr.x + 4, mr.y + 4 + (float)i*30, mr.width - 8, 30 };
        bool hover = CheckCollisionPointRec(m, row);
        if (hover) DrawRectangleRec(row, (Color){ 200, 220, 255, 255 });
        text_draw(FILE_MENU[i].name, (Vector2){ row.x + 10, row.y + 5 }, 18, BLACK);
        if (FILE_MENU[i].key[0]) {
            float kw = text_w(FILE_MENU[i].key, 15);
            text_draw(FILE_MENU[i].key, (Vector2){ row.x + row.width - kw - 10, row.y + 7 }, 15, GRAY);
        }
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) pick = i;
    }
    if (pick >= 0) { file_menu_open = false; file_command(pick, now); return; }
    if (IsKeyPressed(KEY_ESCAPE)) file_menu_open = false;
    else if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !CheckCollisionPointRec(m, mr) && !CheckCollisionPointRec(m, fb)) file_menu_open = false;
}

/* ---- Help: a menu with two entries: the table of keys and mouse actions, and the list of keywords for the text of elements ---- */
static void help_show_page(bool on, int page)
{
    if (on == help_open && (!on || page == help_page)) return;
    help_open = on; help_fresh = on;
    if (on) { help_page = page; kw_scroll = 0; help_menu_open = false; file_menu_open = false; ctx_open = false; }
    TRACE(on ? "help.open" : "help.close", "table=%s", help_page == 1 ? "keywords" : "keys");
    dirty = true;
}
static void help_show(bool on) { help_show_page(on, 0); }
static void help_menu_draw(void)
{
    static const char *const ITEM[2] = { "Keyboard and mouse", "Keywords for elements" };
    Rectangle fb = { 280, 7, 62, 30 };
    Rectangle mr = { 280, (float)TOOL_H, 260, 68 };
    Vector2 m = GetMousePosition();
    bool lp = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    int i;
    DrawRectangleRec(mr, (Color){ 250, 250, 250, 255 });
    DrawRectangleLinesEx(mr, 1, (Color){ 110, 110, 110, 255 });
    for (i = 0; i < 2; i++) {
        Rectangle row = { mr.x + 4, mr.y + 4 + (float)i*30, mr.width - 8, 30 };
        bool hover = CheckCollisionPointRec(m, row);
        if (hover) DrawRectangleRec(row, (Color){ 200, 220, 255, 255 });
        text_draw(ITEM[i], (Vector2){ row.x + 10, row.y + 5 }, 18, BLACK);
        if (i == 0) text_draw("F1", (Vector2){ row.x + row.width - text_w("F1", 15) - 10, row.y + 7 }, 15, GRAY);
        if (hover && lp) { TRACE("menu.choose", "menu=help item=\"%s\"", ITEM[i]); help_show_page(true, i); return; }
    }
    if (IsKeyPressed(KEY_ESCAPE)) help_menu_open = false;
    else if (lp && !CheckCollisionPointRec(m, mr) && !CheckCollisionPointRec(m, fb)) help_menu_open = false;
}
/* { action, how }; a NULL `how` is a heading. The table has two columns: the second starts at the heading "Arrows". */
static const char *const HELP[][2] = {
    { "Sheet", NULL },
    { "Move the sheet", "drag the empty sheet, Space+drag, right drag" },
    { "Scroll", "wheel (Shift: sideways), scroll bars" },
    { "Zoom", "Ctrl+wheel" },
    { "Fit the diagram", "F" },
    { "Selecting", NULL },
    { "Select", "click an element" },
    { "Deselect", "click the empty sheet, Esc" },
    { "Add to the selection", "Ctrl or Shift + click" },
    { "Selection rectangle", "Ctrl+drag: \xe2\x86\x92 inside, \xe2\x86\x90 touching" },
    { "Select all", "Ctrl+A" },
    { "Graphics", NULL },
    { "Place one", "palette: double-click, or drag it" },
    { "Copy one", "double-click it, Ctrl+D" },
    { "Move", "drag, arrow keys" },
    { "Resize", "drag a square handle" },
    { "Delete", "Del, Backspace" },
    { "Layer up / down", "right-click the element" },
    { "Copy / cut / paste", "Ctrl+C / X / V" },
    { "Undo / redo", "Ctrl+Z / Ctrl+Y" },
    { "Arrows", NULL },
    { "New joint", "drag the line" },
    { "Remove a joint", "double-click it" },
    { "Move one end", "drag its end" },
    { "Move the whole arrow", "drag the middle square" },
    { "Files and tabs", NULL },
    { "New / open", "Ctrl+N / Ctrl+O, drop a .uxf file" },
    { "Save / save as", "Ctrl+S / Ctrl+Shift+S" },
    { "Export PNG / 2x", "Ctrl+E / Ctrl+Shift+E" },
    { "Close the tab", "Ctrl+W, middle-click" },
    { "Next / previous tab", "Ctrl+Tab / Ctrl+Shift+Tab" },
    { "Copy tab name or path", "right-click the tab" },
    { "Text box (right side)", NULL },
    { "File settings", "click the empty sheet, then the box" },
    { "Font of the diagram", "fontsize=14   fontfamily=Monospaced" },
    { "Select text", "drag, double / triple click, Shift+arrows" },
    { "By words", "Ctrl+arrows, Ctrl+Backspace" },
    { "Leave the box", "Esc" },
    { "This help", "F1" } };
#define HELP_N ((int)(sizeof HELP/sizeof HELP[0]))

/* { text to copy, what it does, used for }; a NULL `what` is a heading, an empty text to copy is a note (not clickable). */
static const char *const KEYWORDS[][3] = {
    { "Lines of text", NULL, NULL },
    { "--", "divider line", "class, state, use case" },
    { "*bold*", "this whole line bold", "all elements" },
    { "/italic/", "this whole line italic", "all elements" },
    { "_underlined_", "this whole line underlined", "all elements" },
    { "// comment", "line that is not shown", "all elements" },
    { "Colours", NULL, NULL },
    { "bg=lightgray", "background colour", "boxes" },
    { "fg=blue", "colour of lines and text", "all elements" },
    { "transparency=50", "0 solid ... 100 see-through", "boxes" },
    { "", "names: black white red green blue yellow", "" },
    { "", "orange magenta cyan pink gray lightgray", "" },
    { "", "darkgray transparent, or #rrggbb", "" },
    { "Lines", NULL, NULL },
    { "lw=2", "line width: 1, 2, 3 ...", "all elements" },
    { "lt=.", "dashed border (.. dotted)", "boxes" },
    { "lt=-", "plain line", "arrow" },
    { "lt=.", "dashed line (.. dotted)", "arrow" },
    { "lt=->", "open arrow at the end", "arrow" },
    { "lt=<-", "open arrow at the start", "arrow" },
    { "lt=<->", "open arrows at both ends", "arrow" },
    { "lt=->>", "hollow triangle", "arrow" },
    { "lt=->>>", "filled triangle", "arrow" },
    { "lt=->>>>", "hollow diamond", "arrow" },
    { "lt=->>>>>", "filled diamond", "arrow" },
    { "lt=.>", "dashed with an arrow (..> dotted)", "arrow" },
    { "m1=text", "text near the start", "arrow" },
    { "m2=text", "text near the end", "arrow" },
    { "r1=role", "role name at the start", "arrow" },
    { "r2=role", "role name at the end", "arrow" },
    { "Text position", NULL, NULL },
    { "halign=left", "left (center, right)", "boxes" },
    { "valign=top", "at the top (center, bottom)", "boxes" },
    { "style=wordwrap", "wrap long lines at the element", "boxes" },
    { "Special states", NULL, NULL },
    { "type=initial", "start of the machine", "special state" },
    { "type=final", "end of the machine", "special state" },
    { "type=decision", "diamond", "special state" },
    { "type=termination", "cross", "special state" },
    { "type=flow_final", "circle with a cross", "special state" },
    { "type=history", "shallow history (H)", "special state" },
    { "type=history_deep", "deep history (H*)", "special state" },
    { "Order", NULL, NULL },
    { "layer=1", "higher layers are drawn on top", "all elements" },
    { "File settings (right side)", NULL, NULL },
    { "fontsize=14", "font size of the whole diagram", "file settings" },
    { "fontfamily=SansSerif", "or Serif, Monospaced", "file settings" } };
#define KEYWORDS_N ((int)(sizeof KEYWORDS/sizeof KEYWORDS[0]))
#define KW_ROW_H 23.0f
static void kw_draw(int W, int H)
{
    float pw = fminf(900, (float)W - 20), ph = fminf(720, (float)H - 20), content = (float)KEYWORDS_N*KW_ROW_H;
    Rectangle p = { ((float)W - pw)/2, ((float)H - ph)/2, pw, ph }, lr, ok;
    Vector2 m = GetMousePosition();
    Color blue = { 0, 90, 190, 255 };
    float x1, x2, x3, maxs;
    int i, hit = -1;
    lr = (Rectangle){ p.x + 8, p.y + 96, p.width - 16, p.height - 96 - 54 };
    ok = (Rectangle){ p.x + p.width - 100, p.y + p.height - 42, 88, 30 };
    x1 = lr.x + 8; x2 = lr.x + 268; x3 = lr.x + 668;
    maxs = fmaxf(0, content - lr.height);
    if (CheckCollisionPointRec(m, p)) kw_scroll -= GetMouseWheelMove()*KW_ROW_H*3;
    kw_scroll = clampf(kw_scroll, 0, maxs);
    DrawRectangle(0, 0, W, H, (Color){ 0, 0, 0, 90 });
    DrawRectangleRec(p, (Color){ 252, 252, 252, 255 });
    DrawRectangleLinesEx(p, 1, (Color){ 100, 100, 100, 255 });
    text_draw("Keywords for the text of an element", (Vector2){ p.x + 16, p.y + 12 }, 22, BLACK);
    text_draw("Click a line to copy it, then paste it with Ctrl+V into the text of an element (a line of its own).", (Vector2){ p.x + 16, p.y + 44 }, 15, (Color){ 70, 70, 70, 255 });
    text_draw_s("Copy", (Vector2){ x1, p.y + 72 }, 16, blue, FS_BOLD);
    text_draw_s("What it does", (Vector2){ x2, p.y + 72 }, 16, blue, FS_BOLD);
    text_draw_s("Used for", (Vector2){ x3, p.y + 72 }, 16, blue, FS_BOLD);
    DrawLine((int)(p.x + 8), (int)(lr.y - 2), (int)(p.x + p.width - 8), (int)(lr.y - 2), (Color){ 190, 190, 190, 255 });
    BeginScissorMode((int)lr.x, (int)lr.y, (int)lr.width, (int)lr.height);
    for (i = 0; i < KEYWORDS_N; i++) {
        float y = lr.y + (float)i*KW_ROW_H - kw_scroll;
        Rectangle row = { lr.x, y, lr.width - 12, KW_ROW_H };
        if (y + KW_ROW_H < lr.y || y > lr.y + lr.height) continue;
        if (!KEYWORDS[i][1]) {
            text_draw_s(KEYWORDS[i][0], (Vector2){ x1, y + 2 }, 16, blue, FS_BOLD);
            DrawLine((int)lr.x, (int)(y + KW_ROW_H - 1), (int)(lr.x + lr.width - 12), (int)(y + KW_ROW_H - 1), (Color){ 215, 215, 215, 255 });
            continue;
        }
        if (KEYWORDS[i][0][0] && CheckCollisionPointRec(m, row) && CheckCollisionPointRec(m, lr)) {
            hit = i;
            DrawRectangleRec(row, (Color){ 200, 220, 255, 255 });
        }
        text_draw(KEYWORDS[i][0], (Vector2){ x1, y + 2 }, 16, BLACK);
        text_draw(KEYWORDS[i][1], (Vector2){ x2, y + 2 }, 16, (Color){ 70, 70, 70, 255 });
        text_draw(KEYWORDS[i][2], (Vector2){ x3, y + 2 }, 16, GRAY);
    }
    EndScissorMode();
    if (maxs > 0) {                                                    /* scroll bar */
        float th = fmaxf(24, lr.height*lr.height/content), ty = lr.y + (lr.height - th)*(kw_scroll/maxs);
        DrawRectangle((int)(lr.x + lr.width - 8), (int)ty, 6, (int)th, (Color){ 170, 170, 170, 255 });
    }
    DrawRectangleRec(ok, CheckCollisionPointRec(m, ok) ? (Color){ 200, 220, 255, 255 } : (Color){ 225, 225, 225, 255 });
    DrawRectangleLinesEx(ok, 1, (Color){ 110, 110, 110, 255 });
    text_draw("Close", (Vector2){ ok.x + (ok.width - text_w("Close", 18))/2, ok.y + 6 }, 18, BLACK);
    if (help_fresh) { help_fresh = false; return; }
    if (hit >= 0 && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        char msg[160];
        SetClipboardText(KEYWORDS[hit][0]);
        TRACE("help.copy", "text=%s", tq(KEYWORDS[hit][0]));
        snprintf(msg, sizeof msg, "copied %s - paste it with Ctrl+V into the text of an element", KEYWORDS[hit][0]);
        set_status(msg);
        help_show(false);
        return;
    }
    if (IsKeyPressed(KEY_ESCAPE) || IsKeyPressed(KEY_ENTER) ||
        (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && (CheckCollisionPointRec(m, ok) || !CheckCollisionPointRec(m, p)))) help_show(false);
}

static void help_draw(int W, int H)
{
    if (help_page == 1) { kw_draw(W, H); return; }
    float pw = fminf(900, (float)W - 20), rows, rh, fs, ph, x, y, col;
    Rectangle p, ok;
    Vector2 m = GetMousePosition();
    int i, split = 0, c = 0, r = 0;
    for (i = 0; i < HELP_N; i++) if (!HELP[i][1] && !strcmp(HELP[i][0], "Arrows")) split = i;
    rows = (float)(split > HELP_N - split ? split : HELP_N - split);
    rh = clampf(((float)H - 110)/rows, 14, 23);                       /* closer lines in a low window */
    fs = fminf(16, rh - 2);
    ph = rows*rh + 96;
    p = (Rectangle){ ((float)W - pw)/2, fmaxf(4, ((float)H - ph)/2), pw, ph };
    ok = (Rectangle){ p.x + p.width - 100, p.y + p.height - 40, 88, 30 };
    DrawRectangle(0, 0, W, H, (Color){ 0, 0, 0, 90 });
    DrawRectangleRec(p, (Color){ 252, 252, 252, 255 });
    DrawRectangleLinesEx(p, 1, (Color){ 100, 100, 100, 255 });
    text_draw("Keyboard and mouse", (Vector2){ p.x + 16, p.y + 12 }, 22, BLACK);
    col = (p.width - 24)/2;
    for (i = 0; i < HELP_N; i++, r++) {
        if (i == split) { c = 1; r = 0; }
        x = p.x + 16 + (float)c*col; y = p.y + 48 + (float)r*rh;
        if (!HELP[i][1]) {
            text_draw_s(HELP[i][0], (Vector2){ x, y }, fs, (Color){ 0, 90, 190, 255 }, FS_BOLD);
            DrawLine((int)x, (int)(y + rh - 2), (int)(x + col - 24), (int)(y + rh - 2), (Color){ 215, 215, 215, 255 });
        } else {
            text_draw(HELP[i][0], (Vector2){ x, y }, fs, BLACK);
            text_draw(HELP[i][1], (Vector2){ x + col*0.37f, y }, fs, (Color){ 70, 70, 70, 255 });
        }
    }
    DrawRectangleRec(ok, CheckCollisionPointRec(m, ok) ? (Color){ 200, 220, 255, 255 } : (Color){ 225, 225, 225, 255 });
    DrawRectangleLinesEx(ok, 1, (Color){ 110, 110, 110, 255 });
    text_draw("Close", (Vector2){ ok.x + (ok.width - text_w("Close", 18))/2, ok.y + 6 }, 18, BLACK);
    if (help_fresh) { help_fresh = false; return; }
    if (IsKeyPressed(KEY_ESCAPE) || IsKeyPressed(KEY_ENTER) ||
        (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && (CheckCollisionPointRec(m, ok) || !CheckCollisionPointRec(m, p)))) help_show(false);
}

/* ------------------------------------------------------------- update check
 * A button in the toolbar says whether a newer umlec is published on GitHub: green = this is the newest, red = a newer release
 * exists, gray = not known (not checked yet, still checking, not connected, no release yet). A click always opens the wizard (a
 * dialog) and asks again, so what it says is never stale; for a newer version it offers the download page. Nothing is downloaded or
 * replaced yet. The check also starts with --check-updates, and by itself at every normal start unless --no-update-check; it asks GitHub's releases API through the system's `curl` on a helper thread, so the window never waits.
 * UMLEC_UPDATE_URL and UMLEC_OPEN_CMD replace the address and the browser command (for the tests). */
/* The colours of the button; the wizard's coloured edge uses the same ones. */
static const Color UPD_GREEN = { 120, 205, 120, 255 }, UPD_RED = { 235, 100, 100, 255 }, UPD_GRAY = { 200, 200, 200, 255 };
#define UPDATE_API  "https://api.github.com/repos/bartgeier/umlec/releases/latest"
#define UPDATE_PAGE "https://github.com/bartgeier/umlec/releases/latest"
typedef enum { UPD_UNKNOWN, UPD_CHECKING, UPD_CURRENT, UPD_AVAILABLE, UPD_OFFLINE, UPD_NO_RELEASE, UPD_UNSUPPORTED } UpdState;
static UpdState upd_state = UPD_UNKNOWN;
static char upd_latest[48], upd_why[120];
static bool upd_wiz = false;                     /* the update wizard (a dialog) is open: it owns the input */

/* "v1.2.3", "1.2", "1.2.3-rc1": up to four numbers (a suffix is ignored); negative when a is older than b */
static int version_cmp(const char *a, const char *b)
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
static bool json_tag(const char *body, char *out, size_t n)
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
static UpdState upd_classify(const char *out, char *latest, size_t ln, char *why, size_t wn)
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
static const char *upd_state_name(void)
{
    static const char *const N[] = { "unknown", "checking", "current", "available", "offline", "no_release", "unsupported" };
    return N[upd_state];
}
/* ---- the pieces of an installation that need no network (unit-tested) ---- */

/* SHA-256 (FIPS 180-4): a downloaded file is only installed when it matches the checksum that is published with the release */
typedef struct { uint32_t h[8]; uint64_t len; unsigned char buf[64]; size_t n; } Sha256;
static const uint32_t SHA_K[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,
    0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,
    0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,
    0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2 };
static uint32_t rotr32(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
static void sha_init(Sha256 *s)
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
static void sha_update(Sha256 *s, const void *data, size_t n)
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
static void sha_hex(Sha256 *s, char hex[65])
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
static bool sha256_file(const char *path, char hex[65])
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
static bool json_asset(const char *body, const char *name, char *url, size_t un, long *size)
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
static bool sums_find(const char *sums, const char *name, char hex[65])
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
#define MAYBE_UNUSED __attribute__((unused))
typedef intptr_t ProcH;                                       /* a process id (POSIX) or a process HANDLE (Windows); 0 = none */
static int upd_asked = 0;                                     /* counts the checks: part of the address that gets round GitHub's cache */

/* a Windows command line from an argument list, quoted the way CommandLineToArgvW reads it back (unit-tested; only Windows uses it) */
static bool win_cmdline(char *const argv[], char *out, size_t n) MAYBE_UNUSED;
static bool win_cmdline(char *const argv[], char *out, size_t n)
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
static ProcH proc_spawn(char *const argv[]) { char cl[4096]; return win_cmdline(argv, cl, sizeof cl) ? (ProcH)amalgam_ProcStart(cl) : 0; }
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
static ProcH proc_spawn(char *const argv[])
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
static bool path_dir_seps(const char *p, char *dir, size_t n, const char *seps)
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
static int http_status(const char *head)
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
static void upd_start(bool user)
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
#if defined(__linux__) && defined(__x86_64__)
#define UPD_ASSET "umlec-linux-x86_64"
#elif defined(_WIN32) && defined(__x86_64__)
#define UPD_ASSET "umlec-windows-x86_64.exe"
#endif
typedef enum { DL_IDLE, DL_SUMS, DL_BIN, DL_READY, DL_INSTALLED, DL_FAILED } DlState;
static DlState dl_state = DL_IDLE;
static bool dl_ok = false;                       /* this release has a file for this system and the program's folder can be written */
static char dl_bin_url[420], dl_sums_url[420], dl_target[1024], dl_new[1040], dl_sums[1040], dl_msg[160], dl_note[120], dl_hash[65];
static long dl_size = 0, dl_got = 0;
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
static bool restart_spawn(void) { return hook_set("UMLEC_RESTART_SPAWN") || (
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
static void dl_cleanup_old(void)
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
static void dl_start(void)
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
static void dl_poll(void)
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
static void dl_cancel(void)
{
    if (dl_proc) { proc_kill(dl_proc); dl_proc = 0; }
    if (dl_state != DL_INSTALLED && dl_state != DL_IDLE) { remove(dl_new); remove(dl_sums); dl_state = DL_IDLE; TRACE("update.download", "cancelled"); }
}
static void dl_install(void)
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
static void dl_cleanup_old(void) {}
static void dl_start(void) {}
static void dl_poll(void) {}
static void dl_cancel(void) {}
static void dl_install(void) {}
#endif
/* Restart: through the normal quit (it asks about unsaved diagrams first); main() starts the new program after it has quit */
static void dl_restart(void)
{
    restart_wanted = true;
    TRACE("update.restart", "asked");
    request_action(AFTER_QUIT, NULL);
}

/* every frame: pick up the result of the check */
static void upd_poll(void)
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
static void upd_cleanup(void)
{
    if (upd_proc) { proc_kill(upd_proc); upd_proc = 0; remove(upd_hdr); remove(upd_body); }
    dl_cancel();
}
static void upd_open_page(void)
{
    TRACE("update.open", "url=%s", tq(UPDATE_PAGE));
#if defined(_WIN32)
    OpenURL(UPDATE_PAGE);
#else
    {   const char *o = getenv("UMLEC_OPEN_CMD");
        char cmd[700];
        if (!o || !*o) {
#if defined(__APPLE__)
            o = "open";
#else
            o = "xdg-open";
#endif
        }
        snprintf(cmd, sizeof cmd, "%s '%s' >/dev/null 2>&1 &", o, UPDATE_PAGE);
        if (system(cmd) != 0) set_status("could not start the web browser");
    }
#endif
}

/* a click on the button opens the wizard and asks again (a check that is already running is not started twice) */
static void upd_click(void)
{
    upd_wiz = true;
    TRACE("update.wizard", "open");
    if (dl_state == DL_FAILED) dl_state = DL_IDLE;
    if (upd_state != UPD_CHECKING) upd_start(true);
}
static void upd_wizard_close(void)
{
    upd_wiz = false;
    TRACE("update.wizard", "close");
    dirty = true;
}
/* The wizard: what the check found, and what can be done about it. Enter presses the main button, Escape closes (and cancels). */
static void upd_wizard_draw(int W, int H)
{
    enum { A_NONE, A_CLOSE, A_PAGE, A_TRY, A_DOWNLOAD, A_INSTALL, A_RESTART };
    float bw = fminf(520.0f, (float)W - 40.0f), bh = 220, frac = -1;
    Rectangle box = { ((float)W - bw)/2, ((float)H - bh)/2, bw, bh };
    const char *main_b = NULL, *cancel_b = NULL;
    char t1[200], t2[200], t3[120];
    Rectangle rc = { box.x + box.width - 12 - 100, box.y + bh - 48, 100, 34 }, rm = rc;
    bool main_hit = false, cancel_hit = false;
    int act = A_NONE;
    Color edge = UPD_GRAY;                                           /* green = fine, red = something to do or wrong, gray = neutral */
    t1[0] = t2[0] = t3[0] = 0;
    if (dl_state != DL_IDLE) {
        switch (dl_state) {
        case DL_SUMS: case DL_BIN:
            snprintf(t1, sizeof t1, "Downloading version %s ...", upd_latest);
            if (dl_state == DL_BIN && dl_size > 0) { snprintf(t2, sizeof t2, "%ld of %ld KB", dl_got/1024, dl_size/1024); frac = (float)dl_got/(float)dl_size; }
            else if (dl_state == DL_BIN) snprintf(t2, sizeof t2, "%ld KB", dl_got/1024);
            else snprintf(t2, sizeof t2, "Getting the checksum ...");
            cancel_b = "Cancel"; break;
        case DL_READY:
            snprintf(t1, sizeof t1, "Version %s is downloaded and checked.", upd_latest);
            snprintf(t2, sizeof t2, "Install it now? (replaces this program)");
            edge = UPD_GREEN; main_b = "Install"; act = A_INSTALL; cancel_b = "Cancel"; break;
        case DL_INSTALLED:
            snprintf(t1, sizeof t1, "Version %s is installed.", upd_latest);
            snprintf(t2, sizeof t2, "Restart umlec to use it.");
            edge = UPD_GREEN; main_b = "Restart now"; act = A_RESTART; cancel_b = "Later"; break;
        default:                                                  /* DL_FAILED */
            snprintf(t1, sizeof t1, "The update failed:");
            snprintf(t2, sizeof t2, "%.60s", dl_msg);
            edge = UPD_RED; main_b = "Try again"; act = A_DOWNLOAD; cancel_b = "Close"; break;
        }
    } else switch (upd_state) {
    case UPD_CURRENT:
        snprintf(t1, sizeof t1, "Latest release: %s", upd_latest);
        snprintf(t2, sizeof t2, "You are up to date.");
        edge = UPD_GREEN; main_b = "OK"; act = A_CLOSE; break;
    case UPD_AVAILABLE:
        snprintf(t1, sizeof t1, "Latest release: %s", upd_latest);
        snprintf(t2, sizeof t2, version_cmp(upd_latest, UMLEC_VERSION) < 0 ? "It is older than the version you are running."      /* the marked release is OLDER */
                                                                          : "A newer version is available.");
        edge = UPD_RED;
        if (dl_ok) { main_b = "Download"; act = A_DOWNLOAD; }
        else { main_b = "Open download page"; act = A_PAGE; snprintf(t3, sizeof t3, "%.110s", dl_note); }
        cancel_b = "Cancel"; break;
    case UPD_OFFLINE:
        snprintf(t1, sizeof t1, "Could not look for a newer version:");
        snprintf(t2, sizeof t2, "%.60s", upd_why);
        main_b = "Try again"; act = A_TRY; cancel_b = "Close"; break;
    case UPD_NO_RELEASE:
        snprintf(t1, sizeof t1, "No release is published on GitHub yet.");
        main_b = "OK"; act = A_CLOSE; break;
    case UPD_UNSUPPORTED:
        snprintf(t1, sizeof t1, "The update check is not available");
        snprintf(t2, sizeof t2, "on this system yet.");
        main_b = "OK"; act = A_CLOSE; break;
    default:                                                     /* unknown / checking */
        snprintf(t1, sizeof t1, "Looking for a newer version ...");
        cancel_b = "Cancel"; break;
    }
    if (main_b) {
        float mw = fmaxf(100.0f, text_w(main_b, 20) + 30);
        if (cancel_b) rm = (Rectangle){ rc.x - 8 - mw, rc.y, mw, 34 };
        else rm = (Rectangle){ rc.x + rc.width - mw, rc.y, mw, 34 };
    }
    DrawRectangle(0, 0, W, H, (Color){ 0, 0, 0, 90 });
    DrawRectangleRec(box, (Color){ 250, 250, 250, 255 });
    DrawRectangleLinesEx(box, 1, (Color){ 90, 90, 90, 255 });
    DrawRectangle((int)box.x + 1, (int)box.y + 1, 9, (int)bh - 2, edge);           /* the coloured edge: the same colours as the button */
    text_draw("Check for update", (Vector2){ box.x + 24, box.y + 10 }, 22, BLACK);
    text_draw(t1, (Vector2){ box.x + 24, box.y + 56 }, 20, BLACK);
    text_draw(t2, (Vector2){ box.x + 24, box.y + 88 }, 18, DARKGRAY);
    if (t3[0]) text_draw(t3, (Vector2){ box.x + 24, box.y + 118 }, 16, DARKGRAY);
    {   static char last[420];                                      /* what the page says, once per change (the tests read it) */
        char now[420];
        snprintf(now, sizeof now, "%s | %s", t1, t2);
        if (strcmp(now, last)) { snprintf(last, sizeof last, "%s", now); TRACE("update.page", "%s", tq(now)); }
    }
    if (dl_state == DL_SUMS || dl_state == DL_BIN) {              /* the progress bar */
        Rectangle pb = { box.x + 24, box.y + 124, box.width - 38, 16 };
        DrawRectangleRec(pb, (Color){ 225, 225, 225, 255 });
        if (frac >= 0) DrawRectangle((int)pb.x, (int)pb.y, (int)(pb.width*clampf(frac, 0, 1)), (int)pb.height, (Color){ 90, 160, 235, 255 });
        DrawRectangleLinesEx(pb, 1, (Color){ 110, 110, 110, 255 });
    }
    if (main_b && GuiButton(rm, main_b)) main_hit = true;
    if (cancel_b && GuiButton(rc, cancel_b)) cancel_hit = true;
    if (main_b && (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER))) main_hit = true;
    if (IsKeyPressed(KEY_ESCAPE)) cancel_hit = true;
    if (main_hit) {
        switch (act) {
        case A_PAGE: upd_open_page(); upd_wizard_close(); break;
        case A_TRY: upd_start(true); break;
        case A_DOWNLOAD: dl_start(); break;
        case A_INSTALL: dl_install(); break;
        case A_RESTART: upd_wizard_close(); dl_restart(); break;
        default: upd_wizard_close(); break;
        }
    } else if (cancel_hit) { dl_cancel(); upd_wizard_close(); }
}
/* The label is always the same (it says what the button DOES); the colour and the tooltip say what the check found. */
#define UPD_LABEL "Check for update"
/* the button at the right end of the toolbar, with the program's version at its left (when there is room: the statistics sit at the left) */
/* The button never disappears: in a narrow window its label is shortened. The statistics text (left) and the version (beside the button) give way. */
#define UPD_LABEL_SHORT "Update"
#define UPD_MIN_W 480                                   /* the window cannot be made narrower: File ... Help (to x=342) and the button must fit */
static int shown_fps = 0;                          /* the frame rate shown in the toolbar (updated while the program is active) */
static const char *tb_stats(void) { return TextFormat("%d el  %d vis  %d%%  %d fps", nE, vis_count, (int)(cam.zoom*100 + 0.5f), shown_fps); }
static float upd_bw(bool shortl) { return text_w(shortl ? UPD_LABEL_SHORT : UPD_LABEL, 18) + 24; }
/* What the toolbar shows when the window gets narrower, in this order (the least important goes first):
 *   1. everything: statistics, version, "Check for update"   2. the button gets smaller ("Update")   3. the version goes   4. the statistics go.
 * The statistics width is rounded up to 20 px so that a changing number does not make the layout flicker. */
static void tb_layout(int W, bool *shortl, bool *ver, bool *stats)
{
    float sx = 356 + 20.0f*ceilf(text_w(tb_stats(), 16)/20.0f);               /* where the statistics text ends */
    float vw = 12 + text_w(TextFormat("umlec v%s", UMLEC_VERSION), 16);
    float bl = (float)W - 8 - upd_bw(false), bs = (float)W - 8 - upd_bw(true);   /* the left edge of the long / the short button */
    *shortl = false; *ver = true; *stats = true;
    if (bl - vw >= sx + 16) return;
    *shortl = true;
    if (bs - vw >= sx + 16) return;
    *ver = false;
    if (bs >= sx + 12) return;
    *stats = false;
}
static Rectangle upd_rect(int W)
{
    bool s, v, t;
    float bw;
    tb_layout(W, &s, &v, &t);
    bw = upd_bw(s);
    return (Rectangle){ (float)W - 8 - bw, 7, bw, 30 };
}
static void upd_button(int W, bool live)
{
    bool shortl, ver, stats;
    Rectangle b = upd_rect(W);
    const char *label;
    tb_layout(W, &shortl, &ver, &stats);
    label = shortl ? UPD_LABEL_SHORT : UPD_LABEL;
    Color c = upd_state == UPD_CURRENT ? UPD_GREEN : upd_state == UPD_AVAILABLE ? UPD_RED : UPD_GRAY;
    bool hover = CheckCollisionPointRec(GetMousePosition(), b);
    if (hover && live) { c.r = (unsigned char)fminf(255, c.r + 25); c.g = (unsigned char)fminf(255, c.g + 25); c.b = (unsigned char)fminf(255, c.b + 25); }
    DrawRectangleRec(b, c);
    DrawRectangleLinesEx(b, 1, (Color){ 90, 90, 90, 255 });
    text_draw(label, (Vector2){ b.x + (b.width - text_w(label, 18))/2, b.y + 5 }, 18, BLACK);
    if (ver) {
        const char *v = TextFormat("umlec v%s", UMLEC_VERSION);
        text_draw(v, (Vector2){ b.x - 12 - text_w(v, 16), 14 }, 16, DARKGRAY);
    }
    if (hover && live && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) upd_click();
}

/* ------------------------------------------------------- right-click menu */

/* UMLet keeps the layer of an element in a `layer=N` line of its text; the right-click menu raises / lowers it.
 * An existing line is replaced in place (a repeated one is dropped), otherwise a new line is appended. */
static void elem_set_layer(Elem *e, int layer)
{
    char line[40]; int ll = snprintf(line, sizeof line, "layer=%d", layer);
    char *out = xrealloc(NULL, (size_t)e->tlen + (size_t)ll + 4);
    int n = 0, p = 0; bool done = false;
    while (p < e->tlen) {
        int q = p; bool last;
        while (q < e->tlen && e->text[q] != '\n') q++;
        last = q >= e->tlen;
        if (q - p >= 6 && !strncmp(e->text + p, "layer=", 6)) {
            if (!done) { memcpy(out + n, line, (size_t)ll); n += ll; done = true; if (!last) out[n++] = '\n'; }
            /* else: a second layer line is dropped */
        } else {
            memcpy(out + n, e->text + p, (size_t)(q - p)); n += q - p;
            if (!last) out[n++] = '\n';
        }
        p = q + 1;
    }
    if (!done) {
        if (n > 0 && out[n - 1] != '\n') out[n++] = '\n';
        memcpy(out + n, line, (size_t)ll); n += ll;
    }
    text_set(e, out, n);
    free(out);
}
static bool ctx_fresh = false;             /* the menu was opened by a mouse PRESS in this very frame: that press must not close it again */
static int ctx_kind = 0, ctx_tab = 0;      /* 0: the layer menu of the selected elements; 1: the menu of tab `ctx_tab` (copy its name / path) */
static Vector2 ctx_pos;
static bool pan_right = false;          /* the current pan started with the right button: a click without movement opens the menu */
static Vector2 pan_press;
static float pan_moved = 0;
static void ctx_try_open(Vector2 screen)
{
    int hit = hit_test(to_world(screen));
    if (hit < 0) return;
    if (!E[hit].sel) { sel_clear(); E[hit].sel = true; }
    ctx_open = true; ctx_kind = 0; ctx_pos = screen; dirty = true;
    TRACE("menu.open", "kind=layer element=%s selected=%d", E[hit].id, sel_count());
}
/* Raise (+1) or lower (-1) the layer of every selected element. */
static void layer_shift(int delta)
{
    int i, n = 0;
    for (i = 0; i < nE; i++) if (E[i].sel) {
        parse_style(&E[i]);
        TRACE("layer.change", "element=%s from=%d to=%d", E[i].id, E[i].layer, E[i].layer + delta);
        elem_set_layer(&E[i], E[i].layer + delta); n++;
    }
    if (n) { touch(); dirty = true; title_dirty = true; }
}
#define CTX_ROW 30
static Rectangle ctx_rect(int W, int H)
{
    float mw = 190, mh = 3.0f*CTX_ROW + 8;
    Rectangle mr = { ctx_pos.x, ctx_pos.y, mw, mh };
    if (mr.x + mw > (float)W) mr.x = (float)W - mw - 2;
    if (mr.y + mh > (float)H) mr.y = (float)H - mh - 2;
    return mr;
}
static void ctx_draw(int W, int H)
{
    enum { ROW = CTX_ROW };
    float mw = 190;
    Rectangle mr = ctx_rect(W, H);
    Vector2 m = GetMousePosition();
    int i, pick = -1, cnt = sel_count(), shown = -1;
    for (i = 0; i < nE; i++) if (E[i].sel) { parse_style(&E[i]); shown = E[i].layer; break; }
    DrawRectangleRec(mr, (Color){ 250, 250, 250, 255 });
    DrawRectangleLinesEx(mr, 1, (Color){ 110, 110, 110, 255 });
    {   const char *tp = ctx_kind == 1 && ctx_tab < ntabs ? tab_path(ctx_tab) : "";
        if (ctx_kind == 1) {                                          /* tab menu: the header is the tab's file name */
            char nm[64]; snprintf(nm, sizeof nm, "%s", tp[0] ? GetFileName(tp) : "untitled");
            text_draw(nm, (Vector2){ mr.x + 10, mr.y + 9 }, 17, GRAY);
        } else text_draw(cnt == 1 ? TextFormat("Layer: %d", shown) : TextFormat("%d elements", cnt), (Vector2){ mr.x + 10, mr.y + 9 }, 17, GRAY);
    }
    DrawLine((int)mr.x + 4, (int)(mr.y + 4 + ROW), (int)(mr.x + mw - 4), (int)(mr.y + 4 + ROW), (Color){ 220, 220, 220, 255 });
    for (i = 0; i < 2; i++) {
        Rectangle row = { mr.x + 4, mr.y + 4 + (float)(i + 1)*ROW, mw - 8, ROW };
        bool hover = CheckCollisionPointRec(m, row);
        bool usable = ctx_kind == 0 || (ctx_tab < ntabs && tab_path(ctx_tab)[0]);          /* an unsaved diagram has no name or path to copy */
        if (hover && usable) DrawRectangleRec(row, (Color){ 200, 220, 255, 255 });
        text_draw(ctx_kind == 1 ? (i == 0 ? "Copy name" : "Copy path") : (i == 0 ? "Layer +1" : "Layer -1"), (Vector2){ row.x + 10, row.y + 5 }, 18, usable ? BLACK : (Color){ 160, 160, 160, 255 });
        if (hover && usable && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) pick = i;
    }
    if (pick >= 0) TRACE("menu.choose", "menu=%s item=%s", ctx_kind == 1 ? "tab" : "layer", ctx_kind == 1 ? (pick == 0 ? "\"Copy name\"" : "\"Copy path\"") : (pick == 0 ? "\"Layer +1\"" : "\"Layer -1\""));
    if (pick >= 0 && ctx_kind == 1) {
        const char *tp = tab_path(ctx_tab);
        ctx_open = false;
        if (pick == 0) SetClipboardText(GetFileName(tp));
        else { char ab[1024]; path_resolve(ab, sizeof ab, GetWorkingDirectory(), tp); SetClipboardText(ab); }
        set_status(pick == 0 ? "tab name copied" : "tab path copied");
        return;
    }
    if (pick >= 0) { ctx_open = false; layer_shift(pick == 0 ? 1 : -1); return; }
    if (ctx_fresh) ctx_fresh = false;
    else if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT) || IsMouseButtonPressed(MOUSE_BUTTON_MIDDLE)) {
        if (!CheckCollisionPointRec(m, mr)) ctx_open = false;          /* a click elsewhere only closes the menu */
        else if (!CheckCollisionPointRec(m, (Rectangle){ mr.x + 4, mr.y + 4 + ROW, mw - 8, 2.0f*ROW })) ctx_open = false;
    }
}

/* -------------------------------------------------------------- scroll bars */

#define SB_W 14                    /* scroll bar thickness (px) */
#define SB_MIN_THUMB 24.0f
typedef struct { float r0, rlen, v0, vlen; } SbAxis;   /* scroll range start/length and visible start/length, world units */
static int sb_drag = 0;                                 /* 0 none, 1 horizontal thumb, 2 vertical thumb being dragged */
static float sb_grab = 0, sb_r0 = 0, sb_den = 0;        /* grab offset in the thumb; range frozen at the start of the drag */

/* The scrollable range is the extent of the whole diagram plus some slack, joined with what is visible now (so panning
 * past the diagram never leaves the bar without a thumb). */
static void sb_axes(int W, int H, SbAxis *hx, SbAxis *vy)
{
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f, slack = 100.0f;
    float vw = ((float)(W - PANEL_W) - SB_W)/cam.zoom, vh = ((float)(H - TB_H) - SB_W)/cam.zoom;
    float vx = cam.x, vy_ = cam.y + (float)TB_H/cam.zoom;
    int i;
    for (i = 0; i < nE; i++) {
        Rectangle b = elem_extent(&E[i]);
        if (b.x < x0) x0 = b.x;
        if (b.y < y0) y0 = b.y;
        if (b.x + b.width > x1) x1 = b.x + b.width;
        if (b.y + b.height > y1) y1 = b.y + b.height;
    }
    if (!nE) { x0 = x1 = vx; y0 = y1 = vy_; }
    x0 -= slack; y0 -= slack; x1 += slack; y1 += slack;
    if (vx < x0) x0 = vx;
    if (vx + vw > x1) x1 = vx + vw;
    if (vy_ < y0) y0 = vy_;
    if (vy_ + vh > y1) y1 = vy_ + vh;
    hx->r0 = x0; hx->rlen = x1 - x0; hx->v0 = vx; hx->vlen = vw;
    vy->r0 = y0; vy->rlen = y1 - y0; vy->v0 = vy_; vy->vlen = vh;
}
/* Thumb start (px from the start of the track) and length for a track `tl` px long. */
static void sb_thumb(const SbAxis *a, float tl, float *ts, float *tlen)
{
    float len = fmaxf(SB_MIN_THUMB, tl*a->vlen/fmaxf(a->rlen, 1.0f)), den = a->rlen - a->vlen;
    if (len > tl) len = tl;
    *tlen = len;
    *ts = den > 0.001f ? clampf((a->v0 - a->r0)/den, 0, 1)*(tl - len) : 0;
}
static Rectangle sb_track(int W, int H, int vertical)
{
    if (vertical) return (Rectangle){ (float)(W - PANEL_W - SB_W), (float)TB_H, SB_W, (float)(H - TB_H - SB_W) };
    return (Rectangle){ 0, (float)(H - SB_W), (float)(W - PANEL_W - SB_W), SB_W };
}
static Rectangle sb_thumb_rect(int W, int H, const SbAxis *a, int vertical)
{
    Rectangle t = sb_track(W, H, vertical);
    float ts, tlen, tl = vertical ? t.height : t.width;
    sb_thumb(a, tl, &ts, &tlen);
    if (vertical) return (Rectangle){ t.x, t.y + ts, t.width, tlen };
    return (Rectangle){ t.x + ts, t.y, tlen, t.height };
}
/* Dragging the thumb, or clicking the track beside it (one page). Only when the mouse is not busy with something else. */
static void sb_input(int W, int H, bool idle)
{
    SbAxis ax[2];
    Vector2 m = GetMousePosition();
    int k;
    sb_axes(W, H, &ax[0], &ax[1]);
    if (sb_drag) {
        if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) { sb_drag = 0; return; }
        {
            int v = sb_drag == 2;
            Rectangle t = sb_track(W, H, v), th = sb_thumb_rect(W, H, &ax[v], v);
            float tl = v ? t.height : t.width, tlen = v ? th.height : th.width, movable = tl - tlen;
            float pos = (v ? m.y - t.y : m.x - t.x) - sb_grab;
            float f = movable > 0.5f ? clampf(pos/movable, 0, 1) : 0, nv = sb_r0 + f*sb_den;
            if (v) cam.y = nv - (float)TB_H/cam.zoom; else cam.x = nv;
            autofit = false; dirty = true;
        }
        return;
    }
    if (!idle || !IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) return;
    for (k = 0; k < 2; k++) {
        Rectangle t = sb_track(W, H, k), th = sb_thumb_rect(W, H, &ax[k], k);
        if (!CheckCollisionPointRec(m, t)) continue;
        if (CheckCollisionPointRec(m, th)) {
            sb_drag = k + 1; sb_grab = k ? m.y - th.y : m.x - th.x; sb_r0 = ax[k].r0; sb_den = ax[k].rlen - ax[k].vlen;
        } else {                                                    /* the track: a page towards the click */
            bool before = k ? m.y < th.y : m.x < th.x;
            float d = (before ? -0.9f : 0.9f)*ax[k].vlen;
            if (k) cam.y += d; else cam.x += d;
            autofit = false; dirty = true;
        }
        return;
    }
}
static void sb_draw(int W, int H)
{
    SbAxis ax[2];
    Vector2 m = GetMousePosition();
    bool live = dlg.mode == DLG_NONE && mbox.kind == MSG_NONE && !file_menu_open && !help_menu_open && !help_open;
    int k;
    sb_axes(W, H, &ax[0], &ax[1]);
    DrawRectangle(W - PANEL_W - SB_W, H - SB_W, SB_W, SB_W, (Color){ 226, 226, 226, 255 });
    for (k = 0; k < 2; k++) {
        Rectangle t = sb_track(W, H, k), th = sb_thumb_rect(W, H, &ax[k], k);
        bool full = ax[k].rlen - ax[k].vlen < 0.001f, hov = live && !full && CheckCollisionPointRec(m, th);
        Color c = sb_drag == k + 1 ? (Color){ 110, 110, 110, 255 } : (hov ? (Color){ 140, 140, 140, 255 } : (Color){ 170, 170, 170, 255 });
        DrawRectangleRec(t, (Color){ 238, 238, 238, 255 });
        if (k) DrawLine((int)t.x, (int)t.y, (int)t.x, (int)(t.y + t.height), (Color){ 205, 205, 205, 255 });
        else DrawLine(0, (int)t.y, (int)(t.x + t.width), (int)t.y, (Color){ 205, 205, 205, 255 });
        if (!full) DrawRectangleRec((Rectangle){ th.x + 2, th.y + 2, th.width - 4, th.height - 4 }, c);
    }
}

/* ------------------------------------------------------------------- tab bar */

typedef struct { Rectangle r, x; } TabBox;
#define TAB_FS 15
/* Where the tabs are: as wide as their names need (60..220 px), squeezed evenly when they do not all fit. Returns the "+" button in *plus. */
static void tab_layout(int W, TabBox *tb, Rectangle *plus)
{
    float want[MAX_TABS], total = 0, avail = (float)W - 44, x = 4, k = 1;
    int i;
    for (i = 0; i < ntabs; i++) {
        char l[300];
        tab_label(i, l, sizeof l);
        want[i] = fminf(220.0f, fmaxf(90.0f, text_w(l, TAB_FS) + 40.0f));
        total += want[i] + 2;
    }
    if (total > avail) k = avail/total;
    for (i = 0; i < ntabs; i++) {
        float w = fmaxf(60.0f, want[i]*k);
        tb[i].r = (Rectangle){ x, (float)TOOL_H + 3, w, (float)TAB_H - 3 };
        tb[i].x = (Rectangle){ x + w - 22, (float)TOOL_H + 3 + ((float)TAB_H - 3 - 16)/2, 16, 16 };
        x += w + 2;
    }
    *plus = (Rectangle){ x + 2, (float)TOOL_H + 4, 26, (float)TAB_H - 5 };
}
/* Mouse on the tab bar: click = show that diagram, x or middle click = close it, + = new diagram. */
static void tabs_input(int W)
{
    TabBox tb[MAX_TABS]; Rectangle plus;
    Vector2 m = GetMousePosition();
    bool lp = IsMouseButtonPressed(MOUSE_BUTTON_LEFT), mp = IsMouseButtonPressed(MOUSE_BUTTON_MIDDLE), rp = IsMouseButtonPressed(MOUSE_BUTTON_RIGHT);
    int i;
    if ((!lp && !mp && !rp) || m.y < TOOL_H || m.y >= TB_H) return;
    tab_layout(W, tb, &plus);
    if (rp) {                                                     /* right click on a tab: its menu (copy name / path) */
        for (i = 0; i < ntabs; i++) if (CheckCollisionPointRec(m, tb[i].r)) { ctx_open = true; ctx_fresh = true; ctx_kind = 1; ctx_tab = i; ctx_pos = m; dirty = true; TRACE("menu.open", "kind=tab tab=%d", i); return; }
        return;
    }
    for (i = 0; i < ntabs; i++) {
        if (!CheckCollisionPointRec(m, tb[i].r)) continue;
        if (mp || CheckCollisionPointRec(m, tb[i].x)) { tab_switch(i); request_action(AFTER_CLOSE_TAB, NULL); }
        else tab_switch(i);
        return;
    }
    if (lp && CheckCollisionPointRec(m, plus)) request_action(AFTER_NEW, NULL);
}
static void tabs_draw(int W)
{
    TabBox tb[MAX_TABS]; Rectangle plus;
    Vector2 m = GetMousePosition();
    bool live = dlg.mode == DLG_NONE && mbox.kind == MSG_NONE && !file_menu_open && !help_menu_open && !help_open;
    int i;
    DrawRectangle(0, TOOL_H, W, TAB_H, (Color){ 222, 222, 222, 255 });
    tab_layout(W, tb, &plus);
    for (i = 0; i < ntabs; i++) {
        bool act = i == cur_tab, hov = live && CheckCollisionPointRec(m, tb[i].r), xh = hov && CheckCollisionPointRec(m, tb[i].x);
        char l[300]; int n; float room = tb[i].r.width - 34;
        Color bg = act ? (Color){ 250, 250, 250, 255 } : (hov ? (Color){ 236, 236, 236, 255 } : (Color){ 205, 205, 205, 255 });
        DrawRectangleRec(tb[i].r, bg);
        DrawRectangleLinesEx(tb[i].r, 1, (Color){ 170, 170, 170, 255 });
        if (act) { DrawRectangle((int)tb[i].r.x + 1, (int)tb[i].r.y, (int)tb[i].r.width - 2, 2, SELC); DrawRectangle((int)tb[i].r.x + 1, TB_H - 1, (int)tb[i].r.width - 2, 2, bg); }
        tab_label(i, l, sizeof l);
        n = (int)strlen(l);
        while (n > 1 && text_w(l, TAB_FS) > room) {                       /* too long: shorten the name, keep the " *" */
            char *star = tab_is_modified(i) ? l + strlen(l) - 2 : NULL;
            int cut = star ? (int)(star - l) : n;
            if (cut <= 1) break;
            cut--; while (cut > 1 && ((unsigned char)l[cut] & 0xC0) == 0x80) cut--;
            if (star) memmove(l + cut, star, 3); else l[cut] = '\0';
            n = (int)strlen(l);
        }
        text_draw(l, (Vector2){ tb[i].r.x + 10, tb[i].r.y + 5 }, TAB_FS, act ? BLACK : (Color){ 70, 70, 70, 255 });
        if (xh) DrawRectangleRec(tb[i].x, (Color){ 215, 150, 150, 255 });
        {   float cx = tb[i].x.x + 8, cy = tb[i].x.y + 8; Color xc = xh ? WHITE : (Color){ 110, 110, 110, 255 };
            DrawLineEx((Vector2){ cx - 3.5f, cy - 3.5f }, (Vector2){ cx + 3.5f, cy + 3.5f }, 1.5f, xc);
            DrawLineEx((Vector2){ cx - 3.5f, cy + 3.5f }, (Vector2){ cx + 3.5f, cy - 3.5f }, 1.5f, xc); }
    }
    {   bool ph = live && CheckCollisionPointRec(m, plus);
        if (ph) DrawRectangleRec(plus, (Color){ 236, 236, 236, 255 });
        DrawLineEx((Vector2){ plus.x + 7, plus.y + plus.height/2 }, (Vector2){ plus.x + plus.width - 7, plus.y + plus.height/2 }, 1.5f, (Color){ 90, 90, 90, 255 });
        DrawLineEx((Vector2){ plus.x + plus.width/2, plus.y + 6 }, (Vector2){ plus.x + plus.width/2, plus.y + plus.height - 6 }, 1.5f, (Color){ 90, 90, 90, 255 });
    }
    DrawLine(0, TB_H, W, TB_H, (Color){ 170, 170, 170, 255 });
}

/* --clip-test: opens a tiny window for a moment and checks the OS clipboard round trip (no input is injected) */
static int clip_window_test(void)
{
    const char *probe = "umlec clipboard test <diagram><element>\n";
    const char *got;
    bool ok;
    int i;
    InitWindow(240, 120, "umlec clipboard test");
    SetClipboardText(probe);
    for (i = 0; i < 30; i++) { BeginDrawing(); ClearBackground(WHITE); EndDrawing(); }
    got = GetClipboardText();
    ok = got && !strcmp(got, probe);
    printf("OS clipboard round trip: %s\n", ok ? "OK" : "FAILED");
    if (!ok) printf("  got: %s\n", got ? got : "(null)");
    CloseWindow();
    return ok ? 0 : 1;
}

/* --keymap: shows which physical key (raylib KEY_ code) each shortcut letter is bound to on THIS keyboard layout.
 * Opens a tiny window for a moment; no input needed. */
static int keymap_test(void)
{
    const char *letters = "zyxcvsdaef";
    int i;
    InitWindow(240, 120, "umlec keymap");
    BeginDrawing(); ClearBackground(WHITE); EndDrawing();
    printf("shortcut letter -> physical key (US-position name) the app listens to\n");
    for (i = 0; letters[i]; i++) {
        int k = key_for(letters[i]);
        printf("  Ctrl+%c  ->  KEY_%c  (the key at the US '%c' position)%s\n", letters[i] - 32, 'A' + (k - KEY_A), 'a' + (k - KEY_A),
               k == KEY_A + (letters[i] - 'a') ? "" : "   <-- differs from US layout");
    }
    CloseWindow();
    return 0;
}

#if defined(__linux__)
/* --keychar: runs the X11 key->character translation (the code the text editor depends on) on synthetic key
 * states against the real keymap; no key events are injected or read.  Shows what AltGr / Shift produce. */
extern unsigned amalgam_keychar_test(int keycode, unsigned state);
static void print_cp(unsigned cp)
{
    int n = 0; const char *u;
    if (cp == 0) { printf("(none)"); return; }
    u = CodepointToUTF8((int)cp, &n);
    printf("%.*s (U+%04X)", n, u, cp);
}
static int keychar_test(void)
{
    int kc, found = 0, i, col = 0;
    unsigned states[] = { 0x0, 0x1, 0x80, 0x81, 0x4 };
    const char *names[] = { "plain", "Shift", "AltGr", "AltGr+Shift", "Ctrl" };
    InitWindow(240, 120, "umlec keychar");
    BeginDrawing(); ClearBackground(WHITE); EndDrawing();
    for (kc = 8; kc < 256 && !found; kc++) if (amalgam_keychar_test(kc, 0) == 0xE4) found = kc;
    if (!found) printf("no key producing a-umlaut on this layout; showing key 48 instead\n");
    if (!found) found = 48;
    printf("key at keycode %d:\n", found);
    for (i = 0; i < 5; i++) { printf("  %-12s -> ", names[i]); print_cp(amalgam_keychar_test(found, states[i])); printf("\n"); }
    printf("all characters reachable with AltGr on this layout:\n  ");
    for (kc = 8; kc < 256; kc++) {
        unsigned cp = amalgam_keychar_test(kc, 0x80);
        unsigned plain = amalgam_keychar_test(kc, 0);
        if (cp && cp != plain) { print_cp(cp); printf("  "); if (++col % 6 == 0) printf("\n  "); }
    }
    printf("\n");
    {   /* dead keys on this layout, then the full sequence "dead key + letter" through the real translation */
        extern unsigned amalgam_keysym_test(int keycode, unsigned state);
        extern void amalgam_dead_reset_test(void);
        extern int amalgam_keychars_test(int keycode, unsigned state, unsigned *a, unsigned *b);
        unsigned sts[] = { 0x0, 0x1, 0x80, 0x81 };
        const char *stn[] = { "plain", "Shift", "AltGr", "AltGr+Shift" };
        int ak = 0, ek = 0, s, seen = 0;
        for (kc = 8; kc < 256; kc++) {
            if (amalgam_keychar_test(kc, 0) == 'a' && !ak) ak = kc;
            if (amalgam_keychar_test(kc, 0) == 'e' && !ek) ek = kc;
        }
        printf("dead keys on this layout (key + modifier -> what 'dead key, then a' and 'dead key, then e' type):\n");
        for (kc = 8; kc < 256; kc++)
            for (s = 0; s < 4; s++) {
                unsigned sym = amalgam_keysym_test(kc, sts[s]), a, b;
                int n;
                if (sym < 0xfe50 || sym > 0xfe5c) continue;
                seen++;
                printf("  keycode %3d %-11s = dead keysym 0x%x:", kc, stn[s], sym);
                amalgam_dead_reset_test(); n = amalgam_keychars_test(kc, sts[s], &a, &b);
                printf(" press -> %d chars;", n);
                n = amalgam_keychars_test(ak, 0, &a, &b); printf("  then 'a' -> "); print_cp(a); if (n > 1) { printf(" + "); print_cp(b); }
                amalgam_dead_reset_test(); amalgam_keychars_test(kc, sts[s], &a, &b);
                n = amalgam_keychars_test(ek, 0, &a, &b); printf(";  then 'e' -> "); print_cp(a); if (n > 1) { printf(" + "); print_cp(b); }
                amalgam_dead_reset_test(); amalgam_keychars_test(kc, sts[s], &a, &b);
                n = amalgam_keychars_test(kc, sts[s], &a, &b); printf(";  twice -> "); print_cp(n ? a : 0);
                amalgam_dead_reset_test();
                printf("\n");
            }
        if (!seen) printf("  (none found)\n");
    }
    CloseWindow();
    return 0;
}
#endif

/* --cursor-test: sets every cursor the app uses on a real window (smoke test: none may fail or crash). The cursor
 * itself cannot be captured by a screenshot, so what it LOOKS like has to be checked by eye. */
static int cursor_test(void)
{
    static const struct { int id; const char *name; } cur[] = {
        { CUR_DEFAULT, "default" }, { CUR_EW, "left-right" }, { CUR_NS, "up-down" },
        { CUR_NW, "top-left corner" }, { CUR_NE, "top-right corner" }, { CUR_SE, "bottom-right corner" }, { CUR_SW, "bottom-left corner" } };
    int i, f;
    InitWindow(240, 120, "umlec cursor test");
    for (i = 0; i < (int)(sizeof cur/sizeof cur[0]); i++) {
        set_cursor(cur[i].id);
        for (f = 0; f < 3; f++) { BeginDrawing(); ClearBackground(WHITE); EndDrawing(); }
        printf("  set cursor %-20s ok\n", cur[i].name);
    }
    CloseWindow();
    return 0;
}

/* ------------------------------------------------------- undo benchmark */

static int undobench(const char *path)
{
    clock_t t0;
    int i;
#define MS() ((double)(clock() - t0)*1000.0/(double)CLOCKS_PER_SEC)
    if (!load_uxf(path)) { fprintf(stderr, "cannot open %s\n", path); return 1; }
    t0 = clock(); undo_reset();
    printf("%d elements; initial snapshot: %.1f ms, history %.1f MB\n", nE, MS(), (double)undo_bytes/1048576.0);
    E[nE/2].x += 10; touch();
    t0 = clock(); undo_commit(UC_ACTION, 1);
    printf("commit after moving 1 element:    %.1f ms, history %.1f MB\n", MS(), (double)undo_bytes/1048576.0);
    sel_clear(); E[0].sel = true; delete_selected();
    t0 = clock(); undo_commit(UC_ACTION, 2);
    printf("commit after deleting element 0:  %.1f ms, history %.1f MB (elements after the gap stay shared)\n", MS(), (double)undo_bytes/1048576.0);
    t0 = clock(); do_undo(3);
    printf("undo of that delete:              %.1f ms\n", MS());
    for (i = 0; i < nE; i++) E[i].x += 10;
    touch();
    t0 = clock(); undo_commit(UC_ACTION, 4);
    printf("commit after moving ALL elements: %.1f ms, history %.1f MB\n", MS(), (double)undo_bytes/1048576.0);
    t0 = clock(); do_undo(5);
    printf("undo of moving all:               %.1f ms\n", MS());
    t0 = clock(); do_redo(6);
    printf("redo of moving all:               %.1f ms\n", MS());
#undef MS
    return 0;
}

/* ------------------------------------------------------------------ main */

/* Blocks until a window/input event arrives or the timeout passes (amalgam patch in the RGFW backend). */
extern void amalgam_WaitForEvents(double seconds);
extern bool amalgam_HasUnreadInput(void);
extern unsigned amalgam_HeldModifiers(void);
extern void amalgam_TakeKeyboard(void);
extern bool amalgam_KeyboardStranded(void);
extern void amalgam_ShowError(const char *text);
#define STRANDED_WAIT 0.2                  /* seconds the contradiction must last: a normal change of windows passes through it */

#define IDLE_AFTER 0.25     /* seconds without activity before the app stops redrawing and waits for events */

enum { DM_NONE, DM_PAN, DM_MOVE, DM_RESIZE, DM_PT, DM_RUBBER, DM_JOINT };   /* DM_JOINT: pressed on an arrow's line; becomes a joint only if dragged */

/* Called once per frame while tracing: reports what CHANGED (selection, dragging, view, menus closing, ...), so those need no
 * TRACE() at every place that can change them. */
static void trace_watch(int drag, int W, int H)
{
    static const char *DRAG[] = { "none", "pan", "move", "resize", "point", "rubber", "joint" };
    static struct { int w, h, tab, n, sel, drag, ctx, fmenu, hmenu, dlg, edf, ea, eb, mod; unsigned first; float x, y, z; } was;
    static bool init = false;
    int i, n = 0, a = -1, b = -1; unsigned first = 0;
    const Elem *fe = NULL;
    for (i = 0; i < nE; i++) if (E[i].sel) { if (!fe) { fe = &E[i]; first = E[i].uid; } n++; }
    {   Elem *t = ed_target(); if (ed_focus && t && !ed_sel(t, &a, &b)) a = b = -1; }
    if (!init) { memset(&was, 0, sizeof was); was.tab = cur_tab; was.n = nE; was.x = cam.x; was.y = cam.y; was.z = cam.zoom; was.ea = was.eb = -1; init = true; }
    if (W != was.w || H != was.h) TRACE("window.size", "w=%d h=%d", W, H);
    if (drag != was.drag) {
        if (was.drag) TRACE("drag.end", "kind=%s", DRAG[was.drag]);
        if (drag) TRACE("drag.start", "kind=%s", DRAG[drag]);
    }
    if (cur_tab == was.tab && nE != was.n) TRACE("elements", "count=%d was=%d", nE, was.n);
    if (n != was.sel || first != was.first) {
        if (fe) TRACE("select", "count=%d first=%s text=%s", n, fe->id, tq(fe->text));
        else TRACE("select", "count=0");
    }
    if ((int)modified != was.mod) TRACE("doc.modified", "value=%d", (int)modified);
    if ((int)ed_focus != was.edf) TRACE("editor.focus", "value=%d", (int)ed_focus);
    if (a != was.ea || b != was.eb) { if (a >= 0) TRACE("editor.select", "from=%d to=%d", a, b); else TRACE("editor.select", "none"); }
    if (was.ctx && !ctx_open) TRACE("menu.close", "kind=%s", was.ctx == 2 ? "tab" : "layer");
    if (was.fmenu && !file_menu_open) TRACE("menu.close", "kind=file");
    if (was.hmenu && !help_menu_open) TRACE("menu.close", "kind=help");
    if (was.dlg && dlg.mode == DLG_NONE) TRACE("dialog.close", "mode=%s", was.dlg == DLG_SAVE ? "save" : "open");
    if (!drag && (cam.x != was.x || cam.y != was.y || cam.zoom != was.z)) { TRACE("view", "x=%.1f y=%.1f zoom=%.3f", cam.x, cam.y, cam.zoom); was.x = cam.x; was.y = cam.y; was.z = cam.zoom; }
    was.w = W; was.h = H; was.tab = cur_tab; was.n = nE; was.sel = n; was.first = first; was.drag = drag; was.mod = modified;
    was.edf = ed_focus; was.ea = a; was.eb = b; was.ctx = ctx_open ? (ctx_kind == 1 ? 2 : 1) : 0; was.fmenu = file_menu_open; was.hmenu = help_menu_open; was.dlg = dlg.mode;
}

int main(int argc, char **argv)
{
    const char *extra_paths[MAX_TABS]; int n_extra = 0;
    const char *open_path = NULL, *shot = NULL, *save_path = NULL, *exit_save = NULL, *export_cli = NULL;
    double run_seconds = 0;                           /* test: exit after this many seconds (idle logic stays active) */
    int preselect = -1;                               /* test: start with this element selected (for screenshots) */
    bool hook_wizard = false;                                                        /* test: open the update wizard at start (screenshots) */
    const char *hook_dialog = NULL, *hook_msg = NULL, *hook_dialog_dir = NULL;     /* test: open a dialog / prompt at start (screenshots) */
    bool hook_menu = false, hook_modify = false;
    float export_scale = 1.0f;
    int shot_frame = 4;
    int max_frames = 0, frames = 0, a;
    bool bench = false, check_updates = false, no_update_check = false;
    float bench_zoom = 0, view_x = 0, view_y = 0, view_z = 1;
    bool view_set = false;
    int W, H;
    RenderTexture2D rt;
    int drag = DM_NONE, drag_idx = -1, drag_pt = -1, rs_hx = 0, rs_hy = 0;
    int cur_cursor = CUR_DEFAULT;
    int last_pt_idx = -1;                              /* double-click detection on arrow joints */
    double last_pt_t = 0;
    int joint_seg = 0; Pt joint_at = { 0, 0 }; Vector2 joint_press = { 0, 0 };     /* the pending joint (DM_JOINT) */
    Vector2 cursor_m = { -1, -1 };
    Vector2 drag_start = { 0, 0 };
    float acc_x = 0, acc_y = 0, app_x = 0, app_y = 0;
    char title[1200] = "";
    double bench_t0 = 0; int bench_vis = 0;
    double last_click_t = 0; Vector2 last_click_p = { 0, 0 }; int last_click_hit = -1;
    int stat_keys = 0, stat_clicks = 0;               /* input events seen (test diagnostics) */
    bool idle_ok;                                     /* idle mode: stop redrawing when nothing happens */
    double last_activity = 0;
    Vector2 prev_m = { -1, -1 };
    int keys_prev = 0;
    bool woke_early = false;
    double stranded_since = 0, stranded_looked = 0;
    long frames_drawn = 0, idle_waits = 0, idle_early = 0;

    for (a = 1; a < argc; a++) {
        if (!strcmp(argv[a], "--line-width") && a + 1 < argc) { screen_line = clampf((float)atof(argv[++a]), 1.0f, 6.0f); use_screen_lines(); }
        else if (!strcmp(argv[a], "--frames") && a + 1 < argc) max_frames = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--shot") && a + 1 < argc) shot = argv[++a];
        else if (!strcmp(argv[a], "--shot-frame") && a + 1 < argc) shot_frame = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--exit-save") && a + 1 < argc) exit_save = argv[++a];
        else if (!strcmp(argv[a], "--run-seconds") && a + 1 < argc) run_seconds = atof(argv[++a]);
        else if (!strcmp(argv[a], "--select") && a + 1 < argc) preselect = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--dialog") && a + 1 < argc) hook_dialog = argv[++a];
        else if (!strcmp(argv[a], "--dialog-dir") && a + 1 < argc) hook_dialog_dir = argv[++a];
        else if (!strcmp(argv[a], "--msg") && a + 1 < argc) hook_msg = argv[++a];
        else if (!strcmp(argv[a], "--update-wizard")) hook_wizard = true;
        else if (!strcmp(argv[a], "--menu")) hook_menu = true;
        else if (!strcmp(argv[a], "--modify")) hook_modify = true;
        else if (!strcmp(argv[a], "--export") && a + 1 < argc) export_cli = argv[++a];
        else if (!strcmp(argv[a], "--export-scale") && a + 1 < argc) export_scale = (float)atof(argv[++a]);
        else if (!strcmp(argv[a], "--export-rect") && a + 4 < argc) {
            export_rect.x = (float)atof(argv[a + 1]); export_rect.y = (float)atof(argv[a + 2]);
            export_rect.width = (float)atof(argv[a + 3]); export_rect.height = (float)atof(argv[a + 4]);
            export_rect_on = true; a += 4;
        }
        else if (!strcmp(argv[a], "--save") && a + 1 < argc) save_path = argv[++a];
        else if (!strcmp(argv[a], "--palette") && a + 1 < argc) pal_active = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--pscroll") && a + 1 < argc) pal_scroll = (float)atof(argv[++a]);
        else if (!strcmp(argv[a], "--clip-test")) return clip_window_test();
        else if (!strcmp(argv[a], "--keymap")) return keymap_test();
        else if (!strcmp(argv[a], "--cursor-test")) return cursor_test();
#if defined(__linux__)
        else if (!strcmp(argv[a], "--keychar")) return keychar_test();
#endif
        else if (!strcmp(argv[a], "--undobench") && a + 1 < argc) return undobench(argv[++a]);
        else if (!strcmp(argv[a], "--bench")) bench = true;
        else if (!strcmp(argv[a], "--version")) { printf("umlec %s\n", UMLEC_VERSION); return 0; }
        else if (!strcmp(argv[a], "--check-updates")) check_updates = true;
        else if (!strcmp(argv[a], "--no-update-check")) no_update_check = true;
        else if (!strcmp(argv[a], "--zoom") && a + 1 < argc) bench_zoom = (float)atof(argv[++a]);
        else if (!strcmp(argv[a], "--trace") && a + 1 < argc) {
            const char *tp = argv[++a];
            trace_f = strcmp(tp, "-") ? fopen(tp, "w") : stderr;
            if (!trace_f) fprintf(stderr, "cannot write the trace to %s\n", tp);
            else { int k; TRACE("app.start", "args=%d", argc - 1); for (k = 1; k < argc; k++) TRACE("app.arg", "%s", tq(argv[k])); }
        }
        else if (!strcmp(argv[a], "--view") && a + 3 < argc) { view_set = true; view_x = (float)atof(argv[a + 1]); view_y = (float)atof(argv[a + 2]); view_z = (float)atof(argv[a + 3]); a += 3; }   /* test: start with this view */
        else if (open_path) { if (n_extra < MAX_TABS) extra_paths[n_extra++] = argv[a]; }      /* more files: one tab each */
        else open_path = argv[a];
    }

    palettes_init();
    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_RESIZABLE);
    InitWindow(1280, 800, "umlec");
    SetWindowMinSize(UPD_MIN_W, 360);
    if (!IsWindowReady()) {                        /* no OpenGL 3.3 (a virtual machine without a graphics driver, for example) */
        static const char *msg = "umlec cannot open its window: it needs OpenGL 3.3, and this computer or virtual machine does not offer it.\n"
                                 "On Windows in a virtual machine, put Mesa's opengl32.dll and libgallium_wgl.dll next to umlec.exe and set GALLIUM_DRIVER=llvmpipe.";
        fprintf(stderr, "%s\n", msg);
        amalgam_ShowError(msg);                      /* a message box on Windows, where a program without a console prints nothing */
        return 1;
    }
    SetExitKey(KEY_NULL);
    dl_cleanup_old();                              /* a program renamed aside by the last update is deleted now */
    {   /* the button looks by itself at every normal start; not in the picture / benchmark / export modes, not with --no-update-check,
           not when UMLEC_NO_UPDATE_CHECK is set (the tests); --check-updates always looks */
        const char *off = getenv("UMLEC_NO_UPDATE_CHECK");
        if (check_updates || (!no_update_check && !(off && off[0]) && !shot && !bench && !export_cli)) upd_start(false);
    }
    SetTargetFPS(bench ? 0 : 60);
    GuiSetStyle(DEFAULT, TEXT_SIZE, 20);
    GuiSetFont(font_at(20));                       /* raygui widgets use the embedded font too */
    GuiSetStyle(DEFAULT, TEXT_SPACING, 0);
    W = GetScreenWidth(); H = GetScreenHeight();
    rt = LoadRenderTexture(W, H);

    if (open_path) {
        if (!load_uxf(open_path)) { fprintf(stderr, "cannot open %s\n", open_path); return 1; }
        undo_reset();
        if (save_path) { bool ok = save_uxf(save_path); CloseWindow(); return ok ? 0 : 1; }  /* round-trip test */
        fit_all(W, H); autofit = true;
        snprintf(status, sizeof status, "opened %s (%d elements)", open_path, nE);
        status_until = 5;
    } else {
        int r;
        elem_add("UMLClass", 60, 80, 160, 100, "Shape\n--\n-name: String\n--\n+area(): double", -1);
        elem_add("UMLClass", 60, 260, 160, 60, "Circle\n--\n-radius: double", -1);
        elem_add("UMLNote", 300, 100, 140, 60, "Welcome to umlec!\nEdit text at the right.", -1);
        r = elem_add("Relation", 130, 170, 20, 100, "lt=<<-", 6);
        parse_pts(&E[r], "10;90;10;10");
        strcpy(cur_path, "");
        cam.x = 0; cam.y = -(float)TB_H; cam.zoom = 1;
        undo_reset();
    }

    if (open_path && n_extra) {
        int xi;
        win_w = W; win_h = H;
        for (xi = 0; xi < n_extra; xi++) if (!doc_open(extra_paths[xi])) fprintf(stderr, "cannot open %s\n", extra_paths[xi]);
        tab_switch(0);
    }

    if (view_set) { cam.x = view_x; cam.y = view_y; cam.zoom = view_z; autofit = false; dirty = true; }
    if (bench && bench_zoom > 0) autofit = false;   /* keep the requested zoom across window resizes */

    if (export_cli) {                                   /* headless-style export for scripts/tests */
        int pw = 0, ph = 0; float used = 0;
        bool ok = export_png(export_cli, export_scale, &pw, &ph, &used);
        printf("%s %dx%d scale %.3f\n", ok ? "exported" : "export FAILED", pw, ph, used);
        CloseWindow();
        return ok ? 0 : 1;
    }

    if (preselect >= 0 && preselect < nE) E[preselect].sel = true;
    if (hook_modify) touch();
    if (hook_dialog) { dlg_open(!strcmp(hook_dialog, "save") ? DLG_SAVE : DLG_OPEN, AFTER_NONE, NULL); if (hook_dialog_dir) dlg_set_dir(hook_dialog_dir); }
    if (hook_wizard) upd_click();
    if (hook_msg) {
        if (!strcmp(hook_msg, "unsaved")) msg_open(MSG_UNSAVED, "Save changes to\nthis diagram\nbefore continuing?", AFTER_QUIT, NULL, NULL);
        else if (!strcmp(hook_msg, "overwrite")) msg_open(MSG_OVERWRITE, "diagram.uxf already exists.\nReplace it?", AFTER_NONE, NULL, "diagram.uxf");
        else msg_open(MSG_ERROR, "Could not open\nsome/file.uxf\nIt is not a readable UMLet diagram.", AFTER_NONE, NULL, NULL);
    }
    if (hook_menu) file_menu_open = true;
    idle_ok = !(bench || max_frames || shot);          /* scripted runs count frames: keep them free-running */
    if (max_frames || exit_save) signal(SIGTERM, on_stop_signal);
    last_activity = GetTime();

    for (;;) {
        bool close_req = WindowShouldClose();            /* raylib clears this flag at EVERY poll: read it right after one */
        /* ---- idle: nothing happened for a while -> sleep until an event arrives or something must be redrawn ---- */
        woke_early = false;
        ui_now = GetTime();
        upd_poll();
        /* Dozing polls a second time, which discards what the poll at the end of the last frame brought: never doze over
         * unread input, or a click that arrived while that frame was being drawn is lost. */
        if (idle_ok && GetTime() - last_activity > IDLE_AFTER && !amalgam_HasUnreadInput()) {
            double now = GetTime(), to = 1.0;            /* never sleep longer than 1 s (safety repaint) */
            if (ed_focus && ed_target()) {               /* the text cursor blinks: wake at the next on/off switch */
                double ph = fmod(now, 1.0), nx = ph < 0.6 ? 0.6 - ph : 1.0 - ph;
                if (nx < to) to = nx;
            }
            if (status[0] && status_until > now && status_until - now < to) to = status_until - now;   /* message expires */
            if (run_seconds > 0 && run_seconds - now < to) to = run_seconds - now;
            if (stranded_since > 0 && to > 0.05) to = 0.05;                              /* look again soon */
            if (to < 0.001) to = 0.001;
            amalgam_WaitForEvents(to + 0.002);
            PollInputEvents();                           /* ingest whatever woke us, before the frame logic reads input */
            if (WindowShouldClose()) close_req = true;   /* ...and the close button, before EndDrawing()'s poll clears it */
            woke_early = (GetTime() - now) < to - 0.003;
            idle_waits++; if (woke_early) idle_early++;
            ui_now = GetTime();
        }
        {   double now = GetTime();                       /* the keyboard stayed elsewhere although we are the active window? */
            if (now - stranded_looked >= 0.05) {
                stranded_looked = now;
                if (!amalgam_KeyboardStranded()) stranded_since = 0;
                else if (stranded_since <= 0) stranded_since = now;
                else if (now - stranded_since >= STRANDED_WAIT) { TRACE("window.keyboard", "taken back"); amalgam_TakeKeyboard(); stranded_since = 0; }
            }
        }
        if (close_req) { restart_wanted = false; request_action(AFTER_QUIT, NULL); } /* asks about unsaved changes first */
        if (quit_now || stop_requested) break;
        if (run_seconds > 0 && GetTime() >= run_seconds) break;
    {
        Vector2 m = GetMousePosition(), wm;
        bool in_canvas, ctrl, shift, extend, act;
        bool modal = dlg.mode != DLG_NONE || mbox.kind != MSG_NONE || upd_wiz;      /* a dialog, prompt or the update wizard owns the input */
        bool modal_in = modal || file_menu_open || help_menu_open || help_open;      /* ...or a menu or the help table is open */
        int sc;
        win_w = W; win_h = H;

        if (IsWindowResized()) {
            W = GetScreenWidth(); H = GetScreenHeight();
            UnloadRenderTexture(rt); rt = LoadRenderTexture(W, H);
            if (autofit) fit_all(W, H);
            dirty = true;
        }
        if (IsFileDropped()) {
            FilePathList fl = LoadDroppedFiles();
            if (!modal) { unsigned fi; for (fi = 0; fi < fl.count; fi++) request_action(AFTER_OPEN_PATH, fl.paths[fi]); }   /* each file gets its own tab */
            UnloadDroppedFiles(fl);
            dirty = true;
        }

        {   int key;
            while ((key = GetKeyPressed()) != 0) {
                stat_keys++;
                TRACE("input.key", "code=%d name=%s ctrl=%d shift=%d", key, tq(GetKeyName(key)), (int)(IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL)), (int)(IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT)));
            }
        }
        if (trace_f) {
            static const char *BTN[] = { "left", "right", "middle" };
            int mb; Vector2 wv = GetMouseWheelMoveV(), mp = GetMousePosition();
            for (mb = 0; mb < 3; mb++) if (IsMouseButtonPressed(mb)) TRACE("input.press", "button=%s x=%.0f y=%.0f", BTN[mb], mp.x, mp.y);
            if (wv.x != 0 || wv.y != 0) TRACE("input.wheel", "x=%.2f y=%.2f ctrl=%d rightalt=%d at=%.0f,%.0f", wv.x, wv.y,
                                              (int)(IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL)), (int)IsKeyDown(KEY_RIGHT_ALT), mp.x, mp.y);
            {   static int was = -1; int now_f = (int)IsWindowFocused();
                if (now_f != was) TRACE("window.focus", "focused=%d", now_f);
                was = now_f;
            }
        }
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) stat_clicks++;
        if (modal) ctx_open = false;
        /* a right click outside the open menu closes it AND goes on to act (menu on the graphic under the pointer), not a second click */
        if (ctx_open && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT) && !CheckCollisionPointRec(m, ctx_rect(W, H))) ctx_open = false;
        if (!modal && IsKeyPressed(KEY_F1) && drag == DM_NONE && pal_drag < 0) help_show(!help_open);   /* never in the middle of a drag */
        if (!modal_in && !ctx_open) { tabs_input(W); sb_input(W, H, drag == DM_NONE && pal_drag < 0); }
        else sb_drag = 0;
        in_canvas = m.y >= TB_H && m.x < (float)(W - PANEL_W - SB_W) && m.y < (float)(H - SB_W) && !sb_drag && !ctx_open && !help_open;
        /* AltGr is reported as Ctrl+RightAlt on Windows: with RightAlt down it is typing, not a shortcut */
        ctrl = (IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL) || IsKeyDown(KEY_LEFT_SUPER)) && !IsKeyDown(KEY_RIGHT_ALT);
        shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
        {   Vector2 wh = GetMouseWheelMoveV();       /* the mouse is used here: the keyboard may still be at another window */
            if (wh.x != 0 || wh.y != 0 || IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT) ||
                IsMouseButtonPressed(MOUSE_BUTTON_MIDDLE)) {
                unsigned held = amalgam_HeldModifiers();
                if (held & 1u) ctrl = true;
                if (held & 2u) shift = true;
                amalgam_TakeKeyboard();
            }
        }
        extend = shift || ctrl;                      /* Shift or Ctrl (Cmd): add to / toggle in the selection */
        act = woke_early || m.x != prev_m.x || m.y != prev_m.y || GetMouseWheelMove() != 0 ||
              IsMouseButtonDown(MOUSE_BUTTON_LEFT) || IsMouseButtonDown(MOUSE_BUTTON_RIGHT) || IsMouseButtonDown(MOUSE_BUTTON_MIDDLE) ||
              IsMouseButtonReleased(MOUSE_BUTTON_LEFT) || stat_keys != keys_prev || IsWindowResized();
        if (!act) { int k; for (k = 32; k < 349 && !act; k++) if (IsKeyDown(k)) act = true; }     /* a key is held */
        prev_m = m; keys_prev = stat_keys;
        wm = to_world(m);
        sc = sel_count();

        if (!modal_in) {
        /* ---- undo / redo ---- */
        if (ctrl && drag == DM_NONE && pal_drag < 0) {
            bool did = false;
            if (key_rep(key_for('z'))) { if (shift) do_redo(GetTime()); else do_undo(GetTime()); did = true; }
            else if (key_rep(key_for('y'))) { do_redo(GetTime()); did = true; }
            if (did) { title_dirty = true; sc = sel_count(); }
        }

        if (ctrl && IsKeyPressed(key_for('e'))) want_export = shift ? 2.0f : 1.0f;
        if (want_export > 0) { do_export(want_export); want_export = 0; }

        /* ---- clipboard: copy / cut / paste of elements ---- */
        if (ctrl && drag == DM_NONE && pal_drag < 0) {
            if (IsKeyPressed(key_for('c')) && sc && !ed_text_selected()) {          /* with selected text in the editor Ctrl+C copies the text instead */
                clip_copy_ui();
            } else if (IsKeyPressed(key_for('x')) && !ed_text_selected()) {
                if (ed_focus) set_status("leave the text editor (Esc) first: Ctrl+X cuts the selected elements");
                else if (sc) { clip_copy_ui(); delete_selected(); title_dirty = true; }
            } else if (IsKeyPressed(key_for('v'))) {
                /* diagram text is always pasted as elements; plain text goes to the text editor when it has focus */
                if (clip_has_diagram(GetClipboardText()) || (!ed_focus && clip_buf)) { clip_paste_ui(); title_dirty = true; }
            }
            sc = sel_count();
        }

        /* ---- global shortcuts ---- */
        if (ctrl && IsKeyPressed(key_for('s'))) { if (shift) dlg_open(DLG_SAVE, AFTER_NONE, NULL); else save_cmd(ui_now); }
        if (ctrl && IsKeyPressed(key_for('n'))) request_action(AFTER_NEW, NULL);
        if (ctrl && IsKeyPressed(key_for('o'))) request_action(AFTER_OPEN_DIALOG, NULL);
        if (ctrl && IsKeyPressed(key_for('w'))) request_action(AFTER_CLOSE_TAB, NULL);
        if (ctrl && ntabs > 1 && (IsKeyPressed(KEY_TAB) || IsKeyPressed(KEY_PAGE_UP) || IsKeyPressed(KEY_PAGE_DOWN))) {
            bool back = IsKeyPressed(KEY_PAGE_UP) || (IsKeyPressed(KEY_TAB) && shift);
            tab_switch((cur_tab + (back ? ntabs - 1 : 1)) % ntabs); sc = sel_count();
        }
        if (IsKeyPressed(KEY_ESCAPE)) {
            if (ctx_open) ctx_open = false;
            else if (ed_focus) ed_focus = false; else { sel_clear(); dirty = true; }
        }

        /* ---- editor / keyboard ---- */
        if (ed_focus && ed_on_help != (sel_count() == 0)) ed_focus = false;    /* the selection changed under the editor: never type into something else */
        if (ed_focus && ed_target()) {
            editor_input(ed_target());
            title_dirty = true;
        } else {
            if (key_rep(KEY_DELETE) || key_rep(KEY_BACKSPACE)) { if (sc) { delete_selected(); title_dirty = true; } }
            if (ctrl && IsKeyPressed(key_for('d')) && sc) { duplicate_selected(); title_dirty = true; }
            if (ctrl && IsKeyPressed(key_for('a'))) { int i; for (i = 0; i < nE; i++) E[i].sel = true; dirty = true; }
            if (IsKeyPressed(key_for('f')) && !ctrl) { fit_all(W, H); autofit = true; }
            if (sc) {
                float dx = 0, dy = 0;
                if (key_rep(KEY_LEFT)) dx = -GRID;
                if (key_rep(KEY_RIGHT)) dx = GRID;
                if (key_rep(KEY_UP)) dy = -GRID;
                if (key_rep(KEY_DOWN)) dy = GRID;
                if (dx || dy) { glue_build(); move_selected(dx, dy); glue_update(); nglue = 0; touch(); pending_kind = UC_NUDGE; dirty = true; title_dirty = true; }
            }
        }

        /* ---- mouse on canvas ---- */
        if (in_canvas && drag == DM_NONE) {
            Vector2 wv = GetMouseWheelMoveV();
            float wheel = wv.y;
            /* like UMLet: the wheel scrolls the sheet (Shift: sideways), Ctrl+wheel zooms; a horizontal wheel / trackpad scrolls sideways */
            if (wv.x != 0) { cam.x -= wv.x*60.0f/cam.zoom; autofit = false; dirty = true; }
            if (wheel != 0 && !ctrl) {
                if (shift) cam.x -= wheel*60.0f/cam.zoom; else cam.y -= wheel*60.0f/cam.zoom;
                autofit = false; dirty = true;
                wheel = 0;
            }
            if (wheel != 0) {                                           /* Ctrl+wheel: zoom around the pointer */
                Vector2 before = to_world(m);
                autofit = false;
                cam.zoom = clampf(cam.zoom*powf(1.1f, wheel), ZMIN, ZMAX);
                cam.x = before.x - m.x/cam.zoom; cam.y = before.y - m.y/cam.zoom;
                dirty = true;
            }
            if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT) || IsMouseButtonPressed(MOUSE_BUTTON_MIDDLE) ||
                (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && IsKeyDown(KEY_SPACE))) {
                drag = DM_PAN;
                pan_right = IsMouseButtonPressed(MOUSE_BUTTON_RIGHT); pan_press = m; pan_moved = 0;
            } else if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                int hit;
                bool consumed = false;                       /* press already handled by an arrow handle */
                ed_focus = false;
                drag = DM_NONE;
                /* an arrow that is not selected yet reacts like a selected one (as in UMLet): select it first, then its parts work at
                 * once - dragging the line makes a joint, the middle moves the whole arrow, an end moves only that end.  A handle of
                 * the element that is already selected keeps precedence. */
                if (!extend) {
                    bool on_handle = false;
                    if (sc == 1) {
                        const Elem *s = &E[sel_first()];
                        int hx, hy;
                        if (s->kind == K_REL) on_handle = rel_hit(s, m).kind != RH_NONE;
                        else on_handle = handle_hit((Rectangle){ sxf(s->x), syf(s->y), s->w*cam.zoom, s->h*cam.zoom }, m, &hx, &hy);
                    }
                    if (!on_handle) {
                        int h = hit_test(wm);
                        if (h >= 0 && E[h].kind == K_REL && !E[h].sel) { sel_clear(); E[h].sel = true; sc = 1; ed_pos = E[h].tlen; }
                    }
                }
                /* handles of a single selected element */
                if (sc == 1) {
                    Elem *e = &E[sel_first()];
                    if (e->kind == K_REL) {
                        RelHit rh = rel_hit(e, m);
                        bool end_pt = rh.kind == RH_POINT && (rh.idx == 0 || rh.idx == e->npts - 1);
                        if (!extend && (rh.kind == RH_LINE || rh.kind == RH_MID || end_pt) && sel_first() == last_click_hit &&
                            GetTime() - last_click_t < 0.4 && fabsf(m.x - last_click_p.x) < 6 && fabsf(m.y - last_click_p.y) < 6) {
                            duplicate_selected();                           /* double-click on an arrow: a copy, as for every graphic */
                            title_dirty = true; last_click_hit = -1; consumed = true;
                        } else if (rh.kind == RH_POINT) {
                            double now = GetTime();
                            if (rh.idx > 0 && rh.idx < e->npts - 1 && rh.idx == last_pt_idx && now - last_pt_t < 0.4) {
                                rel_remove_point(e, rh.idx);              /* double-click on a joint removes it */
                                touch(); dirty = true; title_dirty = true;
                                last_pt_idx = -1; consumed = true;
                            } else {
                                drag = DM_PT; drag_idx = sel_first(); drag_pt = rh.idx;
                                last_pt_idx = rh.idx; last_pt_t = now;
                            }
                        } else if (rh.kind == RH_MID) {                   /* the square: move the whole arrow */
                            drag = DM_MOVE; acc_x = acc_y = app_x = app_y = 0; glue_build();
                            last_click_t = GetTime(); last_click_p = m; last_click_hit = sel_first();
                        } else if (rh.kind == RH_LINE) {                  /* on the line: DRAGGING makes a joint (like UMLet); a click does not */
                            drag = DM_JOINT; drag_idx = sel_first(); joint_seg = rh.idx; joint_at.x = rh.at.x; joint_at.y = rh.at.y; joint_press = m;
                            last_click_t = GetTime(); last_click_p = m; last_click_hit = sel_first(); last_pt_idx = -1;
                        }
                        if (end_pt && drag == DM_PT) { last_click_t = GetTime(); last_click_p = m; last_click_hit = sel_first(); }
                    } else {
                        Rectangle sr = { sxf(e->x), syf(e->y), e->w*cam.zoom, e->h*cam.zoom };
                        int hx, hy;
                        if (handle_hit(sr, m, &hx, &hy)) { drag = DM_RESIZE; drag_idx = sel_first(); rs_hx = hx; rs_hy = hy; glue_build(); }
                    }
                }
                if (drag == DM_NONE && !consumed) {
                    hit = hit_test(wm);
                    if (hit >= 0 && !extend && hit == last_click_hit && GetTime() - last_click_t < 0.4 &&
                        fabsf(m.x - last_click_p.x) < 6 && fabsf(m.y - last_click_p.y) < 6) {
                        /* double-click on an element: make a copy (of the whole selection if it is part of one) */
                        E[hit].sel = true;
                        duplicate_selected();
                        title_dirty = true;
                        last_click_hit = -1;
                        drag = DM_NONE;
                    } else if (hit >= 0) {
                        last_click_t = GetTime(); last_click_p = m; last_click_hit = hit;
                        if (extend) E[hit].sel = !E[hit].sel;
                        else if (!E[hit].sel) { sel_clear(); E[hit].sel = true; }
                        drag = DM_MOVE; acc_x = acc_y = app_x = app_y = 0;
                        glue_build();
                        if (sel_count() == 1) ed_pos = E[sel_first()].tlen;
                    } else if (extend) {                             /* Ctrl/Shift + drag on empty sheet: selection rectangle (keeps the earlier selection) */
                        drag = DM_RUBBER; drag_start = wm;
                        rb = (Rectangle){ wm.x, wm.y, 0, 0 }; rb_on = true;
                    } else {                                         /* like UMLet: dragging the empty sheet moves the sheet; a click on it deselects */
                        sel_clear();
                        drag = DM_PAN;
                    }
                }
                dirty = true;
            }
        } else if (!in_canvas && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && drag == DM_NONE && ed_target() && m.x >= (float)(W - PANEL_W) && m.y > TB_H) {
            Rectangle ed = ed_rect(W, H);
            if (CheckCollisionPointRec(m, ed)) {
                Elem *ee = ed_target();
                static double last_t = -10; static Vector2 last_p; static int clicks = 0;
                int np = ed_pos_from_mouse(ee, ed, m);
                double now = GetTime();
                clicks = (now - last_t < 0.45 && fabsf(m.x - last_p.x) < 5 && fabsf(m.y - last_p.y) < 5) ? clicks + 1 : 1;
                last_t = now; last_p = m;
                if (!ed_focus) { ed_pos = np; ed_anchor = -1; }                      /* the first click only places the cursor */
                ed_focus = true; ed_on_help = ee == &help;
                if (clicks == 2) { int a, b; ed_word_range(ee, np, &a, &b); if (b > a) ed_select(ee, a, b); else ed_move(ee, np, false); }          /* double click: the word */
                else if (clicks >= 3) { int a = line_start(ee, np), b = line_end(ee, np); ed_select(ee, a, b); clicks = 3; }                         /* triple click: the line */
                else { ed_move(ee, np, shift); ed_drag = true; }                    /* Shift+click extends the selection; dragging selects */
            }
        }
        if (ed_drag) {                                                              /* dragging in the editor selects text */
            if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT) || !ed_focus || !ed_target()) ed_drag = false;
            else {
                Elem *ee = ed_target();
                int np = ed_pos_from_mouse(ee, ed_rect(W, H), m);
                if (np != ed_pos) ed_move(ee, np, true);
            }
        }

        if (drag != DM_NONE) {
            if (drag == DM_PAN) {
                Vector2 d = GetMouseDelta();
                pan_moved += fabsf(d.x) + fabsf(d.y);
                if (pan_moved >= 4.0f || !pan_right) { autofit = false; cam.x -= d.x/cam.zoom; cam.y -= d.y/cam.zoom; dirty = true; }   /* a right click that stays put must not nudge the sheet */
                if (!(IsMouseButtonDown(MOUSE_BUTTON_RIGHT) || IsMouseButtonDown(MOUSE_BUTTON_MIDDLE) || IsMouseButtonDown(MOUSE_BUTTON_LEFT))) {
                    drag = DM_NONE;
                    if (pan_right && pan_moved < 4.0f) ctx_try_open(pan_press);                  /* right click without moving: the context menu */
                    pan_right = false;
                }
            } else if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
                if (drag == DM_RUBBER) {
                    rubber_select(rb, rb_cross);
                    if (sel_count() == 1) ed_pos = E[sel_first()].tlen;
                    rb_on = false;
                }
                drag = DM_NONE; nglue = 0; dirty = true;
            } else if (drag == DM_MOVE) {
                Vector2 d = GetMouseDelta();
                float tx, ty;
                acc_x += d.x/cam.zoom; acc_y += d.y/cam.zoom;
                tx = snap(acc_x); ty = snap(acc_y);
                if (tx != app_x || ty != app_y) {
                    move_selected(tx - app_x, ty - app_y);
                    glue_update();
                    app_x = tx; app_y = ty; touch(); dirty = true; title_dirty = true;
                }
            } else if (drag == DM_RESIZE) {
                Elem *e = &E[drag_idx];
                Rectangle nr = resize_rect((Rectangle){ e->x, e->y, e->w, e->h }, rs_hx, rs_hy, wm);
                if (nr.x != e->x || nr.y != e->y || nr.width != e->w || nr.height != e->h) {
                    e->x = nr.x; e->y = nr.y; e->w = nr.width; e->h = nr.height;
                    glue_update(); touch(); dirty = true; title_dirty = true;
                }
            } else if (drag == DM_JOINT) {
                if (fabsf(m.x - joint_press.x) + fabsf(m.y - joint_press.y) >= 4.0f) {      /* moved: now it is a drag */
                    if (rel_insert_point(&E[drag_idx], joint_seg, joint_at)) {
                        drag = DM_PT; drag_pt = joint_seg + 1;
                        touch(); dirty = true; title_dirty = true;
                    } else drag = DM_NONE;                                   /* the arrow has the maximum number of points */
                    last_click_hit = -1;                                     /* a drag is not the first half of a double-click */
                }
            } else if (drag == DM_PT) {
                Elem *e = &E[drag_idx];
                Pt *abs = xrealloc(NULL, e->npts*sizeof(Pt)); int k;
                for (k = 0; k < e->npts; k++) { abs[k].x = e->x + e->pts[k].x; abs[k].y = e->y + e->pts[k].y; }
                abs[drag_pt].x = snap(wm.x); abs[drag_pt].y = snap(wm.y);
                rel_set_abs(e, abs, e->npts);
                free(abs);
                touch(); dirty = true; title_dirty = true;
            } else if (drag == DM_RUBBER) {
                rb.x = fminf(drag_start.x, wm.x); rb.y = fminf(drag_start.y, wm.y);
                rb.width = fabsf(wm.x - drag_start.x); rb.height = fabsf(wm.y - drag_start.y);
                rb_cross = wm.x < drag_start.x;
                dirty = true;
            }
        }

        /* ---- mouse cursor: resize arrows over a handle of the selected box ---- */
        {
            int want = CUR_DEFAULT;
            if (drag == DM_RESIZE) want = handle_cursor(rs_hx, rs_hy);
            else if (drag == DM_NONE && pal_drag < 0 && in_canvas && sc == 1 && (m.x != cursor_m.x || m.y != cursor_m.y || cur_cursor != CUR_DEFAULT)) {
                const Elem *e = &E[sel_first()];
                int hx, hy;
                if (e->kind != K_REL) {
                    Rectangle sr = { sxf(e->x), syf(e->y), e->w*cam.zoom, e->h*cam.zoom };
                    if (handle_hit(sr, m, &hx, &hy)) want = handle_cursor(hx, hy);
                }
            }
            cursor_m = m;
            if (want != cur_cursor) { set_cursor(want); cur_cursor = want; }
        }

        /* ---- palette: wheel scroll, click-to-place, drag-and-drop ---- */
        {
            Rectangle pr = pal_items_rect(W, H);
            const Palette *pp = &PAL[pal_active];
            if (!pal_dd_edit && drag == DM_NONE && CheckCollisionPointRec(m, pr)) {
                float wh = GetMouseWheelMove();
                if (wh != 0) pal_scroll -= wh*40;
                if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                    int hi = pal_hit(m, pr);
                    if (hi >= 0) {
                        double now = GetTime();
                        pal_sel = hi;
                        if (hi == pal_last_idx && now - pal_last_t < 0.4) {       /* double-click: place at view centre */
                            const Elem *t = &pp->it[hi].e;
                            place_template(t, snap(cam.x + ((float)(W - PANEL_W)/2)/cam.zoom - t->w/2),
                                              snap(cam.y + ((float)(H + TB_H)/2)/cam.zoom - t->h/2));
                            title_dirty = true; pal_last_idx = -1;
                        } else {                                                  /* single click: select, maybe start a drag */
                            pal_last_idx = hi; pal_last_t = now;
                            pal_drag = hi; pal_moved = false; pal_dstart = m;
                        }
                    }
                }
            }
            pal_clamp_scroll(W, H);
            if (pal_drag >= 0) {
                if (!pal_moved && (fabsf(m.x - pal_dstart.x) > 4 || fabsf(m.y - pal_dstart.y) > 4)) pal_moved = true;
                if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
                    const Elem *t = &pp->it[pal_drag].e;
                    if (pal_moved && in_canvas) {                                 /* drag-and-drop onto the sheet */
                        place_template(t, snap(wm.x - t->w/2), snap(wm.y - t->h/2));
                        title_dirty = true;
                    }
                    pal_drag = -1; pal_moved = false;
                }
            }
        }

        }   /* !modal_in */

        /* ---- bench: pan across the diagram every frame, redraw everything ---- */
        if (bench) {
            if (frames == 0) {
                fit_all(W, H);
                if (bench_zoom > 0) { cam.zoom = bench_zoom; cam.x = 0; cam.y = 0; }
                bench_t0 = GetTime();
            }
            if (bench_zoom > 0) { cam.x += 7; cam.y += 3; }
            dirty = true;
        }

        if (file_menu_open || help_menu_open || help_open || ctx_open || upd_state == UPD_CHECKING || dl_state == DL_SUMS || dl_state == DL_BIN || (dlg.mode != DLG_NONE && (dlg.path_edit || dlg.name_edit))) act = true;   /* a text cursor to blink / a menu */
        if (dirty || title_dirty || want_export > 0 || drag != DM_NONE || pal_drag >= 0) act = true;
        if (act) { last_activity = GetTime(); shown_fps = GetFPS(); }
        if (dirty) { render_scene(rt, W, H); dirty = false; if (bench) bench_vis += vis_count; }
        if (title_dirty) {
            snprintf(title, sizeof title, "umlec - %s%s", cur_path[0] ? cur_path : "(unsaved)", modified ? " *" : "");
            SetWindowTitle(title); title_dirty = false;
        }

        BeginDrawing();
        ClearBackground(WHITE);
        /* Copy the sheet's colours as they are. Soft edges (text, slanted lines) leave an alpha below 1 in the texture; blending
         * with it would mix them with white a second time and wash them out. */
        rlSetBlendFactorsSeparate(1 /*ONE*/, 0 /*ZERO*/, 0, 1, 0x8006 /*ADD*/, 0x8006);
        BeginBlendMode(BLEND_CUSTOM_SEPARATE);
        DrawTextureRec(rt.texture, (Rectangle){ 0, 0, (float)rt.texture.width, -(float)rt.texture.height }, (Vector2){ 0, 0 }, WHITE);
        EndBlendMode();
        if (modal || help_open) GuiLock(); else GuiUnlock();          /* raygui widgets below a dialog must not react */
        draw_panel(W, H);
        draw_palette(W, H);
        sb_draw(W, H);
        DrawRectangle(0, 0, W, TOOL_H, (Color){ 235, 235, 235, 255 });
        tabs_draw(W);
        if (GuiButton((Rectangle){ 8, 7, 58, 30 }, "File")) { file_menu_open = !file_menu_open; help_menu_open = false; if (file_menu_open) TRACE("menu.open", "kind=file"); }
        if (GuiButton((Rectangle){ 70, 7, 60, 30 }, "Fit")) { fit_all(W, H); autofit = true; }
        {
            bool cu = can_undo(), cr = can_redo(), pu, pr;
            if (!cu) GuiDisable();
            pu = GuiButton((Rectangle){ 136, 7, 68, 30 }, "Undo");
            if (!cu) GuiEnable();
            if (!cr) GuiDisable();
            pr = GuiButton((Rectangle){ 208, 7, 68, 30 }, "Redo");
            if (!cr) GuiEnable();
            if (pu) { do_undo(GetTime()); title_dirty = true; }
            if (pr) { do_redo(GetTime()); title_dirty = true; }
        }
        {
            bool shortl, ver, stats;
            tb_layout(W, &shortl, &ver, &stats);
            if (stats) text_draw(tb_stats(), (Vector2){ 356, 14 }, 16, DARKGRAY);
        }
        if (GuiButton((Rectangle){ 280, 7, 62, 30 }, "Help")) { help_menu_open = !help_menu_open; file_menu_open = false; if (help_menu_open) TRACE("menu.open", "kind=help"); }
        {
            Rectangle dr = { (float)(W - PANEL_W + 10), (float)(TB_H + 6), (float)(PANEL_W - 20), 28 };
            int prev = pal_active;
            if (GuiDropdownBox(dr, pal_names, &pal_active, pal_dd_edit)) pal_dd_edit = !pal_dd_edit;
            if (pal_active != prev) { pal_scroll = 0; pal_drag = -1; pal_sel = -1; pal_last_idx = -1; }
        }
        if (pal_drag >= 0 && pal_moved && in_canvas) {              /* ghost while dragging from the palette */
            Elem g = PAL[pal_active].it[pal_drag].e;                /* shallow copy: shares text/pts, never freed */
            g.x = snap(wm.x - g.w/2); g.y = snap(wm.y - g.h/2); g.sel = false;
            draw_elem(&g);
        }
        upd_button(W, !modal && !help_open && !file_menu_open && !help_menu_open && !ctx_open && drag == DM_NONE);
        if (GetTime() < status_until && status[0])
            text_draw(status, (Vector2){ 10, (float)(H - 24 - SB_W) }, 18, (Color){ 0, 100, 0, 255 });
        GuiUnlock();
        if (file_menu_open && !modal) menu_draw(ui_now);
        if (help_menu_open && !modal) help_menu_draw();
        if (ctx_open && !modal) ctx_draw(W, H);
        if (help_open && !modal) help_draw(W, H);
        if (dlg.mode != DLG_NONE) {                                    /* the dialog; a prompt on top of it blocks it */
            if (mbox.kind != MSG_NONE) GuiLock();
            dlg_draw(W, H, ui_now, mbox.kind == MSG_NONE);
            GuiUnlock();
        }
        if (mbox.kind != MSG_NONE) msg_draw(W, H, ui_now);
        dl_poll();
        if (upd_wiz) upd_wizard_draw(W, H);
        EndDrawing();

        /* a finished action (not a drag in progress) becomes an undo step */
        if (rev != committed_rev && drag == DM_NONE) {
            undo_commit(pending_kind, GetTime());
            pending_kind = UC_ACTION;
            title_dirty = true;
        }

        frames++; frames_drawn++;
        if (shot && frames == shot_frame) TakeScreenshot(shot);
        if (trace_f) trace_watch(drag, W, H);
        if (max_frames && frames >= max_frames) break;
    }
    }

    if (run_seconds > 0) printf("idle test: %.1f s, %ld frames drawn (%.1f per second), %ld waits, %ld of them ended early by an event, prompt=%d\n", run_seconds, frames_drawn, (double)frames_drawn/run_seconds, idle_waits, idle_early, mbox.kind);
    if (bench) {
        double t = GetTime() - bench_t0;
        printf("bench: %d elements, %d frames, %.2f ms/frame (%.0f fps), avg visible %d\n",
               nE, frames, 1000.0*t/frames, frames/t, frames ? bench_vis/frames : 0);
    }
    TRACE("app.exit", "reason=%s", quit_now ? "quit" : stop_requested ? "signal" : "limit");
    if (exit_save) {                                       /* test hook */
        save_uxf(exit_save);
        {   char vp[1100]; FILE *vf; snprintf(vp, sizeof vp, "%s.view", exit_save);          /* the view at exit: x y zoom */
            vf = fopen(vp, "w"); if (vf) { fprintf(vf, "%.3f %.3f %.4f\n", cam.x, cam.y, cam.zoom); fclose(vf); } }
        fprintf(stderr, "history: %d states, at %d, modified=%d\n", nhist, hcur, (int)modified);
        fprintf(stderr, "events: keys=%d clicks=%d\n", stat_keys, stat_clicks);
    }
    UnloadRenderTexture(rt);
    upd_cleanup();
    clear_all();
    free(E);
    CloseWindow();
#if defined(UPD_ASSET)
    if (restart_wanted && quit_now && dl_state == DL_INSTALLED) {      /* an update was installed: the new program takes over */
        TRACE("update.restart", "%s target=%s", restart_spawn() ? "spawn" : "exec", tq(dl_target));
        if (trace_f) fflush(trace_f);
        if (restart_spawn()) {                                          /* Windows: a new process with the same arguments, then this one ends */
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
    }
#endif
    return 0;
}
