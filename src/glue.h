/* glue.h -- glued arrow ends (see glue.c). */
#ifndef UMLEC_GLUE_H
#define UMLEC_GLUE_H
#include "model.h"

/* UMLet's file format stores no attachment; an endpoint lying on an element's border counts as attached. */
typedef struct { int rel, pt, el; float ox, oy, ow, oh, ax, ay; } Glue;     /* point `pt` of arrow `rel` was at (ax, ay) when the element `el` had the rectangle (ox, oy, ow, oh) */
extern Glue *glue;
extern int nglue;
void glue_build(void);          /* collect the ends of unselected arrows that lie on the border of a selected element */
void glue_update(void);         /* put the collected ends where UMLet puts them for the element's rectangle now (Stickables.java: a moved side takes its ends along, a stretched side leaves them where they are) */

#endif
