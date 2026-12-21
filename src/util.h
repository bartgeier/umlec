/* util.h -- small helpers every part of umlec uses (see util.c). */
#ifndef UMLEC_UTIL_H
#define UMLEC_UTIL_H
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#ifndef UMLEC_VERSION
#define UMLEC_VERSION "0.1.13"   /* a release build sets it to its git tag without the "v" (-DUMLEC_VERSION=\"0.2.0\") */
#endif
#define GRID      10.0f         /* the grid of the sheet (world units): UMLet snaps positions and sizes to it */

extern double ui_now;           /* time of the current frame (set by main; 0 in the unit tests) */

void *xrealloc(void *p, size_t n);                 /* realloc that ends the program when memory is out */
char *xstrndup(const char *s, size_t n);
float clampf(float v, float lo, float hi);
float snap(float v);                               /* to the nearest grid line */

/* ---- tracing (--trace FILE, "-" = stderr): one line for every decision the program takes ---- */
extern FILE *trace_f;
#if defined(__GNUC__)
__attribute__((format(printf, 2, 3)))
#endif
void trace_line(const char *event, const char *fmt, ...);
#define TRACE(...) do { if (trace_f) trace_line(__VA_ARGS__); } while (0)
const char *tq(const char *s);                     /* a string as a quoted one-line value, long ones cut */

#endif
