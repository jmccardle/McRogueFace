// MeshLayer.h - Static 3D geometry layer for Viewport3D
// Supports terrain generation from HeightMap and height-based texture mapping

#pragma once

#include "Common.h"
#include "Math3D.h"
#include <array>
#include <memory>
#include <string>
#include <vector>
#include <unordered_map>
#include <cstdint>
#include <libtcod.h>  // For TCOD_heightmap_t

// Forward declarations
class PyTexture;  // global namespace, as PyTexture.h declares it

namespace mcrf {
class Viewport3D;
class Model3D;
}

namespace mcrf {

// =============================================================================
// MeshVertex - Vertex format matching Viewport3D's shader attributes
// =============================================================================

struct MeshVertex {
    vec3 position;   // 12 bytes
    vec2 texcoord;   // 8 bytes
    vec3 normal;     // 12 bytes
    vec4 color;      // 16 bytes (RGBA as floats 0-1)
    // Total: 48 bytes per vertex

    MeshVertex()
        : position(0, 0, 0)
        , texcoord(0, 0)
        , normal(0, 1, 0)
        , color(1, 1, 1, 1)
    {}

    MeshVertex(const vec3& pos, const vec2& uv, const vec3& norm, const vec4& col)
        : position(pos), texcoord(uv), normal(norm), color(col)
    {}
};

// The vertex array object for a buffer of MeshVertex (#731): position, texcoord, normal and
// colour at Shader3D's attribute locations, read from `vbo`, with `ebo` (0: none) as its
// element buffer. Every 3D vertex buffer has one, made with the buffer (on the render context,
// in a draw: a VAO is not shared between contexts) and bound around each draw of it, which a
// core-profile context requires. Leaves no vertex array bound. Returns 0 without GL.
unsigned int createMeshVertexArray(unsigned int vbo, unsigned int ebo = 0);

// Deletes `vao` (if not 0 and GL is ready) and sets it to 0.
void deleteVertexArray(unsigned int& vao);

// =============================================================================
// TextureRange - Height-based texture selection from sprite sheet
// =============================================================================

struct TextureRange {
    float minHeight;        // Minimum normalized height (0-1)
    float maxHeight;        // Maximum normalized height (0-1)
    int spriteIndex;        // Index into sprite sheet

    TextureRange() : minHeight(0), maxHeight(1), spriteIndex(0) {}
    TextureRange(float min, float max, int index)
        : minHeight(min), maxHeight(max), spriteIndex(index) {}
};

// =============================================================================
// MeshInstance - Instance of a Model3D placed in the world
// =============================================================================

struct MeshInstance {
    std::shared_ptr<Model3D> model;       // The model to render
    vec3 position;                         // World position
    float rotation = 0.0f;                 // Yaw: Y-axis rotation in degrees
    float pitch = 0.0f;                    // Degrees, positive = nose up (#610)
    float roll = 0.0f;                     // Degrees, positive = right side down (#610)
    vec3 scale = vec3(1.0f, 1.0f, 1.0f);  // Scale factors
    bool tinted = false;                   // Multiply `tint` into the vertex colour (#609)
    vec4 tint = vec4(1.0f, 1.0f, 1.0f, 1.0f);
    bool visible = true;                   // Hidden instances are skipped when drawing (#620)
    uint64_t id = 0;                       // Stable id within its layer, never reused (#620)

    MeshInstance()
        : model(nullptr), position(0, 0, 0), rotation(0.0f), scale(1.0f, 1.0f, 1.0f)
    {}

