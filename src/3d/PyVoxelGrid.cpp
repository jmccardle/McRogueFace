// PyVoxelGrid.cpp - Python bindings for VoxelGrid implementation
// Part of McRogueFace 3D Extension - Milestone 9

#include "PyVoxelGrid.h"
#include <cmath>
#include <limits>
#include "PyWrap.h"
#include "../McRFPy_API.h"
#include "../PyColor.h"
#include "UIGridPathfinding.h"
#include <sstream>

// =============================================================================
// Python type interface
// =============================================================================


// Fetch n items of a sequence as new references. PySequence_GetItem returns NULL (exception set)
// when a sequence's __len__ disagrees with its __getitem__ (a list subclass that lies), so every
// item is checked before use; on failure nothing is left held (#560).
static bool fetch_items(PyObject* seq, int n, PyObject** out) {
    for (int i = 0; i < n; i++) {
        out[i] = PySequence_GetItem(seq, i);
        if (!out[i]) {
            for (int k = 0; k < i; k++) Py_DECREF(out[k]);
            return false;
        }
    }
    return true;
}

PyObject* PyVoxelGrid::pynew(PyTypeObject* type, PyObject* args, PyObject* kwds) {
    PyVoxelGridObject* self = (PyVoxelGridObject*)type->tp_alloc(type, 0);
    if (self) {
        self->data = nullptr;  // Will be initialized in init
        self->weakreflist = nullptr;
    }
    return (PyObject*)self;
}

int PyVoxelGrid::init(PyVoxelGridObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"size", "cell_size", "pitch", "roll", nullptr};

    PyObject* size_obj = nullptr;
    float cell_size = 1.0f;
    float pitch = 0.0f;
    float roll = 0.0f;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "O|fff", const_cast<char**>(kwlist),
                                      &size_obj, &cell_size, &pitch, &roll)) {
        return -1;
    }
    if (!std::isfinite(pitch) || !std::isfinite(roll)) {
        PyErr_SetString(PyExc_ValueError, "pitch and roll must be finite");
        return -1;
    }

    // Parse size tuple
    if (!PyTuple_Check(size_obj) && !PyList_Check(size_obj)) {
        PyErr_SetString(PyExc_TypeError, "size must be a tuple or list of 3 integers");
        return -1;
    }

    if (PySequence_Size(size_obj) != 3) {
        PyErr_SetString(PyExc_ValueError, "size must have exactly 3 elements (width, height, depth)");
        return -1;
    }

    int width = 0, height = 0, depth = 0;

    PyObject* sz_items[3];
    if (!fetch_items(size_obj, 3, sz_items)) return -1;
    PyObject* w_obj = sz_items[0];
    PyObject* h_obj = sz_items[1];
    PyObject* d_obj = sz_items[2];

    bool valid = true;
    if (PyLong_Check(w_obj)) width = PyLong_AsInt(w_obj); else valid = false;
    if (PyLong_Check(h_obj)) height = PyLong_AsInt(h_obj); else valid = false;
    if (PyLong_Check(d_obj)) depth = PyLong_AsInt(d_obj); else valid = false;

    Py_DECREF(w_obj);
    Py_DECREF(h_obj);
    Py_DECREF(d_obj);

    // PyLong_AsInt: a Python int outside C int raises OverflowError (#722: it was truncated)
    if (PyErr_Occurred()) return -1;
    if (!valid) {
        PyErr_SetString(PyExc_TypeError, "size elements must be integers");
        return -1;
    }

    if (!std::isfinite(cell_size) || cell_size <= 0.0f) {
        PyErr_SetString(PyExc_ValueError, "cell_size must be a positive finite number");
        return -1;
    }

    // Create the VoxelGrid. The size limits live in VoxelGrid::checkDimensions (#722), the
    // one place that also checks load() / from_bytes().
    try {
        mcrf::VoxelGrid::checkDimensions(width, height, depth);
        self->data = std::make_shared<mcrf::VoxelGrid>(width, height, depth, cell_size);
        self->data->setPitch(pitch);
        self->data->setRoll(roll);
    } catch (const std::invalid_argument& e) {
        PyErr_SetString(PyExc_ValueError, e.what());
        return -1;
    } catch (const std::bad_alloc&) {
        PyErr_NoMemory();
        return -1;
    } catch (const std::exception& e) {
        PyErr_SetString(PyExc_RuntimeError, e.what());
        return -1;
    }

    return 0;
}

void PyVoxelGrid::dealloc(PyVoxelGridObject* self) {
    PyObject_GC_UnTrack(self);
    if (self->weakreflist != nullptr) {
        PyObject_ClearWeakRefs((PyObject*)self);
    }
    self->data.reset();
    Py_TYPE(self)->tp_free((PyObject*)self);
}

PyObject* PyVoxelGrid::repr(PyObject* obj) {
    PyVoxelGridObject* self = (PyVoxelGridObject*)obj;
    if (!self->data) {
        return PyUnicode_FromString("<VoxelGrid (uninitialized)>");
    }

    std::ostringstream oss;
    oss << "<VoxelGrid " << self->data->width() << "x"
        << self->data->height() << "x" << self->data->depth()
        << " cells=" << self->data->totalVoxels()
        << " materials=" << self->data->materialCount()
        << " non_air=" << self->data->countNonAir() << ">";
    return PyUnicode_FromString(oss.str().c_str());
}

// =============================================================================
// Properties - dimensions (read-only)
// =============================================================================

PyObject* PyVoxelGrid::get_size(PyVoxelGridObject* self, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }
    return Py_BuildValue("(iii)", self->data->width(), self->data->height(), self->data->depth());
}

PyObject* PyVoxelGrid::get_width(PyVoxelGridObject* self, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }
    return PyLong_FromLong(self->data->width());
}

PyObject* PyVoxelGrid::get_height(PyVoxelGridObject* self, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }
    return PyLong_FromLong(self->data->height());
}

PyObject* PyVoxelGrid::get_depth(PyVoxelGridObject* self, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }
    return PyLong_FromLong(self->data->depth());
}

PyObject* PyVoxelGrid::get_cell_size(PyVoxelGridObject* self, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }
    return PyFloat_FromDouble(self->data->cellSize());
}

PyObject* PyVoxelGrid::get_material_count(PyVoxelGridObject* self, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }
    return PyLong_FromSize_t(self->data->materialCount());
}

// =============================================================================
// Properties - transform (read-write)
// =============================================================================

PyObject* PyVoxelGrid::get_offset(PyVoxelGridObject* self, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }
    mcrf::vec3 offset = self->data->getOffset();
    return Py_BuildValue("(fff)", offset.x, offset.y, offset.z);
}

