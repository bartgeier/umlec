"""A private, invisible X display (Xvfb) for the tests, so their windows stay off the desktop.

    import virtual_display
    name = virtual_display.start()      # ":99" and DISPLAY now points there, or None = the tests use the real display

UI_DISPLAY=real keeps everything on the real display (to watch the tests).  Without Xvfb installed that happens by itself.

SAFETY: a second X server must never touch the sockets of the real one.  On 2026-11-29 `Xvfb -displayfd` picked display 0 on a
Hyprland desktop and removed Xwayland's socket.  So: only high numbers, given explicitly, only if NOTHING refers to that number,
never the number of the current $DISPLAY, and the real display's socket files are compared before and after.
"""
import atexit
import ctypes
import os
import shutil
import signal
import subprocess
import sys
import time

FIRST, LAST = 99, 129
SCREEN = "1280x960x24"
SOCKET_DIR = "/tmp/.X11-unix"
ENV = ("DISPLAY", "WAYLAND_DISPLAY", "XAUTHORITY")      # changed by start(), restored by stop()
_server = None


def number_of(display):
    """':1.0' -> 1 ; None if there is no number."""
    try:
        return int(display.rsplit(":", 1)[1].split(".")[0])
    except (AttributeError, IndexError, ValueError):
        return None


def traces_of(n, tmp="/tmp", proc_unix="/proc/net/unix"):
    """Everything that says display `n` is (or was) in use: lock file, socket files, listening abstract sockets."""
    found = [p for p in ("%s/.X%d-lock" % (tmp, n), "%s/.X11-unix/X%d" % (tmp, n), "%s/.X11-unix/X%d_" % (tmp, n)) if os.path.lexists(p)]
    try:
        with open(proc_unix) as f:
            for line in f:
                path = line.split()[-1]
                if path.lstrip("@") in ("%s/X%d" % (SOCKET_DIR, n), "%s/X%d_" % (SOCKET_DIR, n)):
                    found.append(path)
    except OSError:
        pass
    return found


def free_numbers(real=None, **where):
    return [n for n in range(FIRST, LAST + 1) if n != real and not traces_of(n, **where)]


def _fingerprint(n):
    """The socket files of display n, to prove afterwards that they were not touched."""
    result = {}
    for suffix in ("", "_"):
        p = "%s/X%d%s" % (SOCKET_DIR, n, suffix)
        try:
            st = os.lstat(p)
            result[p] = (st.st_ino, st.st_mode)
        except OSError:
            result[p] = None
    return result


def _answers(name):
    x = ctypes.CDLL("libX11.so.6")
    x.XOpenDisplay.restype = ctypes.c_void_p
    x.XCloseDisplay.argtypes = [ctypes.c_void_p]
    d = x.XOpenDisplay(name.encode())
    if d:
        x.XCloseDisplay(d)
    return bool(d)


def _die_with_parent():
    ctypes.CDLL(None).prctl(1, signal.SIGTERM)          # PR_SET_PDEATHSIG: no orphaned server if the tests are killed


def stop():
    global _server
    if _server is None:
        return
    proc, real, before, saved = _server
    _server = None
    for key, value in saved.items():
        if value is None:
            os.environ.pop(key, None)
        else:
            os.environ[key] = value
    proc.terminate()
    try:
        proc.wait(10)
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.wait()
    if real is not None and _fingerprint(real) != before:
        print("WARNING: the socket files of the real display :%d changed while the virtual display was running!" % real, file=sys.stderr)


def start():
    """Start the virtual display and point DISPLAY at it. Returns its name, or None if the real display is to be used."""
    global _server
    if _server is not None:
        return os.environ.get("DISPLAY")
    if os.environ.get("UI_DISPLAY") == "real" or not sys.platform.startswith("linux") or not shutil.which("Xvfb"):
        return None
    real = number_of(os.environ.get("DISPLAY"))
    before = _fingerprint(real) if real is not None else None
    for n in free_numbers(real):
        name = ":%d" % n
        proc = subprocess.Popen(["Xvfb", name, "-screen", "0", SCREEN, "-nolisten", "tcp"],
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, preexec_fn=_die_with_parent)
        deadline = time.time() + 10
        while time.time() < deadline and proc.poll() is None:
            if os.path.exists("%s/X%d" % (SOCKET_DIR, n)) and _answers(name):
                _server = (proc, real, before, {k: os.environ.get(k) for k in ENV})
                atexit.register(stop)
                signal.signal(signal.SIGTERM, lambda *_: sys.exit(1))      # so that stop() runs
                os.environ["DISPLAY"] = name
                os.environ.pop("WAYLAND_DISPLAY", None)
                os.environ.pop("XAUTHORITY", None)
                return name
            time.sleep(0.05)
        if proc.poll() is None:
            proc.kill()
            proc.wait()
    print("note: could not start a virtual display, using the real one", file=sys.stderr)
    return None
