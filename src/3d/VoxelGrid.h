// VoxelGrid.h - Dense 3D voxel array with material palette
// Part of McRogueFace 3D Extension - Milestones 9-11
#pragma once

#include "../Common.h"
#include "Math3D.h"
#include "MeshLayer.h"  // For MeshVertex (needed for std::vector<MeshVertex>)
#include <vector>
#include <string>
#include <stdexcept>
#include <cstdint>
#include <limits>
#include <atomic>

namespace mcrf {

// =============================================================================
// VoxelMaterial - Properties for a voxel material type
// =============================================================================

struct VoxelMaterial {
    std::string name;
    mcrf::Color color;           // Fallback solid color
    int spriteIndex = -1;      // Texture atlas index (-1 = use color)
    bool transparent = false;  // For FOV projection and face culling
    float pathCost = 1.0f;     // Navigation cost multiplier (0 = impassable)

    VoxelMaterial() : name("unnamed"), color(mcrf::Color::White) {}
    VoxelMaterial(const std::string& n, mcrf::Color c, int sprite = -1,
                  bool transp = false, float cost = 1.0f)
        : name(n), color(c), spriteIndex(sprite), transparent(transp), pathCost(cost) {}
};

// =============================================================================
// VoxelRegion - Portable voxel data for copy/paste operations (Milestone 11)
// =============================================================================

struct VoxelRegion {
    int width, height, depth;
    std::vector<uint8_t> data;

    VoxelRegion() : width(0), height(0), depth(0) {}
    VoxelRegion(int w, int h, int d) : width(w), height(h), depth(d),
        data(static_cast<size_t>(w) * h * d, 0) {}

    bool isValid() const { return width > 0 && height > 0 && depth > 0; }
    size_t totalVoxels() const { return static_cast<size_t>(width) * height * depth; }
};

// =============================================================================
// VoxelUploadStats - GPU upload counters for voxel layers (#619)
// =============================================================================
// Cumulative since process start, over every viewport. Written by the render pass
// (Viewport3D::renderVoxelLayers -> VoxelGrid::syncGPU), read by mcrfpy.get_metrics() as the
// voxel_* keys. Atomics because get_metrics may be called off the render thread.
// These are process globals rather than ProfilingMetrics fields; #624 owns moving the 3D
// counters into the published frame.
struct VoxelUploadStats {
    static std::atomic<uint64_t> uploads;       // glBufferData + glBufferSubData calls carrying voxel vertices
    static std::atomic<uint64_t> bytes;         // vertex bytes sent by those calls
    static std::atomic<uint64_t> reallocations; // uploads that (re)allocated buffer storage (glBufferData)
    static std::atomic<uint64_t> gridsDrawn;    // voxel grid draw calls (glDrawArrays)
};

// =============================================================================
// VoxelFormatError - serialized voxel data (.mcvg) that is not a valid grid (#722)
// =============================================================================
// Thrown by VoxelGrid::load / loadFromBuffer for malformed content; a file that cannot be
// read at all is a plain std::runtime_error. what() says what is wrong.
struct VoxelFormatError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// =============================================================================
// VoxelGrid - Dense 3D array of material IDs
// =============================================================================

class VoxelGrid {
public:
    // Size limits (#722), enforced by checkDimensions() for EVERY way a grid gets its size:
    // the constructor and load()/loadFromBuffer(). Each dimension is 1..MAX_DIMENSION and
    // width * height * depth is at most MAX_VOXELS (one byte per voxel: 256 MiB). Under these
    // limits every coordinate, and every product of two or three dimensions, fits an int.
    static constexpr int MAX_DIMENSION = 16384;
    static constexpr size_t MAX_VOXELS = size_t(1) << 28;
    /// Largest |scale| fillNoise accepts.
    static constexpr float MAX_NOISE_SCALE = 65536.0f;

    /// Throws std::invalid_argument (naming the dimensions and the limits) unless
    /// (w, h, d) is an allowed grid size. Returns w * h * d.
    static size_t checkDimensions(long long w, long long h, long long d);

private:
    int width_, height_, depth_;
    float cellSize_;
    std::vector<uint8_t> data_;          // Material ID per cell (0 = air)
    std::vector<VoxelMaterial> materials_;

    // Transform
    vec3 offset_;
    float rotation_ = 0.0f;  // yaw, degrees
    float pitch_ = 0.0f;     // degrees, positive = nose (+Z) up
    float roll_ = 0.0f;      // degrees, positive = right (-X) side down

