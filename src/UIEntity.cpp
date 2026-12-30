#include "UIEntity.h"
#include "PyAnimate.h"
#include "PyWrap.h"
#include "PyGridData.h"
#include "UIGridView.h"  // #252: Entity.grid accepts GridView
#include "UIGridPathfinding.h"
#include "PathProvider.h"
#include "McRFPy_API.h"
#include <algorithm>
#include <cstring>
#include <libtcod.h>
#include "PyVector.h"
#include "PythonObjectCache.h"
#include "PyFOV.h"
#include "PyDiscreteMap.h"  // #294: perspective_map wrapper
#include "PyPerspective.h"  // #294: VISIBLE constant
#include "Animation.h"
#include "PyAnimation.h"
#include "PyEasing.h"
#include "PyPositionHelper.h"
#include "PyShader.h"  // #106: Shader support
#include "PyUniformCollection.h"  // #106: Uniform collection support
// UIDrawable methods now in UIBase.h
#include "UIEntityPyMethods.h"
#include "McRFPy_Doc.h"
#include <cassert>

// #361: grid_as_uigrid() is gone. It existed to recover the "full UIGrid" that
// every GridData was secretly a base subobject of, so that Python wrappers and
// pathfinding helpers could get at the drawable half. There is no drawable half
// any more -- GridData is the whole object, and every wrapper takes it directly.

UIEntity::UIEntity()
: position(0.0f, 0.0f), sprite_offset(0.0f, 0.0f)
{
    // perspective_map starts null; lazily allocated on first access or
    // updateVisibility() call once a grid is set (#294).
}

UIEntity::~UIEntity() {
    // #299/#436: the step callback belongs to the entity, not to its grid membership.
    if (step_callback && mcrf::python_alive()) Py_DECREF(step_callback);
    step_callback = nullptr;
    if (serial_number != 0) mcrf::unregister_wrapper(serial_number);
}

void UIEntity::setGrid(const std::shared_ptr<GridData>& owner)
{
    // #446: membership is drawn content, and every path that changes it ends here
    // (collection mutators, the grid setter, the constructor, die()), so this is
    // where both grids learn their picture changed.
    auto old = grid_.lock();
    if (old != owner) {
        if (old) old->markDirty();
        if (owner) owner->markDirty();
    }
    grid_ = owner;
    // #560: the perspective map's size always agrees with the grid it describes. A map sized for
    // another grid is dropped (reallocated lazily); a same-sized one is kept, as before.
    if (perspective_map && owner &&
        (perspective_map->width() != owner->grid_w || perspective_map->height() != owner->grid_h)) {
        perspective_map.reset();
        prev_fov_x0 = prev_fov_y0 = prev_fov_x1 = prev_fov_y1 = 0;
        perspective_full_demote_pending = false;
    }
    // Last statement: releasing the pin can drop the last reference to the wrapper,
    // and with it this entity, when the caller holds no shared_ptr of its own.
    syncIdentityPin();
}

void UIEntity::removeFromGrid()
{
    auto grid = getGrid();
    if (!grid || !grid->entities) return;
    auto& list = *grid->entities;
    auto it = std::find_if(list.begin(), list.end(),
        [this](const std::shared_ptr<UIEntity>& e) { return e.get() == this; });
    if (it == list.end()) return;
    grid->spatial_hash.remove(*it);
    list.erase(it);
}

void UIEntity::moveToGrid(const std::shared_ptr<GridData>& grid, Py_ssize_t index)
{
    const bool reorder = getGrid() == grid;
    removeFromGrid();
    auto& list = *grid->entities;
    Py_ssize_t size = static_cast<Py_ssize_t>(list.size());
    if (index < 0) index = std::max<Py_ssize_t>(0, index + size);
    if (index > size) index = size;
    list.insert(list.begin() + index, shared_from_this());
    grid->spatial_hash.insert(shared_from_this());
    if (reorder) grid->markDirty();  // same grid: setGrid() sees no change, but draw order did
    // Last: a move between grids repaints both (#446) and keeps the pin (#436).
    setGrid(grid);
}

void UIEntity::syncIdentityPin()
{
    identity_pin.sync(!grid_.expired(), serial_number);
}

// Removed UIEntity(UIGrid&) constructor - using lazy initialization instead

void UIEntity::updateVisibility()
{
    auto grid = getGrid();
    if (!grid) return;

    // Lazy-allocate or resize perspective_map if grid dimensions changed.
    // Dimension mismatch wipes prior state -- the entity's memory has no
    // identity with a differently-sized grid, so starting fresh is correct.
    // On (re)allocation, reset the cached previous-FOV window (#316) so we never
    // demote a stale rect against a freshly-sized buffer (would be wrong/OOB).
    size_t expected = static_cast<size_t>(grid->grid_w) * grid->grid_h;
    bool fresh = false;
    if (!perspective_map || perspective_map->size() != expected) {
        perspective_map = std::make_shared<DiscreteMap>(grid->grid_w, grid->grid_h, 0);
        fresh = true;
        prev_fov_x0 = prev_fov_y0 = prev_fov_x1 = prev_fov_y1 = 0;
        // A fresh buffer is all-zero: nothing to demote, and any pending
        // external-assignment demote is moot (the assigned map was discarded).
        perspective_full_demote_pending = false;
    }

    // Compute FOV from entity's cell position (#114, #295)
    int x = cell_position.x;
    int y = cell_position.y;
    int r = grid->fov_radius;

    // #316: Clip both the demote and promote passes to an AABB sized to the FOV
    // radius around the entity, instead of walking the whole W*H buffer twice.
    // Margins of +/-1 (with half-open +1) cover light_walls lighting a wall one
    // cell beyond the radius. r <= 0 means unlimited == full grid (matches TCOD
    // radius 0); store the full-grid window so the next tick demotes correctly.
    int cx0, cy0, cx1, cy1;
    if (r > 0) {
        cx0 = std::max(0, x - r - 1);
        cy0 = std::max(0, y - r - 1);
        cx1 = std::min(grid->grid_w, x + r + 2);
        cy1 = std::min(grid->grid_h, y + r + 2);
    } else {
        cx0 = 0; cy0 = 0;
        cx1 = grid->grid_w; cy1 = grid->grid_h;
    }

    // Demote visible (2) -> discovered (1) from the LAST tick's promoted window
    // (NOT the current one). Demoting the current window would leave cells the
    // entity saw last tick -- now outside the new window after a move -- stuck
    // at VISIBLE=2 forever (ghost vision trailing the entity). The cells we
    // promoted last tick are exactly the only cells that can be 2 right now.
    // On a fresh map there is nothing to demote.
    //
    // EXCEPTION (#316): when a whole map was just assigned externally (e.g. a
    // from_bytes load/resume), prev_fov no longer bounds the VISIBLE cells -- the
    // assigned map can hold 2s anywhere. Fall back to a single full-buffer demote
    // so loaded VISIBLE cells correctly become DISCOVERED before the FOV recompute,
    // matching the pre-#316 semantics. This one-shot cost is paid only on the tick
    // after an assignment, never on the per-turn movement hot path.
    if (fresh) {
        // nothing to demote
    } else if (perspective_full_demote_pending) {
        perspective_map->demoteVisible();
        perspective_full_demote_pending = false;
    } else if (prev_fov_x1 > prev_fov_x0 && prev_fov_y1 > prev_fov_y0) {
        perspective_map->demoteVisibleRect(prev_fov_x0, prev_fov_y0,
                                           prev_fov_x1, prev_fov_y1);
    }

    // Use grid's configured FOV algorithm and radius
    grid->computeFOV(x, y, grid->fov_radius, true, grid->fov_algorithm);

    // Promote visible cells to 2 (VISIBLE), clipped to the current window.
    // Cells going 0 -> 2 are freshly discovered; cells going 1 -> 2 were
    // already discovered.
    uint8_t* buf = perspective_map->data();
    int W = grid->grid_w;
    for (int gy = cy0; gy < cy1; ++gy) {
        for (int gx = cx0; gx < cx1; ++gx) {
            if (grid->isInFOV(gx, gy)) {
                buf[gy * W + gx] = PyPerspective::VISIBLE;
            }
        }
    }

    // Cache this tick's promoted window so the next call demotes exactly it.
    prev_fov_x0 = cx0; prev_fov_y0 = cy0;
    prev_fov_x1 = cx1; prev_fov_y1 = cy1;

    // #113 - Update any ColorLayers bound to this entity via perspective
    // Get shared_ptr to self for comparison
    std::shared_ptr<UIEntity> self_ptr = nullptr;
    if (grid->entities) {
        for (auto& entity : *grid->entities) {
            if (entity.get() == this) {
                self_ptr = entity;
                break;
            }
        }
    }

    if (self_ptr) {
        for (auto& layer : grid->layers) {
            if (layer->type == GridLayerType::Color) {
                auto color_layer = std::static_pointer_cast<ColorLayer>(layer);
                if (color_layer->has_perspective) {
                    auto bound_entity = color_layer->perspective_entity.lock();
                    if (bound_entity && bound_entity.get() == this) {
                        color_layer->updatePerspective();
                    }
                }
            }
        }
    }
}

PyObject* UIEntity::at(PyUIEntityObject* self, PyObject* args, PyObject* kwds) {
    // #294: at(x, y) returns grid.at(x, y) when the cell is currently VISIBLE
    // to this entity, None otherwise. Equivalent to:
    //   self.grid.at(x, y) if self.perspective_map[x, y] == Perspective.VISIBLE else None
    int x, y;
    if (!PyPosition_ParseInt(args, kwds, &x, &y)) {
        return NULL;  // Error already set by PyPosition_ParseInt
    }

    auto& entity = self->data;
    if (!entity->getGrid()) {
        PyErr_SetString(PyExc_ValueError,
            "Entity cannot access surroundings because it is not associated with a grid");
        return NULL;
    }

    // Bounds check
    if (x < 0 || x >= entity->getGrid()->grid_w || y < 0 || y >= entity->getGrid()->grid_h) {
        PyErr_Format(PyExc_IndexError, "Grid coordinates (%d, %d) out of bounds", x, y);
        return NULL;
    }

    // No perspective yet or cell not visible -> None
    // Indexed by the MAP's own dimensions, and bounded by them (#560): the map is the buffer.
    if (!entity->perspective_map) Py_RETURN_NONE;
    const int pm_w = entity->perspective_map->width();
    if (x >= pm_w || y >= entity->perspective_map->height()) Py_RETURN_NONE;
    uint8_t state = entity->perspective_map->data()[y * pm_w + x];
    if (state != PyPerspective::VISIBLE) Py_RETURN_NONE;

    // Construct a GridPoint wrapper (same pattern as grid.at(x, y)).
    auto type = &mcrfpydef::PyUIGridPointType;
    auto obj = (PyUIGridPointObject*)type->tp_alloc(type, 0);
    if (!obj) return NULL;
    obj->grid = entity->getGrid();
    obj->x = x;
    obj->y = y;
    return (PyObject*)obj;
}

