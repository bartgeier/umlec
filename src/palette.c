/* palette.c -- the element templates of the palettes (our own, not UMLet's palette files) and putting one on the sheet.
 * Each item is a regular Elem, so previews use the normal renderer and placing one is a copy. */
#include "palette.h"
#include "pick.h"
#include "style.h"
#include "textedit.h"
#include "view.h"
#include <stdlib.h>
#include <string.h>

Palette PAL[6];
int npal = 0;

static void pal_add(Palette *p, const char *label, const char *id, float w, float h, const char *text, const char *pts)
{
    PItem *pi;
    p->it = xrealloc(p->it, (size_t)(p->n + 1)*sizeof(PItem));
    pi = &p->it[p->n++];
    memset(pi, 0, sizeof *pi);
    snprintf(pi->name, sizeof pi->name, "%s", label);
    snprintf(pi->e.id, sizeof pi->e.id, "%s", id);
    pi->e.w = w; pi->e.h = h;
    elem_classify(&pi->e);
    text_set(&pi->e, text, (int)strlen(text));
    if (pts) parse_pts(&pi->e, pts);
    parse_style(&pi->e);
}

void palettes_init(void)
{
    Palette *p;
    const char *L = "10;10;110;10";            /* 120x20 horizontal relation */
    if (npal) return;
    p = &PAL[npal++]; p->name = "UML Class";
    pal_add(p, "Class", "UMLClass", 140, 90, "ClassName\n--\n-field: int\n--\n+method(): void", NULL);
    pal_add(p, "Abstract class", "UMLClass", 140, 70, "/AbstractClass/\n--\n+method()", NULL);
    pal_add(p, "Interface", "UMLClass", 140, 70, "<<interface>>\nInterface\n--\n+method()", NULL);
    pal_add(p, "Package", "UMLPackage", 120, 70, "PackageName", NULL);
    pal_add(p, "Note", "UMLNote", 120, 60, "Note", NULL);
    pal_add(p, "Association", "Relation", 120, 20, "lt=-", L);
    pal_add(p, "Directed assoc.", "Relation", 120, 20, "lt=->", L);
    pal_add(p, "Inheritance", "Relation", 120, 20, "lt=<<-", L);
    pal_add(p, "Realization", "Relation", 120, 20, "lt=<<.", L);
    pal_add(p, "Dependency", "Relation", 120, 20, "lt=<.", L);
    pal_add(p, "Aggregation", "Relation", 120, 20, "lt=<<<<-", L);
    pal_add(p, "Composition", "Relation", 120, 20, "lt=<<<<<-", L);

    p = &PAL[npal++]; p->name = "State Machine";
    pal_add(p, "State", "UMLState", 120, 50, "State", NULL);
    pal_add(p, "State + activity", "UMLState", 140, 80, "State\n--\nentry / action\ndo / activity\nvalign=top", NULL);
    pal_add(p, "Initial", "UMLSpecialState", 20, 20, "type=initial", NULL);
    pal_add(p, "Final", "UMLSpecialState", 20, 20, "type=final", NULL);
    pal_add(p, "Decision", "UMLSpecialState", 40, 40, "type=decision", NULL);
    pal_add(p, "Termination", "UMLSpecialState", 20, 20, "type=termination", NULL);
    pal_add(p, "Flow final", "UMLSpecialState", 20, 20, "type=flow_final", NULL);
    pal_add(p, "History", "UMLSpecialState", 20, 20, "type=history_shallow", NULL);
    pal_add(p, "Deep history", "UMLSpecialState", 20, 20, "type=history_deep", NULL);
    pal_add(p, "Transition", "Relation", 120, 20, "lt=->", L);

    p = &PAL[npal++]; p->name = "Use Case";
    pal_add(p, "Actor", "UMLActor", 60, 100, "Actor", NULL);
    pal_add(p, "Use case", "UMLUseCase", 140, 50, "Use Case", NULL);
    pal_add(p, "System", "UMLGeneric", 200, 160, "System", NULL);
    pal_add(p, "Association", "Relation", 120, 20, "lt=-", L);
    pal_add(p, "Include / depend.", "Relation", 120, 20, "lt=<.", L);
    pal_add(p, "Generalization", "Relation", 120, 20, "lt=<<-", L);

    p = &PAL[npal++]; p->name = "Generic";
    pal_add(p, "Rectangle", "UMLGeneric", 100, 60, "", NULL);
    pal_add(p, "Text", "Text", 100, 30, "Text", NULL);
    pal_add(p, "Yellow box", "UMLGeneric", 100, 60, "bg=yellow\nBox", NULL);
    pal_add(p, "Note", "UMLNote", 120, 60, "Note", NULL);
    pal_add(p, "Line", "Relation", 120, 20, "lt=-", L);
    pal_add(p, "Dashed line", "Relation", 120, 20, "lt=.", L);
    pal_add(p, "Arrow", "Relation", 120, 20, "lt=->", L);
    pal_add(p, "Double arrow", "Relation", 120, 20, "lt=<->", L);

    /* every arrow we can draw, then examples of the keywords: place one and read its text in the Properties box */
    p = &PAL[npal++]; p->name = "Arrows";
    {
        static const char *PLAIN[][2] = {
            { "lt=-", "lt=-" }, { "lt=->", "lt=->" }, { "lt=<->", "lt=<->" }, { "lt=<<-", "lt=<<- inheritance" },
            { "lt=<<<-", "lt=<<<- filled" }, { "lt=<<<<-", "lt=<<<<- aggregation" }, { "lt=<<<<<-", "lt=<<<<<- composition" },
            { "lt=.", "lt=. dashed" }, { "lt=<.", "lt=<. dependency" }, { "lt=<<.", "lt=<<. realization" }, { "lt=..", "lt=.. dotted" },
            { "lt=<..", "lt=<.." } };
        static const char *EXAMPLE[][2] = {
            { "lt=-\nm1=1\nm2=0..*", "m1  m2  (ends)" },
            { "lt=-\nr1=owner\nr2=items", "r1  r2  (roles)" },
            { "lt=->\nuses", "middle text" },
            { "lt=->\nm2=two\\nlines", "\\n  (new line)" },
            { "lt=->\nm1=moved\nm1pos=15,12", "m1pos=x,y" },
            { "lt=->\nm2=moved\nm2pos=-15,12", "m2pos=x,y" },
            { "lt=-\nr1=moved\nr1pos=15,-8", "r1pos=x,y" },
            { "lt=-\nr2=moved\nr2pos=-15,-8", "r2pos=x,y" },
            { "lt=->\nshifted\ncpos=0,20", "cpos=x,y  (middle)" },
            { "lt=->\nbelow\ncbase=d", "cbase=u d r l" },
            { "lt=->\nfg=blue\nblue", "fg=colour" },
            { "lt=->\nlw=3\nthick", "lw=width" },
            { "lt=<<<<-\nm1=1\nm2=*\nr1=whole\nr2=part\nhas", "all together" } };
        int k;
        for (k = 0; k < (int)(sizeof PLAIN/sizeof PLAIN[0]); k++) pal_add(p, PLAIN[k][1], "Relation", 120, 20, PLAIN[k][0], L);
        for (k = 0; k < (int)(sizeof EXAMPLE/sizeof EXAMPLE[0]); k++) {
            bool all = k == (int)(sizeof EXAMPLE/sizeof EXAMPLE[0]) - 1;      /* "all together" needs a longer arrow */
            pal_add(p, EXAMPLE[k][1], "Relation", all ? 220 : 160, 50, EXAMPLE[k][0], all ? "10;25;210;25" : "10;25;150;25");
        }
    }

    /* "Colors" (UMLet calls it "Generic Colors"): one use case per colour, in UMLet's two columns */
    p = &PAL[npal++]; p->name = "Colors";
    {
        static const char *COLOR[] = { "red", "white", "green", "light_gray", "blue", "gray", "yellow", "dark_gray",
                                       "orange", "black", "magenta", "pink", "cyan", "#3c7a00" };
        char text[80], label[24];
        int k;
        for (k = 0; k < (int)(sizeof COLOR/sizeof COLOR[0]); k++) {
            snprintf(text, sizeof text, "%s\nbg=%s%s", COLOR[k], COLOR[k], !strcmp(COLOR[k], "black") ? "\nfg=white" : "");
            snprintf(label, sizeof label, "bg=%s", COLOR[k]);
            pal_add(p, label, "UMLUseCase", 110, 40, text, NULL);
        }
        pal_add(p, "transparency=0", "UMLUseCase", 110, 40, "cyan opaque\nbg=cyan\ntransparency=0\nlayer=1", NULL);
    }
}

int place_template(const Elem *t, float x, float y)
{
    int i;
    sel_clear();
    i = elem_add(t->id, x, y, t->w, t->h, t->text, t->tlen);
    if (t->kind == K_REL) {
        E[i].npts = t->npts;
        E[i].pts = xrealloc(NULL, (size_t)t->npts*sizeof(Pt));
        memcpy(E[i].pts, t->pts, (size_t)t->npts*sizeof(Pt));
    }
    E[i].sel = true;
    touch(); dirty = true;
    ed_on_help = false;
    ed_focus = true; ed_pos = ed_line_end(&E[i], 0);       /* typing edits the first line (the name) */
    return i;
}
