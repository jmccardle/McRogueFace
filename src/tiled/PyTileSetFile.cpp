#include "PyTileSetFile.h"
#include "ImportChecks.h"
#include "TiledParse.h"
#include "PyWangSet.h"
#include "PyTexture.h"
#include "McRFPy_Doc.h"
#include "PyWrap.h"

using namespace mcrf::tiled;

// #430: the tileset owns its wrapper's cache key, so drop the entry with it.
TileSetData::~TileSetData() {
    if (serial_number != 0) mcrf::unregister_wrapper(serial_number);
}

// ============================================================
// Type lifecycle
// ============================================================

PyObject* PyTileSetFile::pynew(PyTypeObject* type, PyObject* args, PyObject* kwds) {
    auto* self = (PyTileSetFileObject*)type->tp_alloc(type, 0);
    if (self) {
        new (&self->data) std::shared_ptr<TileSetData>();
        self->weakreflist = nullptr;
    }
    return (PyObject*)self;
}

PyObject* PyTileSetFile::pyobject_for(const std::shared_ptr<TileSetData>& data) {
    if (!data) Py_RETURN_NONE;
    return mcrf::cached_wrapper<PyTileSetFileObject>(data->serial_number,
        &mcrfpydef::PyTileSetFileType, [&](PyTileSetFileObject* o) {
            new (&o->data) std::shared_ptr<TileSetData>(data);
            o->weakreflist = nullptr;
        });
}

int PyTileSetFile::init(PyTileSetFileObject* self, PyObject* args, PyObject* kwds) {
    static const char* keywords[] = {"path", nullptr};
    const char* path = nullptr;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "s", const_cast<char**>(keywords), &path))
        return -1;

    std::shared_ptr<TileSetData> loaded;
    try {
        loaded = loadTileSet(path);
    } catch (const std::bad_alloc&) {
        PyErr_NoMemory();
        return -1;
    } catch (const std::exception& e) {
        // e.what() starts with the file's path (#723)
        PyErr_Format(PyExc_IOError, "Failed to load tileset: %s", e.what());
        return -1;
    }

    // #430: re-running __init__ swaps the tileset this object wraps; the old tileset
    // must stop resolving to this object.
    if (self->data) {
        mcrf::PyRef old(mcrf::live_wrapper(self->data->serial_number));
        if (old.get() == (PyObject*)self) {
            mcrf::unregister_wrapper(self->data->serial_number);
            self->data->serial_number = 0;
        }
    }
    self->data = std::move(loaded);

    // #430: the tileset the user loaded comes back as this very object.
    return mcrf::register_wrapper(self->data->serial_number, (PyObject*)self);
}

void PyTileSetFile::dealloc(PyTileSetFileObject* self) {
    if (self->weakreflist != nullptr) PyObject_ClearWeakRefs((PyObject*)self);
    self->data.~shared_ptr();
    Py_TYPE(self)->tp_free((PyObject*)self);
}

PyObject* PyTileSetFile::repr(PyObject* obj) {
    auto* self = (PyTileSetFileObject*)obj;
    if (!self->data) {
        return PyUnicode_FromString("<TileSetFile (uninitialized)>");
    }
    return PyUnicode_FromFormat("<TileSetFile '%s' (%d tiles, %dx%d)>",
        self->data->name.c_str(), self->data->tile_count,
        self->data->tile_width, self->data->tile_height);
}

// ============================================================
// Properties (all read-only)
// ============================================================

PyObject* PyTileSetFile::get_name(PyTileSetFileObject* self, void*) {
    MCRF_REQUIRE_INITIALIZED(self, "TileSetFile");
    return PyUnicode_FromString(self->data->name.c_str());
}

PyObject* PyTileSetFile::get_tile_width(PyTileSetFileObject* self, void*) {
    MCRF_REQUIRE_INITIALIZED(self, "TileSetFile");
    return PyLong_FromLong(self->data->tile_width);
}

PyObject* PyTileSetFile::get_tile_height(PyTileSetFileObject* self, void*) {
    MCRF_REQUIRE_INITIALIZED(self, "TileSetFile");
    return PyLong_FromLong(self->data->tile_height);
}

