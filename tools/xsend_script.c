/* Test helper: drives ./umlec by sending synthetic key and mouse events to ITS WINDOW ONLY (XSendEvent).
 * Nothing touches the real pointer, keyboard focus or any other window.
 * Build: gcc tools/xsend_script.c -o xsend_script -lX11
 * Usage: xsend_script <script-file>
 * Script lines:
 *   cwd DIR                      working directory of the program
 *   app ARGS...                  start the program (UMLEC env var overrides the binary) and wait for its window
 *   wait MS
 *   key KEYSYM [ctrl] [shift]    e.g. key o ctrl / key Return / key Escape
 *   type TEXT                    lowercase letters, digits, '.' (no shift needed)
 *   click X Y | dblclick X Y     window coordinates; X/Y may be cx+N, cy-N, W-N, H-N, or ed1 (first editor line)
 *   rclick X Y | rdrag X1 Y1 X2 Y2   the same with the RIGHT button
 *   wheel up|down [ctrl|shift]   one wheel notch over the canvas centre
 *   probe click|key|wheel FROM TO N   N times: move the pointer, wait FROM..TO ms (spread evenly), then send one such input
 *   drag X1 Y1 X2 Y2 [ctrl|shift]  press at 1, move in steps, release at 2 (left button), optionally with a modifier key held
 *   dlg KIND [N]                 click in the Open/Save dialog: row N, path, up, name, ok, cancel   (dbl KIND N = double click)
 *   msg KIND                     click a prompt button: first, second, cancel
 *   menu N                       click File, then menu item N
 *   cliptext FILE                ask the X clipboard for its text (UTF8_STRING) and save it to FILE
 *   clip FILE                    ask the X clipboard for the picture (target image/png), like a word processor, and save it to FILE;
 *                                with no picture on the clipboard FILE is not made; stderr says what the targets were
 *   close                        send WM_DELETE_WINDOW
 * After the last line the program is stopped with SIGTERM (it saves --exit-save and exits); stderr says whether it had exited by itself.
 * The dialog geometry below mirrors dlg_draw()/msg_draw()/menu_draw() in src/main_umlec.c. */
#define _GNU_SOURCE
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <X11/XKBlib.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <sys/wait.h>

static Display *d; static Window w; static int W, H;

/* Ask the CLIPBOARD owner for target `want` (a mime name), wait up to 2 s; the data is returned in *len (NULL: refused / nothing). */
static unsigned char *clip_request(const char *want, unsigned long *len)
{
    Atom sel = XInternAtom(d, "CLIPBOARD", False), tgt = XInternAtom(d, want, False), prop = XInternAtom(d, "UMLEC_TEST_CLIP", False);
    Window me = XCreateSimpleWindow(d, DefaultRootWindow(d), 0, 0, 1, 1, 0, 0, 0);
    unsigned char *data = NULL; int i;
    *len = 0;
    XConvertSelection(d, sel, tgt, prop, me, CurrentTime); XFlush(d);
    for (i = 0; i < 200; i++) {
        XEvent e;
        while (XCheckTypedWindowEvent(d, me, SelectionNotify, &e)) {
            Atom type; int fmt; unsigned long n, after;
            if (e.xselection.property == None) { XDestroyWindow(d, me); return NULL; }
            if (XGetWindowProperty(d, me, prop, 0, 1L << 26, True, AnyPropertyType, &type, &fmt, &n, &after, &data) == Success && data) {
                unsigned long bytes = n * (unsigned long)(fmt/8);
                unsigned char *copy = malloc(bytes ? bytes : 1);
                if (copy) memcpy(copy, data, bytes);
                XFree(data); XDestroyWindow(d, me); *len = bytes; return copy;
            }
            XDestroyWindow(d, me); return NULL;
        }
        usleep(10000);
    }
    XDestroyWindow(d, me); return NULL;
}

/* The program may quit on a key or button PRESS (answering "Save changes?"), so the window can be gone before the release is sent.
 * That is not an error of the test. A program that crashed is still reported: its exit status is checked at the end. */
static int (*default_x_error)(Display *, XErrorEvent *);
static int on_x_error(Display *dp, XErrorEvent *e) { return e->error_code == BadWindow ? 0 : default_x_error(dp, e); }

