"""#676: `--exec` with a positional script silently skipped every `--exec` script.

`mcrogueface --headless --exec a.py b.py` made b.py the main script, and the main-script
branch is taken before the `--exec` list, so a.py never ran and the run exited 0. Until
#604 (`--attach`) replaces `--exec`, the combination is refused by the parser: status 1,
a message naming the positional script and #604, and neither script runs.

The `--` passthrough used to be found by scanning ahead from each `--exec`, which dropped
every argument between the script and `--`: `--exec a.py --exec b.py -- x` never ran b.py,
and `--exec a.py b.py -- x` skipped b.py without a word. `--` now ends the options where
the parser meets it.

Each case runs in a child engine; the timeout only detects a hang.
"""
import os
import shutil
import subprocess
import sys
import tempfile

TIMEOUT = 20 * float(os.environ.get("MCRF_TIMEOUT_MULTIPLIER", "1"))
failures = []


def check(cond, msg, detail=""):
    print(("ok: " if cond else "FAIL: ") + msg + ("" if cond else detail))
    if not cond:
        failures.append(msg)


tmp = tempfile.mkdtemp(prefix="mcrf676_", dir=os.getcwd())


def script(name, body):
    p = os.path.join(tmp, name)
    with open(p, "w") as fh:
        fh.write(body)
    return p


A = script("a676.py", 'import sys\nprint("RAN_A676", ascii(sys.argv[1:]), flush=True)\n')
B = script("b676.py", 'import sys\nprint("RAN_B676", ascii(sys.argv[1:]), flush=True)\nsys.exit(0)\n')


def run(label, args, expect_rc, out_has=(), out_lacks=(), err_has=()):
    try:
        r = subprocess.run([sys.executable] + args, capture_output=True, text=True,
                           timeout=TIMEOUT, stdin=subprocess.DEVNULL)
    except subprocess.TimeoutExpired:
        check(False, "%s: hung" % label)
        return
    detail = "\n--- stdout:\n" + r.stdout[-600:] + "\n--- stderr:\n" + r.stderr[-600:]
    check(r.returncode == expect_rc, "%s: exit %d (got %d)" % (label, expect_rc, r.returncode), detail)
    for m in out_has:
        check(m in r.stdout, "%s: stdout has %r" % (label, m), detail)
    for m in out_lacks:
        check(m not in r.stdout, "%s: stdout lacks %r" % (label, m), detail)
    for m in err_has:
        check(m in r.stderr, "%s: stderr has %r" % (label, m), detail)


try:
    MSG = "mcrogueface: --exec cannot be combined with a script argument (%s); see #604" % B
    # --- refused: neither script runs ---
    run("--exec a.py b.py", ["--headless", "--exec", A, B], 1,
        out_lacks=["RAN_A676", "RAN_B676"], err_has=[MSG])
    run("windowed --exec a.py b.py", ["--exec", A, B], 1,
        out_lacks=["RAN_A676", "RAN_B676"], err_has=[MSG])
    run("--exec a.py --exec b.py c.py", ["--headless", "--exec", A, "--exec", B, A], 1,
        out_lacks=["RAN_A676", "RAN_B676"], err_has=["--exec cannot be combined with a script argument"])
    run("--exec a.py b.py -- x", ["--headless", "--exec", A, B, "--", "x"], 1,
        out_lacks=["RAN_A676", "RAN_B676"], err_has=[MSG])

    # --- still works ---
    run("--exec a.py --exec b.py", ["--headless", "--exec", A, "--exec", B], 0,
        out_has=["RAN_A676", "RAN_B676"])
    run("--exec a.py --exec b.py -- x y", ["--headless", "--exec", A, "--exec", B, "--", "x", "y"], 0,
        out_has=["RAN_A676 ['x', 'y']", "RAN_B676 ['x', 'y']"])
    run("--exec b.py -- args (flags after -- are the script's)",
        ["--headless", "--exec", B, "--", "--headless", "-c", "z"], 0,
        out_has=["RAN_B676 ['--headless', '-c', 'z']"])
    # an option between the script and `--` is still an option (it used to be skipped)
    run("--exec a.py --exec b.py --headless -- x", ["--exec", A, "--exec", B, "--headless", "--", "x"], 0,
        out_has=["RAN_A676 ['x']", "RAN_B676 ['x']"])
    # a positional script FIRST takes the rest as its arguments, as python3 does
    run("b.py --exec a.py (script arguments)", ["--headless", B, "--exec", A], 0,
        out_has=["RAN_B676 ['--exec', %s]" % ascii(A)], out_lacks=["RAN_A676"])
finally:
    shutil.rmtree(tmp, ignore_errors=True)

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
