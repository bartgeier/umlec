/* Test helper: sends synthetic pointer-motion events to the umlet WINDOW ONLY (XSendEvent), at given times.
 * It does not use XTest: the real pointer, other windows and keyboard focus are untouched.
 * Build: gcc tools/xsend_motion.c -o xsend_motion -lX11
 * Usage: xsend_motion <umlet args...>   -- starts ./umlet with those args, sends motion events at 2.0 s, 3.0 s and
 *        3.2 s after the window appears, and prints what the app reports on exit. */
#include <X11/Xlib.h>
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
static void send_motion(Display *d, Window w, int x, int y)
{
    XEvent e;
    memset(&e, 0, sizeof e);
    e.xmotion.type = MotionNotify; e.xmotion.display = d; e.xmotion.window = w;
    e.xmotion.root = DefaultRootWindow(d); e.xmotion.x = x; e.xmotion.y = y; e.xmotion.same_screen = True;
    XSendEvent(d, w, True, PointerMotionMask, &e);
    XFlush(d);
}
int main(int argc, char **argv)
{
    char *args[64]; int i; pid_t pid; Display *d; Window w = 0; int tries;
    args[0] = "umlet";
    for (i = 1; i < argc && i < 60; i++) args[i] = argv[i];
    args[i] = NULL;
    pid = fork();
    if (pid == 0) { execv("./umlet", args); _exit(127); }
    d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "no display\n"); return 2; }
    for (tries = 0; tries < 50 && !w; tries++) { usleep(100000); w = find_win(d, DefaultRootWindow(d)); }
    if (!w) { fprintf(stderr, "window not found\n"); kill(pid, 9); return 3; }
    sleep(2); send_motion(d, w, 200, 200);
    sleep(1); send_motion(d, w, 300, 250);
    usleep(200000); send_motion(d, w, 310, 260);
    waitpid(pid, NULL, 0);
    return 0;
}