int PyVoxelGrid::set_offset(PyVoxelGridObject* self, PyObject* value, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return -1;
    }

    if (!PyTuple_Check(value) && !PyList_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "offset must be a tuple or list of 3 floats");
        return -1;
    }

    if (PySequence_Size(value) != 3) {
        PyErr_SetString(PyExc_ValueError, "offset must have exactly 3 elements (x, y, z)");
        return -1;
    }

    float x = 0, y = 0, z = 0;
    PyObject* off_items[3];
    if (!fetch_items(value, 3, off_items)) return -1;
    PyObject* x_obj = off_items[0];
    PyObject* y_obj = off_items[1];
    PyObject* z_obj = off_items[2];

    const bool valid = mcrf::to_float(x_obj, x, "offset element") &&
                       mcrf::to_float(y_obj, y, "offset element") &&
                       mcrf::to_float(z_obj, z, "offset element");

    Py_DECREF(x_obj);
    Py_DECREF(y_obj);
    Py_DECREF(z_obj);

    if (!valid) return -1;  // the converter's exception (TypeError / ValueError / OverflowError)

    self->data->setOffset(x, y, z);
    return 0;
}

PyObject* PyVoxelGrid::get_rotation(PyVoxelGridObject* self, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }
    return PyFloat_FromDouble(self->data->getRotation());
}

PyObject* PyVoxelGrid::get_pitch(PyVoxelGridObject* self, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }
    return PyFloat_FromDouble(self->data->getPitch());
}

int PyVoxelGrid::set_pitch(PyVoxelGridObject* self, PyObject* value, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return -1;
    }
    float v;
    if (!mcrf::to_float(value, v, "pitch")) return -1;
    self->data->setPitch(v);
    return 0;
}

PyObject* PyVoxelGrid::get_roll(PyVoxelGridObject* self, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }
    return PyFloat_FromDouble(self->data->getRoll());
}

int PyVoxelGrid::set_roll(PyVoxelGridObject* self, PyObject* value, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return -1;
    }
    float v;
    if (!mcrf::to_float(value, v, "roll")) return -1;
    self->data->setRoll(v);
    return 0;
}

int PyVoxelGrid::set_rotation(PyVoxelGridObject* self, PyObject* value, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return -1;
    }

    float rotation;
    if (!mcrf::to_float(value, rotation, "rotation")) return -1;
    self->data->setRotation(rotation);
    return 0;
}

// Greedy meshing (Milestone 13)
PyObject* PyVoxelGrid::get_greedy_meshing(PyVoxelGridObject* self, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }
    return PyBool_FromLong(self->data->isGreedyMeshingEnabled());
}

int PyVoxelGrid::set_greedy_meshing(PyVoxelGridObject* self, PyObject* value, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return -1;
    }

    if (!PyBool_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "greedy_meshing must be a boolean");
        return -1;
    }

    bool enabled = (value == Py_True);
    self->data->setGreedyMeshing(enabled);
    return 0;
}

// Visible property
PyObject* PyVoxelGrid::get_visible(PyVoxelGridObject* self, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }
    return PyBool_FromLong(self->data->isVisible());
}

int PyVoxelGrid::set_visible(PyVoxelGridObject* self, PyObject* value, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return -1;
    }

    if (!PyBool_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "visible must be a boolean");
        return -1;
    }

    self->data->setVisible(value == Py_True);
    return 0;
}

// =============================================================================
// Voxel access methods
// =============================================================================

PyObject* PyVoxelGrid::get(PyVoxelGridObject* self, PyObject* args) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }

    int x, y, z;
    if (!PyArg_ParseTuple(args, "iii", &x, &y, &z)) {
        return nullptr;
    }

    // Bounds check with warning (returns 0 for out-of-bounds, like C++ API)
    if (!self->data->isValid(x, y, z)) {
        // Return 0 (air) for out-of-bounds, matching C++ behavior
        return PyLong_FromLong(0);
    }

    return PyLong_FromLong(self->data->get(x, y, z));
}

PyObject* PyVoxelGrid::set(PyVoxelGridObject* self, PyObject* args) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }

    int x, y, z, material;
    if (!PyArg_ParseTuple(args, "iiii", &x, &y, &z, &material)) {
        return nullptr;
    }

    if (material < 0 || material > 255) {
        PyErr_SetString(PyExc_ValueError, "material must be 0-255");
        return nullptr;
    }

    // Bounds check - silently ignore out-of-bounds, like C++ API
    self->data->set(x, y, z, static_cast<uint8_t>(material));
    Py_RETURN_NONE;
}

// =============================================================================
// Material methods
// =============================================================================

PyObject* PyVoxelGrid::add_material(PyVoxelGridObject* self, PyObject* args, PyObject* kwds) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }

    static const char* kwlist[] = {"name", "color", "sprite_index", "transparent", "path_cost", nullptr};

    const char* name = nullptr;
    PyObject* color_obj = nullptr;
    int sprite_index = -1;
    int transparent = 0;  // Python bool maps to int
    double path_cost = 1.0;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "s|Oipd", const_cast<char**>(kwlist),
                                      &name, &color_obj, &sprite_index, &transparent, &path_cost)) {
        return nullptr;
    }
    // #636/#670: projected straight into nav cell costs
    if (!UIGridPathfinding::ValidateNavCost(path_cost, "path_cost")) return nullptr;

    // Default color is white
    mcrf::Color color = mcrf::Color::White;

    // Parse color if provided
    if (color_obj && color_obj != Py_None) {
        if (!PyColor::to_color(color_obj, color)) return nullptr;  // #450
    }

    try {
        uint8_t id = self->data->addMaterial(name, color, sprite_index, transparent != 0,
                                             static_cast<float>(path_cost));
        return PyLong_FromLong(id);
    } catch (const std::exception& e) {
        PyErr_SetString(PyExc_RuntimeError, e.what());
        return nullptr;
    }
}

PyObject* PyVoxelGrid::get_material(PyVoxelGridObject* self, PyObject* args) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }

    int id;
    if (!PyArg_ParseTuple(args, "i", &id)) {
        return nullptr;
    }

    if (id < 0 || id > 255) {
        PyErr_SetString(PyExc_ValueError, "material id must be 0-255");
        return nullptr;
    }

    const mcrf::VoxelMaterial& mat = self->data->getMaterial(static_cast<uint8_t>(id));

    // Create color object
    PyObject* color_type = (PyObject*)&mcrfpydef::PyColorType;

    PyObject* color_obj = PyObject_Call(color_type,
        mcrf::PyRef(Py_BuildValue("(iiii)", mat.color.r, mat.color.g, mat.color.b, mat.color.a)).get(),
        nullptr);

    if (!color_obj) {
        return nullptr;
    }

    // Build result dict
    PyObject* result = Py_BuildValue("{s:s, s:N, s:i, s:O, s:f}",
        "name", mat.name.c_str(),
        "color", color_obj,
        "sprite_index", mat.spriteIndex,
        "transparent", mat.transparent ? Py_True : Py_False,
        "path_cost", mat.pathCost);

    return result;
}