PyObject* UIEntity::index(PyUIEntityObject* self, PyObject* Py_UNUSED(ignored)) {
    // Check if entity has an associated grid
    if (!self->data || !self->data->getGrid()) {
        PyErr_SetString(PyExc_RuntimeError, "Entity is not associated with a grid");
        return NULL;
    }
    
    // Get the grid's entity collection
    auto entities = self->data->getGrid()->entities;
    if (!entities) {
        PyErr_SetString(PyExc_RuntimeError, "Grid has no entity collection");
        return NULL;
    }
    
    // Find this entity in the collection
    int index = 0;
    for (auto it = entities->begin(); it != entities->end(); ++it, ++index) {
        if (it->get() == self->data.get()) {
            return PyLong_FromLong(index);
        }
    }
    
    // Entity not found in its grid's collection
    PyErr_SetString(PyExc_ValueError, "Entity not found in its grid's entity collection");
    return NULL;
}

int UIEntity::init(PyUIEntityObject* self, PyObject* args, PyObject* kwds) {
    // Define all parameters with defaults
    PyObject* grid_pos_obj = nullptr;
    PyObject* texture = nullptr;
    int sprite_index = 0;
    PyObject* grid_obj = nullptr;
    int visible = 1;
    double opacity = 1.0f;
    const char* name = nullptr;
    double x = 0.0f, y = 0.0f;
    PyObject* sprite_offset_obj = nullptr;
    PyObject* labels_obj = nullptr;

    // Keywords list matches the new spec: positional args first, then all keyword args
    static const char* kwlist[] = {
        "grid_pos", "texture", "sprite_index",  // Positional args (as per spec)
        // Keyword-only args
        "grid", "visible", "opacity", "name", "x", "y", "sprite_offset", "labels",
        nullptr
    };

    // Parse arguments with | for optional positional args
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|OOiOidzddOO", const_cast<char**>(kwlist),
                                     &grid_pos_obj, &texture, &sprite_index,  // Positional
                                     &grid_obj, &visible, &opacity, &name, &x, &y, &sprite_offset_obj, &labels_obj)) {
        return -1;
    }
    
    // grid_pos: the checked converter (#540 item 12); without it the x / y keywords are used.
    if (grid_pos_obj) {
        mcrf::Vector2f v;
        if (!mcrf::to_vector2f(grid_pos_obj, v, "grid_pos")) return -1;
        x = v.x;
        y = v.y;
    }
    if (!mcrf::require_finite(x, "x") || !mcrf::require_finite(y, "y") ||
        !mcrf::require_finite(opacity, "opacity")) {
        return -1;
    }

    // Handle texture argument
    std::shared_ptr<PyTexture> texture_ptr = nullptr;
    if (texture && texture != Py_None) {
        if (!PyObject_TypeCheck(texture, &mcrfpydef::PyTextureType)) {
            PyErr_SetString(PyExc_TypeError, "texture must be a mcrfpy.Texture instance or None");
            return -1;
        }
        auto pytexture = (PyTextureObject*)texture;
        texture_ptr = pytexture->data;
    }
    // #454: no texture means none of its own -- it draws with its grid's, looked up
    // when drawn -- so creating an entity needs no display.
    
    // Handle grid argument - accept both internal _GridData and GridView (unified Grid)
    if (grid_obj && !PyObject_TypeCheck(grid_obj, &mcrfpydef::PyGridDataType) &&
        !PyObject_TypeCheck(grid_obj, &mcrfpydef::PyUIGridViewType)) {
        PyErr_SetString(PyExc_TypeError, "grid must be a mcrfpy.Grid instance");
        return -1;
    }

    // #447: re-running __init__ replaces the C++ entity. The old one leaves its grid
    // and its identity first, or the grid would keep drawing an entity whose wrapper
    // now speaks for another. (weakreflist is zeroed by tp_alloc; resetting it here
    // on a re-init would orphan live weakrefs.)
    if (self->data) {
        std::shared_ptr<UIEntity> old = self->data;
        old->removeFromGrid();
        mcrf::unregister_wrapper(old->serial_number);
        old->setGrid(nullptr);  // releases its pin on this wrapper; the caller holds a ref
    }

    // Create the entity
    self->data = std::make_shared<UIEntity>();

    if (mcrf::register_wrapper(self->data->serial_number, (PyObject*)self) < 0) return -1;
    // #436: a subclass wrapper is pinned while a grid owns the entity (setGrid()).
    self->data->is_python_subclass =
        (PyObject*)Py_TYPE(self) != (PyObject*)&mcrfpydef::PyUIEntityType;
    
    // Set texture and sprite index
    if (texture_ptr) {
        self->data->sprite = UISprite(texture_ptr, sprite_index, mcrf::Vector2f(0,0), 1.0);
    } else {
        self->data->sprite = UISprite();
        self->data->sprite.setSpriteIndex(sprite_index);
    }
    
    // Set position using grid coordinates
    self->data->position = mcrf::Vector2f(x, y);
    // #295: Initialize cell_position from grid coordinates
    {
        // floored and range-checked (#540 item 3): x = 3e9 or -0.5 are not silently cast
        mcrf::Vector2i cell;
        if (!mcrf::float_to_cell(x, cell.x, "grid_pos x") || !mcrf::float_to_cell(y, cell.y, "grid_pos y")) return -1;
        self->data->cell_position = cell;
        // The constructor behaves like the grid_pos setter: the entity sits ON its cell (draw_pos
        // snaps), it does not keep the fractional position it was given.
        self->data->position = mcrf::Vector2f(static_cast<float>(cell.x), static_cast<float>(cell.y));
    }

    // Handle sprite_offset argument (optional tuple, default (0,0))
    if (sprite_offset_obj && sprite_offset_obj != Py_None) {
        mcrf::Vector2f offset = PyObject_to_sfVector2f(sprite_offset_obj, "sprite_offset");
        if (PyErr_Occurred()) {
            return -1;
        }
        self->data->sprite_offset = offset;
    }

    // Set other properties (delegate to sprite)
    self->data->assignVisible(visible != 0);
    self->data->assignOpacity(opacity);  // the setter's clamp, not a raw store (#540)
    if (name) {
        self->data->sprite.name = std::string(name);
    }
    
    // #296 - Parse labels kwarg
    if (labels_obj && labels_obj != Py_None) {
        PyObject* iter = PyObject_GetIter(labels_obj);
        if (!iter) {
            PyErr_SetString(PyExc_TypeError, "labels must be iterable");
            return -1;
        }
        PyObject* item;
        while ((item = PyIter_Next(iter)) != NULL) {
            if (!PyUnicode_Check(item)) {
                Py_DECREF(item);
                Py_DECREF(iter);
                PyErr_SetString(PyExc_TypeError, "labels must contain only strings");
                return -1;
            }
            self->data->labels.insert(PyUnicode_AsUTF8(item));
            Py_DECREF(item);
        }
        Py_DECREF(iter);
        if (PyErr_Occurred()) return -1;
    }

    // Handle grid attachment
    if (grid_obj) {
        std::shared_ptr<GridData> grid_ptr;
        if (PyObject_TypeCheck(grid_obj, &mcrfpydef::PyUIGridViewType)) {
            // #252: GridView (unified Grid) - share its grid data directly (#313)
            PyUIGridViewObject* pyview = (PyUIGridViewObject*)grid_obj;
            grid_ptr = pyview->data->grid_data;
        } else {
            // Internal _GridData type
            PyGridDataObject* pygrid = (PyGridDataObject*)grid_obj;
            grid_ptr = pygrid->data;
        }
        if (grid_ptr) self->data->moveToGrid(grid_ptr);  // #447
    }
    return 0;
}



PyObject* UIEntity::get_spritenumber(PyUIEntityObject* self, void* closure) {
    return PyLong_FromDouble(self->data->sprite.getSpriteIndex());
}

PyObject* sfVector2f_to_PyObject(mcrf::Vector2f vec) {
    auto type = &mcrfpydef::PyVectorType;
    auto obj = (PyVectorObject*)type->tp_alloc(type, 0);
    if (obj) {
        obj->data = vec;
    }
    return (PyObject*)obj;
}

PyObject* sfVector2i_to_PyObject(mcrf::Vector2i vec) {
    auto type = &mcrfpydef::PyVectorType;
    auto obj = (PyVectorObject*)type->tp_alloc(type, 0);
    if (obj) {
        obj->data = mcrf::Vector2f(static_cast<float>(vec.x), static_cast<float>(vec.y));
    }
    return (PyObject*)obj;
}

// #414: callers detect failure with PyErr_Occurred(); the conversion itself must not
// leak (PyVector::from_arg returns a new reference), so it goes through to_vector2f.
mcrf::Vector2f PyObject_to_sfVector2f(PyObject* obj, const char* what) {
    mcrf::Vector2f out(0, 0);
    mcrf::to_vector2f(obj, out, what);
    return out;
}

PyObject* UIEntity::get_position(PyUIEntityObject* self, void* closure) {
    if (reinterpret_cast<intptr_t>(closure) == 0) {
        return sfVector2f_to_PyObject(self->data->position);
    } else {
        // Integer grid coordinates: the position floored (range-checked, never a raw cast)
        mcrf::Vector2i int_pos;
        if (!mcrf::float_to_cell(self->data->position.x, int_pos.x, "grid_x") ||
            !mcrf::float_to_cell(self->data->position.y, int_pos.y, "grid_y")) return nullptr;
        return sfVector2i_to_PyObject(int_pos);
    }
}

int UIEntity::set_position(PyUIEntityObject* self, PyObject* value, void* closure) {
    mcrf::Vector2f tiles;
    if (reinterpret_cast<intptr_t>(closure) == 0) {
        tiles = PyObject_to_sfVector2f(value, "pos");
        if (PyErr_Occurred()) {
            return -1;  // Error already set by PyObject_to_sfVector2f
        }
    } else {
        // Integer position: the cell, floored like every integer position (#540 item 3)
        mcrf::Vector2i vec;
        if (!mcrf::to_cell_pos(value, vec, "grid_pos")) return -1;
        tiles = mcrf::Vector2f(static_cast<float>(vec.x), static_cast<float>(vec.y));
    }
    self->data->assignDrawPos(tiles);  // #423: shared with animation
    return 0;
}

// #294: perspective_map property. Returns a live DiscreteMap reference
// (not a snapshot); lazy-allocates on first access when a grid is set.
PyObject* UIEntity::get_perspective_map(PyUIEntityObject* self, void* closure) {
    auto& entity = self->data;
    if (!entity->getGrid()) Py_RETURN_NONE;
    if (!entity->perspective_map) {
        entity->perspective_map = std::make_shared<DiscreteMap>(
            entity->getGrid()->grid_w, entity->getGrid()->grid_h, 0);
    }

    // #430: the map's own live wrapper if there is one (a map the user assigned
    // comes back as itself, enum and subclass included); otherwise a new wrapper
    // sharing the map, interpreted with the Perspective enum.
    return PyDiscreteMap::pyobject_for(entity->perspective_map,
                                       PyPerspective::perspective_enum_class);
}

