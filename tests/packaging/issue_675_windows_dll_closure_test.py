"""#675: the Windows package ships the DLLs the engine imports, not every DLL in its build directory.

The engine's post-build step merges DLLs into build-windows/ and never clears it, and staging
used to copy `*.dll`: the 0.4.0 zip shipped a libutf8proc.dll that nothing imported, left by
an older libtcod layout. Staging now walks PE import tables (runtime.pe_imports, pure Python
because `mcrf_project dist` runs on end-user machines).

  1. pe_imports() agrees with llvm-readobj on the exe, every DLL beside it and every .pyd,
     delay-loaded imports included (_wmi.pyd delay-loads ole32.dll; MinGW objdump does not
     decode delay imports, so it cannot be the oracle)
  2. Runtime.windows_dlls() of a build directory with a planted, unreferenced DLL is exactly
     the closure llvm-readobj finds from the exe, the .pyds and python3.dll; the planted DLL
     and any other unreferenced one are left out; every DLL beside the exe that the exe
     imports itself (the backend's: SFML's and openal32.dll, or SDL3.dll and SDL3_mixer.dll),
     libtcod.dll and python3.dll are in

The Windows build is MCRF_WINDOWS_BUILD_DIR (build-windows/, or build-windows-sdl3/, #731).

No Wine and no package build: the run of a staged package under Wine is
network_stdlib_packaged_windows_test.py and tools/smoke_package.py.
"""
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

from mcrf_project.runtime import Runtime, pe_imports

from _builds import WINDOWS_DIR as WIN  # the Windows build under test (#731)
READOBJ = next((n for n in ("llvm-readobj", "llvm-readobj-19", "llvm-readobj-18")
                if shutil.which(n)), None)


def fail(msg):
    print("FAIL:", msg)
    sys.exit(1)


def readobj_imports(path):
    """Imports then delay imports, in table order, as llvm-readobj --coff-imports lists them."""
    out = subprocess.run([READOBJ, "--coff-imports", str(path)], check=True,
                         capture_output=True, text=True).stdout.splitlines()
    found = {"Import {": [], "DelayImport {": []}
    for opener, name in zip(out, out[1:]):
        if opener.strip() in found and name.strip().startswith("Name:"):
            found[opener.strip()].append(name.split("Name:", 1)[1].strip())
    return found["Import {"] + found["DelayImport {"]


def readobj_closure(build):
    """The oracle: the same rule as windows_dlls(), walked with llvm-readobj."""
    here = {p.name.lower(): p.name for p in build.glob("*.dll")}
    pyd_dir = build / "lib" / "Python" / "DLLs"
    local = {p.name.lower() for p in pyd_dir.iterdir()}
    shipped = {"python3.dll"}
    todo = [(build / "mcrogueface.exe", set()), (build / here["python3.dll"], set())]
    todo += [(p, local) for p in pyd_dir.glob("*.pyd")]
    seen = set()
    while todo:
        image, skip = todo.pop()
        if image in seen:
            continue
        seen.add(image)
        for name in readobj_imports(image):
            name = name.lower()
            if name in skip or name not in here:
                continue
            shipped.add(name)
            todo.append((build / here[name], set()))
    return {here[n] for n in shipped}


def main():
    if not (WIN / "mcrogueface.exe").is_file():
        fail("no %s/mcrogueface.exe (make windows, or make windows-sdl3)" % WIN)
    if READOBJ is None:
        fail("llvm-readobj not found (apt install llvm); it is the oracle for the PE reader")

    # 1. the reader against llvm-readobj
    images = [WIN / "mcrogueface.exe"] + sorted(WIN.glob("*.dll")) \
        + sorted((WIN / "lib" / "Python" / "DLLs").glob("*.pyd"))
    for image in images:
        ours, theirs = pe_imports(image), readobj_imports(image)
        if [n.lower() for n in ours] != [n.lower() for n in theirs]:
            fail("%s: pe_imports %s != llvm-readobj %s" % (image.name, ours, theirs))
    print("OK  pe_imports matches %s on %d images" % (READOBJ, len(images)))

    # 2. the staged set, from a copy of the build directory with a stray DLL planted in it
    with tempfile.TemporaryDirectory() as tmp:
        build = Path(tmp) / "build-windows"
        build.mkdir()
        for entry in WIN.iterdir():
            (build / entry.name).symlink_to(entry)
        stray = "stray_nothing_imports.dll"
        shutil.copy2(WIN / "libz.dll", build / stray)

        got = {p.name for p in Runtime(build).windows_dlls()}
        want = readobj_closure(build)
        if got != want:
            fail("windows_dlls() %s != llvm-readobj closure %s (extra %s, missing %s)"
                 % (sorted(got), sorted(want), sorted(got - want), sorted(want - got)))
        if stray in got:
            fail("the planted, unreferenced %s is shipped" % stray)
        beside = {p.name.lower(): p.name for p in WIN.glob("*.dll")}
        direct = [beside[n.lower()] for n in pe_imports(WIN / "mcrogueface.exe") if n.lower() in beside]
        for need in direct + ["libtcod.dll", "python3.dll"]:
            if need not in got:
                fail("%s is not shipped: %s" % (need, sorted(got)))
        left_out = sorted({p.name for p in build.glob("*.dll")} - got)
    print("OK  ships %d DLLs: %s (the exe imports %s itself)"
          % (len(got), ", ".join(sorted(got)), ", ".join(direct)))
    print("OK  left out (nothing imports them): %s" % ", ".join(left_out))
    print("PASS")
    sys.exit(0)


if __name__ == "__main__":
    main()