// =============================================================================
// Bulk operations
// =============================================================================

PyObject* PyVoxelGrid::fill(PyVoxelGridObject* self, PyObject* args) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }

    int material;
    if (!PyArg_ParseTuple(args, "i", &material)) {
        return nullptr;
    }

    if (material < 0 || material > 255) {
        PyErr_SetString(PyExc_ValueError, "material must be 0-255");
        return nullptr;
    }

    self->data->fill(static_cast<uint8_t>(material));
    Py_RETURN_NONE;
}

PyObject* PyVoxelGrid::clear(PyVoxelGridObject* self, PyObject* Py_UNUSED(args)) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }

    self->data->clear();
    Py_RETURN_NONE;
}

PyObject* PyVoxelGrid::fill_box(PyVoxelGridObject* self, PyObject* args) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }

    PyObject* min_obj = nullptr;
    PyObject* max_obj = nullptr;
    int material;

    if (!PyArg_ParseTuple(args, "OOi", &min_obj, &max_obj, &material)) {
        return nullptr;
    }

    if (material < 0 || material > 255) {
        PyErr_SetString(PyExc_ValueError, "material must be 0-255");
        return nullptr;
    }

    // Parse min tuple (x0, y0, z0)
    if (!PyTuple_Check(min_obj) && !PyList_Check(min_obj)) {
        PyErr_SetString(PyExc_TypeError, "min_coord must be a tuple or list of 3 integers");
        return nullptr;
    }
    if (PySequence_Size(min_obj) != 3) {
        PyErr_SetString(PyExc_ValueError, "min_coord must have exactly 3 elements");
        return nullptr;
    }

    // Parse max tuple (x1, y1, z1)
    if (!PyTuple_Check(max_obj) && !PyList_Check(max_obj)) {
        PyErr_SetString(PyExc_TypeError, "max_coord must be a tuple or list of 3 integers");
        return nullptr;
    }
    if (PySequence_Size(max_obj) != 3) {
        PyErr_SetString(PyExc_ValueError, "max_coord must have exactly 3 elements");
        return nullptr;
    }

    int x0, y0, z0, x1, y1, z1;
    PyObject* items[6];

    // PySequence_GetItem on a list subclass with a lying __len__ returns NULL (#560)
    if (!fetch_items(min_obj, 3, items)) return nullptr;
    if (!fetch_items(max_obj, 3, items + 3)) {
        for (int k = 0; k < 3; k++) Py_DECREF(items[k]);
        return nullptr;
    }

    bool valid = true;
    if (PyLong_Check(items[0])) x0 = PyLong_AsInt(items[0]); else valid = false;
    if (PyLong_Check(items[1])) y0 = PyLong_AsInt(items[1]); else valid = false;
    if (PyLong_Check(items[2])) z0 = PyLong_AsInt(items[2]); else valid = false;
    if (PyLong_Check(items[3])) x1 = PyLong_AsInt(items[3]); else valid = false;
    if (PyLong_Check(items[4])) y1 = PyLong_AsInt(items[4]); else valid = false;
    if (PyLong_Check(items[5])) z1 = PyLong_AsInt(items[5]); else valid = false;

    for (int i = 0; i < 6; i++) Py_DECREF(items[i]);

    // PyLong_AsInt: a Python int outside C int raises OverflowError (#722: it was truncated)
    if (PyErr_Occurred()) return nullptr;
    if (!valid) {
        PyErr_SetString(PyExc_TypeError, "coordinate elements must be integers");
        return nullptr;
    }

    self->data->fillBox(x0, y0, z0, x1, y1, z1, static_cast<uint8_t>(material));
    Py_RETURN_NONE;
}

// =============================================================================
// Mesh caching methods (Milestone 10)
// =============================================================================

PyObject* PyVoxelGrid::get_vertex_count(PyVoxelGridObject* self, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }
    return PyLong_FromSize_t(self->data->vertexCount());
}

PyObject* PyVoxelGrid::get_gpu_upload_count(PyVoxelGridObject* self, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }
    return PyLong_FromUnsignedLongLong(self->data->gpuUploadCount());
}

PyObject* PyVoxelGrid::rebuild_mesh(PyVoxelGridObject* self, PyObject* Py_UNUSED(args)) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }

    try {
        self->data->rebuildMesh();
    } catch (const std::bad_alloc&) {
        // A large grid with many exposed faces can need more vertex memory than there is.
        self->data->markDirty();
        return PyErr_NoMemory();
    }
    Py_RETURN_NONE;
}

// =============================================================================
// Statistics
// =============================================================================

PyObject* PyVoxelGrid::count_non_air(PyVoxelGridObject* self, PyObject* Py_UNUSED(args)) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }

    return PyLong_FromSize_t(self->data->countNonAir());
}

PyObject* PyVoxelGrid::count_material(PyVoxelGridObject* self, PyObject* args) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }

    int material;
    if (!PyArg_ParseTuple(args, "i", &material)) {
        return nullptr;
    }

    if (material < 0 || material > 255) {
        PyErr_SetString(PyExc_ValueError, "material must be 0-255");
        return nullptr;
    }

    return PyLong_FromSize_t(self->data->countMaterial(static_cast<uint8_t>(material)));
}

// =============================================================================
// Bulk operations - Milestone 11
// =============================================================================

