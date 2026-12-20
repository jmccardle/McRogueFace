"""Regression test for #709 - an --exec script's directory was not on sys.path.

#452 made the main script's directory sys.path[0], as `python dir/script.py` does; --exec
scripts got nothing, so an --exec script importing a sibling module failed
(`--exec tests/demo/simple_showcase.py` -> No module named 'docs_output').

Each --exec script now runs with its directory at sys.path[0], like `python file.py`:
  - the directory is put first just before the script runs (a directory argument: the
    directory itself, as for `python dir/`);
  - several --exec scripts share one __main__, and the callbacks they leave behind run
    later, so each directory stays on sys.path; the running script's is first, so its own
    siblings win over an earlier script's module of the same name;
  - the engine's scripts/ stays on sys.path (it is not the main script's slot here, #452);
  - -c and -m are unchanged.
"""
import os
import subprocess
import sys
import tempfile

failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


engine = os.path.realpath(sys.executable)
engine_scripts = os.path.join(os.path.dirname(engine), "scripts")
env = dict(os.environ, ALSOFT_DRIVERS="null", SDL_AUDIO_DRIVER="dummy")


def run(args, cwd):
    try:
        out = subprocess.run([engine] + args, capture_output=True, text=True, timeout=30,
                             env=env, cwd=cwd)
        return out.returncode, out.stdout + out.stderr
    except subprocess.TimeoutExpired as e:
        return None, "TIMEOUT: %r" % (e.stdout,)


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


with tempfile.TemporaryDirectory() as tmp:
    tmp = os.path.realpath(tmp)
    a_dir = os.path.join(tmp, "a")
    b_dir = os.path.join(tmp, "b")
    pkg_dir = os.path.join(tmp, "pkg")
    elsewhere = os.path.join(tmp, "cwd")
    os.makedirs(elsewhere)

    # Same module name in both directories: each script must get its own.
    write(os.path.join(a_dir, "sib709.py"), "WHO = 'a'\n")
    write(os.path.join(b_dir, "sib709.py"), "WHO = 'b'\n")
    write(os.path.join(a_dir, "only_a709.py"), "WHO = 'only a'\n")
    write(os.path.join(a_dir, "first.py"),
          "import sys\n"
          "import sib709\n"
          "print('A SIB', sib709.WHO)\n"
          "print('A PATH0', sys.path[0])\n"
          "def late_import():\n"
          "    import only_a709\n"
          "    return only_a709.WHO\n")
    write(os.path.join(b_dir, "second.py"),
          "import sys, importlib\n"
          "sys.modules.pop('sib709', None)\n"
          "import sib709\n"
          "print('B SIB', sib709.WHO)\n"
          "print('B PATH0', sys.path[0])\n"
          "print('A STILL', %r in sys.path)\n"
          "print('ENGINE SCRIPTS', %r in sys.path)\n"
          "print('LATE', late_import())\n"
          "sys.exit(0)\n" % (a_dir, engine_scripts))

    # 1. One --exec script importing its sibling, run from another directory.
    code, text = run(["--headless", "--exec", os.path.join(a_dir, "first.py"),
                      "--exec", os.path.join(b_dir, "second.py")], elsewhere)
    check(code == 0, "two --exec scripts in different directories exit 0 (got %r)" % code)
    check("A SIB a" in text, "the first script imports its own sibling")
    check("A PATH0 " + a_dir in text, "sys.path[0] is the first script's directory")
    check("B SIB b" in text, "the second script imports its own sibling, not the first's")
    check("B PATH0 " + b_dir in text, "sys.path[0] is the second script's directory")
    check("A STILL True" in text, "the first script's directory stays on sys.path")
    check("ENGINE SCRIPTS True" in text, "the engine's scripts/ stays on sys.path")
    check("LATE only a" in text,
          "a function from the first script imports its sibling after the second ran")
    if code != 0:
        print(text)

    # 2. A relative path, as in the report (`--exec ../tests/demo/simple_showcase.py`).
    write(os.path.join(a_dir, "solo.py"),
          "import sys, sib709\nprint('SOLO', sib709.WHO, sys.path[0])\nsys.exit(0)\n")
    code, text = run(["--headless", "--exec", os.path.join("..", "a", "solo.py")], elsewhere)
    check(code == 0 and ("SOLO a " + a_dir) in text,
          "a relative --exec path puts the script's absolute directory first (%r)" % text[-300:])

    # 3. A directory runs its __main__.py with the directory itself first (#580).
    write(os.path.join(pkg_dir, "__main__.py"),
          "import sys, pkg_sib709\nprint('PKG', pkg_sib709.WHO, sys.path[0])\nsys.exit(0)\n")
    write(os.path.join(pkg_dir, "pkg_sib709.py"), "WHO = 'pkg'\n")
    code, text = run(["--headless", "--exec", pkg_dir], elsewhere)
    check(code == 0 and ("PKG pkg " + pkg_dir) in text,
          "--exec of a directory puts the directory first (%r)" % text[-300:])

    # 4. -c and -m are unchanged: no script directory, the engine's scripts/ is first.
    probe = "import sys; print('C PATH0', sys.path[0]); sys.exit(0)"
    code, text = run(["--headless", "-c", probe], elsewhere)
    check(code == 0 and ("C PATH0 " + engine_scripts) in text,
          "-c: sys.path[0] is still the engine's scripts (%r)" % text[-300:])
    # (`-m site` prints sys.path, one entry per line, the first right after "sys.path = [".)
    code, text = run(["--headless", "-m", "site"], elsewhere)
    lines = text.splitlines()
    first = lines[lines.index("sys.path = [") + 1].strip() if "sys.path = [" in lines else ""
    check(first == repr(engine_scripts) + ",",
          "-m: sys.path[0] is still the engine's scripts (%r)" % first)

if failures:
    print("FAIL: %d check(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
