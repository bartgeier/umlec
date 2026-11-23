/* Side-by-side crop of two PNGs: UMLet's export (left) and ours (right), separated by a red line.
 * Build like png_diff.c.  Usage: png_side ref.png ours.png x y w h out.png [scale-down=1] */
#include "../amalgam/raylib_amalgam.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv)
{
    Image a, b, out; int x, y, w, h, s;
    SetTraceLogLevel(LOG_WARNING);
    if (argc < 8) { fprintf(stderr, "usage: %s ref ours x y w h out [down]\n", argv[0]); return 2; }
    x = atoi(argv[3]); y = atoi(argv[4]); w = atoi(argv[5]); h = atoi(argv[6]); s = argc > 8 ? atoi(argv[8]) : 1;
    a = LoadImage(argv[1]); b = LoadImage(argv[2]);
    ImageCrop(&a, (Rectangle){ (float)x, (float)y, (float)w, (float)h });
    ImageCrop(&b, (Rectangle){ (float)x, (float)y, (float)w, (float)h });
    out = GenImageColor(w*2 + 6, h, WHITE);
    ImageDrawImage(&out, a, 0, 0, WHITE);
    ImageDrawImage(&out, b, w + 6, 0, WHITE);
    ImageDrawRectangle(&out, w, 0, 6, h, RED);
    if (s > 1) ImageResize(&out, out.width/s, out.height/s);
    ExportImage(out, argv[7]);
    return 0;
}
