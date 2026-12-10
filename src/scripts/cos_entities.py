import mcrfpy
import random
from cos_itemdata import itemdata
t = mcrfpy.Texture("assets/kenney_TD_MR_IP.png", 16, 16)

# -- Rules ----------------------------------------------------------------
BOULDER_DAMAGE = 4        # a boulder shoved or kicked into the player
SPRITE_DEAD_OFFSET = 246  # corpse sprite = living sprite + this

# name: stats. cooldown = turns rested between moves (attacks are never delayed).
# crushable: a boulder pushed onto it kills it outright.
ENEMIES = {
    "rat":      dict(hp=2,  damage=1, defense=0, sprite=123, cooldown=1, crushable=True,  can_push=False),
    "grey rat": dict(hp=4,  damage=2, defense=0, sprite=124, cooldown=1, crushable=True,  can_push=False),
    "spider":   dict(hp=3,  damage=2, defense=1, sprite=122, cooldown=0, crushable=True,  can_push=False),
    "cyclops":  dict(hp=10, damage=3, defense=2, sprite=109, cooldown=1, crushable=False, can_push=True),
}


def hit(attack, defense):
    """Damage dealt by one blow. Armour never makes anyone untouchable:
    when attack beats defense the difference gets through; otherwise the blow is
    blocked with probability defense / (defense + attack), and does 1 if not.
    """
    if attack <= 0:
        return 0
    if attack > defense:
        return attack - defense
    return 0 if random.random() < defense / (defense + attack) else 1


def cell(entity):
    return (int(entity.draw_pos.x), int(entity.draw_pos.y))

#def iterable_entities(grid):
#    """Workaround for UIEntityCollection bug; see issue #72"""
#    entities = []
#    for i in range(len(grid.entities)):
#        entities.append(grid.entities[i])
#    return entities

class COSEntity():  #mcrfpy.Entity): # Fake mcrfpy.Entity integration; engine bugs workarounds
    def __init__(self, g:mcrfpy.Grid, x=0, y=0, sprite_num=86, *, game):
        #self.e = mcrfpy.Entity((x, y), t, sprite_num)
        #super().__init__((x, y), t, sprite_num)
        self._entity = mcrfpy.Entity(grid_pos=(x, y), texture=t, sprite_index=sprite_num)
        #grid.entities.append(self.e)
        self.grid = g
        #g.entities.append(self._entity)
        self.game = game
        self.game.add_entity(self)

    ## Wrapping mcfrpy.Entity properties to emulate derived class... see issue #76
    @property
    def draw_pos(self):
        return self._entity.draw_pos

    @draw_pos.setter
    def draw_pos(self, value):
        self._entity.draw_pos = value

    @property
    def sprite_index(self):
        return self._entity.sprite_index

    @sprite_index.setter
    def sprite_index(self, value):
        self._entity.sprite_index = value

    def __repr__(self):
        return f"<{self.__class__.__name__} ({self.draw_pos})>"

    def die(self):
        # ugly workaround! grid.entities isn't really iterable (segfaults)
        for i in range(len(self.grid.entities)):
            e = self.grid.entities[i]
            if e == self._entity:
            #if e == self:
                self.grid.entities.pop(i)
                break
        else:
            print(f"!!! {self!r} wasn't removed from grid on call to die()")

    def bump(self, other, dx, dy, test=False):
        raise NotImplementedError

    def do_move(self, tx, ty):
        """Base class method to move this entity
        Assumes try_move succeeded, for everyone!
        from: self._entity.draw_pos
        to: (tx, ty)
        calls ev_exit for every entity at (draw_pos)
        calls ev_enter for every entity at (tx, ty)
        """
        old_pos = self.draw_pos
        self.draw_pos = (tx, ty)
        for e in self.game.entities:
            if e is self: continue
            if e.draw_pos.x == old_pos.x and e.draw_pos.y == old_pos.y: e.ev_exit(self)
        for e in self.game.entities:
            if e is self: continue
            if e.draw_pos.x == tx and e.draw_pos.y == ty: e.ev_enter(self)
        self.game.refresh_exits()

    def act(self):
        pass

    def ev_enter(self, other):
        pass

    def ev_exit(self, other):
        pass

    def try_move(self, dx, dy, test=False):
        x_max, y_max = int(self.grid.grid_size.x), int(self.grid.grid_size.y)
        tx, ty = int(self.draw_pos.x + dx), int(self.draw_pos.y + dy)
        #for e in iterable_entities(self.grid):

        # sorting entities to test against the boulder instead of the button when they overlap.
        for e in sorted(self.game.entities, key = lambda i: i.draw_order, reverse = True):
            if e.draw_pos.x == tx and e.draw_pos.y == ty:
                #print(f"bumping {e}")
                return e.bump(self, dx, dy)

        if tx < 0 or tx >= x_max:
            return False
        if ty < 0 or ty >= y_max:
            return False
        if self.grid.at((tx, ty)).walkable == True:
            if not test:
                #self.draw_pos = (tx, ty)
                self.do_move(tx, ty)
            return True
        else:
            #print("Bonk")
            return False

    def _relative_move(self, dx, dy):
        tx, ty = int(self.draw_pos.x + dx), int(self.draw_pos.y + dy)
        #self.draw_pos = (tx, ty)
        self.do_move(tx, ty)