// #294: Assign a DiscreteMap as the entity's perspective. The incoming map
// must match the grid's current dimensions; otherwise ValueError is raised.
// Assigning None clears the perspective (it will be lazy-reallocated on next
// access or updateVisibility()).
int UIEntity::set_perspective_map(PyUIEntityObject* self, PyObject* value, void* closure) {
    auto& entity = self->data;

    if (value == NULL || value == Py_None) {
        entity->perspective_map.reset();
        // Lazy realloc on next access produces an all-zero buffer (handled by
        // the fresh path in updateVisibility), so no pending full demote.
        entity->perspective_full_demote_pending = false;
        return 0;
    }

    if (!PyObject_TypeCheck(value, &mcrfpydef::PyDiscreteMapType)) {
        PyErr_SetString(PyExc_TypeError,
            "perspective_map must be a DiscreteMap or None");
        return -1;
    }

    if (!entity->getGrid()) {
        PyErr_SetString(PyExc_ValueError,
            "Cannot assign perspective_map: entity has no grid");
        return -1;
    }

    auto* incoming = (PyDiscreteMapObject*)value;
    if (!incoming->data) {
        PyErr_SetString(PyExc_ValueError,
            "perspective_map DiscreteMap is not initialized");
        return -1;
    }

    if (incoming->data->width() != entity->getGrid()->grid_w ||
        incoming->data->height() != entity->getGrid()->grid_h) {
        PyErr_Format(PyExc_ValueError,
            "DiscreteMap size (%d, %d) does not match grid size (%d, %d)",
            incoming->data->width(), incoming->data->height(),
            entity->getGrid()->grid_w, entity->getGrid()->grid_h);
        return -1;
    }

    entity->perspective_map = incoming->data;  // share ownership
    // #316: an externally-assigned map may hold VISIBLE=2 cells anywhere, so the
    // cached prev_fov window can no longer bound the demote. Force a one-shot
    // full demote on the next updateVisibility() (load/resume correctness).
    entity->perspective_full_demote_pending = true;
    return 0;
}

int UIEntity::set_spritenumber(PyUIEntityObject* self, PyObject* value, void* closure) {
    int val;
    if (PyLong_Check(value))
        val = PyLong_AsLong(value);
    else
    {
        PyErr_SetString(PyExc_TypeError, "sprite_index must be an integer");
        return -1;
    }
    //self->data->sprite.sprite_index = val;
    self->data->sprite.setSpriteIndex(val); // todone - I don't like ".sprite.sprite" in this stack of UIEntity.UISprite.sf::Sprite
    if (self->data->getGrid()) self->data->getGrid()->markDirty();  // #351 - sprite changed; re-raster view
    return 0;
}

// #313/#454 - texture property: the entity's OWN texture, or None when it has none
// and draws with its grid's (looked up when drawn).
PyObject* UIEntity::get_texture(PyUIEntityObject* self, void* closure) {
    if (!self->data) {
        // Entity.__new__ without __init__ leaves data null
        PyErr_SetString(PyExc_RuntimeError, "Invalid Entity object");
        return NULL;
    }
    // #430: cache-aware, so this is the very Texture the user passed in.
    return PyTexture::pyobject_for(self->data->sprite.getTexture());
}

int UIEntity::set_texture(PyUIEntityObject* self, PyObject* value, void* closure) {
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Invalid Entity object");
        return -1;
    }
    if (!value) {
        PyErr_SetString(PyExc_TypeError, "Cannot delete texture attribute");
        return -1;
    }
    if (value == Py_None) {
        // #454: inherit the grid's texture again
        self->data->sprite.setTexture(nullptr);
        if (self->data->getGrid()) self->data->getGrid()->markDirty();
        return 0;
    }
    int is_texture = PyObject_TypeCheck(value, &mcrfpydef::PyTextureType);
    if (is_texture == -1) return -1;  // isinstance itself raised
    if (!is_texture) {
        PyErr_SetString(PyExc_TypeError, "texture must be a mcrfpy.Texture instance or None");
        return -1;
    }
    auto pytexture = (PyTextureObject*)value;
    if (!pytexture->data) {
        // Texture.__new__ without __init__ leaves data null (same guard as UISprite)
        PyErr_SetString(PyExc_ValueError, "Invalid texture object");
        return -1;
    }
    // Preserves sprite_index (not re-validated against the new atlas)
    self->data->sprite.setTexture(pytexture->data);
    if (self->data->getGrid()) self->data->getGrid()->markDirty();
    return 0;
}

// #176 - Pixel position: pos = draw_pos * tile_size
PyObject* UIEntity::get_pixel_pos(PyUIEntityObject* self, void* closure) {
    mcrf::Vector2f cell;
    if (!self->data->cellPixelSize(cell)) {
        PyErr_SetString(PyExc_RuntimeError, "entity is not attached to a Grid");
        return NULL;
    }

    mcrf::Vector2f pixel_pos(self->data->position.x * cell.x, self->data->position.y * cell.y);
    return sfVector2f_to_PyObject(pixel_pos);
}

int UIEntity::set_pixel_pos(PyUIEntityObject* self, PyObject* value, void* closure) {
    // #558: convert FIRST (user code can detach the entity or change its grid), then read the cell size
    mcrf::Vector2f pixel_vec = PyObject_to_sfVector2f(value, "pos");
    if (PyErr_Occurred()) {
        return -1;
    }
    mcrf::Vector2f cell;
    if (!self->data->cellPixelSize(cell)) {
        PyErr_SetString(PyExc_RuntimeError, "entity is not attached to a Grid");
        return -1;
    }
    self->data->assignDrawPos({pixel_vec.x / cell.x, pixel_vec.y / cell.y});  // #423
    return 0;
}

// #176 - Individual pixel coordinates (x, y)
PyObject* UIEntity::get_pixel_member(PyUIEntityObject* self, void* closure) {
    mcrf::Vector2f cell;
    if (!self->data->cellPixelSize(cell)) {
        PyErr_SetString(PyExc_RuntimeError, "entity is not attached to a Grid");
        return NULL;
    }

    auto member_ptr = reinterpret_cast<intptr_t>(closure);
    if (member_ptr == 0) // x
        return PyFloat_FromDouble(self->data->position.x * cell.x);
    else // y
        return PyFloat_FromDouble(self->data->position.y * cell.y);
}

int UIEntity::set_pixel_member(PyUIEntityObject* self, PyObject* value, void* closure) {
    // #558: convert FIRST (user code can detach the entity or change its grid), then read the cell size
    float val;
    if (!mcrf::to_float(value, val, reinterpret_cast<intptr_t>(closure) == 0 ? "draw_pos x" : "draw_pos y")) return -1;
    mcrf::Vector2f cell;
    if (!self->data->cellPixelSize(cell)) {
        PyErr_SetString(PyExc_RuntimeError, "entity is not attached to a Grid");
        return -1;
    }

    mcrf::Vector2f tiles = self->data->position;
    if (reinterpret_cast<intptr_t>(closure) == 0) // x
        tiles.x = val / cell.x;
    else // y
        tiles.y = val / cell.y;
    self->data->assignDrawPos(tiles);  // #423: shared with animation
    return 0;
}

PyObject* UIEntity::get_grid(PyUIEntityObject* self, void* closure)
{
    if (!self->data || !self->data->getGrid()) {
        Py_RETURN_NONE;
    }

    // #361 - Returns the GridData (the MAP), not a view.
    //
    // This is a deliberate, user-visible break. It used to return primaryView() --
    // the Grid whose constructor happened to create this data -- falling back to a
    // bare _GridData wrapper when no view existed. But "the grid an entity is in"
    // is not a camera: an entity may live on a map with NO view (an offscreen
    // level, still steppable and queryable) or with SEVERAL, and picking
    // views.front() was an arbitrary answer dressed up as a deterministic one.
    //
    // Migration: `player.grid.center_camera(player.pos)` becomes
    // `view.center_camera(player.pos)` on the view you are actually rendering.
    // Everything that is genuinely about the map -- at(), entities, layers,
    // compute_fov(), find_path(), step() -- is unchanged.
    return PyGridData::pyobject_for(self->data->getGrid());
}

int UIEntity::set_grid(PyUIEntityObject* self, PyObject* value, void* closure)
{
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Invalid Entity object");
        return -1;
    }

    // Handle None - remove from current grid
    if (value == Py_None) {
        self->data->removeFromGrid();  // #447
        self->data->setGrid(nullptr);
        return 0;
    }

    // #252: Accept both internal _GridData and GridView (unified Grid)
    std::shared_ptr<GridData> new_grid;
    if (PyObject_TypeCheck(value, &mcrfpydef::PyUIGridViewType)) {
        PyUIGridViewObject* pyview = (PyUIGridViewObject*)value;
        if (pyview->data->grid_data) {
            new_grid = pyview->data->grid_data;  // #313: share data directly
        } else {
            PyErr_SetString(PyExc_ValueError, "Grid has no data");
            return -1;
        }
    } else if (PyObject_TypeCheck(value, &mcrfpydef::PyGridDataType)) {
        new_grid = ((PyGridDataObject*)value)->data;
    } else {
        PyErr_SetString(PyExc_TypeError, "grid must be a Grid or None");
        return -1;
    }

    // #447: a move, unless it is already there (assigning its own grid keeps its place).
    if (self->data->getGrid() != new_grid) {
        self->data->moveToGrid(new_grid);
        // #294: perspective_map is lazy -- the next updateVisibility() call
        // (or first `entity.perspective_map` access) allocates sized to the
        // new grid. We deliberately do NOT preserve or clear the old map:
        // game code that wants per-grid memory should save/restore via
        // to_bytes/from_bytes and assign before calling updateVisibility.
    }

    return 0;
}

// sprite_offset property - Vector (tuple)
PyObject* UIEntity::get_sprite_offset(PyUIEntityObject* self, void* closure) {
    return sfVector2f_to_PyObject(self->data->sprite_offset);
}

int UIEntity::set_sprite_offset(PyUIEntityObject* self, PyObject* value, void* closure) {
    mcrf::Vector2f vec = PyObject_to_sfVector2f(value, "sprite_offset");
    if (PyErr_Occurred()) return -1;
    self->data->assignSpriteOffset(vec);
    return 0;
}

// sprite_offset_x / sprite_offset_y individual components
PyObject* UIEntity::get_sprite_offset_member(PyUIEntityObject* self, void* closure) {
    auto member_ptr = reinterpret_cast<intptr_t>(closure);
    if (member_ptr == 0)
        return PyFloat_FromDouble(self->data->sprite_offset.x);
    else
        return PyFloat_FromDouble(self->data->sprite_offset.y);
}

int UIEntity::set_sprite_offset_member(PyUIEntityObject* self, PyObject* value, void* closure) {
    float val;
    if (!mcrf::to_float(value, val, reinterpret_cast<intptr_t>(closure) == 0 ? "sprite_offset_x" : "sprite_offset_y")) return -1;
    mcrf::Vector2f offset = self->data->sprite_offset;
    if (reinterpret_cast<intptr_t>(closure) == 0)
        offset.x = val;
    else
        offset.y = val;
    self->data->assignSpriteOffset(offset);
    return 0;
}

// #236 - Multi-tile entity size
PyObject* UIEntity::get_tile_size(PyUIEntityObject* self, void* closure) {
    return sfVector2f_to_PyObject(mcrf::Vector2f(
        static_cast<float>(self->data->tile_width),
        static_cast<float>(self->data->tile_height)));
}

int UIEntity::set_tile_size(PyUIEntityObject* self, PyObject* value, void* closure) {
    mcrf::Vector2f vec = PyObject_to_sfVector2f(value, "tile_size");
    if (PyErr_Occurred()) return -1;
    int tw, th;
    if (!mcrf::to_int(vec.x, tw, "tile_size") || !mcrf::to_int(vec.y, th, "tile_size")) return -1;
    if (tw < 1 || th < 1) {
        PyErr_SetString(PyExc_ValueError, "tile_size components must be >= 1");
        return -1;
    }
    // a sprite_grid is tile_width x tile_height cells: a different tile size makes it the wrong
    // shape (and get_sprite_grid indexes it with the current size), so it is cleared (#558)
    if (self->data->tile_width != tw || self->data->tile_height != th) self->data->sprite_grid.clear();
    self->data->tile_width = tw;
    self->data->tile_height = th;
    if (self->data->getGrid()) self->data->getGrid()->markDirty();
    return 0;
}

