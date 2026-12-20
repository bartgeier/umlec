#!/usr/bin/env python3
"""Generate a single-file raylib amalgamation (RGFW desktop backend).

Usage: amalgamate.py <raylib-src-dir> <raygui-src-dir> <out-dir>

Outputs in <out-dir>:
  raylib_amalgam.h   public API (raylib.h)
  raylib_amalgam.c   rcore + rshapes + rtextures + rtext + rlgl + RGFW + stb_*
                     with every local #include "..." inlined exactly once
  raygui.h           raygui, only its raylib.h include is redirected

Method: recursive textual inlining. A file is inlined at its first
#include only, so e.g. RLGL_IMPLEMENTATION (defined before the first
include of rlgl.h in rcore.c) is honoured and later includes of the same
header add nothing. Platform backends other than RGFW are skipped, as are
the audio and models modules.
"""
import os
import re
import shutil
import sys

INCLUDE_RE = re.compile(r'^\s*#\s*include\s+"([^"]+)"')

# Modules we compile, in order.
MODULES = ["rcore.c", "rshapes.c", "rtextures.c", "rtext.c"]

# Includes that are never inlined (dead branches or dropped modules).
SKIP_PREFIXES = (
    "platforms/rcore_android.c",
    "platforms/rcore_desktop_glfw.c",
    "platforms/rcore_desktop_sdl.c",
    "platforms/rcore_desktop_win32.c",
    "platforms/rcore_drm.c",
    "platforms/rcore_memory.c",
    "platforms/rcore_web.c",
    "platforms/rcore_web_emscripten.c",
    "platforms/rcore_template.c",
    "external/glad_gles2.h",
    "external/rlsw.h",
    "pico/",
)

# Headers that cannot be inlined textually, replaced by a minimal substitute.
# stb_image_resize2.h #includes itself ~8 times with different macros (template
# trick), which text inlining cannot reproduce. raylib only uses
# stbir_resize_uint8_linear() in ImageResize(); we supply a plain bilinear one
# (no area-averaging, so heavy downscaling aliases).
REPLACEMENTS = {
    "external/stb_image_resize2.h": r'''
/* amalgam: minimal replacement for stb_image_resize2.h */
typedef int stbir_pixel_layout; /* 1..4 = number of channels, as used by raylib */
static unsigned char *stbir_resize_uint8_linear(const unsigned char *in, int iw, int ih, int istride,
                                                unsigned char *out, int ow, int oh, int ostride,
                                                stbir_pixel_layout ch)
{
    int x, y, c;
    if (istride <= 0) istride = iw*ch;
    if (ostride <= 0) ostride = ow*ch;
    for (y = 0; y < oh; y++) {
        float fy = (oh > 1) ? (y*(float)(ih - 1))/(float)(oh - 1) : 0.0f;
        int y0 = (int)fy, y1 = (y0 + 1 < ih) ? y0 + 1 : y0;
        float ty = fy - (float)y0;
        for (x = 0; x < ow; x++) {
            float fx = (ow > 1) ? (x*(float)(iw - 1))/(float)(ow - 1) : 0.0f;
            int x0 = (int)fx, x1 = (x0 + 1 < iw) ? x0 + 1 : x0;
            float tx = fx - (float)x0;
            for (c = 0; c < ch; c++) {
                float a = in[y0*istride + x0*ch + c]*(1.0f - tx) + in[y0*istride + x1*ch + c]*tx;
                float b = in[y1*istride + x0*ch + c]*(1.0f - tx) + in[y1*istride + x1*ch + c]*tx;
                out[y*ostride + x*ch + c] = (unsigned char)(a*(1.0f - ty) + b*ty + 0.5f);
            }
        }
    }
    return out;
}
''',
}