class Equippable:
    def __init__(self, hands = 0, hp_healing = 0, damage = 0, defense = 0, zap_damage = 1, zap_cooldown = 10, sprite = 129, boost=None, text="", text_color=(255, 255, 255), value=0):
        self.hands = hands
        self.hp_healing = hp_healing
        self.damage = damage
        self.defense = defense
        self.zap_damage = zap_damage
        self.zap_cooldown = zap_cooldown
        self.zap_cooldown_remaining = 0
        self.sprite = sprite
        self.quality = 0
        self.text = text
        self.text_color = text_color
        self.boost = boost
        self.value = value

    def tick(self):
        if self.zap_cooldown_remaining:
            self.zap_cooldown_remaining -= 1
            if self.zap_cooldown_remaining < 0: self.zap_cooldown_remaining = 0

    def __repr__(self):
        cooldown_str = f'({self.zap_cooldown_remaining} rounds until ready)'
        return f"<Equippable text={self.text}, hands={self.hands}, hp_healing={self.hp_healing}, damage={self.damage}, defense={self.defense}, zap_damage={self.zap_damage}, zap_cooldown={self.zap_cooldown}{cooldown_str if self.zap_cooldown_remaining else ''}, sprite={self.sprite}>"

    def classify(self):
        categories = []
        if self.hands==0:
            categories.append("consumable")
        elif self.damage > 0:
            categories.append(f"{self.hands}-handed weapon")
        elif self.defense > 0:
            categories.append(f"defense")
        elif self.zap_damage > 0:
            categories.append("{self.hands}-handed magic weapon")
        if len(categories) == 0:
            return "unclassifiable"
        elif len(categories) == 1:
            return categories[0]
        else:
            return "Erratic: " + ', '.join(categories)

    def consume(self, consumer):
        if self.boost == "green_pot":
            consumer.base_damage += self.value
        elif self.boost == "blue_pot":
            b = self.value
            while b: #split bonus between damage and faster cooldown
                bonus = random.choice(["damage", "cooldown", "range"])
                if bonus == "damage":
                    consumer.base_zap_damage += 1
                elif bonus == "cooldown":
                    consumer.base_zap_cooldown += 1
                else:
                    consumer.base_zap_range += 1
                b -= 1
        elif self.boost == "grey_pot":
            consumer.base_defense += self.value
        elif self.boost == "sm_grey_pot":
            consumer.luck += self.value
        elif self.hp_healing:
            consumer.hp += self.hp_healing
            if consumer.hp > consumer.max_hp: consumer.hp = consumer.max_hp

    def do_zap(self, caster, entities):
        if self.zap_damage == 0:
            print("This item can't zap.")
            return False
        if self.zap_cooldown_remaining != 0:
            print("zap is cooling down.")
            return False
        fx, fy = caster.draw_pos.x, caster.draw_pos.y
        x, y = int(fx), int (fy)
        dist = lambda tx, ty: abs(int(tx) - x) + abs(int(ty) - y)
        targets = []
        for e in entities:
            if type(e) != EnemyEntity: continue
            if dist(*e.draw_pos) > caster.base_zap_range:
                continue
            if e.hp <= 0: continue
            targets.append(e)
        if not targets:
            print("No targets found in range.")
            return False
        target = random.choice(targets)
        print(f"Zap! {target}")
        target.get_zapped(self.zap_damage)
        self.zap_cooldown_remaining = self.zap_cooldown
        return True

    #def compare(self, other):
    #    my_class = self.classify()
    #    o_class = other.classify()
    #    if my_class == "unclassifiable" or o_class == "unclassifiable":
    #        return None
    #    if my_class == "consumable":
    #        return other.hp_healing - self.hp_healing


