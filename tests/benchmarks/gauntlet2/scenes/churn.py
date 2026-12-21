"""C1-C3: churn. A steady population; every frame the oldest k objects are destroyed and k
new ones are created at seeded positions (C3: short-lived sprites at a fixed spawn rate).

The create/destroy calls of each frame are timed (op cost); the frame time shows what
they cost the render path. Oldest objects sit at the front of their collection, so a
destroy is `pop(0)`: no search.
"""
import collections
import random
import time

import mcrfpy

from . import Scene

W, H = 1280, 720
GRID = 256


def make_ui(rng, kind):
    """One UI drawable of the churn/batch mix: Frame, Caption, Sprite in turn (1:1:1)."""
    x = rng.uniform(0, W - 40)
    y = rng.uniform(0, H - 20)
    if kind == 0:
        o = mcrfpy.Frame(pos=(x, y), size=(24, 16))
        o.fill_color = mcrfpy.Color(rng.randint(40, 200), rng.randint(40, 200), rng.randint(40, 200))
    elif kind == 1:
        o = mcrfpy.Caption(text="c%d" % rng.randint(0, 999), pos=(x, y))
    else:
        o = mcrfpy.Sprite(pos=(x, y), texture=mcrfpy.default_texture, sprite_index=rng.randint(0, 120))
    return o


class UIPool:
    """A container Frame of UI drawables, oldest first."""

    def __init__(self, ctx, rng):
        self.rng = rng
        self.box = mcrfpy.Frame(pos=(0, 0), size=(W, H))
        self.box.fill_color = mcrfpy.Color(13, 15, 20)
        ctx.root.append(self.box)
        self.kids = self.box.children
        self.n = 0
        self.serial = 0

    def add(self, k):
        kids = self.kids
        rng = self.rng
        for _ in range(k):
            kids.append(make_ui(rng, self.serial % 3))
            self.serial += 1
        self.n += k

    def drop_oldest(self, k):
        kids = self.kids
        for _ in range(min(k, self.n)):
            kids.pop(0)
        self.n = max(0, self.n - k)

    def resize(self, n):
        if n > self.n:
            self.add(n - self.n)
        elif n < self.n:
            # newest go first when shrinking the population (capacity search)
            kids = self.kids
            for _ in range(self.n - n):
                kids.pop()
            self.n = n


class EntityPool:
    """Entities on a GRID x GRID map drawn whole in a 720x720 view, oldest first."""

    def __init__(self, ctx, rng):
        self.rng = rng
        tex = mcrfpy.default_texture
        g = mcrfpy.Grid(grid_size=(GRID, GRID), pos=(280, 0), size=(720, 720), texture=tex)
        g.zoom = 720.0 / (GRID * 16)
        g.fill_color = mcrfpy.Color(18, 22, 30)
        g.center_camera((GRID / 2.0, GRID / 2.0))
        ctx.root.append(g)
        self.grid = g
        self.ents = g.entities
        self.n = 0

    def add(self, k):
        rng = self.rng
        g = self.grid
        for _ in range(k):
            e = mcrfpy.Entity((rng.randrange(GRID), rng.randrange(GRID)), grid=g)
            e.sprite_index = 84 + rng.randrange(8)
        self.n += k

    def drop_oldest(self, k):
        ents = self.ents
        for _ in range(min(k, self.n)):
            ents.pop(0)
        self.n = max(0, self.n - k)

    def resize(self, n):
        if n > self.n:
            self.add(n - self.n)
        elif n < self.n:
            ents = self.ents
            for _ in range(self.n - n):
                ents.pop()
            self.n = n


class _Churn(Scene):
    family = "C"
    tier_unit = "fraction of P per frame"
    POOL = None

    def setup(self):
        self.rng = random.Random(self.seed)
        self.pool = self.POOL(self.ctx, self.rng)
        self.population = int(self.params.get("population", 4000))
        self.k_frac = float(self.params.get("k_frac", 0.05))
        self.pool.resize(self.population)

    def set_tier(self, t):
        self.k_frac = float(t)

    def set_count(self, n):
        self.population = max(1, int(n))
        self.pool.resize(self.population)

    def count(self):
        return self.pool.n

    def k(self):
        return max(1, int(round(self.population * self.k_frac)))

    def on_frame(self, i):
        k = self.k()
        t0 = _ns()
        self.pool.drop_oldest(k)
        self.pool.add(k)
        return (_ns() - t0, False)

    def teardown(self):
        self.pool = None
        super().teardown()


class UIChurn(_Churn):
    id = "C1"
    title = "ui_churn"
    unit = "UI drawables"
    POOL = UIPool


class EntityChurn(_Churn):
    id = "C2"
    title = "entity_churn"
    unit = "entities"
    POOL = EntityPool


class ParticleChurn(Scene):
    """C3: short-lived Sprites. Every frame `rate` spawn and the ones `lifetime` frames old
    are destroyed, so the population settles at rate x lifetime."""
    id = "C3"
    title = "particle_churn"
    family = "C"
    unit = "sprites per frame"

    def setup(self):
        self.rng = random.Random(self.seed)
        self.lifetime = int(self.params.get("lifetime", 30))
        self.rate = int(self.params.get("rate", 50))
        self.box = mcrfpy.Frame(pos=(0, 0), size=(W, H))
        self.box.fill_color = mcrfpy.Color(13, 15, 20)
        self.ctx.root.append(self.box)
        self.kids = self.box.children
        self.batches = collections.deque()

    def set_count(self, n):
        self.rate = max(1, int(n))

    def count(self):
        return self.rate

    def on_frame(self, i):
        t0 = _ns()
        kids = self.kids
        while len(self.batches) >= self.lifetime:
            for _ in range(self.batches.popleft()):
                kids.pop(0)
        rng = self.rng
        tex = mcrfpy.default_texture
        for _ in range(self.rate):
            kids.append(mcrfpy.Sprite(pos=(rng.uniform(0, W - 16), rng.uniform(0, H - 16)),
                                      texture=tex, sprite_index=rng.randint(0, 120)))
        self.batches.append(self.rate)
        return (_ns() - t0, False)

    def teardown(self):
        self.batches.clear()
        super().teardown()


_ns = time.perf_counter_ns


SCENES = [UIChurn, EntityChurn, ParticleChurn]
