// Viewport3D.h - 3D rendering viewport for McRogueFace
// A UIDrawable that renders a 3D scene to an FBO and displays it

#pragma once

#include "Common.h"
#include "Python.h"
#include "structmember.h"
#include "UIDrawable.h"
#include "render/Texture.h"   // #755
#include "UIBase.h"
#include "PyDrawable.h"
#include "Math3D.h"
#include "Camera3D.h"
#include "VoxelPoint.h"
#include "NavSource.h"
#include <memory>
#include <limits>
#include <optional>
#include <vector>
#include <list>
#include <algorithm>
#include <mutex>
#include <libtcod.h>

// Forward declaration
namespace mcrf {
class Entity3D;
}

namespace mcrf {

// Forward declarations
class Viewport3D;
class Shader3D;
class MeshLayer;
}
#include "MeshLayer.h"
namespace mcrf {
class Billboard;
class VoxelGrid;

} // namespace mcrf

// Python object struct
typedef struct {
    PyObject_HEAD
    std::shared_ptr<mcrf::Viewport3D> data;
    PyObject* weakreflist;
} PyViewport3DObject;

namespace mcrf {

// =============================================================================
// Viewport3D - 3D rendering viewport as a UIDrawable
// Renders 3D content to an FBO, then blits to screen at display size
// =============================================================================

class Viewport3D : public UIDrawable, public NavSource {
public:
    Viewport3D();
    Viewport3D(float x, float y, float width, float height);
    ~Viewport3D();

    // UIDrawable interface
    void render(mcrf::Vector2f offset, mcrf::render::RenderContext& ctx) override final;
    PyObjectsEnum derived_type() override final;
    // Geometry (#692): no rotation or origin is exposed, so localToParent() is translate(pos)
    mcrf::FloatRect localBounds() const override { return mcrf::FloatRect(0.f, 0.f, size_.x, size_.y); }
    mcrf::FloatRect layoutBounds() const override;
    int traverseOwned(visitproc visit, void* arg) override;  // #441
    void clearOwned() override;
    void move(float dx, float dy) override;
    void resize(float w, float h) override;

    // Size (screen display size)
    void setSize(float width, float height);
    float getWidth() const { return size_.x; }
    float getHeight() const { return size_.y; }

    // Internal resolution (PS1 style: render at low res, upscale)
    void setInternalResolution(int width, int height);
    int getInternalWidth() const { return internalWidth_; }
    int getInternalHeight() const { return internalHeight_; }

    // Camera access
    Camera3D& getCamera() { return camera_; }
    const Camera3D& getCamera() const { return camera_; }

    // Camera convenience methods (exposed to Python)
    void setCameraPosition(const vec3& pos) { camera_.setPosition(pos); }
    void setCameraTarget(const vec3& target) { camera_.setTarget(target); }
    vec3 getCameraPosition() const { return camera_.getPosition(); }
    vec3 getCameraTarget() const { return camera_.getTarget(); }

    // Place the camera on a circle around the current target (#657). `angleDegrees` is a yaw as
    // Entity3D's: 0 puts the camera at -Z of the target (behind something facing +Z), positive
    // swings it toward -X (behind something turned toward +X). The target is left unchanged.
    void orbitCamera(float angleDegrees, float distance, float height);

    /// Convert screen coordinates to world position via ray casting
    /// @param screenX X position relative to viewport
    /// @param screenY Y position relative to viewport
    /// @param yPlane Y value of the horizontal plane to intersect (default: 0)
    /// @return World position on the given Y plane, or nullopt if the ray misses it (#642)
    std::optional<vec3> screenToWorld(float screenX, float screenY, float yPlane = 0.0f);

    /// Position camera to follow an entity
    /// @param entity Entity to follow
    /// @param distance Distance behind entity
    /// @param height Height above entity
    /// @param smoothing Interpolation factor (0-1, where 1 = instant)
    void followEntity(std::shared_ptr<Entity3D> entity, float distance, float height, float smoothing = 1.0f);

    // =========================================================================
    // Mesh Layer Management
    // =========================================================================

    // #645: layers are shared objects (a Python MeshLayer can exist detached). A
    // layer is in at most one viewport; joinLayer()/removeLayer() are the only ways
    // in and out, and keep the layer's weak back-reference in step.

