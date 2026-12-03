"""#667: deleting an empty slice written backwards (del c[3:1]) is a no-op, as on a list.

It used to pass a reversed range to vector::erase in both the entity collection and the
drawable collection (segfault). The entity case is also in entity_collection_parity_test.py.

Assigning to such a slice (c[3:1] = [n]) inserts at `start`, as on a list. It used to copy
the members between stop and start a second time ([e0,e1,e2,n,e1,e2,e3]), leaving one
object in the collection twice and its .grid / .parent wrong after either copy was removed.
"""
import sys
import mcrfpy

failures = []


def check(cond, msg):
    if not cond:
        failures.append(msg)


grid = mcrfpy.Grid(grid_size=(8, 8), texture=mcrfpy.default_texture)
for i in range(5):
    grid.entities.append(mcrfpy.Entity(grid_pos=(i, 0)))
frame = mcrfpy.Frame(pos=(0, 0), size=(100, 100))
for i in range(5):
    frame.children.append(mcrfpy.Frame(pos=(i, 0), size=(5, 5)))

for label, c in (("grid.entities", grid.entities), ("frame.children", frame.children)):
    before = list(c)
    for sl in (slice(3, 1), slice(4, 0), slice(5, 2), slice(-1, -3), slice(2, 2)):
        ref = list(range(5))
        del ref[sl]
        del c[sl]
        check(len(ref) == 5, "test is wrong: the reference list changed")
        check(list(c) == before, f"{label}: del c[{sl.start}:{sl.stop}] changed the collection")
    del c[1:3]                       # a real deletion still works afterwards
    check(list(c) == [before[0], before[3], before[4]], f"{label}: del c[1:3] after no-ops")



def owner(label, x):
    return x.grid if label == "grid.entities" else x.parent


SLICES = (slice(3, 1), slice(4, 0), slice(5, 2), slice(-1, -3), slice(2, 2), slice(0, 0),
          slice(9, 1), slice(1, 3), slice(3, 1, None))


def fresh(label):
    if label == "grid.entities":
        g = mcrfpy.Grid(grid_size=(8, 8), texture=mcrfpy.default_texture)
        es = [mcrfpy.Entity(grid_pos=(i, 0)) for i in range(4)]
        g.entities.extend(es)
        return g, g.entities, es, lambda: mcrfpy.Entity(grid_pos=(5, 5))
    f = mcrfpy.Frame(pos=(0, 0), size=(100, 100))
    es = [mcrfpy.Frame(pos=(i, 0), size=(5, 5)) for i in range(4)]
    f.children.extend(es)
    return f, f.children, es, lambda: mcrfpy.Frame(pos=(0, 0), size=(1, 1))


for label in ("grid.entities", "frame.children"):
    for sl in SLICES:
        own, c, es, make = fresh(label)
        n, m = make(), make()
        ref = list(es)
        ref[sl] = [n, m]
        c[sl] = [n, m]
        got = list(c)
        tag = f"{label}: c[{sl.start}:{sl.stop}] = [n, m]"
        check(len(got) == len(ref) and all(a is b for a, b in zip(got, ref)),
              f"{tag}: order differs from a list ({len(got)} vs {len(ref)} members)")
        check(all(sum(1 for x in got if x is y) == 1 for y in got), f"{tag}: a member appears twice")
        for x in es + [n, m]:
            kept = any(x is y for y in ref)
            check((owner(label, x) is not None) == kept,
                  f"{tag}: {'kept' if kept else 'removed'} member has owner {owner(label, x)!r}")
        # removing a kept original leaves no stale copy behind
        if len(got) > 2:
            victim = got[-1]
            c.remove(victim)
            check(not any(x is victim for x in c) and owner(label, victim) is None,
                  f"{tag}: remove() left a copy or an owner")

if failures:
    print("FAIL")
    for f in failures:
        print("  " + f)
    sys.exit(1)
print("PASS")
sys.exit(0)
