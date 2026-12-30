// Entity3D.cpp - 3D game entity implementation

#include "Entity3D.h"
#include <cmath>
#include <algorithm>
#include "Viewport3D.h"
#include "EntityCollection3D.h"
#include "VoxelPoint.h"
#include "Model3D.h"
#include "Shader3D.h"
#include "PyVector.h"
#include "PyColor.h"
#include "PyWrap.h"
#include "PyTexture.h"
#include "../Capability.h"
#include "Animation.h"
#include "PyAnimation.h"
#include "PyAnimate.h"
#include "PyEasing.h"
#include "McRFPy_API.h"
#include "McRFPy_Doc.h"
#include "PyPositionHelper.h"
#include "UIGridPathfinding.h"
#include <cstdio>
#include <climits>
#include <cstring>

#include "GL.h"   // the GL header, and MCRF_HAS_GL (#731)

namespace mcrf {


// =============================================================================
// Constructor / Destructor
// =============================================================================

Entity3D::Entity3D()
    : grid_x_(0)
    , grid_z_(0)
    , world_pos_(0, 0, 0)
    , target_world_pos_(0, 0, 0)
{
}

Entity3D::Entity3D(int grid_x, int grid_z)
    : grid_x_(grid_x)
    , grid_z_(grid_z)
{
    updateWorldPosFromGrid();
    target_world_pos_ = world_pos_;
}

Entity3D::~Entity3D()
{
    // Clean up Python animation callback
    Py_XDECREF(py_anim_callback_);
    py_anim_callback_ = nullptr;

    // identity_pin releases itself; a pinned entity can't reach here anyway, since
    // its own wrapper keeps it alive.
    if (serial_number != 0) unregister_wrapper(serial_number);
    if (children_serial != 0) unregister_wrapper(children_serial);

    // #653: children that outlive their parent (someone else holds them) are detached,
    // which releases their pins. Releasing a pin can free a wrapper and run Python, so walk
    // a copy that keeps every child alive for the loop.
    if (children_ && !children_->empty()) {
        std::vector<std::shared_ptr<Entity3D>> kids;
        kids.swap(*children_);
        for (auto& c : kids) {
            if (!c) continue;
            c->parent_.reset();
            c->syncIdentityPin();
        }
    }
}

PyObject* Entity3D::pyobject_for(const std::shared_ptr<Entity3D>& entity)
{
    if (!entity) Py_RETURN_NONE;
    PyObject* obj = cached_wrapper<PyEntity3DObject>(entity->serial_number, &mcrfpydef::PyEntity3DType,
        [&](PyEntity3DObject* o) {
            // tp_alloc zero-fills; construct the shared_ptr in place.
            new (&o->data) std::shared_ptr<Entity3D>(entity);
            o->weakreflist = nullptr;
        });
    if (obj) entity->syncIdentityPin();  // #443: pin a new wrapper for a contained entity
    return obj;
}

// =============================================================================
// Position
// =============================================================================

void Entity3D::setGridPos(int x, int z, bool animate)
{
    if (x == grid_x_ && z == grid_z_) return;

    if (animate && !is_animating_) {
        // Queue the move for animation
        move_queue_.push({x, z});
        if (!is_animating_) {
            processNextMove();
        }
    } else if (!animate) {
        teleportTo(x, z);
    } else {
        // Already animating, queue this move
        move_queue_.push({x, z});
    }
}

void Entity3D::teleportTo(int x, int z)
{
    // Clear any pending moves
    clearPath();
    is_animating_ = false;

    grid_x_ = x;
    grid_z_ = z;
    updateCellRegistration();
    updateWorldPosFromGrid();
    target_world_pos_ = world_pos_;
}

float Entity3D::getTerrainHeight() const
{
    auto vp = viewport_.lock();
    if (!vp) return 0.0f;

    if (vp->isValidCell(grid_x_, grid_z_)) {
        return vp->at(grid_x_, grid_z_).height;
    }
    return 0.0f;
}

void Entity3D::updateWorldPosFromGrid()
{
    auto vp = viewport_.lock();
    float cellSize = vp ? vp->getCellSize() : 1.0f;

    world_pos_.x = grid_x_ * cellSize + cellSize * 0.5f;  // Center of cell
    world_pos_.z = grid_z_ * cellSize + cellSize * 0.5f;
    world_pos_.y = getTerrainHeight() + 0.5f;  // Slightly above terrain
}

// =============================================================================
// Viewport Integration
// =============================================================================

void Entity3D::setViewport(std::shared_ptr<Viewport3D> vp)
{
    // #560: memory of another viewport's grid describes the wrong cells here
    if (viewport_.lock() != vp) invalidateVoxelState();
    viewport_ = vp;
    if (vp) {
        parent_.reset();  // #653: a root, not a child
        updateWorldPosFromGrid();
        target_world_pos_ = world_pos_;
        updateCellRegistration();
    }
    // #436: the single ownership choke point. Last statement: releasing the pin can
    // drop the last reference to the wrapper, and with it this entity, when the caller
    // holds no shared_ptr of its own.
    syncIdentityPin();
}

void Entity3D::removeFromViewport()
{
    std::shared_ptr<std::vector<std::shared_ptr<Entity3D>>> list;
    if (auto p = getParent()) {
        list = p->children_;
    } else if (auto vp = getViewport()) {
        list = vp->getEntities();
    }
    if (!list) return;
    auto it = std::find_if(list->begin(), list->end(),
        [this](const std::shared_ptr<Entity3D>& e) { return e.get() == this; });
    if (it != list->end()) list->erase(it);
}

void Entity3D::moveToViewport(const std::shared_ptr<Viewport3D>& vp)
{
    removeFromViewport();
    vp->getEntities()->push_back(shared_from_this());
    setViewport(vp);  // last: syncs the pin (#436)
}

void Entity3D::syncIdentityPin()
{
    identity_pin.sync(!viewport_.expired() || !parent_.expired(), serial_number);
}

// =============================================================================
// Hierarchy (#653)
// =============================================================================

std::shared_ptr<Viewport3D> Entity3D::getRootViewport() const
{
    const Entity3D* e = this;
    std::shared_ptr<Entity3D> hold;  // keeps each ancestor alive while we read it
    while (auto p = e->parent_.lock()) {
        hold = p;
        e = hold.get();
    }
    return e->viewport_.lock();
}

bool Entity3D::canAdopt(const Entity3D* child) const
{
    if (!child) return false;
    const Entity3D* e = this;
    std::shared_ptr<Entity3D> hold;
    while (e) {
        if (e == child) return false;
        hold = e->parent_.lock();
        e = hold.get();
    }
    return true;
}

void Entity3D::setParent(const std::shared_ptr<Entity3D>& parent)
{
    if (parent) {
        // A child takes no part in the navigation grid: no viewport of its own, no path.
        if (!viewport_.expired()) invalidateVoxelState();
        viewport_.reset();
        clearPath();
        is_animating_ = false;
        target_world_pos_ = world_pos_;
    }
    parent_ = parent;
    // #436: the single ownership choke point. Last statement: releasing the pin can drop
    // the last reference to the wrapper, and with it this entity.
    syncIdentityPin();
}

bool Entity3D::moveToParent(const std::shared_ptr<Entity3D>& parent)
{
    if (!parent->canAdopt(this)) return false;  // #442's rule: refuse before any change
    removeFromViewport();
    parent->children_->push_back(shared_from_this());
    setParent(parent);  // last: syncs the pin (#436)
    return true;
}

mat4 Entity3D::getWorldMatrix() const
{
    mat4 m = getModelMatrix();
    std::shared_ptr<Entity3D> p = parent_.lock();
    while (p) {
        m = p->getModelMatrix() * m;
        p = p->parent_.lock();
    }
    return m;
}

int Entity3D::traverseOwned(visitproc visit, void* arg)
{
    Py_VISIT(py_anim_callback_);
    // A collection wrapper (parent.children) shares the vector and can keep the children
    // alive after this entity dies, so it speaks for them only while it is alone.
    if (!children_ || children_.use_count() != 1) return 0;
    for (const auto& c : *children_) {
        if (!c) continue;
        if (c->identity_pin.pinned()) {
            if (c->parent_.lock().get() == this) MCRF_VISIT(c->identity_pin.visit(visit, arg));
        } else if (c.use_count() == 1) {
            MCRF_VISIT(c->traverseOwned(visit, arg));
        }
    }
    return 0;
}

void Entity3D::clearOwned()
{
    Py_CLEAR(py_anim_callback_);
    if (!children_ || children_.use_count() != 1) return;
    // Decide first, act second: releasing a pin frees a wrapper, whose weakref callback
    // could run Python that edits this vector.
    std::vector<std::shared_ptr<Entity3D>> detach, descend;
    for (const auto& c : *children_) {
        if (!c) continue;
        if (c->identity_pin.pinned()) {
            if (c->parent_.lock().get() == this) detach.push_back(c);
        } else if (c.use_count() == 1) {
            descend.push_back(c);
        }
    }
    for (auto& c : descend) c->clearOwned();
    for (auto& c : detach) c->setParent(nullptr);
}

void Entity3D::updateCellRegistration()
{
    // Track the old position. VoxelPoint.entities scans the viewport's list (#697); there is
    // no per-cell registry to update.
    old_grid_x_ = grid_x_;
    old_grid_z_ = grid_z_;
}

// =============================================================================
// Visibility / FOV
// =============================================================================

void Entity3D::initVoxelState() const
{
    auto vp = viewport_.lock();
    if (!vp) {
        voxel_state_.clear();
        voxel_state_initialized_ = false;
        return;
    }

    int w = vp->getGridWidth();
    int d = vp->getGridDepth();
    if (w <= 0 || d <= 0) {
        voxel_state_.clear();
        voxel_state_initialized_ = false;
        return;
    }

    voxel_state_.resize(w * d);
    for (auto& state : voxel_state_) {
        state.visible = false;
        state.discovered = false;
    }
    voxel_state_initialized_ = true;
}

void Entity3D::updateVisibility()
{
    auto vp = viewport_.lock();
    if (!vp) return;

    if (!voxel_state_initialized_) {
        initVoxelState();
    }

    int w = vp->getGridWidth();
    int d = vp->getGridDepth();

    // Reset visibility (keep discovered)
    for (auto& state : voxel_state_) {
        state.visible = false;
    }

    // Compute FOV from entity position (radius 10, light walls, FOV.BASIC)
    if (!vp->isValidCell(grid_x_, grid_z_)) return;
    vp->computeFOV(grid_x_, grid_z_, 10);

    // Mark visible cells
    for (int z = 0; z < d; z++) {
        for (int x = 0; x < w; x++) {
            int idx = z * w + x;
            if (idx < static_cast<int>(voxel_state_.size()) && vp->isInFOV(x, z)) {
                voxel_state_[idx].visible = true;
                voxel_state_[idx].discovered = true;
            }
        }
    }
}

const VoxelPointState& Entity3D::getVoxelState(int x, int z) const
{
    static VoxelPointState empty;

    auto vp = viewport_.lock();
    if (!vp) return empty;

    if (!voxel_state_initialized_) {
        initVoxelState();
    }

    int w = vp->getGridWidth();
    if (x < 0 || x >= w || z < 0 || z >= vp->getGridDepth()) return empty;  // no row wrap-around
    int idx = z * w + x;
    if (idx >= 0 && idx < static_cast<int>(voxel_state_.size())) {
        return voxel_state_[idx];
    }
    return empty;
}

bool Entity3D::canSee(int x, int z) const
{
    return getVoxelState(x, z).visible;
}

bool Entity3D::hasDiscovered(int x, int z) const
{
    return getVoxelState(x, z).discovered;
}

// =============================================================================
// Pathfinding
// =============================================================================

std::vector<std::pair<int, int>> Entity3D::pathTo(int target_x, int target_z)
{
    auto vp = viewport_.lock();
    if (!vp) return {};

    return vp->findPath(grid_x_, grid_z_, target_x, target_z);
}

void Entity3D::followPath(const std::vector<std::pair<int, int>>& path, bool append)
{
    // #635: a new path replaces the queued steps, as 2D set_behavior() replaces a behavior;
    // the step in progress finishes (no snap), as with clear_path().
    if (!append) clearPath();
    for (const auto& step : path) {
        move_queue_.push(step);
    }
    if (!is_animating_ && !move_queue_.empty()) {
        processNextMove();
    }
}

void Entity3D::processNextMove()
{
    if (move_queue_.empty()) {
        is_animating_ = false;
        return;
    }

    auto next = move_queue_.front();
    move_queue_.pop();

    // Update grid position immediately (game logic)
    grid_x_ = next.first;
    grid_z_ = next.second;
    updateCellRegistration();

    // Set up animation
    move_start_pos_ = world_pos_;

    // Calculate target world position
    auto vp = viewport_.lock();
    float cellSize = vp ? vp->getCellSize() : 1.0f;
    float terrainHeight = getTerrainHeight();

    target_world_pos_.x = grid_x_ * cellSize + cellSize * 0.5f;
    target_world_pos_.z = grid_z_ * cellSize + cellSize * 0.5f;
    target_world_pos_.y = terrainHeight + 0.5f;

    is_animating_ = true;
    move_progress_ = 0.0f;
}

// =============================================================================
// Animation / Update
// =============================================================================

void Entity3D::update(float dt)
{
    // Walk: move_speed_ seconds per cell (#634). A dt longer than the rest of the current step
    // carries over into the next ones, so one long frame walks as far as many short ones.
    // #669: move_speed 0 is instant (as in 2D): the walk jumps to the end of its path on this
    // update, whatever dt is, and finishes as a timed walk does.
    if (move_speed_ == 0.0f) {   // the explicit instant rule (#669); also covers dt <= 0
        while (is_animating_) {
            world_pos_ = target_world_pos_;
            is_animating_ = false;
            if (!move_queue_.empty()) processNextMove();
        }
    }
    float remaining = dt;
    while (is_animating_ && remaining > 0.0f) {
        const float left = (1.0f - move_progress_) * move_speed_;  // seconds to finish this step
        if (remaining < left) {
            move_progress_ += remaining / move_speed_;
            world_pos_ = vec3::lerp(move_start_pos_, target_world_pos_, move_progress_);
            break;
        }
        remaining -= left;
        world_pos_ = target_world_pos_;
        is_animating_ = false;
        if (!move_queue_.empty()) processNextMove();
    }

    // Update skeletal animation
    updateAnimation(dt);
}

// #449: every name animate() accepts is a readable attribute, animated in its units.
// World position is world_x/world_y/world_z (floats); `pos`/`grid_pos` is the integer
// cell and is not animatable. `color`, anim_time, anim_speed and move_speed are excluded.
bool Entity3D::checkFloatTarget(const std::string& name, float final_value) const
{
    if (name == "scale" || name == "scale_x" || name == "scale_y" || name == "scale_z") {
        if (!(final_value > 0.0f)) {
            PyErr_Format(PyExc_ValueError, "%s must be > 0, got %R", name.c_str(),
                         mcrf::PyRef(PyFloat_FromDouble(final_value)).get());
            return false;
        }
    }
    return true;
}

namespace {
bool allDigitsKey(const std::string& s)
{
    if (s.empty() || s.size() > 9) return false;
    for (char ch : s) if (ch < '0' || ch > '9') return false;
    return true;
}

// "material[KEY].sprite_index" (#811): KEY, or false for any other name.
bool splitMaterialProperty(const std::string& name, std::string& key)
{
    static const char prefix[] = "material[";
    static const char suffix[] = "].sprite_index";
    const size_t np = sizeof prefix - 1, ns = sizeof suffix - 1;
    if (name.size() <= np + ns || name.compare(0, np, prefix) != 0 ||
        name.compare(name.size() - ns, ns, suffix) != 0) return false;
    key = name.substr(np, name.size() - np - ns);
    return true;
}

// The normalised form "material[INDEX].sprite_index": the index, in range of `materials`.
bool materialIndexProperty(const std::string& name, size_t materials, int& index)
{
    std::string key;
    if (!splitMaterialProperty(name, key) || !allDigitsKey(key)) return false;
    index = std::stoi(key);
    return index >= 0 && static_cast<size_t>(index) < materials;
}

// The fewest cells among the textures the textured submeshes of `m` draw; 0 if none is.
int wholeCellCount(const Model3D& m)
{
    int fewest = -1;
    for (const auto& [mi, uvs] : m.surfaces()) {
        if (!uvs) continue;
        const PyTexture* tex = m.textureFor(mi);
        if (!tex) continue;
        const int c = tex->getSpriteCount();
        if (fewest < 0 || c < fewest) fewest = c;
    }
    return fewest < 0 ? 0 : fewest;
}
}  // namespace

std::string Entity3D::materialLabel(const Model3D& model, int index)
{
    const ModelMaterial* mat = model.materialAt(index);
    if (mat && !mat->name.empty()) return "'" + mat->name + "'";
    return "#" + std::to_string(index);
}

bool Entity3D::checkSpriteCell(long index, const std::shared_ptr<Model3D>& model)
{
    if (index < 0) {
        PyErr_Format(PyExc_IndexError, "sprite_index must be >= 0 or None, got %ld", index);
        return false;
    }
    if (!model) return true;   // checked when a model is assigned
    // #811: the whole-model cell applies to every textured submesh (UVs and a texture in
    // effect: the Model3D.texture override, else its material's texture), so each of their
    // textures must have it. Submeshes with a material cell of their own are checked anyway:
    // clearing that cell later must not reveal a cell that does not exist.
    bool any = false;
    for (const auto& [mi, uvs] : model->surfaces()) {
        if (!uvs) continue;
        const PyTexture* tex = model->textureFor(mi);
        if (!tex) continue;
        any = true;
        const int count = tex->getSpriteCount();
        const std::string whose = model->getTexture()
            ? std::string("the model's texture")
            : "the texture of material " + materialLabel(*model, mi);
        if (count <= 0) {
            PyErr_Format(PyExc_IndexError, "sprite_index %ld is out of range: %s has no sprite "
                         "cells (did it load?)", index, whose.c_str());
            return false;
        }
        if (index >= count) {
            PyErr_Format(PyExc_IndexError,
                         "sprite_index %ld is out of range: %s has %d cells (0..%d); sprite_index "
                         "applies to every textured submesh, so each texture must have the cell "
                         "(set_material_cell() picks a cell for one material)",
                         index, whose.c_str(), count, count - 1);
            return false;
        }
    }
    if (!any) {
        PyErr_Format(PyExc_ValueError,
                     "sprite_index %ld: the entity's model has no texture, so it has no cells "
                     "(give the model a texture first, or use sprite_index = None)", index);
        return false;
    }
    return true;
}

bool Entity3D::resolveMaterialKey(const Model3D& model, const std::string& key, int& index)
{
    const int n = static_cast<int>(model.getMaterials().size());
    if (allDigitsKey(key)) {
        index = std::stoi(key);
        if (index >= n) {
            PyErr_Format(PyExc_IndexError, "material index %d is out of range: model '%s' has %d "
                         "materials", index, model.getName().c_str(), n);
            return false;
        }
        return true;
    }
    if (key.empty()) {
        PyErr_Format(PyExc_KeyError, "material name is empty: address an unnamed material of "
                     "model '%s' by its index", model.getName().c_str());
        return false;
    }
    index = model.findMaterial(key);
    if (index == -2) {
        PyErr_Format(PyExc_ValueError, "material name '%s' is ambiguous: several materials of "
                     "model '%s' share it; use its index", key.c_str(), model.getName().c_str());
        return false;
    }
    if (index < 0) {
        PyErr_Format(PyExc_KeyError, "model '%s' has no material named '%s' (material_names "
                     "lists them)", model.getName().c_str(), key.c_str());
        return false;
    }
    return true;
}

bool Entity3D::checkMaterialCell(long cell, const Model3D& model, int index)
{
    const std::string label = materialLabel(model, index);
    if (cell < 0) {
        PyErr_Format(PyExc_IndexError, "material %s cell must be >= 0 or None, got %ld",
                     label.c_str(), cell);
        return false;
    }
    bool uvs = false;
    for (const auto& [mi, has_uvs] : model.surfaces()) uvs = uvs || (mi == index && has_uvs);
    if (!uvs) {
        PyErr_Format(PyExc_ValueError, "material %s of model '%s' has no faces with UVs, so a "
                     "texture cell cannot be drawn on it", label.c_str(), model.getName().c_str());
        return false;
    }
    const PyTexture* tex = model.textureFor(index);
    if (!tex) {
        PyErr_Format(PyExc_ValueError, "material %s of model '%s' has no texture (and the model "
                     "no texture override), so it has no cells", label.c_str(),
                     model.getName().c_str());
        return false;
    }
    const int count = tex->getSpriteCount();
    if (cell >= count) {
        PyErr_Format(PyExc_IndexError, "cell %ld is out of range: the texture material %s draws "
                     "has %d cells (0..%d)", cell, label.c_str(), count, count - 1);
        return false;
    }
    return true;
}

bool Entity3D::checkCellsFor(const std::shared_ptr<Model3D>& model) const
{
    if (!model) return true;
    if (sprite_index_ >= 0 && !checkSpriteCell(sprite_index_, model)) return false;
    for (const auto& e : material_cells_) {
        int index;
        if (!resolveMaterialKey(*model, e.key, index)) return false;
        if (!checkMaterialCell(e.cell, *model, index)) return false;
    }
    return true;
}

namespace {
// The canonical key of material `index`: its name when that names it alone and is not all
// digits (so it survives a swap to another model with the same material names), else its index.
std::string canonicalMaterialKey(const Model3D& m, int index)
{
    const ModelMaterial* mat = m.materialAt(index);
    if (mat && !mat->name.empty() && !allDigitsKey(mat->name) && m.findMaterial(mat->name) == index)
        return mat->name;
    return std::to_string(index);
}
}  // namespace

void Entity3D::resolveMaterialCells()
{
    material_cells_resolved_.clear();
    if (!model_) {
        for (auto& e : material_cells_) e.index = -1;
        return;
    }
    material_cells_resolved_.assign(model_->getMaterials().size(), -1);
    // Later entries win; entries naming one material collapse to its canonical key. An entry
    // this model cannot resolve (only reachable from C++: Python checks first) stays stored,
    // unresolved.
    std::vector<MaterialCellEntry> kept;
    for (auto& e : material_cells_) {
        int index = -1;
        const int n = static_cast<int>(material_cells_resolved_.size());
        if (allDigitsKey(e.key)) {
            index = std::stoi(e.key);
            if (index >= n) index = -1;
        } else if (!e.key.empty()) {
            index = model_->findMaterial(e.key);
        }
        if (index < 0) {
            e.index = -1;
            kept.push_back(e);
            continue;
        }
        for (auto it = kept.begin(); it != kept.end();) {
            it = it->index == index ? kept.erase(it) : it + 1;
        }
        kept.push_back({canonicalMaterialKey(*model_, index), e.cell, index});
    }
    material_cells_ = std::move(kept);
    for (const auto& e : material_cells_)
        if (e.index >= 0) material_cells_resolved_[e.index] = e.cell;
}

void Entity3D::setResolvedMaterialCell(int index, int cell)
{
    for (auto it = material_cells_.begin(); it != material_cells_.end();) {
        it = it->index == index ? material_cells_.erase(it) : it + 1;
    }
    if (cell >= 0) material_cells_.push_back({canonicalMaterialKey(*model_, index), cell, index});
    if (index >= 0 && static_cast<size_t>(index) < material_cells_resolved_.size())
        material_cells_resolved_[index] = cell;
}

bool Entity3D::checkIntTarget(const std::string& name, const std::vector<int>& values,
                              bool frame_list, bool delta) const
{
    int mindex;
    if (model_ && materialIndexProperty(name, material_cells_resolved_.size(), mindex)) {
        const int current = material_cells_resolved_[mindex];
        if (!frame_list && current < 0) {
            PyErr_Format(PyExc_ValueError,
                         "material %s has no cell (None, its whole texture), so there is no cell to "
                         "animate from: set_material_cell() a starting cell first, or animate a "
                         "frame list", materialLabel(*model_, mindex).c_str());
            return false;
        }
        for (int v : values) {
            const long end = (!frame_list && delta) ? static_cast<long>(current) + v : v;
            if (!checkMaterialCell(end, *model_, mindex)) return false;
        }
        return true;
    }
    if (name != "sprite_index") return true;
    if (!frame_list && sprite_index_ < 0) {
        PyErr_SetString(PyExc_ValueError,
                        "sprite_index is None (the whole texture), so there is no cell to animate "
                        "from: assign a starting cell first, or animate a frame list");
        return false;
    }
    for (int v : values) {
        const long end = (!frame_list && delta) ? static_cast<long>(sprite_index_) + v : v;
        if (!checkSpriteCell(end, model_)) return false;
    }
    return true;
}

namespace {
// #742: None (-> -1, no cell) or an int that names a cell of `model`'s texture.
bool parseSpriteIndex(PyObject* value, const std::shared_ptr<Model3D>& model, int& out)
{
    if (value == Py_None) { out = -1; return true; }
    if (!PyLong_Check(value)) {
        PyErr_Format(PyExc_TypeError, "sprite_index must be an int or None, not %.200s",
                     Py_TYPE(value)->tp_name);
        return false;
    }
    int overflow = 0;
    const long v = PyLong_AsLongAndOverflow(value, &overflow);
    if (v == -1 && PyErr_Occurred()) return false;
    if (overflow || v > INT_MAX) {
        PyErr_SetString(PyExc_IndexError, "sprite_index is out of range");
        return false;
    }
    if (!Entity3D::checkSpriteCell(v, model)) return false;
    out = static_cast<int>(v);
    return true;
}
}  // namespace

namespace {
// The ends are checked (checkFloatTarget); an easing that overshoots (back, elastic) passes
// through values below them, so a scale is kept positive on the way.
inline float positiveScale(float v) { return v > 1e-6f ? v : 1e-6f; }
}

bool Entity3D::parseScale(PyObject* value, mcrf::vec3& out, const char* what)
{
    float c[3];
    if (PyFloat_Check(value) || PyLong_Check(value)) {
        if (!mcrf::to_float(value, c[0], what)) return false;
        c[1] = c[2] = c[0];
    } else if (PyTuple_Check(value) || PyList_Check(value)) {
        if (PySequence_Size(value) != 3) {
            PyErr_Format(PyExc_ValueError, "%s must be a number or an (sx, sy, sz) tuple", what);
            return false;
        }
        for (int i = 0; i < 3; i++) {
            mcrf::PyRef item(PySequence_GetItem(value, i));
            if (!item) return false;
            if (!mcrf::to_float(item.get(), c[i], what)) return false;
        }
    } else {
        PyErr_Format(PyExc_TypeError, "%s must be a number or an (sx, sy, sz) tuple", what);
        return false;
    }
    for (float f : c) {
        if (!(f > 0.0f)) {
            PyErr_Format(PyExc_ValueError, "%s must be > 0 (got %R)", what,
                         mcrf::PyRef(PyFloat_FromDouble(f)).get());
            return false;
        }
    }
    out = mcrf::vec3(c[0], c[1], c[2]);
    return true;
}

bool Entity3D::setProperty(const std::string& name, float value)
{
    if (name == "world_x") { world_pos_.x = value; return true; }
    if (name == "world_y") { world_pos_.y = value; return true; }
    if (name == "world_z") { world_pos_.z = value; return true; }
    if (name == "rotation") { rotation_ = value; return true; }
    if (name == "pitch") { pitch_ = value; return true; }
    if (name == "roll") { roll_ = value; return true; }
    if (name == "depth_bias") { depth_bias_ = value; return true; }
    if (name == "scale") { const float s = positiveScale(value); scale_ = vec3(s, s, s); return true; }
    if (name == "scale_x") { scale_.x = positiveScale(value); return true; }
    if (name == "scale_y") { scale_.y = positiveScale(value); return true; }
    if (name == "scale_z") { scale_.z = positiveScale(value); return true; }
    return false;
}

bool Entity3D::setProperty(const std::string& name, int value)
{
    if (name == "sprite_index") {
        // The ends were checked (checkIntTarget, at animate() and when the animation started)
        // and Animation keeps an overshooting easing between them; nothing is clamped against
        // the live texture here, so a texture that shrank under a running animation reaches
        // the draw-time warning. Never below 0: -1 would be None.
        sprite_index_ = value < 0 ? 0 : value;
        return true;
    }
    int mindex;
    if (model_ && materialIndexProperty(name, material_cells_resolved_.size(), mindex)) {
        setResolvedMaterialCell(mindex, value < 0 ? 0 : value);   // #811: as sprite_index
        return true;
    }
    if (name == "visible") { visible_ = value != 0; return true; }
    if (name == "unlit") { unlit_ = value != 0; return true; }
    return false;
}

bool Entity3D::getProperty(const std::string& name, float& value) const
{
    if (name == "world_x") { value = world_pos_.x; return true; }
    if (name == "world_y") { value = world_pos_.y; return true; }
    if (name == "world_z") { value = world_pos_.z; return true; }
    if (name == "rotation") { value = rotation_; return true; }
    if (name == "pitch") { value = pitch_; return true; }
    if (name == "roll") { value = roll_; return true; }
    if (name == "depth_bias") { value = depth_bias_; return true; }
    if (name == "scale") { value = scale_.x; return true; }  // uniform scale
    if (name == "scale_x") { value = scale_.x; return true; }
    if (name == "scale_y") { value = scale_.y; return true; }
    if (name == "scale_z") { value = scale_.z; return true; }
    return false;
}

bool Entity3D::getProperty(const std::string& name, int& value) const
{
    if (name == "sprite_index") { value = sprite_index_; return true; }
    int mindex;
    if (model_ && materialIndexProperty(name, material_cells_resolved_.size(), mindex)) {
        value = material_cells_resolved_[mindex];   // -1: None
        return true;
    }
    if (name == "visible") { value = visible_ ? 1 : 0; return true; }
    if (name == "unlit") { value = unlit_ ? 1 : 0; return true; }
    return false;
}

namespace {
// "bone[KEY].rotation" / ".translation" / ".scale" (#791): KEY and the component's bit, or
// false for any other name.
bool splitBoneProperty(const std::string& name, std::string& key, unsigned char& comp)
{
    if (name.compare(0, 5, "bone[") != 0) return false;
    static const struct { const char* suffix; unsigned char bit; } comps[] = {
        {"].rotation", BONE_R}, {"].translation", BONE_T}, {"].scale", BONE_S}};
    for (const auto& c : comps) {
        const size_t n = std::strlen(c.suffix);
        if (name.size() > 5 + n && name.compare(name.size() - n, n, c.suffix) == 0) {
            key = name.substr(5, name.size() - 5 - n);
            comp = c.bit;
            return true;
        }
    }
    return false;
}


// The normalised form "bone[INDEX].comp": the index (in range of `bones`) and the bit.
bool boneIndexProperty(const std::string& name, size_t bones, int& index, unsigned char& comp)
{
    std::string key;
    if (!splitBoneProperty(name, key, comp) || !allDigitsKey(key)) return false;
    index = std::stoi(key);
    return index >= 0 && static_cast<size_t>(index) < bones;
}
}  // namespace

bool Entity3D::hasProperty(const std::string& name) const
{
    int index; unsigned char comp;
    if (model_ && boneIndexProperty(name, model_->getBoneCount(), index, comp)) return true;
    if (model_ && materialIndexProperty(name, material_cells_resolved_.size(), index)) return true;
    return name == "world_x" || name == "world_y" || name == "world_z" ||
           name == "rotation" || name == "pitch" || name == "roll" || name == "depth_bias" ||
           name == "scale" || name == "scale_x" || name == "scale_y" || name == "scale_z" ||
           name == "sprite_index" || name == "visible" || name == "unlit";
}

bool Entity3D::normalizeAnimProperty(std::string& name) const
{
    std::string key;
    unsigned char comp;
    if (splitMaterialProperty(name, key)) {   // #811: "material[NAME].sprite_index"
        if (!model_) {
            PyErr_Format(PyExc_ValueError, "'%s': this Entity3D has no model (material properties "
                         "need a model)", name.c_str());
            return false;
        }
        int index;
        if (!resolveMaterialKey(*model_, key, index)) return false;
        name = "material[" + std::to_string(index) + "].sprite_index";
        return true;
    }
    if (!splitBoneProperty(name, key, comp)) return true;  // not a bone property
    if (!model_ || !model_->hasSkeleton() || model_->getBoneCount() == 0) {
        PyErr_Format(PyExc_ValueError,
            "'%s': this Entity3D's model has no skeleton (bone properties need a skinned model)",
            name.c_str());
        return false;
    }
    int index;
    if (allDigitsKey(key)) {
        index = std::stoi(key);
        if (static_cast<size_t>(index) >= model_->getBoneCount()) {
            PyErr_Format(PyExc_ValueError, "'%s': bone index %d out of range: model '%s' has %d bones",
                         name.c_str(), index, model_->getName().c_str(),
                         static_cast<int>(model_->getBoneCount()));
            return false;
        }
    } else {
        index = model_->getSkeleton().findUniqueBone(key);
        if (index == -2) {
            PyErr_Format(PyExc_ValueError,
                "'%s': bone name '%s' is ambiguous: several bones of model '%s' share it; use its index",
                name.c_str(), key.c_str(), model_->getName().c_str());
            return false;
        }
        if (index < 0) {
            PyErr_Format(PyExc_ValueError, "'%s': model '%s' has no bone named '%s'",
                         name.c_str(), model_->getName().c_str(), key.c_str());
            return false;
        }
    }
    const char* suffix = comp == BONE_R ? "rotation" : comp == BONE_T ? "translation" : "scale";
    name = "bone[" + std::to_string(index) + "]." + suffix;
    return true;
}

bool Entity3D::getProperty(const std::string& name, AnimQuat& value) const
{
    int index; unsigned char comp;
    if (!model_ || !boneIndexProperty(name, model_->getBoneCount(), index, comp) || comp != BONE_R)
        return false;
    vec3 t, s; quat r;
    currentBoneTRS(index, t, r, s);
    value = AnimQuat{r.x, r.y, r.z, r.w};
    return true;
}

bool Entity3D::getProperty(const std::string& name, AnimVec3& value) const
{
    int index; unsigned char comp;
    if (!model_ || !boneIndexProperty(name, model_->getBoneCount(), index, comp) || comp == BONE_R)
        return false;
    vec3 t, s; quat r;
    currentBoneTRS(index, t, r, s);
    const vec3& v = comp == BONE_T ? t : s;
    value = AnimVec3{v.x, v.y, v.z};
    return true;
}

bool Entity3D::setProperty(const std::string& name, const AnimQuat& value)
{
    int index; unsigned char comp;
    if (!model_ || !boneIndexProperty(name, model_->getBoneCount(), index, comp) || comp != BONE_R)
        return false;
    const quat r = quat(value.x, value.y, value.z, value.w).normalized();
    setBonePose(index, nullptr, &r, nullptr);
    return true;
}

bool Entity3D::setProperty(const std::string& name, const AnimVec3& value)
{
    int index; unsigned char comp;
    if (!model_ || !boneIndexProperty(name, model_->getBoneCount(), index, comp) || comp == BONE_R)
        return false;
    if (comp == BONE_T) {
        const vec3 t(value.x, value.y, value.z);
        setBonePose(index, &t, nullptr, nullptr);
    } else {
        // The ends are checked (checkVec3Target: non-zero). A bone scale may be negative (a
        // mirrored rest decomposes so), so nothing is clamped on the way.
        const vec3 s(value.x, value.y, value.z);
        setBonePose(index, nullptr, nullptr, &s);
    }
    return true;
}

bool Entity3D::checkVec3Target(const std::string& name, const AnimVec3& v) const
{
    int index; unsigned char comp;
    if (!model_ || !boneIndexProperty(name, model_->getBoneCount(), index, comp) || comp != BONE_S)
        return true;
    if (v.x == 0.0f || v.y == 0.0f || v.z == 0.0f || !std::isfinite(v.x) || !std::isfinite(v.y) ||
        !std::isfinite(v.z)) {
        PyErr_Format(PyExc_ValueError, "%s: every scale factor must be finite and non-zero, got (%R, %R, %R)",
                     name.c_str(), mcrf::PyRef(PyFloat_FromDouble(v.x)).get(),
                     mcrf::PyRef(PyFloat_FromDouble(v.y)).get(), mcrf::PyRef(PyFloat_FromDouble(v.z)).get());
        return false;
    }
    return true;
}

// =============================================================================
// Bone poses (#791)
// =============================================================================

void Entity3D::setBonePose(int bone, const vec3* t, const quat* r, const vec3* s)
{
    if (!model_ || bone < 0 || static_cast<size_t>(bone) >= model_->getBoneCount()) return;
    if (bone_pose_.size() != model_->getBoneCount()) {
        bone_pose_.assign(model_->getBoneCount(), BonePose{});
    }
    BonePose& p = bone_pose_[bone];
    if (t) { p.t = *t; p.mask |= BONE_T; }
    if (r) { p.r = *r; p.mask |= BONE_R; }
    if (s) { p.s = *s; p.mask |= BONE_S; }
}

void Entity3D::clearBonePose(int bone)
{
    if (bone < 0) {
        bone_pose_.clear();
        return;
    }
    if (static_cast<size_t>(bone) >= bone_pose_.size()) return;
    bone_pose_[bone].mask = 0;
    for (const auto& p : bone_pose_) if (p.mask) return;
    bone_pose_.clear();  // nothing set any more: back to no pose
}

unsigned char Entity3D::getBonePose(int bone, vec3& t, quat& r, vec3& s) const
{
    if (bone < 0 || static_cast<size_t>(bone) >= bone_pose_.size()) return 0;
    const BonePose& p = bone_pose_[bone];
    t = p.t; r = p.r; s = p.s;
    return p.mask;
}

void Entity3D::currentBoneTRS(int bone, vec3& t, quat& r, vec3& s) const
{
    const Bone& b = model_->getSkeleton().bones[bone];
    t = b.rest_translation; r = b.rest_rotation; s = b.rest_scale;
    if (const AnimationClip* clip = anim_clip_.empty() ? nullptr : model_->findClip(anim_clip_)) {
        for (const auto& ch : clip->channels) {
            if (ch.bone_index != bone) continue;
            vec3 ct = t, cs = s; quat cr = r;
            ch.sample(anim_time_, ct, cr, cs);
            switch (ch.path) {
                case AnimationChannel::Path::Translation: t = ct; break;
                case AnimationChannel::Path::Rotation: r = cr; break;
                case AnimationChannel::Path::Scale: s = cs; break;
            }
        }
    }
    vec3 pt, ps; quat pr;
    const unsigned char mask = getBonePose(bone, pt, pr, ps);
    if (mask & BONE_T) t = pt;
    if (mask & BONE_R) r = pr;
    if (mask & BONE_S) s = ps;
}

void Entity3D::stopBoneAnimations(const std::vector<std::pair<int, unsigned char>>& claims)
{
    if (claims.empty()) return;
    // A chain or group step (#797) holding one of the components is cancelled (#800: only
    // that step), as animate() on it with conflict_mode='replace' would cancel it.
    static const char* const comp_names[] = {"translation", "rotation", "scale"};
    for (const auto& c : claims)
        for (int k = 0; k < 3; ++k)
            if (c.second & (1u << k))
                AnimationManager::getInstance().cancelClaim(
                    this, "bone[" + std::to_string(c.first) + "]." + comp_names[k]);
    auto& manager = AnimationManager::getInstance();
    // Active animations, and those started during this update (an animation callback's)
    for (const auto* list : {&manager.getActiveAnimations(), &manager.getPendingAnimations()}) {
        for (const auto& anim : *list) {
            if (!anim || anim->isStopped() || anim->getTargetPtr() != this) continue;
            int index; unsigned char comp;
            if (!boneIndexProperty(anim->getTargetProperty(), SIZE_MAX, index, comp)) continue;
            for (const auto& c : claims) {
                if (c.first == index && (c.second & comp)) { anim->stop(); break; }
            }
        }
    }
}

// =============================================================================
// Skeletal Animation
// =============================================================================

void Entity3D::setAnimClip(const std::string& name)
{
    if (anim_clip_ == name) return;

    anim_clip_ = name;
    anim_time_ = 0.0f;
    anim_paused_ = false;

    // Initialize bone matrices if model has skeleton
    if (model_ && model_->hasSkeleton()) {
        if (name.empty() || !model_->findClip(name)) {
            // No usable clip: draw the rest pose, as when no clip was ever set.
            // (Sizing the matrices to identity here would draw the bind pose
            // instead: samplePose leaves them untouched with no clip to sample.)
            bone_matrices_.clear();
            return;
        }
        size_t bone_count = model_->getBoneCount();
        bone_matrices_.resize(bone_count);
        for (auto& m : bone_matrices_) {
            m = mat4::identity();
        }
    }
}

void Entity3D::updateAnimation(float dt)
{
    // Handle auto-animate (play walk/idle based on movement state)
    if (auto_animate_ && model_ && model_->hasSkeleton()) {
        bool currently_moving = isMoving();
        if (currently_moving != was_moving_) {
            was_moving_ = currently_moving;
            if (currently_moving) {
                // Started moving - play walk clip
                if (model_->findClip(walk_clip_)) {
                    setAnimClip(walk_clip_);
                }
            } else {
                // Stopped moving - play idle clip
                if (model_->findClip(idle_clip_)) {
                    setAnimClip(idle_clip_);
                }
            }
        }
    }

    // Early out if no model, no skeleton, or no animation
    if (!model_ || !model_->hasSkeleton()) return;
    if (anim_clip_.empty() || anim_paused_) return;

    const AnimationClip* clip = model_->findClip(anim_clip_);
    if (!clip) return;

    // Advance time
    anim_time_ += dt * anim_speed_;

    // Handle loop/completion
    if (anim_time_ >= clip->duration) {
        if (anim_loop_) {
            // A clip of one pose (its only key at 0) lasts no time: fmod by 0 is NaN (#838)
            anim_time_ = clip->duration > 0.0f ? std::fmod(anim_time_, clip->duration) : 0.0f;
        } else {
            anim_time_ = clip->duration;
            anim_paused_ = true;

            // Fire callback
            if (on_anim_complete_) {
                on_anim_complete_(this, anim_clip_);
            }

            // Fire Python callback with this entity's wrapper (#430: the cached
            // wrapper, so a subclass instance comes back as itself)
            if (py_anim_callback_) {
                // Held: the callback may replace on_anim_complete (dropping the last reference)
                PyObject* cb = py_anim_callback_;
                Py_INCREF(cb);
                PyObject* target = pyobject_for(shared_from_this());
                PyObject* result = target
                    ? PyObject_CallFunction(cb, "(Os)", target, anim_clip_.c_str())
                    : nullptr;
                Py_XDECREF(target);
                Py_DECREF(cb);
                if (result) {
                    Py_DECREF(result);
                } else {
                    // #569: a callback inside the frame; step() re-raises it
                    mcrf::print_callback_error("Entity3D on_anim_complete");
                }
            }
        }
    }
}

void Entity3D::samplePose()
{
    if (!model_ || !model_->hasSkeleton()) return;
    const AnimationClip* clip = anim_clip_.empty() ? nullptr : model_->findClip(anim_clip_);
    if (!clip && bone_pose_.empty() && model_->restIsBind()) {
        // Nothing moves the skeleton and its rest pose is where the vertices were given:
        // Model3D::render draws that, inside the model's bounds (#656)
        bone_matrices_.clear();
        return;
    }
    // Otherwise the rest pose (what a pose starts from) is skinned below, and bounded by the
    // posed bounds, even with no clip and no pose (#791: a glTF whose bind is not its rest)

    const Skeleton& skeleton = model_->getSkeleton();
    const size_t n = skeleton.bones.size();
    // The bones, then the non-joint nodes above them, which only a clip moves (#801)
    const size_t slots = skeleton.slotCount();

    // Rest pose, then the clip's channels, then the pose layer, component by component
    // (#795, #791). A bone nothing touched keeps its exact rest matrix.
    std::vector<BoneTRS> trs(slots);
    std::vector<unsigned char> mask(slots, 0);
    for (size_t i = 0; i < n; i++) {
        const Bone& b = skeleton.bones[i];
        trs[i].t = b.rest_translation;
        trs[i].r = b.rest_rotation;
        trs[i].s = b.rest_scale;
    }
    for (size_t i = n; i < slots; i++) trs[i] = skeleton.nodes[i - n].rest;
    if (clip) clip->sample(anim_time_, trs, mask);
    for (size_t i = 0; i < n && i < bone_pose_.size(); i++) {
        const BonePose& p = bone_pose_[i];
        if (!p.mask) continue;
        if (p.mask & BONE_T) trs[i].t = p.t;
        if (p.mask & BONE_R) trs[i].r = p.r;
        if (p.mask & BONE_S) trs[i].s = p.s;
        mask[i] |= p.mask;
    }
    const std::vector<mat4>& rest_locals = model_->getDefaultBoneTransforms();   // per slot
    std::vector<mat4> local_transforms(slots);
    for (size_t i = 0; i < slots; i++) {
        local_transforms[i] = mask[i] ? trs[i].toMatrix() : rest_locals[i];
    }

    // Compute global transforms
    std::vector<mat4> global_transforms;
    skeleton.computeGlobalTransforms(local_transforms, global_transforms);

    // Compute final bone matrices (global * inverse_bind)
    skeleton.computeBoneMatrices(global_transforms, bone_matrices_);

    // Posed bounds (#791): a skinned vertex is a weighted average of its bones' matrices
    // applied to it, so it lies in the hull of every bone matrix applied to the rest bounds'
    // corners. The rest bounds stay in for unskinned submeshes.
    auto rest = model_->getBounds();
    posed_min_ = rest.first;
    posed_max_ = rest.second;
    for (const mat4& m : bone_matrices_) {
        for (int c = 0; c < 8; c++) {
            const vec3 corner((c & 1) ? rest.second.x : rest.first.x,
                              (c & 2) ? rest.second.y : rest.first.y,
                              (c & 4) ? rest.second.z : rest.first.z);
            const vec3 p = m.transformPoint(corner);
            posed_min_ = vec3(std::min(posed_min_.x, p.x), std::min(posed_min_.y, p.y),
                              std::min(posed_min_.z, p.z));
            posed_max_ = vec3(std::max(posed_max_.x, p.x), std::max(posed_max_.y, p.y),
                              std::max(posed_max_.z, p.z));
        }
    }
}

int Entity3D::getAnimFrame() const
{
    if (!model_ || !model_->hasSkeleton()) return 0;

    const AnimationClip* clip = model_->findClip(anim_clip_);
    if (!clip || clip->duration <= 0) return 0;

    // Approximate frame at 30fps
    return static_cast<int>(anim_time_ * 30.0f);
}

// =============================================================================
// Rendering
// =============================================================================

mat4 Entity3D::getModelMatrix() const
{
    // T * Ry(yaw) * Rx(-pitch) * Rz(roll) * S: scale, then roll, pitch, yaw about the entity's
    // origin, then place it. (This used to compose as S * Ry * T, which orbited and scaled the
    // entity's world position about the world origin whenever rotation or scale was not 0 / 1.)
    return mat4::translate(world_pos_) *
           mat4::fromYawPitchRoll(rotation_ * DEG_TO_RAD, pitch_ * DEG_TO_RAD, roll_ * DEG_TO_RAD) *
           mat4::scale(scale_);
}

BoundingSphere Entity3D::worldBounds(const mat4& world) const
{
    if (model_) {
        // A posed skeleton may reach past the rest bounds (#791): the bounds samplePose() found
        if (model_->hasSkeleton() && !bone_matrices_.empty()) {
            return worldBoundingSphere(world, posed_min_, posed_max_);
        }
        auto b = model_->getBounds();
        return worldBoundingSphere(world, b.first, b.second);
    }
    // #655: no model draws nothing, so there is nothing to cull; a point at the origin.
    return {world.transformPoint(vec3(0.0f, 0.0f, 0.0f)), 0.0f};
}

void Entity3D::render(const mat4& world, const mat4& view, const mat4& proj, unsigned int shader)
{
    // Visibility (the entity's own and its ancestors') is the caller's: the entity pass
    // skips a hidden entity's whole subtree.
#ifdef MCRF_HAS_GL

    // `color` multiplies the model's vertex colours (#614), through
    // the same per-draw tint as add_mesh(color=) (#609); white leaves them unchanged.
    if (model_) {
        const mat4& model = world;
        const vec4 tint(color_.r / 255.0f, color_.g / 255.0f, color_.b / 255.0f, color_.a / 255.0f);

        // The pose of the current clip at the current anim_time, with the bone pose over it,
        // was sampled by the viewport before culling (#634: drawing samples the state, it
        // never advances it; #791). Use skinned rendering if there are bone matrices.
        // #737: a decal or other coplanar layer pulls its depth toward the camera (negative)
        // by a slope-scaled offset, enabled for this model only. Nothing between the enable
        // and the disable can leave early, so the state never outlives this entity.
        const bool biased = depth_bias_ != 0.0f;
        // #742, #811: sprite cells, per draw (a shared model is not touched): each textured
        // submesh shows its material's cell (set_material_cell) if the entity set one, else
        // the whole-model sprite_index cell, else its whole texture; Model3D counts a cell in
        // the texture that submesh draws. Assignment checked the cells, but a shared model's
        // texture may have changed since: a submesh whose cell no longer exists is reported
        // and skipped (SurfaceState). A model with no textured submesh left under a
        // sprite_index is reported here and not drawn (drawing it whole would hide that).
        DrawCells cells;
        cells.whole = sprite_index_;
        cells.by_material = &material_cells_resolved_;
        bool anyCell = sprite_index_ >= 0;
        for (int c : material_cells_resolved_) anyCell = anyCell || c >= 0;
        if (sprite_index_ >= 0 && wholeCellCount(*model_) == 0) {
            bool textured = false;
            for (const auto& [mi, uvs] : model_->surfaces())
                textured = textured || (uvs && model_->textureFor(mi));
            if (!textured) {
                char key[64], msg[320];
                std::snprintf(key, sizeof key, "Entity3D.sprite_index:%d/0", sprite_index_);
                std::snprintf(msg, sizeof msg,
                    "Entity3D sprite_index %d: its model has no texture any more (0 cells); "
                    "the entity's model is not drawn until sprite_index is None or the model "
                    "has a texture", sprite_index_);
                mcrf::warnOnceAbout(key, msg);
                return;
            }
        }
        const DrawCells* cellp = anyCell ? &cells : nullptr;
        if (biased) {
            glEnable(GL_POLYGON_OFFSET_FILL);
            glPolygonOffset(depth_bias_, depth_bias_);
        }
        if (model_->hasSkeleton() && !bone_matrices_.empty()) {
            model_->renderSkinned(shader, model, view, proj, bone_matrices_, &tint, unlit_, cellp);
        } else {
            model_->render(shader, model, view, proj, &tint, unlit_, cellp);
        }
        if (biased) {
            glPolygonOffset(0.0f, 0.0f);
            glDisable(GL_POLYGON_OFFSET_FILL);
        }
        return;
    }

    // #655: no model, nothing to draw (children are drawn by their own pass entries). A
    // cube is Model3D.cube().
#else
    (void)world; (void)view; (void)proj; (void)shader;
#endif // MCRF_HAS_GL
}

// =============================================================================
// Python API Implementation
// =============================================================================

namespace {
// #653: a child is placed relative to its parent and has no cell on the navigation grid.
bool refuseChild(PyEntity3DObject* self, const char* what)
{
    if (!self->data->isChild()) return false;
    PyErr_Format(PyExc_RuntimeError,
                 "%s: a child Entity3D has no place on the navigation grid (it is placed "
                 "relative to its parent; use to_world() for where it is)", what);
    return true;
}
} // namespace

int Entity3D::init(PyEntity3DObject* self, PyObject* args, PyObject* kwds)
{
    static const char* kwlist[] = {"pos", "viewport", "rotation", "scale", "visible", "color",
                                   "pitch", "roll", "unlit", "depth_bias", "model",
                                   "sprite_index", NULL};

    PyObject* pos_obj = nullptr;
    PyObject* viewport_obj = nullptr;
    float rotation = 0.0f;
    PyObject* scale_obj = nullptr;
    int visible = 1;
    PyObject* color_obj = nullptr;
    float pitch = 0.0f;
    float roll = 0.0f;
    int unlit = 0;
    PyObject* depth_bias_obj = nullptr;
    PyObject* model_obj = nullptr;
    PyObject* sprite_index_obj = nullptr;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|OOfOpOffpOOO", const_cast<char**>(kwlist),
            &pos_obj, &viewport_obj, &rotation, &scale_obj, &visible, &color_obj, &pitch, &roll,
            &unlit, &depth_bias_obj, &model_obj, &sprite_index_obj)) {
        return -1;
    }
    // #793: the model, checked as the setter checks it, before anything is changed.
    std::shared_ptr<Model3D> model;
    if (model_obj && model_obj != Py_None) {
        if (!PyObject_TypeCheck(model_obj, &mcrfpydef::PyModel3DType)) {
            PyErr_SetString(PyExc_TypeError, "model must be a Model3D or None");
            return -1;
        }
        model = ((PyModel3DObject*)model_obj)->data;
    }
    // #742: checked against the model's texture, before anything is changed.
    int sprite_index = -1;
    if (sprite_index_obj && !parseSpriteIndex(sprite_index_obj, model, sprite_index)) return -1;
    float depth_bias = 0.0f;
    if (depth_bias_obj && !mcrf::to_float(depth_bias_obj, depth_bias, "depth_bias")) return -1;
    if (!std::isfinite(rotation) || !std::isfinite(pitch) || !std::isfinite(roll)) {
        PyErr_SetString(PyExc_ValueError, "rotation, pitch and roll must be finite");
        return -1;
    }
    vec3 scale(1.0f, 1.0f, 1.0f);
    if (scale_obj && scale_obj != Py_None && !parseScale(scale_obj, scale)) return -1;

    // Parse position
    int grid_x = 0, grid_z = 0;
    if (pos_obj && pos_obj != Py_None) {
        if (PyTuple_Check(pos_obj) && PyTuple_Size(pos_obj) >= 2) {
            grid_x = PyLong_AsLong(PyTuple_GetItem(pos_obj, 0));
            grid_z = PyLong_AsLong(PyTuple_GetItem(pos_obj, 1));
            if (PyErr_Occurred()) return -1;
        } else {
            PyErr_SetString(PyExc_TypeError, "pos must be a tuple of (x, z)");
            return -1;
        }
    }

    // Initialize entity
    self->data->grid_x_ = grid_x;
    self->data->grid_z_ = grid_z;
    self->data->rotation_ = rotation;
    self->data->pitch_ = pitch;
    self->data->roll_ = roll;
    self->data->visible_ = visible != 0;
    self->data->unlit_ = unlit != 0;
    self->data->depth_bias_ = depth_bias;

    self->data->scale_ = scale;
    self->data->setModel(model);
    self->data->sprite_index_ = sprite_index;

    // Parse color
    if (color_obj && color_obj != Py_None) {
        if (!PyColor::to_color(color_obj, self->data->color_)) return -1;  // #450
    }

    // Checked before anything is attached; the attach itself is last (#647)
    std::shared_ptr<Viewport3D> attach_to;
    if (viewport_obj && viewport_obj != Py_None) {
        if (!PyObject_TypeCheck(viewport_obj, &mcrfpydef::PyViewport3DType)) {
            PyErr_SetString(PyExc_TypeError, "viewport must be a Viewport3D");
            return -1;
        }
        attach_to = ((PyViewport3DObject*)viewport_obj)->data;
    }

    if (register_wrapper(self->data->serial_number, (PyObject*)self) < 0) return -1;
    // #436: a subclass wrapper is pinned while a viewport owns the entity (setViewport()).
    self->data->is_python_subclass =
        (PyObject*)Py_TYPE(self) != (PyObject*)&mcrfpydef::PyEntity3DType;

    // #647: viewport= attaches, exactly as viewport.entities.append(self) would: after the
    // grid position is set (the world position is the cell's) and the wrapper registered
    // (so the viewport pins this very object, subclass included).
    if (attach_to) self->data->moveToViewport(attach_to);

    return 0;
}

