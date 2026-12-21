"""Gauntlet 2 in-engine harness (#781): frame recorder, measuring windows, job runners.

Runs inside mcrogueface (windowed, under Xvfb or a real display). One process runs one
job: fixed tiers of one scene, a capacity search on one scene, or one allocation (A) scene.

FRAME HOOK. The benchmark scene is a Python subclass of mcrfpy.Scene with an update(dt)
method. GameEngine::doFrame() calls McRFPy_API::updatePythonScenes(frameTime) once per
frame, for the current scene only, and only a Python subclass's update() is called (#343);
this is so at tag 0.6.0 and on master. The time between two consecutive update() calls is
one whole frame period: the rest of the frame's simulation, render and present, and the
next frame's timers. The six trial scenes' 100 ms simulation tick runs from this hook every
TICK_EVERY frames (not from a Timer). The harness proves "once per frame" in every window: the number of
update() calls must equal the change of get_metrics()["current_frame"] (incremented once per
doFrame after present), or the job fails. Timers are not used for timing: they catch up
after a late frame (#397) and fire several times in one frame.

Attribution: frames[i] is the period that starts at update() call i, so the work a scene
does in on_frame(i), a GC collection seen during period i and the timers that run at the
start of frame i+1 all land in frames[i].
"""
import gc
import hashlib
import json
import os
import sys
import time
import traceback

import mcrfpy

import safety
import search as search_mod
import stats

WIDTH, HEIGHT = 1280, 720


def seed_for(scene_id, suite_version):
    """Spec D5: a scene's seed is derived from its id and the suite version."""
    h = hashlib.sha256(("%s:%s" % (scene_id, suite_version)).encode("ascii")).hexdigest()
    return int(h[:16], 16)


class Ctx:
    def __init__(self, scene_obj):
        self.root = scene_obj.children
        self.width = WIDTH
        self.height = HEIGHT


class HookError(RuntimeError):
    pass