PyObject* UIEntity::get_tile_width(PyUIEntityObject* self, void* closure) {
    return PyLong_FromLong(self->data->tile_width);
}

int UIEntity::set_tile_width(PyUIEntityObject* self, PyObject* value, void* closure) {
    int val;
    // the integer helper: __index__ objects, floats floor, out of int range is OverflowError (the old
    // PyLong_AsLong wrapped 2**32 + 1 to 1)
    if (!PyPosition_IntFromObject(value, &val, "tile_width")) return -1;
    if (val < 1) {
        PyErr_SetString(PyExc_ValueError, "tile_width must be >= 1");
        return -1;
    }
    if (self->data->tile_width != val) self->data->sprite_grid.clear();  // wrong shape now (#558)
    self->data->tile_width = val;
    if (self->data->getGrid()) self->data->getGrid()->markDirty();
    return 0;
}

PyObject* UIEntity::get_tile_height(PyUIEntityObject* self, void* closure) {
    return PyLong_FromLong(self->data->tile_height);
}

int UIEntity::set_tile_height(PyUIEntityObject* self, PyObject* value, void* closure) {
    int val;
    // the integer helper: __index__ objects, floats floor, out of int range is OverflowError (the old
    // PyLong_AsLong wrapped 2**32 + 1 to 1)
    if (!PyPosition_IntFromObject(value, &val, "tile_height")) return -1;
    if (val < 1) {
        PyErr_SetString(PyExc_ValueError, "tile_height must be >= 1");
        return -1;
    }
    if (self->data->tile_height != val) self->data->sprite_grid.clear();  // wrong shape now (#558)
    self->data->tile_height = val;
    if (self->data->getGrid()) self->data->getGrid()->markDirty();
    return 0;
}

// #237 - Composite sprite grid
PyObject* UIEntity::get_sprite_grid(PyUIEntityObject* self, void* closure) {
    auto& sg = self->data->sprite_grid;
    if (sg.empty()) {
        Py_RETURN_NONE;
    }
    int tw = self->data->tile_width;
    int th = self->data->tile_height;
    PyObject* rows = PyList_New(th);
    if (!rows) return NULL;
    for (int y = 0; y < th; y++) {
        PyObject* row = PyList_New(tw);
        if (!row) { Py_DECREF(rows); return NULL; }
        for (int x = 0; x < tw; x++) {
            int idx = sg[y * tw + x];
            PyList_SET_ITEM(row, x, PyLong_FromLong(idx));
        }
        PyList_SET_ITEM(rows, y, row);
    }
    return rows;
}

int UIEntity::set_sprite_grid(PyUIEntityObject* self, PyObject* value, void* closure) {
    if (value == Py_None) {
        self->data->sprite_grid.clear();
        if (self->data->getGrid()) self->data->getGrid()->markDirty();
        return 0;
    }

    int tw = self->data->tile_width;
    int th = self->data->tile_height;

    // Accept flat list or nested list
    if (!PyList_Check(value) && !PyTuple_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "sprite_grid must be a list of lists, a flat list, or None");
        return -1;
    }

    Py_ssize_t outer_len = PySequence_Size(value);
    if (outer_len < 0) return -1;

    std::vector<int> new_grid;

    // Check if it's nested (first element is a sequence)
    PyObject* first = (outer_len > 0) ? PySequence_GetItem(value, 0) : nullptr;
    bool nested = first && (PyList_Check(first) || PyTuple_Check(first));
    Py_XDECREF(first);

    if (nested) {
        if (outer_len != th) {
            PyErr_Format(PyExc_ValueError,
                "sprite_grid has %zd rows, expected %d (tile_height)", outer_len, th);
            return -1;
        }
        new_grid.reserve(tw * th);
        for (int y = 0; y < th; y++) {
            PyObject* row = PySequence_GetItem(value, y);
            if (!row) return -1;
            Py_ssize_t row_len = PySequence_Size(row);
            if (row_len != tw) {
                Py_DECREF(row);
                PyErr_Format(PyExc_ValueError,
                    "sprite_grid row %d has %zd items, expected %d (tile_width)", y, row_len, tw);
                return -1;
            }
            for (int x = 0; x < tw; x++) {
                PyObject* item = PySequence_GetItem(row, x);
                if (!item) { Py_DECREF(row); return -1; }
                long idx = PyLong_AsLong(item);
                Py_DECREF(item);
                if (idx == -1 && PyErr_Occurred()) { Py_DECREF(row); return -1; }
                new_grid.push_back(static_cast<int>(idx));
            }
            Py_DECREF(row);
        }
    } else {
        // Flat list
        if (outer_len != tw * th) {
            PyErr_Format(PyExc_ValueError,
                "sprite_grid has %zd items, expected %d (tile_width * tile_height)",
                outer_len, tw * th);
            return -1;
        }
        new_grid.reserve(tw * th);
        for (Py_ssize_t i = 0; i < outer_len; i++) {
            PyObject* item = PySequence_GetItem(value, i);
            if (!item) return -1;
            long idx = PyLong_AsLong(item);
            Py_DECREF(item);
            if (idx == -1 && PyErr_Occurred()) return -1;
            new_grid.push_back(static_cast<int>(idx));
        }
    }

    // #558: the conversions above (__index__) are user code that can change tile_width / tile_height
    // (or re-run __init__): the grid was shaped for the old size, so it must still fit the CURRENT one
    if (self->data->tile_width != tw || self->data->tile_height != th) {
        PyErr_SetString(PyExc_ValueError, "tile_size changed while sprite_grid was being converted");
        return -1;
    }
    self->data->sprite_grid = std::move(new_grid);
    if (self->data->getGrid()) self->data->getGrid()->markDirty();
    return 0;
}

PyObject* UIEntity::die(PyUIEntityObject* self, PyObject* Py_UNUSED(ignored))
{
    // Check if entity has a grid
    if (!self->data || !self->data->getGrid()) {
        Py_RETURN_NONE;  // Entity not on a grid, nothing to do
    }

    std::shared_ptr<UIEntity> keep = self->data;  // setGrid(nullptr) may release the wrapper
    keep->removeFromGrid();  // #447
    keep->setGrid(nullptr);

    Py_RETURN_NONE;
}

PyObject* UIEntity::path_to(PyUIEntityObject* self, PyObject* args, PyObject* kwds) {
    int target_x, target_y;

    // Parse position using flexible position helper
    // Supports: path_to(x, y), path_to((x, y)), path_to(pos=(x, y)), path_to(Vector(x, y))
    if (!PyPosition_ParseInt(args, kwds, &target_x, &target_y)) {
        return NULL;  // Error already set by PyPosition_ParseInt
    }

    // Check if entity has a grid
    if (!self->data || !self->data->getGrid()) {
        PyErr_SetString(PyExc_ValueError, "Entity must be associated with a grid to compute paths");
        return NULL;
    }

    // Get current position
    // From the entity's logical CELL (grid_pos), as documented -- not its draw position, which
    // can sit between cells while it animates (git history: pathfinding predates the cell /
    // draw split (#295, #431) and simply used the only position there was).
    const int current_x = self->data->cell_position.x;
    const int current_y = self->data->cell_position.y;

    // Validate target position
    auto grid = self->data->getGrid();
    if (target_x < 0 || target_x >= grid->grid_w || target_y < 0 || target_y >= grid->grid_h) {
        PyErr_Format(PyExc_ValueError, "Target position (%d, %d) is out of grid bounds (0-%d, 0-%d)",
                     target_x, target_y, grid->grid_w - 1, grid->grid_h - 1);
        return NULL;
    }

    // Use A* pathfinding via temporary TCODPath
    TCODPath tcod_path(grid->getTCODMap(), 1.41f);
    if (!tcod_path.compute(current_x, current_y, target_x, target_y)) {
        // No path found - return empty list
        return PyList_New(0);
    }

    // Convert path to Python list of tuples
    PyObject* path_list = PyList_New(tcod_path.size());
    if (!path_list) return PyErr_NoMemory();

    for (int i = 0; i < tcod_path.size(); ++i) {
        int px, py;
        tcod_path.get(i, &px, &py);

        PyObject* coord_tuple = PyTuple_New(2);
        if (!coord_tuple) {
            Py_DECREF(path_list);
            return PyErr_NoMemory();
        }

        PyTuple_SetItem(coord_tuple, 0, PyLong_FromLong(px));
        PyTuple_SetItem(coord_tuple, 1, PyLong_FromLong(py));
        PyList_SetItem(path_list, i, coord_tuple);
    }

    return path_list;
}

PyObject* UIEntity::find_path(PyUIEntityObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"target", "diagonal_cost", "collide", NULL};
    PyObject* target_obj = NULL;
    float diagonal_cost = 1.41f;
    const char* collide_label = NULL;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "O|fz", const_cast<char**>(kwlist),
                                     &target_obj, &diagonal_cost, &collide_label)) {
        return NULL;
    }

    if (!self->data || !self->data->getGrid()) {
        PyErr_SetString(PyExc_ValueError,
            "Entity must be associated with a grid to compute paths");
        return NULL;
    }

    auto grid = self->data->getGrid();

    int target_x, target_y;
    if (!UIGridPathfinding::ExtractPosition(target_obj, &target_x, &target_y,
                                            grid.get(), "target")) {
        return NULL;
    }

    int start_x = self->data->cell_position.x;
    int start_y = self->data->cell_position.y;

    // Bounds check
    if (start_x < 0 || start_x >= grid->grid_w || start_y < 0 || start_y >= grid->grid_h ||
        target_x < 0 || target_x >= grid->grid_w || target_y < 0 || target_y >= grid->grid_h) {
        PyErr_SetString(PyExc_ValueError, "Position out of grid bounds");
        return NULL;
    }

    // Delegate to GridData.find_path on the map's one Python wrapper (#361).
    PyObject* pyGrid = PyGridData::pyobject_for(grid);
    if (!pyGrid) return NULL;

    // Build keyword args for Grid.find_path
    PyObject* start_tuple = Py_BuildValue("(ii)", start_x, start_y);
    PyObject* target_tuple = Py_BuildValue("(ii)", target_x, target_y);
    PyObject* fwd_args = PyTuple_Pack(2, start_tuple, target_tuple);
    Py_DECREF(start_tuple);
    Py_DECREF(target_tuple);

    PyObject* fwd_kwds = PyDict_New();
    PyObject* py_diag = PyFloat_FromDouble(diagonal_cost);
    PyDict_SetItemString(fwd_kwds, "diagonal_cost", py_diag);
    Py_DECREF(py_diag);
    if (collide_label) {
        PyObject* py_collide = PyUnicode_FromString(collide_label);
        PyDict_SetItemString(fwd_kwds, "collide", py_collide);
        Py_DECREF(py_collide);
    }

    PyObject* result = UIGridPathfinding::Grid_find_path((PyGridDataObject*)pyGrid, fwd_args, fwd_kwds);

    Py_DECREF(fwd_args);
    Py_DECREF(fwd_kwds);
    Py_DECREF(pyGrid);

    return result;
}

