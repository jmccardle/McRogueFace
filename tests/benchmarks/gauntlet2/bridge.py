#!/usr/bin/env python3
"""Bridge: the old Gauntlet and Gauntlet 2 on the same builds, interleaved (#781).

  bridge.py --build v060-sfml=/path/build/mcrogueface --build rb-sfml=... [...]
            --out DIR [--rounds 3] [--smoke] [--dry-run]

For each round, for each old trial, for each build in turn (A, B, C, ..., A, B, C, ...):
  old   the old Gauntlet's own ramp for that trial (bridge_old_trial.py, unmodified code
        from a COPY of tests/benchmarks/gauntlet made under DIR, so nothing in the repo,
        not even baseline/gauntlet/latest.json, is written);
  g2s   Gauntlet 2's capacity search on the matching S scene (gives the Gauntlet view);
  g2t   Gauntlet 2's fixed tiers on that S scene.
Then, still per round and interleaved across builds, the rest of Gauntlet 2: C1-C3, B1-B3
(tiers), C2's capacity search, and A1-A8.

Every leg: its own private Xvfb (-noreset, 1920x1080), the quiet-machine gate first
(1-minute load < --max-load; skipped with --smoke), load and CPU temperature recorded
before and after, `glxinfo -B` on the leg's display must report llvmpipe (and G2 legs also
check the GL driver the engine process mapped), the engine in a memory cgroup.

Output under DIR:
  schedule.json             the leg list
  old_tree/                 the copy of the old Gauntlet the old legs ran
  legs/rN/<build>/<leg>.*   every leg's job, log and result
  runs/<build>.rN.json      Gauntlet 2 run record per build and round (runner.py compare input)
  summary.md, summary.json  old Gauntlet max_load vs Gauntlet 2's derived level, per build
A failed leg stops the bridge (--keep-going to continue); the summary says what failed.
"""
import argparse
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
REST_TIERS = ["C1", "C2", "C3", "B1", "B2", "B3"]
REST_SEARCH = ["C2"]
ALLOC = ["A1", "A2", "A3", "A4", "A6", "A7", "A8"]

# wall-time model for --dry-run (seconds per leg, llvmpipe, scored windows); a guess, not
# a measurement: old ramp ~3 s per step x ~8 steps; a search ~14 probes x ~8 s; a tier window
# ~1440 frames per tier, the top tier near its 60 s cap; startup ~3 s.
EST = {"old": 30, "g2s": 120, "g2t": 90, "g2a": 40}
EST_SMOKE = {"old": 6, "g2s": 4, "g2t": 3, "g2a": 3}


def schedule(builds, rounds, trials, rest, smoke):
    legs = []
    for r in range(1, rounds + 1):
        for key, sid in trials:
            for b in builds:
                legs.append({"round": r, "build": b, "kind": "old", "trial": key, "scene": sid})
                legs.append({"round": r, "build": b, "kind": "g2s", "scene": sid})
                legs.append({"round": r, "build": b, "kind": "g2t", "scene": sid})
        if rest:
            for sid in REST_TIERS:
                for b in builds:
                    legs.append({"round": r, "build": b, "kind": "g2t", "scene": sid})
                    if sid in REST_SEARCH:
                        legs.append({"round": r, "build": b, "kind": "g2s", "scene": sid})
            for sid in ALLOC:
                for b in builds:
                    legs.append({"round": r, "build": b, "kind": "g2a", "scene": sid})
    return legs


def leg_name(leg):
    return "%s_%s" % (leg["kind"], leg.get("trial") or leg["scene"])


def copy_old_tree(out):
    dst = os.path.join(out, "old_tree", "gauntlet")
    if os.path.isdir(dst):
        shutil.rmtree(dst)
    shutil.copytree(REPO_OLD, dst, ignore=shutil.ignore_patterns("__pycache__"))
    digests = {}
    for root, _, files in os.walk(dst):
        for fn in sorted(files):
            p = os.path.join(root, fn)
            digests[os.path.relpath(p, dst)] = hashlib.sha256(open(p, "rb").read()).hexdigest()
    return dst, digests


