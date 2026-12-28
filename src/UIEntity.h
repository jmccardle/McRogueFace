#pragma once
#include "Common.h"
#include "Python.h"
#include "structmember.h"
#include "Resources.h"
#include <list>
#include <unordered_set>
#include <string>

#include "PyCallable.h"
#include "PyTexture.h"
#include "PyDrawable.h"
#include "PyColor.h"
#include "PyWrap.h"
#include "PyVector.h"
#include "PyFont.h"

#include "UIGridPoint.h"
#include "UIBase.h"
#include "UISprite.h"
#include "EntityBehavior.h"
#include "DiscreteMap.h"
#include <memory>

class GridData;
class GridData;

// UIEntity
/*

 ****************************************
 *       say it with me:                *
 *  ✨ UIEntity is not a UIDrawable ✨  * 
 ****************************************

            **Why Not, John?**
  Doesn't it say "UI" on the front of it?
  It sure does. Probably should have called it "GridEntity", but it's a bit late now.

  UIDrawables have positions in **screen pixel coordinates**. Their position is an offset from their parent's position, and they are deeply nestable (Scene -> Frame -> Frame -> ...)

  However:
  UIEntity has a position in **Grid tile coordinates**.
  UIEntity is not nestable at all. Grid -> Entity.
  UIEntity has a strict one/none relationship with a Grid: if you add it to another grid, it will have itself removed from the losing grid's collection.
  UIEntity originally only allowed a single-tile sprite, but around mid-July 2025, I'm working to change that to allow any UIDrawable to go there, or multi-tile sprites.
  UIEntity is, at its core, the container for *a perspective of map data*.
  The Grid should contain the true, complete contents of the game's space, and the Entity should use pathfinding, field of view, and game logic to interact with the Grid's layer data.

  In Conclusion, because UIEntity cannot be drawn on a Frame or Scene, and has the unique role of serving as a filter of the data contained in a Grid, UIEntity will not become a UIDrawable.

*/

//class UIEntity;
//typedef struct {
//    PyObject_HEAD
//    std::shared_ptr<UIEntity> data;
//} PyUIEntityObject;

// helper methods with no namespace requirement
PyObject* sfVector2f_to_PyObject(mcrf::Vector2f vector);
// Callers detect failure with PyErr_Occurred(); `what` names the argument in errors.
mcrf::Vector2f PyObject_to_sfVector2f(PyObject* obj, const char* what = "value");

class UIEntity : public std::enable_shared_from_this<UIEntity>
{
public:
    uint64_t serial_number = 0;  // For Python object cache
    // #436: keeps the wrapper (and a subclass's attributes) alive exactly while a grid
    // owns this entity; #443: plain wrappers too, so the GC sees one owner. Synced only
    // by syncIdentityPin(); never read it as "the wrapper" -- use mcrf::to_python(entity).
    mcrf::PyIdentityPin identity_pin;
    // Pin the live wrapper iff a grid owns this entity. Called by setGrid() and by the
    // converter when it makes a wrapper for an entity already on a grid.
    void syncIdentityPin();
    bool is_python_subclass = false;  // set in tp_init

