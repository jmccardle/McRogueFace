#!/usr/bin/env python3
"""
Generate a rendered preview PNG for every documentation snippet.

Each snippet in tests/snippets/ is a display script that builds a scene (see
_harness.py). This tool captures what that scene looks like, so the docs site can show
the rendered result next to the code. The images are a VISUAL-REGRESSION ORACLE: they
are deterministic, so a changed image means the snippet's behaviour changed and wants
review -- see Gitea #381.

    python3 tools/generate_snippet_shots.py            # capture all
    python3 tools/generate_snippet_shots.py 086 224    # capture a subset (by number)
    python3 tools/generate_snippet_shots.py --out DIR -j 8   # elsewhere, 8 at a time

--out writes the images to DIR instead of snippet-shots/; tools/shot_diff.py compares two
such directories pixel by pixel (the desktop pixel gate of #755, workflow in its docstring).

ENVIRONMENT. The pixels depend on the Mesa rasterizer: shots must come from llvmpipe, Mesa's
default software GL. Under GALLIUM_DRIVER=softpipe (the slow reference rasterizer) about 168
of 358 shots differ from an llvmpipe capture, 2D ones by one level in a channel and 3D ones
(Viewport3D) by up to ~190 levels on edge pixels. Xvfb depth (16/24/30), -noreset, screen
size, LIBGL_ALWAYS_SOFTWARE, LP_NUM_THREADS and LP_NATIVE_VECTOR_WIDTH made no difference.
So this tool starts its own Xvfb (1280x1024x24 -noreset, a free display number, stopped at
exit), runs the engine with DISPLAY pointing at it and GALLIUM_DRIVER=llvmpipe, and ignores
any DISPLAY or GALLIUM_DRIVER it inherits; wrapping it in xvfb-run is harmless but
unnecessary:

    python3 tools/generate_snippet_shots.py -j 8 --out <empty dir>

For each snippet it runs a THREE-stage --exec chain in headless mode:

    _seed.py  ->  <snippet>.py  ->  _screenshot.py

_seed.py seeds the interpreter RNG before the snippet draws (procedural snippets draw
at import); _screenshot.py advances a few frames and saves the PNG. Output lands in a
gitignored SHOT_DIR -- the images belong in the doc-site repo, not this one; the site
build pulls them from here.

CAPTURE MODEL
Every snippet defaults to a static capture: step a few frames, then screenshot -- correct
for the ~180 snippets whose visual is fully drawn at load. Snippets driven by .animate()
are handled automatically by _screenshot.py: it reads mcrfpy.animations and captures at
60% of the longest animation's duration, so no per-snippet entry is needed for those.
The remaining exceptions live in OVERRIDES below:
  * noshot=True   -- no meaningful single frame (API/audio/text-only demos); skip.
  * setup_steps=N -- needs more static frames than default (e.g. a first timer fire that
                     fills a caption at t>=0.1s).
  * shot_at=SECS  -- explicit capture time, for effects the animation list can't see:
                     timer-driven pulses/flashes (Timers, not .animate()) and fades whose
                     60%-of-duration frame is nearly blank.
Scripted interaction (action) is a later phase; snippets needing it get whichever of the
above applies for now.
"""

import argparse
import concurrent.futures
import os
import subprocess
import sys
import threading

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import snippet_run  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SNIPPET_DIR = os.path.join(ROOT, "tests", "snippets")
BUILD_DIR = os.path.abspath(os.environ.get("MCRF_BUILD_DIR", os.path.join(ROOT, "build")))
MCROGUEFACE = os.path.join(BUILD_DIR, "mcrogueface")
SEED = os.path.join(SNIPPET_DIR, "_seed.py")
SCREENSHOT = os.path.join(SNIPPET_DIR, "_screenshot.py")
SHOT_DIR = os.path.join(ROOT, "snippet-shots")  # replaced by --out

# A private working directory per worker thread (the engine writes into its cwd; see
# tools/snippet_run.py), so parallel runs never share one.
_worker = threading.local()


def worker_scratch():
    if not hasattr(_worker, "scratch"):
        _worker.scratch = snippet_run.scratch_cwd(BUILD_DIR, "mcrf-shots-")
    return _worker.scratch