class PlayerEntity(COSEntity):
    def __init__(self, *, game):
        #print(f"spawn at origin")
        self.draw_order = 10
        super().__init__(game.grid, 0, 0, sprite_num=84, game=game)
        self.hp = 10
        self.max_hp = 10
        self.base_damage = 1
        self.base_defense = 0
        self.luck = 0
        self.archetype = None
        self.equipped = []
        self.inventory = []
        self.base_zap_damage = 0
        self.base_zap_cooldown = 0
        self.base_zap_range = 4

    def tick(self):
        for i in self.equipped:
            i.tick()

    def calc_damage(self):
        dmg = self.base_damage
        for i in self.equipped:
            dmg += i.damage
        return dmg

    def calc_defense(self):
        defense = self.base_defense
        for i in self.equipped:
            defense += i.defense
        return defense

    def do_zap(self):
        for i in self.equipped:
            if i.zap_damage and i.zap_cooldown_remaining == 0:
                if i.do_zap(self, self.game.entities):
                    break
        else:
            print("Couldn't zap")

    def bump(self, other, dx, dy, test=False):
        if type(other) == BoulderEntity:
            # A boulder shoved into the player (only a cyclops does that). It
            # hurts; a dead player is squished under it, a live one is knocked
            # back if there is room, and otherwise holds the boulder up.
            if test:
                return False
            here = cell(self)
            self.hp = max(self.hp - BOULDER_DAMAGE, 0)
            self.game.hurt_by = "boulder"
            if self.hp > 0 and not self.try_move(dx, dy):
                return False
            other.do_move(*here)
            return True
        self.hp = max(self.hp - hit(other.base_damage, self.calc_defense()), 0)
        self.game.hurt_by = other.kind

    def receive(self, equip):
        print(equip)
        if (equip.hands == 0):
            if len([i for i in self.inventory if i is not None]) < 3:
                if None in self.inventory:
                    self.inventory[self.inventory.index(None)] = equip
                else:
                    self.inventory.append(equip)
                return
            else:
                print("something something, consumable GUI")
        elif (equip.hands == 1):
            if len(self.equipped) < 2:
                self.equipped.append(equip)
                return
            else:
                print("Something something, 1h GUI")
        else: # equip.hands == 2:
            if len(self.equipped) == 0:
                self.equipped.append(equip)
                return
            else:
                print("Something something, 2h GUI")

    def __repr__(self):
        return f"<PlayerEntity {self.draw_pos}, {self.grid}>"


