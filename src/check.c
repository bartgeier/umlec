/* check.c -- finds the places where a diagram does not connect the way UMLet will read it: arrow ends that float next to an element,
 * ends that stick without touching, and elements off UMLet's grid. No window code.
 * UMLet's .uxf has no attachment field. It derives it from the coordinates every time a diagram is loaded and an element is moved
 * (Stickables.java, StickingPolygon.java): so a file drawn by a program must put its arrow ends exactly where UMLet will look. */
#include "check.h"
#include "uxf.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static float seg_dist(float px, float py, float ax, float ay, float bx, float by)
{
    float dx = bx - ax, dy = by - ay, m = dx*dx + dy*dy, u = 0, qx, qy;
    if (m == 0) return hypotf(px - ax, py - ay);
    u = ((px - ax)*dx + (py - ay)*dy)/m;
    u = u < 0 ? 0 : (u > 1 ? 1 : u);
    qx = ax + u*dx; qy = ay + u*dy;
    return hypotf(px - qx, py - qy);
}

int stick_polygon(const Elem *e, Pt out[8])
{
    float x = (float)(int)e->x, y = (float)(int)e->y, w = (float)(int)e->w, h = (float)(int)e->h;     /* UMLet works with whole numbers */
    int n, i;
    if (e->shape == SH_ELLIPSE) {            /* UseCase.java: an octagon */
        float q[8][2] = { { w/4, 0 }, { w*3/4, 0 }, { w, h/4 }, { w, h*3/4 }, { w*3/4, h }, { w/4, h }, { 0, h*3/4 }, { 0, (float)(int)(h/4) } };
        for (i = 0; i < 8; i++) { out[i].x = x + q[i][0]; out[i].y = y + q[i][1]; }
        n = 8;
    } else {                                 /* SimpleStickingPolygonGenerator: the rectangle */
        float q[4][2] = { { 0, 0 }, { w, 0 }, { w, h }, { 0, h } };
        for (i = 0; i < 4; i++) { out[i].x = x + q[i][0]; out[i].y = y + q[i][1]; }
        n = 4;
    }
    return n;
}

float stick_dist(const Elem *e, float px, float py)
{
    Pt P[8];
    int n = stick_polygon(e, P), i;
    float best = 1e30f;
    for (i = 0; i < n; i++) {
        int j = (i + 1) % n;
        float d = seg_dist(px, py, P[i].x, P[i].y, P[j].x, P[j].y);
        if (d < best) best = d;
    }
    return best;
}

Pt rel_end_abs(const Elem *r, int i)
{
    Pt p = { (float)((int)r->x + (int)r->pts[i].x), (float)((int)r->y + (int)r->pts[i].y) };      /* (int) cuts towards zero, as Java's intValue() */
    return p;
}

static void ck_add(CkIssue **a, int *n, int *cap, CkKind kind, int rel, int end, int el, int el2, float dist)
{
    CkIssue *c;
    if (*n == *cap) { *cap = *cap ? *cap*2 : 16; *a = xrealloc(*a, (size_t)*cap*sizeof(CkIssue)); }
    c = &(*a)[(*n)++];
    c->kind = kind; c->rel = rel; c->end = end; c->el = el; c->el2 = el2; c->dist = dist;
}

int check_document(CkIssue **out)
{
    CkIssue *a = NULL;
    int n = 0, cap = 0, i, k, end;
    for (i = 0; i < nE; i++) {
        const Elem *e = &E[i];
        if (e->kind == K_REL) continue;
        if (fmodf(e->x, 10) != 0 || fmodf(e->y, 10) != 0 || fmodf(e->w, 10) != 0 || fmodf(e->h, 10) != 0) ck_add(&a, &n, &cap, CK_OFF_GRID, -1, 0, i, -1, 0);
    }
    for (i = 0; i < nE; i++) {
        const Elem *r = &E[i];
        if (r->kind != K_REL || r->npts < 2) continue;
        for (end = 0; end < 2; end++) {
            Pt p = rel_end_abs(r, end ? r->npts - 1 : 0);
            int near_el = -1, second = -1;
            float near_d = 1e30f;
            for (k = 0; k < nE; k++) {
                float d;
                if (E[k].kind == K_REL) continue;
                d = stick_dist(&E[k], p.x, p.y);
                if (d < near_d) { near_d = d; near_el = k; }
            }
            if (near_el < 0) continue;
            for (k = 0; k < nE && near_d < STICK_DIST; k++)           /* a second element that holds the end as well */
                if (k != near_el && E[k].kind != K_REL && stick_dist(&E[k], p.x, p.y) < STICK_DIST) { second = k; break; }
            if (near_d < STICK_DIST) {
                if (near_d > ON_BORDER) ck_add(&a, &n, &cap, CK_OFF_BORDER, i, end, near_el, -1, near_d);
                if (second >= 0) ck_add(&a, &n, &cap, CK_AMBIGUOUS, i, end, near_el, second, near_d);
            } else if (near_d <= 20.0f) ck_add(&a, &n, &cap, CK_NOT_STUCK, i, end, near_el, -1, near_d);
        }
    }
    for (i = 0; i < nE; i++) {                                         /* the points of an arrow between the ends, and the segments */
        const Elem *r = &E[i];
        if (r->kind != K_REL || r->npts < 2 || r->npts > REL_MAX_PTS) continue;
        for (k = 1; k < r->npts - 1; k++) {
            Pt p = rel_end_abs(r, k);
            if (fmodf(p.x, 10) != 0 || fmodf(p.y, 10) != 0) ck_add(&a, &n, &cap, CK_POINT_OFF_GRID, i, k, i, -1, 0);
        }
        for (k = 0; k < r->npts - 1; k++) {
            Pt p = rel_end_abs(r, k), q = rel_end_abs(r, k + 1);
            float dx = fabsf(q.x - p.x), dy = fabsf(q.y - p.y);
            if (dy > 0 && dy < STRAIGHT_MAX && dx >= STRAIGHT_LEN) ck_add(&a, &n, &cap, CK_NOT_STRAIGHT, i, k, i, -1, dy);
            else if (dx > 0 && dx < STRAIGHT_MAX && dy >= STRAIGHT_LEN) ck_add(&a, &n, &cap, CK_NOT_STRAIGHT, i, k, i, -1, dx);
        }
    }
    *out = a;
    return n;
}

