/* pick.c -- what is under the mouse, and which elements are selected. */
#include "pick.h"
#include "order.h"
#include "view.h"
#include <math.h>
#include <stdlib.h>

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
int hit_test(Vector2 w)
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

static float seg_project(Vector2 p, Vector2 a, Vector2 b, Vector2 *q)
{
    float dx = b.x - a.x, dy = b.y - a.y, l2 = dx*dx + dy*dy, t = 0;
    if (l2 > 0) t = clampf(((p.x - a.x)*dx + (p.y - a.y)*dy)/l2, 0, 1);
    q->x = a.x + t*dx; q->y = a.y + t*dy;
    dx = q->x - p.x; dy = q->y - p.y;
    return sqrtf(dx*dx + dy*dy);
}

RelHit rel_hit(const Elem *e, Vector2 m)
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

int sel_count(void) { int i, n = 0; for (i = 0; i < nE; i++) n += E[i].sel; return n; }
int sel_first(void) { int i; for (i = 0; i < nE; i++) if (E[i].sel) return i; return -1; }
void sel_clear(void) { int i; for (i = 0; i < nE; i++) E[i].sel = false; }

/* Rubber-band selection in world coordinates.  cross == false: only elements completely inside `r`
 * (a relation counts when all its points are inside); cross == true: everything `r` touches.
 * A rectangle that is just a click selects nothing.  Returns the number of newly selected elements. */
int rubber_select(Rectangle r, bool cross)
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