PyObject* Entity3D::repr(PyEntity3DObject* self)
{
    if (!self->data) {
        return PyUnicode_FromString("<Entity3D (null)>");
    }

    char buffer[160];
    if (self->data->isChild()) {
        snprintf(buffer, sizeof(buffer),
            "<Entity3D child local=(%.1f, %.1f, %.1f) rot=%.1f pitch=%.1f roll=%.1f>",
            self->data->world_pos_.x, self->data->world_pos_.y, self->data->world_pos_.z,
            self->data->rotation_, self->data->pitch_, self->data->roll_);
        return PyUnicode_FromString(buffer);
    }
    snprintf(buffer, sizeof(buffer),
        "<Entity3D at (%d, %d) world=(%.1f, %.1f, %.1f) rot=%.1f pitch=%.1f roll=%.1f>",
        self->data->grid_x_, self->data->grid_z_,
        self->data->world_pos_.x, self->data->world_pos_.y, self->data->world_pos_.z,
        self->data->rotation_, self->data->pitch_, self->data->roll_);
    return PyUnicode_FromString(buffer);
}

// Property getters/setters

PyObject* Entity3D::get_name(PyEntity3DObject* self, void* closure)
{
    return PyUnicode_FromString(self->data->getName().c_str());
}

int Entity3D::set_name(PyEntity3DObject* self, PyObject* value, void* closure)
{
    if (!PyUnicode_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "name must be a string");
        return -1;
    }
    self->data->setName(PyUnicode_AsUTF8(value));
    return 0;
}

