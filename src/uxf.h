/* uxf.h -- UMLet's .uxf files (see uxf.c). */
#ifndef UMLEC_UXF_H
#define UMLEC_UXF_H
#include "model.h"

typedef struct { char *s; size_t n, cap; } Str;     /* a growing string */

bool clip_has_diagram(const char *t);               /* does t look like diagram text produced by Copy (or a .uxf file's contents)? */
/* Parse .uxf text and APPEND its elements to the document, shifted by (dx,dy) world units. Returns how many were added.
 * `select_new` marks the added elements as selected. */
int uxf_parse(const char *buf, float dx, float dy, bool select_new);
bool load_uxf(const char *path);                    /* replaces the document; false if the file cannot be read or is no diagram */
Str uxf_to_string(bool only_selected);              /* the whole document (or only the selected elements) as .uxf text; the caller frees .s */
bool save_uxf(const char *path);

#endif
