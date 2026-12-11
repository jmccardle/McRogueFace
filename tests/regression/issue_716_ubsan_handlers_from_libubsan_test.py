"""In a sanitizer build, the engine's UBSan reports go to libubsan (#716).

libghostty-vt used to carry Zig's UBSan runtime: 34 weak __ubsan_handle_* definitions. Linked
into `make asan`'s engine, they were defined in the binary itself, so the engine's own
-fsanitize=undefined checks called Zig's handlers instead of libubsan's: UBSAN_OPTIONS was
ignored and a recoverable report ended in a Zig panic (SIGILL). Our fork now bundles that
runtime only in Debug and ReleaseSafe builds, and tools/build_libghostty.sh fails on an
archive that defines any sanitizer entry point.

Inspects build-asan/mcrogueface (run_tests.py skips this test when there is none):
  1. the binary is UBSan-instrumented: it references __ubsan_handle_* (else this proves nothing)
  2. it defines none of them (a definition is a captured handler)
  3. it links libubsan (DT_NEEDED)
  4. at run time, with every symbol bound up front (LD_BIND_NOW), the dynamic linker binds
     each of the binary's __ubsan_handle_* references to libubsan
"""
import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
ENGINE = ROOT / "build-asan" / "mcrogueface"
HANDLER = re.compile(r"__ubsan_handle_\w+")


def fail(msg):
    print("FAIL: " + msg)
    sys.exit(1)


if not ENGINE.is_file():
    fail("%s not found: run `make asan` (run_tests.py lists this as an external input)" % ENGINE)

nm = subprocess.run(["nm", str(ENGINE)], capture_output=True, text=True, timeout=120)
if nm.returncode != 0 or not nm.stdout.strip():
    fail("nm could not read %s: %s" % (ENGINE, nm.stderr))
imported, defined = set(), []
for line in nm.stdout.splitlines():
    parts = line.split()
    if len(parts) == 2 and parts[0] == "U" and HANDLER.fullmatch(parts[1].split("@")[0]):
        imported.add(parts[1].split("@")[0])
    elif len(parts) == 3 and HANDLER.fullmatch(parts[2]):
        defined.append(line.strip())

# 2 first: a captured binary has no imports at all (the static link resolved every
# reference to the archive's definitions), so it would otherwise look uninstrumented.
if defined:
    fail("the engine defines %d __ubsan_handle_* itself, so its UBSan reports bypass libubsan "
         "(libghostty-vt's bundled UBSan runtime?):\n  %s" % (len(defined), "\n  ".join(defined[:10])))
print("  ok: the binary defines no __ubsan_handle_*")
# 1
if not imported:
    fail("%s references no __ubsan_handle_*: not a -fsanitize=undefined build, so this test proves nothing" % ENGINE)
print("  ok: the binary imports %d __ubsan_handle_* (e.g. %s)" % (len(imported), sorted(imported)[0]))

# 3
readelf = subprocess.run(["readelf", "-d", str(ENGINE)], capture_output=True, text=True, timeout=60)
needed = re.findall(r"\(NEEDED\)\s+Shared library: \[([^\]]+)\]", readelf.stdout)
ubsan_libs = [n for n in needed if n.startswith("libubsan.so")]
if not ubsan_libs:
    fail("the engine does not link libubsan (DT_NEEDED: %s)" % needed)
print("  ok: DT_NEEDED has %s" % ubsan_libs[0])

# 4: every handler binding the dynamic linker makes for the binary goes to libubsan.
env = dict(os.environ, LD_BIND_NOW="1", LD_DEBUG="bindings",
           ASAN_OPTIONS="detect_leaks=0", UBSAN_OPTIONS="print_stacktrace=1")
run = subprocess.run([str(ENGINE), "--version"], capture_output=True, text=True, timeout=120,
                     cwd=str(ENGINE.parent), env=env)
if run.returncode != 0 or "libghostty-vt" not in run.stdout:
    fail("`%s --version` failed (%d):\n%s" % (ENGINE, run.returncode, run.stderr[-2000:]))
# "binding file /path/mcrogueface [0] to /path/libubsan.so.1 [0]: normal symbol `__ubsan_handle_x'"
binding = re.compile(r"binding file (\S+) \[\d+\] to (\S+) \[\d+\]: \w+ symbol `(__ubsan_handle_\w+)")
bound = {}
for m in binding.finditer(run.stderr):
    if os.path.realpath(m.group(1)) == os.path.realpath(ENGINE):
        bound[m.group(3)] = m.group(2)
missing = sorted(imported - set(bound))
if missing:
    fail("no binding seen for %d imported handlers (e.g. %s); LD_DEBUG output changed?" % (len(missing), missing[:3]))
elsewhere = {s: lib for s, lib in bound.items() if not os.path.basename(lib).startswith("libubsan.so")}
if elsewhere:
    fail("handlers bound outside libubsan: %s" % sorted(elsewhere.items())[:5])
print("  ok: all %d imported handlers bind to %s" % (len(bound), sorted(set(bound.values()))[0]))
print("PASS")
sys.exit(0)
