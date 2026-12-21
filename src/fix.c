/* fix.c -- puts a diagram right for UMLet: the repair that goes with check.c. No window code. */
#include "fix.h"
#include "uxf.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FIX_REACH 20.0f         /* an end this far from an element (or less) is moved onto its border; the same limit as --check */

static float grid10(float v) { return roundf(v/10.0f)*10.0f; }

static float cross2(float ax, float ay, float bx, float by) { return ax*by - ay*bx; }

/* where the line through p in direction d (a unit vector) cuts the polygon: the cut with the smallest |t| (p + t d), at most maxt away */
static bool ray_hit(Pt p, Pt d, const Pt *P, int n, float maxt, Pt *out)
{
    int i;
    float best = 1e30f;
    bool found = false;
    for (i = 0; i < n; i++) {
        Pt A = P[i], B = P[(i + 1) % n];
        float rx = B.x - A.x, ry = B.y - A.y, den = cross2(d.x, d.y, rx, ry), t, s;
        if (fabsf(den) < 1e-6f) continue;                       /* parallel to this side */
        t = cross2(A.x - p.x, A.y - p.y, rx, ry)/den;
        s = cross2(A.x - p.x, A.y - p.y, d.x, d.y)/den;
        if (s < -1e-4f || s > 1.0001f || fabsf(t) > maxt) continue;
        if (fabsf(t) < best) { best = fabsf(t); out->x = p.x + t*d.x; out->y = p.y + t*d.y; found = true; }
    }
    return found;
}

/* the point of the polygon nearest to p */
static Pt nearest_on(Pt p, const Pt *P, int n)
{
    int i;
    float best = 1e30f;
    Pt res = P[0];
    for (i = 0; i < n; i++) {
        Pt A = P[i], B = P[(i + 1) % n];
        float dx = B.x - A.x, dy = B.y - A.y, m = dx*dx + dy*dy, u = m > 0 ? ((p.x - A.x)*dx + (p.y - A.y)*dy)/m : 0, qx, qy, d;
        u = u < 0 ? 0 : (u > 1 ? 1 : u);
        qx = A.x + u*dx; qy = A.y + u*dy;
        d = hypotf(p.x - qx, p.y - qy);
        if (d < best) { best = d; res.x = qx; res.y = qy; }
    }
    return res;
}

/* put point `idx` of arrow r at the absolute position (ax, ay) */
static void set_point(Elem *r, int idx, float ax, float ay)
{
    Pt tmp[REL_MAX_PTS + 1];
    int i, n = r->npts;
    if (n > REL_MAX_PTS) return;
    for (i = 0; i < n; i++) tmp[i] = rel_abs_pt(r, i);
    tmp[idx].x = ax; tmp[idx].y = ay;
    rel_set_abs(r, tmp, n);
}

static void fix_add(FixChange **a, int *n, int *cap, FixChange c)
{
    if (*n == *cap) { *cap = *cap ? *cap*2 : 16; *a = xrealloc(*a, (size_t)*cap*sizeof(FixChange)); }
    (*a)[(*n)++] = c;
}

static int nearest_element(Pt p, float *dist)
{
    int k, best = -1;
    float bd = 1e30f;
    for (k = 0; k < nE; k++) {
        float d;
        if (E[k].kind == K_REL) continue;
        d = stick_dist(&E[k], p.x, p.y);
        if (d < bd) { bd = d; best = k; }
    }
    *dist = bd;
    return best;
}