class Recorder:
    def __init__(self):
        self.frames = []        # int microseconds per period
        self.engine_dt = []     # the engine's own frame time handed to update(dt)
        self.calls = 0
        self.prev = None
        self.gc_marks = {}      # period index -> highest generation collected

    def on_update(self, dt):
        now = time.perf_counter_ns()
        if self.prev is not None:
            self.frames.append((now - self.prev) // 1000)
            self.engine_dt.append(float(dt))
        self.prev = now
        self.calls += 1

    def gc_callback(self, phase, info):
        if phase == "start":
            i = self.calls - 1
            g = info.get("generation", 0)
            if self.gc_marks.get(i, -1) < g:
                self.gc_marks[i] = g


def current_frame():
    return int(mcrfpy.get_metrics()["current_frame"])


TICK_EVERY = 6   # frames per simulation tick: 100 ms at the 60 FPS budget (see README, "The tick")


class Harness:
    def __init__(self, job, scene_obj):
        self.job = job
        self.scene_obj = scene_obj
        self.ctx = Ctx(scene_obj)
        self.rec = Recorder()
        self.ops = []           # (period index, part, ns, is_event)
        self.scene = None
        self.tick_phase = 0
        self.done = False
        self.result = {"job": {k: v for k, v in job.items() if k != "suite_doc"}}
        self.co = self.main()
        gc.callbacks.append(self.rec.gc_callback)

    # ------------------------------------------------------------ frame hook
    def on_update(self, dt):
        if self.done:
            return
        self.rec.on_update(dt)
        i = self.rec.calls - 1
        try:
            sc = self.scene
            if sc is not None:
                r = sc.on_frame(i)
                if r is not None:
                    parts = r[2] if len(r) > 2 and r[2] else {"op": int(r[0])}
                    ev = bool(r[1])
                    for name, ns in parts.items():
                        self.ops.append((i, name, int(ns), ev))
                        ev = False          # one event per frame, on its first part
                if sc.uses_tick:
                    self.tick_phase += 1
                    if self.tick_phase >= TICK_EVERY:
                        self.tick_phase = 0
                        t0 = time.perf_counter_ns()
                        sc.tick()
                        self.ops.append((i, "tick", time.perf_counter_ns() - t0, False))
            next(self.co)
        except StopIteration:
            self.finish()
        except BaseException as ex:  # noqa: B902 -- every failure is written, then exits 1
            self.fail(ex)

    # ------------------------------------------------------------ building blocks
    def frames(self, n):
        for _ in range(n):
            yield

    def window(self, warmup, measured, cap_s, strikes=0, hard_ms=100.0):
        """W warm-up frames (discarded), then up to M measured frames. Returns a dict.

        strikes > 0: the window ends early (aborted = "hard_cap") once that many frames went
        over hard_ms. Frames over hard_ms are counted in every window (stats.strikes_100ms)."""
        yield from self.frames(warmup)
        start = len(self.rec.frames)
        self.ops = [o for o in self.ops if o[0] >= start]
        cf0 = current_frame()
        calls0 = self.rec.calls
        t0 = time.monotonic()
        capped = False
        aborted = None
        slow = 0
        while len(self.rec.frames) - start < measured:
            yield
            if self.rec.frames[-1] > hard_ms * 1000:
                slow += 1
                if strikes and slow >= strikes:
                    aborted = "hard_cap"
                    break
            if time.monotonic() - t0 > cap_s:
                capped = True
                break
        cf1 = current_frame()
        calls1 = self.rec.calls
        if cf1 - cf0 != calls1 - calls0:
            raise HookError("frame hook is not once per frame: %d update() calls, %d engine frames"
                            % (calls1 - calls0, cf1 - cf0))
        end = len(self.rec.frames)
        fr = self.rec.frames[start:end]
        marks = {i - start: g for i, g in self.rec.gc_marks.items() if start <= i < end}
        st = stats.window_stats(fr, marks)
        st["strikes_100ms"] = slow
        ops = [o for o in self.ops if start <= o[0] < end]
        events = [o[0] - start for o in ops if o[3]]
        edt = sorted(self.rec.engine_dt[start:end])
        edt_med = edt[len(edt) // 2]
        # the engine hands update() seconds (SFML and SDL3 builds alike); decide by which unit
        # lands nearer the hook's own median, so a frame over 1 s cannot flip the guess
        if abs(edt_med * 1000.0 - st["p50_ms"]) <= abs(edt_med - st["p50_ms"]):
            edt_unit, edt_ms = "s", edt_med * 1000.0
        else:
            edt_unit, edt_ms = "ms", edt_med
        gens = [0, 0, 0]
        for g in marks.values():
            gens[min(g, 2)] += 1
        w = {
            "window": {"warmup": warmup, "measured": measured, "frames": len(fr),
                       "wall_s": round(time.monotonic() - t0, 3), "capped": capped,
                       "aborted": aborted},
            "stats": st,
            "gc": {"gen0": gens[0], "gen1": gens[1], "gen2": gens[2]},
            "hook_check": {"update_calls": calls1 - calls0, "engine_frames": cf1 - cf0,
                           "engine_dt_p50_ms": round(edt_ms, 4), "engine_dt_unit": edt_unit,
                           "engine_vs_hook_p50": round(edt_ms / st["p50_ms"], 4) if st["p50_ms"] else None},
            "frames_us_z": stats.pack_frames(fr),
        }
        if ops:
            w["op_costs"] = op_costs(ops, len(fr))
        if events:
            w["event_stats"] = stats.event_split(fr, events, k=int(self.job.get("event_k", 2)))
            w["event_stats"]["events"] = len(events)
        return w

    def scene_seed(self, scene_id):
        return seed_for(scene_id, self.job["suite"]["version"])

    def make_scene(self, scene_id, params):
        from scenes import registry
        cls = registry()[scene_id]
        sc = cls(self.ctx, params, seed_for(scene_id, self.job["suite"]["version"]))
        sc.setup()
        self.scene = sc
        return sc

    def rss_check(self):
        rss = safety.rss_mb()
        return rss, rss > float(self.job["rss_ceiling_mb"])

    def maybe_freeze(self):
        """--gc-frozen: everything alive after setup and after every set_count / set_tier is
        moved to the permanent generation, so collections in a window see only new garbage."""
        if self.job.get("gc_frozen"):
            gc.collect()
            gc.freeze()

    def max_n_for(self, sc, max_n, mem_budget_mb):
        """The largest n <= max_n whose predicted footprint fits the memory budget."""
        budget = float(mem_budget_mb) * 1024 * 1024
        pb = sc.predict_bytes(max_n)
        if pb is None or pb <= budget:
            return max_n
        lo, hi = 1, max_n
        while lo < hi:
            mid = (lo + hi + 1) // 2
            if sc.predict_bytes(mid) <= budget:
                lo = mid
            else:
                hi = mid - 1
        return lo

    # ------------------------------------------------------------ jobs
    def main(self):
        # a few frames so the window, the GL context and the first draw exist
        yield from self.frames(3)
        self.result["gl_libs"] = gl_libs()
        kind = self.job["kind"]
        if kind == "tiers":
            yield from self.run_tiers()
        elif kind == "search":
            yield from self.run_search()
        elif kind == "alloc":
            import alloc
            self.result["allocation"] = yield from alloc.run(self, self.job["scene"], self.job["params"])
        else:
            raise ValueError("unknown job kind %r" % kind)

    def _setup_scene(self):
        t0 = time.perf_counter_ns()
        sc = self.make_scene(self.job["scene"], self.job["params"])
        self.result["setup_ms"] = round((time.perf_counter_ns() - t0) / 1e6, 3)
        self.maybe_freeze()
        return sc

    def run_tiers(self):
        sc = self._setup_scene()
        win = self.job["window"]
        mem_budget = self.job["mem_budget_mb"]
        out = []
        for tier in self.job["tiers"]:
            if sc.family == "S":
                cap = self.max_n_for(sc, int(tier), mem_budget)
                if cap < int(tier):
                    raise MemoryError("%s tier %r is over the memory prediction (largest fitting: %d)"
                                      % (sc.id, tier, cap))
            t0 = time.perf_counter_ns()
            sc.set_tier(tier)
            op_ms = (time.perf_counter_ns() - t0) / 1e6
            rss, over = self.rss_check()
            if over:
                raise MemoryError("RSS %.0f MB over the %s MB ceiling after set_tier(%r)"
                                  % (rss, self.job["rss_ceiling_mb"], tier))
            self.maybe_freeze()
            yield from self.frames(win["settle"])
            rss2, over = self.rss_check()   # render textures are made at first draw
            if over:
                raise MemoryError("RSS %.0f MB over the %s MB ceiling after settling tier %r"
                                  % (rss2, self.job["rss_ceiling_mb"], tier))
            w = yield from self.window(win["warmup"], win["measured"], win["cap_s"])
            w.update({"id": sc.id, "tier": tier, "count": sc.count(), "seed": "%016x" % sc.seed,
                      "set_tier_ms": round(op_ms, 3), "rss_mb": round(rss, 1),
                      "rss_settled_mb": round(rss2, 1)})
            out.append(w)
            print("[g2] %s tier=%s n=%d p50=%.2f p95=%.2f p99=%.2f ms" % (
                sc.id, tier, w["window"]["frames"], w["stats"]["p50_ms"], w["stats"]["p95_ms"],
                w["stats"]["p99_ms"]))
            sys.stdout.flush()
        self.result["scenes"] = out

    def run_search(self):
        sc = self._setup_scene()
        cfg = self.job["search"]
        win = cfg["window"]
        budget = float(cfg.get("budget_ms", stats.BUDGET_MS))
        criterion = cfg.get("criterion", "p95_ms")
        max_n = self.max_n_for(sc, int(cfg["max_n"]), cfg.get("mem_budget_mb", 2048))
        n0 = max(1, min(int(cfg.get("start") or cfg["n0"]), max_n))
        gen = search_mod.capacity_search(n0=n0, max_n=max_n, tol=float(cfg["tol"]),
                                         confirm=int(cfg.get("confirm", 3)), need=int(cfg.get("need", 2)),
                                         factor=float(cfg.get("factor", 2.0)))
        probes = []
        req = next(gen)
        t_start = time.monotonic()
        while True:
            n, phase = req
            t0 = time.perf_counter_ns()
            sc.set_count(n)
            op_ms = (time.perf_counter_ns() - t0) / 1e6
            rss, over = self.rss_check()
            rec = {"n": n, "phase": phase, "count": sc.count(), "set_count_ms": round(op_ms, 3),
                   "rss_mb": round(rss, 1)}
            rule = None
            if not over:
                self.maybe_freeze()
                yield from self.frames(win["settle"])
                rss2, over = self.rss_check()   # chunk textures are made at first draw
                rec["rss_settled_mb"] = round(rss2, 1)
            if over:
                rule = "mem_rss"
            else:
                w = yield from self.window(win["warmup"], win["measured"], win["cap_s"], strikes=3)
                if w["window"]["aborted"] == "hard_cap":
                    rule = "hard_cap"
                elif w["window"]["capped"]:
                    rule = "time_cap"
                elif w["stats"][criterion] > budget:
                    rule = "p95" if criterion == "p95_ms" else criterion
                rec.update({"stats": {k: w["stats"][k] for k in
                                      ("n", "p50_ms", "p95_ms", "p99_ms", "max_ms", "mean_ms", "strikes_100ms")},
                            "window": w["window"], "hook_check": w["hook_check"], "gc": w["gc"],
                            "frames_us_z": w["frames_us_z"]})
                if "op_costs" in w:
                    rec["op_costs"] = w["op_costs"]
            passed = rule is None
            rec["passed"] = passed
            rec["fail_rule"] = rule
            probes.append(rec)
            print("[g2] %s probe %-7s n=%-7d %s=%.2f ms %s" % (
                sc.id, phase, n, criterion, rec.get("stats", {}).get(criterion, float("nan")),
                "PASS" if passed else "fail (%s)" % rule))
            sys.stdout.flush()
            try:
                req = gen.send(passed)
            except StopIteration as stop:
                res = stop.value
                break
        rules = {}
        for p in probes:
            if p["fail_rule"]:
                rules[p["fail_rule"]] = rules.get(p["fail_rule"], 0) + 1
        res["fail_rules"] = rules
        n_req = res["n_star"]
        if res["bound"] == "budget":
            # what stopped the climb: the rule of the nearest failing probe above N*
            above = [p for p in probes if not p["passed"] and p["n"] > n_req]
            if above:
                lowest = min(p["n"] for p in above)
                at = [p["fail_rule"] for p in above if p["n"] == lowest]
                stop_rule = max(set(at), key=at.count)
                res["stop_rule"] = stop_rule
                res["bound"] = {"p95": "budget", "p50_ms": "budget", "hard_cap": "strikes",
                                "time_cap": "time_cap", "mem_rss": "memory"}[stop_rule]
        counted = [p["count"] for p in probes if p["n"] == n_req]
        res["n_star_requested"] = n_req
        if n_req and counted:
            res["n_star"] = counted[-1]      # the live count at N*, not the request
        res.update({"id": sc.id, "unit": sc.unit, "seed": "%016x" % sc.seed, "n0": n0, "max_n": max_n,
                    "start_from": cfg.get("start_from", "n0"), "factor": float(cfg.get("factor", 2.0)),
                    "resolution": cfg.get("resolution"),
                    "max_n_config": int(cfg["max_n"]), "criterion": criterion, "budget_ms": budget,
                    "tick_every_frames": TICK_EVERY if sc.uses_tick else None,
                    "wall_s": round(time.monotonic() - t_start, 1), "probe_detail": probes})
        at = [p for p in probes if p["n"] == n_req and "stats" in p and p["passed"]]
        if at:
            res["at_n_star"] = at[-1]["stats"]
            if "op_costs" in at[-1]:
                res["at_n_star_op_costs"] = at[-1]["op_costs"]
        if sc.gauntlet_key:
            k, load = search_mod.gauntlet_level(res["n_star"], sc.gauntlet_base, sc.gauntlet_growth)
            res["gauntlet"] = {"trial": sc.gauntlet_key, "base": sc.gauntlet_base,
                               "growth": sc.gauntlet_growth, "level": k, "level_load": load}
        self.result["capacity"] = [res]

    # ------------------------------------------------------------ exit
    def _write(self):
        out = self.job["out"]
        tmp = out + ".tmp"
        with open(tmp, "w") as f:
            json.dump(self.result, f, indent=1)
        os.replace(tmp, out)

    def _stop(self):
        self.done = True
        if self.rec.gc_callback in gc.callbacks:
            gc.callbacks.remove(self.rec.gc_callback)

    def finish(self):
        self._stop()
        self.result["status"] = "ok"
        self.result["frames_total"] = self.rec.calls
        self._write()
        mcrfpy.exit()

    def fail(self, ex):
        self._stop()
        self.result["status"] = "error"
        self.result["error"] = "%s: %s" % (type(ex).__name__, ex)
        self.result["traceback"] = traceback.format_exc()
        sys.stderr.write(self.result["traceback"])
        self._write()
        sys.exit(1)


def op_costs(ops, frames):
    """Per part (create / destroy / tick / op): calls, total and per-call times, and the part's
    share of the window's frames (total part time / frames, in ms per frame)."""
    by = {}
    for o in ops:
        by.setdefault(o[1], []).append(o[2])
    out = {}
    for name, ns in by.items():
        ns.sort()
        out[name] = {"n": len(ns), "mean_ms": round(sum(ns) / len(ns) / 1e6, 4),
                     "p50_ms": round(stats.percentile_sorted(ns, 50) / 1e6, 4),
                     "p95_ms": round(stats.percentile_sorted(ns, 95) / 1e6, 4),
                     "max_ms": round(ns[-1] / 1e6, 4),
                     "ms_per_frame": round(sum(ns) / 1e6 / max(1, frames), 4)}
    return out


def gl_libs():
    """The GL driver libraries this process mapped (the renderer check's in-process half)."""
    keys = ("dri", "gallium", "llvmpipe", "swrast", "nvidia", "libGLX_", "libEGL_", "radeonsi",
            "iris", "zink")
    seen = set()
    with open("/proc/self/maps") as f:
        for line in f:
            parts = line.split()
            if len(parts) < 6:
                continue
            path = parts[-1]
            base = os.path.basename(path)
            if any(k in path for k in keys):
                seen.add(base)
    return sorted(seen)
