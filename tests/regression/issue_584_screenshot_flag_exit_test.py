"""#584: `--screenshot [path]` is the command-line "render, save, exit" path.

The flag means: run the startup script(s) (--exec scripts, a main script, or scripts/game.py),
draw the scene they left as automation.screenshot() does (#568), save it to `path`
(default screenshot.png) and exit: status 0 if the file was written, 1 if it was not. No
frame loop runs. Headless and windowed alike.

Before: headless game mode saved the PNG after the first frame and then spun forever
(GameEngine::doFrame cleared take_screenshot but nothing ended the loop); on the --exec path
the flag did nothing at all (the script exited, or #350 failed the run, before any frame);
windowed it was ignored.

The flag applies to every way of running Python: also after -c / -m, and after the REPL of
-i (with or without a script) ends; it used to be ignored there. A scene that does not draw
cleanly (a Viewport3D whose framebuffer cannot be created raises its render error) fails the
run with status 1 and writes no file: an image of a failed draw is not the scene.

Each case runs in a child engine (a display is needed to draw, #451: the suite runs under
Xvfb); the timeout is only a hang detector.
"""
import os
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _png  # noqa: E402

DETECTOR_TIMEOUT = 20 * float(os.environ.get("MCRF_TIMEOUT_MULTIPLIER", "1"))
RED = (255, 0, 0)
failures = []


def check(cond, msg, detail=""):
    print(("ok: " if cond else "FAIL: ") + msg + ("" if cond else detail))
    if not cond:
        failures.append(msg)


SETUP = '''
import mcrfpy
scene = mcrfpy.Scene("s584")
scene.children.append(mcrfpy.Frame(pos=(50, 50), size=(200, 200), fill_color=(255, 0, 0)))
mcrfpy.current_scene = scene
print("SETUP DONE", flush=True)
'''
RAISES = 'import mcrfpy\nraise RuntimeError("setup584")\n'
EXITS = 'import sys\nsys.exit(4)\n'


def run(label, script, args, expect_rc, shot=None, expect_red=False, err_has=(), err_lacks=(),
        out_has=(), filename="setup.py", stdin_text=None, shot_exists=False):
    """args(script_path, tmp) -> argv; shot: the file expected to exist afterwards (or not).

    expect_red: it exists and shows SETUP's red frame; shot_exists: it exists (any picture);
    neither: it must not exist. stdin_text: fed to the child (default: no stdin)."""
    tmp = tempfile.mkdtemp(prefix="mcrf584_", dir=os.getcwd())
    try:
        path = os.path.join(tmp, filename)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w") as fh:
            fh.write(script)
        stdin = dict(input=stdin_text) if stdin_text is not None else dict(stdin=subprocess.DEVNULL)
        try:
            r = subprocess.run([sys.executable] + args(path, tmp), capture_output=True, text=True,
                               timeout=DETECTOR_TIMEOUT, cwd=tmp, **stdin)
        except subprocess.TimeoutExpired:
            check(False, "%s: hung" % label)
            return
        detail = "\n--- stdout:\n" + r.stdout[-600:] + "\n--- stderr:\n" + r.stderr[-900:]
        check(r.returncode == expect_rc, "%s: exit code %d (got %d)" % (label, expect_rc, r.returncode),
              detail)
        for m in out_has:
            check(m in r.stdout, "%s: stdout has %r" % (label, m), detail)
        for m in err_has:
            check(m in r.stderr, "%s: stderr has %r" % (label, m), detail)
        for m in err_lacks:
            check(m not in r.stderr, "%s: stderr lacks %r" % (label, m), detail)
        if shot is not None:
            f = os.path.join(tmp, shot)
            if expect_red:
                ok = os.path.isfile(f)
                check(ok, "%s: %s written" % (label, shot), detail)
                if ok:
                    w, h, ch, px = _png.read_png(f)
                    i = (100 * w + 100) * ch
                    check(tuple(px[i:i + 3]) == RED, "%s: the shot shows the scene (got %r)"
                          % (label, tuple(px[i:i + 3])))
            elif shot_exists:
                check(os.path.isfile(f), "%s: %s written" % (label, shot), detail)
            else:
                check(not os.path.exists(f), "%s: no %s written" % (label, shot), detail)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


