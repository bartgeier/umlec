/* textedit.h -- the cursor and selection of the text editor (see textedit.c). */
#ifndef UMLEC_TEXTEDIT_H
#define UMLEC_TEXTEDIT_H
#include "model.h"

extern bool ed_focus;           /* the editor has the keyboard */
extern int ed_pos;              /* cursor: a byte offset in the text of the element being edited */
extern int ed_anchor, ed_sel_pos;   /* the selection is [ed_anchor, ed_pos) in either order; ed_anchor < 0: none. ed_sel_pos: where ed_pos was when it was made */
extern bool ed_drag;            /* the left button went down in the editor and is still held */
extern bool ed_on_help;         /* the editor got the focus on the file settings (nothing selected) */

int ed_line_start(const Elem *e, int pos);
int ed_line_end(const Elem *e, int pos);
int ed_utf8_fix(const Elem *e, int pos);
bool ed_sel(const Elem *e, int *a, int *b);
void ed_move(const Elem *e, int np, bool extend);
void ed_select(const Elem *e, int anchor, int pos);
bool ed_del_sel(Elem *e);
int ed_word_left(const Elem *e, int pos);
int ed_word_right(const Elem *e, int pos);
void ed_word_range(const Elem *e, int pos, int *a, int *b);
int ed_prev_char(const Elem *e, int pos);
int ed_next_char(const Elem *e, int pos);
char *ed_sel_text(const Elem *e);
Elem *ed_target(void);
bool ed_text_selected(void);

#endif
