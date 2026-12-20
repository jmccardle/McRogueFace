// PyMeshLayer.cpp - Python bindings for MeshLayer (#645) and MeshInstance handles (#620)

#include "PyMeshLayer.h"
#include "MeshLayer.h"
#include "Viewport3D.h"
#include "Model3D.h"
#include "Entity3D.h"
#include "PyWrap.h"
#include "PyColor.h"
#include "PyHeightMap.h"
#include "PyTexture.h"
#include "McRFPy_Doc.h"
#include <climits>
#include <cmath>
#include <sstream>
#include <string>
#include <vector>
#include <algorithm>
#include <stdexcept>

using mcrf::MeshLayer;
using mcrf::MeshInstance;
using mcrf::Viewport3D;
using mcrf::vec3;
using mcrf::vec4;

// =============================================================================
// Helpers
// =============================================================================

namespace {

// The layer a MeshLayer wrapper names, or nullptr with RuntimeError set (a subclass
// whose __init__ never ran has none).
MeshLayer* layer_of(PyMeshLayerObject* self) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "MeshLayer has no data");
        return nullptr;
    }
    return self->data.get();
}

std::shared_ptr<Viewport3D>& viewport_of(PyObject* vp) {
    return ((PyViewport3DObject*)vp)->data;
}

// Attach `layer` to `vp`, as Grid.add_layer does: a layer in another viewport is
// refused (ValueError) before anything changes.
int attach(const std::shared_ptr<Viewport3D>& vp, const std::shared_ptr<MeshLayer>& layer) {
    auto current = layer->getViewport();
    if (current && current != vp) {
        PyErr_SetString(PyExc_ValueError, "Layer is already attached to another Viewport3D");
        return -1;
    }
    Viewport3D::joinLayer(vp, layer);
    return 0;
}

// The named layer of `vp`, made (z_index 0) and attached if there is none: the
// get-or-create rule of the viewport's name-taking methods. nullptr with ValueError
// set for an empty name (an unnamed layer cannot be found again by name).
std::shared_ptr<MeshLayer> layer_named(const std::shared_ptr<Viewport3D>& vp, const std::string& name) {
    if (name.empty()) {
        PyErr_SetString(PyExc_ValueError, "layer name must not be empty");
        return nullptr;
    }
    auto layer = vp->getLayer(name);
    if (!layer) {
        layer = std::make_shared<MeshLayer>(name, 0);
        Viewport3D::joinLayer(vp, layer);
    }
    return layer;
}

TCOD_heightmap_t* heightmap_arg(PyObject* obj, const char* what) {
    if (!PyObject_TypeCheck(obj, &mcrfpydef::PyHeightMapType)) {
        PyErr_Format(PyExc_TypeError, "%s must be a HeightMap object", what);
        return nullptr;
    }
    auto* hm = reinterpret_cast<PyHeightMapObject*>(obj);
    if (!hm->heightmap) {
        PyErr_Format(PyExc_ValueError, "%s has no data", what);
        return nullptr;
    }
    return hm->heightmap;
}

// pos: an (x, y, z) tuple of finite numbers (Billboard.pos's rule).
bool parse_pos(PyObject* value, vec3& out) {
    if (!PyTuple_Check(value) || PyTuple_Size(value) != 3) {
        PyErr_SetString(PyExc_TypeError, "pos must be a tuple of (x, y, z)");
        return false;
    }
    float c[3];
    for (int i = 0; i < 3; i++)
        if (!mcrf::to_float(PyTuple_GetItem(value, i), c[i], "pos")) return false;
    out = vec3(c[0], c[1], c[2]);
    return true;
}

bool parse_angle(PyObject* value, float& out, const char* what) {
    return mcrf::to_float(value, out, what);
}

// Every add_mesh argument, converted and validated before any layer is touched.
struct MeshArgs {
    std::shared_ptr<mcrf::Model3D> model;
    vec3 pos;
    float rotation = 0.0f, pitch = 0.0f, roll = 0.0f;
    vec3 scale = vec3(1.0f, 1.0f, 1.0f);
    bool tinted = false;
    vec4 tint;
};

bool parse_mesh_args(PyObject* modelObj, PyObject* posObj, float rotation, PyObject* scaleObj,
                     PyObject* colorObj, float pitch, float roll, MeshArgs& out) {
    if (!std::isfinite(rotation) || !std::isfinite(pitch) || !std::isfinite(roll)) {
        PyErr_SetString(PyExc_ValueError, "rotation, pitch and roll must be finite");
        return false;
    }
    out.rotation = rotation;
    out.pitch = pitch;
    out.roll = roll;
    // Scale: a float (uniform) or an (sx, sy, sz) sequence (#609)
    if (scaleObj && scaleObj != Py_None && !mcrf::Entity3D::parseScale(scaleObj, out.scale)) return false;
    // Color: multiplied into the instance's vertex colour; None = no tint
    if (colorObj && colorObj != Py_None) {
        mcrf::Color c;
        if (!PyColor::to_color(colorObj, c)) return false;
        out.tint = vec4(c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f);
        out.tinted = true;
    }
    if (!PyObject_TypeCheck(modelObj, &mcrfpydef::PyModel3DType)) {
        PyErr_SetString(PyExc_TypeError, "model must be a Model3D object");
        return false;
    }
    out.model = ((PyModel3DObject*)modelObj)->data;
    if (!out.model) {
        PyErr_SetString(PyExc_ValueError, "model is invalid");
        return false;
    }
    return parse_pos(posObj, out.pos);
}

PyObject* add_mesh_to(const std::shared_ptr<MeshLayer>& layer, const MeshArgs& a) {
    uint64_t id = layer->addMesh(a.model, a.pos, a.rotation, a.scale,
                                 a.tinted ? &a.tint : nullptr, a.pitch, a.roll);
    return PyMeshInstance::make(layer, id);
}

// Every build_terrain argument, validated before any layer is touched.
TCOD_heightmap_t* terrain_args(PyObject* heightmap_obj, float y_scale, float cell_size) {
    TCOD_heightmap_t* hm = heightmap_arg(heightmap_obj, "heightmap");
    if (!hm) return nullptr;
    if (hm->w < 2 || hm->h < 2) {
        PyErr_Format(PyExc_ValueError, "heightmap must be at least 2x2 (got %dx%d)", hm->w, hm->h);
        return nullptr;
    }
    if (!std::isfinite(y_scale) || !std::isfinite(cell_size) || !(cell_size > 0.0f)) {
        PyErr_SetString(PyExc_ValueError, "y_scale must be finite and cell_size finite and > 0");
        return nullptr;
    }
    return hm;
}

PyObject* build_terrain_on(MeshLayer& layer, TCOD_heightmap_t* hm, float y_scale, float cell_size) {
    layer.buildFromHeightmap(hm, y_scale, cell_size);
    return PyLong_FromSize_t(layer.getVertexCount());
}

PyObject* apply_colors_on(MeshLayer& layer, PyObject* r_obj, PyObject* g_obj, PyObject* b_obj) {
    TCOD_heightmap_t* r = heightmap_arg(r_obj, "r_map");
    if (!r) return NULL;
    TCOD_heightmap_t* g = heightmap_arg(g_obj, "g_map");
    if (!g) return NULL;
    TCOD_heightmap_t* b = heightmap_arg(b_obj, "b_map");
    if (!b) return NULL;
    // #625: applyColorMap refuses a layer with no terrain and names a wrong-sized map
    try {
        layer.applyColorMap(r, g, b);
    } catch (const std::invalid_argument& e) {
        PyErr_SetString(PyExc_ValueError, e.what());
        return NULL;
    }
    Py_RETURN_NONE;
}

} // namespace

