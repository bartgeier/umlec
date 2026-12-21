/* clipboard.c -- copy and paste of elements as .uxf text (the part that does not need the window).
 * Copy puts the selected elements on the clipboard as .uxf text (so it also works between two umlec
 * windows, or from a text editor); paste adds them back shifted by 20 units, cascading on repeated
 * pastes, and selects them.  Cut = copy + delete.  All changes go through touch(), so they are undoable. */
#include "clipboard.h"
#include "textedit.h"
#include "uxf.h"
#include "view.h"
#include <stdlib.h>

char *clip_buf = NULL;      /* our own copy of the last Ctrl+C (used when the OS clipboard holds something else) */
int paste_n = 0;            /* pastes since the last copy: the offset grows by 20 units each time */

/* Serialise the selection into clip_buf; returns the number of elements copied (0 = nothing selected). */
int clip_store(void)
{
    int i, n = 0;
    Str b;
    for (i = 0; i < nE; i++) n += E[i].sel;
    if (!n) return 0;
    b = uxf_to_string(true);
    free(clip_buf);
    clip_buf = b.s;
    paste_n = 0;
    return n;
}

/* Insert the elements of .uxf text and make them the selection; returns how many were added. */
int clip_insert(const char *xml)
{
    int n0 = nE, i, n;
    float off = 20.0f*(float)(paste_n + 1);
    if (!clip_has_diagram(xml)) return 0;
    n = uxf_parse(xml, off, off, true);
    if (!n) return 0;
    paste_n++;
    for (i = 0; i < n0; i++) E[i].sel = false;
    touch(); dirty = true; ed_focus = false;
    return n;
}
