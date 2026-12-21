#!/usr/bin/env python3
"""#388 / #347 - Web-vs-desktop snippet diff: a TRIAGE tool, not a pixel gate.

Renders every snippet in tests/snippets/ in a web build inside headless Chromium, at the
same simulated time and in the same state as the desktop shot of that snippet, and compares
the two images. The desktop shot gate (tools/generate_snippet_shots.py + tools/shot_diff.py)
stays byte-exact; this tool only sorts the web build's differences so they can be triaged.

    .venv-wasmtest/bin/python tests/wasm/snippet_diff.py \\
        --build-dir build-playground-sdl3 --desktop-build build-sdl3      # whole corpus
    ... --oracle DIR 14 124                                               # a subset, given shots

THE ORACLE is a desktop render, and it is always named: either --oracle DIR (PNGs from
tools/generate_snippet_shots.py, e.g. `make sdl3-shots`' build-sdl3/shots/core) or
--desktop-build DIR (this tool runs generate_snippet_shots.py on that build into
<out>/oracle first). There is no default: a stale checked-in or left-over directory must not
be able to stand in for it. Compare like with like: an SDL3 web build against an SDL3 desktop
build.

DETERMINISTIC CAPTURE. The desktop shot runs _seed.py, the snippet and _screenshot.py, which
steps the simulation clock N times by 0.016 s (N from _screenshot.py's resolve_steps and the
OVERRIDES of generate_snippet_shots.py) and calls automation.screenshot(). A web build has no
simulation clock (mcrfpy.step() is a no-op in a windowed engine): its timers and animations
run on the wall clock, read through performance.now(). So the page gets a virtual clock and
a frame gate, both host-side (an init script and a hook on Emscripten's main loop; no engine
or build change):
  - performance.now() returns a virtual time while the gate is shut; Emscripten's
    clock_gettime(CLOCK_MONOTONIC), and so the engine's mcrf::Clock, read it;
  - a MainLoop.preMainLoop hook skips every frame unless the harness lets one through, and
    each one it lets through first moves the virtual time on by exactly 16 ms.
Per snippet, in a fresh page whose /scripts/game.py is emptied before main() runs (a desktop
--exec run starts no default script, so the snippet starts from the bootstrap scene): boot;
shut the gate; run two primer frames (so the engine's
frameTime, measured between frame ends, is exactly 0.016 s from then on); seed the RNG as
_seed.py does; run the snippet; resolve N exactly as _screenshot.py does; let N frames
through; call automation.screenshot() (outside a frame, as on desktop: it draws the scene
into an offscreen target, never reading the canvas) and read the PNG out of the in-memory
file system. A timer created by the snippet at virtual time T fires in the frame at T+16k
exactly when the desktop's fires at step k, and every animation advances 0.016 s per frame.

What still differs by construction: a web frame also handles input and draws, and a desktop
step() does neither. It shows where a snippet depends on drawing: a grid without a texture
takes one at its first draw (#453), and get_metrics() counts draws and real frames. Timers
see the same times relative to the snippet's start (whole 16 ms steps), but their absolute
`runtime` differs (the desktop simulation clock starts at 0, the page's has run since boot).

CATEGORIES (max absolute difference of any channel of any pixel, RGBA):
  identical  0                 byte-identical pixels
  match      1                 John's rule (2026-12-21): blend rounding between GL
                               implementations, counted as the same image
  small      2..8              triage: edge / rounding classes
  large      > 8, or a size mismatch
  web-failed the desktop shot exists, but the web page raised, stopped, or wrote no image
  skipped    no desktop shot for the snippet (noshot in OVERRIDES, or the desktop failed);
             each listed with its reason, never silently

EXIT STATUS. 2: setup or harness error (no build, no oracle, browser failure). 1: a snippet
the desktop captures failed on the web (web-failed) -- that is a broken snippet on the web,
not a pixel judgement -- or a "large" that KNOWN_LARGE does not explain. 0 otherwise: small
and explained large differences are reported for triage and never fail the run. A KNOWN_LARGE
entry that no longer comes out large is reported as stale (delete it), without failing.

Outputs in --out (default <build-dir>/snippet-diff/): web/<stem>.png (every web capture),
diff/<stem>.png (|web - desktop| per channel, x32, for every non-identical snippet),
report.txt and report.json.
"""
import argparse
import base64
import json
import os
import subprocess
import sys
from pathlib import Path