PyObject* Entity3D::get_pos(PyEntity3DObject* self, void* closure)
{
    if (refuseChild(self, "pos")) return NULL;
    return Py_BuildValue("(ii)", self->data->grid_x_, self->data->grid_z_);
}

int Entity3D::set_pos(PyEntity3DObject* self, PyObject* value, void* closure)
{
    if (refuseChild(self, "pos")) return -1;
    if (!PyTuple_Check(value) || PyTuple_Size(value) < 2) {
        PyErr_SetString(PyExc_TypeError, "pos must be a tuple of (x, z)");
        return -1;
    }

    int x = PyLong_AsLong(PyTuple_GetItem(value, 0));
    int z = PyLong_AsLong(PyTuple_GetItem(value, 1));
    if (PyErr_Occurred()) return -1;

    self->data->setGridPos(x, z, true);  // Animate by default
    return 0;
}

PyObject* Entity3D::get_world_pos(PyEntity3DObject* self, void* closure)
{
    vec3 wp = self->data->world_pos_;
    return Py_BuildValue("(fff)", wp.x, wp.y, wp.z);
}

PyObject* Entity3D::get_grid_pos(PyEntity3DObject* self, void* closure)
{
    if (refuseChild(self, "grid_pos")) return NULL;
    return Py_BuildValue("(ii)", self->data->grid_x_, self->data->grid_z_);
}

