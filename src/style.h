/* style.h -- the markup of an element (see style.c). */
#ifndef UMLEC_STYLE_H
#define UMLEC_STYLE_H
#include "model.h"

void parse_style(Elem *e);      /* fill the cached fields of e from its text */
void style_ensure(Elem *e);     /* parse_style, unless e is already parsed */

#endif
