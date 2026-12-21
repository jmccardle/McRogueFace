"""Host side of Gauntlet 2 (#781): private Xvfb servers, the quiet-machine gate, machine
facts, the GL renderer check and the memory-cgroup launcher. Runs in the host's python3,
never inside the engine."""
import glob
import os
import platform
import re
import shutil
import signal
import socket
import subprocess
import time


class LegError(RuntimeError):
    pass


# ---------------------------------------------------------------- Xvfb
class Xvfb:
    """A private X server: its own display number, -noreset, no TCP. Use as a context."""

    def __init__(self, screen="1920x1080x24"):
        self.screen = screen
        self.proc = None
        self.display = None

    def __enter__(self):
        if not shutil.which("Xvfb"):
            raise LegError("Xvfb not found")
        r, w = os.pipe()
        self.proc = subprocess.Popen(
            ["Xvfb", "-displayfd", str(w), "-screen", "0", self.screen, "-noreset",
             "-nolisten", "tcp"], pass_fds=(w,), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        os.close(w)
        buf = b""
        deadline = time.monotonic() + 20
        with os.fdopen(r, "rb") as f:
            while not buf.endswith(b"\n"):
                if time.monotonic() > deadline:
                    self.__exit__(None, None, None)
                    raise LegError("Xvfb did not report a display")
                ch = f.read(1)
                if not ch:
                    break
                buf += ch
        if not buf.strip():
            self.__exit__(None, None, None)
            raise LegError("Xvfb exited without a display")
        self.display = ":" + buf.decode().strip()
        return self

    def __exit__(self, *exc):
        if self.proc is not None and self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(10)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait()
        return False


def check_display(display):
    if display in (":0", ":0.0"):
        raise LegError("refusing DISPLAY=:0 (the desktop); use Xvfb or another display")


# ---------------------------------------------------------------- machine state
def load1():
    with open("/proc/loadavg") as f:
        return float(f.read().split()[0])


def cpu_temp_c():
    """Package temperature in C, or None if no sensor is readable."""
    for z in glob.glob("/sys/class/thermal/thermal_zone*"):
        try:
            if open(z + "/type").read().strip() == "x86_pkg_temp":
                return int(open(z + "/temp").read().strip()) / 1000.0
        except OSError:
            pass
    for hw in glob.glob("/sys/class/hwmon/hwmon*"):
        try:
            if open(hw + "/name").read().strip() in ("coretemp", "k10temp", "zenpower"):
                return int(open(hw + "/temp1_input").read().strip()) / 1000.0
        except OSError:
            pass
    return None


def governor():
    try:
        return open("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor").read().strip()
    except OSError:
        return None


def conditions():
    return {"load1": load1(), "temp_c": cpu_temp_c(), "governor": governor(), "t": time.time()}


def quiet_gate(max_load=1.0, max_temp=None, wait_s=600, poll_s=15, log=print):
    """Wait until the 1-minute load is below max_load (and the package temperature below
    max_temp, if given). Raises LegError after wait_s: a leg never starts on a busy machine."""
    t0 = time.monotonic()
    while True:
        l1 = load1()
        tc = cpu_temp_c()
        ok = l1 < max_load and (max_temp is None or tc is None or tc < max_temp)
        if ok:
            return {"load1": l1, "temp_c": tc, "waited_s": round(time.monotonic() - t0, 1)}
        if time.monotonic() - t0 > wait_s:
            raise LegError("quiet-machine gate: load %.2f (max %.2f), temp %s (max %s) after %d s"
                           % (l1, max_load, tc, max_temp, wait_s))
        log("[gate] waiting: load1=%.2f temp=%s" % (l1, tc))
        time.sleep(poll_s)


def machine():
    cpu = None
    try:
        for line in open("/proc/cpuinfo"):
            if line.startswith("model name"):
                cpu = line.split(":", 1)[1].strip()
                break
    except OSError:
        pass
    return {"host": socket.gethostname(), "cpu": cpu, "cores": os.cpu_count(),
            "kernel": platform.release(), "governor": governor(),
            "host_python": platform.python_version()}


def gl_info(display):
    """GL renderer/version strings on `display`, from glxinfo -B."""
    if not shutil.which("glxinfo"):
        raise LegError("glxinfo not found: cannot check the GL renderer")
    env = dict(os.environ, DISPLAY=display)
    out = subprocess.run(["glxinfo", "-B"], env=env, capture_output=True, text=True, timeout=30)
    if out.returncode != 0:
        raise LegError("glxinfo failed on %s: %s" % (display, out.stderr.strip()[:300]))
    info = {}
    for key, pat in (("gl_renderer", r"OpenGL renderer string:\s*(.*)"),
                     ("gl_version", r"OpenGL version string:\s*(.*)"),
                     ("gl_core_version", r"OpenGL core profile version string:\s*(.*)"),
                     ("gl_vendor", r"OpenGL vendor string:\s*(.*)")):
        m = re.search(pat, out.stdout)
        info[key] = m.group(1).strip() if m else None
    return info


def check_renderer(info, gl_libs, profile):
    """llvmpipe profile: glxinfo must say llvmpipe and the process must have mapped Mesa's
    software driver. gpu profile: glxinfo must NOT say llvmpipe/softpipe."""
    r = (info.get("gl_renderer") or "").lower()
    if profile == "llvmpipe":
        if "llvmpipe" not in r:
            raise LegError("profile llvmpipe but the renderer is %r" % info.get("gl_renderer"))
        if gl_libs is not None and not any(("gallium" in l or "swrast" in l or "dril" in l) for l in gl_libs):
            raise LegError("profile llvmpipe but the engine mapped no Mesa software driver: %r" % (gl_libs,))
    elif profile == "gpu":
        if "llvmpipe" in r or "softpipe" in r:
            raise LegError("profile gpu but the renderer is %r" % info.get("gl_renderer"))
    else:
        raise LegError("unknown profile %r" % profile)


# ---------------------------------------------------------------- build facts
def build_facts(binary):
    d = os.path.dirname(os.path.abspath(binary))
    facts = {"binary": os.path.abspath(binary)}
    try:
        ldd = subprocess.run(["ldd", binary], capture_output=True, text=True, timeout=30).stdout
    except OSError:
        ldd = ""
    if "libSDL3.so" in ldd:
        facts["backend"] = "sdl3"
    elif "libsfml-graphics" in ldd:
        facts["backend"] = "sfml"
    else:
        facts["backend"] = None
    cache = os.path.join(d, "CMakeCache.txt")
    if os.path.isfile(cache):
        for line in open(cache, errors="replace"):
            for key, name in (("CMAKE_BUILD_TYPE:", "build_type"), ("CMAKE_CXX_COMPILER:", "compiler"),
                              ("MCRF_BACKEND:", "mcrf_backend")):
                if line.startswith(key):
                    facts[name] = line.split("=", 1)[1].strip()
    try:
        facts["commit"] = subprocess.run(["git", "-C", d, "rev-parse", "HEAD"], capture_output=True,
                                         text=True, timeout=30).stdout.strip() or None
        facts["describe"] = subprocess.run(["git", "-C", d, "describe", "--tags", "--always", "--dirty"],
                                           capture_output=True, text=True, timeout=30).stdout.strip() or None
    except OSError:
        pass
    if facts.get("compiler"):
        try:
            facts["compiler_version"] = subprocess.run([facts["compiler"], "--version"], capture_output=True,
                                                       text=True, timeout=30).stdout.splitlines()[0]
        except (OSError, IndexError):
            pass
    return facts


# ---------------------------------------------------------------- launching the engine
def engine_cmd(binary, script, mem=None):
    """argv for one engine process, inside a memory cgroup (systemd-run scope, MemoryMax,
    no swap) unless mem is None. The old Gauntlet's `make gauntlet` backstop (#469)."""
    argv = ["./" + os.path.basename(binary), script]
    if mem is None:
        return argv
    if not shutil.which("systemd-run"):
        raise LegError("systemd-run not found: pass --no-cgroup to run without the memory backstop")
    return ["systemd-run", "--user", "--scope", "--quiet", "-p", "MemoryMax=%s" % mem,
            "-p", "MemorySwapMax=0"] + argv


def run_engine(binary, script, display, env_extra, timeout_s, mem, log_path):
    check_display(display)
    env = dict(os.environ)
    env.update({"DISPLAY": display, "ALSOFT_DRIVERS": "null", "SDL_AUDIO_DRIVER": "dummy",
                "PYTHONDONTWRITEBYTECODE": "1"})
    env.pop("WAYLAND_DISPLAY", None)
    env.update(env_extra)
    argv = engine_cmd(binary, script, mem)
    with open(log_path, "w") as log:
        p = subprocess.Popen(argv, cwd=os.path.dirname(os.path.abspath(binary)), env=env,
                             stdout=log, stderr=subprocess.STDOUT, start_new_session=True)
        try:
            rc = p.wait(timeout_s)
        except subprocess.TimeoutExpired:
            os.killpg(p.pid, signal.SIGKILL)
            p.wait()
            raise LegError("engine timed out after %d s (log: %s)" % (timeout_s, log_path))
    return rc
