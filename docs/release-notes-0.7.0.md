# McRogueFace 0.7.0 — release notes

> Changes since the `0.6.0` tag.

0.7.0 has one backend, SDL 3, for Linux, Windows and the web. The engine draws with its own
renderer on OpenGL 3.3 core, OpenGL ES 3.0 or WebGL 2, and plays audio through SDL_mixer 3.
SFML, OpenAL and the SDL2 web layer are gone. The backend change left pictures unchanged: 357 of
the 358 documentation screenshots were byte for byte those of the SFML backend it replaces, on
the core and on the ES context; the other, `110_version_info`, differs only in its caption,
which now names SDL3. Four more differ since, on purpose: aligned Captions now sit by their
font's line box (#792, #820, below), in `185`-`187` and `211`.

## Breaking changes and upgrade notes

| Change | What to do |
|---|---|
| **Shaders are written in one dialect** ([shaders.md](shaders.md), #731). The web takes the same source as the desktop. Old constructs raise `ValueError` naming the construct, its line and what to write instead; nothing is translated. | Port with the table below. A mechanical port draws the same pixels as before. |
| **Web keys are the letter on the key**, as the desktop's always were: on an AZERTY keyboard the key left of S is `Key.Q` on both. Position-based input is not offered. `Key` values are unchanged. | Nothing on the desktop. A web game that assumed key positions should read the letter. |
| **On Linux, no text while Ctrl or Alt is held** (SDL's X11 driver; #770): Alt+A no longer calls `on_text("a")`. | Handle chords in `on_key`. |
| **`mcrfpy.Window()` raises `RuntimeError`** where it raised `TypeError` (one window; a second is #732). `mcrfpy.current_scene` is `mcrfpy.window.scene`; read with no engine (after a quit on the web) it raises `RuntimeError` where it returned `None`. The setter's `TypeError` reads `Window.scene / current_scene must be a Scene or a scene name (str), not <type>`. | Code that caught `TypeError` from `Window()` catches `RuntimeError`. `mcrfpy.window` and `Window.get()` are unchanged. |
| **`Sound.pitch` must be within 0.01..100**; `ValueError` otherwise, NaN and inf included. | Clamp pitches before setting them. |
| **An OGG file with loop tags is refused** ("the file never ends", #772). | Strip the loop tags. |
| **Linux host packages changed.** Newly needed: `libxext6`, `libxi6`, `libxfixes3`, `libasound2t64`. No longer needed: `libopenal1`, `libvorbisfile3`, `libvorbisenc2`, `libudev1`, `libopengl0`. Full lists under Packages. `ALSOFT_DRIVERS` does nothing. | On a machine without sound use `--audio-off` or `SDL_AUDIO_DRIVER=dummy`. |
| **OpenGL 3.3 or OpenGL ES 3.0 is required.** 0.6 asked SFML for its default context, with no minimum version. | Nothing on current desktops; `MCRF_GL=es` forces ES 3.0. |
| **Children turn with their parent** (#812). A drawable's placement (`pos`, `origin`, `rotation`) applies to its whole subtree on every path: a rotated Frame's children turn with it about its `origin`, and are clicked, hovered and bounded where they are drawn. In 0.6 they stayed upright at the unrotated box's top-left unless `clip_children`, `cache_subtree` or a shader was on, so turning on one of those flags moved every child. | Nothing, if you rotated a container to turn its contents. **To keep something upright while its container turns, make it a sibling** and place it from the container (recipe below; [input.md](input.md) section 8). |
| **Grid children are pixel-scaled by `zoom`** (#812): a 32x32 child is 64x64 on screen at `zoom` 2, like an entity's sprite. In 0.6 its position followed the zoom but its size did not, and it was hit at the zoomed size. | UI that must keep its on-screen size goes in a sibling Frame, positioned with `overlay.to_local(marker.to_global((0, 0)))` ([grid-coordinate-spaces.md](grid-coordinate-spaces.md)). |
| **`Drawable.rotate_with_camera` is removed** (#812). It was stored and never read by any draw. | Delete it. |
| **Alignment places the drawn box** (#792, #820): an aligned drawable with an `origin` is no longer drawn shifted by `-origin`. An aligned Caption is placed by its font's line box (its `advance` wide, from `ascent` above the first baseline to `descent` below the last), not its `pos` or its ink, so a row of aligned labels shares a baseline whatever their letters; `bounds` is still the ink. An aligned drawable now realigns when its own size changes (a Caption's text, `font_size`, `outline` or `baseline`; a Sprite's `scale` or `texture`; `w` / `h`; a radius or thickness; animations too), where before only the parent's resize, `origin`, `align`, a margin or `realign()` did. | Drop any margin or offset you added to compensate, and any `realign()` you call after changing an aligned drawable. |
| **`global_bounds` is tight under turned parents** (#812): the box of the drawable's own shape through every ancestor, not the box of its box (which was up to twice the area). | Nothing; values under turned parents shrink to what is drawn. |
| **`ScrollView.scroll_to` and `content_size`** use what is drawn, through turned and offset ancestors and the child's `origin` (#812). | Nothing. |
| **Building:** `-DMCRF_SDL2=ON` is gone (`emcmake cmake ..` builds the web); `MCRF_BACKEND` is `sdl3` or `null`. The `-dev` package list changed ([BUILD_FROM_SOURCE.md](../BUILD_FROM_SOURCE.md)); the build host needs `libpipewire-0.3-dev` and `libspa-0.2-dev` among them. | Re-run `make deps` (it builds SDL 3 and SDL_mixer 3 from the pinned submodules). |

Shader migration, from `docs/shaders.md` section 5:

| Old | Now |
|---|---|
| `uniform sampler2D texture;` | remove it (the engine declares `mcrf_texture`) |
| `texture2D(texture, gl_TexCoord[0].xy)` | `texture(mcrf_texture, mcrf_uv)` |
| `gl_TexCoord[0].xy` | `mcrf_uv` (the same values: it was already 1 at the top) |
| `gl_Color` | `mcrf_color` |
| `gl_FragColor = ...` | `mcrf_out = ...` |
| `#version ...` | remove it |
| web: `u_texture`, `v_texcoord`, `v_color`, `precision ...` | `mcrf_texture`, `mcrf_uv`, `mcrf_color`; no precision line is needed |

Keeping a label upright while its container turns (from [input.md](input.md) section 8):

```python
dial = mcrfpy.Frame(pos=(200, 200), size=(120, 120))
dial.origin = (60, 60)                   # turns about its centre
label = mcrfpy.Caption(text="N", pos=(0, 0))
scene.children.extend([dial, label])     # siblings, not parent and child

def place_label():
    p = dial.to_global((60, 4))          # a point of the turned dial, in game coordinates
    label.pos = (p.x, p.y)

dial.rotation = 90
place_label()                            # again whenever the dial turns
```

For a group that should move together but not turn, put both in an unrotated holder Frame and
turn only the inner one. Particles are kept in their emitter's parent space, so they swing with a
turning parent; for world-space particles, make the emitter a sibling.

## New

- `Scene.update(dt)` (#823) is a documented base method (a no-op to override); the engine calls a subclass's once per frame, after timers and before animations, input and drawing ("Frame order" in [input.md](input.md)). Use it instead of a 16 ms `Timer` for per-frame logic.
- `layer.offset` (#701) on `ColorLayer`, `TileLayer` and `TerminalLayer`: where the layer is
  drawn, in grid cells (fractions allowed). Cell `(x, y)` of the layer draws at grid cell
  `(x + offset.x, y + offset.y)`; its data, `GridPoint` data and the grid's cell callbacks stay
  in their own cells. Layers have `animate()` for it: `layer.animate("offset", (4, 0), 1.0)`.
  Changing it repaints no cached chunk ([grid-coordinate-spaces.md](grid-coordinate-spaces.md)).
- `mcrfpy.metrics` (#822): every `get_metrics()` key as a live read-only property, same name,
  value and type (`mcrfpy.metrics.current_frame`, `.simulation_time_ms`, `.runtime`, ...), with
  no dict built per read. Each property's docstring gives its unit and whether it is live, the
  last frame's value or a running total. How long a key was held, in frames or simulated time:
  [input.md](input.md) section 7. `get_metrics()` is the same table in one dict.
- `Window.scene`, the window's scene; `mcrfpy.current_scene` is the same property.
- The web plays FLAC and MP3 as well as WAV and OGG, and `Music.duration` is the file's there.
- On the web, `vsync` is stored and has no effect (the browser presents in step with the
  display); `framerate_limit` paces frames whatever `vsync` says.
- The engine falls back to OpenGL ES 3.0 where 3.3 core is missing, with one warning;
  `MCRF_GL=core|es` forces one.
- SDL's Wayland driver is built in and used where there is no X server (X11 is preferred;
  `SDL_VIDEO_DRIVER` overrides). No test runs the engine on native Wayland yet.
- Audio through PipeWire or PulseAudio when one runs, else ALSA.
- A shader compile error on the web is a `ValueError` with the browser's log (#769).
- `make shots` renders every snippet on an OpenGL 3.3 core and an OpenGL ES 3.0 context and
  requires them byte-identical; `make test` runs the suite, then the shots.
- `make test-wasm-diff` compares every snippet in a web build with the desktop shots: a triage
  tool, not a gate (`tests/wasm/README.md`).

## Desktop presence (#732, first part)

McRogueFace can now make desktop pets, overlays and tray utilities as well as games. Guide:
[windows.md](windows.md).

- **Window styles** on `mcrfpy.window`: `borderless`, `transparent`, `always_on_top`,
  `skip_taskbar`, `focusable`, `pos` (desktop coordinates), `visible` / `show()` / `hide()`,
  and the read-only `work_area`. `mcrfpy.mouse.desktop_pos` is the pointer on the desktop. The
  getters read back what the window system did, not what was asked. A window is shown at its
  first frame, so styles set during startup never flash.
- **Transparent windows.** With `transparent`, the frame starts from `(0, 0, 0, 0)`, and every
  drawing path (frames, text, sprites, grids, shaders, render targets, 3D, scene transitions)
  keeps premultiplied alpha, so the compositor shows the desktop through it. On X11 a compositing
  manager must run; on Windows it is DWM's per-pixel alpha. A transparent window still takes
  every click inside its rectangle; clicks passing through to the desktop are #784. A screenshot
  of a transparent window keeps the alpha. Opaque windows are unchanged, byte for byte.
- **`mcrfpy.capabilities`** says what this build can do on this host, and why not:
  `caps.window_transparent`, `caps.tray`, ..., `caps.why(name)`, `caps.report()`, and
  `mcrogueface --capabilities` from a shell. A style or feature the host cannot provide raises
  with that reason; nothing is faked.
- **`mcrfpy.Tray`**: a system tray icon with a menu (entries, checkboxes, submenus, separators),
  whose clicks run as input callbacks. On Linux it needs the optional host packages below; on
  Linux the tray shows no tooltip.
- **`automation.*` take `window=`**, and `Window.screenshot()` captures its own window
  (groundwork for a second window, which is still to come).
- The cookbook launcher (the default game) has a **Desktop** section: a transparent window and a
  tray icon.

## Fixes

- A Frame drawn through a box-sized texture (`clip_children` with children, `cache_subtree`, a
  shader) cannot show a positive `outline`, which lies outside the box; the first such frame
  drawn now issues one `mcrfpy.RenderWarning` per run instead of dropping it silently (#812).

- A resized or fullscreen-toggled window keeps its style, vsync and frame limit, and
  `fullscreen` is stored rather than guessed from the window size (#757).
- `vsync` reads back False, with one warning, when the driver refuses the swap interval; it
  read back the request.
- On the web, `vsync` no longer replaces `framerate_limit` pacing.
- A slide transition right after a fade drew the outgoing scene with the fade's last alpha (half
  or wholly invisible).
- A release caused by focus loss (a key held when the window, or on the web the canvas, lost
  the focus; the mouse capture's release) is delivered with `mcrfpy.window.focused` already
  `False`, then `on_unfocus`; it read `True`, so a hold-to-act control could not tell it from
  the player letting go. Test `if action == RELEASED and not mcrfpy.window.focused` to cancel
  (#821, docs/input.md).

## Packages

- **Linux** (`McRogueFace-<v>-Linux.tar.gz`): `lib/` ships `libSDL3.so.0` and
  `libSDL3_mixer.so.0` with CPython and libtcod, and no longer SFML or libFLAC. Host packages:

  ```bash
  sudo apt install libx11-6 libxext6 libxcursor1 libxi6 libxfixes3 libxrandr2 libgl1 \
      libfreetype6 libasound2t64
  sudo apt install libsqlite3-0 libssl3t64 libffi8 libreadline8t64 libgdbm6t64 libncursesw6 \
      libuuid1 libbz2-1.0 liblzma5 libzstd1
  # recommended: the sound servers' clients and native Wayland
  sudo apt install libpipewire-0.3-0t64 libpulse0 libwayland-client0 libwayland-cursor0 \
      libwayland-egl1 libxkbcommon0 libdecor-0-0 libegl1
  ```

  Optional, only for `mcrfpy.Tray` (loaded when a game makes a tray; most desktops have them):

  ```bash
  sudo apt install libgtk-3-0t64 libayatana-appindicator3-1
  ```

  The binary no longer links libX11: SDL loads it (and Wayland where there is no X server) at
  run time. The packages to install are unchanged.

  The floor is unchanged: Debian 13 / Ubuntu 24.04 (glibc 2.38).
- **Windows** (`McRogueFace-<v>-Windows.zip`): `SDL3.dll` and `SDL3_mixer.dll`; no SFML DLLs,
  `openal32.dll` or libFLAC.
- **Web** (`McRogueFace-<v>-WASM.zip`): SDL 3 and SDL_mixer 3 linked statically, built from the
  same submodules (not Emscripten's ports).
- **Licences** (`THIRD_PARTY_LICENSES.md`): SDL 3 and SDL_mixer 3 (zlib), dr_flac and dr_mp3
  (public domain or MIT-0), stb_vorbis (MIT or public domain). OpenAL Soft, the one LGPL
  component, is gone, as are libFLAC, libogg, libvorbis and SDL2_mixer.
