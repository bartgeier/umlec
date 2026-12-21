/* model.c -- the diagram in memory: the elements, their text buffers and the editing of arrows (relations). No window code. */
#include "model.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

Elem *E;
int nE, capE;
unsigned uid_counter = 0;
unsigned z_counter = 0;
Elem help;
char cur_path[1024] = "";
bool modified = false;
unsigned rev = 0;               /* bumped on every document change; undo commits when it moved */
bool order_dirty = true;        /* the layer-sorted draw order must be rebuilt */
void touch(void) { modified = true; rev++; order_dirty = true; }

/* ---- text buffer of an element ---- */
void text_set(Elem *e, const char *s, int n)
{
    if (n + 1 > e->tcap) { e->tcap = n + 17; e->text = xrealloc(e->text, e->tcap); }
    memcpy(e->text, s, n); e->text[n] = 0; e->tlen = n; e->parsed = false;
}
void text_insert(Elem *e, int pos, const char *s, int n)
{
    if (e->tlen + n + 1 > e->tcap) { e->tcap = (e->tlen + n + 1)*2; e->text = xrealloc(e->text, e->tcap); }
    memmove(e->text + pos + n, e->text + pos, e->tlen - pos + 1);
    memcpy(e->text + pos, s, n);
    e->tlen += n; e->parsed = false;
}
void text_remove(Elem *e, int pos, int n)
{
    memmove(e->text + pos, e->text + pos + n, e->tlen - pos - n + 1);
    e->tlen -= n; e->parsed = false;
}

Elem *help_doc(void)
{
    if (!help.text) { text_set(&help, SETTINGS_DEFAULT, (int)strlen(SETTINGS_DEFAULT)); help.uid = HELP_UID; }
    return &help;
}

/* ---- element lifecycle ---- */
void elem_classify(Elem *e)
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

int elem_add(const char *id, float x, float y, float w, float h, const char *txt, int tlen)
{
    Elem *e;
    if (tlen < 0) tlen = (int)strlen(txt);                       /* -1: a NUL-terminated string */
    while (tlen > 0 && txt[tlen - 1] == '\0') tlen--;            /* a length that counts the terminating NUL must not leave one inside the text */
    if (nE == capE) { capE = capE ? capE*2 : 256; E = xrealloc(E, capE*sizeof(Elem)); }
    e = &E[nE];
    memset(e, 0, sizeof *e);
    snprintf(e->id, sizeof e->id, "%s", id);
    e->x = x; e->y = y; e->w = w; e->h = h;
    elem_classify(e);
    order_dirty = true;
    e->uid = ++uid_counter;
    e->z = ++z_counter;                           /* new elements go on top */
    text_set(e, txt, tlen);
    return nE++;
}

void elem_free(Elem *e)
{
    free(e->text); free(e->extra); free(e->ln); free(e->pts);
}
void clear_all(void)
{
    int i;
    order_dirty = true;
    for (i = 0; i < nE; i++) elem_free(&E[i]);
    nE = 0;
    if (help.text) text_set(&help, SETTINGS_DEFAULT, (int)strlen(SETTINGS_DEFAULT));
}

void parse_pts(Elem *e, const char *s)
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

Rectangle elem_bounds(const Elem *e)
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
Rectangle elem_cull_bounds(const Elem *e)
{
    Rectangle b = elem_bounds(e);
    if (e->kind == K_REL && (e->nln > 0 || e->etx_len[0] || e->etx_len[1] || e->etx_len[2] || e->etx_len[3])) { b.x -= 300; b.y -= 150; b.width += 600; b.height += 300; }
    return b;
}

void rel_set_abs(Elem *e, const Pt *a, int n)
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
Pt rel_abs_pt(const Elem *e, int i) { Pt p = { e->x + e->pts[i].x, e->y + e->pts[i].y }; return p; }

/* The spot of the square handle that moves the whole arrow: the middle of its longest segment. */
Pt rel_mid(const Elem *e)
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
bool rel_insert_point(Elem *e, int k, Pt p)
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
bool rel_remove_point(Elem *e, int k)
{
    Pt tmp[REL_MAX_PTS + 1];
    int i, o = 0, n = e->npts;
    if (n <= 2 || k <= 0 || k >= n - 1 || n > REL_MAX_PTS + 1) return false;
    for (i = 0; i < n; i++) if (i != k) tmp[o++] = rel_abs_pt(e, i);
    e->npts = n - 1;
    rel_set_abs(e, tmp, n - 1);
    return true;
}
