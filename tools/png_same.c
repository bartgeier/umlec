/* png_same.c -- do two PNG files show the same picture?  Used by the release check (tools/release_check.py).
 * usage: png_same reference.png new.png [diff.png]     exit 0 same, 1 different (diff.png then marks the differing pixels red), 2 error */
#include "../amalgam/raylib_amalgam.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv)
{
    Image a, b; Color *pa, *pb; long n, i, diff = 0;
    if (argc < 3) { fprintf(stderr, "usage: %s reference.png new.png [diff.png]\n", argv[0]); return 2; }
    SetTraceLogLevel(LOG_NONE);
    a = LoadImage(argv[1]); b = LoadImage(argv[2]);
    if (!a.data || !b.data) { fprintf(stderr, "cannot read %s\n", !a.data ? argv[1] : argv[2]); return 2; }
    if (a.width != b.width || a.height != b.height) { printf("size differs: reference %dx%d, new %dx%d\n", a.width, a.height, b.width, b.height); return 1; }
    ImageFormat(&a, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8); ImageFormat(&b, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    pa = (Color *)a.data; pb = (Color *)b.data; n = (long)a.width*a.height;
    for (i = 0; i < n; i++) {
        if (abs(pa[i].r - pb[i].r) > 2 || abs(pa[i].g - pb[i].g) > 2 || abs(pa[i].b - pb[i].b) > 2 || abs(pa[i].a - pb[i].a) > 2) { diff++; pb[i] = (Color){ 255, 0, 0, 255 }; }
        else { pb[i].r = (unsigned char)(192 + pb[i].r/4); pb[i].g = (unsigned char)(192 + pb[i].g/4); pb[i].b = (unsigned char)(192 + pb[i].b/4); }
    }
    if (!diff) { printf("same: %dx%d\n", a.width, a.height); return 0; }
    printf("%ld of %ld pixels differ\n", diff, n);
    if (argc > 3) ExportImage(b, argv[3]);
    return 1;
}
