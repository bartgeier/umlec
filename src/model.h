/* model.h -- the diagram in memory (see model.c). */
#ifndef UMLEC_MODEL_H
#define UMLEC_MODEL_H
#include "../amalgam/raylib_amalgam.h"          /* only for its types: Color, Rectangle */
#include "util.h"

typedef enum { K_BOX, K_NOTE, K_REL } Kind;
typedef enum { SH_RECT, SH_ELLIPSE, SH_ROUND, SH_NONE, SH_ACTOR, SH_SPECIAL } Shape;
typedef enum { ST_NONE, ST_INITIAL, ST_FINAL, ST_DECISION, ST_TERMINATION, ST_FLOWFINAL, ST_HISTORY, ST_HISTORY_DEEP } SpecialType;
typedef struct { float x, y; } Pt;
typedef struct { int off, len; unsigned char divider, underline, bold, italic; } Ln;

typedef struct {
    char id[40];                 /* UMLet element id, preserved on save */
    Kind kind;
    Shape shape;
    float x, y, w, h;            /* world units (UMLet zoom 100%) */
    char *text; int tlen, tcap;  /* panel_attributes */
    char *extra;                 /* additional_attributes (non-relations, kept raw) */
    Pt *pts; int npts;           /* relations: points relative to (x,y) */
    bool sel;
    unsigned uid;                /* stable identity for undo/redo (never reused, not saved in .uxf) */
    unsigned z;                  /* stacking inside a layer: higher = on top. UMLet files list elements top-first. */
    /* parsed from text (cache) */
    bool parsed;
    Ln *ln; int nln;
    Color fg, bg;
    bool hasbg, classHeader;
    unsigned char dashed;        /* line style, UMLet's lt=: 0 solid, 1 dashed (.), 2 dotted (..) */
    int layer;                   /* UMLet `layer=`: higher layers are drawn on top (default 0, arrows 1) */
    int stype;                   /* SpecialType, from `type=` of UMLSpecialState */
    float lw;
    int halign;                  /* 0 left, 1 center, 2 right */
    bool wrap;                   /* style=wordwrap: long lines are wrapped at the width of the element (UMLet) */
    bool halign_set;             /* halign= was given: it then holds for the whole element (otherwise states and classes switch to left after the first `--`) */
    int valign;                  /* 0 top, 1 center, 2 bottom (UMLet: states / use cases default to center, the rest to top) */
    int etx_off[4], etx_len[4];  /* relation end texts m1 m2 r1 r2: where the value is in `text` (len 0 = none) */
    short epx[5], epy[5];        /* their displacements (m1pos= m2pos= r1pos= r2pos=) and that of the middle text (cpos=) */
    unsigned char cbase;         /* cbase= for the middle text: 1 up, 2 down, 4 right, 8 left */
    int ltok, rtok;              /* relation end symbols: 0 none,1 open,2 hollow tri,3 filled tri,4 hollow dia,5 filled dia */
} Elem;

/* The "file settings": UMLet's <help_text> section - free text stored in the diagram file (it can hold lines such as
 * fontfamily= / fontsize= and notes). Shown and edited in the Properties box while nothing is selected. It is kept in an Elem
 * only so that the text editor works on it unchanged; it is never part of E[] and never drawn on the sheet. */
#define HELP_UID 0xFFFFFFFFu
/* Shown when a diagram has no <help_text> (UMLet's rule): comment lines to uncomment, one per choice. Unchanged, it is not saved. */
#define SETTINGS_DEFAULT "// fontsize=14\n// fontfamily=SansSerif\n// fontfamily=Serif\n// fontfamily=Monospaced"
#define REL_MAX_PTS 128

/* the document being edited */
extern Elem *E;
extern int nE, capE;
extern unsigned uid_counter, z_counter;
extern Elem help;
extern char cur_path[1024];
extern bool modified;
extern unsigned rev;
extern bool order_dirty;
void touch(void);               /* the document changed: modified, a new revision, draw order to rebuild */

void text_set(Elem *e, const char *s, int n);
void text_insert(Elem *e, int pos, const char *s, int n);
void text_remove(Elem *e, int pos, int n);
Elem *help_doc(void);
void elem_classify(Elem *e);
int elem_add(const char *id, float x, float y, float w, float h, const char *txt, int tlen);
void elem_free(Elem *e);
void clear_all(void);
void parse_pts(Elem *e, const char *s);
Rectangle elem_bounds(const Elem *e);
Rectangle elem_cull_bounds(const Elem *e);
void rel_set_abs(Elem *e, const Pt *a, int n);
Pt rel_abs_pt(const Elem *e, int i);
Pt rel_mid(const Elem *e);
bool rel_insert_point(Elem *e, int k, Pt p);
bool rel_remove_point(Elem *e, int k);

#endif