PyObject* PyVoxelGrid::fill_box_hollow(PyVoxelGridObject* self, PyObject* args, PyObject* kwds) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }

    static const char* kwlist[] = {"min_coord", "max_coord", "material", "thickness", nullptr};

    PyObject* min_obj = nullptr;
    PyObject* max_obj = nullptr;
    int material;
    int thickness = 1;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "OOi|i", const_cast<char**>(kwlist),
                                      &min_obj, &max_obj, &material, &thickness)) {
        return nullptr;
    }

    if (material < 0 || material > 255) {
        PyErr_SetString(PyExc_ValueError, "material must be 0-255");
        return nullptr;
    }

    if (thickness < 1) {
        PyErr_SetString(PyExc_ValueError, "thickness must be >= 1");
        return nullptr;
    }

    // Parse coordinates
    if (!PyTuple_Check(min_obj) && !PyList_Check(min_obj)) {
        PyErr_SetString(PyExc_TypeError, "min_coord must be a tuple or list of 3 integers");
        return nullptr;
    }
    if (!PyTuple_Check(max_obj) && !PyList_Check(max_obj)) {
        PyErr_SetString(PyExc_TypeError, "max_coord must be a tuple or list of 3 integers");
        return nullptr;
    }
    if (PySequence_Size(min_obj) != 3 || PySequence_Size(max_obj) != 3) {
        PyErr_SetString(PyExc_ValueError, "coordinates must have exactly 3 elements");
        return nullptr;
    }

    int x0, y0, z0, x1, y1, z1;
    PyObject* items[6];
    // PySequence_GetItem on a list subclass with a lying __len__ returns NULL (#560)
    if (!fetch_items(min_obj, 3, items)) return nullptr;
    if (!fetch_items(max_obj, 3, items + 3)) {
        for (int k = 0; k < 3; k++) Py_DECREF(items[k]);
        return nullptr;
    }

    bool valid = true;
    if (PyLong_Check(items[0])) x0 = PyLong_AsInt(items[0]); else valid = false;
    if (PyLong_Check(items[1])) y0 = PyLong_AsInt(items[1]); else valid = false;
    if (PyLong_Check(items[2])) z0 = PyLong_AsInt(items[2]); else valid = false;
    if (PyLong_Check(items[3])) x1 = PyLong_AsInt(items[3]); else valid = false;
    if (PyLong_Check(items[4])) y1 = PyLong_AsInt(items[4]); else valid = false;
    if (PyLong_Check(items[5])) z1 = PyLong_AsInt(items[5]); else valid = false;

    for (int i = 0; i < 6; i++) Py_DECREF(items[i]);

    // PyLong_AsInt: a Python int outside C int raises OverflowError (#722: it was truncated)
    if (PyErr_Occurred()) return nullptr;
    if (!valid) {
        PyErr_SetString(PyExc_TypeError, "coordinate elements must be integers");
        return nullptr;
    }

    self->data->fillBoxHollow(x0, y0, z0, x1, y1, z1, static_cast<uint8_t>(material), thickness);
    Py_RETURN_NONE;
}

PyObject* PyVoxelGrid::fill_sphere(PyVoxelGridObject* self, PyObject* args) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }

    PyObject* center_obj = nullptr;
    int radius;
    int material;

    if (!PyArg_ParseTuple(args, "Oii", &center_obj, &radius, &material)) {
        return nullptr;
    }

    if (material < 0 || material > 255) {
        PyErr_SetString(PyExc_ValueError, "material must be 0-255");
        return nullptr;
    }

    if (radius < 0) {
        PyErr_SetString(PyExc_ValueError, "radius must be >= 0");
        return nullptr;
    }

    if (!PyTuple_Check(center_obj) && !PyList_Check(center_obj)) {
        PyErr_SetString(PyExc_TypeError, "center must be a tuple or list of 3 integers");
        return nullptr;
    }
    if (PySequence_Size(center_obj) != 3) {
        PyErr_SetString(PyExc_ValueError, "center must have exactly 3 elements");
        return nullptr;
    }

    int cx, cy, cz;
    PyObject* items[3];
    if (!fetch_items(center_obj, 3, items)) return nullptr;

    bool valid = true;
    if (PyLong_Check(items[0])) cx = PyLong_AsInt(items[0]); else valid = false;
    if (PyLong_Check(items[1])) cy = PyLong_AsInt(items[1]); else valid = false;
    if (PyLong_Check(items[2])) cz = PyLong_AsInt(items[2]); else valid = false;

    for (int i = 0; i < 3; i++) Py_DECREF(items[i]);

    // PyLong_AsInt: a Python int outside C int raises OverflowError (#722: it was truncated)
    if (PyErr_Occurred()) return nullptr;
    if (!valid) {
        PyErr_SetString(PyExc_TypeError, "center elements must be integers");
        return nullptr;
    }

    self->data->fillSphere(cx, cy, cz, radius, static_cast<uint8_t>(material));
    Py_RETURN_NONE;
}

PyObject* PyVoxelGrid::fill_cylinder(PyVoxelGridObject* self, PyObject* args) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }

    PyObject* base_obj = nullptr;
    int radius;
    int height;
    int material;

    if (!PyArg_ParseTuple(args, "Oiii", &base_obj, &radius, &height, &material)) {
        return nullptr;
    }

    if (material < 0 || material > 255) {
        PyErr_SetString(PyExc_ValueError, "material must be 0-255");
        return nullptr;
    }

    if (radius < 0) {
        PyErr_SetString(PyExc_ValueError, "radius must be >= 0");
        return nullptr;
    }

    if (height < 1) {
        PyErr_SetString(PyExc_ValueError, "height must be >= 1");
        return nullptr;
    }

    if (!PyTuple_Check(base_obj) && !PyList_Check(base_obj)) {
        PyErr_SetString(PyExc_TypeError, "base_pos must be a tuple or list of 3 integers");
        return nullptr;
    }
    if (PySequence_Size(base_obj) != 3) {
        PyErr_SetString(PyExc_ValueError, "base_pos must have exactly 3 elements");
        return nullptr;
    }

    int cx, cy, cz;
    PyObject* items[3];
    if (!fetch_items(base_obj, 3, items)) return nullptr;

    bool valid = true;
    if (PyLong_Check(items[0])) cx = PyLong_AsInt(items[0]); else valid = false;
    if (PyLong_Check(items[1])) cy = PyLong_AsInt(items[1]); else valid = false;
    if (PyLong_Check(items[2])) cz = PyLong_AsInt(items[2]); else valid = false;

    for (int i = 0; i < 3; i++) Py_DECREF(items[i]);

    // PyLong_AsInt: a Python int outside C int raises OverflowError (#722: it was truncated)
    if (PyErr_Occurred()) return nullptr;
    if (!valid) {
        PyErr_SetString(PyExc_TypeError, "base_pos elements must be integers");
        return nullptr;
    }

    self->data->fillCylinder(cx, cy, cz, radius, height, static_cast<uint8_t>(material));
    Py_RETURN_NONE;
}

