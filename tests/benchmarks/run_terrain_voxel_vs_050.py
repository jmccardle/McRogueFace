"""Driver for terrain_voxel_vs_050.py: gate, sandwich order, per-leg logs. Run with system python3.

  python3 run_terrain_voxel_vs_050.py --bin050 DIR050/build --binint DIRINT/build --out OUTDIR \
          --backend igpu|llvmpipe [--reps 3] [--frames 600] [--only PREFIXES]

Per rep the legs run 0.5.0 -> int -> 0.5.0 (a sandwich). Before every leg the gate (WK-60 gate v2)
waits, polling once a minute for up to --gate-limit seconds, for foreign CPU idle >= 90% over
10 s (/proc/stat) AND x86_pkg_temp < 70 C. A leg that starts without the gate met is labelled
NOISY. Package temperature and thermal-throttle counter deltas are logged per leg.
  igpu      DISPLAY from the environment (default :0), the real GL driver
  llvmpipe  LIBGL_ALWAYS_SOFTWARE=1 inside xvfb-run
Writes OUTDIR/<backend>-rep<r>-<leg>.json (+ .log) and OUTDIR/<backend>-summary.json.
"""
import argparse, glob, json, os, subprocess, sys, time
from pathlib import Path

HERE = Path(__file__).resolve().parent
BENCH = HERE / "terrain_voxel_vs_050.py"


def read(p, d=""):
    try:
        return Path(p).read_text().strip()
    except OSError:
        return d


def pkg_temp_path():
    for z in glob.glob("/sys/class/thermal/thermal_zone*"):
        if read(z + "/type") == "x86_pkg_temp":
            return z + "/temp"
    raise RuntimeError("no x86_pkg_temp thermal zone")


TP = pkg_temp_path()


def temp():
    return int(read(TP, "0")) / 1000


def throttle_counts():
    return {n: sum(int(read(p, "0")) for p in glob.glob("/sys/devices/system/cpu/cpu*/thermal_throttle/" + n))
            for n in ("core_throttle_count", "package_throttle_count")}


def idle_fraction(window=10.0):
    def snap():
        v = list(map(int, open("/proc/stat").readline().split()[1:]))
        return sum(v[:8]), v[3] + v[4]
    t0, i0 = snap(); time.sleep(window); t1, i1 = snap()
    return (i1 - i0) / max(t1 - t0, 1)


def gate(min_idle=0.90, max_temp=70.0, window=10.0, poll=60, limit=1200):
    t0 = time.time()
    while True:
        t_a = temp(); idle = idle_fraction(window); t_b = temp()
        ok = idle >= min_idle and max(t_a, t_b) < max_temp
        g = {"clean": ok, "idle_frac": round(idle, 3), "temp_c": max(t_a, t_b), "waited_s": round(time.time() - t0),
             "load1": os.getloadavg()[0], "rule": "idle>=%s over %ss and temp<%sC" % (min_idle, window, max_temp)}
        if ok or time.time() - t0 >= limit:
            return g
        print("  gate: idle %.2f temp %.0fC, waiting" % (idle, max(t_a, t_b)), flush=True)
        time.sleep(poll)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--bin050", required=True); ap.add_argument("--binint", required=True)
    ap.add_argument("--out", required=True); ap.add_argument("--backend", choices=["igpu", "llvmpipe"], required=True)
    ap.add_argument("--reps", type=int, default=3); ap.add_argument("--frames", type=int, default=600)
    ap.add_argument("--warmup", type=int, default=60); ap.add_argument("--only", default="")
    ap.add_argument("--gate-limit", type=int, default=1200)
    a = ap.parse_args()
    out = Path(a.out); out.mkdir(parents=True, exist_ok=True)
    summary = []
    for rep in range(1, a.reps + 1):
        for leg, bdir in (("a050", a.bin050), ("int", a.binint), ("b050", a.bin050)):
            tag = "%s-rep%d-%s" % (a.backend, rep, leg)
            print("== %s: gate" % tag, flush=True)
            g = gate(limit=a.gate_limit)
            env = dict(os.environ, ALSOFT_DRIVERS="null", SDL_AUDIO_DRIVER="dummy", BENCH_OUT=str(out / (tag + ".json")),
                       BENCH_FRAMES=str(a.frames), BENCH_WARMUP=str(a.warmup), BENCH_ONLY=a.only,
                       BENCH_LABEL=tag)
            env.setdefault("DISPLAY", ":0")
            cmd = [os.path.join(bdir, "mcrogueface"), "--exec", str(BENCH)]
            if a.backend == "llvmpipe":
                env["LIBGL_ALWAYS_SOFTWARE"] = "1"
                env.pop("DISPLAY", None)
                cmd = ["xvfb-run", "-a", "-s", "-screen 0 1280x1024x24 -noreset"] + cmd
            else:
                env.pop("LIBGL_ALWAYS_SOFTWARE", None)
            t0, th0, w0 = temp(), throttle_counts(), time.time()
            with open(out / (tag + ".log"), "w") as lf:
                rc = subprocess.run(cmd, cwd=bdir, env=env, stdout=lf, stderr=subprocess.STDOUT).returncode
            th1 = throttle_counts()
            rec = {"tag": tag, "rc": rc, "gate": g, "label": "CLEAN" if g["clean"] else "NOISY",
                   "temp_start": t0, "temp_end": temp(), "wall_s": round(time.time() - w0),
                   "throttle_delta": {k: th1[k] - th0[k] for k in th0}}
            summary.append(rec)
            print(json.dumps(rec), flush=True)
            (out / (a.backend + "-summary.json")).write_text(json.dumps(summary, indent=1))
            if rc != 0:
                print("  leg failed rc=%s (see log)" % rc, file=sys.stderr, flush=True)


main()