    // #437: the owning grid, if any. The back-reference is non-owning (GridData owns
    // its entities), so dropping a grid frees it and the entities in it.
    std::shared_ptr<GridData> getGrid() const { return grid_.lock(); }
    // #436: the single choke point for an entity's owner. Updates the back-reference
    // and the identity pin; callers maintain the grid's entity list and spatial hash.
    void setGrid(const std::shared_ptr<GridData>& owner);
    // #447: an entity is a member of at most ONE grid, at most once -- the entity
    // counterpart of UIDrawable::removeFromParent(). removeFromGrid() takes it out of
    // its grid's entity list and spatial hash and leaves the back-reference for the
    // caller's setGrid(): every path that adds an entity to a list calls it first
    // (lint: entity-unlinked). moveToGrid() is the whole move: removeFromGrid, insert
    // at `index` (Python list.insert semantics, resolved AFTER the removal, so an
    // entity already in `grid` moves), spatial hash, setGrid. Callers hold their own
    // strong ref to the entity.
    void removeFromGrid();
    void moveToGrid(const std::shared_ptr<GridData>& grid, Py_ssize_t index = PY_SSIZE_T_MAX);
    // Per-entity perspective memory (#294): 3-state DiscreteMap --
    // 0 = unknown, 1 = discovered, 2 = visible. Lazily allocated on first
    // access to entity.perspective_map (when a grid is set) and whenever
    // updateVisibility() runs with a grid whose dimensions differ from the
    // current map. See PyPerspective for the Python-side enum.
    std::shared_ptr<DiscreteMap> perspective_map;
    // #316: AABB of the cells promoted to VISIBLE on the previous
    // updateVisibility() tick. That rectangle is exactly the set of cells that
    // can currently be VISIBLE=2, so it is the region we must demote before the
    // next promote pass. Empty when x1 <= x0 (initial value 0,0,0,0 => nothing
    // to demote on the first call). Reset to 0 whenever perspective_map is
    // (re)allocated so a stale rect is never demoted against a fresh buffer.
    int prev_fov_x0 = 0, prev_fov_y0 = 0, prev_fov_x1 = 0, prev_fov_y1 = 0;
    // #316: the windowed demote above is only valid while the engine exclusively
    // owns perspective_map. When a whole map is assigned externally (e.g. a
    // from_bytes load/resume), it may carry VISIBLE=2 cells anywhere, so the
    // prev_fov window no longer bounds the set of cells that can be 2. This flag
    // forces a single full-buffer demote on the next updateVisibility() so loaded
    // VISIBLE cells correctly fall to DISCOVERED before the FOV is recomputed.
    // Set by set_perspective_map(); cleared after the one-shot full demote.
    bool perspective_full_demote_pending = false;
    UISprite sprite;
    mcrf::Vector2f position; //(x,y) in grid coordinates; float for animation
    mcrf::Vector2i cell_position{0, 0}; // #295: integer logical position (decoupled from float position)
    mcrf::Vector2f sprite_offset; // pixel offset for oversized sprites (applied pre-zoom)
    int tile_width = 1;  // #236: entity size in tiles (for multi-tile entities)
    int tile_height = 1;
    std::vector<int> sprite_grid; // #237: per-tile sprite indices (row-major, -1 = empty)
    std::unordered_set<std::string> labels; // #296: entity label system for collision/targeting
    PyObject* step_callback = nullptr; // #299: callback for grid.step() turn management
    // #441: the Python objects this entity owns (its step callback), for an owner that
    // holds it exclusively (mcrf::owns_exclusively).
    int traverseOwned(visitproc visit, void* arg) { Py_VISIT(step_callback); return 0; }
    void clearOwned() { Py_CLEAR(step_callback); }
    int default_behavior = 0; // #299: BehaviorType::IDLE - behavior to revert to after DONE
    EntityBehavior behavior; // #300: behavior state for grid.step()
    int turn_order = 1; // #300: 0 = skip, higher = later in turn order
    float move_speed = 0.15f; // #300: animation duration for movement (0 = instant)
    std::string target_label; // #300: label to search for with TARGET trigger
    int sight_radius = 10; // #300: FOV radius for TARGET trigger

    // #303 - Per-entity FOV result cache for TARGET trigger optimization
    // Caches the visibility bitmap from the last FOV computation so that
    // entities that haven't moved skip recomputation entirely.
    struct TargetFOVCache {
        mcrf::Vector2i origin{-1, -1};
        int radius = -1;
        uint32_t transparency_gen = 0;
        std::vector<bool> visibility; // (2*radius+1)^2 bitmap
        int vis_side = 0; // 2*radius+1

        bool isValid(mcrf::Vector2i pos, int r, uint32_t gen) const {
            return vis_side > 0 && pos == origin && r == radius && gen == transparency_gen;
        }
        bool isVisible(int x, int y) const {
            int dx = x - origin.x + radius;
            int dy = y - origin.y + radius;
            if (dx < 0 || dx >= vis_side || dy < 0 || dy >= vis_side) return false;
            return visibility[dy * vis_side + dx];
        }
    } target_fov_cache;
    //void render(mcrf::Vector2f); //override final;