try:
    import numpy as np
    from PIL import Image
except ImportError:
    print("error: Pillow + numpy required. Run 'make test-wasm-setup'.", file=sys.stderr)
    sys.exit(2)

HERE = Path(__file__).resolve().parent
REPO_ROOT = HERE.parents[1]
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(REPO_ROOT / "tools"))
from run_wasm_tests import _Server, _free_port, rp, wait_runtime_ready  # noqa: E402
import generate_snippet_shots as shots  # noqa: E402  (OVERRIDES, DEFAULT_SETUP_STEPS)

SNIPPET_DIR = REPO_ROOT / "tests" / "snippets"
SEED_SCRIPT = SNIPPET_DIR / "_seed.py"
FRAME_MS = 16          # _screenshot.py's DT = 0.016, as integer milliseconds
PRIMER_FRAMES = 2
WEB_SHOT = "/tmp/snippet_diff_shot.png"

MATCH_MAX = 1          # John, 2026-12-21: <= 1/255 per channel is the same image
SMALL_MAX = 8

# Large differences whose cause is demonstrated (test/web-snippet-triage, #347 #388; measured
# against llvmpipe desktop shots with Chromium 159's WebGL on ANGLE/SwiftShader). A large result
# not listed here fails the run; an entry here that is no longer large is reported as stale.
#
# PRECISION: an edge, or a NEAREST texel boundary, through (or within rounding of) a pixel
# centre. The two GL implementations interpolate and break ties differently, so isolated
# pixels on edges and texel seams take the other side's colour. Shown by perturbing the scene
# by 0.0003 (zoom, scale) on both sides: 082 and 406 become identical, 027 drops from 1173 to
# 192 px, 271 from 69440 to 990, 258 from 12 to 4; rotations and circle centres move the
# pixels without removing them (014: 39 -> 31 px, 124: 87 -> 180). Not an engine defect.
PRECISION = "rasterizer precision at pixel centres (edges / NEAREST texel seams)"
PRECISION_3D = ("rasterizer precision in the 3D target: isolated silhouette and texel-seam "
                "pixels (2x2 blocks, the target is drawn at half size); 530's PS1 colour "
                "quantization steps values that sit on a level boundary")
KNOWN_LARGE = {
    "014_frame_rotation": PRECISION + ": rotated frame edges",
    "027_grid_zoom": PRECISION + ": fractional grid zoom (0.5, 1.5)",
    "082_game_minimap": PRECISION + ": grid zoom 0.7 (identical at 0.7003)",
    "124_sprite_rotation": PRECISION + ": rotated sprites",
    "222_Arc_1": PRECISION + ": arc outline vertices",
    "223_Arc_2": PRECISION + ": arc outline vertices",
    "228_Circle_1": PRECISION + ": circle outline vertices",
    "229_Circle_2": PRECISION + ": circle outline vertices",
    "258_Sprite": PRECISION + ": sprite scale_y 1.5",
    "271_part_02_tiles_collision_1": PRECISION + ": grid zoom 1.5",
    "272_part_02_tiles_collision_2": PRECISION + ": grid zoom 1.5",
    "406_grid_multi_layer_5": PRECISION + ": grid zoom 2.5 (identical at 2.5003)",
    "521_3d_fog_and_clip": PRECISION_3D,
    "524_3d_gltf": PRECISION_3D,
    "528_3d_billboards": PRECISION_3D,
    "530_3d_ps1_look": PRECISION_3D,
    "531_3d_moving_parts": PRECISION_3D,
    # The snippet, not the backend: timers due in one frame fire in name order (GameEngine's
    # std::map), and this snippet names its ring timers with id(), so which ring writes a shared
    # cell last depends on object addresses, which differ between the two interpreters. With
    # names from the ring's first cell both sides are identical. Candidate issue.
    "136_effects_color_pulse_5": "timer names from id(): same-frame firing order is name order",
    # By construction: a grid with no texture takes default_texture and 16 px cells when it is
    # first DRAWN (#453). Every web frame draws; a desktop step() never does, so on the desktop
    # center_camera((25, 25)) and the center animation ran with 1 px cells and the shot is an
    # empty grid. Drawing after every desktop step reproduces the web image byte for byte.
    "434_rendering_and_visuals_7": "first draw assigns the grid's texture (#453): web frames draw",
    # By construction: get_metrics() on the web counts the draw each frame makes (draw_calls,
    # visible_elements; a desktop step() draws nothing) and its fps averages the page's real
    # frames from before the snippet ran.
    "091_metrics_display": "get_metrics(): web frames draw, and fps includes the page's boot frames",
}

