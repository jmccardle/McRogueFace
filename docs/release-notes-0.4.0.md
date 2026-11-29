# McRogueFace 0.4.0 — release notes (in progress)

> Changes since the `0.3.6` tag.

## Breaking changes and upgrade notes

| Change | What to do |
|---|---|
| **Key auto-repeat is `InputState.REPEATED`, not another `PRESSED`** (#549). `on_key` receives `(key, PRESSED)` once when a key goes down, `(key, REPEATED)` for each auto-repeat while it is held, and `(key, RELEASED)` when it comes up. `InputState` gains `REPEATED = 2`. The engine tracks held keys from the event stream on every backend (SFML, SDL2/web, headless/automation) and forgets them on focus loss, so a key released while the window was unfocused is not reported as a repeat. The dev-tool hotkeys (console, scene explorer, profiler overlay) fire on the press only. In headless tests a second `automation.keyDown(k)` with no `keyUp(k)` in between is a repeat. | A handler that tests `action == InputState.PRESSED` (or `!= PRESSED: return`) no longer sees repeats: right for hotkeys and menus. Movement or text-editing handlers that relied on a held key repeating must also act on `REPEATED`, e.g. `if action == InputState.RELEASED: return`. The bundled tutorials, templates and the demo game were updated this way. Scene `on_click` and the other mouse callbacks never receive `REPEATED`. |
| **`HeightMap.dig_hill(target_height)` and `dig_bezier(start_height, end_height)` are floor heights** (#553). Every cell within the radius that is above the height is lowered to it, giving a flat-bottomed pit or channel; cells at or below it are untouched, never raised. They used to pass libtcod's signed hill amplitude through, so a positive height did nothing to higher terrain (and raised lower terrain). | Pass the height the floor should be at. Code that relied on a positive height raising terrain should use `add_hill`, or dig into a map filled with 1.0 and `inverse()` it. |
