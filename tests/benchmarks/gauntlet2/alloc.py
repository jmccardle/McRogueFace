"""Family A: allocation, timed per operation (#781; spec 5.1). Folds in the Crucible's
allocation benchmarks (grid_alloc -> A1 with layers, grid_fill -> A6, layer_fill -> A7,
entity_churn -> A8); the Crucible itself stays.

Runs in the frame loop (one operation per frame, so the window stays responsive and the
frames after an operation can be read), but the operations are timed by themselves with
perf_counter_ns. A5 (teardown) is not a job of its own: every create below is followed by a
timed destroy, reported as `destroy_ms`.

Memory guard: before each size, the footprint is predicted from the previous size's
measured RSS growth per cell; a size predicted over the job's mem budget is skipped and
says so (never silently dropped).
"""
import gc
import time

import mcrfpy

import safety
import stats

ns = time.perf_counter_ns


def _ms(a, b):
    return (b - a) / 1e6


def _summ(values):
    s = sorted(values)
    return {"n": len(s), "median": round(stats.percentile_sorted(s, 50), 4),
            "min": round(s[0], 4), "max": round(s[-1], 4)}


def _grid(side, layers=False, view=None):
    tex = mcrfpy.default_texture
    if view:
        g = mcrfpy.Grid(grid_size=(side, side), pos=(0, 0), size=view, texture=tex)
    else:
        g = mcrfpy.Grid(grid_size=(side, side), texture=tex)
    if layers:
        base = mcrfpy.TileLayer(z_index=-2, name="base", texture=tex)
        g.add_layer(base)
        base.fill(0)
        color = mcrfpy.ColorLayer(z_index=-1, name="overlay")
        g.add_layer(color)
        color.fill(mcrfpy.Color(20, 26, 38, 120))
    return g


class MemGuard:
    def __init__(self, budget_mb):
        self.budget = budget_mb
        self.per_cell = None

    def predict_mb(self, cells):
        return None if self.per_cell is None else self.per_cell * cells

    def refuse(self, cells):
        p = self.predict_mb(cells)
        return p is not None and p > self.budget, p

    def learn(self, rss_before, rss_after, cells):
        if cells >= 4096 and rss_after > rss_before:
            pc = (rss_after - rss_before) / float(cells)
            self.per_cell = max(self.per_cell or 0.0, pc)


def a1(h, p):
    out = []
    guard = MemGuard(h.job["mem_budget_mb"])
    for layers, sizes in ((False, p["sizes"]), (True, p["layer_sizes"])):
        for side in sizes:
            cells = side * side
            refuse, pred = guard.refuse(cells)
            rec = {"id": "A1", "op": "grid_create" + ("_layers" if layers else ""), "size": side}
            if refuse:
                rec.update({"status": "skipped", "reason": "mem_predict %.0f MB > %s MB" % (pred, guard.budget)})
                out.append(rec)
                continue
            create, destroy = [], []
            for _ in range(int(p["reps"])):
                gc.collect()
                yield
                r0 = safety.rss_mb()
                t0 = ns()
                g = _grid(side, layers)
                t1 = ns()
                r1 = safety.rss_mb()
                t2 = ns()
                del g
                t3 = ns()
                create.append(_ms(t0, t1))
                destroy.append(_ms(t2, t3))
                guard.learn(r0, r1, cells)
            c = _summ(create)
            rec.update({"status": "ok", "create_ms": c, "destroy_ms": _summ(destroy),
                        "ms_per_mcell": round(c["median"] / (cells / 1e6), 4)})
            out.append(rec)
    return out


def _first_frames(h, ev_idx, quiet):
    """Frame times of the event period and the two after it, against the quiet median."""
    f = h.rec.frames
    q = sorted(f[ev_idx - quiet:ev_idx])
    qmed = stats.percentile_sorted(q, 50) / 1000.0
    return {"quiet_p50_ms": round(qmed, 4), "event_ms": round(f[ev_idx] / 1000.0, 4),
            "next_ms": [round(f[ev_idx + 1] / 1000.0, 4), round(f[ev_idx + 2] / 1000.0, 4)]}