# Exact-text patches applied to the final amalgam; each must match exactly once.
PATCHES = [
    # Directional resize cursors (see the comment in the replacement text).
    ('// Register all input events\nvoid PollInputEvents(void)\n{',
     '// [amalgam patch] Set one of RGFW\'s own standard cursors by RGFW number. raylib\'s MOUSE_CURSOR_* enum has no directional\n// corner cursors, and its diagonal resize cursors map (on X11) to the single-arrow "top_left_corner"/"top_right_corner",\n// which point UP at the bottom corners. The checks make the build fail if RGFW ever renumbers its cursors.\nvoid amalgam_SetMouseCursorRGFW(int icon);\nvoid amalgam_SetMouseCursorRGFW(int icon)\n{\n    if (icon >= 0 && icon < (int)RGFW_mouseIconCount) RGFW_window_setMouseStandard(platform.window, (RGFW_mouseIcon)icon);\n}\ntypedef char amalgam_check_cursor_nw[(RGFW_mouseResizeNW == 9) ? 1 : -1];\ntypedef char amalgam_check_cursor_ne[(RGFW_mouseResizeNE == 11) ? 1 : -1];\ntypedef char amalgam_check_cursor_se[(RGFW_mouseResizeSE == 13) ? 1 : -1];\ntypedef char amalgam_check_cursor_sw[(RGFW_mouseResizeSW == 15) ? 1 : -1];\n\n// Register all input events\nvoid PollInputEvents(void)\n{'),
    # raylib's RGFW backend only polls events (EnableEventWaiting is not implemented). Add a blocking wait so
    # applications can sleep until input arrives instead of redrawing at 60 Hz while idle.
    ('// Register all input events\nvoid PollInputEvents(void)\n{',
     "// [amalgam patch] Block until a window/input event arrives or `seconds` have passed (idle CPU saving; the stock\n// backend only polls).  RGFW's macOS wait passes milliseconds to a seconds-based API, so only X11/Wayland/Windows use it;\n// elsewhere just sleep a little.\nvoid amalgam_WaitForEvents(double seconds);\nvoid amalgam_WaitForEvents(double seconds)\n{\n    if (seconds < 0.0) seconds = 0.0;\n#if defined(RGFW_X11) || defined(RGFW_WAYLAND) || defined(_WIN32)\n    RGFW_waitForEvent((i32)(seconds*1000.0 + 0.5));\n#else\n    WaitTime(seconds < 0.05 ? seconds : 0.05);\n#endif\n}\n\n// [amalgam patch] True if the last PollInputEvents() brought input that the NEXT poll would discard (presses and releases,\n// typed keys, wheel, pointer motion, resize). An application that polls again after waiting must read that input first,\n// or a click that arrived during EndDrawing() is silently lost.\nbool amalgam_HasUnreadInput(void);\nbool amalgam_HasUnreadInput(void)\n{\n    int i;\n    if ((CORE.Input.Keyboard.keyPressedQueueCount > 0) || (CORE.Input.Keyboard.charPressedQueueCount > 0)) return true;\n    for (i = 0; i < MAX_KEYBOARD_KEYS; i++)\n        if ((CORE.Input.Keyboard.currentKeyState[i] != CORE.Input.Keyboard.previousKeyState[i]) || CORE.Input.Keyboard.keyRepeatInFrame[i]) return true;\n    for (i = 0; i < MAX_MOUSE_BUTTONS; i++)\n        if (CORE.Input.Mouse.currentButtonState[i] != CORE.Input.Mouse.previousButtonState[i]) return true;\n    if ((CORE.Input.Mouse.currentWheelMove.x != 0.0f) || (CORE.Input.Mouse.currentWheelMove.y != 0.0f)) return true;\n    if ((CORE.Input.Mouse.currentPosition.x != CORE.Input.Mouse.previousPosition.x) ||\n        (CORE.Input.Mouse.currentPosition.y != CORE.Input.Mouse.previousPosition.y)) return true;\n    return CORE.Window.resizedLastFrame;\n}\n\n// Register all input events\nvoid PollInputEvents(void)\n{"),
    # Without OpenGL 3.3 (a virtual machine with no graphics driver offers 1.1) raylib carries on and crashes inside its shader loader.
    # Stop InitWindow() instead, so that IsWindowReady() is false and the application can say what is missing.
    ('    // Initialize render dimensions for embedded platforms\n    // NOTE: On desktop platforms (GLFW, SDL, etc.), CORE.Window.render.width/height are set during window creation',
     '    // [amalgam patch] OpenGL 3.3 is required: without it the code below crashes. Leave CORE.Window.ready false.\n#if defined(GRAPHICS_API_OPENGL_33)\n    if (!GLAD_GL_VERSION_3_3)\n    {\n        TRACELOG(LOG_WARNING, "SYSTEM: OpenGL 3.3 is not available");\n        CORE.Window.ready = false;\n        return;\n    }\n#endif\n\n    // Initialize render dimensions for embedded platforms\n    // NOTE: On desktop platforms (GLFW, SDL, etc.), CORE.Window.render.width/height are set during window creation'),
    # The keyboard focus can be stuck on another X11 window (XWayland): read held modifiers, take the focus back.
    ('// Register all input events\nvoid PollInputEvents(void)\n{',
     '// [amalgam patch] Offer a PNG picture of what was just copied, next to the text (X11: the target image/png of the CLIPBOARD\n// selection). Call it AFTER SetClipboardText(), which clears the picture. Too big for one X request: no picture (no INCR transfer).\n// Other platforms: nothing yet.\nvoid amalgam_SetClipboardPNG(const unsigned char *png, int size);\nvoid amalgam_SetClipboardPNG(const unsigned char *png, int size)\n{\n#if defined(RGFW_X11) && !defined(RGFW_WAYLAND)\n    if (!png || size <= 0 || (unsigned long)size + 1024 > (unsigned long)XMaxRequestSize(_RGFW->display)*4UL) return;\n    if (XGetSelectionOwner(_RGFW->display, XInternAtom(_RGFW->display, \"CLIPBOARD\", False)) != _RGFW->helperWindow) return;\n    amalgam_clip_png_clear();\n    amalgam_clip_png = (unsigned char *)malloc((size_t)size);\n    if (!amalgam_clip_png) return;\n    memcpy(amalgam_clip_png, png, (size_t)size);\n    amalgam_clip_png_len = (unsigned long)size;\n#else\n    (void)png; (void)size;\n#endif\n}\n\n// [amalgam patch] Under XWayland the keyboard focus can stay on ANOTHER X11 window while ours is under the pointer and shown as\n// active (seen on Hyprland after moving a window to a workspace with a Java program). Wheel and clicks then arrive, keys do not.\n// amalgam_HeldModifiers() asks the server which modifiers are down (1 = Ctrl, 2 = Shift); amalgam_TakeKeyboard() brings the focus here.\n// X11 only; elsewhere they do nothing.\nunsigned amalgam_HeldModifiers(void);\nunsigned amalgam_HeldModifiers(void)\n{\n#if defined(RGFW_X11) && !defined(RGFW_WAYLAND)\n    Window root, child;\n    int rx, ry, wx, wy;\n    unsigned int mask = 0;\n    if (!XQueryPointer(_RGFW->display, platform.window->src.window, &root, &child, &rx, &ry, &wx, &wy, &mask)) return 0;\n    return ((mask & ControlMask) ? 1u : 0u) | ((mask & ShiftMask) ? 2u : 0u);\n#else\n    return 0;\n#endif\n}\n// [amalgam patch] An error message for the user: a message box on Windows (a program without a console prints nothing there).\nvoid amalgam_ShowError(const char *text);\nvoid amalgam_ShowError(const char *text)\n{\n#if defined(_WIN32)\n    MessageBoxA(NULL, text, \"umlec\", MB_ICONERROR);\n#else\n    (void)text;\n#endif\n}\n\nvoid amalgam_TakeKeyboard(void);\nvoid amalgam_TakeKeyboard(void)\n{\n#if defined(RGFW_X11) && !defined(RGFW_WAYLAND)\n    Window focus = None;\n    int revert;\n    XGetInputFocus(_RGFW->display, &focus, &revert);\n    if (focus != platform.window->src.window) XSetInputFocus(_RGFW->display, platform.window->src.window, RevertToPointerRoot, CurrentTime);\n#endif\n}\n\n// [amalgam patch] True when the window manager calls OUR window active (_NET_ACTIVE_WINDOW) but the keyboard focus is at another,\n// ordinary window: the contradiction XWayland produced. A popup (override-redirect: menu, launcher) may hold the keyboard.\n#if defined(RGFW_X11) && !defined(RGFW_WAYLAND)\nstatic int amalgam_ignore_x_error(Display *d, XErrorEvent *e) { (void)d; (void)e; return 0; }   // the other window may vanish\n#endif\nbool amalgam_KeyboardStranded(void);\nbool amalgam_KeyboardStranded(void)\n{\n#if defined(RGFW_X11) && !defined(RGFW_WAYLAND)\n    Display *d = _RGFW->display;\n    Window mine = platform.window->src.window, root = DefaultRootWindow(d), focus = None, active = None, w, parent, up, *kids;\n    Atom type;\n    int revert, fmt;\n    unsigned long n = 0, left = 0;\n    unsigned int nkids;\n    unsigned char *prop = NULL;\n    XWindowAttributes at;\n    bool stranded = false;\n    int (*before)(Display *, XErrorEvent *);\n    XGetInputFocus(d, &focus, &revert);\n    if (focus == mine) return false;\n    if (XGetWindowProperty(d, root, XInternAtom(d, "_NET_ACTIVE_WINDOW", False), 0, 1, False, XA_WINDOW, &type, &fmt, &n, &left, &prop) == Success && prop) {\n        if (n == 1) active = *(Window *)prop;\n        XFree(prop);\n    }\n    if (active != mine) return false;\n    if (focus == None || focus == PointerRoot || focus == root) return true;\n    before = XSetErrorHandler(amalgam_ignore_x_error);\n    for (w = focus; w != mine; w = parent) {             // up to its top-level window\n        kids = NULL; parent = None;\n        if (!XQueryTree(d, w, &up, &parent, &kids, &nkids)) break;\n        if (kids) XFree(kids);\n        if (parent == root || parent == None) { stranded = XGetWindowAttributes(d, w, &at) && !at.override_redirect; break; }\n    }\n    XSync(d, False);\n    XSetErrorHandler(before);\n    return stranded;\n#else\n    return false;\n#endif\n}\n\n// Register all input events\nvoid PollInputEvents(void)\n{'),
    # raylib's RGFW backend resets keyRepeatInFrame[] every poll but never sets it (GLFW/SDL/Win32 do), so
    # IsKeyPressedRepeat() never fires and held keys do not repeat in applications that rely on it.
    ('        CORE.Input.Keyboard.currentKeyState[key] = 1;\n\n        if ((key == CORE.Input.Keyboard.exitKey) && !e->repeat) RGFW_window_setShouldClose(platform.window, true);',
     '        // [amalgam patch] this backend never recorded key repeats, so IsKeyPressedRepeat() was always false\n        // (held Backspace/Delete/arrows acted like a single press). RGFW reports the repeat flag; a press for a\n        // key that is already down is a repeat as well (servers with detectable auto-repeat send no release).\n        if (e->repeat || (CORE.Input.Keyboard.currentKeyState[key] == 1)) CORE.Input.Keyboard.keyRepeatInFrame[key] = 1;\n\n        CORE.Input.Keyboard.currentKeyState[key] = 1;\n\n        if ((key == CORE.Input.Keyboard.exitKey) && !e->repeat) RGFW_window_setShouldClose(platform.window, true);'),
    # raylib's RGFW backend does not implement GetKeyName() (logs "unsupported", returns ""), although RGFW can
    # tell which character a physical key produces on the current keyboard layout (RGFW_physicalToMappedKey).
    # Implement it, so applications can bind shortcuts to the LETTER on the key cap (Ctrl+Z on QWERTZ/AZERTY).
    ("""// Get physical key name
const char *GetKeyName(int key)
{
    TRACELOG(LOG_WARNING, "GetKeyName() unsupported on target platform");

    return "";
}""",
     """// Get the character a physical (QWERTY-position) key produces on the current keyboard layout,
// e.g. "z" for KEY_Y on a QWERTZ keyboard; "" if it is not a printable ASCII character  [amalgam patch]
const char *GetKeyName(int key)
{
    static char name[8];
    unsigned i, n = (unsigned)(sizeof(RGFW_keyConvertTable)/sizeof(unsigned short));
    name[0] = '\\0';
    for (i = 0; i < n; i++) {
        if (RGFW_keyConvertTable[i] == key) {
            unsigned c = (unsigned)RGFW_physicalToMappedKey((RGFW_key)i);
            if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
            if (c >= 32 && c < 127) { name[0] = (char)c; name[1] = '\\0'; }
            break;
        }
    }
    return name;
}"""),
    # minigamepad (bundled with RGFW) bug: mg_gamepad_release() moves the node to
    # the free list and zeroes/relinks it, so `cur = cur->prev` afterwards walks the
    # free list and never terminates. Seen as CloseWindow() hanging at 100% CPU
    # when a /dev/input device is detected as a gamepad. Save `prev` first.
    ("""    for (cur = gamepads->list.cur; cur != NULL; cur = cur->prev) {
        mg_gamepad_release(gamepads, cur);
    }""",
     """    for (cur = gamepads->list.cur; cur != NULL; ) {
        mg_gamepad* amalgam_prev = cur->prev; /* amalgam patch: read before release */
        mg_gamepad_release(gamepads, cur);
        cur = amalgam_prev;
    }"""),
]

