/* glue.h -- glued arrow ends (see glue.c). */
#ifndef UMLEC_GLUE_H
#define UMLEC_GLUE_H
#include "model.h"

/* UMLet's file format stores no attachment; an endpoint lying on an element's border counts as attached. */
typedef struct { int rel, pt, el; float fx, fy; } Glue;     /* point `pt` of arrow `rel` sits at (fx, fy) of the size of element `el` */
extern Glue *glue;
extern int nglue;
void glue_build(void);          /* collect the ends of unselected arrows that lie on the border of a selected element */
void glue_update(void);         /* put the collected ends where their elements are now */

#endif
