import mcrfpy
try:
    import code
except ImportError:
    code = None  # Interactive console not available in WASM

#t = mcrfpy.Texture("assets/kenney_tinydungeon.png", 16, 16) # 12, 11)
t = mcrfpy.Texture("assets/kenney_TD_MR_IP.png", 16, 16) # 12, 11)
btn_tex = mcrfpy.Texture("assets/48px_ui_icons-KenneyNL.png", 48, 48)
font = mcrfpy.Font("assets/McRogueFaceMono-Regular.ttf")

frame_color = (64, 64, 128)

import random
import cos_entities as ce
import cos_level as cl
from cos_itemdata import itemdata
#import cos_tiles as ct

class Resources:
    def __init__(self):
        self.music_enabled = True
        self.music_volume = 40
        self.sfx_enabled = True
        self.sfx_volume = 100
        self.master_volume = 100

        # Load the music/sfx files using new Sound API
        self.splats = []
        for i in range(1, 10):
            try:
                sound = mcrfpy.Sound(f"assets/sfx/splat{i}.ogg")
                self.splats.append(sound)
            except RuntimeError:
                pass  # Sound file not found, skip

        self.music = None  # Will hold Music object when loaded

    def play_sfx(self, sfx_id):
        if self.sfx_enabled and self.sfx_volume and self.master_volume:
            if sfx_id < len(self.splats):
                sound = self.splats[sfx_id]
                sound.volume = self.master_volume / 100 * self.sfx_volume
                sound.play()

    def play_music(self, track_path):
        if self.music_enabled and self.music_volume and self.master_volume:
            try:
                self.music = mcrfpy.Music(track_path)
                self.music.volume = self.master_volume / 100 * self.music_volume
                self.music.play()
            except RuntimeError:
                pass  # Music file not found

    def set_music_volume(self, volume):
        self.music_volume = volume
        if self.music:
            self.music.volume = self.master_volume / 100 * self.music_volume

    def set_sfx_volume(self, volume):
        self.sfx_volume = volume

resources = Resources()

# -- Balance --------------------------------------------------------------
MAP_SIZE = 15
PULLS_PER_LEVEL = 2
HEAL_PER_LEVEL = 2       # hit points regained on the way down the stairs
POINTS = {"kill": 10, "chest": 5, "level": 20, "pull": 5, "stuck": -20}
STEPS_PER_POINT = 10     # every this many turns costs a point

# enemy: (first depth it appears, weight)
ENEMY_TABLE = {"rat": (2, 6), "grey rat": (4, 4), "spider": (6, 4), "cyclops": (8, 2)}


