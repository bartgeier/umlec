/* util.c -- small helpers every part of umlec uses: checked allocation, clamping and grid snapping, and the trace log. */
#include "util.h"
#include <math.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

double ui_now = 0;             /* time of the current frame (set by main; 0 in the unit tests) */

void *xrealloc(void *p, size_t n)
{
    void *q = realloc(p, n ? n : 1);
    if (!q) { fprintf(stderr, "out of memory\n"); exit(1); }
    return q;
}
char *xstrndup(const char *s, size_t n)
{
    char *r = xrealloc(NULL, n + 1);
    memcpy(r, s, n); r[n] = 0;
    return r;
}
float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
float snap(float v) { return roundf(v/GRID)*GRID; }
/* ---- tracing (--trace FILE, "-" = stderr): one line for every decision the program takes ----
 *      <seconds> <event> key=value ...      Off unless asked for; then TRACE() costs one test of a pointer.
 * For bug reports and for the UI tests. It contains file paths and pieces of diagram text. */
FILE *trace_f = NULL;
#if defined(__GNUC__)
__attribute__((format(printf, 2, 3)))
#endif
void trace_line(const char *event, const char *fmt, ...)
{
    va_list ap;
    if (!trace_f) return;
    fprintf(trace_f, "%9.3f %-16s ", ui_now, event);
    va_start(ap, fmt); vfprintf(trace_f, fmt, ap); va_end(ap);
    fputc('\n', trace_f);
    fflush(trace_f);                                    /* the last lines matter most when something goes wrong */
}
/* a string as a quoted one-line value, long ones cut; several may be used in one TRACE() */
const char *tq(const char *s)
{
    static char buf[4][200]; static int k = 0;
    char *o = buf[k = (k + 1) % 4]; int n = 0, i;
    o[n++] = '"';
    for (i = 0; s && s[i] && n < 150; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '\n' || c == '\r' || c == '\t') { o[n++] = '\\'; o[n++] = c == '\n' ? 'n' : c == '\r' ? 'r' : 't'; }
        else if (c == '"' || c == '\\') { o[n++] = '\\'; o[n++] = (char)c; }
        else o[n++] = (char)c;
    }
    if (s && s[i]) { while (n > 1 && ((unsigned char)o[n - 1] & 0xC0) == 0x80) n--; if (n > 1 && (unsigned char)o[n - 1] >= 0xC0) n--; o[n++] = '.'; o[n++] = '.'; o[n++] = '.'; }
    o[n++] = '"'; o[n] = 0;
    return o;
}
