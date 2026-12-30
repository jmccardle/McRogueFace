// Viewport3D.cpp - 3D rendering viewport implementation

#include "Viewport3D.h"
#include <atomic>
#include <limits>
#include "Capability.h"
#include <sstream>
#include <stdexcept>
#include "PyWrap.h"
#include "Shader3D.h"
#include "MeshLayer.h"
#include "PyMeshLayer.h"
#include "Entity3D.h"
#include "EntityCollection3D.h"
#include "Billboard.h"
#include "Model3D.h"
#include "VoxelGrid.h"
#include "PyVoxelGrid.h"
#include "../platform/GLContext.h"
#include "PyVector.h"
#include "PyColor.h"
#include "PyPositionHelper.h"
#include "McRFPy_Doc.h"
#include "PythonObjectCache.h"
#include "McRFPy_API.h"
#include "GameEngine.h"
#include "PyHeightMap.h"
#include "UIGridPathfinding.h"
#include "PyFOV.h"
#include <set>
#include <cstring>
#include <cmath>
#include <algorithm>

#include "GL.h"   // the GL header, and MCRF_HAS_GL (#731)

namespace mcrf {

// =============================================================================
// Construction / Destruction
// =============================================================================

namespace {
// #634: every live viewport, in construction order (updateAll walks them deterministically).
// Never destroyed: a viewport released during static destruction must still find it.
std::vector<Viewport3D*>& liveViewports() {
    static auto* live = new std::vector<Viewport3D*>();
    return *live;
}
} // namespace

Viewport3D::Viewport3D()
    : size_(320.0f, 240.0f)
    , entities_(std::make_shared<std::vector<std::shared_ptr<Entity3D>>>())
    , billboards_(std::make_shared<std::vector<std::shared_ptr<Billboard>>>())
{
    liveViewports().push_back(this);
    position = mcrf::Vector2f(0, 0);
    camera_.setAspect(size_.x / size_.y);
}

Viewport3D::Viewport3D(float x, float y, float width, float height)
    : size_(width, height)
    , entities_(std::make_shared<std::vector<std::shared_ptr<Entity3D>>>())
    , billboards_(std::make_shared<std::vector<std::shared_ptr<Billboard>>>())
{
    liveViewports().push_back(this);
    position = mcrf::Vector2f(x, y);
    camera_.setAspect(size_.x / size_.y);
}

Viewport3D::~Viewport3D() {
    auto& live = liveViewports();
    live.erase(std::remove(live.begin(), live.end(), this), live.end());
    if (entities_serial != 0) mcrf::unregister_wrapper(entities_serial);

    // #436: entities that outlive their viewport are detached, which also releases
    // their identity pins. The list still owns each entity during the loop, so a
    // released pin can't free an entity out from under us.
    if (entities_) {
        for (auto& e : *entities_) {
            if (e) e->setViewport(nullptr);
        }
    }

    cleanupFBO();

    // Voxel vertex buffers belong to their VoxelGrid (#619): nothing to free here.

    if (tcodMap_) {
        delete tcodMap_;
        tcodMap_ = nullptr;
    }
}

// =============================================================================
// UIDrawable Interface
// =============================================================================

void Viewport3D::render(mcrf::Vector2f offset, mcrf::render::RenderContext& ctx) {
    if (!visible) return;

#ifdef MCRF_HAS_GL
    // Every raw GL call -- GL initialisation and the one-time FBO/shader/geometry setup
    // included, which bind textures, buffers and framebuffers -- runs in ctx.runNative(), on
    // the current target's GL context with the backend's own state saved and restored around
    // it (#755, #583: the device re-establishes its state after the native work).
    // #585: GL is initialised on first need, on the context of the target being drawn
    // (headless that context exists only once a frame is drawn, #451): the backend calls
    // gl::initGL() in runNative (#731). When it could not, the viewport fails loudly; it never
    // draws a stand-in.
    bool gl_ready = true;
    ctx.runNative([&] {
        if (!gl::isGLReady()) {
            gl_ready = false;
            return;
        }
        if (fbo_ == 0) initFBO();
        if (!shader_) initShader();
        if (fbo_ != 0) render3DContent();
    });
    if (!gl_ready) {
        reportRenderFailure("Viewport3D cannot render: OpenGL could not be initialised "
                            "(no GL functions could be loaded on the render context)");
        return;
    }

    if (fbo_ == 0 || !blitTexture_) {
        reportRenderFailure("Viewport3D cannot render: its framebuffer could not be created");
        return;
    }

    // Blit FBO to the target (a device draw, so after the native work)
    blitToScreen(offset, ctx);

    // A caching ancestor (Frame clip_children/cache_subtree) re-renders its children only
    // while its render_dirty is set. The 3D picture can change every frame without any
    // setter running -- entity animations advance inside render3DContent, a shared Model3D
    // or a VoxelGrid can be edited through objects that do not know this viewport -- so a
    // visible viewport re-arms its ancestors each time it draws instead of tracking every
    // mutation. The cost: a cached subtree holding a visible Viewport3D re-renders every
    // frame (UIFrame clears its flag before drawing children, so this mark survives).
    markContentDirty();
#endif
}

void Viewport3D::reportRenderFailure(const char* message) {
    // Once per viewport: in --continue-after-exceptions mode it would otherwise print every
    // frame. With exit_on_exception (the default) this fails the run (#569).
    if (renderFailureReported_) return;
    renderFailureReported_ = true;
    PyErr_SetString(PyExc_RuntimeError, message);
    mcrf::print_callback_error("Viewport3D render");
}

PyObjectsEnum Viewport3D::derived_type() {
    return PyObjectsEnum::UIVIEWPORT3D;
}

mcrf::FloatRect Viewport3D::layoutBounds() const {
    return mcrf::FloatRect(position.x, position.y, size_.x, size_.y);
}

void Viewport3D::move(float dx, float dy) {
    position.x += dx;
    position.y += dy;
}

void Viewport3D::resize(float w, float h) {
    size_.x = w;
    size_.y = h;
    camera_.setAspect(size_.x / size_.y);
}

// =============================================================================
// Size and Resolution
// =============================================================================

void Viewport3D::setSize(float width, float height) {
    size_.x = width;
    size_.y = height;
    camera_.setAspect(size_.x / size_.y);
}

void Viewport3D::setInternalResolution(int width, int height) {
    if (width != internalWidth_ || height != internalHeight_) {
        internalWidth_ = width;
        internalHeight_ = height;
        cleanupFBO();  // Force recreation on next render
    }
}

// =============================================================================
// Fog Settings
// =============================================================================

void Viewport3D::setFogColor(const mcrf::Color& color) {
    fogColor_ = vec3(color.r / 255.0f, color.g / 255.0f, color.b / 255.0f);
}

mcrf::Color Viewport3D::getFogColor() const {
    return mcrf::Color(
        static_cast<std::uint8_t>(fogColor_.x * 255),
        static_cast<std::uint8_t>(fogColor_.y * 255),
        static_cast<std::uint8_t>(fogColor_.z * 255)
    );
}

// =============================================================================
// Lighting (#586)
// =============================================================================

bool Viewport3D::setLightDirection(const vec3& dir) {
    // Normalise in double: a tiny but nonzero direction is still a direction.
    double x = dir.x, y = dir.y, z = dir.z;
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) return false;
    double len = std::sqrt(x * x + y * y + z * z);
    if (!(len > 0.0) || !std::isfinite(len)) {
        // Squares can underflow to 0 or overflow to inf: rescale by the largest component
        double m = std::max({std::fabs(x), std::fabs(y), std::fabs(z)});
        if (!(m > 0.0)) return false;
        x /= m; y /= m; z /= m;
        len = std::sqrt(x * x + y * y + z * z);
    }
    lightDir_ = vec3(static_cast<float>(x / len), static_cast<float>(y / len),
                     static_cast<float>(z / len));
    return true;
}

static vec3 colorToLinear(const mcrf::Color& c) {
    return vec3(c.r / 255.0f, c.g / 255.0f, c.b / 255.0f);
}

static mcrf::Color linearToColor(const vec3& v) {
    auto ch = [](float f) {
        return static_cast<std::uint8_t>(std::lround(std::min(std::max(f, 0.0f), 1.0f) * 255.0f));
    };
    return mcrf::Color(ch(v.x), ch(v.y), ch(v.z));
}

void Viewport3D::setLightColor(const mcrf::Color& color) { lightColor_ = colorToLinear(color); }
mcrf::Color Viewport3D::getLightColor() const { return linearToColor(lightColor_); }
void Viewport3D::setAmbientColor(const mcrf::Color& color) { ambientColor_ = colorToLinear(color); }
mcrf::Color Viewport3D::getAmbientColor() const { return linearToColor(ambientColor_); }

void Viewport3D::setFogRange(float nearDist, float farDist) {
    fogNear_ = nearDist;
    fogFar_ = farDist;
}

// =============================================================================
// Camera Helpers
// =============================================================================

void Viewport3D::orbitCamera(float angleDegrees, float distance, float height) {
    // Same placement as followEntity() for an entity whose yaw is angleDegrees: behind it, `height`
    // above the target (#657). The target stays where it is.
    const float a = radians(angleDegrees);
    const vec3 target = camera_.getTarget();
    camera_.setPosition(vec3(target.x - std::sin(a) * distance,
                             target.y + height,
                             target.z - std::cos(a) * distance));
}

std::optional<vec3> Viewport3D::screenToWorld(float screenX, float screenY, float yPlane) {
    // Convert screen coordinates to normalized device coordinates (-1 to 1)
    // screenX/Y are relative to the viewport position
    float ndcX = (2.0f * screenX / size_.x) - 1.0f;
    float ndcY = 1.0f - (2.0f * screenY / size_.y);  // Flip Y for OpenGL

    // Get inverse matrices
    mat4 proj = camera_.getProjectionMatrix();
    mat4 view = camera_.getViewMatrix();
    mat4 invProj = proj.inverse();
    mat4 invView = view.inverse();

    // Unproject near plane point to get ray direction
    vec4 rayClip(ndcX, ndcY, -1.0f, 1.0f);
    vec4 rayEye = invProj * rayClip;
    rayEye = vec4(rayEye.x, rayEye.y, -1.0f, 0.0f);  // Direction in eye space

    vec4 rayWorld4 = invView * rayEye;
    vec3 rayDir = vec3(rayWorld4.x, rayWorld4.y, rayWorld4.z).normalized();
    vec3 rayOrigin = camera_.getPosition();

    // Intersect with Y=yPlane horizontal plane
    // This is a simplification - for hilly terrain, you'd want ray-marching
    if (std::abs(rayDir.y) > 0.0001f) {
        float t = (yPlane - rayOrigin.y) / rayDir.y;
        if (t > 0) {
            return rayOrigin + rayDir * t;
        }
    }

    // Ray parallel to the plane or pointing away from it
    return std::nullopt;
}

void Viewport3D::followEntity(std::shared_ptr<Entity3D> entity, float distance, float height, float smoothing) {
    if (!entity) return;

    // Get entity's world position (#653: through its ancestors, for a child)
    const mat4 world = entity->getWorldMatrix();
    vec3 entityPos = world.transformPoint(vec3(0.0f, 0.0f, 0.0f));

    // Heading: a root's yaw. A child's `rotation` is relative to its parent (#653), so its
    // heading is where its +Z axis points in the world, projected onto the ground. Pitched
    // straight up or down, +Z has no ground component; the heading it pitched from is then
    // its up axis, reversed when nose-up (the limit of the projection as the pitch nears 90).
    float entityRotation = radians(entity->getRotation());
    if (entity->isChild()) {
        const vec3 fwd(world.at(2, 0), world.at(2, 1), world.at(2, 2));
        const vec3 up(world.at(1, 0), world.at(1, 1), world.at(1, 2));
        float hx = fwd.x, hz = fwd.z;
        if (hx * hx + hz * hz <= 1e-8f * (fwd.x * fwd.x + fwd.y * fwd.y + fwd.z * fwd.z)) {
            const float s = fwd.y > 0.0f ? -1.0f : 1.0f;
            hx = s * up.x;
            hz = s * up.z;
        }
        entityRotation = std::atan2(hx, hz);
    }
    float camX = entityPos.x - std::sin(entityRotation) * distance;
    float camZ = entityPos.z - std::cos(entityRotation) * distance;
    float camY = entityPos.y + height;

    vec3 desiredPos(camX, camY, camZ);
    vec3 currentPos = camera_.getPosition();

    // Smooth interpolation (smoothing is 0-1, where 1 = instant)
    if (smoothing >= 1.0f) {
        camera_.setPosition(desiredPos);
    } else {
        vec3 newPos = vec3::lerp(currentPos, desiredPos, smoothing);
        camera_.setPosition(newPos);
    }

    // Look at entity (slightly above ground)
    camera_.setTarget(vec3(entityPos.x, entityPos.y + 0.5f, entityPos.z));
}

// =============================================================================
// Mesh Layer Management
// =============================================================================

void Viewport3D::joinLayer(const std::shared_ptr<Viewport3D>& vp,
                           const std::shared_ptr<MeshLayer>& layer) {
    if (layer->isAttachedTo(vp.get())) return;  // already one of vp's layers
    if (!layer->getName().empty()) {
        auto existing = vp->getLayer(layer->getName());
        if (existing && existing != layer) vp->removeLayer(existing);
    }
    vp->meshLayers_.push_back(layer);
    layer->setViewport(vp);
}

std::shared_ptr<MeshLayer> Viewport3D::getLayer(const std::string& name) {
    if (name.empty()) return nullptr;
    for (auto& layer : meshLayers_) {
        if (layer->getName() == name) {
            return layer;
        }
    }
    return nullptr;
}

void Viewport3D::removeLayer(const std::shared_ptr<MeshLayer>& layer) {
    auto it = std::find(meshLayers_.begin(), meshLayers_.end(), layer);
    if (it == meshLayers_.end()) return;  // not ours: another viewport's layer keeps its link
    meshLayers_.erase(it);
    if (layer->isAttachedTo(this)) layer->clearViewport();
}

// =============================================================================
// Navigation Grid (VoxelPoint System)
// =============================================================================

void Viewport3D::setGridSize(int width, int depth) {
    if (width <= 0 || depth <= 0) {
        throw std::invalid_argument("Grid dimensions must be positive");
    }

    gridWidth_ = width;
    gridDepth_ = depth;

    // #560: every entity's seen/discovered memory is indexed by this grid's width
    if (entities_) {
        for (auto& e : *entities_) e->invalidateVoxelState();
    }

    // Resize and initialize grid
    navGrid_.resize(width * depth);
    for (int z = 0; z < depth; z++) {
        for (int x = 0; x < width; x++) {
            int idx = z * width + x;
            navGrid_[idx] = VoxelPoint(x, z, this);
        }
    }

    // Create/recreate TCODMap
    if (tcodMap_) {
        delete tcodMap_;
    }
    tcodMap_ = new TCODMap(width, depth);

    // Sync initial state
    syncToTCOD();
}

VoxelPoint& Viewport3D::at(int x, int z) {
    if (!isValidCell(x, z)) {
        throw std::out_of_range("Grid coordinates out of range");
    }
    return navGrid_[z * gridWidth_ + x];
}

const VoxelPoint& Viewport3D::at(int x, int z) const {
    if (!isValidCell(x, z)) {
        throw std::out_of_range("Grid coordinates out of range");
    }
    return navGrid_[z * gridWidth_ + x];
}

bool Viewport3D::isValidCell(int x, int z) const {
    return x >= 0 && x < gridWidth_ && z >= 0 && z < gridDepth_;
}

void Viewport3D::syncToTCOD() {
    if (!tcodMap_) return;

    for (int z = 0; z < gridDepth_; z++) {
        for (int x = 0; x < gridWidth_; x++) {
            const VoxelPoint& vp = at(x, z);
            tcodMap_->setProperties(x, z, vp.transparent, vp.walkable);
        }
    }
}

void Viewport3D::syncTCODCell(int x, int z) {
    if (!tcodMap_ || !isValidCell(x, z)) return;

    const VoxelPoint& vp = at(x, z);
    tcodMap_->setProperties(x, z, vp.transparent, vp.walkable);
}

// #638: a map that does not fit the grid is refused, never resized or skipped. The
// message names both sizes and the fix (the #625 style).
static void requireGridSize(const TCOD_heightmap_t* hm, int gridWidth, int gridDepth) {
    if (hm->w == gridWidth && hm->h == gridDepth) return;
    std::ostringstream ss;
    ss << "heightmap is " << hm->w << "x" << hm->h << " but the grid is " << gridWidth << "x"
       << gridDepth << "; set grid_size first, or copy it into a " << gridWidth << "x" << gridDepth
       << " map with copy_from(..., pos=)";
    throw std::invalid_argument(ss.str());
}

void Viewport3D::applyHeightmap(TCOD_heightmap_t* hm, float yScale) {
    if (!hm) throw std::invalid_argument("heightmap has no data");

    // A grid that was never sized (0x0) takes the map's size; any other grid must match.
    if (gridWidth_ == 0 && gridDepth_ == 0) {
        setGridSize(hm->w, hm->h);
    }
    requireGridSize(hm, gridWidth_, gridDepth_);

    // Apply heights
    for (int z = 0; z < gridDepth_; z++) {
        for (int x = 0; x < gridWidth_; x++) {
            int idx = z * hm->w + x;
            navGrid_[z * gridWidth_ + x].height = hm->values[idx] * yScale;
        }
    }
}

