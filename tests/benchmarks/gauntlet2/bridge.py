#!/usr/bin/env python3
"""Bridge: the old Gauntlet and Gauntlet 2 on the same builds, interleaved (#781).

  bridge.py --builds-file FILE | --build NAME=/path/mcrogueface [...]
            --out DIR [--rounds 3] [--full] [--smoke] [--dry-run] [--resume]

Default (capacity only): per round, per old trial, for each build in turn:
  old   the old Gauntlet's own ramp for that trial (bridge_old_trial.py, unmodified code
        from a COPY of tests/benchmarks/gauntlet made under DIR, so nothing in the repo,
        not even baseline/gauntlet/latest.json, is written);
  g2s   Gauntlet 2's capacity search on the matching S scene (gives the Gauntlet view and,
        for S1/S2/S6, the Capacity Score);
then C2's capacity search per build (the fourth scene of the Capacity Score).
--full adds Gauntlet 2's fixed tiers (S, C, B) and the A scenes to every round.

Build order rotates every round (round r starts at build r-1) and reverses on alternate
trials (ABCD DCBA), so no build always runs first, last, or after the same neighbour.

Warm start: a search starts at the same build's N* from an earlier round, else at the old
Gauntlet's max_load from this round's old leg, else at the scene's n0. A warm start brackets
in 1.26x steps (two per old level of 1.6); a cold one doubles.

Every leg: its own private Xvfb (-noreset, 1920x1080), `glxinfo -B` on it must report
llvmpipe, the engine in a memory cgroup, LP_NUM_THREADS pinned (--lp-threads), and a
bounded thermal wait first (--max-temp, at most --gate-wait s; the leg then runs, flagged).
The 1-minute load is recorded but not waited on (this desktop idles at load 1.7-3). Every
leg records the CPU other processes used while it ran; a leg over --busy-cores is
contaminated (over the background CPU measured at the start plus --busy-margin) and run again (--busy-retries times; every attempt is kept).

Output under DIR:
  schedule.json             the builds, the leg list, the old tree's digests
  old_tree/                 the copy of the old Gauntlet the old legs ran (never deleted)
  legs/rN/<build>/<leg>.*   every leg's job, log and result; <leg>.done.json = finished
  runs/<build>.rN.json      Gauntlet 2 run record per build and round (runner.py compare input)
  summary.md, summary.json  old Gauntlet max_load vs Gauntlet 2's derived level, per build
--resume continues a stopped bridge: finished legs are read back, not run again.
"""
import argparse
import glob
import hashlib
import json
import os
import shutil
import statistics
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import hostenv  # noqa: E402
import runner  # noqa: E402

REPO_OLD = os.path.normpath(os.path.join(HERE, "..", "gauntlet"))
OLD_SHIM = os.path.join(HERE, "bridge_old_trial.py")
TRIALS = [("ui_avalanche", "S1"), ("entity_swarm", "S2"), ("grid_titan", "S3"),
          ("pathfinder_rush", "S4"), ("sightline_siege", "S5"), ("animation_storm", "S6")]
# the old trials' ramp (base_load, growth), as scenes/trials.py records them (host side: no mcrfpy)
OLD_RAMP = {"S1": (60, 1.6), "S2": (60, 1.6), "S3": (20, 1.4), "S4": (1, 1.6), "S5": (20, 1.6), "S6": (60, 1.6)}
EXTRA_SEARCH = ["C2"]
REST_TIERS = ["C1", "C2", "C3", "B1", "B2", "B3"]
ALLOC = ["A1", "A2", "A3", "A4", "A6", "A7", "A8"]

# --dry-run model for scored legs when no measured scored legs are available (seconds,
# llvmpipe). Startup: measured smoke legs (old ~1.5 s, G2 ~0.4 s) when given, else 1.5.
# Old ramp: (1 s settle + 2 s hold) per step, ~11 steps to a level near 10. A search probe:
# settle 60 + measure 300 frames; measured on X1 (master-sdl3, 2026-12-21): 4.5-5.7 s a
# probe near the budget, so 5 s. Probes: warm (start at the old level or an earlier N*, x1.26 steps):
# 2 bracket + 3 bisect (26% -> 4.8%) + 2 confirm + 2 above = 9; cold (doubling from n0): ~14.
# Gate: the thermal wait, up to --gate-wait; 10 s a leg on average is a guess.
MODEL = {"start": 1.5, "old": 33.0, "probe": 5.0, "probes_warm": 9, "probes_cold": 14,
         "g2t": 90.0, "g2a": 40.0, "gate": 10.0}