# The desktop shot runs the snippet with no default script (an --exec run never runs
# scripts/game.py), so the engine sits on its bootstrap scene when the snippet starts. The page
# would run /scripts/game.py first, and the snippet would start from that script's scene (a
# transition then fades from it instead of cutting, and current_scene reports it meanwhile).
# So, as run_wasm_tests.RUNTIME_READY_INIT_SCRIPT does, a setter on window.Module wraps the
# shell's onRuntimeInitialized, which runs after the preloaded files are in place and before
# main(): it empties /scripts/game.py, then raises window.__mcrfRuntimeReady.
BOOT_INIT_SCRIPT = r"""
(() => {
  let mod;
  Object.defineProperty(window, 'Module', {
    configurable: true,
    get() { return mod; },
    set(v) {
      mod = v;
      const prev = v.onRuntimeInitialized;
      v.onRuntimeInitialized = function () {
        const p = '/scripts/game.py';
        if (!v.FS.analyzePath(p).exists) {
          window.__mcrfBootError = p + ' is not in the page';
        } else {
          v.FS.writeFile(p, '# snippet_diff.py: no default script, as a desktop --exec run\n');
        }
        const r = prev ? prev.apply(this, arguments) : undefined;
        window.__mcrfRuntimeReady = true;
        return r;
      };
    },
  });
})();
"""

# The virtual clock and the frame gate (see the module docstring). Installed before any page
# script runs; the gate is attached to Emscripten's MainLoop once the runtime is up.
CLOCK_INIT_SCRIPT = r"""
(() => {
  const realNow = performance.now.bind(performance);
  const g = window.__mcrfGate = { shut: false, now: 0, allow: 0, frames: 0, attached: false };
  performance.now = function () { return g.shut ? g.now : realNow(); };
  g.attach = function () {
    if (g.attached) return true;
    if (typeof MainLoop === 'undefined') return false;
    MainLoop.preMainLoop.push(() => {
      if (!g.shut) return true;
      if (g.allow <= 0) return false;      // skip this frame; the scheduler keeps running
      g.allow -= 1;
      g.now += %d;
      return true;
    });
    MainLoop.postMainLoop.push(() => { g.frames += 1; });
    g.attached = true;
    return true;
  };
  g.close = function () {                  // continuous: the virtual time starts at "now"
    g.now = Math.ceil(realNow());
    g.shut = true;
  };
})();
""" % FRAME_MS

# _screenshot.py's resolve_steps(), evaluated in the page after the snippet has run. It must
# stay the same formula; the desktop counterpart is tests/snippets/_screenshot.py.
RESOLVE_STEPS = """
import mcrfpy as _m
def _resolve(at, setup, fraction=0.6, dt=0.016):
    if at is not None:
        return max(1, round(float(at) / dt))
    d = [a.duration for a in _m.animations if not a.is_complete]
    if d:
        return max(1, round(fraction * max(d) / dt))
    return int(setup)
print('STEPS', _resolve(%r, %r))
"""

TRACEBACK = "Traceback (most recent call last)"


def snippet_paths(nums):
    want = set(nums) if nums else None
    out = []
    for p in sorted(SNIPPET_DIR.glob("*.py")):
        if p.name.startswith("_"):
            continue
        n = shots.number_of(p.name)
        if n is None:
            continue
        if want is None or n in want:
            out.append((n, p))
    if want:
        missing = sorted(want - {n for n, _ in out})
        if missing:
            raise SystemExit(f"error: no snippet numbered {', '.join(map(str, missing))}")
    return out


