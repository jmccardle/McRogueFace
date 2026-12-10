"""Sokoban search for Crypt of Sokoban: build a puzzle backwards, solve one forwards.

A puzzle state is (where the boulders are, which pocket of floor the player is
in). Walking around costs nothing, so the player's exact cell does not matter,
only the set of cells they can reach without pushing; a state changes when a
boulder is pushed.

    search_back()  starts from the SOLVED position (a boulder on every button, the
                   player able to walk to the exit) and un-pushes boulders, breadth
                   first. Every state it finds can be solved, in as many pushes as
                   its depth in the search. The level generator picks one deep
                   enough for the dungeon level and starts the player there.
    solve()        goes the other way, from any position, and returns the pushes.

The board is a bitboard: one Python int with a bit per cell, so "everywhere the
player can walk" is a handful of shifts and masks instead of a queue. Rows are
stored one cell wider than the map; that spare column is never floor, so a shift
east or west can never wrap onto the neighbouring row.

Pure logic: no engine imports.
"""
import random
from collections import deque


class Board:
    """The fixed part of a puzzle: where the floor is."""

    def __init__(self, width, height, floor, fixed=()):
        """floor: walkable cells. fixed: floor cells nothing may enter (chests, the exit)."""
        self.width = width
        self.height = height
        self.stride = width + 1
        self.free = self.mask(c for c in floor if c not in set(fixed))
        east, south = 1, self.stride
        self.steps = (east, -east, south, -south)
        self.deltas = {east: (1, 0), -east: (-1, 0), south: (0, 1), -south: (0, -1)}

    def bit(self, cell):
        x, y = cell
        if not (0 <= x < self.width and 0 <= y < self.height):
            return 0
        return 1 << (y * self.stride + x)

    def mask(self, cells):
        m = 0
        for cell in cells:
            m |= self.bit(cell)
        return m

    def cells(self, mask):
        out = []
        while mask:
            low = mask & -mask
            index = low.bit_length() - 1
            out.append((index % self.stride, index // self.stride))
            mask ^= low
        return out

    @staticmethod
    def shift(mask, step):
        return mask << step if step > 0 else mask >> -step

    def reach(self, start, boulders):
        """Every cell the player can walk to from the cells in `start`."""
        open_floor = self.free & ~boulders
        s = self.stride
        region = start & open_floor
        while True:
            grown = (region | region << 1 | region >> 1 | region << s | region >> s) & open_floor
            if grown == region:
                return region
            region = grown

    def pockets(self, boulders):
        """The separate walkable regions, given where the boulders are."""
        left = self.free & ~boulders
        while left:
            region = self.reach(left & -left, boulders)
            yield region
            left &= ~region

    def push_tuple(self, boulder_bit, step):
        (x, y), = self.cells(boulder_bit)
        dx, dy = self.deltas[step]
        return (x, y, dx, dy)


def search_back(board, buttons, exit_cell, max_depth, beam=None, rng=random):
    """Un-push boulders from the solved position, one layer of pushes at a time.

    buttons: cells that need a boulder. exit_cell: the player must be able to
    stand next to it once the last boulder is home. max_depth: stop after this
    many pushes.

    beam: with several boulders the number of positions explodes, so when a
    layer holds more than `beam` of them only a random `beam` are un-pushed
    further. Every position found is still solvable, by the pushes recorded for
    it; its depth is then an upper bound on the pushes needed, not the exact
    count (a shorter way may run through positions that were not explored).
    Without a beam the depth is exact.

    Returns {state: (depth, next_state, push)} where state is (boulder mask,
    lowest bit of the player's pocket), and push = (x, y, dx, dy) is the first
    push of its solution: the boulder at (x, y), in direction (dx, dy), which
    leads to next_state.
    """
    goal = board.mask(buttons)
    ex, ey = exit_cell
    beside_exit = board.mask(((ex + 1, ey), (ex - 1, ey), (ex, ey + 1), (ex, ey - 1)))
    found = {}
    layer = []
    for pocket in board.pockets(goal):
        if pocket & beside_exit:
            state = (goal, pocket & -pocket)
            found[state] = (0, None, None)
            layer.append(state)

    for depth in range(1, max_depth + 1):
        if beam is not None and len(layer) > beam:
            layer = rng.sample(layer, beam)
        earlier_layer = []
        for state in layer:
            boulders, where = state
            pocket = board.reach(where, boulders)
            left = boulders
            while left:
                boulder = left & -left
                left ^= boulder
                for step in board.steps:
                    # The push we are undoing moved a boulder by `step` into `boulder`.
                    came_from = board.shift(boulder, -step)   # where the pusher ended up
                    stood = board.shift(came_from, -step)     # where the pusher stood
                    if not came_from & pocket or not stood & board.free & ~boulders:
                        continue
                    before = boulders ^ boulder | came_from
                    before_pocket = board.reach(stood, before)
                    earlier = (before, before_pocket & -before_pocket)
                    if earlier not in found:
                        found[earlier] = (depth, state, board.push_tuple(came_from, step))
                        earlier_layer.append(earlier)
        layer = earlier_layer
        if not layer:
            break
    return found


def solution_from(found, state):
    """The pushes that solve `state`, read off a search_back() result."""
    pushes = []
    while found[state][1] is not None:
        _, state, push = found[state]
        pushes.append(push)
    return pushes


def solve(board, boulders, buttons, player, exit_cell=None, max_states=40000):
    """Shortest list of pushes (x, y, dx, dy) that covers every button.

    Returns [] when already solved, None when there is no solution, and raises
    SearchTooBig when the search ran out of room before deciding.
    """
    goal = board.mask(buttons)
    start_boulders = board.mask(boulders)
    beside_exit = 0
    if exit_cell is not None:
        ex, ey = exit_cell
        beside_exit = board.mask(((ex + 1, ey), (ex - 1, ey), (ex, ey + 1), (ex, ey - 1)))
    pocket = board.reach(board.bit(player), start_boulders)
    start = (start_boulders, pocket & -pocket)
    parent = {start: None}
    queue = deque([start])
    while queue:
        state = queue.popleft()
        boulders_now, where = state
        pocket = board.reach(where, boulders_now)
        if boulders_now & goal == goal and (not beside_exit or pocket & beside_exit):
            pushes = []
            while parent[state] is not None:
                state, push = parent[state]
                pushes.append(push)
            return pushes[::-1]
        if len(parent) > max_states:
            raise SearchTooBig(len(parent))
        left = boulders_now
        while left:
            boulder = left & -left
            left ^= boulder
            for step in board.steps:
                stand = board.shift(boulder, -step)
                land = board.shift(boulder, step)
                if not stand & pocket or not land & board.free & ~boulders_now:
                    continue
                after = boulders_now ^ boulder | land
                after_pocket = board.reach(boulder, after)
                new = (after, after_pocket & -after_pocket)
                if new not in parent:
                    parent[new] = (state, board.push_tuple(boulder, step))
                    queue.append(new)
    return None


class SearchTooBig(Exception):
    """solve() gave up: more states than max_states."""
