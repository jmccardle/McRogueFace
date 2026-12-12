"""#704: the package smoke gate boots the package's default scripts/game.py.

0.4.0 and 0.5.0 shipped a game.py that raised at launch, and tools/smoke_package.py passed
them: it only ever ran a probe with -c. It now starts the unpacked package with no script
argument, windowed, as `--screenshot` (#584), which exits 1 when game.py raised (#581).

This boots a real Linux package's unmodified scripts/game.py (it must pass), then
mutation-checks the gate on the same package (no containers; the clean-distro run uses
the same check_default_boot): with a trivial game.py it passes, and with each broken one
it fails with its "did not boot" message. Needs an X display, as the suite has.

The default game is the cookbook launcher (#720). The package must carry it complete (its
manifest, and exactly the recipes the manifest names, each byte for byte the snippet in
tests/snippets), and the gate's second check, check_cookbook, must start every entry of the
menu from the package. That check is mutation-checked too: a recipe missing from the
package, a stray file among the recipes and an entry that raises each fail it.
"""
import importlib.util
import os
import subprocess
import sys
import tarfile
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
ENGINE = ROOT / "build" / "mcrogueface"

spec = importlib.util.spec_from_file_location("smoke_package", ROOT / "tools" / "smoke_package.py")
smoke = importlib.util.module_from_spec(spec)
spec.loader.exec_module(smoke)

GOOD = ("import mcrfpy\n"
        "scene = mcrfpy.Scene('boot704')\n"
        "scene.children.append(mcrfpy.Frame(pos=(10, 10), size=(50, 50)))\n"
        "mcrfpy.current_scene = scene\n")

# name -> (game.py, or None for no game.py; text the failure must mention)
BROKEN = {
    "raises": ("import mcrfpy\nraise RuntimeError('boot704 broken')\n", "RuntimeError: boot704 broken"),
    # what 0.4.0 and 0.5.0 shipped from a clean checkout (#703)
    "loads an asset the package lacks": (
        "import mcrfpy\nmcrfpy.Texture('assets/boot704_absent.png', 16, 16)\n", "OSError"),
    "has a syntax error": ("import mcrfpy\ndef broken(:\n", "SyntaxError"),
    "exits before drawing": ("import sys\nsys.exit(0)\n", "wrote no screenshot"),
    "is missing": (None, "has no scripts/game.py"),
}


def fail(msg):
    print("FAIL: " + msg)
    sys.exit(1)


def boot(pkg, source):
    """Run the gate with this game.py; the failure message, or None if it passed."""
    game = pkg / "scripts" / "game.py"
    if source is None:
        game.unlink(missing_ok=True)
    else:
        game.write_text(source)
    try:
        smoke.boot_default_desktop("boot704", ["./mcrogueface"], pkg, dict(os.environ), timeout=120)
    except SystemExit as e:
        return str(e)
    return None


if not os.environ.get("DISPLAY"):
    fail("needs an X display (the gate boots the game windowed); run under xvfb-run")

