/* undo.h -- undo / redo (see undo.c). */
#ifndef UMLEC_UNDO_H
#define UMLEC_UNDO_H
#include "model.h"

enum { UC_ACTION, UC_TYPE, UC_NUDGE }; /* undo step kinds: a burst of typing, or of arrow-key nudges, merges into one step */
extern int pending_kind;
extern bool type_break_after;          /* the last typed character ended a word: the NEXT typing starts a new undo step */
extern bool break_next;

#define UNDO_MAX 200
typedef struct Rec Rec;                /* one element as it was (immutable, reference counted, shared between states) */
typedef struct { Rec **r; int n; unsigned id; char *help; int hlen; } Snap;       /* one state of the document; help: the file settings */
extern Snap *hist;
extern int nhist, caphist, hcur;
extern size_t undo_bytes;
extern unsigned snap_serial, saved_id, committed_rev;
extern int last_kind;
extern double last_t;

void undo_commit(int kind, double now);   /* record the document as a new state (nothing happens if it did not change) */
void undo_reset(void);                    /* forget the history; the document is the saved baseline */
bool can_undo(void);
bool can_redo(void);
bool undo_back(double now);               /* go one state back: true if the document changed */
bool undo_forward(double now);
void snap_free(Snap *s);
bool save_doc(const char *path, double now);   /* commit, write the file, and make this state the saved one */

#endif
