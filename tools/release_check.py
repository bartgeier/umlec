#!/usr/bin/env python3
"""Release check: the slow, thorough test run before a release.      ./build.sh release [options]

  --ui-runs N         run the whole UI suite N times (default 3; 0 skips it)
  --update-pictures   accept the current drawing: rewrite tests/pictures/*.png (look at them before committing!)

Stops at the first failure and prints the end of its log. Everything is built into build/release/, so ./umlec and dist/ are not touched.
Needs gcc, clang and python3, plus Xvfb (the tests then run invisibly) or else an X11 / Xwayland display that nobody touches
while the UI tests run. Linux only so far.
"""
import filecmp, os, shutil, subprocess, sys, time

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import virtual_display

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "build", "release")
MODS = ["src/" + m + ".c" for m in open(os.path.join(ROOT, "src", "MODULES")).read().split()]     # the parts of the program
LIBS = "-lGL -lX11 -lXrandr -lXinerama -lXi -lXcursor -lm -lpthread -ldl -lrt".split()
PICTURES = {"features": "1", "diagrams": "0.5",                 # reference diagram -> export scale
            "diagrams_zoom2": "0.5",                            # saved by UMLet at 20 % zoom (arrow points are not zoomed)
            "fonts_mono": "1", "fonts_serif": "1", "text_cut": "1", "text_wrap": "1"}             # the diagram font: fontfamily= / fontsize=
done, skipped = [], []


class Failed(Exception):
    pass


def run(cmd, log, cwd=ROOT, env=None, timeout=900):
    """Run a command, append its output to `log`; returns (exit code, output)."""
    try:
        p = subprocess.run(cmd, cwd=cwd, env=dict(os.environ, **(env or {})), capture_output=True, text=True, errors="replace", timeout=timeout)
        rc, out = p.returncode, p.stdout + p.stderr
    except FileNotFoundError:
        rc, out = 127, "%s: command not found\n" % cmd[0]
    except subprocess.TimeoutExpired:
        rc, out = 124, "timed out after %d s\n" % timeout
    with open(log, "a") as f:
        f.write("$ " + " ".join(cmd) + "\n" + out)
    return rc, out


def must(cmd, log, no_warnings=False, **kw):
    rc, out = run(cmd, log, **kw)
    if rc != 0:
        raise Failed("exit code %d: %s" % (rc, " ".join(cmd[:3])))
    if no_warnings and "warning:" in out:
        raise Failed("%d compiler warning(s)" % out.count("warning:"))
    return out


def step(name, fn):
    log = os.path.join(OUT, "log", "%02d-%s.log" % (len(done) + 1, "".join(c if c.isalnum() else "-" for c in name)))
    print("  %-58s" % name, end="", flush=True)
    t = time.time()
    try:
        note = fn(log) or ""
    except Failed as e:
        print("FAIL  %5.1f s\n\n%s" % (time.time() - t, e))
        if os.path.exists(log):
            print("---- last lines of %s" % os.path.relpath(log, ROOT))
            print("".join(open(log, errors="replace").readlines()[-30:]))
        print("RELEASE CHECK FAILED at step: %s" % name)
        sys.exit(1)
    print("ok    %5.1f s  %s" % (time.time() - t, note))
    done.append(name)


# ------------------------------------------------------------------ steps
def generated_files(log):
    tmp = os.path.join(OUT, "gen")
    if os.path.isdir(os.path.join(ROOT, "third_party", "raylib-src")):
        must(["python3", "tools/amalgamate.py", "third_party/raylib-src/src", "third_party/raygui-src", os.path.join(tmp, "amalgam")], log)
        for f in ("raylib_amalgam.c", "raylib_amalgam.h", "raygui.h"):
            if not filecmp.cmp(os.path.join(tmp, "amalgam", f), os.path.join(ROOT, "amalgam", f), shallow=False):
                raise Failed("amalgam/%s is out of date: run tools/amalgamate.py (see ./build.sh help)" % f)
        must(["python3", "tools/make_single.py", os.path.join(tmp, "umlec.c")], log)        # reads the licence texts there
        if not filecmp.cmp(os.path.join(tmp, "umlec.c"), os.path.join(ROOT, "dist", "umlec.c"), shallow=False):
            raise Failed("dist/umlec.c is out of date: run ./build.sh single and commit it")
    else:
        skipped.append("freshness of amalgam/ and dist/umlec.c (no third_party/ sources)")