def run_old_leg(binary, leg, tree, work, opts, smoke):
    name = leg_name(leg)
    out = os.path.join(work, name + ".result.json")
    if os.path.exists(out):
        os.remove(out)
    rec = {"leg": name}
    if opts.get("gate"):
        rec["gate"] = hostenv.quiet_gate(opts["max_load"], opts.get("max_temp"), opts["gate_wait"])
    rec["before"] = hostenv.conditions()
    env = {"G2_OLD_TREE": tree, "G2_OLD_TRIAL": leg["trial"], "G2_OLD_OUT": out}
    if smoke:
        env["G2_OLD_SMOKE"] = "1"
    with hostenv.Xvfb() as x:
        rec["gl"] = hostenv.gl_info(x.display)
        hostenv.check_renderer(rec["gl"], None, "llvmpipe")
        t0 = time.monotonic()
        rc = hostenv.run_engine(binary, OLD_SHIM, x.display, env, 1800, opts.get("mem"),
                                os.path.join(work, name + ".log"))
        rec["wall_s"] = round(time.monotonic() - t0, 1)
    rec["after"] = hostenv.conditions()
    rec["rc"] = rc
    if not os.path.exists(out):
        raise hostenv.LegError("%s: exited %d, no result (log %s)" % (name, rc, os.path.join(work, name + ".log")))
    res = json.load(open(out))
    if rc != 0 or res.get("status") != "ok":
        raise hostenv.LegError("%s: exited %d: %s" % (name, rc, res.get("error")))
    res["leg"] = rec
    with open(out, "w") as f:
        json.dump(res, f, indent=1)
    return res


def g2_job(doc, leg, smoke):
    sid = leg["scene"]
    if leg["kind"] == "g2s":
        jobs = runner.make_jobs(doc, [sid], smoke, do_tiers=False, do_search=True, search_ids=[sid])
    else:
        jobs = runner.make_jobs(doc, [sid], smoke, do_tiers=True, do_search=False)
    if len(jobs) != 1:
        raise SystemExit("bridge: %s gives %d jobs" % (leg_name(leg), len(jobs)))
    return jobs[0]


