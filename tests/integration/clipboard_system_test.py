"""#592: windowed, mcrfpy.clipboard is the system clipboard (here, the test display's).

Two windowed child engines: the first sets the clipboard and keeps running (an X11 clipboard
is served by its owner, so the owner must stay alive); the second reads it. Text set in one
process and read in another can only have crossed through the system clipboard, not the
in-process store headless uses. The text is non-ASCII, so it must cross into the system clipboard
as UTF-8 (#477); a byte-for-code-point conversion would come back mangled.

Needs a display (the suite provides an Xvfb per worker). Never run it on a real desktop: it
overwrites that desktop's clipboard.
"""
import os
import subprocess
import sys
import tempfile
import time

TEXT = "héllo ✓ 日本語 \U0001F600 #592"

OWNER = r'''
import mcrfpy, sys, os
mcrfpy.current_scene = mcrfpy.Scene("owner592")
mcrfpy.clipboard.set(%r)
open(os.path.join(%r, "set"), "w").close()
def poll(t, rt):
    if os.path.exists(os.path.join(%r, "done")):
        sys.exit(0)
mcrfpy.Timer("poll", poll, 50)
'''

READER = r'''
import mcrfpy, sys, os
got = mcrfpy.clipboard.get()
with open(os.path.join(%r, "got"), "w", encoding="utf-8") as f:
    f.write(got)
sys.exit(0)
'''

if not os.environ.get("DISPLAY"):
    print("FAIL: needs a DISPLAY (run under xvfb-run, as the suite does)")
    sys.exit(1)

ok = False
with tempfile.TemporaryDirectory() as d:
    owner_py = os.path.join(d, "owner.py")
    reader_py = os.path.join(d, "reader.py")
    with open(owner_py, "w", encoding="utf-8") as f:
        f.write(OWNER % (TEXT, d, d))
    with open(reader_py, "w", encoding="utf-8") as f:
        f.write(READER % (d,))

    owner = subprocess.Popen([sys.executable, "--exec", owner_py], stdin=subprocess.DEVNULL,
                             stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    try:
        deadline = time.monotonic() + 60
        while not os.path.exists(os.path.join(d, "set")):
            if owner.poll() is not None or time.monotonic() > deadline:
                break
            time.sleep(0.05)
        if not os.path.exists(os.path.join(d, "set")):
            print("FAIL: the owner never set the clipboard")
        else:
            r = subprocess.run([sys.executable, "--exec", reader_py], stdin=subprocess.DEVNULL,
                               capture_output=True, text=True, timeout=60)
            got_path = os.path.join(d, "got")
            got = open(got_path, encoding="utf-8").read() if os.path.exists(got_path) else None
            ok = r.returncode == 0 and got == TEXT
            print(("ok: " if ok else "FAIL: ") +
                  f"another process reads the text set: {got!r} (expected {TEXT!r})")
            if not ok:
                print(f"  reader rc={r.returncode} stderr={r.stderr[-1500:]!r}")
    finally:
        open(os.path.join(d, "done"), "w").close()
        try:
            out, err = owner.communicate(timeout=30)
        except subprocess.TimeoutExpired:
            owner.kill()
            out, err = owner.communicate()
            print("FAIL: the owner did not exit")
            ok = False
        if owner.returncode != 0:
            print(f"FAIL: owner rc={owner.returncode} stderr={err[-1500:]!r}")
            ok = False

print("PASS" if ok else "FAIL")
sys.exit(0 if ok else 1)
