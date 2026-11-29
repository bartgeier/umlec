/* umlet.c -- cUmlet: a small native UMLet-style UML editor.
 * C99, raylib (amalgamated) + raygui.  See DESIGN.md.
 *
 * Reads/writes UMLet .uxf files (element ids, coordinates, panel_attributes,
 * additional_attributes).  Written from the file format and observable
 * behaviour only; no UMLet source code is used.
 *
 * Usage: umlet [file.uxf] [--frames N] [--shot out.png] [--bench]
 */
#include "amalgam/raylib_amalgam.h"
#define RAYGUI_IMPLEMENTATION
#if defined(__GNUC__)                  /* raygui is third-party code: keep its unused-parameter / unused-function warnings out of our -Wall -Wextra build */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#include "amalgam/raygui.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
#include "font_data.h"                  /* "cUmlet Sans": Liberation Sans subset, SIL OFL 1.1 (see assets/) */

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
typedef enum { ST_NONE, ST_INITIAL, ST_FINAL, ST_DECISION, ST_TERMINATION, ST_FLOWFINAL, ST_HISTORY } SpecialType;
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
    bool hasbg, dashed, classHeader;
    int layer;                   /* UMLet `layer=`: higher layers are drawn on top (default 0, arrows 1) */
    int stype;                   /* SpecialType, from `type=` of UMLSpecialState */
    float lw;
    int halign;                  /* 0 left, 1 center, 2 right */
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
static struct { float x, y, zoom; } cam = { 0, 0, 1 };

static char cur_path[1024] = "";
static bool title_dirty = true;       /* window title needs refreshing */
static bool autofit = false;          /* keep the whole diagram in view when the window resizes */
static double ui_now = 0;             /* time of the current frame (set by main; 0 in --selftest) */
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
static void set_status(const char *msg)
{
    snprintf(status, sizeof status, "%.*s", (int)sizeof status - 1, msg);
    status_until = ui_now + 4.0;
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
    e->dashed = (s[i0] == '.');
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
    e->fg = BLACK; e->bg = WHITE; e->hasbg = false; e->dashed = false; e->lw = 1;
    e->layer = (e->kind == K_REL) ? 1 : 0;                       /* arrows default to layer 1, everything else to 0 */
    bg_c = WHITE; bg_alpha = 0; bg_default = true;
    e->ltok = e->rtok = 0; e->stype = ST_NONE;
    memset(e->etx_off, 0, sizeof e->etx_off); memset(e->etx_len, 0, sizeof e->etx_len); memset(e->epx, 0, sizeof e->epx); memset(e->epy, 0, sizeof e->epy); e->cbase = 0;
    e->halign = (e->shape == SH_ELLIPSE || e->shape == SH_ROUND) ? 1 : 0;
    e->valign = (e->shape == SH_ELLIPSE || e->shape == SH_ROUND) ? 1 : 0;
    e->halign_set = false;

    for (;;) {
        const char *nl = strchr(p, '\n');
        int len = nl ? (int)(nl - p) : (int)strlen(p), kl;
        if (len > 0 && p[len - 1] == '\r') len--;
        if (len >= 2 && p[0] == '/' && p[1] == '/') {
            /* comment line: not shown */
        } else if (is_prop(p, len, &kl)) {
            const char *v = p + kl + 1; int vl = len - kl - 1;
            if (!strncmp(p, "lt", kl) && kl == 2) { if (e->kind == K_REL) parse_lt(e, v, vl); else e->dashed = (vl > 0 && v[0] == '.'); }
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
    str_printf(&b, "<diagram program=\"umlet\" version=\"15.1\">\n  <zoom_level>10</zoom_level>\n");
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
static const unsigned char *const FONT_DATA[4] = { font_ui_ttf, font_ui_bold_ttf, font_ui_italic_ttf, font_ui_bolditalic_ttf };
static const int FONT_LEN[4] = { sizeof font_ui_ttf, sizeof font_ui_bold_ttf, sizeof font_ui_italic_ttf, sizeof font_ui_bolditalic_ttf };
static Font fbucket[4][NBUCKETS];
static bool fbucket_loaded[4][NBUCKETS];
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
        {0x2260,0x2262}, {0x2264,0x2265}, {0x221E,0x221E}, {0x25CF,0x25CF}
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
            if (style != FS_REGULAR) return font_at_style(px, FS_REGULAR);       /* a missing style falls back to regular */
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

/* ---- strokes: `line_mul` thickens everything for exports at scale > 1 ---- */
static float line_mul = 1.0f;
static void hline(Vector2 a, Vector2 b, Color c)
{
    if (line_mul <= 1.01f) DrawLineV(a, b, c); else DrawLineEx(a, b, line_mul, c);
}
static void ellipse_outline(float cx, float cy, float rx, float ry, Color c)
{
    int i, n = (int)fmaxf(16.0f, fmaxf(rx, ry)*1.5f);
    Vector2 p = { cx + rx, cy };
    for (i = 1; i <= n; i++) {
        float a = 2.0f*PI_F*(float)i/(float)n;
        Vector2 q = { cx + rx*cosf(a), cy + ry*sinf(a) };
        hline(p, q, c); p = q;
    }
}
static void circle_outline(float cx, float cy, float r, Color c) { ellipse_outline(cx, cy, r, r, c); }

static void seg(Vector2 a, Vector2 b, bool dashed, float lw, Color c)
{
    lw *= line_mul;
    if (!dashed) {
        if (lw <= 1.0f) DrawLineV(a, b, c); else DrawLineEx(a, b, lw, c);
        return;
    }
    {
        float dx = b.x - a.x, dy = b.y - a.y, d = sqrtf(dx*dx + dy*dy), t;
        if (d < 1) return;
        dx /= d; dy /= d;
        for (t = 0; t < d; t += 10) {
            float t2 = fminf(t + 6, d);
            DrawLineEx((Vector2){ a.x + dx*t, a.y + dy*t }, (Vector2){ a.x + dx*t2, a.y + dy*t2 }, lw, c);
        }
    }
}

static void tri(Vector2 a, Vector2 b, Vector2 c, Color fill)
{
    DrawTriangle(a, b, c, fill);     /* winding is unknown: draw both orders */
    DrawTriangle(a, c, b, fill);
}

static void draw_head(int tok, Vector2 tip, Vector2 from, Color fg)
{
    float dx = tip.x - from.x, dy = tip.y - from.y, d = sqrtf(dx*dx + dy*dy), s, px, py;
    if (tok <= 0 || d < 1e-3f) return;
    dx /= d; dy /= d;
    s = fmaxf(8.0f, 10.0f*cam.zoom);
    px = -dy; py = dx;
    if (tok == 1) {
        Vector2 a = { tip.x - dx*s + px*s*0.45f, tip.y - dy*s + py*s*0.45f };
        Vector2 b = { tip.x - dx*s - px*s*0.45f, tip.y - dy*s - py*s*0.45f };
        hline(tip, a, fg); hline(tip, b, fg);
    } else if (tok <= 3) {
        Vector2 a = { tip.x - dx*s + px*s*0.45f, tip.y - dy*s + py*s*0.45f };
        Vector2 b = { tip.x - dx*s - px*s*0.45f, tip.y - dy*s - py*s*0.45f };
        tri(tip, a, b, tok == 2 ? WHITE : fg);
        hline(tip, a, fg); hline(tip, b, fg); hline(a, b, fg);
    } else {
        Vector2 m = { tip.x - dx*s*0.7f, tip.y - dy*s*0.7f };
        Vector2 far = { tip.x - dx*s*1.4f, tip.y - dy*s*1.4f };
        Vector2 a = { m.x + px*s*0.4f, m.y + py*s*0.4f }, b = { m.x - px*s*0.4f, m.y - py*s*0.4f };
        Color fill = tok == 4 ? WHITE : fg;
        tri(tip, a, b, fill); tri(far, a, b, fill);
        hline(tip, a, fg); hline(a, far, fg); hline(far, b, fg); hline(b, tip, fg);
    }
}

static void draw_text_line(const Elem *e, const Ln *l, float x0, float w, float y, float size, int align)
{
    char buf[512]; int n = l->len < 511 ? l->len : 511;
    float tx = x0 + 6.0f*cam.zoom, mw = 0;
    int style;
    if (!n) return;
    memcpy(buf, e->text + l->off, n); buf[n] = 0;
    style = (l->bold ? FS_BOLD : 0) | (l->italic ? FS_ITALIC : 0);
    if (align || l->underline) mw = text_w_s(buf, size, style);
    if (align == 1) tx = x0 + (w - mw)/2;
    else if (align == 2) tx = x0 + w - mw - 6.0f*cam.zoom;
    text_draw_s(buf, (Vector2){ tx, y }, size, e->fg, style);
    if (l->underline) hline((Vector2){ tx, y + size + 1 }, (Vector2){ tx + mw, y + size + 1 }, e->fg);
}

static const Color SELC = { 0, 120, 255, 255 };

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
static float round_amount(Rectangle r)
{
    float half = fminf(r.width, r.height)/2, rad = 20.0f*cam.zoom;
    return half <= 0 ? 0 : fminf(1.0f, rad/half);
}

/* UMLet draws a thicker border (lw=N) INSIDE the element, and thinner than N: measured against its own export,
 * lw=3 is 2 px and lw=2 is about 1 px (left/top) to 2 px (right/bottom). */
static float border_px(float lw, float z)
{
    return fmaxf(1.0f, roundf(lw*2.0f/3.0f*z));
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
        DrawCircleV((Vector2){ cx, cy }, rad, e->fg);
        break;
    case ST_FINAL:
        circle_outline(cx, cy, rad, e->fg);
        DrawCircleV((Vector2){ cx, cy }, rad*0.6f, e->fg);
        break;
    case ST_DECISION:
        if (e->hasbg) { tri(top, right, bot, e->bg); tri(top, bot, left, e->bg); }
        hline(top, right, e->fg); hline(right, bot, e->fg);
        hline(bot, left, e->fg); hline(left, top, e->fg);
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
    default:
        circle_outline(cx, cy, rad, e->fg);
        break;
    }
}

static void draw_actor(const Elem *e, Rectangle r)
{
    float z = cam.zoom, cx = r.x + r.width/2;
    float fh = r.height - ((z >= LOD_TEXT) ? (LINE_H + 2)*z : 0);      /* figure height */
    float hr = fh*0.12f, hy = r.y + hr + 1, hip = r.y + fh*0.62f, arm = r.y + fh*0.38f, aw = fh*0.28f;
    circle_outline(cx, hy, hr, e->fg);
    hline((Vector2){ cx, hy + hr }, (Vector2){ cx, hip }, e->fg);
    hline((Vector2){ cx - aw, arm }, (Vector2){ cx + aw, arm }, e->fg);
    hline((Vector2){ cx, hip }, (Vector2){ cx - aw*0.8f, r.y + fh }, e->fg);
    hline((Vector2){ cx, hip }, (Vector2){ cx + aw*0.8f, r.y + fh }, e->fg);
    if (z >= LOD_TEXT) {
        int i;
        for (i = 0; i < e->nln; i++)
            if (!e->ln[i].divider) { draw_text_line(e, &e->ln[i], r.x, r.width, r.y + fh + 2*z, FONT_W*z, 1); break; }
    }
}

/* The text of an arrow (its non-property lines), placed like UMLet does: at the centre of the line (half of its total length).
 * On a horizontal stretch every line is centred on that point, the first just above the line and the others below it;
 * on a vertical stretch the block starts 4 units to the right and is centred vertically. */
static void draw_relation_text(const Elem *e)
{
    float z = cam.zoom, total = 0, half, acc = 0, cx = 0, cy = 0, size = FONT_W*z, pitch = LINE_H*z, asc = 0.79f*size;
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
        w = text_w_s(buf, size, style);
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
        text_draw_s(buf, (Vector2){ bx, by - asc }, size, e->fg, style);       /* (bx,by) is the left end of the BASELINE */
        k++;
    }
}

/* The end texts m1= m2= (messages) and r1= r2= (roles), placed like UMLet: 15 units along the first (m1, r1) or last (m2, r2) segment
 * from its end, beside the line on the side away from the arrow; roles sit above a horizontal line, messages below it. "\n" in the value
 * starts a new line. Directions follow UMLet's angle test (quadrants of 90 degrees around the segment).
 * Returns the left end of the BASELINE of line `ln` (of `lines`) of end text `slot` (0 m1, 1 m2, 2 r1, 3 r2) in world units;
 * `w` is the width of that line. TEXT_HMAX/TEXT_HSP are UMLet's textHeightMax and ...WithSpace (= max + 3). */
#define TEXT_HSP  LINE_H
#define TEXT_HMAX (LINE_H - 3.0f)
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
    float z = cam.zoom, size = FONT_W*z, asc = 0.79f*size;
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
            w = text_w(buf, size)/z;
            if (!end_text_pos(e, slot, ln, lines, w, &tx, &ty)) continue;
            if (draw) text_draw(buf, (Vector2){ sxf(tx), syf(ty) - asc }, size, e->fg);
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
    if (valign == 2) return ry + rh - total - (LINE_H - 3.0f)/4.0f*z;
    return ry + 5.5f*z;
}

