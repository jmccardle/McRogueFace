"""The cookbook launcher: McRogueFace's default game (#720).

A menu over code the project already documents and tests:

* recipes: the documentation site's snippets (tests/snippets/ in the engine source). The
  build copies the ones manifest.txt lists into scripts/cookbook/recipes/, unchanged;
* demos: the interactive widget demos in scripts/cookbook/demos/, built on cookbook.lib.

Enter (or a click) runs an entry as a script of its own, exactly as
`mcrogueface scripts/cookbook/recipes/NAME.py` would. Esc comes back to the menu, whatever
keys the entry handles itself, and everything it started is stopped: timers, animations,
the sounds it still holds, its scenes, and the engine settings it changed.

    Up/Down          choose an entry          Enter/Space   run it
    Left/Right/Tab   choose a category        Esc           back (in the menu: quit)
"""
import gc
import os
import sys
import traceback

import mcrfpy

HERE = os.path.dirname(os.path.abspath(__file__))
MANIFEST = os.path.join(HERE, "manifest.txt")
WEB = sys.platform == "emscripten"

WIDTH, HEIGHT = 1024, 768
MENU_SCENE = "cookbook_menu"
WATCHDOG = "cookbook.watchdog"
BAR_HEIGHT = 26
MAX_ROWS = 15
# A scene change with a transition only shows in mcrfpy.current_scene when it ends, so an
# entry gets its transition's duration, plus this, to put a scene of its own on screen.
ACTIVATE_GRACE_MS = 1000

BG = (18, 18, 26)
PANEL = (30, 30, 42)
OUTLINE = (60, 60, 84)
FOCUS = (100, 150, 255)
ROW_SELECTED = (52, 62, 100)
ROW_HOVER = (40, 42, 60)
ROW_NONE = (0, 0, 0, 0)
TEXT = (230, 230, 230)
DIM = (150, 150, 170)
ACCENT = (240, 190, 90)
ERROR = (255, 120, 110)

KINDS = ("recipe", "demo")
KIND_DIR = {"recipe": "recipes", "demo": "demos"}
# Where a reader finds the file in the engine's source tree (shown on the web, where the
# scripts are inside the page's data file).
KIND_SOURCE = {"recipe": "tests/snippets", "demo": "src/scripts/cookbook/demos"}
NAME_CHARS = set("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")
# cmake/CookbookRecipes.cmake reads the same file; these would break a CMake list.
FORBIDDEN_IN_TEXT = '|;[]\\"'


class ManifestError(ValueError):
    """manifest.txt is malformed, or names a file that is not there."""


class Entry:
    """One menu entry: a script, its title and its category."""

    def __init__(self, kind, category, title, name, path=None):
        self.kind = kind
        self.category = category
        self.title = title
        self.name = name
        self.path = path or os.path.join(HERE, KIND_DIR[kind], name + ".py")

    @property
    def source(self):
        """Where the reader can open the file."""
        if WEB:
            return "%s/%s.py" % (KIND_SOURCE[self.kind], self.name)
        # relative to the directory that holds scripts/ (the engine's own, in a package)
        return os.path.relpath(self.path, os.path.dirname(os.path.dirname(HERE)))

    def __repr__(self):
        return "<Entry %s %s>" % (self.kind, self.name)