    UIEntity();
    ~UIEntity();


    // Visibility methods
    void updateVisibility();  // Update perspective_map from current FOV (#294)
    
    // #423: position, opacity and sprite offset setters. Attribute assignment and
    // animation both write through these. draw_pos is in tiles; x/y/pos are pixels,
    // draw_pos * the grid's cell size, so they exist only while the entity is on a grid.
    void assignDrawPos(mcrf::Vector2f tiles);
    // #431: the one writer of cell_position after construction. Setting the cell is a
    // teleport: draw_pos snaps to it (smooth movement = animating draw_pos). The
    // grid's spatial hash is keyed on cell_position, so it is re-bucketed here.
    void assignCell(mcrf::Vector2i cell);
    bool cellPixelSize(mcrf::Vector2f& out) const;  // false when not on a grid
    void assignOpacity(float o);
    void assignVisible(bool v);   // #739: repaints the grid's views and their caching ancestors
    void assignSpriteOffset(mcrf::Vector2f px);

    // Property system for animations. Every name is a readable attribute, in that
    // attribute's units (#423, #426).
    bool setProperty(const std::string& name, float value);
    bool setProperty(const std::string& name, int value);
    bool setProperty(const std::string& name, const mcrf::Vector2f& value);
    bool setProperty(const std::string& name, const mcrf::Color& value) { return false; }
    bool setProperty(const std::string& name, const std::string& value) { return false; }
    bool getProperty(const std::string& name, float& value) const;
    bool getProperty(const std::string& name, int& value) const;
    bool getProperty(const std::string& name, mcrf::Vector2f& value) const;
    bool getProperty(const std::string& name, mcrf::Color& value) const { return false; }
    bool getProperty(const std::string& name, std::string& value) const { return false; }
    bool hasProperty(const std::string& name) const;
    bool checkFloatTarget(const std::string& name, float final_value) const { return true; }
    bool checkVec2Target(const std::string& name, const mcrf::Vector2f& final_value) const { return true; }
    bool checkSize(mcrf::Vector2f) const { return true; }

    // Animation shorthand helper - creates and starts an animation on this entity
    // Returns a PyAnimation object. Used by the .animate() method.
    static PyObject* animate(PyUIEntityObject* self, PyObject* args, PyObject* kwds);

    // Methods that delegate to sprite
    mcrf::FloatRect layoutBounds() const { return sprite.layoutBounds(); }
    void move(float dx, float dy) { sprite.move(dx, dy); position.x += dx; position.y += dy; }
    void resize(float w, float h) { /* Entities don't support direct resizing */ }
    void assignSize(mcrf::Vector2f s) { resize(s.x, s.y); }   // the drawables' resize() path (#820)
    
    static PyObject* at(PyUIEntityObject* self, PyObject* args, PyObject* kwds);
    static PyObject* index(PyUIEntityObject* self, PyObject* Py_UNUSED(ignored));
    static PyObject* die(PyUIEntityObject* self, PyObject* Py_UNUSED(ignored));
    static PyObject* path_to(PyUIEntityObject* self, PyObject* args, PyObject* kwds);
    static PyObject* find_path(PyUIEntityObject* self, PyObject* args, PyObject* kwds);
    static PyObject* update_visibility(PyUIEntityObject* self, PyObject* Py_UNUSED(ignored));
    static PyObject* visible_entities(PyUIEntityObject* self, PyObject* args, PyObject* kwds);
    static int init(PyUIEntityObject* self, PyObject* args, PyObject* kwds);

    static PyObject* get_position(PyUIEntityObject* self, void* closure);
    static int set_position(PyUIEntityObject* self, PyObject* value, void* closure);
    static PyObject* get_perspective_map(PyUIEntityObject* self, void* closure);
    static int set_perspective_map(PyUIEntityObject* self, PyObject* value, void* closure);
    static PyObject* get_spritenumber(PyUIEntityObject* self, void* closure);
    static int set_spritenumber(PyUIEntityObject* self, PyObject* value, void* closure);
    // #313 - texture property (thin wrapper over the entity's own UISprite)
    static PyObject* get_texture(PyUIEntityObject* self, void* closure);
    static int set_texture(PyUIEntityObject* self, PyObject* value, void* closure);