# --- X11 text input in windows WITHOUT an input-method context (typical on Xwayland) ---------------------------
# RGFW's fallback used XKB levels 0/1 only: AltGr characters (e.g. '{' on a Swiss keyboard) were impossible and dead
# keys (^ + a -> a-circumflex) did not work.  The replacement (full key state + dead-key composition) lives in
# tools/x11_keychar.inc, generated by tools/make_x11_keychar.py, and is spliced in before RGFW_physicalToMappedKey.
_RGFW_FALLBACK_OLD = '\t\t\t} else {\n\t\t\t\tWindow root = DefaultRootWindow(_RGFW->display);\n\t\t\t\tWindow ret_root, ret_child;\n\t\t\t\tint root_x, root_y, win_x, win_y;\n\t\t\t\tunsigned int mask;\n\t\t\t\tXQueryPointer(_RGFW->display, root, &ret_root, &ret_child, &root_x, &root_y, &win_x, &win_y, &mask);\n\t\t\t\tKeySym sym = (KeySym)XkbKeycodeToKeysym(_RGFW->display, (KeyCode)E.xkey.keycode, 0, (KeyCode)mask & ShiftMask ? 1 : 0);\n\n\t\t\t\tif ((mask & LockMask) && sym >= XK_a && sym <= XK_z)\n\t\t\t\t\tsym = (mask & ShiftMask) ? sym + 32 : sym - 32;\n\t\t\t\tif ((u8)sym != (u32)sym)\n\t\t\t\t\tsym = 0;\n\n\t\t\t\tRGFW_keyCharCallback(win, (u8)sym);\n\t\t\t}\n'
_RGFW_FALLBACK_NEW = (
    "\t\t\t} else {\n"
    "\t\t\t\t/* [amalgam patch] no input-method context: full XKB state + dead keys (see x11_keychar.inc) */\n"
    "\t\t\t\tu32 cps[2];\n"
    "\t\t\t\tint ncp = amalgam_x11_keychars(_RGFW->display, (int)E.xkey.keycode, (unsigned)E.xkey.state, cps);\n"
    "\t\t\t\tfor (int ci = 0; ci < ncp; ci++) RGFW_keyCharCallback(win, cps[ci]);\n"
    "\t\t\t}\n")