int Entity3D::set_grid_pos(PyEntity3DObject* self, PyObject* value, void* closure)
{
    if (refuseChild(self, "grid_pos")) return -1;
    return set_pos(self, value, closure);
}

PyObject* Entity3D::get_rotation(PyEntity3DObject* self, void* closure)
{
    return PyFloat_FromDouble(self->data->rotation_);
}

int Entity3D::set_rotation(PyEntity3DObject* self, PyObject* value, void* closure)
{
    float v;
    if (!mcrf::to_float(value, v, "rotation")) return -1;
    self->data->rotation_ = v;
    return 0;
}

PyObject* Entity3D::get_pitch(PyEntity3DObject* self, void* closure)
{
    return PyFloat_FromDouble(self->data->pitch_);
}

int Entity3D::set_pitch(PyEntity3DObject* self, PyObject* value, void* closure)
{
    float v;
    if (!mcrf::to_float(value, v, "pitch")) return -1;
    self->data->pitch_ = v;
    return 0;
}

PyObject* Entity3D::get_roll(PyEntity3DObject* self, void* closure)
{
    return PyFloat_FromDouble(self->data->roll_);
}

int Entity3D::set_roll(PyEntity3DObject* self, PyObject* value, void* closure)
{
    float v;
    if (!mcrf::to_float(value, v, "roll")) return -1;
    self->data->roll_ = v;
    return 0;
}

