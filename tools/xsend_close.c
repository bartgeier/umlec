/* Test helper: starts ./umlet (or the binary named by $UMLET) with the given arguments, waits until its window has
 * been idle for <delay> seconds, then sends the window a WM_DELETE_WINDOW message - exactly what a window manager
 * sends when you click the close button.  The message goes to THAT WINDOW ONLY (XSendEvent): no pointer, keyboard
 * focus or other window is touched.  Prints how long the program kept running.
 * Build: gcc tools/xsend_close.c -o xsend_close -lX11
 * Usage: xsend_close <delay-seconds> [umlet args...] */
#include <X11/Xlib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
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
static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec/1e9; }

int main(int argc, char **argv)
{
    char *args[64]; int i, tries; pid_t pid; Display *d; Window w = 0; double t0, delay;
    const char *bin = getenv("UMLET") ? getenv("UMLET") : "./umlet";
    if (argc < 2) { fprintf(stderr, "usage: %s <delay-seconds> [umlet args]\n", argv[0]); return 2; }
    delay = atof(argv[1]);
    args[0] = "umlet";
    for (i = 2; i < argc && i < 60; i++) args[i - 1] = argv[i];
    args[i - 1] = NULL;
    t0 = now_s();
    pid = fork();
    if (pid == 0) { execv(bin, args); _exit(127); }
    d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "no display\n"); return 2; }
    for (tries = 0; tries < 50 && !w; tries++) { usleep(100000); w = find_win(d, DefaultRootWindow(d)); }
    if (!w) { fprintf(stderr, "window not found\n"); kill(pid, 9); return 3; }
    while (now_s() - t0 < delay) usleep(50000);
    {
        XEvent e;
        memset(&e, 0, sizeof e);
        e.xclient.type = ClientMessage; e.xclient.window = w; e.xclient.display = d;
        e.xclient.message_type = XInternAtom(d, "WM_PROTOCOLS", False);
        e.xclient.format = 32;
        e.xclient.data.l[0] = (long)XInternAtom(d, "WM_DELETE_WINDOW", False);
        e.xclient.data.l[1] = CurrentTime;
        XSendEvent(d, w, False, NoEventMask, &e);
        XFlush(d);
    }
    printf("close sent at %.1f s\n", now_s() - t0);
    waitpid(pid, NULL, 0);
    printf("program ended at %.1f s\n", now_s() - t0);
    return 0;
}