    // Mesh caching (Milestones 10, 13)
    mutable bool meshDirty_ = true;
    mutable std::vector<MeshVertex> cachedVertices_;
    mutable uint64_t meshGeneration_ = 0;  // bumped by every rebuildMesh(); what the GPU copy is compared to
    bool greedyMeshing_ = false;  // Use greedy meshing algorithm
    bool visible_ = true;          // Visibility toggle for rendering

    // GPU copy of cachedVertices_ (#619). One vertex buffer per grid, shared by every viewport
    // the grid is a layer of (they all draw on the one render context). Uploaded by syncGPU()
    // only when meshGeneration_ moved on; never per frame.
    unsigned int vbo_ = 0;                // 0 = not created yet
    unsigned int vao_ = 0;                // reads vbo_; made with it (#731)
    size_t vboCapacityBytes_ = 0;         // storage allocated by the last glBufferData
    size_t gpuVertexCount_ = 0;           // vertices of the mesh the buffer holds
    uint64_t gpuGeneration_ = 0;          // meshGeneration_ the buffer holds; 0 = nothing uploaded
    uint64_t gpuUploadCount_ = 0;         // uploads of this grid since it was created

    // Index calculation (row-major: X varies fastest, then Y, then Z)
    // All in size_t (#722: width_ * height_ used to be an int product). Callers pass
    // coordinates that passed isValid(); the result is then < data_.size().
    inline size_t index(int x, int y, int z) const {
        return (static_cast<size_t>(z) * static_cast<size_t>(height_) + static_cast<size_t>(y)) *
                   static_cast<size_t>(width_) +
               static_cast<size_t>(x);
    }

public:
    // Constructor
    VoxelGrid(int w, int h, int d, float cellSize = 1.0f);
    ~VoxelGrid();

    // Owns a GL buffer (#619): not copyable.
    VoxelGrid(const VoxelGrid&) = delete;
    VoxelGrid& operator=(const VoxelGrid&) = delete;

    // Dimensions (read-only)
    int width() const { return width_; }
    int height() const { return height_; }
    int depth() const { return depth_; }
    float cellSize() const { return cellSize_; }
    size_t totalVoxels() const { return static_cast<size_t>(width_) * height_ * depth_; }

    // Per-voxel access
    uint8_t get(int x, int y, int z) const;
    void set(int x, int y, int z, uint8_t material);
    bool isValid(int x, int y, int z) const;

    // Material palette
    // Returns 1-indexed material ID (0 = air, always implicit)
    uint8_t addMaterial(const VoxelMaterial& mat);
    uint8_t addMaterial(const std::string& name, mcrf::Color color,
                        int spriteIndex = -1, bool transparent = false,
                        float pathCost = 1.0f);
    const VoxelMaterial& getMaterial(uint8_t id) const;
    size_t materialCount() const { return materials_.size(); }

    // Bulk operations - Basic
    void fill(uint8_t material);
    void clear() { fill(0); }
    void fillBox(int x0, int y0, int z0, int x1, int y1, int z1, uint8_t material);

    // Bulk operations - Milestone 11
    void fillBoxHollow(int x0, int y0, int z0, int x1, int y1, int z1,
                       uint8_t material, int thickness = 1);
    void fillSphere(int cx, int cy, int cz, int radius, uint8_t material);
    void fillCylinder(int cx, int cy, int cz, int radius, int height, uint8_t material);
    void fillNoise(int x0, int y0, int z0, int x1, int y1, int z1,
                   uint8_t material, float threshold = 0.5f,
                   float scale = 0.1f, unsigned int seed = 0);

    // Copy/paste operations - Milestone 11
    VoxelRegion copyRegion(int x0, int y0, int z0, int x1, int y1, int z1) const;
    void pasteRegion(const VoxelRegion& region, int x, int y, int z, bool skipAir = true);

    // Navigation projection - Milestone 12
    struct NavInfo {
        float height = 0.0f;
        bool walkable = false;
        bool transparent = true;
        float pathCost = 1.0f;
    };

    /// Project a single column to get navigation info (#670).
    /// The floor is the highest STANDING voxel at or below maxFloorY: a solid voxel with
    /// `headroom` air voxels above it inside the grid (the grid top counts as no air).
    /// With one, the column is walkable and `height` is its top. Without one it is not
    /// walkable, and `height`/`pathCost` are those of the highest solid voxel at or below
    /// maxFloorY (none: 0 and 1).
    /// @param x X coordinate in voxel grid
    /// @param z Z coordinate in voxel grid
    /// @param headroom Required air voxels above floor (default 2)
    /// @param maxFloorY Highest voxel y that may be the floor (see floorLimit); default: any
    /// @return Navigation info for this column
    NavInfo projectColumn(int x, int z, int headroom = 2,
                          int maxFloorY = std::numeric_limits<int>::max()) const;