PyObject* PyVoxelGrid::fill_noise(PyVoxelGridObject* self, PyObject* args, PyObject* kwds) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }

    static const char* kwlist[] = {"min_coord", "max_coord", "material", "threshold", "scale", "seed", nullptr};

    PyObject* min_obj = nullptr;
    PyObject* max_obj = nullptr;
    int material;
    float threshold = 0.5f;
    float scale = 0.1f;
    unsigned int seed = 0;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "OOi|ffI", const_cast<char**>(kwlist),
                                      &min_obj, &max_obj, &material, &threshold, &scale, &seed)) {
        return nullptr;
    }

    if (material < 0 || material > 255) {
        PyErr_SetString(PyExc_ValueError, "material must be 0-255");
        return nullptr;
    }

    // Parse coordinates
    if (!PyTuple_Check(min_obj) && !PyList_Check(min_obj)) {
        PyErr_SetString(PyExc_TypeError, "min_coord must be a tuple or list of 3 integers");
        return nullptr;
    }
    if (!PyTuple_Check(max_obj) && !PyList_Check(max_obj)) {
        PyErr_SetString(PyExc_TypeError, "max_coord must be a tuple or list of 3 integers");
        return nullptr;
    }
    if (PySequence_Size(min_obj) != 3 || PySequence_Size(max_obj) != 3) {
        PyErr_SetString(PyExc_ValueError, "coordinates must have exactly 3 elements");
        return nullptr;
    }

    int x0, y0, z0, x1, y1, z1;
    PyObject* items[6];
    // PySequence_GetItem on a list subclass with a lying __len__ returns NULL (#560)
    if (!fetch_items(min_obj, 3, items)) return nullptr;
    if (!fetch_items(max_obj, 3, items + 3)) {
        for (int k = 0; k < 3; k++) Py_DECREF(items[k]);
        return nullptr;
    }

    bool valid = true;
    if (PyLong_Check(items[0])) x0 = PyLong_AsInt(items[0]); else valid = false;
    if (PyLong_Check(items[1])) y0 = PyLong_AsInt(items[1]); else valid = false;
    if (PyLong_Check(items[2])) z0 = PyLong_AsInt(items[2]); else valid = false;
    if (PyLong_Check(items[3])) x1 = PyLong_AsInt(items[3]); else valid = false;
    if (PyLong_Check(items[4])) y1 = PyLong_AsInt(items[4]); else valid = false;
    if (PyLong_Check(items[5])) z1 = PyLong_AsInt(items[5]); else valid = false;

    for (int i = 0; i < 6; i++) Py_DECREF(items[i]);

    // PyLong_AsInt: a Python int outside C int raises OverflowError (#722: it was truncated)
    if (PyErr_Occurred()) return nullptr;
    if (!valid) {
        PyErr_SetString(PyExc_TypeError, "coordinate elements must be integers");
        return nullptr;
    }

    try {
        self->data->fillNoise(x0, y0, z0, x1, y1, z1, static_cast<uint8_t>(material), threshold, scale, seed);
    } catch (const std::invalid_argument& e) {
        PyErr_SetString(PyExc_ValueError, e.what());
        return nullptr;
    }
    Py_RETURN_NONE;
}

// =============================================================================
// Copy/paste operations - Milestone 11
// =============================================================================

PyObject* PyVoxelGrid::copy_region(PyVoxelGridObject* self, PyObject* args) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }

    PyObject* min_obj = nullptr;
    PyObject* max_obj = nullptr;

    if (!PyArg_ParseTuple(args, "OO", &min_obj, &max_obj)) {
        return nullptr;
    }

    // Parse coordinates
    if (!PyTuple_Check(min_obj) && !PyList_Check(min_obj)) {
        PyErr_SetString(PyExc_TypeError, "min_coord must be a tuple or list of 3 integers");
        return nullptr;
    }
    if (!PyTuple_Check(max_obj) && !PyList_Check(max_obj)) {
        PyErr_SetString(PyExc_TypeError, "max_coord must be a tuple or list of 3 integers");
        return nullptr;
    }
    if (PySequence_Size(min_obj) != 3 || PySequence_Size(max_obj) != 3) {
        PyErr_SetString(PyExc_ValueError, "coordinates must have exactly 3 elements");
        return nullptr;
    }

    int x0, y0, z0, x1, y1, z1;
    PyObject* items[6];
    // PySequence_GetItem on a list subclass with a lying __len__ returns NULL (#560)
    if (!fetch_items(min_obj, 3, items)) return nullptr;
    if (!fetch_items(max_obj, 3, items + 3)) {
        for (int k = 0; k < 3; k++) Py_DECREF(items[k]);
        return nullptr;
    }

    bool valid = true;
    if (PyLong_Check(items[0])) x0 = PyLong_AsInt(items[0]); else valid = false;
    if (PyLong_Check(items[1])) y0 = PyLong_AsInt(items[1]); else valid = false;
    if (PyLong_Check(items[2])) z0 = PyLong_AsInt(items[2]); else valid = false;
    if (PyLong_Check(items[3])) x1 = PyLong_AsInt(items[3]); else valid = false;
    if (PyLong_Check(items[4])) y1 = PyLong_AsInt(items[4]); else valid = false;
    if (PyLong_Check(items[5])) z1 = PyLong_AsInt(items[5]); else valid = false;

    for (int i = 0; i < 6; i++) Py_DECREF(items[i]);

    // PyLong_AsInt: a Python int outside C int raises OverflowError (#722: it was truncated)
    if (PyErr_Occurred()) return nullptr;
    if (!valid) {
        PyErr_SetString(PyExc_TypeError, "coordinate elements must be integers");
        return nullptr;
    }

    // Copy the region
    mcrf::VoxelRegion region = self->data->copyRegion(x0, y0, z0, x1, y1, z1);

    // Create Python object
    PyVoxelRegionObject* result = (PyVoxelRegionObject*)mcrfpydef::PyVoxelRegionType.tp_alloc(
        &mcrfpydef::PyVoxelRegionType, 0);
    if (!result) {
        return nullptr;
    }

    result->data = std::make_shared<mcrf::VoxelRegion>(std::move(region));
    return (PyObject*)result;
}

PyObject* PyVoxelGrid::paste_region(PyVoxelGridObject* self, PyObject* args, PyObject* kwds) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }

    static const char* kwlist[] = {"region", "position", "skip_air", nullptr};

    PyObject* region_obj = nullptr;
    PyObject* pos_obj = nullptr;
    int skip_air = 1;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "OO|p", const_cast<char**>(kwlist),
                                      &region_obj, &pos_obj, &skip_air)) {
        return nullptr;
    }

    // Check region type
    if (!PyObject_TypeCheck(region_obj, &mcrfpydef::PyVoxelRegionType)) {
        PyErr_SetString(PyExc_TypeError, "region must be a VoxelRegion object");
        return nullptr;
    }

    PyVoxelRegionObject* py_region = (PyVoxelRegionObject*)region_obj;
    if (!py_region->data || !py_region->data->isValid()) {
        PyErr_SetString(PyExc_ValueError, "VoxelRegion is empty or invalid");
        return nullptr;
    }

    // Parse position
    if (!PyTuple_Check(pos_obj) && !PyList_Check(pos_obj)) {
        PyErr_SetString(PyExc_TypeError, "position must be a tuple or list of 3 integers");
        return nullptr;
    }
    if (PySequence_Size(pos_obj) != 3) {
        PyErr_SetString(PyExc_ValueError, "position must have exactly 3 elements");
        return nullptr;
    }

    int x, y, z;
    PyObject* items[3];
    if (!fetch_items(pos_obj, 3, items)) return nullptr;

    bool valid = true;
    if (PyLong_Check(items[0])) x = PyLong_AsInt(items[0]); else valid = false;
    if (PyLong_Check(items[1])) y = PyLong_AsInt(items[1]); else valid = false;
    if (PyLong_Check(items[2])) z = PyLong_AsInt(items[2]); else valid = false;

    for (int i = 0; i < 3; i++) Py_DECREF(items[i]);

    // PyLong_AsInt: a Python int outside C int raises OverflowError (#722: it was truncated)
    if (PyErr_Occurred()) return nullptr;
    if (!valid) {
        PyErr_SetString(PyExc_TypeError, "position elements must be integers");
        return nullptr;
    }

    try {
        self->data->pasteRegion(*py_region->data, x, y, z, skip_air != 0);
    } catch (const std::invalid_argument& e) {
        PyErr_SetString(PyExc_ValueError, e.what());
        return nullptr;
    }
    Py_RETURN_NONE;
}