def build_with(cc):
    def fn(log):
        o = os.path.join(OUT, cc)
        os.makedirs(o, exist_ok=True)
        must([cc, "-std=gnu99", "-O2", "-w", "-c", "amalgam/raylib_amalgam.c", "-o", o + "/raylib.o"], log)
        must([cc, "-std=c99", "-O2", "-Wall", "-Wextra", "-pedantic", "src/main_umlec.c"] + MODS + [o + "/raylib.o", "-o", o + "/umlec"] + LIBS, log, no_warnings=True)
        must([cc, "-std=gnu99", "-O1", "-g", "-Wall", "-Wextra", "tests/tests.c"] + MODS + [o + "/raylib.o", "-o", o + "/run_tests"] + LIBS, log, no_warnings=True)
    return fn


def single_file(log):
    must(["gcc", "dist/umlec.c", "-o", OUT + "/single_gcc"] + LIBS, log, no_warnings=True)       # as a user would: default flags
    out = must(["clang", "-std=gnu99", "-O2", "dist/umlec.c", "-o", OUT + "/single_clang"] + LIBS, log)
    n = out.count("warning:")
    return "(clang: %d warnings in bundled code)" % n if n else ""


def unit(binary):
    def fn(log):
        out = must([binary], log, cwd=OUT)
        for seed in range(1, 11):
            must([binary, "--random-order=%d" % seed], log, cwd=OUT)
        tail = [l for l in out.splitlines() if "PASSED" in l]
        return "(%s, then in 10 random orders)" % tail[-1].split("]")[1].strip().rstrip(".") if tail else ""
    return fn


def unit_single(log):
    exe = OUT + "/run_tests_single"
    must(["gcc", "-std=gnu99", "-O1", "-w", "-D_GNU_SOURCE", "-DUMLEC_SINGLE", "tests/tests.c", "-o", exe] + LIBS, log)
    return unit(exe)(log)


def sanitizers(log):
    san = ["-fsanitize=address,undefined", "-fno-sanitize-recover=all"]         # any finding ends the program with an error
    o = os.path.join(OUT, "san")
    os.makedirs(o, exist_ok=True)
    must(["gcc", "-std=gnu99", "-O1", "-g", "-w"] + san + ["-c", "amalgam/raylib_amalgam.c", "-o", o + "/raylib.o"], log)
    must(["gcc", "-std=gnu99", "-O1", "-g", "-w"] + san + ["tests/tests.c"] + MODS + [o + "/raylib.o", "-o", o + "/run_tests"] + LIBS, log)
    must([o + "/run_tests"], log, cwd=OUT, env={"ASAN_OPTIONS": "detect_leaks=0"})
    return "(memory leaks are not checked)"