_RGFW_ANCHOR = "RGFW_key RGFW_FUNC(RGFW_physicalToMappedKey) (RGFW_key key) {\n    KeyCode keycode = (KeyCode)RGFW_rgfwToApiKey(key);"

def _x11_keychar_patches():
    here = os.path.dirname(os.path.abspath(__file__))
    with open(os.path.join(here, "x11_keychar.inc"), encoding="utf-8") as f:
        helper = f.read()
    return [(_RGFW_FALLBACK_OLD, _RGFW_FALLBACK_NEW), (_RGFW_ANCHOR, helper + "\n" + _RGFW_ANCHOR)]

PATCHES += _x11_keychar_patches()

# Windows: the window class has no background brush, so a strip that a resize exposes is painted by nobody and shows black (the OpenGL buffer for
# it is undefined, and while the window is dragged Windows runs its own message loop: the program's frame loop does not run until the drag
# ends). A light gray brush (the colour of the properties panel) makes that strip gray instead. No CS_HREDRAW / CS_VREDRAW: they would repaint
# the WHOLE window gray at every step of the drag.
PATCHES += [
    ("\tClass.lpfnWndProc = WndProcW;\n",
     "\tClass.lpfnWndProc = WndProcW;\n\tClass.hbrBackground = CreateSolidBrush(RGB(245, 245, 245)); /* [amalgam patch] gray, not black, where a resize exposes new area */\n"),
]