def schedule(builds, rounds, trials, full):
    legs = []
    unit = 0

    def order(r):
        k = (r - 1) % len(builds)
        o = builds[k:] + builds[:k]
        return o if unit % 2 == 0 else o[::-1]

    for r in range(1, rounds + 1):
        for key, sid in trials:
            for b in order(r):
                legs.append({"round": r, "build": b, "kind": "old", "trial": key, "scene": sid})
                legs.append({"round": r, "build": b, "kind": "g2s", "scene": sid})
                if full:
                    legs.append({"round": r, "build": b, "kind": "g2t", "scene": sid})
            unit += 1
        for sid in EXTRA_SEARCH:
            for b in order(r):
                legs.append({"round": r, "build": b, "kind": "g2s", "scene": sid})
            unit += 1
        if full:
            for sid in REST_TIERS:
                for b in order(r):
                    legs.append({"round": r, "build": b, "kind": "g2t", "scene": sid})
                unit += 1
            for sid in ALLOC:
                for b in order(r):
                    legs.append({"round": r, "build": b, "kind": "g2a", "scene": sid})
                unit += 1
    return legs


def leg_name(leg):
    return "%s_%s" % (leg["kind"], leg.get("trial") or leg["scene"])


def leg_dir(out, leg):
    return os.path.join(out, "legs", "r%d" % leg["round"], leg["build"])


def tree_digests(dst):
    digests = {}
    for root, _, files in os.walk(dst):
        for fn in sorted(files):
            if fn.endswith(".pyc"):
                continue
            p = os.path.join(root, fn)
            digests[os.path.relpath(p, dst)] = hashlib.sha256(open(p, "rb").read()).hexdigest()
    return digests


def old_tree(out, expect=None):
    """The copy of the old Gauntlet. Made once; afterwards only verified (a resumed bridge
    must run the same old code it started with)."""
    dst = os.path.join(out, "old_tree", "gauntlet")
    if not os.path.isdir(dst):
        if expect is not None:
            raise SystemExit("resume: %s is missing (the schedule recorded its digests)" % dst)
        shutil.copytree(REPO_OLD, dst, ignore=shutil.ignore_patterns("__pycache__"))
    digests = tree_digests(dst)
    if expect is not None and digests != expect:
        raise SystemExit("resume: %s differs from the digests in schedule.json" % dst)
    return dst, digests


def run_old_leg(binary, leg, tree, work, opts, smoke):
    name = leg_name(leg)
    out = os.path.join(work, name + ".result.json")
    if os.path.exists(out):
        os.remove(out)
    rec = {"leg": name}
    if opts.get("gate"):
        rec["gate"] = hostenv.start_gate(opts.get("max_temp"), opts.get("max_load"), opts["gate_wait"])
    rec["before"] = hostenv.conditions()
    env = {"G2_OLD_TREE": tree, "G2_OLD_TRIAL": leg["trial"], "G2_OLD_OUT": out}
    if opts.get("lp_threads"):
        env["LP_NUM_THREADS"] = str(opts["lp_threads"])
    if smoke:
        env["G2_OLD_SMOKE"] = "1"
    def go(display, xv=None):
        rec["gl"] = hostenv.gl_info(display)
        hostenv.check_renderer(rec["gl"], None, opts.get("profile", "llvmpipe"))
        t0 = time.monotonic()
        rc, cpu = hostenv.run_engine(binary, OLD_SHIM, display, env, 1800, opts.get("mem"),
                                     os.path.join(work, name + ".log"), xvfb=xv)
        rec["wall_s"] = round(time.monotonic() - t0, 1)
        rec["cpu"] = cpu
        return rc

    if opts.get("display"):
        rc = go(opts["display"])
    else:
        with hostenv.Xvfb() as x:
            rc = go(x.display, x)
    rec["after"] = hostenv.conditions()
    rec["rc"] = rc
    rec["busy"] = runner.busy_leg(rec, opts)
    if not os.path.exists(out):
        raise hostenv.LegError("%s: exited %d, no result (log %s)" % (name, rc, os.path.join(work, name + ".log")))
    res = json.load(open(out))
    if rc != 0 or res.get("status") != "ok":
        raise hostenv.LegError("%s: exited %d: %s" % (name, rc, res.get("error")))
    res["leg"] = rec
    return res


