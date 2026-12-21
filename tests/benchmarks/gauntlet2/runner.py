#!/usr/bin/env python3
"""Gauntlet 2 runner (#781). Host python3; starts one engine process per job.

  runner.py run --bin build/mcrogueface [--smoke] [--scenes S1,S2,...] [--search]
                [--out DIR] [--label NAME] [--profile llvmpipe|gpu]
  runner.py compare --a A1.json [A2.json ...] --b B1.json [...] [--aa AA.json] [--out report.md]
  runner.py report RUN.json
  runner.py calibrate --bin build/mcrogueface --out DIR      (spec D4; see README.md)

`run` writes DIR/run.json (spec section 11.1, raw frame arrays included) and DIR/report.md.
Every engine process runs windowed on its own private Xvfb server (or --display), inside a
memory cgroup (systemd-run, MemoryMax=--mem) unless --no-cgroup. Scored (non-smoke) runs wait
on the quiet-machine gate before each job.
"""
import argparse
import hashlib
import json
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import hostenv  # noqa: E402
import report  # noqa: E402
import stats  # noqa: E402

try:
    import tomllib
except ImportError:  # pragma: no cover
    sys.exit("runner.py needs Python 3.11+ (tomllib)")

SUITE_PATH = os.path.join(HERE, "suite.toml")
ENGINE_MAIN = os.path.join(HERE, "engine_main.py")
ORDER = ["S1", "S2", "S3", "S4", "S5", "S6", "C1", "C2", "C3", "B1", "B2", "B3",
         "A1", "A2", "A3", "A4", "A6", "A7", "A8", "X1"]


# ---------------------------------------------------------------- suite
def load_suite(path=SUITE_PATH):
    raw = open(path, "rb").read()
    doc = tomllib.loads(raw.decode("utf-8"))
    doc["_hash"] = hashlib.sha256(raw).hexdigest()
    return doc


ENGINE_FILES = ("harness.py", "stats.py", "search.py", "alloc.py", "engine_main.py", "safety.py")


def engine_files_hash():
    """sha256 over the code that runs inside the engine (scenes/ and ENGINE_FILES), by
    relative path and content: two runs with the same hash measured the same thing."""
    names = list(ENGINE_FILES)
    sd = os.path.join(HERE, "scenes")
    names += sorted("scenes/" + n for n in os.listdir(sd) if n.endswith(".py"))
    h = hashlib.sha256()
    for n in names:
        h.update(n.encode() + b"\0")
        h.update(open(os.path.join(HERE, n), "rb").read())
        h.update(b"\0")
    return h.hexdigest()


def gauntlet2_commit():
    """The git commit of this directory, with "-dirty" if gauntlet2/ has local changes."""
    try:
        c = subprocess.run(["git", "-C", HERE, "rev-parse", "HEAD"], capture_output=True, text=True,
                           check=True).stdout.strip()
        d = subprocess.run(["git", "-C", HERE, "status", "--porcelain", "--", "."], capture_output=True,
                           text=True, check=True).stdout.strip()
        return c + ("-dirty" if d else "")
    except (OSError, subprocess.CalledProcessError):
        return None


def suite_header(doc):
    s = doc["suite"]
    return {"name": s["name"], "version": s["version"], "frozen": s["frozen"], "suite_hash": doc["_hash"],
            "engine_files_hash": engine_files_hash(), "gauntlet2_commit": gauntlet2_commit()}


def search_tol(doc, sid, resolution=None):
    """The relative resolution of a scene's search: growth ** (1 / resolution) - 1."""
    import search as search_mod
    res = float(resolution if resolution else doc["search"]["resolution"])
    return search_mod.resolution_tol(float(doc["scenes"][sid]["search"]["growth"]), res), res


def scored_ids(doc):
    return [i for i in ORDER if i in doc["scenes"] and doc["scenes"][i].get("scored", True)]


def family(sid):
    return sid[0]


def window_cfg(doc, smoke, search):
    if smoke:
        sm = doc["smoke"]
        if search:
            return {"settle": sm["search_settle"], "warmup": sm["search_warmup"],
                    "measured": sm["search_measured"], "cap_s": sm["cap_s"]}
        return {k: sm[k] for k in ("settle", "warmup", "measured", "cap_s")}
    return dict(doc["search_window" if search else "window"])