PyObject* Entity3D::get_scale(PyEntity3DObject* self, void* closure)
{
    return PyFloat_FromDouble(self->data->scale_.x);  // Return uniform scale
}

int Entity3D::set_scale(PyEntity3DObject* self, PyObject* value, void* closure)
{
    vec3 s;
    if (!parseScale(value, s)) return -1;
    self->data->scale_ = s;
    return 0;
}

PyObject* Entity3D::get_visible(PyEntity3DObject* self, void* closure)
{
    return PyBool_FromLong(self->data->visible_ ? 1 : 0);
}

int Entity3D::set_visible(PyEntity3DObject* self, PyObject* value, void* closure)
{
    const int truth_ = PyObject_IsTrue(value);
    if (truth_ < 0) return -1;
    self->data->visible_ = truth_ != 0;
    return 0;
}

// Finite (mcrf::to_float); a scale factor also > 0 (#609).
#define E3D_FLOAT_ACCESSOR(NAME, EXPR, POSITIVE) \
PyObject* Entity3D::get_##NAME(PyEntity3DObject* self, void*) \
{ return PyFloat_FromDouble(self->data->EXPR); } \
int Entity3D::set_##NAME(PyEntity3DObject* self, PyObject* value, void*) \
{ \
    float v; \
    if (!mcrf::to_float(value, v, #NAME)) return -1; \
    if (POSITIVE && !self->data->checkFloatTarget(#NAME, v)) return -1; \
    self->data->EXPR = v; \
    return 0; \
}
E3D_FLOAT_ACCESSOR(world_x, world_pos_.x, false)
E3D_FLOAT_ACCESSOR(world_y, world_pos_.y, false)
E3D_FLOAT_ACCESSOR(world_z, world_pos_.z, false)
E3D_FLOAT_ACCESSOR(scale_x, scale_.x, true)
E3D_FLOAT_ACCESSOR(scale_y, scale_.y, true)
E3D_FLOAT_ACCESSOR(scale_z, scale_.z, true)
#undef E3D_FLOAT_ACCESSOR

namespace {
// #811: a material argument, a name (str) or an index (int; an all-digit str is an index too).
bool parseMaterialKey(PyObject* obj, std::string& key)
{
    if (PyUnicode_Check(obj)) {
        const char* s = PyUnicode_AsUTF8(obj);
        if (!s) return false;
        key = s;
        return true;
    }
    if (PyLong_Check(obj) && !PyBool_Check(obj)) {
        int overflow = 0;
        const long v = PyLong_AsLongAndOverflow(obj, &overflow);
        if (v == -1 && PyErr_Occurred()) return false;
        if (overflow || v < 0 || v > 999999999) {
            PyErr_Format(PyExc_IndexError, "material index %R is out of range", obj);
            return false;
        }
        key = std::to_string(v);
        return true;
    }
    PyErr_Format(PyExc_TypeError, "material must be a name (str) or an index (int), not %.200s",
                 Py_TYPE(obj)->tp_name);
    return false;
}

// A material cell value: None (-1) or an int (range checked by the caller)
bool parseCellValue(PyObject* obj, long& out)
{
    if (obj == Py_None) { out = -1; return true; }
    if (!PyLong_Check(obj) || PyBool_Check(obj)) {
        PyErr_Format(PyExc_TypeError, "a cell must be an int or None, not %.200s",
                     Py_TYPE(obj)->tp_name);
        return false;
    }
    int overflow = 0;
    out = PyLong_AsLongAndOverflow(obj, &overflow);
    if (out == -1 && PyErr_Occurred()) return false;
    if (overflow || out > INT_MAX || out < 0) {
        PyErr_Format(PyExc_IndexError, "cell %R is out of range (cells are >= 0; None clears)", obj);
        return false;
    }
    return true;
}
}  // namespace

PyObject* Entity3D::py_set_material_cell(PyEntity3DObject* self, PyObject* args, PyObject* kwds)
{
    static const char* kwlist[] = {"material", "cell", NULL};
    PyObject* material_obj;
    PyObject* cell_obj;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "OO", const_cast<char**>(kwlist), &material_obj,
                                     &cell_obj)) return NULL;
    std::string key;
    long cell;
    if (!parseMaterialKey(material_obj, key) || !parseCellValue(cell_obj, cell)) return NULL;
    Entity3D& e = *self->data;
    if (e.model_) {
        int index;
        if (!resolveMaterialKey(*e.model_, key, index)) return NULL;
        if (cell >= 0 && !checkMaterialCell(cell, *e.model_, index)) return NULL;
        e.setResolvedMaterialCell(index, static_cast<int>(cell));
    } else {
        // No model: stored as given, checked when a model is assigned.
        for (auto it = e.material_cells_.begin(); it != e.material_cells_.end();) {
            it = it->key == key ? e.material_cells_.erase(it) : it + 1;
        }
        if (cell >= 0) e.material_cells_.push_back({key, static_cast<int>(cell), -1});
    }
    Py_RETURN_NONE;
}

PyObject* Entity3D::py_material_cell(PyEntity3DObject* self, PyObject* args, PyObject* kwds)
{
    static const char* kwlist[] = {"material", NULL};
    PyObject* material_obj;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "O", const_cast<char**>(kwlist), &material_obj))
        return NULL;
    std::string key;
    if (!parseMaterialKey(material_obj, key)) return NULL;
    const Entity3D& e = *self->data;
    int cell = -1;
    if (e.model_) {
        int index;
        if (!resolveMaterialKey(*e.model_, key, index)) return NULL;
        cell = e.material_cells_resolved_[index];
    } else {
        for (const auto& en : e.material_cells_) if (en.key == key) cell = en.cell;
    }
    if (cell < 0) Py_RETURN_NONE;
    return PyLong_FromLong(cell);
}

PyObject* Entity3D::get_material_cells(PyEntity3DObject* self, void*)
{
    mcrf::PyRef d(PyDict_New());
    if (!d) return NULL;
    for (const auto& en : self->data->material_cells_) {
        mcrf::PyRef k(allDigitsKey(en.key) ? PyLong_FromString(en.key.c_str(), nullptr, 10)
                                           : PyUnicode_FromString(en.key.c_str()));
        if (!k) return NULL;
        mcrf::PyRef v(PyLong_FromLong(en.cell));
        if (!v || PyDict_SetItem(d.get(), k.get(), v.get()) < 0) return NULL;
    }
    return d.release();
}

PyObject* Entity3D::get_sprite_index(PyEntity3DObject* self, void*)
{
    if (self->data->sprite_index_ < 0) Py_RETURN_NONE;
    return PyLong_FromLong(self->data->sprite_index_);
}


int Entity3D::set_sprite_index(PyEntity3DObject* self, PyObject* value, void*)
{
    int idx;
    if (!parseSpriteIndex(value, self->data->model_, idx)) return -1;
    self->data->sprite_index_ = idx;
    return 0;
}

PyObject* Entity3D::get_unlit(PyEntity3DObject* self, void* closure)
{
    return PyBool_FromLong(self->data->unlit_ ? 1 : 0);
}

int Entity3D::set_unlit(PyEntity3DObject* self, PyObject* value, void* closure)
{
    if (!value) {
        PyErr_SetString(PyExc_TypeError, "cannot delete unlit");
        return -1;
    }
    const int truth_ = PyObject_IsTrue(value);
    if (truth_ < 0) return -1;
    self->data->unlit_ = truth_ != 0;
    return 0;
}

PyObject* Entity3D::get_depth_bias(PyEntity3DObject* self, void* closure)
{
    return PyFloat_FromDouble(self->data->depth_bias_);
}

int Entity3D::set_depth_bias(PyEntity3DObject* self, PyObject* value, void* closure)
{
    if (!value) {
        PyErr_SetString(PyExc_TypeError, "cannot delete depth_bias");
        return -1;
    }
    float v;
    if (!mcrf::to_float(value, v, "depth_bias")) return -1;  // nan/inf: ValueError
    self->data->depth_bias_ = v;
    return 0;
}

PyObject* Entity3D::get_color(PyEntity3DObject* self, void* closure)
{
    return PyColor(self->data->color_).pyObject();
}

int Entity3D::set_color(PyEntity3DObject* self, PyObject* value, void* closure)
{
    mcrf::Color color;
    if (!PyColor::to_color(value, color)) return -1;  // #450
    self->data->color_ = color;
    return 0;
}

PyObject* Entity3D::get_viewport(PyEntity3DObject* self, void* closure)
{
    // #653: a child draws in its root ancestor's viewport
    auto vp = self->data->getRootViewport();
    if (!vp) {
        Py_RETURN_NONE;
    }

    return UIDrawable::pyobject_for(vp);
}

PyObject* Entity3D::get_children(PyEntity3DObject* self, void* closure)
{
    return EntityCollection3D::pyobject_for_children(self->data);
}

PyObject* Entity3D::get_parent(PyEntity3DObject* self, void* closure)
{
    return pyobject_for(self->data->getParent());
}

PyObject* Entity3D::py_to_world(PyEntity3DObject* self, PyObject* args, PyObject* kwds)
{
    static const char* kwlist[] = {"point", NULL};
    PyObject* point_obj = nullptr;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|O", const_cast<char**>(kwlist), &point_obj)) {
        return NULL;
    }
    float c[3] = {0.0f, 0.0f, 0.0f};
    if (point_obj && point_obj != Py_None) {
        if (!PySequence_Check(point_obj) || PySequence_Size(point_obj) != 3) {
            if (!PyErr_Occurred() || PyErr_ExceptionMatches(PyExc_TypeError)) {
                PyErr_Clear();
                PyErr_SetString(PyExc_TypeError, "to_world(): point must be an (x, y, z) sequence of numbers");
            }
            return NULL;
        }
        for (int i = 0; i < 3; i++) {
            mcrf::PyRef item(PySequence_GetItem(point_obj, i));
            if (!item) return NULL;
            if (!mcrf::to_float(item.get(), c[i], "to_world() point")) return NULL;
        }
    }
    const vec3 w = self->data->getWorldMatrix().transformPoint(vec3(c[0], c[1], c[2]));
    return Py_BuildValue("(fff)", w.x, w.y, w.z);
}

PyObject* Entity3D::get_model(PyEntity3DObject* self, void* closure)
{
    auto model = self->data->getModel();
    if (!model) {
        Py_RETURN_NONE;
    }

    return Model3D::pyobject_for(model);
}

int Entity3D::set_model(PyEntity3DObject* self, PyObject* value, void* closure)
{
    if (value == Py_None) {
        self->data->setModel(nullptr);
        return 0;
    }

    if (!PyObject_TypeCheck(value, &mcrfpydef::PyModel3DType)) {
        PyErr_SetString(PyExc_TypeError, "model must be a Model3D or None");
        return -1;
    }

    PyModel3DObject* model_obj = (PyModel3DObject*)value;
    // #742, #811: the new model must hold the entity's cells (as Billboard.texture does).
    if (!self->data->checkCellsFor(model_obj->data)) return -1;
    self->data->setModel(model_obj->data);
    return 0;
}

// Animation property getters/setters

PyObject* Entity3D::get_anim_clip(PyEntity3DObject* self, void* closure)
{
    return PyUnicode_FromString(self->data->getAnimClip().c_str());
}

int Entity3D::set_anim_clip(PyEntity3DObject* self, PyObject* value, void* closure)
{
    if (!PyUnicode_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "anim_clip must be a string");
        return -1;
    }
    self->data->setAnimClip(PyUnicode_AsUTF8(value));
    return 0;
}

PyObject* Entity3D::get_anim_time(PyEntity3DObject* self, void* closure)
{
    return PyFloat_FromDouble(self->data->getAnimTime());
}

int Entity3D::set_anim_time(PyEntity3DObject* self, PyObject* value, void* closure)
{
    if (!PyNumber_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "anim_time must be a number");
        return -1;
    }
    self->data->setAnimTime((float)PyFloat_AsDouble(value));
    return 0;
}

PyObject* Entity3D::get_anim_speed(PyEntity3DObject* self, void* closure)
{
    return PyFloat_FromDouble(self->data->getAnimSpeed());
}

int Entity3D::set_anim_speed(PyEntity3DObject* self, PyObject* value, void* closure)
{
    if (!PyNumber_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "anim_speed must be a number");
        return -1;
    }
    self->data->setAnimSpeed((float)PyFloat_AsDouble(value));
    return 0;
}

PyObject* Entity3D::get_anim_loop(PyEntity3DObject* self, void* closure)
{
    return PyBool_FromLong(self->data->getAnimLoop() ? 1 : 0);
}

int Entity3D::set_anim_loop(PyEntity3DObject* self, PyObject* value, void* closure)
{
    const int truth_ = PyObject_IsTrue(value);
    if (truth_ < 0) return -1;
    self->data->setAnimLoop(truth_ != 0);
    return 0;
}

PyObject* Entity3D::get_anim_paused(PyEntity3DObject* self, void* closure)
{
    return PyBool_FromLong(self->data->getAnimPaused() ? 1 : 0);
}

int Entity3D::set_anim_paused(PyEntity3DObject* self, PyObject* value, void* closure)
{
    const int truth_ = PyObject_IsTrue(value);
    if (truth_ < 0) return -1;
    self->data->setAnimPaused(truth_ != 0);
    return 0;
}

PyObject* Entity3D::get_anim_frame(PyEntity3DObject* self, void* closure)
{
    return PyLong_FromLong(self->data->getAnimFrame());
}

PyObject* Entity3D::get_on_anim_complete(PyEntity3DObject* self, void* closure)
{
    if (self->data->py_anim_callback_) {
        Py_INCREF(self->data->py_anim_callback_);
        return self->data->py_anim_callback_;
    }
    Py_RETURN_NONE;
}

int Entity3D::set_on_anim_complete(PyEntity3DObject* self, PyObject* value, void* closure)
{
    // Clear existing callback
    Py_XDECREF(self->data->py_anim_callback_);

    if (value == Py_None) {
        self->data->py_anim_callback_ = nullptr;
    } else if (PyCallable_Check(value)) {
        Py_INCREF(value);
        self->data->py_anim_callback_ = value;
    } else {
        PyErr_SetString(PyExc_TypeError, "on_anim_complete must be callable or None");
        return -1;
    }
    return 0;
}

