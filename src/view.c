/* view.c -- the camera over the sheet and the "draw again" flag. */
#include "view.h"

View cam = { 0, 0, 1 };
bool dirty = true;        /* scene needs re-render */

float sxf(float wx) { return (wx - cam.x)*cam.zoom; }
float syf(float wy) { return (wy - cam.y)*cam.zoom; }
Vector2 to_world(Vector2 s) { return (Vector2){ s.x/cam.zoom + cam.x, s.y/cam.zoom + cam.y }; }
