// MeshLayer.cpp - Static 3D geometry layer implementation

#include "MeshLayer.h"
#include "Model3D.h"
#include "PyTexture.h"
#include "Viewport3D.h"
#include "Shader3D.h"
#include "../platform/GLContext.h"
#include "PyWrap.h"
#include <climits>
#include <cmath>
#include <sstream>
#include <stdexcept>
#include <utility>
#include <cstdlib>
#include <algorithm>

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

// =============================================================================
// Vertex arrays (#731)
// =============================================================================

unsigned int createMeshVertexArray(unsigned int vbo, unsigned int ebo) {
#ifdef MCRF_HAS_GL
    GLuint vao = 0;
    glGenVertexArrays(1, &vao);
    if (vao == 0) return 0;
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    const GLsizei stride = sizeof(MeshVertex);
    glEnableVertexAttribArray(Shader3D::ATTRIB_POSITION);
    glVertexAttribPointer(Shader3D::ATTRIB_POSITION, 3, GL_FLOAT, GL_FALSE,
                          stride, reinterpret_cast<void*>(offsetof(MeshVertex, position)));
    glEnableVertexAttribArray(Shader3D::ATTRIB_TEXCOORD);
    glVertexAttribPointer(Shader3D::ATTRIB_TEXCOORD, 2, GL_FLOAT, GL_FALSE,
                          stride, reinterpret_cast<void*>(offsetof(MeshVertex, texcoord)));
    glEnableVertexAttribArray(Shader3D::ATTRIB_NORMAL);
    glVertexAttribPointer(Shader3D::ATTRIB_NORMAL, 3, GL_FLOAT, GL_FALSE,
                          stride, reinterpret_cast<void*>(offsetof(MeshVertex, normal)));
    glEnableVertexAttribArray(Shader3D::ATTRIB_COLOR);
    glVertexAttribPointer(Shader3D::ATTRIB_COLOR, 4, GL_FLOAT, GL_FALSE,
                          stride, reinterpret_cast<void*>(offsetof(MeshVertex, color)));
    // The element buffer binding is part of the vertex array's state.
    if (ebo != 0) glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return vao;
#else
    (void)vbo; (void)ebo;
    return 0;
#endif
}

void deleteVertexArray(unsigned int& vao) {
#ifdef MCRF_HAS_GL
    if (vao != 0 && gl::isGLReady()) {
        GLuint name = vao;
        glDeleteVertexArrays(1, &name);
    }
#endif
    vao = 0;
}

// =============================================================================
// Constructor / Destructor
// =============================================================================

MeshLayer::MeshLayer()
    : name_("unnamed")
    , zIndex_(0)
    , visible_(true)
{}

MeshLayer::MeshLayer(const std::string& name, int zIndex)
    : name_(name)
    , zIndex_(zIndex)
    , visible_(true)
{}

MeshLayer::~MeshLayer() {
    cleanupGPU();
    if (serial_number != 0) mcrf::unregister_wrapper(serial_number);
}

bool MeshLayer::isAttachedTo(const Viewport3D* vp) const {
    auto mine = viewport_.lock();
    return vp != nullptr && mine.get() == vp;
}

// =============================================================================
// Configuration
// =============================================================================

void MeshLayer::setSpriteSheetLayout(int tilesPerRow, int tilesPerCol) {
    if (tilesPerRow <= 0 || tilesPerCol <= 0) {
        std::ostringstream ss;
        ss << "sprite sheet layout needs positive counts, got (" << tilesPerRow << ", " << tilesPerCol << ")";
        throw std::invalid_argument(ss.str());
    }
    tilesPerRow_ = tilesPerRow;
    tilesPerCol_ = tilesPerCol;
    layoutSet_ = true;
}

// =============================================================================
// Mesh Generation - HeightMap
// =============================================================================