    /// Attach `layer` to `vp` (2D Grid.add_layer semantics): a no-op if it already is
    /// one of vp's layers; a named layer evicts a different layer of the same name.
    /// The caller has checked that the layer is not attached to another viewport.
    static void joinLayer(const std::shared_ptr<Viewport3D>& vp,
                          const std::shared_ptr<MeshLayer>& layer);

    /// Get a layer by name (an empty name never matches)
    /// @return Pointer to layer, or nullptr if not found
    std::shared_ptr<MeshLayer> getLayer(const std::string& name);

    /// Detach a layer. A no-op for a layer that is not one of this viewport's.
    void removeLayer(const std::shared_ptr<MeshLayer>& layer);

    /// Get all layers (read-only, insertion order; drawing sorts by z_index)
    const std::vector<std::shared_ptr<MeshLayer>>& getLayers() const { return meshLayers_; }
    const MeshLayerStats& getMeshStats() const { return meshStats_; }

    // =========================================================================
    // Navigation Grid (VoxelPoint System)
    // =========================================================================

    /// Set navigation grid dimensions
    /// @param width Grid width (X axis)
    /// @param depth Grid depth (Z axis)
    void setGridSize(int width, int depth);

    /// Get grid dimensions
    int getGridWidth() const { return gridWidth_; }
    int getGridDepth() const { return gridDepth_; }

    /// Access a VoxelPoint at grid coordinates
    /// @throws std::out_of_range if coordinates are invalid
    VoxelPoint& at(int x, int z);
    const VoxelPoint& at(int x, int z) const;

    /// Check if coordinates are within grid bounds
    bool isValidCell(int x, int z) const;

    /// Set cell size (world units per grid cell)
    void setCellSize(float size) { cellSize_ = size; }
    float getCellSize() const { return cellSize_; }

    /// Synchronize all cells to libtcod TCODMap
    void syncToTCOD();

    /// Synchronize a single cell to TCODMap
    void syncTCODCell(int x, int z);

    /// Apply heights from HeightMap to navigation grid
    /// @param hm HeightMap to read heights from
    /// @param yScale Scale factor for Y values
    void applyHeightmap(TCOD_heightmap_t* hm, float yScale);

    /// Set cell walkability by height threshold
    /// @param hm HeightMap to sample
    /// @param minHeight Minimum height for threshold
    /// @param maxHeight Maximum height for threshold
    /// @param walkable Walkability value to set for cells in range
    void applyThreshold(TCOD_heightmap_t* hm, float minHeight, float maxHeight, bool walkable);

    /// Calculate slope costs and mark steep cells unwalkable
    /// @param maxSlope Maximum height difference before marking unwalkable
    /// @param costMultiplier Cost increase per unit slope
    /// @return false (and nothing changed, *badCost set) when a resulting cost is out of
    /// range: every cost is 0 or within [NAV_COST_MIN, NAV_COST_MAX] (#670)
    bool setSlopeCost(float maxSlope, float costMultiplier, float* badCost = nullptr);

    // #659: the nav grid is a NavSource, so GridData's A* / Dijkstra run on it
    // unchanged, with cell (x, z) as (x, y). #636: a cell's step cost is its
    // VoxelPoint::cost (set by set_slope_cost and voxel material path_cost);
    // unwalkable cells, and cells with cost <= 0, are impassable.
    int navWidth() const override { return gridWidth_; }
    int navHeight() const override { return gridDepth_; }
    // The one passability rule: walkable and a cost above 0 (a cost-0 cell is impassable
    // to A*, Dijkstra and the greedy steps beyond a Dijkstra field alike).
    bool navWalkable(int x, int z) const override {
        const VoxelPoint& vp = navGrid_[z * gridWidth_ + x];
        return vp.walkable && vp.cost > 0.0f;
    }
    bool navUniformCost() const override { return false; }
    float navCost(int x, int z) const override {
        return navWalkable(x, z) ? navGrid_[z * gridWidth_ + x].cost : 0.0f;
    }

    /// A libtcod A* path over the nav grid with its step costs (caller deletes it).
    TCOD_path_t newCostPath(float diagonalCost) const;

    /// Find path using A* pathfinding over the step costs, diagonal cost 1.41
    /// (Entity3D::path_to). @return (x, z) cells after the start, or empty if no path
    std::vector<std::pair<int, int>> findPath(int startX, int startZ, int endX, int endZ);

    /// Compute field of view from a position, as GridData::computeFOV; read it with isInFOV.
    /// An origin outside the grid does nothing.
    void computeFOV(int originX, int originZ, int radius, bool lightWalls = true,
                    TCOD_fov_algorithm_t algo = FOV_BASIC);