def parse_manifest(text, where="manifest.txt"):
    """The entries of a manifest: `kind | category | title | name` lines, in menu order."""
    entries, seen = [], set()
    for number, line in enumerate(text.splitlines(), 1):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        at = "%s:%d" % (where, number)
        fields = [f.strip() for f in line.split("|")]
        if len(fields) != 4:
            raise ManifestError("%s: expected `kind | category | title | name`, got %r" % (at, line))
        kind, category, title, name = fields
        if kind not in KINDS:
            raise ManifestError("%s: kind is %r, expected one of %s" % (at, kind, ", ".join(KINDS)))
        for what, value in (("category", category), ("title", title)):
            if not value:
                raise ManifestError("%s: empty %s" % (at, what))
            bad = [c for c in FORBIDDEN_IN_TEXT if c in value]
            if bad:
                raise ManifestError("%s: %s %r contains %r" % (at, what, value, bad[0]))
        if not name or set(name) - NAME_CHARS:
            raise ManifestError("%s: name %r is not a file stem ([A-Za-z0-9_]+)" % (at, name))
        if (kind, name) in seen:
            raise ManifestError("%s: %s %s is listed twice" % (at, kind, name))
        seen.add((kind, name))
        entries.append(Entry(kind, category, title, name))
    if not entries:
        raise ManifestError("%s lists no entries" % where)
    counts = {}
    for entry in entries:
        counts[entry.category] = counts.get(entry.category, 0) + 1
    rows = max([len(counts)] + list(counts.values()))
    if rows > MAX_ROWS:
        raise ManifestError("%s: the menu does not scroll: at most %d categories and %d entries "
                            "in a category, got %d" % (where, MAX_ROWS, MAX_ROWS, rows))
    return entries


def load_manifest(path=MANIFEST):
    """The entries of the shipped manifest. Every file it names must be there."""
    with open(path, encoding="utf-8") as f:
        entries = parse_manifest(f.read(), path)
    for entry in entries:
        if not os.path.isfile(entry.path):
            raise ManifestError(
                "%s lists %s %s, but %s is missing (recipes are copied from tests/snippets/ "
                "by the engine build: run the built engine's scripts/, not src/scripts/)"
                % (path, entry.kind, entry.name, entry.path))
    return entries


def _same(obj, others):
    return any(obj is other for other in others)


class EngineState:
    """The engine-wide settings an entry may change, captured so they can be put back."""

    WINDOW = ("title", "framerate_limit", "game_resolution", "scaling_mode", "vsync", "fullscreen")
    MODULE = ("default_transition", "default_transition_duration", "default_fov",
              "default_font", "default_texture", "default_text_baseline")
    MOUSE = ("visible", "grabbed")

    def __init__(self):
        self.window = {n: getattr(mcrfpy.window, n) for n in self.WINDOW}
        self.module = {n: getattr(mcrfpy, n) for n in self.MODULE}
        self.mouse = {n: getattr(mcrfpy.mouse, n) for n in self.MOUSE}
        self.exit_on_exception = mcrfpy.config.exit_on_exception
        self.excepthook = sys.excepthook
        self.path = list(sys.path)
        self.cwd = os.getcwd()

    def restore(self):
        # Only what changed: some window setters need a real window and raise without one.
        for owner, saved in ((mcrfpy.window, self.window), (mcrfpy, self.module),
                             (mcrfpy.mouse, self.mouse)):
            for name, value in saved.items():
                if getattr(owner, name) != value:
                    setattr(owner, name, value)
        mcrfpy.config.exit_on_exception = self.exit_on_exception
        sys.excepthook = self.excepthook
        sys.path[:] = self.path
        if os.getcwd() != self.cwd:
            os.chdir(self.cwd)


SYS_EXIT = sys.exit
ENGINE_EXIT = mcrfpy.exit


class EntryExit(Exception):
    """What sys.exit() raises while an entry runs: the entry ends, the launcher does not.

    Not a SystemExit: the engine ends the run for one of those wherever it is raised (#557).
    """


class Session:
    """One run of an entry."""

    def __init__(self, entry):
        self.entry = entry
        self.state = EngineState()
        self.timers = list(mcrfpy.timers)
        self.scenes = list(mcrfpy.scenes)
        self.namespace = {"__name__": "__main__", "__file__": entry.path}
        self.scene = None          # the entry's scene the bar and the Esc handler are on
        self.key_handler = None
        self.error = None          # set by a callback that raised; handled on the next tick
        self.quit = False          # set by the entry's own exit call; handled on the next tick
        self.started_ms = None


