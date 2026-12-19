"""#730: the test hooks are a build flag, never part of mcrfpy, never in a package.

A build configured with -DMCRF_TEST_HOOKS=ON has a builtin testing module (its name is
runtime.TEST_HOOKS_MODULE; this file never spells it, so tests/run_tests.py runs it on every
build). Checked here, on whichever build runs it:
  * mcrfpy carries no testing attribute (the old mcrfpy._native_probe is gone);
  * runtime.has_test_hooks(binary), which packaging uses, agrees with the running engine;
  * check_no_test_hooks refuses a binary with the module's name and accepts one without, and
    Runtime.stage (every desktop package) refuses the running engine when it has the hooks.
"""
import importlib.util
import os
import shutil
import sys
import tempfile

import mcrfpy
from mcrf_project import runtime
from mcrf_project.errors import ProjectError

errors = []


def check(cond, msg):
    print(("  ok: " if cond else "  FAIL: ") + msg)
    if not cond:
        errors.append(msg)


check(not hasattr(mcrfpy, "_native_probe"), "mcrfpy has no _native_probe")
check(not any("probe" in n or "testhook" in n.lower() for n in dir(mcrfpy)), "nor any other testing attribute")

have = importlib.util.find_spec(runtime.TEST_HOOKS_MODULE) is not None
check(runtime.has_test_hooks(sys.executable) == have,
      f"has_test_hooks(running binary) == module importable ({have})")
check(runtime.TEST_HOOKS_MODULE not in sys.modules or have, "consistent sys.modules")

tmp = tempfile.mkdtemp(prefix="mcrf730_hooks_")
try:
    clean = os.path.join(tmp, "clean.bin")
    hooked = os.path.join(tmp, "hooked.bin")
    with open(clean, "wb") as f:
        f.write(b"\0" * 3_000_000 + b"mcrfpy\0")
    with open(hooked, "wb") as f:
        # the name straddles the 1 MiB read boundary: the scan must still see it
        name = runtime.TEST_HOOKS_MODULE.encode()
        f.write(b"\0" * ((1 << 20) - 5) + name + b"\0" * 100)
    check(not runtime.has_test_hooks(clean), "a binary without the name has no hooks")
    check(runtime.has_test_hooks(hooked), "the name across a read boundary is found")
    runtime.check_no_test_hooks(clean)
    try:
        runtime.check_no_test_hooks(hooked)
        check(False, "check_no_test_hooks refuses a hooks binary")
    except ProjectError as e:
        check("MCRF_TEST_HOOKS" in str(e), f"check_no_test_hooks refuses a hooks binary: {e}")
    if have:
        # every desktop package goes through Runtime.stage; a debug/sanitizer engine is refused
        # there first (its Python ABI), which is also a refusal.
        try:
            runtime.Runtime.running().stage(os.path.join(tmp, "stage"))
            check(False, "Runtime.stage refuses this hooks build")
        except ProjectError as e:
            check(True, f"Runtime.stage refuses this hooks build: {e}")
finally:
    shutil.rmtree(tmp, True)

if errors:
    print(f"FAIL: {len(errors)} failure(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