PyObject* PyTileSetFile::get_tile_count(PyTileSetFileObject* self, void*) {
    MCRF_REQUIRE_INITIALIZED(self, "TileSetFile");
    return PyLong_FromLong(self->data->tile_count);
}

PyObject* PyTileSetFile::get_columns(PyTileSetFileObject* self, void*) {
    MCRF_REQUIRE_INITIALIZED(self, "TileSetFile");
    return PyLong_FromLong(self->data->columns);
}

PyObject* PyTileSetFile::get_margin(PyTileSetFileObject* self, void*) {
    MCRF_REQUIRE_INITIALIZED(self, "TileSetFile");
    return PyLong_FromLong(self->data->margin);
}

PyObject* PyTileSetFile::get_spacing(PyTileSetFileObject* self, void*) {
    MCRF_REQUIRE_INITIALIZED(self, "TileSetFile");
    return PyLong_FromLong(self->data->spacing);
}

PyObject* PyTileSetFile::get_image_source(PyTileSetFileObject* self, void*) {
    MCRF_REQUIRE_INITIALIZED(self, "TileSetFile");
    return PyUnicode_FromString(self->data->image_source.c_str());
}

PyObject* PyTileSetFile::get_properties(PyTileSetFileObject* self, void*) {
    MCRF_REQUIRE_INITIALIZED(self, "TileSetFile");
    return propertiesToPython(self->data->properties);
}

PyObject* PyTileSetFile::get_wang_sets(PyTileSetFileObject* self, void*) {
    MCRF_REQUIRE_INITIALIZED(self, "TileSetFile");
    PyObject* list = PyList_New(self->data->wang_sets.size());
    if (!list) return NULL;

    for (size_t i = 0; i < self->data->wang_sets.size(); i++) {
        PyObject* ws = PyWangSet::create(self->data, static_cast<int>(i));
        if (!ws) {
            Py_DECREF(list);
            return NULL;
        }
        PyList_SET_ITEM(list, i, ws);
    }
    return list;
}

// ============================================================
// Methods
// ============================================================

PyObject* PyTileSetFile::to_texture(PyTileSetFileObject* self, PyObject* args) {
    MCRF_REQUIRE_INITIALIZED(self, "TileSetFile");
    // Create a PyTexture using the image source and tile dimensions
    PyObject* tex_args = Py_BuildValue("(sii)",
        self->data->image_source.c_str(),
        self->data->tile_width,
        self->data->tile_height);
    if (!tex_args) return NULL;

    PyObject* tex = PyObject_Call((PyObject*)&mcrfpydef::PyTextureType, tex_args, NULL);
    Py_DECREF(tex_args);
    return tex;
}

PyObject* PyTileSetFile::tile_info(PyTileSetFileObject* self, PyObject* args) {
    MCRF_REQUIRE_INITIALIZED(self, "TileSetFile");
    int tile_id;
    if (!PyArg_ParseTuple(args, "i", &tile_id))
        return NULL;

    auto it = self->data->tile_info.find(tile_id);
    if (it == self->data->tile_info.end()) {
        Py_RETURN_NONE;
    }

    const TileInfo& ti = it->second;
    PyObject* dict = PyDict_New();
    if (!dict) return NULL;

    // Properties
    PyObject* props = propertiesToPython(ti.properties);
    if (!props) { Py_DECREF(dict); return NULL; }
    PyDict_SetItemString(dict, "properties", props);
    Py_DECREF(props);

    // Animation
    PyObject* anim_list = PyList_New(ti.animation.size());
    if (!anim_list) { Py_DECREF(dict); return NULL; }
    for (size_t i = 0; i < ti.animation.size(); i++) {
        PyObject* frame = Py_BuildValue("(ii)", ti.animation[i].tile_id, ti.animation[i].duration_ms);
        if (!frame) { Py_DECREF(anim_list); Py_DECREF(dict); return NULL; }
        PyList_SET_ITEM(anim_list, i, frame);
    }
    PyDict_SetItemString(dict, "animation", anim_list);
    Py_DECREF(anim_list);

    return dict;
}

