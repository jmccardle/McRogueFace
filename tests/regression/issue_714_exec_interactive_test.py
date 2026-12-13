"""#714: `--exec x.py -i` must run x.py, then open the REPL (as `python -i x.py` does).

Before the fix main.cpp tested interactive mode before the --exec list, so the REPL opened
and the --exec scripts never ran, without a word.
"""
import os
import shutil
import subprocess
import sys
import tempfile

TIMEOUT = 30 * float(os.environ.get("MCRF_TIMEOUT_MULTIPLIER", "1"))
failures = []


def check(cond, msg, detail=""):
    print(("ok: " if cond else "FAIL: ") + msg + ("" if cond else detail))
    if not cond:
        failures.append(msg)


def run(label, scripts, stdin, expect_rc, out_has=(), out_lacks=(), err_has=(), extra=()):
    tmp = tempfile.mkdtemp(prefix="mcrf714_", dir=os.getcwd())
    try:
        args = [sys.executable, "--headless"] + list(extra)
        for i, src in enumerate(scripts):
            p = os.path.join(tmp, "s%d.py" % i)
            with open(p, "w") as fh:
                fh.write(src)
            args += ["--exec", p]
        args.append("-i")
        try:
            r = subprocess.run(args, input=stdin, capture_output=True, text=True, timeout=TIMEOUT)
        except subprocess.TimeoutExpired:
            check(False, "%s: hung" % label)
            return
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    detail = "\n--- stdout:\n" + r.stdout[-600:] + "\n--- stderr:\n" + r.stderr[-900:]
    check(r.returncode == expect_rc, "%s: exit code %d (got %d)" % (label, expect_rc, r.returncode), detail)
    for m in out_has:
        check(m in r.stdout, "%s: stdout has %r" % (label, m), detail)
    for m in out_lacks:
        check(m not in r.stdout, "%s: stdout lacks %r" % (label, m), detail)
    for m in err_has:
        check(m in r.stderr, "%s: stderr has %r" % (label, m), detail)


REPL = "print('REPL714 ' + str(EXEC714))\n"
run("exec then REPL", ["EXEC714 = 41 + 1\nprint('RAN714', flush=True)\n"], REPL, 0,
    out_has=["RAN714", "REPL714 42"])
run("two scripts in order, shared globals",
    ["A714 = 1\nprint('A714', flush=True)\n", "EXEC714 = A714 + 1\nprint('B714', flush=True)\n"],
    REPL, 0, out_has=["A714", "B714", "REPL714 2"])
# a script that raises under -i: printed, the REPL still opens (python -i does the same)
run("raising script, REPL still opens",
    ["print('BEFORE714', flush=True)\nEXEC714 = 7\nraise RuntimeError('boom714')\n"], REPL, 0,
    out_has=["BEFORE714", "REPL714 7"], err_has=["boom714"])

if failures:
    print("FAIL: %d check(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