def params_for(doc, sid, smoke):
    sc = doc["scenes"][sid]
    p = dict(sc.get("params", {}))
    if smoke:
        p.update(sc.get("smoke_params", {}))
    return p


def make_jobs(doc, ids, smoke, do_tiers=True, do_search=False, criterion=None, search_ids=None,
              resolution=None, starts=None):
    """The job list for a run, in suite order: per scene, its tiers (or alloc) job, then its
    capacity search if requested. starts: {scene id: (n, where from)} warm starts the
    bracket there (a previous N*, or the old Gauntlet's level), with the smaller warm
    factor; otherwise the search starts cold at n0 and doubles."""
    hdr = suite_header(doc)
    want_search = set(search_ids if search_ids is not None else
                      doc["score"]["capacity_set"] + doc["score"]["gauntlet_view"])
    jobs = []
    for sid in ids:
        sc = doc["scenes"][sid]
        base = {"suite": hdr, "scene": sid, "params": params_for(doc, sid, smoke), "smoke": smoke,
                "event_k": doc["suite"]["event_k"], "mem_budget_mb": doc["search"]["mem_budget_mb"]}
        if family(sid) == "A":
            if do_tiers:
                jobs.append(dict(base, kind="alloc"))
            continue
        if do_tiers and "tiers" in sc:
            jobs.append(dict(base, kind="tiers", tiers=sc["smoke_tiers" if smoke else "tiers"],
                             window=window_cfg(doc, smoke, False)))
        if do_search and sid in want_search and "search" in sc:
            s = doc["search"]
            max_n = sc["search"]["max_n"]
            if smoke:   # smoke proves the code path; it must not search for real
                max_n = min(max_n, sc["search"]["n0"] * 4)
            tol, res = search_tol(doc, sid, resolution)
            sj = {"n0": sc["search"]["n0"], "max_n": max_n, "tol": tol, "resolution": res,
                  "growth": sc["search"]["growth"],
                  "confirm": s["confirm"], "need": s["need"], "criterion": criterion or s["criterion"],
                  "budget_ms": doc["suite"]["budget_ms"], "mem_budget_mb": s["mem_budget_mb"],
                  "window": window_cfg(doc, smoke, True)}
            st = (starts or {}).get(sid)
            if st and st[0]:
                sj.update(start=max(1, min(int(st[0]), max_n)), start_from=st[1],
                          factor=float(s.get("warm_factor", 1.26)))
            jobs.append(dict(base, kind="search", search=sj))
    return jobs


def job_name(job):
    return "%s_%s" % (job["scene"], job["kind"])


def job_timeout(job):
    if job["kind"] == "search":
        w = job["search"]["window"]
        return int(80 * (w["cap_s"] + 10) + 120)   # max_probes x (window cap + settle slack)
    if job["kind"] == "tiers":
        w = job["window"]
        return int(len(job["tiers"]) * (w["cap_s"] + 120) + 120)
    return 1800


