"""Gate for tools/shot_diff.py, the desktop pixel gate of #755.

Builds two directories of small PNGs (written with zlib, no imaging library needed here)
and checks that the tool calls identical directories identical, and reports a changed
pixel (count and max channel delta, with a diff image), a size change and an image present
on one side only, each with exit status 1. The tool itself runs under the host python3,
as a developer runs it (it needs Pillow and numpy there).
"""
import os
import struct
import subprocess
import sys
import tempfile
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TOOL = os.path.join(ROOT, "tools", "shot_diff.py")

failures = []


def check(cond, msg):
    print(("  ok: " if cond else "  FAIL: ") + msg)
    if not cond:
        failures.append(msg)


def write_png(path, w, h, pixel):
    """An RGBA PNG; pixel(x, y) -> (r, g, b, a)."""
    raw = b"".join(b"\x00" + b"".join(bytes(pixel(x, y)) for x in range(w)) for y in range(h))

    def chunk(kind, data):
        return (struct.pack(">I", len(data)) + kind + data
                + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF))

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))


def run(base, tip, diff_dir):
    return subprocess.run(["python3", TOOL, base, tip, "--diff-dir", diff_dir],
                          capture_output=True, text=True, timeout=60)


grey = lambda x, y: (40, 40, 40, 255)

with tempfile.TemporaryDirectory() as tmp:
    base, tip, diff = (os.path.join(tmp, n) for n in ("base", "tip", "diff"))
    os.makedirs(base)
    os.makedirs(tip)
    for d in (base, tip):
        write_png(os.path.join(d, "a.png"), 8, 6, grey)
        write_png(os.path.join(d, "b.png"), 8, 6, grey)

    proc = run(base, tip, diff)
    check(proc.returncode == 0 and "2 identical, 0 different" in proc.stdout,
          f"identical directories pass: rc={proc.returncode} {proc.stdout!r} {proc.stderr!r}")
    check(not os.path.exists(diff), "no diff directory when nothing differs")

    # Two changed pixels in a.png, largest delta 9 (in the green channel).
    write_png(os.path.join(tip, "a.png"), 8, 6,
              lambda x, y: (45, 40, 40, 255) if (x, y) == (1, 1)
              else (40, 49, 40, 255) if (x, y) == (7, 5) else grey(x, y))
    # A size change in b.png, and an image on each side only.
    write_png(os.path.join(tip, "b.png"), 9, 6, grey)
    write_png(os.path.join(base, "gone.png"), 2, 2, grey)
    write_png(os.path.join(tip, "new.png"), 2, 2, grey)

    proc = run(base, tip, diff)
    out = proc.stdout
    check(proc.returncode == 1, f"differences exit 1: rc={proc.returncode} {proc.stderr!r}")
    check("DIFF      a.png: 2 px" in out and "max channel delta 9" in out,
          f"changed pixels counted with their max delta: {out!r}")
    check(os.path.isfile(os.path.join(diff, "a.png")), "diff image written for a.png")
    check("SIZE      b.png: 8x6 -> 9x6" in out, f"size change reported: {out!r}")
    check("ONLY-BASE gone.png" in out and "ONLY-TIP  new.png" in out,
          f"one-sided images reported: {out!r}")
    check("0 identical, 4 different" in out, f"summary counts every difference: {out!r}")

    proc = subprocess.run(["python3", TOOL, base, os.path.join(tmp, "missing")],
                          capture_output=True, text=True, timeout=60)
    check(proc.returncode == 2 and "not a directory" in proc.stderr,
          f"a missing directory is a usage error: rc={proc.returncode} {proc.stderr!r}")

if failures:
    print(f"FAIL: {len(failures)} check(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