    // #176 - Pixel position (pos, x, y) computed from draw_pos * tile_size
    static PyObject* get_pixel_pos(PyUIEntityObject* self, void* closure);
    static int set_pixel_pos(PyUIEntityObject* self, PyObject* value, void* closure);
    static PyObject* get_pixel_member(PyUIEntityObject* self, void* closure);
    static int set_pixel_member(PyUIEntityObject* self, PyObject* value, void* closure);
    static PyObject* get_grid(PyUIEntityObject* self, void* closure);
    static int set_grid(PyUIEntityObject* self, PyObject* value, void* closure);
    static PyObject* get_sprite_offset(PyUIEntityObject* self, void* closure);
    static int set_sprite_offset(PyUIEntityObject* self, PyObject* value, void* closure);
    static PyObject* get_sprite_offset_member(PyUIEntityObject* self, void* closure);
    static int set_sprite_offset_member(PyUIEntityObject* self, PyObject* value, void* closure);

    // #236 - Multi-tile entity size
    static PyObject* get_tile_size(PyUIEntityObject* self, void* closure);
    static int set_tile_size(PyUIEntityObject* self, PyObject* value, void* closure);
    static PyObject* get_tile_width(PyUIEntityObject* self, void* closure);
    static int set_tile_width(PyUIEntityObject* self, PyObject* value, void* closure);
    static PyObject* get_tile_height(PyUIEntityObject* self, void* closure);
    static int set_tile_height(PyUIEntityObject* self, PyObject* value, void* closure);
    // #237 - Composite sprite grid
    static PyObject* get_sprite_grid(PyUIEntityObject* self, void* closure);
    static int set_sprite_grid(PyUIEntityObject* self, PyObject* value, void* closure);

    // #295 - cell_pos (integer logical position)
    static PyObject* get_cell_pos(PyUIEntityObject* self, void* closure);
    static int set_cell_pos(PyUIEntityObject* self, PyObject* value, void* closure);
    static PyObject* get_cell_member(PyUIEntityObject* self, void* closure);
    static int set_cell_member(PyUIEntityObject* self, PyObject* value, void* closure);

    // #296 - Label system
    static PyObject* get_labels(PyUIEntityObject* self, void* closure);
    static int set_labels(PyUIEntityObject* self, PyObject* value, void* closure);

    // #299 - Step callback and default behavior
    static PyObject* get_step(PyUIEntityObject* self, void* closure);
    static int set_step(PyUIEntityObject* self, PyObject* value, void* closure);
    static PyObject* get_default_behavior(PyUIEntityObject* self, void* closure);
    static int set_default_behavior(PyUIEntityObject* self, PyObject* value, void* closure);

    // #300 - Behavior system properties
    static PyObject* get_behavior_type(PyUIEntityObject* self, void* closure);
    static PyObject* get_turn_order(PyUIEntityObject* self, void* closure);
    static int set_turn_order(PyUIEntityObject* self, PyObject* value, void* closure);
    static PyObject* get_move_speed(PyUIEntityObject* self, void* closure);
    static int set_move_speed(PyUIEntityObject* self, PyObject* value, void* closure);
    static PyObject* get_target_label(PyUIEntityObject* self, void* closure);
    static int set_target_label(PyUIEntityObject* self, PyObject* value, void* closure);
    static PyObject* get_sight_radius(PyUIEntityObject* self, void* closure);
    static int set_sight_radius(PyUIEntityObject* self, PyObject* value, void* closure);
    static PyObject* py_set_behavior(PyUIEntityObject* self, PyObject* args, PyObject* kwds);
    static PyObject* py_add_label(PyUIEntityObject* self, PyObject* arg);
    static PyObject* py_remove_label(PyUIEntityObject* self, PyObject* arg);
    static PyObject* py_has_label(PyUIEntityObject* self, PyObject* arg);

