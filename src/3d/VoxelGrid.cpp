// VoxelGrid.cpp - Dense 3D voxel array implementation
// Part of McRogueFace 3D Extension - Milestones 9-11

#include "VoxelGrid.h"
#include "VoxelMesher.h"
#include "MeshLayer.h"  // For MeshVertex
#include "NavSource.h"
#include <cmath>
#include <algorithm>
#include <cstring>   // For memcpy, memcmp
#include <fstream>   // For file I/O
#include "../platform/GLContext.h"  // #619: gl::isGLReady

// GL headers based on backend
#if defined(MCRF_SDL2)
    #ifdef __EMSCRIPTEN__
        #include <GLES3/gl3.h>   // WebGL 2: vertex arrays (#731)
    #else
        #include <GL/gl.h>
        #include <GL/glext.h>
    #endif
    #define MCRF_HAS_GL 1
#elif !defined(MCRF_BACKEND_NULL)
    #include <glad/glad.h>
    #define MCRF_HAS_GL 1
#endif

namespace mcrf {

// Static air material for out-of-bounds or ID=0 queries
static VoxelMaterial airMaterial{"air", mcrf::Color::Transparent, -1, true, 0.0f};

std::atomic<uint64_t> VoxelUploadStats::uploads{0};
std::atomic<uint64_t> VoxelUploadStats::bytes{0};
std::atomic<uint64_t> VoxelUploadStats::reallocations{0};
std::atomic<uint64_t> VoxelUploadStats::gridsDrawn{0};

// =============================================================================
// Constructor
// =============================================================================

size_t VoxelGrid::checkDimensions(long long w, long long h, long long d) {
    // Each dimension first, so the product below cannot overflow (at most 2^42).
    const bool each = w >= 1 && w <= MAX_DIMENSION && h >= 1 && h <= MAX_DIMENSION &&
                      d >= 1 && d <= MAX_DIMENSION;
    if (!each || static_cast<unsigned long long>(w) * h * d > MAX_VOXELS) {
        throw std::invalid_argument(
            "VoxelGrid dimensions " + std::to_string(w) + " x " + std::to_string(h) + " x " +
            std::to_string(d) + " are not allowed: each dimension must be 1.." +
            std::to_string(MAX_DIMENSION) + " and width * height * depth at most " +
            std::to_string(MAX_VOXELS));
    }
    return static_cast<size_t>(w) * static_cast<size_t>(h) * static_cast<size_t>(d);
}

VoxelGrid::VoxelGrid(int w, int h, int d, float cellSize)
    : width_(w), height_(h), depth_(d), cellSize_(cellSize),
      offset_(0, 0, 0), rotation_(0.0f)
{
    const size_t totalSize = checkDimensions(w, h, d);
    if (!std::isfinite(cellSize) || cellSize <= 0.0f) {
        throw std::invalid_argument("VoxelGrid cell size must be a positive finite number");
    }

    // Allocate dense array, initialized to air (0)
    data_.resize(totalSize, 0);
}

// =============================================================================
// Per-voxel access
// =============================================================================

bool VoxelGrid::isValid(int x, int y, int z) const {
    return x >= 0 && x < width_ &&
           y >= 0 && y < height_ &&
           z >= 0 && z < depth_;
}

uint8_t VoxelGrid::get(int x, int y, int z) const {
    if (!isValid(x, y, z)) {
        return 0;  // Out of bounds returns air
    }
    return data_[index(x, y, z)];
}

void VoxelGrid::set(int x, int y, int z, uint8_t material) {
    if (!isValid(x, y, z)) {
        return;  // Out of bounds is no-op
    }
    data_[index(x, y, z)] = material;
    meshDirty_ = true;
}

// =============================================================================
// Material palette
// =============================================================================

uint8_t VoxelGrid::addMaterial(const VoxelMaterial& mat) {
    if (materials_.size() >= 255) {
        throw std::runtime_error("Material palette full (max 255 materials)");
    }
    materials_.push_back(mat);
    return static_cast<uint8_t>(materials_.size());  // 1-indexed
}

uint8_t VoxelGrid::addMaterial(const std::string& name, mcrf::Color color,
                               int spriteIndex, bool transparent, float pathCost) {
    return addMaterial(VoxelMaterial(name, color, spriteIndex, transparent, pathCost));
}

const VoxelMaterial& VoxelGrid::getMaterial(uint8_t id) const {
    if (id == 0 || id > materials_.size()) {
        return airMaterial;
    }
    return materials_[id - 1];  // 1-indexed, so ID 1 = materials_[0]
}

// =============================================================================
// Bulk operations
// =============================================================================

void VoxelGrid::fill(uint8_t material) {
    std::fill(data_.begin(), data_.end(), material);
    meshDirty_ = true;
}

// =============================================================================
// Transform
// =============================================================================

mat4 VoxelGrid::getModelMatrix() const {
    // T(offset) * Ry(yaw) * Rx(-pitch) * Rz(roll): the grid rotates about its offset origin
    mat4 translation = mat4::translate(offset_);
    mat4 rotation = mat4::fromYawPitchRoll(rotation_ * DEG_TO_RAD, pitch_ * DEG_TO_RAD, roll_ * DEG_TO_RAD);
    return translation * rotation;
}

// =============================================================================
// Statistics
// =============================================================================

size_t VoxelGrid::countNonAir() const {
    size_t count = 0;
    for (uint8_t v : data_) {
        if (v != 0) {
            count++;
        }
    }
    return count;
}

size_t VoxelGrid::countMaterial(uint8_t material) const {
    size_t count = 0;
    for (uint8_t v : data_) {
        if (v == material) {
            count++;
        }
    }
    return count;
}

// =============================================================================
// fillBox (Milestone 10)
// =============================================================================

void VoxelGrid::fillBox(int x0, int y0, int z0, int x1, int y1, int z1, uint8_t material) {
    // Ensure proper ordering (min to max)
    if (x0 > x1) std::swap(x0, x1);
    if (y0 > y1) std::swap(y0, y1);
    if (z0 > z1) std::swap(z0, z1);

    // Clamp to valid range
    x0 = std::max(0, std::min(x0, width_ - 1));
    x1 = std::max(0, std::min(x1, width_ - 1));
    y0 = std::max(0, std::min(y0, height_ - 1));
    y1 = std::max(0, std::min(y1, height_ - 1));
    z0 = std::max(0, std::min(z0, depth_ - 1));
    z1 = std::max(0, std::min(z1, depth_ - 1));

    for (int z = z0; z <= z1; z++) {
        for (int y = y0; y <= y1; y++) {
            for (int x = x0; x <= x1; x++) {
                data_[index(x, y, z)] = material;
            }
        }
    }
    meshDirty_ = true;
}

// =============================================================================
// Bulk Operations - Milestone 11
// =============================================================================

void VoxelGrid::fillBoxHollow(int x0, int y0, int z0, int x1, int y1, int z1,
                               uint8_t material, int thickness) {
    // Ensure proper ordering (min to max)
    if (x0 > x1) std::swap(x0, x1);
    if (y0 > y1) std::swap(y0, y1);
    if (z0 > z1) std::swap(z0, z1);

    // Fill entire box with material
    fillBox(x0, y0, z0, x1, y1, z1, material);

    // Carve out interior (inset by thickness on all sides). In 64 bits: the corners may be
    // anywhere in int's range (#722). When there is an interior, x0 <= ix0 <= ix1 <= x1,
    // so its corners fit an int again.
    const long long t = thickness;
    const long long ix0 = x0 + t, iy0 = y0 + t, iz0 = z0 + t;
    const long long ix1 = x1 - t, iy1 = y1 - t, iz1 = z1 - t;

    // Only carve if there's interior space
    if (t >= 0 && ix0 <= ix1 && iy0 <= iy1 && iz0 <= iz1) {
        fillBox(static_cast<int>(ix0), static_cast<int>(iy0), static_cast<int>(iz0),
                static_cast<int>(ix1), static_cast<int>(iy1), static_cast<int>(iz1), 0);  // Air
    }
    // meshDirty_ already set by fillBox calls
}

// The part of [lo, hi] (64-bit, any values) inside [0, size - 1]; empty when first > last.
namespace {
    struct Span { int first, last; };
    inline Span clipSpan(long long lo, long long hi, int size) {
        const long long first = std::max<long long>(lo, 0);
        const long long last = std::min<long long>(hi, static_cast<long long>(size) - 1);
        if (first > last) return {0, -1};
        return {static_cast<int>(first), static_cast<int>(last)};
    }
}

// fillSphere / fillCylinder take a centre and extents anywhere in int's range (#722). The
// loops run over the part of the shape's bounding box inside the grid, and distances are
// computed in 64 bits: nothing overflows, and a huge radius costs no more than the grid.
// Inside the clipped box every |d| is at most the radius (< 2^31), so a square is below
// 2^62 and the sum of three below 2^64: unsigned 64-bit arithmetic is exact.
namespace {
    inline unsigned long long sq(long long d) {
        const unsigned long long a = static_cast<unsigned long long>(d < 0 ? -d : d);
        return a * a;
    }
}
void VoxelGrid::fillSphere(int cx, int cy, int cz, int radius, uint8_t material) {
    if (radius < 0) return;
    const long long r = radius;
    const unsigned long long r2 = sq(r);
    const Span xs = clipSpan(cx - r, cx + r, width_);
    const Span ys = clipSpan(cy - r, cy + r, height_);
    const Span zs = clipSpan(cz - r, cz + r, depth_);

    for (int z = zs.first; z <= zs.last; z++) {
        for (int y = ys.first; y <= ys.last; y++) {
            for (int x = xs.first; x <= xs.last; x++) {
                if (sq(static_cast<long long>(x) - cx) + sq(static_cast<long long>(y) - cy) +
                        sq(static_cast<long long>(z) - cz) <= r2) {
                    data_[index(x, y, z)] = material;
                }
            }
        }
    }
    meshDirty_ = true;
}

void VoxelGrid::fillCylinder(int cx, int cy, int cz, int radius, int height, uint8_t material) {
    if (radius < 0 || height < 1) return;
    const long long r = radius;
    const unsigned long long r2 = sq(r);
    const Span xs = clipSpan(cx - r, cx + r, width_);
    const Span ys = clipSpan(cy, static_cast<long long>(cy) + height - 1, height_);
    const Span zs = clipSpan(cz - r, cz + r, depth_);

    for (int y = ys.first; y <= ys.last; y++) {
        for (int z = zs.first; z <= zs.last; z++) {
            for (int x = xs.first; x <= xs.last; x++) {
                if (sq(static_cast<long long>(x) - cx) + sq(static_cast<long long>(z) - cz) <= r2) {
                    data_[index(x, y, z)] = material;
                }
            }
        }
    }
    meshDirty_ = true;
}

// Simple 3D noise implementation (hash-based, similar to value noise)
namespace {
    // Simple hash function for noise
    inline unsigned int hash3D(int x, int y, int z, unsigned int seed) {
        unsigned int h = seed;
        h ^= static_cast<unsigned int>(x) * 374761393u;
        h ^= static_cast<unsigned int>(y) * 668265263u;
        h ^= static_cast<unsigned int>(z) * 2147483647u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return h;
    }