void MeshLayer::buildFromHeightmap(TCOD_heightmap_t* heightmap, float yScale, float cellSize) {
    if (!heightmap || heightmap->w < 2 || heightmap->h < 2) {
        return;
    }

    int w = heightmap->w;
    int h = heightmap->h;

    // Store heightmap dimensions and data for later texture range application
    heightmapWidth_ = w;
    heightmapHeight_ = h;
    heightData_.resize(w * h);
    for (int i = 0; i < w * h; i++) {
        heightData_[i] = heightmap->values[i];
    }

    // Calculate grid vertices
    // For an NxM heightmap, we create (N-1)×(M-1) quads = 2×(N-1)×(M-1) triangles
    int numQuadsX = w - 1;
    int numQuadsZ = h - 1;
    int numTriangles = numQuadsX * numQuadsZ * 2;
    int numVertices = numTriangles * 3;

    vertices_.clear();
    vertices_.reserve(numVertices);

    // Generate triangles for each quad
    for (int z = 0; z < numQuadsZ; z++) {
        for (int x = 0; x < numQuadsX; x++) {
            // Get heights at quad corners (in heightmap, z is row index, x is column)
            float h00 = heightmap->values[z * w + x] * yScale;
            float h10 = heightmap->values[z * w + (x + 1)] * yScale;
            float h01 = heightmap->values[(z + 1) * w + x] * yScale;
            float h11 = heightmap->values[(z + 1) * w + (x + 1)] * yScale;

            // World positions
            vec3 p00(x * cellSize, h00, z * cellSize);
            vec3 p10((x + 1) * cellSize, h10, z * cellSize);
            vec3 p01(x * cellSize, h01, (z + 1) * cellSize);
            vec3 p11((x + 1) * cellSize, h11, (z + 1) * cellSize);

            // UVs: the whole texture on every cell, until applyTextureRanges picks sprites.
            // (The draw clamps to 0..1, so cell-index UVs would smear one edge texel.)
            vec2 uv00(0.0f, 0.0f);
            vec2 uv10(1.0f, 0.0f);
            vec2 uv01(0.0f, 1.0f);
            vec2 uv11(1.0f, 1.0f);

            // Default color (white, will be modulated by texture)
            vec4 color(1.0f, 1.0f, 1.0f, 1.0f);

            // Triangle 1: p00 -> p01 -> p10 (counter-clockwise from above)
            // This ensures the normal points UP (+Y) for proper backface culling
            vec3 n1 = computeFaceNormal(p00, p01, p10);
            vertices_.emplace_back(p00, uv00, n1, color);
            vertices_.emplace_back(p01, uv01, n1, color);
            vertices_.emplace_back(p10, uv10, n1, color);

            // Triangle 2: p10 -> p01 -> p11 (counter-clockwise from above)
            vec3 n2 = computeFaceNormal(p10, p01, p11);
            vertices_.emplace_back(p10, uv10, n2, color);
            vertices_.emplace_back(p01, uv01, n2, color);
            vertices_.emplace_back(p11, uv11, n2, color);
        }
    }

    // Compute smooth vertex normals (average adjacent face normals)
    computeVertexNormals();

    dirty_ = true;
}

// =============================================================================
// Mesh Generation - Plane
// =============================================================================

void MeshLayer::buildPlane(float width, float depth, float y) {
    vertices_.clear();
    vertices_.reserve(6);  // 2 triangles

    // Clear height data (plane has no height variation)
    heightData_.clear();
    heightmapWidth_ = 0;
    heightmapHeight_ = 0;

    float halfW = width * 0.5f;
    float halfD = depth * 0.5f;

    vec3 p00(-halfW, y, -halfD);
    vec3 p10(halfW, y, -halfD);
    vec3 p01(-halfW, y, halfD);
    vec3 p11(halfW, y, halfD);

    vec3 normal(0, 1, 0);  // Facing up
    vec4 color(1, 1, 1, 1);

    // Triangle 1
    vertices_.emplace_back(p00, vec2(0, 0), normal, color);
    vertices_.emplace_back(p10, vec2(1, 0), normal, color);
    vertices_.emplace_back(p01, vec2(0, 1), normal, color);

    // Triangle 2
    vertices_.emplace_back(p10, vec2(1, 0), normal, color);
    vertices_.emplace_back(p11, vec2(1, 1), normal, color);
    vertices_.emplace_back(p01, vec2(0, 1), normal, color);

    dirty_ = true;
}

// =============================================================================
// Texture Ranges
// =============================================================================

