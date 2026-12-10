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
import cos_puzzle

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
    made = 0
    for seed in range(100):
        random.seed(seed)
        lay = cl.plan_layout(15, 15)
        if lay is None:
            continue
        made += 1
        where = f"seed {seed}"
        assert lay.connected(), where
        for x in range(15):
            assert (x, 0) in lay.walls and (x, 14) in lay.walls, where
            assert (0, x) in lay.walls and (14, x) in lay.walls, where
        assert not lay.has_block(lay.walls), (where, "walls are lines: never a 2x2 block")
        for (x, y) in lay.doors:  # a door leads somewhere
            assert (lay.is_floor((x - 1, y)) and lay.is_floor((x + 1, y))) or \
                   (lay.is_floor((x, y - 1)) and lay.is_floor((x, y + 1))), (where, x, y)
        for i, (x, y, w, h) in enumerate(lay.rects):
            assert w - 1 >= cl.MIN_ROOM and h - 1 >= cl.MIN_ROOM, (where, i)
        # every generated shape has a tile
        ct.pick_tiles(lay.walls, 15, 15)
    assert made >= 80, f"most rolls should give a usable layout, got {made}/100"


# -- The puzzle search ------------------------------------------------------
def board_from(rows):
    floor = {(x, y) for y, row in enumerate(rows) for x, c in enumerate(row) if c != "#"}
    find = lambda ch: [(x, y) for y, row in enumerate(rows) for x, c in enumerate(row) if c == ch]
    exit_cell = find("E")[0]
    board = cos_puzzle.Board(len(rows[0]), len(rows), floor, [exit_cell])
    return board, find("o"), find("_"), find("@")[0], exit_cell


def test_solve_known_puzzles():
    board, boulders, buttons, player, exit_cell = board_from(["#######",
                                                              "#@o._E#",
                                                              "#######"])
    assert cos_puzzle.solve(board, boulders, buttons, player, exit_cell) is None, \
        "the boulder would end up between the player and the exit"
    board, boulders, buttons, player, exit_cell = board_from(["#######",
                                                              "#@o._.#",
                                                              "#...E.#",
                                                              "#######"])
    assert cos_puzzle.solve(board, boulders, buttons, player, exit_cell) == \
        [(2, 1, 1, 0), (3, 1, 1, 0)]
    board, boulders, buttons, player, exit_cell = board_from(["######",
                                                              "#o..E#",
                                                              "#.@._#",
                                                              "######"])
    assert cos_puzzle.solve(board, boulders, buttons, player, exit_cell) is None, \
        "a boulder in a corner can never be pushed out"


def replay(board, boulders, pushes, player):
    """Carry out pushes by the rules of the game, checking each one is legal."""
    boulders = set(boulders)
    for x, y, dx, dy in pushes:
        stand, land = (x - dx, y - dy), (x + dx, y + dy)
        pocket = board.cells(board.reach(board.bit(player), board.mask(boulders)))
        assert (x, y) in boulders, "there is a boulder to push"
        assert stand in pocket, "the player can walk to the pushing spot"
        assert board.bit(land) & board.free and land not in boulders, "the boulder has room"
        boulders.remove((x, y))
        boulders.add(land)
        player = (x, y)
    return boulders, player


def test_search_back_positions_are_solvable():
    """Every start the generator can pick is solved by the pushes recorded for it."""
    for seed in range(15):
        random.seed(seed)
        lay = cl.plan_layout(15, 15)
        if lay is None:
            continue
        n_buttons = 1 + seed % 3
        floor = lay.floor()
        picks = random.sample(sorted(floor - lay.doorsteps()), 1 + n_buttons)
        exit_cell, buttons = picks[0], picks[1:]
        board = cos_puzzle.Board(15, 15, floor, [exit_cell])
        found = cos_puzzle.search_back(board, buttons, exit_cell, max_depth=8,
                                       beam=40 if n_buttons == 3 else None)
        states = sorted(found, key=lambda s: found[s][0])[-25:]
        for state in states:
            depth = found[state][0]
            pushes = cos_puzzle.solution_from(found, state)
            assert len(pushes) == depth
            start = board.cells(board.reach(state[1], state[0]))[0]
            boulders, player = replay(board, board.cells(state[0]), pushes, start)
            assert boulders == set(buttons), (seed, "every button is covered")
            pocket = board.cells(board.reach(board.bit(player), board.mask(boulders)))
            ex, ey = exit_cell
            assert {(ex + 1, ey), (ex - 1, ey), (ex, ey + 1), (ex, ey - 1)} & set(pocket), \
                (seed, "the player can reach the exit afterwards")
            if n_buttons == 1:   # without a beam the depth is exact
                best = cos_puzzle.solve(board, board.cells(state[0]), buttons, start, exit_cell)
                assert len(best) == depth, (seed, len(best), depth)


if __name__ == "__main__":
    for name, fn in list(globals().items()):
        if name.startswith("test_"):
            fn()
            print("ok", name)
    print("PASS")
    sys.exit(0)