# Windows: RGFW_physicalToMappedKey() (behind GetKeyName) asked ToUnicodeEx with the LIVE keyboard state. With Ctrl held, which is exactly
# when Ctrl+Z is pressed, it returns control characters (0x1A for Z) instead of the letter, so the shortcut table fell back to US positions
# and Ctrl+Z / Ctrl+Y were swapped on a German layout. An empty state asks "which character does this key make WITHOUT modifiers on this
# layout"; flag 4 (Windows 10 1607+) keeps the call from changing the keyboard state (a dead key must not be swallowed).
PATCHES += [
    ("""    if (!GetKeyboardState(keyboardState))
        return key;

    UINT vk = MapVirtualKeyW(vsc, MAPVK_VSC_TO_VK);""",
     """    /* [amalgam patch] no modifiers: the letter the key makes on this layout, also while Ctrl / Shift / Alt are held */

    UINT vk = MapVirtualKeyW(vsc, MAPVK_VSC_TO_VK);"""),
    ("ToUnicodeEx(vk, vsc, keyboardState, charBuffer, 1, 0, layout)",
     "ToUnicodeEx(vk, vsc, keyboardState, charBuffer, 1, 4, layout)"),
]
# Windows only: a child process (the update wizard runs curl.exe, hidden) and the program's own path. The application is compiled
# BEFORE windows.h is included (its names clash with raylib's), so these few Win32 calls live here; elsewhere it uses fork / exec itself.
PATCHES += [
    ("// [amalgam patch] An error message for the user: a message box on Windows",
     """// [amalgam patch] Child processes and the program's own path (Windows only; the application declares them itself).
#if defined(_WIN32)
void *amalgam_ProcStart(const char *cmdline);
int amalgam_ProcPoll(void *h, int *code);
void amalgam_ProcKill(void *h);
int amalgam_ExePath(char *buf, int n);
void *amalgam_ProcStart(const char *cmdline)            // no console window; NULL if the program could not be started
{
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    char *cl = _strdup(cmdline);                         // CreateProcess may write into the command line
    void *h = NULL;
    if (!cl) return NULL;
    memset(&si, 0, sizeof si); si.cb = sizeof si;
    memset(&pi, 0, sizeof pi);
    if (CreateProcessA(NULL, cl, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) { CloseHandle(pi.hThread); h = (void *)pi.hProcess; }
    free(cl);
    return h;
}
int amalgam_ProcPoll(void *h, int *code)                 // 0 = still running; 1 = finished (the handle is closed, *code is the exit code)
{
    DWORD c = 0;
    if (WaitForSingleObject((HANDLE)h, 0) == WAIT_TIMEOUT) return 0;
    if (!GetExitCodeProcess((HANDLE)h, &c)) c = 1;
    *code = (int)c;
    CloseHandle((HANDLE)h);
    return 1;
}
void amalgam_ProcKill(void *h)
{
    TerminateProcess((HANDLE)h, 1);
    WaitForSingleObject((HANDLE)h, 2000);
    CloseHandle((HANDLE)h);
}
int amalgam_ExePath(char *buf, int n)                    // the full path of the running program
{
    DWORD k = GetModuleFileNameA(NULL, buf, (DWORD)n);
    return k > 0 && k < (DWORD)n;
}
#endif

// [amalgam patch] An error message for the user: a message box on Windows"""),
]
# Older MinGW-w64 (Ubuntu 22.04) has no playsoundapi.h; it only keeps a Windows name from clashing, so it is optional.
PATCHES += [
    ("#include <windows.h>\n#include <playsoundapi.h>\n",
     "#include <windows.h>\n#if defined(__has_include)   // [amalgam patch] missing in older MinGW-w64\n#if __has_include(<playsoundapi.h>)\n#include <playsoundapi.h>\n#endif\n#else\n#include <playsoundapi.h>\n#endif\n"),
]
# Older Linux headers (Ubuntu 22.04, which the release is built on, for a program that also runs on older distributions) lack ABS_PROFILE.
PATCHES += [
    ("#include <linux/input-event-codes.h>\n",
     "#include <linux/input-event-codes.h>\n#ifndef ABS_PROFILE   // [amalgam patch] missing in older kernel headers\n#define ABS_PROFILE 0x21\n#endif\n"),
]
# A picture (PNG) next to the text on the X11 clipboard, see amalgam_SetClipboardPNG().
PATCHES += [
    ('RGFWDEF void RGFW_XHandleClipboardSelection(XEvent* event);\nvoid RGFW_XHandleClipboardSelection(XEvent* event) { RGFW_UNUSED(event);',
     '// [amalgam patch] A picture (PNG) next to the text on the clipboard: offered as the target image/png. Set by amalgam_SetClipboardPNG().\nstatic unsigned char *amalgam_clip_png = NULL;\nstatic unsigned long amalgam_clip_png_len = 0;\nstatic void amalgam_clip_png_clear(void) { if (amalgam_clip_png) free(amalgam_clip_png); amalgam_clip_png = NULL; amalgam_clip_png_len = 0; }\n\nRGFWDEF void RGFW_XHandleClipboardSelection(XEvent* event);\nvoid RGFW_XHandleClipboardSelection(XEvent* event) { RGFW_UNUSED(event);'),
    ('        Atom targets[4] = {0};\n        targets[0] = TARGETS;\n        targets[1] = MULTIPLE;\n        targets[2] = UTF8_STRING;\n        targets[3] = XA_STRING;\n\n        XChangeProperty(_RGFW->display, request->requestor, request->property,\n                        XA_ATOM, 32, PropModeReplace, (u8*) targets, sizeof(targets) / sizeof(Atom));\n    }  else if (request->target == MULTIPLE) {',
     '        Atom targets[5] = {0};\n        unsigned long ntargets = 4;\n        targets[0] = TARGETS;\n        targets[1] = MULTIPLE;\n        targets[2] = UTF8_STRING;\n        targets[3] = XA_STRING;\n        if (amalgam_clip_png) targets[ntargets++] = XInternAtom(_RGFW->display, "image/png", False);   // [amalgam patch]\n\n        XChangeProperty(_RGFW->display, request->requestor, request->property,\n                        XA_ATOM, 32, PropModeReplace, (u8*) targets, (int)ntargets);\n    }  else if (request->target == MULTIPLE) {'),
    ('    else {\n        int i;\n        for (i = 0;  i < formatCount;  i++) {\n\t\t\tif (request->target != formats[i])',
     '    else if (amalgam_clip_png && request->target == XInternAtom(_RGFW->display, "image/png", False)) {   // [amalgam patch]\n        XChangeProperty(_RGFW->display, request->requestor, request->property, request->target,\n                        8, PropModeReplace, amalgam_clip_png, (int)amalgam_clip_png_len);\n    }\n    else {\n        int i;\n        for (i = 0;  i < formatCount;  i++) {\n\t\t\tif (request->target != formats[i])'),
    ('    /* request ownership of the clipboard section and request to convert it, this means its our job to convert it */\n\tXSetSelectionOwner(_RGFW->display, CLIPBOARD, _RGFW->helperWindow, CurrentTime);',
     '    amalgam_clip_png_clear();   /* [amalgam patch] a new text clipboard has no picture until amalgam_SetClipboardPNG() adds one */\n    /* request ownership of the clipboard section and request to convert it, this means its our job to convert it */\n\tXSetSelectionOwner(_RGFW->display, CLIPBOARD, _RGFW->helperWindow, CurrentTime);'),
]