void Viewport3D::applyThreshold(TCOD_heightmap_t* hm, float minHeight, float maxHeight, bool walkable) {
    if (!hm) throw std::invalid_argument("heightmap has no data");

    // A grid that was never sized (0x0) takes the map's size; any other grid must match.
    // Same rule as applyHeightmap: both ways of creating the initial grid are valid.
    if (gridWidth_ == 0 && gridDepth_ == 0) {
        setGridSize(hm->w, hm->h);
    }
    requireGridSize(hm, gridWidth_, gridDepth_);

    for (int z = 0; z < gridDepth_; z++) {
        for (int x = 0; x < gridWidth_; x++) {
            int idx = z * hm->w + x;
            float h = hm->values[idx];
            if (h >= minHeight && h <= maxHeight) {
                navGrid_[z * gridWidth_ + x].walkable = walkable;
            }
        }
    }

    syncToTCOD();
}

bool Viewport3D::setSlopeCost(float maxSlope, float costMultiplier, float* badCost) {
    if (gridWidth_ < 2 || gridDepth_ < 2) return true;

    // Neighbor offsets (4-directional)
    const int dx[] = {-1, 1, 0, 0};
    const int dz[] = {0, 0, -1, 1};

    // Two passes over the same arithmetic: check every cost first, so a cost out of
    // range (#670) changes nothing.
    for (int pass = 0; pass < 2; pass++)
    for (int z = 0; z < gridDepth_; z++) {
        for (int x = 0; x < gridWidth_; x++) {
            VoxelPoint& vp = navGrid_[z * gridWidth_ + x];
            float maxNeighborDiff = 0.0f;

            // Check all neighbors
            for (int i = 0; i < 4; i++) {
                int nx = x + dx[i];
                int nz = z + dz[i];
                if (isValidCell(nx, nz)) {
                    float diff = std::abs(vp.height - at(nx, nz).height);
                    maxNeighborDiff = std::max(maxNeighborDiff, diff);
                }
            }

            // Mark unwalkable if too steep, otherwise set cost
            if (maxNeighborDiff > maxSlope) {
                if (pass == 1) vp.walkable = false;
            } else {
                const float cost = 1.0f + maxNeighborDiff * costMultiplier;
                if (pass == 0 && !navCostInRange(cost)) {
                    if (badCost) *badCost = cost;
                    return false;
                }
                if (pass == 1) vp.cost = cost;
            }
        }
    }

    syncToTCOD();
    return true;
}

TCOD_path_t Viewport3D::newCostPath(float diagonalCost) const {
    if (gridWidth_ <= 0 || gridDepth_ <= 0) return nullptr;
    // #636: step costs come from the cells (navCost), not the walkable-only TCOD map.
    return TCOD_path_new_using_function(gridWidth_, gridDepth_, &NavSource::tcodStepCost,
                                        const_cast<NavSource*>(static_cast<const NavSource*>(this)),
                                        diagonalCost);
}

std::vector<std::pair<int, int>> Viewport3D::findPath(int startX, int startZ, int endX, int endZ) {
    std::vector<std::pair<int, int>> result;

    if (!isValidCell(startX, startZ) || !isValidCell(endX, endZ)) {
        return result;
    }

    TCOD_path_t path = newCostPath(1.41f);
    if (!path) return result;
    const float scale = navHeuristicScale();  // #670: admissible over sub-1 costs
    if (scale != 1.0f) TCOD_path_set_heuristic(path, nullptr, scale);
    if (TCOD_path_compute(path, startX, startZ, endX, endZ)) {
        const int size = TCOD_path_size(path);
        result.reserve(size);
        for (int i = 0; i < size; i++) {
            int x, z;
            TCOD_path_get(path, i, &x, &z);
            result.push_back({x, z});
        }
    }
    TCOD_path_delete(path);
    return result;
}

void Viewport3D::computeFOV(int originX, int originZ, int radius, bool lightWalls,
                            TCOD_fov_algorithm_t algo) {
    if (!tcodMap_ || !isValidCell(originX, originZ)) {
        return;
    }

    // Thread-safe FOV computation
    std::lock_guard<std::mutex> lock(fovMutex_);

    // Ensure TCOD is synced
    syncToTCOD();

    tcodMap_->computeFov(originX, originZ, radius, lightWalls, algo);
}

bool Viewport3D::isInFOV(int x, int z) const {
    if (!tcodMap_ || !isValidCell(x, z)) {
        return false;
    }

    std::lock_guard<std::mutex> lock(fovMutex_);
    return tcodMap_->isInFov(x, z);
}

// =============================================================================
// Entity3D Management
// =============================================================================

namespace {
// #653: update an entity and its subtree. Walks copies of the child lists: an update can run
// Python (on_anim_complete) that edits them.
void updateEntityTree(const std::shared_ptr<Entity3D>& entity, float dt) {
    entity->update(dt);
    auto kids = entity->getChildren();
    if (!kids || kids->empty()) return;
    const std::vector<std::shared_ptr<Entity3D>> snapshot = *kids;
    for (const auto& child : snapshot) {
        if (McRFPy_API::exitPending()) return;  // #557/#569: a callback asked to stop the frame
        if (child) updateEntityTree(child, dt);
    }
}

struct EntityDraw {
    Entity3D* entity;
    mat4 world;
};

// #794: since #655 a model-less entity is an invisible group node, right for a parent and
// almost always a mistake for a leaf. The first one the entity pass draws (visible, with no
// model and no children, inside the frustum: it is tested by its origin) is reported once per
// process, not per entity. It is a stderr warning (mcrf::warnOnceAbout, as #742's draw-time
// reports), not a Python warning: the pass runs no Python ("the lists own the entities" below),
// and a warnings hook could raise or edit the lists mid-pass. Never raises: an empty group is a
// legitimate transient state. After it fires, the cost per entity is one relaxed atomic load.
std::atomic<bool> g_warnedEmptyEntity{false};

void warnEmptyEntity(Entity3D& entity, const mat4& world) {
    if (g_warnedEmptyEntity.load(std::memory_order_relaxed)) return;
    auto kids = entity.getChildren();
    if (entity.getModel() || (kids && !kids->empty())) return;
    g_warnedEmptyEntity.store(true, std::memory_order_relaxed);
    std::ostringstream msg;
    msg << "an Entity3D with no model and no children draws nothing";
    if (!entity.getName().empty()) msg << " (name \"" << entity.getName() << "\")";
    msg << " at world (" << world.at(3, 0) << ", " << world.at(3, 1) << ", " << world.at(3, 2)
        << "): give it a model, such as Model3D.cube(), or add children. Reported once; "
           "other such entities are not listed.";
    mcrf::warnOnceAbout("Entity3D.empty_leaf", msg.str());
}

// #653: collect the visible entities of a subtree with their world matrices (parent's world x
// the entity's local matrix, computed once per entity per frame). A hidden entity hides its
// subtree. Culling is per entity, by its own world-space bounds (#628): a parent outside the
// view does not take a child that reaches into it along.
void collectEntityDraws(const std::shared_ptr<Entity3D>& entity, const mat4* parentWorld,
                        const Frustum& frustum, std::vector<EntityDraw>& out,
                        size_t& considered, size_t& culled) {
    if (!entity->isVisible()) return;
    const mat4 world = parentWorld ? (*parentWorld) * entity->getModelMatrix()
                                   : entity->getModelMatrix();
    // The skeleton's pose (clip and bone pose, #791) before the bounds: a posed model may
    // reach past its rest bounds. Pure: it advances nothing (#634).
    entity->samplePose();
    const BoundingSphere bounds = entity->worldBounds(world);
    ++considered;
    if (frustum.containsSphere(bounds.center, bounds.radius)) {
        warnEmptyEntity(*entity, world);
        out.push_back({entity.get(), world});
    } else {
        ++culled;
    }
    auto kids = entity->getChildren();
    if (!kids) return;
    for (const auto& child : *kids) {
        if (child) collectEntityDraws(child, &world, frustum, out, considered, culled);
    }
}
} // namespace

void Viewport3D::updateEntities(float dt) {
    if (!entities_ || entities_->empty()) return;

    // A copy: an update can run Python that edits the list, or drops this viewport (nothing
    // below touches `this` after the copy; the subtree walk copies the same way)
    const std::vector<std::shared_ptr<Entity3D>> snapshot = *entities_;
    for (const auto& entity : snapshot) {
        if (McRFPy_API::exitPending()) return;  // #557/#569
        if (entity) updateEntityTree(entity, dt);
    }
}

void Viewport3D::updateAll(float dt) {
    if (!(dt > 0.0f)) return;
    // A copy: a callback can create or destroy viewports. One destroyed before its turn is
    // skipped (looked up again in the live list).
    const std::vector<Viewport3D*> snapshot = liveViewports();
    for (Viewport3D* vp : snapshot) {
        if (McRFPy_API::exitPending()) return;
        const auto& live = liveViewports();
        if (std::find(live.begin(), live.end(), vp) == live.end()) continue;
        vp->updateEntities(dt);
    }
}

void Viewport3D::renderEntities(const mat4& view, const mat4& proj) {
#ifdef MCRF_HAS_GL
    if (!entities_ || !shader_ || !shader_->isValid()) return;

    // Extract frustum for culling
    mat4 viewProj = proj * view;
    Frustum frustum;
    frustum.extractFromMatrix(viewProj);

    // Visible, unculled entities of every tree with their world matrices. Rendering runs no
    // Python, so the raw pointers stay valid for this function (the lists own the entities).
    std::vector<EntityDraw> draws;
    draws.reserve(entities_->size());
    size_t considered = 0, culled = 0;
    for (const auto& entity : *entities_) {
        if (entity) collectEntityDraws(entity, nullptr, frustum, draws, considered, culled);
    }
    cullConsidered_ = considered;
    cullCulled_ = culled;

    // #763: opaque entities first, then translucent ones (tint alpha < 255) back to front
    // with depth writes off, as billboards are drawn (#641). A translucent entity that wrote
    // depth, or that drew before what lies behind it, would hide it. Opaque: every static
    // entity, then every skinned one (one program each). Entities are untextured: beginPass
    // leaves u_has_texture off, whatever the previous frame's billboard pass set (#608).
    const bool skinnedOk = skinnedShader_ && skinnedShader_->isValid();
    auto isTranslucent = [](const EntityDraw& d) { return d.entity->getColor().a < 255; };
    auto isSkinned = [](const EntityDraw& d) {
        auto model = d.entity->getModel();
        return model && model->hasSkeleton();
    };

    beginPass(*shader_, view, proj);
    for (const auto& d : draws) {
        if (!isTranslucent(d) && !isSkinned(d)) {
            d.entity->render(d.world, view, proj, shader_->getProgram());
        }
    }
    shader_->unbind();

    if (skinnedOk) {
        beginPass(*skinnedShader_, view, proj);
        for (const auto& d : draws) {
            if (!isTranslucent(d) && isSkinned(d)) {
                d.entity->render(d.world, view, proj, skinnedShader_->getProgram());
            }
        }
        skinnedShader_->unbind();
    }

    // Translucent: farthest from the camera first, by the entity's world origin. Sorting is
    // per entity, not per face. stable_sort keeps tree order for equal distances, so
    // concentric shells (water inside glass, one centre) draw in the order the tree gives.
    const vec3 cameraPos = camera_.getPosition();
    entityDrawOrder_.clear();
    for (size_t i = 0; i < draws.size(); ++i) {
        const EntityDraw& d = draws[i];
        if (!isTranslucent(d) || !d.entity->getModel()) continue;
        if (isSkinned(d) && !skinnedOk) continue;  // as the opaque skinned pass
        const vec3 origin(d.world.at(3, 0), d.world.at(3, 1), d.world.at(3, 2));
        entityDrawOrder_.emplace_back((origin - cameraPos).lengthSquared(), i);
    }
    if (entityDrawOrder_.empty()) return;
    std::stable_sort(entityDrawOrder_.begin(), entityDrawOrder_.end(),
                     [](const auto& a, const auto& b) { return a.first > b.first; });

    // Blending is on for every 3D pass, "over" in the framebuffer's premultiplied
    // convention (gl::setup3DState). Depth test stays on: opaque geometry in front hides.
    glDepthMask(GL_FALSE);
    Shader3D* bound = nullptr;
    for (const auto& entry : entityDrawOrder_) {
        const EntityDraw& d = draws[entry.second];
        Shader3D* wanted = isSkinned(d) ? skinnedShader_.get() : shader_.get();
        if (wanted != bound) {
            if (bound) bound->unbind();
            beginPass(*wanted, view, proj);  // every uniform the entity pass relies on
            bound = wanted;
        }
        d.entity->render(d.world, view, proj, bound->getProgram());
    }
    bound->unbind();
    glDepthMask(GL_TRUE);
#endif
}

// =============================================================================
// Billboard Management
// =============================================================================

void Viewport3D::addBillboard(std::shared_ptr<Billboard> bb) {
    if (billboards_ && bb) {
        billboards_->push_back(bb);
    }
}

void Viewport3D::removeBillboard(Billboard* bb) {
    if (!billboards_ || !bb) return;
    auto it = std::find_if(billboards_->begin(), billboards_->end(),
                           [bb](const std::shared_ptr<Billboard>& p) { return p.get() == bb; });
    if (it != billboards_->end()) {
        billboards_->erase(it);
    }
}

void Viewport3D::clearBillboards() {
    if (billboards_) {
        billboards_->clear();
    }
}

void Viewport3D::renderBillboards(const mat4& view, const mat4& proj) {
#ifdef MCRF_HAS_GL
    if (!billboards_ || billboards_->empty() || !shader_ || !shader_->isValid()) return;

    // Extract frustum for culling
    mat4 viewProj = proj * view;
    Frustum frustum;
    frustum.extractFromMatrix(viewProj);

    // Billboard::render sets the texture state per billboard; the rest comes from here.
    beginPass(*shader_, view, proj);
    // Billboards are not directionally shaded: colour = texture * clamp(ambient + light, 0, 1)
    // * tint/opacity, so a billboard does not change brightness as the camera moves round it.
    shader_->setUniform("u_unlit", 1.0f);
    unsigned int shaderProgram = shader_->getProgram();
    vec3 cameraPos = camera_.getPosition();

    // Blending is on for every 3D pass, "over" in the framebuffer's premultiplied
    // convention (gl::setup3DState; see blitToScreen).

    // Disable depth write but keep depth test for proper ordering
    glDepthMask(GL_FALSE);

    // #641: with depth writes off, draw order is the only occlusion between billboards, so
    // draw back to front (farthest from the camera first). billboards_ itself keeps its
    // order (Python-visible); stable_sort keeps insertion order for equal distances.
    billboardDrawOrder_.clear();
    for (auto& billboard : *billboards_) {
        if (billboard && billboard->isVisible()) {
            // Frustum culling for billboards
            vec3 pos = billboard->getPosition();
            float boundingRadius = billboard->getScale() * 2.0f;  // Approximate

            if (!frustum.containsSphere(pos, boundingRadius)) {
                continue;  // Skip - outside frustum
            }

            billboardDrawOrder_.emplace_back((pos - cameraPos).lengthSquared(), billboard.get());
        }
    }
    std::stable_sort(billboardDrawOrder_.begin(), billboardDrawOrder_.end(),
                     [](const auto& a, const auto& b) { return a.first > b.first; });
    for (auto& entry : billboardDrawOrder_) {
        entry.second->render(shaderProgram, view, proj, cameraPos);
    }

    // Restore depth writing
    glDepthMask(GL_TRUE);

    shader_->unbind();
#endif
}

// =============================================================================
// FBO Management
// =============================================================================

void Viewport3D::initFBO() {
    if (fbo_ != 0) return;  // Already initialized

    // #612: the 3D pass renders straight into the texture the viewport draws, so the frame
    // never leaves the GPU (it used to be read back with glReadPixels, flipped on the CPU and
    // re-uploaded every frame). The FBO does not own the texture.
    // #755: a device texture; its origin is BottomLeft because GL rows run bottom-up, and the
    // device turns its texture coordinates when it is drawn.
    mcrf::render::TextureDesc desc;
    desc.size = mcrf::Vector2u(static_cast<unsigned>(internalWidth_), static_cast<unsigned>(internalHeight_));
    desc.filter = mcrf::render::Filter::Nearest;   // nearest-neighbour upscaling: the PS1 look
    desc.origin = mcrf::render::Origin::BottomLeft;
    mcrf::render::Texture texture;
    try {
        texture = mcrf::render::Texture::create(desc);
    } catch (const mcrf::render::DeviceError&) {
        return;  // render() reports it
    }
    fbo_ = gl::createFramebufferForTexture(texture.device().nativeTexture(texture.handle()),
                                           internalWidth_, internalHeight_, &depthRenderbuffer_);
    if (fbo_ != 0) blitTexture_ = std::move(texture);
}

