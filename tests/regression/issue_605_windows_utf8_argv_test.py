"""#605: on Windows, non-ASCII command-line arguments reached sys.argv garbled.

Since #603 the arguments go to Python as bytes decoded as UTF-8, but on Windows main()'s
char** argv is in the legacy (ANSI) code page: under Wine's default 1252, `é` arrived as
the byte 0xE9 (sys.argv got '\\udce9') and `日本語` as '???'. main() now reads the command
line as UTF-16 (GetCommandLineW + CommandLineToArgvW) and converts it to UTF-8.

Run by the suite (Linux engine), this runs issue_603_non_ascii_argv_test.py's argv cases
through `wine build-windows/mcrogueface.exe`. Wine is given a UTF-8 locale so that it turns
the Linux argument bytes into the right UTF-16 command line.

Inputs outside git (EXTERNAL_INPUTS in run_tests.py): build-windows/mcrogueface.exe (`make
windows`) and wine. The runner reports SKIP where the build is absent.
"""
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
EXE_DIR = os.path.join(ROOT, "build-windows")
MARKER = "ARGV605 "
WORDS = ["é", "日本語", "\N{SNAKE}", "plain"]
TIMEOUT = 150 * float(os.environ.get("MCRF_TIMEOUT_MULTIPLIER", "1"))
failures = []


def fail(msg):
    print("FAIL: " + msg)
    sys.exit(1)


def check(cond, msg, detail=""):
    print(("  ok: " if cond else "FAIL: ") + msg + ("" if cond else detail))
    if not cond:
        failures.append(msg)


if not os.path.isfile(os.path.join(EXE_DIR, "mcrogueface.exe")):
    fail("build-windows/mcrogueface.exe not found; run `make windows` from the project root")
if shutil.which("wine") is None:
    fail("wine not found; it runs the Windows build")

env = os.environ.copy()
for var in ("PYTHONPATH", "PYTHONHOME", "PYTHONSTARTUP", "LANGUAGE"):
    env.pop(var, None)
env.update(WINEDEBUG="-all", ALSOFT_DRIVERS="null", SDL_AUDIO_DRIVER="dummy", LANG="C.UTF-8", LC_ALL="C.UTF-8")


def expect_argv(label, args, expected):
    try:
        r = subprocess.run(["wine", "mcrogueface.exe"] + args, cwd=EXE_DIR, env=env,
                           capture_output=True, timeout=TIMEOUT, stdin=subprocess.DEVNULL)
    except subprocess.TimeoutExpired:
        check(False, "%s: hung" % label)
        return
    out = r.stdout.decode("utf-8", "replace")
    detail = "\n--- stdout:\n" + out[-600:] + "\n--- stderr:\n" + r.stderr.decode("utf-8", "replace")[-600:]
    got = [l[len(MARKER):] for l in out.splitlines() if l.startswith(MARKER)]
    check(r.returncode == 0, "%s: exit 0 (got %d)" % (label, r.returncode), detail)
    check(got == [ascii(expected)], "%s: sys.argv[1:] == %s (got %s)" % (label, ascii(expected), got), detail)


with tempfile.TemporaryDirectory(dir=os.getcwd()) as tmp:
    probe = os.path.join(os.path.realpath(tmp), "argv_probe605.py")
    with open(probe, "w", encoding="utf-8") as f:
        f.write("import sys\nprint(%r + ascii(sys.argv[1:]), flush=True)\nsys.exit(0)\n" % MARKER)

    expect_argv("script form", ["--headless", probe, *WORDS], WORDS)
    expect_argv("--exec -- args", ["--headless", "--exec", probe, "--", *WORDS], WORDS)
    expect_argv("--exec -- /bin/sh -c", ["--headless", "--exec", probe, "--", "/bin/sh", "-c", "echo é"],
                ["/bin/sh", "-c", "echo é"])
    # the command text itself is an argument too
    code = "import sys; print(%r + ascii(sys.argv[1:] + ['é']), flush=True); sys.exit(0)" % MARKER
    expect_argv("-c, non-ASCII command and arguments", ["-c", code, *WORDS], [*WORDS, "é"])

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
