#!/usr/bin/env python3
"""
shot_diff.py -- compare two directories of snippet shots pixel by pixel (#755).

    python3 tools/shot_diff.py BASE_DIR TIP_DIR [--diff-dir DIR]

Every PNG in either directory is compared by decoded RGBA pixels. For each image that
differs it prints the number of differing pixels, the largest per-channel delta, and
writes a diff image to --diff-dir (default: TIP_DIR/../<TIP_DIR name>-diff): the base
image greyed out, with every differing pixel drawn in red (brighter = larger delta). A
size mismatch, or an image that exists on one side only, is a difference too.

Exit status: 0 when both directories hold the same images with identical pixels, 1 when
anything differs, 2 on a usage error.

THE DESKTOP PIXEL GATE (plan for #755, section 5). Every render-waist step must leave
the desktop snippet shots byte-identical (except the steps that keep a ledger):

    # 1. on the step base (a second worktree, or check out the base and build)
    make -j16
    xvfb-run -a -s "-noreset" python3 tools/generate_snippet_shots.py -j 8 --out .claude/scratch/shots-base
    # 2. on the step tip
    make -j16
    xvfb-run -a -s "-noreset" python3 tools/generate_snippet_shots.py -j 8 --out .claude/scratch/shots-tip
    # 3. compare
    python3 tools/shot_diff.py .claude/scratch/shots-base .claude/scratch/shots-tip

The captures must come from Mesa's llvmpipe rasterizer (GALLIUM_DRIVER=softpipe differs
from it in about half the shots, by up to ~190 levels in 3D); generate_snippet_shots.py
starts its own Xvfb (1280x1024x24 -noreset) and forces llvmpipe, so the command above gives
the same pixels wherever it runs. Xvfb depth, -noreset and -j do not matter.

Use an empty --out directory for each capture: the generator overwrites but never deletes,
so an old directory can hold an image of a snippet that no longer produces one.
generate_snippet_shots.py reads the engine from build/ (or MCRF_BUILD_DIR), so a base
build in another worktree can be captured without rebuilding this one:

    MCRF_BUILD_DIR=/path/to/base-worktree/build python3 tools/generate_snippet_shots.py --out ...

Some snippets are not deterministic run to run; capture twice on the same build and diff
to see which (the S0 report on #755 lists them as of the milestone base).
"""

import argparse
import os
import sys

try:
    import numpy as np
    from PIL import Image
except ImportError:
    print("shot_diff.py: needs Pillow and numpy (python3 -m pip install pillow numpy)", file=sys.stderr)
    sys.exit(2)


def load(path):
    return np.asarray(Image.open(path).convert("RGBA"), dtype=np.int16)


def diff_image(a, mask, delta):
    """The base image greyed to a third of its brightness, differing pixels red."""
    grey = (a[:, :, :3].mean(axis=2) / 3).astype(np.uint8)
    out = np.stack([grey, grey, grey], axis=2)
    red = (128 + delta.astype(np.int32) * 127 // 255).clip(0, 255).astype(np.uint8)
    out[mask] = 0
    out[mask, 0] = red[mask]
    return Image.fromarray(out, "RGB")


def compare(base_dir, tip_dir, diff_dir):
    base = {n for n in os.listdir(base_dir) if n.endswith(".png")}
    tip = {n for n in os.listdir(tip_dir) if n.endswith(".png")}
    problems = 0
    for name in sorted(base - tip):
        print(f"ONLY-BASE {name}")
        problems += 1
    for name in sorted(tip - base):
        print(f"ONLY-TIP  {name}")
        problems += 1
    same = 0
    for name in sorted(base & tip):
        a = load(os.path.join(base_dir, name))
        b = load(os.path.join(tip_dir, name))
        if a.shape != b.shape:
            print(f"SIZE      {name}: {a.shape[1]}x{a.shape[0]} -> {b.shape[1]}x{b.shape[0]}")
            problems += 1
            continue
        delta = np.abs(a - b).max(axis=2)
        mask = delta > 0
        count = int(mask.sum())
        if count == 0:
            same += 1
            continue
        problems += 1
        os.makedirs(diff_dir, exist_ok=True)
        out = os.path.join(diff_dir, name)
        diff_image(a, mask, delta).save(out)
        total = mask.size
        print(f"DIFF      {name}: {count} px ({100.0 * count / total:.3f}%), "
              f"max channel delta {int(delta.max())} -> {out}")
    print(f"\nshot_diff: {same} identical, {problems} different "
          f"({len(base)} base, {len(tip)} tip)")
    return problems


def main():
    ap = argparse.ArgumentParser(description="Compare two directories of snippet shots.")
    ap.add_argument("base", help="directory of base PNGs")
    ap.add_argument("tip", help="directory of tip PNGs")
    ap.add_argument("--diff-dir", help="where to write diff images "
                    "(default: <tip>-diff next to the tip directory)")
    args = ap.parse_args()
    for d in (args.base, args.tip):
        if not os.path.isdir(d):
            print(f"shot_diff.py: not a directory: {d}", file=sys.stderr)
            sys.exit(2)
    diff_dir = args.diff_dir or os.path.abspath(args.tip).rstrip(os.sep) + "-diff"
    sys.exit(1 if compare(args.base, args.tip, diff_dir) else 0)


if __name__ == "__main__":
    main()
