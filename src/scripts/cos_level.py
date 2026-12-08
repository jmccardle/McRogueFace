"""Level generation for Crypt of Sokoban.

A level is a rectangle cut into rooms by a BSP tree. Neighbouring rooms SHARE a
wall one cell thick (the wall tiles are lines, see cos_tiles.py), and doors are
gaps cut in those shared walls. Some rooms are left "open": they lose their own
walls and merge with their neighbours, which is what makes the big irregular
spaces a boulder puzzle needs.

Rooms are then cluttered with pillars and short walls, because an empty room
is no puzzle. The puzzle itself is built backwards (cos_puzzle.py): put a boulder
on every button, then un-push them, so the starting position is solvable by
construction and its difficulty, in pushes, is known.

plan_layout() is pure (sets of coordinates in, sets out), so it can be tested
without a grid or a texture. Level puts a layout on a Grid and places features.
"""
import random
import mcrfpy
import cos_tiles as ct
import cos_puzzle

MIN_ROOM = 3          # smallest room interior, in cells, on each axis
BSP_DEPTHS = (2, 2, 3)  # one is picked per level: up to 2**depth rooms
BEAM = 60             # positions kept per push when building a 3-boulder puzzle
CLUTTER = (0.10, 0.22)  # share of a room's floor turned into pillars and short walls
OPEN_ROOM_CHANCE = 0.35
EXTRA_DOOR_CHANCE = 0.35
WIDE_DOOR_CHANCE = 0.3

_texture = None


def tileset():
    """The shared tile atlas, loaded on first use."""
    global _texture
    if _texture is None:
        _texture = mcrfpy.Texture("assets/kenney_TD_MR_IP.png", 16, 16)
    return _texture


class Layout:
    """Where the walls, rooms and doors of one level are."""

    def __init__(self, width, height):
        self.width = width
        self.height = height
        self.bsp = None
        self.rects = []      # (x, y, w, h) of each BSP leaf; row y and column x are its walls
        self.walls = set()   # (x, y) of every wall cell
        self.doors = set()   # (x, y) of every door cell (floor)
        self.open_rooms = set()

    def interior(self, i):
        """Floor cells of room i (everything in its leaf except its top and left wall)."""
        x, y, w, h = self.rects[i]
        return [(cx, cy) for cx in range(x + 1, x + w) for cy in range(y + 1, y + h)]

    def surround(self, i):
        """Room i's interior plus the ring of cells around it (its walls and doors)."""
        x, y, w, h = self.rects[i]
        return {(cx, cy) for cx in range(x, x + w + 1) for cy in range(y, y + h + 1)}

    def is_floor(self, cell):
        x, y = cell
        return 0 <= x < self.width and 0 <= y < self.height and cell not in self.walls

    def shared_wall(self, i, j):
        """Cells of the wall between rooms i and j that a door could replace."""
        ax, ay, aw, ah = self.rects[i]
        bx, by, bw, bh = self.rects[j]
        if bx == ax + aw or ax == bx + bw:      # side by side
            col = max(ax, bx)
            return [(col, y) for y in range(max(ay, by) + 1, min(ay + ah, by + bh))]
        if by == ay + ah or ay == by + bh:      # one above the other
            row = max(ay, by)
            return [(x, row) for x in range(max(ax, bx) + 1, min(ax + aw, bx + bw))]
        return []

    def reachable(self, start):
        """Every floor cell that can be walked to from start."""
        seen = {start}
        frontier = [start]
        while frontier:
            x, y = frontier.pop()
            for cell in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
                if cell not in seen and self.is_floor(cell):
                    seen.add(cell)
                    frontier.append(cell)
        return seen

    def connected(self):
        floor = [(x, y) for x in range(self.width) for y in range(self.height)
                 if (x, y) not in self.walls]
        return len(self.reachable(floor[0])) == len(floor)

    def floor(self):
        return {(x, y) for x in range(self.width) for y in range(self.height)
                if (x, y) not in self.walls}

    def doorsteps(self):
        """Doors and the cells in front of them: keep these clear."""
        steps = set(self.doors)
        for (x, y) in self.doors:
            steps.update(((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)))
        return steps

    def has_block(self, near):
        """Is any of the cells in `near` part of a 2x2 block of wall?"""
        for (x, y) in near:
            for ox in (-1, 0):
                for oy in (-1, 0):
                    if {(x + ox, y + oy), (x + ox + 1, y + oy),
                        (x + ox, y + oy + 1), (x + ox + 1, y + oy + 1)} <= self.walls:
                        return True
        return False