class BoulderEntity(COSEntity):
    def __init__(self, x, y, *, game):
        self.draw_order = 8
        super().__init__(game.grid, x, y, 66, game=game)

    def bump(self, other, dx, dy, test=False):
        """Something walks into the boulder: it moves if the pusher is able and the way is clear."""
        if type(other) == BoulderEntity:
            return False
        elif type(other) == EnemyEntity:
            if not other.can_push: return False
        old_pos = cell(self)
        if self.try_move(dx, dy, test=test):
            if not test:
                other.do_move(*old_pos)
            return True
        return False

    def kick(self, dx, dy):
        """Slide until something stops it. Crushes what it rolls over; stops at the player."""
        for _ in range(max(int(self.grid.grid_size.x), int(self.grid.grid_size.y))):
            ahead = (int(self.draw_pos.x) + dx, int(self.draw_pos.y) + dy)
            hits_player = cell(self.game.player) == ahead
            if not self.try_move(dx, dy) or hits_player:
                break


class ButtonEntity(COSEntity):
    """Pressed while anything at all rests on it: a boulder, the player, a rat, a corpse."""
    def __init__(self, x, y, *, game):
        self.draw_order = 1
        super().__init__(game.grid, x, y, 250, game=game)

    def bump(self, other, dx, dy, test=False):
        if not test:
            other.do_move(*cell(self))
        return True


class ExitEntity(COSEntity):
    """Unlocked while every button on the level is pressed."""
    def __init__(self, x, y, buttons, *, game):
        self.draw_order = 2
        super().__init__(game.grid, x, y, 45, game=game)
        self.buttons = [ButtonEntity(bx, by, game=game) for bx, by in buttons]
        self.unlocked = False

    def refresh(self):
        resting = {cell(e) for e in self.game.entities
                   if type(e) not in (ButtonEntity, ExitEntity)}
        self.unlocked = all(cell(b) in resting for b in self.buttons)
        self.sprite_index = 21 if self.unlocked else 45

    def bump(self, other, dx, dy, test=False):
        if type(other) != PlayerEntity or not self.unlocked:
            return False
        if not test:
            self.game.descend()
        return False


