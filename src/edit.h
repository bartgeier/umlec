/* edit.h -- operations on the selected elements (see edit.c). */
#ifndef UMLEC_EDIT_H
#define UMLEC_EDIT_H
#include "model.h"

void move_selected(float dx, float dy);
void delete_selected(void);
void duplicate_selected(void);      /* the copies are shifted by 20 and become the selection */

#endif
