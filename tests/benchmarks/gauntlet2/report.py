"""Markdown reports and A/B comparison for Gauntlet 2 (#781). Host python3."""
import statistics

import stats


def _f(v, fmt="%.2f"):
    return "-" if v is None else fmt % v


def run_markdown(rec):
    s = rec.get("scores", {})
    b = rec.get("build", {})
    m = rec.get("machine", {})
    L = []
    L.append("# Gauntlet 2 run: %s" % rec.get("label"))
    L.append("")
    L.append("Suite %s v%s (hash %s, engine files %s, gauntlet2 %s, frozen=%s)%s. Profile %s. Timing: **submit + present** "
             "(no GPU finish; wall time between frames)." % (
                 rec["suite"]["name"], rec["suite"]["version"], rec["suite"]["suite_hash"][:12],
                 (rec["suite"].get("engine_files_hash") or "?")[:12], (rec["suite"].get("gauntlet2_commit") or "?")[:10],
                 rec["suite"]["frozen"], ", **SMOKE: numbers not meaningful**" if rec.get("smoke") else "",
                 rec.get("profile")))
    L.append("")
    L.append("Build: %s (%s), backend %s, %s, %s. Engine %s." % (
        b.get("describe"), (b.get("commit") or "")[:10], b.get("backend"), b.get("build_type"),
        b.get("compiler_version"), (b.get("engine") or {}).get("version")))
    L.append("Machine: %s, %s, renderer %s, GL %s, kernel %s, governor %s." % (
        m.get("host"), m.get("cpu"), m.get("gl_renderer"), m.get("gl_version"), m.get("kernel"),
        m.get("governor")))
    c = rec.get("conditions", {})
    L.append("Conditions: load %s -> %s, CPU %s C -> %s C." % (
        c.get("load_before"), c.get("load_after"), c.get("temp_before_c"), c.get("temp_after_c")))
    L.append("")
    L.append("## Scores")
    L.append("")
    cap = s.get("capacity_objects")
    if cap is not None:
        bounds = s.get("capacity_bounds", {})
        odd = {k: v for k, v in bounds.items() if v != "budget"}
        L.append("**Capacity Score: %.0f** (geometric mean of N* at P95 <= 16.7 ms over %s)%s" % (
            cap, ", ".join(sorted(bounds)), (" -- not budget-bound: %s" % odd) if odd else ""))
    else:
        L.append("**Capacity Score: not available** (missing N*: %s)" % s.get("capacity_missing"))
    L.append("")
    L.append("Throughput %s FPS (1000 / geomean P50), Smoothness %s FPS-equivalent (1000 / geomean P99), "
             "over %s windows." % (_f(s.get("throughput_fps")), _f(s.get("smoothness_fps")), s.get("windows")))
    if s.get("indexed"):
        L.append("Indexed vs %s: %s" % (s["indexed"].get("reference"), s["indexed"]))
    L.append("")
    if rec.get("capacity"):
        L.append("## Capacity")
        L.append("")
        L.append("N* is the live count at the found value. bound: budget = P95 broke the budget; "
                 "strikes = 3 frames over 100 ms ended the probe; time_cap = the window hit its time "
                 "cap; memory = an RSS refusal; cap = max_n passed (lower bound); floor = n=1 failed. "
                 "Failed probes are counted by the rule that failed them.")
        L.append("")
        L.append("| scene | unit | N* | bound | failed probes by rule | interval | probes | P50 / P95 / P99 at N* (ms) | strikes at N* | Gauntlet level (load) | wall s |")
        L.append("|---|---|---|---|---|---|---|---|---|---|---|")
        notes = []
        for cp in rec["capacity"]:
            at = cp.get("at_n_star") or {}
            g = cp.get("gauntlet") or {}
            L.append("| %s | %s | %d | %s | %s | %s | %d | %s / %s / %s | %s | %s | %s |" % (
                cp["id"], cp["unit"], cp["n_star"], cp["bound"], cp.get("fail_rules", "-"), cp["interval"],
                len(cp["probes"]), _f(at.get("p50_ms")), _f(at.get("p95_ms")), _f(at.get("p99_ms")),
                at.get("strikes_100ms", "-"),
                ("%s %s (%s)" % (g.get("trial"), g.get("level"), g.get("level_load"))) if g else "-",
                cp.get("wall_s")))
            oc = cp.get("at_n_star_op_costs") or {}
            if "destroy" in oc and at.get("mean_ms"):
                share = oc["destroy"]["ms_per_frame"] / at["mean_ms"]
                notes.append("%s at N*: destroying the oldest (pop(0)) costs %.3f ms per frame, %.0f%% of the "
                             "mean frame (create %.3f ms)%s." % (
                                 cp["id"], oc["destroy"]["ms_per_frame"], 100 * share,
                                 oc.get("create", {}).get("ms_per_frame", 0.0),
                                 " -- REMOVAL DOMINATES this scene's frame time" if share > 0.5 else ""))
        L.append("")
        L.extend("- " + n for n in notes)
        if notes:
            L.append("")
        gv = [cp for cp in rec["capacity"] if cp.get("gauntlet")]
        if gv:
            L.append("### Gauntlet view")
            L.append("")
            L.append("Old Gauntlet level = largest k with round(base x growth^k) <= N*: where the retired "
                     "Gauntlet's ramp would have stopped, for comparison with its historical records.")
            L.append("")
            L.append("Not like for like: Gauntlet 2 has no HUD, a 1280x720 window (old: 1024x768) and "
                     "ticks every 6 frames (old: a 100 ms Timer), so a level mismatch is expected where "
                     "those matter.")
            L.append("")
            L.append("| trial | N* | bound | level | old-ramp load at level |")
            L.append("|---|---|---|---|---|")
            for cp in gv:
                g = cp["gauntlet"]
                L.append("| %s | %d | %s | %s | %s |" % (g["trial"], cp["n_star"], cp["bound"], g["level"],
                                                       g["level_load"]))
            L.append("")
    if rec.get("scenes"):
        L.append("## Fixed tiers (ms)")
        L.append("")
        L.append("| scene | tier | n | mean | P50 | mode | P90 | P95 | P99 | P99.9 | max | >16.7 | >33.3 | 1%low FPS | tail | gc0/1/2 | ops ms/frame | event P99 / quiet P50 |")
        L.append("|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|")
        for w in rec["scenes"]:
            st = w["stats"]
            ev = w.get("event_stats")
            evs = "-"
            if ev and ev.get("event") and ev.get("quiet"):
                evs = "%.2f / %.2f" % (ev["event"]["p99_ms"], ev["quiet"]["p50_ms"])
            L.append("| %s | %s | %d%s | %.2f | %.2f | %.2f | %.2f | %.2f | %.2f | %.2f | %.2f | %d | %d | %.1f | %.3f | %d/%d/%d | %s | %s |" % (
                w["id"], w["tier"], st["n"], " (capped)" if w["window"]["capped"] else "", st["mean_ms"],
                st["p50_ms"], st["mode_bin_ms"], st["p90_ms"], st["p95_ms"], st["p99_ms"], st["p999_ms"],
                st["max_ms"], st["over_16_7"], st["over_33_3"], st["low_1pct_fps"], st["tail_share"],
                w["gc"]["gen0"], w["gc"]["gen1"], w["gc"]["gen2"],
                ", ".join("%s %.3f" % (k, v["ms_per_frame"]) for k, v in sorted((w.get("op_costs") or {}).items())) or "-",
                evs))
        L.append("")
    if rec.get("allocation"):
        L.append("## Allocation (per operation)")
        L.append("")
        L.append("| id | op | size/count | status | create/op ms (median) | destroy ms | per unit | first render ms |")
        L.append("|---|---|---|---|---|---|---|---|")
        for a in rec["allocation"]:
            size = a.get("size", a.get("count", "-"))
            if a.get("status") != "ok":
                L.append("| %s | %s | %s | %s | %s | | | |" % (a["id"], a["op"], size, a["status"], a.get("reason", "")))
                continue
            cr = (a.get("create_ms") or a.get("ms") or {}).get("median", a.get("op_ms"))
            de = (a.get("destroy_ms") or {}).get("median")
            unit = next(("%s=%s" % (k, a[k]) for k in ("ms_per_mcell", "us_per_object_create", "us_per_cell", "us_per_op")
                         if k in a), "-")
            L.append("| %s | %s | %s | ok | %s | %s | %s | %s |" % (
                a["id"], a["op"], size, _f(cr, "%.3f"), _f(de, "%.3f"), unit, _f(a.get("first_render_ms"), "%.3f")))
        L.append("")
    if rec.get("errors"):
        L.append("## Errors")
        L.append("")
        for e in rec["errors"]:
            L.append("- %s: %s" % (e["job"], e["error"]))
        L.append("")
    return "\n".join(L)


