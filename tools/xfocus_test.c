/* Test helper for "the keyboard is stuck on another window": gives the X focus to a window of its own, then holds Ctrl and turns
 * the wheel over umlec, and then presses Ctrl+A. Then, without any mouse or key: with _NET_ACTIVE_WINDOW naming another window,
 * or a popup holding the focus, umlec must leave it; with umlec named active and an ordinary window holding it, umlec must take it. It uses XTest (the server's real pointer and keyboard), so it REFUSES to run on
 * anything but a private virtual display: never on a desktop.
 * Usage: xfocus_test <umlec> <file.uxf> <trace file>       prints "focus_back=0|1 left_inactive=0|1 left_popup=0|1 taken_back=0|1"
 * Build: gcc -O2 tools/xfocus_test.c -o xfocus_test -lX11 -lXtst */
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <X11/extensions/XTest.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static Display *d;
static Window find_win(Window x)
{
    Window root, parent, *kids = NULL, r = 0; unsigned n = 0, i; char *name = NULL;
    if (XFetchName(d, x, &name) && name) { int ok = !strncmp(name, "umlec", 5); XFree(name); if (ok) return x; }
    if (!XQueryTree(d, x, &root, &parent, &kids, &n)) return 0;
    for (i = 0; i < n && !r; i++) r = find_win(kids[i]);
    if (kids) XFree(kids);
    return r;
}
static void pause_ms(int ms) { XSync(d, False); usleep((useconds_t)ms*1000); }
static void key(KeySym k, int down) { XTestFakeKeyEvent(d, XKeysymToKeycode(d, k), down, 0); pause_ms(150); }
static void say_active(Window w)
{
    XChangeProperty(d, DefaultRootWindow(d), XInternAtom(d, "_NET_ACTIVE_WINDOW", False), XA_WINDOW, 32, PropModeReplace, (unsigned char *)&w, 1);
}
static int focus_after(Window give, Window expect)     /* give the keyboard away, wait, is it at `expect`? */
{
    Window focus = 0; int revert;
    XSetInputFocus(d, give, RevertToPointerRoot, CurrentTime);
    pause_ms(1500);
    XGetInputFocus(d, &focus, &revert);
    return focus == expect;
}
static void button(int b) { XTestFakeButtonEvent(d, (unsigned)b, True, 0); pause_ms(100); XTestFakeButtonEvent(d, (unsigned)b, False, 0); pause_ms(300); }

int main(int argc, char **argv)
{
    const char *name = getenv("DISPLAY");
    int op, ev, err, i, revert;
    Window w = 0, other, focus = 0;
    pid_t pid;
    if (argc < 4) { fprintf(stderr, "usage: %s <umlec> <file.uxf> <trace file>\n", argv[0]); return 2; }
    if (!name || name[0] != ':' || atoi(name + 1) < 99 || getenv("WAYLAND_DISPLAY") || !(d = XOpenDisplay(NULL)) ||
        XQueryExtension(d, "XWAYLAND", &op, &ev, &err)) {
        fprintf(stderr, "xfocus_test: only on a private virtual display (:99 and up)\n"); return 2;
    }
    pid = fork();
    if (pid == 0) { execl(argv[1], "umlec", argv[2], "--view", "0", "0", "1", "--trace", argv[3], "--run-seconds", "30", (char *)NULL); _exit(127); }
    for (i = 0; i < 100 && !w; i++) { usleep(100000); w = find_win(DefaultRootWindow(d)); }
    if (!w) { fprintf(stderr, "xfocus_test: no window\n"); kill(pid, SIGKILL); return 1; }
    pause_ms(800);
    other = XCreateSimpleWindow(d, DefaultRootWindow(d), 0, 0, 20, 20, 0, 0, 0);
    XMapRaised(d, other); pause_ms(300);
    XSetInputFocus(d, other, RevertToPointerRoot, CurrentTime);
    XTestFakeMotionEvent(d, -1, 400, 400, 0); pause_ms(500);
    key(XK_Control_L, True);                  /* goes to the other window */
    button(4);                                /* wheel up, over umlec */
    key(XK_Control_L, False);
    XGetInputFocus(d, &focus, &revert);
    printf("focus_back=%d\n", focus == w);
    key(XK_Control_L, True); key(XK_a, True); key(XK_a, False); key(XK_Control_L, False);
    pause_ms(500);
    {   Window popup;
        XSetWindowAttributes a; a.override_redirect = True;
        popup = XCreateWindow(d, DefaultRootWindow(d), 30, 0, 20, 20, 0, CopyFromParent, InputOutput, CopyFromParent, CWOverrideRedirect, &a);
        XMapRaised(d, popup); pause_ms(300);
        say_active(other); printf("left_inactive=%d\n", focus_after(other, other));
        say_active(w);     printf("left_popup=%d\n", focus_after(popup, popup));
        say_active(w);     printf("taken_back=%d\n", focus_after(other, w));
    }
    kill(pid, SIGTERM);
    waitpid(pid, NULL, 0);
    XCloseDisplay(d);
    return 0;
}