// =============================================================================
// Serialization (Milestone 14)
// =============================================================================

PyObject* PyVoxelGrid::save(PyVoxelGridObject* self, PyObject* args) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }

    const char* path = nullptr;
    if (!PyArg_ParseTuple(args, "s", &path)) {
        return nullptr;
    }

    if (self->data->save(path)) {
        Py_RETURN_TRUE;
    } else {
        Py_RETURN_FALSE;
    }
}

PyObject* PyVoxelGrid::load(PyVoxelGridObject* self, PyObject* args) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }

    const char* path = nullptr;
    if (!PyArg_ParseTuple(args, "s", &path)) {
        return nullptr;
    }

    // #722: a file that cannot be read or is not a valid grid raises, naming the file; it
    // used to return False (and a file with overflowing dimensions returned True).
    try {
        self->data->load(path);
    } catch (const mcrf::VoxelFormatError& e) {
        PyErr_Format(PyExc_ValueError, "VoxelGrid.load: '%s': %s", path, e.what());
        return nullptr;
    } catch (const std::bad_alloc&) {
        return PyErr_NoMemory();
    } catch (const std::exception& e) {
        PyErr_Format(PyExc_OSError, "VoxelGrid.load: '%s': %s", path, e.what());
        return nullptr;
    }
    Py_RETURN_TRUE;
}

PyObject* PyVoxelGrid::to_bytes(PyVoxelGridObject* self, PyObject* Py_UNUSED(args)) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }

    std::vector<uint8_t> buffer;
    if (!self->data->saveToBuffer(buffer)) {
        PyErr_SetString(PyExc_RuntimeError, "Failed to serialize VoxelGrid");
        return nullptr;
    }

    return PyBytes_FromStringAndSize(reinterpret_cast<const char*>(buffer.data()), buffer.size());
}

PyObject* PyVoxelGrid::from_bytes(PyVoxelGridObject* self, PyObject* args) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }

    Py_buffer buffer;
    if (!PyArg_ParseTuple(args, "y*", &buffer)) {
        return nullptr;
    }

    // #722: invalid data raises (it used to return False)
    try {
        self->data->loadFromBuffer(static_cast<const uint8_t*>(buffer.buf), buffer.len);
    } catch (const std::bad_alloc&) {
        PyBuffer_Release(&buffer);
        return PyErr_NoMemory();
    } catch (const std::exception& e) {
        PyBuffer_Release(&buffer);
        PyErr_Format(PyExc_ValueError, "VoxelGrid.from_bytes: %s", e.what());
        return nullptr;
    }
    PyBuffer_Release(&buffer);
    Py_RETURN_TRUE;
}

// =============================================================================
// Navigation Projection (Milestone 12)
// =============================================================================

static PyObject* project_column(PyVoxelGridObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"x", "z", "headroom", "reference", nullptr};
    int x = 0, z = 0, headroom = 2;
    PyObject* reference_obj = Py_None;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "ii|iO", const_cast<char**>(kwlist),
                                      &x, &z, &headroom, &reference_obj)) {
        return nullptr;
    }

    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "VoxelGrid not initialized");
        return nullptr;
    }

    if (headroom < 0) {
        PyErr_SetString(PyExc_ValueError, "headroom must be non-negative");
        return nullptr;
    }

    // #670: the floor is the highest standing voxel whose top is at or below `reference`
    // (grid-local, the units of the returned height); None = no limit.
    double reference = std::numeric_limits<double>::infinity();
    if (reference_obj != Py_None) {
        reference = PyFloat_AsDouble(reference_obj);
        if (reference == -1.0 && PyErr_Occurred()) {
            return nullptr;
        }
        if (std::isnan(reference)) {
            PyErr_SetString(PyExc_ValueError,
                            "reference must be a height (a number, or None for no limit), not NaN");
            return nullptr;
        }
    }

    mcrf::VoxelGrid::NavInfo nav = self->data->projectColumn(
        x, z, headroom, self->data->floorLimit(reference));

    // Return as dictionary with nav info
    return Py_BuildValue("{s:f,s:O,s:O,s:f}",
                         "height", nav.height,
                         "walkable", nav.walkable ? Py_True : Py_False,
                         "transparent", nav.transparent ? Py_True : Py_False,
                         "path_cost", nav.pathCost);
}

// =============================================================================
// PyVoxelRegion implementation
// =============================================================================

void PyVoxelRegion::dealloc(PyVoxelRegionObject* self) {
    self->data.reset();
    Py_TYPE(self)->tp_free((PyObject*)self);
}

PyObject* PyVoxelRegion::repr(PyObject* obj) {
    PyVoxelRegionObject* self = (PyVoxelRegionObject*)obj;
    if (!self->data || !self->data->isValid()) {
        return PyUnicode_FromString("<VoxelRegion (empty)>");
    }

    std::ostringstream oss;
    oss << "<VoxelRegion " << self->data->width << "x"
        << self->data->height << "x" << self->data->depth
        << " voxels=" << self->data->totalVoxels() << ">";
    return PyUnicode_FromString(oss.str().c_str());
}

PyObject* PyVoxelRegion::get_size(PyVoxelRegionObject* self, void* closure) {
    if (!self->data || !self->data->isValid()) {
        return Py_BuildValue("(iii)", 0, 0, 0);
    }
    return Py_BuildValue("(iii)", self->data->width, self->data->height, self->data->depth);
}

PyObject* PyVoxelRegion::get_width(PyVoxelRegionObject* self, void* closure) {
    if (!self->data) return PyLong_FromLong(0);
    return PyLong_FromLong(self->data->width);
}

PyObject* PyVoxelRegion::get_height(PyVoxelRegionObject* self, void* closure) {
    if (!self->data) return PyLong_FromLong(0);
    return PyLong_FromLong(self->data->height);
}

PyObject* PyVoxelRegion::get_depth(PyVoxelRegionObject* self, void* closure) {
    if (!self->data) return PyLong_FromLong(0);
    return PyLong_FromLong(self->data->depth);
}

