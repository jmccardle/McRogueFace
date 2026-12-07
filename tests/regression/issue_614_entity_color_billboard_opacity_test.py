"""Regression test for #614: Entity3D.color was ignored when the entity has a model, and
Billboard.opacity did nothing.

Expected: an entity's `color` multiplies its model's vertex colours (white = unchanged), for
plain and skinned models alike; a billboard's `opacity` scales its alpha (0 = invisible),
blended over what is behind it.

Lighting is flat (white ambient, black directional light, #586), so a white surface draws
exactly in the colour it is multiplied by.

Needs 3D capture in automation.screenshot() (#585 / #606).
"""
import os
import sys
import tempfile

import mcrfpy

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "unit"))
from _vp3d_pixels import make_viewport, shot, px, check  # noqa: E402
from _skinned_cube_gltf import write_skinned_cube  # noqa: E402

FLAT = dict(light_color=(0, 0, 0), ambient_color=(255, 255, 255))
CENTRE = (80, 60)


def near(a, b, tol=6):
    return all(abs(x - y) <= tol for x, y in zip(a, b))


def entity_scene(name, model):
    # An entity at cell (0, 0) stands at world (0.5, 0.5, 0.5).
    vp = make_viewport(name, (4.5, 4.5, 4.5), (0.5, 0.5, 0.5), **FLAT)
    e = mcrfpy.Entity3D(pos=(0, 0))
    vp.entities.append(e)
    e.model = model
    return vp, e


# --- 1. Entity3D.color tints a Model3D (white cube) ---
vp, e = entity_scene("e614_model", mcrfpy.Model3D.cube(2.0))
c = px(shot(), *CENTRE)
check(near(c, (255, 255, 255)), f"model entity, default colour white: unchanged {c}")
e.color = (255, 0, 0)
c = px(shot(), *CENTRE)
check(near(c, (255, 0, 0)), f"model entity color=red: drawn red {c}")
e.color = (0, 128, 255)
c = px(shot(), *CENTRE)
check(near(c, (0, 132, 255)), f"model entity color=(0,128,255): drawn so {c}")

# --- 2. The same for a skinned model (skinned shader path) ---
path = write_skinned_cube(os.path.join(tempfile.mkdtemp(prefix="mcrf614_"), "skinned_cube.gltf"))
skinned = mcrfpy.Model3D(path)
check(skinned.has_skeleton, "test asset loads as a skinned model")
vp, e = entity_scene("e614_skinned", skinned)
e.anim_clip = "bind"  # no such clip in this asset: the colour check needs the skinned path,
# which a missing name selects (the bind pose). The rest-pose change routes a missing name
# to the plain render, whose rest computation draws the bind pose now that skins without
# inverse bind matrices get them from the bind pose (D1 resolved: #614 wins).
c = px(shot(), *CENTRE)
check(near(c, (255, 255, 255)), f"skinned entity, default colour white: unchanged {c}")
e.color = (0, 255, 0)
c = px(shot(), *CENTRE)
check(near(c, (0, 255, 0)), f"skinned entity color=green: drawn green {c}")

# --- 3. Billboard.opacity scales alpha over a black background ---
vp = make_viewport("b614", (0, 0, 5), (0, 0, 0), **FLAT)
bb = mcrfpy.Billboard(pos=(0, 0, 0), scale=2.0, facing="camera")
vp.add_billboard(bb)
for opacity, want in ((1.0, 255), (0.5, 128), (0.0, 0)):
    bb.opacity = opacity
    c = px(shot(), *CENTRE)
    check(near(c, (want,) * 3, tol=10), f"billboard opacity {opacity}: centre {c} ~ {want}")

print("PASS")
sys.exit(0)