void Viewport3D::cleanupFBO() {
    if (fbo_ != 0) {
        // colorTexture 0: the colour attachment is blitTexture_'s, released below.
        gl::deleteFramebuffer(fbo_, 0, depthRenderbuffer_);
        fbo_ = 0;
        depthRenderbuffer_ = 0;
    }
    blitTexture_.reset();
}

// =============================================================================
// Shader and Geometry Initialization
// =============================================================================

void Viewport3D::initShader() {
    shader_ = std::make_unique<Shader3D>();
    if (!shader_->loadPS1Shaders()) {
        shader_.reset();  // Shader loading failed
    }

    // Also create skinned shader for skeletal animation
    skinnedShader_ = std::make_unique<Shader3D>();
    if (!skinnedShader_->loadPS1SkinnedShaders()) {
        skinnedShader_.reset();  // Skinned shader loading failed
    }
}

// =============================================================================
// 3D Rendering
// =============================================================================

void Viewport3D::beginPass(Shader3D& shader, const mat4& view, const mat4& proj) {
#ifdef MCRF_HAS_GL
    shader.bind();

    shader.setUniform("u_view", view);
    shader.setUniform("u_projection", proj);

    // PS1 effect uniforms
    shader.setUniform("u_resolution", vec2(static_cast<float>(internalWidth_),
                                           static_cast<float>(internalHeight_)));
    shader.setUniform("u_enable_snap", vertexSnapEnabled_);
    shader.setUniform("u_enable_dither", ditheringEnabled_);

    // Lighting (#586): lit = vertex colour * (ambient + light_color * max(dot(n, -light_dir), 0))
    shader.setUniform("u_light_dir", lightDir_);
    shader.setUniform("u_light_color", lightColor_);
    shader.setUniform("u_ambient", ambientColor_);
    // Directionally shaded; the billboard pass switches this on (billboards are unlit by the
    // directional term: ambient + light colour only, whatever the camera position).
    shader.setUniform("u_unlit", 0.0f);

    // Fog (enable_fog off: no fog contribution at any distance)
    shader.setUniform("u_fog_on", fogEnabled_ ? 1.0f : 0.0f);
    // fog_far <= fog_near is a hard edge at fog_near: clear before it, full fog beyond. The
    // shader divides by (end - start), so give it the smallest range a float can hold there.
    float fogEnd = fogFar_ > fogNear_ ? fogFar_
                 : std::nextafter(fogNear_, std::numeric_limits<float>::infinity());
    shader.setUniform("u_fog_start", fogNear_);
    shader.setUniform("u_fog_end", fogEnd);
    shader.setUniform("u_fog_color", fogColor_);

    // PS1 affine texture mapping (enable_affine)
    shader.setUniform("u_affine", affineMappingEnabled_ ? 1.0f : 0.0f);

    // Untextured defaults; a textured draw (Billboard::render) sets and restores these.
    shader.setUniform("u_texture", 0);
    shader.setUniform("u_has_texture", false);
    shader.setUniform("u_uv_offset", vec2(0.0f, 0.0f));
    shader.setUniform("u_uv_scale", vec2(1.0f, 1.0f));
    shader.setUniform("u_uv_clamp", vec4(0.0f, 0.0f, 1.0f, 1.0f));
    shader.setUniform("u_uv_wrap", vec2(0.0f, 0.0f));   // clamp (#805)

    // No per-instance tint (#609); Model3D::render switches it on for a tinted draw.
    shader.setUniform("u_tint_on", 0.0f);
#endif
}

void Viewport3D::renderMeshLayers() {
    // #618: this viewport's terrain stats describe this pass only, also when it draws nothing.
    meshStats_.reset();
#ifdef MCRF_HAS_GL
    if (meshLayers_.empty() || !shader_ || !shader_->isValid()) {
        return;
    }

    // Sort layers by z_index (lower = rendered first)
    std::vector<MeshLayer*> sortedLayers;
    sortedLayers.reserve(meshLayers_.size());
    for (auto& layer : meshLayers_) {
        if (layer && layer->isVisible()) {
            sortedLayers.push_back(layer.get());
        }
    }
    std::stable_sort(sortedLayers.begin(), sortedLayers.end(),
              [](const MeshLayer* a, const MeshLayer* b) {
                  return a->getZIndex() < b->getZIndex();
              });

    // Same view and projection for all layers; no textures on terrain (vertex colors)
    mat4 view = camera_.getViewMatrix();
    mat4 projection = camera_.getProjectionMatrix();
    beginPass(*shader_, view, projection);

    // Render each layer
    unsigned int shaderProgram = shader_->getProgram();
    for (auto* layer : sortedLayers) {
        // Set model matrix for this layer
        setModelUniforms(shader_->getProgram(), layer->getModelMatrix());

        // Render the layer's geometry (terrain + mesh instances)
        layer->render(shaderProgram, layer->getModelMatrix(), view, projection, &meshStats_);
    }
    if (Resources::game) {
        auto& m = Resources::game->metrics;
        m.meshTerrainDraws += meshStats_.terrainDraws;
        m.meshChunksTotal += meshStats_.chunksTotal;
        m.meshChunksVisible += meshStats_.chunksVisible;
        m.meshChunksCulled += meshStats_.chunksCulled;
    }

    shader_->unbind();
#endif
}

// =============================================================================
// Voxel Layer Management (Milestone 10)
// =============================================================================

void Viewport3D::addVoxelLayer(std::shared_ptr<VoxelGrid> grid, int zIndex) {
    if (!grid) return;
    voxelLayers_.push_back({grid, zIndex});
}

bool Viewport3D::removeVoxelLayer(std::shared_ptr<VoxelGrid> grid) {
    if (!grid) return false;

    auto it = std::find_if(voxelLayers_.begin(), voxelLayers_.end(),
                           [&grid](const auto& pair) { return pair.first == grid; });

    if (it != voxelLayers_.end()) {
        voxelLayers_.erase(it);
        return true;
    }
    return false;
}

// =============================================================================
// Voxel-to-Nav Projection (Milestone 12)
// =============================================================================

void Viewport3D::clearVoxelNavRegion(std::shared_ptr<VoxelGrid> grid) {
    if (!grid || navGrid_.empty()) return;

    // Get voxel grid offset in world space
    vec3 offset = grid->getOffset();
    float cellSize = grid->cellSize();

    // Calculate nav grid cell offset from voxel grid offset
    int navOffsetX = static_cast<int>(std::floor(offset.x / cellSize_));
    int navOffsetZ = static_cast<int>(std::floor(offset.z / cellSize_));

    // Clear nav cells corresponding to voxel grid footprint
    for (int vz = 0; vz < grid->depth(); vz++) {
        for (int vx = 0; vx < grid->width(); vx++) {
            int navX = navOffsetX + vx;
            int navZ = navOffsetZ + vz;

            if (isValidCell(navX, navZ)) {
                VoxelPoint& cell = at(navX, navZ);
                cell.walkable = true;
                cell.transparent = true;
                cell.height = 0.0f;
                cell.cost = 1.0f;
            }
        }
    }

    // Sync to TCOD
    syncToTCOD();
}

void Viewport3D::projectVoxelToNav(std::shared_ptr<VoxelGrid> grid, int headroom, double reference) {
    if (!grid || navGrid_.empty()) return;

    // Get voxel grid offset in world space
    vec3 offset = grid->getOffset();
    float voxelCellSize = grid->cellSize();

    // Calculate nav grid cell offset from voxel grid offset
    // Assuming nav cell size matches voxel cell size for 1:1 mapping
    int navOffsetX = static_cast<int>(std::floor(offset.x / cellSize_));
    int navOffsetZ = static_cast<int>(std::floor(offset.z / cellSize_));

    // The highest voxel layer that may be a floor (#670): its top, in world Y (the grid's
    // offset included, as `cell.height` below), at or below the reference.
    const int maxFloorY = grid->floorLimit(reference, offset.y);

    // Project each column of the voxel grid to the navigation grid
    for (int vz = 0; vz < grid->depth(); vz++) {
        for (int vx = 0; vx < grid->width(); vx++) {
            int navX = navOffsetX + vx;
            int navZ = navOffsetZ + vz;

            if (!isValidCell(navX, navZ)) continue;

            // Get projection info from voxel column
            VoxelGrid::NavInfo navInfo = grid->projectColumn(vx, vz, headroom, maxFloorY);

            // Update nav cell
            VoxelPoint& cell = at(navX, navZ);
            cell.height = navInfo.height + offset.y;  // Add world Y offset
            cell.walkable = navInfo.walkable;
            cell.transparent = navInfo.transparent;
            cell.cost = navInfo.pathCost;

            // Sync this cell to TCOD
            syncTCODCell(navX, navZ);
        }
    }
}

void Viewport3D::projectAllVoxelsToNav(int headroom, double reference) {
    if (navGrid_.empty()) return;

    // First, reset all nav cells to default state
    for (auto& cell : navGrid_) {
        cell.walkable = true;
        cell.transparent = true;
        cell.height = 0.0f;
        cell.cost = 1.0f;
    }

    // Project each voxel layer in order (later layers overwrite earlier)
    // Sort by z_index so higher z_index layers take precedence
    std::vector<std::pair<std::shared_ptr<VoxelGrid>, int>> sortedLayers = voxelLayers_;
    std::stable_sort(sortedLayers.begin(), sortedLayers.end(),
              [](const auto& a, const auto& b) { return a.second < b.second; });

    for (const auto& pair : sortedLayers) {
        if (pair.first) {
            projectVoxelToNav(pair.first, headroom, reference);
        }
    }

    // Final sync to TCOD (redundant but ensures consistency)
    syncToTCOD();
}

void Viewport3D::renderVoxelLayers(const mat4& view, const mat4& proj) {
#ifdef MCRF_HAS_GL
    if (voxelLayers_.empty() || !shader_ || !shader_->isValid()) {
        return;
    }

    // Sort layers by z_index (lower = rendered first)
    std::vector<std::pair<VoxelGrid*, int>> sortedLayers;
    sortedLayers.reserve(voxelLayers_.size());
    for (auto& pair : voxelLayers_) {
        if (pair.first) {
            sortedLayers.push_back({pair.first.get(), pair.second});
        }
    }
    std::stable_sort(sortedLayers.begin(), sortedLayers.end(),
              [](const auto& a, const auto& b) { return a.second < b.second; });

    // No texture for voxels (use vertex colors)
    beginPass(*shader_, view, proj);

    // Render each voxel grid
    for (auto& pair : sortedLayers) {
        VoxelGrid* grid = pair.first;

        // Skip invisible grids
        if (!grid->isVisible()) continue;

        // #619: the grid owns its vertex buffer. syncGPU() re-meshes if dirty and uploads
        // only when the mesh changed since the last upload; an unchanged grid costs a bind.
        size_t vertexCount = 0;
        try {
            vertexCount = grid->syncGPU();
        } catch (const std::runtime_error& e) {
            // No buffer could be created: say so (once per viewport) instead of drawing
            // whatever is bound. The remaining grids would fail the same way.
            reportRenderFailure(e.what());
            break;
        } catch (const std::bad_alloc&) {
            // The grid's mesh needs more memory than there is (VoxelGrid::rebuildMesh left it
            // empty and will not retry until the grid is edited). Say so; the other grids draw.
            reportRenderFailure("VoxelGrid mesh needs more memory than is available; the grid is not drawn "
                                "(fewer exposed faces, or a smaller grid, would fit)");
            continue;
        }
        if (vertexCount == 0) continue;

        // Set model matrix for this grid
        setModelUniforms(shader_->getProgram(), grid->getModelMatrix());

        glBindVertexArray(grid->gpuVertexArray());
        VoxelUploadStats::gridsDrawn++;

        // Draw
        glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(vertexCount));

        glBindVertexArray(0);
    }

    shader_->unbind();
#endif
}

void Viewport3D::render3DContent() {
    // GL not available in current backend - skip 3D rendering
    if (!gl::isGLReady() || fbo_ == 0) {
        return;
    }

#ifdef MCRF_HAS_GL
    // Drawing never advances entity time (#634): updateAll() does, on the simulation clock.

    // Save GL state
    gl::pushState();

    // Bind FBO
    gl::bindFramebuffer(fbo_);

    // Set viewport to internal resolution
    glViewport(0, 0, internalWidth_, internalHeight_);

    // Clear with the background colour, premultiplied like everything in this framebuffer
    // (see blitToScreen)
    const float bgA = bgColor_.a / 255.0f;
    glClearColor(bgColor_.r / 255.0f * bgA, bgColor_.g / 255.0f * bgA,
                 bgColor_.b / 255.0f * bgA, bgA);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    // Set up 3D state
    gl::setup3DState();

    // No texture bound while drawing into the FBO: the last frame's blit left this viewport's
    // own colour texture bound on unit 0, and the shaders declare u_texture on unit 0 even
    // for untextured draws, which WebGL rejects as a framebuffer feedback loop (every draw
    // failed with GL_INVALID_OPERATION). Textured passes bind their texture themselves.
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);

    // Render mesh layers first (terrain, etc.) - sorted by z_index
    renderMeshLayers();

    // Render voxel layers (Milestone 10)
    mat4 view = camera_.getViewMatrix();
    mat4 projection = camera_.getProjectionMatrix();
    renderVoxelLayers(view, projection);

    // Render entities
    renderEntities(view, projection);

    // Render billboards (after opaque geometry for proper transparency)
    renderBillboards(view, projection);

    // Restore 2D state
    gl::restore2DState();

    // Restore GL state, the framebuffer binding included: the target being drawn may be an
    // FBO (a RenderTexture), so never "unbind" to 0 here (#606).
    gl::popState();
#endif
}

void Viewport3D::blitToScreen(mcrf::Vector2f offset, mcrf::render::RenderContext& ctx) {
    // #612: blitTexture_ IS the FBO's colour attachment (see initFBO): draw it, scaled from
    // render_resolution to the viewport's size, nearest-neighbour. A sprite draw through the
    // context (#755), so it goes to whatever the target is (the window, a screenshot's
    // offscreen texture, a clip_children/cache_subtree parent's texture); no raw GL here. The
    // texture's rows are bottom-up (Origin::BottomLeft): the device turns the coordinates.
    // A render::Sprite, not drawTexture(): its corners come from the scale, as the
    // sf::Sprite this replaced computed them, so the pixels are the same to the last bit.
    //
    // ALPHA CONVENTION: the framebuffer holds PREMULTIPLIED colour. The clear colour is
    // premultiplied, the fragment shader writes (rgb * a, a), and the only blending 3D pass
    // (billboards) blends with (ONE, ONE_MINUS_SRC_ALPHA). So the blit composites with
    // Blend::Premultiplied, and `opacity` scales colour and alpha alike with a sprite colour
    // of (o, o, o, o) -- the same contract as a Frame's cached texture (#562). Drawn into such
    // a cache it stores premultiplied colour, as that cache expects.
    mcrf::render::Sprite sprite;
    sprite.setTextureRect(mcrf::IntRect(0, 0, internalWidth_, internalHeight_));
    sprite.setPosition(position + offset);
    sprite.setScale(size_.x / internalWidth_, size_.y / internalHeight_);
    // UIDrawable opacity, premultiplied (see above)
    const auto o = static_cast<std::uint8_t>(255.0f * std::clamp(opacity, 0.0f, 1.0f));
    sprite.setColor(mcrf::Color(o, o, o, o));
    mcrf::render::Pipeline composite;
    composite.blend = mcrf::render::Blend::Premultiplied;
    sprite.draw(ctx, blitTexture_.handle(), composite);
}

// =============================================================================
// Animation Property System
// =============================================================================

// The shared names (x, y, pos, w, h, size, opacity, z_index) are handled by
// UIDrawable (#426); Viewport3D has no rotation/origin attributes.
bool Viewport3D::setProperty(const std::string& name, float value) {
    // The ends are checked by checkFloatTarget; an easing that overshoots (back, elastic)
    // passes through values outside the range, so those frames keep the last good value.
    if (name == "fov") {
        if (!(value > 0.0f && value < 180.0f)) return false;
        camera_.setFOV(value);
        return true;
    }
    if (name == "near_clip") {
        if (!(std::isfinite(value) && value > 0.0f && value < camera_.getFarClip())) return false;
        camera_.setClipPlanes(value, camera_.getFarClip());
        return true;
    }
    if (name == "far_clip") {
        if (!(std::isfinite(value) && value > camera_.getNearClip())) return false;
        camera_.setClipPlanes(camera_.getNearClip(), value);
        return true;
    }
    if (name == "fog_near") { if (!std::isfinite(value)) return false; fogNear_ = value; return true; }
    if (name == "fog_far") { if (!std::isfinite(value)) return false; fogFar_ = value; return true; }
    return UIDrawable::setProperty(name, value);
}

bool Viewport3D::setProperty(const std::string& name, const mcrf::Color& value) {
    if (name == "bg_color") { bgColor_ = value; return true; }
    if (name == "fog_color") { setFogColor(value); return true; }
    if (name == "light_color") { setLightColor(value); return true; }
    if (name == "ambient_color") { setAmbientColor(value); return true; }
    return UIDrawable::setProperty(name, value);
}

bool Viewport3D::setProperty(const std::string& name, const mcrf::Vector2f& value) {
    return UIDrawable::setProperty(name, value);
}

