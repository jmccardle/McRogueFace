// Entity3D.h - 3D game entity for McRogueFace
// Represents a game object that exists on the VoxelPoint navigation grid

#pragma once

#include "Common.h"
#include "Python.h"
#include "structmember.h"
#include "Math3D.h"
#include "PyWrap.h"
#include <memory>
#include <queue>
#include <vector>
#include <string>
#include <functional>

namespace mcrf {

// Forward declarations
class Viewport3D;
class Model3D;

} // namespace mcrf

struct AnimQuat;   // Animation.h (#791)
struct AnimVec3;

// Python object struct forward declaration
typedef struct PyEntity3DObject PyEntity3DObject;

namespace mcrf {

// =============================================================================
// VoxelPointState - Per-entity visibility state for a grid cell
// =============================================================================

struct VoxelPointState {
    bool visible = false;      // Currently in FOV
    bool discovered = false;   // Ever seen
};

// =============================================================================
// Entity3D - 3D game entity on the navigation grid
// =============================================================================

class Entity3D : public std::enable_shared_from_this<Entity3D> {
public:
    // Python integration (#430/#436: same design as UIEntity)
    uint64_t serial_number = 0;  // wrapper-cache key; unregistered in ~Entity3D

    // The wrapper is pinned while a viewport owns the entity (#443: plain ones too).
    // Synced only by syncIdentityPin(), from setViewport() and pyobject_for(). Never
    // read it as "the wrapper": use pyobject_for().
    PyIdentityPin identity_pin;
    void syncIdentityPin();
    bool is_python_subclass = false;  // set in tp_init

    // #441: the Python objects this entity owns (its animation callback, and what its
    // children own: a pinned child through its pin, an unwrapped one directly), for an owner
    // that holds it exclusively (mcrf::owns_exclusively).
    int traverseOwned(visitproc visit, void* arg);
    void clearOwned();

    /// The one way to hand an Entity3D to Python: the live wrapper (preserving identity
    /// and subclass) if there is one, else a newly registered base-type wrapper.
    /// nullptr input returns None. New reference, or nullptr with an error set.
    static PyObject* pyobject_for(const std::shared_ptr<Entity3D>& entity);

    Entity3D();
    Entity3D(int grid_x, int grid_z);
    ~Entity3D();

    // =========================================================================
    // Position
    // =========================================================================

    /// Get grid position (logical game coordinates)
    int getGridX() const { return grid_x_; }
    int getGridZ() const { return grid_z_; }
    std::pair<int, int> getGridPos() const { return {grid_x_, grid_z_}; }

    /// Set grid position (triggers movement if animated)
    void setGridPos(int x, int z, bool animate = true);

    /// Teleport to grid position (instant, no animation)
    void teleportTo(int x, int z);

    /// Get world position (render coordinates, includes animation interpolation)
    vec3 getWorldPos() const { return world_pos_; }

    /// Get terrain height at current grid position
    float getTerrainHeight() const;

    // =========================================================================
    // Rotation and Scale
    // =========================================================================

    float getRotation() const { return rotation_; }  // Y-axis rotation in degrees
    void setRotation(float degrees) { rotation_ = degrees; }
    float getPitch() const { return pitch_; }  // degrees, positive = nose up
    float getRoll() const { return roll_; }    // degrees, positive = right side down

    vec3 getScale() const { return scale_; }
    void setScale(const vec3& s) { scale_ = s; }
    void setScale(float uniform) { scale_ = vec3(uniform, uniform, uniform); }

    // =========================================================================
    // Appearance
    // =========================================================================

    bool isVisible() const { return visible_; }
    void setVisible(bool v) { visible_ = v; }

    // #654: drawn at full brightness (no directional light term), 
    bool isUnlit() const { return unlit_; }
    void setUnlit(bool u) { unlit_ = u; }
    float getDepthBias() const { return depth_bias_; }
    void setDepthBias(float b) { depth_bias_ = b; }

    // Name (for find() lookup)
    const std::string& getName() const { return name_; }
    void setName(const std::string& n) { name_ = n; }

    // Color multiplying the model's vertex colours
    mcrf::Color getColor() const { return color_; }
    void setColor(const mcrf::Color& c) { color_ = c; }

