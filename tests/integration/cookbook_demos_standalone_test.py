"""#720: every cookbook demo runs as a script of its own, as the launcher's bar says.

The bar names the file (`scripts/cookbook/demos/demo_button.py`) and README tells the reader
to open, copy and change it, so `mcrogueface scripts/cookbook/demos/NAME.py` must work: the
main script's directory is first on sys.path (#452), and the demos' widget library sits
beside them (cookbook_widgets/), so nothing but the engine's own rules is needed. Each demo is
run in a child engine with --screenshot: it must exit 0, write a picture that is not blank,
and not print a traceback.
"""
import os
import subprocess
import sys
import tempfile

import mcrfpy

from cookbook import launcher as cookbook

failures = []
env = dict(os.environ, ALSOFT_DRIVERS="null", SDL_AUDIO_DRIVER="dummy")
demos = [e for e in cookbook.load_manifest() if e.kind == "demo"]
if not demos:
    print("FAIL: the manifest lists no demos")
    sys.exit(1)

with tempfile.TemporaryDirectory() as tmp:
    for entry in demos:
        png = os.path.join(tmp, entry.name + ".png")
        run = subprocess.run([sys.executable, "--headless", "--screenshot", png, entry.path],
                             capture_output=True, text=True, timeout=120, env=env, cwd=os.getcwd())
        if run.returncode != 0 or "Traceback" in run.stderr or not os.path.isfile(png):
            failures.append("%s: exit %d, picture %s\n%s" % (
                entry.name, run.returncode, os.path.isfile(png), run.stderr[-600:]))
            continue
        data = open(png, "rb").read()
        if len(data) < 2000:
            failures.append("%s: the picture is %d bytes (blank?)" % (entry.name, len(data)))
        print("ok: %s as a main script (%d bytes)" % (entry.name, len(data)))

for failure in failures:
    print("FAIL: " + failure)
if failures:
    sys.exit(1)
print("PASS: %d demos run as scripts of their own" % len(demos))
sys.exit(0)