# ---------------------------------------------------------------- A/B
IDENTITY = (
    ("suite hash", lambda r: r["suite"]["suite_hash"]),
    ("engine-side files hash", lambda r: r["suite"].get("engine_files_hash")),
    ("frozen flag", lambda r: r["suite"].get("frozen")),
    ("smoke flag", lambda r: bool(r.get("smoke"))),
    ("profile", lambda r: r.get("profile")),
    ("host", lambda r: (r.get("machine") or {}).get("host")),
    ("GL renderer", lambda r: (r.get("machine") or {}).get("gl_renderer")),
)


def check_comparable(runs):
    """Runs compare only if they measured the same benchmark the same way: same suite.toml,
    same engine-side code (scenes, harness, stats, search, alloc, engine_main, safety), both
    smoke or both scored, both frozen or both not, same profile, same host, same GL renderer. Raises SystemExit."""
    for what, key in IDENTITY:
        vals = {repr(key(r)) for r in runs}
        if len(vals) != 1:
            raise SystemExit("not comparable: the runs differ in %s (%s)" % (what, ", ".join(sorted(vals))))
    if any(r["suite"].get("engine_files_hash") is None for r in runs):
        raise SystemExit("not comparable: a run has no engine_files_hash (made before the identity check)")


_check_same_suite = check_comparable