# ---------------------------------------------------------------- one job = one engine process
def run_job(binary, job, work_dir, opts, log=print):
    """Run one job in a fresh engine process. Returns the engine's result dict, plus a
    `leg` record (conditions, renderer). Raises hostenv.LegError on any failure."""
    name = job_name(job)
    job = dict(job, out=os.path.join(work_dir, name + ".result.json"),
               rss_ceiling_mb=opts.get("rss_ceiling_mb", 3000), gc_frozen=opts.get("gc_frozen", False))
    job_path = os.path.join(work_dir, name + ".job.json")
    with open(job_path, "w") as f:
        json.dump(job, f, indent=1)
    if os.path.exists(job["out"]):
        os.remove(job["out"])
    leg = {"job": name}
    if opts.get("gate"):
        leg["gate"] = hostenv.start_gate(opts.get("max_temp"), opts.get("max_load"),
                                         opts.get("gate_wait", 120), log=log)
    leg["before"] = hostenv.conditions()
    env = {"G2_JOB": job_path}
    if opts.get("lp_threads"):
        env["LP_NUM_THREADS"] = str(opts["lp_threads"])

    def go(display, xv=None):
        info = hostenv.gl_info(display)
        leg["gl"] = info
        t0 = time.monotonic()
        rc, cpu = hostenv.run_engine(binary, ENGINE_MAIN, display, env,
                                     opts.get("timeout") or job_timeout(job), opts.get("mem"),
                                     os.path.join(work_dir, name + ".log"), xvfb=xv)
        leg["wall_s"] = round(time.monotonic() - t0, 1)
        leg["cpu"] = cpu
        return rc

    if opts.get("display"):
        rc = go(opts["display"])
    else:
        with hostenv.Xvfb() as x:
            rc = go(x.display, x)
    leg["after"] = hostenv.conditions()
    leg["busy"] = busy_leg(leg, opts)
    leg["rc"] = rc
    if not os.path.exists(job["out"]):
        raise hostenv.LegError("%s: engine exited %d and wrote no result (log: %s)"
                               % (name, rc, os.path.join(work_dir, name + ".log")))
    res = json.load(open(job["out"]))
    res["leg"] = leg
    if rc != 0 or res.get("status") != "ok":
        raise hostenv.LegError("%s: engine exited %d: %s (log: %s)" % (
            name, rc, res.get("error"), os.path.join(work_dir, name + ".log")))
    hostenv.check_renderer(leg["gl"], res.get("gl_libs"), opts.get("profile", "llvmpipe"))
    return res


BUSY_MARGIN = 1.0


def busy_leg(leg, opts):
    """A leg is busy (contaminated) when other processes used more than opts["busy_cores"]
    cores on average while it ran: the background measured before the run
    (hostenv.background_cores) plus --busy-margin (default 1 core). A desktop's own idle
    load is not contamination; a compile or a video call starting is. Recorded, never hidden."""
    oc = (leg.get("cpu") or {}).get("other_cores")
    return oc is not None and opts.get("busy_cores") is not None and oc > float(opts["busy_cores"])


def busy_threshold(margin, log=print):
    bg = hostenv.background_cores()
    log("[g2] background CPU %.2f cores; a leg is busy above %.2f" % (bg, bg + margin))
    return bg, bg + margin


# ---------------------------------------------------------------- scores
def compute_scores(record, doc, reference=None):
    cap = {c["id"]: c for c in record["capacity"]}
    sc = {"capacity_objects": None, "throughput_fps": None, "smoothness_fps": None}
    cset = doc["score"]["capacity_set"]
    missing = [i for i in cset if i not in cap or not cap[i]["n_star"]]
    if not missing:
        sc["capacity_objects"] = round(stats.geomean(cap[i]["n_star"] for i in cset), 1)
        sc["capacity_bounds"] = {i: cap[i]["bound"] for i in cset}
    else:
        sc["capacity_missing"] = missing
    wins = [w for w in record["scenes"] if family(w["id"]) in "SCB"]
    if wins:
        sc["throughput_fps"] = round(1000.0 / stats.geomean(w["stats"]["p50_ms"] for w in wins), 2)
        sc["smoothness_fps"] = round(1000.0 / stats.geomean(w["stats"]["p99_ms"] for w in wins), 2)
        sc["windows"] = len(wins)
    if reference:
        ref = reference["scores"]
        report.check_comparable([reference, record])
        idx = {"reference": reference.get("label")}
        for k, name in (("capacity_objects", "capacity"), ("throughput_fps", "throughput"),
                        ("smoothness_fps", "smoothness")):
            if sc.get(k) and ref.get(k):
                idx[name] = round(1000.0 * sc[k] / ref[k], 1)
        sc["indexed"] = idx
    return sc


# ---------------------------------------------------------------- run
def new_record(doc, binary, label, profile, smoke):
    return {
        "suite": suite_header(doc),
        "label": label,
        "smoke": smoke,
        "build": hostenv.build_facts(binary),
        "machine": hostenv.machine(),
        "profile": profile,
        "timing_mode": "submit_present",
        "started": time.strftime("%Y-%m-%dT%H:%M:%S%z"),
        "conditions": {"load_before": hostenv.load1(), "temp_before_c": hostenv.cpu_temp_c()},
        "scenes": [], "capacity": [], "allocation": [], "legs": [], "errors": [],
    }