static void draw_elem(Elem *e)
{
    float z = cam.zoom;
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
            if (z > 0.15f) { draw_head(e->ltok, p0, p1, e->fg); draw_head(e->rtok, pn, pm, e->fg); }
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
            float c = fminf(10.0f*z, fminf(r.width, r.height)/2), t = border_px(e->lw, z);
            Vector2 tr = { r.x + r.width - c, r.y }, rt = { r.x + r.width, r.y + c }, fo = { r.x + r.width - c, r.y + c };
            DrawRectangle((int)r.x, (int)r.y, (int)(r.width - c), (int)t, e->fg);                                     /* top (up to the fold) */
            DrawRectangle((int)(r.x + r.width - t), (int)(r.y + c), (int)t, (int)(r.height - c), e->fg);              /* right (below the fold) */
            DrawRectangle((int)r.x, (int)(r.y + r.height - t), (int)r.width, (int)t, e->fg);                          /* bottom */
            DrawRectangle((int)r.x, (int)r.y, (int)t, (int)r.height, e->fg);                                          /* left */
            DrawLineEx(tr, fo, t, e->fg); DrawLineEx(fo, rt, t, e->fg);                                               /* the folded corner */
        } else if (e->kind == K_NOTE) {
            float c = fminf(10.0f*z, fminf(r.width, r.height)/2);
            Vector2 tl = { r.x, r.y }, tr = { r.x + r.width - c, r.y }, rt = { r.x + r.width, r.y + c };
            Vector2 br = { r.x + r.width, r.y + r.height }, bl = { r.x, r.y + r.height }, fo = { r.x + r.width - c, r.y + c };
            seg(tl, tr, e->dashed, e->lw, e->fg); seg(tr, rt, false, e->lw, e->fg); seg(rt, br, e->dashed, e->lw, e->fg);
            seg(br, bl, e->dashed, e->lw, e->fg); seg(bl, tl, e->dashed, e->lw, e->fg);
            seg(tr, fo, false, e->lw, e->fg); seg(fo, rt, false, e->lw, e->fg);
        } else if (e->shape == SH_RECT && !e->dashed && e->lw > 1.0f) {
            DrawRectangleLinesEx(r, border_px(e->lw, z), e->fg);              /* inside the rectangle */
        } else if (e->shape == SH_RECT) {
            if (!e->dashed && e->lw <= 1.0f && line_mul <= 1.01f) DrawRectangleLines((int)r.x, (int)r.y, (int)r.width, (int)r.height, e->fg);
            else {
                Vector2 a = { r.x, r.y }, b = { r.x + r.width, r.y }, c = { r.x + r.width, r.y + r.height }, d = { r.x, r.y + r.height };
                seg(a, b, e->dashed, e->lw, e->fg); seg(b, c, e->dashed, e->lw, e->fg);
                seg(c, d, e->dashed, e->lw, e->fg); seg(d, a, e->dashed, e->lw, e->fg);
            }
        } else if (e->shape == SH_ELLIPSE) {
            ellipse_outline(r.x + r.width/2, r.y + r.height/2, r.width/2, r.height/2, e->fg);
        } else if (e->shape == SH_ROUND) {
            DrawRectangleRoundedLinesEx(r, round_amount(r), 8, e->lw*line_mul, e->fg);
        }

        if (z >= LOD_TEXT && r.width > 8) {
            /* Layout measured against UMLet's own export: the first line starts 5.5 units below the top; a "--" divider
             * is drawn 3 units below the line above it and leaves 5 units; a "--" with nothing above it draws NO line
             * and just leaves 10 units. */
            float size = FONT_W*z, lh = LINE_H*z, y = ry + 5.5f*z;
            int i, section = 0, seen_text = 0;
            if (e->valign != 0) {                                                 /* valign=center / bottom (UMLet's TextPrintFacet) */
                float total = 0;
                int any = 0;
                for (i = 0; i < e->nln; i++) { if (e->ln[i].divider) total += any ? 5.0f*z : 10.0f*z; else { total += lh; any = 1; } }
                y = text_block_top(e->valign, ry, rh, total, z);
            }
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
                    draw_text_line(e, l, rx, rw, y, size, al);
                    y += lh;
                }
            }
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

/* Render the whole diagram (no grid, no selection) at `scale` into a PNG.  The scale is reduced if the
 * image would exceed the GPU texture / memory limits; the scale actually used is returned. */
static bool export_png(const char *path, float scale, int *out_w, int *out_h, float *used)
{
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f, w, h;
    int i, pw, ph;
    unsigned char *sv;
    RenderTexture2D t;
    Image img;
    bool ok;
    float save_x = cam.x, save_y = cam.y, save_z = cam.zoom;
    if (!nE) return false;
    for (i = 0; i < nE; i++) {
        Rectangle b = elem_extent(&E[i]);
        if (b.x < x0) x0 = b.x;
        if (b.y < y0) y0 = b.y;
        if (b.x + b.width > x1) x1 = b.x + b.width;
        if (b.y + b.height > y1) y1 = b.y + b.height;
    }
    w = x1 - x0 + 2*EXPORT_MARGIN; h = y1 - y0 + 2*EXPORT_MARGIN;
    if (export_rect_on) { x0 = export_rect.x + EXPORT_MARGIN; y0 = export_rect.y + EXPORT_MARGIN; w = export_rect.width; h = export_rect.height; }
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
    line_mul = scale > 1.0f ? scale : 1.0f;
    BeginTextureMode(t);
    ClearBackground(WHITE);
    ensure_order();
    for (i = 0; i < nord; i++) { Elem *e = &E[ord[i]]; ensure(e); draw_elem(e); }          /* same stacking as on screen */
    EndTextureMode();
    line_mul = 1.0f;
    for (i = 0; i < nE; i++) E[i].sel = sv[i] != 0;
    free(sv);
    cam.x = save_x; cam.y = save_y; cam.zoom = save_z;

    img = LoadImageFromTexture(t.texture);
    ImageFlipVertical(&img);
    ok = ExportImage(img, path);
    UnloadImage(img);
    UnloadRenderTexture(t);
    if (out_w) *out_w = pw;
    if (out_h) *out_h = ph;
    if (used) *used = scale;
    return ok;
}