    static PyMethodDef methods[];
    static PyGetSetDef getsetters[];
    static PyObject* repr(PyUIEntityObject* self);

private:
    std::weak_ptr<GridData> grid_;
};

// Forward declaration of methods array
extern PyMethodDef UIEntity_all_methods[];

namespace mcrfpydef {
    inline PyTypeObject PyUIEntityType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.Entity",
        .tp_basicsize = sizeof(PyUIEntityObject),
        .tp_itemsize = 0,
        .tp_dealloc = [](PyObject* obj) {
            auto* self = (PyUIEntityObject*)obj;
            PyObject_GC_UnTrack(obj);
            if (self->weakreflist) PyObject_ClearWeakRefs(obj);
            self->data.reset();
            Py_TYPE(obj)->tp_free(obj);
        },
        .tp_repr = (reprfunc)UIEntity::repr,
        .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE | Py_TPFLAGS_HAVE_GC,
        .tp_doc = PyDoc_STR("Entity(grid_pos=None, texture=None, sprite_index=0, **kwargs)\n\n"
                            "A game entity that exists on a grid with sprite rendering.\n\n"
                            "Args:\n"
                            "    grid_pos (tuple, optional): Grid position as (x, y) tuple. Default: (0, 0)\n"
                            "    texture (Texture, optional): Texture object for sprite. Default: None (draws with its grid's texture)\n"
                            "    sprite_index (int, optional): Index into texture atlas. Default: 0\n\n"
                            "Keyword Args:\n"
                            "    grid (Grid): Grid to attach entity to. Default: None\n"
                            "    visible (bool): Visibility state. Default: True\n"
                            "    opacity (float): Opacity (0.0-1.0). Default: 1.0\n"
                            "    name (str): Element name for finding. Default: None\n"
                            "    x (float): X grid position override (tile coords). Default: 0\n"
                            "    y (float): Y grid position override (tile coords). Default: 0\n"
                            "    sprite_offset (tuple): Pixel offset for oversized sprites. Default: (0, 0)\n"
                            "    sprite_grid (list): Per-tile sprite indices for composite entities. Default: None\n\n"
                            "Attributes:\n"
                            "    pos (Vector): Pixel position relative to grid (requires grid attachment)\n"
                            "    x, y (float): Pixel position components (requires grid attachment)\n"
                            "    grid_pos (Vector): Integer tile coordinates (logical game position)\n"
                            "    grid_x, grid_y (int): Integer tile coordinate components\n"
                            "    draw_pos (Vector): Fractional tile position for smooth animation\n"
                            "    perspective_map (DiscreteMap | None): 3-state per-entity FOV memory\n"
                            "    texture (Texture | None): Its own sprite atlas; None draws with its grid's\n"
                            "    sprite_index (int): Current sprite index\n"
                            "    visible (bool): Visibility state\n"
                            "    opacity (float): Opacity value\n"
                            "    name (str): Element name\n"
                            "    sprite_offset (Vector): Pixel offset for oversized sprites\n"
                            "    sprite_offset_x (float): X component of sprite offset\n"
                            "    sprite_offset_y (float): Y component of sprite offset"),
        // #441: only what this wrapper exclusively owns (see mcrf::owns_exclusively).
        .tp_traverse = [](PyObject* obj, visitproc visit, void* arg) -> int {
            auto& d = ((PyUIEntityObject*)obj)->data;
            if (!d || !mcrf::owns_exclusively(d.use_count(), d->identity_pin.holds(obj) ? 1 : 0)) return 0;
            return d->traverseOwned(visit, arg);
        },
        .tp_clear = [](PyObject* obj) -> int {
            auto& d = ((PyUIEntityObject*)obj)->data;
            if (d && mcrf::owns_exclusively(d.use_count(), d->identity_pin.holds(obj) ? 1 : 0)) d->clearOwned();
            return 0;
        },
        .tp_methods = UIEntity_all_methods,
        .tp_getset = UIEntity::getsetters,
        .tp_base = NULL,
        .tp_init = (initproc)UIEntity::init,
        .tp_new = PyType_GenericNew,
    };
}
