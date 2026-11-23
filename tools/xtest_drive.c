/* Test driver: launch umlet, then inject real pointer/keyboard events via XTest.
 * Build: gcc tools/xtest_drive.c -o xtest_drive -lX11 -lXtst   (run from the project root)
 * usage: xtest_drive <mode> <outdir>
 *   drag      drag the first palette item onto the sheet
 *   click     single click on the first palette item (must NOT place anything)
 *   dblclick  double click on the first palette item (places at view centre)
 *   move      drag the "Shape" class 60px right (its glued arrow end must follow)
 *   sheetdbl  double click on the "Shape" class (makes a copy)
 *   undo      move Shape, then Ctrl+Z
 *   redo      move Shape, Ctrl+Z, Ctrl+Y
 *   type      select Shape, click into the editor, type "xy"
 *   undotype  as type, then Ctrl+Z (the typing burst must be one undo step)
 *   rubberlr  drag a rectangle left->right over the Note (fully inside) and the edge of Shape, then Delete
 *   rubberrl  the same rectangle dragged right->left, then Delete
 *   ctrlclick click Shape, Ctrl+click Circle, Delete   (both must go: Ctrl keeps the earlier selection)
 *   shiftclick the same with Shift
 *   plainclick click Shape, plain click Circle, Delete (only Circle must go)
 *   holdlr    like rubberlr but keeps the button pressed (so the screenshot shows the rubber band)
 *   holdrl    like rubberrl, button kept pressed
 *   export    select Shape, then Ctrl+E          (writes ./diagram.png)
 *   export2x  select Shape, then Ctrl+Shift+E    (writes ./diagram@2x.png)
 *   exportbtn select Shape, then click the toolbar PNG button
 * Result: <outdir>/<mode>.png and <mode>.uxf (saved on exit) */
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/keysym.h>
#include <X11/extensions/XTest.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>

static Window find_win(Display *d, Window w)
{
    Window root, parent, *kids = NULL; unsigned n = 0, i; char *name = NULL; Window r = 0;
    if (XFetchName(d, w, &name) && name) { int ok = !strncmp(name, "cUmlet", 6); XFree(name); if (ok) return w; }
    if (!XQueryTree(d, w, &root, &parent, &kids, &n)) return 0;
    for (i = 0; i < n && !r; i++) r = find_win(d, kids[i]);
    if (kids) XFree(kids);
    return r;
}
static void mv(Display *d, int x, int y) { XTestFakeMotionEvent(d, -1, x, y, 0); XFlush(d); usleep(30000); }
static void btn(Display *d, int down) { XTestFakeButtonEvent(d, 1, down, 0); XFlush(d); usleep(60000); }
static void key(Display *d, KeySym ks, int ctrl, int shift)
{
    KeyCode kc = XKeysymToKeycode(d, ks), cc = XKeysymToKeycode(d, XK_Control_L), sc = XKeysymToKeycode(d, XK_Shift_L);
    if (ctrl) { XTestFakeKeyEvent(d, cc, True, 0); XFlush(d); usleep(40000); }
    if (shift) { XTestFakeKeyEvent(d, sc, True, 0); XFlush(d); usleep(40000); }
    XTestFakeKeyEvent(d, kc, True, 0); XFlush(d); usleep(60000);
    XTestFakeKeyEvent(d, kc, False, 0); XFlush(d); usleep(40000);
    if (shift) { XTestFakeKeyEvent(d, sc, False, 0); XFlush(d); usleep(40000); }
    if (ctrl) { XTestFakeKeyEvent(d, cc, False, 0); XFlush(d); usleep(40000); }
}