// =============================================================================
// MeshLayer: construction
// =============================================================================

PyObject* PyMeshLayer::pyobject_for(const std::shared_ptr<MeshLayer>& layer) {
    if (!layer) Py_RETURN_NONE;
    return mcrf::cached_wrapper<PyMeshLayerObject>(layer->serial_number,
        &mcrfpydef::PyMeshLayerType, [&](PyMeshLayerObject* o) {
            // tp_alloc zero-fills; construct the shared_ptr in place.
            new (&o->data) std::shared_ptr<MeshLayer>(layer);
            o->weakreflist = nullptr;
        });
}

PyObject* PyMeshLayer::pynew(PyTypeObject* type, PyObject* args, PyObject* kwds) {
    auto* self = (PyMeshLayerObject*)type->tp_alloc(type, 0);
    if (self) {
        new (&self->data) std::shared_ptr<MeshLayer>();
        self->weakreflist = nullptr;
    }
    return (PyObject*)self;
}

int PyMeshLayer::init(PyMeshLayerObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"name", "z_index", "viewport", NULL};
    const char* name = nullptr;
    int z_index = 0;
    PyObject* vp_obj = nullptr;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|ziO", const_cast<char**>(kwlist),
                                     &name, &z_index, &vp_obj)) {
        return -1;
    }
    if (vp_obj == Py_None) vp_obj = nullptr;
    if (vp_obj && !PyObject_TypeCheck(vp_obj, &mcrfpydef::PyViewport3DType)) {
        PyErr_SetString(PyExc_TypeError, "viewport must be a Viewport3D or None");
        return -1;
    }

    // A re-run __init__ replaces the layer; the old one (possibly still in a
    // viewport) must no longer resolve to this wrapper.
    if (self->data && self->data->serial_number != 0) {
        mcrf::unregister_wrapper(self->data->serial_number);
    }
    self->data = std::make_shared<MeshLayer>(name ? name : "", z_index);
    // THE Python object for the new layer, so viewport.layer(name) returns it
    if (mcrf::register_wrapper(self->data->serial_number, (PyObject*)self) < 0) return -1;

    if (vp_obj) return attach(viewport_of(vp_obj), self->data);
    return 0;
}

void PyMeshLayer::dealloc(PyMeshLayerObject* self) {
    if (self->weakreflist != NULL) PyObject_ClearWeakRefs((PyObject*)self);
    self->data.~shared_ptr<MeshLayer>();
    Py_TYPE(self)->tp_free((PyObject*)self);
}

PyObject* PyMeshLayer::repr(PyMeshLayerObject* self) {
    if (!self->data) return PyUnicode_FromString("<MeshLayer (no data)>");
    std::ostringstream ss;
    ss << "<MeshLayer";
    if (!self->data->getName().empty()) ss << " '" << self->data->getName() << "'";
    ss << " z_index=" << self->data->getZIndex()
       << " vertices=" << self->data->getVertexCount()
       << " meshes=" << self->data->getMeshInstanceCount()
       << (self->data->getViewport() ? "" : " detached") << ">";
    return PyUnicode_FromString(ss.str().c_str());
}

// =============================================================================
// MeshLayer: methods
// =============================================================================

static PyObject* MeshLayer_build_terrain(PyMeshLayerObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"heightmap", "y_scale", "cell_size", NULL};
    PyObject* hm = nullptr;
    float y_scale = 1.0f, cell_size = 1.0f;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "O|ff", const_cast<char**>(kwlist),
                                     &hm, &y_scale, &cell_size)) return NULL;
    TCOD_heightmap_t* map = terrain_args(hm, y_scale, cell_size);
    if (!map) return NULL;
    MeshLayer* layer = layer_of(self);
    if (!layer) return NULL;
    return build_terrain_on(*layer, map, y_scale, cell_size);
}

static PyObject* MeshLayer_apply_terrain_colors(PyMeshLayerObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"r_map", "g_map", "b_map", NULL};
    PyObject *r = nullptr, *g = nullptr, *b = nullptr;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "OOO", const_cast<char**>(kwlist), &r, &g, &b)) return NULL;
    MeshLayer* layer = layer_of(self);
    if (!layer) return NULL;
    return apply_colors_on(*layer, r, g, b);
}

static PyObject* MeshLayer_add_mesh(PyMeshLayerObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"model", "pos", "rotation", "scale", "color", "pitch", "roll", NULL};
    PyObject *modelObj = nullptr, *posObj = nullptr, *scaleObj = nullptr, *colorObj = nullptr;
    float rotation = 0.0f, pitch = 0.0f, roll = 0.0f;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "OO|fOOff", const_cast<char**>(kwlist),
                                     &modelObj, &posObj, &rotation, &scaleObj, &colorObj,
                                     &pitch, &roll)) return NULL;
    MeshArgs a;
    if (!parse_mesh_args(modelObj, posObj, rotation, scaleObj, colorObj, pitch, roll, a)) return NULL;
    if (!layer_of(self)) return NULL;
    return add_mesh_to(self->data, a);
}

static PyObject* MeshLayer_mesh(PyMeshLayerObject* self, PyObject* args) {
    unsigned long long id = 0;
    if (!PyArg_ParseTuple(args, "K", &id)) return NULL;
    MeshLayer* layer = layer_of(self);
    if (!layer) return NULL;
    if (!layer->findMesh(id)) {
        PyErr_Format(PyExc_ValueError, "MeshLayer has no mesh instance with id %llu", id);
        return NULL;
    }
    return PyMeshInstance::make(self->data, id);
}

static PyObject* MeshLayer_clear_meshes(PyMeshLayerObject* self, PyObject* Py_UNUSED(args)) {
    MeshLayer* layer = layer_of(self);
    if (!layer) return NULL;
    layer->clearMeshes();
    Py_RETURN_NONE;
}

// #671: placeBlockingAuto, reachable. Arguments as add_mesh takes them, so a prop is
// placed and blocked with the same values.
static PyObject* MeshLayer_place_blocking_auto(PyMeshLayerObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"model", "pos", "rotation", "scale", "walkable", "transparent", NULL};
    PyObject *modelObj = nullptr, *posObj = nullptr, *scaleObj = nullptr;
    float rotation = 0.0f;
    int walkable = 0, transparent = 0;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "OO|fOpp", const_cast<char**>(kwlist),
                                     &modelObj, &posObj, &rotation, &scaleObj,
                                     &walkable, &transparent)) return NULL;
    MeshArgs a;
    if (!parse_mesh_args(modelObj, posObj, rotation, scaleObj, nullptr, 0.0f, 0.0f, a)) return NULL;
    MeshLayer* layer = layer_of(self);
    if (!layer) return NULL;
    MeshLayer::CellRect r;
    try {
        r = layer->placeBlockingAuto(a.model, a.pos, a.rotation, a.scale, walkable != 0, transparent != 0);
    } catch (const std::invalid_argument& e) {
        PyErr_SetString(PyExc_ValueError, e.what());
        return NULL;
    } catch (const std::logic_error& e) {
        PyErr_SetString(PyExc_RuntimeError, e.what());
        return NULL;
    }
    return Py_BuildValue("((ii)(ii))", r.x, r.z, r.w, r.d);
}