static void do_export(float scale)
{
    char path[1100], msg[1300];
    int pw = 0, ph = 0;
    float used = scale;
    export_path(path, sizeof path, scale);
    if (export_png(path, scale, &pw, &ph, &used)) {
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

static int new_element(int W, int H, int type)
{
    float cx = snap(cam.x + ((float)(W - PANEL_W)/2)/cam.zoom - 60), cy = snap(cam.y + ((float)(H + TB_H)/2)/cam.zoom - 40);
    int i;
    sel_clear();
    if (type == 0) i = elem_add("UMLClass", cx, cy, 140, 90, "ClassName\n--\n-field: int\n--\n+method(): void", 41);
    else if (type == 1) i = elem_add("UMLNote", cx, cy, 120, 60, "Note", 4);
    else {
        i = elem_add("Relation", cx, cy, 120, 20, "lt=<-", 5);
        parse_pts(&E[i], "10;10;110;10");
    }
    E[i].sel = true;
    touch(); dirty = true;
    return i;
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
static bool ed_text_selected(void)
{
    int a, b, i = -1, k;
    if (!ed_focus) return false;
    for (k = 0; k < nE; k++) if (E[k].sel) { if (i >= 0) return false; i = k; }
    return i >= 0 && ed_sel(&E[i], &a, &b);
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
    if (ctrl && IsKeyPressed(key_for('c'))) { char *t = ed_sel_text(e); if (t) { SetClipboardText(t); free(t); } }
    if (ctrl && IsKeyPressed(key_for('x'))) {
        char *t = ed_sel_text(e);
        if (t) { SetClipboardText(t); free(t); ed_del_sel(e); changed = true; big = true; }
    }
    if (ctrl && key_rep(key_for('v'))) {
        const char *clip = GetClipboardText();         /* diagram text is pasted as elements, not typed into the editor */
        if (clip && !clip_has_diagram(clip)) {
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
typedef struct { Rec **r; int n; unsigned id; } Snap;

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
    memset(s, 0, sizeof *s);
}
/* Snapshot the live document, sharing unchanged records with `prev`; returns true if identical to prev. */
static bool snap_build(Snap *ns, const Snap *prev)
{
    int i, j = 0, d;
    bool same = prev && prev->n == nE;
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
static void do_undo(double now) { if (rev != committed_rev) undo_commit(UC_ACTION, now); if (can_undo()) undo_goto(hcur - 1); }
static void do_redo(double now) { if (rev != committed_rev) undo_commit(UC_ACTION, now); if (can_redo()) undo_goto(hcur + 1); }

static bool save_doc(const char *path, double now)
{
    if (rev != committed_rev) undo_commit(UC_ACTION, now);
    if (!save_uxf(path)) return false;
    snprintf(cur_path, sizeof cur_path, "%s", path);
    modified = false;
    saved_id = hcur >= 0 ? hist[hcur].id : 0;
    return true;
}

/* ------------------------------------------------------------------ clipboard
 * Copy puts the selected elements on the clipboard as .uxf text (so it also works between two cUmlet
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
static Palette PAL[4];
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
static const char *pal_names = "UML Class;State Machine;Use Case;Generic";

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
    pal_add(p, "State + activity", "UMLState", 140, 80, "State\n--\nentry / action\ndo / activity", NULL);
    pal_add(p, "Initial", "UMLSpecialState", 20, 20, "type=initial", NULL);
    pal_add(p, "Final", "UMLSpecialState", 20, 20, "type=final", NULL);
    pal_add(p, "Decision", "UMLSpecialState", 40, 40, "type=decision", NULL);
    pal_add(p, "Termination", "UMLSpecialState", 20, 20, "type=termination", NULL);
    pal_add(p, "Flow final", "UMLSpecialState", 20, 20, "type=flow_final", NULL);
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
    EndScissorMode();
    cam.x = save_x; cam.y = save_y; cam.zoom = save_z;
}

static void draw_panel(int W, int H)
{
    Rectangle ed = ed_rect(W, H);
    int sc = sel_count(), si = sel_first();
    DrawRectangle(W - PANEL_W, TB_H, PANEL_W, H - TB_H, (Color){ 245, 245, 245, 255 });
    DrawLine(W - PANEL_W, TB_H, W - PANEL_W, H, (Color){ 200, 200, 200, 255 });
    text_draw("Properties", (Vector2){ (float)(W - PANEL_W + 10), (float)(TB_H + pal_h(H) + 8) }, 20, DARKGRAY);
    if (sc == 1) {
        Elem *e = &E[si];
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
        text_draw(e->id, (Vector2){ (float)(W - PANEL_W + 140), (float)(TB_H + pal_h(H) + 12) }, 14, GRAY);
    } else if (sc > 1) {
        text_draw(TextFormat("%d elements selected", sc), (Vector2){ ed.x, ed.y }, 20, DARKGRAY);
    } else {
        const char *help = "Arrow: click line = joint, dbl-click it = del\n"
                           "Drag element  move   Space+drag  pan\n"
                           "Ctrl+drag     select (\xe2\x86\x92 inside, \xe2\x86\x90 touching)\n"
                           "Wheel  scroll      Ctrl+Wheel  zoom\n"
                           "Ctrl/Shift+click  add     Dbl-click  copy\n"
                           "Ctrl+C / X / V    Ctrl+Z / Y    Ctrl+D\n"
                           "Del  delete   Ctrl+S  save   Ctrl+E  PNG\n"
                           "F  fit view    drop a .uxf to open\n";
        text_draw(help, (Vector2){ ed.x, ed.y }, 14, DARKGRAY);
    }
}

/* ================================================================ files: dialogs, prompts, menu
 * An in-app Open / Save As dialog (the same on every OS), "unsaved changes" and "overwrite" prompts, and the File
 * menu.  Everything the dialogs DECIDE (paths, listing, accept rules, what happens after a prompt) is plain code
 * with no drawing, so --selftest can run it against real temporary folders. */

static int win_w = 1280, win_h = 800;      /* window size, updated every frame (needed to fit a new document) */
static bool quit_now = false;              /* set when the program should exit */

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
    char path[1024]; bool autofit, modified; unsigned rev; int pending_kind; bool type_break_after, break_next;
    Snap *hist; int nhist, caphist, hcur; size_t undo_bytes; unsigned snap_serial, saved_id, committed_rev; int last_kind; double last_t;
} Doc;
static Doc tabs[MAX_TABS];
static int ntabs = 1, cur_tab = 0;

static void doc_stash(Doc *d)
{
    d->E = E; d->nE = nE; d->capE = capE; d->uid_counter = uid_counter; d->z_counter = z_counter;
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
    return true;
}
/* Close the active tab without asking.  The last tab is never removed: it is replaced by an empty diagram. */
static void tab_remove_current(void)
{
    int i;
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
        if (!strcmp(tab_path(i), path)) { tab_switch(i); set_status("already open"); return true; }
    pristine = !cur_path[0] && !modified && !can_undo();                 /* an untouched new diagram makes way for the file */
    if (!tab_add_empty()) return false;
    if (!load_uxf(path)) {
        char t[500];
        tab_remove_current(); tab_switch(old);
        snprintf(t, sizeof t, "Could not open\n%.300s\nIt is not a readable UMLet diagram.", path);
        msg_open(MSG_ERROR, t, AFTER_NONE, NULL, NULL);
        return false;
    }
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
    switch (idx) {
    case 0: request_action(AFTER_NEW, NULL); break;
    case 1: request_action(AFTER_OPEN_DIALOG, NULL); break;
    case 2: save_cmd(now); break;
    case 3: dlg_open(DLG_SAVE, AFTER_NONE, NULL); break;
    case 4: want_export = 1.0f; break;
    case 5: want_export = 2.0f; break;
    case 6: request_action(AFTER_QUIT, NULL); break;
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
static bool ctx_open = false;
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
}
/* Raise (+1) or lower (-1) the layer of every selected element. */
static void layer_shift(int delta)
{
    int i, n = 0;
    for (i = 0; i < nE; i++) if (E[i].sel) { parse_style(&E[i]); elem_set_layer(&E[i], E[i].layer + delta); n++; }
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
    bool live = dlg.mode == DLG_NONE && mbox.kind == MSG_NONE && !file_menu_open;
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
        for (i = 0; i < ntabs; i++) if (CheckCollisionPointRec(m, tb[i].r)) { ctx_open = true; ctx_fresh = true; ctx_kind = 1; ctx_tab = i; ctx_pos = m; dirty = true; return; }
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
    bool live = dlg.mode == DLG_NONE && mbox.kind == MSG_NONE && !file_menu_open;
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

/* ------------------------------------------------------------- self test */

static void put_file(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");
    if (f) { fputs(text, f); fclose(f); }
}

static int selftest(void)
{
    int a, b, c, r, r2, fails = 0;
    float px, py;
#define CHECK(c_) do { if (!(c_)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c_); fails++; } } while (0)
#define ABSX(i, k) (E[i].x + E[i].pts[k].x)
#define ABSY(i, k) (E[i].y + E[i].pts[k].y)
    a = elem_add("UMLClass", 0, 0, 100, 50, "A", 1);
    b = elem_add("UMLClass", 200, 0, 100, 50, "B", 1);
    r = elem_add("Relation", 90, 15, 120, 20, "lt=<-", 5);
    parse_pts(&E[r], "10;10;110;10");                     /* abs (100,25) -> (200,25): A.right to B.left */
    CHECK(ABSX(r, 0) == 100 && ABSY(r, 0) == 25 && ABSX(r, 1) == 200);

    /* move A down: first endpoint follows, second stays */
    E[a].sel = true;
    glue_build();
    CHECK(nglue == 1 && glue[0].rel == r && glue[0].pt == 0 && glue[0].el == a);
    move_selected(0, 40); glue_update(); nglue = 0;
    px = ABSX(r, 0); py = ABSY(r, 0);
    CHECK(px == 100 && py == 65);
    CHECK(ABSX(r, 1) == 200 && ABSY(r, 1) == 25);

    /* resize A wider: endpoint stays on the right border, at the same relative height */
    glue_build();
    E[a].w = 200; glue_update(); nglue = 0;
    CHECK(ABSX(r, 0) == 200 && ABSY(r, 0) == 65);

    /* everything selected: relation moves once as a whole, nothing is glued */
    E[b].sel = true; E[r].sel = true;
    glue_build();
    CHECK(nglue == 0);
    move_selected(10, 10); glue_update(); nglue = 0;
    CHECK(ABSX(r, 0) == 210 && ABSY(r, 0) == 75 && ABSX(r, 1) == 210 && ABSY(r, 1) == 35);

    /* relation between two selected elements: both ends glued; interior endpoint is not */
    sel_clear();
    c = elem_add("UMLClass", 400, 400, 100, 50, "C", 1);
    r2 = elem_add("Relation", 440, 415, 20, 20, "lt=<-", 5);
    parse_pts(&E[r2], "10;10;10;10");                     /* both ends at (450,425): interior of C */
    E[c].sel = true;
    glue_build();
    CHECK(nglue == 0);
    E[r2].pts[1].y = 35;                                  /* second end now at (450,450): C's bottom border */
    glue_build();
    CHECK(nglue == 1 && glue[0].pt == 1);
    nglue = 0;
    /* palettes: every item is a valid element; placing copies it faithfully */
    palettes_init();
    {
        int pi, ii, inh = -1, dec = -1, ini = -1, act = -1, n;
        CHECK(npal == 4);
        for (pi = 0; pi < npal; pi++) {
            CHECK(PAL[pi].n > 0);
            for (ii = 0; ii < PAL[pi].n; ii++) {
                const Elem *t = &PAL[pi].it[ii].e;
                CHECK(t->parsed && t->w > 0 && t->h > 0);
                if (t->kind == K_REL) CHECK(t->npts >= 2);
                if (!strcmp(PAL[pi].it[ii].name, "Inheritance")) inh = ii;
                if (!strcmp(PAL[pi].it[ii].name, "Decision")) dec = ii;
                if (!strcmp(PAL[pi].it[ii].name, "Initial")) ini = ii;
                if (!strcmp(PAL[pi].it[ii].name, "Actor")) act = ii;
            }
        }
        CHECK(PAL[0].it[inh].e.ltok == 2 && PAL[0].it[inh].e.rtok == 0);       /* lt=<<- : hollow head at the start */
        CHECK(PAL[1].it[dec].e.stype == ST_DECISION && PAL[1].it[ini].e.stype == ST_INITIAL);
        CHECK(PAL[2].it[act].e.shape == SH_ACTOR);
        n = nE;
        c = place_template(&PAL[0].it[inh].e, 100, 200);
        CHECK(nE == n + 1 && E[c].kind == K_REL && E[c].npts == 2 && E[c].sel && E[c].x == 100 && E[c].y == 200);
        CHECK(E[c].pts != PAL[0].it[inh].e.pts && E[c].pts[1].x == 110);       /* deep copy, not shared */
        E[c].parsed = false;
        parse_style(&E[c]);
        CHECK(E[c].ltok == 2);
        c = place_template(&PAL[0].it[0].e, 0, 0);                              /* class: text copied */
        CHECK(E[c].kind == K_BOX && !strncmp(E[c].text, "ClassName", 9) && E[c].text != PAL[0].it[0].e.text);
    }
#if defined(__linux__)
    {   /* dead-key accent table of the X11 text input patch (see tools/x11_keychar.inc) */
        extern unsigned amalgam_compose_test(unsigned dead, unsigned base);
        CHECK(amalgam_compose_test(0xfe52, 'a') == 0xE2 && amalgam_compose_test(0xfe52, 'E') == 0xCA);   /* ^ a -> a-circumflex, ^ E */
        CHECK(amalgam_compose_test(0xfe57, 'u') == 0xFC && amalgam_compose_test(0xfe57, 'a') == 0xE4 &&
              amalgam_compose_test(0xfe57, 'O') == 0xD6);                                                    /* diaeresis: u-uml, a-uml, O-uml */
        CHECK(amalgam_compose_test(0xfe51, 'e') == 0xE9 && amalgam_compose_test(0xfe50, 'e') == 0xE8);   /* acute, grave */
        CHECK(amalgam_compose_test(0xfe53, 'n') == 0xF1 && amalgam_compose_test(0xfe5b, 'c') == 0xE7);   /* tilde n, cedilla c */
        CHECK(amalgam_compose_test(0xfe52, 'x') == 0 && amalgam_compose_test(0xfe52, '1') == 0);          /* no such combination */
        CHECK(amalgam_compose_test(0x1234, 'a') == 0);                                                    /* not a dead key */
    }
#endif

    /* resize handles: which one is hit, and the rectangle they produce */
    {
        Rectangle sr = { 100, 100, 200, 100 }, r;
        int hx = 9, hy = 9;
        CHECK(handle_hit(sr, (Vector2){ 100, 100 }, &hx, &hy) && hx == -1 && hy == -1);      /* top-left corner */
        CHECK(handle_hit(sr, (Vector2){ 200, 100 }, &hx, &hy) && hx == 0 && hy == -1);       /* top middle */
        CHECK(handle_hit(sr, (Vector2){ 300, 100 }, &hx, &hy) && hx == 1 && hy == -1);       /* top-right */
        CHECK(handle_hit(sr, (Vector2){ 300, 150 }, &hx, &hy) && hx == 1 && hy == 0);        /* right middle */
        CHECK(handle_hit(sr, (Vector2){ 300, 200 }, &hx, &hy) && hx == 1 && hy == 1);        /* bottom-right */
        CHECK(handle_hit(sr, (Vector2){ 200, 200 }, &hx, &hy) && hx == 0 && hy == 1);        /* bottom middle */
        CHECK(handle_hit(sr, (Vector2){ 100, 200 }, &hx, &hy) && hx == -1 && hy == 1);       /* bottom-left */
        CHECK(handle_hit(sr, (Vector2){ 100, 150 }, &hx, &hy) && hx == -1 && hy == 0);       /* left middle */
        CHECK(handle_hit(sr, (Vector2){ 106, 94 }, &hx, &hy) && hx == -1 && hy == -1);       /* within 8 px counts */
        CHECK(!handle_hit(sr, (Vector2){ 200, 150 }, &hx, &hy));                             /* the centre is not a handle */
        CHECK(!handle_hit(sr, (Vector2){ 120, 120 }, &hx, &hy));                             /* too far from any handle */
        {   /* small boxes: no edge-middle handles where they would sit on top of the corners */
            Rectangle tiny = { 100, 100, 20, 20 };
            CHECK(!handle_hit(tiny, (Vector2){ 110, 100 }, &hx, &hy) || (hx != 0 || hy != -1));
            CHECK(handle_hit(tiny, (Vector2){ 120, 120 }, &hx, &hy) && hx == 1 && hy == 1);
            CHECK(!handle_exists(tiny, 0, -1) && !handle_exists(tiny, -1, 0) && handle_exists(sr, 0, -1) && !handle_exists(sr, 0, 0));
        }
        /* resizing: the opposite edge stays put, moved edges snap to the 10-unit grid, minimum size 20 */
        r = resize_rect((Rectangle){ 100, 100, 100, 50 }, 1, 1, (Vector2){ 253, 171 });      /* bottom-right */
        CHECK(r.x == 100 && r.y == 100 && r.width == 150 && r.height == 70);
        r = resize_rect((Rectangle){ 100, 100, 100, 50 }, -1, 0, (Vector2){ 63, 999 });      /* left middle: only x changes */
        CHECK(r.x == 60 && r.width == 140 && r.y == 100 && r.height == 50);
        r = resize_rect((Rectangle){ 100, 100, 100, 50 }, -1, -1, (Vector2){ 71, 58 });      /* top-left: right and bottom fixed */
        CHECK(r.x == 70 && r.y == 60 && r.x + r.width == 200 && r.y + r.height == 150);
        r = resize_rect((Rectangle){ 100, 100, 100, 50 }, 0, 1, (Vector2){ 5000, 200 });     /* bottom middle: width untouched */
        CHECK(r.x == 100 && r.width == 100 && r.height == 100);
        r = resize_rect((Rectangle){ 100, 100, 100, 50 }, 0, -1, (Vector2){ -5000, 80 });    /* top middle: x untouched */
        CHECK(r.x == 100 && r.width == 100 && r.y == 80 && r.height == 70);
        r = resize_rect((Rectangle){ 100, 100, 100, 50 }, -1, 0, (Vector2){ 400, 0 });       /* dragged past the other edge: min 20 */
        CHECK(r.width == 20 && r.x + r.width == 200);
        r = resize_rect((Rectangle){ 100, 100, 100, 50 }, 1, 1, (Vector2){ 0, 0 });          /* dragged past the origin: min 20 */
        CHECK(r.x == 100 && r.y == 100 && r.width == 20 && r.height == 20);
        CHECK(handle_cursor(1, 1) == CUR_SE && handle_cursor(-1, -1) == CUR_NW &&         /* each corner gets its OWN direction: */
              handle_cursor(1, -1) == CUR_NE && handle_cursor(-1, 1) == CUR_SW &&         /* bottom corners point down, top corners up */
              handle_cursor(1, 0) == CUR_EW && handle_cursor(-1, 0) == CUR_EW &&
              handle_cursor(0, -1) == CUR_NS && handle_cursor(0, 1) == CUR_NS);
    }

    /* arrow editing: circles at points, a square in the middle (moves the whole arrow), click on the line adds a joint */
    {
        int rl, k;
        RelHit h;
        Pt mid;
        float save_x = cam.x, save_y = cam.y, save_z = cam.zoom;
        clear_all(); nglue = 0; sel_clear();
        cam.x = 0; cam.y = 0; cam.zoom = 1;
        rl = elem_add("Relation", 90, 90, 220, 20, "lt=->", 5);
        parse_pts(&E[rl], "10;10;210;10");                           /* absolute (100,100) -> (300,100) */
        h = rel_hit(&E[rl], (Vector2){ 102, 103 }); CHECK(h.kind == RH_POINT && h.idx == 0);           /* start circle */
        h = rel_hit(&E[rl], (Vector2){ 298, 98 });  CHECK(h.kind == RH_POINT && h.idx == 1);           /* end circle */
        h = rel_hit(&E[rl], (Vector2){ 205, 96 });  CHECK(h.kind == RH_MID);                            /* middle square */
        h = rel_hit(&E[rl], (Vector2){ 150, 104 }); CHECK(h.kind == RH_LINE && h.idx == 0 && fabsf(h.at.x - 150) < 0.01f && fabsf(h.at.y - 100) < 0.01f);
        h = rel_hit(&E[rl], (Vector2){ 150, 130 }); CHECK(h.kind == RH_NONE);                           /* too far from the line */
        mid = rel_mid(&E[rl]); CHECK(mid.x == 200 && mid.y == 100);
        cam.zoom = 2; cam.x = 50; cam.y = 50;                                                           /* hit areas are in SCREEN pixels */
        h = rel_hit(&E[rl], (Vector2){ (100 - 50)*2 + 3, (100 - 50)*2 - 3 }); CHECK(h.kind == RH_POINT && h.idx == 0);
        h = rel_hit(&E[rl], (Vector2){ (150 - 50)*2, (100 - 50)*2 + 4 });      CHECK(h.kind == RH_LINE && fabsf(h.at.x - 150) < 0.01f && fabsf(h.at.y - 100) < 0.01f);
        cam.zoom = 1; cam.x = 0; cam.y = 0;

        /* clicking the line adds a joint at that spot; the rest of the arrow stays where it was */
        CHECK(rel_insert_point(&E[rl], 0, (Pt){ 150, 100 }) && E[rl].npts == 3);
        CHECK(rel_abs_pt(&E[rl], 0).x == 100 && rel_abs_pt(&E[rl], 0).y == 100 && rel_abs_pt(&E[rl], 1).x == 150 &&
              rel_abs_pt(&E[rl], 1).y == 100 && rel_abs_pt(&E[rl], 2).x == 300 && rel_abs_pt(&E[rl], 2).y == 100);
        h = rel_hit(&E[rl], (Vector2){ 151, 99 }); CHECK(h.kind == RH_POINT && h.idx == 1);              /* the new joint has its own circle */
        /* dragging the joint up gives the arrow an angle; the middle square moves to the longest segment */
        {
            Pt a[3];
            a[0] = rel_abs_pt(&E[rl], 0); a[1].x = 150; a[1].y = 60; a[2] = rel_abs_pt(&E[rl], 2);
            rel_set_abs(&E[rl], a, 3);
        }
        CHECK(rel_abs_pt(&E[rl], 1).x == 150 && rel_abs_pt(&E[rl], 1).y == 60);
        mid = rel_mid(&E[rl]); CHECK(mid.x == 225 && mid.y == 80);
        /* a joint can be removed; end points and the last two points cannot */
        CHECK(!rel_remove_point(&E[rl], 0) && !rel_remove_point(&E[rl], 2) && !rel_remove_point(&E[rl], 7));
        CHECK(rel_remove_point(&E[rl], 1) && E[rl].npts == 2);
        CHECK(rel_abs_pt(&E[rl], 0).x == 100 && rel_abs_pt(&E[rl], 1).x == 300 && rel_abs_pt(&E[rl], 1).y == 100);
        CHECK(!rel_remove_point(&E[rl], 1) && !rel_remove_point(&E[rl], 0));
        /* the number of points is bounded */
        for (k = 0; k < 200 && E[rl].npts < REL_MAX_PTS; k++) rel_insert_point(&E[rl], 0, (Pt){ 101 + (float)k*0.5f, 100 });
        CHECK(E[rl].npts == REL_MAX_PTS && !rel_insert_point(&E[rl], 0, (Pt){ 100.2f, 100 }));
        cam.x = save_x; cam.y = save_y; cam.zoom = save_z;
        clear_all();
    }

    /* glued arrows follow a resize from ANY handle (left/top edges move the element's origin) */
    {
        int ba, rr;
        Rectangle nr;
        clear_all(); nglue = 0; sel_clear();
        ba = elem_add("UMLClass", 100, 100, 100, 50, "A", 1);
        rr = elem_add("Relation", 40, 115, 70, 20, "lt=<-", 5);
        parse_pts(&E[rr], "10;10;60;10");                        /* abs (50,125) -> (100,125): ends on A's LEFT edge, mid height */
        E[ba].sel = true;
        glue_build();
        CHECK(nglue == 1 && glue[0].pt == 1 && glue[0].fx == 0 && glue[0].fy == 0.5f);
        nr = resize_rect((Rectangle){ E[ba].x, E[ba].y, E[ba].w, E[ba].h }, -1, -1, (Vector2){ 70, 80 });   /* drag top-left corner */
        E[ba].x = nr.x; E[ba].y = nr.y; E[ba].w = nr.width; E[ba].h = nr.height;
        glue_update(); nglue = 0;
        CHECK(E[ba].x == 70 && E[ba].y == 80 && E[ba].w == 130 && E[ba].h == 70);
        CHECK(E[rr].x + E[rr].pts[1].x == 70 && E[rr].y + E[rr].pts[1].y == 115);                              /* still on the left edge, mid height */
        CHECK(E[rr].x + E[rr].pts[0].x == 50 && E[rr].y + E[rr].pts[0].y == 125);                              /* free end did not move */
        clear_all();
    }

    /* scroll bars: range = diagram + slack joined with the view; thumb size and position follow the view */
    {
        SbAxis ha, va; float ts, tlen, tl = 1280.0f - PANEL_W - SB_W;
        clear_all(); nglue = 0; sel_clear();
        elem_add("UMLClass", 0, 0, 2000, 1000, "Big", 3);
        cam.zoom = 1; cam.x = -100; cam.y = -(float)TB_H - 100;                                   /* view starts at the slack edge */
        sb_axes(1280, 800, &ha, &va);
        CHECK(fabsf(ha.r0 - (-100)) < 0.01f && fabsf(ha.rlen - 2200) < 0.01f && fabsf(ha.vlen - tl) < 0.01f);
        sb_thumb(&ha, tl, &ts, &tlen);
        CHECK(ts == 0 && fabsf(tlen - tl*tl/2200.0f) < 0.5f);                                       /* at the start; size = visible share */
        cam.x = ha.r0 + ha.rlen - ha.vlen;                                                          /* scrolled to the far end */
        sb_axes(1280, 800, &ha, &va); sb_thumb(&ha, tl, &ts, &tlen);
        CHECK(fabsf(ts + tlen - tl) < 0.5f);
        cam.x = 50000;                                                                              /* panned far away: the range grows, a thumb remains */
        sb_axes(1280, 800, &ha, &va); sb_thumb(&ha, tl, &ts, &tlen);
        CHECK(ha.r0 <= -100 && ha.r0 + ha.rlen >= 50000 + ha.vlen - 0.01f && tlen >= SB_MIN_THUMB && fabsf(ts + tlen - tl) < 0.5f);
        cam.zoom = 0.1f; cam.x = -500; cam.y = -500;                                                /* diagram smaller than the view: nothing to scroll */
        sb_axes(1280, 800, &ha, &va); sb_thumb(&ha, tl, &ts, &tlen);
        CHECK(ha.rlen >= ha.vlen && tlen <= tl + 0.01f && tlen >= SB_MIN_THUMB);
        clear_all(); cam.zoom = 1; cam.x = cam.y = 0;
    }

    /* text selection in the editor: model, word movement, deleting, validity */
    {
        int e1, e2, a, b; const char *t = "Hello big_world, x.y\nsecond line";
        clear_all(); nglue = 0; sel_clear();
        e1 = elem_add("UMLClass", 0, 0, 10, 10, t, (int)strlen(t)); e2 = elem_add("UMLClass", 0, 0, 10, 10, "other", 5);
        ed_anchor = -1; ed_pos = 3; ed_focus = true;
        CHECK(!ed_sel(&E[e1], &a, &b));                                                              /* no selection */
        ed_move(&E[e1], 8, true);                                                                    /* Shift+move from 3 to 8 */
        CHECK(ed_sel(&E[e1], &a, &b) && a == 3 && b == 8 && ed_pos == 8);
        ed_move(&E[e1], 1, true);                                                                    /* grows the other way round the same anchor */
        CHECK(ed_sel(&E[e1], &a, &b) && a == 1 && b == 3 && ed_anchor == 3);
        ed_move(&E[e1], 4, false);                                                                   /* a plain move drops it */
        CHECK(!ed_sel(&E[e1], &a, &b) && ed_pos == 4);
        ed_select(&E[e1], 2, 5);
        CHECK(ed_sel(&E[e1], &a, &b) && a == 2 && b == 5);
        ed_pos = 7;                                                                                  /* somebody else moved the cursor: no selection any more */
        CHECK(!ed_sel(&E[e1], &a, &b));
        ed_select(&E[e1], 2, 5); CHECK(!ed_sel(&E[e2], &a, &b));                                     /* it belongs to one element */
        { char *tx = ed_sel_text(&E[e1]); CHECK(tx && !strcmp(tx, "llo")); free(tx); }
        CHECK(ed_del_sel(&E[e1]) && !strcmp(E[e1].text, "He big_world, x.y\nsecond line") && ed_pos == 2 && E[e1].tlen == (int)strlen(E[e1].text));
        CHECK(!ed_del_sel(&E[e1]));                                                                  /* nothing selected: nothing removed */
        text_set(&E[e1], t, (int)strlen(t));
        ed_word_range(&E[e1], 7, &a, &b); CHECK(a == 6 && b == 15);                                   /* "big_world": _ belongs to a word */
        ed_word_range(&E[e1], 15, &a, &b); CHECK(a == 15 && b == 16);                                 /* the comma */
        ed_word_range(&E[e1], 16, &a, &b); CHECK(a == 16 && b == 17);                                 /* the blank */
        ed_word_range(&E[e1], 20, &a, &b); CHECK(a == 19 && b == 20);                                 /* on the line break: the word before it */
        ed_word_range(&E[e1], 22, &a, &b); CHECK(a == 21 && b == 27);                                 /* "second" on the next line */
        CHECK(ed_word_right(&E[e1], 0) == 6 && ed_word_right(&E[e1], 6) == 15 && ed_word_right(&E[e1], 15) == 17);   /* skips the run and the blanks after it */
        CHECK(ed_word_left(&E[e1], 15) == 6 && ed_word_left(&E[e1], 6) == 0 && ed_word_left(&E[e1], 17) == 15);
        CHECK(ed_prev_char(&E[e1], 0) == 0 && ed_next_char(&E[e1], E[e1].tlen) == E[e1].tlen);
        text_set(&E[e1], "a\xc3\xa4" "b", 4);                                                         /* UTF-8: moves by characters */
        CHECK(ed_next_char(&E[e1], 1) == 3 && ed_prev_char(&E[e1], 3) == 1);
        ed_anchor = -1; ed_focus = false; ed_pos = 0;
        clear_all();
    }

    /* a file saved by UMLet at another zoom level (here 20 %): x y w h are zoomed, the points of a relation are NOT */
    {
        const char *z2 = "<diagram program=\"umlet\" version=\"15.1\"><zoom_level>2</zoom_level>"
            "<element><id>UMLClass</id><coordinates><x>100</x><y>50</y><w>20</w><h>10</h></coordinates><panel_attributes>A</panel_attributes><additional_attributes/></element>"
            "<element><id>Relation</id><coordinates><x>40</x><y>30</y><w>46</w><h>20</h></coordinates><panel_attributes>lt=-></panel_attributes><additional_attributes>10;10;10;80</additional_attributes></element></diagram>";
        int ra;
        clear_all(); nglue = 0; sel_clear();
        CHECK(uxf_parse(z2, 0, 0, false) == 2);
        ra = E[1].kind == K_REL ? 1 : 0;
        CHECK(E[0].x == 500 && E[0].y == 250 && E[0].w == 100 && E[0].h == 50);                      /* zoomed back to 100 % */
        CHECK(E[ra].x == 200 && E[ra].y == 150 && E[ra].w == 230 && E[ra].h == 100);
        CHECK(E[ra].npts == 2 && E[ra].pts[0].x == 10 && E[ra].pts[0].y == 10 && E[ra].pts[1].x == 10 && E[ra].pts[1].y == 80);   /* points as written */
        clear_all();
    }

    /* valign / halign: defaults per shape, explicit values, and the vertical start of the text block */
    {
        int c, st, bx; const char *t;
        clear_all(); nglue = 0; sel_clear();
        t = "S"; st = elem_add("UMLState", 0, 0, 100, 60, t, 1); parse_style(&E[st]);
        CHECK(E[st].valign == 1 && E[st].halign == 1);                                              /* states: centered both ways */
        t = "C"; c = elem_add("UMLClass", 0, 0, 100, 60, t, 1); parse_style(&E[c]);
        CHECK(E[c].valign == 0 && E[c].halign == 0);                                                /* classes: top-left */
        t = "N"; bx = elem_add("UMLNote", 0, 0, 100, 60, t, 1); parse_style(&E[bx]);
        CHECK(E[bx].valign == 0 && E[bx].halign == 0);
        CHECK(!E[st].halign_set);
        t = "S\nhalign=center"; text_set(&E[st], t, (int)strlen(t)); parse_style(&E[st]);
        CHECK(E[st].halign_set && E[st].halign == 1);                                               /* explicit: holds after the separators too */
        t = "S\nvalign=top\nhalign=left"; text_set(&E[st], t, (int)strlen(t)); parse_style(&E[st]);
        CHECK(E[st].valign == 0 && E[st].halign == 0 && E[st].nln == 1);                            /* the lines are properties, not text */
        t = "S\nvalign=bottom\nhalign=right"; text_set(&E[st], t, (int)strlen(t)); parse_style(&E[st]);
        CHECK(E[st].valign == 2 && E[st].halign == 2);
        t = "C\nvalign=center"; text_set(&E[c], t, (int)strlen(t)); parse_style(&E[c]);
        CHECK(E[c].valign == 1 && E[c].halign == 0);                                                /* works on any element */
        t = "C\nvalign=sideways"; text_set(&E[c], t, (int)strlen(t)); parse_style(&E[c]);
        CHECK(E[c].valign == 0);                                                                    /* unknown value: ignored */
        CHECK(fabsf(text_block_top(0, 100, 60, 30, 1) - 105.5f) < 0.01f);
        CHECK(fabsf(text_block_top(1, 100, 60, 30, 1) - 115.0f) < 0.01f);
        CHECK(fabsf(text_block_top(2, 100, 60, 30, 1) - (100 + 60 - 30 - (LINE_H - 3)/4)) < 0.01f);
        CHECK(fabsf(text_block_top(2, 100, 60, 30, 2) - (100 + 60 - 30 - (LINE_H - 3)/2)) < 0.01f);   /* scales with the zoom */
        clear_all();
    }

    /* arrow end texts (m1 m2 r1 r2) and their parsing, placed by UMLet's formulas */
    {
        int r; float tx, ty; const float H = TEXT_HMAX, S = TEXT_HSP;
        const char *t = "lt=->\nm1=1..*\nm2=0..1 \nr1=role\nr2=a\\nb\nm1pos=3,-2\nr2pos=-4,5\ncpos=7,8\ncbase=ru\nmiddle";
        clear_all(); nglue = 0; sel_clear();
        r = elem_add("Relation", 0, 0, 100, 10, t, (int)strlen(t)); parse_pts(&E[r], "0;0;100;0"); parse_style(&E[r]);
        CHECK(E[r].nln == 1 && !strncmp(E[r].text + E[r].ln[0].off, "middle", 6));                    /* only the middle text is a text line */
        CHECK(E[r].etx_len[0] == 4 && !strncmp(E[r].text + E[r].etx_off[0], "1..*", 4) && E[r].etx_len[1] == 5);
        CHECK(E[r].etx_len[2] == 4 && E[r].etx_len[3] == 4 && !strncmp(E[r].text + E[r].etx_off[3], "a\\nb", 4));
        CHECK(E[r].epx[0] == 3 && E[r].epy[0] == -2 && E[r].epx[3] == -4 && E[r].epy[3] == 5 && E[r].epx[4] == 7 && E[r].epy[4] == 8);
        CHECK(E[r].cbase == (4 | 1));
        /* horizontal arrow going right, (0,0) -> (100,0): m1 sits 4 right of the point 15 along, below the line; r1 above it */
        {   const char *t2 = "lt=->\nm1=1..*\nm2=0..1\nr1=role\nr2=x"; text_set(&E[r], t2, (int)strlen(t2)); parse_style(&E[r]); }    /* no displacements below */
        CHECK(end_text_pos(&E[r], 0, 0, 1, 30, &tx, &ty) && fabsf(tx - 19) < 0.01f && fabsf(ty - (H + 1)) < 0.01f);
        CHECK(end_text_pos(&E[r], 2, 0, 1, 30, &tx, &ty) && fabsf(tx - 19) < 0.01f && fabsf(ty - (H + 1 - H - 5)) < 0.01f);
        /* the arrow end: right-aligned 5 before the point 15 from the end (x = 85 - w - 5), below for messages, above for roles */
        CHECK(end_text_pos(&E[r], 1, 0, 1, 30, &tx, &ty) && fabsf(tx - (85 - 30 - 5)) < 0.01f && fabsf(ty - (H + 1)) < 0.01f);
        CHECK(end_text_pos(&E[r], 3, 1, 2, 30, &tx, &ty) && fabsf(ty - (H + H + 1 - 2*H - 5)) < 0.01f);   /* second of two role lines */
        /* vertical arrow going down, (0,0) -> (0,100): the start faces up, text to the right and below the point 15 along */
        parse_pts(&E[r], "0;0;0;100"); parse_style(&E[r]);
        CHECK(end_text_pos(&E[r], 0, 0, 1, 30, &tx, &ty) && fabsf(tx - 4) < 0.01f && fabsf(ty - (15 + H + 1)) < 0.01f);
        CHECK(end_text_pos(&E[r], 2, 0, 1, 30, &tx, &ty) && fabsf(ty - (15 + H + 1 + S)) < 0.01f);           /* roles one line further in */
        CHECK(end_text_pos(&E[r], 1, 0, 1, 30, &tx, &ty) && fabsf(tx - 4) < 0.01f && fabsf(ty - (85 + H - H - 1)) < 0.01f);   /* the end: block above the point */
        CHECK(end_text_pos(&E[r], 3, 0, 1, 30, &tx, &ty) && fabsf(ty - (85 + H - H - 1 - S)) < 0.01f);
        /* arrow going up, (0,100) -> (0,0): start faces down */
        parse_pts(&E[r], "0;100;0;0"); parse_style(&E[r]);
        CHECK(end_text_pos(&E[r], 0, 0, 1, 30, &tx, &ty) && fabsf(ty - (100 - 15 + H - H - 1)) < 0.01f);
        /* leftwards arrow, (100,0) -> (0,0): start faces right: text right-aligned before the point */
        parse_pts(&E[r], "100;0;0;0"); parse_style(&E[r]);
        CHECK(end_text_pos(&E[r], 0, 0, 1, 30, &tx, &ty) && fabsf(tx - (85 - 30 - 5)) < 0.01f);
        clear_all(); cam.zoom = 1; cam.x = cam.y = 0;
    }

    /* right-click layer menu: edits the layer= line of the element text */
    {
        {   int z = elem_add("UMLClass", 0, 0, 10, 10, "A\nB", 4);                                  /* length including the NUL: no NUL stays in the text */
            CHECK(E[z].tlen == 3 && strlen(E[z].text) == 3); clear_all(); }
        int d, rl; const char *t1 = "A\n--\nx", *t2 = "A\nlayer=3\n--\nx";
        clear_all(); nglue = 0; sel_clear();
        d = elem_add("UMLClass", 0, 0, 100, 50, t1, (int)strlen(t1)); parse_style(&E[d]);
        CHECK(E[d].layer == 0 && E[d].nln == 3);
        layer_shift(0); CHECK(E[d].layer == 0);                                                    /* nothing selected: nothing happens */
        E[d].sel = true;
        layer_shift(1);
        parse_style(&E[d]);
        CHECK(!strcmp(E[d].text, "A\n--\nx\nlayer=1") && E[d].layer == 1 && E[d].nln == 3);        /* appended; no visible text line added */
        layer_shift(1); parse_style(&E[d]);
        CHECK(!strcmp(E[d].text, "A\n--\nx\nlayer=2") && E[d].layer == 2);                          /* replaced, not repeated */
        layer_shift(-1); layer_shift(-1); layer_shift(-1); parse_style(&E[d]);
        CHECK(E[d].layer == -1 && strstr(E[d].text, "layer=-1") && !strstr(E[d].text, "layer=0"));  /* below the default layer */
        text_set(&E[d], t2, (int)strlen(t2)); parse_style(&E[d]); CHECK(E[d].layer == 3);
        layer_shift(-3); parse_style(&E[d]);
        CHECK(!strcmp(E[d].text, "A\nlayer=0\n--\nx") && E[d].layer == 0);                          /* replaced in place */
        {   const char *t3 = "A\nlayer=1\nlayer=2\nx\n"; text_set(&E[d], t3, (int)strlen(t3));
            layer_shift(1); parse_style(&E[d]);
            CHECK(!strcmp(E[d].text, "A\nlayer=3\nx\n") && E[d].layer == 3); }                       /* a repeated line is dropped (UMLet uses the last: 2 -> 3) */
        text_set(&E[d], "", 0); layer_shift(2); CHECK(!strcmp(E[d].text, "layer=2"));                /* empty text: just the line */
        rl = elem_add("Relation", 0, 100, 50, 20, "lt=->", 5); parse_pts(&E[rl], "0;10;50;10"); parse_style(&E[rl]);
        CHECK(E[rl].layer == 1);
        sel_clear(); E[rl].sel = true; layer_shift(1); parse_style(&E[rl]);
        CHECK(E[rl].layer == 2 && strstr(E[rl].text, "layer=2"));                                    /* arrows start at layer 1 */
        sel_clear(); E[d].sel = E[rl].sel = true; layer_shift(-1); parse_style(&E[d]); parse_style(&E[rl]);
        CHECK(E[d].layer == 1 && E[rl].layer == 1);                                                  /* the whole selection moves together */
        clear_all();
    }

    /* inline formatting: only WHOLE lines, nested, like UMLet */
    {
        int d;
        {   const char *mk = "/*x*/\n_u_\n*b*\n/i/\na * b\nchar *p\n**\n//c\n_*/all/*_\n* x\n*x *";
            d = elem_add("UMLClass", 0, 0, 10, 10, mk, (int)strlen(mk)); parse_style(&E[d]); }
        CHECK(E[d].nln == 10);                                                                    /* "//c" is a comment line */
        CHECK(E[d].ln[0].bold && E[d].ln[0].italic && !E[d].ln[0].underline && E[d].ln[0].len == 1 && E[d].text[E[d].ln[0].off] == 'x');   /* slash-star-x-star-slash = italic + bold */
        CHECK(E[d].ln[1].underline && !E[d].ln[1].bold && E[d].ln[1].len == 1);
        CHECK(E[d].ln[2].bold && !E[d].ln[2].italic && E[d].ln[2].len == 1);
        CHECK(E[d].ln[3].italic && !E[d].ln[3].bold && E[d].ln[3].len == 1);
        CHECK(!E[d].ln[4].bold && !E[d].ln[4].italic && E[d].ln[4].len == 5);                       /* "a * b": markers in the middle are text */
        CHECK(!E[d].ln[5].bold && E[d].ln[5].len == 7);                                            /* "char *p" */
        CHECK(!E[d].ln[6].bold && E[d].ln[6].len == 2);                                            /* "**" has nothing between the markers */
        CHECK(E[d].ln[7].underline && E[d].ln[7].bold && E[d].ln[7].italic && E[d].ln[7].len == 3);   /* all three, nested */
        CHECK(!E[d].ln[8].bold && E[d].ln[8].len == 3);                                            /* "* x" does not end with a marker */
        CHECK(E[d].ln[9].bold && E[d].ln[9].len == 2);                                             /* "*x *" starts and ends with one: bold "x " */
        clear_all();
    }

    /* UMLet colours, transparency, layers and stacking */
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
        CHECK(uxf_parse(xml, 0, 0, false) == 4);
        a = 0; b = 1; c = 2; r = 3;
        ensure_order();
        CHECK(E[a].layer == 0 && E[b].layer == -1 && E[r].layer == 1);                                 /* arrows default to layer 1 */
        CHECK(nord == 4 && ord[0] == b && ord[1] == c && ord[2] == a && ord[3] == r);                  /* layer -1; layer 0: C below A (A listed first = on top); arrow on top */
        CHECK(E[a].z > E[b].z && E[b].z > E[c].z && E[c].z > E[r].z);                                  /* first in the file = highest z */
        CHECK(hit_test((Vector2){ 50, 80 }) == a);                                                     /* the top-most element is picked */
        CHECK(hit_test((Vector2){ 50, 10 }) == r);                                                     /* the arrow is above the boxes */
        {   /* UMLet's pick rule: highest layer, then the smallest element, then the one on top */
            int sm = elem_add("UMLClass", 20, 40, 10, 10, "small", 5), big;
            ensure_order();
            CHECK(hit_test((Vector2){ 25, 45 }) == sm);                                                  /* a small element on big ones: the small one, though it is below A in the list */
            E[sm].z = 0;                                                                                  /* ...whatever its stacking */
            CHECK(hit_test((Vector2){ 25, 45 }) == sm && hit_test((Vector2){ 80, 80 }) == a);
            text_set(&E[a], "A\nlayer=0", 9); parse_style(&E[a]);
            text_set(&E[sm], "small\nlayer=-2", 14); parse_style(&E[sm]); touch();
            big = hit_test((Vector2){ 25, 45 });
            CHECK(big == a);                                                                              /* a higher layer beats size */
            text_set(&E[sm], "small", 5); parse_style(&E[sm]); touch();
            CHECK(hit_test((Vector2){ 25, 45 }) == sm);
            E[sm].sel = true;                                                                             /* an arrow that is the only selected one keeps the click */
            E[sm].sel = false; E[r].sel = true;
            CHECK(hit_test((Vector2){ 50, 10 }) == r);
            sel_clear();
            text_set(&E[a], "A", 1); parse_style(&E[a]);
            elem_free(&E[sm]); memmove(&E[sm], &E[sm + 1], (size_t)(nE - sm - 1)*sizeof(Elem)); nE--; touch(); ensure_order();
        }
        d = elem_add("UMLClass", 0, 0, 100, 100, "D", 1);                                              /* a new element goes on top of its layer */
        ensure_order();
        CHECK(ord[nord - 2] == d && ord[nord - 1] == r && hit_test((Vector2){ 50, 80 }) == d);
        out = uxf_to_string(false).s;
        CHECK(strstr(out, ">D<") && strstr(out, ">A<") && strstr(out, ">B") && strstr(out, ">C<"));
        CHECK(strstr(out, ">D<") < strstr(out, ">A<") && strstr(out, ">A<") < strstr(out, ">C<"));       /* saved top-first, like UMLet */
        free(out);
        sel_clear(); E[a].sel = true; E[c].sel = true;                                                 /* copies keep the stacking of the originals */
        k = nE;
        duplicate_selected();
        CHECK(nE == k + 2);
        {   int ca2 = -1, cc2 = -1, i;
            for (i = k; i < nE; i++) { if (!strcmp(E[i].text, "A")) ca2 = i; if (!strcmp(E[i].text, "C")) cc2 = i; }
            CHECK(ca2 > 0 && cc2 > 0 && E[ca2].z > E[cc2].z && E[ca2].z > E[d].z);
        }
        undo_reset(); k = (int)E[a].z; E[a].x = 5; touch(); undo_commit(UC_ACTION, 1);
        do_undo(2); do_redo(3);
        CHECK((int)E[a].z == k);                                                                       /* stacking survives undo/redo */
        clear_all();

        /* colours: UMLet's names (case/underscore-insensitive) and its alpha rules */
        d = elem_add("UMLClass", 0, 0, 10, 10, "bg=light_gray", 13); parse_style(&E[d]);
        CHECK(E[d].hasbg && E[d].bg.r == 200 && E[d].bg.g == 200 && E[d].bg.a == 125);                  /* alone: alpha 125/255 */
        d = elem_add("UMLClass", 0, 0, 10, 10, "bg=lightGray", 12); parse_style(&E[d]);
        CHECK(E[d].bg.r == 200 && E[d].bg.a == 125);
        d = elem_add("UMLClass", 0, 0, 10, 10, "bg=white\ntransparency=0", 23); parse_style(&E[d]);
        CHECK(E[d].hasbg && E[d].bg.r == 255 && E[d].bg.a == 255);                                      /* transparency=0: opaque */
        d = elem_add("UMLClass", 0, 0, 10, 10, "transparency=0", 14); parse_style(&E[d]);
        CHECK(E[d].hasbg && E[d].bg.r == 255 && E[d].bg.b == 255 && E[d].bg.a == 255);                  /* ...even with no bg=: opaque white */
        d = elem_add("UMLClass", 0, 0, 10, 10, "transparency=50\nbg=red", 22); parse_style(&E[d]);
        CHECK(E[d].bg.r == 255 && E[d].bg.g == 0 && E[d].bg.a == 127);                                  /* order of the two lines does not matter */
        d = elem_add("UMLClass", 0, 0, 10, 10, "bg=red\ntransparency=50", 22); parse_style(&E[d]);
        CHECK(E[d].bg.a == 127);
        d = elem_add("UMLClass", 0, 0, 10, 10, "bg=red\ntransparency=100", 23); parse_style(&E[d]);
        CHECK(!E[d].hasbg);                                                                             /* 100 %: fully transparent */
        d = elem_add("UMLClass", 0, 0, 10, 10, "bg=nonsense", 11); parse_style(&E[d]);
        CHECK(!E[d].hasbg);                                                                             /* unknown colour: default */
        d = elem_add("UMLClass", 0, 0, 10, 10, "bg=#ff8000", 10); parse_style(&E[d]);
        CHECK(E[d].bg.r == 255 && E[d].bg.g == 128 && E[d].bg.b == 0 && E[d].bg.a == 125);
        d = elem_add("UMLClass", 0, 0, 10, 10, "fg=dark_gray\nlayer=-2", 21); parse_style(&E[d]);
        CHECK(E[d].fg.r == 70 && E[d].layer == -2);
        d = elem_add("UMLClass", 0, 0, 10, 10, "bg=orange", 9); parse_style(&E[d]);
        CHECK(E[d].bg.g == 165);                                                                        /* UMLet's orange, not (255,200,0) */
        clear_all();
    }

    /* ---- file dialog: paths, listing, accept rules, and the unsaved-changes / overwrite flows (real temp folders) ---- */
    {
        char o[1024], cwd[1024], f[1100], pa[1100], pb[1100], base[1024];
        const char *B = "dlg_selftest_tmp";
        int r, i, idx_sub = -1, idx_a = -1, n_before;
        cwd_slashes(cwd, sizeof cwd);
        path_resolve(base, sizeof base, cwd, B);                      /* absolute: typed relative paths are relative to the dialog folder */

        path_resolve(o, sizeof o, "/home/u/dir", "sub/../x.uxf");   CHECK(!strcmp(o, "/home/u/dir/x.uxf"));
        path_resolve(o, sizeof o, "/a/b", "/c/./d//e/..");           CHECK(!strcmp(o, "/c/d"));
        path_resolve(o, sizeof o, "/a/b", "..");                     CHECK(!strcmp(o, "/a"));
        path_resolve(o, sizeof o, "/", "..");                        CHECK(!strcmp(o, "/"));
        path_resolve(o, sizeof o, "/a", "../../..");                 CHECK(!strcmp(o, "/"));
        path_resolve(o, sizeof o, "/x", "C:\\Users\\me\\d.uxf");     CHECK(!strcmp(o, "C:/Users/me/d.uxf"));
        path_resolve(o, sizeof o, "C:/a", "../..");                  CHECK(!strcmp(o, "C:/"));
        path_join(o, sizeof o, "/a", "b");                           CHECK(!strcmp(o, "/a/b"));
        path_join(o, sizeof o, "/", "b");                            CHECK(!strcmp(o, "/b"));
        path_join(o, 6, "/abcdef", "gh");                            CHECK(strlen(o) == 5);                 /* never overflows */
        CHECK(dlg_clean_name("foo", o, sizeof o) && !strcmp(o, "foo.uxf"));
        CHECK(dlg_clean_name("Foo.UXF", o, sizeof o) && !strcmp(o, "Foo.UXF"));                           /* extension kept as typed */
        CHECK(dlg_clean_name("  a b  ", o, sizeof o) && !strcmp(o, "a b.uxf"));
        CHECK(!dlg_clean_name("", o, sizeof o) && !dlg_clean_name("   ", o, sizeof o) && !dlg_clean_name("..", o, sizeof o) &&
              !dlg_clean_name("a/b", o, sizeof o) && !dlg_clean_name("a\\b", o, sizeof o) && !dlg_clean_name("a:b", o, sizeof o) &&
              !dlg_clean_name("x?", o, sizeof o) && !dlg_clean_name("a|b", o, sizeof o));
        {   char longname[400]; memset(longname, 'x', 300); longname[300] = 0; CHECK(!dlg_clean_name(longname, o, sizeof o)); }

        /* a folder with: folders, .uxf files in mixed case, a hidden file, a non-.uxf file, and a FOLDER named like a diagram */
        snprintf(f, sizeof f, "%s/adir", B); MakeDirectory(f);
        snprintf(f, sizeof f, "%s/Zdir", B); MakeDirectory(f);
        snprintf(f, sizeof f, "%s/sub1", B); MakeDirectory(f);
        snprintf(f, sizeof f, "%s/weird.uxf", B); MakeDirectory(f);
        snprintf(f, sizeof f, "%s/A.uxf", B); put_file(f, "<diagram program=\"umlet\"><zoom_level>10</zoom_level></diagram>");
        snprintf(f, sizeof f, "%s/b.uxf", B); put_file(f, "<diagram program=\"umlet\"><zoom_level>10</zoom_level><element><id>UMLClass</id><coordinates><x>0</x><y>0</y><w>100</w><h>50</h></coordinates><panel_attributes>FromFile</panel_attributes><additional_attributes/></element></diagram>");
        snprintf(f, sizeof f, "%s/c.txt", B); put_file(f, "not a diagram");
        snprintf(f, sizeof f, "%s/.hidden.uxf", B); put_file(f, "hidden");
        snprintf(f, sizeof f, "%s/bad.uxf", B); put_file(f, "this is not a diagram");
        snprintf(f, sizeof f, "%s/sub1/inner.uxf", B); put_file(f, "<diagram></diagram>");

        dlg.mode = DLG_OPEN; dlg.dir[0] = 0; last_dir[0] = 0; cur_path[0] = 0;
        CHECK(dlg_set_dir(base) && dlg.nent == 8);
        CHECK(!strcmp(dlg.ent[0].name, "..") && dlg.ent[0].dir);                                           /* parent first */
        CHECK(!strcmp(dlg.ent[1].name, "adir") && !strcmp(dlg.ent[2].name, "sub1") && !strcmp(dlg.ent[3].name, "weird.uxf") &&
              !strcmp(dlg.ent[4].name, "Zdir") && dlg.ent[1].dir && dlg.ent[4].dir);                       /* folders, case-insensitive */
        CHECK(!strcmp(dlg.ent[5].name, "A.uxf") && !strcmp(dlg.ent[6].name, "b.uxf") && !strcmp(dlg.ent[7].name, "bad.uxf") &&
              !dlg.ent[5].dir);                                                                            /* then files; no c.txt / hidden */
        for (i = 0; i < dlg.nent; i++) { if (!strcmp(dlg.ent[i].name, "sub1")) idx_sub = i; if (!strcmp(dlg.ent[i].name, "A.uxf")) idx_a = i; }
        for (i = 0; i < dlg.nent; i++) CHECK((strcmp(dlg.ent[i].name, "c.txt") && dlg.ent[i].name[0] != '.') || !strcmp(dlg.ent[i].name, ".."));   /* no other files, nothing hidden */
        CHECK(idx_sub > 0 && idx_a > 0);
        CHECK(!dlg_set_dir("no_such_folder_xyz") && dlg.err[0] && strstr(dlg.dir, B));                      /* bad folder: stays, with an error */
        CHECK(dlg_set_dir(base));

        CHECK(!dlg_activate(idx_sub, o, sizeof o) && strstr(dlg.dir, "/sub1") && dlg.nent == 2 && !strcmp(dlg.ent[1].name, "inner.uxf"));
        CHECK(!dlg_activate(0, o, sizeof o) && strstr(dlg.dir, B) && !strstr(dlg.dir, "/sub1"));            /* ".." goes back up */
        CHECK(dlg_activate(idx_a, o, sizeof o) && strstr(o, "/A.uxf") != NULL);                            /* a file returns its path */

        /* Open: typed names, clicked names, folders */
        dlg.mode = DLG_OPEN; dlg.sel = -1;
        snprintf(dlg.name, sizeof dlg.name, "b");        r = dlg_accept(o, sizeof o); CHECK(r == DR_OPEN && strstr(o, "/b.uxf"));    /* extension is optional */
        snprintf(dlg.name, sizeof dlg.name, "A.uxf");    r = dlg_accept(o, sizeof o); CHECK(r == DR_OPEN && strstr(o, "/A.uxf"));
        snprintf(dlg.name, sizeof dlg.name, "zzz");      r = dlg_accept(o, sizeof o); CHECK(r == DR_NONE && dlg.err[0]);
        snprintf(dlg.name, sizeof dlg.name, "adir");     r = dlg_accept(o, sizeof o); CHECK(r == DR_NONE && strstr(dlg.dir, "/adir"));  /* a folder name enters it */
        CHECK(dlg_set_dir(base));
        dlg.name[0] = 0; dlg.sel = -1;                   r = dlg_accept(o, sizeof o); CHECK(r == DR_NONE && dlg.err[0]);                /* nothing chosen */
        dlg_select(idx_a); CHECK(!strcmp(dlg.name, "A.uxf"));                                                                           /* a click fills the name */

        /* Save As: names are cleaned, existing files need confirmation, folders and bad names are refused */
        dlg.mode = DLG_SAVE;
        snprintf(dlg.name, sizeof dlg.name, "newfile");  r = dlg_accept(o, sizeof o); CHECK(r == DR_SAVE && strstr(o, "/newfile.uxf"));
        snprintf(dlg.name, sizeof dlg.name, "A");        r = dlg_accept(o, sizeof o); CHECK(r == DR_CONFIRM && strstr(o, "/A.uxf"));
        snprintf(dlg.name, sizeof dlg.name, "weird");    r = dlg_accept(o, sizeof o); CHECK(r == DR_NONE && dlg.err[0]);                 /* a FOLDER weird.uxf exists */
        snprintf(dlg.name, sizeof dlg.name, "a/b");      r = dlg_accept(o, sizeof o); CHECK(r == DR_NONE && dlg.err[0]);
        snprintf(dlg.name, sizeof dlg.name, "%s", "");   r = dlg_accept(o, sizeof o); CHECK(r == DR_NONE && dlg.err[0]);

        /* tabs: every diagram has its own; unsaved changes are asked about only when a tab is closed or the program quits */
        clear_all(); nglue = 0; sel_clear(); mbox.kind = MSG_NONE; quit_now = false; cur_path[0] = 0;
        elem_add("UMLClass", 0, 0, 100, 50, "X", 1); elem_add("UMLClass", 200, 0, 100, 50, "Y", 1);
        undo_reset();
        CHECK(ntabs == 1 && cur_tab == 0);
        request_action(AFTER_NEW, NULL);                                                                   /* New: a new tab, nothing asked, nothing lost */
        CHECK(mbox.kind == MSG_NONE && ntabs == 2 && cur_tab == 1 && nE == 0 && !modified);
        elem_add("UMLClass", 0, 0, 100, 50, "Z", 1); touch();
        tab_switch(0);
        CHECK(cur_tab == 0 && nE == 2 && !modified && !strcmp(E[0].text, "X"));                             /* the first diagram is as it was left */
        tab_switch(1);
        CHECK(nE == 1 && modified && tab_is_modified(1) && !tab_is_modified(0) && !strcmp(E[0].text, "Z"));
        {   char l[300];
            tab_label(1, l, sizeof l); CHECK(!strcmp(l, "untitled *"));                                     /* unsaved changes: an asterisk */
            tab_label(0, l, sizeof l); CHECK(!strcmp(l, "untitled"));
        }
        request_action(AFTER_CLOSE_TAB, NULL);                                                              /* closing a modified tab asks */
        CHECK(mbox.kind == MSG_UNSAVED && ntabs == 2);
        msg_choose(MB_CANCEL, 0);
        CHECK(mbox.kind == MSG_NONE && ntabs == 2 && nE == 1 && modified);
        request_action(AFTER_CLOSE_TAB, NULL);
        msg_choose(MB_SECOND, 0);                                                                           /* Discard */
        CHECK(mbox.kind == MSG_NONE && ntabs == 1 && cur_tab == 0 && nE == 2 && !modified);
        request_action(AFTER_CLOSE_TAB, NULL);                                                              /* unmodified: no question; the last tab becomes empty */
        CHECK(mbox.kind == MSG_NONE && ntabs == 1 && nE == 0 && !modified && cur_path[0] == 0);

        snprintf(pa, sizeof pa, "%s/cur.uxf", B); snprintf(pb, sizeof pb, "%s/b.uxf", B);
        elem_add("UMLClass", 0, 0, 100, 50, "Edited", 6); undo_reset(); snprintf(cur_path, sizeof cur_path, "%.1023s", pa); touch();
        request_action(AFTER_OPEN_PATH, pb);                                                                /* Open: a new tab, the modified one stays as it is */
        CHECK(mbox.kind == MSG_NONE && ntabs == 2 && cur_tab == 1 && nE == 1 && !strcmp(E[0].text, "FromFile") && !modified && strstr(cur_path, "/b.uxf"));
        CHECK(tab_is_modified(0) && !strcmp(tabs[0].path, pa));
        tab_switch(0);
        request_action(AFTER_OPEN_PATH, pb);                                                                /* already open: that tab is shown */
        CHECK(ntabs == 2 && cur_tab == 1 && strstr(cur_path, "/b.uxf"));
        tab_switch(0);
        request_action(AFTER_QUIT, NULL);                                                                   /* the modified tab is shown and asked about */
        CHECK(mbox.kind == MSG_UNSAVED && !quit_now && cur_tab == 0);
        msg_choose(MB_FIRST, 0);                                                                            /* Save (it has a name): saved, quitting goes on */
        CHECK(FileExists(pa) && quit_now && mbox.kind == MSG_NONE && !tab_is_modified(0));
        quit_now = false;
        while (ntabs > 1) tab_remove_current();

        clear_all(); cur_path[0] = 0; elem_add("UMLClass", 0, 0, 100, 50, "NoName", 6); undo_reset(); touch();
        request_action(AFTER_QUIT, NULL);                                                                   /* "Save" without a name: Save As, then quit */
        CHECK(mbox.kind == MSG_UNSAVED && !quit_now);
        msg_choose(MB_FIRST, 0);
        CHECK(dlg.mode == DLG_SAVE && dlg.after == AFTER_QUIT && !quit_now);
        snprintf(dlg.name, sizeof dlg.name, "q"); r = dlg_accept(o, sizeof o); CHECK(r == DR_SAVE);
        CHECK(dlg_commit_save(o, 0) && FileExists(o) && quit_now && dlg.mode == DLG_NONE && !modified);
        quit_now = false;
        request_action(AFTER_QUIT, NULL);                                                                   /* saved: quitting needs no question */
        CHECK(quit_now && mbox.kind == MSG_NONE);
        quit_now = false;
        touch(); request_action(AFTER_QUIT, NULL);                                                          /* closing a modified diagram asks first */
        CHECK(mbox.kind == MSG_UNSAVED && !quit_now);
        msg_choose(MB_CANCEL, 0);
        CHECK(!quit_now && mbox.kind == MSG_NONE);
        tab_add_empty(); elem_add("UMLClass", 0, 0, 100, 50, "Second", 6); touch();                           /* two modified diagrams: each is asked about */
        request_action(AFTER_QUIT, NULL);
        CHECK(mbox.kind == MSG_UNSAVED && cur_tab == 0 && !quit_now);
        msg_choose(MB_SECOND, 0);                                                                           /* Discard the first: it is closed, the second is asked */
        CHECK(mbox.kind == MSG_UNSAVED && ntabs == 1 && !strcmp(E[0].text, "Second") && !quit_now);
        msg_choose(MB_CANCEL, 0);
        CHECK(mbox.kind == MSG_NONE && !quit_now && ntabs == 1 && modified);
        modified = false;

        /* overwriting asks; the default (Enter) is never "Replace" - here: the logic only */
        snprintf(pa, sizeof pa, "%s/A.uxf", B);
        dlg.mode = DLG_SAVE; dlg.after = AFTER_NONE; dlg.after_path[0] = 0;
        r = DR_CONFIRM; dlg_apply(r, pa, 0);
        CHECK(mbox.kind == MSG_OVERWRITE && strstr(mbox.text, "A.uxf"));
        msg_choose(MB_CANCEL, 0);
        CHECK(mbox.kind == MSG_NONE && dlg.mode == DLG_SAVE && GetFileLength(pa) < 100);                   /* declined: file untouched, dialog still open */
        dlg_apply(r, pa, 0); msg_choose(MB_FIRST, 0);
        CHECK(mbox.kind == MSG_NONE && dlg.mode == DLG_NONE && GetFileLength(pa) > 100);                   /* confirmed: file written, dialog closed */

        /* opening something that is not a diagram: error box, document untouched */
        n_before = nE;
        snprintf(pa, sizeof pa, "%s/bad.uxf", B);
        CHECK(!doc_open(pa) && mbox.kind == MSG_ERROR && nE == n_before);
        mbox.kind = MSG_NONE;
        CHECK(!doc_open("no/such/file.uxf") && mbox.kind == MSG_ERROR);
        mbox.kind = MSG_NONE;
        snprintf(pa, sizeof pa, "%s/b.uxf", B);
        CHECK(doc_open(pa) && nE == 1 && !strcmp(E[0].text, "FromFile") && !modified && !can_undo());       /* history starts fresh */

        /* clean up */
        while (ntabs > 1) tab_remove_current();
        clear_all(); cur_path[0] = 0; modified = false; dlg.mode = DLG_NONE; last_dir[0] = 0; dlg.dir[0] = 0; free(dlg.ent); dlg.ent = NULL; dlg.nent = dlg.capent = 0;
        {   static const char *junk[] = { "A.uxf", "b.uxf", "c.txt", ".hidden.uxf", "bad.uxf", "cur.uxf", "q.uxf", "newfile.uxf", "sub1/inner.uxf" };
            for (i = 0; i < (int)(sizeof junk/sizeof junk[0]); i++) { snprintf(f, sizeof f, "%s/%s", B, junk[i]); remove(f); }
            snprintf(f, sizeof f, "%s/sub1", B); remove(f);
            snprintf(f, sizeof f, "%s/adir", B); remove(f);
            snprintf(f, sizeof f, "%s/Zdir", B); remove(f);
            snprintf(f, sizeof f, "%s/weird.uxf", B); remove(f);
            remove(B);
        }
        CHECK(!DirectoryExists(B));                                                                         /* nothing left behind */
    }

    /* rubber-band selection: window (inside only) vs crossing (touching) */
    {
        int ba, bb, rl, cnt;
        clear_all(); nglue = 0; sel_clear(); cam.zoom = 1;
        ba = elem_add("UMLClass", 0, 0, 100, 50, "A", 1);
        bb = elem_add("UMLClass", 200, 0, 100, 50, "B", 1);
        rl = elem_add("Relation", 90, 15, 120, 20, "lt=<-", 5);
        parse_pts(&E[rl], "10;10;110;10");                    /* abs (100,25) -> (200,25) */
        /* rectangle around A only */
        cnt = rubber_select((Rectangle){ -10, -10, 130, 80 }, false);
        CHECK(cnt == 1 && E[ba].sel && !E[bb].sel && !E[rl].sel);            /* inside: A (relation's far end is outside) */
        sel_clear();
        cnt = rubber_select((Rectangle){ -10, -10, 130, 80 }, true);
        CHECK(E[ba].sel && !E[bb].sel && E[rl].sel);                          /* touching: A and the relation that starts at A */
        /* rectangle that cuts through A and B */
        sel_clear();
        cnt = rubber_select((Rectangle){ 50, 10, 200, 20 }, false);
        CHECK(cnt == 1 && E[rl].sel && !E[ba].sel && !E[bb].sel);            /* only the relation is completely inside; A and B are cut */
        sel_clear();
        cnt = rubber_select((Rectangle){ 50, 10, 200, 20 }, true);
        CHECK(cnt == 3 && E[ba].sel && E[bb].sel && E[rl].sel);               /* everything touched */
        /* rectangle containing everything */
        sel_clear();
        cnt = rubber_select((Rectangle){ -20, -20, 400, 120 }, false);
        CHECK(cnt == 3);
        /* a click (zero-size rectangle) selects nothing, even right next to a relation */
        sel_clear();
        CHECK(rubber_select((Rectangle){ 150, 28, 0, 0 }, true) == 0 && rubber_select((Rectangle){ 150, 28, 0, 0 }, false) == 0);
        /* exactly touching the edge counts as inside (>= / <=) */
        sel_clear();
        CHECK(rubber_select((Rectangle){ 0, 0, 100, 50 }, false) == 1 && E[ba].sel);
        clear_all();
    }

    /* clipboard: copy / cut / paste of elements as .uxf text */
    {
        int ca, cb, cr, n0, cnt; double t = 500;
        clear_all(); nglue = 0; sel_clear(); paste_n = 0; free(clip_buf); clip_buf = NULL;
        ca = elem_add("UMLClass", 0, 0, 100, 50, "A <&> x\n--\n-f: int", 20);
        cb = elem_add("UMLClass", 200, 0, 100, 50, "B", 1);
        cr = elem_add("Relation", 90, 15, 120, 20, "lt=<<-", 6);
        parse_pts(&E[cr], "10;10;110;10");
        undo_reset();
        CHECK(clip_store() == 0 && clip_buf == NULL);                           /* nothing selected: nothing copied */
        E[ca].sel = true; E[cr].sel = true;
        CHECK(clip_store() == 2 && clip_buf != NULL);
        CHECK(strstr(clip_buf, "A &lt;&amp;&gt; x") && !strstr(clip_buf, "<panel_attributes>B<"));   /* escaped; B not included */
        n0 = nE;
        {
            unsigned r0 = rev;
            modified = false;
            cnt = clip_insert(clip_buf);
            CHECK(rev != r0 && modified);                                                   /* paste marks the document changed (=> undo step) */
        }
        CHECK(cnt == 2 && nE == n0 + 2 && paste_n == 1);
        CHECK(!E[ca].sel && !E[cb].sel && !E[cr].sel && E[n0].sel && E[n0 + 1].sel);        /* pasted ones are the selection */
        CHECK(!strcmp(E[n0 + 1].text, E[ca].text) && E[n0 + 1].x == 20 && E[n0 + 1].y == 20 && E[n0 + 1].w == 100);  /* text intact, +20 offset; top-first order: arrow, then class */
        CHECK(E[n0].kind == K_REL && E[n0].x == E[cr].x + 20 && E[n0].npts == 2 &&
              E[n0].pts[1].x == E[cr].pts[1].x);                                            /* relation geometry kept */
        undo_commit(UC_ACTION, t += 5);
        cnt = clip_insert(clip_buf);                                                        /* second paste cascades */
        CHECK(cnt == 2 && E[n0 + 3].x == 40 && E[n0 + 3].y == 40 && paste_n == 2);
        undo_commit(UC_ACTION, t += 5);
        do_undo(t); CHECK(nE == n0 + 2);                                                     /* paste is undoable */
        do_undo(t); CHECK(nE == n0);
        /* a diagram from UMLet at zoom 8 is rescaled; shifted by the next cascade step (paste_n is still 2) */
        n0 = nE;
        cnt = clip_insert("<diagram program=\"umlet\" version=\"13.3\"><zoom_level>8</zoom_level><element><id>UMLClass</id>"
                          "<coordinates><x>8</x><y>16</y><w>80</w><h>40</h></coordinates><panel_attributes>Z</panel_attributes>"
                          "<additional_attributes/></element></diagram>");
        CHECK(cnt == 1 && E[n0].x == 10 + 60 && E[n0].y == 20 + 60 && E[n0].w == 100 && E[n0].h == 50);   /* 8*1.25 = 10, +60 (3rd paste) */
        /* garbage is rejected and changes nothing */
        n0 = nE; cnt = paste_n;
        CHECK(clip_insert("hello world") == 0 && clip_insert("<diagram></diagram>") == 0 && nE == n0 && paste_n == cnt);
        CHECK(clip_has_diagram(clip_buf) && !clip_has_diagram("plain text") && !clip_has_diagram(NULL));
        /* cut = copy + delete, restored by undo */
        undo_reset();
        sel_clear(); E[1].sel = true;
        n0 = nE;
        CHECK(clip_store() == 1);
        delete_selected(); undo_commit(UC_ACTION, t += 5);
        CHECK(nE == n0 - 1);
        do_undo(t); CHECK(nE == n0);
        free(clip_buf); clip_buf = NULL; paste_n = 0;
        clear_all();
    }

    /* undo / redo keeps the selection per element */
    {
        int ca, cb, cr; double t = 900;
        clear_all(); nglue = 0; sel_clear();
        ca = elem_add("UMLClass", 0, 0, 100, 50, "A", 1);
        cb = elem_add("UMLClass", 0, 200, 100, 50, "Circle", 6);
        cr = elem_add("Relation", 40, 40, 20, 170, "lt=<<-", 6);
        parse_pts(&E[cr], "10;10;10;160");                       /* arrow from A's bottom (50) to Circle's top (200) */
        undo_reset();
        /* move Circle; its glued arrow end moves with it, so BOTH records change */
        sel_clear(); E[cb].sel = true;
        glue_build();
        E[cb].y += 40; glue_update(); nglue = 0;
        touch(); undo_commit(UC_ACTION, t += 5);
        CHECK(E[cb].y == 240 && E[cr].pts[1].y > 160);          /* the arrow really changed too */
        /* Circle still selected: undo keeps exactly that selection - the arrow is NOT selected */
        do_undo(t);
        CHECK(E[cb].y == 200 && E[cb].sel && !E[cr].sel && !E[ca].sel);
        do_redo(t);
        CHECK(E[cb].y == 240 && E[cb].sel && !E[cr].sel && !E[ca].sel);
        /* click elsewhere (nothing selected): undo and redo select nothing */
        sel_clear();
        do_undo(t);
        CHECK(E[cb].y == 200 && !E[ca].sel && !E[cb].sel && !E[cr].sel);
        do_redo(t);
        CHECK(E[cb].y == 240 && !E[ca].sel && !E[cb].sel && !E[cr].sel);
        /* but an element that REAPPEARS is selected: delete Circle, undo */
        sel_clear(); E[cb].sel = true; delete_selected(); undo_commit(UC_ACTION, t += 5);
        CHECK(nE == 2);
        do_undo(t);
        CHECK(nE == 3 && E[cb].sel && !E[ca].sel && !E[cr].sel);
        do_redo(t);                                              /* redo of the delete: nothing reappears */
        CHECK(nE == 2 && !E[0].sel && !E[1].sel);
        do_undo(t);
        clear_all();
        undo_reset();
    }

    /* undo / redo */
    {
        int i0, i1, n, k; double t = 100;
        clear_all(); nglue = 0; sel_clear();
        i0 = elem_add("UMLClass", 0, 0, 100, 50, "A", 1);
        i1 = elem_add("UMLClass", 200, 0, 100, 50, "B", 1);
        (void)i1;
        undo_reset();
        CHECK(nhist == 1 && hcur == 0 && !can_undo() && !can_redo() && !modified);

        E[i0].x = 10; touch(); undo_commit(UC_ACTION, t += 5);
        CHECK(nhist == 2 && hcur == 1 && can_undo() && modified);
        CHECK(hist[1].r[1] == hist[0].r[1] && hist[1].r[0] != hist[0].r[0]);   /* unchanged element is shared */
        undo_commit(UC_ACTION, t += 5);                                         /* nothing changed -> no new step */
        CHECK(nhist == 2);
        do_undo(t);
        CHECK(E[0].x == 0 && hcur == 0 && can_redo() && !modified);              /* back at the loaded state */
        do_redo(t);
        CHECK(E[0].x == 10 && hcur == 1 && modified);

        elem_add("UMLNote", 50, 50, 80, 40, "hello", 5); touch(); undo_commit(UC_ACTION, t += 5);
        CHECK(nE == 3);
        do_undo(t); CHECK(nE == 2);
        do_redo(t); CHECK(nE == 3 && !strcmp(E[2].text, "hello") && E[2].kind == K_NOTE);

        sel_clear(); E[0].sel = true; delete_selected(); undo_commit(UC_ACTION, t += 5);   /* delete, then undo */
        CHECK(nE == 2 && !strcmp(E[0].text, "B"));
        do_undo(t);
        CHECK(nE == 3 && !strcmp(E[0].text, "A") && E[0].x == 10 && E[0].sel && !E[1].sel);   /* restored element selected */

        n = hcur + 1;                                                           /* typing burst = one step */
        text_set(&E[0], "AB", 2); touch(); undo_commit(UC_TYPE, t += 0.2);
        text_set(&E[0], "ABC", 3); touch(); undo_commit(UC_TYPE, t += 0.2);
        CHECK(nhist == n + 1 && !strcmp(E[0].text, "ABC"));
        do_undo(t);
        CHECK(!strcmp(E[0].text, "A"));
        text_set(&E[0], "AX", 2); touch(); undo_commit(UC_TYPE, t += 0.2);
        text_set(&E[0], "AXY", 3); touch(); undo_commit(UC_TYPE, t += 3.0);     /* pause > 1s -> separate step */
        CHECK(!strcmp(E[0].text, "AXY"));
        do_undo(t); CHECK(!strcmp(E[0].text, "AX"));
        do_undo(t); CHECK(!strcmp(E[0].text, "A"));

        n = hcur + 1;                                                           /* arrow-key nudges: a burst is one step */
        E[0].x = 1; touch(); undo_commit(UC_NUDGE, t += 5);
        E[0].x = 2; touch(); undo_commit(UC_NUDGE, t += 0.05);
        E[0].x = 3; touch(); undo_commit(UC_NUDGE, t += 0.05);
        CHECK(nhist == n + 1 && E[0].x == 3);
        do_undo(t); CHECK(E[0].x != 1 && E[0].x != 2 && E[0].x != 3);            /* all three nudges undone together */
        do_redo(t); CHECK(E[0].x == 3);
        text_set(&E[0], "AQ", 2); touch(); undo_commit(UC_TYPE, t += 0.05);      /* typing right after nudging is its own step */
        CHECK(nhist == n + 2);
        do_undo(t); CHECK(E[0].x == 3 && !strcmp(E[0].text, "A"));
        do_undo(t);

        n = hcur + 1;                                                           /* typing: one undo step per word */
        text_set(&E[0], "h", 1); touch(); undo_commit(UC_TYPE, t += 5);
        text_set(&E[0], "hi", 2); touch(); undo_commit(UC_TYPE, t += 0.1);
        type_break_after = true;                                                /* the space ends the word "hi " */
        text_set(&E[0], "hi ", 3); touch(); undo_commit(UC_TYPE, t += 0.1);
        text_set(&E[0], "hi y", 4); touch(); undo_commit(UC_TYPE, t += 0.1);    /* new word => new step */
        text_set(&E[0], "hi yo", 5); touch(); undo_commit(UC_TYPE, t += 0.1);
        CHECK(nhist == n + 2);
        do_undo(t); CHECK(!strcmp(E[0].text, "hi "));                           /* removes only the second word */
        do_undo(t); CHECK(!strcmp(E[0].text, "A"));                             /* then the first one (with its space) */
        text_set(&E[0], "A", 1);

        E[0].x = 99; touch(); undo_commit(UC_ACTION, t += 5);                   /* new change drops the redo branch */
        CHECK(!can_redo());

        k = elem_add("Relation", 0, 100, 120, 20, "lt=<-", 5);                   /* relation points survive */
        parse_pts(&E[k], "10;10;110;10"); touch(); undo_commit(UC_ACTION, t += 5);
        E[k].pts[1].x = 60; touch(); undo_commit(UC_ACTION, t += 5);
        do_undo(t); CHECK(E[k].pts[1].x == 110);
        do_redo(t); CHECK(E[k].pts[1].x == 60 && E[k].npts == 2);

        saved_id = hist[hcur].id; modified = false;                              /* unsaved marker follows the saved state */
        E[0].x = 5; touch(); undo_commit(UC_ACTION, t += 5);
        CHECK(modified);
        do_undo(t); CHECK(!modified);
        do_redo(t); CHECK(modified);

        for (n = 0; n < 250; n++) { E[0].x = (float)n; touch(); undo_commit(UC_ACTION, t += 5); }
        CHECK(nhist == UNDO_MAX && hcur == nhist - 1 && E[0].x == 249);         /* history is bounded */
        for (n = 0; n < UNDO_MAX - 1; n++) do_undo(t);
        CHECK(!can_undo() && E[0].x == 50);
        undo_reset();
    }
#undef CHECK
    clear_all();
    if (!fails) printf("selftest OK\n");
    return fails ? 1 : 0;
}

/* --clip-test: opens a tiny window for a moment and checks the OS clipboard round trip (no input is injected) */
static int clip_window_test(void)
{
    const char *probe = "cUmlet clipboard test <diagram><element>\n";
    const char *got;
    bool ok;
    int i;
    InitWindow(240, 120, "cUmlet clipboard test");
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
    InitWindow(240, 120, "cUmlet keymap");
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
    InitWindow(240, 120, "cUmlet keychar");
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
    InitWindow(240, 120, "cUmlet cursor test");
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

#define IDLE_AFTER 0.25     /* seconds without activity before the app stops redrawing and waits for events */

enum { DM_NONE, DM_PAN, DM_MOVE, DM_RESIZE, DM_PT, DM_RUBBER };

int main(int argc, char **argv)
{
    const char *extra_paths[MAX_TABS]; int n_extra = 0;
    const char *open_path = NULL, *shot = NULL, *save_path = NULL, *exit_save = NULL, *export_cli = NULL;
    double run_seconds = 0;                           /* test: exit after this many seconds (idle logic stays active) */
    int preselect = -1;                               /* test: start with this element selected (for screenshots) */
    const char *hook_dialog = NULL, *hook_msg = NULL, *hook_dialog_dir = NULL;     /* test: open a dialog / prompt at start (screenshots) */
    bool hook_menu = false, hook_modify = false;
    float export_scale = 1.0f;
    int shot_frame = 4;
    int max_frames = 0, frames = 0, a;
    bool bench = false;
    float bench_zoom = 0, view_x = 0, view_y = 0, view_z = 1;
    bool view_set = false;
    int W, H;
    RenderTexture2D rt;
    int drag = DM_NONE, drag_idx = -1, drag_pt = -1, rs_hx = 0, rs_hy = 0;
    int cur_cursor = CUR_DEFAULT;
    int last_pt_idx = -1;                              /* double-click detection on arrow joints */
    double last_pt_t = 0;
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
    int shown_fps = 0, keys_prev = 0;
    bool woke_early = false;
    long frames_drawn = 0, idle_waits = 0, idle_early = 0;

    for (a = 1; a < argc; a++) {
        if (!strcmp(argv[a], "--frames") && a + 1 < argc) max_frames = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--shot") && a + 1 < argc) shot = argv[++a];
        else if (!strcmp(argv[a], "--shot-frame") && a + 1 < argc) shot_frame = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--exit-save") && a + 1 < argc) exit_save = argv[++a];
        else if (!strcmp(argv[a], "--run-seconds") && a + 1 < argc) run_seconds = atof(argv[++a]);
        else if (!strcmp(argv[a], "--select") && a + 1 < argc) preselect = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--dialog") && a + 1 < argc) hook_dialog = argv[++a];
        else if (!strcmp(argv[a], "--dialog-dir") && a + 1 < argc) hook_dialog_dir = argv[++a];
        else if (!strcmp(argv[a], "--msg") && a + 1 < argc) hook_msg = argv[++a];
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
        else if (!strcmp(argv[a], "--selftest")) return selftest();
        else if (!strcmp(argv[a], "--clip-test")) return clip_window_test();
        else if (!strcmp(argv[a], "--keymap")) return keymap_test();
        else if (!strcmp(argv[a], "--cursor-test")) return cursor_test();
#if defined(__linux__)
        else if (!strcmp(argv[a], "--keychar")) return keychar_test();
#endif
        else if (!strcmp(argv[a], "--undobench") && a + 1 < argc) return undobench(argv[++a]);
        else if (!strcmp(argv[a], "--bench")) bench = true;
        else if (!strcmp(argv[a], "--zoom") && a + 1 < argc) bench_zoom = (float)atof(argv[++a]);
        else if (!strcmp(argv[a], "--view") && a + 3 < argc) { view_set = true; view_x = (float)atof(argv[a + 1]); view_y = (float)atof(argv[a + 2]); view_z = (float)atof(argv[a + 3]); a += 3; }   /* test: start with this view */
        else if (open_path) { if (n_extra < MAX_TABS) extra_paths[n_extra++] = argv[a]; }      /* more files: one tab each */
        else open_path = argv[a];
    }

    palettes_init();
    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_RESIZABLE);
    InitWindow(1280, 800, "cUmlet");
    SetExitKey(KEY_NULL);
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
        elem_add("UMLClass", 60, 80, 160, 100, "Shape\n--\n-name: String\n--\n+area(): double", 42);
        elem_add("UMLClass", 60, 260, 160, 60, "Circle\n--\n-radius: double", 25);
        elem_add("UMLNote", 300, 100, 140, 60, "Welcome to cUmlet!\nEdit text at the right.", 43);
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
    if (hook_msg) {
        if (!strcmp(hook_msg, "unsaved")) msg_open(MSG_UNSAVED, "Save changes to\nthis diagram\nbefore continuing?", AFTER_QUIT, NULL, NULL);
        else if (!strcmp(hook_msg, "overwrite")) msg_open(MSG_OVERWRITE, "diagram.uxf already exists.\nReplace it?", AFTER_NONE, NULL, "diagram.uxf");
        else msg_open(MSG_ERROR, "Could not open\nsome/file.uxf\nIt is not a readable UMLet diagram.", AFTER_NONE, NULL, NULL);
    }
    if (hook_menu) file_menu_open = true;
    idle_ok = !(bench || max_frames || shot);          /* scripted runs count frames: keep them free-running */
    last_activity = GetTime();

    for (;;) {
        bool close_req = WindowShouldClose();            /* raylib clears this flag at EVERY poll: read it right after one */
        /* ---- idle: nothing happened for a while -> sleep until an event arrives or something must be redrawn ---- */
        woke_early = false;
        ui_now = GetTime();
        if (idle_ok && GetTime() - last_activity > IDLE_AFTER) {
            double now = GetTime(), to = 1.0;            /* never sleep longer than 1 s (safety repaint) */
            if (ed_focus && sel_count() == 1) {          /* the text cursor blinks: wake at the next on/off switch */
                double ph = fmod(now, 1.0), nx = ph < 0.6 ? 0.6 - ph : 1.0 - ph;
                if (nx < to) to = nx;
            }
            if (status[0] && status_until > now && status_until - now < to) to = status_until - now;   /* message expires */
            if (run_seconds > 0 && run_seconds - now < to) to = run_seconds - now;
            if (to < 0.001) to = 0.001;
            amalgam_WaitForEvents(to + 0.002);
            PollInputEvents();                           /* ingest whatever woke us, before the frame logic reads input */
            if (WindowShouldClose()) close_req = true;   /* ...and the close button, before EndDrawing()'s poll clears it */
            woke_early = (GetTime() - now) < to - 0.003;
            idle_waits++; if (woke_early) idle_early++;
            ui_now = GetTime();
        }
        if (close_req) request_action(AFTER_QUIT, NULL); /* asks about unsaved changes first */
        if (quit_now) break;
        if (run_seconds > 0 && GetTime() >= run_seconds) break;
    {
        Vector2 m = GetMousePosition(), wm;
        bool in_canvas, ctrl, shift, extend, act;
        bool modal = dlg.mode != DLG_NONE || mbox.kind != MSG_NONE;      /* a dialog or prompt owns the input */
        bool modal_in = modal || file_menu_open;                          /* ...or the File menu is open */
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

        while (GetKeyPressed() != 0) stat_keys++;
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) stat_clicks++;
        if (modal) ctx_open = false;
        /* a right click outside the open menu closes it AND goes on to act (menu on the graphic under the pointer), not a second click */
        if (ctx_open && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT) && !CheckCollisionPointRec(m, ctx_rect(W, H))) ctx_open = false;
        if (!modal && !file_menu_open && !ctx_open) { tabs_input(W); sb_input(W, H, drag == DM_NONE && pal_drag < 0); }
        else sb_drag = 0;
        in_canvas = m.y >= TB_H && m.x < (float)(W - PANEL_W - SB_W) && m.y < (float)(H - SB_W) && !sb_drag && !ctx_open;
        /* AltGr is reported as Ctrl+RightAlt on Windows: with RightAlt down it is typing, not a shortcut */
        ctrl = (IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL) || IsKeyDown(KEY_LEFT_SUPER)) && !IsKeyDown(KEY_RIGHT_ALT);
        shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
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
        if (ed_focus && sc == 1) {
            editor_input(&E[sel_first()]);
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
                /* handles of a single selected element */
                if (sc == 1) {
                    Elem *e = &E[sel_first()];
                    if (e->kind == K_REL) {
                        RelHit rh = rel_hit(e, m);
                        if (rh.kind == RH_POINT) {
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
                        } else if (rh.kind == RH_LINE) {                  /* click on the line: new joint, which can be dragged at once */
                            Pt at = { rh.at.x, rh.at.y };
                            if (rel_insert_point(e, rh.idx, at)) {
                                touch(); dirty = true; title_dirty = true;
                                drag = DM_PT; drag_idx = sel_first(); drag_pt = rh.idx + 1; last_pt_idx = -1;
                            }
                        }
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
        } else if (!in_canvas && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && drag == DM_NONE && sc == 1 && m.x >= (float)(W - PANEL_W) && m.y > TB_H) {
            Rectangle ed = ed_rect(W, H);
            if (CheckCollisionPointRec(m, ed)) {
                Elem *ee = &E[sel_first()];
                static double last_t = -10; static Vector2 last_p; static int clicks = 0;
                int np = ed_pos_from_mouse(ee, ed, m);
                double now = GetTime();
                clicks = (now - last_t < 0.45 && fabsf(m.x - last_p.x) < 5 && fabsf(m.y - last_p.y) < 5) ? clicks + 1 : 1;
                last_t = now; last_p = m;
                if (!ed_focus) { ed_pos = np; ed_anchor = -1; }                      /* the first click only places the cursor */
                ed_focus = true;
                if (clicks == 2) { int a, b; ed_word_range(ee, np, &a, &b); if (b > a) ed_select(ee, a, b); else ed_move(ee, np, false); }          /* double click: the word */
                else if (clicks >= 3) { int a = line_start(ee, np), b = line_end(ee, np); ed_select(ee, a, b); clicks = 3; }                         /* triple click: the line */
                else { ed_move(ee, np, shift); ed_drag = true; }                    /* Shift+click extends the selection; dragging selects */
            }
        }
        if (ed_drag) {                                                              /* dragging in the editor selects text */
            if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT) || !ed_focus || sc != 1) ed_drag = false;
            else {
                Elem *ee = &E[sel_first()];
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

        if (file_menu_open || ctx_open || (dlg.mode != DLG_NONE && (dlg.path_edit || dlg.name_edit))) act = true;   /* a text cursor to blink / a menu */
        if (dirty || title_dirty || want_export > 0 || drag != DM_NONE || pal_drag >= 0) act = true;
        if (act) { last_activity = GetTime(); shown_fps = GetFPS(); }
        if (dirty) { render_scene(rt, W, H); dirty = false; if (bench) bench_vis += vis_count; }
        if (title_dirty) {
            snprintf(title, sizeof title, "cUmlet - %s%s", cur_path[0] ? cur_path : "(unsaved)", modified ? " *" : "");
            SetWindowTitle(title); title_dirty = false;
        }

        BeginDrawing();
        ClearBackground(WHITE);
        DrawTextureRec(rt.texture, (Rectangle){ 0, 0, (float)rt.texture.width, -(float)rt.texture.height }, (Vector2){ 0, 0 }, WHITE);
        if (modal) GuiLock(); else GuiUnlock();                       /* raygui widgets below a dialog must not react */
        draw_panel(W, H);
        draw_palette(W, H);
        sb_draw(W, H);
        DrawRectangle(0, 0, W, TOOL_H, (Color){ 235, 235, 235, 255 });
        tabs_draw(W);
        if (GuiButton((Rectangle){ 8, 7, 58, 30 }, "File")) file_menu_open = !file_menu_open;
        if (GuiButton((Rectangle){ 70, 7, 66, 30 }, "Class")) { ed_pos = 0; ed_focus = true; new_element(W, H, 0); title_dirty = true; }
        if (GuiButton((Rectangle){ 140, 7, 62, 30 }, "Note")) { ed_pos = 0; ed_focus = true; new_element(W, H, 1); title_dirty = true; }
        if (GuiButton((Rectangle){ 206, 7, 88, 30 }, "Relation")) { ed_pos = 0; ed_focus = true; new_element(W, H, 2); title_dirty = true; }
        if (GuiButton((Rectangle){ 298, 7, 50, 30 }, "Del") && sel_count()) { delete_selected(); title_dirty = true; }
        if (GuiButton((Rectangle){ 352, 7, 62, 30 }, "Save")) save_cmd(ui_now);
        if (GuiButton((Rectangle){ 418, 7, 60, 30 }, "Fit")) { fit_all(W, H); autofit = true; }
        {
            bool cu = can_undo(), cr = can_redo(), pu, pr;
            if (!cu) GuiDisable();
            pu = GuiButton((Rectangle){ 484, 7, 68, 30 }, "Undo");
            if (!cu) GuiEnable();
            if (!cr) GuiDisable();
            pr = GuiButton((Rectangle){ 556, 7, 68, 30 }, "Redo");
            if (!cr) GuiEnable();
            if (pu) { do_undo(GetTime()); title_dirty = true; }
            if (pr) { do_redo(GetTime()); title_dirty = true; }
        }
        text_draw(TextFormat("%d el  %d vis  %d%%  %d fps", nE, vis_count, (int)(cam.zoom*100 + 0.5f), shown_fps),
                  (Vector2){ 636, 14 }, 16, DARKGRAY);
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
        if (GetTime() < status_until && status[0])
            text_draw(status, (Vector2){ 10, (float)(H - 24 - SB_W) }, 18, (Color){ 0, 100, 0, 255 });
        GuiUnlock();
        if (file_menu_open && !modal) menu_draw(ui_now);
        if (ctx_open && !modal) ctx_draw(W, H);
        if (dlg.mode != DLG_NONE) {                                    /* the dialog; a prompt on top of it blocks it */
            if (mbox.kind != MSG_NONE) GuiLock();
            dlg_draw(W, H, ui_now, mbox.kind == MSG_NONE);
            GuiUnlock();
        }
        if (mbox.kind != MSG_NONE) msg_draw(W, H, ui_now);
        EndDrawing();

        /* a finished action (not a drag in progress) becomes an undo step */
        if (rev != committed_rev && drag == DM_NONE) {
            undo_commit(pending_kind, GetTime());
            pending_kind = UC_ACTION;
            title_dirty = true;
        }

        frames++; frames_drawn++;
        if (shot && frames == shot_frame) TakeScreenshot(shot);
        if (max_frames && frames >= max_frames) break;
    }
    }

    if (run_seconds > 0) printf("idle test: %.1f s, %ld frames drawn (%.1f per second), %ld waits, %ld of them ended early by an event, prompt=%d\n", run_seconds, frames_drawn, (double)frames_drawn/run_seconds, idle_waits, idle_early, mbox.kind);
    if (bench) {
        double t = GetTime() - bench_t0;
        printf("bench: %d elements, %d frames, %.2f ms/frame (%.0f fps), avg visible %d\n",
               nE, frames, 1000.0*t/frames, frames/t, frames ? bench_vis/frames : 0);
    }
    if (exit_save) {                                       /* test hook */
        save_uxf(exit_save);
        {   char vp[1100]; FILE *vf; snprintf(vp, sizeof vp, "%s.view", exit_save);          /* the view at exit: x y zoom */
            vf = fopen(vp, "w"); if (vf) { fprintf(vf, "%.3f %.3f %.4f\n", cam.x, cam.y, cam.zoom); fclose(vf); } }
        fprintf(stderr, "history: %d states, at %d, modified=%d\n", nhist, hcur, (int)modified);
        fprintf(stderr, "events: keys=%d clicks=%d\n", stat_keys, stat_clicks);
    }
    UnloadRenderTexture(rt);
    clear_all();
    free(E);
    CloseWindow();
    return 0;
}
