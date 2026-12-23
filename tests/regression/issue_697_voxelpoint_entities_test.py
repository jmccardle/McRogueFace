"""#697: VoxelPoint.entities lists the viewport's entities on that cell (it was a stub: always []).

As GridPoint.entities: the entities whose grid_pos is the cell, each its own wrapper
(identity kept), roots only (a child has no cell), refreshed on every read.
"""
import mcrfpy
import sys

failures = []


def check(cond, what):
    if not cond:
        failures.append(what)
        print("FAIL:", what)


vp = mcrfpy.Viewport3D(pos=(0, 0), size=(64, 64))
vp.set_grid_size(8, 8)

check(vp.at(3, 4).entities == [], "an empty cell lists no entities")

a = mcrfpy.Entity3D(pos=(3, 4))
b = mcrfpy.Entity3D(pos=(3, 4))
c = mcrfpy.Entity3D(pos=(5, 1))
for e in (a, b, c):
    vp.entities.append(e)

here = vp.at(3, 4).entities
check(isinstance(here, list), "entities is a list")
check(len(here) == 2, f"two entities on (3, 4), got {len(here)}")
check(any(e is a for e in here) and any(e is b for e in here),
      "the entities on (3, 4) are the same objects (identity)")
check(len(vp.at(5, 1).entities) == 1 and vp.at(5, 1).entities[0] is c, "c is on (5, 1)")
check(vp.at(0, 0).entities == [], "(0, 0) is empty")

# The list follows the entity: a point read again after a move sees the new cell.
point = vp.at(3, 4)
a.teleport(6, 6)
check(len(point.entities) == 1 and point.entities[0] is b, "after a teleport only b is on (3, 4)")
check(len(vp.at(6, 6).entities) == 1 and vp.at(6, 6).entities[0] is a, "a is on (6, 6)")

# A child has no cell: it is never listed, even where its parent stands.
child = mcrfpy.Entity3D()
b.children.append(child)
check(len(vp.at(3, 4).entities) == 1, "a child is not listed on its parent's cell")

# Removed from the viewport: gone from the cell.
vp.entities.remove(c)
check(vp.at(5, 1).entities == [], "a removed entity is not listed")

# Another viewport's entities never appear.
other = mcrfpy.Viewport3D(pos=(0, 0), size=(64, 64))
other.set_grid_size(8, 8)
other.entities.append(mcrfpy.Entity3D(pos=(6, 6)))
check(len(vp.at(6, 6).entities) == 1, "another viewport's entity is not listed")

if failures:
    print(f"{len(failures)} failure(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
