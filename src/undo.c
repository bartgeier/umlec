/* undo.c -- the history of the document: undo, redo, and which state is the saved one. */
#include "undo.h"
#include "uxf.h"
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ undo / redo
 * History = list of document states.  A state is an array of pointers to immutable,
 * reference-counted element records; when a state is taken, an element whose content equals
 * the same slot of the previous state shares that record, so a state costs memory only for
 * what changed.  Elements carry a stable uid so selection can follow them across states. */

struct Rec {
    int ref; size_t bytes;
    unsigned uid, z;
    char id[40]; float x, y, w, h;
    char *text; int tlen; char *extra; Pt *pts; int npts;
};

#define UNDO_BUDGET ((size_t)192 << 20)
int pending_kind = UC_ACTION;
bool type_break_after = false;  /* the last typed character ended a word: the NEXT typing starts a new undo step */
bool break_next = false;
Snap *hist;
int nhist, caphist, hcur = -1;
size_t undo_bytes = 0;
unsigned snap_serial = 0, saved_id = 0, committed_rev = 0;
int last_kind = UC_ACTION;
double last_t = -100;

static Rec *rec_new(const Elem *e)
{
    Rec *r = xrealloc(NULL, sizeof *r);
    memset(r, 0, sizeof *r);
    r->ref = 1;
    r->uid = e->uid; r->z = e->z;
    memcpy(r->id, e->id, sizeof r->id);
    r->x = e->x; r->y = e->y; r->w = e->w; r->h = e->h;
    r->text = xstrndup(e->text, (size_t)e->tlen); r->tlen = e->tlen;
    if (e->extra) r->extra = xstrndup(e->extra, strlen(e->extra));
    if (e->kind == K_REL && e->npts > 0) {
        r->npts = e->npts;
        r->pts = xrealloc(NULL, (size_t)e->npts*sizeof(Pt));
        memcpy(r->pts, e->pts, (size_t)e->npts*sizeof(Pt));
    }
    r->bytes = sizeof *r + (size_t)e->tlen + 1 + (e->extra ? strlen(e->extra) + 1 : 0) + (size_t)r->npts*sizeof(Pt);
    undo_bytes += r->bytes;
    return r;
}
static void rec_unref(Rec *r)
{
    if (--r->ref > 0) return;
    undo_bytes -= r->bytes;
    free(r->text); free(r->extra); free(r->pts); free(r);
}
static bool rec_same(const Rec *r, const Elem *e)
{
    int np = e->kind == K_REL ? e->npts : 0;
    if (r->uid != e->uid || r->z != e->z) return false;
    if (r->x != e->x || r->y != e->y || r->w != e->w || r->h != e->h || r->tlen != e->tlen) return false;
    if (strcmp(r->id, e->id) || memcmp(r->text, e->text, (size_t)e->tlen)) return false;
    if ((r->extra != NULL) != (e->extra != NULL) || (r->extra && strcmp(r->extra, e->extra))) return false;
    if (r->npts != np || (np && memcmp(r->pts, e->pts, (size_t)np*sizeof(Pt)))) return false;
    return true;
}
void snap_free(Snap *s)
{
    int i;
    for (i = 0; i < s->n; i++) rec_unref(s->r[i]);
    free(s->r);
    if (s->help) { undo_bytes -= (size_t)s->hlen + 1; free(s->help); }
    memset(s, 0, sizeof *s);
}
/* Snapshot the live document, sharing unchanged records with `prev`; returns true if identical to prev. */
static bool snap_build(Snap *ns, const Snap *prev)
{
    int i, j = 0, d;
    bool same = prev && prev->n == nE && prev->hlen == help_doc()->tlen && !memcmp(prev->help, help.text, (size_t)help.tlen);
    ns->help = xstrndup(help_doc()->text, (size_t)help.tlen); ns->hlen = help.tlen; undo_bytes += (size_t)help.tlen + 1;
    ns->n = nE;
    ns->r = xrealloc(NULL, (size_t)(nE + 1)*sizeof(Rec *));
    ns->id = ++snap_serial;
    for (i = 0; i < nE; i++) {
        Rec *shared = NULL;
        /* Match against the previous state at the aligned slot, or a few slots ahead (elements
         * deleted before this one shift the rest); an unmatched element counts as changed in place. */
        if (prev) {
            for (d = 0; d < 64 && j + d < prev->n; d++)
                if (rec_same(prev->r[j + d], &E[i])) { shared = prev->r[j + d]; if (d) same = false; j += d + 1; break; }
        }
        if (shared) { ns->r[i] = shared; shared->ref++; }
        else { ns->r[i] = rec_new(&E[i]); same = false; j++; }
    }
    return same;
}

