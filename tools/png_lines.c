/* Find lines of dark "ink" in a region of two PNGs and print their pixel boxes side by side - used to calibrate text
 * size and position against UMLet's own export.  Build like png_diff.c.
 * Usage: png_lines ref.png ours.png x y w h [dark=110] */
#include "../amalgam/raylib_amalgam.h"
#include <stdio.h>
#include <stdlib.h>
typedef struct { int y0, y1, x0, x1; } Row;
static int scan(Image im, int x, int y, int w, int h, int dark, Row *out, int cap)
{
    Color *p = (Color *)im.data; int yy, xx, n = 0, in = 0; Row cur = { 0, 0, 1 << 30, -1 };
    for (yy = y; yy < y + h; yy++) {
        int any = 0, lo = 1 << 30, hi = -1;
        for (xx = x; xx < x + w; xx++) { Color c = p[(size_t)yy*im.width + xx]; if (c.r < dark && c.g < dark && c.b < dark) { any = 1; if (xx < lo) lo = xx; if (xx > hi) hi = xx; } }
        if (any) { if (!in) { cur.y0 = yy; cur.x0 = 1 << 30; cur.x1 = -1; in = 1; } cur.y1 = yy; if (lo < cur.x0) cur.x0 = lo; if (hi > cur.x1) cur.x1 = hi; }
        else if (in) { if (n < cap) out[n++] = cur; in = 0; }
    }
    if (in && n < cap) out[n++] = cur;
    return n;
}
int main(int argc, char **argv)
{
    Image a, b; Row ra[64], rb[64]; int x, y, w, h, dark = argc > 7 ? atoi(argv[7]) : 110, na, nb, i;
    SetTraceLogLevel(LOG_WARNING);
    if (argc < 7) { fprintf(stderr, "usage: %s ref ours x y w h [dark]\n", argv[0]); return 2; }
    x = atoi(argv[3]); y = atoi(argv[4]); w = atoi(argv[5]); h = atoi(argv[6]);
    a = LoadImage(argv[1]); b = LoadImage(argv[2]);
    ImageFormat(&a, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8); ImageFormat(&b, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    na = scan(a, x, y, w, h, dark, ra, 64); nb = scan(b, x, y, w, h, dark, rb, 64);
    printf("%-34s | %-34s\n", "UMLet (y0-y1 h, x0-x1 w)", "ours");
    for (i = 0; i < na || i < nb; i++) {
        char l[64] = "", r[64] = "";
        if (i < na) snprintf(l, sizeof l, "y %4d-%4d h%3d  x %4d-%4d w%4d", ra[i].y0, ra[i].y1, ra[i].y1 - ra[i].y0 + 1, ra[i].x0, ra[i].x1, ra[i].x1 - ra[i].x0 + 1);
        if (i < nb) snprintf(r, sizeof r, "y %4d-%4d h%3d  x %4d-%4d w%4d", rb[i].y0, rb[i].y1, rb[i].y1 - rb[i].y0 + 1, rb[i].x0, rb[i].x1, rb[i].x1 - rb[i].x0 + 1);
        printf("%-34s | %-34s\n", l, r);
    }
    return 0;
}
