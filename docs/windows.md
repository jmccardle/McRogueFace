# Windows: styles, position and what the platform can do

`mcrfpy.window` is the game's window. Besides its size, title and scaling, it has the styles a
desktop pet, an overlay or a launcher needs: no border, always on top, no taskbar entry, no
focus, a place on the desktop, and transparency. `mcrfpy.capabilities` says which of them this
platform honours, now.

Every code block below is a recipe that `tests/integration/windows_guide_recipes_test.py` runs.

## Ask first: `mcrfpy.capabilities`

A window style is a request to the window system, and not every window system can carry it
out: X11 keeps a window on top only through a window manager, shows transparency only through a
compositing manager, native Wayland cannot place a window at all, and the web build has no
window of its own. Asking for a style the platform cannot honour raises `RuntimeError`; the
message is exactly `mcrfpy.capabilities.why(name)`, one sentence that names the capability and
the reason.

<!-- recipe: ask_first -->
```python
caps = mcrfpy.capabilities

def try_style(attribute, capability, value=True):
    """Set a window style if the platform honours it; say why not otherwise."""
    if getattr(caps, capability):
        setattr(mcrfpy.window, attribute, value)
        return ""
    return caps.why(capability)

note = try_style("always_on_top", "window_always_on_top")
```

`caps.report()` is the whole table as text, the same text `mcrogueface --capabilities` prints
(that flag reports what a windowed run on this host would get, then exits). The values are
live: start a compositing manager and `window_transparent` becomes True without a restart.

Besides the booleans, `caps.platform` (`"linux"`, `"windows"`, `"macos"`, `"web"`),
`caps.backend` (`"sdl3"` or `"null"`), `caps.video_driver` (`"x11"`, `"wayland"`,
`"windows"`, `"cocoa"`, `"emscripten"`, or `None` with no window system) and `caps.renderer`
(the GL context, or `None` with no rasterizer) describe the run. Some capabilities are not
built yet in this version: `window_click_through` (#784), `multiple_windows`,
`global_hotkey` and `global_hotkey_release` are False with the reason "not built yet".

**Threads.** The answers ask the window system, so they are given on the engine's main thread.
A thread inside `with mcrfpy.lock():` gets them (the main thread answers for it); any other
thread gets a `RuntimeError` naming `mcrfpy.lock()`. The same holds for every window style and
`mouse.desktop_pos`: setting `skip_taskbar` from a thread re-creates the window on the main
thread.

**Headless** (`--headless`), every `window_*` capability is False ("the run is headless"), and
the styles are only stored: setting one never raises, and reading it gives back what was set.
A script can set up its window the same way headless and windowed.

## Styles

| Property | Default | Capability | Notes |
|---|---|---|---|
| `borderless` | False | `window_borderless` | no border or title bar |
| `transparent` | False | `window_transparent` | the desktop shows through the window's transparent pixels |
| `always_on_top` | False | `window_always_on_top` | stays above other windows |
| `skip_taskbar` | False | `window_skip_taskbar` | a utility window: no taskbar entry, no alt-tab |
| `focusable` | True | `window_unfocusable` (for False) | False: a click does not take the keyboard focus |
| `pos` | where the system puts it | `window_position` | top-left corner, desktop coordinates |
| `work_area` | read-only | | `(x, y, w, h)` of the display without panels; None headless |
| `visible` | True | | see below |

The getters read back what the window system did, not what was asked.

`w.center()` centres the window in `work_area`, the usable area of the display it is on
(needs `window_position`, like `pos`).

<!-- recipe: pet_window -->
```python
w = mcrfpy.window
w.resolution = (256, 256)
w.game_resolution = (256, 256)
w.borderless = True
for attribute, capability in (("always_on_top", "window_always_on_top"),
                              ("skip_taskbar", "window_skip_taskbar")):
    if getattr(mcrfpy.capabilities, capability):
        setattr(w, attribute, True)
if mcrfpy.capabilities.window_position and w.work_area:
    x, y, width, height = w.work_area
    w.pos = (x + width - 256 - 16, y + height - 256 - 16)   # bottom-right corner
```

`skip_taskbar`, and `transparent` everywhere but X11, can be set by the window system only when
it creates a window, so changing them re-creates the native window in place: size, position,
title, fullscreen, vsync, frame limit and the drawing context are kept. Before the first frame
that is invisible (see below); afterwards the window disappears and reappears once.

**Transparency.** On X11 every McRogueFace window uses the 32-bit visual, so `transparent` is
a switch there. An opaque window (the default) is cleared to opaque black and marked opaque to
the compositor (`_NET_WM_OPAQUE_REGION`), so it costs nothing next to an ordinary window. The
environment variable `MCRF_X11_VISUAL=default` keeps SDL's own 24-bit visual instead, for
diagnosing a driver; transparency is then reported absent.

A transparent window's frame starts from nothing, `(0, 0, 0, 0)`, instead of black, and the
desktop shows through whatever the scene leaves clear or translucent: the letterbox bars, a
Frame with `fill_color=(20, 30, 60, 160)`, the edges of text, a sprite's clear texels, a
`Viewport3D` whose `bg_color` has alpha, a scene transition. Nothing else changes in how you
draw: every drawable, cache, opacity group, shader composite and transition already works in
premultiplied alpha, so the window holds premultiplied RGBA, which is what compositors expect.
Snippet 540 (`tests/snippets/540_window_transparent.py`) is a whole example; it asks with
`try`/`except RuntimeError`, so without a compositor it prints why and stays opaque. The cookbook
launcher's Desktop demos (`scripts/cookbook/demos/demo_transparent_window.py`, a draggable
floating window, and `demo_tray_icon.py`, a tray menu that drives the window) are both
interactive versions of this page.