def g2_job(doc, leg, smoke, resolution, start):
    sid = leg["scene"]
    if leg["kind"] == "g2s":
        jobs = runner.make_jobs(doc, [sid], smoke, do_tiers=False, do_search=True, search_ids=[sid],
                                resolution=resolution, starts={sid: start} if start else None)
    else:
        jobs = runner.make_jobs(doc, [sid], smoke, do_tiers=True, do_search=False)
    if len(jobs) != 1:
        raise SystemExit("bridge: %s gives %d jobs" % (leg_name(leg), len(jobs)))
    return jobs[0]


def warm_start(leg, done):
    """(n, where from) for a search leg, from the legs finished so far, or None."""
    b, sid, r = leg["build"], leg["scene"], leg["round"]
    prev = [(l["round"], res) for l, res in done
            if l["build"] == b and l["kind"] == "g2s" and l["scene"] == sid and l["round"] < r]
    if prev:
        rr, res = max(prev, key=lambda t: t[0])
        n = res["capacity"][0]["n_star"]
        if n:
            return (n, "N* r%d" % rr)
    old = [res for l, res in done
           if l["build"] == b and l["kind"] == "old" and l["scene"] == sid and l["round"] == r]
    if old:
        ml = old[-1]["result"].get("max_load")
        if ml:
            return (int(ml), "old max_load r%d" % r)
    return None


def leg_kind_key(leg):
    return (leg["kind"], leg["scene"])


def measured_times(dirs):
    """Median wall seconds per (kind, scene) of finished non-smoke legs under these bridge
    output dirs; and per (kind) the median startup overhead from smoke legs."""
    by, smoke_by, gates = {}, {}, []
    for d in dirs:
        sp = os.path.join(d, "schedule.json")
        if not os.path.exists(sp):
            continue
        smoke = json.load(open(sp)).get("smoke")
        for p in glob.glob(os.path.join(d, "legs", "r*", "*", "*.done.json")):
            res = json.load(open(p))
            leg = res.get("bridge_leg")
            if not leg:
                continue
            att = res.get("attempts") or [res.get("leg", {})]
            w = sum(a.get("wall_s", 0) for a in att)
            (smoke_by if smoke else by).setdefault(leg_kind_key(leg), []).append(w)
            if not smoke:
                gates.append(sum((a.get("gate") or {}).get("waited_s", 0) for a in att))
    med = lambda d: {k: statistics.median(v) for k, v in d.items()}
    return med(by), med(smoke_by), (statistics.mean(gates) if gates else None)


def estimate(legs, measured, smoke_times, doc, gate_s=None):
    """Seconds: (leg time, gate time, how many legs came from measurements)."""
    total = gate = 0.0
    from_meas = 0
    seen = set()
    for l in legs:
        k = leg_kind_key(l)
        start = smoke_times.get(k, MODEL["start"]) if smoke_times else MODEL["start"]
        if k in measured:
            t = measured[k]
            from_meas += 1
        elif l["kind"] == "old":
            t = MODEL["old"] + start
        elif l["kind"] == "g2s":
            warm = (l["build"], l["scene"]) in seen or l["scene"] in OLD_RAMP
            t = start + MODEL["probe"] * (MODEL["probes_warm"] if warm else MODEL["probes_cold"])
            seen.add((l["build"], l["scene"]))
        else:
            t = MODEL[l["kind"]]
        total += t
        gate += MODEL["gate"] if gate_s is None else gate_s
    return total, gate, from_meas


