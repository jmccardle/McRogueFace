"""S1-S6: the old Gauntlet's six trials, copied workload for workload (spec D14).

Each class keeps its trial's object types, per-object behaviour, load unit and tick work
(tests/benchmarks/gauntlet/trials/*.py at master, byte-identical to tag 0.6.0's). What
differs, on purpose:
- the tick runs from the frame hook every 6 frames (100 ms at the 60 FPS budget), not from a
  100 ms Timer. With a Timer the tick's share of frames fell as the build got faster, so a
  ~2 ms build's P95 never saw a tick frame and its N* measured the 3-strikes rule instead;
  per-frame cadence makes the tick one frame in six on every build (review of 2a0a77d2);
- no HUD (the old one drew a constant 60-bar sparkline and captions at 10 Hz);
- seeds come from the scene id and suite version (spec D5), not the trials' constants, and
  each object from obj_rng(seed, index), the tick from run_rng(seed);
- arenas sit in a 1280x720 window (the old one was 1024x768): GRID TITAN moves up 55 px to
  stay on screen; every other arena keeps its position.
The load (`set_count`) is the trial's own load: elements, entities, grid side, queries per
tick, FOV entities, animations.
"""
import math
import random

import mcrfpy

from . import Scene, obj_rng, run_rng

BG = (13, 15, 20)


def _bg(ctx):
    bg = mcrfpy.Frame(pos=(0, 0), size=(ctx.width, ctx.height))
    bg.fill_color = mcrfpy.Color(*BG)
    ctx.root.append(bg)
    return bg


class Trial(Scene):
    family = "S"
    uses_tick = True

    def setup(self):
        self.rng = random.Random(self.seed)      # setup-time layout (walls) only
        self.tick_rng = run_rng(self.seed)       # the tick's choices
        _bg(self.ctx)


# ---------------------------------------------------------------- S1 UI AVALANCHE
class UIAvalanche(Trial):
    id = "S1"
    title = "ui_avalanche"
    unit = "elements"
    gauntlet_key = "ui_avalanche"
    gauntlet_base = 60
    gauntlet_growth = 1.6

    ARENA_X, ARENA_Y = 20, 108
    COL_W, ROW_H = 132, 132
    COLS = 7
    DEPTH = 5
    PER_TREE = 15

    def setup(self):
        super().setup()
        self.trees = []
        self.total = 0

    def _build_tree(self, index):
        rng = obj_rng(self.seed, index)
        col = index % self.COLS
        row = index // self.COLS
        x = self.ARENA_X + col * self.COL_W
        y = self.ARENA_Y + row * self.ROW_H
        root = mcrfpy.Frame(pos=(x, y), size=(120, 120))
        root.fill_color = mcrfpy.Color(rng.randint(30, 90), rng.randint(20, 70), rng.randint(60, 120))
        root.outline = 1
        root.outline_color = mcrfpy.Color(154, 110, 245)
        self.ctx.root.append(root)
        count = 1
        parent = root
        size = 120
        for d in range(self.DEPTH):
            cap = mcrfpy.Caption(text="L%d" % d, pos=(4, 2))
            cap.fill_color = mcrfpy.Color(220, 220, 240)
            parent.children.append(cap)
            count += 1
            spr = mcrfpy.Sprite(pos=(4, 18), texture=mcrfpy.default_texture,
                                sprite_index=rng.randint(0, 120))
            parent.children.append(spr)
            count += 1
            if d < self.DEPTH - 1:
                size -= 18
                child = mcrfpy.Frame(pos=(10, 30), size=(size, size))
                child.fill_color = mcrfpy.Color(rng.randint(30, 90), rng.randint(20, 70), rng.randint(60, 120))
                parent.children.append(child)
                count += 1
                parent = child
        self.trees.append(root)
        self.total += count

    def set_count(self, n):
        target = max(self.PER_TREE, int(n))
        while self.total < target:
            self._build_tree(len(self.trees))
        while self.trees and (self.total - self.PER_TREE) >= target:
            root = self.trees.pop()
            self.ctx.root.remove(root)
            self.total -= self.PER_TREE

    def count(self):
        return self.total

    def tick(self):
        order = list(range(len(self.trees)))
        self.tick_rng.shuffle(order)
        for z, root in zip(order, self.trees):
            root.z_index = z

    def teardown(self):
        self.trees = []
        super().teardown()