def a2(h, p):
    out = [{"id": "A2", "op": "grid_grow_in_place", "status": "n/a",
            "reason": "no Grid/GridData resize API at 0.6.0 (grid_size is read-only); measured as create-and-swap"}]
    guard = MemGuard(h.job["mem_budget_mb"])
    root = h.ctx.root
    cur = None
    yield from h.frames(30)
    for side in p["sizes"]:
        refuse, pred = guard.refuse(side * side)
        if refuse:
            out.append({"id": "A2", "op": "grid_swap", "size": side, "status": "skipped",
                        "reason": "mem_predict %.0f MB > %s MB" % (pred, guard.budget)})
            continue
        gc.collect()
        yield from h.frames(30)
        ev = h.rec.calls - 1
        r0 = safety.rss_mb()
        t0 = ns()
        new = _grid(side, layers=True, view=(1280, 720))
        new.center_camera((side / 2.0, side / 2.0))
        if cur is not None:
            root.remove(cur)
        root.append(new)
        cur = new
        t1 = ns()
        guard.learn(r0, safety.rss_mb(), side * side)
        yield from h.frames(4)
        rec = {"id": "A2", "op": "grid_swap", "size": side, "status": "ok", "op_ms": round(_ms(t0, t1), 4)}
        rec.update(_first_frames(h, ev, 30))
        rec["first_render_ms"] = round(rec["event_ms"] - rec["op_ms"] - rec["quiet_p50_ms"], 4)
        out.append(rec)
    return out


def a3(h, p):
    out = []
    root = h.ctx.root
    tex = mcrfpy.default_texture
    for side in p["sizes"]:
        g = _grid(side, layers=False, view=(1280, 720))
        g.center_camera((side / 2.0, side / 2.0))
        root.append(g)
        gc.collect()
        yield from h.frames(30)
        ev = h.rec.calls - 1
        t0 = ns()
        base = mcrfpy.TileLayer(z_index=-2, name="base", texture=tex)
        g.add_layer(base)
        base.fill(1)
        color = mcrfpy.ColorLayer(z_index=-1, name="overlay")
        g.add_layer(color)
        color.fill(mcrfpy.Color(30, 40, 60, 140))
        t1 = ns()
        yield from h.frames(4)
        rec = {"id": "A3", "op": "layer_first_render", "size": side, "status": "ok",
               "op_ms": round(_ms(t0, t1), 4)}
        rec.update(_first_frames(h, ev, 30))
        # first frame (minus the attach itself) minus the second frame
        rec["first_render_ms"] = round(rec["event_ms"] - rec["op_ms"] - rec["next_ms"][0], 4)
        out.append(rec)
        root.remove(g)
        del g
    return out


