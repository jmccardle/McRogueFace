"""Gauntlet 2 in-engine harness (#781): frame recorder, measuring windows, job runners.

Runs inside mcrogueface (windowed, under Xvfb or a real display). One process runs one
job: fixed tiers of one scene, a capacity search on one scene, or one allocation (A) scene.

FRAME HOOK. The benchmark scene is a Python subclass of mcrfpy.Scene with an update(dt)
method. GameEngine::doFrame() calls McRFPy_API::updatePythonScenes(frameTime) once per
frame, for the current scene only, and only a Python subclass's update() is called (#343);
this is so at tag 0.6.0 and on master. The time between two consecutive update() calls is
one whole frame period: the rest of the frame's simulation, render and present, and the
next frame's timers. The harness proves "once per frame" in every window: the number of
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


class Harness:
    def __init__(self, job, scene_obj):
        self.job = job
        self.scene_obj = scene_obj
        self.ctx = Ctx(scene_obj)
        self.rec = Recorder()
        self.ops = []           # (period index, op ns, is_event)
        self.scene = None
        self.tick_timer = None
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
            if self.scene is not None:
                r = self.scene.on_frame(i)
                if r is not None:
                    self.ops.append((i, int(r[0]), bool(r[1])))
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
        """W warm-up frames (discarded), then up to M measured frames. Returns a dict."""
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
            if strikes and self.rec.frames[-1] > hard_ms * 1000:
                slow += 1
                if slow >= strikes:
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
        ops = [o for o in self.ops if start <= o[0] < end]
        events = [o[0] - start for o in ops if o[2]]
        edt = sorted(self.rec.engine_dt[start:end])
        edt_med = edt[len(edt) // 2]
        edt_unit = "s" if edt_med < 1.0 else "ms"
        edt_ms = edt_med * (1000.0 if edt_unit == "s" else 1.0)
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
            ns = sorted(o[1] for o in ops)
            w["op_costs"] = {"n": len(ns), "mean_ms": round(sum(ns) / len(ns) / 1e6, 4),
                             "p50_ms": round(stats.percentile_sorted(ns, 50) / 1e6, 4),
                             "p95_ms": round(stats.percentile_sorted(ns, 95) / 1e6, 4),
                             "max_ms": round(ns[-1] / 1e6, 4)}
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
        if cls.uses_tick:
            self.tick_timer = mcrfpy.Timer("g2_tick", lambda t, rt: sc.tick(), 100)
        self.scene = sc
        return sc

    def rss_check(self):
        rss = safety.rss_mb()
        return rss, rss > float(self.job["rss_ceiling_mb"])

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
        if self.job.get("gc_frozen"):
            gc.collect()
            gc.freeze()
        return sc

    def run_tiers(self):
        sc = self._setup_scene()
        win = self.job["window"]
        out = []
        for tier in self.job["tiers"]:
            t0 = time.perf_counter_ns()
            sc.set_tier(tier)
            op_ms = (time.perf_counter_ns() - t0) / 1e6
            rss, over = self.rss_check()
            if over:
                raise MemoryError("RSS %.0f MB over the %s MB ceiling after set_tier(%r)"
                                  % (rss, self.job["rss_ceiling_mb"], tier))
            yield from self.frames(win["settle"])
            w = yield from self.window(win["warmup"], win["measured"], win["cap_s"])
            w.update({"id": sc.id, "tier": tier, "count": sc.count(), "seed": "%016x" % sc.seed,
                      "set_tier_ms": round(op_ms, 3), "rss_mb": round(rss, 1)})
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
        max_n = int(cfg["max_n"])
        mem_budget = float(cfg.get("mem_budget_mb", 2048)) * 1024 * 1024
        pb = sc.predict_bytes(max_n)
        if pb is not None and pb > mem_budget:
            lo, hi = 1, max_n      # largest n whose prediction fits
            while lo < hi:
                mid = (lo + hi + 1) // 2
                if sc.predict_bytes(mid) <= mem_budget:
                    lo = mid
                else:
                    hi = mid - 1
            max_n = lo
        n0 = min(int(cfg["n0"]), max_n)
        gen = search_mod.capacity_search(n0=n0, max_n=max_n, tol=float(cfg.get("tol", 0.02)),
                                         confirm=int(cfg.get("confirm", 3)), need=int(cfg.get("need", 2)))
        probes = []
        mem_fail = False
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
            if over:
                passed = False
                mem_fail = True
                rec["refused"] = "mem_rss"
            else:
                yield from self.frames(win["settle"])
                w = yield from self.window(win["warmup"], win["measured"], win["cap_s"], strikes=3)
                passed = (w["window"]["aborted"] is None and not w["window"]["capped"]
                          and w["stats"][criterion] <= budget)
                rec.update({"stats": {k: w["stats"][k] for k in
                                      ("n", "p50_ms", "p95_ms", "p99_ms", "max_ms", "mean_ms")},
                            "window": w["window"], "hook_check": w["hook_check"], "gc": w["gc"],
                            "frames_us_z": w["frames_us_z"]})
            rec["passed"] = passed
            probes.append(rec)
            print("[g2] %s probe %-7s n=%-7d %s=%.2f ms %s" % (
                sc.id, phase, n, criterion, rec.get("stats", {}).get(criterion, float("nan")),
                "PASS" if passed else "fail"))
            sys.stdout.flush()
            try:
                req = gen.send(passed)
            except StopIteration as stop:
                res = stop.value
                break
        if mem_fail and res["bound"] != "floor":
            res["bound"] = "memory"   # an RSS refusal (counted as a fail) shaped the bracket
        res.update({"id": sc.id, "unit": sc.unit, "n0": n0, "max_n": max_n, "criterion": criterion,
                    "budget_ms": budget, "wall_s": round(time.monotonic() - t_start, 1),
                    "probe_detail": probes})
        at = [p for p in probes if p["n"] == res["n_star"] and "stats" in p]
        if at:
            res["at_n_star"] = at[-1]["stats"]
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
        if self.tick_timer is not None:
            self.tick_timer.stop()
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