int fix_document(FixChange **out)
{
    FixChange *a = NULL;
    int n = 0, cap = 0, i, end;
    Pt *orig = xrealloc(NULL, ((size_t)nE*REL_MAX_PTS + 1)*sizeof(Pt)); /* [arrow*REL_MAX_PTS + point]: where each point was */
    Pt *r0 = xrealloc(NULL, ((size_t)nE + 1)*sizeof(Pt));                /* elements: x, y before */
    Pt *s0 = xrealloc(NULL, ((size_t)nE + 1)*sizeof(Pt));                /* elements: w, h before */

    /* 1. where everything is now */
    for (i = 0; i < nE; i++) { r0[i].x = E[i].x; r0[i].y = E[i].y; s0[i].x = E[i].w; s0[i].y = E[i].h; }
    for (i = 0; i < nE; i++) {
        const Elem *r = &E[i];
        if (r->kind != K_REL || r->npts < 2) continue;
        for (end = 0; end < r->npts && end < REL_MAX_PTS; end++) orig[(size_t)i*REL_MAX_PTS + end] = rel_abs_pt(r, end);
    }
    /* 1b. every arrow point is read the way UMLet reads it: the whole-number part of the arrow's position plus the whole-number part of the point
     * (a file at zoom 80% has half-pixels, e.g. 667.5 + 12.5 = 680, which UMLet sees as 667 + 12 = 679). The file we write holds whole numbers, so this
     * is what the arrow will mean afterwards, and every later step has to work with exactly that. */
    for (i = 0; i < nE; i++) {
        Elem *r = &E[i];
        Pt s[REL_MAX_PTS];
        int k, changed = 0;
        if (r->kind != K_REL || r->npts < 2 || r->npts > REL_MAX_PTS) continue;
        for (k = 0; k < r->npts; k++) { Pt o = rel_abs_pt(r, k); s[k] = rel_end_abs(r, k); if (o.x != s[k].x || o.y != s[k].y) changed = 1; }
        if (changed) rel_set_abs(r, s, r->npts);
    }
    /* 2. every element on the grid: both edges are rounded */
    for (i = 0; i < nE; i++) {
        Elem *e = &E[i];
        float x0, x1, y0, y1;
        if (e->kind == K_REL) continue;
        x0 = grid10(e->x); x1 = x0 + grid10(e->w); if (x1 - x0 < 10) x1 = x0 + 10;       /* the position and the size are rounded, not the two edges: */
        y0 = grid10(e->y); y1 = y0 + grid10(e->h); if (y1 - y0 < 10) y1 = y0 + 10;       /* a program aims at positions and sizes of 10, so a size that is a few px off must not move the far edge by 10 */
        if (x0 != e->x || y0 != e->y || x1 - x0 != e->w || y1 - y0 != e->h) { e->x = x0; e->y = y0; e->w = x1 - x0; e->h = y1 - y0; touch(); }
    }
    /* 2b. the points between the ends go onto the grid, and a segment that is almost horizontal or vertical is made exactly so (both
     * points get the grid line nearest to their mean): a program, or a drag at another zoom, leaves 1 to 9 px of slant that UMLet shows as a crooked arrow.
     * The ends are put back on their borders in step 3. */
    for (i = 0; i < nE; i++) {
        Elem *r = &E[i];
        Pt s[REL_MAX_PTS];
        int k, n_pts = r->npts, changed = 0;
        if (r->kind != K_REL || n_pts < 2 || n_pts > REL_MAX_PTS) continue;
        for (k = 0; k < n_pts; k++) s[k] = rel_abs_pt(r, k);
        for (k = 1; k < n_pts - 1; k++) { s[k].x = grid10(s[k].x); s[k].y = grid10(s[k].y); }
        for (k = 0; k < n_pts - 1; k++) {
            float dx = fabsf(s[k+1].x - s[k].x), dy = fabsf(s[k+1].y - s[k].y);
            if (dy > 0 && dy < STRAIGHT_MAX && dx >= STRAIGHT_LEN) { s[k].y = s[k+1].y = grid10((s[k].y + s[k+1].y)/2); }
            else if (dx > 0 && dx < STRAIGHT_MAX && dy >= STRAIGHT_LEN) { s[k].x = s[k+1].x = grid10((s[k].x + s[k+1].x)/2); }
        }
        for (k = 0; k < n_pts; k++) { Pt o = rel_abs_pt(r, k); if (o.x != s[k].x || o.y != s[k].y) changed = 1; }
        if (changed) rel_set_abs(r, s, n_pts);
    }
    /* 3. every arrow end that is close to an element (the grid moved the borders by 5 px at most) is put ON its border */
    for (i = 0; i < nE; i++) {
        Elem *r = &E[i];
        if (r->kind != K_REL || r->npts < 2) continue;
        for (end = 0; end < 2; end++) {
            int idx = end ? r->npts - 1 : 0;
            Pt p, q, d, P[8], hit;
            float dist, len;
            int np, near_el;
            p = rel_end_abs(r, idx);
            near_el = nearest_element(p, &dist);
            if (near_el < 0 || dist <= ON_BORDER || dist > FIX_REACH) continue;
            np = stick_polygon(&E[near_el], P);
            q = rel_abs_pt(r, end ? idx - 1 : 1);                                   /* the neighbour: the end slides along this segment */
            d.x = p.x - q.x; d.y = p.y - q.y; len = hypotf(d.x, d.y);
            if (len > 0.5f) { d.x /= len; d.y /= len; }
            if (len > 0.5f && ray_hit(p, d, P, np, 30.0f, &hit)) { }
            else hit = nearest_on(p, P, np);
            set_point(r, idx, roundf(hit.x), roundf(hit.y));
        }
    }
    /* what changed */
    for (i = 0; i < nE; i++) {
        if (E[i].kind == K_REL) {
            int k, np = E[i].npts < REL_MAX_PTS ? E[i].npts : REL_MAX_PTS;
            for (k = 0; k < np; k++) {
                Pt now = rel_abs_pt(&E[i], k), was = orig[(size_t)i*REL_MAX_PTS + k];
                if (now.x != was.x || now.y != was.y) {
                    FixChange c = { FX_END, i, 0, was.x, was.y, 0, 0, now.x, now.y, 0, 0 };
                    if (k == 0) c.end = 0; else if (k == E[i].npts - 1) c.end = 1; else { c.kind = FX_POINT; c.end = k; }
                    fix_add(&a, &n, &cap, c);
                }
            }
        } else if (r0[i].x != E[i].x || r0[i].y != E[i].y || s0[i].x != E[i].w || s0[i].y != E[i].h) {
            FixChange c = { FX_ELEMENT, i, 0, r0[i].x, r0[i].y, s0[i].x, s0[i].y, E[i].x, E[i].y, E[i].w, E[i].h };
            fix_add(&a, &n, &cap, c);
        }
    }
    free(orig); free(r0); free(s0);
    *out = a;
    return n;
}