/* Record the current document as a new history state (no-op if nothing changed). */
void undo_commit(int kind, double now)
{
    Snap ns;
    const Snap *prev = hcur >= 0 ? &hist[hcur] : NULL;
    bool same = snap_build(&ns, prev);
    committed_rev = rev;
    if (same) { snap_free(&ns); return; }         /* nothing changed: no new step */
    TRACE("undo.commit", "kind=%s elements=%d", kind == UC_TYPE ? "typing" : kind == UC_NUDGE ? "nudge" : "action", nE);
    if ((kind == UC_TYPE || kind == UC_NUDGE) && last_kind == kind && !break_next && hcur > 0 && hcur == nhist - 1 && now - last_t < 1.0) {
        snap_free(&hist[hcur]);                   /* merge a typing burst into one step */
        hist[hcur] = ns;
    } else {
        while (nhist > hcur + 1) snap_free(&hist[--nhist]);       /* a new change discards the redo branch */
        if (nhist == caphist) { caphist = caphist ? caphist*2 : 64; hist = xrealloc(hist, (size_t)caphist*sizeof(Snap)); }
        hist[nhist++] = ns;
        hcur = nhist - 1;
        while (nhist > 2 && (nhist > UNDO_MAX || undo_bytes > UNDO_BUDGET)) {   /* forget the oldest steps */
            snap_free(&hist[0]);
            memmove(&hist[0], &hist[1], (size_t)(nhist - 1)*sizeof(Snap));
            nhist--; hcur--;
        }
    }
    last_kind = kind; last_t = now;
    break_next = (kind == UC_TYPE) && type_break_after;       /* a finished word: the next typing is a new step */
    type_break_after = false;
}

/* Forget all history; the current document becomes the saved baseline. */
void undo_reset(void)
{
    while (nhist > 0) snap_free(&hist[--nhist]);
    hcur = -1; last_kind = UC_ACTION; last_t = -100;
    undo_commit(UC_ACTION, 0);
    saved_id = hist[0].id;
    modified = false;
}

static void snap_restore(const Snap *s)
{
    int i;
    clear_all();
    text_set(help_doc(), s->help, s->hlen);
    for (i = 0; i < s->n; i++) {
        const Rec *r = s->r[i];
        int j = elem_add(r->id, r->x, r->y, r->w, r->h, r->text, r->tlen);
        E[j].uid = r->uid; E[j].z = r->z;            /* same element as before: keeps its identity and stacking */
        if (r->extra) E[j].extra = xstrndup(r->extra, strlen(r->extra));
        if (E[j].kind == K_REL && r->npts > 0) {
            E[j].npts = r->npts;
            E[j].pts = xrealloc(NULL, (size_t)r->npts*sizeof(Pt));
            memcpy(E[j].pts, r->pts, (size_t)r->npts*sizeof(Pt));
        }
    }
}

bool can_undo(void) { return hcur > 0; }
bool can_redo(void) { return hcur >= 0 && hcur < nhist - 1; }

static int cmp_uint(const void *a, const void *b)
{
    unsigned x = *(const unsigned *)a, y = *(const unsigned *)b;
    return x < y ? -1 : (x > y ? 1 : 0);
}

/* Undo/redo keep each element's selection state (moving Circle and undoing does not select its glued arrow, and a
 * deselected diagram stays deselected).  Only elements that were not in the document before the step, i.e. that the
 * step brings back (a deleted class, a pasted group), become selected so you can see what returned. */
static void undo_goto(int idx)
{
    unsigned *all = xrealloc(NULL, ((size_t)nE + 1)*sizeof(unsigned));
    unsigned *seld = xrealloc(NULL, ((size_t)nE + 1)*sizeof(unsigned));
    int i, nall = 0, nsel = 0;
    for (i = 0; i < nE; i++) { all[nall++] = E[i].uid; if (E[i].sel) seld[nsel++] = E[i].uid; }
    qsort(all, (size_t)nall, sizeof(unsigned), cmp_uint);
    qsort(seld, (size_t)nsel, sizeof(unsigned), cmp_uint);
    snap_restore(&hist[idx]);
    for (i = 0; i < nE; i++) {
        if (bsearch(&E[i].uid, seld, (size_t)nsel, sizeof(unsigned), cmp_uint)) E[i].sel = true;          /* was selected */
        else if (!bsearch(&E[i].uid, all, (size_t)nall, sizeof(unsigned), cmp_uint)) E[i].sel = true;     /* came back */
    }
    free(all); free(seld);
    hcur = idx; last_kind = UC_ACTION;
    committed_rev = rev;
    modified = hist[idx].id != saved_id;
}
bool undo_back(double now) { if (rev != committed_rev) undo_commit(UC_ACTION, now); if (can_undo()) { undo_goto(hcur - 1); TRACE("undo.undo", "at=%d states=%d", hcur, nhist); return true; } return false; }
bool undo_forward(double now) { if (rev != committed_rev) undo_commit(UC_ACTION, now); if (can_redo()) { undo_goto(hcur + 1); TRACE("undo.redo", "at=%d states=%d", hcur, nhist); return true; } return false; }

bool save_doc(const char *path, double now)
{
    if (rev != committed_rev) undo_commit(UC_ACTION, now);
    if (!save_uxf(path)) { TRACE("file.save_failed", "path=%s", tq(path)); return false; }
    if (path != cur_path) snprintf(cur_path, sizeof cur_path, "%s", path);      /* Ctrl+S passes cur_path itself: a string copied onto itself is undefined, glibc empties it */
    TRACE("file.save", "path=%s elements=%d", tq(path), nE);
    modified = false;
    saved_id = hcur >= 0 ? hist[hcur].id : 0;
    return true;
}