    // Convert hash to 0-1 float
    inline float hashToFloat(unsigned int h) {
        return static_cast<float>(h & 0xFFFFFF) / static_cast<float>(0xFFFFFF);
    }

    // Linear interpolation
    inline float lerp(float a, float b, float t) {
        return a + t * (b - a);
    }

    // Smoothstep for smoother interpolation
    inline float smoothstep(float t) {
        return t * t * (3.0f - 2.0f * t);
    }

    // 3D value noise
    float noise3D(float x, float y, float z, unsigned int seed) {
        int xi = static_cast<int>(std::floor(x));
        int yi = static_cast<int>(std::floor(y));
        int zi = static_cast<int>(std::floor(z));

        float xf = x - xi;
        float yf = y - yi;
        float zf = z - zi;

        // Smoothstep the fractions
        float u = smoothstep(xf);
        float v = smoothstep(yf);
        float w = smoothstep(zf);

        // Hash corners of the unit cube
        float c000 = hashToFloat(hash3D(xi, yi, zi, seed));
        float c100 = hashToFloat(hash3D(xi + 1, yi, zi, seed));
        float c010 = hashToFloat(hash3D(xi, yi + 1, zi, seed));
        float c110 = hashToFloat(hash3D(xi + 1, yi + 1, zi, seed));
        float c001 = hashToFloat(hash3D(xi, yi, zi + 1, seed));
        float c101 = hashToFloat(hash3D(xi + 1, yi, zi + 1, seed));
        float c011 = hashToFloat(hash3D(xi, yi + 1, zi + 1, seed));
        float c111 = hashToFloat(hash3D(xi + 1, yi + 1, zi + 1, seed));

        // Trilinear interpolation
        float x00 = lerp(c000, c100, u);
        float x10 = lerp(c010, c110, u);
        float x01 = lerp(c001, c101, u);
        float x11 = lerp(c011, c111, u);

        float y0 = lerp(x00, x10, v);
        float y1 = lerp(x01, x11, v);

        return lerp(y0, y1, w);
    }
}

void VoxelGrid::fillNoise(int x0, int y0, int z0, int x1, int y1, int z1,
                           uint8_t material, float threshold, float scale, unsigned int seed) {
    // noise3D() converts coordinate * scale to an int: bound it (#722). A coordinate is
    // below MAX_DIMENSION, so the product stays below 2^30.
    if (!std::isfinite(scale) || std::fabs(scale) > MAX_NOISE_SCALE) {
        throw std::invalid_argument("fill_noise scale must be a finite number of magnitude at most 65536");
    }
    if (std::isnan(threshold)) {
        throw std::invalid_argument("fill_noise threshold must not be NaN");
    }
    // Ensure proper ordering
    if (x0 > x1) std::swap(x0, x1);
    if (y0 > y1) std::swap(y0, y1);
    if (z0 > z1) std::swap(z0, z1);

    // Clamp to valid range
    x0 = std::max(0, std::min(x0, width_ - 1));
    x1 = std::max(0, std::min(x1, width_ - 1));
    y0 = std::max(0, std::min(y0, height_ - 1));
    y1 = std::max(0, std::min(y1, height_ - 1));
    z0 = std::max(0, std::min(z0, depth_ - 1));
    z1 = std::max(0, std::min(z1, depth_ - 1));

    for (int z = z0; z <= z1; z++) {
        for (int y = y0; y <= y1; y++) {
            for (int x = x0; x <= x1; x++) {
                float n = noise3D(x * scale, y * scale, z * scale, seed);
                if (n > threshold) {
                    data_[index(x, y, z)] = material;
                }
            }
        }
    }
    meshDirty_ = true;
}

// =============================================================================
// Copy/Paste Operations - Milestone 11
// =============================================================================

VoxelRegion VoxelGrid::copyRegion(int x0, int y0, int z0, int x1, int y1, int z1) const {
    // Ensure proper ordering
    if (x0 > x1) std::swap(x0, x1);
    if (y0 > y1) std::swap(y0, y1);
    if (z0 > z1) std::swap(z0, z1);

    // Clamp to valid range
    x0 = std::max(0, std::min(x0, width_ - 1));
    x1 = std::max(0, std::min(x1, width_ - 1));
    y0 = std::max(0, std::min(y0, height_ - 1));
    y1 = std::max(0, std::min(y1, height_ - 1));
    z0 = std::max(0, std::min(z0, depth_ - 1));
    z1 = std::max(0, std::min(z1, depth_ - 1));

    int rw = x1 - x0 + 1;
    int rh = y1 - y0 + 1;
    int rd = z1 - z0 + 1;

    VoxelRegion region(rw, rh, rd);

    for (int rz = 0; rz < rd; rz++) {
        for (int ry = 0; ry < rh; ry++) {
            for (int rx = 0; rx < rw; rx++) {
                int sx = x0 + rx;
                int sy = y0 + ry;
                int sz = z0 + rz;
                size_t ri = (static_cast<size_t>(rz) * rh + ry) * rw + rx;
                region.data[ri] = get(sx, sy, sz);
            }
        }
    }

    return region;
}

void VoxelGrid::pasteRegion(const VoxelRegion& region, int x, int y, int z, bool skipAir) {
    if (!region.isValid()) return;
    if (region.data.size() != region.totalVoxels()) {
        throw std::invalid_argument("VoxelRegion data does not match its size");
    }

    // The part of the region that lands inside the grid, as region coordinates. In 64 bits:
    // the position may be anywhere in int's range (#722).
    const Span xs = clipSpan(-static_cast<long long>(x), static_cast<long long>(width_) - 1 - x, region.width);
    const Span ys = clipSpan(-static_cast<long long>(y), static_cast<long long>(height_) - 1 - y, region.height);
    const Span zs = clipSpan(-static_cast<long long>(z), static_cast<long long>(depth_) - 1 - z, region.depth);

    for (int rz = zs.first; rz <= zs.last; rz++) {
        for (int ry = ys.first; ry <= ys.last; ry++) {
            for (int rx = xs.first; rx <= xs.last; rx++) {
                size_t ri = (static_cast<size_t>(rz) * region.height + ry) * region.width + rx;
                uint8_t mat = region.data[ri];

                if (skipAir && mat == 0) continue;

                data_[index(x + rx, y + ry, z + rz)] = mat;
            }
        }
    }
    meshDirty_ = true;
}

// =============================================================================
// Navigation Projection - Milestone 12
// =============================================================================

int VoxelGrid::columnFloor(int x, int z, int headroom, int maxFloorY) const {
    // #670: scan down, counting the run of air directly above each voxel. A floor is a
    // solid voxel with at least `headroom` of it; the grid top counts as no air, so a slab
    // on the top layer is a floor only for headroom 0. The highest one at or below
    // maxFloorY wins: a roof or an upper storey above the reference is skipped, not taken.
    int airAbove = 0;
    for (int y = height_ - 1; y >= 0; y--) {
        const bool solid = get(x, y, z) != 0;
        if (solid && y <= maxFloorY && airAbove >= headroom) {
            return y;
        }
        airAbove = solid ? 0 : airAbove + 1;
    }
    return -1;
}

int VoxelGrid::floorLimit(double reference, float yOffset) const {
    // The same float expression as the reported height (projectColumn's `height`, plus
    // Viewport3D's world offset), compared in double: a reported height passed back as the
    // reference selects exactly its own floor.
    for (int y = height_ - 1; y >= 0; y--) {
        const float surface = (y + 1) * cellSize_ + yOffset;
        if (static_cast<double>(surface) <= reference) {
            return y;
        }
    }
    return -1;
}

VoxelGrid::NavInfo VoxelGrid::projectColumn(int x, int z, int headroom, int maxFloorY) const {
    NavInfo info;
    info.height = 0.0f;
    info.walkable = false;
    info.transparent = true;
    info.pathCost = 1.0f;

    // Out of bounds check
    if (x < 0 || x >= width_ || z < 0 || z >= depth_) {
        return info;
    }

    // The floor (#670): the highest standing voxel at or below maxFloorY. A column without
    // one is not walkable; it reports the highest solid at or below maxFloorY (a wall's or
    // a crawlspace ceiling's top), as a floor would be reported.
    int floorY = columnFloor(x, z, headroom, maxFloorY);
    info.walkable = floorY >= 0;
    if (floorY < 0) {
        for (int y = std::min(maxFloorY, height_ - 1); y >= 0; y--) {
            if (get(x, y, z) != 0) { floorY = y; break; }
        }
    }
    if (floorY >= 0) {
        info.height = (floorY + 1) * cellSize_;  // Top of floor voxel
        info.pathCost = getMaterial(get(x, floorY, z)).pathCost;
    }

    // #637: the column blocks sight only if an opaque voxel sits at eye level -- the top of
    // a standing entity's headroom, `headroom` voxels above a floor. Not the floor itself
    // (every floor used to make its column opaque, so FOV in a room reached only the
    // origin's neighbours), not a knee-high step, not a ceiling.
    // Which floor: a walkable column's OWN floor -- an entity stands there, so a raised
    // walkway or a plateau (rim included) is see-through to it. A column with no standing
    // room (a pillar or wall) is judged from the lowest floor among it and its 8
    // neighbours, so it blocks sight from the ground beside it. Every floor here is taken
    // under the same reference (maxFloorY), so sight is judged for that storey (#670).
    // With no floor around, eye level is counted from below the grid (y = headroom - 1).
    // Eye level above the grid is read at its top layer, as walkability counts the grid top
    // as having no headroom: a column solid to the top is a wall.
    int ref = floorY;
    if (!info.walkable)
    for (int dz = -1; dz <= 1; dz++) {
        for (int dx = -1; dx <= 1; dx++) {
            const int nx = x + dx, nz = z + dz;
            if ((dx == 0 && dz == 0) || nx < 0 || nx >= width_ || nz < 0 || nz >= depth_) continue;
            const int f = columnFloor(nx, nz, headroom, maxFloorY);
            if (f >= 0 && (ref < 0 || f < ref)) ref = f;
        }
    }
    // 64-bit: headroom is any non-negative int (a huge one just finds no floor), and ref + headroom must not wrap
    const int eyeY = static_cast<int>(std::min<long long>(static_cast<long long>(ref) + std::max(headroom, 1), height_ - 1));
    if (eyeY >= 0) {
        const uint8_t mat = get(x, eyeY, z);
        info.transparent = (mat == 0) || getMaterial(mat).transparent;
    }

    return info;
}

// =============================================================================
// Mesh Caching (Milestone 10)
// =============================================================================

const std::vector<MeshVertex>& VoxelGrid::getVertices() const {
    if (meshDirty_) {
        rebuildMesh();
    }
    return cachedVertices_;
}

void VoxelGrid::rebuildMesh() const {
    cachedVertices_.clear();
    try {
        if (greedyMeshing_) {
            VoxelMesher::generateGreedyMesh(*this, cachedVertices_);
        } else {
            VoxelMesher::generateMesh(*this, cachedVertices_);
        }
    } catch (const std::bad_alloc&) {
        // A large grid with many exposed faces can need more vertex memory than there is
        // (the size limit bounds the voxels, not the faces). Release the partial mesh and
        // report the grid as having an (empty) up-to-date one, so that a draw loop does not
        // retry the same allocation every frame; the next edit marks it dirty again. The
        // caller reports the failure (the Python rebuild_mesh() raises MemoryError, the
        // viewport's draw path reports a render failure).
        std::vector<MeshVertex>().swap(cachedVertices_);
        meshDirty_ = false;
        ++meshGeneration_;
        throw;
    }
    meshDirty_ = false;
    ++meshGeneration_;  // the GPU copy (syncGPU) is now stale, whoever asked for the rebuild
}

// =============================================================================
// GPU buffer (#619)
// =============================================================================

size_t VoxelGrid::syncGPU() {
#ifdef MCRF_HAS_GL
    if (meshDirty_) {
        rebuildMesh();
    }
    if (gpuGeneration_ == meshGeneration_) {
        return gpuVertexCount_;  // the buffer already holds this mesh
    }

    const size_t bytes = cachedVertices_.size() * sizeof(MeshVertex);
    if (bytes > 0) {
        if (vbo_ == 0) {
            glGenBuffers(1, &vbo_);
            if (vbo_ == 0) {
                throw std::runtime_error("VoxelGrid: glGenBuffers failed (no vertex buffer for the voxel mesh)");
            }
            vao_ = createMeshVertexArray(vbo_);
            if (vao_ == 0) {
                throw std::runtime_error("VoxelGrid: glGenVertexArrays failed (no vertex array for the voxel mesh)");
            }
        }
        glBindBuffer(GL_ARRAY_BUFFER, vbo_);
        if (bytes <= vboCapacityBytes_) {
            // Fits: overwrite the head of the existing storage. The tail keeps stale vertices
            // that gpuVertexCount_ keeps out of the draw.
            glBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(bytes), cachedVertices_.data());
        } else {
            glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(bytes), cachedVertices_.data(), GL_DYNAMIC_DRAW);
            vboCapacityBytes_ = bytes;
            VoxelUploadStats::reallocations++;
        }
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        VoxelUploadStats::uploads++;
        VoxelUploadStats::bytes += bytes;
        ++gpuUploadCount_;
    }
    // An empty mesh uploads nothing: the count alone stops the draw. Storage is kept.
    gpuVertexCount_ = cachedVertices_.size();
    gpuGeneration_ = meshGeneration_;
    return gpuVertexCount_;