static PyObject* MeshLayer_apply_texture_ranges(PyMeshLayerObject* self, PyObject* args, PyObject* kwds);
static PyObject* MeshLayer_debug_quad_uvs(PyMeshLayerObject* self, PyObject* unused);

PyMethodDef PyMeshLayer::methods[] = {
    {"build_terrain", (PyCFunction)MeshLayer_build_terrain, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(MeshLayer, build_terrain,
         MCRF_SIG("(heightmap: HeightMap, y_scale: float = 1.0, cell_size: float = 1.0)", "int"),
         MCRF_DESC("Replace this layer's terrain mesh with one built from a HeightMap: one vertex "
                   "per heightmap cell at (x * cell_size, height * y_scale, z * cell_size)."),
         MCRF_ARGS_START
         MCRF_ARG("heightmap", "HeightMap of at least 2x2 cells")
         MCRF_ARG("y_scale", "Vertical exaggeration factor")
         MCRF_ARG("cell_size", "World-space size of each grid cell (> 0)")
         MCRF_RETURNS("Number of vertices in the generated mesh (also vertex_count)")
         MCRF_RAISES("ValueError", "heightmap smaller than 2x2, or a non-finite / non-positive size")
     )},
    {"apply_terrain_colors", (PyCFunction)MeshLayer_apply_terrain_colors, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(MeshLayer, apply_terrain_colors,
         MCRF_SIG("(r_map: HeightMap, g_map: HeightMap, b_map: HeightMap)", "None"),
         MCRF_DESC("Colour the terrain per vertex: each HeightMap gives one channel (0-1)."),
         MCRF_ARGS_START
         MCRF_ARG("r_map", "Red channel")
         MCRF_ARG("g_map", "Green channel")
         MCRF_ARG("b_map", "Blue channel")
         MCRF_RAISES("ValueError", "the layer has no terrain, or a map's size differs from the terrain's heightmap")
     )},
    {"apply_texture_ranges", (PyCFunction)MeshLayer_apply_texture_ranges, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(MeshLayer, apply_texture_ranges,
         MCRF_SIG("(ranges: list[tuple[float, float, int]])", "None"),
         MCRF_DESC("Pick each terrain cell's sprite from the layer's texture by height: a cell whose "
                   "mean corner height (the HeightMap values, before y_scale) lies in a range's "
                   "[min_height, max_height] shows that range's sprite_index; the first matching range wins."),
         MCRF_ARGS_START
         MCRF_ARG("ranges", "List of (min_height, max_height, sprite_index); the index counts row by row "
                  "through the sprite_sheet_layout grid")
         MCRF_RAISES("ValueError", "no sprite_sheet_layout set, no texture set, no terrain (build_terrain first), an empty list, "
                     "a range with a non-finite height or min_height > max_height, a sprite_index outside the "
                     "layout, a tuple not of length 3, a terrain cell that no range covers (nothing is changed), "
                     "a layout finer than the texture, or a layout with more sprites than a sprite index can address")
         MCRF_RAISES("TypeError", "ranges is not a sequence of tuples, or an entry has the wrong types")
         MCRF_NOTE("Set texture and sprite_sheet_layout first: the sprites are inset by half a texel of "
                   "the texture's size so a cell never samples its neighbour. The UVs are written now: "
                   "changing the layout or the texture afterwards leaves them stale, so call "
                   "apply_texture_ranges again after either changes.")
     )},
    {"_debug_quad_uvs", (PyCFunction)MeshLayer_debug_quad_uvs, METH_NOARGS,
     MCRF_METHOD(MeshLayer, _debug_quad_uvs,
         MCRF_SIG("()", "list[tuple[float, float, float, float]]"),
         MCRF_DESC("Diagnostic: one (u0, v0, u1, v1) UV rectangle per terrain quad, in build order. "
                   "Empty when the layer has no terrain. For tests: it is how the half-texel sprite "
                   "inset is verified."),
         MCRF_RETURNS("UV rectangles actually written (the whole texture per cell before any "
                      "apply_texture_ranges call)")
     )},
    {"add_mesh", (PyCFunction)MeshLayer_add_mesh, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(MeshLayer, add_mesh,
         MCRF_SIG("(model: Model3D, pos: tuple[float, float, float], rotation: float = 0.0, scale: float | tuple[float, float, float] = 1.0, color: Color | tuple[int, int, int] | tuple[int, int, int, int] | str | None = None, pitch: float = 0.0, roll: float = 0.0)", "MeshInstance"),
         MCRF_DESC("Place a Model3D instance on this layer."),
         MCRF_ARGS_START
         MCRF_ARG("model", "Model3D to draw")
         MCRF_ARG("pos", "World position as (x, y, z)")
         MCRF_ARG("rotation", "Yaw in degrees about the Y axis (0 faces +Z, positive turns toward +X)")
         MCRF_ARG("scale", "Uniform scale (float) or per-axis (sx, sy, sz); every factor > 0")
         MCRF_ARG("color", "Colour multiplied into this instance's vertex colour; None draws the model as it is")
         MCRF_ARG("pitch", "Nose-up tilt in degrees (about the instance's own X axis)")
         MCRF_ARG("roll", "Right-side-down tilt in degrees (about its own Z axis). "
                  "Orientation is T * Ry(rotation) * Rx(-pitch) * Rz(roll) * S")
         MCRF_RETURNS("MeshInstance handle: move, recolour, hide or remove the instance through it")
         MCRF_NOTE("The handle is a small object holding (layer, id); keep handle.id instead if you "
                   "place many props and only touch a few later (layer.mesh(id) gets a handle back).")
     )},
    {"mesh", (PyCFunction)MeshLayer_mesh, METH_VARARGS,
     MCRF_METHOD(MeshLayer, mesh,
         MCRF_SIG("(id: int, /)", "MeshInstance"),
         MCRF_DESC("A handle for the instance with this id (MeshInstance.id)."),
         MCRF_ARGS_START
         MCRF_ARG("id", "Id of an instance on this layer")
         MCRF_RETURNS("MeshInstance handle")
         MCRF_RAISES("ValueError", "no instance on this layer has that id (never added, removed, or cleared)")
     )},
    {"clear_meshes", (PyCFunction)MeshLayer_clear_meshes, METH_NOARGS,
     MCRF_METHOD(MeshLayer, clear_meshes,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Remove every mesh instance from this layer. Every MeshInstance handle and id "
                   "for them becomes invalid; the terrain is kept.")
     )},
    {"place_blocking_auto", (PyCFunction)MeshLayer_place_blocking_auto, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(MeshLayer, place_blocking_auto,
         MCRF_SIG("(model: Model3D, pos: tuple[float, float, float], rotation: float = 0.0, scale: float | tuple[float, float, float] = 1.0, walkable: bool = False, transparent: bool = False)", "tuple[tuple[int, int], tuple[int, int]]"),
         MCRF_DESC("Mark the navigation cells under a model placed as add_mesh places it: the "
                   "model's bounds, scaled, turned by rotation and moved to pos, seen from above. "
                   "Every cell they overlap gets walkable and transparent."),
         MCRF_ARGS_START
         MCRF_ARG("model", "Model3D whose bounds give the footprint")
         MCRF_ARG("pos", "World position as (x, y, z), as given to add_mesh")
         MCRF_ARG("rotation", "Yaw in degrees, as given to add_mesh")
         MCRF_ARG("scale", "Uniform scale (float) or per-axis (sx, sy, sz); every factor > 0")
         MCRF_ARG("walkable", "Walkability given to the cells")
         MCRF_ARG("transparent", "Transparency given to the cells")
         MCRF_RETURNS("(grid_pos, footprint) of the cells marked, as Viewport3D.place_blocking "
                      "takes them: place_blocking(*rect, walkable=True, transparent=True) reopens "
                      "those cells (including any that were blocked before)")
         MCRF_RAISES("ValueError", "the footprint lies wholly outside the grid")
         MCRF_RAISES("RuntimeError", "the layer is not attached to a Viewport3D, or it has no grid_size")
         MCRF_NOTE("Cell (x, z) covers world [x, x + 1) * cell_size on each axis. The part of a "
                   "footprint past the grid's edge is left out of the result.")
     )},
    {NULL}
};