    /// Check if a cell is in current FOV (after computeFOV call)
    bool isInFOV(int x, int z) const;

    /// Get TCODMap pointer (for advanced usage)
    TCODMap* getTCODMap() const { return tcodMap_; }

    // =========================================================================
    // Entity3D Management
    // =========================================================================

    /// Get the entity list (for EntityCollection3D)
    std::shared_ptr<std::vector<std::shared_ptr<Entity3D>>> getEntities() { return entities_; }

    /// Last rendered frame's entity frustum-culling counts (#656): (entities bounds-tested,
    /// entities culled). A test diagnostic: no pixel test can tell culling from rasterization,
    /// so the counts are what a culling test asserts on. Billboard culling is not counted.
    std::pair<size_t, size_t> lastCullStats() const { return {cullConsidered_, cullCulled_}; }

    /// #430: cache key for this viewport's EntityCollection3D wrapper (`vp.entities`).
    /// The collection has no C++ object of its own, so its identity lives here;
    /// unregistered in ~Viewport3D.
    uint64_t entities_serial = 0;

    /// Advance this viewport's entities (walks and skeletal animation, children included) by
    /// dt seconds of simulation time. May run Python (on_anim_complete).
    void updateEntities(float dt);

    /// #634: advance the entities of every live viewport, drawn or not, in a scene or not (as
    /// AnimationManager advances every animation). Called once per frame by GameEngine's
    /// doFrame() and runSimFrame(), next to the animations, with the same dt; drawing never
    /// advances entity time. Stops when a callback asked to exit (#557/#569).
    static void updateAll(float dt);

    /// Render all entities
    void renderEntities(const mat4& view, const mat4& proj);

    // =========================================================================
    // Billboard Management
    // =========================================================================

    /// Get the billboard list
    std::shared_ptr<std::vector<std::shared_ptr<Billboard>>> getBillboards() { return billboards_; }

    /// Add a billboard
    void addBillboard(std::shared_ptr<Billboard> bb);

    /// Remove a billboard by pointer
    void removeBillboard(Billboard* bb);

    /// Clear all billboards
    void clearBillboards();

    /// Get billboard count
    size_t getBillboardCount() const { return billboards_ ? billboards_->size() : 0; }

    /// Render all billboards
    void renderBillboards(const mat4& view, const mat4& proj);

    // =========================================================================
    // VoxelGrid Layer Management (Milestone 10)
    // =========================================================================

    /// Add a voxel layer to the viewport
    /// @param grid The VoxelGrid to add
    /// @param zIndex Render order (lower = rendered first, behind higher values)
    void addVoxelLayer(std::shared_ptr<VoxelGrid> grid, int zIndex = 0);

    /// Remove a voxel layer from the viewport
    /// @param grid The VoxelGrid to remove
    /// @return true if the layer was found and removed
    bool removeVoxelLayer(std::shared_ptr<VoxelGrid> grid);

    /// Get all voxel layers (read-only)
    const std::vector<std::pair<std::shared_ptr<VoxelGrid>, int>>& getVoxelLayers() const { return voxelLayers_; }

    /// Get number of voxel layers
    size_t getVoxelLayerCount() const { return voxelLayers_.size(); }

    /// Render all voxel layers
    void renderVoxelLayers(const mat4& view, const mat4& proj);

    // =========================================================================
    // Voxel-to-Nav Projection (Milestone 12)
    // =========================================================================

    /// Project a single voxel grid to the navigation grid
    /// @param grid The voxel grid to project
    /// @param headroom Required air voxels above floor for walkability
    /// @param reference World Y: each column's floor is its highest standing surface at or
    ///        below it (#670, VoxelGrid::projectColumn); +infinity (default) = no limit
    void projectVoxelToNav(std::shared_ptr<VoxelGrid> grid, int headroom = 2,
                           double reference = std::numeric_limits<double>::infinity());

    /// Project all voxel layers to the navigation grid
    /// @param headroom Required air voxels above floor for walkability
    /// @param reference World Y, as projectVoxelToNav's: the same storey limit for every layer (#693)
    void projectAllVoxelsToNav(int headroom = 2,
                               double reference = std::numeric_limits<double>::infinity());