with tempfile.TemporaryDirectory() as tmp:
    out = Path(tmp) / "out"
    r = subprocess.run([str(ENGINE), "-m", "mcrf_project", "package-engine",
                        "--version", "0.0.0-test", "--out", str(out)],
                       capture_output=True, text=True, timeout=170)
    if r.returncode != 0:
        fail("package-engine failed:\n" + r.stdout + r.stderr)
    with tarfile.open(out / "McRogueFace-0.0.0-test-Linux.tar.gz") as tf:
        archived = tf.getnames()
        tf.extractall(out, filter="data")
    pkg = out / "McRogueFace-0.0.0-test-Linux"

    # First the package as built: its own scripts/game.py, the engine's default game.
    shipped = pkg / "scripts" / "game.py"
    if not shipped.is_file():
        fail("the package has no scripts/game.py")
    if shipped.read_bytes() != (ROOT / "src" / "scripts" / "game.py").read_bytes():
        fail("the package's scripts/game.py is not src/scripts/game.py")
    try:
        smoke.boot_default_desktop("boot704", ["./mcrogueface"], pkg, dict(os.environ), timeout=120)
    except SystemExit as e:
        fail("the package's unmodified default game.py does not boot:\n%s" % e)
    print("ok: the package's own default game.py boots")

    # ---- #720: the default game is the cookbook launcher, complete in the package ----
    cookbook = pkg / "scripts" / "cookbook"
    source = ROOT / "src" / "scripts" / "cookbook"
    if "cookbook" not in shipped.read_text():
        fail("scripts/game.py does not start the cookbook launcher")
    manifest = cookbook / "manifest.txt"
    if not manifest.is_file() or manifest.read_bytes() != (source / "manifest.txt").read_bytes():
        fail("the package's scripts/cookbook/manifest.txt is not src/scripts/cookbook/manifest.txt")
    listed = {"recipe": [], "demo": []}
    for line in manifest.read_text().splitlines():
        if line.strip() and not line.startswith("#"):
            kind, _, _, name = (field.strip() for field in line.split("|"))
            listed[kind].append(name + ".py")
    in_pkg = sorted(p.name for p in (cookbook / "recipes").glob("*.py"))
    if in_pkg != sorted(listed["recipe"]):
        fail("the package's scripts/cookbook/recipes is not the manifest's recipes: %s"
             % sorted(set(in_pkg) ^ set(listed["recipe"])))
    for name in listed["recipe"]:
        if (cookbook / "recipes" / name).read_bytes() != (ROOT / "tests" / "snippets" / name).read_bytes():
            fail("the package's recipe %s is not tests/snippets/%s" % (name, name))
    in_pkg = sorted(p.name for p in (cookbook / "demos").glob("*.py"))
    if in_pkg != sorted(listed["demo"]):
        fail("the package's scripts/cookbook/demos is not the manifest's demos: %s"
             % sorted(set(in_pkg) ^ set(listed["demo"])))
    caches = [n for n in archived if "__pycache__" in n]   # (running it has made some since)
    if caches:
        fail("the package ships bytecode caches: %s" % caches[:3])
    print("ok: the package carries the launcher, its manifest and exactly its %d recipes and %d demos"
          % (len(listed["recipe"]), len(listed["demo"])))

    def cookbook_gate():
        """The gate's cookbook check on this package; the failure message, or None."""
        try:
            smoke.check_cookbook("boot704", ["./mcrogueface"], pkg, dict(os.environ), timeout=160)
        except SystemExit as e:
            return str(e)
        return None

    def expect_cookbook_failure(what, expect):
        msg = cookbook_gate()
        if msg is None:
            fail("a package with %s passed the cookbook check" % what)
        if "smoke_package: FAIL: boot704:" not in msg or expect not in msg:
            fail("a package with %s: expected a FAIL mentioning %r, got:\n%s" % (what, expect, msg))
        print("ok: a package with %s fails the cookbook check (%s)" % (what, expect))

    msg = cookbook_gate()
    if msg is not None:
        fail("the package's cookbook launcher does not run its own menu:\n%s" % msg)
    print("ok: the package's launcher starts every entry of its menu")

    victim = cookbook / "recipes" / listed["recipe"][0]
    original = victim.read_bytes()
    victim.unlink()
    expect_cookbook_failure("a recipe missing", "is missing")
    victim.write_bytes(original)
    stray = cookbook / "recipes" / "999_stray.py"
    stray.write_text("import mcrfpy\n")
    expect_cookbook_failure("a file among the recipes the manifest does not list", "999_stray.py")
    stray.unlink()
    last = cookbook / "recipes" / listed["recipe"][-1]
    original = last.read_bytes()
    last.write_text("raise RuntimeError('boot704 recipe broken')\n")
    expect_cookbook_failure("a recipe that raises", "boot704 recipe broken")
    last.write_bytes(original)
    if cookbook_gate() is not None:
        fail("the restored package no longer passes the cookbook check")

    msg = boot(pkg, GOOD)
    if msg is not None:
        fail("a trivial game.py should pass the gate, got:\n" + msg)
    print("ok: a trivial game.py boots")

    for name, (source, expect) in BROKEN.items():
        msg = boot(pkg, source)
        if msg is None:
            fail("game.py that %s passed the gate" % name)
        if "smoke_package: FAIL: boot704:" not in msg or expect not in msg:
            fail("game.py that %s: expected a FAIL mentioning %r, got:\n%s" % (name, expect, msg))
        print("ok: game.py that %s fails the gate (%s)" % (name, expect))

print("PASS")
sys.exit(0)