# The text of the X11 clipboard is served WITH its terminating NUL (clipboard_len counts it): other programs would paste it as a stray character.
PATCHES += [
    ('\t\t\t\t\t8, PropModeReplace, (const unsigned char *)_RGFW->clipboard, (i32)_RGFW->clipboard_len);',
     '\t\t\t\t\t8, PropModeReplace, (const unsigned char *)_RGFW->clipboard, (i32)(_RGFW->clipboard_len > 0 ? _RGFW->clipboard_len - 1 : 0));'),
    ('\t\t\t\t\t\t\t\t8, PropModeReplace, (u8*) _RGFW->clipboard, (i32)_RGFW->clipboard_len);',
     '\t\t\t\t\t\t\t\t8, PropModeReplace, (u8*) _RGFW->clipboard, (i32)(_RGFW->clipboard_len > 0 ? _RGFW->clipboard_len - 1 : 0));'),
]

# Exact (unrounded) glyph advances: raylib keeps them only in whole pixels of the size a font was loaded at.
_ADV_ANCHOR = "// Load font data for further use\n// NOTE: Requires TTF font memory data and can generate SDF data\nGlyphInfo *LoadFontData("
PATCHES += [(_ADV_ANCHOR, """// [amalgam patch] Advance of every codepoint in the font's own units; false if the data is no usable TrueType font.
bool amalgam_FontAdvances(const unsigned char *data, const int *codepoints, int count, unsigned short *out);
bool amalgam_FontAdvances(const unsigned char *data, const int *codepoints, int count, unsigned short *out)
{
    stbtt_fontinfo info;
    int i, advance, bearing;
    if (!stbtt_InitFont(&info, (unsigned char *)data, 0)) return false;
    for (i = 0; i < count; i++) { stbtt_GetCodepointHMetrics(&info, codepoints[i], &advance, &bearing); out[i] = (unsigned short)advance; }
    return true;
}

""" + _ADV_ANCHOR)]