PyObject* UIEntity::update_visibility(PyUIEntityObject* self, PyObject* Py_UNUSED(ignored))
{
    self->data->updateVisibility();
    Py_RETURN_NONE;
}

PyObject* UIEntity::visible_entities(PyUIEntityObject* self, PyObject* args, PyObject* kwds)
{
    static const char* keywords[] = {"fov", "radius", nullptr};
    PyObject* fov_arg = nullptr;
    PyObject* radius_arg = nullptr;
    int radius = -1;  // -1 means use grid default

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|OO", const_cast<char**>(keywords),
                                     &fov_arg, &radius_arg)) {
        return NULL;
    }

    // #319: radius accepts an int, or None / omitted to use the grid default.
    // The 'i' format code rejects None, so parse as an object and convert here.
    if (radius_arg && radius_arg != Py_None) {
        if (!PyLong_Check(radius_arg)) {
            PyErr_SetString(PyExc_TypeError,
                "visible_entities() radius must be an int or None");
            return NULL;
        }
        radius = static_cast<int>(PyLong_AsLong(radius_arg));
        if (radius == -1 && PyErr_Occurred()) return NULL;
    }

    // Check if entity has a grid
    if (!self->data || !self->data->getGrid()) {
        PyErr_SetString(PyExc_ValueError, "Entity must be associated with a grid to find visible entities");
        return NULL;
    }

    auto grid = self->data->getGrid();

    // Parse FOV algorithm - use grid default if not specified
    TCOD_fov_algorithm_t algorithm = grid->fov_algorithm;
    bool fov_was_none = false;
    if (fov_arg && fov_arg != Py_None) {
        if (!PyFOV::from_arg(fov_arg, &algorithm, &fov_was_none)) {  // 0 = failure (it was tested as < 0: a bad fov= left an exception set)
            return NULL;  // Error already set
        }
    }

    // Use grid radius if not specified
    if (radius < 0) {
        radius = grid->fov_radius;
    }

    // Get current cell position (#295)
    int x = self->data->cell_position.x;
    int y = self->data->cell_position.y;

    // Compute FOV from this entity's cell position
    grid->computeFOV(x, y, radius, true, algorithm);

    // Create result list
    PyObject* result = PyList_New(0);
    if (!result) return PyErr_NoMemory();

    // Iterate through all entities in the grid
    if (grid->entities) {
        for (auto& entity : *grid->entities) {
            // Skip self
            if (entity.get() == self->data.get()) {
                continue;
            }

            // Check if entity is in FOV (#295: use cell_position)
            int ex = entity->cell_position.x;
            int ey = entity->cell_position.y;

            if (grid->isInFOV(ex, ey)) {
                // Return the cached Python wrapper (new reference)
                mcrf::PyRef item(mcrf::to_python(entity));
                if (!item || PyList_Append(result, item.get()) < 0) {
                    Py_DECREF(result);
                    return NULL;
                }
            }
        }
    }

    return result;
}

PyMethodDef UIEntity::methods[] = {
    {"at", (PyCFunction)UIEntity::at, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Entity, at,
         MCRF_SIG("(x: int, y: int)", "GridPoint | None"),
         MCRF_DESC("Return the GridPoint at (x, y) if currently VISIBLE to this entity's perspective_map, otherwise None."),
         MCRF_ARGS_START
         MCRF_ARG("x", "Grid X coordinate (also accepts a tuple/Vector as first positional arg)")
         MCRF_ARG("y", "Grid Y coordinate (omit when passing a tuple or Vector)")
         MCRF_RETURNS("GridPoint if visible, None if undiscovered or not currently in FOV")
         MCRF_NOTE("To inspect discovered-but-not-visible cells, read entity.perspective_map[x, y] directly.")
     )},
    {"index", (PyCFunction)UIEntity::index, METH_NOARGS,
     MCRF_METHOD(Entity, index,
         MCRF_SIG("()", "int"),
         MCRF_DESC("Return the index of this entity in its grid's entity collection."),
         MCRF_RETURNS("Zero-based index of this entity in grid.entities")
         MCRF_RAISES("RuntimeError", "If entity is not associated with a grid")
     )},
    {"die", (PyCFunction)UIEntity::die, METH_NOARGS,
     MCRF_METHOD(Entity, die,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Remove this entity from its grid."),
         MCRF_RETURNS("None")
         MCRF_NOTE("Do not call during iteration over grid.entities; modifying the collection during iteration raises RuntimeError.")
     )},
    {"path_to", (PyCFunction)UIEntity::path_to, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Entity, path_to,
         MCRF_SIG("(x: int, y: int)", "list"),
         MCRF_DESC("Find a path to the target position using A* pathfinding."),
         MCRF_ARGS_START
         MCRF_ARG("x", "Target X coordinate (also accepts a tuple/Vector as first positional arg)")
         MCRF_ARG("y", "Target Y coordinate (omit when passing a tuple or Vector)")
         MCRF_RETURNS("List of (x, y) tuples representing the path from current position to target")
         MCRF_RAISES("ValueError", "If entity has no grid or target is out of bounds")
     )},
    {"find_path", (PyCFunction)UIEntity::find_path, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Entity, find_path,
         MCRF_SIG("(target, diagonal_cost: float = 1.41, collide: str = None)", "AStarPath | None"),
         MCRF_DESC("Find a path from this entity to the target position."),
         MCRF_ARGS_START
         MCRF_ARG("target", "Target as Vector, Entity, or (x, y) tuple")
         MCRF_ARG("diagonal_cost", "Cost of diagonal movement (default 1.41)")
         MCRF_ARG("collide", "Label string; entities with this label block pathfinding")
         MCRF_RETURNS("AStarPath object, or None if no path exists")
         MCRF_RAISES("ValueError", "If entity has no grid or positions are out of bounds")
     )},
    {"update_visibility", (PyCFunction)UIEntity::update_visibility, METH_NOARGS,
     MCRF_METHOD(Entity, update_visibility,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Recompute which cells are visible from this entity's position and update perspective_map."),
         MCRF_RETURNS("None")
         MCRF_NOTE("Called automatically when the entity moves if the grid has FOV configured.")
     )},
    {"visible_entities", (PyCFunction)UIEntity::visible_entities, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Entity, visible_entities,
         MCRF_SIG("(fov=None, radius: int | None = None)", "list[Entity]"),
         MCRF_DESC("Get list of other entities visible from this entity's position."),
         MCRF_ARGS_START
         MCRF_ARG("fov", "FOV algorithm to use (FOV enum or None to use grid.fov)")
         MCRF_ARG("radius", "FOV radius as int; pass None, omit, or pass -1 to use the grid's default fov_radius")
         MCRF_RETURNS("List of Entity objects within field of view, excluding self")
         MCRF_RAISES("ValueError", "If entity is not associated with a grid")
         MCRF_RAISES("TypeError", "If radius is neither an int nor None")
     )},
    {NULL, NULL, 0, NULL}
};

// Define the PyObjectType alias for the macros
typedef PyUIEntityObject PyObjectType;

// Combine base methods with entity-specific methods
// Note: Use UIDRAWABLE_METHODS_BASE (not UIDRAWABLE_METHODS) because UIEntity is NOT a UIDrawable
// and the template-based animate helper won't work. Entity has its own animate() method.
// #296 - Label system implementations
PyObject* UIEntity::get_labels(PyUIEntityObject* self, void* closure) {
    PyObject* frozen = PyFrozenSet_New(NULL);
    if (!frozen) return NULL;

    for (const auto& label : self->data->labels) {
        PyObject* str = PyUnicode_FromString(label.c_str());
        if (!str) { Py_DECREF(frozen); return NULL; }
        if (PySet_Add(frozen, str) < 0) {
            Py_DECREF(str); Py_DECREF(frozen); return NULL;
        }
        Py_DECREF(str);
    }
    return frozen;
}

int UIEntity::set_labels(PyUIEntityObject* self, PyObject* value, void* closure) {
    PyObject* iter = PyObject_GetIter(value);
    if (!iter) {
        PyErr_SetString(PyExc_TypeError, "labels must be iterable");
        return -1;
    }

    std::unordered_set<std::string> new_labels;
    PyObject* item;
    while ((item = PyIter_Next(iter)) != NULL) {
        if (!PyUnicode_Check(item)) {
            Py_DECREF(item);
            Py_DECREF(iter);
            PyErr_SetString(PyExc_TypeError, "labels must contain only strings");
            return -1;
        }
        new_labels.insert(PyUnicode_AsUTF8(item));
        Py_DECREF(item);
    }
    Py_DECREF(iter);
    if (PyErr_Occurred()) return -1;

    self->data->labels = std::move(new_labels);
    return 0;
}

PyObject* UIEntity::py_add_label(PyUIEntityObject* self, PyObject* arg) {
    if (!PyUnicode_Check(arg)) {
        PyErr_SetString(PyExc_TypeError, "label must be a string");
        return NULL;
    }
    self->data->labels.insert(PyUnicode_AsUTF8(arg));
    Py_RETURN_NONE;
}

PyObject* UIEntity::py_remove_label(PyUIEntityObject* self, PyObject* arg) {
    if (!PyUnicode_Check(arg)) {
        PyErr_SetString(PyExc_TypeError, "label must be a string");
        return NULL;
    }
    self->data->labels.erase(PyUnicode_AsUTF8(arg));
    Py_RETURN_NONE;
}

PyObject* UIEntity::py_has_label(PyUIEntityObject* self, PyObject* arg) {
    if (!PyUnicode_Check(arg)) {
        PyErr_SetString(PyExc_TypeError, "label must be a string");
        return NULL;
    }
    if (self->data->labels.count(PyUnicode_AsUTF8(arg))) {
        Py_RETURN_TRUE;
    }
    Py_RETURN_FALSE;
}

// #299 - Step callback and default_behavior implementations
PyObject* UIEntity::get_step(PyUIEntityObject* self, void* closure) {
    if (self->data->step_callback) {
        Py_INCREF(self->data->step_callback);
        return self->data->step_callback;
    }
    Py_RETURN_NONE;
}

int UIEntity::set_step(PyUIEntityObject* self, PyObject* value, void* closure) {
    if (value == Py_None) {
        Py_XDECREF(self->data->step_callback);
        self->data->step_callback = nullptr;
        return 0;
    }
    if (!PyCallable_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "step must be callable or None");
        return -1;
    }
    Py_XDECREF(self->data->step_callback);
    Py_INCREF(value);
    self->data->step_callback = value;
    return 0;
}

PyObject* UIEntity::get_default_behavior(PyUIEntityObject* self, void* closure) {
    return PyLong_FromLong(self->data->default_behavior);
}

int UIEntity::set_default_behavior(PyUIEntityObject* self, PyObject* value, void* closure) {
    long val = PyLong_AsLong(value);
    if (val == -1 && PyErr_Occurred()) return -1;
    int ival;
    if (!mcrf::to_int(static_cast<double>(val), ival, "default_behavior")) return -1;
    self->data->default_behavior = ival;
    return 0;
}

// #300 - Behavior system property implementations
PyObject* UIEntity::get_behavior_type(PyUIEntityObject* self, void* closure) {
    return PyLong_FromLong(static_cast<int>(self->data->behavior.type));
}

