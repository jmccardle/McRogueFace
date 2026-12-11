#!/usr/bin/env python3
"""libghostty-vt is linked into the engine (#550, build plumbing only).

`mcrogueface --version` reports the version of the statically linked libghostty-vt, read
through ghostty_version(). The pin is modules/ghostty (vt-1.0.1 plus Emscripten commits), so
a version that is not 1.0.1 means the wrong checkout was built.
"""
import re
import subprocess
import sys

proc = subprocess.run([sys.executable, "--version"], capture_output=True, text=True, timeout=20)
if proc.returncode != 0:
    print("FAIL: --version exited %d: %s" % (proc.returncode, proc.stderr))
    sys.exit(1)
lines = [l for l in proc.stdout.splitlines() if l.startswith("libghostty-vt ")]
if len(lines) != 1:
    print("FAIL: expected one 'libghostty-vt <version>' line in --version output, got:\n%s" % proc.stdout)
    sys.exit(1)
version = lines[0].split(" ", 1)[1]
# "1.0.1" or a dev build of it ("1.0.1-dev+abc"): the pinned release line.
if not version.startswith("1.0.1"):
    print("FAIL: libghostty-vt reports %r, expected 1.0.1" % version)
    sys.exit(1)

# The archive must not carry Zig's compiler_rt: its weak memcpy/memset/memmove/strlen would
# capture the ENGINE's own calls (and bypass the sanitizers' interceptors). In the engine
# binary each of them must be imported from libc. A definition there is allowed only as a
# private copy beside the import: on aarch64 Zig emits its own memset, which
# build_libghostty.sh makes local (#708). A captured call shows as a definition with NO
# import (the linker hides Zig's symbol, so it reads 't', not 'W'). (ELF only; needs
# binutils and an unstripped binary, as every build directory has.)
if sys.platform.startswith("linux"):
    nm = subprocess.run(["nm", sys.executable], capture_output=True, text=True, timeout=60)
    if nm.returncode != 0 or not nm.stdout.strip():
        print("FAIL: nm could not read symbols of %s: %s" % (sys.executable, nm.stderr))
        sys.exit(1)
    names = ("memcpy", "memset", "memmove", "memcmp", "strlen")
    defined, imported = {}, set()
    for line in nm.stdout.splitlines():
        parts = line.split()
        if len(parts) == 2 and parts[0] == "U" and parts[1].split("@")[0] in names:
            imported.add(parts[1].split("@")[0])
        elif len(parts) == 3 and parts[2] in names:
            defined.setdefault(parts[2], []).append(line.strip())
    bad = []
    for name, lines in sorted(defined.items()):
        if name not in imported or any(l.split()[1] in "TW" for l in lines):
            bad += lines
    if bad:
        print("FAIL: the engine's libc string calls bind to a copy of its own (libghostty-vt's compiler_rt?):\n  " + "\n  ".join(bad))
        sys.exit(1)
    # Nor may the engine define a sanitizer runtime entry point (#716). The archive used to
    # carry Zig's UBSan runtime, whose weak __ubsan_handle_* landed in every build (Release
    # included) and, in a sanitizer build, answered the engine's own UBSan checks instead of
    # libubsan. A sanitizer build imports them (U); no build defines one as code. (Data is
    # not checked: an ASan build holds a copy relocation of libasan's
    # __asan_option_detect_stack_use_after_return, which nm lists as 'B'.)
    sanitizer = re.compile(r"__(ubsan|asan|tsan|msan|lsan|hwasan|dfsan|sanitizer)_")
    own = [l.strip() for l in nm.stdout.splitlines()
           if len(l.split()) == 3 and l.split()[1] in ("T", "t", "W", "w", "i")
           and sanitizer.match(l.split()[2])]
    if own:
        print("FAIL: the engine defines %d sanitizer runtime entry points (libghostty-vt's bundled UBSan runtime?):\n  %s"
              % (len(own), "\n  ".join(own[:10])))
        sys.exit(1)
print("PASS: libghostty-vt %s" % version)
sys.exit(0)