    // Sprite cell of the model's texture drawn (#742): -1 = none (the whole texture, the
    // default; Python None). Checked against the model's texture where either side is
    // assigned; a shared model's texture changed since is reported at draw (warnOnceAbout).
    int getSpriteIndex() const { return sprite_index_; }
    void setSpriteIndex(int idx) { sprite_index_ = idx; }

    // 3D model (if null the entity draws nothing itself; its children still draw, #655)
    std::shared_ptr<Model3D> getModel() const { return model_; }
    /// A different model drops the bone pose (#791: its indices name the old model's bones).
    /// Material cells (#811) are re-resolved against it: check them first (checkCellsFor).
    void setModel(std::shared_ptr<Model3D> m) {
        if (m != model_) bone_pose_.clear();
        model_ = m;
        resolveMaterialCells();
    }

    // Per-material sprite cells (#811). Each entry names a material by name or by index (an
    // all-digit key is an index, as bone[NAME]); with a model, keys are canonical (the
    // material's name when it has a unique, non-digit one, else its index) and resolved to
    // material_cells_resolved_ (per material index of model_, -1 = none), which the draw reads.
    struct MaterialCellEntry {
        std::string key;
        int cell = -1;
        int index = -1;   // material index in model_, -1 while unresolved (no model)
    };
    /// #742/#811: `index` names a cell of every textured submesh's texture of `model` (the
    /// whole-model sprite_index). IndexError / ValueError (no textured submesh).
    static bool checkSpriteCell(long index, const std::shared_ptr<Model3D>& model);
    /// #811: `key` (a name or decimal index) names a material of `model`: KeyError (no such
    /// name), IndexError (index out of range), ValueError (an ambiguous name).
    static bool resolveMaterialKey(const Model3D& model, const std::string& key, int& index);
    /// #811: `cell` is a cell of the texture material `index`'s submeshes draw: IndexError,
    /// or ValueError (the material has no texture or no UVs).
    static bool checkMaterialCell(long cell, const Model3D& model, int index);
    /// #742/#811: every cell this entity holds fits `model` (raises if not; null: true)
    bool checkCellsFor(const std::shared_ptr<Model3D>& model) const;
    /// The display name of material `index` of `model`, for messages
    static std::string materialLabel(const Model3D& model, int index);

    // =========================================================================
    // Viewport Integration
    // =========================================================================

    /// Get owning viewport (may be null)
    std::shared_ptr<Viewport3D> getViewport() const { return viewport_.lock(); }

    /// Set owning viewport (called when added to viewport)
    void setViewport(std::shared_ptr<Viewport3D> vp);

    /// #438/#447/#653: an Entity3D is in at most one list (a viewport's entities or a
    /// parent's children), at most once. removeFromViewport() takes it out of whichever of
    /// the two holds it and leaves the back-reference for the caller's setViewport() /
    /// setParent(); moveToViewport() is the whole move (remove, append, setViewport).
    /// Callers hold their own strong ref.
    void removeFromViewport();
    void moveToViewport(const std::shared_ptr<Viewport3D>& vp);

    // =========================================================================
    // Hierarchy (#653)
    // =========================================================================
    // An Entity3D is owned by at most one of: a viewport's entities list (viewport_ set, a
    // "root") or a parent's children list (parent_ set, a "child"), at most once. A child's
    // world_pos / rotation / pitch / roll / scale are relative to its parent; it draws with
    // its parent and takes no part in the navigation grid.

    std::shared_ptr<Entity3D> getParent() const { return parent_.lock(); }
    bool isChild() const { return !parent_.expired(); }
    /// The viewport of the root ancestor (the viewport this entity draws in), or null.
    std::shared_ptr<Viewport3D> getRootViewport() const;
    std::shared_ptr<std::vector<std::shared_ptr<Entity3D>>> getChildren() { return children_; }
    uint64_t children_serial = 0;  // cache key of the `children` collection wrapper (#430)

    /// False if adding `child` to this entity's children would make a cycle: `child` is this
    /// entity or one of its ancestors (#442's rule). Check before mutating anything.
    bool canAdopt(const Entity3D* child) const;
    /// Set (non-null: the entity becomes a child and leaves any viewport; its path is
    /// dropped) or clear the parent link. Leaves list membership to the caller. Syncs the pin.
    void setParent(const std::shared_ptr<Entity3D>& parent);
    /// The whole move into `parent`'s children (remove, append, setParent). False, with
    /// nothing changed, if it would make a cycle (canAdopt). The caller holds a strong ref.
    bool moveToParent(const std::shared_ptr<Entity3D>& parent);