PyObject* UIEntity::get_turn_order(PyUIEntityObject* self, void* closure) {
    return PyLong_FromLong(self->data->turn_order);
}

int UIEntity::set_turn_order(PyUIEntityObject* self, PyObject* value, void* closure) {
    long val = PyLong_AsLong(value);
    if (val == -1 && PyErr_Occurred()) return -1;
    int ival;
    if (!mcrf::to_int(static_cast<double>(val), ival, "turn_order")) return -1;
    self->data->turn_order = ival;
    return 0;
}

PyObject* UIEntity::get_move_speed(PyUIEntityObject* self, void* closure) {
    return PyFloat_FromDouble(self->data->move_speed);
}

int UIEntity::set_move_speed(PyUIEntityObject* self, PyObject* value, void* closure) {
    float val = 0.0f;
    if (!mcrf::to_float(value, val, "move_speed")) return -1;
    if (val < 0.0f) {
        PyErr_Format(PyExc_ValueError, "move_speed must be >= 0, got %R", value);
        return -1;
    }
    self->data->move_speed = static_cast<float>(val);
    return 0;
}

PyObject* UIEntity::get_target_label(PyUIEntityObject* self, void* closure) {
    if (self->data->target_label.empty()) Py_RETURN_NONE;
    return PyUnicode_FromString(self->data->target_label.c_str());
}

int UIEntity::set_target_label(PyUIEntityObject* self, PyObject* value, void* closure) {
    if (value == Py_None) {
        self->data->target_label.clear();
        return 0;
    }
    if (!PyUnicode_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "target_label must be a string or None");
        return -1;
    }
    self->data->target_label = PyUnicode_AsUTF8(value);
    return 0;
}

PyObject* UIEntity::get_sight_radius(PyUIEntityObject* self, void* closure) {
    return PyLong_FromLong(self->data->sight_radius);
}

int UIEntity::set_sight_radius(PyUIEntityObject* self, PyObject* value, void* closure) {
    long val = PyLong_AsLong(value);
    if (val == -1 && PyErr_Occurred()) return -1;
    int ival;
    if (!mcrf::to_int(static_cast<double>(val), ival, "sight_radius")) return -1;
    self->data->sight_radius = ival;
    return 0;
}

PyObject* UIEntity::py_set_behavior(PyUIEntityObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"type", "waypoints", "turns", "path", "pathfinder", nullptr};
    int type_val = 0;
    PyObject* waypoints_obj = nullptr;
    int turns = 0;
    PyObject* path_obj = nullptr;
    PyObject* pathfinder_obj = nullptr;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "i|OiOO", const_cast<char**>(kwlist),
                                     &type_val, &waypoints_obj, &turns, &path_obj,
                                     &pathfinder_obj)) {
        return NULL;
    }

    // #558: convert EVERY argument into locals first. A conversion (a waypoint's __index__, an
    // iterator's __next__) runs user code that can re-run e.__init__() (replacing self->data) or
    // set behaviour itself; a reference to self->data->behavior taken before it dangles. Only after
    // the last conversion is the entity's behaviour touched.
    std::vector<mcrf::Vector2i> waypoints;
    std::vector<mcrf::Vector2i> current_path;
    std::unique_ptr<PathProvider> provider;

    auto parse_cells = [](PyObject* iterable, const char* not_iterable, const char* what,
                          std::vector<mcrf::Vector2i>& out) -> bool {
        PyObject* iter = PyObject_GetIter(iterable);
        if (!iter) {
            if (PyErr_ExceptionMatches(PyExc_TypeError)) {
                PyErr_Clear();
                PyErr_SetString(PyExc_TypeError, not_iterable);
            }
            return false;
        }
        PyObject* item;
        while ((item = PyIter_Next(iter)) != NULL) {
            // A cell: the integer position helper (floor, range-checked; held references)
            int cx, cy;
            const bool parsed = PyPosition_FromObjectInt(item, &cx, &cy, what);
            Py_DECREF(item);
            if (!parsed) { Py_DECREF(iter); return false; }
            out.push_back({cx, cy});
        }
        Py_DECREF(iter);
        return !PyErr_Occurred();
    };

    if (waypoints_obj && waypoints_obj != Py_None) {
        if (!parse_cells(waypoints_obj, "waypoints must be iterable", "waypoint", waypoints)) return NULL;
    }
    if (path_obj && path_obj != Py_None) {
        if (!parse_cells(path_obj, "path must be iterable", "path step", current_path)) return NULL;
    }

    // Parse pathfinder (#315): DijkstraMap, AStarPath, or a cell (anything waypoints accept).
    if (pathfinder_obj && pathfinder_obj != Py_None) {
        if (PyObject_TypeCheck(pathfinder_obj, &mcrfpydef::PyDijkstraMapType)) {
            auto* dmap = (PyDijkstraMapObject*)pathfinder_obj;
            if (!dmap->data) {
                PyErr_SetString(PyExc_RuntimeError, "pathfinder: DijkstraMap is invalid");
                return NULL;
            }
            provider = std::make_unique<DijkstraProvider>(dmap->data);
        } else if (PyObject_TypeCheck(pathfinder_obj, &mcrfpydef::PyAStarPathType)) {
            auto* apath = (PyAStarPathObject*)pathfinder_obj;
            // Copy remaining steps - the provider owns its own iteration state.
            std::vector<mcrf::Vector2i> steps(
                apath->path.begin() + apath->current_index,
                apath->path.end());
            provider = std::make_unique<AStarProvider>(std::move(steps));
        } else {
            int tx, ty;
            if (!PyPosition_FromObjectInt(pathfinder_obj, &tx, &ty,
                                          "pathfinder (a DijkstraMap, an AStarPath or an (x, y) cell)")) return NULL;
            provider = std::make_unique<TargetProvider>(mcrf::Vector2i(tx, ty));
        }
    }

    // No user code runs from here on: apply to the entity as it is NOW.
    auto& behavior = self->data->behavior;
    behavior.reset();
    behavior.type = static_cast<BehaviorType>(type_val);
    for (const auto& w : waypoints) behavior.waypoints.push_back({w.x, w.y});
    for (const auto& c : current_path) behavior.current_path.push_back({c.x, c.y});
    if (turns > 0) {
        behavior.sleep_turns_remaining = turns;
    }
    if (provider) behavior.path_provider = std::move(provider);

    Py_RETURN_NONE;
}

// #295 - cell_pos property implementations
PyObject* UIEntity::get_cell_pos(PyUIEntityObject* self, void* closure) {
    return sfVector2i_to_PyObject(self->data->cell_position);
}

int UIEntity::set_cell_pos(PyUIEntityObject* self, PyObject* value, void* closure) {
    mcrf::Vector2i cell;
    if (!mcrf::to_cell_pos(value, cell, "grid_pos")) return -1;
    self->data->assignCell(cell);  // #431: teleport; draw_pos follows
    return 0;
}

PyObject* UIEntity::get_cell_member(PyUIEntityObject* self, void* closure) {
    if (reinterpret_cast<intptr_t>(closure) == 0) {
        return PyLong_FromLong(self->data->cell_position.x);
    } else {
        return PyLong_FromLong(self->data->cell_position.y);
    }
}

int UIEntity::set_cell_member(PyUIEntityObject* self, PyObject* value, void* closure) {
    const bool is_x = reinterpret_cast<intptr_t>(closure) == 0;
    int val;
    if (!mcrf::to_cell(value, val, is_x ? "grid_x" : "grid_y")) return -1;
    mcrf::Vector2i cell = self->data->cell_position;
    (is_x ? cell.x : cell.y) = val;
    self->data->assignCell(cell);  // #431: teleport; draw_pos follows
    return 0;
}

