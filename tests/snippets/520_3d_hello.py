# mcrf: objects=[Model3D,Scene,Viewport3D] verified=0.7.0-preview.1 status=ok
# Hello, 3D - a Viewport3D in a scene, a camera, and one cube
import mcrfpy

scene = mcrfpy.Scene("demo")
mcrfpy.current_scene = scene

# region: hello
# A Viewport3D is a drawable like a Frame: it has a position and a size on screen.
# It renders its world at render_resolution and scales that image up to its size.
vp = mcrfpy.Viewport3D(pos=(32, 32), size=(640, 480), render_resolution=(320, 240),
                       bg_color=(30, 30, 60))
scene.children.append(vp)

# The camera: where the eye is, the point it looks at, the vertical field of view.
# (The default light comes from this side: -X, -Z and above.)
vp.camera_pos = (-4.0, 3.0, -6.0)
vp.camera_target = (0.0, 0.0, 0.0)
vp.fov = 60.0

# A 2 x 2 x 2 cube at the world origin, on a mesh layer named "props".
cube = mcrfpy.Model3D.cube(2.0, color=(220, 90, 60))
vp.add_mesh("props", cube, pos=(0.0, 0.0, 0.0))
# endregion