    MeshInstance(std::shared_ptr<Model3D> m, const vec3& pos, float rot = 0.0f, const vec3& s = vec3(1, 1, 1))
        : model(m), position(pos), rotation(rot), scale(s)
    {}
};

// =============================================================================
// MeshLayer - Container for static 3D geometry
// =============================================================================

// Terrain draw statistics for one mesh-layer pass (#618). Owned by the caller of
// MeshLayer::render (each Viewport3D keeps its own); only heightmap terrain counts, a plane
// or an instance-only layer adds nothing.
struct MeshLayerStats {
    int terrainDraws = 0;     // glDrawArrays calls for heightmap terrain
    int chunksTotal = 0;      // terrain chunks considered (1 per unchunked terrain)
    int chunksVisible = 0;    // chunks drawn
    int chunksCulled = 0;     // chunks skipped by the frustum test
    void reset() { *this = MeshLayerStats(); }
};

class MeshLayer {
public:
    // Terrain chunking (#618). chunk size is in quads per chunk side; 0 = one unchunked draw.
    // A layer that was never told uses the process defaults, which the env vars
    // MCRF_TERRAIN_CHUNK_SIZE / MCRF_TERRAIN_CULL can override (for A/B benchmarks).
    static constexpr int kDefaultChunkSize = 16;
    static int defaultChunkSize();
    static bool defaultCulling();
    void setChunkSize(int quads) { if (quads < 0) quads = 0; if (quads != getChunkSize()) dirty_ = true; chunkSize_ = quads; }
    int getChunkSize() const { return chunkSize_ < 0 ? defaultChunkSize() : chunkSize_; }
    void setCulling(bool c) { culling_ = c ? 1 : 0; }
    bool getCulling() const { return culling_ < 0 ? defaultCulling() : culling_ != 0; }
    /// Chunks the terrain splits into with the current chunk size (0 when unchunked or no terrain).
    size_t getChunkCount() const;

    MeshLayer();
    MeshLayer(const std::string& name, int zIndex = 0);
    ~MeshLayer();

    // #645: a MeshLayer is an identity object (always held by shared_ptr, one Python
    // wrapper keyed on serial_number), so it is neither copied nor moved.
    MeshLayer(const MeshLayer&) = delete;
    MeshLayer& operator=(const MeshLayer&) = delete;
    MeshLayer(MeshLayer&&) = delete;
    MeshLayer& operator=(MeshLayer&&) = delete;

    // Wrapper-cache key (#645); unregistered in ~MeshLayer.
    uint64_t serial_number = 0;

    // =========================================================================
    // Core Properties
    // =========================================================================

    const std::string& getName() const { return name_; }
    void setName(const std::string& name) { name_ = name; }

    int getZIndex() const { return zIndex_; }
    void setZIndex(int z) { zIndex_ = z; }

    bool isVisible() const { return visible_; }
    void setVisible(bool v) { visible_ = v; }

    // Texture (sprite sheet for height-based mapping)
    // Shared with the Python Texture, so the sheet outlives a script's last reference to it (#671).
    // Drawn on the terrain only; nullptr draws the terrain from its vertex colours.
    void setTexture(std::shared_ptr<PyTexture> tex) { texture_ = std::move(tex); }
    const std::shared_ptr<PyTexture>& getTexture() const { return texture_; }

    // Sprite sheet configuration (for texture ranges). Throws std::invalid_argument on a
    // non-positive count (#671 part 3: it used to clamp to 1).
    void setSpriteSheetLayout(int tilesPerRow, int tilesPerCol);
    bool hasSpriteSheetLayout() const { return layoutSet_; }
    int getTilesPerRow() const { return tilesPerRow_; }
    int getTilesPerCol() const { return tilesPerCol_; }

    // =========================================================================
    // Mesh Generation
    // =========================================================================

    /// Build terrain mesh from HeightMap
    /// @param heightmap libtcod heightmap pointer
    /// @param yScale Vertical exaggeration factor
    /// @param cellSize World-space size of each grid cell
    void buildFromHeightmap(TCOD_heightmap_t* heightmap, float yScale, float cellSize);

    /// Build a flat plane (for floors, water, etc.)
    /// @param width World-space width (X axis)
    /// @param depth World-space depth (Z axis)
    /// @param y World-space height
    void buildPlane(float width, float depth, float y = 0.0f);

