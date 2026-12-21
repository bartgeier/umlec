/* fix.h -- put a diagram right for UMLet: elements on the grid, arrow ends on the borders (see fix.c) */
#ifndef UMLEC_FIX_H
#define UMLEC_FIX_H
#include "check.h"

typedef enum { FX_ELEMENT, FX_END, FX_POINT } FixKind;   /* FX_POINT: a point between the ends (end = its index) */
/* what was changed: an element (idx; rect old -> new) or an arrow end (idx = the arrow, end; point old -> new) */
typedef struct { FixKind kind; int idx, end; float ox, oy, ow, oh, nx, ny, nw, nh; } FixChange;

/* Fix the open document: every element goes onto the grid of 10 (its position and its size are rounded, each to a multiple of 10); then every arrow end that --check would report
 * as off the border or too far (up to 20 px, which also covers what the grid moved) is put ON the border of the nearest element,
 * sliding along its last segment so a straight arrow stays straight. The text of the elements
 * is never touched. Returns the number of changes; *out is a new array (free it), or NULL. */
int fix_document(FixChange **out);

void fix_describe(const FixChange *c, char *buf, size_t n);

/* umlec --fix FILE [--out FILE2]: fix FILE and write it back (or to FILE2) and say what was done. Exit status: 0 everything is right now,
 * 1 something is left that needs a person (it is listed), 2 the file could not be read or written. */
int fix_file(const char *file, const char *out);

#endif
