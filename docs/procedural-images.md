# Procedural images

How to make a picture in code once and then draw it as cheaply as any sprite, instead of
rebuilding it every frame from many drawables. Three tools, each giving an ordinary `Texture`:

| Tool | Makes a texture from | Use it for |
|---|---|---|
| `Sprite(snapshot=frame)` | a Frame and its children, drawn once | shapes you can build out of drawables |
| `Texture.from_bytes(data, w, h, sw, sh)` | RGBA bytes you computed | per-pixel images: noise, gradients, masks |
| `Texture.composite(layers, sw, sh)` | other textures, stacked | layering parts (body, label, highlight) |

Every result works with the rest of the Texture API: `tinted(color)` and `hsl_shift(h, s, l)`
return recoloured copies, `pixels()` reads the bytes back, and any Sprite, Entity or TileLayer can
draw it. Making a texture needs a display (an X server or Wayland compositor; `xvfb-run` for a
headless run), as drawing does: with none, all three raise `RuntimeError`. Every code fence below
runs as written in
`tests/integration/procedural_images_guide_recipes_test.py` (#827).

A scene made of hundreds of small Frames pays for every one of them every frame, and each is a
separate object to keep in sync. Draw the shape once into a texture and the scene holds one Sprite
per object.

## One master, many colours: snapshot, then tinted

Build the shape once in white and greys, snapshot it, and make each variant with `tinted()`, which
multiplies every pixel by the colour: white becomes exactly that colour, grey a darker shade of it,
and transparent stays transparent.

<!-- recipe: snapshot_tinted -->
```python
# A bottle in white and grey. The snapshot is the Frame's own box, (0, 0) to its size,
# wherever the Frame sits: pos, origin and rotation do not change it.
bottle = mcrfpy.Frame(pos=(300, 200), size=(16, 24), fill_color=(0, 0, 0, 0))
bottle.children.append(mcrfpy.Frame(pos=(6, 0), size=(4, 6), fill_color="white"))    # neck
bottle.children.append(mcrfpy.Frame(pos=(2, 6), size=(12, 18), fill_color="white"))  # body
bottle.children.append(mcrfpy.Frame(pos=(4, 12), size=(8, 6), fill_color=(160, 160, 160)))  # label

master = mcrfpy.Sprite(snapshot=bottle).texture   # drawn once, now; a plain Texture

potions = {name: master.tinted(colour)
           for name, colour in [("healing", "red"), ("mana", "blue"), ("poison", "green")]}

shelf = mcrfpy.Scene("shelf")
for i, name in enumerate(potions):
    shelf.children.append(mcrfpy.Sprite(pos=(20 + 24 * i, 20), texture=potions[name]))
```

The snapshot is drawn when the Sprite is made: changing the Frame afterwards changes nothing, so
snapshot again to update. The picture is the Frame in its own coordinates: a child that reaches
past the Frame's box is cut at its edge, and a parent's placement does not matter either. The
Frame's look does: `opacity` makes a translucent texture, and a hidden Frame (`visible=False`) an
empty one. Only a Frame can be snapshotted (`TypeError` otherwise); put a Caption,
Sprite or anything else in a Frame first.

## Pixels you compute: Texture.from_bytes

`from_bytes` takes `width * height * 4` bytes of RGBA, row by row from the top, and the size of
one sprite cell (the whole image here, so it is sprite 0).

<!-- recipe: from_bytes -->
```python
size = 16
data = bytearray()
for y in range(size):
    for x in range(size):
        shade = 255 * (x + y) // (2 * (size - 1))        # a diagonal gradient
        data += bytes((shade, shade, 255, 255))
gradient = mcrfpy.Texture.from_bytes(bytes(data), size, size, size, size, name="gradient")
tile = mcrfpy.Sprite(pos=(0, 0), texture=gradient)
```

## Layers: Texture.composite

`composite` stacks textures of one size bottom to top ("over" alpha blending) into a new one. Build
the parts separately (each may itself come from a snapshot or from `from_bytes`) and combine them.

<!-- recipe: composite -->
```python
w, h = 8, 8
body = mcrfpy.Texture.from_bytes(bytes((200, 40, 40, 255)) * (w * h), w, h, w, h)
mark = bytearray(bytes(4) * (w * h))                  # transparent, then a 2x2 white square
for y in (3, 4):
    for x in (3, 4):
        mark[(y * w + x) * 4:(y * w + x) * 4 + 4] = bytes((255, 255, 255, 255))
marked = mcrfpy.Texture.composite([body, mcrfpy.Texture.from_bytes(bytes(mark), w, h, w, h)],
                                  w, h, name="marked")
```

All layers must be the same size (`ValueError` otherwise). To recolour only one part, tint that
layer before compositing it.