// =============================================================================
// MeshLayer: properties
// =============================================================================

static PyObject* MeshLayer_get_name(PyMeshLayerObject* self, void*) {
    MeshLayer* layer = layer_of(self);
    if (!layer) return NULL;
    return PyUnicode_FromString(layer->getName().c_str());
}

static PyObject* MeshLayer_get_z_index(PyMeshLayerObject* self, void*) {
    MeshLayer* layer = layer_of(self);
    if (!layer) return NULL;
    return PyLong_FromLong(layer->getZIndex());
}

// A z_index value, as the property and add_layer(name, z_index=) take one.
static bool z_index_from(PyObject* value, int& out) {
    if (!PyLong_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "z_index must be an integer");
        return false;
    }
    int overflow = 0;
    long z = PyLong_AsLongAndOverflow(value, &overflow);
    if (z == -1 && PyErr_Occurred()) return false;
    if (overflow || z < INT_MIN || z > INT_MAX) {
        PyErr_SetString(PyExc_OverflowError, "z_index out of range");
        return false;
    }
    out = (int)z;
    return true;
}

static int MeshLayer_set_z_index(PyMeshLayerObject* self, PyObject* value, void*) {
    if (!value) {
        PyErr_SetString(PyExc_AttributeError, "cannot delete z_index");
        return -1;
    }
    int z;
    if (!z_index_from(value, z)) return -1;
    MeshLayer* layer = layer_of(self);
    if (!layer) return -1;
    layer->setZIndex(z);
    return 0;
}

static PyObject* MeshLayer_get_visible(PyMeshLayerObject* self, void*) {
    MeshLayer* layer = layer_of(self);
    if (!layer) return NULL;
    return PyBool_FromLong(layer->isVisible());
}

static int MeshLayer_set_visible(PyMeshLayerObject* self, PyObject* value, void*) {
    if (!value) {
        PyErr_SetString(PyExc_AttributeError, "cannot delete visible");
        return -1;
    }
    int v = PyObject_IsTrue(value);
    if (v < 0) return -1;
    MeshLayer* layer = layer_of(self);
    if (!layer) return -1;
    layer->setVisible(v != 0);
    return 0;
}

static PyObject* MeshLayer_get_texture(PyMeshLayerObject* self, void*) {
    MeshLayer* layer = layer_of(self);
    if (!layer) return NULL;
    const auto& tex = layer->getTexture();
    if (!tex) Py_RETURN_NONE;
    return tex->pyObject();
}

static int MeshLayer_set_texture(PyMeshLayerObject* self, PyObject* value, void*) {
    if (!value) {
        PyErr_SetString(PyExc_TypeError, "cannot delete texture; set it to None");
        return -1;
    }
    MeshLayer* layer = layer_of(self);
    if (!layer) return -1;
    if (value == Py_None) {
        layer->setTexture(nullptr);
        return 0;
    }
    if (!PyObject_TypeCheck(value, &mcrfpydef::PyTextureType) || !((PyTextureObject*)value)->data) {
        PyErr_Format(PyExc_TypeError, "texture must be a Texture or None, not %s", Py_TYPE(value)->tp_name);
        return -1;
    }
    layer->setTexture(((PyTextureObject*)value)->data);
    return 0;
}

static PyObject* MeshLayer_get_sprite_sheet_layout(PyMeshLayerObject* self, void*) {
    MeshLayer* layer = layer_of(self);
    if (!layer) return NULL;
    if (!layer->hasSpriteSheetLayout()) Py_RETURN_NONE;
    return Py_BuildValue("(ii)", layer->getTilesPerRow(), layer->getTilesPerCol());
}

// One int of the layout: a real int (not bool, not float), else TypeError
static bool layout_int(PyObject* o, int* out) {
    if (!PyLong_Check(o) || PyBool_Check(o)) {
        PyErr_Format(PyExc_TypeError, "sprite_sheet_layout counts must be ints, not %s", Py_TYPE(o)->tp_name);
        return false;
    }
    long v = PyLong_AsLong(o);
    if (v == -1 && PyErr_Occurred()) return false;
    if (v < INT_MIN || v > INT_MAX) {
        PyErr_SetString(PyExc_ValueError, "sprite_sheet_layout counts must be positive ints that fit in 32 bits");
        return false;
    }
    *out = (int)v;
    return true;
}

static int MeshLayer_set_sprite_sheet_layout(PyMeshLayerObject* self, PyObject* value, void*) {
    if (!value) {
        PyErr_SetString(PyExc_TypeError, "cannot delete sprite_sheet_layout");
        return -1;
    }
    MeshLayer* layer = layer_of(self);
    if (!layer) return -1;
    if (!PyTuple_Check(value) && !PyList_Check(value)) {
        PyErr_Format(PyExc_TypeError, "sprite_sheet_layout must be a (tiles_per_row, tiles_per_col) pair, not %s",
                     Py_TYPE(value)->tp_name);
        return -1;
    }
    if (PySequence_Size(value) != 2) {
        PyErr_SetString(PyExc_ValueError, "sprite_sheet_layout must be a (tiles_per_row, tiles_per_col) pair");
        return -1;
    }
    int cols = 0, rows = 0;
    PyObject* a = PySequence_GetItem(value, 0);
    PyObject* b = PySequence_GetItem(value, 1);
    bool ok = a && b && layout_int(a, &cols) && layout_int(b, &rows);
    Py_XDECREF(a);
    Py_XDECREF(b);
    if (!ok) return -1;
    try {
        layer->setSpriteSheetLayout(cols, rows);
    } catch (const std::invalid_argument& e) {
        PyErr_SetString(PyExc_ValueError, e.what());
        return -1;
    }
    return 0;
}