PyMethodDef UIEntity_all_methods[] = {
    UIDRAWABLE_METHODS_BASE,
    {"animate", (PyCFunction)UIEntity::animate, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Entity, animate,
         MCRF_SIG("(property: str, target: Any, duration: float, easing=None, delta=False, loop=False, callback=None, conflict_mode='replace', hold=None)", "Animation"),
         MCRF_DESC("Create and start an animation on this entity's property."),
         MCRF_ARGS_START
         MCRF_ARG("property", "Name of the attribute to animate: 'draw_pos' (tiles), 'x', 'y', 'pos' (pixels), 'opacity', 'sprite_index', 'sprite_offset', 'sprite_offset_x', 'sprite_offset_y', or 'shader.<uniform>'")
         MCRF_ARG("target", "Target value, of the attribute's type: a number, a Vector or (x, y), or an int (or list of ints to step through sprite frames)")
         MCRF_ARG("duration", "Animation duration in seconds. 0 sets the value and runs the callback as soon as the animation starts: before animate() returns, or, queued behind another, when its turn comes")
         MCRF_ARG("easing", "Easing function: Easing enum value, string name, or None for linear")
         MCRF_ARG("delta", "If True, target is relative to current value; if False, target is absolute")
         MCRF_ARG("loop", "If True, animation repeats from start when it reaches the end (default False)")
         MCRF_ARG("callback", "Optional callable invoked when animation completes (not called for looping animations)")
         MCRF_ARG("conflict_mode", "'replace' (default), 'queue', or 'error' if property already animating (or held by a running AnimationChain/AnimationGroup step, which 'replace' cancels: only that step). 'queue' waits for it, and for any queued before this one, to end; for a chain or group step it waits only for that step and is next in line: it takes the property when the step ends, and a step beginning on it in that same instant is cancelled instead (its time still runs out, later steps take it back); behind a looping plain animation it never runs until that one is stopped")
         MCRF_ARG("hold", "Pose rate (#806): seconds each value is held, or None (default) for continuous. The value is sampled only at whole multiples of hold on the engine's animation clock (the time frames have advanced animations by, from 0 at startup), so animations with the same hold change on the same frames wherever they started; before the first multiple after the start it shows the start value, and the end value lands exactly at the end. Must be finite and at least one microsecond")
         MCRF_RETURNS("Animation object for monitoring progress")
         MCRF_RAISES("ValueError", "If the name is not an animatable attribute of Entity")
         MCRF_RAISES("TypeError", "If the target is not of the attribute's type, or hold is not a number or None")
         MCRF_RAISES("RuntimeError", "Animating 'x', 'y' or 'pos' on an entity that is not on a grid")
         MCRF_NOTE("Animate 'draw_pos' for smooth tile-to-tile movement: e.animate('draw_pos', (5, 3), 0.2). "
                   "'x', 'y' and 'pos' are pixels, the same as assigning them. "
                   "Use a list target with loop=True for repeating sprite frame animations.")
     )},
    {"at", (PyCFunction)UIEntity::at, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Entity, at,
         MCRF_SIG("(x: int, y: int)", "GridPoint | None"),
         MCRF_DESC("Return the GridPoint at (x, y) if currently VISIBLE to this entity's perspective_map, otherwise None."),
         MCRF_ARGS_START
         MCRF_ARG("x", "Grid X coordinate (also accepts a tuple/Vector as first positional arg)")
         MCRF_ARG("y", "Grid Y coordinate (omit when passing a tuple or Vector)")
         MCRF_RETURNS("GridPoint if visible, None if undiscovered or not currently in FOV")
         MCRF_NOTE("To inspect discovered-but-not-visible cells, read entity.perspective_map[x, y] directly.")
     )},
    {"index", (PyCFunction)UIEntity::index, METH_NOARGS,
     MCRF_METHOD(Entity, index,
         MCRF_SIG("()", "int"),
         MCRF_DESC("Return the index of this entity in its grid's entity collection."),
         MCRF_RETURNS("Zero-based index of this entity in grid.entities")
         MCRF_RAISES("RuntimeError", "If entity is not associated with a grid")
     )},
    {"die", (PyCFunction)UIEntity::die, METH_NOARGS,
     MCRF_METHOD(Entity, die,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Remove this entity from its grid."),
         MCRF_RETURNS("None")
         MCRF_NOTE("Do not call during iteration over grid.entities; modifying the collection during iteration raises RuntimeError.")
     )},
    {"path_to", (PyCFunction)UIEntity::path_to, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Entity, path_to,
         MCRF_SIG("(x: int, y: int)", "list"),
         MCRF_DESC("Find a path to the target position using A* pathfinding."),
         MCRF_ARGS_START
         MCRF_ARG("x", "Target X coordinate (also accepts a tuple/Vector as first positional arg)")
         MCRF_ARG("y", "Target Y coordinate (omit when passing a tuple or Vector)")
         MCRF_RETURNS("List of (x, y) tuples representing the path from current position to target")
         MCRF_RAISES("ValueError", "If entity has no grid or target is out of bounds")
     )},
    {"find_path", (PyCFunction)UIEntity::find_path, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Entity, find_path,
         MCRF_SIG("(target, diagonal_cost: float = 1.41, collide: str = None)", "AStarPath | None"),
         MCRF_DESC("Find a path from this entity to the target position."),
         MCRF_ARGS_START
         MCRF_ARG("target", "Target as Vector, Entity, or (x, y) tuple")
         MCRF_ARG("diagonal_cost", "Cost of diagonal movement (default 1.41)")
         MCRF_ARG("collide", "Label string; entities with this label block pathfinding")
         MCRF_RETURNS("AStarPath object, or None if no path exists")
         MCRF_RAISES("ValueError", "If entity has no grid or positions are out of bounds")
     )},
    {"update_visibility", (PyCFunction)UIEntity::update_visibility, METH_NOARGS,
     MCRF_METHOD(Entity, update_visibility,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Recompute which cells are visible from this entity's position and update perspective_map."),
         MCRF_RETURNS("None")
         MCRF_NOTE("Called automatically when the entity moves if the grid has FOV configured.")
     )},
    {"visible_entities", (PyCFunction)UIEntity::visible_entities, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Entity, visible_entities,
         MCRF_SIG("(fov=None, radius: int | None = None)", "list[Entity]"),
         MCRF_DESC("Get list of other entities visible from this entity's position."),
         MCRF_ARGS_START
         MCRF_ARG("fov", "FOV algorithm to use (FOV enum or None to use grid.fov)")
         MCRF_ARG("radius", "FOV radius as int; pass None, omit, or pass -1 to use the grid's default fov_radius")
         MCRF_RETURNS("List of Entity objects within field of view, excluding self")
         MCRF_RAISES("ValueError", "If entity is not associated with a grid")
         MCRF_RAISES("TypeError", "If radius is neither an int nor None")
     )},
    // #296 - Label methods
    {"add_label", (PyCFunction)UIEntity::py_add_label, METH_O,
     MCRF_METHOD(Entity, add_label,
         MCRF_SIG("(label: str)", "None"),
         MCRF_DESC("Add a label to this entity. Idempotent; adding the same label twice is safe."),
         MCRF_ARGS_START
         MCRF_ARG("label", "String label to add")
         MCRF_RETURNS("None")
     )},
    {"remove_label", (PyCFunction)UIEntity::py_remove_label, METH_O,
     MCRF_METHOD(Entity, remove_label,
         MCRF_SIG("(label: str)", "None"),
         MCRF_DESC("Remove a label from this entity. No-op if label is not present."),
         MCRF_ARGS_START
         MCRF_ARG("label", "String label to remove")
         MCRF_RETURNS("None")
     )},
    {"has_label", (PyCFunction)UIEntity::py_has_label, METH_O,
     MCRF_METHOD(Entity, has_label,
         MCRF_SIG("(label: str)", "bool"),
         MCRF_DESC("Check if this entity has the given label."),
         MCRF_ARGS_START
         MCRF_ARG("label", "String label to check")
         MCRF_RETURNS("True if the entity has the label, False otherwise")
     )},
    // #300 - Behavior system
    {"set_behavior", (PyCFunction)UIEntity::py_set_behavior, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Entity, set_behavior,
         MCRF_SIG("(type, waypoints=None, turns: int = 0, path=None, pathfinder=None)", "None"),
         MCRF_DESC("Configure this entity's behavior for grid.step() turn management."),
         MCRF_ARGS_START
         MCRF_ARG("type", "Behavior type (int or Behavior enum, e.g., Behavior.PATROL)")
         MCRF_ARG("waypoints", "List of (x, y) tuples for WAYPOINT/PATROL/LOOP behaviors")
         MCRF_ARG("turns", "Number of turns for SLEEP behavior")
         MCRF_ARG("path", "Pre-computed path as list of (x, y) tuples for PATH behavior")
         MCRF_ARG("pathfinder", "DijkstraMap, AStarPath, or (x, y) target tuple for SEEK behavior")
         MCRF_RETURNS("None")
     )},
    {NULL}  // Sentinel
};

PyGetSetDef UIEntity::getsetters[] = {
    // #176 - Pixel coordinates (relative to grid, like UIDrawable.pos)
    {"pos", (getter)UIEntity::get_pixel_pos, (setter)UIEntity::set_pixel_pos,
     MCRF_PROPERTY(pos, "Pixel position relative to grid (Vector). Computed as draw_pos * tile_size. Requires entity to be attached to a grid."), NULL},
    {"x", (getter)UIEntity::get_pixel_member, (setter)UIEntity::set_pixel_member,
     MCRF_PROPERTY(x, "Pixel X position relative to grid (float). Requires entity to be attached to a grid."), (void*)0},
    {"y", (getter)UIEntity::get_pixel_member, (setter)UIEntity::set_pixel_member,
     MCRF_PROPERTY(y, "Pixel Y position relative to grid (float). Requires entity to be attached to a grid."), (void*)1},

    // #295 - Integer cell position (decoupled from float draw_pos)
    // #314 F3: grid_pos is the CANONICAL name (matches the grid_pos= constructor
    // argument); cell_pos/cell_x/cell_y are documented aliases. Both share the
    // same getter/setter and remain fully interchangeable.
    {"grid_pos", (getter)UIEntity::get_cell_pos, (setter)UIEntity::set_cell_pos,
     MCRF_PROPERTY(grid_pos, "Integer logical cell position (Vector). Canonical cell-position property matching the 'grid_pos' constructor argument. Determines which cell this entity occupies for collision, pathfinding, GridPoint.entities and entities_in_radius. Setting it teleports: draw_pos snaps to the new cell (as grid.step() does); for smooth movement animate draw_pos. Accepts a Vector or a 2-sequence of numbers; fractional values are floored (2.7 -> 2, -0.5 -> -1); nan/inf raises ValueError, a value outside int range OverflowError."), NULL},
    {"grid_x", (getter)UIEntity::get_cell_member, (setter)UIEntity::set_cell_member,
     MCRF_PROPERTY(grid_x, "Integer X cell coordinate (int). Canonical; matches grid_pos. Setting it teleports (draw_pos snaps to the cell). Accepts an int or a float, which is floored (5.7 -> 5); nan/inf raises ValueError, a value outside int range OverflowError."), (void*)0},
    {"grid_y", (getter)UIEntity::get_cell_member, (setter)UIEntity::set_cell_member,
     MCRF_PROPERTY(grid_y, "Integer Y cell coordinate (int). Canonical; matches grid_pos. Setting it teleports (draw_pos snaps to the cell). Accepts an int or a float, which is floored (5.7 -> 5); nan/inf raises ValueError, a value outside int range OverflowError."), (void*)1},
    {"cell_pos", (getter)UIEntity::get_cell_pos, (setter)UIEntity::set_cell_pos,
     MCRF_PROPERTY(cell_pos, "Integer logical cell position (Vector). Alias for grid_pos (the canonical name)."), NULL},
    {"cell_x", (getter)UIEntity::get_cell_member, (setter)UIEntity::set_cell_member,
     MCRF_PROPERTY(cell_x, "Integer X cell coordinate (int). Alias for grid_x."), (void*)0},
    {"cell_y", (getter)UIEntity::get_cell_member, (setter)UIEntity::set_cell_member,
     MCRF_PROPERTY(cell_y, "Integer Y cell coordinate (int). Alias for grid_y."), (void*)1},

    // Float tile coordinates (for smooth animation between tiles)
    {"draw_pos", (getter)UIEntity::get_position, (setter)UIEntity::set_position,
     MCRF_PROPERTY(draw_pos, "Fractional tile position for rendering (Vector). Where the sprite is drawn, nothing more: it does not change the logical cell (grid_pos) or what spatial queries find. Animate it for smooth movement between cells; setting grid_pos snaps it to the cell."), (void*)0},

    {"perspective_map", (getter)UIEntity::get_perspective_map, (setter)UIEntity::set_perspective_map,
     MCRF_PROPERTY(perspective_map, "Per-entity FOV memory (DiscreteMap). 3-state values per cell: 0=unknown, 1=discovered, 2=visible. Lazy-allocated on first access once entity has a grid; returns None otherwise. The returned DiscreteMap is a live reference. Assigning a DiscreteMap replaces the entity's memory (e.g. loading a saved perspective via from_bytes); size must match the grid or ValueError is raised, and the next updateVisibility() demotes any loaded visible cells to discovered before recomputing FOV. Assign None to clear. Note: updateVisibility() only auto-demotes visible cells the engine itself promoted; if you write 2 (visible) into the live map by hand at a cell outside the entity's current FOV, it will not be auto-demoted -- use 1 (discovered) to reveal remembered cells, or assign a whole map to set arbitrary state."),
     NULL},
    {"grid", (getter)UIEntity::get_grid, (setter)UIEntity::set_grid,
     MCRF_PROPERTY(grid, "Grid this entity belongs to (Grid or None). Assign a Grid to attach the entity, or None to remove it from its current grid."), NULL},
    {"sprite_index", (getter)UIEntity::get_spritenumber, (setter)UIEntity::set_spritenumber,
     MCRF_PROPERTY(sprite_index, "Sprite index into the entity's texture atlas (int)."), NULL},
    // #313 - entities render from their OWN texture, not the grid's
    {"texture", (getter)UIEntity::get_texture, (setter)UIEntity::set_texture,
     MCRF_PROPERTY(texture, "The entity's own sprite atlas (Texture | None). None: it has none of its own and draws with its grid's texture, looked up each time it's drawn. Assign None to inherit again. Setting preserves sprite_index (not re-validated against the new atlas)."), NULL},
    {"visible", (getter)UIEntity_get_visible, (setter)UIEntity_set_visible,
     MCRF_PROPERTY(visible, "Visibility flag (bool). When False, the entity is not rendered."), NULL},
    {"opacity", (getter)UIEntity_get_opacity, (setter)UIEntity_set_opacity,
     MCRF_PROPERTY(opacity, "Render opacity (float). 0.0 = fully transparent, 1.0 = fully opaque."), NULL},
    {"name", (getter)UIEntity_get_name, (setter)UIEntity_set_name,
     MCRF_PROPERTY(name, "Entity name for lookup (str)."), NULL},
    {"shader", (getter)UIEntity_get_shader, (setter)UIEntity_set_shader,
     MCRF_PROPERTY(shader, "GPU shader for visual effects (Shader or None). Set to None to disable shader rendering."), NULL},
    {"uniforms", (getter)UIEntity_get_uniforms, NULL,
     MCRF_PROPERTY(uniforms, "Collection of shader uniforms (UniformCollection, read-only). Set values via dict-like syntax: entity.uniforms['name'] = value."), NULL},
    {"sprite_offset", (getter)UIEntity::get_sprite_offset, (setter)UIEntity::set_sprite_offset,
     MCRF_PROPERTY(sprite_offset, "Offset for oversized sprites (Vector), in texture pixels: stretched with the sprite when the cell size differs from the grid texture's sprite size, then zoomed."), NULL},
    {"sprite_offset_x", (getter)UIEntity::get_sprite_offset_member, (setter)UIEntity::set_sprite_offset_member,
     MCRF_PROPERTY(sprite_offset_x, "X component of sprite pixel offset (float)."), (void*)0},
    {"sprite_offset_y", (getter)UIEntity::get_sprite_offset_member, (setter)UIEntity::set_sprite_offset_member,
     MCRF_PROPERTY(sprite_offset_y, "Y component of sprite pixel offset (float)."), (void*)1},
    // #236 - Multi-tile entity size
    {"tile_size", (getter)UIEntity::get_tile_size, (setter)UIEntity::set_tile_size,
     MCRF_PROPERTY(tile_size, "Entity size in tiles as (width, height) (Vector). Default (1, 1)."), NULL},
    {"tile_width", (getter)UIEntity::get_tile_width, (setter)UIEntity::set_tile_width,
     MCRF_PROPERTY(tile_width, "Entity width in tiles (int). Must be >= 1. Default 1."), NULL},
    {"tile_height", (getter)UIEntity::get_tile_height, (setter)UIEntity::set_tile_height,
     MCRF_PROPERTY(tile_height, "Entity height in tiles (int). Must be >= 1. Default 1."), NULL},
    // #237 - Composite sprite grid
    {"sprite_grid", (getter)UIEntity::get_sprite_grid, (setter)UIEntity::set_sprite_grid,
     MCRF_PROPERTY(sprite_grid, "Per-tile sprite indices for composite multi-tile entities (list of lists or None). Row-major, dimensions must match tile_width x tile_height. Use -1 for empty tiles."), NULL},
    // #296 - Label system
    {"labels", (getter)UIEntity::get_labels, (setter)UIEntity::set_labels,
     MCRF_PROPERTY(labels, "String labels for collision and targeting (frozenset). Assign any iterable of strings to replace all labels."), NULL},
    // #299 - Step callback and default behavior
    {"step", (getter)UIEntity::get_step, (setter)UIEntity::set_step,
     MCRF_PROPERTY(step, "Step callback for grid.step() turn management (Callable or None). Called with (trigger, data) when behavior triggers fire."), NULL},
    {"default_behavior", (getter)UIEntity::get_default_behavior, (setter)UIEntity::set_default_behavior,
     MCRF_PROPERTY(default_behavior, "Default behavior type (int, maps to Behavior enum). Entity reverts to this after DONE trigger. Default: 0 (IDLE)."), NULL},
    // #300 - Behavior system
    {"behavior_type", (getter)UIEntity::get_behavior_type, NULL,
     MCRF_PROPERTY(behavior_type, "Current behavior type (int, read-only). Use set_behavior() to change."), NULL},
    {"turn_order", (getter)UIEntity::get_turn_order, (setter)UIEntity::set_turn_order,
     MCRF_PROPERTY(turn_order, "Turn order for grid.step() (int). 0 = skip, higher values go later. Default: 1."), NULL},
    {"move_speed", (getter)UIEntity::get_move_speed, (setter)UIEntity::set_move_speed,
     MCRF_PROPERTY(move_speed, "Animation duration for behavior movement in seconds (float). Must be finite and >= 0; 0 = instant. Default: 0.15."), NULL},
    {"target_label", (getter)UIEntity::get_target_label, (setter)UIEntity::set_target_label,
     MCRF_PROPERTY(target_label, "Label to search for with TARGET trigger (str or None). Default: None."), NULL},
    {"sight_radius", (getter)UIEntity::get_sight_radius, (setter)UIEntity::set_sight_radius,
     MCRF_PROPERTY(sight_radius, "FOV radius for TARGET trigger (int). Default: 10."), NULL},
    {NULL}  /* Sentinel */
};