def absorb(record, res):
    record["scenes"].extend(res.get("scenes", []))
    record["capacity"].extend(res.get("capacity", []))
    record["allocation"].extend(res.get("allocation", []))
    leg = dict(res["leg"])
    leg["gl_libs"] = res.get("gl_libs")
    leg["window_readback"] = res.get("window_readback")
    leg["engine"] = res.get("engine")
    record["legs"].append(leg)
    if res.get("engine") and "engine" not in record["build"]:
        record["build"]["engine"] = res["engine"]
    if leg.get("gl") and "gl_renderer" not in record["machine"]:
        record["machine"].update(leg["gl"])


def opts_from(args, smoke):
    gate = (not smoke) if args.gate is None else args.gate
    return {"gate": gate, "max_load": args.max_load, "max_temp": args.max_temp, "gate_wait": args.gate_wait,
            "lp_threads": args.lp_threads, "busy_margin": args.busy_margin,
            "mem": None if args.no_cgroup else args.mem, "display": args.display, "profile": args.profile,
            "gc_frozen": args.gc_frozen, "rss_ceiling_mb": args.rss_mb, "timeout": args.timeout}


def cmd_run(args):
    doc = load_suite(args.suite)
    if not args.smoke and not doc["suite"]["frozen"] and not args.allow_unfrozen and not args.search_only:
        raise SystemExit("suite.toml is not frozen (tiers uncalibrated): calibrate first, or pass "
                         "--allow-unfrozen (results are stamped frozen=false)")
    ids = args.scenes.split(",") if args.scenes else scored_ids(doc)
    for i in ids:
        if i not in doc["scenes"]:
            raise SystemExit("unknown scene %s" % i)
    jobs = make_jobs(doc, ids, args.smoke, do_tiers=not args.search_only,
                     do_search=args.search or args.search_only,
                     search_ids=ids if args.search_all else None, resolution=args.resolution)
    out = os.path.abspath(args.out)
    os.makedirs(out, exist_ok=True)
    work = os.path.join(out, "jobs")
    os.makedirs(work, exist_ok=True)
    record = new_record(doc, args.bin, args.label, args.profile, args.smoke)
    opts = opts_from(args, args.smoke)
    record["conditions"]["background_cores"], opts["busy_cores"] = busy_threshold(args.busy_margin)
    failed = False
    for job in jobs:
        print("[g2] %s ..." % job_name(job))
        sys.stdout.flush()
        try:
            res = run_job(args.bin, job, work, opts)
        except hostenv.LegError as ex:
            print("[g2] FAILED %s" % ex)
            record["errors"].append({"job": job_name(job), "error": str(ex)})
            failed = True
            if not args.keep_going:
                break
            continue
        absorb(record, res)
    record["conditions"].update({"load_after": hostenv.load1(), "temp_after_c": hostenv.cpu_temp_c()})
    reference = json.load(open(args.reference)) if args.reference else None
    record["scores"] = compute_scores(record, doc, reference)
    record["finished"] = time.strftime("%Y-%m-%dT%H:%M:%S%z")
    with open(os.path.join(out, "run.json"), "w") as f:
        json.dump(record, f, indent=1)
    md = report.run_markdown(record)
    with open(os.path.join(out, "report.md"), "w") as f:
        f.write(md)
    print(md)
    print("[g2] wrote %s" % os.path.join(out, "run.json"))
    return 1 if failed else 0


# ---------------------------------------------------------------- calibrate
def nice(n):
    """Round to two significant figures."""
    if n <= 0:
        return 0
    p = 10 ** max(0, len(str(int(n))) - 2)
    return int(round(n / float(p)) * p)