void MeshLayer::applyTextureRanges(const std::vector<TextureRange>& ranges) {
    // #671: every refusal throws (the binding raises ValueError) before any UV changes.
    if (!layoutSet_) {
        throw std::invalid_argument("no sprite sheet layout is set: set sprite_sheet_layout first");
    }
    if (heightData_.empty() || vertices_.empty()) {
        throw std::invalid_argument("layer has no terrain: call build_terrain() first");
    }
    if (ranges.empty()) {
        throw std::invalid_argument("ranges is empty: give at least one (min_height, max_height, sprite_index)");
    }
    // The sprite count is computed in 64 bits: tilesPerRow_ * tilesPerCol_ overflows
    // an int for very large layouts, which is undefined behaviour. A count no int
    // sprite index can address is refused outright.
    const long long sprites = static_cast<long long>(tilesPerRow_) * tilesPerCol_;
    if (sprites > INT_MAX) {
        std::ostringstream ss;
        ss << "sprite sheet layout (" << tilesPerRow_ << ", " << tilesPerCol_ << ") has " << sprites
           << " sprites, more than the " << INT_MAX << " a sprite index can address";
        throw std::invalid_argument(ss.str());
    }
    for (size_t i = 0; i < ranges.size(); i++) {
        const auto& r = ranges[i];
        std::ostringstream ss;
        if (!std::isfinite(r.minHeight) || !std::isfinite(r.maxHeight)) {
            ss << "ranges[" << i << "] has a non-finite height";
            throw std::invalid_argument(ss.str());
        }
        if (r.minHeight > r.maxHeight) {
            ss << "ranges[" << i << "] has min_height " << r.minHeight << " above max_height " << r.maxHeight;
            throw std::invalid_argument(ss.str());
        }
        if (r.spriteIndex < 0 || r.spriteIndex >= sprites) {
            ss << "ranges[" << i << "] sprite index " << r.spriteIndex << " is outside the " << tilesPerRow_
               << "x" << tilesPerCol_ << " layout (0.." << sprites - 1 << ")";
            throw std::invalid_argument(ss.str());
        }
    }

    // The sprites are inset by half a texel of the sheet: the draw clamps to the whole sheet (the
    // terrain mixes sprites), so a cell's UVs sitting on the cell edge could sample the
    // neighbouring sprite's first texel. The texture's size is read now: set the final texture
    // before applying ranges.
    if (!texture_) {
        throw std::invalid_argument("the layer has no texture: set texture before apply_texture_ranges");
    }
    const mcrf::Vector2u texSize = texture_->size();
    if (texSize.x == 0 || texSize.y == 0) {
        throw std::invalid_argument("the layer's texture has no pixels");
    }
    // The layout must fit the texture: a tile narrower than one texel would be
    // mirrored or collapsed (its UV interval inverts or vanishes once inset).
    if (static_cast<unsigned>(tilesPerRow_) > texSize.x ||
        static_cast<unsigned>(tilesPerCol_) > texSize.y) {
        std::ostringstream ss;
        ss << "sprite sheet layout (" << tilesPerRow_ << ", " << tilesPerCol_ << ") is finer than the "
           << texSize.x << "x" << texSize.y << " texture: each tile would be less than one texel; "
           << "use a layout no finer than the texture, or a larger texture";
        throw std::invalid_argument(ss.str());
    }
    const float insetU = 0.5f / static_cast<float>(texSize.x);
    const float insetV = 0.5f / static_cast<float>(texSize.y);

    // Pick a sprite per cell first, so a cell no range covers refuses before anything changes.
    const int numQuadsX = heightmapWidth_ - 1;
    const int numQuadsZ = heightmapHeight_ - 1;
    std::vector<int> picked(static_cast<size_t>(numQuadsX) * numQuadsZ);
    for (int z = 0; z < numQuadsZ; z++) {
        for (int x = 0; x < numQuadsX; x++) {
            float avgHeight = (heightData_[z * heightmapWidth_ + x] + heightData_[z * heightmapWidth_ + x + 1] +
                               heightData_[(z + 1) * heightmapWidth_ + x] +
                               heightData_[(z + 1) * heightmapWidth_ + x + 1]) * 0.25f;
            int spriteIndex = -1;
            for (const auto& range : ranges) {
                if (avgHeight >= range.minHeight && avgHeight <= range.maxHeight) {
                    spriteIndex = range.spriteIndex;
                    break;
                }
            }
            if (spriteIndex < 0) {
                std::ostringstream ss;
                ss << "terrain cell (" << x << ", " << z << ") has mean height " << avgHeight
                   << ", which no range covers; add a range for it";
                throw std::invalid_argument(ss.str());
            }
            picked[static_cast<size_t>(z) * numQuadsX + x] = spriteIndex;
        }
    }

    // Calculate tile UV size
    float tileU = 1.0f / tilesPerRow_;
    float tileV = 1.0f / tilesPerCol_;

    // Vertices are stored as triangles, 6 per quad (2 triangles x 3 vertices)
    for (int z = 0; z < numQuadsZ; z++) {
        for (int x = 0; x < numQuadsX; x++) {
            int quadIndex = z * numQuadsX + x;
            int baseVertex = quadIndex * 6;
            int spriteIndex = picked[quadIndex];

            // Calculate sprite UV offset in sprite sheet
            int tileX = spriteIndex % tilesPerRow_;
            int tileY = spriteIndex / tilesPerRow_;
            float uOffset = tileX * tileU;
            float vOffset = tileY * tileV;

            // Update UVs for all 6 vertices of this quad, in the order buildFromHeightmap
            // emits them: p00, p01, p10, then p10, p01, p11 (u grows with x, v with z)
            if (baseVertex + 5 < static_cast<int>(vertices_.size())) {
                const float u0 = uOffset + insetU, u1 = uOffset + tileU - insetU;
                const float v0 = vOffset + insetV, v1 = vOffset + tileV - insetV;
                const vec2 uv00(u0, v0), uv10(u1, v0), uv01(u0, v1), uv11(u1, v1);
                vertices_[baseVertex + 0].texcoord = uv00;
                vertices_[baseVertex + 1].texcoord = uv01;
                vertices_[baseVertex + 2].texcoord = uv10;
                vertices_[baseVertex + 3].texcoord = uv10;
                vertices_[baseVertex + 4].texcoord = uv01;
                vertices_[baseVertex + 5].texcoord = uv11;
            }
        }
    }

    dirty_ = true;
}