def make_oracle(desktop_build, out_dir, nums, jobs):
    """Run generate_snippet_shots.py on a desktop build into out_dir; return the dir."""
    exe = Path(desktop_build) / "mcrogueface"
    if not exe.exists():
        raise SystemExit(f"error: {exe} not found (build it first)")
    out_dir.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, MCRF_BUILD_DIR=str(Path(desktop_build).resolve()))
    cmd = [sys.executable, str(REPO_ROOT / "tools" / "generate_snippet_shots.py"),
           "-j", str(jobs), "--out", str(out_dir)] + [str(n) for n in nums]
    print(f"oracle: {' '.join(cmd)}  (MCRF_BUILD_DIR={env['MCRF_BUILD_DIR']})", flush=True)
    # A snippet the desktop fails is reported below as "no desktop shot"; it is not a reason
    # to stop here, so the exit status is not checked. Its output is shown.
    subprocess.run(cmd, env=env)
    return out_dir


def compare(web_png, oracle_png):
    a = np.asarray(Image.open(web_png).convert("RGBA"), dtype=np.int16)
    b = np.asarray(Image.open(oracle_png).convert("RGBA"), dtype=np.int16)
    if a.shape != b.shape:
        return {"size": f"web {a.shape[1]}x{a.shape[0]} vs desktop {b.shape[1]}x{b.shape[0]}"}, None
    d = np.abs(a - b)
    per_px = d.max(axis=2)
    stats = {
        "max": int(per_px.max()),
        "pixels": int((per_px > 0).sum()),
        "pixels_over_1": int((per_px > MATCH_MAX).sum()),
        "pixels_over_8": int((per_px > SMALL_MAX).sum()),
    }
    return stats, d


def category(stats):
    if "size" in stats:
        return "large"
    m = stats["max"]
    if m == 0:
        return "identical"
    if m <= MATCH_MAX:
        return "match"
    if m <= SMALL_MAX:
        return "small"
    return "large"


def capture_one(browser, url, path, timeout_ms):
    """Run one snippet on the web at the desktop shot's simulated time. Returns
    (png_bytes, steps, None) or (None, steps, reason)."""
    num = shots.number_of(path.name)
    cfg = shots.OVERRIDES.get(num, {})
    page = browser.new_page()
    console = []
    page.on("console", lambda m: console.append(m.text))
    page.on("pageerror", lambda e: console.append(f"pageerror: {e}"))
    page.add_init_script(BOOT_INIT_SCRIPT)
    page.add_init_script(CLOCK_INIT_SCRIPT)
    steps = None
    try:
        page.goto(url, wait_until="load", timeout=timeout_ms)
        wait_runtime_ready(page, timeout_ms)
        boot_error = page.evaluate("() => window.__mcrfBootError || null")
        if boot_error:
            raise RuntimeError(boot_error)
        page.wait_for_function("() => window.__mcrfGate.attach()", timeout=timeout_ms)
        page.wait_for_function("() => window.__mcrfGate.frames >= 2", timeout=timeout_ms)

        def frames(n):
            target = page.evaluate("(n) => { const g = window.__mcrfGate;"
                                   " g.allow += n; return g.frames + n; }", n)
            try:
                page.wait_for_function("(t) => window.__mcrfGate.frames >= t", arg=target,
                                       timeout=timeout_ms, polling=5)
            except Exception:
                running = rp(page, "import mcrfpy; print('alive')").strip()
                raise RuntimeError(f"the main loop stopped after "
                                   f"{page.evaluate('() => window.__mcrfGate.frames')} frames "
                                   f"(python: {running!r}); console: "
                                   + " | ".join(c.strip()[:200] for c in console[-6:]))

        page.evaluate("() => window.__mcrfGate.close()")
        frames(PRIMER_FRAMES)

        out = rp(page, SEED_SCRIPT.read_text())
        if TRACEBACK in out:
            return None, None, f"_seed.py raised: {out.strip().splitlines()[-1][:120]}"
        out = rp(page, path.read_text())
        if TRACEBACK in out or out.lstrip().startswith(("  File", "SyntaxError")):
            return None, None, f"snippet raised on web: {out.strip().splitlines()[-1][:160]}"
        out = rp(page, RESOLVE_STEPS % (cfg.get("shot_at"),
                                        cfg.get("setup_steps", shots.DEFAULT_SETUP_STEPS)))
        line = [l for l in out.splitlines() if l.startswith("STEPS ")]
        if not line:
            return None, None, f"could not resolve the step count: {out.strip()[:160]}"
        steps = int(line[0].split()[1])
        frames(steps)

        out = rp(page, "import mcrfpy\nfrom mcrfpy import automation\n"
                       "s = mcrfpy.current_scene\n"
                       "print('SCENE', s is not None and len(s.children) > 0)\n"
                       f"print('SHOT', automation.screenshot({WEB_SHOT!r}))\n")
        if "SCENE True" not in out:
            return None, steps, f"no populated scene after {steps} frames: {out.strip()[:160]}"
        if "SHOT True" not in out:
            return None, steps, f"automation.screenshot() failed: {out.strip()[-160:]}"
        b64 = page.evaluate("""(p) => {
            const b = Module.FS.readFile(p); let s = '';
            for (let i = 0; i < b.length; i += 0x8000)
                s += String.fromCharCode.apply(null, b.subarray(i, i + 0x8000));
            return btoa(s); }""", WEB_SHOT)
        return base64.b64decode(b64), steps, None
    except Exception as e:  # noqa: BLE001 -- reported per snippet, as web-failed
        return None, steps, f"{type(e).__name__}: {str(e).splitlines()[0][:240]}"
    finally:
        page.close()


