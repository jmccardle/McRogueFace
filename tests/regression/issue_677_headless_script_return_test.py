"""#677: a headless script that returns to the engine hung forever.

`mcrogueface --headless script.py` that set up a scene and returned without sys.exit()
went into the frame loop, where nothing can ever happen again: headless, step() is the
only clock. #350 had covered the `--exec` form only, by failing every return.

Both forms now end alike when the script's top level returns, headless:

  nothing pending                  -> exit 0, as `python script.py` does
  non-daemon threads still running -> wait for them (CPython's finalization joins them,
                                      #556's shutdown lock included), then exit
  active timers or animations      -> exit 1 with #350's message, naming what is pending
  --run-forever                    -> keep running

A paused or stopped timer is not pending: it cannot fire. Each case runs in a child engine;
the timeout only detects a hang.
"""
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import time

MULT = float(os.environ.get("MCRF_TIMEOUT_MULTIPLIER", "1"))
TIMEOUT = 20 * MULT
failures = []


def check(cond, msg, detail=""):
    print(("ok: " if cond else "FAIL: ") + msg + ("" if cond else detail))
    if not cond:
        failures.append(msg)


SCRIPTS = {
    "nothing": 'import mcrfpy\nmcrfpy.current_scene = mcrfpy.Scene("s677")\nprint("SETUP677", flush=True)\n',
    "timer": 'import mcrfpy\nmcrfpy.Timer("t677", lambda t, rt: None, 100)\nprint("SETUP677", flush=True)\n',
    "animation": ('import mcrfpy\ns = mcrfpy.Scene("s677")\nmcrfpy.current_scene = s\n'
                  'f = mcrfpy.Frame(pos=(0, 0), size=(10, 10))\ns.children.append(f)\n'
                  'f.animate("x", 100.0, 1.0)\nprint("SETUP677", flush=True)\n'),
    "stopped": ('import mcrfpy\nt = mcrfpy.Timer("t677", lambda t, rt: None, 100)\nt.stop()\n'
                'p = mcrfpy.Timer("p677", lambda t, rt: None, 100)\np.pause()\n'
                'print("SETUP677", flush=True)\n'),
    # #411: a background thread drives the clock; the timer is pending when main returns,
    # and fires on the thread's step() after it.
    "stepper": ('import mcrfpy, threading, time\n'
                'mcrfpy.Timer("t677", lambda t, rt: print("FIRED677", flush=True), 50, once=True)\n'
                'def drive():\n'
                '    time.sleep(0.3)\n'
                '    for _ in range(10):\n'
                '        mcrfpy.step(0.02)\n'
                '        with mcrfpy.lock():\n'
                '            pass\n'
                '    print("THREAD677 done", flush=True)\n'
                'threading.Thread(target=drive).start()\nprint("SETUP677", flush=True)\n'),
    # #556: a non-owner waiting in lock() when nobody can drive the clock is refused, ends,
    # and the run exits once it has.
    "waiter": ('import mcrfpy, threading, time\n'
               'def wait():\n'
               '    time.sleep(0.3)\n'
               '    try:\n'
               '        with mcrfpy.lock():\n'
               '            print("LOCKED677", flush=True)\n'
               '    except RuntimeError as e:\n'
               '        print("LOCKERR677", e, flush=True)\n'
               'threading.Thread(target=wait).start()\nprint("SETUP677", flush=True)\n'),
    "sleeper": ('import threading, time\n'
                'def work():\n'
                '    time.sleep(0.5)\n'
                '    print("THREAD677 done", flush=True)\n'
                'threading.Thread(target=work).start()\nprint("SETUP677", flush=True)\n'),
    "daemon": ('import threading, time\n'
               'threading.Thread(target=time.sleep, args=(60,), daemon=True).start()\n'
               'print("SETUP677", flush=True)\n'),
}

MSG = "finished without calling sys.exit()"
CLOCK = "mcrfpy.step() is the clock"

tmp = tempfile.mkdtemp(prefix="mcrf677_", dir=os.getcwd())


