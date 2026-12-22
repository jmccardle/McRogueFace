# Shaders: custom fragment effects

A `mcrfpy.Shader` is a GPU fragment shader: a small program that decides the colour of every
pixel of a drawable. Assign one to `drawable.shader` on a `Frame`, `Sprite`, `Caption` or
`Grid` to grey it out, tint it, ripple it or fade it. Shaders are written in **one dialect on
every platform** (desktop and web): the engine's, described here (issue #731).

Every code block in this guide runs: `tests/integration/shaders_guide_recipes_test.py`
executes each one and checks what the text says by screenshot pixels.

| I want to | Read |
|---|---|
| write my first shader | section 1 |
| pass values from Python (a tint, a strength) | section 2 |
| know which way `mcrf_uv` points | section 3 |
| fade a shaded drawable with `opacity` | section 4 |
| port a shader written for McRogueFace 0.6 or earlier | section 5 |

Shaders compile on the GPU, so `Shader()` needs a display, as any drawing does (#451): under
`--headless` without one it raises `RuntimeError`, and a test that uses shaders runs under Xvfb.

---

## 1. The dialect

You write `main()` and assign the pixel's colour to `mcrf_out`. The engine puts these
declarations in front of your source:

```glsl
uniform sampler2D mcrf_texture;   // the drawable as drawn (its content, before the shader)
in vec2 mcrf_uv;                  // where this pixel is in it, 0..1 (section 3)
in vec4 mcrf_color;               // (o, o, o, o) for the drawable's opacity o (section 4)
out vec4 mcrf_out;                // the result
```

- Read the drawable with `texture(mcrf_texture, mcrf_uv)`.
- Names starting with `mcrf_` are reserved for the engine.
- Write no `#version` line: the engine chooses it. The language is the **common subset of
  GLSL 3.30 and GLSL ES 3.00**; a feature only one of them has may compile on desktop and fail
  on web with the browser's message. To check a shader against the web's GL without a
  browser, run the desktop engine with `MCRF_GL=es` (OpenGL ES 3.0).
- Fragment shaders only: there is no vertex stage to write.
- A source that does not compile raises `ValueError("Shader compilation failed: <log>")` with
  the driver's log. Its line numbers are those of your source.

<!-- recipe: first_shader -->
```python
import mcrfpy

scene = mcrfpy.Scene("shaders")
scene.activate()
panel = mcrfpy.Frame(pos=(20, 20), size=(200, 100), fill_color=(255, 0, 0))
panel.shader = mcrfpy.Shader("""
void main() {
    vec4 c = texture(mcrf_texture, mcrf_uv);
    float grey = dot(c.rgb, vec3(0.299, 0.587, 0.114));
    mcrf_out = vec4(vec3(grey), c.a) * mcrf_color;
}
""")
scene.children.append(panel)
```

The red panel draws grey (76, 76, 76): red's share of the brightness.

## 2. Uniforms

A `uniform` you declare is set from Python. `shader.set_uniform(name, value)` is the default
for every drawable using that shader; `drawable.uniforms[name] = value` overrides it for one
drawable. A value is a float or a tuple of 2 to 4 floats (`vec2` to `vec4`); `PropertyBinding`
and `CallableBinding` compute it at every draw.

The engine also provides these, by name; declare the ones you use:

| Uniform | Type | Value |
|---|---|---|
| `time` | `float` | seconds since the engine started |
| `delta_time` | `float` | seconds since the last frame |
| `resolution` | `vec2` | the size in pixels of the texture being drawn |
| `mouse` | `vec2` | the pointer in game coordinates (top-left origin, y down; `mcrfpy.Mouse.pos`) |

A shader that changes over time (it reads `time`) is made with `Shader(source, dynamic=True)`,
so that a cached parent redraws it every frame.

<!-- recipe: uniforms -->
```python
import mcrfpy

scene = mcrfpy.Scene("tints")
scene.activate()
tint = mcrfpy.Shader("""
uniform vec3 tint;
void main() {
    vec4 c = texture(mcrf_texture, mcrf_uv);
    mcrf_out = vec4(c.rgb * tint, c.a) * mcrf_color;
}
""")
tint.set_uniform("tint", (1.0, 1.0, 0.0))        # every user: yellow
left = mcrfpy.Frame(pos=(20, 20), size=(100, 100), fill_color=(255, 255, 255))
right = mcrfpy.Frame(pos=(140, 20), size=(100, 100), fill_color=(255, 255, 255))
left.shader = right.shader = tint
right.uniforms["tint"] = (0.0, 1.0, 1.0)         # this one: cyan
scene.children.extend([left, right])
```

The left panel draws yellow, the right one cyan.

## 3. Which way is `mcrf_uv`?

`mcrf_uv` runs from 0 to 1 across the drawable: **x from left to right, y from the bottom
(0) to the top (1)**. That is the same way up as GLSL's own pixel position, `gl_FragCoord`,
and the opposite of the engine's coordinates (where y grows downwards). One step of one pixel
is `1.0 / resolution`.

<!-- recipe: uv -->
```python
import mcrfpy

scene = mcrfpy.Scene("uv")
scene.activate()
ramp = mcrfpy.Frame(pos=(20, 20), size=(200, 100))
ramp.shader = mcrfpy.Shader("""
void main() {
    mcrf_out = vec4(mcrf_uv.x, mcrf_uv.y, 0.0, 1.0);
}
""")
scene.children.append(ramp)
```

The panel is green along its top edge, red along its right edge, yellow in the top-right
corner and black in the bottom-left one.

## 4. Opacity and alpha

`mcrf_texture` holds **premultiplied** colour (rgb already multiplied by alpha). `mcrf_color`
is `(o, o, o, o)` for the drawable's `opacity` o, and the shader returns premultiplied colour,
which the engine composites once (#563). So:

- multiply by `mcrf_color` to apply `opacity`; a shader that ignores it draws at full opacity;
- to fade inside the shader, scale all four channels (`c *= k`), not `c.a` alone: lowering only
  alpha makes the colour additive.
- on a transparent window (#732, `docs/windows.md`) the alpha you write reaches the desktop: a
  shader that writes straight alpha (colour not multiplied by its alpha) looks right on an opaque
  window and too bright where it is translucent on a transparent one. Colour with alpha 0 (an
  additive glow, `vec4(c, 0.0)`) is added by the compositor, but a screenshot, which is straight
  alpha, saves alpha-0 pixels as `(0, 0, 0, 0)`.

<!-- recipe: opacity -->
```python
import mcrfpy

scene = mcrfpy.Scene("fade")
scene.activate()
scene.children.append(mcrfpy.Frame(pos=(0, 0), size=(260, 140), fill_color=(0, 0, 255)))
pass_through = mcrfpy.Shader("""
void main() {
    mcrf_out = texture(mcrf_texture, mcrf_uv) * mcrf_color;
}
""")
ghost = mcrfpy.Frame(pos=(20, 20), size=(100, 100), fill_color=(255, 255, 255))
ghost.shader = pass_through
ghost.opacity = 0.5
scene.children.append(ghost)
```

The white panel draws half over the blue background, (127, 127, 255), exactly as it would
with no shader.

## 5. Porting a shader from 0.6 and earlier

Through 0.6 the desktop build used GLSL 1.20's built-in names and the web build another set.
Both are gone, and nothing old is translated. The old desktop names (the first six rows) are
refused with a `ValueError` that names the first one found, its line and what to write
instead; mentions in comments are ignored. The old web names are simply not declared any
more, so the driver reports them as unknown.

| Old | Now |
|---|---|
| `uniform sampler2D texture;` | remove it (the engine declares `mcrf_texture`) |
| `texture2D(texture, gl_TexCoord[0].xy)` | `texture(mcrf_texture, mcrf_uv)` |
| `gl_TexCoord[0].xy` | `mcrf_uv` (the same values: it was already 1 at the top) |
| `gl_Color` | `mcrf_color` |
| `gl_FragColor = ...` | `mcrf_out = ...` |
| `#version ...` | remove it |
| web: `u_texture`, `v_texcoord`, `v_color`, `precision ...` | `mcrf_texture`, `mcrf_uv`, `mcrf_color`; no precision line is needed |

A mechanical port draws the same pixels as before.

<!-- recipe: old_dialect -->
```python
import mcrfpy

try:
    mcrfpy.Shader("void main() { gl_FragColor = vec4(1.0); }")
except ValueError as e:
    message = str(e)
print(message)
```

It prints `Shader(): 'gl_FragColor' (line 1) is from the old shader dialect; assign the result
to mcrf_out. See docs/shaders.md for the migration table.`