void fix_describe(const FixChange *c, char *buf, size_t n)
{
    const Elem *e = &E[c->idx];
    char t[32]; int j = 0;
    while (j < (int)sizeof t - 1 && j < e->tlen && e->text[j] != '\n') { t[j] = e->text[j]; j++; }
    t[j] = 0;
    if (c->kind == FX_ELEMENT)
        snprintf(buf, n, "#%d %s \"%s\": x=%g y=%g w=%g h=%g  ->  x=%g y=%g w=%g h=%g", c->idx + 1, e->id, t, c->ox, c->oy, c->ow, c->oh, c->nx, c->ny, c->nw, c->nh);
    else if (c->kind == FX_POINT)
        snprintf(buf, n, "#%d point %d: (%g, %g)  ->  (%g, %g)", c->idx + 1, c->end + 1, c->ox, c->oy, c->nx, c->ny);
    else
        snprintf(buf, n, "#%d %s end: (%g, %g)  ->  (%g, %g)", c->idx + 1, c->end ? "last" : "first", c->ox, c->oy, c->nx, c->ny);
}

int fix_file(const char *file, const char *out)
{
    FixChange *ch = NULL;
    CkIssue *left = NULL;
    int n, i, remaining, status;
    if (!load_uxf(file)) { fprintf(stderr, "%s: cannot read it as a UMLet diagram\n", file); return 2; }
    n = fix_document(&ch);
    for (i = 0; i < n; i++) { char line[400]; fix_describe(&ch[i], line, sizeof line); printf("  %s\n", line); }
    free(ch);
    if ((n > 0 || out) && !save_uxf(out ? out : file)) { fprintf(stderr, "%s: cannot write it\n", out ? out : file); clear_all(); return 2; }
    remaining = check_document(&left);
    printf("%s: %d change%s%s%s", file, n, n == 1 ? "" : "s", out ? ", written to " : (n ? ", written back" : ", nothing to do"), out ? out : "");
    if (remaining) printf("; %d thing%s left for a person:\n", remaining, remaining == 1 ? "" : "s"); else printf("; nothing left\n");
    for (i = 0; i < remaining; i++) { char line[400]; check_describe(&left[i], line, sizeof line); printf("  %s\n", line); }
    status = remaining ? 1 : 0;
    free(left);
    clear_all();
    return status;
}
