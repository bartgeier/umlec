/* palette.h -- the palettes of element templates (see palette.c). */
#ifndef UMLEC_PALETTE_H
#define UMLEC_PALETTE_H
#include "model.h"

typedef struct { char name[24]; Elem e; } PItem;                    /* an item: its label and the template element */
typedef struct { const char *name; PItem *it; int n; } Palette;
extern Palette PAL[6];
extern int npal;
void palettes_init(void);                                           /* make the palettes (once) */
int place_template(const Elem *t, float x, float y);                /* copy t to the sheet at (x, y), select it and give it the text cursor; returns its index */

#endif
