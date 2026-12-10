"""Crypt of Sokoban scenario simulator: a bot plays the real game, headless.

    COS_SIM_RUNS=60 COS_SIM_DEPTH=12 COS_SIM_POLICY=fighter,looter \
        build/mcrogueface --headless --exec tools/cos_sim.py

The bot drives the game's own key handler, so every number comes from the real
rules: the level generator, enemy AI, damage, treasure tables. It is not a good
player, it is a consistent one, which is what an A/B comparison needs.

Each turn the bot does the first thing that applies:
  1. fighter:  attack a live enemy standing next to it
  2.           zap if a wand is ready and an enemy is in range; drink potions
  3. looter:   walk to the nearest unopened chest and open it
  4.           if the exit is unlocked, walk to it
  5.           otherwise follow the level's own solution (the generator builds
               the puzzle backwards, so it has one), searching again whenever
               something else has moved a boulder
  6.           no solution: press Stuck (a new level), as a player would.
               The bot never uses its two pulls.

Environment:
  COS_SIM_RUNS    runs per policy set (default 40)
  COS_SIM_DEPTH   stop after clearing this depth (default 12)
  COS_SIM_POLICY  comma list of: fighter, looter (default "fighter,looter")
  COS_SIM_SEED    first seed (default 0)
  COS_SIM_TURNS   turn limit per level (default 400)
"""
import os
import random
import sys
import time
from collections import defaultdict, deque

import mcrfpy

RUNS = int(os.environ.get("COS_SIM_RUNS", 40))
MAX_DEPTH = int(os.environ.get("COS_SIM_DEPTH", 12))
POLICY = set(filter(None, os.environ.get("COS_SIM_POLICY", "fighter,looter").split(",")))
SEED = int(os.environ.get("COS_SIM_SEED", 0))
TURN_LIMIT = int(os.environ.get("COS_SIM_TURNS", 400))
MAX_STATES = 300_000
MOVES = ((1, 0), (-1, 0), (0, 1), (0, -1))
MOVE_KEYS = {(1, 0): mcrfpy.Key.D, (-1, 0): mcrfpy.Key.A,
             (0, 1): mcrfpy.Key.S, (0, -1): mcrfpy.Key.W}
PRESSED = mcrfpy.InputState.PRESSED

import game           # noqa: E402  (the game's own main script: builds the menu)
import cos_entities as ce  # noqa: E402
import cos_level as cl     # noqa: E402
import cos_puzzle           # noqa: E402

game.mainmenu.demo_timer.stop()
for module in (game, ce, cl):          # the game narrates every bump
    module.print = lambda *args, **kwargs: None


def pos(entity):
    return (int(entity.draw_pos.x), int(entity.draw_pos.y))


class World:
    """A snapshot of what the bot can see of a Crypt."""

    def __init__(self, crypt):
        self.crypt = crypt
        grid = crypt.grid
        self.w, self.h = int(grid.grid_size.x), int(grid.grid_size.y)
        self.floor = {(x, y) for x in range(self.w) for y in range(self.h)
                      if grid.at((x, y)).walkable}
        self.player = pos(crypt.player)
        self.boulders, self.buttons, self.chests = set(), set(), set()
        self.open_chests, self.enemies, self.exits = set(), {}, {}
        for e in crypt.entities:
            kind = type(e)
            if kind is ce.BoulderEntity:
                self.boulders.add(pos(e))
            elif kind is ce.ButtonEntity:
                self.buttons.add(pos(e))
            elif kind is ce.TreasureEntity:
                (self.open_chests if e.popped else self.chests).add(pos(e))
            elif kind is ce.ExitEntity:
                self.exits[pos(e)] = e.unlocked
            elif kind is ce.EnemyEntity and e.hp > 0:
                self.enemies[pos(e)] = e
        # Things neither the player nor a boulder can ever enter.
        self.fixed = self.chests | self.open_chests | set(self.exits)

    def walk(self, goals, avoid_enemies=True):
        """Shortest list of moves from the player to a cell next to any goal."""
        blocked = self.fixed | self.boulders
        if avoid_enemies:
            blocked = blocked | set(self.enemies)
        targets = {(gx - dx, gy - dy): (dx, dy) for gx, gy in goals for dx, dy in MOVES}
        parent = {self.player: None}
        queue = deque([self.player])
        while queue:
            cell = queue.popleft()
            if cell in targets:
                path = [targets[cell]]          # the bump itself
                while parent[cell] is not None:
                    cell, move = parent[cell]
                    path.append(move)
                return path[::-1]
            for dx, dy in MOVES:
                nxt = (cell[0] + dx, cell[1] + dy)
                if nxt in self.floor and nxt not in blocked and nxt not in parent:
                    parent[nxt] = (cell, (dx, dy))
                    queue.append(nxt)
        return None

    def path_to(self, cell):
        """Moves that walk the player onto `cell` (around boulders, through enemies)."""
        blocked = self.fixed | self.boulders
        parent = {self.player: None}
        queue = deque([self.player])
        while queue:
            here = queue.popleft()
            if here == cell:
                path = []
                while parent[here] is not None:
                    here, move = parent[here]
                    path.append(move)
                return path[::-1]
            for dx, dy in MOVES:
                nxt = (here[0] + dx, here[1] + dy)
                if nxt in self.floor and nxt not in blocked and nxt not in parent:
                    parent[nxt] = (here, (dx, dy))
                    queue.append(nxt)
        return None

    def solve(self):
        """Pushes (x, y, dx, dy) that cover every button; None if there are none
        or the search is too big to tell."""
        board = cos_puzzle.Board(self.w, self.h, self.floor, self.fixed)
        try:
            return cos_puzzle.solve(board, self.boulders, self.buttons, self.player,
                                    next(iter(self.exits)), max_states=MAX_STATES)
        except cos_puzzle.SearchTooBig:
            return None


