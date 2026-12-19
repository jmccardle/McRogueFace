"""#648: the engine font is found next to the engine, and a failed load raises where it is used.

mcrfpy.default_font was loaded from assets/<font> relative to the working directory, and a
failed load was cached as a dead Font: from a directory without assets/, default_font
"succeeded" and Caption(...) then raised "the font has no ascent", which says nothing about
the missing file.

Now:
1. From an empty working directory the engine font loads (it is resolved next to the engine,
   as the developer console's is, #650) and Caption works.
2. An engine with no font beside it (a broken install: a copy of the binary in a scratch
   directory) raises OSError naming the full path, from default_font and from Caption;
   the failure is not cached, so the next use raises again, and assigning a Font fixes it.
3. The windowed engine's own font (the profiler overlay's, GameEngine::getFont) is resolved
   next to the engine too: a windowed run from an empty directory prints no font failure.
4. On a broken install the profiler overlay's key (where that font is used) reports the
   missing file by its path, and the game carries on.
"""
import os
import shutil
import subprocess
import sys
import tempfile

TIMEOUT = 60 * float(os.environ.get("MCRF_TIMEOUT_MULTIPLIER", "1"))
FONT_REL = os.path.join("assets", "McRogueFaceMono-Regular.ttf")
ENGINE = os.path.realpath(sys.executable)
ENGINE_DIR = os.path.dirname(ENGINE)

failures = []


def run(args, cwd, script):
    path = os.path.join(cwd, "child.py")
    with open(path, "w") as fh:
        fh.write(script)
    try:
        return subprocess.run(args + ["--exec", path], capture_output=True, text=True,
                              timeout=TIMEOUT, cwd=cwd, stdin=subprocess.DEVNULL)
    except subprocess.TimeoutExpired:
        failures.append("child hung: %r" % (args,))
        return None


# 1. Empty cwd, the real engine: the font comes from next to the engine.
FOUND = r'''
import mcrfpy, os, sys
f = mcrfpy.default_font
print("SOURCE", f.source)
c = mcrfpy.Caption(text="hi", pos=(0, 0))
print("CAPTION", c.font is f)
sys.exit(0)
'''
with tempfile.TemporaryDirectory(prefix="mcrf_648_", dir=os.getcwd()) as tmp:
    assert not os.path.exists(os.path.join(tmp, "assets"))
    p = run([ENGINE, "--headless"], tmp, FOUND)
    if p is not None:
        want = os.path.join(ENGINE_DIR, FONT_REL)
        if p.returncode != 0 or "CAPTION True" not in p.stdout:
            failures.append("1: default font from an empty cwd: rc=%d\n%s\n%s"
                            % (p.returncode, p.stdout[-800:], p.stderr[-800:]))
        elif ("SOURCE " + want) not in p.stdout:
            failures.append("1: default_font.source is not %s:\n%s" % (want, p.stdout[-800:]))

