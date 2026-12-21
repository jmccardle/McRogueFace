"""B1-B3: batch. Every `period` frames a burst of destroys and creates (B3: a level swap).
The burst frame and the next k frames are "event frames"; their statistics are reported
apart from the quiet frames (harness event_split)."""
import time

import mcrfpy

from . import Scene, obj_rng
from .churn import UIPool, EntityPool, churn_once


class _Batch(Scene):
    family = "B"
    tier_unit = "fraction of P per burst"
    POOL = None

    def setup(self):
        self.pool = self.POOL(self.ctx, self.seed)
        self.population = int(self.params.get("population", 4000))
        self.period = int(self.params.get("period", 60))
        self.b_frac = float(self.params.get("b_frac", 0.1))
        self.pool.resize(self.population)
        self.phase = 0

    def set_tier(self, t):
        self.b_frac = float(t)
        self.phase = 0

    def set_count(self, n):
        self.population = max(1, int(n))
        self.pool.resize(self.population)

    def count(self):
        return self.pool.n

    def on_frame(self, i):
        self.phase += 1
        if self.phase < self.period:
            return None
        self.phase = 0
        b = max(1, int(round(self.population * self.b_frac)))
        return churn_once(self.pool, b, b, event=True)

    def teardown(self):
        self.pool = None
        super().teardown()


class UIBatch(_Batch):
    id = "B1"
    title = "ui_batch"
    unit = "UI drawables"
    POOL = UIPool


class EntityBatch(_Batch):
    id = "B2"
    title = "entity_batch"
    unit = "entities"
    POOL = EntityPool


class LevelSwap(Scene):
    """B3: every `period` frames build a new side x side grid with a filled TileLayer and
    ColorLayer and `entities` entities, swap it in and drop the old one (a level change).
    The tier is the entity count."""
    id = "B3"
    title = "level_swap"
    family = "B"
    unit = "entities per level"

    def setup(self):
        self.side = int(self.params.get("side", 256))
        self.period = int(self.params.get("period", 120))
        self.n_ent = int(self.params.get("entities", 1000))
        self.grid = None
        self.levels = 0
        self.phase = 0
        self._swap()

    def _build(self):
        rng = obj_rng(self.seed, self.levels)   # level L is the same level on every run
        tex = mcrfpy.default_texture
        s = self.side
        g = mcrfpy.Grid(grid_size=(s, s), pos=(0, 0), size=(1280, 720), texture=tex)
        g.fill_color = mcrfpy.Color(10, 12, 18)
        base = mcrfpy.TileLayer(z_index=-2, name="base", texture=tex)
        g.add_layer(base)
        base.fill(self.levels % 16)
        color = mcrfpy.ColorLayer(z_index=-1, name="tint")
        g.add_layer(color)
        color.fill(mcrfpy.Color(rng.randint(0, 60), rng.randint(0, 60), rng.randint(0, 60), 90))
        for _ in range(self.n_ent):
            e = mcrfpy.Entity((rng.randrange(s), rng.randrange(s)), grid=g)
            e.sprite_index = 84 + rng.randrange(8)
        g.center_camera((rng.uniform(20, s - 20), rng.uniform(12, s - 12)))
        return g

    def _swap(self):
        new = self._build()
        old = self.grid
        if old is not None:
            self.ctx.root.remove(old)
        self.ctx.root.append(new)
        self.grid = new
        self.levels += 1

    def set_count(self, n):
        self.n_ent = max(0, int(n))
        self.phase = 0

    def count(self):
        return self.n_ent

    def on_frame(self, i):
        self.phase += 1
        if self.phase < self.period:
            return None
        self.phase = 0
        t0 = time.perf_counter_ns()
        new = self._build()
        t1 = time.perf_counter_ns()
        old = self.grid
        if old is not None:
            self.ctx.root.remove(old)
        self.ctx.root.append(new)
        self.grid = new
        self.levels += 1
        del old                                  # the old level is freed here
        t2 = time.perf_counter_ns()
        return (t2 - t0, True, {"create": t1 - t0, "swap_destroy": t2 - t1})

    def teardown(self):
        self.grid = None
        super().teardown()


SCENES = [UIBatch, EntityBatch, LevelSwap]