class EnemyEntity(COSEntity):
    def __init__(self, x, y, kind="rat", sight=8, *, game):
        stats = ENEMIES[kind]
        self.draw_order = 7
        super().__init__(game.grid, x, y, stats["sprite"], game=game)
        self.kind = kind
        self.hp = self.max_hp = stats["hp"]
        self.base_damage = stats["damage"]
        self.base_defense = stats["defense"]
        self.base_sprite = stats["sprite"]
        self.can_push = stats["can_push"]
        self.crushable = stats["crushable"]
        self.move_cooldown = stats["cooldown"]
        self.sight = sight
        self.moved_last = 0
        self.state = "idle"
        self.turns_since_seen = 0

    def kill(self, squished=False):
        """Become a corpse: it stays where it fell, and can be walked over."""
        self.hp = 0
        self._entity.sprite_index = self.base_sprite + SPRITE_DEAD_OFFSET
        self._entity.visible = True
        self.draw_order = 1
        self.game.on_kill(self, squished)

    def bump(self, other, dx, dy, test=False):
        if self.hp == 0:
            if not test:
                other.do_move(*cell(self))
            return True
        if type(other) == PlayerEntity:
            if not test:
                self.hp = max(self.hp - hit(other.calc_damage(), self.base_defense), 0)
                if self.hp == 0:
                    self.kill()
            return False
        elif type(other) == BoulderEntity:
            if not self.crushable:
                return False
            if not test:
                self.kill(squished=True)
                other.do_move(*cell(self))
            return True
        return False

    def can_see_player(self):
        """Check if this enemy can see the player (symmetric FOV + range)."""
        x, y = int(self.draw_pos.x), int(self.draw_pos.y)
        px, py = int(self.game.player.draw_pos.x), int(self.game.player.draw_pos.y)
        dist = abs(x - px) + abs(y - py)
        if dist > self.sight:
            return False
        # Use player's computed FOV for symmetric visibility
        try:
            return self.grid.is_in_fov((x, y))
        except:
            # FOV not yet computed - fall back to distance check
            return dist <= self.sight

    def wander(self):
        """Random cardinal movement with cooldown."""
        if self.moved_last > 0:
            self.moved_last -= 1
            return
        self.moved_last = self.move_cooldown
        d = random.choice(((1, 0), (0, 1), (-1, 0), (0, -1)))
        self.try_move(*d)

    def pursue(self):
        """Pathfind toward player, attacking if adjacent."""
        x, y = int(self.draw_pos.x), int(self.draw_pos.y)
        px, py = int(self.game.player.draw_pos.x), int(self.game.player.draw_pos.y)

        # Attack if adjacent
        for d in ((1, 0), (0, 1), (-1, 0), (0, -1)):
            if x + d[0] == px and y + d[1] == py:
                self.try_move(*d)
                return

        # Movement cooldown
        if self.moved_last > 0:
            self.moved_last -= 1
            return
        self.moved_last = self.move_cooldown

        # Cyclops: kick a boulder down the line at the player, or go and stand
        # where that becomes possible. Otherwise it hunts like anything else.
        if self.can_push:
            spots = self.kick_spots(px, py)
            if (x, y) in spots:
                dx, dy = spots[(x, y)]
                for e in self.game.entities:
                    if type(e) == BoulderEntity and cell(e) == (x + dx, y + dy):
                        e.kick(dx, dy)
                        return
            for spot in sorted(spots, key=lambda s: abs(s[0] - x) + abs(s[1] - y)):
                path = self.grid.find_path((x, y), spot, diagonal_cost=0.0)
                steps = list(path) if path else []
                if steps and len(steps) <= self.sight:
                    self.try_move(int(steps[0].x) - x, int(steps[0].y) - y)
                    return

        # A* pathfinding toward player
        try:
            path = self.grid.find_path((x, y), (px, py), diagonal_cost=0.0)
            if path:
                for step in path:
                    dx = int(step.x) - x
                    dy = int(step.y) - y
                    self.try_move(dx, dy)
                    return
        except:
            pass

        # Fallback: simple directional movement
        towards = []
        if px > x: towards.append((1, 0))
        if px < x: towards.append((-1, 0))
        if py > y: towards.append((0, 1))
        if py < y: towards.append((0, -1))
        towards = [p for p in towards
                   if self.grid.at((x + p[0], y + p[1])).walkable]
        if towards:
            self.try_move(*towards[0])
        else:
            self.wander()

    def kick_spots(self, px, py):
        """{cell to stand on: direction to kick} for every boulder with a clear line to the player."""
        spots = {}
        for e in self.game.entities:
            if type(e) != BoulderEntity:
                continue
            bx, by = cell(e)
            if (bx == px) == (by == py):
                continue  # not in line (or on top of the player)
            dx = (px > bx) - (px < bx)
            dy = (py > by) - (py < by)
            cx, cy = bx + dx, by + dy
            while (cx, cy) != (px, py) and self.grid.at((cx, cy)).walkable:
                cx, cy = cx + dx, cy + dy
            stand = (bx - dx, by - dy)
            if (cx, cy) == (px, py) and self.grid.at(stand).walkable:
                spots[stand] = (dx, dy)
        return spots

    def flee(self):
        """Move away from player using Dijkstra gradient."""
        if self.moved_last > 0:
            self.moved_last -= 1
            return
        self.moved_last = self.move_cooldown

        x, y = int(self.draw_pos.x), int(self.draw_pos.y)
        px, py = int(self.game.player.draw_pos.x), int(self.game.player.draw_pos.y)

        # Pick the neighbor that maximizes distance from player
        best_dir = None
        best_dist = -1
        try:
            dijkstra = self.grid.get_dijkstra_map((px, py), diagonal_cost=0.0)
            for dx, dy in ((1, 0), (0, 1), (-1, 0), (0, -1)):
                nx, ny = x + dx, y + dy
                if nx < 0 or ny < 0:
                    continue
                if nx >= int(self.grid.grid_size.x) or ny >= int(self.grid.grid_size.y):
                    continue
                if not self.grid.at((nx, ny)).walkable:
                    continue
                d = dijkstra.distance((nx, ny))
                if d is not None and d > best_dist:
                    best_dist = d
                    best_dir = (dx, dy)
        except:
            pass

        if best_dir:
            self.try_move(*best_dir)
        else:
            self.wander()

    def act(self):
        if self.hp <= 0:
            return

        can_see = self.can_see_player()

        # State transitions
        if self.state == "idle":
            if can_see:
                self.state = "aggressive"
                self.turns_since_seen = 0
        elif self.state == "aggressive":
            if not can_see:
                self.turns_since_seen += 1
                if self.turns_since_seen >= 5:
                    self.state = "idle"
            else:
                self.turns_since_seen = 0
            if self.hp < self.max_hp * 0.25:
                self.state = "fleeing"
        elif self.state == "fleeing":
            x, y = int(self.draw_pos.x), int(self.draw_pos.y)
            px = int(self.game.player.draw_pos.x)
            py = int(self.game.player.draw_pos.y)
            dist = abs(x - px) + abs(y - py)
            if dist > self.sight * 2:
                self.state = "idle"

        # Actions based on state
        if self.state == "idle":
            self.wander()
        elif self.state == "aggressive":
            self.pursue()
        elif self.state == "fleeing":
            self.flee()

    def get_zapped(self, d):
        self.hp = max(self.hp - d, 0)
        if self.hp == 0:
            self.kill()


