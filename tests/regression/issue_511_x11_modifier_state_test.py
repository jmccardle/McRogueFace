"""Regression test for #511 item 1 -- on real X11, pressing Shift reported shift=False and
releasing it reported shift=True.

An X key event carries the modifier state from BEFORE the event (SFML copies xkey.state),
so the event of a modifier key itself had its own bit inverted. Automation (#497) and SDL2
report the state after the event, and so does the engine now on every backend: a modifier
key's own press counts, its release does not, and the other side of the same modifier
(LShift vs RShift) keeps it set while held.

This drives a real windowed engine on a private Xvfb with XTEST input (xdotool without
--window: the events go through the X server, which fills in the state field itself; a
--window event is an XSendEvent whose state xdotool makes up). SKIPs when xdotool or Xvfb
is missing, or no window or key event shows up.
"""
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import time

failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


CHILD = r'''
import os, sys, mcrfpy
FLAG = %r
sc = mcrfpy.Scene("k511"); mcrfpy.current_scene = sc
def on_key(key, action):
    kb = mcrfpy.keyboard
    print("EV %%s %%s %%d%%d%%d%%d" %% (key.name, action.name, kb.shift, kb.ctrl, kb.alt, kb.system),
          flush=True)
sc.on_key = on_key
seen = [0]
def tick(timer, runtime):
    if seen[0] == 0:
        print("READY", flush=True)
        seen[0] = 1
    elif os.path.exists(FLAG):
        seen[0] += 1
        if seen[0] > 3:          # a few frames after the flag: every queued event is polled
            print("DONE", flush=True)
            sys.exit(0)
mcrfpy.Timer("tick", tick, 50)
'''


def skip(why):
    print("SKIP: " + why)
    print("PASS")
    sys.exit(0)


if not shutil.which("xdotool") or not shutil.which("Xvfb"):
    skip("needs xdotool and Xvfb")

tmp = tempfile.mkdtemp(prefix="mcrf511_", dir=os.getcwd())
xvfb = proc = None
lines = []
try:
    xvfb = subprocess.Popen(["Xvfb", "-displayfd", "1", "-screen", "0", "1280x800x24",
                             "-nolisten", "tcp", "-noreset"],
                            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
    display = xvfb.stdout.readline().strip()
    if not display.isdigit():
        skip("could not start a private Xvfb")
    env = dict(os.environ, DISPLAY=":" + display, ALSOFT_DRIVERS="null", SDL_AUDIO_DRIVER="dummy")
    flag = os.path.join(tmp, "flag")
    path = os.path.join(tmp, "child.py")
    with open(path, "w") as fh:
        fh.write(CHILD % (flag,))
    proc = subprocess.Popen([sys.executable, "--exec", path], stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE, text=True, env=env)
    ready = threading.Event()

    def pump():
        for line in proc.stdout:
            lines.append(line.strip())
            if line.strip() == "READY":
                ready.set()
    t = threading.Thread(target=pump, daemon=True)
    t.start()
    if not ready.wait(60):
        skip("the child never got a window")
    win = ""
    deadline = time.monotonic() + 10
    while not win and time.monotonic() < deadline:
        # the engine sets no _NET_WM_PID; this X server is private and holds no other window
        r = subprocess.run(["xdotool", "search", "--onlyvisible", "--name", "McRogueFace Engine"],
                           env=env, capture_output=True, text=True, timeout=30)
        ids = r.stdout.split()
        win = ids[-1] if ids else ""
        if not win:
            time.sleep(0.1)
    if not win:
        skip("no window found for the child")

    def xdo(*args):
        subprocess.run(["xdotool"] + list(args), env=env, check=True, timeout=30)

    xdo("windowfocus", "--sync", win)
    time.sleep(0.2)
    # Shift alone; Shift around a letter; Ctrl+Alt around a letter; two shifts, the left
    # one released first.
    for seq in (["keydown", "Shift_L"], ["keyup", "Shift_L"],
                ["keydown", "Shift_L"], ["key", "a"], ["keyup", "Shift_L"],
                ["keydown", "Control_L"], ["keydown", "Alt_L"], ["key", "x"],
                ["keyup", "Alt_L"], ["keyup", "Control_L"],
                ["keydown", "Shift_L"], ["keydown", "Shift_R"], ["keyup", "Shift_L"],
                ["key", "b"], ["keyup", "Shift_R"]):
        xdo(seq[0], "--delay", "0", seq[1])
        time.sleep(0.05)
    open(flag, "w").close()
    try:
        rc = proc.wait(30)
    except subprocess.TimeoutExpired:
        rc = None
    t.join(10)
finally:
    for p_ in (proc, xvfb):
        if p_ is not None and p_.poll() is None:
            p_.kill()
            p_.wait()
    shutil.rmtree(tmp, ignore_errors=True)

events = [tuple(l.split()[1:]) for l in lines if l.startswith("EV ")]
if not events:
    skip("no key event reached the child (rc=%r)" % rc)
check(rc == 0 and "DONE" in lines, "child finished (rc=%r)" % rc)
# Each tuple: (key, state, "shift ctrl alt system" bits) as mcrfpy.keyboard reads in on_key.
expected = [
    ("LEFT_SHIFT", "PRESSED", "1000"),
    ("LEFT_SHIFT", "RELEASED", "0000"),
    ("LEFT_SHIFT", "PRESSED", "1000"),
    ("A", "PRESSED", "1000"),
    ("A", "RELEASED", "1000"),
    ("LEFT_SHIFT", "RELEASED", "0000"),
    ("LEFT_CONTROL", "PRESSED", "0100"),
    ("LEFT_ALT", "PRESSED", "0110"),
    ("X", "PRESSED", "0110"),
    ("X", "RELEASED", "0110"),
    ("LEFT_ALT", "RELEASED", "0100"),
    ("LEFT_CONTROL", "RELEASED", "0000"),
    ("LEFT_SHIFT", "PRESSED", "1000"),
    ("RIGHT_SHIFT", "PRESSED", "1000"),
    ("LEFT_SHIFT", "RELEASED", "1000"),   # RIGHT_SHIFT still held
    ("B", "PRESSED", "1000"),
    ("B", "RELEASED", "1000"),
    ("RIGHT_SHIFT", "RELEASED", "0000"),
]
check(len(events) == len(expected), "%d key events (got %d)" % (len(expected), len(events)))
for i, (got, want) in enumerate(zip(events, expected)):
    check(got == want, "event %d: %s %s -> shift/ctrl/alt/system %s (got %s)"
          % (i, want[0], want[1], want[2], got[2] if got[:2] == want[:2] else " ".join(got)))

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