std::vector<std::array<float, 4>> MeshLayer::terrainQuadUVs() const {
    std::vector<std::array<float, 4>> quads;
    // Vertices are stored as triangles, 6 per quad, in buildFromHeightmap order.
    const size_t nquads = vertices_.size() / 6;
    quads.reserve(nquads);
    for (size_t q = 0; q < nquads; q++) {
        float u0 = vertices_[q * 6].texcoord.x, u1 = u0;
        float v0 = vertices_[q * 6].texcoord.y, v1 = v0;
        for (size_t k = 1; k < 6; k++) {
            const vec2& uv = vertices_[q * 6 + k].texcoord;
            u0 = std::min(u0, uv.x);
            u1 = std::max(u1, uv.x);
            v0 = std::min(v0, uv.y);
            v1 = std::max(v1, uv.y);
        }
        quads.push_back({u0, v0, u1, v1});
    }
    return quads;
}

// =============================================================================
// Color Map
// =============================================================================

void MeshLayer::applyColorMap(TCOD_heightmap_t* rMap, TCOD_heightmap_t* gMap, TCOD_heightmap_t* bMap) {
    // #625: every refusal throws (the binding raises ValueError); nothing is skipped silently.
    const std::pair<const char*, TCOD_heightmap_t*> maps[] = {{"r_map", rMap}, {"g_map", gMap}, {"b_map", bMap}};
    for (const auto& [name, map] : maps) {
        if (!map) throw std::invalid_argument(std::string(name) + " has no data");
    }

    if (vertices_.empty() || heightmapWidth_ < 2 || heightmapHeight_ < 2) {
        throw std::invalid_argument("layer has no terrain: call build_terrain() first");
    }

    // The maps must match the terrain's heightmap; name the first that does not (#638's style)
    for (const auto& [name, map] : maps) {
        if (map->w == heightmapWidth_ && map->h == heightmapHeight_) continue;
        std::ostringstream ss;
        ss << name << " is " << map->w << "x" << map->h << " but the terrain is " << heightmapWidth_
           << "x" << heightmapHeight_ << "; build the terrain from a " << map->w << "x" << map->h
           << " heightmap, or copy " << name << " into a " << heightmapWidth_ << "x" << heightmapHeight_
           << " map with copy_from(..., pos=)";
        throw std::invalid_argument(ss.str());
    }

    int numQuadsX = heightmapWidth_ - 1;
    int numQuadsZ = heightmapHeight_ - 1;

    for (int z = 0; z < numQuadsZ; z++) {
        for (int x = 0; x < numQuadsX; x++) {
            int quadIndex = z * numQuadsX + x;
            int baseVertex = quadIndex * 6;

            if (baseVertex + 5 >= static_cast<int>(vertices_.size())) {
                continue;
            }

            // Sample RGB at each corner of the quad
            // Corner indices in heightmap
            int idx00 = z * heightmapWidth_ + x;
            int idx10 = z * heightmapWidth_ + (x + 1);
            int idx01 = (z + 1) * heightmapWidth_ + x;
            int idx11 = (z + 1) * heightmapWidth_ + (x + 1);

            // Build colors for each corner (clamped to 0-1)
            auto clamp01 = [](float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); };

            vec4 c00(clamp01(rMap->values[idx00]), clamp01(gMap->values[idx00]), clamp01(bMap->values[idx00]), 1.0f);
            vec4 c10(clamp01(rMap->values[idx10]), clamp01(gMap->values[idx10]), clamp01(bMap->values[idx10]), 1.0f);
            vec4 c01(clamp01(rMap->values[idx01]), clamp01(gMap->values[idx01]), clamp01(bMap->values[idx01]), 1.0f);
            vec4 c11(clamp01(rMap->values[idx11]), clamp01(gMap->values[idx11]), clamp01(bMap->values[idx11]), 1.0f);

            // Triangle 1: p00, p01, p10 (vertices 0, 1, 2)
            vertices_[baseVertex + 0].color = c00;
            vertices_[baseVertex + 1].color = c01;
            vertices_[baseVertex + 2].color = c10;

            // Triangle 2: p10, p01, p11 (vertices 3, 4, 5)
            vertices_[baseVertex + 3].color = c10;
            vertices_[baseVertex + 4].color = c01;
            vertices_[baseVertex + 5].color = c11;
        }
    }

    dirty_ = true;
}

// =============================================================================
// Clear
// =============================================================================

void MeshLayer::clear() {
    vertices_.clear();
    heightData_.clear();
    heightmapWidth_ = 0;
    heightmapHeight_ = 0;
    dirty_ = true;
}

// =============================================================================
// GPU Upload
// =============================================================================

