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
  5.           otherwise follow a push-only Sokoban solution (breadth-first
               search over player x boulder positions), re-planned whenever
               the world is not where the plan expected
  6.           no solution: press Stuck (a new level), as a player would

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

    def solve(self):
        """Push-only solution: moves that put a boulder on every button.

        Returns (moves, pushes), ([], 0) when already solved, (None, reason) if not.
        """
        start = (self.player, frozenset(self.boulders))
        if self.buttons <= self.boulders:
            return [], 0
        parent = {start: None}
        queue = deque([start])
        while queue:
            state = queue.popleft()
            (px, py), boulders = state
            if self.buttons <= boulders:
                moves, pushes = [], 0
                while parent[state] is not None:
                    state, move, pushed = parent[state]
                    moves.append(move)
                    pushes += pushed
                return moves[::-1], pushes
            if len(parent) > MAX_STATES:
                return None, "too big"
            for dx, dy in MOVES:
                nxt = (px + dx, py + dy)
                if nxt not in self.floor or nxt in self.fixed:
                    continue
                pushed = nxt in boulders
                if pushed:
                    beyond = (nxt[0] + dx, nxt[1] + dy)
                    if beyond not in self.floor or beyond in self.fixed or beyond in boulders:
                        continue
                    new = (nxt, boulders - {nxt} | {beyond})
                else:
                    new = (nxt, boulders)
                if new not in parent:
                    parent[new] = (state, (dx, dy), pushed)
                    queue.append(new)
        return None, "unsolvable"


class Bot:
    def __init__(self, crypt, stats):
        self.crypt = crypt
        self.stats = stats
        self.plan = None          # remaining moves of the Sokoban solution
        self.plan_for = None      # (player, boulders) the next move expects
        self.first_plan = True

    def key(self, key):
        self.crypt.cos_keys(key, PRESSED)

    def new_level(self):
        self.plan = None
        self.first_plan = True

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

        here = (world.player, frozenset(world.boulders))
        if not self.plan or self.plan_for != here:
            moves, pushes = world.solve()
            if self.first_plan:
                self.first_plan = False
                bucket = self.stats[depth]
                if moves is None:
                    bucket[pushes] += 1          # "unsolvable" or "too big"
                else:
                    bucket["solved"] += 1
                    bucket["pushes"] += pushes
                    bucket["solution_moves"] += len(moves)
                    bucket["trivial"] += pushes <= 2
            if not moves:
                return False   # no push solution, or solved with the exit walled in
            self.plan = moves
        move = self.plan.pop(0)
        self.key(MOVE_KEYS[move])
        after = World(self.crypt)
        self.plan_for = (after.player, frozenset(after.boulders))
        if after.player == world.player and after.boulders == world.boulders:
            self.plan.insert(0, move)      # something was in the way (and got hit): try again
        return True


def run(seed, stats):
    random.seed(seed)
    crypt = game.Crypt()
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
        hp_in, lost_in = player.hp, lost[0]
        enemies = list(world.enemies.values())
        bot.new_level()
        regens = 0
        turns = 0
        while crypt.depth == depth:
            if player.hp <= 0:
                bucket["died"] += 1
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


def report(stats, reached, elapsed):
    print(f"\nCrypt of Sokoban sim: {RUNS} runs, policy {sorted(POLICY)}, "
          f"seeds {SEED}..{SEED + RUNS - 1}, {elapsed:.0f}s")
    cols = ("depth", "enter", "clear", "died", "t/out", "stuck", "rooms", "enemy", "kills",
            "chest", "hp in", "hp lost", "dmg", "def", "turns", "solved", "pushes", "trivial",
            "lost")
    print(" ".join(f"{c:>7}" for c in cols))
    for depth in sorted(stats):
        b = stats[depth]
        n = b["entered"]
        solved = b["solved"]
        row = (depth, n, b["cleared"], b["died"], b["timeout"], b["stuck"],
               b["rooms"] / n, b["enemies"] / n, b["kills"] / max(1, b["cleared"]),
               b["chests"] / n, b["hp_in"] / n, b["hp_lost"] / max(1, b["cleared"]),
               b["damage"] / n, b["defense"] / n, b["turns"] / n,
               f"{100 * solved / max(1, solved + b['unsolvable'] + b['too big']):.0f}%",
               b["pushes"] / max(1, solved), f"{100 * b['trivial'] / max(1, solved):.0f}%",
               b["items_lost"] / max(1, b["cleared"]))
        print(" ".join(f"{v:>7.1f}" if isinstance(v, float) else f"{v:>7}" for v in row))
    print("\nenter/clear/died/t-out: runs; stuck: Stuck presses; rooms..chest, hp, dmg, def,"
          "\nturns: per-run averages; solved: first-generated levels with a push-only solution;"
          "\npushes: boulder pushes in it; trivial: solutions of 2 pushes or fewer;"
          "\nlost: items discarded per cleared level because the hands or bag were full.")
    finished = sum(d > MAX_DEPTH for d in reached)
    print(f"\nruns that cleared depth {MAX_DEPTH}: {finished}/{RUNS};"
          f" median depth reached: {sorted(reached)[len(reached) // 2]}")


def main():
    stats = defaultdict(lambda: defaultdict(int))
    start = time.time()
    reached = [run(SEED + i, stats) for i in range(RUNS)]
    report(stats, reached, time.time() - start)


if __name__ == "__main__":
    main()
    sys.exit(0)