    /// The y of a column's floor under projectColumn's rule: the highest solid voxel
    /// y <= maxFloorY with `headroom` air voxels above it inside the grid, or -1 if there
    /// is none. x, z must be in bounds.
    int columnFloor(int x, int z, int headroom, int maxFloorY) const;

    /// The highest voxel y whose top surface, (y + 1) * cellSize + yOffset -- the height
    /// projectColumn reports, plus yOffset -- is at or below `reference`; -1 if none.
    /// Compared in double, so a reported height passed back selects its own floor.
    /// `reference` must not be NaN; +infinity allows every layer.
    int floorLimit(double reference, float yOffset = 0.0f) const;

    // Transform
    void setOffset(const vec3& offset) { offset_ = offset; }
    void setOffset(float x, float y, float z) { offset_ = vec3(x, y, z); }
    vec3 getOffset() const { return offset_; }
    void setRotation(float degrees) { rotation_ = degrees; }
    float getRotation() const { return rotation_; }
    void setPitch(float degrees) { pitch_ = degrees; }
    float getPitch() const { return pitch_; }
    void setRoll(float degrees) { roll_ = degrees; }
    float getRoll() const { return roll_; }
    mat4 getModelMatrix() const;

    // Statistics
    size_t countNonAir() const;
    size_t countMaterial(uint8_t material) const;

    // Mesh caching (Milestones 10, 13)
    /// Mark mesh as needing rebuild (called automatically by set/fill operations)
    void markDirty() { meshDirty_ = true; }

    /// Check if mesh needs rebuild
    bool isMeshDirty() const { return meshDirty_; }

    /// Get vertices for rendering (rebuilds mesh if dirty)
    const std::vector<MeshVertex>& getVertices() const;

    /// Force immediate mesh rebuild
    void rebuildMesh() const;

    // GPU buffer (#619)
    /// Bring the grid's vertex buffer up to date with its mesh: rebuilds the mesh if it is
    /// dirty, then uploads it if the buffer holds an older mesh (or none). A mesh that fits
    /// the buffer's storage is written with glBufferSubData; a larger one reallocates with
    /// glBufferData. An unchanged mesh costs nothing. Must be called on the render thread
    /// with the GL context current. Leaves GL_ARRAY_BUFFER unbound.
    /// @throws std::runtime_error if GL will not create a buffer
    /// @return number of vertices to draw from gpuBuffer() (0 = nothing to draw)
    size_t syncGPU();

    /// The grid's vertex buffer name (0 until the first non-empty syncGPU()).
    unsigned int gpuBuffer() const { return vbo_; }

    /// The vertex array that reads gpuBuffer() (#731): bind it around a draw of the grid.
    unsigned int gpuVertexArray() const { return vao_; }

    /// Uploads of this grid's mesh to the GPU since the grid was created.
    uint64_t gpuUploadCount() const { return gpuUploadCount_; }

    /// Get vertex count after mesh generation
    size_t vertexCount() const { return cachedVertices_.size(); }

    /// Enable/disable greedy meshing (Milestone 13)
    /// Greedy meshing merges coplanar faces to reduce vertex count
    void setGreedyMeshing(bool enabled) { greedyMeshing_ = enabled; markDirty(); }
    bool isGreedyMeshingEnabled() const { return greedyMeshing_; }

    /// Show/hide this voxel grid in rendering
    void setVisible(bool v) { visible_ = v; }
    bool isVisible() const { return visible_; }

    // Memory info (for debugging)
    size_t memoryUsageBytes() const {
        return data_.size() + materials_.size() * sizeof(VoxelMaterial);
    }

    // Serialization (Milestone 14)
    /// Save voxel grid to binary file
    /// @param path File path to save to
    /// @return true on success
    bool save(const std::string& path) const;

    /// Load voxel grid from binary file, replacing size, cell size, materials and voxels.
    /// On any failure the grid is unchanged.
    /// @param path File path to load from
    /// @throws VoxelFormatError if the content is not a valid grid (see loadFromBuffer)
    /// @throws std::runtime_error if the file cannot be read
    void load(const std::string& path);

    /// Save to memory buffer
    /// @param buffer Output buffer (resized as needed)
    /// @return true on success
    bool saveToBuffer(std::vector<uint8_t>& buffer) const;

    /// Load from memory buffer. On any failure the grid is unchanged.
    /// The data must be exactly one grid: dimensions within the limits above, a finite
    /// positive cell size, and RLE voxel data that fills the grid exactly and ends the buffer.
    /// @param data Buffer to load from
    /// @param size Buffer size
    /// @throws VoxelFormatError saying what is wrong
    void loadFromBuffer(const uint8_t* data, size_t size);
};

} // namespace mcrf