PyObject* PyTileSetFile::wang_set(PyTileSetFileObject* self, PyObject* args) {
    MCRF_REQUIRE_INITIALIZED(self, "TileSetFile");
    const char* name;
    if (!PyArg_ParseTuple(args, "s", &name))
        return NULL;

    for (size_t i = 0; i < self->data->wang_sets.size(); i++) {
        if (self->data->wang_sets[i].name == name) {
            return PyWangSet::create(self->data, static_cast<int>(i));
        }
    }

    PyErr_Format(PyExc_KeyError, "No WangSet named '%s'", name);
    return NULL;
}

// ============================================================
// Method/GetSet tables
// ============================================================

PyMethodDef PyTileSetFile::methods[] = {
    {"to_texture", (PyCFunction)PyTileSetFile::to_texture, METH_NOARGS,
     MCRF_METHOD(TileSetFile, to_texture,
         MCRF_SIG("()", "Texture"),
         MCRF_DESC("Create a Texture from the tileset image."),
         MCRF_RETURNS("A Texture object for use with TileLayer.")
     )},
    {"tile_info", (PyCFunction)PyTileSetFile::tile_info, METH_VARARGS,
     MCRF_METHOD(TileSetFile, tile_info,
         MCRF_SIG("(tile_id: int)", "dict | None"),
         MCRF_DESC("Get metadata for a specific tile."),
         MCRF_ARGS_START
         MCRF_ARG("tile_id", "Local tile ID (0-based)")
         MCRF_RETURNS("Dict with 'properties' and 'animation' keys, or None if no metadata.")
     )},
    {"wang_set", (PyCFunction)PyTileSetFile::wang_set, METH_VARARGS,
     MCRF_METHOD(TileSetFile, wang_set,
         MCRF_SIG("(name: str)", "WangSet"),
         MCRF_DESC("Look up a WangSet by name."),
         MCRF_ARGS_START
         MCRF_ARG("name", "Name of the Wang set")
         MCRF_RETURNS("The WangSet object.")
         MCRF_RAISES("KeyError", "If no WangSet with that name exists")
     )},
    {NULL}
};

PyGetSetDef PyTileSetFile::getsetters[] = {
    {"name", (getter)PyTileSetFile::get_name, NULL,
     MCRF_PROPERTY(name, "Tileset name (str, read-only)."), NULL},
    {"tile_width", (getter)PyTileSetFile::get_tile_width, NULL,
     MCRF_PROPERTY(tile_width, "Width of each tile in pixels (int, read-only)."), NULL},
    {"tile_height", (getter)PyTileSetFile::get_tile_height, NULL,
     MCRF_PROPERTY(tile_height, "Height of each tile in pixels (int, read-only)."), NULL},
    {"tile_count", (getter)PyTileSetFile::get_tile_count, NULL,
     MCRF_PROPERTY(tile_count, "Total number of tiles (int, read-only)."), NULL},
    {"columns", (getter)PyTileSetFile::get_columns, NULL,
     MCRF_PROPERTY(columns, "Number of columns in tileset image (int, read-only)."), NULL},
    {"margin", (getter)PyTileSetFile::get_margin, NULL,
     MCRF_PROPERTY(margin, "Margin around tiles in pixels (int, read-only)."), NULL},
    {"spacing", (getter)PyTileSetFile::get_spacing, NULL,
     MCRF_PROPERTY(spacing, "Spacing between tiles in pixels (int, read-only)."), NULL},
    {"image_source", (getter)PyTileSetFile::get_image_source, NULL,
     MCRF_PROPERTY(image_source, "Resolved path to the tileset image file (str, read-only)."), NULL},
    {"properties", (getter)PyTileSetFile::get_properties, NULL,
     MCRF_PROPERTY(properties, "Custom tileset properties as a dict (read-only)."), NULL},
    {"wang_sets", (getter)PyTileSetFile::get_wang_sets, NULL,
     MCRF_PROPERTY(wang_sets, "List of WangSet objects from this tileset (read-only)."), NULL},
    {NULL}
};