#else
    return 0;
#endif
}

VoxelGrid::~VoxelGrid() {
#ifdef MCRF_HAS_GL
    // Same rule as MeshLayer::cleanupGPU: without a ready GL there is no buffer to delete
    // (the context went away and took its objects with it).
    deleteVertexArray(vao_);
    if (vbo_ != 0 && gl::isGLReady()) {
        glDeleteBuffers(1, &vbo_);
    }
    vbo_ = 0;
#endif
}

// =============================================================================
// Serialization - Milestone 14
// =============================================================================

// File format:
// Magic "MCVG" (4 bytes)
// Version (1 byte) - currently 1
// Width, Height, Depth (3 x int32 = 12 bytes)
// Cell Size (float32 = 4 bytes)
// Material count (uint8 = 1 byte)
// For each material:
//   Name length (uint16) + name bytes
//   Color RGBA (4 bytes)
//   Sprite index (int32)
//   Transparent (uint8)
//   Path cost (float32)
// Voxel data length (uint32)
// Voxel data: RLE encoded (run_length: uint8, material: uint8) pairs
//   If run_length == 255, read extended_length: uint16 for longer runs

namespace {
    const char MAGIC[4] = {'M', 'C', 'V', 'G'};
    const uint8_t FORMAT_VERSION = 1;