    /// World matrix: the ancestors' matrices x getModelMatrix() (local for a child).
    mat4 getWorldMatrix() const;

    /// Update cell registration (call when grid position changes)
    void updateCellRegistration();

    // =========================================================================
    // Visibility / FOV
    // =========================================================================

    /// Update visibility state from current FOV
    void updateVisibility();

    /// Get visibility state for a cell from this entity's perspective
    const VoxelPointState& getVoxelState(int x, int z) const;

    /// Check if a cell is currently visible to this entity
    // #560: the per-cell memory is sized to ONE viewport grid. Called when the viewport changes and
    // when its grid_size changes; the next query re-initialises it for the current grid.
    void invalidateVoxelState() const { voxel_state_.clear(); voxel_state_initialized_ = false; }
    bool canSee(int x, int z) const;

    /// Check if a cell has been discovered by this entity
    bool hasDiscovered(int x, int z) const;

    // =========================================================================
    // Pathfinding
    // =========================================================================

    /// Compute path to target position
    std::vector<std::pair<int, int>> pathTo(int target_x, int target_z);

    /// Follow a path (#635): replaces the queued steps (the step in progress finishes), or
    /// with append=true queues behind them.
    void followPath(const std::vector<std::pair<int, int>>& path, bool append = false);

    /// Check if entity is currently moving
    bool isMoving() const { return !move_queue_.empty() || is_animating_; }

    /// Clear movement queue
    void clearPath() { while (!move_queue_.empty()) move_queue_.pop(); }

    // =========================================================================
    // Animation / Update
    // =========================================================================

    /// Advance the walk and skeletal animation by dt seconds of simulation time (#634).
    /// Driven by Viewport3D::updateAll() from the engine's frame, never by drawing.
    /// May run Python (on_anim_complete).
    void update(float dt);

    /// Seconds per one-cell step (#634; the 2D Entity.move_speed contract). >= 0; 0 is instant (#669).
    float getMoveSpeed() const { return move_speed_; }
    void setMoveSpeed(float s) { move_speed_ = s; }

    /// Property system for animation
    bool setProperty(const std::string& name, float value);
    bool setProperty(const std::string& name, int value);
    bool getProperty(const std::string& name, float& value) const;
    bool getProperty(const std::string& name, int& value) const;
    bool getProperty(const std::string&, mcrf::Vector2f&) const { return false; }
    bool getProperty(const std::string&, mcrf::Color&) const { return false; }
    bool getProperty(const std::string&, std::string&) const { return false; }
    // Where an animation ends must be a value assigning would accept: scales > 0 (#609).
    bool checkFloatTarget(const std::string& name, float final_value) const;
    bool checkVec2Target(const std::string&, const mcrf::Vector2f&) const { return true; }
    // #742: sprite_index's ends (or every frame of a frame list) must be cells of the model's
    // texture, and an interpolation needs a start cell (not None).
    // `values`: the target int, or every frame of a frame list (frame_list); `delta`: the
    // target is added to the current value.
    bool checkIntTarget(const std::string& name, const std::vector<int>& values, bool frame_list,
                        bool delta) const;
    bool hasProperty(const std::string& name) const;
    // #791: bone pose components, "bone[NAME].rotation" (AnimQuat) / ".translation" /
    // ".scale" (AnimVec3). normalizeAnimProperty() rewrites NAME (a bone name or index) to
    // the index, the one spelling the animation runs and is locked under.
    bool normalizeAnimProperty(std::string& name) const;
    bool getProperty(const std::string& name, AnimQuat& value) const;
    bool getProperty(const std::string& name, AnimVec3& value) const;
    bool setProperty(const std::string& name, const AnimQuat& value);
    bool setProperty(const std::string& name, const AnimVec3& value);
    bool checkVec3Target(const std::string& name, const AnimVec3& final_value) const;

    // =========================================================================
    // Bone poses (#791)
    // =========================================================================
    // A pose is per-entity state over the model's rest pose and any playing clip: each bone's
    // local transform is rest, then the clip's sample, then the pose, component by component
    // (a component the pose sets replaces the one below it). Drawing samples it, never
    // advances it (#634).

