/* pick.h -- hit testing and selection (see pick.c). */
#ifndef UMLEC_PICK_H
#define UMLEC_PICK_H
#include "model.h"

int hit_test(Vector2 w);        /* which element does a click at world point w pick? (-1: none) */

/* What is under the mouse on a SELECTED arrow?  m is in screen coordinates.  Order: a point circle, the middle
 * square, then the line itself (clicking the line adds a joint there). */
enum { RH_NONE, RH_POINT, RH_MID, RH_LINE };
typedef struct { int kind, idx; Pt at; } RelHit;     /* idx: point index (RH_POINT) or segment index (RH_LINE); at: world position on the line */
RelHit rel_hit(const Elem *e, Vector2 m);

int sel_count(void);
int sel_first(void);
void sel_clear(void);
int rubber_select(Rectangle r, bool cross);   /* rubber-band selection in world coordinates; returns how many were newly selected */

#endif
