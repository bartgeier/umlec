/* uxf.c -- reading and writing UMLet's .uxf files (a small hand-written XML reader and writer). No window code. */
#include "uxf.h"
#include <math.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

/* true if `t` looks like diagram text produced by Copy (or a .uxf file's contents) */
bool clip_has_diagram(const char *t) { return t && strstr(t, "<diagram") && strstr(t, "<element>"); }

static const char *find_tag(const char *s, const char *end, const char *name, int *len)
{
    char open[48], selfc[48], close[48];
    const char *a, *b;
    snprintf(open, sizeof open, "<%s>", name);
    snprintf(selfc, sizeof selfc, "<%s/>", name);
    snprintf(close, sizeof close, "</%s>", name);
    a = strstr(s, open);
    if (a && a < end) {
        const char *sc = strstr(s, selfc);
        (void)sc;
        a += strlen(open);
        b = strstr(a, close);
        if (b && b <= end) { *len = (int)(b - a); return a; }
    }
    *len = 0;
    return NULL;
}

static char *xml_unescape(const char *s, int n)
{
    char *r = xrealloc(NULL, n + 1); int i = 0, o = 0;
    while (i < n) {
        if (s[i] == '&') {
            if (!strncmp(s + i, "&lt;", 4)) { r[o++] = '<'; i += 4; continue; }
            if (!strncmp(s + i, "&gt;", 4)) { r[o++] = '>'; i += 4; continue; }
            if (!strncmp(s + i, "&amp;", 5)) { r[o++] = '&'; i += 5; continue; }
            if (!strncmp(s + i, "&quot;", 6)) { r[o++] = '"'; i += 6; continue; }
            if (!strncmp(s + i, "&apos;", 6)) { r[o++] = '\''; i += 6; continue; }
            if (s[i + 1] == '#') {
                char *end; long cp = (s[i + 2] == 'x') ? strtol(s + i + 3, &end, 16) : strtol(s + i + 2, &end, 10);
                if (*end == ';' && cp > 0 && cp < 128) { r[o++] = (char)cp; i = (int)(end - s) + 1; continue; }
            }
        }
        r[o++] = s[i++];
    }
    r[o] = 0;
    return r;
}

static float tag_num(const char *s, const char *end, const char *name, float def)
{
    int n; const char *v = find_tag(s, end, name, &n);
    return v ? (float)atof(v) : def;
}

/* Parse .uxf text and APPEND its elements to the document, shifted by (dx,dy) world units.
 * Returns the number of elements added.  `select_new` marks the added elements as selected. */
int uxf_parse(const char *buf, float dx, float dy, bool select_new)
{
    const char *p, *e_end;
    float scale = 1.0f;
    int n, added = 0, first = nE, j;
    {   /* UMLet stores coordinates at the file's zoom level (10 = 100%) */
        const char *z = strstr(buf, "<zoom_level>");
        if (z) { float zl = (float)atof(z + 12); if (zl >= 1) scale = 10.0f/zl; }
    }
    p = buf;
    while ((p = strstr(p, "<element>")) != NULL) {
        const char *idp, *tp, *ap, *cp;
        char id[40]; char *txt; int idl, tl, al;
        e_end = strstr(p, "</element>");
        if (!e_end) break;
        idp = find_tag(p, e_end, "id", &idl);
        cp = find_tag(p, e_end, "coordinates", &n);
        if (idp && cp) {
            float x = tag_num(cp, cp + n, "x", 0)*scale + dx, y = tag_num(cp, cp + n, "y", 0)*scale + dy;
            float w = tag_num(cp, cp + n, "w", 100)*scale, h = tag_num(cp, cp + n, "h", 50)*scale;
            int i;
            if (idl >= (int)sizeof id) idl = (int)sizeof id - 1;
            memcpy(id, idp, idl); id[idl] = 0;
            tp = find_tag(p, e_end, "panel_attributes", &tl);
            txt = tp ? xml_unescape(tp, tl) : xstrndup("", 0);
            i = elem_add(id, x, y, w, h, txt, (int)strlen(txt));
            free(txt);
            ap = find_tag(p, e_end, "additional_attributes", &al);
            if (E[i].kind == K_REL) {
                char *a = ap ? xstrndup(ap, al) : xstrndup("", 0);
                parse_pts(&E[i], a);              /* relation points are always stored at 100 % (UMLet: toDefaultZoom), whatever zoom_level says */
                free(a);
            } else if (ap && al > 0) {
                E[i].extra = xstrndup(ap, al);   /* keep raw (still escaped) */
            }
            E[i].sel = select_new;
            added++;
        }
        p = e_end + 10;
    }
    /* UMLet lists elements top-first (the first one of a layer is drawn on top): give the batch z values that keep
     * that order, all above everything that is already there */
    for (j = 0; j < added; j++) E[first + j].z = z_counter + (unsigned)(added - j);
    z_counter += (unsigned)added;
    return added;
}

