#!/usr/bin/env python3
"""ParticleEmitter demo (#107): a fountain, a fire and click-to-burst sparks.

    ./mcrogueface tests/demo/standalone/particle_emitter_demo.py

Left click: burst of sparks at the mouse.  SPACE: start/stop the fountain.  ESC: quit.
Each emitter is one batched draw call however many particles it holds.
"""
import sys

import mcrfpy

scene = mcrfpy.Scene("particle_demo")
mcrfpy.current_scene = scene
ui = scene.children

bg = mcrfpy.Frame(pos=(0, 0), size=(1024, 768), fill_color=mcrfpy.Color(12, 12, 24))
ui.append(bg)
ui.append(mcrfpy.Caption(text="ParticleEmitter: click = sparks, SPACE = fountain on/off, ESC = quit",
                         pos=(20, 16)))

# Fountain: upward velocity box, gravity pulls the particles back down.
fountain = mcrfpy.ParticleEmitter(
    pos=(300, 600), rate=250, lifetime=(1.2, 2.2),
    velocity_min=(-70, -420), velocity_max=(70, -300), acceleration=(0, 380),
    color_start=(120, 200, 255, 255), color_end=(40, 80, 255, 0),
    size_start=5, size_end=2, max_particles=1000, seed=1)
ui.append(fountain)

# Fire: additive blending, particles rise, shrink and fade to transparent red.
fire = mcrfpy.ParticleEmitter(
    pos=(700, 600), rate=180, lifetime=(0.5, 1.1),
    velocity_min=(-35, -160), velocity_max=(35, -70), acceleration=(0, -60),
    color_start=(255, 210, 80, 255), color_end=(255, 30, 0, 0),
    size_start=14, size_end=3, max_particles=400, seed=2, blend="add")
ui.append(fire)

# Sparks: no continuous emission, only burst() from the click handler.
sparks = mcrfpy.ParticleEmitter(
    rate=0, lifetime=(0.3, 0.9),
    velocity_min=(-260, -260), velocity_max=(260, 260), acceleration=(0, 500),
    color_start=(255, 255, 200, 255), color_end=(255, 120, 0, 0),
    size_start=4, size_end=1, max_particles=600, seed=3, blend="add")
ui.append(sparks)
sparks.pos = (512, 300)
sparks.burst(120)


def on_click(pos, button, action):
    if button == mcrfpy.MouseButton.LEFT and action == mcrfpy.InputState.PRESSED:
        sparks.pos = (pos.x, pos.y)
        sparks.burst(80)


def on_key(key, action):
    if action != mcrfpy.InputState.PRESSED:
        return
    if key == mcrfpy.Key.ESCAPE:
        sys.exit(0)
    if key == mcrfpy.Key.SPACE:
        if fountain.emitting:
            fountain.stop()
        else:
            fountain.start()


bg.on_click = on_click
scene.on_key = on_key
