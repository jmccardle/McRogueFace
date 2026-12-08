"""Level generation for Crypt of Sokoban.

A level is a rectangle cut into rooms by a BSP tree. Neighbouring rooms SHARE a
wall one cell thick (the wall tiles are lines, see cos_tiles.py), and doors are
gaps cut in those shared walls. Some rooms are left "open": they lose their own
walls and merge with their neighbours, which is what makes the big irregular
spaces a boulder puzzle needs.

plan_layout() is pure (sets of coordinates in, sets out), so it can be tested
without a grid or a texture. Level puts a layout on a Grid and places features.
"""
import random
import mcrfpy
import cos_tiles as ct

MIN_ROOM = 4          # smallest room interior, in cells, on each axis
BSP_DEPTH = 3         # up to 2**depth rooms, fewer when they would get too small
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
        floor = self.width * self.height - len(self.walls)
        return len(self.reachable(self.interior(0)[0])) == floor


def plan_layout(width, height, n_rooms):
    """Cut a width x height area into at least n_rooms rooms. Returns a Layout,
    or None when this roll of the dice did not give enough rooms or left one
    unreachable (the caller rolls again).
    """
    lay = Layout(width, height)

    # 1. Rooms. The tree covers all but the last row and column: every leaf
    #    owns the wall on its top and left, and the map edge closes the rest.
    lay.bsp = mcrfpy.BSP(pos=(0, 0), size=(width - 1, height - 1))
    lay.bsp.split_recursive(depth=max(BSP_DEPTH, (n_rooms - 1).bit_length()),
                            min_size=(MIN_ROOM + 1, MIN_ROOM + 1), max_ratio=1.5,
                            seed=random.getrandbits(31))
    for leaf in lay.bsp.leaves():
        lay.rects.append((int(leaf.pos[0]), int(leaf.pos[1]),
                          int(leaf.size[0]), int(leaf.size[1])))
    if len(lay.rects) < n_rooms:
        return None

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

    return lay if lay.connected() else None


class Level:
    def __init__(self, width, height):
        self.width = width
        self.height = height
        self.grid = mcrfpy.Grid(grid_size=(width, height), texture=tileset(),
                                pos=(10, 5), size=(1014, 700))
        self.layout = None
        self.bsp = None
        self.room_map = [[None] * height for _ in range(width)]  # floor cell -> room index
        self.room_cells = []                                     # room index -> cells to reveal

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

    def place_feature(self, room, taken):
        """A random free floor cell in a room, away from its doorways.

        Returns None when the room is full.
        """
        doorsteps = {(x + dx, y + dy) for (x, y) in self.layout.doors
                     for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1))}
        free = [c for c in self.layout.interior(room)
                if c not in taken and c not in doorsteps]
        return random.choice(free) if free else None

    def generate_boulder_by_pull(self, button_pos, min_pulls=3, max_pulls=20,
                                  min_distance=3, obstacles=None):
        """Generate a boulder position by reverse-solving from the button.

        Places the boulder on the button, then simulates reverse pushes
        (un-pushes) to move it away. The resulting puzzle is guaranteed
        solvable by reversing the sequence.

        A forward push in direction d means: player at B-d pushes boulder
        from B to B+d. To reverse this, boulder goes from B+d back to B,
        requiring B to be walkable and B-d (player's push position) to be
        walkable.

        Args:
            button_pos: (x, y) of the button
            min_pulls: minimum successful un-pushes for interesting puzzle
            max_pulls: maximum un-pushes to attempt
            min_distance: minimum manhattan distance from button to boulder
            obstacles: set of positions that block boulder movement

        Returns:
            (x, y) boulder position, or None if puzzle too trivial
        """
        w, h = self.width, self.height
        if obstacles is None:
            obstacles = set()

        boulder = button_pos
        pull_count = 0
        visited = {boulder}

        directions = [(0, 1), (0, -1), (1, 0), (-1, 0)]

        for _ in range(max_pulls * 3):
            random.shuffle(directions)

            pulled = False
            for dx, dy in directions:
                # Reversing a push in direction (dx, dy):
                # Boulder goes from current pos to current - d
                # Player was at current - 2d (needed to push)
                new_boulder = (boulder[0] - dx, boulder[1] - dy)
                player_push_pos = (boulder[0] - 2*dx, boulder[1] - 2*dy)

                nbx, nby = new_boulder
                ppx, ppy = player_push_pos

                # Bounds check
                if not (0 <= nbx < w and 0 <= nby < h):
                    continue
                if not (0 <= ppx < w and 0 <= ppy < h):
                    continue
                # Walkability
                if not self.grid.at(new_boulder).walkable:
                    continue
                if not self.grid.at(player_push_pos).walkable:
                    continue
                # Obstacles block boulder landing
                if new_boulder in obstacles:
                    continue
                # Avoid loops
                if new_boulder in visited:
                    continue

                boulder = new_boulder
                visited.add(boulder)
                pull_count += 1
                pulled = True
                break

            if not pulled:
                break
            if pull_count >= max_pulls:
                break

        dist = abs(boulder[0] - button_pos[0]) + abs(boulder[1] - button_pos[1])
        if pull_count < min_pulls or dist < min_distance:
            return None

        return boulder

    def generate(self, level_plan, min_pulls=3, attempts=50):
        """Generate a level: rooms, doors, features, and a solvable boulder puzzle.

        The boulder is placed by reverse-pull from the button, which makes the
        puzzle solvable by construction, so "boulder" entries in the plan are
        ignored.

        Args:
            level_plan: list of tuples, the features of each planned room; or a
                        set of such plans, to pick one at random.
            min_pulls: minimum reverse-pull steps for the puzzle

        Returns:
            List of (feature_name, (x, y)) tuples for entity placement.

        Raises:
            RuntimeError: no acceptable level in `attempts` tries.
        """
        if type(level_plan) is set:
            level_plan = list(random.choice(list(level_plan)))
        level_plan = [(p,) if type(p) is str else p for p in level_plan]

        for _ in range(attempts):
            feature_coords = self.try_generate(level_plan, min_pulls)
            if feature_coords is not None:
                ct.paint_tiles(self.grid)
                return feature_coords
        raise RuntimeError(f"no level for plan {level_plan} in {attempts} attempts")

    def try_generate(self, level_plan, min_pulls):
        """One attempt at generate(). Returns the feature list, or None to roll again."""
        n_rooms = len(level_plan)
        layout = plan_layout(self.width, self.height, n_rooms)
        if layout is None:
            return None

        # Spread the planned rooms over all the rooms there are, first to last.
        last = len(layout.rects) - 1
        rooms = [i * last // max(1, n_rooms - 1) for i in range(n_rooms)]
        self.apply_layout(layout)

        feature_coords = []
        taken = set()
        for room, room_plan in zip(rooms, level_plan):
            for feature in room_plan:
                if feature == "boulder":
                    continue
                cell = self.place_feature(room, taken)
                if cell is None:
                    return None
                taken.add(cell)
                feature_coords.append((feature, cell))

        for feature, button_pos in feature_coords:
            if feature != "button":
                continue
            boulder_pos = self.generate_boulder_by_pull(
                button_pos,
                min_pulls=min_pulls,
                max_pulls=max(min_pulls * 4, 20),
                min_distance=min_pulls,
                obstacles=taken,
            )
            if boulder_pos is None:
                return None
            feature_coords.append(("boulder", boulder_pos))
            break

        return feature_coords