bool load_uxf(const char *path)
{
    FILE *f = fopen(path, "rb");
    long sz; char *buf;
    if (!f) return false;
    fseek(f, 0, SEEK_END); sz = ftell(f); fseek(f, 0, SEEK_SET);
    buf = xrealloc(NULL, (size_t)sz + 1);
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) { fclose(f); free(buf); return false; }
    buf[sz] = 0; fclose(f);
    if (!strstr(buf, "<diagram")) { free(buf); return false; }
    clear_all();
    uxf_parse(buf, 0, 0, false);
    {   /* the file settings (pasting elements never touches them, so this is not part of uxf_parse) */
        int n, i, o = 0;
        const char *v = find_tag(buf, buf + strlen(buf), "help_text", &n);
        if (v) {
            char *t = xml_unescape(v, n);
            for (i = 0; t[i]; i++) if (t[i] != '\r') t[o++] = t[i];
            text_set(help_doc(), t, o);
            free(t);
        } else if (strstr(buf, "<help_text/>")) text_set(help_doc(), "", 0);
    }
    free(buf);
    snprintf(cur_path, sizeof cur_path, "%s", path);
    modified = false;
    return true;
}

static void str_put(Str *b, const char *p, size_t len)
{
    if (b->n + len + 1 > b->cap) { b->cap = (b->n + len + 1)*2; b->s = xrealloc(b->s, b->cap); }
    memcpy(b->s + b->n, p, len);
    b->n += len; b->s[b->n] = 0;
}
static void str_printf(Str *b, const char *fmt, ...)
{
    va_list ap; char tmp[512]; int n;
    va_start(ap, fmt); n = vsnprintf(tmp, sizeof tmp, fmt, ap); va_end(ap);
    if (n < 0) return;
    if ((size_t)n < sizeof tmp) { str_put(b, tmp, (size_t)n); return; }
    {
        char *big = xrealloc(NULL, (size_t)n + 1);
        va_start(ap, fmt); vsnprintf(big, (size_t)n + 1, fmt, ap); va_end(ap);
        str_put(b, big, (size_t)n); free(big);
    }
}
static void str_escaped(Str *b, const char *s)
{
    for (; *s; s++) {
        if (*s == '<') str_put(b, "&lt;", 4);
        else if (*s == '>') str_put(b, "&gt;", 4);
        else if (*s == '&') str_put(b, "&amp;", 5);
        else str_put(b, s, 1);
    }
}

/* The whole document (or only the selected elements) as .uxf text; caller frees .s */
typedef struct { unsigned z; int idx; } ZKey;
static int cmp_z_desc(const void *a, const void *b)
{
    const ZKey *x = (const ZKey *)a, *y = (const ZKey *)b;
    if (x->z != y->z) return x->z > y->z ? -1 : 1;
    return x->idx - y->idx;
}

Str uxf_to_string(bool only_selected)
{
    Str b = { NULL, 0, 0 };
    ZKey *zi;
    int i, k, zk;
    str_put(&b, "", 0);
    str_printf(&b, "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"no\"?>\n");
    str_printf(&b, "<diagram program=\"umlet\" version=\"15.1\">\n");
    if (!only_selected && strcmp(help_doc()->text, SETTINGS_DEFAULT)) {    /* file settings, where UMLet puts them */
        str_printf(&b, "  <help_text>");
        str_escaped(&b, help.text);
        str_printf(&b, "</help_text>\n");
    }
    str_printf(&b, "  <zoom_level>10</zoom_level>\n");
    zi = xrealloc(NULL, ((size_t)nE + 1)*sizeof(ZKey));
    for (i = 0; i < nE; i++) { zi[i].z = E[i].z; zi[i].idx = i; }
    qsort(zi, (size_t)nE, sizeof(ZKey), cmp_z_desc);                 /* top-most first, like UMLet */
    for (zk = 0; zk < nE; zk++) {
        Elem *e = &E[zi[zk].idx];
        if (only_selected && !e->sel) continue;
        str_printf(&b, "  <element>\n    <id>%s</id>\n    <coordinates>\n      <x>%d</x>\n      <y>%d</y>\n"
                       "      <w>%d</w>\n      <h>%d</h>\n    </coordinates>\n    <panel_attributes>",
                   e->id, (int)lroundf(e->x), (int)lroundf(e->y), (int)lroundf(e->w), (int)lroundf(e->h));
        str_escaped(&b, e->text);
        str_printf(&b, "</panel_attributes>\n");
        if (e->kind == K_REL) {
            str_printf(&b, "    <additional_attributes>");
            for (k = 0; k < e->npts; k++) str_printf(&b, "%s%.1f;%.1f", k ? ";" : "", e->pts[k].x, e->pts[k].y);
            str_printf(&b, "</additional_attributes>\n");
        } else if (e->extra) {
            str_printf(&b, "    <additional_attributes>%s</additional_attributes>\n", e->extra);
        } else {
            str_printf(&b, "    <additional_attributes/>\n");
        }
        str_printf(&b, "  </element>\n");
    }
    str_printf(&b, "</diagram>\n");
    free(zi);
    return b;
}

bool save_uxf(const char *path)
{
    Str b = uxf_to_string(false);
    FILE *f = fopen(path, "wb");
    bool ok;
    if (!f) { free(b.s); return false; }
    ok = fwrite(b.s, 1, b.n, f) == b.n;
    free(b.s);
    return fclose(f) == 0 && ok;
}