bool Viewport3D::getProperty(const std::string& name, float& value) const {
    if (name == "fov") { value = camera_.getFOV(); return true; }
    if (name == "near_clip") { value = camera_.getNearClip(); return true; }
    if (name == "far_clip") { value = camera_.getFarClip(); return true; }
    if (name == "fog_near") { value = fogNear_; return true; }
    if (name == "fog_far") { value = fogFar_; return true; }
    return UIDrawable::getProperty(name, value);
}

bool Viewport3D::getProperty(const std::string& name, mcrf::Color& value) const {
    if (name == "bg_color") { value = bgColor_; return true; }
    if (name == "fog_color") { value = getFogColor(); return true; }
    if (name == "light_color") { value = getLightColor(); return true; }
    if (name == "ambient_color") { value = getAmbientColor(); return true; }
    return UIDrawable::getProperty(name, value);
}

bool Viewport3D::getProperty(const std::string& name, mcrf::Vector2f& value) const {
    return UIDrawable::getProperty(name, value);
}

bool Viewport3D::hasProperty(const std::string& name) const {
    return name == "fov" || name == "near_clip" || name == "far_clip" || name == "fog_near" || name == "fog_far" ||
           name == "bg_color" || name == "fog_color" || name == "light_color" || name == "ambient_color" ||
           UIDrawable::hasProperty(name);
}

// =============================================================================
// Python API
// =============================================================================

// Use PyObjectType for UIBase.h macros
#define PyObjectType PyViewport3DObject

// Helper to get vec3 from Python tuple
static bool PyTuple_GetVec3(PyObject* tuple, mcrf::vec3& out) {
    if (!tuple || tuple == Py_None) return false;
    if (!PyTuple_Check(tuple) && !PyList_Check(tuple)) return false;

    Py_ssize_t size = PySequence_Size(tuple);
    if (size != 3) return false;

    // NULL when a list subclass's __len__ lies about its items (#560)
    PyObject* items3[3];
    for (int i = 0; i < 3; i++) {
        items3[i] = PySequence_GetItem(tuple, i);
        if (!items3[i]) {
            for (int k = 0; k < i; k++) Py_DECREF(items3[k]);
            return false;
        }
    }
    PyObject* x = items3[0];
    PyObject* y = items3[1];
    PyObject* z = items3[2];

    // mcrf::to_float: no leaked intermediate, and a failed conversion leaves its exception set (false
    // with an error pending means "the element was bad", false without one means "wrong shape")
    mcrf::vec3 tmp;
    bool ok = mcrf::to_float(x, tmp.x, "vector element") &&
              mcrf::to_float(y, tmp.y, "vector element") &&
              mcrf::to_float(z, tmp.z, "vector element");
    if (ok) out = tmp;

    Py_DECREF(x);
    Py_DECREF(y);
    Py_DECREF(z);
    return ok;
}

// Helper to create Python tuple from vec3
static PyObject* PyTuple_FromVec3(const mcrf::vec3& v) {
    return Py_BuildValue("(fff)", v.x, v.y, v.z);
}

// Position getters/setters
static PyObject* Viewport3D_get_pos(PyViewport3DObject* self, void* closure) {
    return PyVector(self->data->position).pyObject();
}

static int Viewport3D_set_pos(PyViewport3DObject* self, PyObject* value, void* closure) {
    mcrf::Vector2f pos;
    if (!mcrf::to_vector2f(value, pos, "pos")) return -1;
    self->data->assignPosition(pos);  // #426: shared with animation
    return 0;
}

static PyObject* Viewport3D_get_x(PyViewport3DObject* self, void* closure) {
    return PyFloat_FromDouble(self->data->position.x);
}

static int Viewport3D_set_x(PyViewport3DObject* self, PyObject* value, void* closure) {
    float v_ = 0.0f;
    if (!mcrf::to_float(value, v_, "x")) return -1;
    self->data->assignPosition({v_, self->data->position.y});
    return 0;
}

static PyObject* Viewport3D_get_y(PyViewport3DObject* self, void* closure) {
    return PyFloat_FromDouble(self->data->position.y);
}

static int Viewport3D_set_y(PyViewport3DObject* self, PyObject* value, void* closure) {
    float v_ = 0.0f;
    if (!mcrf::to_float(value, v_, "y")) return -1;
    self->data->assignPosition({self->data->position.x, v_});
    return 0;
}

// Size getters/setters
static PyObject* Viewport3D_get_w(PyViewport3DObject* self, void* closure) {
    return PyFloat_FromDouble(self->data->getWidth());
}

static int Viewport3D_set_w(PyViewport3DObject* self, PyObject* value, void* closure) {
    float v_ = 0.0f;
    if (!mcrf::to_float(value, v_, "w")) return -1;
    self->data->assignSize({v_, self->data->getHeight()});
    return 0;
}

static PyObject* Viewport3D_get_h(PyViewport3DObject* self, void* closure) {
    return PyFloat_FromDouble(self->data->getHeight());
}

static int Viewport3D_set_h(PyViewport3DObject* self, PyObject* value, void* closure) {
    float v_ = 0.0f;
    if (!mcrf::to_float(value, v_, "h")) return -1;
    self->data->assignSize({self->data->getWidth(), v_});
    return 0;
}

static PyObject* Viewport3D_get_size(PyViewport3DObject* self, void* closure) {
    return PyVector(mcrf::Vector2f(self->data->getWidth(), self->data->getHeight())).pyObject();
}

static int Viewport3D_set_size(PyViewport3DObject* self, PyObject* value, void* closure) {
    mcrf::Vector2f size;
    if (!mcrf::to_vector2f(value, size, "size")) return -1;
    self->data->assignSize(size);
    return 0;
}

// Render resolution
static PyObject* Viewport3D_get_render_resolution(PyViewport3DObject* self, void* closure) {
    return Py_BuildValue("(ii)", self->data->getInternalWidth(), self->data->getInternalHeight());
}

// The one conversion for render_resolution, shared by the setter and the constructor (#646):
// a 2-sequence of ints, each > 0.
static bool Viewport3D_to_render_resolution(PyObject* value, int& w, int& h) {
    if (!value || !(PyTuple_Check(value) || PyList_Check(value)) || PySequence_Size(value) != 2) {
        PyErr_SetString(PyExc_TypeError, "render_resolution must be (width, height)");
        return false;
    }
    PyObject* items[2];
    for (int i = 0; i < 2; i++) {
        items[i] = PySequence_GetItem(value, i);
        if (!items[i]) {
            if (i == 1) Py_DECREF(items[0]);
            return false;
        }
    }
    // Integers only (a float is not silently truncated): ints and __index__ objects
    int tmp[2];
    bool ok = true;
    for (int i = 0; ok && i < 2; i++) {
        if (!PyIndex_Check(items[i])) {
            PyErr_Format(PyExc_TypeError, "render_resolution %s must be an int",
                         i == 0 ? "width" : "height");
            ok = false;
        } else {
            ok = mcrf::to_int(items[i], tmp[i], i == 0 ? "render_resolution width" : "render_resolution height");
        }
    }
    Py_DECREF(items[0]);
    Py_DECREF(items[1]);
    if (!ok) return false;
    if (tmp[0] <= 0 || tmp[1] <= 0) {
        PyErr_Format(PyExc_ValueError, "render_resolution must be positive, got (%d, %d)", tmp[0], tmp[1]);
        return false;
    }
    w = tmp[0];
    h = tmp[1];
    return true;
}

static int Viewport3D_set_render_resolution(PyViewport3DObject* self, PyObject* value, void* closure) {
    int w, h;
    if (!Viewport3D_to_render_resolution(value, w, h)) return -1;
    self->data->setInternalResolution(w, h);
    return 0;
}

// camera_pos / camera_target: one conversion for setter and constructor (#646).
static bool Viewport3D_to_camera_vec3(PyObject* value, mcrf::vec3& out, const char* what) {
    if (!PyTuple_GetVec3(value, out)) {
        if (!PyErr_Occurred()) PyErr_Format(PyExc_TypeError, "%s must be (x, y, z)", what);
        return false;
    }
    return true;
}

// Camera position
static PyObject* Viewport3D_get_camera_pos(PyViewport3DObject* self, void* closure) {
    return PyTuple_FromVec3(self->data->getCameraPosition());
}

static int Viewport3D_set_camera_pos(PyViewport3DObject* self, PyObject* value, void* closure) {
    mcrf::vec3 pos;
    if (!Viewport3D_to_camera_vec3(value, pos, "camera_pos")) return -1;
    self->data->setCameraPosition(pos);
    return 0;
}

// Camera target
static PyObject* Viewport3D_get_camera_target(PyViewport3DObject* self, void* closure) {
    return PyTuple_FromVec3(self->data->getCameraTarget());
}

static int Viewport3D_set_camera_target(PyViewport3DObject* self, PyObject* value, void* closure) {
    mcrf::vec3 target;
    if (!Viewport3D_to_camera_vec3(value, target, "camera_target")) return -1;
    self->data->setCameraTarget(target);
    return 0;
}

// FOV
static PyObject* Viewport3D_get_fov(PyViewport3DObject* self, void* closure) {
    return PyFloat_FromDouble(self->data->getCamera().getFOV());
}

static int Viewport3D_set_fov(PyViewport3DObject* self, PyObject* value, void* closure) {
    float fov;
    if (!mcrf::to_float(value, fov, "fov")) return -1;
    if (!self->data->checkFloatTarget("fov", fov)) return -1;
    self->data->getCamera().setFOV(fov);
    return 0;
}

// Clip planes (#607): finite, 0 < near < far, always checked as a pair.
static bool Viewport3D_check_clip(float nearClip, float farClip) {
    if (!(nearClip > 0.0f)) {
        char buf[64];
        snprintf(buf, sizeof(buf), "near_clip must be > 0, got %g", (double)nearClip);
        PyErr_SetString(PyExc_ValueError, buf);
        return false;
    }
    if (!(nearClip < farClip)) {
        char buf[128];
        snprintf(buf, sizeof(buf), "near_clip (%g) must be less than far_clip (%g)",
                 (double)nearClip, (double)farClip);
        PyErr_SetString(PyExc_ValueError, buf);
        return false;
    }
    return true;
}

// fov: finite, strictly between 0 and 180 degrees (#609).
static bool Viewport3D_check_fov(float fov) {
    if (!(std::isfinite(fov) && fov > 0.0f && fov < 180.0f)) {
        PyErr_Format(PyExc_ValueError, "fov must be between 0 and 180 degrees (exclusive), got %R",
                     mcrf::PyRef(PyFloat_FromDouble(fov)).get());
        return false;
    }
    return true;
}

// Fog range: each end only has to be finite. The two are NOT checked against each other: they
// are set one at a time, so an ordering rule would make `vp.fog_near, vp.fog_far = 500, 600`
// fail or pass depending on which side of the old range the new one lies. fog_far <= fog_near is
// defined instead: a hard edge at fog_near (see beginPass).
static bool Viewport3D_check_fog(float fogNear, float fogFar) {
    if (!std::isfinite(fogNear) || !std::isfinite(fogFar)) {
        PyErr_SetString(PyExc_ValueError, "fog_near and fog_far must be finite");
        return false;
    }
    return true;
}

bool Viewport3D::checkFloatTarget(const std::string& name, float v) const {
    if (name == "fov") return Viewport3D_check_fov(v);
    if (name == "near_clip") return Viewport3D_check_clip(v, camera_.getFarClip());
    if (name == "far_clip") return Viewport3D_check_clip(camera_.getNearClip(), v);
    if (name == "fog_near") return Viewport3D_check_fog(v, fogFar_);
    if (name == "fog_far") return Viewport3D_check_fog(fogNear_, v);
    return UIDrawable::checkFloatTarget(name, v);
}

static PyObject* Viewport3D_get_near_clip(PyViewport3DObject* self, void* closure) {
    return PyFloat_FromDouble(self->data->getCamera().getNearClip());
}

static int Viewport3D_set_near_clip(PyViewport3DObject* self, PyObject* value, void* closure) {
    float n;
    if (!mcrf::to_float(value, n, "near_clip")) return -1;
    float f = self->data->getCamera().getFarClip();
    if (!Viewport3D_check_clip(n, f)) return -1;
    self->data->getCamera().setClipPlanes(n, f);
    return 0;
}

static PyObject* Viewport3D_get_far_clip(PyViewport3DObject* self, void* closure) {
    return PyFloat_FromDouble(self->data->getCamera().getFarClip());
}

static int Viewport3D_set_far_clip(PyViewport3DObject* self, PyObject* value, void* closure) {
    float f;
    if (!mcrf::to_float(value, f, "far_clip")) return -1;
    float n = self->data->getCamera().getNearClip();
    if (!Viewport3D_check_clip(n, f)) return -1;
    self->data->getCamera().setClipPlanes(n, f);
    return 0;
}

// Background color
static PyObject* Viewport3D_get_bg_color(PyViewport3DObject* self, void* closure) {
    return PyColor(self->data->getBackgroundColor()).pyObject();
}

static int Viewport3D_set_bg_color(PyViewport3DObject* self, PyObject* value, void* closure) {
    mcrf::Color color;
    if (!PyColor::to_color(value, color)) return -1;  // #450
    self->data->setBackgroundColor(color);
    return 0;
}

// PS1 effect toggles
static PyObject* Viewport3D_get_enable_vertex_snap(PyViewport3DObject* self, void* closure) {
    return PyBool_FromLong(self->data->isVertexSnapEnabled());
}

static int Viewport3D_set_enable_vertex_snap(PyViewport3DObject* self, PyObject* value, void* closure) {
    const int truth_ = PyObject_IsTrue(value);
    if (truth_ < 0) return -1;
    self->data->setVertexSnapEnabled(truth_ != 0);
    return 0;
}

static PyObject* Viewport3D_get_enable_affine(PyViewport3DObject* self, void* closure) {
    return PyBool_FromLong(self->data->isAffineMappingEnabled());
}

static int Viewport3D_set_enable_affine(PyViewport3DObject* self, PyObject* value, void* closure) {
    const int truth_ = PyObject_IsTrue(value);
    if (truth_ < 0) return -1;
    self->data->setAffineMappingEnabled(truth_ != 0);
    return 0;
}

static PyObject* Viewport3D_get_enable_dither(PyViewport3DObject* self, void* closure) {
    return PyBool_FromLong(self->data->isDitheringEnabled());
}

static int Viewport3D_set_enable_dither(PyViewport3DObject* self, PyObject* value, void* closure) {
    const int truth_ = PyObject_IsTrue(value);
    if (truth_ < 0) return -1;
    self->data->setDitheringEnabled(truth_ != 0);
    return 0;
}

// #618: terrain chunk statistics of this viewport's last render.
static PyObject* Viewport3D_get_terrain_stats(PyViewport3DObject* self, void* closure) {
    const MeshLayerStats& st = self->data->getMeshStats();
    return Py_BuildValue("{s:i,s:i,s:i,s:i}", "draws", st.terrainDraws, "chunks_total", st.chunksTotal,
                         "chunks_visible", st.chunksVisible, "chunks_culled", st.chunksCulled);
}

static PyObject* Viewport3D_get_enable_fog(PyViewport3DObject* self, void* closure) {
    return PyBool_FromLong(self->data->isFogEnabled());
}

static int Viewport3D_set_enable_fog(PyViewport3DObject* self, PyObject* value, void* closure) {
    const int truth_ = PyObject_IsTrue(value);
    if (truth_ < 0) return -1;
    self->data->setFogEnabled(truth_ != 0);
    return 0;
}

// Fog color
static PyObject* Viewport3D_get_fog_color(PyViewport3DObject* self, void* closure) {
    return PyColor(self->data->getFogColor()).pyObject();
}

static int Viewport3D_set_fog_color(PyViewport3DObject* self, PyObject* value, void* closure) {
    mcrf::Color color;
    if (!PyColor::to_color(value, color)) return -1;  // #450
    self->data->setFogColor(color);
    return 0;
}

// Lighting (#586)
static bool Viewport3D_apply_light_dir(Viewport3D& vp, PyObject* value) {
    mcrf::vec3 dir;
    if (!PyTuple_GetVec3(value, dir)) {
        if (!PyErr_Occurred()) PyErr_SetString(PyExc_TypeError, "light_dir must be (x, y, z)");
        return false;
    }
    if (!vp.setLightDirection(dir)) {
        PyErr_SetString(PyExc_ValueError, "light_dir must be a finite, nonzero (x, y, z) direction");
        return false;
    }
    return true;
}

static PyObject* Viewport3D_get_light_dir(PyViewport3DObject* self, void* closure) {
    mcrf::vec3 d = self->data->getLightDirection();
    return Py_BuildValue("(fff)", d.x, d.y, d.z);
}

static int Viewport3D_set_light_dir(PyViewport3DObject* self, PyObject* value, void* closure) {
    return Viewport3D_apply_light_dir(*self->data, value) ? 0 : -1;
}

static PyObject* Viewport3D_get_light_color(PyViewport3DObject* self, void* closure) {
    return PyColor(self->data->getLightColor()).pyObject();
}

static int Viewport3D_set_light_color(PyViewport3DObject* self, PyObject* value, void* closure) {
    mcrf::Color color;
    if (!PyColor::to_color(value, color)) return -1;
    self->data->setLightColor(color);
    return 0;
}