    /// Apply height-based texture ranges
    /// Updates vertex UVs based on stored height data. Throws std::invalid_argument (nothing is
    /// changed) when: no layout is set, the layer has no texture (its size sets the half-texel inset), there is no terrain, `ranges` is empty or a range is
    /// malformed (non-finite, min > max, sprite index outside the layout), or a terrain cell's
    /// mean height falls in no range.
    void applyTextureRanges(const std::vector<TextureRange>& ranges);

    /// Apply per-vertex colors from RGB heightmaps
    /// Each heightmap provides one color channel (values 0-1 map to intensity)
    /// @param rMap Red channel heightmap (must match terrain dimensions)
    /// @param gMap Green channel heightmap
    /// @param bMap Blue channel heightmap
    void applyColorMap(TCOD_heightmap_t* rMap, TCOD_heightmap_t* gMap, TCOD_heightmap_t* bMap);

    /// Clear all geometry
    void clear();

    // =========================================================================
    // Mesh Instances (Model3D placement)
    // =========================================================================

    /// Add a Model3D instance at a world position
    /// @param model The Model3D to render
    /// @param pos World position
    /// @param rotation Y-axis rotation in degrees
    /// @param scale Scale factor (uniform or per-axis)
    /// @param tint Optional colour multiplied into the instance's vertex colour (nullptr = none)
    /// @return The instance's id: stable for the instance's life, never reused (#620)
    uint64_t addMesh(std::shared_ptr<Model3D> model, const vec3& pos,
                     float rotation = 0.0f, const vec3& scale = vec3(1, 1, 1),
                     const vec4* tint = nullptr, float pitch = 0.0f, float roll = 0.0f);

    /// Remove a mesh instance by id. Other instances keep their ids.
    /// @return false if no instance has that id
    bool removeMesh(uint64_t id);

    /// Clear all mesh instances (every id becomes invalid)
    void clearMeshes();

    /// Get number of mesh instances
    size_t getMeshInstanceCount() const { return meshInstances_.size(); }

    /// The instance with this id, or nullptr. The pointer is valid until the next
    /// add/remove/clear on this layer: hold the id, not the pointer.
    MeshInstance* findMesh(uint64_t id);
    const MeshInstance* findMesh(uint64_t id) const;

    // =========================================================================
    // Collision Helpers
    // =========================================================================

    /// The viewport this layer is attached to (#645). Weak: a layer the user still
    /// holds outlives its viewport and then reports none. Set only by the attach/detach
    /// choke points (PyMeshLayer::join / Viewport3D::removeLayer).
    void setViewport(const std::shared_ptr<Viewport3D>& vp) { viewport_ = vp; }
    void clearViewport() { viewport_.reset(); }
    std::shared_ptr<Viewport3D> getViewport() const { return viewport_.lock(); }
    bool isAttachedTo(const Viewport3D* vp) const;

    /// Mark grid cells as blocking for pathfinding/FOV
    /// @param gridX Grid X coordinate (top-left of footprint)
    /// @param gridZ Grid Z coordinate (top-left of footprint)
    /// @param footprintW Footprint width in cells
    /// @param footprintD Footprint depth in cells
    /// @param walkable Set cells walkable state
    /// @param transparent Set cells transparent state
    void placeBlocking(int gridX, int gridZ, int footprintW, int footprintD,
                       bool walkable = false, bool transparent = false);

    /// A rectangle of navigation cells: top-left (x, z) and size (w, d)
    struct CellRect { int x, z, w, d; };

    /// Mark the cells under a model placed as add_mesh places it (#671): its bounds,
    /// scaled, yawed by `rotation` degrees and moved to worldPos, projected on XZ.
    /// Cells off the grid are left out of the returned rectangle.
    /// @throws std::invalid_argument no model, or the footprint is wholly off the grid
    /// @throws std::logic_error the layer is detached, or the viewport has no grid
    /// @return the cells marked
    CellRect placeBlockingAuto(std::shared_ptr<Model3D> model, const vec3& worldPos,
                               float rotation, const vec3& scale,
                               bool walkable = false, bool transparent = false);