DEFAULT_SETUP_STEPS = 3
TIMEOUT = 30

# Per-snippet capture overrides, keyed by the snippet's numeric prefix. Anything not
# listed here uses the STATIC default (setup_steps=3, capture). Grounded in the
# 4-agent taxonomy audit on #381.
OVERRIDES = {
    # noshot: no meaningful single-frame visual (opt-out)
    142: {"noshot": True},   # scene-switch API demo, one default frame
    161: {"noshot": True},   # dijkstra heightmap: scalar value print
    225: {"noshot": True},   # BSP traversal: status caption only
    226: {"noshot": True},   # BSP adjacency: status caption only
    251: {"noshot": True},   # mcrfpy.mouse state text
    253: {"noshot": True},   # audio demo, no visual
    254: {"noshot": True},   # NoiseSource numbers printed to a caption
    255: {"noshot": True},   # NoiseSource size printed to a caption
    265: {"noshot": True},   # BSP traversal: status caption only
    268: {"noshot": True},   # Window API demo, calls window.screenshot()
    # setup_steps: a first timer fire (>=0.1s) fills a caption that is otherwise
    # placeholder text at the default 3 steps (~0.048s).
    85:  {"setup_steps": 12},  # entity_visibility status caption
    91:  {"setup_steps": 12},  # metrics_display labels
    # shot_at: timer-driven effects (not in mcrfpy.animations, so auto-derivation can't
    # see them) and fade-to-invisible animations whose 60% frame is nearly blank.
    46:  {"shot_at": 1.6},   # timer ticker -- past a few 500ms fires
    47:  {"shot_at": 2.3},   # timer once=True at 2000ms -- show the fired state
    75:  {"shot_at": 3.5},   # message log Timer 1000ms -- accumulate a few lines
    79:  {"shot_at": 0.5},   # pulse Timer 50ms -- a representative phase
    129: {"shot_at": 1.0},   # Scene.update orbiter (not .animate) -- offset visible
    132: {"shot_at": 0.75},  # color pulse peak
    133: {"shot_at": 0.75},
    134: {"shot_at": 0.75},
    135: {"shot_at": 0.75},
    136: {"shot_at": 0.75},
    137: {"shot_at": 0.1},   # damage flash -- flash-on frame
    138: {"shot_at": 0.1},
    139: {"shot_at": 0.1},
    227: {"shot_at": 0.4},   # caption fade-out (2.0s) -- early, before it vanishes
}


def snippet_paths():
    names = sorted(
        n for n in os.listdir(SNIPPET_DIR)
        if n.endswith(".py") and not n.startswith("_")
    )
    return [os.path.join(SNIPPET_DIR, n) for n in names]


def number_of(name):
    """Leading integer of a snippet filename, or None."""
    head = os.path.basename(name).split("_", 1)[0]
    return int(head) if head.isdigit() else None


def capture(path, env_base):
    """Run one snippet through the seed->snippet->screenshot chain."""
    num = number_of(path)
    cfg = OVERRIDES.get(num, {})
    if cfg.get("noshot"):
        return "skip", "noshot"

    base = os.path.basename(path)[:-3]  # drop .py
    out = os.path.join(SHOT_DIR, base + ".png")
    env = env_base.copy()
    env["MCRF_SHOT_OUT"] = out
    env["MCRF_SHOT_SETUP_STEPS"] = str(cfg.get("setup_steps", DEFAULT_SETUP_STEPS))
    if "shot_at" in cfg:
        env["MCRF_SHOT_AT"] = str(cfg["shot_at"])

    try:
        proc = subprocess.run(
            [MCROGUEFACE, "--headless",
             "--exec", SEED, "--exec", path, "--exec", SCREENSHOT],
            capture_output=True, text=True, timeout=TIMEOUT, cwd=worker_scratch(), env=env,
        )
    except subprocess.TimeoutExpired:
        return "fail", "timeout"

    log = proc.stdout + proc.stderr
    if "SHOT_OK" in log and os.path.exists(out):
        return "ok", out
    if "Traceback (most recent call last)" in log:
        last = [l for l in log.strip().splitlines() if l.strip()]
        return "fail", last[-1][:120] if last else "traceback"
    if "SHOT_FAIL" in log:
        line = next((l for l in log.splitlines() if "SHOT_FAIL" in l), "")
        return "fail", line.split("SHOT_FAIL:", 1)[-1].strip()[:120]
    if "SNIPPET_FAIL" in log:
        return "fail", "snippet raised before capture"
    return "fail", f"no SHOT_OK (exit {proc.returncode})"