def run(args):
    build_dir = Path(args.build_dir).resolve()
    if not (build_dir / "mcrogueface.html").exists():
        print(f"error: {build_dir}/mcrogueface.html not found (build the web target first)",
              file=sys.stderr)
        return 2
    out_dir = Path(args.out).resolve() if args.out else build_dir / "snippet-diff"
    corpus = snippet_paths(args.nums)
    if args.desktop_build:
        oracle = make_oracle(args.desktop_build, out_dir / "oracle",
                             [n for n, _ in corpus] if args.nums else [], args.jobs)
    else:
        oracle = Path(args.oracle).resolve()
        if not oracle.is_dir():
            print(f"error: oracle directory {oracle} does not exist", file=sys.stderr)
            return 2
    web_dir, diff_dir = out_dir / "web", out_dir / "diff"
    for d in (web_dir, diff_dir):
        d.mkdir(parents=True, exist_ok=True)
        for f in d.glob("*.png"):
            f.unlink()

    try:
        from playwright.sync_api import sync_playwright
    except ImportError:
        print("error: Playwright required. Run 'make test-wasm-setup'.", file=sys.stderr)
        return 2

    rows = []
    with _Server(build_dir, _free_port()) as srv, sync_playwright() as pw:
        url = f"http://127.0.0.1:{srv.port}/mcrogueface.html"
        browser = pw.chromium.launch(headless=not args.headed)
        renderer = webgl_renderer(browser)
        print(f"browser WebGL renderer: {renderer}", flush=True)
        for i, (num, path) in enumerate(corpus, 1):
            stem = path.stem
            oracle_png = oracle / f"{stem}.png"
            if not oracle_png.exists():
                why = ("noshot in generate_snippet_shots.OVERRIDES"
                       if shots.OVERRIDES.get(num, {}).get("noshot")
                       else "no desktop shot (the desktop capture failed or was not run)")
                rows.append({"stem": stem, "cat": "skipped", "why": why})
                continue
            png, steps, err = capture_one(browser, url, path, args.timeout)
            if err:
                rows.append({"stem": stem, "cat": "web-failed", "why": err, "steps": steps})
                print(f"  [{i}/{len(corpus)}] {stem}: WEB-FAILED {err}", flush=True)
                continue
            (web_dir / f"{stem}.png").write_bytes(png)
            stats, d = compare(web_dir / f"{stem}.png", oracle_png)
            cat = category(stats)
            if d is not None and stats["max"] > 0:
                Image.fromarray(np.clip(d * 32, 0, 255).astype(np.uint8)[:, :, :3], "RGB") \
                    .save(diff_dir / f"{stem}.png")
            rows.append({"stem": stem, "cat": cat, "steps": steps, **stats})
            if args.verbose or cat not in ("identical", "match"):
                print(f"  [{i}/{len(corpus)}] {stem}: {cat} {stats}", flush=True)
        browser.close()

    return report(rows, out_dir, oracle, build_dir, renderer)