PyObject* Entity3D::get_auto_animate(PyEntity3DObject* self, void* closure)
{
    return PyBool_FromLong(self->data->getAutoAnimate() ? 1 : 0);
}

int Entity3D::set_auto_animate(PyEntity3DObject* self, PyObject* value, void* closure)
{
    const int truth_ = PyObject_IsTrue(value);
    if (truth_ < 0) return -1;
    self->data->setAutoAnimate(truth_ != 0);
    return 0;
}

PyObject* Entity3D::get_walk_clip(PyEntity3DObject* self, void* closure)
{
    return PyUnicode_FromString(self->data->getWalkClip().c_str());
}

int Entity3D::set_walk_clip(PyEntity3DObject* self, PyObject* value, void* closure)
{
    if (!PyUnicode_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "walk_clip must be a string");
        return -1;
    }
    self->data->setWalkClip(PyUnicode_AsUTF8(value));
    return 0;
}

PyObject* Entity3D::get_idle_clip(PyEntity3DObject* self, void* closure)
{
    return PyUnicode_FromString(self->data->getIdleClip().c_str());
}

int Entity3D::set_idle_clip(PyEntity3DObject* self, PyObject* value, void* closure)
{
    if (!PyUnicode_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "idle_clip must be a string");
        return -1;
    }
    self->data->setIdleClip(PyUnicode_AsUTF8(value));
    return 0;
}

// Methods

PyObject* Entity3D::py_path_to(PyEntity3DObject* self, PyObject* args, PyObject* kwds)
{
    if (refuseChild(self, "path_to()")) return NULL;

    // #659: parsed and checked as Entity.path_to: path_to(x, z), path_to((x, z)),
    // path_to(pos=(x, z)), path_to(Vector(x, z)).
    int x, z;
    if (!PyPosition_ParseInt(args, kwds, &x, &z, "z")) {
        return NULL;
    }

    auto vp = self->data->getViewport();
    if (!vp) {
        PyErr_SetString(PyExc_ValueError, "Entity must be associated with a grid to compute paths");
        return NULL;
    }
    if (!vp->isValidCell(x, z)) {
        PyErr_Format(PyExc_ValueError, "Target position (%d, %d) is out of grid bounds (0-%d, 0-%d)",
                     x, z, vp->getGridWidth() - 1, vp->getGridDepth() - 1);
        return NULL;
    }

    auto path = self->data->pathTo(x, z);

    PyObject* path_list = PyList_New(path.size());
    if (!path_list) return NULL;
    for (size_t i = 0; i < path.size(); ++i) {
        PyObject* tuple = Py_BuildValue("(ii)", path[i].first, path[i].second);
        if (!tuple) { Py_DECREF(path_list); return NULL; }
        PyList_SET_ITEM(path_list, i, tuple);
    }
    return path_list;
}

// #659: Entity.find_path, from this entity's cell, on the nav grid's step costs (#636).
// No collide=: Entity3D has no labels.
PyObject* Entity3D::py_find_path(PyEntity3DObject* self, PyObject* args, PyObject* kwds)
{
    if (refuseChild(self, "find_path()")) return NULL;
    static const char* kwlist[] = {"target", "diagonal_cost", NULL};
    PyObject* target_obj = NULL;
    float diagonal_cost = 1.41f;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "O|f", const_cast<char**>(kwlist),
                                     &target_obj, &diagonal_cost)) {
        return NULL;
    }

    auto vp = self->data->getViewport();
    if (!vp) {
        PyErr_SetString(PyExc_ValueError,
            "Entity must be associated with a grid to compute paths");
        return NULL;
    }

    int target_x, target_z;
    if (!extractNavCell(vp.get(), target_obj, &target_x, &target_z, "target")) {
        return NULL;
    }

    const int start_x = self->data->grid_x_;
    const int start_z = self->data->grid_z_;
    if (!vp->isValidCell(start_x, start_z) || !vp->isValidCell(target_x, target_z)) {
        PyErr_SetString(PyExc_ValueError, "Position out of grid bounds");
        return NULL;
    }

    TCOD_heuristic_func_t heuristic_func = nullptr;
    if (!UIGridPathfinding::ParsePathOptions(diagonal_cost, nullptr, 1.0f, &heuristic_func)) {
        return NULL;
    }
    return UIGridPathfinding::ComputeAStarPath(vp->newCostPath(diagonal_cost),
                                               start_x, start_z, target_x, target_z,
                                               heuristic_func, 1.0f, vp->navHeuristicScale());
}

PyObject* Entity3D::py_teleport(PyEntity3DObject* self, PyObject* args, PyObject* kwds)
{
    if (refuseChild(self, "teleport()")) return NULL;
    static const char* kwlist[] = {"x", "z", "pos", NULL};

    int x = -1, z = -1;
    PyObject* pos_obj = nullptr;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|iiO", const_cast<char**>(kwlist),
            &x, &z, &pos_obj)) {
        return NULL;
    }

    // Parse position from tuple if provided
    if (pos_obj && pos_obj != Py_None) {
        if (PyTuple_Check(pos_obj) && PyTuple_Size(pos_obj) >= 2) {
            x = PyLong_AsLong(PyTuple_GetItem(pos_obj, 0));
            z = PyLong_AsLong(PyTuple_GetItem(pos_obj, 1));
            if (PyErr_Occurred()) return NULL;
        }
    }

    if (x < 0 || z < 0) {
        PyErr_SetString(PyExc_ValueError, "Target position required");
        return NULL;
    }

    self->data->teleportTo(x, z);
    Py_RETURN_NONE;
}

PyObject* Entity3D::py_at(PyEntity3DObject* self, PyObject* args, PyObject* kwds)
{
    if (refuseChild(self, "at()")) return NULL;
    static const char* kwlist[] = {"x", "z", NULL};

    int x, z;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "ii", const_cast<char**>(kwlist), &x, &z)) {
        return NULL;
    }

    const auto& state = self->data->getVoxelState(x, z);
    return Py_BuildValue("{s:O,s:O}",
        "visible", state.visible ? Py_True : Py_False,
        "discovered", state.discovered ? Py_True : Py_False);
}

PyObject* Entity3D::py_update_visibility(PyEntity3DObject* self, PyObject* args)
{
    if (refuseChild(self, "update_visibility()")) return NULL;
    self->data->updateVisibility();
    Py_RETURN_NONE;
}

PyObject* Entity3D::py_animate(PyEntity3DObject* self, PyObject* args, PyObject* kwds)
{
    return mcrf::animate(self->data, "Entity3D", args, kwds,
        [](Animation& a, const std::shared_ptr<Entity3D>& t) { a.startEntity3D(t); });
}

PyObject* Entity3D::py_follow_path(PyEntity3DObject* self, PyObject* args, PyObject* kwds)
{
    if (refuseChild(self, "follow_path()")) return NULL;
    static const char* kwlist[] = {"", "append", NULL};
    PyObject* path_list;
    int append = 0;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "O|$p", const_cast<char**>(kwlist),
                                     &path_list, &append)) {
        return NULL;
    }

    // Every step must be a cell of the entity's viewport grid, checked before anything is
    // queued. An entity in no viewport has no grid to check against: its steps are queued
    // unchecked and walk once it is in one.
    auto in_bounds = [&](long long x, long long z) -> bool {
        auto vp = self->data->getViewport();
        if (!vp) return true;
        if (x >= 0 && z >= 0 && x < vp->getGridWidth() && z < vp->getGridDepth()) return true;
        PyErr_Format(PyExc_ValueError,
            "follow_path: step (%lld, %lld) is out of grid bounds (0-%d, 0-%d)",
            x, z, vp->getGridWidth() - 1, vp->getGridDepth() - 1);
        return false;
    };

    // #659: an AStarPath (find_path) is followed from its next step, as 2D's
    // set_behavior(pathfinder=) takes one; the AStarPath itself is not consumed.
    if (PyObject_TypeCheck(path_list, &mcrfpydef::PyAStarPathType)) {
        auto* apath = (PyAStarPathObject*)path_list;
        std::vector<std::pair<int, int>> steps;
        for (size_t i = apath->current_index; i < apath->path.size(); ++i) {
            if (!in_bounds(apath->path[i].x, apath->path[i].y)) return NULL;
            steps.emplace_back(apath->path[i].x, apath->path[i].y);
        }
        self->data->followPath(steps, append != 0);
        Py_RETURN_NONE;
    }

    if (!PyList_Check(path_list)) {
        PyErr_SetString(PyExc_TypeError, "follow_path() requires a list of (x, z) tuples or an AStarPath");
        return NULL;
    }

    std::vector<std::pair<int, int>> path;
    std::vector<std::pair<long long, long long>> wide;
    // The list can shrink while an element's __index__ runs (user code), and an element dropped by
    // it would be freed under a borrowed reference: re-read with a bounds check and hold each (#560).
    for (Py_ssize_t i = 0; i < PyList_Size(path_list); ++i) {
        PyObject* item = PyList_GetItem(path_list, i);
        if (!item) return NULL;
        Py_INCREF(item);
        mcrf::PyRef item_hold(item);
        if (!PyTuple_Check(item) || PyTuple_Size(item) != 2) {
            PyErr_SetString(PyExc_TypeError, "Each path element must be (x, z) tuple");
            return NULL;
        }
        const long long x = PyLong_AsLongLong(PyTuple_GetItem(item, 0));
        if (x == -1 && PyErr_Occurred()) return NULL;
        const long long z = PyLong_AsLongLong(PyTuple_GetItem(item, 1));
        if (z == -1 && PyErr_Occurred()) return NULL;
        wide.emplace_back(x, z);
    }
    // After every conversion (they can run user code that resizes the grid, #558)
    for (const auto& c : wide) {
        if (!in_bounds(c.first, c.second)) return NULL;
        path.emplace_back(static_cast<int>(c.first), static_cast<int>(c.second));
    }

    self->data->followPath(path, append != 0);
    Py_RETURN_NONE;
}

PyObject* Entity3D::py_clear_path(PyEntity3DObject* self, PyObject* args)
{
    self->data->clearPath();
    Py_RETURN_NONE;
}

PyObject* Entity3D::get_move_speed(PyEntity3DObject* self, void* closure)
{
    return PyFloat_FromDouble(self->data->getMoveSpeed());
}

int Entity3D::set_move_speed(PyEntity3DObject* self, PyObject* value, void* closure)
{
    float val;
    if (!mcrf::to_float(value, val, "move_speed")) return -1;
    // #669: the 2D rule: 0 is instant (the walk finishes on the next update), negative is an error.
    if (val < 0.0f) {
        PyErr_Format(PyExc_ValueError, "move_speed must be >= 0, got %R", value);
        return -1;
    }
    self->data->setMoveSpeed(val);
    return 0;
}

PyObject* Entity3D::get_is_moving(PyEntity3DObject* self, void* closure)
{
    return PyBool_FromLong(self->data->isMoving() ? 1 : 0);
}

// =============================================================================
// Bone poses from Python (#791)
// =============================================================================

namespace {
// The entity's model, if it has a skeleton; else ValueError naming `what`.
Model3D* skinnedModel(PyEntity3DObject* self, const char* what)
{
    auto m = self->data->getModel();
    if (!m || !m->hasSkeleton() || m->getBoneCount() == 0) {
        PyErr_Format(PyExc_ValueError, "%s: this Entity3D's model has no skeleton", what);
        return nullptr;
    }
    return m.get();
}

// n finite numbers from a tuple or list
bool parseNumbers(PyObject* obj, int n, float* out, const char* what)
{
    if (!PyTuple_Check(obj) && !PyList_Check(obj)) {
        PyErr_Format(PyExc_TypeError, "%s must be a tuple of %d numbers, not %s", what, n,
                     Py_TYPE(obj)->tp_name);
        return false;
    }
    if (PySequence_Size(obj) != n) {
        PyErr_Format(PyExc_ValueError, "%s must have %d numbers, got %zd", what, n, PySequence_Size(obj));
        return false;
    }
    for (int i = 0; i < n; i++) {
        mcrf::PyRef item(PySequence_GetItem(obj, i));
        if (!item) return false;
        if (!PyFloat_Check(item.get()) && !PyLong_Check(item.get()) && !PyIndex_Check(item.get())
            && !PyNumber_Check(item.get())) {
            PyErr_Format(PyExc_TypeError, "%s must hold numbers, not %s", what, Py_TYPE(item.get())->tp_name);
            return false;
        }
        if (!mcrf::to_float(item.get(), out[i], what)) return false;
    }
    return true;
}

// A rotation (x, y, z, w) made unit length; a zero one has no direction.
bool unitQuat(const float* c, quat& out, const std::string& what)
{
    const float len = std::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2] + c[3] * c[3]);
    if (!(len > 1e-6f)) {
        PyErr_Format(PyExc_ValueError, "%s is a zero quaternion (a rotation is (x, y, z, w), w last)",
                     what.c_str());
        return false;
    }
    out = quat(c[0] / len, c[1] / len, c[2] / len, c[3] / len);
    return true;
}

// A bone scale: every factor finite and non-zero (negative is a mirror, as glTF allows).
bool scaleFactors(const float* c, const std::string& what)
{
    for (int i = 0; i < 3; i++) {
        if (c[i] == 0.0f || !std::isfinite(c[i])) {
            PyErr_Format(PyExc_ValueError, "%s: every scale factor must be finite and non-zero, got %R",
                         what.c_str(), mcrf::PyRef(PyFloat_FromDouble(c[i])).get());
            return false;
        }
    }
    return true;
}

// Every value of a buffer row finite (a float32 buffer is read verbatim, NaN and inf too).
bool finiteRow(const float* c, int n, const char* what, size_t i, uint32_t bone, const Model3D* model)
{
    for (int k = 0; k < n; k++) {
        if (!std::isfinite(c[k])) {
            PyErr_Format(PyExc_ValueError, "%s[%zu] (bone %u '%s') must be finite, got %R", what, i, bone,
                         model->getSkeleton().bones[bone].name.c_str(),
                         mcrf::PyRef(PyFloat_FromDouble(c[k])).get());
            return false;
        }
    }
    return true;
}
}  // namespace

