"""#710: every top-level demo script still gets through its setup.

The demos under tests/demo/ and tests/demo/standalone/, and the scripts in
src/scripts_playground/, are what new users read and run, and nothing ran the
top-level ones (#372/#374 gate demo_main.py and the standalone demos only through run_tests.py's
own entries), so API breaks (add_layer's keyword form, #710) left them rotted.

Criterion: each script runs as the MAIN script of a child headless engine with
`--screenshot <png>` (#584). That flag runs the startup script, draws the scene it left,
saves the picture and exits 0 only if the script did not raise (#581) and the draw
succeeded. So a script passes when its setup code (everything outside timer/key/click
callbacks, which never fire here) ran to the end without an exception and left a scene that
renders. It does NOT prove a demo's callbacks work; that is the job of real tests. A script
that exits on its own before the shot (sys.exit) is judged by its own exit status, which is
the demo's own verdict. All failing scripts are listed, not just the first.

Hygiene: demos write images (the *_showcase.py via tests/demo/docs_output.py, which would
otherwise use the sibling mcrogueface.github.io checkout; demo_main-style galleries via
MCRF_DEMO_SCREENSHOT_DIR). Both are pointed at a temp directory, and the test fails if
anything under the repository changed tracked state it did not start with.

The child's cwd is the engine's (build/), where assets/ lives, as for every other test.
"""
import glob
import os
import shutil
import subprocess
import sys
import tempfile

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DETECTOR_TIMEOUT = 45 * float(os.environ.get("MCRF_TIMEOUT_MULTIPLIER", "1"))

# Files that match the globs but are not demos, or cannot be smoke-run. One reason each.
SKIP = {
    "tests/demo/demo_main.py": "gated by its own run_tests.py entry (DEMO_SMOKE_TESTS)",
    "tests/demo/docs_output.py": "helper module imported by the showcases, not a demo",
    "tests/demo/_harness.py": "chained harness for standalone demos, not a demo",
    "tests/demo/__init__.py": "package marker",
    "tests/demo/terminal_pty_demo.py": "windowed only: sets the window resolution, which raises under --headless",
    "tests/demo/tutorial_screenshots.py": "needs the docs site checkout's tutorial/*.md (exits 1 without it); a docs-site tool",
}


def scripts():
    out = []
    for pat in ("tests/demo/*.py", "tests/demo/standalone/*.py", "src/scripts_playground/*.py"):
        out += sorted(glob.glob(os.path.join(REPO, pat)))
    return out


def tracked_state():
    r = subprocess.run(["git", "-C", REPO, "status", "--porcelain", "--", "tests", "src"],
                       capture_output=True, text=True, check=True)
    return r.stdout


def main():
    before = tracked_state()
    tmp = tempfile.mkdtemp(prefix="mcrf710_", dir=os.getcwd())
    env = dict(os.environ, MCRF_DOCS_REPO=tmp, MCRF_DEMO_SCREENSHOT_DIR=tmp)
    failures = []
    ran = 0
    try:
        for path in scripts():
            rel = os.path.relpath(path, REPO)
            if rel in SKIP:
                print("skip: %s (%s)" % (rel, SKIP[rel]))
                continue
            shot = os.path.join(tmp, "shot.png")
            if os.path.exists(shot):
                os.unlink(shot)
            ran += 1
            try:
                r = subprocess.run([sys.executable, "--headless", "--screenshot", shot, path],
                                   capture_output=True, text=True, timeout=DETECTOR_TIMEOUT,
                                   stdin=subprocess.DEVNULL, env=env)
            except subprocess.TimeoutExpired:
                failures.append((rel, "timed out after %ds" % DETECTOR_TIMEOUT, ""))
                continue
            if r.returncode != 0:
                failures.append((rel, "exit %d" % r.returncode,
                                 (r.stdout[-400:] + "\n" + r.stderr[-1200:])))
            else:
                print("ok: " + rel)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    after = tracked_state()
    if after != before:
        failures.append(("<repository>", "a demo changed the source tree", before + "\n->\n" + after))
    if ran == 0:
        failures.append(("<none>", "no demo scripts found", ""))
    if failures:
        print("FAIL: %d script(s) broke:" % len(failures))
        for rel, why, detail in failures:
            print("  %s: %s" % (rel, why))
            if detail:
                print("    " + detail.strip().replace("\n", "\n    "))
        sys.exit(1)
    print("PASS: %d demo scripts ran their setup" % ran)
    sys.exit(0)


main()