    bool hasBonePose() const { return !bone_pose_.empty(); }
    /// Set the given components (nullptr: leave as is) of bone `bone` (a valid index).
    void setBonePose(int bone, const vec3* t, const quat* r, const vec3* s);
    /// Clear bone `bone`'s pose (-1: every bone's).
    void clearBonePose(int bone);
    /// What the pose layer holds for `bone`: a BONE_T | BONE_R | BONE_S mask (0: nothing).
    unsigned char getBonePose(int bone, vec3& t, quat& r, vec3& s) const;
    /// The bone's local transform now: rest, then the playing clip, then the pose.
    void currentBoneTRS(int bone, vec3& t, quat& r, vec3& s) const;
    /// Stop the animations of this entity that hold any of `claims` ((bone, mask) pairs):
    /// set_bone_pose() / clear_bone_pose() on an animated component take it over.
    void stopBoneAnimations(const std::vector<std::pair<int, unsigned char>>& claims);

    // =========================================================================
    // Skeletal Animation
    // =========================================================================

    /// Get current animation clip name
    const std::string& getAnimClip() const { return anim_clip_; }

    /// Set animation clip by name (starts playing)
    void setAnimClip(const std::string& name);

    /// Get/set animation time (position in clip)
    float getAnimTime() const { return anim_time_; }
    void setAnimTime(float t) { anim_time_ = t; }

    /// Get/set playback speed (1.0 = normal)
    float getAnimSpeed() const { return anim_speed_; }
    void setAnimSpeed(float s) { anim_speed_ = s; }

    /// Get/set looping state
    bool getAnimLoop() const { return anim_loop_; }
    void setAnimLoop(bool l) { anim_loop_ = l; }

    /// Get/set pause state
    bool getAnimPaused() const { return anim_paused_; }
    void setAnimPaused(bool p) { anim_paused_ = p; }

    /// Get current animation frame (approximate)
    int getAnimFrame() const;

    /// Advance skeletal animation time by dt (auto-animate, loop/complete, on_anim_complete).
    void updateAnimation(float dt);

    /// Compute bone matrices for the current clip at the current anim_time, with the bone pose
    /// over it (#791). Pure: changes no time and runs no callbacks, so drawing (a screenshot
    /// included) never advances anything. Called by the viewport before culling (the posed
    /// bounds) and drawing.
    void samplePose();

    /// Get computed bone matrices for shader
    const std::vector<mat4>& getBoneMatrices() const { return bone_matrices_; }

    /// Animation complete callback type
    using AnimCompleteCallback = std::function<void(Entity3D*, const std::string&)>;

    /// Set animation complete callback
    void setOnAnimComplete(AnimCompleteCallback cb) { on_anim_complete_ = cb; }

    /// Auto-animate settings (play walk/idle based on movement)
    bool getAutoAnimate() const { return auto_animate_; }
    void setAutoAnimate(bool a) { auto_animate_ = a; }

    const std::string& getWalkClip() const { return walk_clip_; }
    void setWalkClip(const std::string& c) { walk_clip_ = c; }

    const std::string& getIdleClip() const { return idle_clip_; }
    void setIdleClip(const std::string& c) { idle_clip_ = c; }

    // =========================================================================
    // Rendering
    // =========================================================================

    /// Get model matrix for rendering
    mat4 getModelMatrix() const;

    /// Render the entity with its world matrix (called by Viewport3D's entity pass)
    void render(const mat4& world, const mat4& view, const mat4& proj, unsigned int shader);

    /// #628: world-space bounding sphere of this entity's own model under `world`; for frustum
    /// culling. With no model (#655: draws nothing) a zero-radius sphere at the origin.
    BoundingSphere worldBounds(const mat4& world) const;

    // =========================================================================
    // Python API
    // =========================================================================

    static int init(PyEntity3DObject* self, PyObject* args, PyObject* kwds);
    static PyObject* repr(PyEntity3DObject* self);
    // #609: a scale is a number (uniform) or an (sx, sy, sz) sequence, every factor finite and
    // > 0 (zero collapses the model, a negative one mirrors it inside out); else ValueError /
    // TypeError with `what` in the message. Entity3D.scale and Viewport3D.add_mesh(scale=).
    static bool parseScale(PyObject* value, mcrf::vec3& out, const char* what = "scale");