static void describe_elem(const Elem *e, int idx, char *buf, size_t n)
{
    char t[32]; int j = 0;
    while (j < (int)sizeof t - 1 && j < e->tlen && e->text[j] != '\n') { t[j] = e->text[j]; j++; }
    t[j] = 0;
    if (j) snprintf(buf, n, "#%d %s \"%s\"", idx + 1, e->id, t); else snprintf(buf, n, "#%d %s", idx + 1, e->id);
}

void check_describe(const CkIssue *c, char *buf, size_t n)
{
    char a[128], b[128];
    describe_elem(&E[c->el], c->el, a, sizeof a);
    switch (c->kind) {
    case CK_OFF_BORDER:
        snprintf(buf, n, "#%d %s end: %.1f px from the border of %s - it follows that element but does not touch it", c->rel + 1, c->end ? "last" : "first", c->dist, a);
        break;
    case CK_NOT_STUCK:
        snprintf(buf, n, "#%d %s end: %.1f px from the border of %s - too far (UMLet needs less than %.0f): it will not follow it", c->rel + 1, c->end ? "last" : "first", c->dist, a, STICK_DIST);
        break;
    case CK_AMBIGUOUS:
        describe_elem(&E[c->el2], c->el2, b, sizeof b);
        snprintf(buf, n, "#%d %s end: stuck to %s and to %s at the same time", c->rel + 1, c->end ? "last" : "first", a, b);
        break;
    case CK_POINT_OFF_GRID: {
        Pt p = rel_end_abs(&E[c->rel], c->end);
        snprintf(buf, n, "#%d point %d (%g, %g): not on the grid of 10", c->rel + 1, c->end + 1, p.x, p.y);
        break;
    }
    case CK_NOT_STRAIGHT: {
        Pt p = rel_end_abs(&E[c->rel], c->end), q = rel_end_abs(&E[c->rel], c->end + 1);
        snprintf(buf, n, "#%d segment %d-%d (%g, %g) to (%g, %g): %.0f px off %s - not quite %s", c->rel + 1, c->end + 1, c->end + 2, p.x, p.y, q.x, q.y, c->dist,
                 fabsf(q.y - p.y) < fabsf(q.x - p.x) ? "horizontal" : "vertical", fabsf(q.y - p.y) < fabsf(q.x - p.x) ? "horizontal" : "vertical");
        break;
    }
    default:
        snprintf(buf, n, "%s: position or size is not a multiple of 10 (x=%g y=%g w=%g h=%g)", a, E[c->el].x, E[c->el].y, E[c->el].w, E[c->el].h);
    }
}

/* umlec --check FILE...: print what is wrong with each file. Returns the exit status: 0 nothing found, 1 something found, 2 a file could not be read. */
int check_files(int n, char **files)
{
    int f, status = 0;
    for (f = 0; f < n; f++) {
        CkIssue *a = NULL;
        int i, k, issues, arrows = 0;
        if (!load_uxf(files[f])) { fprintf(stderr, "%s: cannot read it as a UMLet diagram\n", files[f]); status = 2; continue; }
        for (i = 0; i < nE; i++) arrows += E[i].kind == K_REL;
        issues = check_document(&a);
        if (!issues) printf("%s: ok (%d elements, %d of them arrows)\n", files[f], nE, arrows);
        else {
            printf("%s: %d thing%s to look at (%d elements, %d of them arrows)\n", files[f], issues, issues == 1 ? "" : "s", nE, arrows);
            for (k = 0; k < issues; k++) { char line[400]; check_describe(&a[k], line, sizeof line); printf("  %s\n", line); }
            if (status == 0) status = 1;
        }
        free(a);
        clear_all();
    }
    return status;
}