def _windows(runs):
    out = {}
    for r in runs:
        for w in r["scenes"]:
            out.setdefault((w["id"], str(w["tier"])), []).append(w)
    return out


def _spread_pct(values):
    if len(values) < 2:
        return None
    med = statistics.median(values)
    return (max(values) - min(values)) / med * 100.0 if med else None


def compare_runs(a_runs, b_runs, aa_runs=None, reps=2000):
    _check_same_suite(a_runs + b_runs + (aa_runs or []))
    wa, wb = _windows(a_runs), _windows(b_runs)
    waa = _windows(aa_runs) if aa_runs else {}
    rows = []
    for key in sorted(set(wa) & set(wb)):
        la, lb = wa[key], wb[key]
        fa = [stats.unpack_frames(w["frames_us_z"]) for w in la]
        fb = [stats.unpack_frames(w["frames_us_z"]) for w in lb]
        row = {"id": key[0], "tier": key[1], "legs": [len(la), len(lb)]}
        for st in ("p50", "p95", "p99"):
            ma = stats.leg_estimate(fa, st) / 1000.0
            mb = stats.leg_estimate(fb, st) / 1000.0
            _, lo, hi = stats.bootstrap_legs(fa, fb, st, reps=reps)
            floor = _spread_pct([w["stats"][st + "_ms"] for w in la])
            if floor is None and key in waa:
                x = statistics.median(w["stats"][st + "_ms"] for w in waa[key])
                floor = abs(x - ma) / ma * 100.0
            d = (mb - ma) / ma * 100.0
            row[st] = {"a_ms": round(ma, 4), "b_ms": round(mb, 4), "delta_pct": round(d, 2),
                       "ci_pct": [round(lo, 2), round(hi, 2)],
                       "aa_floor_pct": None if floor is None else round(floor, 2),
                       "verdict": stats.verdict(d, lo, hi, floor)}
        rows.append(row)
    caps = []

    def collect(runs):
        out = {}
        for r in runs or []:
            for c in r["capacity"]:
                out.setdefault(c["id"], []).append(c["n_star"])
        return out

    ca, cb, caa = collect(a_runs), collect(b_runs), collect(aa_runs)
    for cid in sorted(set(ca) & set(cb)):
        ma, mb = statistics.median(ca[cid]), statistics.median(cb[cid])
        floor = _spread_pct(ca[cid])
        if floor is None and cid in caa and ma:
            floor = abs(statistics.median(caa[cid]) - ma) / ma * 100.0
        d = (mb - ma) / ma * 100.0 if ma else None
        v = "-"
        if d is not None:
            v = "no change (inside A/A floor)" if floor is not None and abs(d) <= floor else (
                "more" if d > 0 else ("less" if d < 0 else "same"))
        caps.append({"id": cid, "a": ca[cid], "b": cb[cid], "a_median": ma, "b_median": mb,
                     "delta_pct": None if d is None else round(d, 2),
                     "aa_floor_pct": None if floor is None else round(floor, 2), "verdict": v})
    scores = {}
    for k in ("capacity_objects", "throughput_fps", "smoothness_fps"):
        va = [r["scores"].get(k) for r in a_runs if r["scores"].get(k)]
        vb = [r["scores"].get(k) for r in b_runs if r["scores"].get(k)]
        if va and vb:
            ma, mb = statistics.median(va), statistics.median(vb)
            scores[k] = {"a": ma, "b": mb, "delta_pct": round((mb - ma) / ma * 100.0, 2)}
    return {"a": [r.get("label") for r in a_runs], "b": [r.get("label") for r in b_runs],
            "aa": [r.get("label") for r in aa_runs or []], "suite": a_runs[0]["suite"],
            "profile": a_runs[0]["profile"], "windows": rows, "capacity": caps, "scores": scores}


