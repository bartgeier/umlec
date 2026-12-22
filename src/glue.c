/* glue.c -- arrow ends that lie on the border of an element follow the element when it moves or is resized. */
#include "glue.h"
#include <math.h>
#include <stdlib.h>

/* ---- glued relation endpoints ----
 * UMLet's file format stores no attachment; an endpoint lying on an element's
 * border counts as attached.  When elements move/resize, such endpoints follow. */
Glue *glue;
int nglue;
static int capglue;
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
    g->ox = E[el].x; g->oy = E[el].y; g->ow = E[el].w; g->oh = E[el].h;
    g->ax = px; g->ay = py;
}

/* Collect endpoints of unselected relations that lie on the border of a selected element. */
void glue_build(void)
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

/* ---- what happens to a glued end when its element changes (UMLet: Stickables.moveStickPointsBasedOnPolygonChanges) ----
 * The four sides of the rectangle are lines (top, right, bottom, left, in this order and direction). The sides that changed are compared with the end's
 * position BEFORE the change: the nearest changed side within 10 px decides.
 *  - the side has the same length (the element moved, or this side only moved): the end moves like the side;
 *  - the side got longer or shorter and the end is still on it: the end STAYS where it is (a stretched box leaves its arrows alone);
 *  - the side got shorter and the end is no longer on it: the end goes to the nearest end of the side (a corner).
 * Before this was the proportional position (fx, fy), which put an end at 35 of a box of 70 and took it off the grid. */
typedef struct { float x0, y0, x1, y1; } SLine;
#define GLUE_MAXD 10.0f

static void rect_sides(float x, float y, float w, float h, SLine s[4])
{
    s[0] = (SLine){ x, y, x + w, y };
    s[1] = (SLine){ x + w, y, x + w, y + h };
    s[2] = (SLine){ x + w, y + h, x, y + h };
    s[3] = (SLine){ x, y + h, x, y };
}
static float sl_len(SLine l) { return hypotf(l.x1 - l.x0, l.y1 - l.y0); }
static float sl_dist(SLine l, float px, float py)
{
    float dx = l.x1 - l.x0, dy = l.y1 - l.y0, len2 = dx*dx + dy*dy, t = len2 > 0 ? ((px - l.x0)*dx + (py - l.y0)*dy)/len2 : 0;
    if (t < 0) t = 0; else if (t > 1) t = 1;
    return hypotf(px - (l.x0 + t*dx), py - (l.y0 + t*dy));
}
static bool sl_same(SLine a, SLine b) { return a.x0 == b.x0 && a.y0 == b.y0 && a.x1 == b.x1 && a.y1 == b.y1; }

/* the second coordinate of the move, given the first (UMLet: calcOtherCoordinate); returns the whole difference (dx, dy) */
static Pt other_coordinate(float px, float py, SLine o, SLine n, float dx, float dy)
{
    Pt r = { 0, 0 };
    if (sl_len(o) == sl_len(n)) { r.x = n.x0 - o.x0; r.y = n.y0 - o.y0; return r; }                    /* the side only moved */
    if (sl_dist(n, px + dx, py + dy) > 1.0f) {                                                          /* it is not on the side any more: to the nearer end */
        float ds = hypotf(n.x0 - (px + dx), n.y0 - (py + dy)), de = hypotf(n.x1 - (px + dx), n.y1 - (py + dy));
        float tx = ds < de ? n.x0 : n.x1, ty = ds < de ? n.y0 : n.y1;
        r.x = tx - px; r.y = ty - py;
    }
    return r;
}

/* where the end (ax, ay) goes when the rectangle o becomes the rectangle n */
static Pt glued_end(float ax, float ay, const float o[4], const float n[4])
{
    SLine so[4], sn[4];
    int k, best = -1;
    float bd = 1e30f;
    Pt p = { ax, ay };
    rect_sides(o[0], o[1], o[2], o[3], so); rect_sides(n[0], n[1], n[2], n[3], sn);
    for (k = 0; k < 4; k++) {
        float d;
        if (sl_same(so[k], sn[k])) continue;
        d = sl_dist(so[k], ax, ay);
        if (d < GLUE_MAXD && d < bd) { bd = d; best = k; }
    }
    if (best >= 0) {
        float dx, dy;
        if (sn[best].y0 == sn[best].y1) { dy = sn[best].y0 - so[best].y0; dx = other_coordinate(ax, ay, so[best], sn[best], 0, dy).x; }
        else { dx = sn[best].x0 - so[best].x0; dy = other_coordinate(ax, ay, so[best], sn[best], dx, 0).y; }
        p.x = ax + dx; p.y = ay + dy;
    }
    return p;
}

/* Re-place glued endpoints from their element's current rectangle. */
void glue_update(void)
{
    int i;
    for (i = 0; i < nglue; i++) {
        const Glue *g = &glue[i];
        const Elem *e = &E[g->el];
        float o[4] = { g->ox, g->oy, g->ow, g->oh }, n[4] = { e->x, e->y, e->w, e->h };
        Pt p = glued_end(g->ax, g->ay, o, n);
        rel_point_abs(&E[g->rel], g->pt, p.x, p.y);
    }
}