PyGetSetDef PyVoxelRegion::getsetters[] = {
    {"size", (getter)get_size, nullptr,
     "Dimensions (tuple[int, int, int], read-only) as (width, height, depth) of the region.", nullptr},
    {"width", (getter)get_width, nullptr, "Region width (int, read-only).", nullptr},
    {"height", (getter)get_height, nullptr, "Region height (int, read-only).", nullptr},
    {"depth", (getter)get_depth, nullptr, "Region depth (int, read-only).", nullptr},
    {nullptr}  // Sentinel
};

// =============================================================================
// Method definitions
// =============================================================================

PyMethodDef PyVoxelGrid::methods[] = {
    {"get", (PyCFunction)get, METH_VARARGS,
     "get(x: int, y: int, z: int, /) -> int\n\n"
     "Get the material ID at integer coordinates.\n\n"
     "Returns 0 (air) for out-of-bounds coordinates."},
    {"set", (PyCFunction)set, METH_VARARGS,
     "set(x: int, y: int, z: int, material: int, /) -> None\n\n"
     "Set the material ID at integer coordinates.\n\n"
     "Out-of-bounds coordinates are silently ignored."},
    {"add_material", (PyCFunction)add_material, METH_VARARGS | METH_KEYWORDS,
     "add_material(name: str, color: Color | tuple[int, int, int] | tuple[int, int, int, int] | str | None = Color(255, 255, 255), sprite_index: int = -1, transparent: bool = False, path_cost: float = 1.0) -> int\n\n"
     "Add a new material to the palette. Returns the material ID (1-indexed).\n\n"
     "Material 0 is always air (implicit, never stored in palette).\n"
     "Maximum 255 materials can be added.\n"
     "path_cost: the nav cost of a cell with this floor: 0 (impassable) or a finite number\n"
     "in [0.01, 1e6], else ValueError."},
    {"get_material", (PyCFunction)get_material, METH_VARARGS,
     "get_material(id: int, /) -> dict[str, str | Color | int | bool | float]\n\n"
     "Get material properties by ID.\n\n"
     "Returns dict with keys: name, color, sprite_index, transparent, path_cost.\n"
     "ID 0 returns the implicit air material."},
    {"fill", (PyCFunction)fill, METH_VARARGS,
     "fill(material: int, /) -> None\n\n"
     "Fill the entire grid with the specified material ID."},
    {"fill_box", (PyCFunction)fill_box, METH_VARARGS,
     "fill_box(min_coord: tuple[int, int, int], max_coord: tuple[int, int, int], material: int, /) -> None\n\n"
     "Fill a rectangular region with the specified material.\n\n"
     "Args:\n"
     "    min_coord: (x0, y0, z0) - minimum corner (inclusive)\n"
     "    max_coord: (x1, y1, z1) - maximum corner (inclusive)\n"
     "    material: material ID (0-255)\n\n"
     "Coordinates are clamped to grid bounds."},
    {"fill_box_hollow", (PyCFunction)fill_box_hollow, METH_VARARGS | METH_KEYWORDS,
     "fill_box_hollow(min_coord: tuple[int, int, int], max_coord: tuple[int, int, int], material: int, thickness: int = 1) -> None\n\n"
     "Create a hollow rectangular room (walls only, hollow inside).\n\n"
     "Args:\n"
     "    min_coord: (x0, y0, z0) - minimum corner (inclusive)\n"
     "    max_coord: (x1, y1, z1) - maximum corner (inclusive)\n"
     "    material: material ID for walls (0-255)\n"
     "    thickness: wall thickness in voxels (default 1)"},
    {"fill_sphere", (PyCFunction)fill_sphere, METH_VARARGS,
     "fill_sphere(center: tuple[int, int, int], radius: int, material: int, /) -> None\n\n"
     "Fill a spherical region.\n\n"
     "Args:\n"
     "    center: (cx, cy, cz) - sphere center coordinates\n"
     "    radius: sphere radius in voxels\n"
     "    material: material ID (0-255, use 0 to carve)"},
    {"fill_cylinder", (PyCFunction)fill_cylinder, METH_VARARGS,
     "fill_cylinder(base_pos: tuple[int, int, int], radius: int, height: int, material: int, /) -> None\n\n"
     "Fill a vertical cylinder (Y-axis aligned).\n\n"
     "Args:\n"
     "    base_pos: (cx, cy, cz) - base center position\n"
     "    radius: cylinder radius in voxels\n"
     "    height: cylinder height in voxels\n"
     "    material: material ID (0-255)"},
    {"fill_noise", (PyCFunction)fill_noise, METH_VARARGS | METH_KEYWORDS,
     "fill_noise(min_coord: tuple[int, int, int], max_coord: tuple[int, int, int], material: int, threshold: float = 0.5, scale: float = 0.1, seed: int = 0) -> None\n\n"
     "Fill region with 3D noise-based pattern (caves, clouds).\n\n"
     "Args:\n"
     "    min_coord: (x0, y0, z0) - minimum corner\n"
     "    max_coord: (x1, y1, z1) - maximum corner\n"
     "    material: material ID for solid areas\n"
     "    threshold: noise threshold (0-1, higher = more solid)\n"
     "    scale: noise scale (smaller = larger features)\n"
     "    seed: random seed (0 for default)\n\n"
     "Raises:\n"
     "    ValueError: scale is not finite or above 65536 in magnitude, or threshold is NaN."},
    {"copy_region", (PyCFunction)copy_region, METH_VARARGS,
     "copy_region(min_coord: tuple[int, int, int], max_coord: tuple[int, int, int], /) -> VoxelRegion\n\n"
     "Copy a rectangular region to a VoxelRegion prefab.\n\n"
     "Args:\n"
     "    min_coord: (x0, y0, z0) - minimum corner (inclusive)\n"
     "    max_coord: (x1, y1, z1) - maximum corner (inclusive)\n\n"
     "Returns:\n"
     "    VoxelRegion object that can be pasted elsewhere."},
    {"paste_region", (PyCFunction)paste_region, METH_VARARGS | METH_KEYWORDS,
     "paste_region(region: VoxelRegion, position: tuple[int, int, int], skip_air: bool = True) -> None\n\n"
     "Paste a VoxelRegion prefab at the specified position.\n\n"
     "Args:\n"
     "    region: VoxelRegion from copy_region()\n"
     "    position: (x, y, z) - paste destination\n"
     "    skip_air: if True, air voxels don't overwrite (default True)"},
    {"clear", (PyCFunction)clear, METH_NOARGS,
     "clear() -> None\n\n"
     "Clear the grid (fill with air, material 0)."},
    {"rebuild_mesh", (PyCFunction)rebuild_mesh, METH_NOARGS,
     "rebuild_mesh() -> None\n\n"
     "Force immediate mesh rebuild for rendering."},
    {"count_non_air", (PyCFunction)count_non_air, METH_NOARGS,
     "count_non_air() -> int\n\n"
     "Count the number of non-air voxels in the grid."},
    {"count_material", (PyCFunction)count_material, METH_VARARGS,
     "count_material(material: int, /) -> int\n\n"
     "Count the number of voxels with the specified material ID."},
    {"project_column", (PyCFunction)project_column, METH_VARARGS | METH_KEYWORDS,
     "project_column(x: int, z: int, headroom: int = 2, reference: float | None = None) -> dict[str, float | bool]\n\n"
     "Project a single column to navigation info.\n\n"
     "The column's floor is its highest standing voxel whose top is at or below\n"
     "reference: a solid voxel with headroom air voxels above it, inside the grid\n"
     "(the grid's top counts as no air). A roof, or an upper storey, above the\n"
     "reference is skipped, so the reference picks the storey; None means no limit\n"
     "(the highest standing surface). A column with no such voxel is not walkable.\n\n"
     "Args:\n"
     "    x: X coordinate in voxel grid\n"
     "    z: Z coordinate in voxel grid\n"
     "    headroom: Required air voxels above floor (default 2)\n"
     "    reference: Height in the units of the returned height (grid-local: the\n"
     "        grid's offset is not applied). A floor qualifies when its top is\n"
     "        <= reference, so a returned height passed back selects its own floor.\n"
     "        None (default): no limit. NaN raises ValueError.\n\n"
     "Returns:\n"
     "    dict with keys:\n"
     "        height (float): Top of the floor voxel, grid-local. With no floor: the top\n"
     "            of the highest solid voxel at or below reference (0 if none)\n"
     "        walkable (bool): True if the column has a floor under the rule above\n"
     "        transparent (bool): False only if an opaque voxel sits at eye level:\n"
     "            headroom voxels above the column's own floor if it is walkable (a\n"
     "            walkway or plateau is see-through), else above the lowest of its own\n"
     "            height and its 8 neighbours' floors (a pillar or wall blocks), every\n"
     "            floor taken at the same reference, so sight is judged per storey; or\n"
     "            the grid's top layer if that is lower (a floor, a\n"
     "            knee-high step or a ceiling does not block)\n"
     "        path_cost (float): Path cost of the floor's material (with no floor: of the\n"
     "            voxel height is the top of)"},
    {"save", (PyCFunction)PyVoxelGrid::save, METH_VARARGS,
     "save(path: str, /) -> bool\n\n"
     "Save the voxel grid to a binary file.\n\n"
     "Args:\n"
     "    path: File path to save to (.mcvg extension recommended)\n\n"
     "Returns:\n"
     "    True on success, False on failure.\n\n"
     "The file format includes grid dimensions, cell size, material palette,\n"
     "and RLE-compressed voxel data."},
    {"load", (PyCFunction)PyVoxelGrid::load, METH_VARARGS,
     "load(path: str, /) -> bool\n\n"
     "Load voxel data from a binary file.\n\n"
     "Args:\n"
     "    path: File path to load from\n\n"
     "Returns:\n"
     "    True. Failure raises; it never returns False.\n\n"
     "Raises:\n"
     "    OSError: the file cannot be read.\n"
     "    ValueError: the file is not a valid voxel grid (bad signature or version,\n"
     "        dimensions outside the limits of VoxelGrid(), truncated, or voxel data\n"
     "        that does not fill the grid exactly). The message names the file.\n\n"
     "Note: This replaces the current grid data entirely, including\n"
     "dimensions and material palette. A failed load leaves the grid unchanged."},
    {"to_bytes", (PyCFunction)PyVoxelGrid::to_bytes, METH_NOARGS,
     "to_bytes() -> bytes\n\n"
     "Serialize the voxel grid to a bytes object.\n\n"
     "Returns:\n"
     "    bytes object containing the serialized grid data.\n\n"
     "Useful for network transmission or custom storage."},
    {"from_bytes", (PyCFunction)PyVoxelGrid::from_bytes, METH_VARARGS,
     "from_bytes(data: bytes, /) -> bool\n\n"
     "Load voxel data from a bytes object.\n\n"
     "Args:\n"
     "    data: bytes object containing serialized grid data\n\n"
     "Returns:\n"
     "    True. Failure raises; it never returns False.\n\n"
     "Raises:\n"
     "    ValueError: the data is not a valid voxel grid (see load()).\n\n"
     "Note: This replaces the current grid data entirely. A failed load leaves the\n"
     "grid unchanged."},
    {nullptr}  // Sentinel
};