// apply_texture_ranges(ranges): [(min_height, max_height, sprite_index), ...]
static PyObject* MeshLayer_apply_texture_ranges(PyMeshLayerObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"ranges", NULL};
    PyObject* ranges_obj = nullptr;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "O", const_cast<char**>(kwlist), &ranges_obj)) return NULL;
    MeshLayer* layer = layer_of(self);
    if (!layer) return NULL;
    if (PyUnicode_Check(ranges_obj) || PyBytes_Check(ranges_obj)) {
        PyErr_SetString(PyExc_TypeError, "ranges must be a list of (min_height, max_height, sprite_index) tuples");
        return NULL;
    }
    PyObject* seq = PySequence_Fast(ranges_obj, "ranges must be a list of (min_height, max_height, sprite_index) tuples");
    if (!seq) return NULL;
    std::vector<mcrf::TextureRange> ranges;
    Py_ssize_t n = PySequence_Fast_GET_SIZE(seq);
    for (Py_ssize_t i = 0; i < n; i++) {
        PyObject* item = PySequence_Fast_GET_ITEM(seq, i);
        if (!PyTuple_Check(item) && !PyList_Check(item)) {
            PyErr_Format(PyExc_TypeError, "ranges[%zd] must be a (min_height, max_height, sprite_index) tuple, not %s",
                         i, Py_TYPE(item)->tp_name);
            Py_DECREF(seq);
            return NULL;
        }
        if (PySequence_Size(item) != 3) {
            PyErr_Format(PyExc_ValueError, "ranges[%zd] must have exactly 3 items (min_height, max_height, sprite_index)", i);
            Py_DECREF(seq);
            return NULL;
        }
        PyObject* lo = PySequence_GetItem(item, 0);
        PyObject* hi = PySequence_GetItem(item, 1);
        PyObject* idx = PySequence_GetItem(item, 2);
        bool ok = lo && hi && idx;
        double dlo = 0, dhi = 0;
        long sprite = 0;
        if (ok && (!PyNumber_Check(lo) || !PyNumber_Check(hi))) {
            PyErr_Format(PyExc_TypeError, "ranges[%zd] heights must be numbers", i);
            ok = false;
        }
        if (ok) {
            dlo = PyFloat_AsDouble(lo);
            if (dlo == -1.0 && PyErr_Occurred()) ok = false;
        }
        if (ok) {
            dhi = PyFloat_AsDouble(hi);
            if (dhi == -1.0 && PyErr_Occurred()) ok = false;
        }
        if (ok && (!PyLong_Check(idx) || PyBool_Check(idx))) {
            PyErr_Format(PyExc_TypeError, "ranges[%zd] sprite_index must be an int, not %s", i, Py_TYPE(idx)->tp_name);
            ok = false;
        }
        if (ok) {
            sprite = PyLong_AsLong(idx);
            if (sprite == -1 && PyErr_Occurred()) ok = false;
            else if (sprite < INT_MIN || sprite > INT_MAX) {
                PyErr_Format(PyExc_ValueError, "ranges[%zd] sprite_index is out of range", i);
                ok = false;
            }
        }
        Py_XDECREF(lo);
        Py_XDECREF(hi);
        Py_XDECREF(idx);
        if (!ok) {
            Py_DECREF(seq);
            return NULL;
        }
        ranges.emplace_back((float)dlo, (float)dhi, (int)sprite);
    }
    Py_DECREF(seq);
    try {
        layer->applyTextureRanges(ranges);
    } catch (const std::invalid_argument& e) {
        PyErr_SetString(PyExc_ValueError, e.what());
        return NULL;
    }
    Py_RETURN_NONE;
}

// Diagnostic for tests: the UV rectangles actually written per terrain quad.
static PyObject* MeshLayer_debug_quad_uvs(PyMeshLayerObject* self, PyObject* /*unused*/) {
    MeshLayer* layer = layer_of(self);
    if (!layer) return NULL;
    const auto quads = layer->terrainQuadUVs();
    PyObject* list = PyList_New(quads.size());
    if (!list) return NULL;
    for (size_t i = 0; i < quads.size(); i++) {
        PyObject* tup = Py_BuildValue("(ffff)", quads[i][0], quads[i][1], quads[i][2], quads[i][3]);
        if (!tup) {
            Py_DECREF(list);
            return NULL;
        }
        PyList_SET_ITEM(list, i, tup);
    }
    return list;
}

static PyObject* MeshLayer_get_vertex_count(PyMeshLayerObject* self, void*) {
    MeshLayer* layer = layer_of(self);
    if (!layer) return NULL;
    return PyLong_FromSize_t(layer->getVertexCount());
}

static PyObject* MeshLayer_get_mesh_count(PyMeshLayerObject* self, void*) {
    MeshLayer* layer = layer_of(self);
    if (!layer) return NULL;
    return PyLong_FromSize_t(layer->getMeshInstanceCount());
}

// #618: terrain chunking controls
static PyObject* MeshLayer_get_chunk_size(PyMeshLayerObject* self, void*) {
    MeshLayer* layer = layer_of(self);
    if (!layer) return NULL;
    return PyLong_FromLong(layer->getChunkSize());
}

static int MeshLayer_set_chunk_size(PyMeshLayerObject* self, PyObject* value, void*) {
    if (!value) {
        PyErr_SetString(PyExc_AttributeError, "cannot delete chunk_size");
        return -1;
    }
    if (!PyLong_Check(value) || PyBool_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "chunk_size must be an int");
        return -1;
    }
    long v = PyLong_AsLong(value);
    if (v == -1 && PyErr_Occurred()) return -1;
    if (v < 0 || v > INT_MAX) {
        PyErr_SetString(PyExc_ValueError, "chunk_size must be >= 0 (0 draws the terrain unchunked)");
        return -1;
    }
    MeshLayer* layer = layer_of(self);
    if (!layer) return -1;
    layer->setChunkSize(static_cast<int>(v));
    return 0;
}

static PyObject* MeshLayer_get_culling(PyMeshLayerObject* self, void*) {
    MeshLayer* layer = layer_of(self);
    if (!layer) return NULL;
    return PyBool_FromLong(layer->getCulling());
}

static int MeshLayer_set_culling(PyMeshLayerObject* self, PyObject* value, void*) {
    if (!value) {
        PyErr_SetString(PyExc_AttributeError, "cannot delete culling");
        return -1;
    }
    int v = PyObject_IsTrue(value);
    if (v < 0) return -1;
    MeshLayer* layer = layer_of(self);
    if (!layer) return -1;
    layer->setCulling(v != 0);
    return 0;
}

static PyObject* MeshLayer_get_chunk_count(PyMeshLayerObject* self, void*) {
    MeshLayer* layer = layer_of(self);
    if (!layer) return NULL;
    return PyLong_FromSize_t(layer->getChunkCount());
}

static PyObject* MeshLayer_get_viewport(PyMeshLayerObject* self, void*) {
    MeshLayer* layer = layer_of(self);
    if (!layer) return NULL;
    auto vp = layer->getViewport();
    if (!vp) Py_RETURN_NONE;
    return mcrf::to_python(std::static_pointer_cast<UIDrawable>(vp));
}

// `layer.viewport = value`, as `layer.grid = value` in 2D: None detaches, a Viewport3D
// moves the layer there. Everything is checked before anything changes.
static int MeshLayer_set_viewport(PyMeshLayerObject* self, PyObject* value, void*) {
    if (!layer_of(self)) return -1;
    auto current = self->data->getViewport();
    if (value == NULL || value == Py_None) {
        if (current) current->removeLayer(self->data);
        return 0;
    }
    if (!PyObject_TypeCheck(value, &mcrfpydef::PyViewport3DType)) {
        PyErr_SetString(PyExc_TypeError, "viewport must be a Viewport3D or None");
        return -1;
    }
    const auto& target = viewport_of(value);
    if (!target) {
        PyErr_SetString(PyExc_RuntimeError, "Viewport3D has no data");
        return -1;
    }
    if (current == target) return 0;
    if (current) current->removeLayer(self->data);
    Viewport3D::joinLayer(target, self->data);
    return 0;
}

