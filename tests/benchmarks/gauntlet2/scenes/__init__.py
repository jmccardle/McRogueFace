"""Gauntlet 2 scenes (#781): one class per scene id, registered in SCENES.

A scene builds everything under `ctx.root` (the benchmark Scene's children) and owns no
Timer of its own except through `ctx.every_100ms` (the old Gauntlet's 100 ms simulation
tick, kept for the six trial scenes). Contract:

  setup()            build the arena (not timed)
  set_tier(t)        the fixed-tier parameter of suite.toml (a count for S scenes; k, a
                     rate or a batch fraction for C and B). Default: set_count(t).
  set_count(n)       the capacity variable: grow or shrink the live object count to n,
                     incrementally (allocation stays outside the measuring window).
  count()            the live value of the capacity variable
  on_frame(i)        per-frame work, called once per frame from the frame hook. Returns
                     None, or (op_ns, is_event) for create/destroy work it did this frame.
  tick()             the 100 ms simulation tick (only if uses_tick)
  predict_bytes(n)   estimated footprint at n, or None (capacity search caps by it)
  teardown()         drop everything

Only mcrfpy API present at tag 0.6.0 may be used (the bridge builds run these scenes).
"""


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