# ---------------------------------------------------------------- S2 ENTITY SWARM
class EntitySwarm(Trial):
    id = "S2"
    title = "entity_swarm"
    unit = "entities"
    gauntlet_key = "entity_swarm"
    gauntlet_base = 60
    gauntlet_growth = 1.6

    GRID_W, GRID_H = 40, 25
    CELL = 24
    ARENA_X, ARENA_Y = 40, 110

    def setup(self):
        super().setup()
        self.SEEK = int(mcrfpy.Behavior.SEEK)
        self.ticks = 0
        self.target = (self.GRID_W // 2, self.GRID_H // 2)
        self.spawn_target = self.target
        W, H = self.GRID_W, self.GRID_H
        grid = mcrfpy.Grid(grid_size=(W, H), pos=(self.ARENA_X, self.ARENA_Y),
                           size=(W * self.CELL, H * self.CELL))
        grid.zoom = self.CELL / 16.0
        grid.fill_color = mcrfpy.Color(18, 22, 30)
        for y in range(H):
            for x in range(W):
                c = grid.at(x, y)
                edge = (x == 0 or y == 0 or x == W - 1 or y == H - 1)
                c.walkable = not edge
                c.transparent = not edge
        self.ctx.root.append(grid)
        self.grid = grid
        self.entities = []
        self.dmap = grid.get_dijkstra_map(self.target)
        grid.center_camera((W / 2.0, H / 2.0))

    def _spawn(self):
        rng = obj_rng(self.seed, len(self.entities))
        while True:
            x = rng.randint(1, self.GRID_W - 2)
            y = rng.randint(1, self.GRID_H - 2)
            if (x, y) != self.spawn_target:
                break
        e = mcrfpy.Entity((x, y), grid=self.grid)
        e.sprite_index = rng.choice((84, 85, 86, 100, 101))
        e.move_speed = 0.3
        e.set_behavior(self.SEEK, pathfinder=self.dmap)
        self.entities.append(e)

    def set_count(self, n):
        n = max(1, int(n))
        while len(self.entities) < n:
            self._spawn()
        while len(self.entities) > n:
            self.entities.pop().die()

    def count(self):
        return len(self.entities)

    def tick(self):
        self.ticks += 1
        if self.ticks % 4 == 0:
            self.target = (self.tick_rng.randint(1, self.GRID_W - 2), self.tick_rng.randint(1, self.GRID_H - 2))
            self.dmap = self.grid.get_dijkstra_map(self.target)
            for e in self.entities:
                e.set_behavior(self.SEEK, pathfinder=self.dmap)
        self.grid.step()

    def teardown(self):
        self.entities = []
        self.grid = None
        self.dmap = None
        super().teardown()


# ---------------------------------------------------------------- S3 GRID TITAN
class GridTitan(Trial):
    id = "S3"
    title = "grid_titan"
    unit = "grid side"
    gauntlet_key = "grid_titan"
    gauntlet_base = 20
    gauntlet_growth = 1.4

    VIEW_PX = 620
    ARENA_X, ARENA_Y = 200, 60   # old: (200, 115) in a 768-high window
    REGION = 32
    # the old trial's footprint model (grid data + two layers' chunk textures, #469/#471)
    CELL_BYTES_EST = 28
    TEXTURE_BYTES_PER_CELL = 16 * 16 * 4 * 2

    def setup(self):
        super().setup()
        self.grid = None
        self.color = None
        self.angle = 0.0
        self.roll = 0
        self.side = 0

    def predict_bytes(self, n):
        side = max(4, int(n))
        return side * side * (self.CELL_BYTES_EST + self.TEXTURE_BYTES_PER_CELL)

    def set_count(self, n):
        side = max(4, int(n))
        if self.grid is not None:
            self.ctx.root.remove(self.grid)
            self.grid = None
            self.color = None
        self.side = side
        tex = mcrfpy.default_texture
        grid = mcrfpy.Grid(grid_size=(side, side), pos=(self.ARENA_X, self.ARENA_Y),
                           size=(self.VIEW_PX, self.VIEW_PX), texture=tex)
        grid.zoom = self.VIEW_PX / float(side * 16)
        grid.fill_color = mcrfpy.Color(10, 12, 18)
        base = mcrfpy.TileLayer(z_index=-2, name="base", texture=tex)
        grid.add_layer(base)
        base.fill(0)
        color = mcrfpy.ColorLayer(z_index=-1, name="overlay")
        grid.add_layer(color)
        color.fill(mcrfpy.Color(20, 26, 38, 120))
        self.ctx.root.append(grid)
        self.grid = grid
        self.color = color
        grid.center_camera((side / 2.0, side / 2.0))

    def count(self):
        return self.side

    def tick(self):
        if self.grid is None:
            return
        s = self.side
        self.angle += 0.18
        r = s * 0.15
        cx, cy = s / 2.0, s / 2.0
        self.grid.center_camera((cx + r * math.cos(self.angle), cy + r * math.sin(self.angle)))
        w = min(self.REGION, s)
        span = max(1, s - w)
        self.roll = (self.roll + 3) % span
        ox = self.roll
        oy = (self.roll * 2) % span
        phase = (self.angle * 40) % 255
        col = mcrfpy.Color(int(phase), int(255 - phase), 160, 180)
        self.color.fill_rect((ox, oy), (w, w), col)

    def teardown(self):
        self.grid = None
        self.color = None
        super().teardown()


# ---------------------------------------------------------------- S4 PATHFINDER RUSH
class PathfinderRush(Trial):
    id = "S4"
    title = "pathfinder_rush"
    unit = "queries/tick"
    gauntlet_key = "pathfinder_rush"
    gauntlet_base = 1
    gauntlet_growth = 1.6

    GRID_W, GRID_H = 60, 40
    CELL = 15
    ARENA_X, ARENA_Y = 60, 120

    def setup(self):
        super().setup()
        self.queries = 0
        W, H = self.GRID_W, self.GRID_H
        grid = mcrfpy.Grid(grid_size=(W, H), pos=(self.ARENA_X, self.ARENA_Y),
                           size=(W * self.CELL, H * self.CELL))
        grid.zoom = self.CELL / 16.0
        grid.fill_color = mcrfpy.Color(10, 14, 20)
        floor = mcrfpy.ColorLayer(z_index=-1, name="floor")
        grid.add_layer(floor)
        floor.fill(mcrfpy.Color(40, 54, 44))
        wall_c = mcrfpy.Color(14, 20, 16)
        self.walkables = []
        for y in range(H):
            for x in range(W):
                c = grid.at(x, y)
                wall = (x == 0 or y == 0 or x == W - 1 or y == H - 1)
                if not wall and x % 4 == 2 and y % 3 == 1:
                    wall = True
                c.walkable = not wall
                c.transparent = not wall
                if wall:
                    floor.set((x, y), wall_c)
                else:
                    self.walkables.append((x, y))
        self.ctx.root.append(grid)
        self.grid = grid

    def set_count(self, n):
        self.queries = max(1, int(n))

    def count(self):
        return self.queries

    def tick(self):
        w = self.walkables
        rng = self.tick_rng
        for _ in range(self.queries):
            a = w[rng.randrange(len(w))]
            b = w[rng.randrange(len(w))]
            self.grid.find_path(a, b)

    def teardown(self):
        self.grid = None
        self.walkables = []
        super().teardown()


# ---------------------------------------------------------------- S5 SIGHTLINE SIEGE
class SightlineSiege(Trial):
    id = "S5"
    title = "sightline_siege"
    unit = "FOV entities"
    gauntlet_key = "sightline_siege"
    gauntlet_base = 20
    gauntlet_growth = 1.6

    GRID_W, GRID_H = 50, 32
    CELL = 18
    ARENA_X, ARENA_Y = 60, 118
    SIGHT = 10
    STEPS = ((1, 0), (-1, 0), (0, 1), (0, -1))

    def setup(self):
        super().setup()
        W, H = self.GRID_W, self.GRID_H
        grid = mcrfpy.Grid(grid_size=(W, H), pos=(self.ARENA_X, self.ARENA_Y),
                           size=(W * self.CELL, H * self.CELL), texture=mcrfpy.default_texture)
        grid.zoom = self.CELL / 16.0
        grid.fill_color = mcrfpy.Color(8, 10, 16)
        grid.fov_radius = self.SIGHT
        floor = mcrfpy.ColorLayer(z_index=-1, name="floor")
        grid.add_layer(floor)
        floor.fill(mcrfpy.Color(38, 30, 34))
        wall_c = mcrfpy.Color(16, 12, 14)
        self.walkables = []
        for y in range(H):
            for x in range(W):
                c = grid.at(x, y)
                wall = (x == 0 or y == 0 or x == W - 1 or y == H - 1)
                if not wall and self.rng.random() < 0.16:
                    wall = True
                c.walkable = not wall
                c.transparent = not wall
                if wall:
                    floor.set((x, y), wall_c)
                else:
                    self.walkables.append((x, y))
        self.ctx.root.append(grid)
        self.grid = grid
        self.entities = []

    def _spawn(self):
        rng = obj_rng(self.seed, len(self.entities))
        x, y = self.walkables[rng.randrange(len(self.walkables))]
        e = mcrfpy.Entity((x, y), grid=self.grid)
        e.sprite_index = 90
        e.sight_radius = self.SIGHT
        e.move_speed = 0.0
        e.update_visibility()
        self.entities.append(e)

    def set_count(self, n):
        n = max(1, int(n))
        while len(self.entities) < n:
            self._spawn()
        while len(self.entities) > n:
            self.entities.pop().die()

    def count(self):
        return len(self.entities)

    def tick(self):
        g = self.grid
        W, H = self.GRID_W, self.GRID_H
        for e in self.entities:
            x, y = e.grid_x, e.grid_y
            dirs = list(self.STEPS)
            self.tick_rng.shuffle(dirs)
            for dx, dy in dirs:
                nx, ny = x + dx, y + dy
                if 0 <= nx < W and 0 <= ny < H and g.at(nx, ny).walkable:
                    e.grid_x = nx
                    e.grid_y = ny
                    break
            e.update_visibility()

    def teardown(self):
        self.entities = []
        self.grid = None
        self.walkables = []
        super().teardown()


# ---------------------------------------------------------------- S6 ANIMATION STORM
class AnimationStorm(Trial):
    id = "S6"
    title = "animation_storm"
    unit = "animations"
    uses_tick = False
    gauntlet_key = "animation_storm"
    gauntlet_base = 60
    gauntlet_growth = 1.6

    ARENA_X, ARENA_Y = 20, 110
    ARENA_W, ARENA_H = 984, 600   # old: 620 high in a 768 window
    BOX = 16

    def setup(self):
        super().setup()
        self.frames = []
        self.live = set()
        E = mcrfpy.Easing
        self.easings = [E.LINEAR, E.EASE_IN_OUT_SINE, E.EASE_OUT_CUBIC, E.EASE_IN_OUT_BACK,
                        E.EASE_OUT_BOUNCE]

    def _new_frame(self):
        rng = obj_rng(self.seed, len(self.frames))
        x = rng.uniform(self.ARENA_X, self.ARENA_X + self.ARENA_W - self.BOX)
        y = rng.uniform(self.ARENA_Y, self.ARENA_Y + self.ARENA_H - self.BOX)
        fr = mcrfpy.Frame(pos=(x, y), size=(self.BOX, self.BOX))
        fr.fill_color = mcrfpy.Color(rng.randint(80, 255), rng.randint(40, 200), rng.randint(120, 255))
        self.ctx.root.append(fr)
        self.frames.append(fr)
        self.live.add(fr)
        self._launch_pos(fr)
        self._launch_color(fr)

    def _launch_pos(self, fr):
        if fr not in self.live:
            return
        rng = self.tick_rng
        tx = rng.uniform(self.ARENA_X, self.ARENA_X + self.ARENA_W - self.BOX)
        dur = rng.uniform(0.4, 1.2)
        fr.animate("x", tx, dur, rng.choice(self.easings), callback=self._on_pos_done)

    def _launch_color(self, fr):
        if fr not in self.live:
            return
        tgt = float(self.tick_rng.choice((40, 255)))
        dur = self.tick_rng.uniform(0.3, 0.9)
        fr.animate("fill_color.r", tgt, dur, mcrfpy.Easing.EASE_IN_OUT_SINE, callback=self._on_color_done)

    def _on_pos_done(self, target, prop, val):
        self._launch_pos(target)

    def _on_color_done(self, target, prop, val):
        self._launch_color(target)

    def set_count(self, n):
        target_frames = max(1, int(n) // 2)
        while len(self.frames) < target_frames:
            self._new_frame()
        while len(self.frames) > target_frames:
            fr = self.frames.pop()
            self.live.discard(fr)
            self.ctx.root.remove(fr)

    def count(self):
        return len(self.frames) * 2

    def teardown(self):
        self.live = set()
        self.frames = []
        super().teardown()


SCENES = [UIAvalanche, EntitySwarm, GridTitan, PathfinderRush, SightlineSiege, AnimationStorm]