def path(name):
    p = os.path.join(tmp, name + ".py")
    if not os.path.exists(p):
        with open(p, "w") as fh:
            fh.write(SCRIPTS[name])
    return p


FORMS = {
    "script": lambda p, *flags: ["--headless", *flags, p],
    "--exec": lambda p, *flags: ["--headless", *flags, "--exec", p],
}


def run(label, args, expect_rc, out_has=(), err_has=(), err_lacks=()):
    try:
        r = subprocess.run([sys.executable] + args, capture_output=True, text=True,
                           timeout=TIMEOUT, stdin=subprocess.DEVNULL)
    except subprocess.TimeoutExpired:
        check(False, "%s: hung" % label)
        return
    detail = "\n--- stdout:\n" + r.stdout[-600:] + "\n--- stderr:\n" + r.stderr[-900:]
    check(r.returncode == expect_rc, "%s: exit %d (got %d)" % (label, expect_rc, r.returncode), detail)
    for m in out_has:
        check(m in r.stdout, "%s: stdout has %r" % (label, m), detail)
    for m in err_has:
        check(m in r.stderr, "%s: stderr has %r" % (label, m), detail)
    for m in err_lacks:
        check(m not in r.stderr, "%s: stderr lacks %r" % (label, m), detail)


def stays_up(label, args, after=2.0):
    """The script runs (SETUP677 printed; a slow start under load is fine), then the process
    is still running `after` seconds later."""
    proc = subprocess.Popen([sys.executable] + args, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                            stdin=subprocess.DEVNULL, text=True)
    lines = []
    reader = threading.Thread(target=lambda: lines.extend(proc.stdout), daemon=True)
    reader.start()
    deadline = time.monotonic() + TIMEOUT
    while not any("SETUP677" in l for l in lines) and proc.poll() is None and time.monotonic() < deadline:
        time.sleep(0.05)
    ran = any("SETUP677" in l for l in lines)
    try:
        proc.wait(timeout=after * MULT)
        exited = True
    except subprocess.TimeoutExpired:
        exited = False
    proc.kill()
    proc.wait()
    err = proc.stderr.read()
    check(ran and not exited, "%s: kept running after the script ran" % label,
          " (ran=%r, exited=%r rc=%r)\n--- stderr:\n%s" % (ran, exited, proc.returncode, err[-600:]))


try:
    for form, args in FORMS.items():
        # row 1: nothing pending -> exit 0
        run("%s, nothing pending" % form, args(path("nothing")), 0, out_has=["SETUP677"], err_lacks=[MSG])
        run("%s, stopped and paused timers" % form, args(path("stopped")), 0, err_lacks=[MSG])
        run("%s, daemon thread (not waited for)" % form, args(path("daemon")), 0, err_lacks=[MSG])
        # row 2: non-daemon threads -> joined, then exit
        run("%s, non-daemon thread" % form, args(path("sleeper")), 0,
            out_has=["SETUP677", "THREAD677 done"], err_lacks=[MSG])
        run("%s, background thread drives step() (#411, #556)" % form, args(path("stepper")), 0,
            out_has=["SETUP677", "FIRED677", "THREAD677 done"], err_lacks=[MSG])
        run("%s, non-daemon thread waiting in mcrfpy.lock() (#556)" % form, args(path("waiter")), 0,
            out_has=["SETUP677", "LOCKERR677 engine is shutting down"], err_lacks=[MSG])
        # row 3: timers or animations pending -> exit 1, naming them
        run("%s, pending timer" % form, args(path("timer")), 1,
            out_has=["SETUP677"], err_has=[MSG, CLOCK, "'t677'", "--run-forever"])
        run("%s, pending animation" % form, args(path("animation")), 1,
            err_has=[MSG, CLOCK, "animation", "'x'"])
        # row 4: --run-forever keeps the process alive
        stays_up("%s --run-forever, nothing pending" % form, args(path("nothing"), "--run-forever"))
        stays_up("%s --run-forever, pending timer" % form, args(path("timer"), "--run-forever"))
finally:
    shutil.rmtree(tmp, ignore_errors=True)

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