class TreasureEntity(COSEntity):
    def __init__(self, x, y, treasure_table=None, *, game):
        self.draw_order = 6
        super().__init__(game.grid, x, y, 89, game=game)
        self.popped = False
        self.treasure_table = treasure_table

    def generate(self):
        items = list(self.treasure_table.keys())
        weights = [self.treasure_table[k] for k in items]
        item = random.choices(items, weights=weights)[0]
        bonus_stats_max = (self.game.depth + (self.game.player.luck*2)) * 0.66
        bonus_stats = random.randint(0, int(bonus_stats_max))
        bonus_colors = {1: (192, 255, 192), 2: (128, 128, 192), 3: (255, 192, 255),
                        4: (255, 192, 192), 5: (255, 0, 0)}

        data = itemdata[item]
        if item in ("sword", "sword2", "sword3", "axe", "axe2", "axe3"):
            equip = Equippable(hands=data.handedness, sprite=data.sprite, damage=data.base_value+bonus_stats, text=data.base_name)
        elif item in ("buckler", "shield"):
            equip = Equippable(hands=data.handedness, sprite=data.sprite, defense=data.base_value+bonus_stats, text=data.base_name)
        elif item in ("wand", "staff", "staff2"):
            equip = Equippable(hands=data.handedness, sprite=data.sprite, zap_damage=data.base_value[0], zap_cooldown=data.base_value[1], text=data.base_name)
            if bonus_stats:
                b = bonus_stats
                while b: # split bonus between damage and faster cooldown
                    if equip.zap_cooldown == 2 or random.random() > 0.66:
                        equip.zap_damage += 1
                    else:
                        equip.zap_cooldown -= 1
                    b -= 1
        elif item == "red_pot":
            equip = Equippable(hands=data.handedness, sprite=data.sprite, hp_healing=data.base_value+bonus_stats, text=data.base_name)
        elif item in ("blue_pot", "green_pot", "grey_pot", "sm_grey_pot"):
            print(f"Permanent stat boost ({item})")
            equip = Equippable(hands=data.handedness, sprite=data.sprite, text=data.base_name, boost=item, value=data.base_value + bonus_stats)
        else:
            print(f"Unfound item: {item}")
            equip = Equippable()

        if bonus_stats:
            equip.text = equip.text + f" (+{bonus_stats})"
            equip.text_color = bonus_colors[bonus_stats if bonus_stats <=5 else 5]
        return equip

    def bump(self, other, dx, dy, test=False):
        if type(other) != PlayerEntity:
            return False
        if self.popped:
            print("It's already open.")
            return True
        self._entity.sprite_index = 91
        self.popped = True
        self.game.score["chests"] += 1
        #print(self.treasure_table)
        other.receive(self.generate())
        return False