def plan_layout(width, height):
    """Cut a width x height area into rooms. Returns a Layout, or None when this
    roll of the dice left a room unreachable (the caller rolls again).
    """
    lay = Layout(width, height)

    # 1. Rooms. The tree covers all but the last row and column: every leaf
    #    owns the wall on its top and left, and the map edge closes the rest.
    lay.bsp = mcrfpy.BSP(pos=(0, 0), size=(width - 1, height - 1))
    lay.bsp.split_recursive(depth=random.choice(BSP_DEPTHS),
                            min_size=(MIN_ROOM + 1, MIN_ROOM + 1), max_ratio=1.5,
                            seed=random.getrandbits(31))
    for leaf in lay.bsp.leaves():
        lay.rects.append((int(leaf.pos[0]), int(leaf.pos[1]),
                          int(leaf.size[0]), int(leaf.size[1])))

    # 2. Walls: each room's top row and left column, then the far map edges.
    for x, y, w, h in lay.rects:
        lay.walls.update((cx, y) for cx in range(x, x + w))
        lay.walls.update((x, cy) for cy in range(y, y + h))
    lay.walls.update((cx, height - 1) for cx in range(width))
    lay.walls.update((width - 1, cy) for cy in range(height))

    # 3. Open rooms give up their own two walls (never the map edge).
    for i, (x, y, w, h) in enumerate(lay.rects):
        if random.random() >= OPEN_ROOM_CHANCE:
            continue
        lay.open_rooms.add(i)
        if y > 0:
            lay.walls.difference_update((cx, y) for cx in range(x + 1, x + w))
        if x > 0:
            lay.walls.difference_update((x, cy) for cy in range(y + 1, y + h))

    # 4. Doors. Visit neighbouring pairs in random order: a pair that is not
    #    connected yet always gets a door, others sometimes do (loops).
    adjacency = lay.bsp.adjacency
    pairs = [(i, j) for i in range(len(lay.rects)) for j in adjacency[i] if i < j]
    random.shuffle(pairs)
    for i, j in pairs:
        spots = [c for c in lay.shared_wall(i, j) if c in lay.walls]
        if not spots:
            continue
        joined = lay.interior(j)[0] in lay.reachable(lay.interior(i)[0])
        if joined and random.random() >= EXTRA_DOOR_CHANCE:
            continue
        at = random.randrange(len(spots))
        door = [spots[at]]
        if at + 1 < len(spots) - 1 and random.random() < WIDE_DOOR_CHANCE:
            door.append(spots[at + 1])
        lay.walls.difference_update(door)
        lay.doors.update(door)

    if not lay.connected():
        return None

    # 5. Clutter: pillars and short walls inside the rooms.
    for i in range(len(lay.rects)):
        add_clutter(lay, i)
    return lay


def add_clutter(lay, room):
    """Turn some of a room's floor into pillars and short walls.

    A piece is kept only if walls stay one cell thick (no 2x2 block: there is no
    tile for it), no doorway is blocked, and every floor cell is still reachable.
    """
    cells = set(lay.interior(room))
    budget = int(len(cells) * random.uniform(*CLUTTER))
    doorsteps = lay.doorsteps()
    for _ in range(4 * budget):
        if budget <= 0:
            break
        x, y = random.choice(sorted(cells))
        dx, dy = random.choice(((1, 0), (0, 1)))
        piece = {(x + dx * n, y + dy * n) for n in range(random.randint(1, min(3, budget)))}
        if not piece <= cells or piece & lay.walls or piece & doorsteps:
            continue
        if len(piece) == 1 and not any((x + ox, y + oy) in lay.walls
                                       for ox, oy in ((1, 0), (-1, 0), (0, 1), (0, -1))):
            continue  # a lone pillar is drawn as a crate, which reads as "push me"
        lay.walls |= piece
        if lay.has_block(piece) or not lay.connected():
            lay.walls -= piece
            continue
        budget -= len(piece)