PyGetSetDef PyMeshLayer::getsetters[] = {
    {"name", (getter)MeshLayer_get_name, NULL,
     MCRF_PROPERTY(name, "Layer name (str, read-only). Used for Viewport3D.layer(name) lookup."), NULL},
    {"z_index", (getter)MeshLayer_get_z_index, (setter)MeshLayer_set_z_index,
     MCRF_PROPERTY(z_index, "Draw order (int). Lower draws first."), NULL},
    {"visible", (getter)MeshLayer_get_visible, (setter)MeshLayer_set_visible,
     MCRF_PROPERTY(visible, "Whether the layer (terrain and every instance) is drawn (bool)."), NULL},
    {"texture", (getter)MeshLayer_get_texture, (setter)MeshLayer_set_texture,
     MCRF_PROPERTY(texture,
         "Sprite sheet drawn on the terrain (Texture | None). None draws the terrain from its vertex "
         "colours. With a texture each terrain cell shows the whole sheet until apply_texture_ranges "
         "picks sprites; the texture multiplies the vertex colour. Mesh instances keep their own "
         "textures. Anything but a Texture or None raises TypeError."), NULL},
    {"sprite_sheet_layout", (getter)MeshLayer_get_sprite_sheet_layout, (setter)MeshLayer_set_sprite_sheet_layout,
     MCRF_PROPERTY(sprite_sheet_layout,
         "How the texture divides into sprites for apply_texture_ranges (tuple | None). None until set. "
         "Changing it does not touch the UVs already written: call apply_texture_ranges again after a layout "
         "change. Set a 2-sequence of positive ints; anything else raises (ValueError for non-positive counts "
         "or the wrong length, TypeError for non-ints). The layout must fit the texture: more columns than "
         "the texture is wide, or more rows than it is tall, raises ValueError when ranges are applied."), NULL},
    {"vertex_count", (getter)MeshLayer_get_vertex_count, NULL,
     MCRF_PROPERTY(vertex_count, "Vertices in the terrain mesh (int, read-only)."), NULL},
    {"chunk_size", (getter)MeshLayer_get_chunk_size, (setter)MeshLayer_set_chunk_size,
     MCRF_PROPERTY(chunk_size,
         "Terrain chunk size in cells per chunk side (int, default 16). build_terrain geometry is drawn "
         "as a grid of chunks so chunks outside the camera frustum can be skipped. 0 draws the whole "
         "terrain in one call (no chunks, no culling). Takes effect on the next render; the picture does "
         "not change. Negative raises ValueError, a non-int TypeError."), NULL},
    {"culling", (getter)MeshLayer_get_culling, (setter)MeshLayer_set_culling,
     MCRF_PROPERTY(culling,
         "Whether terrain chunks outside the camera frustum are skipped (bool, default True). False draws "
         "every chunk. Does not affect mesh instances."), NULL},
    {"chunk_count", (getter)MeshLayer_get_chunk_count, NULL,
     MCRF_PROPERTY(chunk_count,
         "Chunks the terrain splits into with the current chunk_size (int, read-only). 0 with no terrain, "
         "a plane, or chunk_size 0."), NULL},
    {"mesh_count", (getter)MeshLayer_get_mesh_count, NULL,
     MCRF_PROPERTY(mesh_count, "Model3D instances on the layer (int, read-only)."), NULL},
    {"viewport", (getter)MeshLayer_get_viewport, (setter)MeshLayer_set_viewport,
     MCRF_PROPERTY(viewport,
         "The Viewport3D this layer is attached to, or None (Viewport3D | None). Setting it "
         "moves the layer there (as viewport.add_layer(layer)); None detaches it. A layer "
         "that outlives its viewport reports None."), NULL},
    {NULL}
};

// =============================================================================
// Viewport3D's layer surface
// =============================================================================

PyObject* PyMeshLayer::vp_add_layer(PyObject* vp, PyObject* args, PyObject* kwds) {
    const auto& viewport = viewport_of(vp);
    // The name form: add_layer(name, z_index=0) -> the layer of that name, made if missing
    bool name_form = (PyTuple_Size(args) > 0 && PyUnicode_Check(PyTuple_GET_ITEM(args, 0))) ||
                     (kwds && PyDict_GetItemString(kwds, "name"));
    if (name_form) {
        static const char* kwlist[] = {"name", "z_index", NULL};
        const char* name = nullptr;
        PyObject* z_obj = nullptr;
        if (!PyArg_ParseTupleAndKeywords(args, kwds, "s|O", const_cast<char**>(kwlist),
                                         &name, &z_obj)) return NULL;
        int z_index = 0;
        if (z_obj && !z_index_from(z_obj, z_index)) return NULL;
        if (!*name) {
            PyErr_SetString(PyExc_ValueError, "layer name must not be empty");
            return NULL;
        }
        auto layer = viewport->getLayer(name);
        if (!layer) {
            layer = std::make_shared<MeshLayer>(name, z_index);
            Viewport3D::joinLayer(viewport, layer);
        } else if (z_obj) {
            // The caller asked for the layer `name` at z_index: an existing one moves there.
            layer->setZIndex(z_index);
        }
        return pyobject_for(layer);
    }

    static const char* kwlist[] = {"layer", NULL};
    PyObject* layer_obj = nullptr;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "O", const_cast<char**>(kwlist), &layer_obj)) return NULL;
    if (!PyObject_TypeCheck(layer_obj, &mcrfpydef::PyMeshLayerType)) {
        PyErr_SetString(PyExc_TypeError, "layer must be a MeshLayer (or a layer name)");
        return NULL;
    }
    auto* py_layer = (PyMeshLayerObject*)layer_obj;
    if (!layer_of(py_layer)) return NULL;
    if (attach(viewport, py_layer->data) < 0) return NULL;
    return Py_NewRef(layer_obj);
}

PyObject* PyMeshLayer::vp_layer(PyObject* vp, PyObject* args) {
    const char* name = nullptr;
    if (!PyArg_ParseTuple(args, "s", &name)) return NULL;
    auto layer = viewport_of(vp)->getLayer(name);
    if (!layer) Py_RETURN_NONE;
    return pyobject_for(layer);
}

PyObject* PyMeshLayer::vp_remove_layer(PyObject* vp, PyObject* args) {
    PyObject* arg = nullptr;
    if (!PyArg_ParseTuple(args, "O", &arg)) return NULL;
    const auto& viewport = viewport_of(vp);
    if (PyUnicode_Check(arg)) {
        const char* name = PyUnicode_AsUTF8(arg);
        if (!name) return NULL;
        auto layer = viewport->getLayer(name);
        if (!layer) {
            PyErr_Format(PyExc_KeyError, "Layer '%s' not found", name);
            return NULL;
        }
        viewport->removeLayer(layer);
        Py_RETURN_NONE;
    }
    if (PyObject_TypeCheck(arg, &mcrfpydef::PyMeshLayerType)) {
        // A layer that is not one of this viewport's is left alone (Grid.remove_layer)
        auto* py_layer = (PyMeshLayerObject*)arg;
        if (py_layer->data) viewport->removeLayer(py_layer->data);
        Py_RETURN_NONE;
    }
    PyErr_SetString(PyExc_TypeError, "layer must be a string (layer name) or a MeshLayer");
    return NULL;
}