# Quiet the compiler for the single file: raylib defines MIN / BIT_CHECK / COLOR_EQUAL in two of its modules with slightly different text
# (a "redefined" warning once the modules are one file) and a few strstr() results are stored in non-const pointers.
PATCHES += [
    ("        #define MIN(a,b) (((a)<(b))?(a):(b))", "        #ifndef MIN\n        #define MIN(a,b) (((a)<(b))?(a):(b))\n        #endif"),
    ("    #define BIT_CHECK(a,b) ((a) & (1u << (b)))", "    #ifndef BIT_CHECK\n    #define BIT_CHECK(a,b) ((a) & (1u << (b)))\n    #endif"),
    ("    #define COLOR_EQUAL(col1, col2) ((col1.r == col2.r) && (col1.g == col2.g) && (col1.b == col2.b) && (col1.a == col2.a))",
     "    #ifndef COLOR_EQUAL\n    #define COLOR_EQUAL(col1, col2) ((col1.r == col2.r) && (col1.g == col2.g) && (col1.b == col2.b) && (col1.a == col2.a))\n    #endif"),
    ("\n                insertPoint = strstr(text, search);", "\n                insertPoint = (char *)strstr(text, search);"),
    ("\n            insertPoint = strstr(text, search);", "\n            insertPoint = (char *)strstr(text, search);"),
    ("        char *ptr = strstr(text, search);", "        char *ptr = (char *)strstr(text, search);"),
]

# RGFW_readClipboard allocates exactly `size` bytes and, when this program owns the clipboard (e.g. text copied inside the app and pasted
# back), copies exactly `size` bytes: the returned string has NO terminator and reads garbage after the text.
PATCHES += [(
    "    char* str = (char*)RGFW_ALLOC((size_t)size);\n    RGFW_ASSERT(str != NULL);\n    str[0] = '\\0';\n\n    size = RGFW_readClipboardPtr(str, (size_t)size);\n",
    "    char* str = (char*)RGFW_ALLOC((size_t)size + 1); /* [amalgam patch] +1 for the terminator */\n    RGFW_ASSERT(str != NULL);\n    str[0] = '\\0';\n\n    size = RGFW_readClipboardPtr(str, (size_t)size);\n    if (size > 0) str[size] = '\\0'; /* [amalgam patch] RGFW copies exactly `size` bytes when it owns the clipboard */\n")]

PROLOGUE = r'''/* raylib_amalgam.c -- generated by tools/amalgamate.py. DO NOT EDIT.
 * raylib {version} (zlib/libpng license, see raylib LICENSE) with the RGFW
 * desktop backend; audio and models modules removed.
 *
 * Link:  Linux   -lGL -lX11 -lXrandr -lXinerama -lXi -lXcursor -lm -lpthread -ldl -lrt
 *        Windows -lgdi32 -lwinmm -lopengl32
 *        macOS   -framework Cocoa -framework OpenGL -framework IOKit -framework CoreVideo
 */
#ifndef RAYLIB_AMALGAM_C
#define RAYLIB_AMALGAM_C

#ifndef PLATFORM_DESKTOP_RGFW
#define PLATFORM_DESKTOP_RGFW
#endif
#ifndef GRAPHICS_API_OPENGL_33
#define GRAPHICS_API_OPENGL_33
#endif
#if defined(__linux__) || defined(__unix__)
  #if !defined(__APPLE__)
    #ifndef RGFW_X11
    #define RGFW_X11
    #endif
    #ifndef RGFW_UNIX
    #define RGFW_UNIX
    #endif
  #endif
#endif
#ifndef SUPPORT_MODULE_RMODELS
#define SUPPORT_MODULE_RMODELS 0
#endif
#ifndef SUPPORT_MODULE_RAUDIO
#define SUPPORT_MODULE_RAUDIO 0
#endif

#include "raylib_amalgam.h"

'''