    // Write helpers
    void writeU8(std::vector<uint8_t>& buf, uint8_t v) {
        buf.push_back(v);
    }

    void writeU16(std::vector<uint8_t>& buf, uint16_t v) {
        buf.push_back(static_cast<uint8_t>(v & 0xFF));
        buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    }

    void writeI32(std::vector<uint8_t>& buf, int32_t v) {
        buf.push_back(static_cast<uint8_t>(v & 0xFF));
        buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
        buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
        buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    }

    void writeU32(std::vector<uint8_t>& buf, uint32_t v) {
        buf.push_back(static_cast<uint8_t>(v & 0xFF));
        buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
        buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
        buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    }

    void writeF32(std::vector<uint8_t>& buf, float v) {
        static_assert(sizeof(float) == 4, "Expected 4-byte float");
        const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&v);
        buf.insert(buf.end(), bytes, bytes + 4);
    }

    void writeString(std::vector<uint8_t>& buf, const std::string& s) {
        uint16_t len = static_cast<uint16_t>(std::min(s.size(), size_t(65535)));
        writeU16(buf, len);
        buf.insert(buf.end(), s.begin(), s.begin() + len);
    }

    // Read helpers
    class Reader {
        const uint8_t* data_;
        size_t size_;
        size_t pos_;
    public:
        Reader(const uint8_t* data, size_t size) : data_(data), size_(size), pos_(0) {}

        bool hasBytes(size_t n) const { return pos_ + n <= size_; }
        size_t position() const { return pos_; }

        bool readU8(uint8_t& v) {
            if (!hasBytes(1)) return false;
            v = data_[pos_++];
            return true;
        }

        bool readU16(uint16_t& v) {
            if (!hasBytes(2)) return false;
            v = static_cast<uint16_t>(data_[pos_]) |
                (static_cast<uint16_t>(data_[pos_ + 1]) << 8);
            pos_ += 2;
            return true;
        }

        bool readI32(int32_t& v) {
            if (!hasBytes(4)) return false;
            v = static_cast<int32_t>(data_[pos_]) |
                (static_cast<int32_t>(data_[pos_ + 1]) << 8) |
                (static_cast<int32_t>(data_[pos_ + 2]) << 16) |
                (static_cast<int32_t>(data_[pos_ + 3]) << 24);
            pos_ += 4;
            return true;
        }

        bool readU32(uint32_t& v) {
            if (!hasBytes(4)) return false;
            v = static_cast<uint32_t>(data_[pos_]) |
                (static_cast<uint32_t>(data_[pos_ + 1]) << 8) |
                (static_cast<uint32_t>(data_[pos_ + 2]) << 16) |
                (static_cast<uint32_t>(data_[pos_ + 3]) << 24);
            pos_ += 4;
            return true;
        }

        bool readF32(float& v) {
            if (!hasBytes(4)) return false;
            static_assert(sizeof(float) == 4, "Expected 4-byte float");
            std::memcpy(&v, data_ + pos_, 4);
            pos_ += 4;
            return true;
        }

        bool readString(std::string& s) {
            uint16_t len;
            if (!readU16(len)) return false;
            if (!hasBytes(len)) return false;
            s.assign(reinterpret_cast<const char*>(data_ + pos_), len);
            pos_ += len;
            return true;
        }

        bool readBytes(uint8_t* out, size_t n) {
            if (!hasBytes(n)) return false;
            std::memcpy(out, data_ + pos_, n);
            pos_ += n;
            return true;
        }
    };

    // RLE encode voxel data
    void rleEncode(const std::vector<uint8_t>& data, std::vector<uint8_t>& out) {
        if (data.empty()) return;

        size_t i = 0;
        while (i < data.size()) {
            uint8_t mat = data[i];
            size_t runStart = i;

            // Count consecutive same materials
            while (i < data.size() && data[i] == mat && (i - runStart) < 65535 + 255) {
                i++;
            }

            size_t runLen = i - runStart;

            if (runLen < 255) {
                writeU8(out, static_cast<uint8_t>(runLen));
            } else {
                // Extended run: 255 marker + uint16 length
                writeU8(out, 255);
                writeU16(out, static_cast<uint16_t>(runLen - 255));
            }
            writeU8(out, mat);
        }
    }

    [[noreturn]] void bad(const std::string& problem) {
        throw VoxelFormatError("invalid voxel data: " + problem);
    }

    // RLE decode voxel data: exactly expectedSize voxels from exactly the rest of the
    // buffer (#722). A run that would pass the end of the grid, a zero-length run (the
    // encoder never writes one), data that ends early and bytes left over are all errors;
    // nothing is truncated or padded.
    void rleDecode(Reader& reader, std::vector<uint8_t>& data, size_t expectedSize) {
        data.clear();
        // No reserve(expectedSize): the size is the file's claim until the runs bear it out.

        while (reader.hasBytes(1)) {
            uint8_t runLen8 = 0;
            reader.readU8(runLen8);

            size_t runLen = runLen8;
            if (runLen8 == 255) {
                uint16_t extLen;
                if (!reader.readU16(extLen)) bad("truncated in a run length");
                runLen = 255 + static_cast<size_t>(extLen);
            }

            uint8_t mat;
            if (!reader.readU8(mat)) bad("truncated in a run");
            if (runLen == 0) bad("zero-length run");
            if (runLen > expectedSize - data.size()) {
                bad("a run of " + std::to_string(runLen) + " voxels passes the end of the grid (" +
                    std::to_string(data.size()) + " of " + std::to_string(expectedSize) + " voxels read)");
            }
            data.insert(data.end(), runLen, mat);
        }

        if (data.size() != expectedSize) {
            bad("the voxel data ends after " + std::to_string(data.size()) + " of " +
                std::to_string(expectedSize) + " voxels");
        }
    }
}