PyObject* PyMeshLayer::vp_get_layers(PyObject* vp, void*) {
    // Wrapping allocates (a GC pass can run a finalizer that adds or removes layers):
    // iterate a private, sorted copy of the shared_ptrs, never the live vector (#558).
    std::vector<std::shared_ptr<MeshLayer>> layers = viewport_of(vp)->getLayers();
    std::stable_sort(layers.begin(), layers.end(),
                     [](const auto& a, const auto& b) { return a->getZIndex() < b->getZIndex(); });
    PyObject* tuple = PyTuple_New(layers.size());
    if (!tuple) return NULL;
    for (size_t i = 0; i < layers.size(); ++i) {
        PyObject* item = pyobject_for(layers[i]);
        if (!item) {
            Py_DECREF(tuple);
            return NULL;
        }
        PyTuple_SET_ITEM(tuple, i, item);
    }
    return tuple;
}

PyObject* PyMeshLayer::vp_build_terrain(PyObject* vp, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"layer_name", "heightmap", "y_scale", "cell_size", NULL};
    const char* name = nullptr;
    PyObject* hm = nullptr;
    float y_scale = 1.0f, cell_size = 1.0f;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "sO|ff", const_cast<char**>(kwlist),
                                     &name, &hm, &y_scale, &cell_size)) return NULL;
    // Validate before creating the layer, so a bad call leaves no empty layer behind
    TCOD_heightmap_t* map = terrain_args(hm, y_scale, cell_size);
    if (!map) return NULL;
    auto layer = layer_named(viewport_of(vp), name);
    if (!layer) return NULL;
    return build_terrain_on(*layer, map, y_scale, cell_size);
}

PyObject* PyMeshLayer::vp_apply_terrain_colors(PyObject* vp, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"layer_name", "r_map", "g_map", "b_map", NULL};
    const char* name = nullptr;
    PyObject *r = nullptr, *g = nullptr, *b = nullptr;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "sOOO", const_cast<char**>(kwlist),
                                     &name, &r, &g, &b)) return NULL;
    auto layer = viewport_of(vp)->getLayer(name);
    if (!layer) {
        PyErr_Format(PyExc_ValueError, "Layer '%s' not found", name);
        return NULL;
    }
    return apply_colors_on(*layer, r, g, b);
}

PyObject* PyMeshLayer::vp_add_mesh(PyObject* vp, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"layer_name", "model", "pos", "rotation", "scale", "color", "pitch", "roll", NULL};
    const char* name = nullptr;
    PyObject *modelObj = nullptr, *posObj = nullptr, *scaleObj = nullptr, *colorObj = nullptr;
    float rotation = 0.0f, pitch = 0.0f, roll = 0.0f;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "sOO|fOOff", const_cast<char**>(kwlist),
                                     &name, &modelObj, &posObj, &rotation, &scaleObj, &colorObj,
                                     &pitch, &roll)) return NULL;
    MeshArgs a;
    if (!parse_mesh_args(modelObj, posObj, rotation, scaleObj, colorObj, pitch, roll, a)) return NULL;
    auto layer = layer_named(viewport_of(vp), name);
    if (!layer) return NULL;
    return add_mesh_to(layer, a);
}

PyObject* PyMeshLayer::vp_clear_meshes(PyObject* vp, PyObject* args) {
    const char* name = nullptr;
    if (!PyArg_ParseTuple(args, "s", &name)) return NULL;
    auto layer = viewport_of(vp)->getLayer(name);
    if (!layer) {
        PyErr_Format(PyExc_ValueError, "Layer '%s' not found", name);
        return NULL;
    }
    layer->clearMeshes();
    Py_RETURN_NONE;
}

// =============================================================================
// MeshInstance handle
// =============================================================================

PyObject* PyMeshInstance::make(const std::shared_ptr<MeshLayer>& layer, uint64_t id) {
    auto* o = (PyMeshInstanceObject*)mcrfpydef::PyMeshInstanceType.tp_alloc(&mcrfpydef::PyMeshInstanceType, 0);
    if (!o) return NULL;
    new (&o->layer) std::shared_ptr<MeshLayer>(layer);
    o->id = id;
    return (PyObject*)o;
}

void PyMeshInstance::dealloc(PyMeshInstanceObject* self) {
    self->layer.~shared_ptr<MeshLayer>();
    Py_TYPE(self)->tp_free((PyObject*)self);
}

// The instance a handle names, or nullptr with ValueError set once it is gone.
static MeshInstance* instance_of(PyMeshInstanceObject* self) {
    MeshInstance* inst = self->layer ? self->layer->findMesh(self->id) : nullptr;
    if (!inst) {
        PyErr_Format(PyExc_ValueError,
                     "MeshInstance %llu is no longer on its layer (removed or cleared)",
                     (unsigned long long)self->id);
    }
    return inst;
}

PyObject* PyMeshInstance::repr(PyMeshInstanceObject* self) {
    std::ostringstream ss;
    ss << "<MeshInstance id=" << self->id;
    const MeshInstance* inst = self->layer ? self->layer->findMesh(self->id) : nullptr;
    if (!inst) {
        ss << " (removed)>";
    } else {
        if (!self->layer->getName().empty()) ss << " layer='" << self->layer->getName() << "'";
        ss << " pos=(" << inst->position.x << ", " << inst->position.y << ", " << inst->position.z << ")"
           << (inst->visible ? "" : " hidden") << ">";
    }
    return PyUnicode_FromString(ss.str().c_str());
}

Py_hash_t PyMeshInstance::hash(PyMeshInstanceObject* self) {
    Py_uhash_t h = (Py_uhash_t)(uintptr_t)self->layer.get();
    h ^= (Py_uhash_t)self->id * 1000003u;
    Py_hash_t r = (Py_hash_t)h;
    return r == -1 ? -2 : r;
}

PyObject* PyMeshInstance::richcompare(PyObject* a, PyObject* b, int op) {
    if ((op != Py_EQ && op != Py_NE) ||
        !PyObject_TypeCheck(a, &mcrfpydef::PyMeshInstanceType) ||
        !PyObject_TypeCheck(b, &mcrfpydef::PyMeshInstanceType)) {
        Py_RETURN_NOTIMPLEMENTED;
    }
    auto* x = (PyMeshInstanceObject*)a;
    auto* y = (PyMeshInstanceObject*)b;
    bool eq = x->layer == y->layer && x->id == y->id;
    return PyBool_FromLong(op == Py_EQ ? eq : !eq);
}

static PyObject* MeshInstance_remove(PyMeshInstanceObject* self, PyObject* Py_UNUSED(args)) {
    if (!instance_of(self)) return NULL;
    self->layer->removeMesh(self->id);
    Py_RETURN_NONE;
}

PyMethodDef PyMeshInstance::methods[] = {
    {"remove", (PyCFunction)MeshInstance_remove, METH_NOARGS,
     MCRF_METHOD(MeshInstance, remove,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Remove this instance from its layer. Other instances keep their ids."),
         MCRF_RAISES("ValueError", "the instance was already removed")
     )},
    {NULL}
};

static PyObject* MeshInstance_get_id(PyMeshInstanceObject* self, void*) {
    return PyLong_FromUnsignedLongLong(self->id);
}