    /// Clear nav cells in a voxel grid's footprint (before re-projection)
    /// @param grid The voxel grid whose footprint to clear
    void clearVoxelNavRegion(std::shared_ptr<VoxelGrid> grid);

    // Background color
    void setBackgroundColor(const mcrf::Color& color) { bgColor_ = color; }
    mcrf::Color getBackgroundColor() const { return bgColor_; }

    // PS1 effect settings
    void setVertexSnapEnabled(bool enable) { vertexSnapEnabled_ = enable; }
    bool isVertexSnapEnabled() const { return vertexSnapEnabled_; }

    void setAffineMappingEnabled(bool enable) { affineMappingEnabled_ = enable; }
    bool isAffineMappingEnabled() const { return affineMappingEnabled_; }

    void setDitheringEnabled(bool enable) { ditheringEnabled_ = enable; }
    bool isDitheringEnabled() const { return ditheringEnabled_; }

    void setFogEnabled(bool enable) { fogEnabled_ = enable; }
    bool isFogEnabled() const { return fogEnabled_; }
    void setFogColor(const mcrf::Color& color);
    mcrf::Color getFogColor() const;
    void setFogRange(float nearDist, float farDist);
    float getFogNear() const { return fogNear_; }
    float getFogFar() const { return fogFar_; }

    // Lighting (#586): one directional light plus ambient, applied by every 3D pass
    /// Direction the light travels, normalised here. Returns false (and changes nothing)
    /// for a zero or non-finite vector.
    bool setLightDirection(const vec3& dir);
    vec3 getLightDirection() const { return lightDir_; }
    void setLightColor(const mcrf::Color& color);
    mcrf::Color getLightColor() const;
    void setAmbientColor(const mcrf::Color& color);
    mcrf::Color getAmbientColor() const;

    // Animation property system
    bool setProperty(const std::string& name, float value) override;
    bool setProperty(const std::string& name, const mcrf::Color& value) override;
    bool setProperty(const std::string& name, const mcrf::Vector2f& value) override;

    bool getProperty(const std::string& name, float& value) const override;
    bool getProperty(const std::string& name, mcrf::Color& value) const override;
    bool getProperty(const std::string& name, mcrf::Vector2f& value) const override;

    bool hasProperty(const std::string& name) const override;
    // Where an animation ends must be a value assigning would accept (#607, #609): fov in
    // (0, 180), 0 < near_clip < far_clip, fog_near < fog_far (against the other end's
    // current value). Raises ValueError.
    bool checkFloatTarget(const std::string& name, float final_value) const override;
    unsigned sharedProperties() const override {
        return SHARED_POSITION | SHARED_SIZE | SHARED_OPACITY | SHARED_Z_INDEX;
    }

    // Python API
    static PyGetSetDef getsetters[];
    static PyObject* repr(PyViewport3DObject* self);
    static int init(PyViewport3DObject* self, PyObject* args, PyObject* kwds);

private:
    // Display size (screen coordinates)
    mcrf::Vector2f size_;

    // Internal render target dimensions (PS1 was 320x240)
    int internalWidth_ = 320;
    int internalHeight_ = 240;

    // FBO for render-to-texture; its colour attachment is blitTexture_ (#612)
    unsigned int fbo_ = 0;
    unsigned int depthRenderbuffer_ = 0;

    // Camera
    Camera3D camera_;

    // Background color
    mcrf::Color bgColor_ = mcrf::Color(25, 25, 50);

    // PS1 effect flags
    bool vertexSnapEnabled_ = true;
    bool affineMappingEnabled_ = true;
    bool ditheringEnabled_ = true;
    bool fogEnabled_ = true;

    // Fog parameters
    vec3 fogColor_ = vec3(0.5f, 0.5f, 0.6f);
    float fogNear_ = 10.0f;
    float fogFar_ = 100.0f;

    // Lighting (#586). Linear 0-1 colours; the defaults are the values the shaders were
    // hard-coded to before, kept as floats (0.3 has no exact 8-bit Color) so default frames
    // are unchanged.
    vec3 lightDir_ = vec3(0.5f, -0.7f, 0.5f).normalized();
    vec3 lightColor_ = vec3(1.0f, 1.0f, 1.0f);
    vec3 ambientColor_ = vec3(0.3f, 0.3f, 0.3f);

    // #585: a render that cannot happen (no GL, no framebuffer) is reported once, as an
    // exception (print_callback_error), never drawn as a placeholder.
    bool renderFailureReported_ = false;
    void reportRenderFailure(const char* message);