    // Property getters/setters
    static PyObject* get_name(PyEntity3DObject* self, void* closure);
    static int set_name(PyEntity3DObject* self, PyObject* value, void* closure);
    static PyObject* get_pos(PyEntity3DObject* self, void* closure);
    static int set_pos(PyEntity3DObject* self, PyObject* value, void* closure);
    static PyObject* get_world_pos(PyEntity3DObject* self, void* closure);
    static PyObject* get_grid_pos(PyEntity3DObject* self, void* closure);
    static int set_grid_pos(PyEntity3DObject* self, PyObject* value, void* closure);
    static PyObject* get_rotation(PyEntity3DObject* self, void* closure);
    static int set_rotation(PyEntity3DObject* self, PyObject* value, void* closure);
    static PyObject* get_pitch(PyEntity3DObject* self, void* closure);
    static int set_pitch(PyEntity3DObject* self, PyObject* value, void* closure);
    static PyObject* get_roll(PyEntity3DObject* self, void* closure);
    static int set_roll(PyEntity3DObject* self, PyObject* value, void* closure);
    static PyObject* get_scale(PyEntity3DObject* self, void* closure);
    static int set_scale(PyEntity3DObject* self, PyObject* value, void* closure);
    static PyObject* get_visible(PyEntity3DObject* self, void* closure);
    static int set_visible(PyEntity3DObject* self, PyObject* value, void* closure);
    static PyObject* get_color(PyEntity3DObject* self, void* closure);
    static int set_color(PyEntity3DObject* self, PyObject* value, void* closure);
    static PyObject* get_unlit(PyEntity3DObject* self, void* closure);
    static int set_unlit(PyEntity3DObject* self, PyObject* value, void* closure);
    static PyObject* get_depth_bias(PyEntity3DObject* self, void* closure);
    static int set_depth_bias(PyEntity3DObject* self, PyObject* value, void* closure);
    static PyObject* get_viewport(PyEntity3DObject* self, void* closure);
    static PyObject* get_model(PyEntity3DObject* self, void* closure);
    static PyObject* get_children(PyEntity3DObject* self, void* closure);
    static PyObject* get_parent(PyEntity3DObject* self, void* closure);
    static int set_model(PyEntity3DObject* self, PyObject* value, void* closure);

    // Animation property getters/setters
    static PyObject* get_anim_clip(PyEntity3DObject* self, void* closure);
    static int set_anim_clip(PyEntity3DObject* self, PyObject* value, void* closure);
    static PyObject* get_anim_time(PyEntity3DObject* self, void* closure);
    static int set_anim_time(PyEntity3DObject* self, PyObject* value, void* closure);
    static PyObject* get_anim_speed(PyEntity3DObject* self, void* closure);
    static int set_anim_speed(PyEntity3DObject* self, PyObject* value, void* closure);
    static PyObject* get_anim_loop(PyEntity3DObject* self, void* closure);
    static int set_anim_loop(PyEntity3DObject* self, PyObject* value, void* closure);
    static PyObject* get_anim_paused(PyEntity3DObject* self, void* closure);
    static int set_anim_paused(PyEntity3DObject* self, PyObject* value, void* closure);
    static PyObject* get_anim_frame(PyEntity3DObject* self, void* closure);
    static PyObject* get_on_anim_complete(PyEntity3DObject* self, void* closure);
    static int set_on_anim_complete(PyEntity3DObject* self, PyObject* value, void* closure);
    static PyObject* get_world_x(PyEntity3DObject* self, void* closure);
    static int set_world_x(PyEntity3DObject* self, PyObject* value, void* closure);
    static PyObject* get_world_y(PyEntity3DObject* self, void* closure);
    static int set_world_y(PyEntity3DObject* self, PyObject* value, void* closure);
    static PyObject* get_world_z(PyEntity3DObject* self, void* closure);
    static int set_world_z(PyEntity3DObject* self, PyObject* value, void* closure);
    static PyObject* get_scale_x(PyEntity3DObject* self, void* closure);
    static int set_scale_x(PyEntity3DObject* self, PyObject* value, void* closure);
    static PyObject* get_scale_y(PyEntity3DObject* self, void* closure);
    static int set_scale_y(PyEntity3DObject* self, PyObject* value, void* closure);
    static PyObject* get_scale_z(PyEntity3DObject* self, void* closure);
    static int set_scale_z(PyEntity3DObject* self, PyObject* value, void* closure);
    static PyObject* get_sprite_index(PyEntity3DObject* self, void* closure);
    static PyObject* get_material_cells(PyEntity3DObject* self, void* closure);
    static PyObject* py_set_material_cell(PyEntity3DObject* self, PyObject* args, PyObject* kwds);
    static PyObject* py_material_cell(PyEntity3DObject* self, PyObject* args, PyObject* kwds);
    static int set_sprite_index(PyEntity3DObject* self, PyObject* value, void* closure);
    static PyObject* get_auto_animate(PyEntity3DObject* self, void* closure);
    static int set_auto_animate(PyEntity3DObject* self, PyObject* value, void* closure);
    static PyObject* get_walk_clip(PyEntity3DObject* self, void* closure);
    static int set_walk_clip(PyEntity3DObject* self, PyObject* value, void* closure);
    static PyObject* get_idle_clip(PyEntity3DObject* self, void* closure);
    static int set_idle_clip(PyEntity3DObject* self, PyObject* value, void* closure);

