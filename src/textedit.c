/* textedit.c -- the text cursor and the selection in the Properties box, and the movements and deletions that work on the text of an element. */
#include "textedit.h"
#include <stdlib.h>
#include <string.h>

bool ed_focus = false;
int ed_pos = 0;


int ed_line_start(const Elem *e, int pos)
{
    while (pos > 0 && e->text[pos - 1] != '\n') pos--;
    return pos;
}
int ed_line_end(const Elem *e, int pos)
{
    while (pos < e->tlen && e->text[pos] != '\n') pos++;
    return pos;
}
int ed_utf8_fix(const Elem *e, int pos)
{
    while (pos > 0 && pos < e->tlen && ((unsigned char)e->text[pos] & 0xC0) == 0x80) pos--;
    return pos;
}

/* ---- text selection in the editor ----
 * The selection is [anchor, ed_pos) in either order.  `ed_anchor` < 0 = none.  Code elsewhere sets ed_pos directly (focus, new
 * element, ...) without knowing about the selection, so a selection only counts while ed_pos still equals the position it was made
 * at AND it belongs to the same element: anything else silently drops it. */
int ed_anchor = -1, ed_sel_pos = -1;
static unsigned ed_sel_uid = 0;
bool ed_drag = false;                          /* the left button went down in the editor and is still held */
bool ed_sel(const Elem *e, int *a, int *b)
{
    if (ed_anchor < 0 || ed_sel_uid != e->uid || ed_sel_pos != ed_pos || ed_anchor > e->tlen || ed_pos > e->tlen || ed_anchor == ed_pos) return false;
    *a = ed_anchor < ed_pos ? ed_anchor : ed_pos; *b = ed_anchor < ed_pos ? ed_pos : ed_anchor;
    return true;
}
/* Move the cursor to `np`; with `extend` the selection grows from where it started, otherwise it is dropped. */
void ed_move(const Elem *e, int np, bool extend)
{
    int a, b;
    if (extend && ed_anchor >= 0 && ed_sel_uid == e->uid && ed_sel_pos == ed_pos && ed_anchor <= e->tlen) { /* keep the anchor */ }
    else if (extend) ed_anchor = ed_pos;
    else ed_anchor = -1;
    (void)a; (void)b;
    ed_pos = np; ed_sel_pos = np; ed_sel_uid = e->uid;
}
void ed_select(const Elem *e, int anchor, int pos) { ed_anchor = anchor; ed_pos = pos; ed_sel_pos = pos; ed_sel_uid = e->uid; }
/* Remove the selected text; the cursor goes to where it was. Returns true if something was removed. */
bool ed_del_sel(Elem *e)
{
    int a, b;
    if (!ed_sel(e, &a, &b)) return false;
    text_remove(e, a, b - a);
    ed_pos = a; ed_anchor = -1; ed_sel_pos = a; ed_sel_uid = e->uid;
    return true;
}
/* character classes for word movement: 0 blank, 1 word (letters, digits, _, anything non-ASCII), 2 punctuation */
static int ed_cls(unsigned char c) { return (c == ' ' || c == '\t' || c == '\n') ? 0 : ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c >= 0x80) ? 1 : 2; }
int ed_word_left(const Elem *e, int pos)
{
    while (pos > 0 && ed_cls((unsigned char)e->text[pos - 1]) == 0) pos--;
    if (pos > 0) { int c = ed_cls((unsigned char)e->text[pos - 1]); while (pos > 0 && ed_cls((unsigned char)e->text[pos - 1]) == c) pos--; }
    return pos;
}
int ed_word_right(const Elem *e, int pos)
{
    if (pos < e->tlen) { int c = ed_cls((unsigned char)e->text[pos]); if (c) while (pos < e->tlen && ed_cls((unsigned char)e->text[pos]) == c) pos++; }
    while (pos < e->tlen && ed_cls((unsigned char)e->text[pos]) == 0 && e->text[pos] != '\n') pos++;
    return pos;
}
/* the run of same-class characters around pos (double-click): [*a, *b) */
void ed_word_range(const Elem *e, int pos, int *a, int *b)
{
    int c;
    if (pos >= e->tlen || e->text[pos] == '\n') { if (pos > 0 && e->text[pos - 1] != '\n') pos--; else { *a = *b = pos; return; } }
    c = ed_cls((unsigned char)e->text[pos]);
    *a = pos; *b = pos + 1;
    while (*a > 0 && e->text[*a - 1] != '\n' && ed_cls((unsigned char)e->text[*a - 1]) == c) (*a)--;
    while (*b < e->tlen && e->text[*b] != '\n' && ed_cls((unsigned char)e->text[*b]) == c) (*b)++;
}
int ed_prev_char(const Elem *e, int pos) { if (pos > 0) { pos--; while (pos > 0 && ((unsigned char)e->text[pos] & 0xC0) == 0x80) pos--; } return pos; }
int ed_next_char(const Elem *e, int pos) { if (pos < e->tlen) { pos++; while (pos < e->tlen && ((unsigned char)e->text[pos] & 0xC0) == 0x80) pos++; } return pos; }
/* the selected text as a NUL-terminated copy (caller frees), or NULL */
char *ed_sel_text(const Elem *e)
{
    int a, b; char *t;
    if (!ed_sel(e, &a, &b)) return NULL;
    t = xrealloc(NULL, (size_t)(b - a) + 1);
    memcpy(t, e->text + a, (size_t)(b - a)); t[b - a] = 0;
    return t;
}
/* Is there selected text in the focused editor right now? (the global Ctrl+C / Ctrl+X then mean "copy / cut this text") */
bool ed_on_help = false;              /* the editor got the focus on the file settings (nothing selected) */
/* What the Properties box edits: the one selected element; with nothing selected the file settings; NULL for several. */
Elem *ed_target(void)
{
    int i = -1, k;
    for (k = 0; k < nE; k++) if (E[k].sel) { if (i >= 0) return NULL; i = k; }
    return i >= 0 ? &E[i] : help_doc();
}
bool ed_text_selected(void)
{
    int a, b;
    Elem *t = ed_target();
    return ed_focus && t && ed_sel(t, &a, &b);
}