static PyObject* Viewport3D_get_ambient_color(PyViewport3DObject* self, void* closure) {
    return PyColor(self->data->getAmbientColor()).pyObject();
}

static int Viewport3D_set_ambient_color(PyViewport3DObject* self, PyObject* value, void* closure) {
    mcrf::Color color;
    if (!PyColor::to_color(value, color)) return -1;
    self->data->setAmbientColor(color);
    return 0;
}

// Fog range
static PyObject* Viewport3D_get_fog_near(PyViewport3DObject* self, void* closure) {
    return PyFloat_FromDouble(self->data->getFogNear());
}

static int Viewport3D_set_fog_near(PyViewport3DObject* self, PyObject* value, void* closure) {
    float n;
    if (!mcrf::to_float(value, n, "fog_near")) return -1;
    if (!self->data->checkFloatTarget("fog_near", n)) return -1;
    self->data->setFogRange(n, self->data->getFogFar());
    return 0;
}

static PyObject* Viewport3D_get_fog_far(PyViewport3DObject* self, void* closure) {
    return PyFloat_FromDouble(self->data->getFogFar());
}

static int Viewport3D_set_fog_far(PyViewport3DObject* self, PyObject* value, void* closure) {
    float f;
    if (!mcrf::to_float(value, f, "fog_far")) return -1;
    if (!self->data->checkFloatTarget("fog_far", f)) return -1;
    self->data->setFogRange(self->data->getFogNear(), f);
    return 0;
}

// Navigation grid property getters/setters
static PyObject* Viewport3D_get_grid_size_prop(PyViewport3DObject* self, void* closure) {
    return Py_BuildValue("(ii)", self->data->getGridWidth(), self->data->getGridDepth());
}

static int Viewport3D_set_grid_size_prop(PyViewport3DObject* self, PyObject* value, void* closure) {
    if (!PyTuple_Check(value) || PyTuple_Size(value) != 2) {
        PyErr_SetString(PyExc_TypeError, "grid_size must be a tuple of (width, depth)");
        return -1;
    }

    int width, depth;
    if (!PyArg_ParseTuple(value, "ii", &width, &depth)) {
        return -1;
    }

    try {
        self->data->setGridSize(width, depth);
    } catch (const std::exception& e) {
        PyErr_SetString(PyExc_ValueError, e.what());
        return -1;
    }

    return 0;
}

static PyObject* Viewport3D_get_cell_size_prop(PyViewport3DObject* self, void* closure) {
    return PyFloat_FromDouble(self->data->getCellSize());
}

static int Viewport3D_set_cell_size_prop(PyViewport3DObject* self, PyObject* value, void* closure) {
    double size;
    if (PyFloat_Check(value)) {
        size = PyFloat_AsDouble(value);
    } else if (PyLong_Check(value)) {
        size = static_cast<double>(PyLong_AsLong(value));
    } else {
        PyErr_SetString(PyExc_TypeError, "cell_size must be a number");
        return -1;
    }

    if (size <= 0) {
        PyErr_SetString(PyExc_ValueError, "cell_size must be positive");
        return -1;
    }

    self->data->setCellSize(static_cast<float>(size));
    return 0;
}

// Entities collection property
static PyObject* Viewport3D_get_entities(PyViewport3DObject* self, void* closure) {
    return EntityCollection3D::pyobject_for(self->data->entities_serial,
                                            self->data->getEntities(), self->data);
}

PyGetSetDef Viewport3D::getsetters[] = {
    // Position and size
    {"x", (getter)Viewport3D_get_x, (setter)Viewport3D_set_x,
     MCRF_PROPERTY(x, "X position in pixels (float)."), NULL},
    {"y", (getter)Viewport3D_get_y, (setter)Viewport3D_set_y,
     MCRF_PROPERTY(y, "Y position in pixels (float)."), NULL},
    {"pos", (getter)Viewport3D_get_pos, (setter)Viewport3D_set_pos,
     MCRF_PROPERTY(pos, "Position (Vector) as (x, y). Set with a Vector or an (x, y) tuple."), NULL},
    {"w", (getter)Viewport3D_get_w, (setter)Viewport3D_set_w,
     MCRF_PROPERTY(w, "Display width in pixels (float)."), NULL},
    {"h", (getter)Viewport3D_get_h, (setter)Viewport3D_set_h,
     MCRF_PROPERTY(h, "Display height in pixels (float)."), NULL},
    {"size", (getter)Viewport3D_get_size, (setter)Viewport3D_set_size,
     MCRF_PROPERTY(size, "Display size (Vector) as (width, height). Set with a Vector or a (w, h) tuple."), NULL},

    // Render resolution
    {"render_resolution", (getter)Viewport3D_get_render_resolution, (setter)Viewport3D_set_render_resolution,
     MCRF_PROPERTY(render_resolution, "Internal render resolution (tuple[int, int]) as (width, height). Lower values for PS1 effect. Any 2-sequence of ints is accepted on set."), NULL},

    // Camera
    {"camera_pos", (getter)Viewport3D_get_camera_pos, (setter)Viewport3D_set_camera_pos,
     MCRF_PROPERTY(camera_pos, "Camera position (tuple[float, float, float]) as (x, y, z). A 3-tuple or list of numbers is accepted on set."), NULL},
    {"camera_target", (getter)Viewport3D_get_camera_target, (setter)Viewport3D_set_camera_target,
     MCRF_PROPERTY(camera_target, "Camera look-at target (tuple[float, float, float]) as (x, y, z). A 3-tuple or list of numbers is accepted on set."), NULL},
    {"fov", (getter)Viewport3D_get_fov, (setter)Viewport3D_set_fov,
     MCRF_PROPERTY(fov, "Camera vertical field of view in degrees (float, 0 < fov < 180). Default 60. Animatable."), NULL},

    // Background
    {"bg_color", (getter)Viewport3D_get_bg_color, (setter)Viewport3D_set_bg_color,
     MCRF_PROPERTY(bg_color, "Background clear color (Color). Set with a Color, an (r, g, b[, a]) tuple of ints 0-255 or a colour name."), NULL},

    // PS1 effects
    {"enable_vertex_snap", (getter)Viewport3D_get_enable_vertex_snap, (setter)Viewport3D_set_enable_vertex_snap,
     MCRF_PROPERTY(enable_vertex_snap, "Enable PS1-style vertex snapping (bool): jittery vertices."), NULL},
    {"enable_affine", (getter)Viewport3D_get_enable_affine, (setter)Viewport3D_set_enable_affine,
     MCRF_PROPERTY(enable_affine, "PS1-style affine texture mapping (bool): textures are interpolated in screen space, so "
                   "they warp on surfaces at an angle to the camera. False gives perspective-correct mapping. "
                   "Default True."), NULL},
    {"enable_dither", (getter)Viewport3D_get_enable_dither, (setter)Viewport3D_set_enable_dither,
     MCRF_PROPERTY(enable_dither, "Enable PS1-style color dithering (bool)."), NULL},
    {"terrain_stats", (getter)Viewport3D_get_terrain_stats, NULL,
     MCRF_PROPERTY(terrain_stats,
         "Terrain chunk statistics of this viewport's last render (dict, read-only): 'draws' (terrain "
         "draw calls), 'chunks_total', 'chunks_visible', 'chunks_culled'. Counts heightmap terrain only "
         "(build_terrain); a viewport that drew no terrain reports zeros. mcrfpy.get_metrics() has the "
         "per-frame sum over all viewports as mesh_terrain_draws / mesh_chunks_*."), NULL},
    {"enable_fog", (getter)Viewport3D_get_enable_fog, (setter)Viewport3D_set_enable_fog,
     MCRF_PROPERTY(enable_fog, "Distance fog (bool). False: no fog at any distance, whatever fog_near/fog_far say. "
                   "Default True."), NULL},

    // Fog settings
    {"fog_color", (getter)Viewport3D_get_fog_color, (setter)Viewport3D_set_fog_color,
     MCRF_PROPERTY(fog_color, "Fog color (Color). Set with a Color, an (r, g, b[, a]) tuple or a colour name. Fog is opaque: alpha is ignored and reads back as 255."), NULL},
    {"fog_near", (getter)Viewport3D_get_fog_near, (setter)Viewport3D_set_fog_near,
     MCRF_PROPERTY(fog_near, "Fog start distance (float): no fog nearer than this. Default 10. Animatable."), NULL},
    {"near_clip", (getter)Viewport3D_get_near_clip, (setter)Viewport3D_set_near_clip,
     MCRF_PROPERTY(near_clip, "Camera near clip distance (float, > 0 and < far_clip). Default 0.1. Animatable."), NULL},
    {"far_clip", (getter)Viewport3D_get_far_clip, (setter)Viewport3D_set_far_clip,
     MCRF_PROPERTY(far_clip, "Camera far clip distance (float, > near_clip). Default 100. Geometry beyond it is not "
                   "drawn, whatever fog_far says. Animatable."), NULL},
    {"fog_far", (getter)Viewport3D_get_fog_far, (setter)Viewport3D_set_fog_far,
     MCRF_PROPERTY(fog_far, "Fog end distance (float): full fog from here on. At or below fog_near, fog is a hard edge at fog_near. Default 100. Animatable."), NULL},

    // Lighting (#586)
    {"light_dir", (getter)Viewport3D_get_light_dir, (setter)Viewport3D_set_light_dir,
     MCRF_PROPERTY(light_dir, "Direction the directional light travels (tuple[float, float, float]) as (x, y, z); normalised on set "
                   "(a zero or non-finite vector raises ValueError). Default (0.5, -0.7, 0.5) normalised: downward "
                   "toward +X/+Z, so tops are lit and +X/+Z faces get only ambient. Not animatable."), NULL},
    {"light_color", (getter)Viewport3D_get_light_color, (setter)Viewport3D_set_light_color,
     MCRF_PROPERTY(light_color, "Directional light colour (Color). Every lit vertex colour is multiplied by "
                   "ambient_color + light_color * max(dot(normal, -light_dir), 0). Billboards take no directional "
                   "term: they are multiplied by clamp(ambient_color + light_color, 0, 1), so they follow the "
                   "lights' tint but not the camera position. Alpha is ignored and reads back as 255. Default "
                   "white. Animatable."), NULL},
    {"ambient_color", (getter)Viewport3D_get_ambient_color, (setter)Viewport3D_set_ambient_color,
     MCRF_PROPERTY(ambient_color, "Ambient light colour (Color), added to the directional term on every face. "
                   "White ambient with a black light_color gives flat, unshaded colour. Alpha is ignored and "
                   "reads back as 255. Default 0.3 grey (reads as (77, 77, 77)). Animatable."), NULL},

    // Navigation grid properties
    {"grid_size", (getter)Viewport3D_get_grid_size_prop, (setter)Viewport3D_set_grid_size_prop,
     MCRF_PROPERTY(grid_size, "Navigation grid dimensions (tuple[int, int]) as (width, depth). Set with any 2-sequence of ints (resizes the grid)."), NULL},
    {"cell_size", (getter)Viewport3D_get_cell_size_prop, (setter)Viewport3D_set_cell_size_prop,
     MCRF_PROPERTY(cell_size, "World units per navigation grid cell (float)."), NULL},

    // Entity collection
    {"entities", (getter)Viewport3D_get_entities, NULL,
     MCRF_PROPERTY(entities, "Collection of Entity3D objects (EntityCollection3D, read-only). Use append/remove to modify."), NULL},

    // Mesh layers (#645)
    {"layers", (getter)PyMeshLayer::vp_get_layers, NULL,
     MCRF_PROPERTY(layers, "Tuple of mesh layers sorted by z_index (tuple, read-only). Contains MeshLayer objects."), NULL},

    // Common UIDrawable properties
    UIDRAWABLE_GETSETTERS,
    UIDRAWABLE_PARENT_GETSETTERS(PyObjectsEnum::UIVIEWPORT3D),

    {NULL}  // Sentinel
};

PyObject* Viewport3D::repr(PyViewport3DObject* self) {
    char buffer[256];
    snprintf(buffer, sizeof(buffer), "<Viewport3D at (%.1f, %.1f) size (%.1f, %.1f) render %dx%d>",
        self->data->position.x, self->data->position.y,
        self->data->getWidth(), self->data->getHeight(),
        self->data->getInternalWidth(), self->data->getInternalHeight());
    return PyUnicode_FromString(buffer);
}

int Viewport3D::init(PyViewport3DObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {
        "pos", "size", "render_resolution", "fov",
        "camera_pos", "camera_target", "bg_color",
        "enable_vertex_snap", "enable_affine", "enable_dither", "enable_fog",
        "fog_color", "fog_near", "fog_far", "near_clip", "far_clip",
        "visible", "z_index", "name",
        "light_dir", "light_color", "ambient_color",
        NULL
    };

    PyObject* pos_obj = nullptr;
    PyObject* size_obj = nullptr;
    PyObject* render_res_obj = nullptr;
    float fov = 60.0f;
    PyObject* camera_pos_obj = nullptr;
    PyObject* camera_target_obj = nullptr;
    PyObject* bg_color_obj = nullptr;
    int enable_vertex_snap = 1;
    int enable_affine = 1;
    int enable_dither = 1;
    int enable_fog = 1;
    PyObject* fog_color_obj = nullptr;
    float fog_near = 10.0f;
    float fog_far = 100.0f;
    float near_clip = 0.1f;
    float far_clip = 100.0f;
    int visible = 1;
    int z_index = 0;
    const char* name = nullptr;
    PyObject* light_dir_obj = nullptr;
    PyObject* light_color_obj = nullptr;
    PyObject* ambient_color_obj = nullptr;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|OOOfOOOppppOffffpisOOO", const_cast<char**>(kwlist),
            &pos_obj, &size_obj, &render_res_obj, &fov,
            &camera_pos_obj, &camera_target_obj, &bg_color_obj,
            &enable_vertex_snap, &enable_affine, &enable_dither, &enable_fog,
            &fog_color_obj, &fog_near, &fog_far, &near_clip, &far_clip,
            &visible, &z_index, &name,
            &light_dir_obj, &light_color_obj, &ambient_color_obj)) {
        return -1;
    }

    // Position
    if (pos_obj && pos_obj != Py_None) {
        mcrf::Vector2f pos;
        if (!mcrf::to_vector2f(pos_obj, pos, "pos")) return -1;
        self->data->position = pos;
    }

    // Size
    if (size_obj && size_obj != Py_None) {
        mcrf::Vector2f sz;
        if (!mcrf::to_vector2f(size_obj, sz, "size")) return -1;  // checked converter (#540)
        self->data->setSize(sz.x, sz.y);
    }

    // Render resolution
    if (render_res_obj && render_res_obj != Py_None) {
        int rw, rh;
        if (!Viewport3D_to_render_resolution(render_res_obj, rw, rh)) return -1;  // #646
        self->data->setInternalResolution(rw, rh);
    }

    // FOV
    if (!Viewport3D_check_fov(fov)) return -1;
    self->data->getCamera().setFOV(fov);

    // Clip planes (#607)
    if (!std::isfinite(near_clip) || !std::isfinite(far_clip)) {
        PyErr_SetString(PyExc_ValueError, "near_clip and far_clip must be finite");
        return -1;
    }
    if (!Viewport3D_check_clip(near_clip, far_clip)) return -1;
    self->data->getCamera().setClipPlanes(near_clip, far_clip);

    // Camera position
    if (camera_pos_obj && camera_pos_obj != Py_None) {
        mcrf::vec3 cam_pos;
        if (!Viewport3D_to_camera_vec3(camera_pos_obj, cam_pos, "camera_pos")) return -1;  // #646
        self->data->setCameraPosition(cam_pos);
    }

    // Camera target
    if (camera_target_obj && camera_target_obj != Py_None) {
        mcrf::vec3 cam_target;
        if (!Viewport3D_to_camera_vec3(camera_target_obj, cam_target, "camera_target")) return -1;  // #646
        self->data->setCameraTarget(cam_target);
    }

    // Background color
    if (bg_color_obj && bg_color_obj != Py_None) {
        mcrf::Color bg;
        if (!PyColor::to_color(bg_color_obj, bg)) return -1;  // #450
        self->data->setBackgroundColor(bg);
    }

    // PS1 effects
    self->data->setVertexSnapEnabled(enable_vertex_snap);
    self->data->setAffineMappingEnabled(enable_affine);
    self->data->setDitheringEnabled(enable_dither);
    self->data->setFogEnabled(enable_fog);

    // Fog color
    if (fog_color_obj && fog_color_obj != Py_None) {
        mcrf::Color fc;
        if (!PyColor::to_color(fog_color_obj, fc)) return -1;  // #450
        self->data->setFogColor(fc);
    }

    // Fog range
    if (!Viewport3D_check_fog(fog_near, fog_far)) return -1;
    self->data->setFogRange(fog_near, fog_far);

    // Lighting (#586); None keeps the default, as for the other optional kwargs
    if (light_dir_obj && light_dir_obj != Py_None) {
        if (!Viewport3D_apply_light_dir(*self->data, light_dir_obj)) return -1;
    }
    if (light_color_obj && light_color_obj != Py_None) {
        mcrf::Color c;
        if (!PyColor::to_color(light_color_obj, c)) return -1;
        self->data->setLightColor(c);
    }
    if (ambient_color_obj && ambient_color_obj != Py_None) {
        mcrf::Color c;
        if (!PyColor::to_color(ambient_color_obj, c)) return -1;
        self->data->setAmbientColor(c);
    }

    // Common properties
    self->data->assignVisible(visible != 0);
    self->data->initZIndex(z_index, args, kwds, kwlist);  // #552
    if (name) {
        self->data->name = name;
    }

    // Register in Python object cache for scene explorer repr
    if (self->data->serial_number == 0) {
        if (mcrf::register_wrapper(self->data->serial_number, (PyObject*)self) < 0) return -1;
    }

    // Check if this is a Python subclass (for callback method support)
    self->data->is_python_subclass = (PyObject*)Py_TYPE(self) != (PyObject*)&mcrfpydef::PyViewport3DType;

    return 0;
}

