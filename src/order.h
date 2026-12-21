/* order.h -- the stacking order of the elements (see order.c). */
#ifndef UMLEC_ORDER_H
#define UMLEC_ORDER_H
#include "model.h"

extern int *ord;        /* after ensure_order(): the indexes into E[], lowest layer first, inside a layer lowest z first */
extern int nord;
void ensure_order(void);        /* rebuilds ord[] when the document changed since (order_dirty) */

#endif