def summarize(out, builds, legs_done, errors):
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
         "Profile llvmpipe (Xvfb, CPU rasterised). Gauntlet 2 timing: submit + present.",
         "Old max_load: the old ramp's last passing load, per round. G2 level: the old ramp step "
         "that Gauntlet 2's N* falls on (largest k with round(base x growth^k) <= N*); the mapping "
         "holds if it matches the old Gauntlet's own step.", "",
         "| build | trial | old max_load (rounds) | G2 N* (rounds) | G2 level -> load (median N*) | match |",
         "|---|---|---|---|---|---|"]
    from search import gauntlet_level
    for b in builds:
        for key, sid in TRIALS:
            o = old.get(b, {}).get(key, [])
            cs = g2.get(b, {}).get(sid, [])
            if not o and not cs:
                continue
            ns = [c["n_star"] for c in cs]
            lvl = None
            if ns:
                base, growth = OLD_RAMP[sid]
                lvl = gauntlet_level(int(statistics.median(ns)), base, growth)
            om = statistics.median(o) if o else None
            match = "-"
            if lvl is not None and om is not None:
                match = "yes" if lvl[1] == om else ("G2 higher" if lvl[1] > om else "G2 lower")
            rows.append({"build": b, "trial": key, "old_max_load": o, "g2_n_star": ns,
                         "g2_level": lvl, "match": match})
            L.append("| %s | %s | %s | %s | %s | %s |" % (b, key, o, ns, lvl, match))
    if errors:
        L += ["", "## Failed legs", ""] + ["- %s" % e for e in errors]
    with open(os.path.join(out, "summary.md"), "w") as f:
        f.write("\n".join(L) + "\n")
    with open(os.path.join(out, "summary.json"), "w") as f:
        json.dump({"rows": rows, "errors": errors}, f, indent=1)
    print("\n".join(L))


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--build", action="append", required=True, help="NAME=/path/to/mcrogueface (in order)")
    ap.add_argument("--out", required=True)
    ap.add_argument("--rounds", type=int, default=3)
    ap.add_argument("--smoke", action="store_true", help="tiny legs: proves every leg runs on every build")
    ap.add_argument("--dry-run", action="store_true", help="print the leg schedule and the time estimate")
    ap.add_argument("--trials", default=None, help="comma-separated old trial keys (default all six)")
    ap.add_argument("--no-rest", action="store_true", help="only the six trials (no C/B/A scenes)")
    ap.add_argument("--keep-going", action="store_true")
    ap.add_argument("--mem", default=os.environ.get("GAUNTLET_MEM", "4G"))
    ap.add_argument("--no-cgroup", action="store_true")
    ap.add_argument("--max-load", type=float, default=1.0)
    ap.add_argument("--max-temp", type=float, default=None)
    ap.add_argument("--gate-wait", type=float, default=900)
    ap.add_argument("--suite", default=runner.SUITE_PATH)
    args = ap.parse_args(argv)

    builds = {}
    order = []
    for spec in args.build:
        name, _, path = spec.partition("=")
        if not name or not path:
            raise SystemExit("--build wants NAME=PATH, got %r" % spec)
        path = os.path.abspath(path)
        if not args.dry_run and not os.access(path, os.X_OK):
            raise SystemExit("not an executable: %s" % path)
        builds[name] = path
        order.append(name)
    trials = TRIALS
    if args.trials:
        want = args.trials.split(",")
        trials = [t for t in TRIALS if t[0] in want]
        if len(trials) != len(want):
            raise SystemExit("unknown trial in %r" % args.trials)
    legs = schedule(order, args.rounds, trials, not args.no_rest, args.smoke)
    est = EST_SMOKE if args.smoke else EST
    total = sum(est[l["kind"]] for l in legs)
    if args.dry_run:
        for i, l in enumerate(legs):
            print("%4d  r%d  %-12s %-4s %s" % (i + 1, l["round"], l["build"], l["kind"], l.get("trial") or l["scene"]))
        print("%d legs, estimated %.1f h of leg time (+ quiet-gate waits); model: %s"
              % (len(legs), total / 3600.0, est))
        return 0

    out = os.path.abspath(args.out)
    os.makedirs(out, exist_ok=True)
    doc = runner.load_suite(args.suite)
    tree, digests = copy_old_tree(out)
    facts = {n: hostenv.build_facts(p) for n, p in builds.items()}
    with open(os.path.join(out, "schedule.json"), "w") as f:
        json.dump({"builds": builds, "build_facts": facts, "rounds": args.rounds, "smoke": args.smoke,
                   "legs": legs, "old_tree_sha256": digests, "suite": runner.suite_header(doc),
                   "machine": hostenv.machine(), "estimate_s": total}, f, indent=1)
    opts = {"gate": not args.smoke, "max_load": args.max_load, "max_temp": args.max_temp,
            "gate_wait": args.gate_wait, "mem": None if args.no_cgroup else args.mem,
            "display": None, "profile": "llvmpipe", "rss_ceiling_mb": 3000}
    records = {}
    done = []
    errors = []
    t_start = time.monotonic()
    for i, leg in enumerate(legs):
        b = leg["build"]
        work = os.path.join(out, "legs", "r%d" % leg["round"], b)
        os.makedirs(work, exist_ok=True)
        print("[bridge] %d/%d r%d %s %s (%.0f min elapsed)" % (
            i + 1, len(legs), leg["round"], b, leg_name(leg), (time.monotonic() - t_start) / 60))
        sys.stdout.flush()
        try:
            if leg["kind"] == "old":
                res = run_old_leg(builds[b], leg, tree, work, opts, args.smoke)
            else:
                res = runner.run_job(builds[b], g2_job(doc, leg, args.smoke), work, opts)
                key = (b, leg["round"])
                if key not in records:
                    records[key] = runner.new_record(doc, builds[b], b, "llvmpipe", args.smoke)
                runner.absorb(records[key], res)
        except hostenv.LegError as ex:
            msg = "r%d %s %s: %s" % (leg["round"], b, leg_name(leg), ex)
            print("[bridge] FAILED " + msg)
            errors.append(msg)
            if not args.keep_going:
                break
            continue
        done.append((leg, res))
    os.makedirs(os.path.join(out, "runs"), exist_ok=True)
    for (b, r), rec in records.items():
        rec["scores"] = runner.compute_scores(rec, doc)
        rec["finished"] = time.strftime("%Y-%m-%dT%H:%M:%S%z")
        with open(os.path.join(out, "runs", "%s.r%d.json" % (b, r)), "w") as f:
            json.dump(rec, f, indent=1)
    summarize(out, order, done, errors)
    print("[bridge] %d legs in %.1f min; results under %s" % (len(done), (time.monotonic() - t_start) / 60, out))
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