    // Mesh layers for terrain, static geometry
    std::vector<std::shared_ptr<MeshLayer>> meshLayers_;

    // Navigation grid (VoxelPoint system)
    std::vector<VoxelPoint> navGrid_;
    int gridWidth_ = 0;
    int gridDepth_ = 0;
    float cellSize_ = 1.0f;
    TCODMap* tcodMap_ = nullptr;
    mutable std::mutex fovMutex_;

    // Entity3D storage
    std::shared_ptr<std::vector<std::shared_ptr<Entity3D>>> entities_;

    // Billboard storage
    std::shared_ptr<std::vector<std::shared_ptr<Billboard>>> billboards_;
    // #641: scratch list of (squared camera distance, billboard) reused each frame so the
    // visible billboards can draw back to front without reordering billboards_.
    std::vector<std::pair<float, Billboard*>> billboardDrawOrder_;
    // #763: scratch list of (squared camera distance, index into the frame's entity draws)
    // for the translucent entities, drawn back to front after the opaque ones.
    std::vector<std::pair<float, size_t>> entityDrawOrder_;

    // Last frame's entity frustum-culling counts, for lastCullStats() (#656).
    size_t cullConsidered_ = 0;
    size_t cullCulled_ = 0;

    // Voxel layer storage (Milestone 10)
    // Pairs of (VoxelGrid, z_index) for render ordering
    std::vector<std::pair<std::shared_ptr<VoxelGrid>, int>> voxelLayers_;

    // Shader for PS1-style rendering
    std::unique_ptr<Shader3D> shader_;
    std::unique_ptr<Shader3D> skinnedShader_;  // For skeletal animation

    // The FBO's colour attachment, drawn as a sprite: the 3D frame never leaves the GPU (#612).
    // #755: a device texture with a BottomLeft origin (GL rows run bottom-up), so the device
    // turns its texture coordinates; the engine samples it top-left like any other.
    mcrf::render::Texture blitTexture_;

    // Initialize/cleanup FBO
    void initFBO();
    void cleanupFBO();

    // Initialize shader
    void initShader();

    // Render 3D content to FBO
    void render3DContent();

    // Render all mesh layers
    void renderMeshLayers();
    MeshLayerStats meshStats_;  // terrain chunk stats of the last mesh-layer pass (#618)

    // Bind `shader` and set every uniform the PS1 shaders read (camera, PS1 effects, lighting,
    // fog) plus the untextured defaults (u_has_texture off, identity UV mapping). Every render
    // pass starts with this, so no pass depends on what an earlier pass or frame left (#608).
    void beginPass(Shader3D& shader, const mat4& view, const mat4& proj);

    // Blit FBO to screen
    void blitToScreen(mcrf::Vector2f offset, mcrf::render::RenderContext& ctx);
};

/// #659: a nav cell (x, z) from a Python object, as 2D reads a grid cell: an Entity3D in
/// `vp` (its cell), or a Vector / 2-sequence. Sets an error naming arg_name on failure.
bool extractNavCell(Viewport3D* vp, PyObject* obj, int* x, int* z, const char* arg_name);

} // namespace mcrf

// Forward declaration of methods array
extern PyMethodDef Viewport3D_methods[];