def held_audio(namespace):
    """The Sound and Music objects reachable from an entry's globals."""
    found, seen, queue = [], set(), list(namespace.values())
    budget = 20000
    while queue and budget:
        budget -= 1
        obj = queue.pop()
        if id(obj) in seen:
            continue
        seen.add(id(obj))
        if isinstance(obj, (mcrfpy.Sound, mcrfpy.Music)):
            found.append(obj)
        elif isinstance(obj, dict):
            queue.extend(obj.values())
        elif isinstance(obj, (list, tuple, set, frozenset)):
            queue.extend(obj)
        elif not isinstance(obj, type) and hasattr(obj, "__dict__") and type(obj).__module__ == "__main__":
            queue.extend(vars(obj).values())
    return found


class Launcher:
    """The menu, and the one entry it may be running."""

    def __init__(self, entries=None):
        self.entries = list(entries) if entries is not None else load_manifest()
        self.categories = []
        for entry in self.entries:
            if entry.category not in self.categories:
                self.categories.append(entry.category)
        self.selected_category = 0
        self.selected_item = {c: 0 for c in self.categories}
        self.session = None
        self.last_error = None     # the text of the last failure, for the menu and for tests
        self._finished = []        # sessions kept alive until their callbacks have returned
        self._build_menu()
        self._build_bar()
        self.watchdog = mcrfpy.Timer(WATCHDOG, self._tick, 16)

    # ---- the menu -----------------------------------------------------------------

    def items(self, category=None):
        category = self.categories[self.selected_category] if category is None else category
        return [e for e in self.entries if e.category == category]

    @property
    def selected(self):
        category = self.categories[self.selected_category]
        return self.items(category)[self.selected_item[category]]

    def _caption(self, parent, text, pos, size, color):
        caption = mcrfpy.Caption(text=text, pos=pos, font_size=size, fill_color=color)
        parent.append(caption)
        return caption

    def _build_menu(self):
        self.menu = mcrfpy.Scene(MENU_SCENE)
        ui = self.menu.children
        ui.append(mcrfpy.Frame(pos=(0, 0), size=(WIDTH, HEIGHT), fill_color=BG))

        self._caption(ui, "McRogueFace", (32, 18), 44, ACCENT)
        self._caption(ui, "Cookbook", (340, 38), 24, TEXT)
        version = self._caption(ui, "version %s" % mcrfpy.__version__, (0, 44), 16, DIM)
        version.x = WIDTH - 32 - version.w
        self._caption(ui, "Recipes from the documentation and interactive demos. "
                          "Each one is a script you can open, run and change.",
                      (34, 82), 14, DIM)

        top, row_h = 116, 30
        rows = max([len(self.categories)] + [len(self.items(c)) for c in self.categories])
        panel_h = 16 + rows * row_h

        # Categories, left.
        cat_w = 260
        self.category_panel = mcrfpy.Frame(pos=(32, top), size=(cat_w, panel_h), fill_color=PANEL,
                                           outline_color=OUTLINE, outline=2)
        ui.append(self.category_panel)
        self.category_rows = []
        for i, category in enumerate(self.categories):
            row = mcrfpy.Frame(pos=(6, 8 + i * row_h), size=(cat_w - 12, row_h - 2),
                               fill_color=ROW_NONE)
            label = self._caption(row.children, category, (10, 5), 15, TEXT)
            count = self._caption(row.children, str(len(self.items(category))), (0, 6), 13, DIM)
            count.x = cat_w - 12 - 10 - count.w
            row.on_click = self._category_click(i)
            self.category_panel.children.append(row)
            self.category_rows.append((row, label))

        # Entries of the selected category, right: one list per category, one visible.
        list_x = 32 + cat_w + 16
        list_w = WIDTH - 32 - list_x
        self.entry_panel = mcrfpy.Frame(pos=(list_x, top), size=(list_w, panel_h), fill_color=PANEL,
                                        outline_color=FOCUS, outline=2)
        ui.append(self.entry_panel)
        self.entry_lists, self.entry_rows = [], []
        for category in self.categories:
            holder = mcrfpy.Frame(pos=(0, 0), size=(list_w, panel_h), fill_color=ROW_NONE)
            rows_here = []
            for j, entry in enumerate(self.items(category)):
                row = mcrfpy.Frame(pos=(6, 8 + j * row_h), size=(list_w - 12, row_h - 2),
                                   fill_color=ROW_NONE)
                label = self._caption(row.children, entry.title, (10, 5), 15, TEXT)
                name = self._caption(row.children, entry.name + ".py", (0, 7), 12, DIM)
                name.x = list_w - 12 - 10 - name.w
                row.on_click = self._entry_click(category, j, row)
                holder.children.append(row)
                rows_here.append((row, label))
            self.entry_panel.children.append(holder)
            self.entry_lists.append(holder)
            self.entry_rows.append(rows_here)

        # "Run your own game" (from the welcome screen this menu replaced), or the last error.
        info_y = top + panel_h + 14
        self.info_panel = mcrfpy.Frame(pos=(32, info_y), size=(WIDTH - 64, 98), fill_color=PANEL,
                                       outline_color=OUTLINE, outline=2)
        ui.append(self.info_panel)
        self.info_lines = [self._caption(self.info_panel.children, "", (14, 10 + i * 20), 14, TEXT)
                           for i in range(4)]

        keys = "Up/Down: choose    Left/Right or Tab: category    Enter or click: run"
        if not WEB:   # a web page has no window to close
            keys += "    Esc: quit"
        self.footer = self._caption(ui, keys, (0, HEIGHT - 30), 14, DIM)
        self.footer.x = (WIDTH - self.footer.w) / 2

        self.menu.on_key = self._menu_key
        self._show_info()
        self._refresh()

    HINTS = (
        ("Make your own game", ACCENT),
        ("Run a script:           mcrogueface path/to/game.py", TEXT),
        ("Start a game project:   mcrogueface -m mcrf_project init my-game", TEXT),
        ("Tutorials, the cookbook and the API reference:   https://mcrogueface.github.io/", DIM),
    )

    def _show_info(self):
        if self.last_error is None:
            lines = self.HINTS
            self.info_panel.outline_color = OUTLINE
        else:
            text = [l for l in self.last_error.splitlines() if l.strip()]
            head, tail = text[0], text[1:]
            shown = [(head, ERROR)] + [(l, TEXT) for l in tail[-2:]]
            shown += [("", TEXT)] * (3 - len(shown)) + [("The full traceback is on stderr.", DIM)]
            lines = shown
            self.info_panel.outline_color = ERROR
        for caption, (text, color) in zip(self.info_lines, lines):
            caption.text = text[:118]
            caption.fill_color = color

    def _refresh(self):
        for i, (row, label) in enumerate(self.category_rows):
            chosen = i == self.selected_category
            row.fill_color = ROW_SELECTED if chosen else ROW_NONE
            label.fill_color = ACCENT if chosen else TEXT
        for i, holder in enumerate(self.entry_lists):
            holder.visible = i == self.selected_category
        category = self.categories[self.selected_category]
        for j, (row, label) in enumerate(self.entry_rows[self.selected_category]):
            chosen = j == self.selected_item[category]
            row.fill_color = ROW_SELECTED if chosen else ROW_NONE
            label.fill_color = ACCENT if chosen else TEXT

    def select(self, category, item=None):
        """Select a category (by index or name) and, optionally, one of its entries."""
        if isinstance(category, str):
            category = self.categories.index(category)
        self.selected_category = category % len(self.categories)
        name = self.categories[self.selected_category]
        if item is not None:
            self.selected_item[name] = item % len(self.items(name))
        self._refresh()

    def _category_click(self, index):
        def on_click(pos, button, action):
            if button == mcrfpy.MouseButton.LEFT and action == mcrfpy.InputState.PRESSED:
                self.select(index)
        return on_click

    def _entry_click(self, category, index, row):
        def on_click(pos, button, action):
            if button != mcrfpy.MouseButton.LEFT:
                return
            if action == mcrfpy.InputState.PRESSED:
                self.select(category, index)
            elif action == mcrfpy.InputState.RELEASED:
                # The press captured the mouse (#590): run only if it was released on the row.
                origin = row.global_position
                if (origin.x <= pos.x < origin.x + row.w and origin.y <= pos.y < origin.y + row.h
                        and self.session is None and self.selected is self.items(category)[index]):
                    self.launch(self.selected)
        return on_click

    def _menu_key(self, key, action):
        if self.session is not None:
            # An entry is starting behind a scene transition: the menu is still current.
            if key == mcrfpy.Key.ESCAPE and action == mcrfpy.InputState.PRESSED:
                self.back()
            return
        if action == mcrfpy.InputState.RELEASED:
            return
        K = mcrfpy.Key
        category = self.categories[self.selected_category]
        count = len(self.items(category))
        if key in (K.UP, K.W):
            self.select(self.selected_category, self.selected_item[category] - 1)
        elif key in (K.DOWN, K.S):
            self.select(self.selected_category, self.selected_item[category] + 1)
        elif key in (K.LEFT, K.A):
            self.select(self.selected_category - 1)
        elif key in (K.RIGHT, K.D, K.TAB):
            self.select(self.selected_category + 1)
        elif key == K.HOME:
            self.select(self.selected_category, 0)
        elif key == K.END:
            self.select(self.selected_category, count - 1)
        elif action != mcrfpy.InputState.PRESSED:
            return   # the keys below act once per press, not on auto-repeat (#549)
        elif key in (K.ENTER, K.SPACE):
            self.launch(self.selected)
        elif key == K.ESCAPE and not WEB:
            ENGINE_EXIT()

    def activate(self):
        mcrfpy.current_scene = self.menu

    # ---- the bar shown over a running entry ----------------------------------------

    def _build_bar(self):
        self.bar = mcrfpy.Frame(pos=(0, HEIGHT - BAR_HEIGHT), size=(WIDTH, BAR_HEIGHT),
                                fill_color=(10, 10, 16, 235), outline_color=OUTLINE, outline=1)
        self.bar.z_index = 1000000
        self.bar_back = mcrfpy.Caption(text="< Esc: back", pos=(8, 4), font_size=14, fill_color=ACCENT)
        self.bar_text = mcrfpy.Caption(text="", pos=(130, 4), font_size=14, fill_color=TEXT)
        self.bar_hide = mcrfpy.Caption(text="F1: hide", pos=(0, 6), font_size=12, fill_color=DIM)
        for caption in (self.bar_back, self.bar_text, self.bar_hide):
            self.bar.children.append(caption)

        def on_click(pos, button, action):
            # On release: the press captured the mouse for the bar (#590).
            if button == mcrfpy.MouseButton.LEFT and action == mcrfpy.InputState.RELEASED:
                self.back()
        self.bar.on_click = on_click

    def _place_bar(self):
        """Lay the bar along the bottom of the game area, whatever its size is now."""
        width, height = mcrfpy.window.game_resolution
        self.bar.x, self.bar.y = 0, height - BAR_HEIGHT
        self.bar.w = width
        self.bar_hide.x = width - 8 - self.bar_hide.w

    # ---- running an entry --------------------------------------------------------------

    @property
    def running(self):
        """The entry that is running, or None in the menu."""
        return self.session.entry if self.session is not None else None

    def launch(self, entry):
        """Run `entry`. True if it is running; False if it failed (see last_error)."""
        if self.session is not None:
            raise RuntimeError("%r is still running" % self.session.entry)
        self._release_finished()
        self.last_error = None
        self._show_info()
        session = self.session = Session(entry)
        # An exception in one of the entry's callbacks must not end the launcher (the
        # engine's default, #569): it is printed, which reaches the hook below.
        mcrfpy.config.exit_on_exception = False
        sys.excepthook = self._callback_raised
        # The entry's own "quit" (the tutorial's Esc, a menu's Quit item) ends the entry.
        sys.exit = self._entry_sys_exit
        mcrfpy.exit = self._entry_exit
        self.bar_text.text = "%s    %s" % (entry.title, entry.source)
        self.bar.visible = True
        try:
            with open(entry.path, encoding="utf-8") as f:
                code = compile(f.read(), entry.path, "exec")
            exec(code, session.namespace)
        except (SystemExit, EntryExit) as e:
            code = e.args[0] if e.args and e.args[0] is not None else ""
            self._fail("%s called sys.exit(%s) while starting" % (entry.title, code))
            return False
        except Exception:
            traceback.print_exc()
            self._fail("%s raised an exception:\n%s" % (entry.title, traceback.format_exc()))
            return False
        self._follow_scene()
        return True

    def _entry_sys_exit(self, code=None):
        raise EntryExit(code)

    def _entry_exit(self):
        if self.session is not None:
            self.session.quit = True   # not here: the caller is one of the entry's callbacks

    def _callback_raised(self, exc_type, value, tb):
        """sys.excepthook while an entry runs: the engine printing a callback's exception."""
        if issubclass(exc_type, EntryExit):
            self._entry_exit()
            return
        text = "".join(traceback.format_exception(exc_type, value, tb))
        sys.stderr.write(text)
        if self.session is not None and self.session.error is None:
            # Not here: this runs inside the engine's callback dispatch. On the next tick.
            self.session.error = "%s raised an exception in a callback:\n%s" % (
                self.session.entry.title, text)

    def _key_handler(self, inner):
        def on_key(key, action):
            if key == mcrfpy.Key.ESCAPE:
                if action == mcrfpy.InputState.PRESSED:
                    self.back()
                return
            if key == mcrfpy.Key.F1:
                if action == mcrfpy.InputState.PRESSED:
                    self.bar.visible = not self.bar.visible
                return
            if inner is not None:
                try:
                    inner(key, action)
                except (SystemExit, EntryExit):
                    self.back()   # the entry's own "quit": here that is the way back
        return on_key

    def _follow_scene(self):
        """Put the Esc handler and the bar on whatever scene the entry has made current."""
        session = self.session
        scene = mcrfpy.current_scene
        if scene is None or scene is self.menu:
            return
        if scene is not session.scene:
            session.scene = scene
            session.key_handler = None
            scene.children.append(self.bar)   # a drawable has one parent: this moves it
        if session.key_handler is None or scene.on_key is not session.key_handler:
            session.key_handler = self._key_handler(scene.on_key)
            scene.on_key = session.key_handler
        self._place_bar()

    def _tick(self, timer, runtime):
        self._release_finished()
        session = self.session
        if session is None:
            return
        if session.error is not None:
            self._fail(session.error)
            return
        if session.quit:
            self.back()
            return
        if session.started_ms is None:
            session.started_ms = runtime
        self._follow_scene()
        if session.scene is None:
            allowed = mcrfpy.default_transition_duration * 1000 + ACTIVATE_GRACE_MS
            if runtime - session.started_ms > allowed:
                message = "%s did not make a scene current" % session.entry.title
                print(message, file=sys.stderr)
                self._fail(message)

    def _fail(self, message):
        self.back()
        self.last_error = message
        self._show_info()

    def back(self):
        """Stop the running entry and return to the menu."""
        session = self.session
        if session is None:
            return
        self.session = None
        for timer in mcrfpy.timers:
            if not _same(timer, session.timers):
                timer.stop()
        for animation in mcrfpy.animations:
            animation.stop()
        for source in held_audio(session.namespace):
            source.stop()
        session.state.restore()
        sys.exit, mcrfpy.exit = SYS_EXIT, ENGINE_EXIT
        if self.bar.parent is not None:
            self.bar.parent.children.remove(self.bar)
        if not self.menu.registered:
            self.menu.register()   # an entry made a scene with the menu's name
        mcrfpy.current_scene = self.menu
        for scene in mcrfpy.scenes:
            if not _same(scene, session.scenes):
                scene.unregister()
        if not self.watchdog.active:
            self.watchdog.restart()   # an entry stopped every timer
        # back() may be running inside one of the entry's own callbacks (its key handler):
        # its objects are released later, from the menu.
        self._finished.append(session)

    def _release_finished(self):
        if self._finished:
            self._finished.clear()
            gc.collect()


launcher = None


def main():
    """Build the launcher and show its menu. The default game's whole job."""
    global launcher
    if launcher is not None:
        launcher.back()            # run again (the web build's reset): end what was running
    launcher = Launcher()
    launcher.activate()
    return launcher
