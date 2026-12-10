"""Tile selection for Crypt of Sokoban: walls are box-drawing.

The wall art (Kenney Micro Roguelike, inside kenney_TD_MR_IP.png) draws a wall as
a LINE running through a wall cell, the way box-drawing characters do. There is
no "solid rock" tile, so the level generator makes walls one cell thick and this
module only has to answer one question per wall cell:

    which of my four neighbours are walls too?

That is four yes/no answers, so 16 cases, and WALL_TILES lists all 16.

The one subtlety is the vertical stroke. A horizontal wall fills the width of its
cell, but a vertical wall is a 4-pixel line hugging the LEFT or the RIGHT edge of
its cell (tiles 144 and 147), and so is the stem of every corner and T-piece. The
cells of one vertical wall must agree on a side or the line would jog sideways.
So the side is chosen once per column (choose_sides), and every entry that has a
vertical stroke is a pair: (line on the left, line on the right).

Every (shape, side) combination has a tile, because a horizontal wall's top band
spans its whole cell: a vertical line ending on it from above merges with it,
and a line beside it touches it. That is why some shapes reuse a simpler tile.

Nothing here touches the engine except paint_tiles(), so the rest can be tested
with plain sets of coordinates.
"""
import random

# -- Neighbour bits -------------------------------------------------------
N, E, S, W = 1, 2, 4, 8
DIRECTIONS = ((N, 0, -1), (E, 1, 0), (S, 0, 1), (W, -1, 0))

LEFT, RIGHT = 0, 1

# -- The rule table -------------------------------------------------------
# Key: which neighbours are walls. Value: a tile, or (line on left, line on right)
# for shapes with a vertical stroke.
WALL_TILES = {
    0:             146,         # pillar: a wall cell with no wall neighbours
    # horizontal strokes
    E:             156,         # left end of a horizontal wall
    W:             159,         # right end
    E | W:         133,         # horizontal wall
    # vertical strokes
    S:             (171, 170),  # top end of a vertical wall
    N:             (169, 168),  # bottom end (shows the wall's face)
    N | S:         (144, 147),  # vertical wall
    # corners. A proper corner tile exists only when the horizontal arm leaves
    # from the stroke's own side; from the other side the arm starts in the next
    # cell and simply touches the line, so the plain end piece is correct.
    E | S:         (132, 170),
    S | W:         (171, 135),
    N | E:         (156, 168),
    N | W:         (169, 159),
    # T-pieces, same reasoning
    N | E | S:     (192, 147),
    N | S | W:     (144, 193),
    E | S | W:     (180, 181),  # horizontal wall with a stem going down
    N | E | W:     133,         # stem from above merges with the top band
    N | E | S | W: (180, 181),  # crossing: as above, plus the stem going down
}

FLOOR_TILE = 145
VOID_TILE = 145   # wall with no floor near it: nothing to outline

# Decorative stand-ins: {tile: ((variant, chance), ...)}. Same shape, different bricks.
VARIANTS = {
    133: ((182, 0.04), (183, 0.04)),
    156: ((194, 0.10),),
    159: ((195, 0.10),),
    FLOOR_TILE: ((184, 0.03),),
}

assert set(WALL_TILES) == set(range(16)), "WALL_TILES must cover all 16 neighbour masks"


# -- Pure logic -----------------------------------------------------------
def outline_cells(walls, width, height):
    """The walls worth drawing: those with floor somewhere in their 8 neighbours."""
    drawn = set()
    for (x, y) in walls:
        for dx in (-1, 0, 1):
            for dy in (-1, 0, 1):
                nx, ny = x + dx, y + dy
                if 0 <= nx < width and 0 <= ny < height and (nx, ny) not in walls:
                    drawn.add((x, y))
    return drawn


def neighbour_masks(drawn):
    """{cell: N|E|S|W bits} saying which neighbours of each drawn wall are drawn walls."""
    masks = {}
    for (x, y) in drawn:
        mask = 0
        for bit, dx, dy in DIRECTIONS:
            if (x + dx, y + dy) in drawn:
                mask |= bit
        masks[(x, y)] = mask
    return masks


def choose_sides(masks):
    """{x: LEFT or RIGHT}: which edge the vertical strokes of each column hug.

    One side per COLUMN, not per wall: a wall interrupted by a door must come
    out the other end of the doorway on the same edge. Each cell with a
    horizontal arm on exactly one side votes for the side that gives it a proper
    corner or T tile: an arm to the east wants the line on the left, and the
    reverse. Ties go left.
    """
    votes = {}
    for (x, y), mask in masks.items():
        if not mask & (N | S):
            continue  # no vertical stroke here
        arms = mask & (E | W)
        votes[x] = votes.get(x, 0) + (arms == W) - (arms == E)
    return {x: RIGHT if v > 0 else LEFT for x, v in votes.items()}


def vary(tile, rng):
    """Swap a tile for one of its decorative variants, by chance."""
    roll = rng.random()
    for variant, chance in VARIANTS.get(tile, ()):
        if roll < chance:
            return variant
        roll -= chance
    return tile


def pick_tiles(walls, width, height, rng=random):
    """Choose a tile for every cell. walls is a set of (x, y); the rest is floor.

    Returns {(x, y): tile index} for the whole width x height area.
    """
    drawn = outline_cells(walls, width, height)
    masks = neighbour_masks(drawn)
    sides = choose_sides(masks)
    tiles = {}
    for x in range(width):
        for y in range(height):
            cell = (x, y)
            if cell not in walls:
                tile = FLOOR_TILE
            elif cell not in drawn:
                tile = VOID_TILE
            else:
                tile = WALL_TILES[masks[cell]]
                if isinstance(tile, tuple):
                    tile = tile[sides[x]]
            tiles[cell] = vary(tile, rng)
    return tiles


# -- Engine glue ----------------------------------------------------------
def paint_tiles(grid, rng=random):
    """Paint a grid's tile layer from its walkability: unwalkable cells are walls."""
    width, height = int(grid.grid_size.x), int(grid.grid_size.y)
    walls = {(x, y) for x in range(width) for y in range(height)
             if not grid.at((x, y)).walkable}
    layer = grid.layer("tilesprite")
    for cell, tile in pick_tiles(walls, width, height, rng).items():
        layer.set(cell, tile)