namespace mcrfpydef {

inline PyTypeObject PyViewport3DType = {
    .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
    .tp_name = "mcrfpy.Viewport3D",
    .tp_basicsize = sizeof(PyViewport3DObject),
    .tp_itemsize = 0,
    .tp_dealloc = (destructor)[](PyObject* self)
    {
        PyViewport3DObject* obj = (PyViewport3DObject*)self;
        PyObject_GC_UnTrack(self);
        if (obj->weakreflist != NULL) {
            PyObject_ClearWeakRefs(self);
        }
        // Only unregister callbacks if we're the last owner (#251)
        if (obj->data && obj->data.use_count() <= 1) {
            obj->data->click_unregister();
            obj->data->on_enter_unregister();
            obj->data->on_exit_unregister();
            obj->data->on_move_unregister();
            obj->data->on_scroll_unregister();
            obj->data->focus_hooks_unregister();
        }
        obj->data.reset();
        Py_TYPE(self)->tp_free(self);
    },
    .tp_repr = (reprfunc)mcrf::Viewport3D::repr,
    .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE | Py_TPFLAGS_HAVE_GC,
    .tp_doc = PyDoc_STR("Viewport3D(pos: tuple[float, float] | Vector | None = None, size: tuple[float, float] | Vector | None = None, render_resolution: tuple[int, int] | None = None, fov: float = 60.0, camera_pos: tuple[float, float, float] | None = None, camera_target: tuple[float, float, float] | None = None, bg_color: Color | tuple[int, int, int] | tuple[int, int, int, int] | str | None = None, enable_vertex_snap: bool = True, enable_affine: bool = True, enable_dither: bool = True, enable_fog: bool = True, fog_color: Color | tuple[int, int, int] | tuple[int, int, int, int] | str | None = None, fog_near: float = 10.0, fog_far: float = 100.0, near_clip: float = 0.1, far_clip: float = 100.0, visible: bool = True, z_index: int = 0, name: str = \"\", light_dir: tuple[float, float, float] | None = None, light_color: Color | tuple[int, int, int] | tuple[int, int, int, int] | str | None = None, ambient_color: Color | tuple[int, int, int] | tuple[int, int, int, int] | str | None = None)\n\n"
                        "A 3D rendering viewport that displays a 3D scene as a UI element.\n\n"
                        "Rendering it needs OpenGL, initialised when it is first drawn; like all\n"
                        "rendering (#451) that needs a display, also under --headless (use\n"
                        "xvfb-run). If GL cannot be initialised, the first draw raises\n"
                        "RuntimeError (as a callback error, #569) instead of drawing anything (#585).\n\n"
                        "Args:\n"
                        "    pos (tuple, optional): Position as (x, y) tuple or Vector. Default: (0, 0)\n"
                        "    size (tuple, optional): Display size as (width, height) tuple or Vector. Default: (320, 240)\n\n"
                        "Keyword Args:\n"
                        "    render_resolution (tuple): Internal render resolution (width, height). Default: (320, 240)\n"
                        "    fov (float): Camera field of view in degrees. Default: 60\n"
                        "    near_clip (float): Camera near clip distance, > 0 and < far_clip. Default: 0.1\n"
                        "    far_clip (float): Camera far clip distance, > near_clip. Default: 100\n"
                        "    camera_pos (tuple): Camera position (x, y, z). Default: (0, 0, 5)\n"
                        "    camera_target (tuple): Camera look-at point (x, y, z). Default: (0, 0, 0)\n"
                        "    bg_color (Color): Background clear color. Default: (25, 25, 50)\n"
                        "    enable_vertex_snap (bool): PS1-style vertex snapping. Default: True\n"
                        "    enable_affine (bool): PS1-style affine texture mapping. Default: True\n"
                        "    enable_dither (bool): PS1-style color dithering. Default: True\n"
                        "    enable_fog (bool): Distance fog. Default: True\n"
                        "    fog_color (Color): Fog color. Default: (127, 127, 153)\n"
                        "    fog_near (float): Fog start distance. Default: 10\n"
                        "    fog_far (float): Fog end distance. Default: 100\n"
                        "    light_dir (tuple): Direction the light travels (x, y, z), normalised. Default: (0.5, -0.7, 0.5) normalised\n"
                        "    light_color (Color): Directional light colour. Default: (255, 255, 255)\n"
                        "    ambient_color (Color): Ambient light colour. Default: 0.3 grey, reads as (77, 77, 77)\n"),
    // #441: only what this wrapper exclusively owns (UIDrawable::traverseWrapper).
    .tp_traverse = [](PyObject* self, visitproc visit, void* arg) -> int {
        return UIDrawable::traverseWrapper(self, ((PyViewport3DObject*)self)->data, visit, arg);
    },
    .tp_clear = [](PyObject* self) -> int {
        return UIDrawable::clearWrapper(self, ((PyViewport3DObject*)self)->data);
    },
    .tp_methods = Viewport3D_methods,
    .tp_getset = mcrf::Viewport3D::getsetters,
    .tp_base = &mcrfpydef::PyDrawableType,
    .tp_init = (initproc)mcrf::Viewport3D::init,
    .tp_new = [](PyTypeObject* type, PyObject* args, PyObject* kwds) -> PyObject*
    {
        PyViewport3DObject* self = (PyViewport3DObject*)type->tp_alloc(type, 0);
        if (self) {
            self->data = std::make_shared<mcrf::Viewport3D>();
            self->weakreflist = nullptr;
        }
        return (PyObject*)self;
    }
};

} // namespace mcrfpydef