PyObject* UIEntity::repr(PyUIEntityObject* self) {
    std::ostringstream ss;
    if (!self->data) ss << "<Entity (invalid internal object)>";
    else {
        // #217 - Show actual float position (draw_pos) to avoid confusion
        // Position is stored in tile coordinates; use draw_pos for float values
        ss << "<Entity (draw_pos=(" << self->data->position.x
           << ", " << self->data->position.y << ")"
           << ", sprite_index=" << self->data->sprite.getSpriteIndex() << ")>";
    }
    std::string repr_str = ss.str();
    return PyUnicode_DecodeUTF8(repr_str.c_str(), repr_str.size(), "replace");
}

void UIEntity::assignDrawPos(mcrf::Vector2f tiles)
{
    // #431: draw_pos is where the sprite is drawn, nothing more. The spatial hash is
    // keyed on cell_position, so moving (or animating) the sprite leaves it alone.
    position = tiles;
    if (auto grid = getGrid()) {
        grid->markCompositeDirty();  // #351 - entity moved; re-raster view
    }
}

void UIEntity::assignCell(mcrf::Vector2i cell)
{
    const mcrf::Vector2i old = cell_position;
    cell_position = cell;
    position = mcrf::Vector2f(static_cast<float>(cell.x), static_cast<float>(cell.y));
    if (auto grid = getGrid()) {
        grid->spatial_hash.updateCell(shared_from_this(), old.x, old.y);
        grid->markCompositeDirty();  // #351
    }
}

bool UIEntity::cellPixelSize(mcrf::Vector2f& out) const
{
    auto grid = getGrid();
    if (!grid) return false;
    // #453: the calculation cell size lives on the data layer
    out = mcrf::Vector2f(static_cast<float>(grid->cell_width()), static_cast<float>(grid->cell_height()));
    return true;
}

void UIEntity::assignOpacity(float o)
{
    sprite.opacity = std::clamp(o, 0.0f, 1.0f);
    if (auto grid = getGrid()) grid->markCompositeDirty();
}

void UIEntity::assignVisible(bool v)
{
    if (v == sprite.visible) return;   // a same-value write keeps the views' caches
    sprite.visible = v;
    if (auto grid = getGrid()) grid->markCompositeDirty();
}

void UIEntity::assignSpriteOffset(mcrf::Vector2f px)
{
    sprite_offset = px;
    if (auto grid = getGrid()) grid->markDirty();
}

// Property system implementation for animations (#423, #426). Names and units match the
// attributes: x, y and pos are pixels (and need a grid, like the attributes), draw_pos is
// tiles. The old tile-unit aliases draw_x/draw_y are gone; see raise_not_animatable().
bool UIEntity::setProperty(const std::string& name, float value) {
    if (name == "x" || name == "y") {
        mcrf::Vector2f cell;
        if (!cellPixelSize(cell)) return false;
        mcrf::Vector2f tiles = position;
        if (name == "x") tiles.x = value / cell.x; else tiles.y = value / cell.y;
        assignDrawPos(tiles);
        return true;
    }
    if (name == "opacity") { assignOpacity(value); return true; }
    if (name == "sprite_offset_x") { assignSpriteOffset({value, sprite_offset.y}); return true; }
    if (name == "sprite_offset_y") { assignSpriteOffset({sprite_offset.x, value}); return true; }
    // #106: Shader uniform properties - delegate to sprite
    return sprite.setShaderProperty(name, value);
}

bool UIEntity::setProperty(const std::string& name, int value) {
    if (name == "sprite_index") {
        sprite.setSpriteIndex(value);
        if (auto grid = getGrid()) grid->markDirty();  // #144 - Content change
        return true;
    }
    return false;
}

bool UIEntity::setProperty(const std::string& name, const mcrf::Vector2f& value) {
    if (name == "draw_pos") { assignDrawPos(value); return true; }
    if (name == "pos") {
        mcrf::Vector2f cell;
        if (!cellPixelSize(cell)) return false;
        assignDrawPos({value.x / cell.x, value.y / cell.y});
        return true;
    }
    if (name == "sprite_offset") { assignSpriteOffset(value); return true; }
    return false;
}

bool UIEntity::getProperty(const std::string& name, float& value) const {
    if (name == "x" || name == "y") {
        mcrf::Vector2f cell;
        if (!cellPixelSize(cell)) return false;
        value = (name == "x") ? position.x * cell.x : position.y * cell.y;
        return true;
    }
    if (name == "opacity") { value = sprite.opacity; return true; }
    if (name == "sprite_offset_x") { value = sprite_offset.x; return true; }
    if (name == "sprite_offset_y") { value = sprite_offset.y; return true; }
    // #106: Shader uniform properties - delegate to sprite
    return sprite.getShaderProperty(name, value);
}

bool UIEntity::getProperty(const std::string& name, int& value) const {
    if (name == "sprite_index") { value = sprite.getSpriteIndex(); return true; }
    return false;
}

bool UIEntity::getProperty(const std::string& name, mcrf::Vector2f& value) const {
    if (name == "draw_pos") { value = position; return true; }
    if (name == "pos") {
        mcrf::Vector2f cell;
        if (!cellPixelSize(cell)) return false;
        value = {position.x * cell.x, position.y * cell.y};
        return true;
    }
    if (name == "sprite_offset") { value = sprite_offset; return true; }
    return false;
}

bool UIEntity::hasProperty(const std::string& name) const {
    if (name == "x" || name == "y" || name == "pos" || name == "draw_pos" ||
        name == "opacity" || name == "sprite_index" ||
        name == "sprite_offset" || name == "sprite_offset_x" || name == "sprite_offset_y") {
        return true;
    }
    // #106: Shader uniform properties - delegate to sprite
    return sprite.hasShaderProperty(name);
}

// Animation shorthand for Entity - creates and starts an animation
PyObject* UIEntity::animate(PyUIEntityObject* self, PyObject* args, PyObject* kwds) {
    // #423: x, y and pos are pixels through the grid's cell size, so -- like reading
    // them -- animating them needs a grid. Say so instead of "not animatable".
    PyObject* name = (args && PyTuple_Check(args) && PyTuple_Size(args) > 0)
        ? PyTuple_GetItem(args, 0) : (kwds ? PyDict_GetItemString(kwds, "property") : nullptr);
    if (name && PyUnicode_Check(name) && !self->data->getGrid()) {
        const char* n = PyUnicode_AsUTF8(name);
        if (n && (!strcmp(n, "x") || !strcmp(n, "y") || !strcmp(n, "pos"))) {
            PyErr_Format(PyExc_RuntimeError,
                "cannot animate '%s': entity is not attached to a Grid "
                "(pixel positions are draw_pos * the grid's cell size)", n);
            return NULL;
        }
    }
    return mcrf::animate(self->data, "Entity", args, kwds,
        [](Animation& a, const std::shared_ptr<UIEntity>& t) { a.startEntity(t); });
}