static Window find_win(Window x)
{
    Window root, parent, *kids = NULL; unsigned n = 0, i; char *name = NULL; Window r = 0;
    if (XFetchName(d, x, &name) && name) { int ok = !strncmp(name, "umlec", 5); XFree(name); if (ok) return x; }
    if (!XQueryTree(d, x, &root, &parent, &kids, &n)) return 0;
    for (i = 0; i < n && !r; i++) r = find_win(kids[i]);
    if (kids) XFree(kids);
    return r;
}
static void sync_size(void) { XWindowAttributes at; XGetWindowAttributes(d, w, &at); W = at.width; H = at.height; }
static void send_motion(int x, int y)
{
    XEvent e; memset(&e, 0, sizeof e);
    e.xmotion.type = MotionNotify; e.xmotion.display = d; e.xmotion.window = w; e.xmotion.root = DefaultRootWindow(d);
    e.xmotion.x = x; e.xmotion.y = y; e.xmotion.same_screen = True;
    XSendEvent(d, w, True, PointerMotionMask, &e); XFlush(d); usleep(60000);
}
static int cur_btn = Button1;                /* which button send_button() uses */
static void send_button(int x, int y, int press)
{
    XEvent e; memset(&e, 0, sizeof e);
    e.xbutton.type = press ? ButtonPress : ButtonRelease; e.xbutton.display = d; e.xbutton.window = w; e.xbutton.root = DefaultRootWindow(d);
    e.xbutton.x = x; e.xbutton.y = y; e.xbutton.button = cur_btn; e.xbutton.same_screen = True;
    e.xbutton.state = press ? 0 : (cur_btn == Button3 ? Button3Mask : Button1Mask);
    XSendEvent(d, w, True, press ? ButtonPressMask : ButtonReleaseMask, &e); XFlush(d); usleep(70000);
}
static void click(int x, int y, int n)
{
    int i;
    send_motion(x, y);
    for (i = 0; i < n; i++) { send_button(x, y, 1); send_button(x, y, 0); if (i + 1 < n) usleep(60000); }
    usleep(120000);
}
static void send_key(KeySym ks, unsigned state, int press)
{
    XEvent e; memset(&e, 0, sizeof e);
    e.xkey.type = press ? KeyPress : KeyRelease; e.xkey.display = d; e.xkey.window = w; e.xkey.root = DefaultRootWindow(d);
    e.xkey.keycode = XKeysymToKeycode(d, ks); e.xkey.state = state; e.xkey.same_screen = True;
    XSendEvent(d, w, True, press ? KeyPressMask : KeyReleaseMask, &e); XFlush(d); usleep(60000);
}
static void key(const char *name, int ctrl, int shift)
{
    KeySym ks = XStringToKeysym(name);
    unsigned st = (ctrl ? ControlMask : 0) | (shift ? ShiftMask : 0);
    if (ks == NoSymbol) { fprintf(stderr, "unknown key %s\n", name); exit(2); }
    if (ctrl) send_key(XK_Control_L, 0, 1);
    if (shift) send_key(XK_Shift_L, ctrl ? ControlMask : 0, 1);
    send_key(ks, st, 1); send_key(ks, st, 0);
    if (shift) send_key(XK_Shift_L, st, 0);
    if (ctrl) send_key(XK_Control_L, ControlMask, 0);
    usleep(120000);
}
static int expr(const char *t)           /* cx, cy, W, H with +N / -N; or a plain number */
{
    int base = 0; const char *p = t;
    if (!strncmp(p, "ed1", 3)) {                        /* middle of the first line of the property editor (see ed_rect() in src/main_umlec.c) */
        int ph = H/2 < 150 ? 150 : (H/2 > 420 ? 420 : H/2); base = 72 + ph + 36 + 14; p += 3; }
    else if (!strncmp(p, "cx", 2)) { base = W/2; p += 2; } else if (!strncmp(p, "cy", 2)) { base = H/2; p += 2; }
    else if (p[0] == 'W') { base = W; p++; } else if (p[0] == 'H') { base = H; p++; }
    return base + (*p ? atoi(p) : 0);
}
/* dialog geometry (see dlg_draw) */
static void dlg_pos(const char *kind, int n, int *x, int *y)
{
    float dw = W - 40 < 680 ? W - 40 : 680, dh = H - 30 < 430 ? H - 30 : 430, bx = (W - dw)/2, by = (H - dh)/2;
    if (!strcmp(kind, "row")) { *x = (int)(bx + dw/2); *y = (int)(by + 82 + 1 + n*26 + 13); }
    else if (!strcmp(kind, "path")) { *x = (int)(bx + 12 + (dw - 24 - 60)/2); *y = (int)(by + 44 + 14); }
    else if (!strcmp(kind, "up")) { *x = (int)(bx + dw - 12 - 26); *y = (int)(by + 44 + 14); }
    else if (!strcmp(kind, "name")) { *x = (int)(bx + 12 + 64 + (dw - 24 - 64)/2); *y = (int)(by + dh - 94 + 14); }
    else if (!strcmp(kind, "ok")) { *x = (int)(bx + dw - 12 - 110 - 8 - 55); *y = (int)(by + dh - 46 + 17); }
    else { *x = (int)(bx + dw - 12 - 55); *y = (int)(by + dh - 46 + 17); }
}
static void msg_pos(const char *kind, int *x, int *y, int three)
{
    float bw = W - 40 < 500 ? W - 40 : 500, bh = 210, bx = (W - bw)/2, by = (H - bh)/2;
    float r3x = bx + bw - 12 - 100, r2x = r3x - 8 - 110, r1x = three ? r2x - 8 - 100 : r3x - 8 - 110, ty = by + bh - 48 + 17;
    if (!strcmp(kind, "cancel")) { *x = (int)(r3x + 50); *y = (int)ty; }
    else if (!strcmp(kind, "second")) { *x = (int)(r2x + 55); *y = (int)ty; }
    else { *x = (int)(r1x + 50); *y = (int)ty; }
}