# 2. A copy of the engine with no assets/ beside it.
BROKEN = r'''
import mcrfpy, sys
problems = []
def expect_oserror(label, fn):
    try:
        fn()
    except OSError as e:
        print(label, "OSError", str(e))
        return
    except Exception as e:
        problems.append("%s: %s: %s, not OSError" % (label, type(e).__name__, e))
        return
    problems.append("%s: no error" % label)
expect_oserror("GETTER", lambda: mcrfpy.default_font)
expect_oserror("GETTER_AGAIN", lambda: mcrfpy.default_font)
expect_oserror("CAPTION", lambda: mcrfpy.Caption(text="hi", pos=(0, 0)))
mcrfpy.default_font = mcrfpy.Font(REAL_FONT)
c = mcrfpy.Caption(text="hi", pos=(0, 0))
print("ASSIGNED", c.font.source == REAL_FONT)
for p in problems:
    print("PROBLEM", p)
sys.exit(1 if problems else 0)
'''
with tempfile.TemporaryDirectory(prefix="mcrf_648_engine_", dir=os.getcwd()) as tmp:
    engine_copy = os.path.join(tmp, os.path.basename(ENGINE))
    shutil.copy2(ENGINE, engine_copy)
    os.symlink(os.path.join(ENGINE_DIR, "lib"), os.path.join(tmp, "lib"))
    assert not os.path.exists(os.path.join(tmp, "assets"))
    want = os.path.join(os.path.realpath(tmp), FONT_REL)
    real_font = os.path.join(ENGINE_DIR, FONT_REL)
    p = run([engine_copy, "--headless"], tmp, BROKEN.replace("REAL_FONT", repr(real_font)))
    if p is not None:
        if p.returncode != 0 or "ASSIGNED True" not in p.stdout:
            failures.append("2: broken install: rc=%d\n%s\n%s"
                            % (p.returncode, p.stdout[-1500:], p.stderr[-800:]))
        for label in ("GETTER", "GETTER_AGAIN", "CAPTION"):
            line = [l for l in p.stdout.splitlines() if l.startswith(label + " OSError")]
            if not line or want not in line[0]:
                failures.append("2: %s did not raise OSError naming %s:\n%s"
                                % (label, want, p.stdout[-1500:]))

# 3. Windowed, from an empty cwd: the engine's own font loads from next to the engine.
WINDOWED = r'''
import mcrfpy, sys
from mcrfpy import automation
def go(timer, runtime):
    timer.stop()
    automation.keyDown("f3"); automation.keyUp("f3")   # the profiler overlay uses the font
    mcrfpy.Timer("done", lambda t, r: (print("RAN", flush=True), sys.exit(0)), 50)
mcrfpy.Timer("go", go, 50)   # the engine's start-up scene draws first: it uses the font too
'''
with tempfile.TemporaryDirectory(prefix="mcrf_648_win_", dir=os.getcwd()) as tmp:
    p = run([ENGINE], tmp, WINDOWED)
    if p is not None:
        if p.returncode != 0 or "RAN" not in p.stdout:
            failures.append("3: windowed child: rc=%d\n%s\n%s"
                            % (p.returncode, p.stdout[-800:], p.stderr[-800:]))
        if ("Failed to load font" in p.stderr or "could not be loaded" in p.stderr
                or "Profiler overlay:" in p.stderr):
            failures.append("3: windowed engine font failed from an empty cwd:\n" + p.stderr[-800:])

# 4. Windowed, broken install: the profiler overlay is where the engine font is used, so its
#    key reports the missing file, naming it; the game carries on (the start-up scene, which
#    also uses that font, draws without it).
F3 = r'''
import mcrfpy, sys
from mcrfpy import automation
# No scene activated: the engine's start-up scene draws with the missing font, and must not crash.
def go(timer, runtime):
    timer.stop()
    automation.keyDown("f3"); automation.keyUp("f3")
    mcrfpy.Timer("done", lambda t, r: (print("RAN", flush=True), sys.exit(0)), 50)
mcrfpy.Timer("go", go, 50)
'''
with tempfile.TemporaryDirectory(prefix="mcrf_648_f3_", dir=os.getcwd()) as tmp:
    engine_copy = os.path.join(tmp, os.path.basename(ENGINE))
    shutil.copy2(ENGINE, engine_copy)
    os.symlink(os.path.join(ENGINE_DIR, "lib"), os.path.join(tmp, "lib"))
    want = os.path.join(os.path.realpath(tmp), FONT_REL)
    p = run([engine_copy], tmp, F3)
    if p is not None:
        if p.returncode != 0 or "RAN" not in p.stdout:
            failures.append("4: windowed broken install: rc=%d\n%s\n%s"
                            % (p.returncode, p.stdout[-800:], p.stderr[-800:]))
        if ("Profiler overlay: the engine font %s could not be loaded" % want) not in p.stderr:
            failures.append("4: the profiler key did not report the missing font:\n"
                            + p.stderr[-800:])

for f in failures:
    print("FAIL: " + f)
if failures:
    sys.exit(1)
print("PASS")
sys.exit(0)