int MeshLayer::defaultChunkSize() {
    static const int v = [] {
        const char* e = std::getenv("MCRF_TERRAIN_CHUNK_SIZE");
        return e ? std::max(0, std::atoi(e)) : kDefaultChunkSize;
    }();
    return v;
}

bool MeshLayer::defaultCulling() {
    static const bool v = [] {
        const char* e = std::getenv("MCRF_TERRAIN_CULL");
        return e ? std::atoi(e) != 0 : true;
    }();
    return v;
}

bool MeshLayer::canChunk(int cs) const {
    const int nqx = heightmapWidth_ - 1, nqz = heightmapHeight_ - 1;
    return cs > 0 && nqx > 0 && nqz > 0 &&
        vertices_.size() == static_cast<size_t>(nqx) * nqz * 6;
}

size_t MeshLayer::getChunkCount() const {
    const int cs = getChunkSize();
    if (!canChunk(cs)) return 0;
    const size_t nx = (heightmapWidth_ - 1 + cs - 1) / cs, nz = (heightmapHeight_ - 1 + cs - 1) / cs;
    return nx * nz;
}

void MeshLayer::uploadToGPU() {
#ifdef MCRF_HAS_GL
    if (!gl::isGLReady()) {
        return;
    }

    // Create VBO if needed
    if (vbo_ == 0) {
        glGenBuffers(1, &vbo_);
        vboBytes_ = 0;
        vao_ = createMeshVertexArray(vbo_);
    }

    chunks_.clear();
    const int cs = getChunkSize();
    const size_t bytes = vertices_.size() * sizeof(MeshVertex);

    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    if (!canChunk(cs)) {
        // Plane, empty layer or chunking off: vertices_ goes up as it is, one draw.
        glBufferData(GL_ARRAY_BUFFER, bytes, vertices_.empty() ? nullptr : vertices_.data(), GL_STATIC_DRAW);
        vboBytes_ = bytes;
    } else {
        // Heightmap terrain: the VBO is chunk-major (each chunk one contiguous range), filled
        // chunk by chunk from vertices_ (quad order) through a scratch buffer of one chunk.
        // A same-sized re-upload (apply_terrain_colors, apply_texture_ranges) reuses the store.
        if (vboBytes_ != bytes) {
            glBufferData(GL_ARRAY_BUFFER, bytes, nullptr, GL_STATIC_DRAW);
            vboBytes_ = bytes;
        }
        const int nqx = heightmapWidth_ - 1, nqz = heightmapHeight_ - 1;
        std::vector<MeshVertex> scratch;
        scratch.reserve(static_cast<size_t>(std::min(cs, nqx)) * std::min(cs, nqz) * 6);
        int first = 0;
        for (int cz = 0; cz < nqz; cz += cs) {
            for (int cx = 0; cx < nqx; cx += cs) {
                TerrainChunk c;
                c.firstVertex = first;
                c.bmin = vec3(1e30f, 1e30f, 1e30f);
                c.bmax = vec3(-1e30f, -1e30f, -1e30f);
                const int zEnd = std::min(cz + cs, nqz), xEnd = std::min(cx + cs, nqx);
                scratch.clear();
                for (int z = cz; z < zEnd; z++) {
                    const MeshVertex* row = &vertices_[(static_cast<size_t>(z) * nqx + cx) * 6];
                    const size_t n = static_cast<size_t>(xEnd - cx) * 6;
                    for (size_t i = 0; i < n; i++) {
                        const vec3& p = row[i].position;
                        c.bmin.x = std::min(c.bmin.x, p.x); c.bmax.x = std::max(c.bmax.x, p.x);
                        c.bmin.y = std::min(c.bmin.y, p.y); c.bmax.y = std::max(c.bmax.y, p.y);
                        c.bmin.z = std::min(c.bmin.z, p.z); c.bmax.z = std::max(c.bmax.z, p.z);
                    }
                    scratch.insert(scratch.end(), row, row + n);
                }
                c.vertexCount = static_cast<int>(scratch.size());
                glBufferSubData(GL_ARRAY_BUFFER, static_cast<size_t>(first) * sizeof(MeshVertex),
                                scratch.size() * sizeof(MeshVertex), scratch.data());
                first += c.vertexCount;
                chunks_.push_back(c);
            }
        }
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    dirty_ = false;
#endif
}

// =============================================================================
// Rendering
// =============================================================================

void MeshLayer::render(unsigned int shader, const mat4& model, const mat4& view, const mat4& projection,
                       MeshLayerStats* statsOut) {
#ifdef MCRF_HAS_GL
    if (!gl::isGLReady()) {
        return;
    }

    // Render terrain geometry if present
    if (!vertices_.empty()) {
        // Upload to GPU if needed
        if (dirty_ || vbo_ == 0) {
            uploadToGPU();
        }

        if (vbo_ != 0) {
            glBindVertexArray(vao_);

            // #671: a layer with a texture draws its terrain from it, bound as Model3D's
            // SurfaceState binds a model's: UVs span the sheet (0..1) with whole-texture clamp.
            // The pass defaults (u_has_texture off, nothing bound) are put back afterwards, so
            // the mesh instances and the next layer start from them. No texture: untouched.
            const unsigned int texHandle = texture_ ? texture_->nativeTexture() : 0;   // #755
            const int hasTexLoc = glGetUniformLocation(shader, "u_has_texture");
            if (texHandle != 0) {
                const int off = glGetUniformLocation(shader, "u_uv_offset");
                const int scale = glGetUniformLocation(shader, "u_uv_scale");
                const int clampLoc = glGetUniformLocation(shader, "u_uv_clamp");
                if (off >= 0) glUniform2f(off, 0.0f, 0.0f);
                if (scale >= 0) glUniform2f(scale, 1.0f, 1.0f);
                if (clampLoc >= 0) glUniform4f(clampLoc, 0.0f, 0.0f, 1.0f, 1.0f);
                glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, texHandle);
                if (hasTexLoc >= 0) glUniform1i(hasTexLoc, 1);
            }

            // Draw triangles
            MeshLayerStats stats;
            if (chunks_.empty()) {
                glDrawArrays(GL_TRIANGLES, 0, static_cast<int>(vertices_.size()));
                // Only heightmap terrain is reported; a plane is not a terrain chunk.
                if (heightmapWidth_ > 1 && heightmapHeight_ > 1) {
                    stats.terrainDraws++; stats.chunksTotal++; stats.chunksVisible++;
                }
            } else {
                Frustum frustum;
                frustum.extractFromMatrix(projection * view * model);
                const bool cull = getCulling();
                // Merge consecutive visible chunks into one draw (they are adjacent in the VBO).
                int runStart = -1, runCount = 0;
                auto flush = [&]() {
                    if (runCount > 0) {
                        glDrawArrays(GL_TRIANGLES, runStart, runCount);
                        stats.terrainDraws++;
                    }
                    runStart = -1; runCount = 0;
                };
                for (const auto& c : chunks_) {
                    stats.chunksTotal++;
                    if (cull && !frustum.containsAABB(c.bmin, c.bmax)) {
                        stats.chunksCulled++;
                        flush();
                        continue;
                    }
                    stats.chunksVisible++;
                    if (runCount > 0 && runStart + runCount == c.firstVertex) {
                        runCount += c.vertexCount;
                    } else {
                        flush();
                        runStart = c.firstVertex; runCount = c.vertexCount;
                    }
                }
                flush();
            }
            if (statsOut) {
                statsOut->terrainDraws += stats.terrainDraws;
                statsOut->chunksTotal += stats.chunksTotal;
                statsOut->chunksVisible += stats.chunksVisible;
                statsOut->chunksCulled += stats.chunksCulled;
            }

            if (texHandle != 0) {
                glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, 0);
                if (hasTexLoc >= 0) glUniform1i(hasTexLoc, 0);
            }

            glBindVertexArray(0);
        }
    }

    // Render mesh instances
    renderMeshInstances(shader, view, projection);
