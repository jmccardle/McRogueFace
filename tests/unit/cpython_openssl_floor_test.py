"""The Linux package does not ship OpenSSL: _ssl/_hashlib load the host's libssl3, and the
oldest supported host (Ubuntu 24.04) has OpenSSL 3.0.13. tools/build_python.sh builds them
against that release's headers (tools/fetch_floor_openssl.sh) and fails the build when a
module records a newer OPENSSL_x.y.z symbol version (--check-openssl). This test holds the
two pins together, mutation-checks --check-openssl on synthetic modules, and runs it on the
modules this engine actually loaded."""
import pathlib, re, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
BUILD_PYTHON = ROOT / "tools/build_python.sh"
FETCH = ROOT / "tools/fetch_floor_openssl.sh"


def fail(msg):
    print("FAIL: " + msg)
    sys.exit(1)


src = BUILD_PYTHON.read_text()
fetch_src = FETCH.read_text()
floor = re.search(r"^OPENSSL_FLOOR=(\S+)$", src, re.M)
fetch_floor = re.search(r"^FLOOR_VERSION=(\S+)$", fetch_src, re.M)
if not floor or not fetch_floor:
    fail("OPENSSL_FLOOR (build_python.sh) or FLOOR_VERSION (fetch_floor_openssl.sh) not found")
floor = floor.group(1)
if floor != fetch_floor.group(1):
    fail("build_python.sh OPENSSL_FLOOR %s != fetch_floor_openssl.sh FLOOR_VERSION %s"
         % (floor, fetch_floor.group(1)))
if not re.search(r'^check_openssl_floor "\$PYBUILDDIR"', src, re.M):
    fail("build_python.sh's build path does not run check_openssl_floor on its pybuilddir")
if '--with-openssl="$OPENSSL_DIR"' not in src or "fetch_floor_openssl.sh" not in src:
    fail("build_python.sh does not configure --with-openssl from fetch_floor_openssl.sh")


def check(ext_dir):
    return subprocess.run(["bash", str(BUILD_PYTHON), "--check-openssl", str(ext_dir)],
                          capture_output=True, text=True, timeout=60)


def cc(*args):
    r = subprocess.run(["gcc", *args], capture_output=True, text=True, timeout=60)
    if r.returncode != 0:
        fail("gcc %s: %s" % (" ".join(args), r.stderr))


with tempfile.TemporaryDirectory() as d:
    d = pathlib.Path(d)
    # A stand-in libcrypto.so.3 with one function per symbol version.
    (d / "crypto.map").write_text("OPENSSL_3.0.0 { global: old_fn; local: *; };\n"
                                  "OPENSSL_3.4.0 { global: new_fn; } OPENSSL_3.0.0;\n")
    (d / "crypto.c").write_text("int old_fn(void){return 0;}\nint new_fn(void){return 1;}\n")
    libdir = d / "lib"
    libdir.mkdir()
    cc("-shared", "-fPIC", "-o", str(libdir / "libcrypto.so.3"), "-Wl,-soname,libcrypto.so.3",
       "-Wl,--version-script=" + str(d / "crypto.map"), str(d / "crypto.c"))
    (libdir / "libcrypto.so").symlink_to("libcrypto.so.3")

    def module(ext, name, body, link=True):
        (d / (name + ".c")).write_text(body)
        args = ["-shared", "-fPIC", "-o", str(ext / (name + ".cpython-315-x86_64-linux-gnu.so")),
                str(d / (name + ".c"))]
        cc(*(args + (["-L" + str(libdir), "-lcrypto"] if link else [])))

    ext = d / "ext"
    ext.mkdir()
    module(ext, "_hashlib", "int old_fn(void);\nint f(void){return old_fn();}\n")
    module(ext, "plain", "int g(void){return 0;}\n", link=False)
    res = check(ext)
    if res.returncode != 0:
        fail("--check-openssl rejected modules needing only OPENSSL_3.0.0: %s" % res.stderr)

    module(ext, "_ssl", "int old_fn(void); int new_fn(void);\n"
                        "int f(void){return old_fn() + new_fn();}\n")
    res = check(ext)
    if res.returncode == 0:
        fail("--check-openssl accepted a module needing OPENSSL_3.4.0 (floor %s)" % floor)
    if "_ssl.cpython-315-x86_64-linux-gnu.so needs OPENSSL_3.4.0" not in res.stderr:
        fail("--check-openssl did not name the module and version: %s" % res.stderr)
    if "_hashlib" in res.stderr:
        fail("--check-openssl blamed a module that only needs OPENSSL_3.0.0: %s" % res.stderr)
    if "tools/build_python.sh --clean" not in res.stderr:
        fail("--check-openssl does not say how to rebuild CPython: %s" % res.stderr)

    # Nothing linked against OpenSSL: the check must not pass vacuously.
    empty = d / "empty"
    empty.mkdir()
    module(empty, "plain", "int g(void){return 0;}\n", link=False)
    res = check(empty)
    if res.returncode == 0 or "not linked against OpenSSL" not in res.stderr:
        fail("--check-openssl passed a dir where nothing needs OpenSSL: %s" % res.stderr)

# The real thing: the extension modules this engine loaded.
import _ssl, _hashlib  # noqa: E402
ext_dir = pathlib.Path(_ssl.__file__).parent
if pathlib.Path(_hashlib.__file__).parent != ext_dir:
    fail("_ssl and _hashlib come from different dirs: %s, %s" % (_ssl.__file__, _hashlib.__file__))
res = check(ext_dir)
if res.returncode != 0:
    fail("the engine's own modules exceed the OpenSSL floor: %s" % res.stderr)
# (major, minor, fix, patch, status) from OPENSSL_VERSION_NUMBER; 3.x counts in "patch"
v = _ssl._OPENSSL_API_VERSION
api = "%d.%d.%d" % (v[0], v[1], v[3])
if api != floor:
    fail("_ssl was compiled against OpenSSL %s headers, not the floor's %s" % (api, floor))
print("PASS")
sys.exit(0)