    // =========================================================================
    // GPU Upload and Rendering
    // =========================================================================

    /// Upload vertex data to GPU
    /// Call after modifying vertices or when dirty_ flag is set
    void uploadToGPU();

    /// Render this layer
    /// @param shader Shader program handle (for mesh instances)
    /// @param model Model transformation matrix
    /// @param view View matrix from camera
    /// @param projection Projection matrix from camera
    void render(unsigned int shader, const mat4& model, const mat4& view, const mat4& projection,
                MeshLayerStats* stats = nullptr);

    /// Get model matrix (identity by default, override for positioned layers)
    mat4 getModelMatrix() const { return modelMatrix_; }
    void setModelMatrix(const mat4& m) { modelMatrix_ = m; }

    // =========================================================================
    // Statistics
    // =========================================================================

    size_t getVertexCount() const { return vertices_.size(); }
    // One (u0, v0, u1, v1) UV rectangle per 6-vertex terrain quad, in the order
    // buildFromHeightmap emits them. Diagnostic for tests: it is how the
    // half-texel sprite inset is verified (screenshots cannot see it under
    // nearest filtering). Empty when the layer has no terrain.
    std::vector<std::array<float, 4>> terrainQuadUVs() const;
    // Dimensions of the heightmap the terrain was built from (0 before any build)
    int getTerrainWidth() const { return heightmapWidth_; }
    int getTerrainDepth() const { return heightmapHeight_; }
    bool isDirty() const { return dirty_; }

private:
    // Identity
    std::string name_;
    int zIndex_ = 0;
    bool visible_ = true;

    // Geometry data (CPU side)
    std::vector<MeshVertex> vertices_;
    std::vector<float> heightData_;  // Original heights for texture range re-application
    int heightmapWidth_ = 0;
    int heightmapHeight_ = 0;

    // Terrain chunks (#618): the VBO is laid out chunk-major so each chunk is one contiguous
    // glDrawArrays range; CPU-side vertices_ keeps its quad order (other code indexes it).
    // The upload writes chunk by chunk through a chunk-sized scratch buffer, never a full copy.
    struct TerrainChunk {
        int firstVertex = 0;
        int vertexCount = 0;
        vec3 bmin, bmax;   // layer-local AABB
    };
    std::vector<TerrainChunk> chunks_;
    bool canChunk(int cs) const;
    size_t vboBytes_ = 0;  // size of the VBO store, to reuse it across dirty uploads
    int chunkSize_ = -1;   // -1 = use default
    int culling_ = -1;     // -1 = use default

    // GPU resources
    unsigned int vbo_ = 0;
    unsigned int vao_ = 0;   // reads vbo_ (#731)
    bool dirty_ = false;  // Needs GPU re-upload

    // Texture
    std::shared_ptr<PyTexture> texture_;
    int tilesPerRow_ = 1;
    int tilesPerCol_ = 1;
    bool layoutSet_ = false;  // setSpriteSheetLayout was called

    // Transform
    mat4 modelMatrix_ = mat4::identity();

    // Mesh instances (Model3D placements). Dense for drawing; meshIndex_ maps an
    // instance's stable id to its slot (#620). Removal swaps the last instance into
    // the hole, so draw order is not stable, ids are.
    std::vector<MeshInstance> meshInstances_;
    std::unordered_map<uint64_t, size_t> meshIndex_;
    uint64_t nextMeshId_ = 1;

    // Parent viewport (#645): weak, see setViewport()
    std::weak_ptr<Viewport3D> viewport_;

    // Helper methods
    void cleanupGPU();
    vec3 computeFaceNormal(const vec3& v0, const vec3& v1, const vec3& v2);
    void computeVertexNormals();

    // Render mesh instances
    void renderMeshInstances(unsigned int shader, const mat4& view, const mat4& projection);
};

} // namespace mcrf