#endif
}

// =============================================================================
// Private Helpers
// =============================================================================

void MeshLayer::cleanupGPU() {
#ifdef MCRF_HAS_GL
    deleteVertexArray(vao_);
    if (vbo_ != 0 && gl::isGLReady()) {
        glDeleteBuffers(1, &vbo_);
        vbo_ = 0;
    }
#endif
}

vec3 MeshLayer::computeFaceNormal(const vec3& v0, const vec3& v1, const vec3& v2) {
    vec3 edge1 = v1 - v0;
    vec3 edge2 = v2 - v0;
    return edge1.cross(edge2).normalized();
}

// =============================================================================
// Mesh Instances
// =============================================================================

uint64_t MeshLayer::addMesh(std::shared_ptr<Model3D> model, const vec3& pos,
                            float rotation, const vec3& scale, const vec4* tint,
                            float pitch, float roll) {
    MeshInstance instance(model, pos, rotation, scale);
    instance.pitch = pitch;
    instance.roll = roll;
    if (tint) {
        instance.tinted = true;
        instance.tint = *tint;
    }
    instance.id = nextMeshId_++;
    meshIndex_[instance.id] = meshInstances_.size();
    meshInstances_.push_back(std::move(instance));
    return meshInstances_.back().id;
}

bool MeshLayer::removeMesh(uint64_t id) {
    auto it = meshIndex_.find(id);
    if (it == meshIndex_.end()) return false;
    size_t slot = it->second;
    meshIndex_.erase(it);
    size_t last = meshInstances_.size() - 1;
    if (slot != last) {
        meshInstances_[slot] = std::move(meshInstances_[last]);
        meshIndex_[meshInstances_[slot].id] = slot;
    }
    meshInstances_.pop_back();
    return true;
}

void MeshLayer::clearMeshes() {
    meshInstances_.clear();
    meshIndex_.clear();
}

