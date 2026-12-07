// PyGridData.cpp - Python bindings for GridData (mcrfpy.GridData).
//
// #361: this file used to define `class UIGrid : public UIDrawable, public
// GridData` -- a map that was also a widget, carrying a second camera and
// RenderTexture that no user ever saw. GridData is now pure data (GridData.cpp)
// and UIGridView is the only widget. What remains here is the binding layer:
// construction, properties, and the shared helpers the Grid() factory path in
// UIGridView needs.
#include "PyGridData.h"
#include "PyPositionHelper.h"
#include "PyWrap.h"
#include "UIGridView.h"
#include "UIGridPathfinding.h"
#include "GameEngine.h"
#include "McRFPy_API.h"
#include "PythonObjectCache.h"
#include "UIEntity.h"
#include "PyFOV.h"
#include "PyVector.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

// =========================================================================
// Shared construction helpers (used by GridData() and by Grid()/GridView)
// =========================================================================

int PyGridData::parse_grid_shape(PyObject* grid_size_obj, PyObject* texture_obj,
                                 int& grid_w, int& grid_h,
                                 std::shared_ptr<PyTexture>& texture_out)
{
    if (grid_size_obj) {
        // the integer position helper (range-checked; floats floor), #540
        if (!PyPosition_FromObjectInt(grid_size_obj, &grid_w, &grid_h, "grid_size")) return -1;
    }

    if (grid_w <= 0 || grid_h <= 0) {
        PyErr_SetString(PyExc_ValueError, "Grid dimensions must be positive integers");
        return -1;
    }
    if (grid_w > GRID_MAX || grid_h > GRID_MAX) {  // #212
        PyErr_Format(PyExc_ValueError,
            "Grid dimensions cannot exceed %d (got %dx%d)", GRID_MAX, grid_w, grid_h);
        return -1;
    }

    if (texture_obj && texture_obj != Py_None) {
        if (!PyObject_TypeCheck(texture_obj, &mcrfpydef::PyTextureType)) {
            PyErr_SetString(PyExc_TypeError, "texture must be a mcrfpy.Texture instance or None");
            return -1;
        }
        texture_out = reinterpret_cast<PyTextureObject*>(texture_obj)->data;
    }
    // #453: no texture stays none -- a GridData needs no texture (or display) to
    // calculate with. The default is assigned when a view first draws it.
    return 0;
}

// #588 (see PyGridData.h): check, then join.
int PyGridData::check_layer_join(const GridData& grid, const GridLayer& layer)
{
    if (!layer.name.empty() && GridData::isProtectedLayerName(layer.name)) {
        PyErr_Format(PyExc_ValueError, "Layer name '%s' is reserved", layer.name.c_str());
        return -1;
    }
    // Lazy allocation: a layer left at (0,0) adopts the grid's dimensions when it joins.
    if (!(layer.grid_x == 0 && layer.grid_y == 0) &&
        (layer.grid_x != grid.grid_w || layer.grid_y != grid.grid_h)) {
        PyErr_Format(PyExc_ValueError,
            "Layer size (%d, %d) does not match Grid size (%d, %d)",
            layer.grid_x, layer.grid_y, grid.grid_w, grid.grid_h);
        return -1;
    }
    return 0;
}

void PyGridData::join_layer(const std::shared_ptr<GridData>& grid,
                            const std::shared_ptr<GridLayer>& layer)
{
    if (layer->parent_grid == grid.get()) return;   // already one of this grid's layers
    // #651: evicting a same-named layer releases its wrapper's pin, which can free the wrapper
    // and run Python; it is kept alive until `layer` has joined, so no user code runs between.
    mcrf::PyRef evicted;
    if (!layer->name.empty()) {
        auto existing = grid->getLayerByName(layer->name);
        if (existing && existing != layer) {
            evicted = mcrf::PyRef(mcrf::live_wrapper(existing->serial_number));
            grid->removeLayer(existing);
        }
    }
    if (layer->grid_x == 0 && layer->grid_y == 0) layer->resize(grid->grid_w, grid->grid_h);
    grid->attachLayer(layer);
}

