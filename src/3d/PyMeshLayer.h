// PyMeshLayer.h - Python bindings for MeshLayer (#645) and MeshInstance handles (#620)
//
// MeshLayer is an identity type, the 3D counterpart of TileLayer/ColorLayer: one Python
// wrapper per C++ layer (mcrf::cached_wrapper on MeshLayer::serial_number), built
// standalone or by Viewport3D.add_layer(name), attached with Viewport3D.add_layer(layer).
// The wrapper owns the layer through a shared_ptr, so a layer removed from its viewport
// (or outliving it) keeps working as a standalone object, as a detached 2D layer does.
//
// MeshInstance is a value-type accessor (like GridPoint): a (layer, id) pair made fresh
// per call, compared and hashed by that pair. It holds no Python references and costs one
// small allocation; the instance data stays in the layer. Using a handle whose instance
// was removed (remove(), clear_meshes()) raises ValueError.

#pragma once

#include "Common.h"
#include "Python.h"
#include <memory>
#include <cstdint>

namespace mcrf {
class MeshLayer;
}

typedef struct PyMeshLayerObject {
    PyObject_HEAD
    std::shared_ptr<mcrf::MeshLayer> data;
    PyObject* weakreflist;
} PyMeshLayerObject;

typedef struct PyMeshInstanceObject {
    PyObject_HEAD
    std::shared_ptr<mcrf::MeshLayer> layer;
    uint64_t id;
} PyMeshInstanceObject;

class PyMeshLayer {
public:
    // The layer's one wrapper (the user's own object if they built it). New reference;
    // None for nullptr.
    static PyObject* pyobject_for(const std::shared_ptr<mcrf::MeshLayer>& layer);

    static PyObject* pynew(PyTypeObject* type, PyObject* args, PyObject* kwds);
    static int init(PyMeshLayerObject* self, PyObject* args, PyObject* kwds);
    static void dealloc(PyMeshLayerObject* self);
    static PyObject* repr(PyMeshLayerObject* self);

    static PyMethodDef methods[];
    static PyGetSetDef getsetters[];

    // Viewport3D's layer surface (bound in Viewport3D's method/getset tables)
    static PyObject* vp_add_layer(PyObject* vp, PyObject* args, PyObject* kwds);
    static PyObject* vp_layer(PyObject* vp, PyObject* args);
    static PyObject* vp_remove_layer(PyObject* vp, PyObject* args);
    static PyObject* vp_get_layers(PyObject* vp, void* closure);
    // Name-taking forms kept on the viewport (they resolve the layer, then do what the
    // MeshLayer method does)
    static PyObject* vp_build_terrain(PyObject* vp, PyObject* args, PyObject* kwds);
    static PyObject* vp_apply_terrain_colors(PyObject* vp, PyObject* args, PyObject* kwds);
    static PyObject* vp_add_mesh(PyObject* vp, PyObject* args, PyObject* kwds);
    static PyObject* vp_clear_meshes(PyObject* vp, PyObject* args);
};

class PyMeshInstance {
public:
    // A new handle for instance `id` of `layer`. New reference.
    static PyObject* make(const std::shared_ptr<mcrf::MeshLayer>& layer, uint64_t id);

    static void dealloc(PyMeshInstanceObject* self);
    static PyObject* repr(PyMeshInstanceObject* self);
    static Py_hash_t hash(PyMeshInstanceObject* self);
    static PyObject* richcompare(PyObject* a, PyObject* b, int op);

    static PyMethodDef methods[];
    static PyGetSetDef getsetters[];
};

namespace mcrfpydef {

inline PyTypeObject PyMeshLayerType = {
    .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
    .tp_name = "mcrfpy.MeshLayer",
    .tp_basicsize = sizeof(PyMeshLayerObject),
    .tp_itemsize = 0,
    .tp_dealloc = (destructor)PyMeshLayer::dealloc,
    .tp_repr = (reprfunc)PyMeshLayer::repr,
    .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE,
    .tp_doc = PyDoc_STR(
        "MeshLayer(name: str | None = None, z_index: int = 0, viewport: Viewport3D | None = None)\n\n"
        "A layer of static 3D geometry for a Viewport3D: a terrain mesh built from a\n"
        "HeightMap, plus Model3D instances placed in the world. The 3D counterpart of\n"
        "TileLayer/ColorLayer: build it standalone and attach it with\n"
        "Viewport3D.add_layer(layer), or let Viewport3D.add_layer(name) make one.\n"
        "A layer removed from its viewport keeps its geometry and can be attached again.\n\n"
        "Args:\n"
        "    name: Layer name, used by Viewport3D.layer(name). Default: unnamed\n"
        "    z_index: Draw order (lower draws first). Default: 0\n"
        "    viewport: Viewport3D to attach to now (same as viewport.add_layer(layer))\n\n"
        "Properties:\n"
        "    name (str, read-only): Layer name\n"
        "    z_index (int): Draw order\n"
        "    visible (bool): Whether the layer is drawn\n"
        "    vertex_count (int, read-only): Vertices in the terrain mesh\n"
        "    mesh_count (int, read-only): Model3D instances on the layer\n"
        "    viewport (Viewport3D | None): The viewport it is attached to\n\n"
        "Example:\n"
        "    ground = mcrfpy.MeshLayer(name='ground')\n"
        "    ground.build_terrain(hm, y_scale=4.0)\n"
        "    crate = ground.add_mesh(mcrfpy.Model3D.cube(1.0), pos=(3.0, 0.0, 4.0))\n"
        "    vp.add_layer(ground)\n"
        "    crate.pos = (5.0, 0.0, 4.0)\n"
    ),
    .tp_new = PyMeshLayer::pynew,
};

inline PyTypeObject PyMeshInstanceType = {
    .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
    .tp_name = "mcrfpy.MeshInstance",
    .tp_basicsize = sizeof(PyMeshInstanceObject),
    .tp_itemsize = 0,
    .tp_dealloc = (destructor)PyMeshInstance::dealloc,
    .tp_repr = (reprfunc)PyMeshInstance::repr,
    .tp_hash = (hashfunc)PyMeshInstance::hash,
    .tp_flags = Py_TPFLAGS_DEFAULT,
    .tp_doc = PyDoc_STR(
        "A Model3D instance placed on a MeshLayer, returned by MeshLayer.add_mesh() and\n"
        "MeshLayer.mesh(id). Not constructed directly.\n\n"
        "A handle names the instance by its id, which stays the same for the instance's\n"
        "life and is never reused. Handles for one instance compare equal. Once the\n"
        "instance is removed (remove(), or the layer's clear_meshes()), every use of the\n"
        "handle except .id raises ValueError.\n\n"
        "Properties:\n"
        "    id (int, read-only): Stable id within the layer\n"
        "    layer (MeshLayer, read-only): The layer holding the instance\n"
        "    model (Model3D, read-only): The model drawn\n"
        "    pos (tuple[float, float, float]): World position\n"
        "    rotation (float): Yaw in degrees\n"
        "    pitch (float): Nose-up tilt in degrees\n"
        "    roll (float): Right-side-down tilt in degrees\n"
        "    scale (tuple[float, float, float]): Per-axis scale (set a float for uniform)\n"
        "    color (Color | None): Tint multiplied into the model's colour; None = none\n"
        "    visible (bool): Whether the instance is drawn\n"
    ),
    .tp_richcompare = PyMeshInstance::richcompare,
    .tp_new = NULL,  // handles come from MeshLayer.add_mesh()/mesh()
};

} // namespace mcrfpydef