bool VoxelGrid::saveToBuffer(std::vector<uint8_t>& buffer) const {
    buffer.clear();
    buffer.reserve(1024 + data_.size());  // Rough estimate

    // Magic
    buffer.insert(buffer.end(), MAGIC, MAGIC + 4);

    // Version
    writeU8(buffer, FORMAT_VERSION);

    // Dimensions
    writeI32(buffer, width_);
    writeI32(buffer, height_);
    writeI32(buffer, depth_);

    // Cell size
    writeF32(buffer, cellSize_);

    // Materials
    writeU8(buffer, static_cast<uint8_t>(materials_.size()));
    for (const auto& mat : materials_) {
        writeString(buffer, mat.name);
        writeU8(buffer, mat.color.r);
        writeU8(buffer, mat.color.g);
        writeU8(buffer, mat.color.b);
        writeU8(buffer, mat.color.a);
        writeI32(buffer, mat.spriteIndex);
        writeU8(buffer, mat.transparent ? 1 : 0);
        writeF32(buffer, mat.pathCost);
    }

    // RLE encode voxel data
    std::vector<uint8_t> rleData;
    rleEncode(data_, rleData);

    // Write RLE data length and data
    writeU32(buffer, static_cast<uint32_t>(rleData.size()));
    buffer.insert(buffer.end(), rleData.begin(), rleData.end());

    return true;
}

