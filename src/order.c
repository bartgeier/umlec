/* order.c -- the order the elements are drawn in, and clicked in the other way round. */
#include "order.h"
#include "style.h"
#include <stdlib.h>

/* ---- draw order: sorted by layer (higher on top); inside a layer by z (higher on top; the first element of a UMLet
 * file has the highest z) ---- */
int *ord;                 /* element indexes, bottom to top */
int nord;
static int capord;
typedef struct { int layer; unsigned z; int idx; } OrdKey;
static int cmp_ord(const void *a, const void *b)
{
    const OrdKey *x = (const OrdKey *)a, *y = (const OrdKey *)b;
    if (x->layer != y->layer) return x->layer < y->layer ? -1 : 1;
    if (x->z != y->z) return x->z < y->z ? -1 : 1;
    return x->idx < y->idx ? -1 : (x->idx > y->idx ? 1 : 0);
}
void ensure_order(void)
{
    OrdKey *k;
    int i;
    if (!order_dirty && nord == nE) return;
    k = xrealloc(NULL, ((size_t)nE + 1)*sizeof(OrdKey));
    for (i = 0; i < nE; i++) { style_ensure(&E[i]); k[i].layer = E[i].layer; k[i].z = E[i].z; k[i].idx = i; }
    qsort(k, (size_t)nE, sizeof(OrdKey), cmp_ord);
    if (nE > capord) { capord = nE + 64; ord = xrealloc(ord, (size_t)capord*sizeof(int)); }
    for (i = 0; i < nE; i++) ord[i] = k[i].idx;
    nord = nE;
    free(k);
    order_dirty = false;
}