MeshInstance* MeshLayer::findMesh(uint64_t id) {
    auto it = meshIndex_.find(id);
    return it == meshIndex_.end() ? nullptr : &meshInstances_[it->second];
}

const MeshInstance* MeshLayer::findMesh(uint64_t id) const {
    auto it = meshIndex_.find(id);
    return it == meshIndex_.end() ? nullptr : &meshInstances_[it->second];
}

void MeshLayer::renderMeshInstances(unsigned int shader, const mat4& view, const mat4& projection) {
#ifdef MCRF_HAS_GL
    if (!gl::isGLReady() || meshInstances_.empty()) {
        return;
    }

    for (const auto& inst : meshInstances_) {
        if (!inst.model || !inst.visible) continue;

        // Build model matrix: T * Ry(yaw) * Rx(-pitch) * Rz(roll) * S
        mat4 model = mat4::translate(inst.position) *
                     mat4::fromYawPitchRoll(inst.rotation * DEG_TO_RAD, inst.pitch * DEG_TO_RAD,
                                            inst.roll * DEG_TO_RAD) *
                     mat4::scale(inst.scale);

        // Render the model
        inst.model->render(shader, model, view, projection, inst.tinted ? &inst.tint : nullptr);
    }
#endif
}

// =============================================================================
// Collision Helpers
// =============================================================================

void MeshLayer::placeBlocking(int gridX, int gridZ, int footprintW, int footprintD,
                              bool walkable, bool transparent) {
    auto viewport = viewport_.lock();
    if (!viewport) return;

    for (int dz = 0; dz < footprintD; dz++) {
        for (int dx = 0; dx < footprintW; dx++) {
            int cx = gridX + dx;
            int cz = gridZ + dz;
            if (viewport->isValidCell(cx, cz)) {
                VoxelPoint& cell = viewport->at(cx, cz);
                cell.walkable = walkable;
                cell.transparent = transparent;
                viewport->syncTCODCell(cx, cz);
            }
        }
    }
}

MeshLayer::CellRect MeshLayer::placeBlockingAuto(std::shared_ptr<Model3D> model, const vec3& worldPos,
                                                 float rotation, const vec3& scale,
                                                 bool walkable, bool transparent) {
    // #671: every refusal throws; nothing is clamped or skipped silently.
    if (!model) throw std::invalid_argument("model is invalid");
    auto viewport = viewport_.lock();
    if (!viewport) throw std::logic_error("layer is not attached to a Viewport3D");
    const int gridW = viewport->getGridWidth(), gridD = viewport->getGridDepth();
    if (gridW <= 0 || gridD <= 0) {
        throw std::logic_error("the viewport has no navigation grid: set grid_size first");
    }
    const double cellSize = viewport->getCellSize();  // the cell_size setter keeps it > 0

    // The model's bounds placed as add_mesh draws it (T * Ry(rotation) * S, the yaw of
    // mat4::rotateY; pitch and roll are not footprint changes a grid can express),
    // projected onto the XZ plane. In double, with sin/cos snapped to exact 0 / +-1 at
    // the quarter turns: float's cos(90 deg) = -4e-8 moved an edge lying on a cell
    // boundary into the next cell.
    auto snap = [](double v) {
        for (double exact : {-1.0, 0.0, 1.0})
            if (std::abs(v - exact) < 1e-12) return exact;
        return v;
    };
    const double yaw = static_cast<double>(rotation) * (3.14159265358979323846 / 180.0);
    const double c = snap(std::cos(yaw)), s = snap(std::sin(yaw));
    auto [lo, hi] = model->getBounds();
    double minX = INFINITY, maxX = -INFINITY, minZ = INFINITY, maxZ = -INFINITY;
    for (double bx : {(double)lo.x, (double)hi.x}) {
        for (double bz : {(double)lo.z, (double)hi.z}) {
            const double x = bx * scale.x, z = bz * scale.z;
            const double px = worldPos.x + c * x + s * z;
            const double pz = worldPos.z - s * x + c * z;
            minX = std::min(minX, px); maxX = std::max(maxX, px);
            minZ = std::min(minZ, pz); maxZ = std::max(maxZ, pz);
        }
    }

    // Cell (cx, cz) covers world [cx, cx + 1) * cell_size on each axis. The footprint is
    // every cell the projected bounds overlap; a bound on a cell edge (within EDGE of a
    // cell's width, for float inputs such as 0.9 / 0.3) does not reach into the next cell,
    // and a flat (zero-extent) axis still covers the cell it lies in. Computed in cell
    // units as doubles and checked against the grid BEFORE any cast to int, so a huge
    // position is "off the grid", not an int overflow.
    constexpr double EDGE = 1e-6;
    auto span = [&](double lo_, double hi_, double& first, double& last) {
        first = std::floor(lo_ / cellSize + EDGE);
        last = std::max(std::ceil(hi_ / cellSize - EDGE) - 1.0, first);
    };
    double x0, x1, z0, z1;
    span(minX, maxX, x0, x1);
    span(minZ, maxZ, z0, z1);

    // Mark the part on the grid; a footprint wholly off the grid is an error.
    if (x1 < 0.0 || x0 > gridW - 1 || z1 < 0.0 || z0 > gridD - 1) {
        std::ostringstream ss;
        ss << "footprint (world x " << minX << ".." << maxX << ", z " << minZ << ".." << maxZ
           << ") lies outside the " << gridW << "x" << gridD << " grid";
        throw std::invalid_argument(ss.str());
    }
    const int cx0 = static_cast<int>(std::max(x0, 0.0)), cx1 = static_cast<int>(std::min(x1, gridW - 1.0));
    const int cz0 = static_cast<int>(std::max(z0, 0.0)), cz1 = static_cast<int>(std::min(z1, gridD - 1.0));
    CellRect r{cx0, cz0, cx1 - cx0 + 1, cz1 - cz0 + 1};
    placeBlocking(r.x, r.z, r.w, r.d, walkable, transparent);
    return r;
}