    // Methods
    static PyObject* py_path_to(PyEntity3DObject* self, PyObject* args, PyObject* kwds);
    static PyObject* py_find_path(PyEntity3DObject* self, PyObject* args, PyObject* kwds);
    static PyObject* py_teleport(PyEntity3DObject* self, PyObject* args, PyObject* kwds);
    static PyObject* py_at(PyEntity3DObject* self, PyObject* args, PyObject* kwds);
    static PyObject* py_update_visibility(PyEntity3DObject* self, PyObject* args);
    static PyObject* py_animate(PyEntity3DObject* self, PyObject* args, PyObject* kwds);
    static PyObject* py_follow_path(PyEntity3DObject* self, PyObject* args, PyObject* kwds);
    static PyObject* py_clear_path(PyEntity3DObject* self, PyObject* args);
    static PyObject* get_move_speed(PyEntity3DObject* self, void* closure);
    static int set_move_speed(PyEntity3DObject* self, PyObject* value, void* closure);
    static PyObject* get_is_moving(PyEntity3DObject* self, void* closure);
    static PyObject* py_to_world(PyEntity3DObject* self, PyObject* args, PyObject* kwds);
    static PyObject* py_set_bone_pose(PyEntity3DObject* self, PyObject* args, PyObject* kwds);
    static PyObject* py_set_bone_poses(PyEntity3DObject* self, PyObject* args, PyObject* kwds);
    static PyObject* py_clear_bone_pose(PyEntity3DObject* self, PyObject* args, PyObject* kwds);
    static PyObject* py_get_bone_pose(PyEntity3DObject* self, PyObject* args, PyObject* kwds);

    static PyMethodDef methods[];
    static PyGetSetDef getsetters[];

private:
    // Grid position (logical game coordinates)
    int grid_x_ = 0;
    int grid_z_ = 0;
    int old_grid_x_ = -1;  // For cell registration tracking
    int old_grid_z_ = -1;

    // World position (render coordinates, smoothly interpolated)
    vec3 world_pos_;
    vec3 target_world_pos_;  // Animation target

    // Rotation (Y-axis, in degrees)
    float rotation_ = 0.0f;
    // Pitch / roll in degrees (#610): positive pitch = nose up, positive roll = right side down
    float pitch_ = 0.0f;
    float roll_ = 0.0f;

    // Scale
    vec3 scale_ = vec3(1.0f, 1.0f, 1.0f);

    // Appearance
    std::string name_;  // For find() lookup
    bool visible_ = true;
    bool unlit_ = false;  // #654
    float depth_bias_ = 0.0f;  // #737: glPolygonOffset(b, b) while this entity's model draws
    mcrf::Color color_ = mcrf::Color(255, 255, 255);  // White: a model draws in its own colours (#614)
    int sprite_index_ = -1;  // #742: -1 = no cell (None): the whole texture
    std::vector<MaterialCellEntry> material_cells_;   // #811, see MaterialCellEntry
    std::vector<int> material_cells_resolved_;        // #811: per material of model_, -1 none
    void resolveMaterialCells();
    /// #811: set (cell >= 0) or clear (-1) material `index`'s cell; model_ must be set
    void setResolvedMaterialCell(int index, int cell);
    std::shared_ptr<Model3D> model_;  // 3D model (null = draws nothing, #655)

    // Viewport (weak reference to avoid cycles); set only for a root (#653)
    std::weak_ptr<Viewport3D> viewport_;