def start_xvfb():
    """Start a private Xvfb with fixed settings; return (process, display name).

    The fixed server, not whatever DISPLAY the caller has, is what keeps captures
    comparable. Xvfb picks a free display number itself and reports it on -displayfd.
    """
    rfd, wfd = os.pipe()
    try:
        proc = subprocess.Popen(
            ["Xvfb", "-displayfd", str(wfd), "-screen", "0", "1280x1024x24", "-noreset"],
            pass_fds=(wfd,), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    except FileNotFoundError:
        sys.exit("generate_snippet_shots: Xvfb not found (install xvfb)")
    finally:
        os.close(wfd)
    with os.fdopen(rfd) as f:
        number = f.readline().strip()
    if not number.isdigit():
        proc.kill()
        sys.exit("generate_snippet_shots: Xvfb did not start")
    return proc, ":" + number


def main():
    global SHOT_DIR
    ap = argparse.ArgumentParser(description="Generate snippet preview screenshots.")
    ap.add_argument("only", nargs="*",
                    help="capture only these snippet numbers (e.g. 086 224)")
    ap.add_argument("--out", metavar="DIR", default=SHOT_DIR,
                    help="directory to write the PNGs to (default: snippet-shots/)")
    ap.add_argument("-j", "--jobs", type=int, default=1,
                    help="snippets to capture at once (default 1)")
    args = ap.parse_args()
    if args.jobs < 1:
        sys.exit(f"-j must be at least 1, not {args.jobs}")

    # Validate the request before anything else: a typo'd number must not look like
    # "0 captured, 0 failed".
    wanted = None
    if args.only:
        for x in args.only:
            if not x.isdigit():
                sys.exit(f"{x!r} is not a snippet number")
        wanted = {int(x) for x in args.only}
        known = {number_of(p) for p in snippet_paths()}
        unknown = sorted(wanted - known)
        if unknown:
            sys.exit(f"no snippet numbered {', '.join(str(n) for n in unknown)} in {SNIPPET_DIR}")

    if not os.path.exists(MCROGUEFACE):
        sys.exit(f"engine not built: {MCROGUEFACE} (run `make` first, or set MCRF_BUILD_DIR)")
    SHOT_DIR = os.path.abspath(args.out)
    os.makedirs(SHOT_DIR, exist_ok=True)
    xvfb, display = start_xvfb()
    try:
        run(args, wanted, display)
    finally:
        xvfb.terminate()
        xvfb.wait()


def run(args, wanted, display):
    env_base = os.environ.copy()
    env_base["DISPLAY"] = display
    env_base["GALLIUM_DRIVER"] = "llvmpipe"
    env_base.pop("LIBGL_ALWAYS_SOFTWARE", None)
    lib = os.path.join(BUILD_DIR, "lib")
    env_base["LD_LIBRARY_PATH"] = os.pathsep.join(
        p for p in (lib, env_base.get("LD_LIBRARY_PATH", "")) if p
    )

    paths = [p for p in snippet_paths()
             if wanted is None or number_of(p) in wanted]

    captured, skipped, failed = 0, 0, []
    with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
        results = list(pool.map(lambda p: capture(p, env_base), paths))
    for path, (status, detail) in zip(paths, results):
        name = os.path.basename(path)
        if status == "ok":
            captured += 1
        elif status == "skip":
            skipped += 1
        else:
            failed.append((name, detail))
            print(f"  FAIL {name}: {detail}")

    print(f"\nsnippet-shots: {captured} captured, {skipped} skipped (noshot), "
          f"{len(failed)} failed -> {SHOT_DIR}")
    if wanted is not None and captured < len(wanted):
        # A snippet listed in OVERRIDES as noshot is skipped, and asking for it by number
        # is asking for something that cannot be produced.
        print(f"requested {len(wanted)} snippet(s), captured {captured}")
        sys.exit(1)
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
