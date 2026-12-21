/* style.c -- the text of an element read as UMLet's markup: colours, line style, alignment, the lines of text and their format. */
#include "style.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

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

void parse_style(Elem *e)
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
void style_ensure(Elem *e) { if (!e->parsed) parse_style(e); }