class Level:
    def __init__(self, width, height):
        self.width = width
        self.height = height
        self.grid = mcrfpy.Grid(grid_size=(width, height), texture=tileset(),
                                pos=(10, 5), size=(840, 700))
        self.layout = None
        self.bsp = None
        self.room_map = [[None] * height for _ in range(width)]  # floor cell -> room index
        self.room_cells = []                                     # room index -> cells to reveal
        self.solution = []                                       # pushes (x, y, dx, dy)
        self.pushes = 0

    def apply_layout(self, layout):
        """Copy a layout's walls onto the grid."""
        self.layout = layout
        self.bsp = layout.bsp
        for x in range(self.width):
            for y in range(self.height):
                floor = (x, y) not in layout.walls
                self.grid.at((x, y)).walkable = floor
                self.grid.at((x, y)).transparent = floor
        self.room_map = [[None] * self.height for _ in range(self.width)]
        self.room_cells = []
        for i in range(len(layout.rects)):
            for (x, y) in layout.interior(i):
                self.room_map[x][y] = i
            self.room_cells.append(layout.surround(i))

    def generate(self, buttons=1, pushes=4, chests=0, enemies=(), attempts=200):
        """Generate a level: rooms, doors, clutter, and a boulder puzzle.

        Args:
            buttons: how many buttons (and boulders) the exit needs.
            pushes: how many boulder pushes the solution should take, at least.
            chests: how many treasure chests.
            enemies: names of the enemies to place.

        Returns:
            List of (feature_name, (x, y)) for entity placement: "spawn",
            "button", "boulder", "exit", "treasure", and each enemy name.
            self.solution is the list of pushes (x, y, dx, dy) that solves it.

        Raises:
            RuntimeError: no acceptable level in `attempts` tries.
        """
        for _ in range(attempts):
            features = self.try_generate(buttons, pushes, chests, enemies)
            if features is not None:
                ct.paint_tiles(self.grid)
                return features
        raise RuntimeError(f"no level with {buttons} buttons and {pushes} pushes "
                           f"in {attempts} attempts")

    def try_generate(self, buttons, pushes, chests, enemies):
        """One attempt at generate(). Returns the feature list, or None to roll again."""
        layout = plan_layout(self.width, self.height)
        if layout is None:
            return None
        floor = layout.floor()
        quiet = sorted(floor - layout.doorsteps())
        if len(quiet) < 1 + chests + buttons:
            return None

        # Things that never move: the exit and the chests. They must not cut the map in two.
        picks = random.sample(quiet, 1 + chests + buttons)
        exit_cell, chest_cells, button_cells = picks[0], picks[1:1 + chests], picks[1 + chests:]
        fixed = [exit_cell] + chest_cells
        board = cos_puzzle.Board(self.width, self.height, floor, fixed)
        if len(list(board.pockets(0))) != 1:
            return None

        # The puzzle, backwards from solved. Keep the positions where no boulder
        # starts on a button, and take one that needs enough pushes.
        found = cos_puzzle.search_back(board, button_cells, exit_cell, max_depth=pushes + 1,
                                       beam=BEAM if buttons > 2 else None)
        button_mask = board.mask(button_cells)
        wanted = [state for state, (depth, _, _) in found.items()
                  if pushes <= depth <= pushes + 1 and not state[0] & button_mask]
        if not wanted:
            return None
        start = random.choice(wanted)
        boulder_cells = board.cells(start[0])
        pocket = set(board.cells(board.reach(start[1], start[0])))
        spawn_cells = sorted(pocket - set(button_cells) - layout.doorsteps())
        if not spawn_cells:
            return None
        spawn = random.choice(spawn_cells)

        # Enemies: anywhere free, but not on top of the player.
        taken = set(fixed) | set(button_cells) | set(boulder_cells) | {spawn}
        far = [c for c in sorted(floor - taken)
               if abs(c[0] - spawn[0]) + abs(c[1] - spawn[1]) >= 5]
        if len(far) < len(enemies):
            return None
        enemy_cells = random.sample(far, len(enemies))

        self.apply_layout(layout)
        self.solution = cos_puzzle.solution_from(found, start)
        self.pushes = found[start][0]
        return ([("spawn", spawn)] + [("button", c) for c in button_cells]
                + [("boulder", c) for c in boulder_cells] + [("exit", exit_cell)]
                + [("treasure", c) for c in chest_cells]
                + list(zip(enemies, enemy_cells)))
