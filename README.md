# McRogueFace
*Blame my wife for the name*

A Python-powered 2D game engine for creating roguelike games, built with C++ and SDL3.

* Core roguelike logic from libtcod: field of view, pathfinding
* Animate sprites with multiple frames. Smooth transitions for positions, sizes, zoom, and camera
* Simple GUI element system allows keyboard and mouse input, composition
* No compilation or installation necessary. The runtime is a full Python environment; "Zip And Ship"

📖 **[Full Documentation & Tutorials](https://mcrogueface.github.io/)** - Quickstart guide, API reference, and cookbook

## Quick Start

**Download** the [latest release](https://github.com/jmccardle/McRogueFace/releases/latest):
- **Windows**: `McRogueFace-*-Windows.zip`
- **Linux**: `McRogueFace-*-Linux.tar.gz`

Extract and run `mcrogueface` (or `mcrogueface.exe` on Windows) to get the **cookbook
launcher** (the engine's default `scripts/game.py`): a menu of recipes from the documentation
and interactive demos. Enter runs one, Esc comes back, and the bar under a running entry
names its file, which you can open, copy and change. Crypt of Sokoban, the game McRogueFace grew up
with, is now a separate game project, packaged with the engine like any other game.

The Linux package needs Debian 13 / Ubuntu 24.04 or newer (glibc 2.38+). It ships its own
Python, libtcod, SDL3 and SDL3_mixer; the rest comes from the system. The engine links only
FreeType among these; SDL loads the X11 and GL libraries when it starts the window, so they are
needed for a window (and for drawing headless on an X server). To start the engine:

```bash
sudo apt install libx11-6 libxext6 libxcursor1 libxi6 libxfixes3 libxrandr2 libgl1 \
    libfreetype6 libasound2t64
```

Some of Python's standard-library modules (sqlite3, ssl, readline, curses, dbm.gnu, uuid,
bz2, lzma, ctypes, ...) load extension modules that need more:

```bash
sudo apt install libsqlite3-0 libssl3t64 libffi8 libreadline8t64 libgdbm6t64 libncursesw6 \
    libuuid1 libbz2-1.0 liblzma5 libzstd1
```

SDL loads the window-system and sound libraries when it starts rather than linking them, and
plays through PipeWire or PulseAudio when one of them runs, else ALSA; native Wayland needs its
own libraries. McRogueFace uses X11 (XWayland on a Wayland desktop) and native Wayland only where
there is no X server; there a window cannot be placed (`Window.pos`), kept on top or made
unfocusable, and `mcrogueface --capabilities` says so. A desktop has these already; on a minimal system they are, recommended:

```bash
sudo apt install libpipewire-0.3-0t64 libpulse0 libwayland-client0 libwayland-cursor0 \
    libwayland-egl1 libxkbcommon0 libdecor-0-0 libegl1
```

A tray icon (`mcrfpy.Tray`) needs GTK 3 and AppIndicator, which SDL loads only when a game
makes one; without them `mcrfpy.Tray()` raises, naming these packages. Optional:

```bash
sudo apt install libgtk-3-0t64 libayatana-appindicator3-1
```

(A tray that was made may still not be shown: the desktop must host AppIndicator icons, and
GNOME does so only with an extension such as AppIndicator Support.)

The release gate installs exactly these on clean Debian 13 and Ubuntu 24.04 containers and
checks that every ELF in the package resolves its libraries, then runs `./mcrogueface`
directly: it boots the default game, plays a sound and checks that every library the engine
loaded, those SDL opens included, came from a listed package (the recommended ones are
installed last, and SDL must load the sound servers' libraries from them). Then the optional
ones: a tray must fail without them, naming them, and work with them, loading nothing but
the listed packages' libraries and the optional packages' dependencies. The gate cannot open the
tray's menu (no tray host shows one), so a library GTK loads only to lay a menu out (Pango's
fontconfig modules, say) is not checked.

### Your First Game

With no script on the command line, `mcrogueface` runs `scripts/game.py` from its working
directory. Where your game goes depends on how you installed the engine:

- **Release package**: replace `scripts/game.py` in the unpacked directory (it is two lines
  that start the cookbook launcher, which lives in `scripts/cookbook/`), then run
  `./mcrogueface`. Any recipe is a complete script: `./mcrogueface
  scripts/cookbook/recipes/057_fov_basic.py` runs it on its own.
- **Source build**: don't edit `build/scripts/`. Every relink copies `src/scripts/` over it,
  and your changes are lost. Keep your game in its own file and run it from the source root:
  `./build/mcrogueface path/to/game.py`. The script's directory is the first entry of
  `sys.path`, so `game.py` can import modules that sit next to it. Asset paths such as
  `assets/kenney_tinydungeon.png` are relative to the working directory, which is why you
  run it from a directory that has `assets/` (the source root, or `build/`).
- **Either, for a game you'll keep**: make a project. It holds your `scripts/` and `assets/`
  and packages them with the engine's runtime:

  ```bash
  mcrogueface -m mcrf_project init my-game   # scripts/game.py, assets/, mcrf.toml
  cd my-game
  mcrogueface -m mcrf_project run
  mcrogueface -m mcrf_project dist           # a zip/tarball of the game + engine runtime
  ```

  (`mcrogueface` here is the engine binary: the release's `./mcrogueface` or a source build's
  `build/mcrogueface`.)

#### Which engine a project needs

`engine-version` in the project's `mcrf.toml` says which engine the game needs. `init` writes
the version that made the project, as a minimum:

```toml
engine-version = ">=0.7.0"   # 0.7.0 or newer
# engine-version = "0.7.0"   # or: exactly 0.7.0
```

`run`, `deps`, `dist` and `info` stop before doing any work if the engine they selected does not
satisfy it. The error names that engine, its version and what selected it. For `dist --platform
windows` and `--platform web`, the engine checked is the one that ships: the Windows build, or
the source tree that is compiled. With no `engine-version`, any engine will do.

- **Choosing another engine:** pass `--engine DIR`, set `$MCROGUEFACE`, or run `mcrf_project`
  with the engine you want, which is the default. An exact version also picks its install, if
  there is one in `~/.local/share/mcrogueface/<version>/`. `info` shows which engine was
  selected and why. An engine you choose yourself must satisfy `engine-version` too.
- **Order:** `0.7.0-dev < 0.7.0-preview.1 < 0.7.0-preview.3 < 0.7.0-rc.1 < 0.7.0`.
- **Development builds:** `master` says `0.7.0-dev` for the whole 0.7.0 cycle, so that version
  does not say whether a build is older or newer than `0.7.0-preview.3`. Against
  `>=0.7.0-preview.3` (or any 0.7.0 pre-release) it is accepted with a warning. It does not
  satisfy `>=0.7.0`; working on `master`, write `>=0.7.0-dev`, which any 0.7.0 build satisfies.

A first `game.py`:

```python
import mcrfpy

# Create and activate a scene
scene = mcrfpy.Scene("game")
scene.activate()

# Load a sprite sheet
texture = mcrfpy.Texture("assets/kenney_tinydungeon.png", 16, 16)

# Create a tile grid
grid = mcrfpy.Grid(grid_size=(20, 15), texture=texture, pos=(50, 50), size=(640, 480))
grid.zoom = 2.0
scene.children.append(grid)

# Add a player entity
player = mcrfpy.Entity(grid_pos=(10, 7), texture=texture, sprite_index=84)
grid.entities.append(player)

# Handle keyboard input
def on_key(key, action):
    if action == mcrfpy.InputState.RELEASED:  # act on PRESSED and REPEATED: a held key keeps moving (#549)
        return
    x, y = int(player.cell_pos.x), int(player.cell_pos.y)
    if key == mcrfpy.Key.W: y -= 1
    elif key == mcrfpy.Key.S: y += 1
    elif key == mcrfpy.Key.A: x -= 1
    elif key == mcrfpy.Key.D: x += 1
    player.cell_pos = (x, y)

scene.on_key = on_key
```

Run it (`./mcrogueface` in a release, `./build/mcrogueface path/to/game.py` from the source
root) and you have a movable character!

### Visual Framework

- **Sprite**: Single image or sprite from a shared sheet
- **Caption**: Text rendering with fonts
- **Frame**: Container rectangle for composing UIs
- **Grid**: 2D tile array with zoom and camera control (`mcrfpy.Grid` is the drawable `GridView`; the map data lives in `mcrfpy.GridData`)
- **Entity**: Grid-based game object with sprite and pathfinding
- **Animation**: Interpolate any property over time with easing

## Building from Source

For most users, pre-built releases are available. If you need to build from source:

### Quick Build (with pre-built dependencies)

Download `build_deps.tar.gz` from the releases page, then:

```bash
git clone <repository-url> McRogueFace
cd McRogueFace
tar -xzf /path/to/build_deps.tar.gz
mkdir build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
make -j$(nproc)
```

### Full Build (compiling all dependencies)

```bash
git clone <repository-url> McRogueFace
cd McRogueFace
make deps   # builds SDL3, SDL3_mixer, libtcod-headless, CPython 3.15 and libghostty-vt (needs curl, xz)
make
# See BUILD_FROM_SOURCE.md for complete instructions
```

**[BUILD_FROM_SOURCE.md](BUILD_FROM_SOURCE.md)** - Complete build guide including:
- System dependency installation
- Compiling SDL3, Python and libtcod-headless from source
- Creating `build_deps` archives for distribution
- Troubleshooting common build issues

### System Requirements

- **Linux**: Debian 13 / Ubuntu 24.04 or newer for the binary package (glibc 2.38+); other distros should work when built from source
- **Windows**: Supported (see build guide for details)
- **macOS**: Untested

## Example: Main Menu with Buttons

```python
import mcrfpy

# Create a scene
scene = mcrfpy.Scene("menu")

# Add a background frame
bg = mcrfpy.Frame(pos=(0, 0), size=(1024, 768),
                  fill_color=mcrfpy.Color(20, 20, 40))
scene.children.append(bg)

# Add a title
title = mcrfpy.Caption(pos=(312, 100), text="My Roguelike",
                       fill_color=mcrfpy.Color(255, 255, 100))
title.font_size = 48
scene.children.append(title)

# Create a button
button = mcrfpy.Frame(pos=(362, 300), size=(300, 80),
                      fill_color=mcrfpy.Color(50, 150, 50))
button_text = mcrfpy.Caption(pos=(90, 25), text="Start Game")
button.children.append(button_text)

def on_click(pos, button, action):
    if button == mcrfpy.MouseButton.LEFT and action == mcrfpy.InputState.PRESSED:
        print("Game starting!")

button.on_click = on_click
scene.children.append(button)

scene.activate()
```

## Documentation

### 📚 Developer Documentation

For comprehensive documentation about systems, architecture, and development workflows:

**[Project Wiki](https://dev.ffwf.net/forgejo/john/McRogueFace/wiki)**

Key wiki pages:

- **[Home](https://dev.ffwf.net/forgejo/john/McRogueFace/wiki/Home)** - Documentation hub with multiple entry points
- **[Grid System](https://dev.ffwf.net/forgejo/john/McRogueFace/wiki/Grid-System)** - GridData / GridView / layers architecture
- **[Python Binding System](https://dev.ffwf.net/forgejo/john/McRogueFace/wiki/Python-Binding-System)** - C++/Python integration
- **[Performance and Profiling](https://dev.ffwf.net/forgejo/john/McRogueFace/wiki/Performance-and-Profiling)** - Optimization tools
- **[Adding Python Bindings](https://dev.ffwf.net/forgejo/john/McRogueFace/wiki/Adding-Python-Bindings)** - Step-by-step binding guide

### 📖 Development Guides

In the repository root:

- **[CLAUDE.md](CLAUDE.md)** - Build instructions, testing guidelines, common tasks
- **[ROADMAP.md](ROADMAP.md)** - Strategic vision and development phases
- **[docs/frame-lock.md](docs/frame-lock.md)** - Threading contract for off-main-thread access via `mcrfpy.lock()`
- **[docs/profiling.md](docs/profiling.md)** - Profiling the engine (`make profile`, callgrind, perf)
- **[docs/shaders.md](docs/shaders.md)** - Custom fragment shaders: the dialect, uniforms, porting

> **Note:** Running mcrfpy in a Python subinterpreter is unsupported in 1.x; `mcrfpy` uses multi-phase initialization and refuses to import in a subinterpreter. See [#220](https://dev.ffwf.net/forgejo/john/McRogueFace/issues/220).

## Build Requirements

- C++17 compiler (GCC 7+ or Clang 5+)
- CMake 3.14+
- Python 3.15 (embedded; built by `make deps`)
- SDL 3.4 and SDL_mixer 3.2 (pinned submodules, built by `make deps`); OpenGL 3.3 or OpenGL ES 3.0 at run time
- Zig 0.17.1, for libghostty-vt: downloaded by `make deps` on x86_64 and aarch64 Linux;
  elsewhere install it and set `ZIG=/path/to/zig`
- Linux, Windows or the web (Emscripten 5.0.0); macOS untested

See [BUILD_FROM_SOURCE.md](BUILD_FROM_SOURCE.md) for detailed compilation instructions.

## Project Structure

```
McRogueFace/
├── assets/        # The engine's assets: font, default texture, a sound, two sample models
├── build/         # Build output: this is what you distribute
│   ├── assets/    # (exactly the files cmake/engine_assets.txt lists)
│   ├── scripts/   # (copied from src/scripts/)
│   └── lib/       # Python stdlib and extension modules
├── docs/          # Generated HTML, markdown API docs
├── src/           # C++ engine source
│   └── scripts/   # default scripts/game.py, which starts the cookbook launcher (scripts/cookbook/)
├── stubs/         # .pyi type stubs for IDE integration
├── tests/         # Automated test suite
└── tools/         # Documentation generation scripts
```

If you are building McRogueFace to implement game logic or scene configuration in C++, you'll have to compile the project.

If you are writing a game in Python using McRogueFace, you don't need to compile anything: an
`mcrf_project` project packages your scripts and assets with the engine's runtime
(`mcrogueface -m mcrf_project dist`; see Your First Game above).

## Philosophy

- **C++ every frame, Python every tick**: All rendering data is handled in C++. Structure your UI and program animations in Python, and they are rendered without Python. All game logic can be written in Python.
- **No Compiling Required; Zip And Ship**: Implement your game objects with Python, zip up McRogueFace with your "game.py" to ship
- **Built-in Roguelike Support**: Dungeon generation, pathfinding, and field-of-view via libtcod 
- **Hands-Off Testing**: PyAutoGUI-inspired event generation framework. All McRogueFace interactions can be performed headlessly via script: for software testing or AI integration
- **Interactive Development**: Python REPL integration for live game debugging. Use `mcrogueface` like a Python interpreter

## Contributing

PRs will be considered! Please include explicit mention that your contribution is your own work and released under the MIT license in the pull request.

### Issue Tracking

The project uses [Forgejo Issues](https://dev.ffwf.net/forgejo/john/McRogueFace/issues) for task tracking and bug reports. Issues are organized with labels:

- **System labels** (grid, animation, python-binding, etc.) - identify which codebase area
- **Priority labels** (tier1-active, tier2-foundation, tier3-future) - development timeline
- **Type labels** (Major Feature, Minor Feature, Bugfix, etc.) - effort and scope

See [ROADMAP.md](ROADMAP.md) for the organized view of current work.

## License

This project is licensed under the MIT License; see [LICENSE.md](LICENSE.md). The licenses of
the third-party software it is built from and ships with are in
[THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md).

## Acknowledgments

- Developed for 7-Day Roguelike 2023, 2024, 2025, 2026 - here's to many more
- Built with [SDL](https://libsdl.org/), [libtcod](https://github.com/libtcod/libtcod), [libghostty-vt](https://github.com/ghostty-org/ghostty) (Ghostty's terminal emulator core, MIT), and Python. Its shape tessellation and text layout are ported from [SFML](https://www.sfml-dev.org/) 2.6, the engine's renderer through 0.6
- Inspired by David Churchill's COMP4300 game engine lectures