def compare_markdown(cmp):
    L = ["# Gauntlet 2 A/B: %s vs %s" % (cmp["a"], cmp["b"]), ""]
    L.append("Suite v%s (%s), profile %s. Timing: submit + present. Delta = B vs A; for frame "
             "times + is slower, for capacity + is more. Point values: the median over legs. CI: 95%% "
             "hierarchical bootstrap (legs drawn with replacement, then 60-frame blocks within each leg), "
             "same estimator. "
             "A/A floor: spread of the A legs (or the --aa run)." % (
                 cmp["suite"]["version"], cmp["suite"]["suite_hash"][:12], cmp["profile"]))
    L.append("")
    if cmp["scores"]:
        L.append("| score | A | B | delta % |")
        L.append("|---|---|---|---|")
        for k, v in cmp["scores"].items():
            L.append("| %s | %.1f | %.1f | %+.2f |" % (k, v["a"], v["b"], v["delta_pct"]))
        L.append("")
    if cmp["capacity"]:
        L.append("| capacity | A N* | B N* | delta % | A/A floor % | verdict |")
        L.append("|---|---|---|---|---|---|")
        for c in cmp["capacity"]:
            L.append("| %s | %s | %s | %s | %s | %s |" % (c["id"], c["a"], c["b"], _f(c["delta_pct"], "%+.2f"),
                                                         _f(c["aa_floor_pct"]), c["verdict"]))
        L.append("")
    if cmp["windows"]:
        L.append("| scene | tier | stat | A ms | B ms | delta % | 95% CI | A/A floor % | verdict |")
        L.append("|---|---|---|---|---|---|---|---|---|")
        for r in cmp["windows"]:
            for st in ("p50", "p95", "p99"):
                x = r[st]
                L.append("| %s | %s | %s | %.3f | %.3f | %+.2f | [%+.2f, %+.2f] | %s | %s |" % (
                    r["id"], r["tier"], st, x["a_ms"], x["b_ms"], x["delta_pct"], x["ci_pct"][0],
                    x["ci_pct"][1], _f(x["aa_floor_pct"]), x["verdict"]))
        L.append("")
    return "\n".join(L)