static PyObject* MeshInstance_get_layer(PyMeshInstanceObject* self, void*) {
    return PyMeshLayer::pyobject_for(self->layer);
}

static PyObject* MeshInstance_get_model(PyMeshInstanceObject* self, void*) {
    MeshInstance* inst = instance_of(self);
    if (!inst) return NULL;
    return mcrf::Model3D::pyobject_for(inst->model);
}

static PyObject* MeshInstance_get_pos(PyMeshInstanceObject* self, void*) {
    MeshInstance* inst = instance_of(self);
    if (!inst) return NULL;
    return Py_BuildValue("(fff)", inst->position.x, inst->position.y, inst->position.z);
}

static int MeshInstance_set_pos(PyMeshInstanceObject* self, PyObject* value, void*) {
    if (!value) {
        PyErr_SetString(PyExc_AttributeError, "cannot delete pos");
        return -1;
    }
    vec3 p;
    if (!parse_pos(value, p)) return -1;
    MeshInstance* inst = instance_of(self);
    if (!inst) return -1;
    inst->position = p;
    return 0;
}

// rotation / pitch / roll share one getter/setter, selected by closure
enum AngleField { ANGLE_ROTATION = 0, ANGLE_PITCH = 1, ANGLE_ROLL = 2 };
static const char* angle_name(void* closure) {
    switch ((intptr_t)closure) {
        case ANGLE_PITCH: return "pitch";
        case ANGLE_ROLL: return "roll";
        default: return "rotation";
    }
}
static float& angle_ref(MeshInstance& inst, void* closure) {
    switch ((intptr_t)closure) {
        case ANGLE_PITCH: return inst.pitch;
        case ANGLE_ROLL: return inst.roll;
        default: return inst.rotation;
    }
}

static PyObject* MeshInstance_get_angle(PyMeshInstanceObject* self, void* closure) {
    MeshInstance* inst = instance_of(self);
    if (!inst) return NULL;
    return PyFloat_FromDouble(angle_ref(*inst, closure));
}

static int MeshInstance_set_angle(PyMeshInstanceObject* self, PyObject* value, void* closure) {
    if (!value) {
        PyErr_Format(PyExc_AttributeError, "cannot delete %s", angle_name(closure));
        return -1;
    }
    float deg;
    if (!parse_angle(value, deg, angle_name(closure))) return -1;
    MeshInstance* inst = instance_of(self);
    if (!inst) return -1;
    angle_ref(*inst, closure) = deg;
    return 0;
}

static PyObject* MeshInstance_get_scale(PyMeshInstanceObject* self, void*) {
    MeshInstance* inst = instance_of(self);
    if (!inst) return NULL;
    return Py_BuildValue("(fff)", inst->scale.x, inst->scale.y, inst->scale.z);
}

static int MeshInstance_set_scale(PyMeshInstanceObject* self, PyObject* value, void*) {
    if (!value) {
        PyErr_SetString(PyExc_AttributeError, "cannot delete scale");
        return -1;
    }
    vec3 s;
    if (!mcrf::Entity3D::parseScale(value, s)) return -1;
    MeshInstance* inst = instance_of(self);
    if (!inst) return -1;
    inst->scale = s;
    return 0;
}

static PyObject* MeshInstance_get_color(PyMeshInstanceObject* self, void*) {
    MeshInstance* inst = instance_of(self);
    if (!inst) return NULL;
    if (!inst->tinted) Py_RETURN_NONE;
    auto ch = [](float f) { return (std::uint8_t)std::lround(std::clamp(f, 0.0f, 1.0f) * 255.0f); };
    return PyColor(mcrf::Color(ch(inst->tint.x), ch(inst->tint.y), ch(inst->tint.z), ch(inst->tint.w))).pyObject();
}

static int MeshInstance_set_color(PyMeshInstanceObject* self, PyObject* value, void*) {
    if (!value) {
        PyErr_SetString(PyExc_AttributeError, "cannot delete color (assign None to remove the tint)");
        return -1;
    }
    bool tinted = value != Py_None;
    mcrf::Color c;
    if (tinted && !PyColor::to_color(value, c)) return -1;
    MeshInstance* inst = instance_of(self);
    if (!inst) return -1;
    inst->tinted = tinted;
    inst->tint = tinted ? vec4(c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f)
                        : vec4(1.0f, 1.0f, 1.0f, 1.0f);
    return 0;
}

static PyObject* MeshInstance_get_visible(PyMeshInstanceObject* self, void*) {
    MeshInstance* inst = instance_of(self);
    if (!inst) return NULL;
    return PyBool_FromLong(inst->visible);
}

static int MeshInstance_set_visible(PyMeshInstanceObject* self, PyObject* value, void*) {
    if (!value) {
        PyErr_SetString(PyExc_AttributeError, "cannot delete visible");
        return -1;
    }
    int v = PyObject_IsTrue(value);
    if (v < 0) return -1;
    MeshInstance* inst = instance_of(self);
    if (!inst) return -1;
    inst->visible = v != 0;
    return 0;
}

PyGetSetDef PyMeshInstance::getsetters[] = {
    {"id", (getter)MeshInstance_get_id, NULL,
     MCRF_PROPERTY(id, "Stable id within the layer (int, read-only). Never reused; valid after the "
                       "instance is removed, for MeshLayer.mesh(id) to report it gone."), NULL},
    {"layer", (getter)MeshInstance_get_layer, NULL,
     MCRF_PROPERTY(layer, "The MeshLayer holding the instance (MeshLayer, read-only)."), NULL},
    {"model", (getter)MeshInstance_get_model, NULL,
     MCRF_PROPERTY(model, "The Model3D drawn (Model3D, read-only)."), NULL},
    {"pos", (getter)MeshInstance_get_pos, (setter)MeshInstance_set_pos,
     MCRF_PROPERTY(pos, "World position (tuple[float, float, float]) as (x, y, z); finite numbers."), NULL},
    {"rotation", (getter)MeshInstance_get_angle, (setter)MeshInstance_set_angle,
     MCRF_PROPERTY(rotation, "Yaw in degrees about the Y axis (float). 0 faces +Z, positive turns toward +X."),
     (void*)ANGLE_ROTATION},
    {"pitch", (getter)MeshInstance_get_angle, (setter)MeshInstance_set_angle,
     MCRF_PROPERTY(pitch, "Nose-up tilt in degrees about the instance's own X axis (float)."),
     (void*)ANGLE_PITCH},
    {"roll", (getter)MeshInstance_get_angle, (setter)MeshInstance_set_angle,
     MCRF_PROPERTY(roll, "Right-side-down tilt in degrees about the instance's own Z axis (float)."),
     (void*)ANGLE_ROLL},
    {"scale", (getter)MeshInstance_get_scale, (setter)MeshInstance_set_scale,
     MCRF_PROPERTY(scale, "Per-axis scale (tuple[float, float, float]). Set a float for uniform scale; "
                          "every factor > 0."), NULL},
    {"color", (getter)MeshInstance_get_color, (setter)MeshInstance_set_color,
     MCRF_PROPERTY(color, "Tint multiplied into the model's vertex colour (Color | None). None draws "
                          "the model as it is."), NULL},
    {"visible", (getter)MeshInstance_get_visible, (setter)MeshInstance_set_visible,
     MCRF_PROPERTY(visible, "Whether the instance is drawn (bool)."), NULL},
    {NULL}
};
