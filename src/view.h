/* view.h -- where the sheet is looked at (see view.c). */
#ifndef UMLEC_VIEW_H
#define UMLEC_VIEW_H
#include "../amalgam/raylib_amalgam.h"          /* only for its types */
#include "util.h"

typedef struct { float x, y, zoom; } View;      /* x, y: the world point at the top-left of the window; zoom: pixels per world unit */
extern View cam;
extern bool dirty;                              /* the scene needs to be drawn again */
float sxf(float wx);                            /* world x -> screen x */
float syf(float wy);
Vector2 to_world(Vector2 s);                    /* screen point -> world point */

#endif