NO_SYS_EXIT = "finished without calling sys.exit()"
for mode, flags in (("headless", ["--headless"]), ("windowed", [])):
    run("%s --exec + --screenshot out.png" % mode, SETUP,
        lambda p, t, f=flags: f + ["--exec", p, "--screenshot", "out.png"], 0,
        shot="out.png", expect_red=True, out_has=["SETUP DONE"], err_lacks=[NO_SYS_EXIT])
    run("%s main script + --screenshot out.png" % mode, SETUP,
        lambda p, t, f=flags: f + ["--screenshot", "out.png", p], 0, shot="out.png", expect_red=True)

run("default path screenshot.png", SETUP, lambda p, t: ["--headless", "--screenshot", "--exec", p], 0,
    shot="screenshot.png", expect_red=True)
run("absolute path", SETUP,
    lambda p, t: ["--headless", "--exec", p, "--screenshot", os.path.join(t, "abs.png")], 0,
    shot="abs.png", expect_red=True)
run("unwritable path fails", SETUP,
    lambda p, t: ["--headless", "--exec", p, "--screenshot", os.path.join(t, "no_dir", "x.png")], 1,
    err_has=["could not write"])
run("a script that raises: no shot, status 1", RAISES,
    lambda p, t: ["--headless", "--exec", p, "--screenshot", "out.png"], 1, shot="out.png",
    err_has=["RuntimeError: setup584"])
run("a script that calls sys.exit(): its status, no shot", EXITS,
    lambda p, t: ["--headless", "--exec", p, "--screenshot", "out.png"], 4, shot="out.png")

# --- every way of running Python takes the flag (it was ignored after -c, -m and -i) ---
ONE_LINE = SETUP.strip().replace("\n", "; ")
run("-c + --screenshot", SETUP, lambda p, t: ["--screenshot", "out.png", "-c", ONE_LINE], 0,
    shot="out.png", expect_red=True, out_has=["SETUP DONE"])
run("-m + --screenshot", SETUP, lambda p, t: ["--headless", "--screenshot", "out.png", "-m", "platform"],
    0, shot="out.png", shot_exists=True)
run("-c that raises: no shot", RAISES,
    lambda p, t: ["--screenshot", "out.png", "-c", 'raise RuntimeError("setup584")'], 1, shot="out.png",
    err_has=["RuntimeError: setup584"])
run("-i + script + --screenshot: shot when the REPL ends", SETUP,
    lambda p, t: ["--headless", "-i", "--screenshot", "out.png", p], 0, shot="out.png",
    expect_red=True, stdin_text="")
run("-i alone + --screenshot: shot of what the session set up", SETUP,
    lambda p, t: ["--headless", "-i", "--screenshot", "out.png"], 0, shot="out.png",
    expect_red=True, stdin_text="exec(open('setup.py').read())\n")
run("-i -c: the REPL follows the command, then the shot", SETUP,
    lambda p, t: ["--headless", "-i", "--screenshot", "out.png", "-c", ONE_LINE], 0, shot="out.png",
    expect_red=True, stdin_text="print('REPL584')\n", out_has=["SETUP DONE", "REPL584"])
run("game.py + --screenshot", SETUP, lambda p, t: ["--headless", "--screenshot", "out.png"], 0,
    shot="out.png", expect_red=True, filename=os.path.join("scripts", "game.py"))

# --- a scene that does not draw cleanly: status 1, no file ---
BAD_DRAW = '''
import mcrfpy
scene = mcrfpy.Scene("bad584")
scene.children.append(mcrfpy.Viewport3D(pos=(0, 0), size=(200, 200), render_resolution=(40000, 40000)))
mcrfpy.current_scene = scene
'''
for mode, flags in (("headless", ["--headless"]), ("windowed", [])):
    run("%s: a render error during the shot fails the run, no file" % mode, BAD_DRAW,
        lambda p, t, f=flags: f + ["--exec", p, "--screenshot", "out.png"], 1, shot="out.png",
        err_has=["Viewport3D cannot render", "not written"])
run("continue mode: the render error is printed, the file is written", BAD_DRAW,
    lambda p, t: ["--headless", "--continue-after-exceptions", "--exec", p, "--screenshot", "out.png"],
    0, shot="out.png", shot_exists=True, err_has=["Viewport3D cannot render"])

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