def plan_for_depth(depth, luck=0):
    """What a level of the dungeon contains: arguments for Level.generate()."""
    buttons = 1 if depth < 5 else 2 if depth < 10 else 3
    pushes = {1: min(3 + depth, 8), 2: min(4 + depth, 14), 3: min(6 + depth, 20)}[buttons]
    names = [n for n, (first, _) in ENEMY_TABLE.items() if depth >= first]
    weights = [ENEMY_TABLE[n][1] for n in names]
    count = min(1 + depth // 3, 6) if depth >= 2 else 0
    enemies = random.choices(names, weights=weights, k=count) if names else []
    # A chest on level 2 (the first gear), then about one level in three; luck helps.
    chests = 1 if depth == 2 or random.random() < 0.3 + 0.05 * luck else 0
    return dict(buttons=buttons, pushes=pushes, chests=chests, enemies=tuple(enemies))

class Crypt:
    def __init__(self):
        self.scene = mcrfpy.Scene("play")
        self.ui = self.scene.children

        entity_frame = mcrfpy.Frame(pos=(815, 10), size=(194, 595), fill_color=frame_color)
        inventory_frame = mcrfpy.Frame(pos=(10, 610), size=(800, 143), fill_color=frame_color)
        stats_frame = mcrfpy.Frame(pos=(815, 610), size=(194, 143), fill_color=frame_color)

        #self.level = cl.Level(30, 23)
        self.entities = []
        self.depth=1
        self.stuck_btn = SweetButton(self.ui, (810, 700), "Stuck", icon=19, box_width=150, box_height = 60, click=self.stuck)

        # empty void for the player to initialize into
        self.headsup = mcrfpy.Frame(pos=(10, 684), size=(320, 64), fill_color=(0, 0, 0, 0))
        self.sidebar = mcrfpy.Frame(pos=(860, 4), size=(160, 600), fill_color=(96, 96, 160))

        # Heads Up (health bar, armor bar) config
        self.health_bar = [mcrfpy.Sprite(x=32*i, y=2, texture=t, sprite_index=659, scale=2) for i in range(10)]
        [self.headsup.children.append(i) for i in self.health_bar]
        self.armor_bar = [mcrfpy.Sprite(x=32*i, y=42, texture=t, sprite_index=659, scale=2) for i in range(10)]
        [self.headsup.children.append(i) for i in self.armor_bar]
        # (40, 3), caption, font, fill_color=font_color
        self.stat_captions = mcrfpy.Caption(text="HP:10\nDef:0(+0)", pos=(325,0), font=font, fill_color=(255, 255, 255))
        self.stat_captions.outline = 3
        self.stat_captions.outline_color = (0, 0, 0)
        self.headsup.children.append(self.stat_captions)

        # Side Bar (inventory, level info) config
        self.level_caption = mcrfpy.Caption(text="Level: 1", pos=(5,5), font=font, fill_color=(255, 255, 255))
        self.level_caption.font_size = 26 
        self.level_caption.outline = 3
        self.level_caption.outline_color = (0, 0, 0)
        self.sidebar.children.append(self.level_caption)
        self.inv_sprites = [mcrfpy.Sprite(x=15, y=70 + 95*i, texture=t, sprite_index=659, scale=6.0) for i in range(5)]
        for i in self.inv_sprites:
            self.sidebar.children.append(i)
        self.key_captions = [
                mcrfpy.Sprite(x=75, y=130 + (95*2) + 95 * i, texture=t, sprite_index=384 + i, scale=3.0) for i in range(3)
                ]
        for i in self.key_captions:
            self.sidebar.children.append(i)
        self.inv_captions = [
                mcrfpy.Caption(text="x", pos=(25, 130 + 95 * i), font=font, fill_color=(255, 255, 255)) for i in range(5)
                ]
        for i in self.inv_captions:
            i.font_size = 16
            self.sidebar.children.append(i)

        liminal_void = mcrfpy.Grid(grid_size=(1, 1), texture=t, pos=(0, 0), size=(16, 16))
        self.grid = liminal_void
        self.player = ce.PlayerEntity(game=self)
        self.spawn_point = (0, 0)
        self.discovered_rooms = set()
        self.discovered_cells = set()
        self.fog_layer = None
        self.pulls = PULLS_PER_LEVEL
        self.dead = False
        self.hurt_by = None
        self.score = {"kills": 0, "squished": 0, "chests": 0, "levels": 0,
                      "pulls": 0, "stuck": 0, "steps": 0}

        # level creation moves player to the game level at the generated spawn point
        self.create_level(self.depth)
        #self.grid = mcrfpy.Grid(20, 15, t, (10, 10), (1014, 758))
        self.swap_level(self.level, self.spawn_point)

        # Test Entities
        #ce.BoulderEntity(9, 7, game=self)
        #ce.BoulderEntity(9, 8, game=self)
        #ce.ExitEntity(12, 6, 14, 4, game=self)
        # scene setup

        ## might be done by self.swap_level
        #[self.ui.append(e) for e in (self.grid, self.stuck_btn.base_frame)] # entity_frame, inventory_frame, stats_frame)]

        self.possibilities = None # track WFC possibilities between rounds
        self.enemies = []
        #mcrfpy.setTimer("enemy_test", self.enemy_movement, 750)

        #mcrfpy.Frame(x, y, box_width+shadow_offset, box_height, fill_color = (0, 0, 0, 255))
        #Sprite(0, 3, btn_tex, icon, icon_scale)

    #def enemy_movement(self, *args):
    #    for e in self.enemies: e.act()

    #def spawn_test_rat(self):
    #    success = False
    #    while not success:
    #        x, y = [random.randint(0, i-1) for i in self.grid.grid_size]
    #        success = self.grid.at((x,y)).walkable
    #    self.enemies.append(ce.EnemyEntity(x, y, game=self))

    def gui_update(self):
        self.level_caption.text = f"Level: {self.depth}\nPulls: {self.pulls}"
        self.stat_captions.text = f"HP:{self.player.hp}\nDef:{self.player.calc_defense()}(+{self.player.calc_defense() - self.player.base_defense})"
        for i, hs in enumerate(self.health_bar):
            full_hearts = self.player.hp - (i*2)
            empty_hearts = self.player.max_hp - (i*2)
            hs.sprite_index = 659
            if empty_hearts >= 2:
                hs.sprite_index = 208
            if full_hearts >= 2:
                hs.sprite_index = 210
            elif full_hearts == 1:
                hs.sprite_index = 209
        for i, arm_s in enumerate(self.armor_bar):
            full_hearts = self.player.calc_defense() - (i*2)
            arm_s.sprite_index = 659
            if full_hearts >= 2:
                arm_s.sprite_index = 211
            elif full_hearts == 1:
                arm_s.sprite_index = 212

        #items = self.player.equipped[:] + self.player.inventory[:]
        for i in range(5):
            if i == 0:
                item = self.player.equipped[0] if len(self.player.equipped) > 0 else None
            elif i == 1:
                item = self.player.equipped[1] if len(self.player.equipped) > 1 else None
            elif i == 2:
                item = self.player.inventory[0] if len(self.player.inventory) > 0 else None
            elif i == 3:
                item = self.player.inventory[1] if len(self.player.inventory) > 1 else None
            elif i == 4:
                item = self.player.inventory[2] if len(self.player.inventory) > 2 else None
            if item is None:
                self.inv_sprites[i].sprite_index = 659
                if i > 1: self.key_captions[i - 2].sprite_index = 659
                self.inv_captions[i].text = ""
                continue
            self.inv_sprites[i].sprite_index = item.sprite
            if i > 1:
                self.key_captions[i - 2].sprite_index = 384 + (i - 2)
            if item.zap_cooldown_remaining:
                self.inv_captions[i].text = f"[{item.zap_cooldown_remaining}] {item.text})"
            else:
                self.inv_captions[i].text = item.text
            self.inv_captions[i].fill_color = item.text_color

    def points(self):
        """The score so far, as [(label, count, points)]. Squishes count as kills."""
        sc = self.score
        return [("Enemies slain", sc["kills"], sc["kills"] * POINTS["kill"]),
                ("  of which squished", sc["squished"], 0),
                ("Chests opened", sc["chests"], sc["chests"] * POINTS["chest"]),
                ("Levels cleared", sc["levels"], sc["levels"] * POINTS["level"]),
                ("Pulls unspent", sc["pulls"], sc["pulls"] * POINTS["pull"]),
                ("Stuck", sc["stuck"], sc["stuck"] * POINTS["stuck"]),
                ("Steps", sc["steps"], -(sc["steps"] // STEPS_PER_POINT))]

    def total_score(self):
        return sum(p for _, _, p in self.points())

    def on_kill(self, enemy, squished):
        self.score["kills"] += 1
        self.score["squished"] += squished

    def refresh_exits(self):
        for e in self.entities:
            if type(e) == ce.ExitEntity:
                e.refresh()

    def descend(self):
        self.score["levels"] += 1
        self.score["pulls"] += self.pulls
        self.depth += 1
        self.player.hp = min(self.player.hp + HEAL_PER_LEVEL, self.player.max_hp)
        self.create_level(self.depth)
        self.swap_level(self.level, self.spawn_point)

    def game_over(self):
        """The player is dead: show the tally. Any key or click returns to the menu."""
        self.dead = True
        cause = {"boulder": "Squished by a boulder"}.get(self.hurt_by, f"Killed by a {self.hurt_by}")
        scene = mcrfpy.Scene("gameover")
        lines = [f"{label:<20}{count:>5}{pts:>+7}" if pts or not label.startswith(" ")
                 else f"{label:<20}{count:>5}" for label, count, pts in self.points()]
        text = "\n".join([f"{cause} on level {self.depth}", ""] + lines
                         + ["", f"{'Score':<20}{'':>5}{self.total_score():>7}",
                            "", "Press any key"])
        title = mcrfpy.Caption(text="You Died", pos=(330, 90), font=font, fill_color=(255, 64, 64))
        title.font_size = 64
        title.outline = 3
        title.outline_color = (0, 0, 0)
        tally = mcrfpy.Caption(text=text, pos=(250, 230), font=font, fill_color=(255, 255, 255))
        tally.font_size = 24
        backdrop = mcrfpy.Frame(pos=(0, 0), size=(1024, 768), fill_color=(16, 16, 24))
        backdrop.on_click = lambda pos, button, action: self.to_menu(action)
        for c in (backdrop, title, tally):
            scene.children.append(c)
        scene.on_key = lambda key, state: self.to_menu(state)
        scene.activate()

    def to_menu(self, state):
        if state != mcrfpy.InputState.PRESSED:
            return
        mainmenu.scene.activate()
        mainmenu.demo_timer.restart()

    def treasure_planner(self, treasure_level):
        """Plan treasure contents at all levels"""
        
        # find item name in base_wts key (base weight of the category)
        #base_weight = lambda s: base_wts[list([t for t in base_wts.keys() if s in t])[0]]
        #weights = {d[0]: base_weight(d[0]) for d in item_minlv.items() if treasure_level > d[1]}
        #if self.player.archetype is None:
        #    prefs = []
        #elif self.player.archetype == "viking":
        #    prefs = ["axe2", "axe3", "green_pot"]
        #elif self.player.archetype == "knight":
        #    prefs = ["sword2", "shield", "grey_pot"]
        #elif self.player.archetype == "wizard":
        #    prefs = ["staff", "staff2", "blue_pot"]
        #for i in prefs:
        #    if i in weights: weights[i] *= 3
        weights = {}
        for item in itemdata:
            data = itemdata[item]
            if data.min_lv > treasure_level or treasure_level > data.max_lv: continue
            weights[item] = data.base_wt
            if self.player.archetype is not None and data.affinity == self.player.archetype:
                weights[item] *= 3
        return weights

    def start(self):
        resources.play_sfx(1)
        self.scene.activate()
        self.scene.on_key = self.cos_keys

    def add_entity(self, e:ce.COSEntity):
        self.entities.append(e)
        self.entities.sort(key = lambda e: e.draw_order, reverse=False)
        # hack / workaround for grid.entities not interable
        while len(self.grid.entities): # while there are entities on the grid,
            self.grid.entities.pop(0) # remove the 1st ("0th")
        for e in self.entities:
            self.grid.entities.append(e._entity)

    def create_level(self, depth):
        self.level = cl.Level(MAP_SIZE, MAP_SIZE)
        self.grid = self.level.grid
        luck = self.player.luck if self.player else 0
        coords = self.level.generate(**plan_for_depth(depth, luck))
        self.entities = []
        self.pulls = PULLS_PER_LEVEL
        buttons = [v for k, v in coords if k == "button"]
        for k, v in coords:
            if k == "spawn":
                if self.player:
                    self.add_entity(self.player)
                    self.spawn_point = v
            elif k == "boulder":
                ce.BoulderEntity(v[0], v[1], game=self)
            elif k == "treasure":
                ce.TreasureEntity(v[0], v[1], treasure_table = self.treasure_planner(depth + luck), game=self)
            elif k == "exit":
                ce.ExitEntity(v[0], v[1], buttons, game=self)
            elif k in ce.ENEMIES:
                ce.EnemyEntity(v[0], v[1], k, game=self)

        # Create fog layer for FOV
        self.fog_layer = mcrfpy.ColorLayer(name="fog", z_index=10)
        self.grid.add_layer(self.fog_layer)
        self.fog_layer.fill(mcrfpy.Color(0, 0, 0, 220))
        self.discovered_rooms = set()
        # The outer wall is always known: it is the edge of the world.
        last = MAP_SIZE - 1
        self.discovered_cells = {(x, y) for x in range(MAP_SIZE) for y in range(MAP_SIZE)
                                 if x in (0, last) or y in (0, last)}

    def stuck(self, sweet_btn, args):
        if args[3] == mcrfpy.InputState.RELEASED: return
        self.score["stuck"] += 1
        self.create_level(self.depth)
        self.swap_level(self.level, self.spawn_point)

    def cos_keys(self, key, state):
        d = None
        if state == mcrfpy.InputState.RELEASED or self.dead: return
        elif key == mcrfpy.Key.GRAVE:
            if code:  # Only available in native builds, not WASM
                code.InteractiveConsole(locals=globals()).interact()
            return
        elif key == mcrfpy.Key.Z:
            self.player.do_zap()
            self.enemy_turn()
            return
        elif key in (mcrfpy.Key.W, mcrfpy.Key.UP): d = (0, -1)
        elif key in (mcrfpy.Key.A, mcrfpy.Key.LEFT): d = (-1, 0)
        elif key in (mcrfpy.Key.S, mcrfpy.Key.DOWN): d = (0, 1)
        elif key in (mcrfpy.Key.D, mcrfpy.Key.RIGHT): d = (1, 0)
        elif key == mcrfpy.Key.NUM_1:
            if len(self.player.inventory) > 0 and self.player.inventory[0] is not None:
                self.player.inventory[0].consume(self.player)
                self.player.inventory[0] = None
                self.enemy_turn()
            else:
                print("No item")
        elif key == mcrfpy.Key.NUM_2:
            if len(self.player.inventory) > 1 and self.player.inventory[1] is not None:
                self.player.inventory[1].consume(self.player)
                self.player.inventory[1] = None
                self.enemy_turn()
            else:
                print("No item")
        elif key == mcrfpy.Key.NUM_3:
            if len(self.player.inventory) > 2 and self.player.inventory[2] is not None:
                self.player.inventory[2].consume(self.player)
                self.player.inventory[2] = None
                self.enemy_turn()
            else:
                print("No item")

        #elif key == "M": self.level.generate()
        #elif key == "R":
        #    self.level.reset()
        #    self.possibilities = None
        #elif key == "T":
        #    self.level.split()
        #    self.possibilities = None
        #elif key == "Y": self.level.split(single=True)
        #elif key == "U": self.level.highlight(+1)
        #elif key == "I": self.level.highlight(-1)
        #elif key == "O":
        #    self.level.wall_rooms()
        #    self.possibilities = None
        #elif key == "P": ct.format_tiles(self.grid)
        #elif key == "P":
            #self.possibilities = ct.wfc_pass(self.grid, self.possibilities)
        elif key == mcrfpy.Key.P:
            # Debug: skip to the next level.
            self.depth += 1
            self.create_level(self.depth)
            self.swap_level(self.level, self.spawn_point)
        elif key == mcrfpy.Key.PERIOD:
            self.enemy_turn()
        elif key == mcrfpy.Key.X:
            self.pull_boulder_search()
        else:
            print(key)
        if d:
            self.entities.sort(key = lambda e: e.draw_order, reverse=False)
            self.player.try_move(*d)
            self.enemy_turn()

    def update_fov(self):
        """Update fog of war based on player position."""
        if not self.fog_layer or not hasattr(self.level, 'bsp') or not self.level.bsp:
            return

        px = int(self.player.draw_pos.x)
        py = int(self.player.draw_pos.y)

        # Compute FOV from player position
        self.grid.compute_fov((px, py), radius=12)

        # Pass 1: discover rooms and track seen cells
        for x in range(self.level.width):
            for y in range(self.level.height):
                if self.grid.is_in_fov((x, y)):
                    self.discovered_cells.add((x, y))
                    # Stepping into view of a room's floor reveals the whole room,
                    # walls and doors included.
                    room_idx = self.level.room_map[x][y]
                    if room_idx is not None and room_idx not in self.discovered_rooms:
                        self.discovered_rooms.add(room_idx)
                        self.discovered_cells |= self.level.room_cells[room_idx]

        # Living enemies are only drawn while in sight. Boulders, chests, doors
        # and corpses stay drawn once the fog over them lifts.
        for e in self.entities:
            if type(e) == ce.EnemyEntity and e.hp > 0:
                e._entity.visible = self.grid.is_in_fov(ce.cell(e))

        # Pass 2: update fog overlay
        for x in range(self.level.width):
            for y in range(self.level.height):
                if self.grid.is_in_fov((x, y)):
                    self.fog_layer.set((x, y), mcrfpy.Color(0, 0, 0, 0))
                elif self.cell_in_discovered(x, y):
                    self.fog_layer.set((x, y), mcrfpy.Color(0, 0, 0, 128))
                else:
                    self.fog_layer.set((x, y), mcrfpy.Color(0, 0, 0, 220))

    def cell_in_discovered(self, x, y):
        """Check if a cell has been discovered (room reveal or individually seen)."""
        return (x, y) in self.discovered_cells

    def enemy_turn(self):
        self.update_fov()
        self.entities.sort(key = lambda e: e.draw_order, reverse=False)
        self.score["steps"] += 1
        for e in self.entities:
            e.act()
        # end of enemy turn = player turn
        for i in self.player.equipped:
            i.tick()
        self.refresh_exits()
        self.update_fov()
        self.gui_update()
        if self.player.hp <= 0 and not self.dead:
            self.game_over()



    def pull_boulder_search(self):
        """Pull an adjacent boulder one step, walking backwards. A few per level:
        the generator never needs them, they are for when a cyclops ruins the puzzle."""
        if self.pulls <= 0:
            return
        px, py = ce.cell(self.player)
        for dx, dy in ((0, -1), (-1, 0), (1, 0), (0, 1)):
            for e in self.entities:
                if type(e) == ce.BoulderEntity and ce.cell(e) == (px + dx, py + dy):
                    if self.player.try_move(-dx, -dy, test=True) and self.player.try_move(-dx, -dy):
                        e.do_move(px, py)
                        self.pulls -= 1
                        return self.enemy_turn()

    def swap_level(self, new_level, spawn_point):
        self.level = new_level
        self.grid = self.level.grid
        self.grid.zoom = 2.75
        # Center the camera on the middle of the grid (pixel coordinates: cells * tile_size / 2)
        gw, gh = int(self.grid.grid_size.x), int(self.grid.grid_size.y)
        self.grid.center = (gw * 16 / 2, gh * 16 / 2)
        # TODO, make an entity mover function
        #self.add_entity(self.player)
        self.player.grid = self.grid
        self.player.draw_pos = spawn_point
        #self.grid.entities.append(self.player._entity)

        # reform UI (workaround to ui collection iterators crashing)
        while len(self.ui) > 0:
            try:
                self.ui.pop(0)
            except:
                pass
        self.ui.append(self.grid)
        self.ui.append(self.stuck_btn.base_frame)
        self.ui.append(self.headsup)

        self.ui.append(self.sidebar)
        self.gui_update()
        self.update_fov()

class SweetButton:
    def __init__(self, ui:mcrfpy.UICollection, 
                 pos:"Tuple[int, int]",
                 caption:str, font=font, font_size=24, font_color=(255,255,255), font_outline_color=(0, 0, 0), font_outline_width=2,
                 shadow_offset = 8, box_width=200, box_height = 80, shadow_color=(64, 64, 86), box_color=(96, 96, 160), 
                 icon=4, icon_scale=1.75, shadow=True, click=lambda *args: None):
        self.ui = ui
        #self.shadow_box = mcrfpy.Frame
        x, y = pos

        # box w/ drop shadow
        self.shadow_offset = shadow_offset
        self.base_frame = mcrfpy.Frame(pos=(x, y), size=(box_width+shadow_offset, box_height), fill_color=(0, 0, 0, 255))
        self.base_frame.on_click = self.do_click

        # drop shadow won't need configured, append directly
        if shadow:
            self.base_frame.children.append(mcrfpy.Frame(pos=(0, 0), size=(box_width, box_height), fill_color=shadow_color))

        # main button is where the content lives
        self.main_button = mcrfpy.Frame(pos=(shadow_offset, shadow_offset), size=(box_width, box_height), fill_color=box_color)
        self.click = click
        self.base_frame.children.append(self.main_button)

        # main button icon
        self.icon = mcrfpy.Sprite(x=0, y=3, texture=btn_tex, sprite_index=icon, scale=icon_scale)
        self.main_button.children.append(self.icon)

        # main button caption
        self.caption = mcrfpy.Caption(text=caption, pos=(40, 3), font=font, fill_color=font_color)
        self.caption.font_size = font_size
        self.caption.outline_color=font_outline_color
        self.caption.outline=font_outline_width
        self.main_button.children.append(self.caption)

    def unpress(self):
        """Helper func for when graphics changes or glitches make the button stuck down"""
        self.main_button.x, self.main_button.y = (self.shadow_offset, self.shadow_offset)

    def do_click(self, pos, button, action):
        if action == mcrfpy.InputState.PRESSED:
            self.main_button.x, self.main_button.y = (0, 0)
        elif action == mcrfpy.InputState.RELEASED:
            self.main_button.x, self.main_button.y = (self.shadow_offset, self.shadow_offset)
        result = self.click(self, (pos.x, pos.y, button, action))
        if result: # return True from event function to instantly un-pop
            self.main_button.x, self.main_button.y = (self.shadow_offset, self.shadow_offset)

    @property
    def text(self):
        return self.caption.text

    @text.setter
    def text(self, value):
        self.caption.text = value

    @property
    def sprite_index(self):
        return self.icon.sprite_index

    @sprite_index.setter
    def sprite_index(self, value):
        self.icon.sprite_index = value

class MainMenu:
    def __init__(self):
        self.scene = mcrfpy.Scene("menu")
        self.ui = self.scene.children
        self.scene.activate()
        self.crypt = None

        components = []
        # demo grid
        self.demo = cl.Level(MAP_SIZE, MAP_SIZE)
        self.grid = self.demo.grid
        self.grid.zoom = 2.3
        # Center the camera on the middle of the grid (pixel coordinates: cells * tile_size / 2)
        self.grid.center = (MAP_SIZE * 16 / 2, MAP_SIZE * 16 / 2)
        coords = self.demo.generate(buttons=1, pushes=4,
                                    enemies=("rat", "grey rat", "spider", "cyclops"))
        self.entities = []
        self.add_entity = lambda e: self.entities.append(e)
        self.refresh_exits = lambda: None
        self.on_kill = lambda enemy, squished: None
        self.hurt_by = None
        self.score = {"chests": 0}
        buttons = [v for k, v in coords if k == "button"]
        for k, v in coords:
            if k == "spawn":
                self.player = ce.PlayerEntity(game=self)
                self.player.draw_pos = v
            elif k == "boulder":
                ce.BoulderEntity(v[0], v[1], game=self)
            elif k == "exit":
                ce.ExitEntity(v[0], v[1], buttons, game=self)
            elif k in ce.ENEMIES:
                ce.EnemyEntity(v[0], v[1], k, game=self)
        for e in self.entities:
            self.grid.entities.append(e._entity)
        def just_wiggle(timer, runtime):
            self.player.try_move(*random.choice(((1, 0),(-1, 0),(0, 1),(0, -1))))
            for e in self.entities:
                e.act()
        self.demo_timer = mcrfpy.Timer("demo_motion", just_wiggle, 100)
        components.append(
                self.demo.grid
                )


        # title text
        drop_shadow = mcrfpy.Caption(text="Crypt Of Sokoban", pos=(150, 10), font=font, fill_color=(96, 96, 96), outline_color=(192, 0, 0))
        drop_shadow.outline = 3
        drop_shadow.font_size = 64
        components.append(
                drop_shadow
            )

        title_txt = mcrfpy.Caption(text="Crypt Of Sokoban", pos=(158, 18), font=font, fill_color=(255, 255, 255))
        title_txt.font_size = 64
        components.append(
                title_txt
            )

        # toast: text over the demo grid that fades out on a timer
        self.toast = mcrfpy.Caption(text="", pos=(150, 400), font=font, fill_color=(0, 0, 0))
        self.toast.font_size = 28
        self.toast.outline = 2
        self.toast.outline_color = (255, 255, 255)
        self.toast_event = None
        components.append(self.toast)

        # button - PLAY
        #playbtn = mcrfpy.Frame(284, 548, 456, 120, fill_color = 
        play_btn = SweetButton(self.ui, (20, 248), "PLAY", box_width=200, box_height=110, icon=1, icon_scale=2.0, click=self.play)
        components.append(play_btn.base_frame)

        # button - config menu pane
        #self.config = lambda self, sweet_btn, *args: print(f"boop, sweet button {sweet_btn} config {args}")
        config_btn = SweetButton(self.ui, (10, 678), "Settings", icon=2, click=self.show_config)
        components.append(config_btn.base_frame)

        # button - insta-1080p scaling
        scale_btn = SweetButton(self.ui, (10+256, 678), "Scale up\nto 1080p", icon=15, click=self.scale)
        self.scaled = False
        components.append(scale_btn.base_frame)

        # button - music toggle
        music_btn = SweetButton(self.ui, (10+256*2, 678), "Music\nON", icon=12, click=self.music_toggle)
        resources.music_enabled = True
        resources.music_volume = 40
        components.append(music_btn.base_frame)

        # button - sfx toggle
        sfx_btn = SweetButton(self.ui, (10+256*3, 678), "SFX\nON", icon=0, click=self.sfx_toggle)
        resources.sfx_enabled = True
        resources.sfx_volume = 40
        components.append(sfx_btn.base_frame)


        [self.ui.append(e) for e in components]

    def toast_say(self, txt, delay=10):
        "kick off a toast event"
        if self.toast_event is not None and hasattr(self, 'toast_timer'):
            self.toast_timer.stop()
        self.toast.text = txt
        self.toast_event = 350
        self.toast.fill_color = (255, 255, 255, 255)
        self.toast.outline = 2
        self.toast.outline_color = (0, 0, 0, 255)
        self.toast_timer = mcrfpy.Timer("toast_timer", self.toast_callback, 100)

    def toast_callback(self, timer, runtime):
        "fade out the toast text"
        self.toast_event -= 5
        if self.toast_event < 0:
            self.toast_event = None
            self.toast_timer.stop()
            self.toast.text = ""
            return
        a = min(self.toast_event, 255)
        self.toast.fill_color = (255, 255, 255, a)
        self.toast.outline_color = (0, 0, 0, a)

    def show_config(self, sweet_btn, args):
        self.toast_say("Beep, Boop! Configurations will go here.")

    def play(self, sweet_btn, args):
        #if args[3] == "start": return # DRAMATIC on release action!
        if args[3] == mcrfpy.InputState.RELEASED: return
        self.demo_timer.stop()  # Clean up the demo timer
        self.crypt = Crypt()
        self.crypt.start()

    def scale(self, sweet_btn, args, window_scale=None):
        if args[3] == mcrfpy.InputState.RELEASED: return
        if not window_scale:
            self.scaled = not self.scaled
            window_scale = 1.3
        else:
            self.scaled = True
        sweet_btn.unpress()
        if self.scaled:
            self.toast_say("Windowed mode only, sorry!\nCheck Settings for for fine-tuned controls.")
            mcrfpy.set_scale(window_scale)
            sweet_btn.text = "Scale down\n to 1.0x"
        else:
            mcrfpy.set_scale(1.0)
            sweet_btn.text = "Scale up\nto 1080p"

    def music_toggle(self, sweet_btn, args):
        if args[3] == mcrfpy.InputState.RELEASED: return
        resources.music_enabled = not resources.music_enabled
        print(f"music: {resources.music_enabled}")
        if resources.music_enabled:
            resources.set_music_volume(resources.music_volume)
            sweet_btn.text = "Music is ON"
            sweet_btn.sprite_index = 12
        else:
            self.toast_say("Use your volume keys or\nlook in Settings for a volume meter.")
            resources.set_music_volume(0)
            sweet_btn.text = "Music is OFF"
            sweet_btn.sprite_index = 17

    def sfx_toggle(self, sweet_btn, args):
        if args[3] == mcrfpy.InputState.RELEASED: return
        resources.sfx_enabled = not resources.sfx_enabled
        if resources.sfx_enabled:
            resources.set_sfx_volume(resources.sfx_volume)
            sweet_btn.text = "SFX are ON"
            sweet_btn.sprite_index = 0
        else:
            self.toast_say("Use your volume keys or\nlook in Settings for a volume meter.")
            resources.set_sfx_volume(0)
            sweet_btn.text = "SFX are OFF"
            sweet_btn.sprite_index = 17

mainmenu = MainMenu()