def cmd_calibrate(args):
    """Spec D4. For each S/C/B scene, run the capacity search with the scored criterion (P95
    <= 16.7 ms, 3 strikes over 100 ms end a probe) and propose tiers around N*: [N/4, N, 4N]
    for scenes whose tier is a count; for C1/C2/B1/B2 (tier = a fraction) the population P
    becomes N. A proposal above the scene's max_n or its memory prediction is REFUSED (the
    line says so and the command exits 1). Writes a proposal; never edits suite.toml."""
    doc = load_suite(args.suite)
    ids = args.scenes.split(",") if args.scenes else [i for i in scored_ids(doc) if family(i) in "SCB"]
    out = os.path.abspath(args.out)
    work = os.path.join(out, "jobs")
    os.makedirs(work, exist_ok=True)
    opts = opts_from(args, args.smoke)
    s = doc["search"]
    lines = ["# Proposed tiers from `runner.py calibrate` (%s, %s). Review, copy into suite.toml,"
             % (args.label, time.strftime("%Y-%m-%d")), "# set frozen = true and bump version.", ""]
    found = {}
    refused = []
    for sid in ids:
        sc = doc["scenes"][sid]
        p = params_for(doc, sid, args.smoke)
        growth = 1.6
        if "search" in sc:
            n0, max_n = sc["search"]["n0"], sc["search"]["max_n"]
            growth = sc["search"]["growth"]
        elif "population" in p:
            n0, max_n = max(1, int(p["population"]) // 16), 1000000
        else:
            n0, max_n = max(1, int(sc["tiers"][0]) // 4), 1000000
        import search as search_mod
        tol = search_mod.resolution_tol(growth, float(args.resolution or s["resolution"]))
        job = {"suite": suite_header(doc), "scene": sid, "params": p, "smoke": args.smoke,
               "event_k": doc["suite"]["event_k"], "mem_budget_mb": s["mem_budget_mb"], "kind": "search",
               "search": {"n0": n0, "max_n": max_n, "tol": tol, "confirm": s["confirm"], "need": s["need"],
                          "criterion": s["criterion"], "budget_ms": doc["suite"]["budget_ms"],
                          "mem_budget_mb": s["mem_budget_mb"], "window": window_cfg(doc, args.smoke, True)}}
        if "tiers" in sc and family(sid) == "C" and sid != "C3" or family(sid) == "B" and sid != "B3":
            # tier = a fraction: search the population at the middle fraction
            mid = sc["tiers"][len(sc["tiers"]) // 2]
            job["params"] = dict(p, **({"k_frac": mid} if family(sid) == "C" else {"b_frac": mid}))
        print("[calibrate] %s from n0=%d" % (sid, n0))
        sys.stdout.flush()
        res = run_job(args.bin, job, work, opts)
        c = res["capacity"][0]
        found[sid] = c
        n = c["n_star"]
        lines.append("# %s: N* = %d at %s <= %.1f ms (%s, bound %s, %d probes, %.0f s)"
                     % (sid, n, s["criterion"], doc["suite"]["budget_ms"], c["unit"], c["bound"],
                        len(c["probes"]), c["wall_s"]))
        if family(sid) in "CB" and "population" in p:
            lines.append("[scenes.%s]  # params.population = %d" % (sid, nice(n)))
        else:
            top = nice(4 * n)
            limit = c["max_n"]          # already lowered to the memory prediction by the harness
            if c["bound"] in ("cap", "memory") or top > limit:
                refused.append(sid)
                lines.append("# REFUSED %s: tiers [%d, %d, %d] go past this scene's limit %d (max_n %d, "
                             "memory prediction; bound %s). Pick tiers by hand at or under %d."
                             % (sid, nice(n / 4.0), nice(n), top, limit, c.get("max_n_config", limit),
                                c["bound"], limit))
            else:
                lines.append("[scenes.%s]  # tiers = [%d, %d, %d]" % (sid, nice(n / 4.0), nice(n), top))
        lines.append("")
    path = os.path.join(out, "calibration.toml")
    with open(path, "w") as f:
        f.write("\n".join(lines))
    with open(os.path.join(out, "calibration.json"), "w") as f:
        json.dump(found, f, indent=1)
    print("\n".join(lines))
    print("[calibrate] wrote %s" % path)
    if refused:
        print("[calibrate] REFUSED tiers for %s (see the file)" % ", ".join(refused))
        return 1
    return 0


# ---------------------------------------------------------------- compare / report
def cmd_compare(args):
    a = [json.load(open(p)) for p in args.a]
    b = [json.load(open(p)) for p in args.b]
    aa = [json.load(open(p)) for p in args.aa] if args.aa else None
    cmp = report.compare_runs(a, b, aa, reps=args.reps)
    md = report.compare_markdown(cmp)
    if args.out:
        with open(args.out, "w") as f:
            f.write(md)
        with open(os.path.splitext(args.out)[0] + ".json", "w") as f:
            json.dump(cmp, f, indent=1)
    print(md)
    return 0


def cmd_report(args):
    print(report.run_markdown(json.load(open(args.run))))
    return 0


def add_leg_opts(p):
    p.add_argument("--bin", required=True, help="the mcrogueface binary (its directory is the cwd)")
    p.add_argument("--label", default=None)
    p.add_argument("--out", required=True)
    p.add_argument("--scenes", default=None, help="comma-separated scene ids (default: every scored scene)")
    p.add_argument("--smoke", action="store_true", help="tiny counts, ~30 frames: checks the suite runs")
    p.add_argument("--profile", default="llvmpipe", choices=("llvmpipe", "gpu"))
    p.add_argument("--display", default=None, help="use this X display instead of a private Xvfb (:0 needs --allow-desktop)")
    p.add_argument("--allow-desktop", action="store_true", help="permit --display :0 (on-screen runs)")
    p.add_argument("--mem", default=os.environ.get("GAUNTLET_MEM", "4G"), help="memory cgroup MemoryMax")
    p.add_argument("--no-cgroup", action="store_true", help="no memory cgroup (no backstop!)")
    p.add_argument("--rss-mb", type=float, default=3000, help="in-process RSS ceiling (capacity probes refuse above)")
    p.add_argument("--gate", dest="gate", action="store_true", default=None)
    p.add_argument("--no-gate", dest="gate", action="store_false")
    p.add_argument("--max-load", type=float, default=None,
                   help="also wait (bounded) for the 1-min load to fall below this (default: do not)")
    p.add_argument("--max-temp", type=float, default=80.0,
                   help="wait (bounded by --gate-wait) for the CPU package to cool below this (C). 80: a few "
                        "degrees over this laptop's ~73 C idle, under the 79-88 C a heavy leg leaves")
    p.add_argument("--gate-wait", type=float, default=120, help="longest gate wait (s); the leg then runs, flagged")
    p.add_argument("--lp-threads", type=int, default=4,
                   help="LP_NUM_THREADS for llvmpipe (default 4: the physical cores, same for every build; 0: unset)")
    p.add_argument("--busy-margin", type=float, default=BUSY_MARGIN,
                   help="flag a leg busy when other processes used this many cores over the background")
    p.add_argument("--resolution", type=float, default=None,
                   help="search steps per old Gauntlet level (default: suite.toml search.resolution = 10)")
    p.add_argument("--gc-frozen", action="store_true", help="gc.freeze() after setup (spec D8 diagnostic)")
    p.add_argument("--timeout", type=int, default=None, help="per-job timeout (s)")
    p.add_argument("--suite", default=SUITE_PATH)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    r = sub.add_parser("run")
    add_leg_opts(r)
    r.add_argument("--search", action="store_true", help="also run the capacity searches")
    r.add_argument("--search-only", action="store_true")
    r.add_argument("--search-all", action="store_true", help="search every selected scene that has a search table")
    r.add_argument("--keep-going", action="store_true")
    r.add_argument("--allow-unfrozen", action="store_true")
    r.add_argument("--reference", default=None, help="a reference run.json for indexed scores")
    c = sub.add_parser("calibrate")
    add_leg_opts(c)
    cp = sub.add_parser("compare")
    cp.add_argument("--a", nargs="+", required=True)
    cp.add_argument("--b", nargs="+", required=True)
    cp.add_argument("--aa", nargs="+", default=None, help="an A/A run (same build as A) for the noise floor")
    cp.add_argument("--reps", type=int, default=2000)
    cp.add_argument("--out", default=None)
    rp = sub.add_parser("report")
    rp.add_argument("run")
    args = ap.parse_args(argv)
    hostenv.ALLOW_DESKTOP = getattr(args, "allow_desktop", False)
    if getattr(args, "label", 1) is None:
        d = os.path.dirname(os.path.abspath(args.bin))
        args.label = "%s/%s" % (os.path.basename(os.path.dirname(d)), os.path.basename(d))
    return {"run": cmd_run, "calibrate": cmd_calibrate, "compare": cmd_compare, "report": cmd_report}[args.cmd](args)


if __name__ == "__main__":
    sys.exit(main())