Two things to know:

* **Screenshots hold straight alpha.** `automation.screenshot()`, `Window.screenshot()` and
  `--screenshot` of a transparent window save the frame's alpha as the image's alpha and its
  colour unpremultiplied, `round(255 * c / a)` (0 where `a` is 0), which is what PNG viewers
  and image editors expect. An opaque window's screenshot is unchanged (alpha 255 everywhere).
  Headless, `transparent` is only kept, but the frame and its screenshots follow it all the same.
* **Changing `transparent` during a scene transition.** A transition draws both scenes once,
  when it starts, over the clear the window had then. Made opaque mid-transition, the window shows
  those snapshots correctly over black. Made transparent mid-transition, it shows them as drawn,
  over black: opaque during a slide (black where the scenes were clear), partly see-through
  during a fade, until the transition ends; the next frame is transparent.
* **Shaders.** A shader on a `Frame` or `Sprite` is composited as premultiplied colour (see
  `docs/shaders.md`). One that writes straight alpha, `mcrf_out = vec4(colour, 0.5)` where
  `colour` was not multiplied by 0.5, looks right on an opaque window and too bright where it is
  translucent on a transparent one; multiply the colour by the alpha you write.

The compositor decides what you see. On Windows a transparent window is DWM's blur-behind with
an empty region (per-pixel alpha; not tested automatically, as Wine has no DWM); on X11 a compositing manager
(picom, a desktop's own) must be running, and `mcrfpy.capabilities.window_transparent` says
whether one is.

**Clicks.** Transparency is only visual: a transparent window still takes every click inside its
rectangle, over transparent pixels too, as an opaque window does. Clicks on an empty spot reach
your handlers (or nothing), never the application behind. Clicks that pass through to the
desktop (`window_click_through`) are not built in this version (#784).

## Shown at the first frame

A window is created hidden and shown when its first frame is presented, so the changes a
startup script makes (size, styles, position, the scene) never flash on screen.
`visible` is True before then: it means "shown at the first frame". `show()` (or
`visible = True`) shows the window at once; `hide()` (or `visible = False`) hides it, and it
stays hidden through its first frame until shown.

**Before the window is first shown**, what the getters read is what was asked: a window
system answers some requests (fullscreen, a window manager's state) only for a window on
screen. `fullscreen = True` asked before then is carried out when the window is first shown;
if the window system does not do it (X11 with no window manager), the window is shown windowed,
`fullscreen` reads False from then on, and one warning says so. A request refused outright
(the capability is False) raises at once, shown or not.

## Dragging a borderless window

A borderless window has no title bar to drag it by. `mcrfpy.mouse.desktop_pos` is the pointer
in desktop coordinates, the same coordinates as `Window.pos`, and it does not move when the
window does, so it is what a drag needs (`mouse.pos` is in game coordinates, which move with
the window). `desktop_pos` is None headless. It needs `capabilities.desktop_pointer`: native
Wayland reports the pointer only over the focused window, so there it raises `RuntimeError`
(the message is `why("desktop_pointer")`) rather than give a position that is not the desktop's.

<!-- recipe: drag -->
```python
grab = None

def on_click(pos, button, action):
    global grab
    if button != mcrfpy.MouseButton.LEFT:
        return False
    if action == mcrfpy.InputState.PRESSED:
        grab = mcrfpy.mouse.desktop_pos - mcrfpy.window.pos
    else:
        grab = None
    return True      # consumed: the press captures the mouse, so every move comes here

def on_move(pos):
    if grab is not None:
        mcrfpy.window.pos = mcrfpy.mouse.desktop_pos - grab

handle = mcrfpy.Frame(pos=(0, 0), size=(256, 24), fill_color=(60, 60, 90))
handle.on_click = on_click
handle.on_move = on_move
```

Positions are SDL window coordinates: on a high-density display they are points, not pixels.

## A tray icon

`mcrfpy.Tray(icon=, tooltip='')` puts an icon in the system tray (the notification area on
Windows, AppIndicator on Linux) with a menu: `tray.add(label, on_click=None, checked=None,
enabled=True)` adds an entry and returns it (a `TrayEntry`, whose `label`, `enabled` and, for
a checkbox (`checked=True` or `False`), `checked` can be read and written),
`tray.add_separator()` a line, and `tray.add_submenu(label)` a `TrayMenu` with the same three
methods. The icon is a `Texture` or an image file's path. `on_click(entry)` runs after the
frame's input, as every input callback does; a checkbox is already toggled when it runs, and
a callback that raises fails the run as any callback does. `tray.close()` removes the icon
(closing it twice is fine), and every property of a closed tray raises `RuntimeError`. Open
trays are in `mcrfpy.trays`; the engine keeps them, and their entries, until they are closed or
the run ends, which removes the icon. The cookbook launcher closes the trays an entry leaves.

Ask `caps.tray` first. It is False headless, on the null backend and the web, and on Linux
without the GTK 3 and AppIndicator libraries (`libgtk-3-0t64` and `libayatana-appindicator3-1`
on Debian 13 / Ubuntu 24.04: optional packages, loaded only when a game asks for a tray), and
`Tray()` then raises `RuntimeError` with `caps.why("tray")`. AppIndicator shows no tooltip:
on Linux `tooltip` is kept and warns once, and `caps.report()` says so on the `tray` line. On
GNOME the desktop shows tray icons only with an AppIndicator extension, which nothing can ask.
The tray is tested on Xvfb (`tests/integration/tray_test.py`, a hooks build: its menu is
clicked through a test hook) and made and closed under Wine; that the icon shows on a real
desktop is checked by hand.

## Platforms

| Feature | X11 | Windows | Wayland (native) | Headless | Web |
|---|---|---|---|---|---|
| borderless | yes | yes | yes | stored | raises |
| transparent | ARGB visual and a compositing manager | yes (re-creates the window) | per SDL, untested | stored | raises |
| always on top | a window manager that supports it | yes | raises | stored | raises |
| skip taskbar | a window manager that supports it | yes | per SDL, untested | stored | raises |
| not focusable | yes | yes | raises | stored | raises |
| position | yes | yes | raises | stored | raises |
| `mouse.desktop_pos` | yes | yes | raises | None | raises |
| shown at the first frame | yes | yes | yes | n/a | n/a |
| tray icon | GTK 3 and AppIndicator; no tooltip | yes | GTK 3 and AppIndicator; no tooltip | raises | raises |

Tested: X11 on Xvfb, with and without marco and picom
(`tests/integration/window_style_x11_test.py`, `window_style_wm_test.py`; a transparent
window's pixels and picom's composite over a backdrop: `window_alpha_x11_test.py`), headless
(`tests/unit/window_style_headless_test.py`; the frame's alpha through every drawing path:
`tests/unit/window_alpha_test.py`) and the null build. Windows: the properties under
Wine; real Windows and real compositors by hand. McRogueFace on Linux prefers X11 (XWayland on
a Wayland desktop); native Wayland is used only where there is no X server.