// =============================================================================
// Private Helpers
// =============================================================================

void MeshLayer::computeVertexNormals() {
    // For terrain mesh, we can average normals at shared positions
    // This is a simplified approach - works well for regular grids

    if (vertices_.empty() || heightmapWidth_ < 2 || heightmapHeight_ < 2) {
        return;
    }

    // Create a grid of accumulated normals for each heightmap point
    std::vector<vec3> accumulatedNormals(heightmapWidth_ * heightmapHeight_, vec3(0, 0, 0));
    std::vector<int> normalCounts(heightmapWidth_ * heightmapHeight_, 0);

    // Each quad contributes to its 4 corners
    int numQuadsX = heightmapWidth_ - 1;
    int numQuadsZ = heightmapHeight_ - 1;

    for (int z = 0; z < numQuadsZ; z++) {
        for (int x = 0; x < numQuadsX; x++) {
            int quadIndex = z * numQuadsX + x;
            int baseVertex = quadIndex * 6;

            // Get face normals from the two triangles
            if (baseVertex + 5 < static_cast<int>(vertices_.size())) {
                vec3 n1 = vertices_[baseVertex].normal;
                vec3 n2 = vertices_[baseVertex + 3].normal;

                // Corners: (x,z), (x+1,z), (x,z+1), (x+1,z+1)
                int idx00 = z * heightmapWidth_ + x;
                int idx10 = z * heightmapWidth_ + (x + 1);
                int idx01 = (z + 1) * heightmapWidth_ + x;
                int idx11 = (z + 1) * heightmapWidth_ + (x + 1);

                // Triangle 1 (p00, p01, p10) contributes n1 to those corners
                accumulatedNormals[idx00] += n1;
                normalCounts[idx00]++;
                accumulatedNormals[idx01] += n1;
                normalCounts[idx01]++;
                accumulatedNormals[idx10] += n1;
                normalCounts[idx10]++;

                // Triangle 2 (p10, p01, p11) contributes n2 to those corners
                accumulatedNormals[idx10] += n2;
                normalCounts[idx10]++;
                accumulatedNormals[idx01] += n2;
                normalCounts[idx01]++;
                accumulatedNormals[idx11] += n2;
                normalCounts[idx11]++;
            }
        }
    }

    // Normalize accumulated normals
    for (size_t i = 0; i < accumulatedNormals.size(); i++) {
        if (normalCounts[i] > 0) {
            accumulatedNormals[i] = accumulatedNormals[i].normalized();
        } else {
            accumulatedNormals[i] = vec3(0, 1, 0);  // Default up
        }
    }

    // Apply averaged normals back to vertices
    for (int z = 0; z < numQuadsZ; z++) {
        for (int x = 0; x < numQuadsX; x++) {
            int quadIndex = z * numQuadsX + x;
            int baseVertex = quadIndex * 6;

            int idx00 = z * heightmapWidth_ + x;
            int idx10 = z * heightmapWidth_ + (x + 1);
            int idx01 = (z + 1) * heightmapWidth_ + x;
            int idx11 = (z + 1) * heightmapWidth_ + (x + 1);

            if (baseVertex + 5 < static_cast<int>(vertices_.size())) {
                // Triangle 1: p00, p01, p10
                vertices_[baseVertex + 0].normal = accumulatedNormals[idx00];
                vertices_[baseVertex + 1].normal = accumulatedNormals[idx01];
                vertices_[baseVertex + 2].normal = accumulatedNormals[idx10];

                // Triangle 2: p10, p01, p11
                vertices_[baseVertex + 3].normal = accumulatedNormals[idx10];
                vertices_[baseVertex + 4].normal = accumulatedNormals[idx01];
                vertices_[baseVertex + 5].normal = accumulatedNormals[idx11];
            }
        }
    }
}

} // namespace mcrf
