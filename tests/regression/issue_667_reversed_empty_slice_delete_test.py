"""#667: deleting an empty slice written backwards (del c[3:1]) is a no-op, as on a list.

It used to pass a reversed range to vector::erase in both the entity collection and the
drawable collection (segfault). The entity case is also in entity_collection_parity_test.py.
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

if failures:
    print("FAIL")
    for f in failures:
        print("  " + f)
    sys.exit(1)
print("PASS")
sys.exit(0)