class Bot:
    def __init__(self, crypt, stats):
        self.crypt = crypt
        self.stats = stats
        self.pushes = None        # remaining pushes of the Sokoban solution
        self.expect = None        # the boulders that solution starts from

    def key(self, key):
        self.crypt.cos_keys(key, PRESSED)

    def new_level(self):
        self.pushes = list(self.crypt.level.solution)
        self.expect = None

    def turn(self, depth):
        """Take one action. Returns False when the bot gives up on this level."""
        world = World(self.crypt)
        player = self.crypt.player
        px, py = world.player

        if "fighter" in POLICY:
            for dx, dy in MOVES:
                if (px + dx, py + dy) in world.enemies:
                    self.key(MOVE_KEYS[(dx, dy)])
                    return True

        for item in player.equipped:
            if item.zap_damage and not item.zap_cooldown_remaining and any(
                    abs(ex - px) + abs(ey - py) <= player.base_zap_range
                    for ex, ey in world.enemies):
                self.stats[depth]["zaps"] += 1
                self.key(mcrfpy.Key.Z)
                return True

        for slot, item in enumerate(player.inventory[:3]):
            if item is None:
                continue
            if item.boost or (item.hp_healing and
                              player.hp <= max(player.max_hp - item.hp_healing, 3)):
                self.stats[depth]["potions"] += 1
                self.key((mcrfpy.Key.NUM_1, mcrfpy.Key.NUM_2, mcrfpy.Key.NUM_3)[slot])
                return True

        if "looter" in POLICY and world.chests:
            path = world.walk(world.chests) or world.walk(world.chests, avoid_enemies=False)
            if path:
                self.key(MOVE_KEYS[path[0]])
                return True

        unlocked = [cell for cell, is_open in world.exits.items() if is_open]
        if unlocked and world.buttons <= world.boulders:
            path = world.walk(unlocked) or world.walk(unlocked, avoid_enemies=False)
            if path:
                self.key(MOVE_KEYS[path[0]])
                return True

        # The level came with its solution. It holds until something else moves
        # a boulder (a cyclops); then search again from where things are.
        if self.expect is not None and self.expect != world.boulders:
            self.stats[depth]["disrupted"] += 1
            self.pushes = world.solve()
            if self.pushes is None:
                self.stats[depth]["unsolvable"] += 1
        if not self.pushes:
            return False
        bx, by, dx, dy = self.pushes[0]
        path = world.path_to((bx - dx, by - dy))
        if path is None:
            # Walked somewhere the solution did not expect (looting): re-plan.
            self.pushes = world.solve()
            self.expect = set(world.boulders)
            return bool(self.pushes) or self.turn_wait()
        move = path[0] if path else (dx, dy)
        self.key(MOVE_KEYS[move])
        after = World(self.crypt)
        if not path and after.boulders != world.boulders:
            self.pushes.pop(0)
        self.expect = set(after.boulders) if not path else set(world.boulders)
        return True

    def turn_wait(self):
        return False


def run(seed, stats):
    crypt_box = []
    depth = play(seed, stats, crypt_box)
    SCORES.append(crypt_box[0].total_score())
    return depth