    // Hierarchy (#653): the parent (weak: the parent owns the child), and the children,
    // shared with the `children` collection wrapper. Never push onto it by hand.
    std::weak_ptr<Entity3D> parent_;
    std::shared_ptr<std::vector<std::shared_ptr<Entity3D>>> children_ =
        std::make_shared<std::vector<std::shared_ptr<Entity3D>>>();

    // Visibility state per cell (lazy initialized)
    mutable std::vector<VoxelPointState> voxel_state_;
    mutable bool voxel_state_initialized_ = false;

    // Movement animation
    std::queue<std::pair<int, int>> move_queue_;
    bool is_animating_ = false;
    float move_progress_ = 0.0f;
    float move_speed_ = 0.2f;  // Seconds per one-cell step (#634)
    vec3 move_start_pos_;

    // Skeletal animation state
    std::string anim_clip_;                 // Current animation clip name
    float anim_time_ = 0.0f;                // Current time in animation
    float anim_speed_ = 1.0f;               // Playback speed multiplier
    bool anim_loop_ = true;                 // Loop animation
    bool anim_paused_ = false;              // Pause playback
    std::vector<mat4> bone_matrices_;       // Computed bone matrices for shader

    // Bone pose layer (#791): one entry per bone of model_ while any is set, else empty.
    struct BonePose {
        vec3 t = vec3(0, 0, 0);
        quat r;
        vec3 s = vec3(1, 1, 1);
        unsigned char mask = 0;   // BONE_T | BONE_R | BONE_S
    };
    std::vector<BonePose> bone_pose_;
    // Model-space bounds of the posed mesh (#791 culling): every bone matrix applied to the
    // rest bounds' corners, with the rest bounds. Valid while bone_matrices_ is not empty.
    vec3 posed_min_, posed_max_;
    AnimCompleteCallback on_anim_complete_; // Callback when animation ends

    // Auto-animate state
    bool auto_animate_ = true;              // Auto-play walk/idle based on movement
    std::string walk_clip_ = "walk";        // Clip to play when moving
    std::string idle_clip_ = "idle";        // Clip to play when stopped
    bool was_moving_ = false;               // Track movement state for auto-animate

    // Python callback for animation complete
    PyObject* py_anim_callback_ = nullptr;

    // Helper to initialize voxel state
    void initVoxelState() const;

    // Helper to update world position from grid position
    void updateWorldPosFromGrid();

    // Process next move in queue
    void processNextMove();

};

} // namespace mcrf

// =============================================================================
// Python type definition
// =============================================================================

typedef struct PyEntity3DObject {
    PyObject_HEAD
    std::shared_ptr<mcrf::Entity3D> data;
    PyObject* weakreflist;
} PyEntity3DObject;

// Forward declaration of methods array
extern PyMethodDef Entity3D_methods[];