def pictures(update):
    def fn(log):
        same = OUT + "/png_same"
        must(["gcc", "-std=gnu99", "-O2", "-w", "tools/png_same.c", OUT + "/gcc/raylib.o", "-o", same] + LIBS, log)
        bad = []
        for name, scale in PICTURES.items():
            ref = os.path.join(ROOT, "tests", "pictures", name + ".png")
            new = os.path.join(OUT, name + ".png")
            if os.path.exists(new):
                os.remove(new)
            virtual_display.start()                   # no window on the desktop; drawn in software = the same everywhere
            try:
                must([OUT + "/gcc/umlec", "tests/pictures/%s.uxf" % name, "--export", new, "--export-scale", scale], log,
                     env={"LIBGL_ALWAYS_SOFTWARE": "1"})
            finally:
                virtual_display.stop()
            if not os.path.exists(new):
                raise Failed("no picture was exported for %s.uxf" % name)
            if update:
                shutil.copy(new, ref)
                continue
            if not os.path.exists(ref):
                raise Failed("missing reference %s (create it with --update-pictures)" % os.path.relpath(ref, ROOT))
            diff = os.path.join(OUT, name + "-diff.png")
            rc, out = run([same, ref, new, diff], log)
            if rc != 0:
                bad.append("%s: %s\n    reference %s\n    new       %s\n    marked    %s" % (name, out.strip(), os.path.relpath(ref, ROOT), os.path.relpath(new, ROOT), os.path.relpath(diff, ROOT)))
        if bad:
            raise Failed("the drawing changed. If that is intended: ./build.sh release --update-pictures\n" + "\n".join(bad))
        return "(references UPDATED)" if update else "(%d pictures)" % len(PICTURES)
    return fn


def ui(i, n):
    def fn(log):
        rc, out = run(["python3", "tools/test_files_ui.py"], log, env={"UMLEC_BIN": OUT + "/gcc/umlec", "SCRATCH": OUT + "/ui"})
        summary = [l for l in out.splitlines() if l.startswith("passed ")]
        if rc != 0:
            raise Failed("\n".join(l for l in out.splitlines() if " FAIL " in l) or "UI suite failed")
        return "(%s)" % summary[-1] if summary else ""
    return fn


def main():
    args = sys.argv[1:]
    ui_runs, update = 3, False
    while args:
        a = args.pop(0)
        if a == "--ui-runs" and args and args[0].isdigit():
            ui_runs = int(args.pop(0))
        elif a == "--update-pictures":
            update = True
        else:
            print(__doc__)
            return 0 if a in ("-h", "--help") else 1
    shutil.rmtree(OUT, ignore_errors=True)
    os.makedirs(os.path.join(OUT, "log"))
    start = time.time()
    print("umlec release check")
    step("generated files are up to date (amalgam/, dist/umlec.c)", generated_files)
    step("gcc: app and tests build without warnings", build_with("gcc"))
    step("clang: app and tests build without warnings", build_with("clang"))
    step("single file dist/umlec.c builds (gcc silent, clang)", single_file)
    step("unit tests (gcc build)", unit(OUT + "/gcc/run_tests"))
    step("unit tests (clang build)", unit(OUT + "/clang/run_tests"))
    step("unit tests against the single file", unit_single)
    step("unit tests with memory + undefined-behaviour checks", sanitizers)
    step("exported pictures match the references", pictures(update))
    hidden = bool(shutil.which("Xvfb")) and os.environ.get("UI_DISPLAY") != "real"
    for i in range(1, ui_runs + 1):
        step("UI tests, run %d of %d (%s)" % (i, ui_runs, "virtual display" if hidden else "hands off the desktop"), ui(i, ui_runs))
    if ui_runs == 0:
        skipped.append("UI tests (--ui-runs 0)")
    elif ui_runs < 3:
        skipped.append("UI tests ran only %d time(s) instead of 3" % ui_runs)
    rc, out = run(["git", "status", "--porcelain"], os.path.join(OUT, "log", "git.log"))
    print("\n%d steps passed in %.0f s." % (len(done), time.time() - start))
    if rc == 0 and out.strip():
        print("Note: git has uncommitted changes:\n" + "".join("    %s\n" % l for l in out.rstrip().splitlines()[:12]), end="")
    print("Not covered: Windows, macOS, and trying the program by hand.")
    if skipped:
        print("RELEASE CHECK INCOMPLETE, skipped: " + "; ".join(skipped))
        return 2
    print("RELEASE CHECK PASSED")
    return 0


if __name__ == "__main__":
    sys.exit(main())