void VoxelGrid::loadFromBuffer(const uint8_t* data, size_t size) {
    Reader reader(data, size);
    const char* truncated = "truncated (the data ends inside the header or the material table)";

    // Check magic
    uint8_t magic[4];
    if (!reader.readBytes(magic, 4)) bad(truncated);
    if (std::memcmp(magic, MAGIC, 4) != 0) bad("it does not start with the MCVG signature");

    // Check version
    uint8_t version;
    if (!reader.readU8(version)) bad(truncated);
    if (version != FORMAT_VERSION) {
        bad("unsupported format version " + std::to_string(version) + " (this build reads version " +
            std::to_string(FORMAT_VERSION) + ")");
    }

    // Read dimensions. The same limits as the constructor (#722): the product is checked,
    // not just each sign, so the buffer below always has width * height * depth voxels.
    int32_t w, h, d;
    if (!reader.readI32(w) || !reader.readI32(h) || !reader.readI32(d)) bad(truncated);
    size_t expectedVoxels = 0;
    try {
        expectedVoxels = checkDimensions(w, h, d);
    } catch (const std::invalid_argument& e) {
        bad(e.what());
    }

    // Read cell size
    float cs;
    if (!reader.readF32(cs)) bad(truncated);
    if (!std::isfinite(cs) || cs <= 0.0f) bad("the cell size is not a positive finite number");

    // Read materials
    uint8_t matCount;
    if (!reader.readU8(matCount)) bad(truncated);

    std::vector<VoxelMaterial> newMaterials;
    newMaterials.reserve(matCount);
    for (uint8_t i = 0; i < matCount; i++) {
        VoxelMaterial mat;
        if (!reader.readString(mat.name)) bad(truncated);

        uint8_t r, g, b, a;
        if (!reader.readU8(r) || !reader.readU8(g) || !reader.readU8(b) || !reader.readU8(a))
            bad(truncated);
        mat.color = mcrf::Color(r, g, b, a);

        int32_t sprite;
        if (!reader.readI32(sprite)) bad(truncated);
        mat.spriteIndex = sprite;

        uint8_t transp;
        if (!reader.readU8(transp)) bad(truncated);
        mat.transparent = (transp != 0);

        if (!reader.readF32(mat.pathCost)) bad(truncated);
        if (!navCostInRange(mat.pathCost)) {  // #670: as add_material
            bad("material " + std::to_string(i + 1) + " has a path cost outside 0 or [0.01, 1e6]");
        }

        newMaterials.push_back(mat);
    }

    // Read RLE data length: it must be exactly what is left of the buffer.
    uint32_t rleLen;
    if (!reader.readU32(rleLen)) bad(truncated);
    const size_t remaining = size - reader.position();
    if (rleLen != remaining) {
        bad("the voxel data length field says " + std::to_string(rleLen) + " bytes but " +
            std::to_string(remaining) + " follow it");
    }

    // Decode voxel data
    std::vector<uint8_t> newData;
    rleDecode(reader, newData, expectedVoxels);

    // Success - update the grid
    width_ = w;
    height_ = h;
    depth_ = d;
    cellSize_ = cs;
    materials_ = std::move(newMaterials);
    data_ = std::move(newData);
    meshDirty_ = true;
}

bool VoxelGrid::save(const std::string& path) const {
    std::vector<uint8_t> buffer;
    if (!saveToBuffer(buffer)) return false;

    std::ofstream file(path, std::ios::binary);
    if (!file) return false;

    file.write(reinterpret_cast<const char*>(buffer.data()), buffer.size());
    return file.good();
}

void VoxelGrid::load(const std::string& path) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) throw std::runtime_error("cannot open file");

    std::streamsize size = file.tellg();
    if (size < 0) throw std::runtime_error("cannot read file");

    file.seekg(0, std::ios::beg);

    std::vector<uint8_t> buffer(static_cast<size_t>(size));
    if (size > 0 && !file.read(reinterpret_cast<char*>(buffer.data()), size)) {
        throw std::runtime_error("cannot read file");
    }

    loadFromBuffer(buffer.data(), buffer.size());
}

} // namespace mcrf