int PyGridData::apply_layers_arg(const std::shared_ptr<GridData>& grid,
                                 PyObject* layers_obj)
{
    // Omitted -> one default TileLayer named "tilesprite" (z_index -1, below entities).
    // It has no texture of its own, so it draws with the grid's (#454).
    if (layers_obj == nullptr) {
        grid->addTileLayer(-1, nullptr, "tilesprite");
        return 0;
    }
    // Explicit None -> no rendering layers (entity storage + pathfinding only).
    if (layers_obj == Py_None) return 0;

    mcrf::PyRef seq(PySequence_Fast(layers_obj,
        "layers must be an iterable of ColorLayer or TileLayer objects"));
    if (!seq) return -1;

    // #588: validate every item before attaching any, so a bad one leaves no layer attached
    // to a grid that is never built. No user code runs between here and the last attach.
    struct Item { PyObject* obj; std::shared_ptr<GridLayer> layer; bool is_color; };
    std::vector<Item> items;
    const Py_ssize_t n = PySequence_Fast_GET_SIZE(seq.get());
    PyObject** objs = PySequence_Fast_ITEMS(seq.get());
    for (Py_ssize_t i = 0; i < n; ++i) {
        PyObject* item = objs[i];
        bool is_color = PyObject_TypeCheck(item, &mcrfpydef::PyColorLayerType);
        bool is_tile  = PyObject_TypeCheck(item, &mcrfpydef::PyTileLayerType);
        if (!is_color && !is_tile) {
            PyErr_SetString(PyExc_TypeError,
                "layers must contain only ColorLayer or TileLayer objects");
            return -1;
        }
        // Both wrapper types share the same {data, grid} prefix layout, but read
        // them through their own types rather than punning.
        std::shared_ptr<GridLayer> layer;
        if (is_color) layer = ((PyColorLayerObject*)item)->data;
        else          layer = ((PyTileLayerObject*)item)->data;
        if (!layer) {
            PyErr_SetString(PyExc_RuntimeError, "Layer has no data");
            return -1;
        }
        if (layer->parent_grid) {
            PyErr_SetString(PyExc_ValueError, "Layer is already attached to another Grid");
            return -1;
        }
        for (const auto& prev : items) {
            if (prev.layer == layer) {
                PyErr_SetString(PyExc_ValueError, "layers names the same layer twice");
                return -1;
            }
            if (!layer->name.empty() && prev.layer->name == layer->name) {
                PyErr_Format(PyExc_ValueError, "layers has two layers named '%s'",
                             layer->name.c_str());
                return -1;
            }
        }
        if (check_layer_join(*grid, *layer) < 0) return -1;
        items.push_back({item, std::move(layer), is_color});
    }

    for (const auto& it : items) {
        join_layer(grid, it.layer);
        // #254/#454 - a TileLayer with no texture of its own draws with the grid's,
        // looked up when drawn (TileLayer::render).
        if (it.is_color) ((PyColorLayerObject*)it.obj)->grid = grid;
        else             ((PyTileLayerObject*)it.obj)->grid = grid;
    }

    grid->layers_need_sort = true;
    return 0;
}

// #348/#361 - One Python wrapper per GridData. `entity.grid`, `view.grid_data`
// and the layer/GridPoint back-references must all hand back the SAME object,
// so identity (`a.grid is b.grid`) holds and repeated attribute access does not
// churn allocations.
PyObject* PyGridData::pyobject_for(const std::shared_ptr<GridData>& grid)
{
    if (!grid) Py_RETURN_NONE;
    return mcrf::cached_wrapper<PyGridDataObject>(grid->serial_number, &mcrfpydef::PyGridDataType,
        [&](PyGridDataObject* o) { o->data = grid; o->weakreflist = NULL; });
}

// =========================================================================
// GridData(grid_size=..., texture=..., layers=...)
// =========================================================================

int PyGridData::init(PyGridDataObject* self, PyObject* args, PyObject* kwds)
{
    PyObject* grid_size_obj = nullptr;
    PyObject* texture_obj = nullptr;
    PyObject* layers_obj = nullptr;
    int grid_w = 2, grid_h = 2;

    static const char* kwlist[] = {
        "grid_size", "texture", "layers", "grid_w", "grid_h", nullptr
    };

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|OOOii", const_cast<char**>(kwlist),
                                     &grid_size_obj, &texture_obj, &layers_obj,
                                     &grid_w, &grid_h)) {
        return -1;
    }

    std::shared_ptr<PyTexture> texture;
    if (parse_grid_shape(grid_size_obj, texture_obj, grid_w, grid_h, texture) < 0) {
        return -1;
    }

    self->data = std::make_shared<GridData>(grid_w, grid_h, texture);

    if (apply_layers_arg(self->data, layers_obj) < 0) {
        return -1;
    }

    // Never reset weakreflist here: tp_new zero-fills it, and a re-run __init__ would
    // orphan the wrapper cache's weak reference (a use-after-free, #468).

    if (mcrf::register_wrapper(self->data->serial_number, (PyObject*)self) < 0) return -1;

    return 0;
}