namespace mcrfpydef {

inline PyTypeObject PyEntity3DType = {
    .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
    .tp_name = "mcrfpy.Entity3D",
    .tp_basicsize = sizeof(PyEntity3DObject),
    .tp_itemsize = 0,
    .tp_dealloc = (destructor)[](PyObject* self)
    {
        PyEntity3DObject* obj = (PyEntity3DObject*)self;
        PyObject_GC_UnTrack(self);
        if (obj->weakreflist != NULL) {
            PyObject_ClearWeakRefs(self);
        }
        obj->data.reset();
        Py_TYPE(self)->tp_free(self);
    },
    .tp_repr = (reprfunc)mcrf::Entity3D::repr,
    .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE | Py_TPFLAGS_HAVE_GC,
    .tp_doc = PyDoc_STR("Entity3D(pos: tuple[int, int] | None = None, viewport: Viewport3D | None = None, rotation: float = 0.0, scale: float | tuple[float, float, float] | None = None, visible: bool = True, color: Color | tuple[int, int, int] | tuple[int, int, int, int] | str | None = None, pitch: float = 0.0, roll: float = 0.0, unlit: bool = False, depth_bias: float = 0.0, model: Model3D | None = None, sprite_index: int | None = None)\n\n"
                        "A 3D game entity that exists on a Viewport3D's navigation grid.\n\n"
                        "Args:\n"
                        "    pos (tuple, optional): Grid position as (x, z). Default: (0, 0)\n\n"
                        "Keyword Args:\n"
                        "    viewport (Viewport3D): Attach to this viewport, as viewport.entities.append(entity) does. Default: None\n"
                        "    rotation (float): Y-axis rotation in degrees. Default: 0\n"
                        "    scale (float or tuple): Scale factor. Default: 1.0\n"
                        "    visible (bool): Visibility state. Default: True\n"
                        "    color (Color): Multiplies the model's vertex colours (white = unchanged). Default: white\n"
                        "    pitch (float): Nose-up tilt in degrees. Default: 0\n"
                        "    roll (float): Right-side-down tilt in degrees. Default: 0\n"
                        "    unlit (bool): Draw at full brightness, ignoring the light direction. Default: False\n"
                        "    depth_bias (float): Polygon offset for decals; negative draws toward the camera. Default: 0\n"
                        "    model (Model3D): What it draws, e.g. Model3D.cube(1.0). With none it draws nothing itself (its children still draw). Default: None\n"
                        "    sprite_index (int | None): Cell of the model's texture drawn; None draws the whole texture (#742). Default: None\n\n"
                        "Attributes:\n"
                        "    pos (tuple[int, int]): Grid position (x, z) - setting triggers movement\n"
                        "    grid_pos (tuple): Same as pos (read-only)\n"
                        "    world_pos (tuple): Current coordinates (x, y, z) (read-only); parent-relative for a child\n"
                        "    rotation (float): Yaw, rotation about the Y axis in degrees. 0 faces +Z; positive turns toward +X\n"
                        "    pitch (float): Nose-up tilt in degrees (about the entity's own X axis), applied after roll, before yaw\n"
                        "    roll (float): Right-side-down tilt in degrees (about the entity's own Z axis), applied first\n"
                        "    scale (float): Scale factor; reads back the X scale, set with a number or (x, y, z) tuple\n"
                        "    visible (bool): Visibility state\n"
                        "    color (Color): Entity render color\n"
                        "    unlit (bool): Full brightness, no directional light term (#654)\n"
                        "    depth_bias (float): Slope-scaled depth offset of this entity's model (#737)\n"
                        "    sprite_index (int | None): Cell of the model's texture drawn, a flipbook frame; None = whole texture (#742)\n"
                        "    material_cells (dict, read-only): Per-material cells set by set_material_cell() (#811)\n"
                        "    viewport (Viewport3D): The viewport it draws in, the root ancestor's for a child (read-only)\n"
                        "    children (EntityCollection3D): Child entities, placed relative to this one (read-only)\n"
                        "    parent (Entity3D | None): The entity whose children hold this one (read-only)\n\n"
                        "A skinned model's bones are posed per entity: set_bone_pose(), set_bone_poses() (bulk, buffers),\n"
                        "clear_bone_pose(), get_bone_pose(), and animate('bone[NAME].rotation', ...). Each component set\n"
                        "replaces it over the playing clip (or the rest pose); rotations are quaternions (x, y, z, w).\n\n"
                        "A child's world_x/y/z, rotation, pitch, roll and scale are relative to its parent: its world\n"
                        "matrix is the parent's times its own T * R(yaw, pitch, roll) * S. A child is not in\n"
                        "viewport.entities and has no grid position; to_world() gives where it is."),
    // #441: only what this wrapper exclusively owns (see mcrf::owns_exclusively).
    .tp_traverse = [](PyObject* self, visitproc visit, void* arg) -> int {
        auto& d = ((PyEntity3DObject*)self)->data;
        if (!d || !mcrf::owns_exclusively(d.use_count(), d->identity_pin.holds(self) ? 1 : 0)) return 0;
        return d->traverseOwned(visit, arg);
    },
    .tp_clear = [](PyObject* self) -> int {
        auto& d = ((PyEntity3DObject*)self)->data;
        if (d && mcrf::owns_exclusively(d.use_count(), d->identity_pin.holds(self) ? 1 : 0)) d->clearOwned();
        return 0;
    },
    .tp_methods = mcrf::Entity3D::methods,
    .tp_getset = mcrf::Entity3D::getsetters,
    .tp_init = (initproc)mcrf::Entity3D::init,
    .tp_new = [](PyTypeObject* type, PyObject* args, PyObject* kwds) -> PyObject*
    {
        PyEntity3DObject* self = (PyEntity3DObject*)type->tp_alloc(type, 0);
        if (self) {
            self->data = std::make_shared<mcrf::Entity3D>();
            self->weakreflist = nullptr;
        }
        return (PyObject*)self;
    }
};

} // namespace mcrfpydef
