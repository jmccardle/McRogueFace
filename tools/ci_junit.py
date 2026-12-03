#!/usr/bin/env python3
"""Run a command and record it as a one-case JUnit report (for CI gates with no test runner).

    tools/ci_junit.py OUT.xml SUITE CASE -- command [args...]

The command's output still goes to the log; its exit status is passed through.
"""
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "tests"))
from junit_report import write_junit  # noqa: E402


def main():
    if len(sys.argv) < 6 or sys.argv[4] != "--":
        print(__doc__, file=sys.stderr)
        return 2
    out, suite, case = sys.argv[1:4]
    start = time.time()
    proc = subprocess.run(sys.argv[5:], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    sys.stdout.write(proc.stdout)
    write_junit(out, suite, [(suite, case, time.time() - start,
                              "pass" if proc.returncode == 0 else "fail",
                              "" if proc.returncode == 0 else proc.stdout)])
    return proc.returncode


if __name__ == "__main__":
    sys.exit(main())