def scan_comment_state(line, in_comment):
    """Return whether we are inside a /* */ comment after this line."""
    i, n = 0, len(line)
    while i < n:
        if in_comment:
            j = line.find("*/", i)
            if j < 0:
                return True
            in_comment, i = False, j + 2
        else:
            two = line[i:i + 2]
            if two == "//":
                return False
            if two == "/*":
                in_comment, i = True, i + 2
            elif line[i] in "\"'":
                q = line[i]
                i += 1
                while i < n and line[i] != q:
                    i += 2 if line[i] == "\\" else 1
                i += 1
            else:
                i += 1
    return in_comment


class Amalgamator:
    def __init__(self, src):
        self.src = os.path.abspath(src)
        self.done = set()
        # raylib.h is provided by raylib_amalgam.h
        self.done.add(os.path.join(self.src, "raylib.h"))
        self.skipped = []

    def inline(self, path, out):
        path = os.path.normpath(path)
        self.done.add(path)
        rel = os.path.relpath(path, self.src)
        out.append("\n/* ---- begin %s ---- */\n" % rel)
        with open(path, encoding="utf-8", errors="replace") as f:
            in_comment = False
            for line in f:
                was_comment = in_comment
                in_comment = scan_comment_state(line, in_comment)
                m = None if was_comment else INCLUDE_RE.match(line)
                if not m:
                    out.append(line)
                    continue
                inc = m.group(1)
                cand = os.path.normpath(os.path.join(os.path.dirname(path), inc))
                if not os.path.exists(cand):
                    cand = os.path.normpath(os.path.join(self.src, inc))
                if not os.path.exists(cand):
                    out.append(line)  # not ours (system/other) -- keep as is
                    continue
                relinc = os.path.relpath(cand, self.src).replace(os.sep, "/")
                if relinc.startswith(SKIP_PREFIXES):
                    self.skipped.append(relinc)
                    out.append("/* amalgam: skipped #include \"%s\" */\n" % relinc)
                    continue
                if relinc in REPLACEMENTS:
                    if cand not in self.done:
                        self.done.add(cand)
                        out.append(REPLACEMENTS[relinc])
                    continue
                if cand in self.done:
                    out.append("/* amalgam: already inlined \"%s\" */\n" % relinc)
                    continue
                # keep the surrounding #if context; inline in place
                self.inline(cand, out)
        out.append("\n/* ---- end %s ---- */\n" % rel)


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    src, gui, dst = sys.argv[1:]
    os.makedirs(dst, exist_ok=True)

    version = "?"
    with open(os.path.join(src, "raylib.h"), encoding="utf-8") as f:
        text = f.read()
    maj, mnr, pat = (re.search(r"#define RAYLIB_VERSION_%s\s+(\d+)" % k, text).group(1)
                     for k in ("MAJOR", "MINOR", "PATCH"))
    version = "%s.%s.%s" % (maj, mnr, pat)

    with open(os.path.join(dst, "raylib_amalgam.h"), "w", encoding="utf-8") as f:
        f.write("/* raylib_amalgam.h -- raylib %s public API, generated by tools/amalgamate.py */\n" % version)
        f.write(text)

    am = Amalgamator(src)
    out = [PROLOGUE.replace("{version}", version)]
    for mod in MODULES:
        # modules include rlgl.h/raymath.h; the first include wins, so
        # RLGL_IMPLEMENTATION / RAYMATH_IMPLEMENTATION in rcore.c are honoured.
        am.inline(os.path.join(src, mod), out)
    out.append("\n#endif /* RAYLIB_AMALGAM_C */\n")
    body = "".join(out)
    for old, new in PATCHES:
        if body.count(old) != 1:
            sys.exit("patch does not match exactly once (raylib changed?):\n" + old)
        body = body.replace(old, new)
    with open(os.path.join(dst, "raylib_amalgam.c"), "w", encoding="utf-8") as f:
        f.write(body)

    with open(os.path.join(gui, "src", "raygui.h"), encoding="utf-8") as f:
        gtext = f.read()
    assert '#include "raylib.h"' in gtext
    gtext = gtext.replace('#include "raylib.h"', '#include "raylib_amalgam.h"')
    with open(os.path.join(dst, "raygui.h"), "w", encoding="utf-8") as f:
        f.write(gtext)
    n = sum(1 for _ in open(os.path.join(dst, "raylib_amalgam.c"), encoding="utf-8"))
    print("raylib %s: wrote %s (%d lines)" % (version, dst, n))
    print("skipped includes:", sorted(set(am.skipped)))


if __name__ == "__main__":
    main()