def play(seed, stats, crypt_box):
    random.seed(seed)
    crypt = game.Crypt()
    crypt_box.append(crypt)
    player = crypt.player
    lost = [0]
    receive = player.receive

    def counting_receive(equip):
        held = len(player.equipped) + len([i for i in player.inventory if i is not None])
        receive(equip)
        lost[0] += held == len(player.equipped) + len([i for i in player.inventory if i is not None])
    player.receive = counting_receive

    bot = Bot(crypt, stats)
    while crypt.depth <= MAX_DEPTH:
        depth = crypt.depth
        bucket = stats[depth]
        world = World(crypt)
        bucket["entered"] += 1
        bucket["hp_in"] += player.hp
        bucket["damage"] += player.calc_damage()
        bucket["defense"] += player.calc_defense()
        bucket["enemies"] += len(world.enemies)
        bucket["chests"] += len(world.chests)
        bucket["rooms"] += len(crypt.level.layout.rects)
        bucket["pushes"] += crypt.level.pushes
        hp_in, lost_in = player.hp, lost[0]
        enemies = list(world.enemies.values())
        bot.new_level()
        regens = 0
        turns = 0
        while crypt.depth == depth:
            if crypt.dead or player.hp <= 0:
                bucket["died"] += 1
                bucket["by " + str(crypt.hurt_by)] += 1
                bucket["turns"] += turns
                return depth
            if turns >= TURN_LIMIT:
                bucket["timeout"] += 1
                bucket["turns"] += turns
                return depth
            if not bot.turn(depth):
                regens += 1
                bucket["stuck"] += 1
                if regens > 5:
                    bucket["gave_up"] += 1
                    return depth
                crypt.stuck(None, (0, 0, None, PRESSED))
                bot.new_level()
            turns += 1
        bucket["cleared"] += 1
        bucket["turns"] += turns
        bucket["hp_lost"] += hp_in - player.hp if player.hp < hp_in else 0
        bucket["kills"] += sum(e.hp <= 0 for e in enemies)
        bucket["items_lost"] += lost[0] - lost_in
    return MAX_DEPTH + 1


SCORES = []


def report(stats, reached, elapsed):
    print(f"\nCrypt of Sokoban sim: {RUNS} runs, policy {sorted(POLICY)}, "
          f"seeds {SEED}..{SEED + RUNS - 1}, {elapsed:.0f}s")
    cols = ("depth", "enter", "clear", "died", "t/out", "stuck", "pushes", "disrupt", "enemy",
            "kills", "chest", "hp in", "hp lost", "dmg", "def", "turns", "lost")
    print(" ".join(f"{c:>7}" for c in cols))
    causes = defaultdict(int)
    for depth in sorted(stats):
        b = stats[depth]
        n = b["entered"]
        done = max(1, b["cleared"])
        row = (depth, n, b["cleared"], b["died"], b["timeout"], b["stuck"],
               b["pushes"] / n, b["disrupted"] / n, b["enemies"] / n, b["kills"] / done,
               b["chests"] / n, b["hp_in"] / n, b["hp_lost"] / done,
               b["damage"] / n, b["defense"] / n, b["turns"] / n, b["items_lost"] / done)
        print(" ".join(f"{v:>7.1f}" if isinstance(v, float) else f"{v:>7}" for v in row))
        for key, value in b.items():
            if key.startswith("by "):
                causes[key[3:]] += value
    print("\nenter/clear/died/t-out: runs; stuck: Stuck presses; pushes: boulder pushes in the"
          "\nlevel's solution; disrupt: times something else moved a boulder; the rest are"
          "\nper-run averages; lost: items discarded per cleared level (hands or bag full).")
    finished = sum(d > MAX_DEPTH for d in reached)
    survive = lambda depth: sum(d > depth for d in reached)
    print(f"\ncleared depth 5: {survive(5)}/{RUNS}   depth 10: {survive(10)}/{RUNS}"
          f"   depth {MAX_DEPTH}: {finished}/{RUNS}"
          f"   median depth reached: {sorted(reached)[len(reached) // 2]}")
    print("deaths by cause:", dict(causes) or "none")
    print(f"score: median {sorted(SCORES)[len(SCORES) // 2]}, best {max(SCORES)}")


def main():
    stats = defaultdict(lambda: defaultdict(int))
    start = time.time()
    reached = [run(SEED + i, stats) for i in range(RUNS)]
    report(stats, reached, time.time() - start)


if __name__ == "__main__":
    main()
    sys.exit(0)