// =============================================================================
// Property definitions
// =============================================================================

PyGetSetDef PyVoxelGrid::getsetters[] = {
    {"size", (getter)get_size, nullptr,
     "Dimensions (tuple[int, int, int], read-only) as (width, height, depth) of the grid.", nullptr},
    {"width", (getter)get_width, nullptr,
     "Grid width (X dimension) (int, read-only).", nullptr},
    {"height", (getter)get_height, nullptr,
     "Grid height (Y dimension) (int, read-only).", nullptr},
    {"depth", (getter)get_depth, nullptr,
     "Grid depth (Z dimension) (int, read-only).", nullptr},
    {"cell_size", (getter)get_cell_size, nullptr,
     "World units per voxel (float, read-only).", nullptr},
    {"material_count", (getter)get_material_count, nullptr,
     "Number of materials in the palette (int, read-only).", nullptr},
    {"vertex_count", (getter)get_vertex_count, nullptr,
     "Number of vertices after mesh generation (int, read-only).", nullptr},
    {"gpu_upload_count", (getter)get_gpu_upload_count, nullptr,
     "Times this grid's mesh was uploaded to the GPU (int, read-only). A grid drawn as a voxel layer uploads once, then once per frame in which it is drawn after its voxels changed; moving, rotating or just drawing it uploads nothing.", nullptr},
    {"offset", (getter)get_offset, (setter)set_offset,
     "World-space position (tuple[float, float, float]) as (x, y, z) of the grid origin.", nullptr},
    {"rotation", (getter)get_rotation, (setter)set_rotation,
     "Yaw (float) in degrees about the Y axis (0 faces +Z, positive turns toward +X), about the offset origin.", nullptr},
    {"pitch", (getter)get_pitch, (setter)set_pitch,
     "Pitch (float) in degrees, about the grid's own X axis: positive raises the +Z end. Applied after roll, before yaw.", nullptr},
    {"roll", (getter)get_roll, (setter)set_roll,
     "Roll (float) in degrees, about the grid's own Z axis: positive lowers the right (-X) side, seen from behind. Applied first.", nullptr},
    {"greedy_meshing", (getter)get_greedy_meshing, (setter)set_greedy_meshing,
     "Enable greedy meshing optimization (bool): reduces vertex count for uniform regions.", nullptr},
    {"visible", (getter)get_visible, (setter)set_visible,
     "Show or hide this voxel grid in rendering (bool).", nullptr},
    {nullptr}  // Sentinel
};