int main(int argc, char **argv)
{
    FILE *f; char line[1024]; pid_t pid = 0; const char *bin = getenv("UMLEC") ? getenv("UMLEC") : "./umlec"; char cwd[1024] = "";
    int tries;
    if (argc < 2) { fprintf(stderr, "usage: %s <script>\n", argv[0]); return 2; }
    f = fopen(argv[1], "r");
    if (!f) { perror("script"); return 2; }
    d = XOpenDisplay(NULL);
    if (!d) { fprintf(stderr, "no display\n"); return 2; }
    default_x_error = XSetErrorHandler(on_x_error);
    while (fgets(line, sizeof line, f)) {
        char *cmd = strtok(line, " \t\r\n"), *a1, *a2, *a3;
        if (!cmd || cmd[0] == '#') continue;
        if (!strcmp(cmd, "cwd")) { snprintf(cwd, sizeof cwd, "%s", strtok(NULL, "\r\n")); }
        else if (!strcmp(cmd, "app")) {
            char *args[64]; int n = 1; char *t;
            args[0] = "umlec";
            while ((t = strtok(NULL, " \t\r\n")) && n < 60) args[n++] = strdup(t);
            args[n] = NULL;
            pid = fork();
            if (pid == 0) { if (cwd[0] && chdir(cwd)) _exit(126); execv(bin, args); _exit(127); }
            for (tries = 0; tries < 60 && !w; tries++) { usleep(100000); w = find_win(DefaultRootWindow(d)); }
            if (!w) { fprintf(stderr, "window not found\n"); return 3; }
            usleep(700000); sync_size();
        }
        else if (!strcmp(cmd, "wait")) usleep((useconds_t)atoi(strtok(NULL, " ")) * 1000);
        else if (!strcmp(cmd, "key")) {
            char *name = strtok(NULL, " \t\r\n"); int ctrl = 0, shift = 0; char *m;
            while ((m = strtok(NULL, " \t\r\n"))) { if (!strcmp(m, "ctrl")) ctrl = 1; if (!strcmp(m, "shift")) shift = 1; }
            sync_size(); key(name, ctrl, shift);
        }
        else if (!strcmp(cmd, "type")) {
            char *t = strtok(NULL, "\r\n"); char nm[8]; for (; t && *t; t++) {
                if (*t == '.') strcpy(nm, "period"); else if (*t == ' ') strcpy(nm, "space"); else if (*t == '=') { key("equal", 0, XkbKeycodeToKeysym(d, XKeysymToKeycode(d, XK_equal), 0, 0) != XK_equal); continue; }   /* Shift depends on the layout */ else if (*t == ',') strcpy(nm, "comma");
                else if (*t == '-') strcpy(nm, "minus"); else if (*t == '~') strcpy(nm, "Return"); else { nm[0] = *t; nm[1] = 0; }       /* '~' = Enter */
                key(nm, 0, 0);
            }
        }
        else if (!strcmp(cmd, "probe")) {        /* inputs timed around the moment the program starts to doze */
            char *kind = strtok(NULL, " \r\n"); int from = atoi(strtok(NULL, " \r\n")), to = atoi(strtok(NULL, " \r\n")), n = atoi(strtok(NULL, " \r\n")), i;
            for (i = 0; i < n; i++) {
                int x = 600 + (i & 1), y = 600;
                send_motion(x, y);                                                            /* returns 60 ms after the motion */
                usleep((useconds_t)((from - 60)*1000 + (long)(to - from)*1000*i/n));
                if (!strcmp(kind, "key")) { send_key(XK_F9, 0, 1); send_key(XK_F9, 0, 0); }   /* F9 does nothing in the program */
                else { cur_btn = !strcmp(kind, "wheel") ? Button5 : Button1; send_button(x, y, 1); send_button(x, y, 0); cur_btn = Button1; }
                usleep(350000);
            }
        }
        else if (!strcmp(cmd, "click") || !strcmp(cmd, "dblclick")) {
            a1 = strtok(NULL, " "); a2 = strtok(NULL, " \r\n"); sync_size();
            click(expr(a1), expr(a2), !strcmp(cmd, "dblclick") ? 2 : 1);
        }
        else if (!strcmp(cmd, "rclick")) {
            a1 = strtok(NULL, " "); a2 = strtok(NULL, " \r\n"); sync_size();
            cur_btn = Button3; click(expr(a1), expr(a2), 1); cur_btn = Button1;
        }
        else if (!strcmp(cmd, "rdrag")) {
            char *b1 = strtok(NULL, " "), *b2 = strtok(NULL, " "), *b3 = strtok(NULL, " "), *b4 = strtok(NULL, " \r\n"); int i, x1, y1, x2, y2;
            sync_size(); x1 = expr(b1); y1 = expr(b2); x2 = expr(b3); y2 = expr(b4);
            cur_btn = Button3;
            send_motion(x1, y1); send_button(x1, y1, 1);
            for (i = 1; i <= 10; i++) send_motion(x1 + (x2 - x1)*i/10, y1 + (y2 - y1)*i/10);
            send_button(x2, y2, 0); usleep(150000);
            cur_btn = Button1;
        }
        else if (!strcmp(cmd, "wheel")) {
            char *dir = strtok(NULL, " \r\n"), *mod = strtok(NULL, " \r\n"); XEvent e; int x, y;
            sync_size(); x = (W - 320)/2; y = H/2; send_motion(x, y);
            memset(&e, 0, sizeof e);
            e.xbutton.type = ButtonPress; e.xbutton.display = d; e.xbutton.window = w; e.xbutton.root = DefaultRootWindow(d);
            e.xbutton.x = x; e.xbutton.y = y; e.xbutton.same_screen = True; e.xbutton.button = (dir && !strcmp(dir, "up")) ? Button4 : Button5;
            e.xbutton.state = mod ? (!strcmp(mod, "ctrl") ? ControlMask : ShiftMask) : 0;
            if (mod) send_key(!strcmp(mod, "ctrl") ? XK_Control_L : XK_Shift_L, 0, 1);          /* the app reads modifiers from key state */
            XSendEvent(d, w, True, ButtonPressMask, &e); XFlush(d); usleep(60000);
            e.xbutton.type = ButtonRelease; XSendEvent(d, w, True, ButtonReleaseMask, &e); XFlush(d); usleep(150000);
            if (mod) send_key(!strcmp(mod, "ctrl") ? XK_Control_L : XK_Shift_L, e.xbutton.state, 0);
        }
        else if (!strcmp(cmd, "drag")) {
            char *b1 = strtok(NULL, " "), *b2 = strtok(NULL, " "), *b3 = strtok(NULL, " "), *b4 = strtok(NULL, " \r\n"), *mod = strtok(NULL, " \r\n"); int i, x1, y1, x2, y2;
            KeySym mk = NoSymbol;
            if (mod) mk = !strncmp(mod, "ctrl", 4) ? XK_Control_L : !strncmp(mod, "space", 5) ? XK_space : XK_Shift_L;
            sync_size(); x1 = expr(b1); y1 = expr(b2); x2 = expr(b3); y2 = expr(b4);
            if (mk != NoSymbol) send_key(mk, 0, 1);
            send_motion(x1, y1); send_button(x1, y1, 1);
            for (i = 1; i <= 10; i++) send_motion(x1 + (x2 - x1)*i/10, y1 + (y2 - y1)*i/10);
            send_button(x2, y2, 0); usleep(150000);
            if (mk != NoSymbol) send_key(mk, 0, 0);
        }
        else if (!strcmp(cmd, "dlg") || !strcmp(cmd, "dbl")) {
            int x, y, n = 0; a1 = strtok(NULL, " \r\n"); a2 = strtok(NULL, " \r\n"); if (a2) n = atoi(a2); sync_size();
            dlg_pos(!strcmp(a1, "row") ? "row" : a1, n, &x, &y);
            click(x, y, !strcmp(cmd, "dbl") ? 2 : 1);
        }
        else if (!strcmp(cmd, "msg")) {
            int x, y; a1 = strtok(NULL, " \r\n"); a2 = strtok(NULL, " \r\n"); sync_size();
            msg_pos(a1, &x, &y, a2 == NULL || strcmp(a2, "two"));            /* default: the 3-button prompt */
            click(x, y, 1);
        }
        else if (!strcmp(cmd, "menu")) {
            a1 = strtok(NULL, " \r\n"); sync_size(); click(8 + 29, 22, 1); usleep(250000); click(150, 44 + 4 + atoi(a1)*30 + 15, 1);
        }
        else if (!strcmp(cmd, "cliptext")) {
            char *file = strtok(NULL, "\r\n"); unsigned long n = 0; unsigned char *txt = clip_request("UTF8_STRING", &n);
            if (!txt) fprintf(stderr, "helper: cliptext: no text on the clipboard\n");
            else { FILE *f = fopen(file, "wb"); if (f) { fwrite(txt, 1, n, f); fclose(f); } fprintf(stderr, "helper: cliptext: %lu bytes\n", n); free(txt); }
        }
        else if (!strcmp(cmd, "clip")) {
            char *file = strtok(NULL, "\r\n"); unsigned long n = 0; unsigned char *png = clip_request("image/png", &n);
            if (!png) fprintf(stderr, "helper: clip: no image/png on the clipboard\n");
            else { FILE *f = fopen(file, "wb"); if (f) { fwrite(png, 1, n, f); fclose(f); } fprintf(stderr, "helper: clip: image/png, %lu bytes\n", n); free(png); }
        }
        else if (!strcmp(cmd, "close")) {
            XEvent e; memset(&e, 0, sizeof e);
            e.xclient.type = ClientMessage; e.xclient.window = w; e.xclient.display = d;
            e.xclient.message_type = XInternAtom(d, "WM_PROTOCOLS", False); e.xclient.format = 32;
            e.xclient.data.l[0] = (long)XInternAtom(d, "WM_DELETE_WINDOW", False);
            XSendEvent(d, w, False, NoEventMask, &e); XFlush(d); usleep(200000);
        }
        (void)a3;
    }
    if (pid) {                                          /* the script is done: end the program and say how it ended */
        int st = 0, i; pid_t got;
        usleep(250000);                                 /* let it handle the last events */
        got = waitpid(pid, &st, WNOHANG);
        if (got == 0) {                                 /* still running (the normal case): ask it to save and exit */
            kill(pid, SIGTERM);
            for (i = 0; i < 500 && (got = waitpid(pid, &st, WNOHANG)) == 0; i++) usleep(20000);
            if (got == 0) { kill(pid, SIGKILL); waitpid(pid, &st, 0); fprintf(stderr, "helper: app did not stop, killed\n"); return 4; }
            fprintf(stderr, "helper: app stopped by helper\n");
        } else fprintf(stderr, "helper: app exited by itself\n");
        if (WIFSIGNALED(st) || (WIFEXITED(st) && WEXITSTATUS(st) != 0)) { fprintf(stderr, "helper: app crashed (status %d)\n", st); return 5; }
    }
    return 0;
}