// =============================================================================
// Python Methods (the mesh layer bindings are in PyMeshLayer.cpp, #645)
// =============================================================================

static PyObject* Viewport3D_orbit_camera(PyViewport3DObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"angle", "distance", "height", NULL};
    float angle = 0.0f;
    float distance = 10.0f;
    float height = 5.0f;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|fff", const_cast<char**>(kwlist),
                                      &angle, &distance, &height)) {
        return NULL;
    }
    if (!std::isfinite(angle) || !std::isfinite(distance) || !std::isfinite(height)) {
        PyErr_SetString(PyExc_ValueError, "orbit_camera angle, distance and height must be finite");
        return NULL;
    }

    self->data->orbitCamera(angle, distance, height);
    Py_RETURN_NONE;
}

// =============================================================================
// Navigation Grid Python Methods
// =============================================================================

static PyObject* Viewport3D_set_grid_size(PyViewport3DObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"width", "depth", NULL};
    int width = 0;
    int depth = 0;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "ii", const_cast<char**>(kwlist),
                                      &width, &depth)) {
        return NULL;
    }

    try {
        self->data->setGridSize(width, depth);
    } catch (const std::exception& e) {
        PyErr_SetString(PyExc_ValueError, e.what());
        return NULL;
    }

    Py_RETURN_NONE;
}

static PyObject* Viewport3D_at(PyViewport3DObject* self, PyObject* args) {
    int x, z;

    if (!PyArg_ParseTuple(args, "ii", &x, &z)) {
        return NULL;
    }

    if (!self->data->isValidCell(x, z)) {
        PyErr_Format(PyExc_IndexError, "Grid coordinates (%d, %d) out of range", x, z);
        return NULL;
    }

    // Create Python VoxelPoint wrapper using tp_alloc to properly construct shared_ptr
    auto type = &mcrfpydef::PyVoxelPointType;
    auto vp_obj = (PyVoxelPointObject*)type->tp_alloc(type, 0);
    if (!vp_obj) {
        return NULL;
    }

    // tp_alloc zero-fills: construct the shared_ptr in place (tp_dealloc destroys it)
    new (&vp_obj->viewport) std::shared_ptr<mcrf::Viewport3D>(self->data);
    vp_obj->x = x;
    vp_obj->z = z;

    return (PyObject*)vp_obj;
}

static PyObject* Viewport3D_apply_heightmap(PyViewport3DObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"heightmap", "y_scale", NULL};
    PyObject* hm_obj = nullptr;
    float y_scale = 1.0f;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "O|f", const_cast<char**>(kwlist),
                                      &hm_obj, &y_scale)) {
        return NULL;
    }

    // Validate HeightMap type
    if (!PyObject_TypeCheck(hm_obj, &mcrfpydef::PyHeightMapType)) {
        PyErr_SetString(PyExc_TypeError, "heightmap must be a HeightMap object");
        return NULL;
    }

    PyHeightMapObject* hm = reinterpret_cast<PyHeightMapObject*>(hm_obj);
    if (!hm->heightmap) {
        PyErr_SetString(PyExc_ValueError, "HeightMap has no data");
        return NULL;
    }

    try {
        self->data->applyHeightmap(hm->heightmap, y_scale);
    } catch (const std::invalid_argument& e) {
        PyErr_SetString(PyExc_ValueError, e.what());
        return NULL;
    }
    Py_RETURN_NONE;
}

static PyObject* Viewport3D_apply_threshold(PyViewport3DObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"heightmap", "min_height", "max_height", "walkable", NULL};
    PyObject* hm_obj = nullptr;
    float min_height = 0.0f;
    float max_height = 1.0f;
    int walkable = 1;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "Off|p", const_cast<char**>(kwlist),
                                      &hm_obj, &min_height, &max_height, &walkable)) {
        return NULL;
    }

    // Validate HeightMap type
    if (!PyObject_TypeCheck(hm_obj, &mcrfpydef::PyHeightMapType)) {
        PyErr_SetString(PyExc_TypeError, "heightmap must be a HeightMap object");
        return NULL;
    }

    PyHeightMapObject* hm = reinterpret_cast<PyHeightMapObject*>(hm_obj);
    if (!hm->heightmap) {
        PyErr_SetString(PyExc_ValueError, "HeightMap has no data");
        return NULL;
    }

    try {
        self->data->applyThreshold(hm->heightmap, min_height, max_height, walkable != 0);
    } catch (const std::invalid_argument& e) {
        PyErr_SetString(PyExc_ValueError, e.what());
        return NULL;
    }
    Py_RETURN_NONE;
}

static PyObject* Viewport3D_set_slope_cost(PyViewport3DObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"max_slope", "cost_multiplier", NULL};
    float max_slope = 0.5f;
    double cost_multiplier = 1.0;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|fd", const_cast<char**>(kwlist),
                                      &max_slope, &cost_multiplier)) {
        return NULL;
    }
    // #636/#670: the multiplier, and every cost it makes, is 0 or within [0.01, 1e6]
    if (!UIGridPathfinding::ValidateNavCost(cost_multiplier, "cost_multiplier")) return NULL;
    float worst = 0.0f;
    if (!self->data->setSlopeCost(max_slope, static_cast<float>(cost_multiplier), &worst)) {
        mcrf::PyRef v(PyFloat_FromDouble(worst));
        if (!v) return NULL;
        PyErr_Format(PyExc_ValueError,
            "set_slope_cost: a cell's cost (1 + slope * cost_multiplier) would be %R; "
            "a cost must be 0 (impassable) or a finite number in [0.01, 1e6]", v.get());
        return NULL;
    }
    Py_RETURN_NONE;
}

// #659: a nav cell from a Python object, as UIGridPathfinding::ExtractPosition reads a 2D
// one: an Entity3D (its cell; it must be in THIS viewport), else a Vector or 2-sequence.
bool extractNavCell(Viewport3D* vp, PyObject* obj, int* x, int* z, const char* arg_name) {
    if (PyObject_TypeCheck(obj, &mcrfpydef::PyEntity3DType)) {
        auto* entity = (PyEntity3DObject*)obj;
        if (!entity->data) {
            PyErr_Format(PyExc_RuntimeError, "%s: Entity has no data", arg_name);
            return false;
        }
        if (entity->data->isChild()) {
            PyErr_Format(PyExc_RuntimeError,
                "%s: a child Entity3D has no place on the navigation grid", arg_name);
            return false;
        }
        auto owner = entity->data->getViewport();
        if (!owner) {
            PyErr_Format(PyExc_RuntimeError, "%s: Entity is not attached to any grid", arg_name);
            return false;
        }
        if (owner.get() != vp) {
            PyErr_Format(PyExc_RuntimeError, "%s: Entity belongs to a different grid", arg_name);
            return false;
        }
        *x = entity->data->getGridX();
        *z = entity->data->getGridPos().second;
        return true;
    }
    return PyPosition_FromObjectInt(obj, x, z, arg_name);
}

// #659: GridData.find_path, cell (x, z) for (x, y), on the nav grid's step costs (#636).
// No collide=: 2D's collide names an entity label, and Entity3D has no labels.
static PyObject* Viewport3D_find_path(PyViewport3DObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"start", "end", "diagonal_cost", "heuristic", "weight", NULL};
    PyObject* start_obj = nullptr;
    PyObject* end_obj = nullptr;
    double diagonal_cost = 1.41;
    PyObject* heuristic_obj = nullptr;
    float heuristic_weight = 1.0f;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "OO|dOf", const_cast<char**>(kwlist),
                                     &start_obj, &end_obj, &diagonal_cost,
                                     &heuristic_obj, &heuristic_weight)) {
        return NULL;
    }

    // Hold the viewport: the conversions below can run user code (#558).
    std::shared_ptr<Viewport3D> vp = self->data;

    TCOD_heuristic_func_t heuristic_func = nullptr;
    if (!UIGridPathfinding::ParsePathOptions(diagonal_cost, heuristic_obj, heuristic_weight,
                                             &heuristic_func)) {
        return NULL;
    }

    int x1, z1, x2, z2;
    if (!extractNavCell(vp.get(), start_obj, &x1, &z1, "start")) return NULL;
    if (!extractNavCell(vp.get(), end_obj, &x2, &z2, "end")) return NULL;

    if (!vp->isValidCell(x1, z1) || !vp->isValidCell(x2, z2)) {
        PyErr_SetString(PyExc_ValueError, "Position out of grid bounds");
        return NULL;
    }

    return UIGridPathfinding::ComputeAStarPath(vp->newCostPath(static_cast<float>(diagonal_cost)),
                                               x1, z1, x2, z2, heuristic_func, heuristic_weight,
                                               vp->navHeuristicScale());
}

// #659: GridData.get_dijkstra_map, on the nav grid's step costs (#636). Not cached (2D
// caches single-root maps), and no collide= (see find_path).
static PyObject* Viewport3D_get_dijkstra_map(PyViewport3DObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"root", "diagonal_cost", "roots", "radius", "heuristic", NULL};
    PyObject* root_obj = NULL;
    PyObject* roots_obj = NULL;
    double diagonal_cost = 1.41;
    PyObject* radius_obj = NULL;
    PyObject* heuristic_obj = NULL;  // NULL = not passed (OCTILE); Py_None = no estimate

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|OdOOO", const_cast<char**>(kwlist),
                                     &root_obj, &diagonal_cost, &roots_obj,
                                     &radius_obj, &heuristic_obj)) {
        return NULL;
    }

    // #558: hold the viewport for the whole call; its size is read once.
    std::shared_ptr<Viewport3D> vp = self->data;
    Viewport3D* raw = vp.get();
    UIGridPathfinding::DijkstraRequest req;
    UIGridPathfinding::PositionExtractor extract = [raw](PyObject* obj, int* x, int* z, const char* name) {
        return extractNavCell(raw, obj, x, z, name);
    };
    if (!UIGridPathfinding::ParseDijkstraRequest(root_obj, roots_obj, diagonal_cost, radius_obj,
                                                 heuristic_obj, vp->getGridWidth(),
                                                 vp->getGridDepth(), extract, &req)) {
        return NULL;
    }
    // The conversions ran user code: the grid may have been resized under the roots.
    for (const auto& r : req.roots) {
        if (!vp->isValidCell(r.x, r.y)) {
            PyErr_SetString(PyExc_ValueError, "Root position out of grid bounds");
            return NULL;
        }
    }

    auto dijkstra = std::make_shared<DijkstraMap>(std::static_pointer_cast<const NavSource>(vp),
                                                  req.roots, diagonal_cost, req.radius,
                                                  req.heuristic, std::vector<mcrf::Vector2i>());
    return DijkstraMap::pyobject_for(dijkstra);
}

// #659: GridData.compute_fov, cell (x, z) for (x, y).
static PyObject* Viewport3D_compute_fov(PyViewport3DObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"pos", "radius", "light_walls", "algorithm", NULL};
    PyObject* pos_obj = NULL;
    int radius = 0;
    int light_walls = 1;
    PyObject* algorithm_obj = NULL;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "O|ipO", const_cast<char**>(kwlist),
                                     &pos_obj, &radius, &light_walls, &algorithm_obj)) {
        return NULL;
    }

    int x, z;
    if (!PyPosition_FromObjectInt(pos_obj, &x, &z)) {
        return NULL;
    }

    TCOD_fov_algorithm_t algorithm = FOV_BASIC;
    if (algorithm_obj != NULL) {
        if (!PyFOV::from_arg(algorithm_obj, &algorithm)) {
            return NULL;
        }
    }

    self->data->computeFOV(x, z, radius, light_walls, algorithm);
    Py_RETURN_NONE;
}

// #659: GridData.is_in_fov: is_in_fov(x, z), is_in_fov((x, z)), is_in_fov(pos=(x, z)).
static PyObject* Viewport3D_is_in_fov(PyViewport3DObject* self, PyObject* args, PyObject* kwds) {
    int x, z;
    if (!PyPosition_ParseInt(args, kwds, &x, &z, "z")) {
        return NULL;
    }
    return PyBool_FromLong(self->data->isInFOV(x, z));
}

// =============================================================================
// Mesh Instance Methods (Milestone 6)
// =============================================================================

static PyObject* Viewport3D_place_blocking(PyViewport3DObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"grid_pos", "footprint", "walkable", "transparent", NULL};

    PyObject* gridPosObj = nullptr;
    PyObject* footprintObj = nullptr;
    int walkable = 0;  // Default: not walkable
    int transparent = 0;  // Default: not transparent

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "OO|pp", const_cast<char**>(kwlist),
                                     &gridPosObj, &footprintObj, &walkable, &transparent)) {
        return NULL;
    }

    // Parse grid_pos
    if (!PyTuple_Check(gridPosObj) || PyTuple_Size(gridPosObj) < 2) {
        PyErr_SetString(PyExc_TypeError, "grid_pos must be a tuple of (x, z)");
        return NULL;
    }
    int gridX = static_cast<int>(PyLong_AsLong(PyTuple_GetItem(gridPosObj, 0)));
    int gridZ = static_cast<int>(PyLong_AsLong(PyTuple_GetItem(gridPosObj, 1)));
    if (PyErr_Occurred()) return NULL;

    // Parse footprint
    if (!PyTuple_Check(footprintObj) || PyTuple_Size(footprintObj) < 2) {
        PyErr_SetString(PyExc_TypeError, "footprint must be a tuple of (width, depth)");
        return NULL;
    }
    int footW = static_cast<int>(PyLong_AsLong(PyTuple_GetItem(footprintObj, 0)));
    int footD = static_cast<int>(PyLong_AsLong(PyTuple_GetItem(footprintObj, 1)));
    if (PyErr_Occurred()) return NULL;

    // Mark cells
    for (int dz = 0; dz < footD; dz++) {
        for (int dx = 0; dx < footW; dx++) {
            int cx = gridX + dx;
            int cz = gridZ + dz;
            if (self->data->isValidCell(cx, cz)) {
                VoxelPoint& cell = self->data->at(cx, cz);
                cell.walkable = walkable != 0;
                cell.transparent = transparent != 0;
                self->data->syncTCODCell(cx, cz);
            }
        }
    }

    Py_RETURN_NONE;
}

// =============================================================================
// Billboard Management Methods
// =============================================================================

static PyObject* Viewport3D_add_billboard(PyViewport3DObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"billboard", NULL};

    PyObject* billboardObj = nullptr;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "O", const_cast<char**>(kwlist), &billboardObj)) {
        return NULL;
    }

    // Check if it's a Billboard object
    if (!PyObject_TypeCheck(billboardObj, &mcrfpydef::PyBillboardType)) {
        PyErr_SetString(PyExc_TypeError, "Expected a Billboard object");
        return NULL;
    }

    PyBillboardObject* bbObj = (PyBillboardObject*)billboardObj;
    if (!bbObj->data) {
        PyErr_SetString(PyExc_ValueError, "Invalid Billboard object");
        return NULL;
    }

    self->data->addBillboard(bbObj->data);
    Py_RETURN_NONE;
}

static PyObject* Viewport3D_remove_billboard(PyViewport3DObject* self, PyObject* args) {
    PyObject* billboardObj = nullptr;

    if (!PyArg_ParseTuple(args, "O", &billboardObj)) {
        return NULL;
    }

    if (!PyObject_TypeCheck(billboardObj, &mcrfpydef::PyBillboardType)) {
        PyErr_SetString(PyExc_TypeError, "Expected a Billboard object");
        return NULL;
    }

    PyBillboardObject* bbObj = (PyBillboardObject*)billboardObj;
    if (bbObj->data) {
        self->data->removeBillboard(bbObj->data.get());
    }
    Py_RETURN_NONE;
}

static PyObject* Viewport3D_clear_billboards(PyViewport3DObject* self, PyObject* args) {
    self->data->clearBillboards();
    Py_RETURN_NONE;
}

static PyObject* Viewport3D_get_billboard(PyViewport3DObject* self, PyObject* args) {
    int index = 0;

    if (!PyArg_ParseTuple(args, "i", &index)) {
        return NULL;
    }

    auto billboards = self->data->getBillboards();
    if (index < 0 || index >= static_cast<int>(billboards->size())) {
        PyErr_SetString(PyExc_IndexError, "Billboard index out of range");
        return NULL;
    }

    return mcrf::Billboard::pyobject_for((*billboards)[index]);
}

