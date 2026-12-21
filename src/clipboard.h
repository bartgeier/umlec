/* clipboard.h -- copy and paste of elements (see clipboard.c). */
#ifndef UMLEC_CLIPBOARD_H
#define UMLEC_CLIPBOARD_H
#include "model.h"

extern char *clip_buf;
extern int paste_n;
int clip_store(void);                       /* serialise the selection into clip_buf; returns how many elements (0: nothing selected) */
int clip_insert(const char *xml);           /* insert the elements of .uxf text and make them the selection; returns how many were added */

#endif
