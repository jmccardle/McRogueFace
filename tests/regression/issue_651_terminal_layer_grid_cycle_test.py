"""#651: A TerminalLayer in a grid, whose on_output refers back to the layer, is collectable.

The guide's recipe (snippets 512/513, docs/terminal.md) wires a program object that
holds the layer to the layer's on_output:

    term -> the layer -> on_output -> program -> term     (the layer in a grid)

A layer is owned on the same footing as a drawable or an entity (#436/#441/#443):
  - while a grid holds the layer, the grid pins the layer's Python wrapper, and whoever
    owns the grid reports that pin to the collector;
  - the wrapper's own grid reference does not own the grid (as entity.grid, #437), so
    the layer's owners are exactly its wrapper and the grid that pins that wrapper.
So the wrapper reports its callbacks whenever every owner of the layer keeps the
wrapper alive, and the grid's owner reaches the wrapper through the pin. That covers
the cases a partial fix left open: the grid's view in the same garbage (a program that
also holds the grid; module globals at exit) and two terminals on one grid.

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

# 4. The program holds the grid too (the view is in the cycle): all of it is collected.
class Holder:
    def __init__(self, n=1, cache_grid_data=False):
        self.terms = [mcrfpy.TerminalLayer(grid_size=(8, 4)) for _ in range(n)]
        self.grid = mcrfpy.Grid(grid_size=(8, 4), texture=self.terms[0].texture, layers=self.terms)
        if cache_grid_data:
            self.data = self.grid.grid_data      # the view's cached GridData wrapper (#348)
        for t in self.terms:
            t.on_output = self.feed

    def feed(self, data):
        pass


for label, kw in (("one terminal", {}), ("two terminals on one grid", {"n": 2}),
                  ("with the GridData wrapper held", {"cache_grid_data": True})):
    h = Holder(**kw)
    term_refs = [weakref.ref(t) for t in h.terms]
    grid_ref = weakref.ref(h.grid)
    del h
    gc.collect()
    check(all(r() is None for r in term_refs) and grid_ref() is None,
          f"a program holding the grid and its terminals is collected ({label})")

# 5. Two terminals on one grid, the grid dropped by its last name: both are collected.
terms, grid, progs = build(n_layers=2)
refs = [weakref.ref(t) for t in terms]
del terms, grid, progs
gc.collect()
check(all(r() is None for r in refs), "two terminals on one discarded grid are collected")

# 6. The pin: a layer's wrapper lives exactly as long as a grid holds the layer, so
#    grid.layers hands back the same object the user made (#436/#443 for layers).
made = mcrfpy.TileLayer(name="pinned", grid_size=(8, 4))
made_ref = weakref.ref(made)
grid = mcrfpy.Grid(grid_size=(8, 4), layers=[made])
del made
gc.collect()
check(made_ref() is not None, "a layer's wrapper lives while a grid holds the layer")
again = grid.layer("pinned")
check(again is made_ref(), "and the grid hands back that same object")
check(again.grid is grid.grid_data, "its grid is that grid")
grid.remove_layer(again)
check(again.grid is None, "removed, its grid is None")
del again
gc.collect()
check(made_ref() is None, "removed and unnamed, the wrapper is freed")

# 7. The wrapper's grid reference does not keep the grid alive (as entity.grid, #437).
layer = mcrfpy.TileLayer(name="kept", grid_size=(8, 4))
grid = mcrfpy.Grid(grid_size=(8, 4), layers=[layer])
data_ref = weakref.ref(grid.grid_data)
del grid
gc.collect()
check(data_ref() is None, "dropping the grid frees its GridData although a layer is held")
check(layer.grid is None, "and the held layer's grid is None")

if failures:
    print(f"FAIL: {len(failures)} check(s) failed")
    sys.exit(1)
print("PASS")
sys.exit(0)