static PyObject* Viewport3D_billboard_count(PyViewport3DObject* self, PyObject* args) {
    auto billboards = self->data->getBillboards();
    return PyLong_FromLong(static_cast<long>(billboards->size()));
}

static PyObject* Viewport3D_debug_cull_stats(PyViewport3DObject* self, PyObject* /*unused*/) {
    auto [considered, culled] = self->data->lastCullStats();
    return Py_BuildValue("(nn)", static_cast<Py_ssize_t>(considered),
                         static_cast<Py_ssize_t>(culled));
}

// =============================================================================
// Camera & Input Methods (Milestone 8)
// =============================================================================

static PyObject* Viewport3D_screen_to_world(PyViewport3DObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"x", "y", "y_plane", NULL};

    float x = 0.0f, y = 0.0f, y_plane = 0.0f;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "ff|f", const_cast<char**>(kwlist), &x, &y, &y_plane)) {
        return NULL;
    }

    // Adjust for viewport position (user passes screen coords relative to viewport)
    std::optional<vec3> worldPos = self->data->screenToWorld(x, y, y_plane);

    // None if the ray is parallel to the plane or points away from it (#642)
    if (!worldPos) {
        Py_RETURN_NONE;
    }

    return Py_BuildValue("(fff)", worldPos->x, worldPos->y, worldPos->z);
}

static PyObject* Viewport3D_follow(PyViewport3DObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"entity", "distance", "height", "smoothing", NULL};

    PyObject* entityObj = nullptr;
    float distance = 10.0f;
    float height = 5.0f;
    float smoothing = 1.0f;  // Default to instant (for single-call positioning)

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "O|fff", const_cast<char**>(kwlist),
                                     &entityObj, &distance, &height, &smoothing)) {
        return NULL;
    }

    // Check if it's an Entity3D object
    if (!PyObject_TypeCheck(entityObj, &mcrfpydef::PyEntity3DType)) {
        PyErr_SetString(PyExc_TypeError, "Expected an Entity3D object");
        return NULL;
    }

    PyEntity3DObject* entObj = (PyEntity3DObject*)entityObj;
    if (!entObj->data) {
        PyErr_SetString(PyExc_ValueError, "Invalid Entity3D object");
        return NULL;
    }

    self->data->followEntity(entObj->data, distance, height, smoothing);
    Py_RETURN_NONE;
}

// =============================================================================
// Voxel Layer Methods (Milestone 10)
// =============================================================================

static PyObject* Viewport3D_add_voxel_layer(PyViewport3DObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"voxel_grid", "z_index", NULL};
    PyObject* voxel_grid_obj = nullptr;
    int z_index = 0;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "O|i", const_cast<char**>(kwlist),
                                      &voxel_grid_obj, &z_index)) {
        return NULL;
    }

    // Check by the static TYPE OBJECT (#559): the old lookup fetched `mcrfpy.VoxelGrid` from the module
    // on every call, so rebinding that attribute (mcrfpy.VoxelGrid = mcrfpy.Frame) made any Frame
    // pass as a VoxelGrid and be cast as one.
    if (!PyObject_TypeCheck(voxel_grid_obj, &mcrfpydef::PyVoxelGridType)) {
        PyErr_SetString(PyExc_TypeError, "voxel_grid must be a VoxelGrid object");
        return NULL;
    }

    PyVoxelGridObject* vg = (PyVoxelGridObject*)voxel_grid_obj;
    if (!vg->data) {
        PyErr_SetString(PyExc_ValueError, "VoxelGrid not initialized");
        return NULL;
    }

    self->data->addVoxelLayer(vg->data, z_index);
    Py_RETURN_NONE;
}

static PyObject* Viewport3D_remove_voxel_layer(PyViewport3DObject* self, PyObject* args) {
    PyObject* voxel_grid_obj = nullptr;

    if (!PyArg_ParseTuple(args, "O", &voxel_grid_obj)) {
        return NULL;
    }

    // Check by the static TYPE OBJECT (#559): the old lookup fetched `mcrfpy.VoxelGrid` from the module
    // on every call, so rebinding that attribute (mcrfpy.VoxelGrid = mcrfpy.Frame) made any Frame
    // pass as a VoxelGrid and be cast as one.
    if (!PyObject_TypeCheck(voxel_grid_obj, &mcrfpydef::PyVoxelGridType)) {
        PyErr_SetString(PyExc_TypeError, "voxel_grid must be a VoxelGrid object");
        return NULL;
    }

    PyVoxelGridObject* vg = (PyVoxelGridObject*)voxel_grid_obj;
    if (!vg->data) {
        PyErr_SetString(PyExc_ValueError, "VoxelGrid not initialized");
        return NULL;
    }

    bool removed = self->data->removeVoxelLayer(vg->data);
    return PyBool_FromLong(removed);
}

static PyObject* Viewport3D_voxel_layer_count(PyViewport3DObject* self, PyObject* Py_UNUSED(args)) {
    return PyLong_FromSize_t(self->data->getVoxelLayerCount());
}

// =============================================================================
// Voxel-to-Nav Projection Methods (Milestone 12)
// =============================================================================

// #670: a projection's reference, in world Y: each column's floor is its highest standing
// surface at or below it. None is no limit (+infinity); NaN raises ValueError. Shared by
// project_voxel_to_nav and project_all_voxels_to_nav (#693).
static bool navReferenceFromPy(PyObject* reference_obj, double& reference) {
    reference = std::numeric_limits<double>::infinity();
    if (reference_obj == Py_None) return true;
    reference = PyFloat_AsDouble(reference_obj);
    if (reference == -1.0 && PyErr_Occurred()) return false;
    if (std::isnan(reference)) {
        PyErr_SetString(PyExc_ValueError,
                        "reference must be a height (a number, or None for no limit), not NaN");
        return false;
    }
    return true;
}

static PyObject* Viewport3D_project_voxel_to_nav(PyViewport3DObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"voxel_grid", "headroom", "reference", NULL};
    PyObject* voxel_grid_obj = nullptr;
    int headroom = 2;
    PyObject* reference_obj = Py_None;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "O|iO", const_cast<char**>(kwlist),
                                      &voxel_grid_obj, &headroom, &reference_obj)) {
        return NULL;
    }

    // Check by the static TYPE OBJECT (#559): the old lookup fetched `mcrfpy.VoxelGrid` from the module
    // on every call, so rebinding that attribute (mcrfpy.VoxelGrid = mcrfpy.Frame) made any Frame
    // pass as a VoxelGrid and be cast as one.
    if (!PyObject_TypeCheck(voxel_grid_obj, &mcrfpydef::PyVoxelGridType)) {
        PyErr_SetString(PyExc_TypeError, "voxel_grid must be a VoxelGrid object");
        return NULL;
    }

    PyVoxelGridObject* vg = (PyVoxelGridObject*)voxel_grid_obj;
    if (!vg->data) {
        PyErr_SetString(PyExc_ValueError, "VoxelGrid not initialized");
        return NULL;
    }

    if (headroom < 0) {
        PyErr_SetString(PyExc_ValueError, "headroom must be non-negative");
        return NULL;
    }

    double reference;
    if (!navReferenceFromPy(reference_obj, reference)) return NULL;

    self->data->projectVoxelToNav(vg->data, headroom, reference);
    Py_RETURN_NONE;
}

static PyObject* Viewport3D_project_all_voxels_to_nav(PyViewport3DObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"headroom", "reference", NULL};
    int headroom = 2;
    PyObject* reference_obj = Py_None;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|iO", const_cast<char**>(kwlist),
                                      &headroom, &reference_obj)) {
        return NULL;
    }

    if (headroom < 0) {
        PyErr_SetString(PyExc_ValueError, "headroom must be non-negative");
        return NULL;
    }

    double reference;
    if (!navReferenceFromPy(reference_obj, reference)) return NULL;

    self->data->projectAllVoxelsToNav(headroom, reference);
    Py_RETURN_NONE;
}

static PyObject* Viewport3D_clear_voxel_nav_region(PyViewport3DObject* self, PyObject* args) {
    PyObject* voxel_grid_obj = nullptr;

    if (!PyArg_ParseTuple(args, "O", &voxel_grid_obj)) {
        return NULL;
    }

    // Check by the static TYPE OBJECT (#559): the old lookup fetched `mcrfpy.VoxelGrid` from the module
    // on every call, so rebinding that attribute (mcrfpy.VoxelGrid = mcrfpy.Frame) made any Frame
    // pass as a VoxelGrid and be cast as one.
    if (!PyObject_TypeCheck(voxel_grid_obj, &mcrfpydef::PyVoxelGridType)) {
        PyErr_SetString(PyExc_TypeError, "voxel_grid must be a VoxelGrid object");
        return NULL;
    }

    PyVoxelGridObject* vg = (PyVoxelGridObject*)voxel_grid_obj;
    if (!vg->data) {
        PyErr_SetString(PyExc_ValueError, "VoxelGrid not initialized");
        return NULL;
    }

    self->data->clearVoxelNavRegion(vg->data);
    Py_RETURN_NONE;
}

} // namespace mcrf

// Methods array - outside namespace but PyObjectType still in scope via typedef
typedef PyViewport3DObject PyObjectType;

