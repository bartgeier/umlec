#!/usr/bin/env python3
"""End-to-end tests of the file dialogs, prompts and the File menu.
Drives ./umlec with synthetic events sent to ITS WINDOW ONLY (tools/xsend_script.c). With Xvfb installed the program runs on a
private, invisible display (tools/virtual_display.py): nothing appears on the desktop and typing cannot disturb the tests.
Without Xvfb, or with UI_DISPLAY=real, the windows open on the real display and take the keyboard focus. Run from the project root:
    python3 tools/test_files_ui.py [-j N] [scenario ...]        N scenarios side by side, one virtual display each (also UI_JOBS)
"""
import concurrent.futures, contextlib, io, multiprocessing
import os, re, shutil, subprocess, sys, tempfile, time, traceback

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
UMLEC = os.environ.get("UMLEC_BIN") or os.path.join(ROOT, "umlec")     # the release check tests its own build
SCR = os.environ.get("SCRATCH") or tempfile.mkdtemp(prefix="umlec_ui_")
HELPER = os.path.join(SCR, "xsend_script")
DEFAULT_JOBS = max(1, min(4, (os.cpu_count() or 2)//2))      # scenarios side by side: 12 on 8 cores lost events, 4 leaves room

def doc(*texts):
    els = "".join('<element><id>UMLClass</id><coordinates><x>%d</x><y>0</y><w>100</w><h>50</h></coordinates>'
                  '<panel_attributes>%s</panel_attributes><additional_attributes/></element>' % (i*150, t) for i, t in enumerate(texts))
    return '<?xml version="1.0"?><diagram program="umlet" version="15.1"><zoom_level>10</zoom_level>%s</diagram>' % els

def texts(path):
    if not os.path.exists(path): return None
    return re.findall(r"<panel_attributes>(.*?)</panel_attributes>", open(path, encoding="utf-8").read(), re.S)

def arrows(path):
    """How many arrows the saved diagram has."""
    return open(path, encoding="utf-8").read().count("<id>Relation</id>") if os.path.exists(path) else -1

def points(path):
    """The point lists of the saved arrows, e.g. ["10.0;90.0;10.0;10.0"]."""
    if not os.path.exists(path): return []
    return re.findall(r"<id>Relation</id>.*?<additional_attributes>(.*?)</additional_attributes>", open(path, encoding="utf-8").read(), re.S)

def ends(path):
    """First and last point (diagram coordinates) of the first saved arrow."""
    if not os.path.exists(path): return []
    m = re.search(r"<id>Relation</id>.*?<x>(-?\d+)</x>\s*<y>(-?\d+)</y>.*?<additional_attributes>(.*?)</additional_attributes>", open(path, encoding="utf-8").read(), re.S)
    if not m: return []
    x, y, v = int(m.group(1)), int(m.group(2)), [float(n) for n in m.group(3).split(";")]
    return [(round(x + v[0]), round(y + v[1])), (round(x + v[-2]), round(y + v[-1]))]

def settings(path):
    """The file settings (<help_text>) of a saved diagram, "" if it has none."""
    if not os.path.exists(path): return None
    m = re.search(r"<help_text>(.*?)</help_text>", open(path, encoding="utf-8").read(), re.S)
    return m.group(1) if m else ""

def run(name, files, app_args, script, check, timeout=60, extra_env=None):
    tmp = os.path.join(SCR, name); shutil.rmtree(tmp, ignore_errors=True); os.makedirs(tmp)
    for fn, content in files.items():
        os.makedirs(os.path.dirname(os.path.join(tmp, fn)), exist_ok=True)
        open(os.path.join(tmp, fn), "w").write(content)
    out = os.path.join(tmp, "out.uxf")
    sc = os.path.join(tmp, "script.txt")
    lines = ["cwd " + tmp, "app --trace " + os.path.join(tmp, "trace.log") + " " + app_args.replace("OUT", out).replace("TMP", tmp), "wait 900"] + script
    open(sc, "w").write("\n".join(lines) + "\n")
    t = time.time()
    env = dict(os.environ, UMLEC=UMLEC, UMLEC_NO_UPDATE_CHECK="1"); env.update(extra_env or {})      # no network in the tests, unless a scenario asks for it
    r = subprocess.run([HELPER, sc], capture_output=True, text=True, timeout=timeout, env=env, cwd=ROOT)
    took = time.time() - t
    global ENDED
    ENDED = "self" if "app exited by itself" in r.stderr else "helper" if "app stopped by helper" in r.stderr else "?"
    if r.returncode != 0: ok, why = False, "helper exit code %d" % r.returncode          # crash, hang, window not found
    else: ok, why = check(tmp, out, took)
    print("%-26s %s%s" % (name, "ok" if ok else "FAIL", "" if ok else "  -> " + why + (("  [helper: " + r.stderr.strip() + "]") if r.stderr.strip() else "")))
    if not ok:                                              # what the program did, to explain the failure
        for line in trace(tmp)[-14:]: print("      trace " + line)
    return ok

def view_check(out, pred, msg):
    try: x, y, z = [float(v) for v in open(out + '.view').read().split()]
    except Exception: return False, 'no view file'
    return pred(x, y, z), msg % ((x, y, z),)

ENDED = "?"         # how the last program run ended: "self" (it quit on its own) or "helper" (stopped after the script's last step)
# --frames is only a safety net against a hanging run (3600 frames are about a minute): the helper stops the program when the script is done
FR = "--frames 3600 --exit-save OUT"

def trace(tmp):
    """The program's trace of this scenario (--trace): one 'seconds event key=value ...' line per decision it took."""
    try: return open(os.path.join(tmp, "trace.log"), encoding="utf-8", errors="replace").read().splitlines()
    except OSError: return []

def happened(tmp, event, *parts):
    """How many trace lines have this event name and contain all of `parts`."""
    return sum(1 for l in trace(tmp) if len(l.split()) > 1 and l.split()[1] == event and all(p in l for p in parts))

def proof(tmp, result, *musts, never=()):
    """A scenario in which NOTHING should change passes only if the actions really arrived: every (event, text...) in `musts` is
    in the trace, no event in `never` is, and `result` (the check of what was left behind) holds too."""
    missing = [" ".join(m) for m in musts if not happened(tmp, *m)]
    forbidden = [e for e in never if happened(tmp, e)]
    ok, why = result
    if missing: return False, "never happened: %s" % ", ".join(missing)
    if forbidden: return False, "must not happen: %s" % ", ".join(forbidden)
    return ok, why
SAMPLE4 = 4          # the built-in sample diagram has 4 elements

PROBES = 40
def probe(name, kind, event):
    """Send PROBES inputs 235..305 ms after the last pointer movement (the program dozes off after 250 ms): all must be noticed."""
    return run(name, {}, "--exit-save OUT", ["probe %s 235 305 %d" % (kind, PROBES), "wait 600"],
        lambda tmp, out, t: (happened(tmp, event) == PROBES, "%d of %d noticed" % (happened(tmp, event), PROBES)), timeout=120)
def stuck_keyboard(name):
    """The keyboard focus is on another window (XWayland can do that): Ctrl+wheel must zoom and bring the keyboard back."""
    import re, tempfile
    helper = os.path.join(SCR, "xfocus_test_" + str(os.getpid()))
    subprocess.run(["gcc", "-O2", os.path.join(ROOT, "tools", "xfocus_test.c"), "-o", helper, "-lX11", "-lXtst"], check=True)
    tmp = tempfile.mkdtemp(dir=SCR)
    uxf, trace = os.path.join(tmp, "a.uxf"), os.path.join(tmp, "trace.log")
    open(uxf, "w").write(doc("One"))
    r = subprocess.run([helper, UMLEC, uxf, trace], capture_output=True, text=True, timeout=60)
    os.remove(helper)
    if r.returncode == 2 and "virtual display" in r.stderr:
        print("%-26s ok    (skipped: needs a virtual display)" % name); return True
    t = open(trace).read() if os.path.exists(trace) else ""
    zooms = [float(z) for z in re.findall(r"view .*zoom=([0-9.]+)", t)]
    ok = all(k + "=1" in r.stdout for k in ("focus_back", "left_inactive", "left_popup", "taken_back")) and any(z > 1.05 for z in zooms) and re.search(r"input\.key +code=65 .*ctrl=1", t) is not None
    print("%-26s %s" % (name, "ok" if ok else "FAIL  -> %s zooms=%s %s" % (r.stdout.strip(), zooms, r.stderr.strip())))
    return ok
def no_opengl(name):
    """Without OpenGL 3.3 the program must say so and stop (it used to crash inside raylib). Mesa is told to offer only 3.0."""
    r = subprocess.run([UMLEC, "--frames", "3"], env=dict(os.environ, MESA_GL_VERSION_OVERRIDE="3.0"), capture_output=True, text=True, timeout=60)
    ok = r.returncode == 1 and "OpenGL 3.3" in r.stderr
    print("%-26s %s" % (name, "ok" if ok else "FAIL  -> exit %d, stderr: %s" % (r.returncode, r.stderr.strip()[:200])))
    return ok
def png_info(path):
    """(width, height, pixels per metre or None, alpha-free?) of a PNG file, read from its chunks; None if it is no PNG."""
    import struct
    try: d = open(path, "rb").read()
    except OSError: return None
    if d[:8] != b"\x89PNG\r\n\x1a\n": return None
    w, h, depth, ctype = struct.unpack(">IIBB", d[16:26]); ppm = None; i = 8
    while i + 8 <= len(d):
        n, kind = struct.unpack(">I4s", d[i:i+8])
        if kind == b"pHYs": ppm = struct.unpack(">II", d[i+8:i+16])[0]
        i += 12 + n
    return w, h, ppm, ctype in (0, 2)
def clip_picture():
    """Ctrl+A, Ctrl+C: besides the .uxf text a PNG of the selection (2x, 192 dpi) must be on the clipboard, readable by another program."""
    import math
    name = "copy_puts_picture_on_clipboard"
    png = os.path.join(SCR, name, "clip.png")
    def check(tmp, out, took):
        info = png_info(png)
        if not info: return False, "no PNG got from the clipboard"
        w, h, ppm, opaque = info
        dpi = ppm * 0.0254 if ppm else 0
        return (w > 40 and h > 20 and abs(dpi - 192) < 1 and opaque), "size %dx%d, dpi %.1f, opaque %s" % (w, h, dpi, opaque)
    os.makedirs(os.path.join(SCR, name), exist_ok=True)
    if os.path.exists(png): os.remove(png)
    return run(name, {"a.uxf": doc("One", "Two")}, "TMP/a.uxf " + FR, ["key a ctrl", "key c ctrl", "wait 600", "clip " + png, "wait 200"], check)
def keyword_copy():
    """Help > Keywords for elements: clicking the line "--" copies it to the clipboard and closes the table."""
    name = "help_keyword_copies"
    txt = os.path.join(SCR, name, "clip.txt")
    def check(tmp, out, took):
        got = open(txt, encoding="utf-8").read() if os.path.exists(txt) else None
        ok = got == "--" and happened(tmp, "help.open", "table=keywords") and happened(tmp, "help.copy", "text=") and happened(tmp, "help.close")
        return ok, "clipboard text %r, trace: %s" % (got, [l for l in trace(tmp) if "help" in l][-4:])
    os.makedirs(os.path.join(SCR, name), exist_ok=True)
    if os.path.exists(txt): os.remove(txt)
    return run(name, {}, FR, ["click 311 22", "wait 400", "click 400 97", "wait 600", "click 490 170", "wait 400", "cliptext " + txt, "wait 200"], check)
def cmdline_copy():
    """Help > Command line: clicking the line "umlec file.uxf" copies it to the clipboard and closes the table."""
    name = "help_commandline_copies"
    txt = os.path.join(SCR, name, "clip.txt")
    def check(tmp, out, took):
        got = open(txt, encoding="utf-8").read() if os.path.exists(txt) else None
        ok = got == "umlec file.uxf" and happened(tmp, "help.open", "table=commandline") and happened(tmp, "help.copy", "text=") and happened(tmp, "help.close")
        return ok, "clipboard text %r, trace: %s" % (got, [l for l in trace(tmp) if "help" in l][-4:])
    os.makedirs(os.path.join(SCR, name), exist_ok=True)
    if os.path.exists(txt): os.remove(txt)
    return run(name, {}, FR, ["click 311 22", "wait 400", "click 400 123", "wait 600", "click 400 170", "wait 400", "cliptext " + txt, "wait 200"], check)
OFFGRID = """<?xml version="1.0" encoding="UTF-8" standalone="no"?>
<diagram program="umlet" version="15.1">
  <zoom_level>10</zoom_level>
  <element><id>UMLClass</id><coordinates><x>103</x><y>100</y><w>100</w><h>60</h></coordinates><panel_attributes>A</panel_attributes><additional_attributes/></element>
</diagram>
"""
def class_x(path):
    m = re.search(r"<x>(\d+)</x>", open(path, encoding="utf-8").read()) if os.path.exists(path) else None
    return int(m.group(1)) if m else None
def check_fix(name, undo):
    """The Check button lists what is wrong, Fix all repairs it as ONE undo step: the box at x=103 goes to 100; with `undo` Ctrl+Z puts it back to 103."""
    def check(tmp, out, took):
        x = class_x(out)
        ok = x == (103 if undo else 100) and happened(tmp, "check.open", "issues=1") and happened(tmp, "check.fix", "changes=1 left=0")
        return ok, "x=%s, trace: %s" % (x, [l for l in trace(tmp) if "check" in l][-4:])
    steps = ["click 377 22", "wait 500", "click 923 733", "wait 400", "click 1034 733", "wait 400"] + (["key z ctrl", "wait 500"] if undo else [])
    return run(name, {"a.uxf": OFFGRID}, "TMP/a.uxf " + FR, steps, check)
def check_select():
    """A click on a line of the check list selects that element and closes the list (nothing is changed)."""
    def check(tmp, out, took):
        x = class_x(out)
        ok = x == 103 and happened(tmp, "check.select", "element=1") and happened(tmp, "help.close") and not happened(tmp, "check.fix", "changes=")
        return ok, "x=%s, trace: %s" % (x, [l for l in trace(tmp) if "check" in l or "help" in l][-4:])
    return run("check_line_selects_element", {"a.uxf": OFFGRID}, "TMP/a.uxf " + FR, ["click 377 22", "wait 500", "click 400 127", "wait 400"], check)
def save_twice():
    """Ctrl+S on a diagram that has a file saves it and KEEPS the file name: the second Ctrl+S saves again, it does not open Save As (the name was lost once)."""
    def check(tmp, out, took):
        n = happened(tmp, "file.save", "a.uxf")
        return n == 2 and not happened(tmp, "dialog.open", "mode=save"), "saves %d, Save As opened %d times" % (n, happened(tmp, "dialog.open", "mode=save"))
    return run("save_keeps_the_file_name", {"a.uxf": doc("One")}, "TMP/a.uxf " + FR + " --modify", ["key s ctrl", "wait 500", "key s ctrl", "wait 500"], check)
def fake_github(code, body, later=None):
    """A tiny local web server that answers every request like GitHub's releases API would (the program is pointed at it with UMLEC_UPDATE_URL).
    `later`: the body from the second request on (a release that appears while the program runs)."""
    import http.server, threading
    asked = [0]; seen = []
    class H(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            asked[0] += 1; seen.append(self.path)
            b = later if (later and asked[0] > 1) else body
            self.send_response(code); self.send_header("Content-Type", "application/json"); self.send_header("Content-Length", str(len(b))); self.end_headers()
            self.wfile.write(b.encode())
        def log_message(self, *a): pass
    srv = http.server.HTTPServer(("127.0.0.1", 0), H)
    srv.seen = seen                                          # the addresses that were asked for
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    return srv
CUR = "v" + re.search(r'#define UMLEC_VERSION "([^"]+)"', open(os.path.join(ROOT, "src", "util.h")).read()).group(1)      # the version this program has
def update_scenario(name, state, code=200, tag=CUR, online=True, click=False, opens=False, auto=False, later_tag=None, page=None):
    """The update button: the check ends in `state`; `click`: no --check-updates, the check starts with a click on the button;
    `auto`: neither the flag nor a click, the program looks by itself at its start;
    `page`: text the wizard must show (the program traces every page); `later_tag`: the server names this tag from its second answer on; `opens`: the button is clicked and then \"Open download page\" in the wizard
    (the browser command is replaced by a script)."""
    import socket
    body = '{"url":"x","tag_name":"%s","name":"%s"}' % (tag, tag) if code == 200 else '{"message":"Not Found"}'
    srv = fake_github(code, body, '{"url":"x","tag_name":"%s"}' % later_tag if later_tag else None) if online else None
    if online: port = srv.server_address[1]
    else:
        s = socket.socket(); s.bind(("127.0.0.1", 0)); port = s.getsockname()[1]; s.close()         # a port nobody listens on
    d = os.path.join(SCR, name + "_aux"); os.makedirs(d, exist_ok=True)       # not the scenario folder: run() empties that one
    opened = os.path.join(d, "opened.txt"); opener = os.path.join(d, "open.sh")
    if os.path.exists(opened): os.remove(opened)
    open(opener, "w").write('#!/bin/sh\necho "$1" > "%s"\n' % opened); os.chmod(opener, 0o755)
    env = {"UMLEC_UPDATE_URL": "http://127.0.0.1:%d/" % port, "UMLEC_OPEN_CMD": opener}
    if auto: env["UMLEC_NO_UPDATE_CHECK"] = ""
    script = ["wait 1500"] if not click else ["click 1222 22", "wait 1500"]
    if opens: script = ["wait 1500", "click 1222 22", "wait 1500", "click 680 484", "wait 800"]       # the button, then "Open download page" in the wizard
    def check(tmp, out, took):
        ok = happened(tmp, "update.state", "state=" + state) and (not click or (happened(tmp, "update.start", "user=1") and happened(tmp, "update.wizard", "open"))) and (not auto or happened(tmp, "update.start", "user=0"))
        if page: ok = ok and happened(tmp, "update.page", page)
        if later_tag: ok = ok and happened(tmp, "update.state", "state=current") and happened(tmp, "update.wizard", "open") and len(srv.seen) >= 2 and len(set(srv.seen)) == len(srv.seen) and all("t=" in p for p in srv.seen)      # every check has an address of its own (GitHub caches 60 s)
        if opens: ok = ok and happened(tmp, "update.open") and os.path.exists(opened) and open(opened).read().strip() == "https://github.com/bartgeier/umlec/releases/latest"
        elif state != "unknown": ok = ok and not happened(tmp, "update.open")
        return ok, "trace: %s" % [l for l in trace(tmp) if "update" in l or "status" in l][-4:]
    try: return run(name, {}, ("" if click or auto else "--check-updates ") + FR, script, check, extra_env=env)
    finally:
        if srv: srv.shutdown()
def fake_release(files, tag="v9.9.9", slow=False):
    """A local web server that serves a release like GitHub does: the JSON (with the addresses of `files` = {name: bytes}) and the files.
    `slow`: the binary arrives in small pieces over many seconds (to cancel it)."""
    import http.server, threading, time
    class H(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            port = self.server.server_address[1]
            name = self.path.strip("/")
            if name in files:
                data = files[name]
                self.send_response(200); self.send_header("Content-Length", str(len(data))); self.end_headers()
                try:
                    if slow and name != "SHA256SUMS":
                        for i in range(0, len(data), 8192): self.wfile.write(data[i:i + 8192]); self.wfile.flush(); time.sleep(0.05)
                    else: self.wfile.write(data)
                except OSError: pass
                return
            assets = ",".join('{"id":%d,"name":"%s","size":%d,"browser_download_url":"http://127.0.0.1:%d/%s"}' % (i + 1, n, len(d), port, n) for i, (n, d) in enumerate(files.items()))
            body = ('{"tag_name":"%s","assets":[%s]}' % (tag, assets)).encode()
            self.send_response(200); self.send_header("Content-Length", str(len(body))); self.end_headers(); self.wfile.write(body)
        def log_message(self, *a): pass
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), H)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    return srv
def install_scenario(name, case):
    """The wizard downloads a new program from a local server and installs it over a dummy program (UMLEC_INSTALL_TARGET: never a real one).
    case: "ok" (download, check, install, restart), "aside" (the same the Windows way: the old program is renamed aside, the new one is started as a
    new process), "blocked" (the Windows way, but the step "move the program aside" fails: the wizard names the step and the system's reason), "bad_sum" (damaged download), "cancel" (Cancel during the download), "read_only" (folder not writable)."""
    import hashlib, stat
    d = os.path.join(SCR, name + "_aux"); shutil.rmtree(d, ignore_errors=True); os.makedirs(d)
    mark = os.path.join(d, "restarted.txt")
    prog = ("#!/bin/sh\necho restarted > %s\n" % mark).encode() + (b"# padding\n" * (60000 if case == "cancel" else 1))
    good = hashlib.sha256(prog).hexdigest()
    sums = ("%s  umlec-linux-x86_64\n" % (("0" * 64) if case == "bad_sum" else good)).encode()
    srv = fake_release({"umlec-linux-x86_64": prog, "SHA256SUMS": sums}, slow=(case == "cancel"))
    folder = os.path.join(d, "bin"); os.makedirs(folder)
    target = os.path.join(folder, "umlec-target"); open(target, "w").write("OLD PROGRAM\n"); os.chmod(target, 0o755)
    if case == "read_only": os.chmod(folder, 0o555)
    aside_env = {"UMLEC_INSTALL_ASIDE": "1", "UMLEC_RESTART_SPAWN": "1"} if case in ("aside", "blocked") else {}
    if case == "blocked":                                   # a non-empty folder where <program>.old should go: it can be neither removed nor replaced
        os.makedirs(os.path.join(target + ".old", "x"))
    opener = os.path.join(d, "open.sh"); opened = os.path.join(d, "opened.txt")
    open(opener, "w").write('#!/bin/sh\necho "$1" > "%s"\n' % opened); os.chmod(opener, 0o755)
    env = {"UMLEC_UPDATE_URL": "http://127.0.0.1:%d/" % srv.server_address[1], "UMLEC_INSTALL_TARGET": target, "UMLEC_OPEN_CMD": opener, "UMLEC_NO_UPDATE_CHECK": ""}
    env.update(aside_env)
    BTN = "click 730 484"                                   # the main button of the wizard (right-aligned next to the second button)
    ok_script = ["wait 800", "click 1222 22", "wait 1500", BTN, "wait 2000", BTN, "wait 800", BTN, "wait 1500"]
    script = {"ok": ok_script, "aside": ok_script, "blocked": ok_script[:7],
              "bad_sum": ["wait 800", "click 1222 22", "wait 1500", BTN, "wait 2500"],
              "cancel": ["wait 800", "click 1222 22", "wait 1500", BTN, "wait 1000", "click 838 484", "wait 600"],
              "read_only": ["wait 800", "click 1222 22", "wait 1500", BTN, "wait 800"]}[case]
    def check(tmp, out, took):
        now = open(target).read() if os.path.exists(target) else None
        left = [f for f in os.listdir(folder) if f != "umlec-target" and not (case in ("aside", "blocked") and f == "umlec-target.old")]
        if case == "aside":
            oldp = target + ".old"
            ok = (open(target, "rb").read() == prog and os.path.exists(mark) and not left and os.path.exists(oldp) and open(oldp).read() == "OLD PROGRAM\n"
                  and happened(tmp, "update.install", "aside=1") and happened(tmp, "update.restart", "spawn"))
        elif case == "blocked":
            ok = (now == "OLD PROGRAM\n" and not left and not os.path.exists(mark) and happened(tmp, "update.download", "could not move the running program aside:")
                  and not happened(tmp, "update.install", "ok"))
        elif case == "ok":
            ok = (open(target, "rb").read() == prog and os.stat(target).st_mode & stat.S_IXUSR and os.path.exists(mark) and not left
                  and happened(tmp, "update.download", "ready") and happened(tmp, "update.install", "ok") and happened(tmp, "update.restart", "exec"))
        elif case == "bad_sum":
            ok = now == "OLD PROGRAM\n" and not left and happened(tmp, "update.download", "failed") and not happened(tmp, "update.install")
        elif case == "cancel":
            ok = now == "OLD PROGRAM\n" and not left and happened(tmp, "update.download", "cancelled") and not happened(tmp, "update.download", "ready")
        else:
            ok = now == "OLD PROGRAM\n" and not left and not happened(tmp, "update.download", "start") and os.path.exists(opened)
        return ok, "target %r, files left %s, trace: %s" % ((now or "")[:20], left, [l for l in trace(tmp) if "update" in l][-6:])
    try: return run(name, {}, FR, script, check, extra_env=env, timeout=90)
    finally:
        srv.shutdown()
        if case == "read_only": os.chmod(folder, 0o755)
def update_old_file_removed():
    """The program that the last update renamed aside (<program>.old) is deleted at the next start of the new program (Windows: it cannot be
    deleted while it runs)."""
    d = os.path.join(SCR, "update_old_file_removed_aux"); shutil.rmtree(d, ignore_errors=True); os.makedirs(d)
    target = os.path.join(d, "umlec-target"); open(target, "w").write("NEW\n"); open(target + ".old", "w").write("OLD\n")
    env = {"UMLEC_INSTALL_TARGET": target, "UMLEC_INSTALL_ASIDE": "1"}
    return run("update_old_file_removed", {}, FR, ["wait 800"], lambda tmp, out, took: (not os.path.exists(target + ".old") and os.path.exists(target) and happened(tmp, "update.cleanup", "removed="), "files %s, trace: %s" % (os.listdir(d), [l for l in trace(tmp) if "update" in l])), extra_env=env)
def update_without_curl():
    """No curl on the system: the wizard says so in plain words (the program is looked for in PATH)."""
    d = os.path.join(SCR, "update_without_curl_aux"); shutil.rmtree(d, ignore_errors=True); os.makedirs(d)
    return run("update_without_curl", {}, "--check-updates " + FR, ["wait 1200"], lambda tmp, out, took: (happened(tmp, "update.state", "state=offline") and happened(tmp, "update.state", "curl is not installed"), "trace: %s" % [l for l in trace(tmp) if "update" in l]), extra_env={"PATH": d})
def update_wizard_closes():
    """The wizard of a current program: Escape closes it, and the toolbar works again afterwards (the Help menu opens the keyword table)."""
    srv = fake_github(200, '{"tag_name":"%s"}' % CUR)
    env = {"UMLEC_UPDATE_URL": "http://127.0.0.1:%d/" % srv.server_address[1]}
    def check(tmp, out, took): return (happened(tmp, "update.wizard", "open") and happened(tmp, "update.wizard", "close") and happened(tmp, "help.open"), "trace: %s" % [l for l in trace(tmp) if "update" in l or "help" in l])
    try: return run("update_wizard_closes", {}, FR, ["click 1222 22", "wait 1200", "key Escape", "wait 300", "click 311 22", "wait 400", "click 400 97", "wait 600"], check, extra_env=env)
    finally: srv.shutdown()
def update_off_switch():
    """--no-update-check: nothing is asked, the button stays gray, even though a server is waiting."""
    srv = fake_github(200, '{"tag_name":"v9.9.9"}')
    env = {"UMLEC_UPDATE_URL": "http://127.0.0.1:%d/" % srv.server_address[1], "UMLEC_NO_UPDATE_CHECK": ""}
    try: return run("update_off_switch", {}, "--no-update-check " + FR, ["wait 1200"], lambda tmp, out, took: (not happened(tmp, "update.start"), "trace: %s" % [l for l in trace(tmp) if "update" in l]), extra_env=env)
    finally: srv.shutdown()
scenarios = {
 "update_current": lambda: update_scenario("update_current", "current"),
 "update_newer_opens_page": lambda: update_scenario("update_newer_opens_page", "available", tag="v9.9.9", opens=True, page="Latest release: v9.9.9 | A newer version is available."),
 "update_no_release": lambda: update_scenario("update_no_release", "no_release", code=404),
 "update_not_connected": lambda: update_scenario("update_not_connected", "offline", online=False),
 "update_click_starts_check": lambda: update_scenario("update_click_starts_check", "current", click=True, page="Latest release: %s | You are up to date." % CUR),
 "update_click_asks_again": lambda: update_scenario("update_click_asks_again", "available", tag=CUR, later_tag="v9.9.9", auto=True, click=True),
 "update_older_release_offered": lambda: update_scenario("update_older_release_offered", "available", tag="v0.0.1", click=True, page="Latest release: v0.0.1 | It is older than the version you are running."),
 "update_installs_and_restarts": lambda: install_scenario("update_installs_and_restarts", "ok"),
 "update_installs_the_windows_way": lambda: install_scenario("update_installs_the_windows_way", "aside"),
 "update_install_failure_named": lambda: install_scenario("update_install_failure_named", "blocked"),
 "update_old_file_removed": lambda: update_old_file_removed(),
 "update_curl_missing": lambda: update_without_curl(),
 "update_damaged_download": lambda: install_scenario("update_damaged_download", "bad_sum"),
 "update_cancel_download": lambda: install_scenario("update_cancel_download", "cancel"),
 "update_folder_not_writable": lambda: install_scenario("update_folder_not_writable", "read_only"),
 "update_wizard_closes": lambda: update_wizard_closes(),
 "update_checks_at_start": lambda: update_scenario("update_checks_at_start", "available", tag="v9.9.9", auto=True),
 "update_off_switch": lambda: update_off_switch(),
 "help_keyword_copies": keyword_copy,
 "help_commandline_copies": cmdline_copy,
 "save_keeps_the_file_name": save_twice,
 "check_line_selects_element": check_select,
 "check_button_fix_all": lambda: check_fix("check_button_fix_all", False),
 "check_fix_is_one_undo_step": lambda: check_fix("check_fix_is_one_undo_step", True),
 "copy_puts_picture_on_clipboard": clip_picture,
 "no_opengl_says_so": lambda: no_opengl("no_opengl_says_so"),
 "keyboard_at_other_window": lambda: stuck_keyboard("keyboard_at_other_window"),
 "save_as_typed_name": lambda: run("save_as_typed_name", {}, FR, ["key s ctrl", "wait 600", "type mytest", "wait 200", "key Return", "wait 900"],
     lambda tmp, out, t: (len(texts(os.path.join(tmp, "mytest.uxf")) or []) == SAMPLE4 and len(texts(out) or []) == SAMPLE4, "mytest.uxf missing or wrong: %s" % texts(os.path.join(tmp, "mytest.uxf")))),
 "open_double_click": lambda: run("open_double_click", {"one.uxf": doc("One"), "two.uxf": doc("Two", "Two2")}, FR, ["key o ctrl", "wait 600", "dbl row 2", "wait 900"],
     lambda tmp, out, t: (texts(out) == ["Two", "Two2"], "exit-save has %s" % texts(out))),
 "open_typed_name": lambda: run("open_typed_name", {"one.uxf": doc("One"), "two.uxf": doc("Two", "Two2")}, FR, ["key o ctrl", "wait 600", "dlg name", "type one", "key Return", "wait 900"],
     lambda tmp, out, t: (texts(out) == ["One"], "exit-save has %s" % texts(out))),
 "new_opens_tab_keeps_doc": lambda: run("new_opens_tab_keeps_doc", {}, FR + " --modify", ["key n ctrl", "wait 500", "key Prior ctrl", "wait 500"],
     lambda tmp, out, t: (len(texts(out) or []) == SAMPLE4, "exit-save (first tab after Ctrl+PageUp) has %s" % texts(out))),
 "new_tab_is_empty_no_prompt": lambda: run("new_tab_is_empty_no_prompt", {}, FR + " --modify", ["key n ctrl", "wait 700"],
     lambda tmp, out, t: (texts(out) == [], "exit-save has %s" % texts(out))),
 "close_tab_unmodified_no_prompt": lambda: run("close_tab_unmodified_no_prompt", {}, FR + " --modify", ["key n ctrl", "wait 500", "key w ctrl", "wait 700"],
     lambda tmp, out, t: (len(texts(out) or []) == SAMPLE4, "exit-save has %s" % texts(out))),
 "close_tab_modified_discard": lambda: run("close_tab_modified_discard", {}, FR + " --modify", ["key w ctrl", "wait 600", "msg second", "wait 700"],
     lambda tmp, out, t: (texts(out) == [], "exit-save has %s" % texts(out))),
 "close_tab_modified_cancel": lambda: run("close_tab_modified_cancel", {}, FR + " --modify", ["key w ctrl", "wait 600", "msg cancel", "wait 600"],
     lambda tmp, out, t: proof(tmp, (len(texts(out) or []) == SAMPLE4, "exit-save has %s" % texts(out)), ('prompt.open', 'kind=unsaved'), ('prompt.choose', 'button=cancel'), never=('tab.close',))),
 "open_in_new_tab": lambda: run("open_in_new_tab", {"one.uxf": doc("One"), "two.uxf": doc("Two", "Two2")}, "TMP/one.uxf " + FR + " --modify",
     ["key o ctrl", "wait 600", "dbl row 2", "wait 900"],                                   # no question: the modified diagram keeps its tab
     lambda tmp, out, t: (texts(out) == ["Two", "Two2"] and texts(os.path.join(tmp, "one.uxf")) == ["One"], "out=%s one=%s" % (texts(out), texts(os.path.join(tmp, "one.uxf"))))),
 "tab_click_switches": lambda: run("tab_click_switches", {"one.uxf": doc("One"), "two.uxf": doc("Two", "Two2")}, "TMP/one.uxf TMP/two.uxf " + FR,
     ["click 150 58", "wait 700"],                                                          # second tab
     lambda tmp, out, t: (texts(out) == ["Two", "Two2"], "exit-save has %s" % texts(out))),
 "tab_close_button": lambda: run("tab_close_button", {"one.uxf": doc("One"), "two.uxf": doc("Two", "Two2")}, "TMP/one.uxf TMP/two.uxf " + FR,
     ["click 85 58", "wait 700"],                                                           # x of the first tab: it closes, the second remains
     lambda tmp, out, t: (texts(out) == ["Two", "Two2"], "exit-save has %s" % texts(out))),
 "tab_plus_button": lambda: run("tab_plus_button", {"one.uxf": doc("One")}, "TMP/one.uxf " + FR,
     ["click 117 58", "wait 700"],                                                          # the + after the only tab: a new empty one
     lambda tmp, out, t: (texts(out) == [], "exit-save has %s" % texts(out))),
 "quit_asks_for_each_modified_tab": lambda: run("quit_asks_for_each_modified_tab", {}, "--frames 3600 --modify", ["key n ctrl", "wait 500", "close", "wait 700", "msg second", "wait 900"],
     lambda tmp, out, t: (ENDED == "self", "ended: %s (the unmodified new tab must not block quitting)" % ENDED)),
 "overwrite_cancel_then_replace": lambda: run("overwrite_cancel_then_replace", {"exists.uxf": doc("old")}, FR,
     ["key s ctrl", "wait 600", "dlg name", "type exists", "key Return", "wait 600", "msg cancel two", "wait 500",
      "key Return", "wait 600", "msg first two", "wait 900"],
     lambda tmp, out, t: (len(texts(os.path.join(tmp, "exists.uxf")) or []) == SAMPLE4, "exists.uxf has %s" % texts(os.path.join(tmp, "exists.uxf")))),
 "overwrite_cancel_keeps_file": lambda: run("overwrite_cancel_keeps_file", {"exists.uxf": doc("old")}, FR,
     ["key s ctrl", "wait 600", "dlg name", "type exists", "key Return", "wait 600", "msg cancel two", "wait 600"],
     lambda tmp, out, t: proof(tmp, (texts(os.path.join(tmp, "exists.uxf")) == ["old"], "exists.uxf has %s" % texts(os.path.join(tmp, "exists.uxf"))), ('prompt.open', 'kind=overwrite'), ('prompt.choose', 'kind=overwrite', 'button=cancel'), never=('file.save',))),
 "close_unsaved_save_quits": lambda: run("close_unsaved_save_quits", {}, "--frames 3600 --modify", ["close", "wait 700", "msg first", "wait 700", "key Return", "wait 900"],
     lambda tmp, out, t: (len(texts(os.path.join(tmp, "diagram.uxf")) or []) == SAMPLE4 and ENDED == "self", "diagram.uxf=%s, ended: %s" % (texts(os.path.join(tmp, "diagram.uxf")), ENDED))),
 "close_unsaved_discard_quits": lambda: run("close_unsaved_discard_quits", {}, "--frames 3600 --modify", ["close", "wait 700", "msg second", "wait 700"],
     lambda tmp, out, t: (ENDED == "self" and not os.path.exists(os.path.join(tmp, "diagram.uxf")), "ended: %s, diagram.uxf exists=%s" % (ENDED, os.path.exists(os.path.join(tmp, "diagram.uxf"))))),
 "close_unsaved_cancel_stays": lambda: run("close_unsaved_cancel_stays", {}, "--frames 3600 --modify --exit-save OUT", ["close", "wait 700", "msg cancel", "wait 500"],
     lambda tmp, out, t: proof(tmp, (len(texts(out) or []) == SAMPLE4 and ENDED == "helper", "ended: %s (should still be running after Cancel), out=%s" % (ENDED, texts(out))), ('prompt.open', 'kind=unsaved'), ('prompt.choose', 'button=cancel'))),
 "menu_new": lambda: run("menu_new", {}, FR, ["menu 0", "wait 800"],
     lambda tmp, out, t: (texts(out) == [], "exit-save has %s" % texts(out))),
 "dialog_folder_navigation": lambda: run("dialog_folder_navigation", {"top.uxf": doc("Top"), "sub/inner.uxf": doc("Inner")}, FR,
     ["key o ctrl", "wait 600", "dbl row 1", "wait 500", "dbl row 1", "wait 900"],            # rows: "..", "sub/", "top.uxf" -> enter sub, open inner.uxf
     lambda tmp, out, t: (texts(out) == ["Inner"], "exit-save has %s" % texts(out))),
 "scrollbar_drag_vertical": lambda: run("scrollbar_drag_vertical", {}, os.path.join(ROOT, "tests", "pictures", "diagrams.uxf") + " --view -108 -180 1 " + FR,   # the thumb starts at the top of the track
     ["drag W-327 84 W-327 184", "wait 600"],
     lambda tmp, out, t: view_check(out, lambda x, y, z: 300 < y - (-180) < 6000 and abs(x - (-108)) < 1, "view after drag: %s")),
 "scrollbar_drag_horizontal": lambda: run("scrollbar_drag_horizontal", {}, os.path.join(ROOT, "tests", "pictures", "diagrams.uxf") + " --view -108 -180 1 " + FR,
     ["drag 12 H-7 112 H-7", "wait 600"],
     lambda tmp, out, t: view_check(out, lambda x, y, z: 200 < x - (-108) < 3500 and abs(y - (-180)) < 1, "view after drag: %s")),
 "wheel_scrolls_vertically": lambda: run("wheel_scrolls_vertically", {}, os.path.join(ROOT, "tests", "pictures", "diagrams.uxf") + " --view 0 0 1 " + FR, ["wheel down", "wait 500"],
     lambda tmp, out, t: view_check(out, lambda x, y, z: x == 0 and y > 20 and z == 1, "view after wheel down: %s")),
 "wheel_shift_scrolls_sideways": lambda: run("wheel_shift_scrolls_sideways", {}, os.path.join(ROOT, "tests", "pictures", "diagrams.uxf") + " --view 0 0 1 " + FR, ["wheel down shift", "wait 500"],
     lambda tmp, out, t: view_check(out, lambda x, y, z: x > 20 and y == 0 and z == 1, "view after shift+wheel down: %s")),
 "wheel_ctrl_zooms": lambda: run("wheel_ctrl_zooms", {}, os.path.join(ROOT, "tests", "pictures", "diagrams.uxf") + " --view 0 0 1 " + FR, ["wheel up ctrl", "wait 500"],
     lambda tmp, out, t: view_check(out, lambda x, y, z: z > 1.05, "view after ctrl+wheel up: %s")),
 "drag_empty_sheet_pans": lambda: run("drag_empty_sheet_pans", {}, FR, ["drag 400 400 300 300", "wait 500"],
     lambda tmp, out, t: view_check(out, lambda x, y, z: 80 < x < 120 and 8 < y < 48 and z == 1, "view after dragging the empty sheet 100 px up-left: %s")),
 "ctrl_drag_empty_sheet_does_not_pan": lambda: run("ctrl_drag_empty_sheet_does_not_pan", {}, FR, ["drag 400 400 300 300 ctrl", "wait 500"],
     lambda tmp, out, t: proof(tmp, view_check(out, lambda x, y, z: x == 0 and y == -72, "view after Ctrl+drag (a selection rectangle): %s"), ('drag.start', 'kind=rubber'), never=('view',))),
 "rightclick_layer_plus": lambda: run("rightclick_layer_plus", {}, FR, ["rclick 140 174", "wait 500", "click 235 223", "wait 600"],     # Shape; menu row "Layer +1"
     lambda tmp, out, t: (sum("layer=1" in x for x in texts(out)) == 1 and sum("layer=" in x for x in texts(out)) == 1 and any(x.startswith("Shape") and "layer=1" in x for x in texts(out)), "exit-save texts %s" % texts(out))),
 "rightclick_layer_minus_twice": lambda: run("rightclick_layer_minus_twice", {}, FR, ["rclick 140 174", "wait 400", "click 235 253", "wait 400", "rclick 140 174", "wait 400", "click 235 253", "wait 600"],
     lambda tmp, out, t: (any(x.startswith("Shape") and "layer=-2" in x for x in texts(out)), "exit-save texts %s" % texts(out))),
 "rightclick_escape_changes_nothing": lambda: run("rightclick_escape_changes_nothing", {}, FR, ["rclick 140 174", "wait 500", "key Escape", "wait 500"],
     lambda tmp, out, t: proof(tmp, (not any("layer=" in x for x in texts(out)), "exit-save texts %s" % texts(out)), ('menu.open', 'kind=layer'), ('menu.close', 'kind=layer'), never=('layer.change', 'menu.choose'))),
 "rightclick_empty_sheet_no_menu": lambda: run("rightclick_empty_sheet_no_menu", {}, FR, ["rclick 400 400", "wait 400", "click 495 449", "wait 500"],     # where a menu row would be
     lambda tmp, out, t: proof(tmp, (not any("layer=" in x for x in texts(out)), "exit-save texts %s" % texts(out)), ('input.press', 'button=right'), ('input.press', 'button=left'), never=('menu.open', 'layer.change'))),
 "rightdrag_pans_no_menu": lambda: run("rightdrag_pans_no_menu", {}, FR, ["rdrag 400 400 300 300", "wait 500"],
     lambda tmp, out, t: proof(tmp, view_check(out, lambda x, y, z: 80 < x < 120 and 8 < y < 48, "view after right-drag: %s"), ('input.press', 'button=right'), ('drag.start', 'kind=pan'), never=('menu.open',))),
 "rightclick_other_element_moves_menu": lambda: run("rightclick_other_element_moves_menu", {}, FR,
     ["rclick 140 174", "wait 400", "rclick 140 362", "wait 500", "click 235 411", "wait 600"],           # Shape's menu is open; one right click on Circle; its "Layer +1" row
     lambda tmp, out, t: (any(x.startswith("Circle") and "layer=1" in x for x in texts(out)) and not any(x.startswith("Shape") and "layer=" in x for x in texts(out)), "exit-save texts %s" % texts(out))),
 "space_drag_pans_over_graphic": lambda: run("space_drag_pans_over_graphic", {}, FR, ["drag 140 174 240 274 space", "wait 500"],           # starts ON the Shape class
     lambda tmp, out, t: proof(tmp, (view_check(out, lambda x, y, z: abs(x + 100) < 2 and abs(y + 172) < 2, "view %s")[0] and "<x>60</x>" in open(out).read() and "<y>80</y>" in open(out).read(),
                          "the sheet should have moved by 100,100 and the Shape stayed at 60,80; view file: %s" % open(out + ".view").read()), ('drag.start', 'kind=pan'))),
 "drag_without_space_moves_graphic": lambda: run("drag_without_space_moves_graphic", {}, FR, ["drag 140 174 240 274", "wait 500"],
     lambda tmp, out, t: proof(tmp, ("<x>160</x>" in open(out).read() and "<y>180</y>" in open(out).read(), "Shape should have moved by 100,100"), ('drag.start', 'kind=move'))),
 "editor_shift_arrows_replace": lambda: run("editor_shift_arrows_replace", {}, FR,
     ["click 140 174", "wait 500", "click W-200 ed1", "wait 500", "key Home", "wait 200", "key Right shift", "key Right shift", "key Right shift", "type x", "wait 500"],
     lambda tmp, out, t: (any(x.startswith("xpe\n--") for x in texts(out)), "exit-save texts %s" % texts(out))),                  # "Sha" selected and replaced
 "editor_double_click_selects_word": lambda: run("editor_double_click_selects_word", {}, FR,
     ["click 140 174", "wait 400", "click W-300 ed1", "wait 700", "dblclick W-300 ed1", "wait 400", "type q", "wait 500"],
     lambda tmp, out, t: (any(x.startswith("q\n--\n-name") for x in texts(out)), "exit-save texts %s" % texts(out))),
 "editor_select_all_delete": lambda: run("editor_select_all_delete", {}, FR,
     ["click 140 174", "wait 400", "click W-300 ed1", "wait 300", "key a ctrl", "key Delete", "wait 500"],
     lambda tmp, out, t: ("" in texts(out) and not any(x.startswith("Shape") for x in texts(out)) and len(texts(out)) == 4, "exit-save texts %s" % texts(out))),
 "editor_drag_selects_prefix": lambda: run("editor_drag_selects_prefix", {}, FR,
     ["click 140 174", "wait 400", "click W-200 ed1", "wait 700", "drag W-306 ed1 W-271 ed1", "wait 300", "type z", "wait 500"],
     lambda tmp, out, t: (any(x.startswith("z") and "hape".endswith(x.split("\n")[0][1:]) and "\n--\n-name" in x for x in texts(out)), "exit-save texts %s" % texts(out))),
 "editor_cut_and_paste_text": lambda: run("editor_cut_and_paste_text", {}, FR,
     ["click 140 174", "wait 400", "click W-300 ed1", "wait 700", "dblclick W-300 ed1", "wait 300", "key x ctrl", "wait 300", "type q", "key v ctrl", "wait 600"],
     lambda tmp, out, t: (any(x.startswith("qShape\n--\n-name") for x in texts(out)), "exit-save texts %s" % texts(out))),
 "tab_menu_copy_name": lambda: run("tab_menu_copy_name", {"one.uxf": doc("One")}, "TMP/one.uxf " + FR,
     ["rclick 60 58", "wait 500", "click 155 107", "wait 500", "key a ctrl", "wait 300", "click W-300 ed1", "wait 500", "key v ctrl", "wait 800"],        # Copy name, then paste into the element text
     lambda tmp, out, t: (any("one.uxf" in x and "/" not in x for x in texts(out)), "exit-save texts %s" % texts(out))),
 "tab_menu_copy_path": lambda: run("tab_menu_copy_path", {"one.uxf": doc("One")}, "TMP/one.uxf " + FR,
     ["rclick 60 58", "wait 500", "click 155 137", "wait 500", "key a ctrl", "wait 300", "click W-300 ed1", "wait 500", "key v ctrl", "wait 800"],
     lambda tmp, out, t: (any(x.count("/") >= 2 and "/one.uxf" in x and "tab_menu_copy_path" in x for x in texts(out)), "exit-save texts %s" % texts(out))),
 "tab_menu_unsaved_has_nothing_to_copy": lambda: run("tab_menu_unsaved_has_nothing_to_copy", {}, FR,
     ["rclick 60 58", "wait 500", "click 155 107", "wait 500", "key a ctrl", "wait 300", "click W-300 ed1", "wait 500", "key v ctrl", "wait 800"],
     lambda tmp, out, t: proof(tmp, (not any("untitled" in x for x in texts(out)), "exit-save texts %s" % texts(out)), ('menu.open', 'kind=tab'), ('input.press', 'button=left'), ('menu.close', 'kind=tab'), never=('menu.choose',))),
 "arrow_double_click_copies": lambda: run("arrow_double_click_copies", {}, FR, ["dblclick 140 315", "wait 600"],          # on the sample arrow's line
     lambda tmp, out, t: (arrows(out) == 2 and "10.0;90.0;10.0;10.0" in points(out), "arrows %d, points %s" % (arrows(out), points(out)))),
 "arrow_double_click_when_selected_copies": lambda: run("arrow_double_click_when_selected_copies", {}, FR, ["click 140 315", "wait 700", "dblclick 140 315", "wait 600"],
     lambda tmp, out, t: (arrows(out) == 2 and all(len(p.split(";")) == 4 for p in points(out)), "arrows %d, points %s" % (arrows(out), points(out)))),
 "arrow_double_click_on_square_copies": lambda: run("arrow_double_click_on_square_copies", {}, FR, ["dblclick 140 292", "wait 600"],
     lambda tmp, out, t: (arrows(out) == 2 and all(len(p.split(";")) == 4 for p in points(out)), "arrows %d, points %s" % (arrows(out), points(out)))),
 "arrow_clicks_make_no_joint": lambda: run("arrow_clicks_make_no_joint", {}, FR, ["click 140 315", "wait 700", "click 140 315", "wait 700"],
     lambda tmp, out, t: proof(tmp, (arrows(out) == 1 and points(out) == ["10.0;90.0;10.0;10.0"], "arrows %d, points %s" % (arrows(out), points(out))),
                               ("select", "first=Relation"), ("drag.start", "kind=joint"), never=("elements", "undo.undo"))),
 "arrow_drag_line_makes_joint": lambda: run("arrow_drag_line_makes_joint", {}, FR, ["click 140 315", "wait 700", "drag 140 315 200 315", "wait 600"],
     lambda tmp, out, t: (arrows(out) == 1 and [len(p.split(";")) for p in points(out)] == [6], "arrows %d, points %s" % (arrows(out), points(out)))),
 # an arrow that is not selected yet: the sample arrow runs from (140,260) to (140,180) in the diagram; on screen y is 72 more
 "unselected_arrow_drag_line_makes_joint": lambda: run("unselected_arrow_drag_line_makes_joint", {}, FR, ["drag 140 315 200 315", "wait 600"],
     lambda tmp, out, t: ([len(p.split(";")) for p in points(out)] == [6] and ends(out) == [(140, 260), (140, 180)], "points %s, ends %s" % (points(out), ends(out)))),
 "unselected_arrow_drag_square_moves_all": lambda: run("unselected_arrow_drag_square_moves_all", {}, FR, ["drag 140 292 200 292", "wait 600"],
     lambda tmp, out, t: ([len(p.split(";")) for p in points(out)] == [4] and ends(out) == [(200, 260), (200, 180)], "points %s, ends %s" % (points(out), ends(out)))),
 "unselected_arrow_drag_end_moves_end": lambda: run("unselected_arrow_drag_end_moves_end", {}, FR, ["drag 140 332 200 332", "wait 600"],
     lambda tmp, out, t: ([len(p.split(";")) for p in points(out)] == [4] and ends(out) == [(200, 260), (140, 180)], "points %s, ends %s" % (points(out), ends(out)))),
 "arrows_palette_places_an_arrow": lambda: run("arrows_palette_places_an_arrow", {}, FR,
     ["click W-160 92", "wait 600", "click W-160 234", "wait 600", "dblclick W-237 229", "wait 700"],          # palette list, "Arrows", then row 2 left
     lambda tmp, out, t: (arrows(out) == 2 and any(x == "lt=&lt;-&gt;" for x in texts(out)), "arrows %d, texts %s" % (arrows(out), texts(out)))),
 # the file settings: shown in the Properties box while nothing is selected
 "file_settings_typed_and_saved": lambda: run("file_settings_typed_and_saved", {}, FR, ["click W-300 ed1", "wait 500", "key a ctrl", "wait 200", "type fontsize=18", "wait 700"],
     lambda tmp, out, t: (settings(out) == "fontsize=18" and len(texts(out)) == 4 and not any("fontsize" in x for x in texts(out)), "settings %r, texts %s" % (settings(out), texts(out)))),
 "file_settings_survive_editing": lambda: run("file_settings_survive_editing", {"s.uxf": doc("One").replace("<zoom_level>", "<help_text>keep me</help_text><zoom_level>")},
     "TMP/s.uxf " + FR + " --view -100 -172 1", ["drag 150 197 250 257", "wait 700"],
     lambda tmp, out, t: (settings(out) == "keep me" and "<x>100</x>" in open(out).read(), "settings %r, saved %s" % (settings(out), open(out).read()[-300:]))),
 "file_settings_then_element_typing_goes_to_the_element": lambda: run("file_settings_then_element_typing_goes_to_the_element", {}, FR,
     ["click W-300 ed1", "wait 500", "key a ctrl", "wait 200", "type ab", "wait 500", "click 140 174", "wait 700", "type z", "wait 400", "click W-300 ed1", "wait 700", "type q", "wait 700"],
     lambda tmp, out, t: (settings(out) == "ab" and sum("q" in x for x in texts(out)) == 1 and not any("z" in x for x in texts(out)), "settings %r, texts %s" % (settings(out), texts(out)))),
 "file_settings_undo": lambda: run("file_settings_undo", {}, FR, ["click W-300 ed1", "wait 500", "type ab", "wait 700", "key z ctrl", "wait 700"],
     lambda tmp, out, t: proof(tmp, (settings(out) == "", "settings %r" % settings(out)), ("editor.focus", "value=1"), ("undo.commit", "kind=typing"), ("undo.undo",))),
 # an idle program dozes (no --frames here: that would switch dozing off); input arriving just as it dozes off must not get lost
 "doze_loses_no_click": lambda: probe("doze_loses_no_click", "click", "input.press"),
 "doze_loses_no_key": lambda: probe("doze_loses_no_key", "key", "input.key"),
 "doze_loses_no_wheel_step": lambda: probe("doze_loses_no_wheel_step", "wheel", "input.wheel"),
 # Help: the button opens a menu, the menu (or F1) the table; nothing behind the table reacts
 "help_button_menu_opens_table": lambda: run("help_button_menu_opens_table", {}, FR, ["click 311 22", "wait 500", "click 400 63", "wait 600", "click 40 700", "wait 600"],
     lambda tmp, out, t: proof(tmp, (len(texts(out)) == SAMPLE4, "texts %s" % texts(out)), ("menu.open", "kind=help"), ("menu.choose", "menu=help"), ("help.open",), ("help.close",), never=("view", "elements"))),
 "help_table_blocks_the_sheet": lambda: run("help_table_blocks_the_sheet", {}, FR, ["click 140 174", "wait 500", "key F1", "wait 500", "key Delete", "wait 400", "wheel down", "wait 400"],
     lambda tmp, out, t: proof(tmp, (len(texts(out)) == SAMPLE4, "texts %s" % texts(out)), ("help.open",), ("input.key", "code=261"), never=("help.close", "view", "elements"))),
 "help_closes_and_work_goes_on": lambda: run("help_closes_and_work_goes_on", {}, FR, ["key F1", "wait 500", "key Escape", "wait 500", "click 140 174", "wait 500", "key Delete", "wait 600"],
     lambda tmp, out, t: proof(tmp, (len(texts(out)) == SAMPLE4 - 1, "texts %s" % texts(out)), ("help.open",), ("help.close",))),
}

# ------------------------------------------------------------------ running them
def _worker_init(displays):
    """A parallel worker takes one display for itself."""
    import virtual_display
    virtual_display.use(displays.get())

def _run_one(name):
    """Run one scenario, returning (passed, printed text) so that parallel output does not interleave."""
    buf = io.StringIO()
    with contextlib.redirect_stdout(buf):
        try: ok = scenarios[name]()
        except Exception:
            ok = False
            print("%-26s FAIL  -> the test itself failed\n%s" % (name, traceback.format_exc()))
    return bool(ok), buf.getvalue()

def main(argv):
    jobs, names = None, []
    args = list(argv)
    while args:
        a = args.pop(0)
        if a in ("-j", "--jobs") and args and args[0].isdigit(): jobs = int(args.pop(0))
        elif a.startswith("-j") and a[2:].isdigit(): jobs = int(a[2:])
        elif a.startswith("-"): print(__doc__); return 0 if a in ("-h", "--help") else 1
        else: names.append(a)
    unknown = [n for n in names if n not in scenarios]
    if unknown: print("unknown scenario(s): %s" % ", ".join(unknown)); return 1
    names = names or list(scenarios)
    if jobs is None: jobs = int(os.environ.get("UI_JOBS") or DEFAULT_JOBS)
    jobs = max(1, min(jobs, len(names)))
    os.makedirs(SCR, exist_ok=True)
    subprocess.run(["gcc", "-O2", os.path.join(ROOT, "tools", "xsend_script.c"), "-o", HELPER, "-lX11"], check=True)
    sys.dont_write_bytecode = True
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import virtual_display
    displays = virtual_display.start_many(jobs)     # invisible private X servers (Xvfb) if possible, one per worker
    started = time.time()
    res = []
    if len(displays) > 1:
        print("display: virtual %s - %d scenarios at a time (set UI_DISPLAY=real to watch)" % (" ".join(displays), len(displays)), flush=True)
        ctx = multiprocessing.get_context("fork")   # workers inherit the scenarios; each has its own globals
        queue = ctx.Queue()
        for d in displays: queue.put(d)
        with concurrent.futures.ProcessPoolExecutor(len(displays), mp_context=ctx, initializer=_worker_init, initargs=(queue,)) as pool:
            for done in concurrent.futures.as_completed([pool.submit(_run_one, n) for n in names]):
                ok, text = done.result()
                res.append(ok); print(text, end="", flush=True)
    else:
        if displays:
            virtual_display.use(displays[0])
            print("display: virtual %s (set UI_DISPLAY=real to watch)" % displays[0], flush=True)
        else:
            print("display: the REAL one - one scenario at a time; do not type or click while the tests run", flush=True)
        for n in names:
            ok, text = _run_one(n)
            res.append(ok); print(text, end="", flush=True)
    virtual_display.stop()
    print("took %.0f s" % (time.time() - started))
    print("passed %d of %d" % (sum(res), len(names)))
    return 0 if len(res) == len(names) and all(res) else 1

if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
