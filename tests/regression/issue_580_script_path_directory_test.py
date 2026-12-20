"""Regression test for #580 - a directory given as the script aborted the engine.

`mcrogueface <dir>` and `--exec <dir>` opened the directory with std::ifstream (open()
succeeds on a directory on Linux), and the first read threw std::ios_failure (EISDIR) out
of libstdc++: "terminate called ... Aborted". Like `python3 <dir>`:
  - a directory containing __main__.py runs it, with the directory as sys.path[0];
  - any other directory is an error: exit status 1, message on stderr.
A missing --exec script used to print to stdout and carry on (headless it then failed with
the misleading "finished without calling sys.exit()"); it now stops at once, status 1.
"""
import os
import signal
import subprocess
import sys
import tempfile

failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


engine = os.path.realpath(sys.executable)
env = dict(os.environ, ALSOFT_DRIVERS="null", SDL_AUDIO_DRIVER="dummy")


def run(*args):
    p = subprocess.run([engine, "--headless", *args], capture_output=True, text=True,
                       timeout=60, env=env, cwd=os.path.dirname(engine))
    return p.returncode, p.stdout, p.stderr


def expect_error(label, args, needle):
    rc, out, err = run(*args)
    check(rc != -signal.SIGABRT and rc != 134, f"{label}: no abort (rc={rc})")
    check(rc == 1, f"{label}: exit status 1 (got {rc})")
    check(needle in err, f"{label}: stderr names the problem ({needle!r}); stderr={err[-300:]!r}")
    check("terminate called" not in err, f"{label}: no C++ terminate")
    check("finished without calling sys.exit()" not in err,
          f"{label}: not blamed on a missing sys.exit()")


MAIN = """import sys, os
import sibling
print("MAIN_RAN", sibling.VALUE)
print("ARGV0", sys.argv[0])
print("PATH0", sys.path[0])
print("FILE", __file__)
sys.exit(0)
"""

with tempfile.TemporaryDirectory() as tmp:
    tmp = os.path.realpath(tmp)
    plain = os.path.join(tmp, "livegame")          # no __main__.py, like the report
    os.makedirs(plain)
    with open(os.path.join(plain, "scene.py"), "w") as f:
        f.write("print('should not run')\n")

    runnable = os.path.join(tmp, "app")
    os.makedirs(runnable)
    with open(os.path.join(runnable, "__main__.py"), "w") as f:
        f.write(MAIN)
    with open(os.path.join(runnable, "sibling.py"), "w") as f:
        f.write("VALUE = 'from app dir'\n")

    missing = os.path.join(tmp, "nope.py")

    print("directory without __main__.py")
    expect_error("positional dir", [plain], "can't find '__main__' module in")
    expect_error("--exec dir", ["--exec", plain], "can't find '__main__' module in")

    print("missing file")
    expect_error("positional missing", [missing], "can't open file")
    expect_error("--exec missing", ["--exec", missing], "can't open file")

    print("directory with __main__.py runs it")
    for label, args in (("positional", [runnable]), ("--exec", ["--exec", runnable])):
        rc, out, err = run(*args)
        check(rc == 0, f"{label}: exit 0 (got {rc}); stderr={err[-300:]!r}")
        check("MAIN_RAN from app dir" in out, f"{label}: __main__.py ran and imported a sibling")
        check(f"ARGV0 {runnable}" in out, f"{label}: sys.argv[0] is the directory")
        check(f"FILE {os.path.join(runnable, '__main__.py')}" in out,
              f"{label}: __file__ is <dir>/__main__.py")
        check(f"PATH0 {runnable}" in out, f"{label}: sys.path[0] is the directory")

if failures:
    print(f"FAIL: {len(failures)} check(s) failed")
    sys.exit(1)
print("PASS")
sys.exit(0)
