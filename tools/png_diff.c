/* Compare two PNGs of the same size (e.g. UMLet's export vs ours): per-tile count of clearly different pixels,
 * a heat map PNG, and the worst tiles.  Pixels whose channels all differ by <= 48 are treated as equal (anti-aliasing).
 * Build: cc -std=gnu99 -O2 -w tools/png_diff.c build_raylib.o -o png_diff -lGL -lX11 -lXrandr -lXinerama -lXi -lXcursor -lm -lpthread -ldl -lrt
 *        (needs the raylib object from ./build.sh app; uses only raylib's CPU image functions, no window)
 * Usage: png_diff ref.png ours.png heat.png [tile=100] [top=25] */
#include "../amalgam/raylib_amalgam.h"
#include <stdio.h>
#include <stdlib.h>

typedef struct { int tx, ty; long n; } Tile;
static int cmp(const void *a, const void *b) { long x = ((const Tile *)a)->n, y = ((const Tile *)b)->n; return x < y ? 1 : (x > y ? -1 : 0); }

int main(int argc, char **argv)
{
    Image a, b, heat;
    int tile = argc > 4 ? atoi(argv[4]) : 100, top = argc > 5 ? atoi(argv[5]) : 25, down = argc > 6 ? atoi(argv[6]) : 1, tx, ty, nx, ny, x, y, i;
    Color *pa, *pb; Tile *t; long total = 0, diffs = 0;
    SetTraceLogLevel(LOG_WARNING);
    if (argc < 4) { fprintf(stderr, "usage: %s ref.png ours.png heat.png [tile] [top]\n", argv[0]); return 2; }
    a = LoadImage(argv[1]); b = LoadImage(argv[2]);
    if (!a.data || !b.data) { fprintf(stderr, "cannot load images\n"); return 2; }
    if (a.width != b.width || a.height != b.height) { printf("SIZE DIFFERS: ref %dx%d ours %dx%d\n", a.width, a.height, b.width, b.height); return 1; }
    ImageFormat(&a, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8); ImageFormat(&b, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    if (down > 1) {                                                  /* block-average both images */
        int nw = a.width/down, nh = a.height/down, bx, by, c;
        Color *oa = malloc((size_t)nw*nh*sizeof(Color)), *ob = malloc((size_t)nw*nh*sizeof(Color));
        for (by = 0; by < nh; by++) for (bx = 0; bx < nw; bx++) {
            long sa[3] = { 0, 0, 0 }, sb[3] = { 0, 0, 0 };
            for (y = 0; y < down; y++) for (x = 0; x < down; x++) {
                Color p = ((Color *)a.data)[(size_t)(by*down + y)*a.width + bx*down + x], q = ((Color *)b.data)[(size_t)(by*down + y)*a.width + bx*down + x];
                sa[0] += p.r; sa[1] += p.g; sa[2] += p.b; sb[0] += q.r; sb[1] += q.g; sb[2] += q.b;
            }
            oa[(size_t)by*nw + bx] = (Color){ (unsigned char)(sa[0]/(down*down)), (unsigned char)(sa[1]/(down*down)), (unsigned char)(sa[2]/(down*down)), 255 };
            ob[(size_t)by*nw + bx] = (Color){ (unsigned char)(sb[0]/(down*down)), (unsigned char)(sb[1]/(down*down)), (unsigned char)(sb[2]/(down*down)), 255 };
            (void)c;
        }
        a.data = oa; a.width = nw; a.height = nh; b.data = ob; b.width = nw; b.height = nh;
    }
    pa = (Color *)a.data; pb = (Color *)b.data;
    nx = (a.width + tile - 1)/tile; ny = (a.height + tile - 1)/tile;
    t = calloc((size_t)nx*ny, sizeof(Tile));
    for (ty = 0; ty < ny; ty++) for (tx = 0; tx < nx; tx++) { t[ty*nx + tx].tx = tx; t[ty*nx + tx].ty = ty; }
    for (y = 0; y < a.height; y++) for (x = 0; x < a.width; x++) {
        Color p = pa[(size_t)y*a.width + x], q = pb[(size_t)y*a.width + x];
        int d = abs(p.r - q.r); if (abs(p.g - q.g) > d) d = abs(p.g - q.g); if (abs(p.b - q.b) > d) d = abs(p.b - q.b);
        total++;
        if (d > (down > 1 ? 40 : 48)) { diffs++; t[(y/tile)*nx + x/tile].n++; }
    }
    heat = GenImageColor(nx, ny, WHITE);
    for (ty = 0; ty < ny; ty++) for (tx = 0; tx < nx; tx++) {
        long n = t[ty*nx + tx].n; int v = n == 0 ? 255 : 255 - (int)(255.0*(n > tile*tile/10 ? tile*tile/10 : n)/(tile*tile/10.0));
        ImageDrawPixel(&heat, tx, ty, (Color){ 255, (unsigned char)v, (unsigned char)v, 255 });
    }
    ExportImage(heat, argv[3]);
    printf("%dx%d px, %ld clearly different (%.3f%%); tiles of %d px: %d x %d\n", a.width, a.height, diffs, 100.0*diffs/total, tile, nx, ny);
    qsort(t, (size_t)nx*ny, sizeof(Tile), cmp);
    printf("worst tiles (world x,y = pixel - 20 margin):\n");
    for (i = 0; i < top && t[i].n > 0; i++) printf("  tile (%d,%d) -> pixel %d,%d  %ld px differ\n", t[i].tx, t[i].ty, t[i].tx*tile, t[i].ty*tile, t[i].n);
    return 0;
}
