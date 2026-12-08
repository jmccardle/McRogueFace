"""Crypt of Sokoban: wall tile selection and level layout.

Both are pure logic (sets of coordinates), so nothing here needs a texture or a grid.
"""
import os
import random
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                "..", "..", "src", "scripts"))
import cos_tiles as ct
import cos_level as cl

TILE_COUNT = 660  # kenney_TD_MR_IP.png: 12 columns x 55 rows

# Tiles whose vertical stroke hugs the left / the right edge of the cell.
LEFT_TILES = {v[ct.LEFT] for v in ct.WALL_TILES.values() if isinstance(v, tuple)}
RIGHT_TILES = {v[ct.RIGHT] for v in ct.WALL_TILES.values() if isinstance(v, tuple)}


def parse(rows):
    walls = {(x, y) for y, row in enumerate(rows) for x, c in enumerate(row) if c == "#"}
    return walls, len(rows[0]), len(rows)


class NoVariants:
    """An rng that never rolls a decorative variant."""
    def random(self):
        return 1.0


def tiles_for(rows):
    walls, w, h = parse(rows)
    return ct.pick_tiles(walls, w, h, NoVariants())


def test_table_is_complete():
    assert set(ct.WALL_TILES) == set(range(16))
    for value in ct.WALL_TILES.values():
        for tile in (value if isinstance(value, tuple) else (value,)):
            assert 0 <= tile < TILE_COUNT, tile
    for tile, variants in ct.VARIANTS.items():
        assert sum(chance for _, chance in variants) < 1.0, tile
    # A stroke on one edge must never be drawn with a tile for the other edge,
    # except where the shape has no stroke-specific art (both entries equal).
    assert not (LEFT_TILES & RIGHT_TILES), LEFT_TILES & RIGHT_TILES


def test_room_outline():
    t = tiles_for(["#####",
                   "#...#",
                   "#...#",
                   "#####"])
    assert (t[0, 0], t[4, 0]) == (132, 135), "top corners"
    assert (t[0, 3], t[4, 3]) == (156, 159), "bottom corners"
    assert t[2, 0] == t[2, 3] == 133, "horizontal walls"
    assert (t[0, 1], t[4, 1]) == (144, 147), "the outline hugs the outside"
    assert t[2, 1] == ct.FLOOR_TILE


def test_walls_stay_on_wall_cells():
    """The regression this rewrite fixed: wall art drawn on walkable cells."""
    rows = ["#######",
            "#..#..#",
            "#.....#",
            "#..#..#",
            "#######"]
    walls, w, h = parse(rows)
    for cell, tile in tiles_for(rows).items():
        assert (tile == ct.FLOOR_TILE) == (cell not in walls), (cell, tile)


def test_door_does_not_shift_the_wall():
    """Both halves of a wall split by a door hug the same edge, whatever joins them."""
    t = tiles_for(["########",
                   "#..#...#",
                   "#..##..#",   # an arm to the east, above the door
                   "#......#",   # door
                   "#.##...#",   # an arm to the west, below it
                   "#..#...#",
                   "########"])
    column = [t[3, y] for y in (1, 2, 4, 5)]
    assert all(tile in LEFT_TILES for tile in column) or \
           all(tile in RIGHT_TILES for tile in column), column


def test_junctions():
    t = tiles_for(["#######",
                   "#..#..#",
                   "#..#..#",
                   "#######",
                   "#..#..#",
                   "#######"])
    assert t[3, 0] == 180, "T from the top wall"
    assert t[3, 3] == 180, "crossing"
    assert t[3, 5] == 133, "a stem from above merges with the wall's top band"
    assert t[0, 3] == 192 and t[6, 3] == 193, "T from the side walls"
    assert t[3, 1] == 144


def test_lone_pieces():
    t = tiles_for([".......",
                   ".#.#...",
                   "...#.##",
                   "......."])
    assert t[1, 1] == 146, "pillar"
    assert (t[3, 1], t[3, 2]) == (171, 169), "free-standing vertical wall"
    assert (t[5, 2], t[6, 2]) == (156, 159), "free-standing horizontal wall"


def test_solid_rock_is_not_outlined():
    t = tiles_for(["#####",
                   "#####",
                   "#####",
                   "##.##",
                   "#####"])
    assert t[2, 0] == ct.VOID_TILE and t[0, 0] == ct.VOID_TILE
    assert t[2, 2] != ct.VOID_TILE


def test_layouts():
    for seed in range(300):
        random.seed(seed)
        n_rooms = 2 + seed % 5
        lay = cl.plan_layout(20, 20, n_rooms)
        if lay is None:
            continue
        where = f"seed {seed}"
        assert len(lay.rects) >= n_rooms, where
        assert lay.connected(), where
        for x in range(20):
            assert (x, 0) in lay.walls and (x, 19) in lay.walls, where
            assert (0, x) in lay.walls and (19, x) in lay.walls, where
        for (x, y) in lay.walls:  # walls are lines: never a 2x2 block
            assert not {(x + 1, y), (x, y + 1), (x + 1, y + 1)} <= lay.walls, (where, x, y)
        for (x, y) in lay.doors:  # a door leads somewhere
            assert (lay.is_floor((x - 1, y)) and lay.is_floor((x + 1, y))) or \
                   (lay.is_floor((x, y - 1)) and lay.is_floor((x, y + 1))), (where, x, y)
        for i, (x, y, w, h) in enumerate(lay.rects):
            assert w - 1 >= cl.MIN_ROOM and h - 1 >= cl.MIN_ROOM, (where, i)
            assert all(lay.is_floor(c) for c in lay.interior(i)), (where, i)
        # every generated shape has a tile
        ct.pick_tiles(lay.walls, 20, 20)
    random.seed(1)
    assert sum(cl.plan_layout(20, 20, 4) is not None for _ in range(50)) >= 40, \
        "most rolls should give a usable layout"


if __name__ == "__main__":
    for name, fn in list(globals().items()):
        if name.startswith("test_"):
            fn()
            print("ok", name)
    print("PASS")
    sys.exit(0)