def webgl_renderer(browser):
    """The GL implementation the web side draws with: the differences depend on it."""
    page = browser.new_page()
    try:
        return page.evaluate("""() => {
            const gl = document.createElement('canvas').getContext('webgl2');
            if (!gl) return 'no WebGL2';
            const e = gl.getExtension('WEBGL_debug_renderer_info');
            return e ? gl.getParameter(e.UNMASKED_RENDERER_WEBGL) : gl.getParameter(gl.RENDERER);
        }""")
    finally:
        page.close()


def report(rows, out_dir, oracle, build_dir, renderer):
    by = {}
    for r in rows:
        by.setdefault(r["cat"], []).append(r)
    unexplained = [r for r in by.get("large", []) if r["stem"] not in KNOWN_LARGE]
    seen_large = {r["stem"] for r in by.get("large", [])}
    measured = {r["stem"] for r in rows if r["cat"] not in ("skipped", "web-failed")}
    stale = sorted(s for s in KNOWN_LARGE if s in measured and s not in seen_large)

    lines = [f"web {build_dir} vs desktop oracle {oracle}",
             f"web renderer: {renderer}",
             "counts: " + ", ".join(f"{c} {len(by.get(c, []))}" for c in
                                    ("identical", "match", "small", "large", "web-failed",
                                     "skipped"))]
    for cat in ("large", "small"):
        for r in by.get(cat, []):
            note = KNOWN_LARGE.get(r["stem"], "")
            desc = r.get("size") or (f"max {r['max']}, {r['pixels']} px differ, "
                                     f"{r['pixels_over_1']} > 1, {r['pixels_over_8']} > 8")
            lines.append(f"  {cat:5} {r['stem']}: {desc}; steps {r['steps']}"
                         + (f"  [{note}]" if note else ""))
    for r in by.get("web-failed", []):
        lines.append(f"  web-failed {r['stem']}: {r['why']}")
    for r in by.get("skipped", []):
        lines.append(f"  skipped {r['stem']}: {r['why']}")
    if stale:
        lines.append("stale KNOWN_LARGE entries (no longer large; delete them): " + ", ".join(stale))
    if unexplained:
        lines.append("UNEXPLAINED large: " + ", ".join(r["stem"] for r in unexplained))
    text = "\n".join(lines)
    print("\n" + text)
    (out_dir / "report.txt").write_text(text + "\n")
    (out_dir / "report.json").write_text(json.dumps(rows, indent=1) + "\n")
    print(f"\nwritten: {out_dir}/report.txt, web/, diff/")
    return 1 if (by.get("web-failed") or unexplained) else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0],
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("nums", nargs="*", type=int, help="snippet numbers (default: all)")
    ap.add_argument("--build-dir", required=True, help="the web build (mcrogueface.html)")
    src = ap.add_mutually_exclusive_group(required=True)
    src.add_argument("--oracle", help="directory of desktop shots (generate_snippet_shots.py)")
    src.add_argument("--desktop-build", help="desktop build to take the oracle shots with")
    ap.add_argument("-j", "--jobs", type=int, default=6, help="oracle capture jobs (default 6)")
    ap.add_argument("--out", help="output directory (default <build-dir>/snippet-diff)")
    ap.add_argument("--timeout", type=int, default=60000, help="per-step page timeout (ms)")
    ap.add_argument("--headed", action="store_true")
    ap.add_argument("-v", "--verbose", action="store_true")
    args = ap.parse_args()
    try:
        return run(args)
    except SystemExit as e:
        if isinstance(e.code, str):
            print(e.code, file=sys.stderr)
            return 2
        raise


if __name__ == "__main__":
    sys.exit(main())