PyMethodDef Viewport3D_methods[] = {
    UIDRAWABLE_METHODS,
    {"add_layer", (PyCFunction)PyMeshLayer::vp_add_layer, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Viewport3D, add_layer,
         MCRF_SIG("(layer: MeshLayer) -> MeshLayer or (name: str, z_index: int = 0)", "MeshLayer"),
         MCRF_DESC("Attach a MeshLayer (as Grid.add_layer), or get the layer with this name, "
                   "making an empty one (at z_index) if there is none; an existing one is moved "
                   "to z_index when z_index is given."),
         MCRF_ARGS_START
         MCRF_ARG("layer", "A MeshLayer. A named layer replaces any layer of the same name; "
                  "adding a layer that is already here does nothing")
         MCRF_ARG("name", "Name of the layer to get or make")
         MCRF_ARG("z_index", "Draw order of the layer (lower draws first). Omitted: 0 for a new layer, unchanged for an existing one")
         MCRF_RETURNS("The layer")
         MCRF_RAISES("ValueError", "the layer is attached to another Viewport3D")
         MCRF_RAISES("TypeError", "the argument is neither a MeshLayer nor a str")
     )},
    {"layer", (PyCFunction)PyMeshLayer::vp_layer, METH_VARARGS,
     MCRF_METHOD(Viewport3D, layer,
         MCRF_SIG("(name: str)", "MeshLayer | None"),
         MCRF_DESC("Get a mesh layer by its name."),
         MCRF_ARGS_START
         MCRF_ARG("name", "The name of the layer to find")
         MCRF_RETURNS("The layer with the specified name, or None if not found")
     )},
    {"remove_layer", (PyCFunction)PyMeshLayer::vp_remove_layer, METH_VARARGS,
     MCRF_METHOD(Viewport3D, remove_layer,
         MCRF_SIG("(name_or_layer: str | MeshLayer)", "None"),
         MCRF_DESC("Remove a mesh layer by name or by object. The layer keeps its geometry and "
                   "can be attached again; a layer that is not this viewport's is left alone."),
         MCRF_ARGS_START
         MCRF_ARG("name_or_layer", "Either a layer name (str) or the layer object itself")
         MCRF_RAISES("KeyError", "If name is provided but no layer with that name exists")
         MCRF_RAISES("TypeError", "If argument is not a string or MeshLayer")
     )},
    {"orbit_camera", (PyCFunction)mcrf::Viewport3D_orbit_camera, METH_VARARGS | METH_KEYWORDS,
     "orbit_camera(angle: float = 0.0, distance: float = 10.0, height: float = 5.0) -> None\n\n"
     "Place the camera on a circle around the current camera_target, looking at it. The target is unchanged.\n\n"
     "Args:\n"
     "    angle: Yaw in degrees, as Entity3D.rotation: 0 faces +Z, positive turns toward +X. The camera goes BEHIND that heading, so vp.orbit_camera(e.rotation, d, h) sits behind entity e (angle 0 puts it at -Z of the target).\n"
     "    distance: Horizontal distance from the target\n"
     "    height: Camera height above the target\n\n"
     "Raises:\n"
     "    ValueError: If angle, distance or height is not finite"},
    {"build_terrain", (PyCFunction)PyMeshLayer::vp_build_terrain, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Viewport3D, build_terrain,
         MCRF_SIG("(layer_name: str, heightmap: HeightMap, y_scale: float = 1.0, cell_size: float = 1.0)", "int"),
         MCRF_DESC("layer_name's MeshLayer.build_terrain(heightmap, y_scale, cell_size); "
                   "the layer is made (z_index 0) if there is none."),
         MCRF_ARGS_START
         MCRF_ARG("layer_name", "Name of the layer to build terrain on (created if it doesn't exist)")
         MCRF_ARG("heightmap", "HeightMap of at least 2x2 cells")
         MCRF_ARG("y_scale", "Vertical exaggeration factor")
         MCRF_ARG("cell_size", "World-space size of each grid cell (> 0)")
         MCRF_RETURNS("Number of vertices in the generated mesh")
     )},
    {"apply_terrain_colors", (PyCFunction)PyMeshLayer::vp_apply_terrain_colors, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Viewport3D, apply_terrain_colors,
         MCRF_SIG("(layer_name: str, r_map: HeightMap, g_map: HeightMap, b_map: HeightMap)", "None"),
         MCRF_DESC("layer_name's MeshLayer.apply_terrain_colors(r_map, g_map, b_map)."),
         MCRF_ARGS_START
         MCRF_ARG("layer_name", "Name of the terrain layer to colour")
         MCRF_ARG("r_map", "HeightMap for red channel (0-1 values)")
         MCRF_ARG("g_map", "HeightMap for green channel (0-1 values)")
         MCRF_ARG("b_map", "HeightMap for blue channel (0-1 values)")
         MCRF_RAISES("ValueError", "no layer has that name, it has no terrain, or a map's size differs from the terrain's heightmap")
     )},

    // Navigation grid methods
    {"set_grid_size", (PyCFunction)mcrf::Viewport3D_set_grid_size, METH_VARARGS | METH_KEYWORDS,
     "set_grid_size(width: int, depth: int) -> None\n\n"
     "Initialize navigation grid with specified dimensions.\n\n"
     "Args:\n"
     "    width: Grid width (X axis)\n"
     "    depth: Grid depth (Z axis)"},
    {"at", (PyCFunction)mcrf::Viewport3D_at, METH_VARARGS,
     "at(x: int, z: int, /) -> VoxelPoint\n\n"
     "Get VoxelPoint at grid coordinates. Raises IndexError when out of range.\n\n"
     "Args:\n"
     "    x: X coordinate in grid\n"
     "    z: Z coordinate in grid\n\n"
     "Returns:\n"
     "    VoxelPoint object for the cell"},
    {"apply_heightmap", (PyCFunction)mcrf::Viewport3D_apply_heightmap, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Viewport3D, apply_heightmap,
         MCRF_SIG("(heightmap: HeightMap, y_scale: float = 1.0)", "None"),
         MCRF_DESC("Set each navigation cell's height to the map's value at (x, z) times y_scale."),
         MCRF_ARGS_START
         MCRF_ARG("heightmap", "HeightMap the size of the grid")
         MCRF_ARG("y_scale", "Vertical scale factor")
         MCRF_RAISES("ValueError", "the map's size differs from grid_size on a grid that has already been sized")
         MCRF_NOTE("Never-sized rule: on a grid that was never sized (grid_size is (0, 0)), this call sets "
                   "grid_size to the map's size. On a sized grid a size mismatch raises ValueError and the "
                   "grid is not resized: set grid_size first (it resets every cell), or copy the map into "
                   "one of the grid's size with HeightMap.copy_from(..., pos=).")
     )},
    {"apply_threshold", (PyCFunction)mcrf::Viewport3D_apply_threshold, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Viewport3D, apply_threshold,
         MCRF_SIG("(heightmap: HeightMap, min_height: float, max_height: float, walkable: bool = True)", "None"),
         MCRF_DESC("Set walkable on every cell whose map value is within [min_height, max_height]."),
         MCRF_ARGS_START
         MCRF_ARG("heightmap", "HeightMap the size of the grid")
         MCRF_ARG("min_height", "Lowest map value in range")
         MCRF_ARG("max_height", "Highest map value in range")
         MCRF_ARG("walkable", "Walkability given to the cells in range")
         MCRF_RAISES("ValueError", "the map's size differs from grid_size on a grid that has already been sized")
         MCRF_NOTE("Never-sized rule: on a grid that was never sized (grid_size is (0, 0)), this call sets "
                   "grid_size to the map's size. On a sized grid a size mismatch raises ValueError and the "
                   "grid is not resized: set grid_size first (it resets every cell), or copy the map into "
                   "one of the grid's size with HeightMap.copy_from(..., pos=).")
     )},
    {"set_slope_cost", (PyCFunction)mcrf::Viewport3D_set_slope_cost, METH_VARARGS | METH_KEYWORDS,
     "set_slope_cost(max_slope: float = 0.5, cost_multiplier: float = 1.0) -> None\n\n"
     "Calculate slope costs and mark steep cells unwalkable.\n\n"
     "Args:\n"
     "    max_slope: Maximum height difference before marking unwalkable\n"
     "    cost_multiplier: Cost increase per unit slope: 0, or within [0.01, 1e6]. Each cost made,\n"
     "        1 + slope * cost_multiplier, must be within [0.01, 1e6] too, else ValueError and\n"
     "        nothing changes."},
    {"find_path", (PyCFunction)mcrf::Viewport3D_find_path, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Viewport3D, find_path,
         MCRF_SIG("(start: tuple[int, int] | Vector | Entity3D, end: tuple[int, int] | Vector | Entity3D, diagonal_cost: float = 1.41, heuristic: Heuristic | Callable | None = None, weight: float = 1.0)", "AStarPath | None"),
         MCRF_DESC("Compute A* path between two points. The returned AStarPath can be iterated or walked step-by-step. Cells are (x, z); each step costs the entered cell's VoxelPoint.cost (times diagonal_cost on a diagonal).")
         MCRF_ARGS_START
         MCRF_ARG("start", "Starting position as Vector, Entity3D, or (x, z) tuple")
         MCRF_ARG("end", "Target position as Vector, Entity3D, or (x, z) tuple")
         MCRF_ARG("diagonal_cost", "Cost of diagonal movement (default: 1.41)")
         MCRF_ARG("heuristic", "Heuristic enum member, string name, or int (EUCLIDEAN=0, MANHATTAN=1, CHEBYSHEV=2). None uses default (Euclidean).")
         MCRF_ARG("weight", "Heuristic weight multiplier. Values > 1.0 trade optimality for speed (weighted A*).")
         MCRF_RETURNS("AStarPath object if path exists, None otherwise")
         MCRF_NOTE("Unwalkable cells and cells with cost 0 are impassable. Grid.find_path's collide= is absent: it names an entity label, and Entity3D has none.")
     )},
    {"get_dijkstra_map", (PyCFunction)mcrf::Viewport3D_get_dijkstra_map, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Viewport3D, get_dijkstra_map,
         MCRF_SIG("(root: tuple[int, int] | Vector | Entity3D | None = None, diagonal_cost: float = 1.41, roots: list[tuple[int, int] | Vector] | None = None, radius: int | None = None, heuristic: Heuristic = Heuristic.OCTILE)", "DijkstraMap"),
         MCRF_DESC("Create a Dijkstra distance map for a root position. Cells are (x, z); each step costs the entered cell's VoxelPoint.cost (times diagonal_cost on a diagonal).")
         MCRF_ARGS_START
         MCRF_ARG("root", "Root position as Vector, Entity3D, or (x, z) tuple.")
         MCRF_ARG("diagonal_cost", "Cost of diagonal movement (default: 1.41)")
         MCRF_ARG("roots", "Sequence of root positions or a DiscreteMap mask for multi-source Dijkstra. Pass 'roots' instead of 'root' for multi-source maps.")
         MCRF_ARG("radius", "The field covers the roots' bounding box grown by radius, clipped to the grid; distances up to radius are exact. Default (None): the whole grid, up to 511 -- a field of at most 1023 x 1023 cells, 4 bytes each.")
         MCRF_ARG("heuristic", "Estimate for positions beyond the exact field, including off the grid (default Heuristic.OCTILE, which uses diagonal_cost). None: such queries raise IndexError.")
         MCRF_RETURNS("DijkstraMap object for querying distances and paths")
         MCRF_NOTE("The returned map is a snapshot: it does not change when the grid does. Call get_dijkstra_map() again to follow edits. Unlike Grid's, the map is not cached, and there is no collide= (Entity3D has no labels).")
     )},
    {"compute_fov", (PyCFunction)mcrf::Viewport3D_compute_fov, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Viewport3D, compute_fov,
         MCRF_SIG("(pos: tuple[int, int] | Vector | Entity3D, radius: int = 0, light_walls: bool = True, algorithm: FOV | int = FOV.BASIC)", "None"),
         MCRF_DESC("Compute field of view from a position. Updates the internal FOV state; use is_in_fov() to query visibility."),
         MCRF_ARGS_START
         MCRF_ARG("pos", "Cell as (x, z) tuple, list, or Vector (fractions are floored)")
         MCRF_ARG("radius", "Maximum view distance (0 = unlimited)")
         MCRF_ARG("light_walls", "Whether walls are lit when visible")
         MCRF_ARG("algorithm", "FOV algorithm to use (FOV.BASIC, FOV.DIAMOND, FOV.SHADOW, FOV.PERMISSIVE_0-8)")
         MCRF_RETURNS("None")
     )},
    {"is_in_fov", (PyCFunction)mcrf::Viewport3D_is_in_fov, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Viewport3D, is_in_fov,
         MCRF_SIG("(x: int, z: int)", "bool"),
         MCRF_DESC("Check if a cell is in the field of view. Must call compute_fov() first to calculate visibility."),
         MCRF_ARGS_START
         MCRF_ARG("x", "Column index (0-based)")
         MCRF_ARG("z", "Row index (0-based)")
         MCRF_RETURNS("True if the cell is visible, False otherwise")
         MCRF_NOTE("Also accepts a single positional tuple/list/Vector: is_in_fov((x, z)) or is_in_fov(vec), or keyword form: is_in_fov(pos=(x, z)).")
     )},

    // Mesh instance methods (Milestone 6)
    {"add_mesh", (PyCFunction)PyMeshLayer::vp_add_mesh, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Viewport3D, add_mesh,
         MCRF_SIG("(layer_name: str, model: Model3D, pos: tuple[float, float, float], rotation: float = 0.0, scale: float | tuple[float, float, float] = 1.0, color: Color | tuple[int, int, int] | tuple[int, int, int, int] | str | None = None, pitch: float = 0.0, roll: float = 0.0)", "MeshInstance"),
         MCRF_DESC("layer_name's MeshLayer.add_mesh(model, pos, ...); the layer is made "
                   "(z_index 0) if there is none."),
         MCRF_ARGS_START
         MCRF_ARG("layer_name", "Name of layer to add mesh to (created if needed)")
         MCRF_ARG("model", "Model3D object to place")
         MCRF_ARG("pos", "World position as (x, y, z) tuple")
         MCRF_ARG("rotation", "Yaw in degrees about the Y axis (0 faces +Z, positive turns toward +X)")
         MCRF_ARG("scale", "Uniform scale (float) or per-axis (sx, sy, sz) tuple")
         MCRF_ARG("color", "Optional Color (or (r, g, b[, a]) tuple, or name) multiplied into this "
                  "instance's vertex colour; None (default) draws the model as it is")
         MCRF_ARG("pitch", "Nose-up tilt in degrees (about the instance's own X axis). Default 0")
         MCRF_ARG("roll", "Right-side-down tilt in degrees (about its own Z axis). Default 0. "
                  "Orientation is T * Ry(rotation) * Rx(-pitch) * Rz(roll) * S")
         MCRF_RETURNS("MeshInstance handle (move, recolour, hide or remove the instance through it)")
     )},
    {"place_blocking", (PyCFunction)mcrf::Viewport3D_place_blocking, METH_VARARGS | METH_KEYWORDS,
     "place_blocking(grid_pos: tuple[int, int], footprint: tuple[int, int], walkable: bool = False, transparent: bool = False) -> None\n\n"
     "Mark grid cells as blocking for pathfinding and FOV.\n\n"
     "Args:\n"
     "    grid_pos: Top-left grid position as (x, z) tuple\n"
     "    footprint: Size in cells as (width, depth) tuple\n"
     "    walkable: Whether cells should be walkable (default: False)\n"
     "    transparent: Whether cells should be transparent (default: False)"},
    {"clear_meshes", (PyCFunction)PyMeshLayer::vp_clear_meshes, METH_VARARGS,
     MCRF_METHOD(Viewport3D, clear_meshes,
         MCRF_SIG("(layer_name: str, /)", "None"),
         MCRF_DESC("layer_name's MeshLayer.clear_meshes(): every instance on it is removed and its ids invalidated."),
         MCRF_ARGS_START
         MCRF_ARG("layer_name", "Name of layer to clear")
         MCRF_RAISES("ValueError", "no layer has that name")
     )},

    // Billboard methods (Milestone 6)
    {"add_billboard", (PyCFunction)mcrf::Viewport3D_add_billboard, METH_VARARGS | METH_KEYWORDS,
     "add_billboard(billboard: Billboard) -> None\n\n"
     "Add a Billboard to the viewport.\n\n"
     "Args:\n"
     "    billboard: Billboard object to add"},
    {"remove_billboard", (PyCFunction)mcrf::Viewport3D_remove_billboard, METH_VARARGS,
     "remove_billboard(billboard: Billboard, /) -> None\n\n"
     "Remove a Billboard from the viewport.\n\n"
     "Args:\n"
     "    billboard: Billboard object to remove"},
    {"clear_billboards", (PyCFunction)mcrf::Viewport3D_clear_billboards, METH_NOARGS,
     "clear_billboards() -> None\n\n"
     "Remove all billboards from the viewport."},
    {"get_billboard", (PyCFunction)mcrf::Viewport3D_get_billboard, METH_VARARGS,
     "get_billboard(index: int, /) -> Billboard\n\n"
     "Get a Billboard by index. Raises IndexError when out of range.\n\n"
     "Args:\n"
     "    index: Index of the billboard\n\n"
     "Returns:\n"
     "    Billboard object"},
    {"billboard_count", (PyCFunction)mcrf::Viewport3D_billboard_count, METH_NOARGS,
     "billboard_count() -> int\n\n"
     "Get the number of billboards.\n\n"
     "Returns:\n"
     "    Number of billboards in the viewport"},
    {"_debug_cull_stats", (PyCFunction)mcrf::Viewport3D_debug_cull_stats, METH_NOARGS,
     MCRF_METHOD(Viewport3D, _debug_cull_stats,
         MCRF_SIG("()", "tuple[int, int]"),
         MCRF_DESC("Diagnostic: last rendered frame's entity frustum-culling counts, "
                   "(entities bounds-tested, entities culled). For tests: it is how culling "
                   "itself is verified, since off-screen geometry rasterizes to nothing "
                   "whether or not culling runs. Entity pass only; billboards not counted."),
         MCRF_RETURNS("(considered, culled) from the last frame this viewport rendered")
     )},

    // Camera & Input methods (Milestone 8)
    {"screen_to_world", (PyCFunction)mcrf::Viewport3D_screen_to_world, METH_VARARGS | METH_KEYWORDS,
     "screen_to_world(x: float, y: float, y_plane: float = 0.0) -> tuple[float, float, float] | None\n\n"
     "Convert screen coordinates to world position via ray casting.\n\n"
     "Args:\n"
     "    x: Screen X coordinate relative to viewport\n"
     "    y: Screen Y coordinate relative to viewport\n"
     "    y_plane: Y value of horizontal plane to intersect (default: 0.0)\n\n"
     "Returns:\n"
     "    (x, y, z) world position tuple, or None if no intersection with the plane"},
    {"follow", (PyCFunction)mcrf::Viewport3D_follow, METH_VARARGS | METH_KEYWORDS,
     "follow(entity: Entity3D, distance: float = 10.0, height: float = 5.0, smoothing: float = 1.0) -> None\n\n"
     "Position camera to follow an entity: behind it along its world heading (for a child, "
     "the direction it faces after its parents' turns) and looking at it.\n\n"
     "Args:\n"
     "    entity: Entity3D to follow\n"
     "    distance: Distance behind entity\n"
     "    height: Camera height above entity\n"
     "    smoothing: Interpolation factor (0-1). 1 = instant, lower = smoother"},

    // Voxel layer methods (Milestone 10)
    {"add_voxel_layer", (PyCFunction)mcrf::Viewport3D_add_voxel_layer, METH_VARARGS | METH_KEYWORDS,
     "add_voxel_layer(voxel_grid: VoxelGrid, z_index: int = 0) -> None\n\n"
     "Add a VoxelGrid as a renderable layer.\n\n"
     "Args:\n"
     "    voxel_grid: VoxelGrid object to render\n"
     "    z_index: Render order (lower = rendered first)"},
    {"remove_voxel_layer", (PyCFunction)mcrf::Viewport3D_remove_voxel_layer, METH_VARARGS,
     "remove_voxel_layer(voxel_grid: VoxelGrid, /) -> bool\n\n"
     "Remove a VoxelGrid layer from the viewport.\n\n"
     "Args:\n"
     "    voxel_grid: VoxelGrid object to remove\n\n"
     "Returns:\n"
     "    True if the layer was found and removed"},
    {"voxel_layer_count", (PyCFunction)mcrf::Viewport3D_voxel_layer_count, METH_NOARGS,
     "voxel_layer_count() -> int\n\n"
     "Get the number of voxel layers.\n\n"
     "Returns:\n"
     "    Number of voxel layers in the viewport"},

    // Voxel-to-Nav projection methods (Milestone 12)
    {"project_voxel_to_nav", (PyCFunction)mcrf::Viewport3D_project_voxel_to_nav, METH_VARARGS | METH_KEYWORDS,
     "project_voxel_to_nav(voxel_grid: VoxelGrid, headroom: int = 2, reference: float | None = None) -> None\n\n"
     "Project a VoxelGrid to the navigation grid.\n\n"
     "Each column of the voxel grid sets its navigation cell. The column's floor is\n"
     "its highest standing voxel whose top is at or below reference: a solid voxel\n"
     "with headroom air voxels above it, inside the grid (the grid's top counts as no\n"
     "air). A roof, or an upper storey, above the reference is skipped, so the\n"
     "reference picks the storey to project; None means no limit (the highest standing\n"
     "surface, which is the roof of a room with open sky above it). A column with a\n"
     "floor is walkable, its height is the floor's top and its cost the floor\n"
     "material's path_cost (0 is impassable); a column without one is not walkable.\n"
     "A cell is opaque only if an opaque voxel sits at eye level: headroom voxels\n"
     "above its own floor when walkable, else above the lowest floor among its 8\n"
     "neighbours, all taken at the same reference, so sight is judged per storey\n"
     "(see VoxelGrid.project_column).\n\n"
     "Args:\n"
     "    voxel_grid: VoxelGrid to project\n"
     "    headroom: Required air voxels above floor for walkability, and the\n"
     "        eye height for transparency (default: 2)\n"
     "    reference: World Y (the grid's offset included, as cell heights are). A\n"
     "        floor qualifies when its top is <= reference, so a cell's height, or an\n"
     "        entity's foot height, passed back selects its storey. None (default):\n"
     "        no limit. NaN raises ValueError."},
    {"project_all_voxels_to_nav", (PyCFunction)mcrf::Viewport3D_project_all_voxels_to_nav, METH_VARARGS | METH_KEYWORDS,
     "project_all_voxels_to_nav(headroom: int = 2, reference: float | None = None) -> None\n\n"
     "Project all voxel layers to the navigation grid.\n\n"
     "Resets navigation grid and projects each voxel layer in z_index order, as\n"
     "project_voxel_to_nav does one. Later layers (higher z_index) overwrite earlier ones.\n\n"
     "Args:\n"
     "    headroom: Required air voxels above floor for walkability (default: 2)\n"
     "    reference: World Y, the same for every layer: a floor qualifies when its top\n"
     "        is <= reference, so it picks the storey to project (see\n"
     "        project_voxel_to_nav). None (default): no limit. NaN raises ValueError."},
    {"clear_voxel_nav_region", (PyCFunction)mcrf::Viewport3D_clear_voxel_nav_region, METH_VARARGS,
     "clear_voxel_nav_region(voxel_grid: VoxelGrid, /) -> None\n\n"
     "Clear navigation cells in a voxel grid's footprint.\n\n"
     "Resets walkability, transparency, height, and cost to defaults\n"
     "for all nav cells corresponding to the voxel grid's XZ extent.\n\n"
     "Args:\n"
     "    voxel_grid: VoxelGrid whose nav region to clear"},
    {NULL}  // Sentinel
};

namespace mcrf {

// #441: the viewport also speaks for its entities: a pinned one through its pin, an
// unwrapped one (only the list holds it) directly.
int Viewport3D::traverseOwned(visitproc visit, void* arg)
{
    MCRF_VISIT(UIDrawable::traverseOwned(visit, arg));
    if (!entities_ || entities_.use_count() != 1) return 0;
    for (const auto& e : *entities_) {
        if (!e) continue;
        if (e->identity_pin.pinned()) {
            if (e->getViewport().get() == this) MCRF_VISIT(e->identity_pin.visit(visit, arg));
        } else if (e.use_count() == 1) {
            MCRF_VISIT(e->traverseOwned(visit, arg));
        }
    }
    return 0;
}

void Viewport3D::clearOwned()
{
    UIDrawable::clearOwned();
    if (!entities_ || entities_.use_count() != 1) return;
    std::vector<std::shared_ptr<Entity3D>> detach, descend;
    for (const auto& e : *entities_) {
        if (!e) continue;
        if (e->identity_pin.pinned()) {
            if (e->getViewport().get() == this) detach.push_back(e);
        } else if (e.use_count() == 1) {
            descend.push_back(e);
        }
    }
    for (auto& e : descend) e->clearOwned();
    for (auto& e : detach) e->setViewport(nullptr);
}

} // namespace mcrf