def summarize(out, builds, legs_done, errors, profile="llvmpipe", display=None):
    old = {}
    g2 = {}
    for leg, res in legs_done:
        b = leg["build"]
        if leg["kind"] == "old":
            old.setdefault(b, {}).setdefault(leg["trial"], []).append(res["result"]["max_load"])
        elif leg["kind"] == "g2s":
            for c in res.get("capacity", []):
                g2.setdefault(b, {}).setdefault(c["id"], []).append(c)
    rows = []
    L = ["# Bridge: old Gauntlet vs Gauntlet 2 (#781)", "",
         ("Profile llvmpipe (Xvfb, CPU rasterised)." if profile == "llvmpipe" else
          "Profile %s (on-screen, display %s)." % (profile, display)) +
         " Gauntlet 2 timing: submit + present.",
         "Old max_load: the old ramp's last passing load, per round. G2 level: the old ramp step "
         "that Gauntlet 2's N* falls on (largest k with round(base x growth^k) <= N*).", "",
         "**Not like for like, so `match` is a sanity check, not a pass/fail:** the old Gauntlet "
         "runs a 1024x768 window with its HUD drawn every frame and a 100 ms Timer tick, and "
         "judges a step on its own P95 over a 2 s hold; Gauntlet 2 runs 1280x720 with no HUD, "
         "ticks every 6 frames and judges P95 over 300 frames, confirmed 2 of 3. Expect G2 to "
         "differ where the HUD, the window size or the tick share of frames matters.", "",
         "| build | trial | old max_load (rounds) | G2 N* (rounds) | G2 bound | G2 level -> load (median N*) | match |",
         "|---|---|---|---|---|---|---|"]
    from search import gauntlet_level
    for b in builds:
        for key, sid in TRIALS:
            o = old.get(b, {}).get(key, [])
            cs = g2.get(b, {}).get(sid, [])
            if not o and not cs:
                continue
            ns = [c["n_star"] for c in cs]
            bounds = sorted({c["bound"] for c in cs})
            lvl = None
            if ns:
                base, growth = OLD_RAMP[sid]
                lvl = gauntlet_level(int(statistics.median(ns)), base, growth)
            om = statistics.median(o) if o else None
            match = "-"
            if lvl is not None and om is not None:
                match = "yes" if lvl[1] == om else ("G2 higher" if lvl[1] > om else "G2 lower")
            rows.append({"build": b, "trial": key, "old_max_load": o, "g2_n_star": ns, "g2_bounds": bounds,
                         "g2_level": lvl, "match": match})
            L.append("| %s | %s | %s | %s | %s | %s | %s |" % (b, key, o, ns, ",".join(bounds), lvl, match))
        cs = g2.get(b, {}).get("C2", [])
        if cs:
            rows.append({"build": b, "scene": "C2", "g2_n_star": [c["n_star"] for c in cs]})
            L.append("| %s | C2 entity_churn | - | %s | %s | - | - |" % (
                b, [c["n_star"] for c in cs], ",".join(sorted({c["bound"] for c in cs}))))
    busy = [(l, res) for l, res in legs_done if (res.get("leg") or {}).get("busy")]
    if busy:
        L += ["", "## Busy legs (other processes over the threshold on every attempt)", ""]
        L += ["- r%d %s %s: %.2f other cores" % (l["round"], l["build"], leg_name(l),
                                                 res["leg"]["cpu"]["other_cores"]) for l, res in busy]
    if errors:
        L += ["", "## Failed legs", ""] + ["- %s" % e for e in errors]
    with open(os.path.join(out, "summary.md"), "w") as f:
        f.write("\n".join(L) + "\n")
    with open(os.path.join(out, "summary.json"), "w") as f:
        json.dump({"rows": rows, "errors": errors}, f, indent=1)
    print("\n".join(L))


