"""Aggregate run_terrain_voxel_vs_050.py output: python3 summarize_terrain_voxel_vs_050.py OUTDIR BACKEND
Per scenario: median over reps of each leg's p50/p95; NOISY if the two 0.5.0 legs differ by more than
the int delta (|a050 - b050| > |int - mean(a050, b050)|) on p50."""
import glob, json, statistics, sys

out, backend = sys.argv[1], sys.argv[2]
legs = {"a050": {}, "int": {}, "b050": {}}
meta = {}
for f in sorted(glob.glob("%s/%s-rep*-*.json" % (out, backend))):
    if f.endswith("summary.json"):
        continue
    leg = f.rsplit("-", 1)[1][:-5]
    d = json.load(open(f))
    meta[leg] = (d["gl_renderer"], d["frames"])
    for r in d["rows"]:
        legs[leg].setdefault(r["scenario"], []).append(r)
med = lambda rows, k: statistics.median(r[k] for r in rows if k in r) if any(k in r for r in rows) else None
print("renderer:", meta)
print("| scenario | 0.5.0 A p50/p95 | int p50/p95 | 0.5.0 B p50/p95 | int vs 0.5.0 (p50) | draws / vis / culled (int) | upload B/frame 0.5.0 -> int | flag |")
print("|---|---|---|---|---|---|---|---|")
for sc in dict.fromkeys(list(legs["int"]) + list(legs["a050"])):
    A, I, B = legs["a050"].get(sc), legs["int"].get(sc), legs["b050"].get(sc)
    f = lambda rows: "n/a" if not rows else "%.2f/%.2f" % (med(rows, "wall_ms_p50"), med(rows, "wall_ms_p95"))
    delta = flag = ""
    if A and B and I:
        a, b, i = med(A, "wall_ms_p50"), med(B, "wall_ms_p50"), med(I, "wall_ms_p50")
        base = (a + b) / 2
        delta = "%+.1f%%" % ((i / base - 1) * 100)
        flag = "NOISY" if abs(a - b) > abs(i - base) else ""
    cnt = ""
    if I:
        cnt = "%s / %s / %s" % (med(I, "mesh_terrain_draws_p50"), med(I, "mesh_chunks_visible_p50"), med(I, "mesh_chunks_culled_p50"))
    up = ""
    if sc.startswith("voxel") and I:
        up = "n/a -> %.0f" % med(I, "voxel_upload_bytes_per_frame")
    print("| %s | %s | %s | %s | %s | %s | %s | %s |" % (sc, f(A), f(I), f(B), delta or "(no 0.5.0 counterpart)", cnt, up, flag))