PyObject* Entity3D::py_set_bone_pose(PyEntity3DObject* self, PyObject* args, PyObject* kwds)
{
    static const char* kwlist[] = {"bone", "rotation", "translation", "scale", NULL};
    PyObject* bone_obj;
    PyObject* rot_obj = Py_None;
    PyObject* trans_obj = Py_None;
    PyObject* scale_obj = Py_None;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "O|OOO", const_cast<char**>(kwlist),
                                     &bone_obj, &rot_obj, &trans_obj, &scale_obj)) {
        return NULL;
    }
    Model3D* model = skinnedModel(self, "set_bone_pose()");
    if (!model) return NULL;
    const int bone = model->resolveBone(bone_obj);
    if (bone < 0) return NULL;
    if (rot_obj == Py_None && trans_obj == Py_None && scale_obj == Py_None) {
        PyErr_SetString(PyExc_ValueError, "set_bone_pose() needs rotation, translation or scale");
        return NULL;
    }
    quat r; vec3 t, s;
    float c[4];
    if (rot_obj != Py_None) {
        if (!parseNumbers(rot_obj, 4, c, "rotation") || !unitQuat(c, r, "rotation")) return NULL;
    }
    if (trans_obj != Py_None) {
        if (!parseNumbers(trans_obj, 3, c, "translation")) return NULL;
        t = vec3(c[0], c[1], c[2]);
    }
    if (scale_obj != Py_None) {
        if (!parseNumbers(scale_obj, 3, c, "scale") || !scaleFactors(c, "scale")) return NULL;
        s = vec3(c[0], c[1], c[2]);
    }
    const unsigned char claim = (rot_obj != Py_None ? BONE_R : 0) |
                                (trans_obj != Py_None ? BONE_T : 0) |
                                (scale_obj != Py_None ? BONE_S : 0);
    self->data->stopBoneAnimations({{bone, claim}});
    self->data->setBonePose(bone, trans_obj != Py_None ? &t : nullptr,
                            rot_obj != Py_None ? &r : nullptr,
                            scale_obj != Py_None ? &s : nullptr);
    Py_RETURN_NONE;
}

PyObject* Entity3D::py_set_bone_poses(PyEntity3DObject* self, PyObject* args, PyObject* kwds)
{
    static const char* kwlist[] = {"indices", "rotations", "translations", "scales", NULL};
    PyObject* idx_obj;
    PyObject* rot_obj = Py_None;
    PyObject* trans_obj = Py_None;
    PyObject* scale_obj = Py_None;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "O|OOO", const_cast<char**>(kwlist),
                                     &idx_obj, &rot_obj, &trans_obj, &scale_obj)) {
        return NULL;
    }
    Model3D* model = skinnedModel(self, "set_bone_poses()");
    if (!model) return NULL;
    if (rot_obj == Py_None && trans_obj == Py_None && scale_obj == Py_None) {
        PyErr_SetString(PyExc_ValueError, "set_bone_poses() needs rotations, translations or scales");
        return NULL;
    }
    // Everything is read and checked before the pose changes: an error sets nothing.
    std::vector<uint32_t> idx;
    if (!read_index_values(idx_obj, "indices", idx)) return NULL;
    const size_t n = idx.size();
    const size_t bones = model->getBoneCount();
    for (size_t i = 0; i < n; i++) {
        if (idx[i] >= bones) {
            PyErr_Format(PyExc_ValueError, "indices[%zu] = %u is not a bone: model '%s' has %zu bones",
                         i, idx[i], model->getName().c_str(), bones);
            return NULL;
        }
    }
    std::vector<float> rot, trans, scl;
    auto read = [&](PyObject* obj, const char* what, int cols, std::vector<float>& out) -> bool {
        if (obj == Py_None) return true;
        if (!read_float_groups(obj, what, cols, out)) return false;
        if (out.size() != n * cols) {
            PyErr_Format(PyExc_ValueError, "%s has %zu values for %zu indices; expected %zu (%d per bone)",
                         what, out.size(), n, n * cols, cols);
            return false;
        }
        return true;
    };
    if (!read(rot_obj, "rotations", 4, rot) || !read(trans_obj, "translations", 3, trans) ||
        !read(scale_obj, "scales", 3, scl)) {
        return NULL;
    }
    for (size_t i = 0; i < n; i++) {
        if ((!rot.empty() && !finiteRow(&rot[i * 4], 4, "rotations", i, idx[i], model)) ||
            (!trans.empty() && !finiteRow(&trans[i * 3], 3, "translations", i, idx[i], model)) ||
            (!scl.empty() && !finiteRow(&scl[i * 3], 3, "scales", i, idx[i], model))) {
            return NULL;
        }
    }
    std::vector<quat> quats(rot.empty() ? 0 : n);
    for (size_t i = 0; i < quats.size(); i++) {
        if (!unitQuat(&rot[i * 4], quats[i], "rotations[" + std::to_string(i) + "]")) return NULL;
    }
    for (size_t i = 0; i < scl.size() / 3; i++) {
        if (!scaleFactors(&scl[i * 3], "scales[" + std::to_string(i) + "]")) return NULL;
    }
    const unsigned char claim = (!rot.empty() ? BONE_R : 0) | (!trans.empty() ? BONE_T : 0) |
                                (!scl.empty() ? BONE_S : 0);
    std::vector<std::pair<int, unsigned char>> claims(n);
    for (size_t i = 0; i < n; i++) claims[i] = {static_cast<int>(idx[i]), claim};
    self->data->stopBoneAnimations(claims);
    for (size_t i = 0; i < n; i++) {
        const vec3 t = trans.empty() ? vec3() : vec3(trans[i * 3], trans[i * 3 + 1], trans[i * 3 + 2]);
        const vec3 s = scl.empty() ? vec3() : vec3(scl[i * 3], scl[i * 3 + 1], scl[i * 3 + 2]);
        self->data->setBonePose(static_cast<int>(idx[i]), trans.empty() ? nullptr : &t,
                                quats.empty() ? nullptr : &quats[i], scl.empty() ? nullptr : &s);
    }
    Py_RETURN_NONE;
}

PyObject* Entity3D::py_clear_bone_pose(PyEntity3DObject* self, PyObject* args, PyObject* kwds)
{
    static const char* kwlist[] = {"bone", NULL};
    PyObject* bone_obj = Py_None;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|O", const_cast<char**>(kwlist), &bone_obj)) {
        return NULL;
    }
    const unsigned char all = BONE_T | BONE_R | BONE_S;
    if (bone_obj == Py_None) {
        auto m = self->data->getModel();
        std::vector<std::pair<int, unsigned char>> claims;
        if (m) for (size_t i = 0; i < m->getBoneCount(); i++) claims.push_back({static_cast<int>(i), all});
        self->data->stopBoneAnimations(claims);
        self->data->clearBonePose(-1);
        Py_RETURN_NONE;
    }
    Model3D* model = skinnedModel(self, "clear_bone_pose()");
    if (!model) return NULL;
    const int bone = model->resolveBone(bone_obj);
    if (bone < 0) return NULL;
    self->data->stopBoneAnimations({{bone, all}});
    self->data->clearBonePose(bone);
    Py_RETURN_NONE;
}

PyObject* Entity3D::py_get_bone_pose(PyEntity3DObject* self, PyObject* args, PyObject* kwds)
{
    static const char* kwlist[] = {"bone", NULL};
    PyObject* bone_obj;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "O", const_cast<char**>(kwlist), &bone_obj)) {
        return NULL;
    }
    Model3D* model = skinnedModel(self, "get_bone_pose()");
    if (!model) return NULL;
    const int bone = model->resolveBone(bone_obj);
    if (bone < 0) return NULL;
    vec3 t, s; quat r;
    const unsigned char mask = self->data->getBonePose(bone, t, r, s);
    mcrf::PyRef rot(mask & BONE_R ? Py_BuildValue("(ffff)", r.x, r.y, r.z, r.w) : Py_NewRef(Py_None));
    mcrf::PyRef tr(mask & BONE_T ? Py_BuildValue("(fff)", t.x, t.y, t.z) : Py_NewRef(Py_None));
    mcrf::PyRef sc(mask & BONE_S ? Py_BuildValue("(fff)", s.x, s.y, s.z) : Py_NewRef(Py_None));
    if (!rot || !tr || !sc) return NULL;
    return PyTuple_Pack(3, rot.get(), tr.get(), sc.get());
}

// Method and GetSet tables

PyMethodDef Entity3D::methods[] = {
    {"set_material_cell", (PyCFunction)Entity3D::py_set_material_cell, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Entity3D, set_material_cell,
         MCRF_SIG("(material: str | int, cell: int | None)", "None"),
         MCRF_DESC("Draw one sprite cell of the texture of one material of this entity's model (a face, "
                   "a screen), leaving the other materials alone. Per entity: entities sharing a model "
                   "each hold their own cells. It wins over sprite_index for that material; None goes "
                   "back to sprite_index's cell, or the whole texture. Animatable as "
                   "'material[NAME].sprite_index'.")
         MCRF_ARGS_START
         MCRF_ARG("material", "a name from Model3D.material_names, or an index; an all-digit str is an index")
         MCRF_ARG("cell", "a cell of the texture that material draws (Model3D.texture if set, else the "
                          "material's), row-major at its sprite size; None clears")
         MCRF_RAISES("KeyError", "no material has that name; IndexError: a material index or cell out of "
                     "range; ValueError: the material has no texture or no faces with UVs, or the name is "
                     "ambiguous; TypeError: wrong types")
         MCRF_NOTE("With no model the cell is stored and checked when a model is assigned (an assignment "
                   "it does not fit raises).")
         MCRF_LINK("docs/3D_SYSTEM_GUIDE.md", "Flipbook cells")
     )},
    {"material_cell", (PyCFunction)Entity3D::py_material_cell, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Entity3D, material_cell,
         MCRF_SIG("(material: str | int)", "int | None"),
         MCRF_DESC("The cell set_material_cell() gave this material, or None.")
         MCRF_ARGS_START
         MCRF_ARG("material", "a name or an index, as set_material_cell() takes")
         MCRF_RETURNS("the cell, or None if the entity set none for it")
         MCRF_RAISES("KeyError", "no material has that name (with a model); IndexError: index out of range")
     )},
    {"set_bone_pose", (PyCFunction)Entity3D::py_set_bone_pose, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Entity3D, set_bone_pose,
         MCRF_SIG("(bone: str | int, rotation: tuple[float, float, float, float] | None = None, "
                  "translation: tuple[float, float, float] | None = None, "
                  "scale: tuple[float, float, float] | None = None)", "None"),
         MCRF_DESC("Pose one bone of this entity's skinned model, relative to its parent bone. Each "
                   "component given replaces that component of the playing clip (or of the rest pose "
                   "with no clip); the others fall through. Held until clear_bone_pose() or until entity.model is "
                   "assigned (which drops every pose); changing anim_clip keeps it. Entities sharing a "
                   "model each hold their own pose.")
         MCRF_ARGS_START
         MCRF_ARG("bone", "A bone name or index (Model3D.bone_names)")
         MCRF_ARG("rotation", "A quaternion (x, y, z, w), w last as in glTF; made unit length")
         MCRF_ARG("translation", "(x, y, z) in the parent bone's space")
         MCRF_ARG("scale", "(sx, sy, sz), every factor finite and non-zero (negative mirrors)")
         MCRF_RAISES("ValueError", "no skeleton, an unknown bone, no component given, a wrong length, a NaN or "
                     "inf value, a zero quaternion or a zero scale factor (a negative one is accepted and "
                     "mirrors); TypeError: a value of the wrong type")
         MCRF_NOTE("Setting a component an animate('bone[...]...') animation holds stops that animation; an AnimationChain or AnimationGroup step that holds it is cancelled (only that step).")
     )},
    {"set_bone_poses", (PyCFunction)Entity3D::py_set_bone_poses, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Entity3D, set_bone_poses,
         MCRF_SIG("(indices: Sequence[int] | Buffer, rotations: Sequence[tuple[float, float, float, float]] | Buffer | None = None, "
                  "translations: Sequence[tuple[float, float, float]] | Buffer | None = None, "
                  "scales: Sequence[tuple[float, float, float]] | Buffer | None = None)", "None"),
         MCRF_DESC("Pose many bones in one call, cheap enough for every frame: set_bone_pose() for each "
                   "index, with the components given. Buffers are read as Model3D.from_mesh reads them: "
                   "float32 verbatim (float64 and integer formats converted by value), 1-D or 2-D.")
         MCRF_ARGS_START
         MCRF_ARG("indices", "Bone indices (Model3D.bone_index()): ints or an integer buffer")
         MCRF_ARG("rotations", "4 floats (x, y, z, w) per index, each made unit length")
         MCRF_ARG("translations", "3 floats per index")
         MCRF_ARG("scales", "3 floats per index, every factor finite and non-zero")
         MCRF_RAISES("ValueError", "no skeleton, an index that is not a bone, no component given, a length that is "
                     "not 4 / 3 per index, a NaN or inf value, a zero quaternion or a zero scale factor (a negative "
                     "one is accepted and mirrors). "
                     "Nothing is set when it raises")
     )},
    {"clear_bone_pose", (PyCFunction)Entity3D::py_clear_bone_pose, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Entity3D, clear_bone_pose,
         MCRF_SIG("(bone: str | int | None = None)", "None"),
         MCRF_DESC("Drop one bone's pose (every component), or with no argument every bone's: the clip, "
                   "or the rest pose, shows through again. Stops animations (and cancels chain or group steps) of the cleared components.")
         MCRF_ARGS_START
         MCRF_ARG("bone", "A bone name or index; None: every bone")
         MCRF_RAISES("ValueError", "an unknown bone, or a bone named on a model with no skeleton")
     )},
    {"get_bone_pose", (PyCFunction)Entity3D::py_get_bone_pose, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Entity3D, get_bone_pose,
         MCRF_SIG("(bone: str | int)", "tuple[tuple[float, float, float, float] | None, tuple[float, float, float] | None, tuple[float, float, float] | None]"),
         MCRF_DESC("What this entity's pose holds for a bone: (rotation, translation, scale), None for a "
                   "component it does not set.")
         MCRF_ARGS_START
         MCRF_ARG("bone", "A bone name or index")
         MCRF_RETURNS("(rotation (x, y, z, w) | None, translation | None, scale | None)")
         MCRF_RAISES("ValueError", "no skeleton or an unknown bone")
     )},
    {"path_to", (PyCFunction)Entity3D::py_path_to, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Entity3D, path_to,
         MCRF_SIG("(x: int, z: int)", "list"),
         MCRF_DESC("Find a path to the target position using A* pathfinding."),
         MCRF_ARGS_START
         MCRF_ARG("x", "Target X coordinate (also accepts a tuple/Vector as first positional arg)")
         MCRF_ARG("z", "Target Z coordinate (omit when passing a tuple or Vector)")
         MCRF_RETURNS("List of (x, z) tuples representing the path from current position to target")
         MCRF_RAISES("ValueError", "If entity has no grid or target is out of bounds")
         MCRF_NOTE("Each step costs the entered cell's VoxelPoint.cost. RuntimeError on a child entity.")
     )},
    {"find_path", (PyCFunction)Entity3D::py_find_path, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Entity3D, find_path,
         MCRF_SIG("(target: tuple[int, int] | Vector | Entity3D, diagonal_cost: float = 1.41)", "AStarPath | None"),
         MCRF_DESC("Find a path from this entity to the target position."),
         MCRF_ARGS_START
         MCRF_ARG("target", "Target as Vector, Entity3D, or (x, z) tuple")
         MCRF_ARG("diagonal_cost", "Cost of diagonal movement (default 1.41)")
         MCRF_RETURNS("AStarPath object, or None if no path exists")
         MCRF_NOTE("Entity.find_path's collide= is absent: it names an entity label, and Entity3D has none. RuntimeError on a child entity.")
     )},
    {"teleport", (PyCFunction)Entity3D::py_teleport, METH_VARARGS | METH_KEYWORDS,
     "teleport(x: int, z: int) -> None or teleport(*, pos: tuple[int, int]) -> None\n\n"
     "Instantly move to target position without animation.\n"
     "Raises ValueError if no target is given or a coordinate is negative; RuntimeError on a child."},
    {"at", (PyCFunction)Entity3D::py_at, METH_VARARGS | METH_KEYWORDS,
     "at(x: int, z: int) -> dict[str, bool]\n\n"
     "Get visibility state for a cell from this entity's perspective.\n"
     "Returns dict with 'visible' and 'discovered' boolean keys. RuntimeError on a child."},
    {"update_visibility", (PyCFunction)Entity3D::py_update_visibility, METH_NOARGS,
     "update_visibility() -> None\n\n"
     "Recompute field of view from current position. RuntimeError on a child."},
    {"animate", (PyCFunction)Entity3D::py_animate, METH_VARARGS | METH_KEYWORDS,
     "animate(property: str, target: Any, duration: float, easing: Easing | str | None = None, delta: bool = False, loop: bool = False, callback: Callable[..., Any] | None = None, conflict_mode: str = 'replace', hold: float | None = None) -> Animation\n\n"
     "Animate a property over time.\n\n"
     "Args:\n"
     "    property: A float or int attribute: world_x, world_y, world_z, rotation, pitch, roll, scale,\n"
     "        scale_x, scale_y, scale_z, sprite_index, visible. Animated in the\n"
     "        attribute's units; other names raise ValueError. A skinned model's bones too:\n"
     "        'bone[NAME].rotation' (slerp, shortest path), 'bone[NAME].translation',\n"
     "        'bone[NAME].scale' (lerp), NAME a bone name or index; they write the bone pose\n"
     "        (set_bone_pose). A NAME of digits only is always an index (a glTF bone named\n"
     "        '12' is reached by Model3D.bone_index('12')). The animation's property, and\n"
     "        what its callback receives, is spelt with the index: 'bone[<i>].rotation', i\n"
     "        the bone's position in Model3D.bone_names.\n"
     "        'material[NAME].sprite_index' (int, a frame list too) flips one material's cell\n"
     "        (set_material_cell), NAME a material name or index (digits only: an index); spelt\n"
     "        'material[<i>].sprite_index'.\n"
     "    target: Target value (float, or int for sprite_index/visible; a bone rotation is a\n"
     "        quaternion (x, y, z, w), a translation or scale (x, y, z))\n"
     "    duration: Animation duration in seconds. 0 sets the value and runs the callback as soon\n"
     "        as the animation starts: before animate() returns, or, queued behind another, when\n"
     "        its turn comes\n"
     "    easing: Easing function (Easing enum or None for linear)\n"
     "    delta: If True, target is relative to current value\n"
     "    callback: Called with (target, property, value) when complete\n"
     "    conflict_mode: 'replace', 'queue', or 'error'; 'queue' goes behind any already\n"
     "        queued; behind a looping animation it never runs until that one is stopped; behind\n"
     "        a chain or group step it waits only for that step and takes the property when it\n"
     "        ends, ahead of a step beginning on it in that same instant (that step is\n"
     "        cancelled; its time still runs out)\n"
     "    hold: Pose rate (#806): seconds each value is held, None (default) for continuous.\n"
     "        Sampled at whole multiples of hold on the engine's animation clock, so bones\n"
     "        animated with one hold change pose on the same frames (a bone rotation is the\n"
     "        slerp at that moment); the end value lands exactly at the end. ValueError unless\n"
     "        finite and at least one microsecond."},
    {"follow_path", (PyCFunction)Entity3D::py_follow_path, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Entity3D, follow_path,
         MCRF_SIG("(path: list[tuple[int, int]] | AStarPath, /, *, append: bool = False)", "None"),
         MCRF_DESC("Walk the cells of path one after another, move_speed seconds per cell. "
                   "The path replaces any steps still queued; the step in progress finishes first."),
         MCRF_ARGS_START
         MCRF_ARG("path", "List of (x, z) cells (as returned by path_to()), or an AStarPath (find_path()), followed from its next step without consuming it")
         MCRF_ARG("append", "Queue the path behind the steps already queued instead of replacing them")
         MCRF_RAISES("ValueError", "A step is not a cell of the entity's viewport grid (nothing is queued). An entity in no viewport queues its steps unchecked")
         MCRF_RAISES("RuntimeError", "On a child entity")
     )},
    {"clear_path", (PyCFunction)Entity3D::py_clear_path, METH_NOARGS,
     "clear_path() -> None\n\n"
     "Clear the movement queue and stop at current position."},
    // #653: hierarchy
    {"to_world", (PyCFunction)Entity3D::py_to_world, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Entity3D, to_world,
         MCRF_SIG("(point: tuple[float, float, float] = (0.0, 0.0, 0.0))", "tuple[float, float, float]"),
         MCRF_DESC("Transform a point in this entity's own frame (its model's coordinates) to world "
                   "coordinates, through every ancestor. to_world() is where the entity's origin is "
                   "in the world: for a child, where it really is (its world_pos is parent-relative)."),
         MCRF_ARGS_START
         MCRF_ARG("point", "(x, y, z) in the entity's local frame, before its scale and rotation. Default: the origin")
         MCRF_RETURNS("(x, y, z) in world space")
         MCRF_RAISES("TypeError", "point is not a sequence of 3 numbers")
         MCRF_RAISES("ValueError", "a coordinate is not finite")
     )},
    {NULL}  // Sentinel
};

