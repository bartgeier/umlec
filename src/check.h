/* check.h -- does a diagram connect the way UMLet will read it? (see check.c) */
#ifndef UMLEC_CHECK_H
#define UMLEC_CHECK_H
#include "model.h"

/* UMLet (Stickables.java): the first and the last point of an arrow stick to every element whose border they are LESS than 9 away from
 * (DEFAULT_GRID_SIZE - 1). A stuck end follows the element when it is moved or resized; an end that is not stuck stays where it is. */
#define STICK_DIST 9.0f

/* An end this close (px) to the border of a use case counts as on it: a whole-number point cannot lie exactly on a slanted side. */
#define ON_BORDER 0.75f

typedef enum {
    CK_OFF_BORDER,      /* the end is stuck to an element but not ON its border: a gap or an overlap (dist = how far) */
    CK_NOT_STUCK,       /* the end is close to an element (dist px) but not close enough: it will not follow it */
    CK_AMBIGUOUS,       /* the end is stuck to two elements at once (el, el2) */
    CK_OFF_GRID,        /* the position or size of an element is not a multiple of the grid of 10 (el; rel = -1) */
    CK_POINT_OFF_GRID,  /* a point between the two ends of an arrow is not on the grid of 10 (rel = el = the arrow; end = the point's index) */
    CK_NOT_STRAIGHT     /* a segment of an arrow is almost horizontal or vertical but not quite (rel = el = the arrow; end = the segment's first point; dist = px off) */
} CkKind;
#define STRAIGHT_MAX 10.0f      /* a segment that is less than this off an axis, and at least STRAIGHT_LEN long, was meant to be straight */
#define STRAIGHT_LEN 20.0f

typedef struct { CkKind kind; int rel, end, el, el2; float dist; } CkIssue;   /* indexes into E[]; end: 0 = first point, 1 = last point */

/* The distance from the absolute point (px, py) to the sticking border of element e, the way UMLet measures it: the border of a
 * use case is an octagon, any other element is its rectangle. */
float stick_dist(const Elem *e, float px, float py);

/* The sticking polygon of element e in the diagram (absolute points, in order; the last one connects to the first); returns how many points (4 or 8). */
int stick_polygon(const Elem *e, Pt out[8]);

/* Where UMLet puts point `i` of arrow r in the diagram: the integer part of the arrow's position plus the integer part of the point. */
Pt rel_end_abs(const Elem *r, int i);

/* Check the open document. Returns the number of issues; *out is a new array (free it), or NULL when there are none. */
int check_document(CkIssue **out);

/* umlec --check FILE...: print what is wrong with each file; the exit status: 0 nothing found, 1 something found, 2 a file could not be read. */
int check_files(int n, char **files);

/* One line of text for an issue (no newline). */
void check_describe(const CkIssue *c, char *buf, size_t n);

#endif
