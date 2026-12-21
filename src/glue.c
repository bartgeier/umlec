/* glue.c -- arrow ends that lie on the border of an element follow the element when it moves or is resized. */
#include "glue.h"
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
    g->fx = E[el].w > 0 ? (px - E[el].x)/E[el].w : 0;
    g->fy = E[el].h > 0 ? (py - E[el].y)/E[el].h : 0;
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

/* Re-place glued endpoints from their element's current rectangle. */
void glue_update(void)
{
    int i;
    for (i = 0; i < nglue; i++) {
        const Glue *g = &glue[i];
        const Elem *e = &E[g->el];
        rel_point_abs(&E[g->rel], g->pt, e->x + g->fx*e->w, e->y + g->fy*e->h);
    }
}