def read_builds(args):
    specs = list(args.build or [])
    if args.builds_file:
        for line in open(args.builds_file):
            line = line.split("#", 1)[0].strip()
            if line:
                specs.append(line)
    if not specs:
        raise SystemExit("no builds: give --build NAME=PATH or --builds-file FILE")
    builds, order = {}, []
    for spec in specs:
        name, _, path = spec.partition("=")
        name, path = name.strip(), path.strip()
        if not name or not path:
            raise SystemExit("a build is NAME=PATH, got %r" % spec)
        if name in builds:
            raise SystemExit("build %s given twice" % name)
        path = os.path.abspath(os.path.expanduser(path))
        if not args.dry_run and not os.access(path, os.X_OK):
            raise SystemExit("not an executable: %s" % path)
        builds[name] = path
        order.append(name)
    return builds, order


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--build", action="append", help="NAME=/path/to/mcrogueface (in order)")
    ap.add_argument("--builds-file", help="a file of NAME=PATH lines (# comments)")
    ap.add_argument("--out", required=True)
    ap.add_argument("--rounds", type=int, default=3)
    ap.add_argument("--full", action="store_true", help="also the fixed tiers (S, C, B) and the A scenes")
    ap.add_argument("--smoke", action="store_true", help="tiny legs: proves every leg runs on every build")
    ap.add_argument("--dry-run", action="store_true", help="print the leg schedule and the time estimate")
    ap.add_argument("--estimate-from", nargs="*", default=None,
                    help="bridge output dirs whose finished legs time the estimate (default: --out)")
    ap.add_argument("--resume", action="store_true", help="continue the bridge in --out")
    ap.add_argument("--trials", default=None, help="comma-separated old trial keys (default all six)")
    ap.add_argument("--resolution", type=float, default=None,
                    help="search steps per old Gauntlet level (default: suite.toml, 10)")
    ap.add_argument("--keep-going", action="store_true")
    ap.add_argument("--mem", default=os.environ.get("GAUNTLET_MEM", "4G"))
    ap.add_argument("--no-cgroup", action="store_true")
    ap.add_argument("--max-load", type=float, default=None, help="also wait (bounded) for load below this")
    ap.add_argument("--max-temp", type=float, default=80.0,
                    help="wait (bounded) for the CPU package below this, C (default 80: ~7 over idle)")
    ap.add_argument("--gate-wait", type=float, default=30,
                    help="longest thermal wait before a leg (s, default 30); the leg then runs, flagged hot_start")
    ap.add_argument("--lp-threads", type=int, default=4, help="LP_NUM_THREADS (default 4, the physical cores)")
    ap.add_argument("--busy-margin", type=float, default=runner.BUSY_MARGIN,
                    help="a leg is contaminated when other processes used this many cores over the "
                         "background measured at the start (default 1)")
    ap.add_argument("--busy-retries", type=int, default=1, help="re-runs of a contaminated leg")
    ap.add_argument("--suite", default=runner.SUITE_PATH)
    ap.add_argument("--display", default=None,
                    help="run every leg on this X display instead of a private Xvfb")
    ap.add_argument("--profile", default="llvmpipe", choices=("llvmpipe", "gpu"),
                    help="renderer the legs must get (checked per leg with glxinfo -B)")
    ap.add_argument("--allow-desktop", action="store_true",
                    help="permit --display :0 (on-screen runs on the user's desktop)")
    args = ap.parse_args(argv)
    hostenv.ALLOW_DESKTOP = args.allow_desktop

    out = os.path.abspath(args.out)
    sched_path = os.path.join(out, "schedule.json")
    sched = None
    if os.path.exists(sched_path) and not args.dry_run:
        if not args.resume:
            raise SystemExit("%s exists: pass --resume to continue it, or use another --out" % sched_path)
        sched = json.load(open(sched_path))
        builds = sched["builds"]
        order = sched["order"]
        legs = sched["legs"]
        smoke = sched["smoke"]
        resolution = sched.get("resolution")
    else:
        if args.resume and not args.dry_run:
            raise SystemExit("--resume: no %s" % sched_path)
        builds, order = read_builds(args)
        trials = TRIALS
        if args.trials:
            want = args.trials.split(",")
            trials = [t for t in TRIALS if t[0] in want]
            if len(trials) != len(want):
                raise SystemExit("unknown trial in %r" % args.trials)
        legs = schedule(order, args.rounds, trials, args.full)
        smoke = args.smoke
        resolution = args.resolution
    doc = runner.load_suite(args.suite)

    if args.dry_run:
        dirs = args.estimate_from if args.estimate_from is not None else [out]
        measured, smoke_t, gate_s = measured_times(dirs)
        for i, l in enumerate(legs):
            print("%4d  r%d  %-12s %-4s %s" % (i + 1, l["round"], l["build"], l["kind"], l.get("trial") or l["scene"]))
        if smoke:
            t = sum(smoke_t.get(leg_kind_key(l), 1.0) for l in legs)
            print("%d smoke legs: ~%.1f min of leg time (from measured smoke legs) + thermal waits"
                  % (len(legs), t / 60))
            return 0
        t, g, nm = estimate(legs, measured, smoke_t, doc, gate_s)
        print("%d legs: %.2f h of leg time + %.2f h of thermal waits (%.0f s a leg, %s) = %.2f h. "
              "%d legs timed from measured scored legs, the rest from the model %s; startup per leg from %s."
              % (len(legs), t / 3600, g / 3600, MODEL["gate"] if gate_s is None else gate_s,
                 "model" if gate_s is None else "measured", (t + g) / 3600, nm, MODEL,
                 "measured smoke legs" if smoke_t else "the model"))
        return 0

    os.makedirs(out, exist_ok=True)
    tree, digests = old_tree(out, sched["old_tree_sha256"] if sched else None)
    if sched is None:
        facts = {n: hostenv.build_facts(p) for n, p in builds.items()}
        with open(sched_path, "w") as f:
            json.dump({"builds": builds, "order": order, "build_facts": facts, "rounds": args.rounds,
                       "smoke": smoke, "full": args.full, "profile": args.profile, "display": args.display, "resolution": resolution, "legs": legs,
                       "old_tree_sha256": digests, "suite": runner.suite_header(doc),
                       "machine": hostenv.machine()}, f, indent=1)
    elif sched["suite"]["engine_files_hash"] != runner.engine_files_hash() \
            or sched["suite"]["suite_hash"] != doc["_hash"]:
        raise SystemExit("resume: suite.toml or the engine-side files changed since this bridge started")
    if sched is not None and (sched.get("profile", "llvmpipe") != args.profile or sched.get("display") != args.display):
        raise SystemExit("resume: --profile/--display differ from the ones this bridge started with")
    opts = {"gate": True, "max_load": args.max_load, "max_temp": args.max_temp,
            "gate_wait": 5 if smoke else args.gate_wait, "mem": None if args.no_cgroup else args.mem,
            "display": args.display, "profile": args.profile, "rss_ceiling_mb": 3000,
            "lp_threads": (args.lp_threads or None) if args.profile == "llvmpipe" else None}
    bg, opts["busy_cores"] = runner.busy_threshold(args.busy_margin)
    with open(os.path.join(out, "background-%d.json" % int(time.time())), "w") as f:
        json.dump({"background_cores": bg, "busy_cores": opts["busy_cores"]}, f)
    records = {}
    done = []
    errors = []
    t_start = time.monotonic()
    resumed = 0
    for i, leg in enumerate(legs):
        b = leg["build"]
        work = leg_dir(out, leg)
        os.makedirs(work, exist_ok=True)
        done_path = os.path.join(work, leg_name(leg) + ".done.json")
        res = None
        if os.path.exists(done_path):
            res = json.load(open(done_path))
            resumed += 1
        else:
            print("[bridge] %d/%d r%d %s %s (%.1f min elapsed)" % (
                i + 1, len(legs), leg["round"], b, leg_name(leg), (time.monotonic() - t_start) / 60))
            sys.stdout.flush()
            attempts = []
            try:
                for attempt in range(1 + max(0, args.busy_retries)):
                    if leg["kind"] == "old":
                        res = run_old_leg(builds[b], leg, tree, work, opts, smoke)
                    else:
                        start = warm_start(leg, done) if leg["kind"] == "g2s" else None
                        res = runner.run_job(builds[b], g2_job(doc, leg, smoke, resolution, start), work, opts)
                    lg = res["leg"]
                    attempts.append(lg)
                    print("[bridge]   %.1f s, other CPU %.2f cores, load %.2f, %s C%s" % (
                        lg["wall_s"], lg["cpu"]["other_cores"] or 0, lg["before"]["load1"],
                        lg["before"].get("temp_c"), "  BUSY" if lg["busy"] else ""))
                    if not lg["busy"]:
                        break
            except hostenv.LegError as ex:
                msg = "r%d %s %s: %s" % (leg["round"], b, leg_name(leg), ex)
                print("[bridge] FAILED " + msg)
                errors.append(msg)
                if not args.keep_going:
                    break
                continue
            res["attempts"] = attempts
            res["bridge_leg"] = leg
            tmp = done_path + ".tmp"
            with open(tmp, "w") as f:
                json.dump(res, f, indent=1)
            os.replace(tmp, done_path)
        done.append((leg, res))
        if leg["kind"] != "old":
            key = (b, leg["round"])
            if key not in records:
                records[key] = runner.new_record(doc, builds[b], b, args.profile, smoke)
            runner.absorb(records[key], res)
    os.makedirs(os.path.join(out, "runs"), exist_ok=True)
    for (b, r), rec in records.items():
        rec["conditions"].update({"load_after": hostenv.load1(), "temp_after_c": hostenv.cpu_temp_c()})
        rec["scores"] = runner.compute_scores(rec, doc)
        rec["finished"] = time.strftime("%Y-%m-%dT%H:%M:%S%z")
        with open(os.path.join(out, "runs", "%s.r%d.json" % (b, r)), "w") as f:
            json.dump(rec, f, indent=1)
    summarize(out, order, done, errors, args.profile, args.display)
    print("[bridge] %d legs (%d read back) in %.1f min; results under %s" % (
        len(done), resumed, (time.monotonic() - t_start) / 60, out))
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