int main(int argc, char **argv)
{
    const char *mode, *out;
    char shot[512], sav[512];
    pid_t pid;
    Display *d; Window win = 0, child; XWindowAttributes at; int rx, ry, tries, i;
    int on_shape, moves, W, H, px, py, tx, ty;
    if (argc < 3) { fprintf(stderr, "usage: %s <mode> <outdir>\n", argv[0]); return 2; }
    mode = argv[1]; out = argv[2];
    snprintf(shot, sizeof shot, "%s/%s.png", out, mode);
    snprintf(sav, sizeof sav, "%s/%s.uxf", out, mode);
    pid = fork();
    if (pid == 0) {
        execl("./umlet", "umlet", "--frames", "520", "--shot-frame", "500", "--shot", shot, "--exit-save", sav, (char *)NULL);
        _exit(127);
    }
    d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "no display\n"); return 2; }
    for (tries = 0; tries < 50 && !win; tries++) { usleep(100000); win = find_win(d, DefaultRootWindow(d)); }
    if (!win) { fprintf(stderr, "window not found\n"); kill(pid, 9); return 3; }
    usleep(1500000);                              /* let the compositor tile/resize the window */
    XGetWindowAttributes(d, win, &at);
    XTranslateCoordinates(d, win, DefaultRootWindow(d), 0, 0, &rx, &ry, &child);
    printf("window %dx%d at root %d,%d\n", at.width, at.height, rx, ry);
    W = at.width; H = at.height;

    on_shape = !strcmp(mode, "move") || !strcmp(mode, "sheetdbl") || !strcmp(mode, "undo") || !strcmp(mode, "redo") ||
               !strcmp(mode, "type") || !strcmp(mode, "undotype") ||
               !strcmp(mode, "export") || !strcmp(mode, "export2x") || !strcmp(mode, "exportbtn") ||
               !strcmp(mode, "ctrlclick") || !strcmp(mode, "shiftclick") || !strcmp(mode, "plainclick");
    moves = !strcmp(mode, "holdlr") || !strcmp(mode, "holdrl") || !strcmp(mode, "rubberlr") || !strcmp(mode, "rubberrl") || !strcmp(mode, "drag") || !strcmp(mode, "move") || !strcmp(mode, "undo") || !strcmp(mode, "redo");
    px = W - 314 + 77; py = 44 + 40 + 39;         /* centre of the first palette cell */
    tx = 300; ty = 300;                           /* palette drop target */
    if (!strcmp(mode, "rubberlr") || !strcmp(mode, "holdlr")) { px = 200; py = 120; tx = 460; ty = 220; }
    if (!strcmp(mode, "rubberrl") || !strcmp(mode, "holdrl")) { px = 460; py = 220; tx = 200; ty = 120; }
    if (on_shape) { px = 140; py = 174; tx = (moves ? 200 : 140); ty = 174; }   /* Shape body (+60 px for moves) */

    mv(d, rx + 20, ry + 20); mv(d, rx + px - 30, ry + py - 20);   /* wiggle inside so the window gets pointer focus */
    mv(d, rx + px, ry + py); usleep(300000);
    btn(d, True);
    if (moves) {
        for (i = 1; i <= 20; i++) mv(d, rx + px + (tx - px)*i/20, ry + py + (ty - py)*i/20);
        usleep(200000);
    }
    if (!strncmp(mode, "hold", 4)) {                                      /* keep dragging until the app exits... */
        sleep(7); waitpid(pid, NULL, 0);
        btn(d, False);                                                    /* ...then ALWAYS release, or the next run's press is lost */
        return 0;
    }
    btn(d, False);
    if (!strcmp(mode, "dblclick") || !strcmp(mode, "sheetdbl")) {          /* second click of a double click */
        usleep(120000); btn(d, True); btn(d, False);
    }
    if (!strcmp(mode, "undo") || !strcmp(mode, "redo")) {
        usleep(400000);
        key(d, XK_z, 1, 0);
        if (!strcmp(mode, "redo")) { usleep(300000); key(d, XK_y, 1, 0); }
    }
    if (!strcmp(mode, "rubberlr") || !strcmp(mode, "rubberrl")) { usleep(300000); key(d, XK_Delete, 0, 0); usleep(300000); }
    if (!strcmp(mode, "ctrlclick") || !strcmp(mode, "shiftclick") || !strcmp(mode, "plainclick")) {
        KeyCode mod = XKeysymToKeycode(d, !strcmp(mode, "shiftclick") ? XK_Shift_L : XK_Control_L);
        int use_mod = strcmp(mode, "plainclick") != 0;
        usleep(600000);                                                    /* beyond the double-click time */
        mv(d, rx + 140, ry + 334); usleep(200000);                         /* Circle body */
        if (use_mod) { XTestFakeKeyEvent(d, mod, True, 0); XFlush(d); usleep(100000); }
        btn(d, True); btn(d, False);
        if (use_mod) { XTestFakeKeyEvent(d, mod, False, 0); XFlush(d); usleep(100000); }
        usleep(300000); key(d, XK_Delete, 0, 0); usleep(300000);
    }
    if (!strcmp(mode, "export")) { usleep(400000); key(d, XK_e, 1, 0); usleep(600000); }
    if (!strcmp(mode, "export2x")) { usleep(400000); key(d, XK_e, 1, 1); usleep(600000); }
    if (!strcmp(mode, "exportbtn")) {
        usleep(400000);
        mv(d, rx + 410, ry + 22); usleep(300000); btn(d, True); btn(d, False);       /* toolbar "PNG" button */
        usleep(600000);
    }
    if (!strcmp(mode, "type") || !strcmp(mode, "undotype")) {
        int ph = H/2 < 150 ? 150 : (H/2 > 420 ? 420 : H/2);
        int ex = W - 300, ey = 44 + ph + 36 + 12;                          /* inside the editor, first line */
        usleep(400000);
        mv(d, rx + ex, ry + ey); usleep(200000); btn(d, True); btn(d, False); usleep(300000);
        key(d, XK_x, 0, 0); key(d, XK_y, 0, 0);
        usleep(400000);
        if (!strcmp(mode, "undotype")) key(d, XK_z, 1, 0);
    }
    usleep(300000);
    waitpid(pid, NULL, 0);
    XTestFakeButtonEvent(d, 1, False, 0);                                  /* leave no button/modifier stuck for the next run */
    XTestFakeKeyEvent(d, XKeysymToKeycode(d, XK_Control_L), False, 0);
    XTestFakeKeyEvent(d, XKeysymToKeycode(d, XK_Shift_L), False, 0);
    XFlush(d);
    return 0;
}
