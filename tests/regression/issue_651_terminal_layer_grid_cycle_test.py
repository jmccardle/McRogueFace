"""#651: A TerminalLayer in a grid, whose on_output refers back to the layer, is collectable.

The guide's recipe (snippets 512/513, docs/terminal.md) wires a program object that
holds the layer to the layer's on_output:

    term -> (its grid) -> the layer -> on_output -> program -> term

The layer has two owners, its wrapper and the grid it is in, so the wrapper's
tp_traverse reported nothing (#441: only an exclusive owner may) and the cycle could
never be collected: every discarded terminal leaked, and LeakSanitizer reported the
leftover at exit. When the wrapper is the only owner of that grid, both owners of the
layer are the wrapper's own, so it does own the layer exclusively and reports it.

Not covered yet (#651 stays open): the grid's view being garbage in the same collection
(module globals at interpreter exit), where the grid still has two owners when the
collector runs; the snippets' exit-time LeakSanitizer report comes from that.

The negative half keeps #441's rule: while something else (a live view in a scene)
still holds the grid, the collector must not clear the callback.
"""
import gc
import sys
import weakref

import mcrfpy

failures = []


def check(cond, msg):
    print(("ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


class Program:
    def __init__(self, term):
        self.term = term
        self.got = b""

    def feed(self, data):
        self.got += data


def build(n_layers=1, select=False):
    terms = [mcrfpy.TerminalLayer(grid_size=(8, 4)) for _ in range(n_layers)]
    grid = mcrfpy.Grid(grid_size=(8, 4), texture=terms[0].texture, layers=terms)
    progs = []
    for t in terms:
        p = Program(t)
        if select:
            t.on_select = p.feed
        else:
            t.on_output = p.feed
        progs.append(p)
    return terms, grid, progs


scene = mcrfpy.Scene("cycle")
mcrfpy.current_scene = scene

# 1. The recipe's cycle, everything dropped: the layer's wrapper is collected.
for label, kw in (("on_output", {}), ("on_select", {"select": True})):
    terms, grid, progs = build(**kw)
    ref = weakref.ref(terms[0])
    del terms, grid, progs
    gc.collect()
    check(ref() is None, f"{label} cycle through the grid is collected")

# 2. Many of them: nothing accumulates.
refs = []
for _ in range(20):
    terms, grid, progs = build()
    refs.append(weakref.ref(terms[0]))
    del terms, grid, progs
gc.collect()
check(all(r() is None for r in refs), "20 discarded terminals are all collected")

# 3. #441: a grid shown in a scene keeps its layer, and the layer keeps its callback,
#    even when every Python name for them is gone and the collector runs.
terms, grid, progs = build()
scene.children.append(grid)
ref = weakref.ref(progs[0])
del terms, grid, progs
gc.collect()
check(ref() is not None, "a layer in a shown grid keeps its on_output's program alive")
layer = scene.children[0].layers[0]
check(layer.on_output is not None, "and its on_output is still set")
layer.write("\x1b[6n")          # cursor position query: the reply goes to on_output
check(ref() is not None and ref().got.startswith(b"\x1b["), "and still receives replies")
del layer
scene.children.clear()
gc.collect()
check(ref() is None, "removed from the scene, the cycle is collected")

if failures:
    print(f"FAIL: {len(failures)} check(s) failed")
    sys.exit(1)
print("PASS")
sys.exit(0)