PyGetSetDef Entity3D::getsetters[] = {
    {"name", (getter)Entity3D::get_name, (setter)Entity3D::set_name,
     "Entity name (str). Used for find() lookup.", NULL},
    {"pos", (getter)Entity3D::get_pos, (setter)Entity3D::set_pos,
     "Grid position (tuple[int, int]) as (x, z). Setting triggers smooth movement; set with a tuple of ints. "
     "A child (see children) has no grid position: reading or setting it raises RuntimeError.", NULL},
    {"grid_pos", (getter)Entity3D::get_grid_pos, (setter)Entity3D::set_grid_pos,
     "Grid position (tuple[int, int]) as (x, z). Same as pos; a child has none, and reading or setting it raises RuntimeError.", NULL},
    {"world_pos", (getter)Entity3D::get_world_pos, NULL,
     "Current position (tuple[float, float, float], read-only) as (x, y, z). Includes animation interpolation. "
     "For a child, relative to its parent (use to_world() for the world position).", NULL},
    {"rotation", (getter)Entity3D::get_rotation, (setter)Entity3D::set_rotation,
     "Yaw (float): rotation about the Y axis in degrees. 0 faces +Z; positive turns toward +X "
     "(counter-clockwise seen from above). For a child, about the parent's Y axis, relative to the parent.", NULL},
    {"pitch", (getter)Entity3D::get_pitch, (setter)Entity3D::set_pitch,
     "Pitch (float) in degrees, about the entity's own X axis: positive = nose up. Applied after roll, "
     "before yaw. For a child, relative to the parent. Animatable.", NULL},
    {"roll", (getter)Entity3D::get_roll, (setter)Entity3D::set_roll,
     "Roll (float) in degrees, about the entity's own Z (forward) axis: positive = right side down, as seen "
     "from behind. Applied first. For a child, relative to the parent. Animatable.", NULL},
    {"scale", (getter)Entity3D::get_scale, (setter)Entity3D::set_scale,
     "Scale factor (float). Reads back the X scale; set with a number for uniform scale or an (x, y, z) tuple of numbers for per-axis scale. "
     "A child is scaled by its ancestors' scales too.", NULL},
    {"visible", (getter)Entity3D::get_visible, (setter)Entity3D::set_visible,
     "Visibility state (bool). False also hides every child.", NULL},
    {"world_x", (getter)Entity3D::get_world_x, (setter)Entity3D::set_world_x,
     "X position (float): world space, or for a child, in its parent's frame. Animatable.", NULL},
    {"world_y", (getter)Entity3D::get_world_y, (setter)Entity3D::set_world_y,
     "Y position, the height (float): world space, or for a child, in its parent's frame. Animatable.", NULL},
    {"world_z", (getter)Entity3D::get_world_z, (setter)Entity3D::set_world_z,
     "Z position (float): world space, or for a child, in its parent's frame. Animatable.", NULL},
    {"scale_x", (getter)Entity3D::get_scale_x, (setter)Entity3D::set_scale_x,
     "X scale factor (float). Animatable.", NULL},
    {"scale_y", (getter)Entity3D::get_scale_y, (setter)Entity3D::set_scale_y,
     "Y scale factor (float). Animatable.", NULL},
    {"scale_z", (getter)Entity3D::get_scale_z, (setter)Entity3D::set_scale_z,
     "Z scale factor (float). Animatable.", NULL},
    {"sprite_index", (getter)Entity3D::get_sprite_index, (setter)Entity3D::set_sprite_index,
     "Cell of the model's textures drawn (int | None, default None). None draws each texture "
     "whole; an int draws that sprite cell (row-major, the texture's sprite size, as Billboard "
     "counts) on every textured submesh, counted in the texture it draws (Model3D.texture, else "
     "its material's): a flipbook face or screen. A material's own cell (set_material_cell) wins "
     "for that material. Per entity, so entities sharing a model draw different cells. Every "
     "textured submesh's texture must have the cell (IndexError; ValueError if the model has no "
     "texture); with no model it is checked when one is assigned. Animatable (an int or a frame "
     "list) (#742, #811).", NULL},
    {"material_cells", (getter)Entity3D::get_material_cells, NULL,
     "Per-material sprite cells this entity set (dict[str | int, int], read-only): material name "
     "(or index, for an unnamed material) -> cell. A copy; change it with set_material_cell() (#811).",
     NULL},
    {"color", (getter)Entity3D::get_color, (setter)Entity3D::set_color,
     "Entity colour (Color). Multiplies the model's vertex colours (white = unchanged, the default); "
     "a model-less entity draws nothing. Alpha below 255 is translucent: drawn after the opaque "
     "entities, farthest from the camera first, writing no depth (#763).", NULL},
    {"unlit", (getter)Entity3D::get_unlit, (setter)Entity3D::set_unlit,
     "Draw at full brightness (bool, default False): ambient + light colour with no directional "
     "term, as billboards are, so lamps do not dim with light_dir; still fogged (#654). Applies to "
     "the model (every face).", NULL},
    {"depth_bias", (getter)Entity3D::get_depth_bias, (setter)Entity3D::set_depth_bias,
     MCRF_PROPERTY(depth_bias,
         "Depth bias (float, default 0.0). A slope-scaled polygon offset applied while this "
         "entity's model draws (glPolygonOffset(b, b)), so a decal or other layer lying on a "
         "surface wins the depth test. Negative pulls toward the camera. Under vertex snap a "
         "lift alone is not robust; use -1 per stacked layer (an iris -1, its pupil -2). Not "
         "inherited: each child uses its own. Must be finite. Animatable. Ignored headless (#737)."), NULL},
    {"viewport", (getter)Entity3D::get_viewport, NULL,
     "The viewport the entity draws in (Viewport3D | None, read-only): the one whose entities hold it, "
     "or for a child its root ancestor's. None while not in one.", NULL},
    {"model", (getter)Entity3D::get_model, (setter)Entity3D::set_model,
     "3D model (Model3D | None). If None the entity draws nothing itself (its children still draw); use Model3D.cube() for a cube. A visible one with no children that is drawn prints a one-time warning on stderr (#794).", NULL},

    // Animation properties
    {"anim_clip", (getter)Entity3D::get_anim_clip, (setter)Entity3D::set_anim_clip,
     "Current animation clip name (str). Set to play an animation. Empty, or a name with no clip, "
     "draws the model's rest pose.", NULL},
    {"anim_time", (getter)Entity3D::get_anim_time, (setter)Entity3D::set_anim_time,
     "Current time position in animation (float, seconds).", NULL},
    {"anim_speed", (getter)Entity3D::get_anim_speed, (setter)Entity3D::set_anim_speed,
     "Animation playback speed multiplier (float). 1.0 = normal speed.", NULL},
    {"anim_loop", (getter)Entity3D::get_anim_loop, (setter)Entity3D::set_anim_loop,
     "Whether animation loops when it reaches the end (bool).", NULL},
    {"anim_paused", (getter)Entity3D::get_anim_paused, (setter)Entity3D::set_anim_paused,
     "Whether animation playback is paused (bool).", NULL},
    {"anim_frame", (getter)Entity3D::get_anim_frame, NULL,
     "Current animation frame number (int, read-only, approximate at 30fps).", NULL},
    {"on_anim_complete", (getter)Entity3D::get_on_anim_complete, (setter)Entity3D::set_on_anim_complete,
     "Callback (Callable[..., Any] | None) called as callback(entity, clip_name) when a non-looping animation ends. Set to None to clear.", NULL},
    {"auto_animate", (getter)Entity3D::get_auto_animate, (setter)Entity3D::set_auto_animate,
     "Enable auto-play of walk/idle clips based on movement (bool).", NULL},
    {"walk_clip", (getter)Entity3D::get_walk_clip, (setter)Entity3D::set_walk_clip,
     "Animation clip to play when entity is moving (str).", NULL},
    {"idle_clip", (getter)Entity3D::get_idle_clip, (setter)Entity3D::set_idle_clip,
     "Animation clip to play when entity is stationary (str).", NULL},
    {"move_speed", (getter)Entity3D::get_move_speed, (setter)Entity3D::set_move_speed,
     MCRF_PROPERTY(move_speed,
         "Animation duration for movement in seconds per one-cell step (float), as "
         "Entity.move_speed in 2D. Must be finite and >= 0; 0 is instant (a walk completes on the next update). Default: 0.2 (5 cells per second)."), NULL},
    {"is_moving", (getter)Entity3D::get_is_moving, NULL,
     "Whether entity is currently moving (bool, read-only).", NULL},

    // #653: hierarchy
    {"children", (getter)Entity3D::get_children, NULL,
     MCRF_PROPERTY(children,
         "Child entities (EntityCollection3D, read-only). A child draws with this entity, its "
         "world_x/y/z, rotation, pitch, roll and scale are relative to this entity, and hiding this "
         "entity hides it. An entity is in one viewport's entities or one parent's children, never "
         "both; appending moves it. Appending this entity or an ancestor raises ValueError."), NULL},
    {"parent", (getter)Entity3D::get_parent, NULL,
     MCRF_PROPERTY(parent,
         "The entity whose children this one is in (Entity3D | None, read-only). Set it by "
         "appending to parent.children."), NULL},

    {NULL}  // Sentinel
};

} // namespace mcrf

// Methods array for PyTypeObject
PyMethodDef Entity3D_methods[] = {
    {NULL}  // Will be populated from Entity3D::methods
};
