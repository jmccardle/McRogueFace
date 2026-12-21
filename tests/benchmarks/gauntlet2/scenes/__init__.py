"""Gauntlet 2 scenes (#781): one class per scene id, registered in SCENES.

A scene builds everything under `ctx.root` (the benchmark Scene's children) and owns no
Timer. Every object's random properties come from obj_rng(seed, index), and ongoing
behaviour from run_rng(seed). Contract:

  setup()            build the arena (not timed)
  set_tier(t)        the fixed-tier parameter of suite.toml (a count for S scenes; k, a
                     rate or a batch fraction for C and B). Default: set_count(t).
  set_count(n)       the capacity variable: grow or shrink the live object count to n,
                     incrementally (allocation stays outside the measuring window).
  count()            the live value of the capacity variable
  on_frame(i)        per-frame work, called once per frame from the frame hook. Returns
                     None, or (op_ns, is_event[, {part: ns}]) for create/destroy work it did
                     this frame (parts such as "destroy" and "create" are reported apart).
  tick()             the simulation tick (only if uses_tick): the old trials' 100 ms work, run
                     from the frame hook every harness.TICK_EVERY frames
  predict_bytes(n)   estimated footprint at n, or None (capacity search caps by it)
  teardown()         drop everything

Only mcrfpy API present at tag 0.6.0 may be used (the bridge builds run these scenes).
"""

import random

_GOLD = 0x9E3779B97F4A7C15


def obj_rng(seed, index):
    """The RNG of object `index` of a scene: object i is the same object whatever was created,
    destroyed or ticked before it (review item 10)."""
    return random.Random(seed * _GOLD + index * 2 + 1)


def run_rng(seed):
    """The RNG of a scene's ongoing behaviour (ticks, animation relaunches), separate from the
    objects' own so that changing a count does not change what the tick does."""
    return random.Random(seed * _GOLD)


class Scene:
    id = "?"
    title = "?"
    family = "?"          # A | S | C | B | X (synthetic)
    unit = "objects"
    tier_unit = None      # unit of set_tier's parameter, if it is not `unit`
    uses_tick = False
    # the old Gauntlet trial this scene copies, its ramp base and growth (Gauntlet view)
    gauntlet_key = None
    gauntlet_base = None
    gauntlet_growth = None

    def __init__(self, ctx, params, seed):
        self.ctx = ctx
        self.params = dict(params or {})
        self.seed = seed

    def setup(self):
        pass

    def set_tier(self, t):
        self.set_count(int(t))

    def set_count(self, n):
        raise NotImplementedError

    def count(self):
        raise NotImplementedError

    def on_frame(self, i):
        return None

    def tick(self):
        pass

    def predict_bytes(self, n):
        return None

    def teardown(self):
        root = self.ctx.root
        while len(root):
            root.pop()


def registry():
    from . import trials, churn, batch, synthetic
    reg = {}
    for mod in (trials, churn, batch, synthetic):
        for cls in mod.SCENES:
            if cls.id in reg:
                raise RuntimeError("duplicate scene id %s" % cls.id)
            reg[cls.id] = cls
    return reg