def a4(h, p):
    out = []
    tex = mcrfpy.default_texture

    def mk_frame(i):
        return mcrfpy.Frame(pos=(i % 1000, i % 700), size=(8, 8))

    def mk_caption(i):
        return mcrfpy.Caption(text="c", pos=(i % 1000, i % 700))

    def mk_sprite(i):
        return mcrfpy.Sprite(pos=(i % 1000, i % 700), texture=tex, sprite_index=i % 100)

    for kind, mk in (("Frame", mk_frame), ("Caption", mk_caption), ("Sprite", mk_sprite), ("Entity", None)):
        for count in p["counts"]:
            create, destroy, holder_ms = [], [], []
            for _ in range(int(p["reps"])):
                gc.collect()
                yield
                if mk is None:
                    g = mcrfpy.Grid(grid_size=(256, 256), texture=tex)
                    t0 = ns()
                    for i in range(count):
                        mcrfpy.Entity((i % 256, (i // 256) % 256), grid=g)
                    t1 = ns()
                    t2 = ns()
                    g.entities.clear()
                    t3 = ns()
                    del g                       # the grid's own teardown, timed apart
                    holder_ms.append(_ms(t3, ns()))
                else:
                    holder = mcrfpy.Frame(pos=(0, 0), size=(8, 8))
                    kids = holder.children
                    t0 = ns()
                    for i in range(count):
                        kids.append(mk(i))
                    t1 = ns()
                    t2 = ns()
                    kids.clear()
                    t3 = ns()
                    del kids, holder
                    holder_ms.append(_ms(t3, ns()))
                create.append(_ms(t0, t1))
                destroy.append(_ms(t2, t3))
            c = _summ(create)
            d = _summ(destroy)
            out.append({"id": "A4", "op": "create_" + kind, "count": count, "status": "ok",
                        "create_ms": c, "destroy_ms": d, "container_teardown_ms": _summ(holder_ms),
                        "us_per_object_create": round(c["median"] * 1000.0 / count, 4),
                        "us_per_object_destroy": round(d["median"] * 1000.0 / count, 4)})
    return out


def _reps(p, setup, fn):
    """setup() (not timed) builds the grid or layers; fn(state) is the timed work."""
    times = []
    work = 0
    for _ in range(int(p["reps"])):
        gc.collect()
        yield
        state = setup()
        t0 = ns()
        work = fn(state)
        times.append(_ms(t0, ns()))
        del state
        gc.collect()
    return times, work


def a6(h, p):
    side = int(p["side"])

    def setup():
        return mcrfpy.Grid(grid_size=(side, side), texture=mcrfpy.default_texture)

    def fn(g):
        for y in range(side):
            for x in range(side):
                c = g.at(x, y)
                c.walkable = True
                c.transparent = True
        return side * side

    times, work = yield from _reps(p, setup, fn)
    s = _summ(times)
    return [{"id": "A6", "op": "cell_write", "size": side, "status": "ok", "ms": s,
             "us_per_cell": round(s["median"] * 1000.0 / work, 5)}]


def a7(h, p):
    side = int(p["side"])
    rects = int(p["rects"])
    import random
    rng = random.Random(h.scene_seed("A7"))

    def setup():
        return _grid(side, layers=True)

    def fn(g):
        color = g.layer("overlay")
        tile = g.layer("base")
        span = max(1, side - 64)
        w = min(64, side)
        for i in range(rects):
            c = mcrfpy.Color(i % 256, (i * 3) % 256, (i * 7) % 256, 180)
            ox, oy = rng.randrange(span), rng.randrange(span)
            color.fill_rect((ox, oy), (w, w), c)
            tile.fill_rect((ox, oy), (w, w), i % 10)
        return rects * w * w

    times, work = yield from _reps(p, setup, fn)
    s = _summ(times)
    return [{"id": "A7", "op": "layer_fill", "size": side, "status": "ok", "ms": s,
             "us_per_cell": round(s["median"] * 1000.0 / work, 5)}]


def a8(h, p):
    side, n_ent, rounds = int(p["side"]), int(p["entities"]), int(p["rounds"])
    import random
    rng = random.Random(h.scene_seed("A8"))
    tex = mcrfpy.default_texture

    def setup():
        g = mcrfpy.Grid(grid_size=(side, side), texture=tex)
        for y in range(side):
            for x in range(side):
                g.at(x, y).walkable = True
        return g

    def fn(g):
        for _ in range(rounds):
            for _ in range(n_ent):
                e = mcrfpy.Entity(grid_pos=(rng.randrange(side), rng.randrange(side)),
                                  texture=tex, sprite_index=84)
                g.entities.append(e)
            col = g.entities
            while len(col):
                col.remove(col[len(col) - 1])
        return rounds * n_ent * 2

    times, work = yield from _reps(p, setup, fn)
    s = _summ(times)
    return [{"id": "A8", "op": "entity_add_remove", "status": "ok", "ms": s,
             "us_per_op": round(s["median"] * 1000.0 / work, 5)}]


ALLOC = {"A1": a1, "A2": a2, "A3": a3, "A4": a4, "A6": a6, "A7": a7, "A8": a8}


def run(h, scene_id, params):
    recs = yield from ALLOC[scene_id](h, params)
    return recs
