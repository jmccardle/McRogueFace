"""Regression test for #603 - a non-ASCII argument broke interpreter startup, then hung.

`mcrogueface --headless script.py é` printed "No module named 'enum'", "Failed to import
mcrfpy module" and "sys.path is not a list", then hung until killed. Two defects:

1. Argument decoding. init_python_with_config() widened each argument byte by byte
   (`std::wstring(arg.begin(), arg.end())`). `char` is signed, so the UTF-8 byte 0xC3
   became the wchar_t 0xFFFFFFC3, which is not a code point: Py_InitializeFromConfig()
   failed half way through, while building sys.argv. Arguments are now decoded by CPython
   itself (UTF-8 mode, surrogateescape for undecodable bytes), as `python3` does.
   `-c` also stopped terminating the option list: an argument after the command became the
   "script path", so `-c code é` gave sys.argv == ['é'] instead of ['-c', 'é'].
2. A failed startup was ignored. Every caller dropped the PyStatus, so the engine ran on
   a half-initialised interpreter: the script form fell into the frame loop and hung,
   `--exec` aborted (PyImport_AppendInittab after a partial init) and some failures
   segfaulted. A failed startup now ends the process at once with a message, status 1.
"""
import os
import subprocess
import sys
import tempfile

failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


engine = os.path.realpath(sys.executable)
env = dict(os.environ, ALSOFT_DRIVERS="null", SDL_AUDIO_DRIVER="dummy", LANG="C", LC_ALL="C")  # C locale: worst case

PROBE = "import sys\nprint('ARGV', ascii(sys.argv), flush=True)\nsys.exit(0)\n"

# Each of these must reach sys.argv unchanged.
WORDS = ["é", "日本語", "\N{SNAKE}", "plain"]


def run(args, timeout=30):
    """Run the engine; bytes in args go through as raw argv bytes."""
    argv = [os.fsencode(engine)] + [a if isinstance(a, bytes) else a.encode("utf-8") for a in args]
    try:
        p = subprocess.run(argv, capture_output=True, timeout=timeout, env=env,
                           cwd=os.path.dirname(engine))
    except subprocess.TimeoutExpired:
        return None, "", ""
    return (p.returncode, p.stdout.decode("utf-8", "replace"),
            p.stderr.decode("utf-8", "replace"))


def argv_line(out):
    for line in out.splitlines():
        if line.startswith("ARGV "):
            return line[5:]
    return None


def expect_argv(label, args, expected):
    rc, out, err = run(args)
    check(rc is not None, f"{label}: exits (no hang)")
    check(rc == 0, f"{label}: exit status 0 (got {rc}); stderr={err[-300:]!r}")
    got = argv_line(out)
    check(got == ascii(expected), f"{label}: sys.argv == {ascii(expected)} (got {got})")


def expect_init_failure(label, args):
    rc, out, err = run(args)
    check(rc is not None, f"{label}: exits promptly instead of hanging")
    check(rc == 1, f"{label}: exit status 1 (got {rc})")
    check("frozen_modules" in err, f"{label}: stderr says what failed; stderr={err[-300:]!r}")
    check(argv_line(out) is None, f"{label}: the script did not run")


with tempfile.TemporaryDirectory() as tmp:
    probe = os.path.join(os.path.realpath(tmp), "argv_probe.py")
    with open(probe, "w", encoding="utf-8") as f:
        f.write(PROBE)

    print("script form")
    expect_argv("headless script", ["--headless", probe, *WORDS], [probe, *WORDS])
    expect_argv("windowed script", [probe, *WORDS], [probe, *WORDS])
    expect_argv("headless script, undecodable byte", ["--headless", probe, b"\xff"],
                [probe, "\udcff"])

    print("--exec form")
    expect_argv("--exec -- args", ["--headless", "--exec", probe, "--", *WORDS], [probe, *WORDS])
    # The TerminalLayer guide's form: everything after `--` is the script's, flags included.
    expect_argv("--exec -- /bin/sh -c", ["--headless", "--exec", probe, "--", "/bin/sh", "-c", "echo é"],
                [probe, "/bin/sh", "-c", "echo é"])

    print("script form with --")
    expect_argv("script -- /bin/sh -c", ["--headless", probe, "--", "/bin/sh", "-c", "echo é"],
                [probe, "--", "/bin/sh", "-c", "echo é"])

    print("-c form")
    code = "import sys; print('ARGV', ascii(sys.argv)); sys.exit(0)"
    expect_argv("-c", ["-c", code, *WORDS], ["-c", *WORDS])
    expect_argv("-c, option-like argument", ["-c", code, "--headless", "-x"], ["-c", "--headless", "-x"])
    expect_argv("-c, undecodable byte", ["-c", code, b"\xff"], ["-c", "\udcff"])

    # A deterministic interpreter-startup failure: CPython rejects this -X value in
    # Py_InitializeFromConfig(). Every startup path must exit 1 promptly.
    print("interpreter startup fails")
    bad = ["-X", "frozen_modules=bogus"]
    expect_init_failure("headless script", ["--headless", *bad, probe])
    expect_init_failure("windowed script", [*bad, probe])
    expect_init_failure("headless --exec", ["--headless", *bad, "--exec", probe])
    expect_init_failure("windowed --exec", [*bad, "--exec", probe])
    expect_init_failure("-c", [*bad, "-c", code])
    expect_init_failure("headless game mode", ["--headless", *bad])
    expect_init_failure("windowed game mode", [*bad])

if failures:
    print(f"FAIL: {len(failures)} check(s) failed")
    sys.exit(1)
print("PASS")
sys.exit(0)
