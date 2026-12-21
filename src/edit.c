/* edit.c -- operations on the selected elements: move, delete, duplicate. */
#include "edit.h"
#include "view.h"
#include <stdlib.h>
#include <string.h>

void move_selected(float dx, float dy)
{
    int i;
    for (i = 0; i < nE; i++) if (E[i].sel) { E[i].x += dx; E[i].y += dy; }
}

void delete_selected(void)
{
    int i, o = 0;
    for (i = 0; i < nE; i++) {
        if (E[i].sel) elem_free(&E[i]);
        else E[o++] = E[i];
    }
    nE = o;
    touch(); dirty = true;
}

static int cmp_z_asc_idx(const void *pa, const void *pb)
{
    unsigned za = E[*(const int *)pa].z, zb = E[*(const int *)pb].z;
    return za < zb ? -1 : (za > zb ? 1 : 0);
}

void duplicate_selected(void)
{
    int n0 = nE, i, k, ns = 0, *src = xrealloc(NULL, ((size_t)nE + 1)*sizeof(int));
    for (i = 0; i < n0; i++) if (E[i].sel) src[ns++] = i;
    qsort(src, (size_t)ns, sizeof(int), cmp_z_asc_idx);                  /* bottom to top: the copies keep the stacking order */
    for (k = 0; k < ns; k++) {
        i = src[k];
        {
            int j = elem_add(E[i].id, E[i].x + 20, E[i].y + 20, E[i].w, E[i].h, E[i].text, E[i].tlen);
            if (E[i].extra) E[j].extra = xstrndup(E[i].extra, strlen(E[i].extra));
            if (E[i].kind == K_REL) {
                E[j].npts = E[i].npts;
                E[j].pts = xrealloc(NULL, E[i].npts*sizeof(Pt));
                memcpy(E[j].pts, E[i].pts, E[i].npts*sizeof(Pt));
            }
            E[j].sel = true;
        }
        E[i].sel = false;     /* E may have been reallocated; index stays valid */
    }
    free(src);
    touch(); dirty = true;
}
