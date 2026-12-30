// Model3D.cpp - 3D model resource implementation

#include "Model3D.h"
#include "PyWrap.h"
#include "PyColor.h"
#include "McRFPy_Doc.h"
#include "Shader3D.h"
#include "PyTexture.h"
#include "cgltf.h"
#include "../platform/GLContext.h"
#include "../Capability.h"

#include "GL.h"   // the GL header, and MCRF_HAS_GL (#731)

#include <cmath>
#include <bit>
#include <cfloat>
#include <cstdint>
#include <cstring>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <climits>
#include <deque>
#include <map>
#include <memory>
#include <new>
#include <unordered_set>

namespace mcrf {

// Static members
std::string Model3D::lastError_;
bool Model3D::lastErrorIsValue_ = false;

// =============================================================================
// ModelMesh Implementation
// =============================================================================

ModelMesh::ModelMesh(ModelMesh&& other) noexcept
    : vbo(other.vbo)
    , ebo(other.ebo)
    , vao(other.vao)
    , vertex_count(other.vertex_count)
    , index_count(other.index_count)
    , material_index(other.material_index)
    , has_uvs(other.has_uvs)
    , unlit(other.unlit)
    , pending_vertices(std::move(other.pending_vertices))
    , pending_indices(std::move(other.pending_indices))
{
    other.vbo = 0;
    other.ebo = 0;
    other.vao = 0;
    other.vertex_count = 0;
    other.index_count = 0;
}

ModelMesh& ModelMesh::operator=(ModelMesh&& other) noexcept
{
    if (this != &other) {
        vbo = other.vbo;
        ebo = other.ebo;
        vao = other.vao;
        vertex_count = other.vertex_count;
        index_count = other.index_count;
        material_index = other.material_index;
        has_uvs = other.has_uvs;
        unlit = other.unlit;
        pending_vertices = std::move(other.pending_vertices);
        pending_indices = std::move(other.pending_indices);
        other.vbo = 0;
        other.ebo = 0;
        other.vao = 0;
        other.vertex_count = 0;
        other.index_count = 0;
    }
    return *this;
}

// =============================================================================
// SkinnedMesh Implementation
// =============================================================================

SkinnedMesh::SkinnedMesh(SkinnedMesh&& other) noexcept
    : vbo(other.vbo)
    , ebo(other.ebo)
    , vao(other.vao)
    , vertex_count(other.vertex_count)
    , index_count(other.index_count)
    , material_index(other.material_index)
    , is_skinned(other.is_skinned)
    , has_uvs(other.has_uvs)
    , unlit(other.unlit)
    , pending_vertices(std::move(other.pending_vertices))
    , pending_indices(std::move(other.pending_indices))
{
    other.vbo = 0;
    other.ebo = 0;
    other.vao = 0;
    other.vertex_count = 0;
    other.index_count = 0;
}

SkinnedMesh& SkinnedMesh::operator=(SkinnedMesh&& other) noexcept
{
    if (this != &other) {
        vbo = other.vbo;
        ebo = other.ebo;
        vao = other.vao;
        vertex_count = other.vertex_count;
        index_count = other.index_count;
        material_index = other.material_index;
        is_skinned = other.is_skinned;
        has_uvs = other.has_uvs;
        unlit = other.unlit;
        pending_vertices = std::move(other.pending_vertices);
        pending_indices = std::move(other.pending_indices);
        other.vbo = 0;
        other.ebo = 0;
        other.vao = 0;
        other.vertex_count = 0;
        other.index_count = 0;
    }
    return *this;
}

// =============================================================================
// AnimationChannel Implementation
// =============================================================================

namespace {

vec3 weighted(const vec3& a, float wa, const vec3& b, float wb,
              const vec3& c, float wc, const vec3& d, float wd)
{
    return a * wa + b * wb + c * wc + d * wd;
}

quat weighted(const quat& a, float wa, const quat& b, float wb,
              const quat& c, float wc, const quat& d, float wd)
{
    return quat(a.x * wa + b.x * wb + c.x * wc + d.x * wd,
                a.y * wa + b.y * wb + c.y * wc + d.y * wd,
                a.z * wa + b.z * wb + c.z * wc + d.z * wd,
                a.w * wa + b.w * wb + c.w * wc + d.w * wd);
}

/// The value of a CubicSpline channel at `t`, in the interval that starts at key `k` (glTF 2.0,
/// appendix C.5). `v` holds in-tangent, value, out-tangent per key; tangents are per second, so
/// they are scaled by the interval. A rotation is not normalised here.
template <typename T>
T hermite(const std::vector<T>& v, const std::vector<float>& times, size_t k, float t)
{
    if (k + 1 >= times.size()) return v[3 * k + 1];   // on the last key
    const float td = times[k + 1] - times[k];         // > 0: k is the last key at or before t
    const float s = (t - times[k]) / td;
    const float s2 = s * s, s3 = s2 * s;
    return weighted(v[3 * k + 1], 2.0f * s3 - 3.0f * s2 + 1.0f,   // this key's value
                    v[3 * k + 2], td * (s3 - 2.0f * s2 + s),      // its out-tangent
                    v[3 * k + 4], 3.0f * s2 - 2.0f * s3,          // the next key's value
                    v[3 * k + 3], td * (s3 - s2));                // its in-tangent
}

}  // namespace

void AnimationChannel::sample(float time, vec3& trans_out, quat& rot_out, vec3& scale_out) const
{
    if (times.empty()) return;

    // Clamp time to animation range
    float t = std::max(times.front(), std::min(time, times.back()));

    if (interpolation != Interpolation::Linear) {
        // The last key at or before t: a key's value starts exactly on the key
        const size_t k = static_cast<size_t>(
            std::upper_bound(times.begin(), times.end(), t) - times.begin()) - 1;
        const bool spline = interpolation == Interpolation::CubicSpline;
        switch (path) {
            case Path::Translation:
                trans_out = spline ? hermite(translations, times, k, t) : translations[k];
                break;
            case Path::Rotation:
                // No shorter-way flip as in slerp: the spline goes through the values as written
                rot_out = (spline ? hermite(rotations, times, k, t) : rotations[k]).normalized();
                break;
            case Path::Scale:
                scale_out = spline ? hermite(scales, times, k, t) : scales[k];
                break;
        }
        return;
    }

    // Find surrounding keyframes
    size_t k0 = 0, k1 = 0;
    float blend = 0.0f;

    for (size_t i = 0; i < times.size() - 1; i++) {
        if (t >= times[i] && t <= times[i + 1]) {
            k0 = i;
            k1 = i + 1;
            float dt = times[k1] - times[k0];
            blend = (dt > 0.0001f) ? (t - times[k0]) / dt : 0.0f;
            break;
        }
    }

    // If time is past the last keyframe, use last keyframe
    if (t >= times.back()) {
        k0 = k1 = times.size() - 1;
        blend = 0.0f;
    }

    // Interpolate based on path type
    switch (path) {
        case Path::Translation:
            if (!translations.empty()) {
                trans_out = vec3::lerp(translations[k0], translations[k1], blend);
            }
            break;

        case Path::Rotation:
            if (!rotations.empty()) {
                rot_out = quat::slerp(rotations[k0], rotations[k1], blend);
            }
            break;

        case Path::Scale:
            if (!scales.empty()) {
                scale_out = vec3::lerp(scales[k0], scales[k1], blend);
            }
            break;
    }
}

// =============================================================================
// AnimationClip Implementation
// =============================================================================

void AnimationClip::sample(float time, std::vector<BoneTRS>& trs,
                           std::vector<unsigned char>& mask) const
{
    const int slots = static_cast<int>(trs.size());
    for (const auto& channel : channels) {
        if (channel.bone_index < 0 || channel.bone_index >= slots) continue;
        BoneTRS& b = trs[channel.bone_index];
        // Each channel writes only its own component; the others keep what the layer below
        // (the rest pose) put there (#795: a missing rotation or scale used to become
        // identity / (1, 1, 1)).
        vec3 t = b.t, s = b.s;
        quat r = b.r;
        channel.sample(time, t, r, s);
        switch (channel.path) {
            case AnimationChannel::Path::Translation:
                b.t = t; mask[channel.bone_index] |= BONE_T; break;
            case AnimationChannel::Path::Rotation:
                b.r = r; mask[channel.bone_index] |= BONE_R; break;
            case AnimationChannel::Path::Scale:
                b.s = s; mask[channel.bone_index] |= BONE_S; break;
        }
    }
}

void decomposeTRS(const mat4& m, vec3& t, quat& r, vec3& s)
{
    t = vec3(m.at(3, 0), m.at(3, 1), m.at(3, 2));
    vec3 c0(m.at(0, 0), m.at(0, 1), m.at(0, 2));
    vec3 c1(m.at(1, 0), m.at(1, 1), m.at(1, 2));
    vec3 c2(m.at(2, 0), m.at(2, 1), m.at(2, 2));
    s = vec3(c0.length(), c1.length(), c2.length());
    if (c0.dot(c1.cross(c2)) < 0.0f) s.x = -s.x;
    if (s.x != 0.0f) c0 = c0 * (1.0f / s.x);
    if (s.y != 0.0f) c1 = c1 * (1.0f / s.y);
    if (s.z != 0.0f) c2 = c2 * (1.0f / s.z);
    // Rotation matrix (columns c0 c1 c2) to quaternion (Shepperd's method)
    const float m00 = c0.x, m11 = c1.y, m22 = c2.z;
    const float trace = m00 + m11 + m22;
    if (trace > 0.0f) {
        float k = std::sqrt(trace + 1.0f) * 2.0f;
        r = quat((c1.z - c2.y) / k, (c2.x - c0.z) / k, (c0.y - c1.x) / k, 0.25f * k);
    } else if (m00 > m11 && m00 > m22) {
        float k = std::sqrt(1.0f + m00 - m11 - m22) * 2.0f;
        r = quat(0.25f * k, (c1.x + c0.y) / k, (c2.x + c0.z) / k, (c1.z - c2.y) / k);
    } else if (m11 > m22) {
        float k = std::sqrt(1.0f + m11 - m00 - m22) * 2.0f;
        r = quat((c1.x + c0.y) / k, 0.25f * k, (c2.y + c1.z) / k, (c2.x - c0.z) / k);
    } else {
        float k = std::sqrt(1.0f + m22 - m00 - m11) * 2.0f;
        r = quat((c2.x + c0.z) / k, (c2.y + c1.z) / k, 0.25f * k, (c0.y - c1.x) / k);
    }
    r = r.normalized();
}

// =============================================================================
// Model3D Implementation
// =============================================================================

Model3D::Model3D()
    : name_("unnamed")
{
}

Model3D::~Model3D()
{
    cleanupGPU();
    if (serial_number != 0) mcrf::unregister_wrapper(serial_number);
}

Model3D::Model3D(Model3D&& other) noexcept
    : name_(std::move(other.name_))
    , meshes_(std::move(other.meshes_))
    , skinned_meshes_(std::move(other.skinned_meshes_))
    , bounds_min_(other.bounds_min_)
    , bounds_max_(other.bounds_max_)
    , has_skeleton_(other.has_skeleton_)
    , rest_is_bind_(other.rest_is_bind_)
    , skeleton_(std::move(other.skeleton_))
    , animation_clips_(std::move(other.animation_clips_))
    , default_bone_transforms_(std::move(other.default_bone_transforms_))
    , texture_(std::move(other.texture_))
{
}

Model3D& Model3D::operator=(Model3D&& other) noexcept
{
    if (this != &other) {
        cleanupGPU();
        name_ = std::move(other.name_);
        meshes_ = std::move(other.meshes_);
        skinned_meshes_ = std::move(other.skinned_meshes_);
        bounds_min_ = other.bounds_min_;
        bounds_max_ = other.bounds_max_;
        has_skeleton_ = other.has_skeleton_;
        rest_is_bind_ = other.rest_is_bind_;
        skeleton_ = std::move(other.skeleton_);
        animation_clips_ = std::move(other.animation_clips_);
        default_bone_transforms_ = std::move(other.default_bone_transforms_);
        texture_ = std::move(other.texture_);
    }
    return *this;
}

void Model3D::cleanupGPU()
{
#ifdef MCRF_HAS_GL
    if (gl::isGLReady()) {
        for (auto& mesh : meshes_) {
            deleteVertexArray(mesh.vao);
            if (mesh.vbo) {
                glDeleteBuffers(1, &mesh.vbo);
                mesh.vbo = 0;
            }
            if (mesh.ebo) {
                glDeleteBuffers(1, &mesh.ebo);
                mesh.ebo = 0;
            }
        }
        for (auto& mesh : skinned_meshes_) {
            deleteVertexArray(mesh.vao);
            if (mesh.vbo) {
                glDeleteBuffers(1, &mesh.vbo);
                mesh.vbo = 0;
            }
            if (mesh.ebo) {
                glDeleteBuffers(1, &mesh.ebo);
                mesh.ebo = 0;
            }
        }
    }
#endif
    meshes_.clear();
    skinned_meshes_.clear();
}

void Model3D::computeBounds(const std::vector<MeshVertex>& vertices)
{
    if (vertices.empty()) {
        bounds_min_ = vec3(0, 0, 0);
        bounds_max_ = vec3(0, 0, 0);
        return;
    }

    bounds_min_ = vertices[0].position;
    bounds_max_ = vertices[0].position;

    for (const auto& v : vertices) {
        bounds_min_.x = std::min(bounds_min_.x, v.position.x);
        bounds_min_.y = std::min(bounds_min_.y, v.position.y);
        bounds_min_.z = std::min(bounds_min_.z, v.position.z);
        bounds_max_.x = std::max(bounds_max_.x, v.position.x);
        bounds_max_.y = std::max(bounds_max_.y, v.position.y);
        bounds_max_.z = std::max(bounds_max_.z, v.position.z);
    }
}

ModelMesh Model3D::createMesh(const std::vector<MeshVertex>& vertices,
                               const std::vector<uint32_t>& indices)
{
    ModelMesh mesh;
    mesh.vertex_count = static_cast<int>(vertices.size());
    mesh.index_count = static_cast<int>(indices.size());
    mesh.pending_vertices = vertices;
    mesh.pending_indices = indices;
    return mesh;
}

#ifdef MCRF_HAS_GL
// The vertex array of a mesh's buffers (#731): MeshVertex's attributes for a plain mesh, plus
// the bone ids and weights for a skinned one.
static unsigned int makeVertexArray(const ModelMesh& mesh)
{
    return createMeshVertexArray(mesh.vbo, mesh.ebo);
}

static unsigned int makeVertexArray(const SkinnedMesh& mesh)
{
    GLuint vao = 0;
    glGenVertexArrays(1, &vao);
    if (vao == 0) return 0;
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, mesh.vbo);
    const GLsizei stride = sizeof(SkinnedVertex);
    glEnableVertexAttribArray(Shader3D::ATTRIB_POSITION);
    glVertexAttribPointer(Shader3D::ATTRIB_POSITION, 3, GL_FLOAT, GL_FALSE,
                          stride, (void*)offsetof(SkinnedVertex, position));
    glEnableVertexAttribArray(Shader3D::ATTRIB_TEXCOORD);
    glVertexAttribPointer(Shader3D::ATTRIB_TEXCOORD, 2, GL_FLOAT, GL_FALSE,
                          stride, (void*)offsetof(SkinnedVertex, texcoord));
    glEnableVertexAttribArray(Shader3D::ATTRIB_NORMAL);
    glVertexAttribPointer(Shader3D::ATTRIB_NORMAL, 3, GL_FLOAT, GL_FALSE,
                          stride, (void*)offsetof(SkinnedVertex, normal));
    glEnableVertexAttribArray(Shader3D::ATTRIB_COLOR);
    glVertexAttribPointer(Shader3D::ATTRIB_COLOR, 4, GL_FLOAT, GL_FALSE,
                          stride, (void*)offsetof(SkinnedVertex, color));
    // Bone IDs, as a float vec4
    glEnableVertexAttribArray(Shader3D::ATTRIB_BONE_IDS);
    glVertexAttribPointer(Shader3D::ATTRIB_BONE_IDS, 4, GL_FLOAT, GL_FALSE,
                          stride, (void*)offsetof(SkinnedVertex, bone_ids));
    glEnableVertexAttribArray(Shader3D::ATTRIB_BONE_WEIGHTS);
    glVertexAttribPointer(Shader3D::ATTRIB_BONE_WEIGHTS, 4, GL_FLOAT, GL_FALSE,
                          stride, (void*)offsetof(SkinnedVertex, bone_weights));
    if (mesh.ebo != 0) glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mesh.ebo);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return vao;
}

// Upload one mesh's pending data into new buffers, then free the CPU copy.
template <typename Mesh>
static void uploadMesh(Mesh& mesh)
{
    if (mesh.vbo != 0 || mesh.pending_vertices.empty()) return;

    glGenBuffers(1, &mesh.vbo);
    glBindBuffer(GL_ARRAY_BUFFER, mesh.vbo);
    glBufferData(GL_ARRAY_BUFFER,
                 mesh.pending_vertices.size() * sizeof(mesh.pending_vertices[0]),
                 mesh.pending_vertices.data(),
                 GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    if (!mesh.pending_indices.empty()) {
        glGenBuffers(1, &mesh.ebo);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mesh.ebo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER,
                     mesh.pending_indices.size() * sizeof(uint32_t),
                     mesh.pending_indices.data(),
                     GL_STATIC_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    }
    mesh.vao = makeVertexArray(mesh);

    decltype(mesh.pending_vertices)().swap(mesh.pending_vertices);
    std::vector<uint32_t>().swap(mesh.pending_indices);
}
#endif

void Model3D::uploadPending()
{
#ifdef MCRF_HAS_GL
    for (auto& mesh : meshes_) uploadMesh(mesh);
    for (auto& mesh : skinned_meshes_) uploadMesh(mesh);
#endif
}

// =============================================================================
// Model Information
// =============================================================================

int Model3D::getVertexCount() const
{
    int total = 0;
    for (const auto& mesh : meshes_) {
        total += mesh.vertex_count;
    }
    for (const auto& mesh : skinned_meshes_) {
        total += mesh.vertex_count;
    }
    return total;
}

bool Model3D::hasUVs() const
{
    for (const auto& mesh : meshes_) if (mesh.has_uvs) return true;
    for (const auto& mesh : skinned_meshes_) if (mesh.has_uvs) return true;
    return false;
}

int Model3D::getTriangleCount() const
{
    int total = 0;
    for (const auto& mesh : meshes_) {
        if (mesh.index_count > 0) {
            total += mesh.index_count / 3;
        } else {
            total += mesh.vertex_count / 3;
        }
    }
    for (const auto& mesh : skinned_meshes_) {
        if (mesh.index_count > 0) {
            total += mesh.index_count / 3;
        } else {
            total += mesh.vertex_count / 3;
        }
    }
    return total;
}

// =============================================================================
// Rendering
// =============================================================================

#ifdef MCRF_HAS_GL
// Per-draw tint (#609, #614): the shader multiplies u_tint in only while u_tint_on is 1, so every
// other draw path (which never sets it) is untouched. Returns u_tint_on's location; the caller
// switches it back off when it drew with a tint.
static int beginTint(unsigned int shader, const vec4* tint)
{
    int tintOnLoc = glGetUniformLocation(shader, "u_tint_on");
    int tintLoc = glGetUniformLocation(shader, "u_tint");
    if (tint && tintOnLoc >= 0 && tintLoc >= 0) {
        glUniform1f(tintOnLoc, 1.0f);
        glUniform4f(tintLoc, tint->x, tint->y, tint->z, tint->w);
    } else if (tintOnLoc >= 0) {
        glUniform1f(tintOnLoc, 0.0f);
    }
    return tintOnLoc;
}

// Texture and unlit state per submesh (#652, #654, #805). A draw starts from the pass defaults
// (Viewport3D::beginPass: u_has_texture off, u_unlit 0, identity UV mapping, clamped UVs, no
// texture bound) and sets, for every submesh, exactly the state that submesh needs; end() puts
// the defaults back, so nothing leaks into the next entity, instance, terrain, voxel or
// billboard draw.
//
// Which texture a submesh shows: the model's override (Model3D.texture) when set, else the
// texture of the material its material_index names (a glTF baseColorTexture), else none. The
// UV wrap is the material's (its texture's sampler) whichever texture is drawn: it belongs to
// the UVs the file was authored with. A mesh with no material clamps, as before #805.
//
// Which part of that texture (#742, #811): the draw's DrawCells pick a sprite cell per submesh
// (its material's cell, else the whole-model cell), counted in the texture that submesh
// actually draws, so a body texture and a face atlas of different sprite sizes each map their
// own cells. The cell is set per submesh and the identity mapping put back for a submesh with
// none, so one submesh's cell never reaches the next.
namespace {
struct SurfaceState {
    int hasTexLoc = -1, unlitLoc = -1, wrapLoc = -1;
    const Model3D& model_;
    const DrawCells* cells_;
    unsigned int boundHandle = 0;     // the texture bound to unit 0 by this draw, 0: none yet
    UvWrap wrapS = UvWrap::Clamp, wrapT = UvWrap::Clamp;   // what u_uv_wrap holds

    int offLoc = -1, scaleLoc = -1, clampLoc = -1;
    bool mapped = false;          // a cell mapping is set: the next uncelled submesh and end()
                                  // put the identity mapping back

    // `cells` (#742, #811): the draw's sprite cells, nullptr = every texture whole.
    SurfaceState(unsigned int shader, const Model3D& model, const DrawCells* cells)
        : model_(model), cells_(cells) {
        hasTexLoc = glGetUniformLocation(shader, "u_has_texture");
        unlitLoc = glGetUniformLocation(shader, "u_unlit");
        wrapLoc = glGetUniformLocation(shader, "u_uv_wrap");
        // UVs span the whole texture (0..1) unless a submesh names a cell of it: set
        // explicitly rather than trusted from whatever drew before.
        offLoc = glGetUniformLocation(shader, "u_uv_offset");
        scaleLoc = glGetUniformLocation(shader, "u_uv_scale");
        clampLoc = glGetUniformLocation(shader, "u_uv_clamp");
        setMapping(UVCell{});
    }

    void setMapping(const UVCell& c) {
        if (offLoc >= 0) glUniform2f(offLoc, c.offset.x, c.offset.y);
        if (scaleLoc >= 0) glUniform2f(scaleLoc, c.scale.x, c.scale.y);
        if (clampLoc >= 0) glUniform4f(clampLoc, c.clamp.x, c.clamp.y, c.clamp.z, c.clamp.w);
    }

    // A cell the submesh's texture does not have: the texture in effect changed after the cell
    // was checked (a shared model's Model3D.texture replaced). Reported once per material,
    // cell and cell count; the submesh is not drawn (a wrong cell or the whole texture would
    // hide the mistake). Only that submesh: the rest of the model (a body around a stale face)
    // still draws, so the problem shows exactly where it is.
    void reportStale(int material_index, int cell, const PyTexture* tex) const {
        const bool own = cells_->hasMaterialCell(material_index);
        const ModelMaterial* mat = model_.materialAt(material_index);
        const std::string matName = mat ? (mat->name.empty() ? "#" + std::to_string(material_index)
                                                             : "'" + mat->name + "'")
                                        : "(none)";
        const int count = tex ? tex->getSpriteCount() : 0;
        char key[160], msg[512];
        std::snprintf(key, sizeof key, "Entity3D.cell:%s:%d:%d:%d:%d", model_.getName().c_str(),
                      material_index, own ? 1 : 0, cell, count);
        const std::string what = own ? "material cell " + std::to_string(cell) + " of material " + matName
                                     : "sprite_index " + std::to_string(cell);
        const std::string whose = model_.getTexture() ? std::string("the model's texture")
                                                      : "the texture of material " + matName;
        if (tex) {
            std::snprintf(msg, sizeof msg,
                "Entity3D %s is out of range for %s (model '%s', %d cells): the texture "
                "changed after the cell was set; that submesh is not drawn until one of them "
                "is fixed", what.c_str(), whose.c_str(), model_.getName().c_str(), count);
        } else {
            std::snprintf(msg, sizeof msg,
                "Entity3D %s: material %s of model '%s' has no texture any more (0 cells); "
                "that submesh is not drawn until the cell is None or it has a texture",
                what.c_str(), matName.c_str(), model_.getName().c_str());
        }
        mcrf::warnOnceAbout(key, msg);
    }

    // False: do not draw this submesh (a stale cell, reported).
    bool apply(int material_index, bool has_uvs, bool unlit) {
        const ModelMaterial* mat = model_.materialAt(material_index);
        PyTexture* tex = model_.textureFor(material_index);
        const bool textured = tex && has_uvs;
        int cell = -1;
        if (cells_ && has_uvs) {
            cell = cells_->cellFor(material_index);
            // A material's own cell was checked against a texture this submesh drew; losing
            // it is stale. The whole-model cell ignores untextured submeshes (the entity
            // checks that some submesh is textured).
            if (cell >= 0 && !tex && cells_->hasMaterialCell(material_index)) {
                reportStale(material_index, cell, nullptr);
                return false;
            }
            if (!tex) cell = -1;
        }
        if (cell >= 0) {
            UVCell c;
            if (!UVCell::forSprite(*tex, cell, c)) {
                reportStale(material_index, cell, tex);
                return false;
            }
            setMapping(c);
            mapped = true;
        } else if (mapped) {
            setMapping(UVCell{});
            mapped = false;
        }
        if (textured) {
            const unsigned int handle = tex->nativeTexture();   // #755: the device's GL name
            if (handle != boundHandle) {
                glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, handle);
                boundHandle = handle;
            }
            const UvWrap s = mat ? mat->wrap_s : UvWrap::Clamp;
            const UvWrap t = mat ? mat->wrap_t : UvWrap::Clamp;
            if ((s != wrapS || t != wrapT) && wrapLoc >= 0) {
                glUniform2f(wrapLoc, float(int(s)), float(int(t)));
            }
            wrapS = s;
            wrapT = t;
        }
        if (hasTexLoc >= 0) glUniform1i(hasTexLoc, textured ? 1 : 0);
        if (unlitLoc >= 0) glUniform1f(unlitLoc, unlit ? 1.0f : 0.0f);
        return true;
    }

    void end() {
        if (boundHandle) {
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, 0);
        }
        if (hasTexLoc >= 0) glUniform1i(hasTexLoc, 0);
        if (unlitLoc >= 0) glUniform1f(unlitLoc, 0.0f);
        if (wrapLoc >= 0 && (wrapS != UvWrap::Clamp || wrapT != UvWrap::Clamp))
            glUniform2f(wrapLoc, 0.0f, 0.0f);
        if (mapped) setMapping(UVCell{});
    }
};
}  // namespace
#endif

int Model3D::findMaterial(const std::string& name) const
{
    int found = -1;
    for (size_t i = 0; i < materials_.size(); ++i) {
        if (materials_[i].name != name) continue;
        if (found >= 0) return -2;
        found = static_cast<int>(i);
    }
    return found;
}

std::vector<std::pair<int, bool>> Model3D::surfaces() const
{
    std::vector<std::pair<int, bool>> out;
    out.reserve(meshes_.size() + skinned_meshes_.size());
    for (const auto& m : skinned_meshes_) out.emplace_back(m.material_index, m.has_uvs);
    for (const auto& m : meshes_) out.emplace_back(m.material_index, m.has_uvs);
    return out;
}

bool UVCell::forSprite(const PyTexture& tex, int index, UVCell& out)
{
    const int cols = tex.getSheetWidth(), count = tex.getSpriteCount();
    if (index < 0 || cols <= 0 || count <= 0 || index >= count) return false;
    const mcrf::Vector2u size = tex.size();
    if (size.x == 0 || size.y == 0) return false;
    // A cell is sprite_width x sprite_height texels; the sheet may leave a partial strip at
    // the right or bottom, which is not a cell (Texture.sheet_width counts whole cells).
    const float cu = static_cast<float>(tex.sprite_width) / size.x;
    const float cv = static_cast<float>(tex.sprite_height) / size.y;
    const float u0 = (index % cols) * cu, v0 = (index / cols) * cv;
    const float hu = 0.5f / size.x, hv = 0.5f / size.y;
    out.offset = vec2(u0, v0);
    out.scale = vec2(cu, cv);
    out.clamp = vec4(u0 + hu, v0 + hv, u0 + cu - hu, v0 + cv - hv);
    return true;
}

void Model3D::render(unsigned int shader, const mat4& model,
                     const mat4& view, const mat4& projection, const vec4* tint, bool unlit,
                     const DrawCells* cells)
{
#ifdef MCRF_HAS_GL
    if (!gl::isGLReady()) return;

    // A skinned model with no pose given (no clip playing, #656): its vertices live in
    // skinned_meshes_, which only renderSkinned draws. Draw the rest pose: the default local
    // transforms through the skeleton, as a clip sampled at a keyframe would produce.
    if (has_skeleton_ && !skinned_meshes_.empty()) {
        std::vector<mat4> global, rest;
        skeleton_.computeGlobalTransforms(default_bone_transforms_, global);
        skeleton_.computeBoneMatrices(global, rest);
        renderSkinned(shader, model, view, projection, rest, tint, unlit, cells);
        return;
    }

    // Calculate MVP
    mat4 mvp = projection * view * model;

    // Set uniforms (shader should already be bound)
    int mvpLoc = glGetUniformLocation(shader, "u_mvp");

    if (mvpLoc >= 0) glUniformMatrix4fv(mvpLoc, 1, GL_FALSE, mvp.data());
    setModelUniforms(shader, model);

    uploadPending();  // first draw: create the GPU buffers (render thread, context current)

    int tintOnLoc = beginTint(shader, tint);
    SurfaceState surface(shader, *this, cells);

    // Render each mesh
    for (const auto& mesh : meshes_) {
        if (mesh.vertex_count == 0) continue;

        if (!surface.apply(mesh.material_index, mesh.has_uvs, unlit || mesh.unlit)) continue;
        glBindVertexArray(mesh.vao);
        if (mesh.index_count > 0) {
            glDrawElements(GL_TRIANGLES, mesh.index_count, GL_UNSIGNED_INT, 0);
        } else {
            glDrawArrays(GL_TRIANGLES, 0, mesh.vertex_count);
        }
        glBindVertexArray(0);
    }

    surface.end();
    if (tint && tintOnLoc >= 0) glUniform1f(tintOnLoc, 0.0f);
#endif
}

// =============================================================================
// Procedural Primitives
// =============================================================================

std::shared_ptr<Model3D> Model3D::cube(float size, const vec4& color)
{
    auto model = std::make_shared<Model3D>();
    model->name_ = "cube";

    float s = size * 0.5f;

    // 24 vertices (4 per face for proper normals)
    std::vector<MeshVertex> vertices;
    vertices.reserve(24);

    // Helper to add a face
    auto addFace = [&](vec3 p0, vec3 p1, vec3 p2, vec3 p3, vec3 normal) {
        MeshVertex v;
        v.normal = normal;
        v.color = color;

        // p0..p3 run bottom-left, bottom-right, top-right, top-left seen from outside; v runs
        // down like image rows (#652), so a texture is upright on the side faces.
        v.position = p0; v.texcoord = vec2(0, 1); vertices.push_back(v);
        v.position = p1; v.texcoord = vec2(1, 1); vertices.push_back(v);
        v.position = p2; v.texcoord = vec2(1, 0); vertices.push_back(v);
        v.position = p3; v.texcoord = vec2(0, 0); vertices.push_back(v);
    };

    // Front face (+Z)
    addFace(vec3(-s, -s,  s), vec3( s, -s,  s), vec3( s,  s,  s), vec3(-s,  s,  s), vec3(0, 0, 1));
    // Back face (-Z)
    addFace(vec3( s, -s, -s), vec3(-s, -s, -s), vec3(-s,  s, -s), vec3( s,  s, -s), vec3(0, 0, -1));
    // Right face (+X)
    addFace(vec3( s, -s,  s), vec3( s, -s, -s), vec3( s,  s, -s), vec3( s,  s,  s), vec3(1, 0, 0));
    // Left face (-X)
    addFace(vec3(-s, -s, -s), vec3(-s, -s,  s), vec3(-s,  s,  s), vec3(-s,  s, -s), vec3(-1, 0, 0));
    // Top face (+Y)
    addFace(vec3(-s,  s,  s), vec3( s,  s,  s), vec3( s,  s, -s), vec3(-s,  s, -s), vec3(0, 1, 0));
    // Bottom face (-Y)
    addFace(vec3(-s, -s, -s), vec3( s, -s, -s), vec3( s, -s,  s), vec3(-s, -s,  s), vec3(0, -1, 0));

    // Indices for 6 faces (2 triangles each)
    std::vector<uint32_t> indices;
    indices.reserve(36);
    for (int face = 0; face < 6; ++face) {
        uint32_t base = face * 4;
        indices.push_back(base + 0);
        indices.push_back(base + 1);
        indices.push_back(base + 2);
        indices.push_back(base + 0);
        indices.push_back(base + 2);
        indices.push_back(base + 3);
    }

    model->meshes_.push_back(createMesh(vertices, indices));
    model->meshes_.back().has_uvs = true;
    model->bounds_min_ = vec3(-s, -s, -s);
    model->bounds_max_ = vec3(s, s, s);

    return model;
}

std::shared_ptr<Model3D> Model3D::plane(float width, float depth, int segments, const vec4& color)
{
    auto model = std::make_shared<Model3D>();
    model->name_ = "plane";

    segments = std::max(1, segments);
    float hw = width * 0.5f;
    float hd = depth * 0.5f;

    std::vector<MeshVertex> vertices;
    std::vector<uint32_t> indices;

    // Generate grid of vertices
    int cols = segments + 1;
    int rows = segments + 1;
    vertices.reserve(cols * rows);

    for (int z = 0; z < rows; ++z) {
        for (int x = 0; x < cols; ++x) {
            MeshVertex v;
            float u = static_cast<float>(x) / segments;
            float w = static_cast<float>(z) / segments;

            v.position = vec3(
                -hw + u * width,
                0.0f,
                -hd + w * depth
            );
            v.texcoord = vec2(u, w);
            v.normal = vec3(0, 1, 0);
            v.color = color;

            vertices.push_back(v);
        }
    }

    // Generate indices
    indices.reserve(segments * segments * 6);
    for (int z = 0; z < segments; ++z) {
        for (int x = 0; x < segments; ++x) {
            uint32_t i0 = z * cols + x;
            uint32_t i1 = i0 + 1;
            uint32_t i2 = i0 + cols;
            uint32_t i3 = i2 + 1;

            indices.push_back(i0);
            indices.push_back(i2);
            indices.push_back(i1);

            indices.push_back(i1);
            indices.push_back(i2);
            indices.push_back(i3);
        }
    }

    model->meshes_.push_back(createMesh(vertices, indices));
    model->meshes_.back().has_uvs = true;
    model->bounds_min_ = vec3(-hw, 0, -hd);
    model->bounds_max_ = vec3(hw, 0, hd);

    return model;
}

std::shared_ptr<Model3D> Model3D::sphere(float radius, int segments, int rings, const vec4& color)
{
    auto model = std::make_shared<Model3D>();
    model->name_ = "sphere";

    segments = std::max(3, segments);
    rings = std::max(2, rings);

    std::vector<MeshVertex> vertices;
    std::vector<uint32_t> indices;

    // Generate vertices
    for (int y = 0; y <= rings; ++y) {
        float v = static_cast<float>(y) / rings;
        float phi = v * PI;

        for (int x = 0; x <= segments; ++x) {
            float u = static_cast<float>(x) / segments;
            float theta = u * 2.0f * PI;

            MeshVertex vert;
            vert.normal = vec3(
                std::sin(phi) * std::cos(theta),
                std::cos(phi),
                std::sin(phi) * std::sin(theta)
            );
            vert.position = vert.normal * radius;
            vert.texcoord = vec2(u, v);
            vert.color = color;

            vertices.push_back(vert);
        }
    }

    // Generate indices
    for (int y = 0; y < rings; ++y) {
        for (int x = 0; x < segments; ++x) {
            uint32_t i0 = y * (segments + 1) + x;
            uint32_t i1 = i0 + 1;
            uint32_t i2 = i0 + (segments + 1);
            uint32_t i3 = i2 + 1;

            // Counter-clockwise seen from outside (i1 runs toward +theta, i2 one ring
            // lower): front faces point outward, so back-face culling keeps the near side.
            indices.push_back(i0);
            indices.push_back(i1);
            indices.push_back(i2);

            indices.push_back(i1);
            indices.push_back(i3);
            indices.push_back(i2);
        }
    }

    model->meshes_.push_back(createMesh(vertices, indices));
    model->meshes_.back().has_uvs = true;
    model->bounds_min_ = vec3(-radius, -radius, -radius);
    model->bounds_max_ = vec3(radius, radius, radius);

    return model;
}

// =============================================================================
// Building from vertex / face data (#621), cylinder and cone (#622)
// =============================================================================

namespace {
// A face's corners may sit this far off its plane, as a fraction of its longest edge (#621).
constexpr double kPlanarTolerance = 1e-3;

// Newell's normal of a polygon: its length is twice the polygon's area (planar polygons).
struct dvec3 { double x = 0, y = 0, z = 0; };
dvec3 dv(const vec3& v) { return {v.x, v.y, v.z}; }
dvec3 dsub(dvec3 a, dvec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
dvec3 dcross(dvec3 a, dvec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
double ddot(dvec3 a, dvec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
double dlen(dvec3 a) { return std::sqrt(ddot(a, a)); }
}  // namespace

std::shared_ptr<Model3D> Model3D::fromFaces(const FaceMeshInput& in, BuildError& kind,
                                            std::string& message)
{
    kind = BuildError::None;
    const size_t nv = in.vertices.size();
    const size_t nf = in.faces.size();
    auto fail = [&](BuildError k, std::string msg) -> std::shared_ptr<Model3D> {
        kind = k;
        message = std::move(msg);
        return nullptr;
    };
    auto at = [](size_t i) { return "[" + std::to_string(i) + "]"; };

    for (size_t i = 0; i < nv; ++i) {
        const vec3& v = in.vertices[i];
        if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z))
            return fail(BuildError::Value, "vertices" + at(i) + " is not finite");
    }
    if (!in.face_colors.empty() && !in.vertex_colors.empty())
        return fail(BuildError::Value, "give face_colors or vertex_colors, not both");
    if (in.face_colors.size() > 1 && in.face_colors.size() != nf)
        return fail(BuildError::Value, "face_colors has " + std::to_string(in.face_colors.size()) +
                    " colours for " + std::to_string(nf) + " faces (give one, or one per face)");
    if (!in.vertex_colors.empty() && in.vertex_colors.size() != nv)
        return fail(BuildError::Value, "vertex_colors has " + std::to_string(in.vertex_colors.size()) +
                    " colours for " + std::to_string(nv) + " vertices");
    if (!in.normals.empty() && in.smooth)
        return fail(BuildError::Value, "give normals or smooth=True, not both (smooth computes normals)");
    if (!in.normals.empty() && in.normals.size() != nv)
        return fail(BuildError::Value, "normals has " + std::to_string(in.normals.size()) +
                    " entries for " + std::to_string(nv) + " vertices (one per vertex)");
    if (!in.uvs.empty() && in.uvs.size() != nf)
        return fail(BuildError::Value, "uvs has " + std::to_string(in.uvs.size()) + " entries for " +
                    std::to_string(nf) + " faces (one per face)");
    if (!in.unlit.empty() && in.unlit.size() != nf)
        return fail(BuildError::Value, "unlit has " + std::to_string(in.unlit.size()) + " entries for " +
                    std::to_string(nf) + " faces (one per face)");

    // Materials (#811)
    const size_t nm = in.materials.size();
    if (nm > 0 && in.face_materials.empty() && nf > 0)
        return fail(BuildError::Value, "materials needs face_materials: one material index per face");
    if (nm == 0 && !in.face_materials.empty())
        return fail(BuildError::Value, "face_materials needs materials");
    if (!in.face_materials.empty() && in.face_materials.size() != nf)
        return fail(BuildError::Value, "face_materials has " + std::to_string(in.face_materials.size()) +
                    " entries for " + std::to_string(nf) + " faces (one per face)");
    for (size_t m = 0; m < nm; ++m) {
        const std::string& mn = in.materials[m].name;
        if (mn.empty())
            return fail(BuildError::Value, "materials" + at(m) + " has an empty name");
        bool digits = true;
        for (char ch : mn) digits = digits && ch >= '0' && ch <= '9';
        if (digits)
            return fail(BuildError::Value, "materials" + at(m) + " is named '" + mn +
                        "', only digits: material[" + mn + "] would read it as an index");
        for (size_t o = 0; o < m; ++o)
            if (in.materials[o].name == mn)
                return fail(BuildError::Value, "materials" + at(m) + " repeats the name '" + mn +
                            "' of materials" + at(o));
    }
    for (size_t f = 0; f < in.face_materials.size(); ++f) {
        const long long m = in.face_materials[f];
        if (m < 0 || static_cast<unsigned long long>(m) >= nm)
            return fail(BuildError::Index, "face_materials" + at(f) + " = " + std::to_string(m) +
                        " names no material (there are " + std::to_string(nm) + ")");
        const bool faceUV = !in.uvs.empty() && !in.uvs[f].empty();
        if (in.materials[m].texture && !faceUV)
            return fail(BuildError::Value, "faces" + at(f) + " uses material '" +
                        in.materials[m].name + "', which has a texture, but has no uvs");
    }

    // Skinning (#791, #796)
    const size_t nb = in.bones.size();
    const bool skinned = nb > 0 || !in.joints.empty() || !in.weights.empty();
    if (skinned) {
        if (nb == 0)
            return fail(BuildError::Value, "joints and weights need bones");
        if (in.joints.empty() || in.weights.empty())
            return fail(BuildError::Value, "a skinned mesh needs bones, joints and weights together");
        if (nb > static_cast<size_t>(MAX_BONES))
            return fail(BuildError::Value, "bones has " + std::to_string(nb) +
                        " bones; a skinned model may have at most " + std::to_string(MAX_BONES));
        if (in.joints.size() != nv)
            return fail(BuildError::Value, "joints has " + std::to_string(in.joints.size()) +
                        " entries for " + std::to_string(nv) + " vertices (one per vertex)");
        if (in.weights.size() != nv)
            return fail(BuildError::Value, "weights has " + std::to_string(in.weights.size()) +
                        " entries for " + std::to_string(nv) + " vertices (one per vertex)");
        for (size_t b = 0; b < nb; ++b) {
            const auto& bone = in.bones[b];
            if (bone.name.empty())
                return fail(BuildError::Value, "bones" + at(b) + " has an empty name");
            for (size_t o = 0; o < b; ++o)
                if (in.bones[o].name == bone.name)
                    return fail(BuildError::Value, "bones" + at(b) + " repeats the name '" +
                                bone.name + "' of bones" + at(o));
            // Parents come first: a forward or self reference (and so any cycle) is refused.
            if (bone.parent < -1 || bone.parent >= static_cast<long long>(b))
                return fail(BuildError::Value, "bones" + at(b) + " has parent " +
                            std::to_string(bone.parent) + "; a parent is -1 (a root) or an "
                            "earlier bone (0.." + std::to_string(static_cast<long long>(b) - 1) + ")");
            const vec3& t = bone.t; const vec3& s = bone.s; const quat& r = bone.r;
            if (!std::isfinite(t.x) || !std::isfinite(t.y) || !std::isfinite(t.z) ||
                !std::isfinite(r.x) || !std::isfinite(r.y) || !std::isfinite(r.z) || !std::isfinite(r.w))
                return fail(BuildError::Value, "bones" + at(b) + " has a non-finite rest transform");
            if (s.x == 0.0f || s.y == 0.0f || s.z == 0.0f || !std::isfinite(s.x) ||
                !std::isfinite(s.y) || !std::isfinite(s.z))
                return fail(BuildError::Value, "bones" + at(b) + " scale factors must be finite and non-zero");
            {
                bool digits = true;
                for (char ch : bone.name) digits = digits && ch >= '0' && ch <= '9';
                if (digits)
                    return fail(BuildError::Value, "bones" + at(b) + " is named '" + bone.name +
                                "', only digits: bone[" + bone.name + "] would read it as an index");
            }
            if (!(r.lengthSquared() > 1e-12f))
                return fail(BuildError::Value, "bones" + at(b) + " rotation is a zero quaternion");
        }
        for (size_t v = 0; v < nv; ++v) {
            const float* w = &in.weights[v].x;
            float sum = 0.0f;
            for (int c = 0; c < 4; ++c) {
                if (in.joints[v][c] >= nb)
                    return fail(BuildError::Index, "joints" + at(v) + at(c) + " = " +
                                std::to_string(in.joints[v][c]) + " names no bone (there are " +
                                std::to_string(nb) + ")");
                if (!std::isfinite(w[c]) || w[c] < 0.0f)
                    return fail(BuildError::Value, "weights" + at(v) + at(c) +
                                " must be finite and >= 0");
                sum += w[c];
            }
            if (!(sum > 0.0f))
                return fail(BuildError::Value, "weights" + at(v) + " are all zero");
        }
    }

    std::vector<vec3> givenNormals(in.normals.size());
    for (size_t i = 0; i < in.normals.size(); ++i) {
        const vec3& n = in.normals[i];
        if (!std::isfinite(n.x) || !std::isfinite(n.y) || !std::isfinite(n.z))
            return fail(BuildError::Value, "normals" + at(i) + " is not finite");
        double l = std::sqrt(double(n.x) * n.x + double(n.y) * n.y + double(n.z) * n.z);
        if (!(l > 1e-12))
            return fail(BuildError::Value, "normals" + at(i) + " has zero length");
        givenNormals[i] = vec3(float(n.x / l), float(n.y / l), float(n.z / l));
    }

    // Validate every face; keep its (area-weighted) Newell normal.
    std::vector<dvec3> faceNormal(nf);
    for (size_t f = 0; f < nf; ++f) {
        const auto& face = in.faces[f];
        const size_t n = face.size();
        if (n < 3)
            return fail(BuildError::Value, "faces" + at(f) + " has " + std::to_string(n) +
                        " corners; a face needs at least 3");
        for (size_t c = 0; c < n; ++c) {
            if (face[c] < 0 || static_cast<unsigned long long>(face[c]) >= nv)
                return fail(BuildError::Index, "faces" + at(f) + at(c) + " = " +
                            std::to_string(face[c]) + " is out of range for " +
                            std::to_string(nv) + " vertices");
        }
        for (size_t c = 0; c < n; ++c)
            for (size_t d = c + 1; d < n; ++d)
                if (face[c] == face[d])
                    return fail(BuildError::Value, "faces" + at(f) + " repeats vertex " +
                                std::to_string(face[c]));
        if (!in.uvs.empty() && !in.uvs[f].empty()) {   // empty: this face is untextured
            if (in.uvs[f].size() != n)
                return fail(BuildError::Value, "uvs" + at(f) + " has " +
                            std::to_string(in.uvs[f].size()) + " (u, v) pairs for a face of " +
                            std::to_string(n) + " corners");
            for (size_t c = 0; c < n; ++c)
                if (!std::isfinite(in.uvs[f][c].x) || !std::isfinite(in.uvs[f][c].y))
                    return fail(BuildError::Value, "uvs" + at(f) + at(c) + " is not finite");
        }

        dvec3 N;
        double maxEdge = 0.0;
        for (size_t c = 0; c < n; ++c) {
            dvec3 a = dv(in.vertices[face[c]]), b = dv(in.vertices[face[(c + 1) % n]]);
            dvec3 cr = dcross(a, b);
            N = {N.x + cr.x, N.y + cr.y, N.z + cr.z};
            maxEdge = std::max(maxEdge, dlen(dsub(b, a)));
        }
        const double nlen = dlen(N);
        const double size2 = maxEdge * maxEdge;
        // Zero area, relative to the face's own size (collinear or coincident corners).
        if (!(nlen > 1e-9 * size2))
            return fail(BuildError::Value, "faces" + at(f) + " has zero area (its corners are "
                        "collinear or coincide)");
        if (n > 3) {
            const dvec3 unitN = {N.x / nlen, N.y / nlen, N.z / nlen};
            const dvec3 p0 = dv(in.vertices[face[0]]);
            // Planar: every corner within kPlanarTolerance x the longest edge of the plane
            // through the first corner (normal: Newell's).
            for (size_t c = 1; c < n; ++c) {
                double d = ddot(dsub(dv(in.vertices[face[c]]), p0), unitN);
                if (std::fabs(d) > kPlanarTolerance * maxEdge)
                    return fail(BuildError::Value, "faces" + at(f) + " is not planar: corner " +
                                std::to_string(c) + " is " + std::to_string(std::fabs(d)) +
                                " off the plane of the others");
            }
            // Convex: no corner turns the other way (a straight corner is allowed)...
            for (size_t c = 0; c < n; ++c) {
                dvec3 a = dv(in.vertices[face[(c + n - 1) % n]]);
                dvec3 b = dv(in.vertices[face[c]]);
                dvec3 d = dv(in.vertices[face[(c + 1) % n]]);
                if (ddot(dcross(dsub(b, a), dsub(d, b)), unitN) < -1e-6 * size2)
                    return fail(BuildError::Value, "faces" + at(f) + " is not convex (corner " +
                                std::to_string(c) + " turns inward)");
            }
            // ...and every triangle of the fan from the first corner has area (a corner on
            // a line through the first corner would leave a zero-area sliver), turning the
            // face's way (this also rejects a self-crossing face such as a pentagram).
            for (size_t c = 1; c + 1 < n; ++c) {
                dvec3 t = dcross(dsub(dv(in.vertices[face[c]]), p0),
                                 dsub(dv(in.vertices[face[c + 1]]), p0));
                if (!(ddot(t, unitN) > 1e-6 * size2))
                    return fail(BuildError::Value, "faces" + at(f) + " is not convex: the fan "
                                "triangle (0, " + std::to_string(c) + ", " + std::to_string(c + 1) +
                                ") from its first corner is empty or folded (corners collinear "
                                "with the first corner, or a self-crossing outline)");
            }
        }
        faceNormal[f] = N;
    }

    // Smooth: a vertex's normal is the area-weighted sum of the normals of the faces that
    // use it. Where those cancel (two faces back to back), a corner keeps its face's normal.
    std::vector<dvec3> vertexSum;
    std::vector<double> vertexWeight;
    if (in.smooth) {
        vertexSum.assign(nv, dvec3{});
        vertexWeight.assign(nv, 0.0);
        for (size_t f = 0; f < nf; ++f) {
            for (long long idx : in.faces[f]) {
                dvec3& acc = vertexSum[idx];
                acc = {acc.x + faceNormal[f].x, acc.y + faceNormal[f].y, acc.z + faceNormal[f].z};
                vertexWeight[idx] += dlen(faceNormal[f]);
            }
        }
    }
    auto unit = [](dvec3 a) {
        double l = dlen(a);
        return vec3(static_cast<float>(a.x / l), static_cast<float>(a.y / l), static_cast<float>(a.z / l));
    };

    // Submeshes by (material, lit/unlit #654, with UVs/without: a face whose uvs entry is
    // None draws in its colour only, #652), in that key order (no materials: lit, unlit, lit
    // textured, unlit textured, as before #811). Every face corner gets its own vertex (a
    // face's colour, UVs and flat normal are its own).
    struct Group {
        std::vector<MeshVertex> verts;
        std::vector<uint32_t> idx;
        std::vector<uint32_t> source;   // each built vertex's input vertex (skinning, #791)
    };
    std::map<long long, Group> groups;   // key: (material + 1) * 4 + sub
    std::vector<MeshVertex> all;
    for (size_t f = 0; f < nf; ++f) {
        const auto& face = in.faces[f];
        const bool faceUnlit = !in.unlit.empty() && in.unlit[f];
        const bool faceUV = !in.uvs.empty() && !in.uvs[f].empty();
        const int sub = (faceUnlit ? 1 : 0) + (faceUV ? 2 : 0);
        const long long mat = in.face_materials.empty() ? -1 : in.face_materials[f];
        Group& g = groups[(mat + 1) * 4 + sub];
        const uint32_t base = static_cast<uint32_t>(g.verts.size());
        const vec3 flat = unit(faceNormal[f]);
        for (size_t c = 0; c < face.size(); ++c) {
            MeshVertex v;
            v.position = in.vertices[face[c]];
            v.normal = flat;
            if (!givenNormals.empty())
                v.normal = givenNormals[face[c]];
            if (in.smooth && dlen(vertexSum[face[c]]) > 1e-6 * vertexWeight[face[c]])
                v.normal = unit(vertexSum[face[c]]);
            if (!in.face_colors.empty())
                v.color = in.face_colors.size() == 1 ? in.face_colors[0] : in.face_colors[f];
            else if (!in.vertex_colors.empty())
                v.color = in.vertex_colors[face[c]];
            else
                v.color = vec4(1, 1, 1, 1);
            v.texcoord = faceUV ? in.uvs[f][c] : vec2(0, 0);
            g.verts.push_back(v);
            g.source.push_back(static_cast<uint32_t>(face[c]));
            all.push_back(v);
        }
        for (size_t c = 1; c + 1 < face.size(); ++c) {
            g.idx.push_back(base);
            g.idx.push_back(base + static_cast<uint32_t>(c));
            g.idx.push_back(base + static_cast<uint32_t>(c + 1));
        }
    }

    auto model = std::make_shared<Model3D>();
    for (const auto& mi : in.materials) {
        ModelMaterial m;
        m.name = mi.name;
        m.texture = mi.texture;
        // UVs outside 0..1 clamp, as from_mesh's texture= always has
        m.wrap_s = m.wrap_t = UvWrap::Clamp;
        model->materials_.push_back(std::move(m));
    }
    for (auto& [key, g] : groups) {
        const int sub = static_cast<int>(key % 4);
        const int mat = static_cast<int>(key / 4) - 1;
        if (skinned) {
            std::vector<SkinnedVertex> sv(g.verts.size());
            for (size_t i = 0; i < sv.size(); ++i) {
                const MeshVertex& v = g.verts[i];
                const uint32_t src = g.source[i];
                const auto& j = in.joints[src];
                const vec4& w = in.weights[src];
                const float sum = w.x + w.y + w.z + w.w;
                sv[i].position = v.position;
                sv[i].texcoord = v.texcoord;
                sv[i].normal = v.normal;
                sv[i].color = v.color;
                sv[i].bone_ids = vec4(float(j[0]), float(j[1]), float(j[2]), float(j[3]));
                sv[i].bone_weights = vec4(w.x / sum, w.y / sum, w.z / sum, w.w / sum);
            }
            model->skinned_meshes_.push_back(createSkinnedMesh(sv, g.idx));
            model->skinned_meshes_.back().unlit = (sub & 1) != 0;
            model->skinned_meshes_.back().has_uvs = (sub & 2) != 0;
            model->skinned_meshes_.back().material_index = mat;
        } else {
            model->meshes_.push_back(createMesh(g.verts, g.idx));
            model->meshes_.back().unlit = (sub & 1) != 0;
            model->meshes_.back().has_uvs = (sub & 2) != 0;
            model->meshes_.back().material_index = mat;
        }
    }
    model->computeBounds(all);
    if (skinned) {
        // The skeleton: rest transforms as given, the bind pose = the rest pose (so the rest
        // pose draws the vertices where they were given).
        model->skeleton_.bones.resize(nb);
        model->default_bone_transforms_.resize(nb);
        for (size_t b = 0; b < nb; ++b) {
            Bone& bone = model->skeleton_.bones[b];
            const auto& bin = in.bones[b];
            bone.name = bin.name;
            bone.parent_index = static_cast<int>(bin.parent);
            bone.rest_translation = bin.t;
            bone.rest_rotation = bin.r.normalized();
            bone.rest_scale = bin.s;
            bone.local_transform = BoneTRS{bone.rest_translation, bone.rest_rotation,
                                           bone.rest_scale}.toMatrix();
            model->default_bone_transforms_[b] = bone.local_transform;
            if (bone.parent_index < 0) model->skeleton_.root_bones.push_back(static_cast<int>(b));
        }
        std::vector<mat4> bind_global;
        model->skeleton_.computeGlobalTransforms(model->default_bone_transforms_, bind_global);
        for (size_t b = 0; b < nb; ++b)
            model->skeleton_.bones[b].inverse_bind_matrix = bind_global[b].inverse();
        model->has_skeleton_ = true;   // rest == bind by construction: rest_is_bind_ stays
    }
    return model;
}

namespace {
// A ring of `segments` points of radius r at height y, counter-clockwise seen from +y,
// starting on +z.
void ring(std::vector<vec3>& out, float r, float y, int segments)
{
    for (int i = 0; i < segments; ++i) {
        float a = 2.0f * PI * static_cast<float>(i) / static_cast<float>(segments);
        out.push_back(vec3(r * std::sin(a), y, r * std::cos(a)));
    }
}

// u around the side (0 at +z, increasing counter-clockwise seen from +y), v down.
// Caps map the disc onto the texture's inscribed circle.
vec2 capUV(const vec3& p, float r, bool top)
{
    return vec2(0.5f + 0.5f * p.x / r, 0.5f + (top ? 0.5f : -0.5f) * p.z / r);
}
}  // namespace

std::shared_ptr<Model3D> Model3D::cylinder(float radius, float height, int segments, const vec4& color)
{
    FaceMeshInput in;
    const float h = height * 0.5f;
    ring(in.vertices, radius, -h, segments);   // 0 .. s-1: bottom
    ring(in.vertices, radius, h, segments);    // s .. 2s-1: top
    const long long s = segments;
    for (long long i = 0; i < s; ++i) {
        long long j = (i + 1) % s;
        // Seen from outside: bottom i, bottom j, top j, top i is counter-clockwise.
        in.faces.push_back({i, j, s + j, s + i});
        float u0 = static_cast<float>(i) / s, u1 = static_cast<float>(i + 1) / s;
        in.uvs.push_back({vec2(u0, 1), vec2(u1, 1), vec2(u1, 0), vec2(u0, 0)});
    }
    std::vector<long long> top, bottom;
    std::vector<vec2> topUV, bottomUV;
    for (long long i = 0; i < s; ++i) {
        top.push_back(s + i);                    // counter-clockwise from +y
        topUV.push_back(capUV(in.vertices[s + i], radius, true));
        bottom.push_back(s - 1 - i);             // reversed: counter-clockwise from -y
        bottomUV.push_back(capUV(in.vertices[s - 1 - i], radius, false));
    }
    in.faces.push_back(top);
    in.uvs.push_back(topUV);
    in.faces.push_back(bottom);
    in.uvs.push_back(bottomUV);
    in.face_colors.push_back(color);

    BuildError kind;
    std::string message;
    auto model = fromFaces(in, kind, message);
    if (model) model->name_ = "cylinder";
    return model;
}

std::shared_ptr<Model3D> Model3D::cone(float radius, float height, int segments, const vec4& color)
{
    FaceMeshInput in;
    const float h = height * 0.5f;
    ring(in.vertices, radius, -h, segments);   // 0 .. s-1: base
    in.vertices.push_back(vec3(0, h, 0));      // s: apex
    const long long s = segments;
    for (long long i = 0; i < s; ++i) {
        long long j = (i + 1) % s;
        in.faces.push_back({i, j, s});
        float u0 = static_cast<float>(i) / s, u1 = static_cast<float>(i + 1) / s;
        in.uvs.push_back({vec2(u0, 1), vec2(u1, 1), vec2((u0 + u1) * 0.5f, 0)});
    }
    std::vector<long long> base;
    std::vector<vec2> baseUV;
    for (long long i = 0; i < s; ++i) {
        base.push_back(s - 1 - i);
        baseUV.push_back(capUV(in.vertices[s - 1 - i], radius, false));
    }
    in.faces.push_back(base);
    in.uvs.push_back(baseUV);
    in.face_colors.push_back(color);

    BuildError kind;
    std::string message;
    auto model = fromFaces(in, kind, message);
    if (model) model->name_ = "cone";
    return model;
}

// =============================================================================
// glTF Loading
// =============================================================================

/// #842: what stands between a file's numbers and memory. cgltf resolves every index in the
/// JSON but checks no size, so each accessor and image view is checked here before the loader
/// reads it. This is not cgltf_validate(), which
///   - adds and multiplies the file's 64-bit numbers without looking for overflow, and scans
///     index data before it has checked the view the data is in: it reads out of bounds itself;
///   - does not look for a buffer with no data, skips indices in a sparse accessor, and knows
///     nothing of inverse bind matrices, image views or how much an accessor makes us allocate;
///   - refuses files that are safe to read (morph weight counts, accessors nothing reads).
/// Only what is read is checked, so a fault in the rest of a file does not stop it loading.
struct GltfReads
{
    explicit GltfReads(cgltf_data* d) : data(d), allowance(UNBACKED)
    {
        for (size_t i = 0; i < d->buffers_count; ++i)
            if (d->buffers[i].data) allowance += d->buffers[i].size;
    }

    /// Why `view` cannot be read, or "".
    std::string viewProblem(const cgltf_buffer_view* view) const
    {
        const cgltf_buffer* buffer = view->buffer;
        const std::string b = "buffer " + std::to_string(cgltf_buffer_index(data, buffer));
        if (!buffer->data) {
            return b + " has no data" + (view->has_meshopt_compression
                ? " (the file is compressed with EXT_meshopt_compression, which the loader does not read)"
                : "");
        }
        if (view->offset > buffer->size || view->size > buffer->size - view->offset) {
            return "bufferView " + std::to_string(cgltf_buffer_view_index(data, view)) + " (" +
                   std::to_string(view->size) + " bytes from byte " + std::to_string(view->offset) +
                   ") runs past the end of " + b + " (" + std::to_string(buffer->size) + " bytes)";
        }
        return "";
    }

    /// Why `accessor` cannot be read, or "" (then every element of it can be).
    std::string accessorProblem(cgltf_accessor* accessor)
    {
        if (checked.count(accessor)) return "";
        const std::string a = "accessor " + std::to_string(cgltf_accessor_index(data, accessor));
        if (accessor->component_type == cgltf_component_type_invalid ||
            accessor->type == cgltf_type_invalid) {
            return a + " has a componentType or type that is missing or not one glTF defines";
        }
        if (accessor->count > static_cast<size_t>(INT_MAX)) {
            return a + " has " + std::to_string(accessor->count) + " elements, more than a model can hold";
        }
        const size_t element = cgltf_calc_size(accessor->type, accessor->component_type);
        if (accessor->buffer_view) {
            const std::string why = spanProblem(accessor->buffer_view, accessor->offset,
                                                accessor->stride, accessor->count, element);
            if (!why.empty()) return a + ": " + why;
        }
        if (accessor->is_sparse) {
            cgltf_accessor_sparse& sparse = accessor->sparse;
            if (sparse.count > accessor->count) {
                return a + ": sparse: " + std::to_string(sparse.count) + " entries for " +
                       std::to_string(accessor->count) + " elements";
            }
            const size_t index = cgltf_component_size(sparse.indices_component_type);
            if (index == 0) {
                return a + ": sparse: the indices' componentType is missing or not one glTF defines";
            }
            std::string why = spanProblem(sparse.indices_buffer_view, sparse.indices_byte_offset,
                                          index, sparse.count, index);
            if (why.empty()) {
                why = spanProblem(sparse.values_buffer_view, sparse.values_byte_offset,
                                  element, sparse.count, element);
            }
            if (!why.empty()) return a + ": sparse: " + why;
        }
        settle(accessor, element);
        checked.insert(accessor);
        return "";
    }

    /// Count `n` elements about to be stored (vertices, indices, clip values). False when the
    /// model has more than UNBACKED of them beyond what its buffers can hold at a byte each:
    /// an accessor needs no data (it is then all zeros) and may be named any number of times,
    /// so a file of a few hundred bytes can ask for any amount of memory.
    bool afford(size_t n)
    {
        if (n > allowance) return false;
        allowance -= n;
        return true;
    }
    static constexpr const char* TOO_MANY =
        " elements bring the model to millions more than its buffers hold data for";

private:
    static constexpr size_t UNBACKED = size_t(1) << 23;

    std::string spanProblem(const cgltf_buffer_view* view, size_t offset, size_t stride,
                            size_t count, size_t element) const
    {
        if (count == 0) return "";
        const std::string why = viewProblem(view);
        if (!why.empty()) return why;
        if (offset <= view->size && element <= view->size - offset &&
            count - 1 <= (view->size - offset - element) / stride) return "";
        return std::to_string(count) + " elements of " + std::to_string(element) +
               " bytes, " + std::to_string(stride) + " apart from byte " + std::to_string(offset) +
               ", do not fit in bufferView " + std::to_string(cgltf_buffer_view_index(data, view)) +
               " (" + std::to_string(view->size) + " bytes)";
    }

    /// Put a checked accessor's data where cgltf reads it correctly, copying it if it must:
    ///   - cgltf steps through sparse values by the base view's stride, but they are packed
    ///     (glTF 2.0, 3.6.2.3): over a strided view it reads the wrong bytes, and past the end;
    ///   - it loads components through typed pointers, which must be aligned. The format says
    ///     they are, but a file may not.
    void settle(cgltf_accessor* accessor, size_t element)
    {
        const size_t component = cgltf_component_size(accessor->component_type);
        if (accessor->buffer_view && accessor->count > 0) {
            const uint8_t* from = cgltf_buffer_view_data(accessor->buffer_view) + accessor->offset;
            if (!aligned(from, component) || accessor->stride % component != 0 ||
                (accessor->is_sparse && accessor->stride != element)) {
                accessor->buffer_view = pack(*accessor->buffer_view, from, accessor->stride,
                                             accessor->count, element);
                accessor->offset = 0;
                accessor->stride = element;
            }
        }
        cgltf_accessor_sparse& sparse = accessor->sparse;
        if (!accessor->is_sparse || sparse.count == 0) return;
        const uint8_t* from = cgltf_buffer_view_data(sparse.values_buffer_view) + sparse.values_byte_offset;
        if (!aligned(from, component)) {
            sparse.values_buffer_view =
                pack(*sparse.values_buffer_view, from, element, sparse.count, element);
            sparse.values_byte_offset = 0;
        }
        const size_t index = cgltf_component_size(sparse.indices_component_type);
        from = cgltf_buffer_view_data(sparse.indices_buffer_view) + sparse.indices_byte_offset;
        if (!aligned(from, index)) {
            sparse.indices_buffer_view =
                pack(*sparse.indices_buffer_view, from, index, sparse.count, index);
            sparse.indices_byte_offset = 0;
        }
    }

    static bool aligned(const uint8_t* p, size_t component)
    {
        return reinterpret_cast<uintptr_t>(p) % component == 0;
    }

    /// A view of our own holding `count` elements copied one after the other from `from`.
    cgltf_buffer_view* pack(const cgltf_buffer_view& like, const uint8_t* from, size_t stride,
                            size_t count, size_t element)
    {
        std::vector<uint8_t>& bytes = packed_bytes.emplace_back(count * element);
        for (size_t i = 0; i < count; ++i)
            std::memcpy(&bytes[i * element], from + i * stride, element);
        cgltf_buffer_view& view = packed_views.emplace_back(like);
        view.data = bytes.data();
        view.size = bytes.size();
        return &view;
    }

    cgltf_data* data;
    size_t allowance;
    std::unordered_set<const cgltf_accessor*> checked;
    std::deque<std::vector<uint8_t>> packed_bytes;   // deques: what they hold does not move
    std::deque<cgltf_buffer_view> packed_views;
};

namespace {
/// cgltf's file reader, but it allocates only what the file has: cgltf's own takes a buffer's
/// byteLength at its word and allocates that first (#842).
cgltf_result readGltfFile(const cgltf_memory_options*, const cgltf_file_options*,
                          const char* path, cgltf_size* size, void** out)
{
    const std::unique_ptr<FILE, int (*)(FILE*)> file(std::fopen(path, "rb"), &std::fclose);
    if (!file) return cgltf_result_file_not_found;
    if (std::fseek(file.get(), 0, SEEK_END) != 0) return cgltf_result_io_error;
    const long length = std::ftell(file.get());
    if (length < 0 || length == LONG_MAX) return cgltf_result_io_error;   // LONG_MAX: a directory
    if (std::fseek(file.get(), 0, SEEK_SET) != 0) return cgltf_result_io_error;
    const size_t wanted = *size ? *size : static_cast<size_t>(length);    // 0: the whole file
    if (wanted > static_cast<size_t>(length)) return cgltf_result_data_too_short;
    void* bytes = std::malloc(wanted ? wanted : 1);   // cgltf frees it, with free()
    if (!bytes) return cgltf_result_out_of_memory;
    if (std::fread(bytes, 1, wanted, file.get()) != wanted) {
        std::free(bytes);
        return cgltf_result_io_error;
    }
    *size = wanted;
    *out = bytes;
    return cgltf_result_success;
}
}  // namespace

std::shared_ptr<Model3D> Model3D::load(const std::string& path)
{
    try {
        return loadFile(path);
    } catch (const std::bad_alloc&) {
        lastError_ = path + ": not enough memory to load the model";
        lastErrorIsValue_ = false;
        return nullptr;
    }
}

std::shared_ptr<Model3D> Model3D::loadFile(const std::string& path)
{
    lastError_.clear();
    lastErrorIsValue_ = false;

    cgltf_options options = {};
    options.file.read = &readGltfFile;
    cgltf_data* data = nullptr;

    // Parse the file
    cgltf_result result = cgltf_parse_file(&options, path.c_str(), &data);
    if (result != cgltf_result_success) {
        lastError_ = "Failed to parse glTF file: " + path;
        return nullptr;
    }
    const std::unique_ptr<cgltf_data, decltype(&cgltf_free)> owner(data, &cgltf_free);

    auto malformed = [&](const std::string& why) {
        lastError_ = path + ": " + why;
        lastErrorIsValue_ = true;
        return nullptr;
    };

    // #842: cgltf allocates a data: URI's byteLength before it decodes (4 characters: 3 bytes)
    for (size_t b = 0; b < data->buffers_count; ++b) {
        const cgltf_buffer& buffer = data->buffers[b];
        if (buffer.uri && std::strncmp(buffer.uri, "data:", 5) == 0 &&
            buffer.size > std::strlen(buffer.uri) / 4 * 3) {
            return malformed("buffer " + std::to_string(b) + " has a byteLength of " +
                             std::to_string(buffer.size) + ", more than its data: URI holds");
        }
    }

    // Load buffers
    result = cgltf_load_buffers(&options, data, path.c_str());
    if (result != cgltf_result_success) {
        lastError_ = "Failed to load glTF buffers: " + path;
        return nullptr;
    }

    GltfReads reads(data);

    auto model = std::make_shared<Model3D>();

    // Extract filename for model name
    size_t lastSlash = path.find_last_of("/\\");
    if (lastSlash != std::string::npos) {
        model->name_ = path.substr(lastSlash + 1);
    } else {
        model->name_ = path;
    }

    // Remove extension
    size_t dot = model->name_.rfind('.');
    if (dot != std::string::npos) {
        model->name_ = model->name_.substr(0, dot);
    }

    // Check for skeleton
    model->has_skeleton_ = (data->skins_count > 0);
    // #796: the skinning shader holds MAX_BONES matrices; a bigger skeleton would skin out
    // of range. (Only the first skin is used, as loadSkeleton does.)
    const size_t joint_count = model->has_skeleton_ ? data->skins[0].joints_count : 0;
    if (joint_count > static_cast<size_t>(MAX_BONES)) {
        lastError_ = path + ": skin has " + std::to_string(joint_count) +
                     " joints; a skinned model may have at most " + std::to_string(MAX_BONES);
        lastErrorIsValue_ = true;
        return nullptr;
    }

    // #798: the skeleton composes bones in index order, so its bones are the skin's joints
    // in parent-first order; bone_of_joint maps a file joint index to its bone. Everything
    // that names a joint (vertex joints, inverse bind matrices, clip channels) is remapped.
    std::vector<int> bone_of_joint;
    if (model->has_skeleton_ && !jointOrder(&data->skins[0], data->nodes_count, bone_of_joint)) {
        lastError_ = path + ": " + lastError_;
        lastErrorIsValue_ = true;
        return nullptr;
    }

    // #805: materials first, so a texture that cannot be loaded fails the load before any mesh
    if (!model->loadMaterials(data, path, reads)) {
        return nullptr;
    }

    // Track all vertices for bounds calculation
    std::vector<MeshVertex> allVertices;

    // Process each mesh
    for (size_t i = 0; i < data->meshes_count; ++i) {
        cgltf_mesh* mesh = &data->meshes[i];

        for (size_t j = 0; j < mesh->primitives_count; ++j) {
            cgltf_primitive* prim = &mesh->primitives[j];

            // Only support triangles
            if (prim->type != cgltf_primitive_type_triangles) {
                continue;
            }

            std::vector<vec3> positions;
            std::vector<vec3> normals;
            std::vector<vec2> texcoords;
            std::vector<vec4> colors;
            std::vector<vec4> joints;   // Bone indices (as floats for shader compatibility)
            std::vector<vec4> weights;  // Bone weights

            // The attributes the loader reads. (One with no elements counts as absent.)
            cgltf_accessor *position = nullptr, *normal = nullptr, *texcoord = nullptr,
                           *color = nullptr, *joint = nullptr, *weight = nullptr;
            for (size_t k = 0; k < prim->attributes_count; ++k) {
                const cgltf_attribute& attr = prim->attributes[k];
                if (attr.data->count == 0) continue;
                if (attr.type == cgltf_attribute_type_position) position = attr.data;
                else if (attr.type == cgltf_attribute_type_normal) normal = attr.data;
                else if (attr.index != 0) continue;
                else if (attr.type == cgltf_attribute_type_texcoord) texcoord = attr.data;
                else if (attr.type == cgltf_attribute_type_color) color = attr.data;
                else if (attr.type == cgltf_attribute_type_joints) joint = attr.data;
                else if (attr.type == cgltf_attribute_type_weights) weight = attr.data;
            }

            // Skip if no positions
            if (!position) continue;
            const size_t vertCount = position->count;
            // Without a skeleton, or one of the two, the mesh is not skinned: neither is read
            const bool isSkinned = joint && weight && model->has_skeleton_;

            // #842: every one of them must hold vertCount elements that can be read
            const std::string where = "primitive " + std::to_string(j) + " of mesh " +
                                      std::to_string(i) + ": ";
            const std::pair<const char*, cgltf_accessor*> used[] = {
                {"POSITION", position}, {"NORMAL", normal}, {"TEXCOORD_0", texcoord},
                {"COLOR_0", color}, {"JOINTS_0", isSkinned ? joint : nullptr},
                {"WEIGHTS_0", isSkinned ? weight : nullptr}};
            for (const auto& [name, accessor] : used) {
                if (!accessor) continue;
                const std::string why = reads.accessorProblem(accessor);
                if (!why.empty()) return malformed(where + name + ": " + why);
                if (accessor->count < vertCount) {
                    return malformed(where + name + ": accessor " +
                                     std::to_string(cgltf_accessor_index(data, accessor)) + " has " +
                                     std::to_string(accessor->count) + " elements for " +
                                     std::to_string(vertCount) + " vertices");
                }
            }
            if (!reads.afford(vertCount)) {
                return malformed(where + "POSITION: accessor " +
                                 std::to_string(cgltf_accessor_index(data, position)) + "'s " +
                                 std::to_string(vertCount) + GltfReads::TOO_MANY);
            }

            positions.resize(vertCount);
            for (size_t v = 0; v < vertCount; ++v) {
                cgltf_accessor_read_float(position, v, &positions[v].x, 3);
            }
            if (normal) {
                normals.resize(vertCount);
                for (size_t v = 0; v < vertCount; ++v) {
                    cgltf_accessor_read_float(normal, v, &normals[v].x, 3);
                }
            }
            if (texcoord) {
                texcoords.resize(vertCount);
                for (size_t v = 0; v < vertCount; ++v) {
                    cgltf_accessor_read_float(texcoord, v, &texcoords[v].x, 2);
                }
            }
            if (color) {
                colors.resize(vertCount);
                for (size_t v = 0; v < vertCount; ++v) {
                    // Color can be vec3 or vec4
                    if (color->type == cgltf_type_vec4) {
                        cgltf_accessor_read_float(color, v, &colors[v].x, 4);
                    } else {
                        cgltf_accessor_read_float(color, v, &colors[v].x, 3);
                        colors[v].w = 1.0f;
                    }
                }
            }
            if (isSkinned) {
                // Bone indices - can be unsigned byte or unsigned short
                joints.resize(vertCount);
                weights.resize(vertCount);
                for (size_t v = 0; v < vertCount; ++v) {
                    // Read as uint then convert to float for shader compatibility
                    cgltf_uint indices[4] = {0, 0, 0, 0};
                    cgltf_accessor_read_uint(joint, v, indices, 4);
                    joints[v].x = static_cast<float>(indices[0]);
                    joints[v].y = static_cast<float>(indices[1]);
                    joints[v].z = static_cast<float>(indices[2]);
                    joints[v].w = static_cast<float>(indices[3]);
                    cgltf_accessor_read_float(weight, v, &weights[v].x, 4);
                }
            }

            // Fill in defaults for missing attributes
            const bool hasUVs = !texcoords.empty();
            if (normals.empty()) {
                normals.resize(vertCount, vec3(0, 1, 0));
            }
            if (texcoords.empty()) {
                texcoords.resize(vertCount, vec2(0, 0));
            }
            if (colors.empty()) {
                colors.resize(vertCount, vec4(1, 1, 1, 1));
            }

            // #805: the primitive's material. baseColorFactor multiplies the vertex colour
            // (glTF: base colour = factor x texture x COLOR_0); the texture is drawn per mesh.
            const int materialIndex =
                prim->material ? static_cast<int>(cgltf_material_index(data, prim->material)) : -1;
            const bool primUnlit = prim->material && prim->material->unlit;
            if (prim->material) {
                const cgltf_float* f = prim->material->pbr_metallic_roughness.base_color_factor;
                for (auto& c : colors) c = vec4(c.x * f[0], c.y * f[1], c.z * f[2], c.w * f[3]);
                if (model->materials_[materialIndex].texture && !hasUVs) {
                    lastError_ = path + ": material " + std::to_string(materialIndex) + " '" +
                                 model->materials_[materialIndex].name +
                                 "' has a baseColorTexture, but primitive " + std::to_string(j) +
                                 " of mesh " + std::to_string(i) + " has no TEXCOORD_0 to place it";
                    return nullptr;
                }
            }

            // Extract indices
            std::vector<uint32_t> indices;
            if (prim->indices) {
                cgltf_accessor* accessor = prim->indices;
                const std::string a = std::to_string(cgltf_accessor_index(data, accessor));
                const std::string why = reads.accessorProblem(accessor);
                if (!why.empty()) return malformed(where + "indices: " + why);
                if (!reads.afford(accessor->count)) {
                    return malformed(where + "indices: accessor " + a + "'s " +
                                     std::to_string(accessor->count) + GltfReads::TOO_MANY);
                }
                indices.resize(accessor->count);
                for (size_t idx = 0; idx < accessor->count; ++idx) {
                    const size_t vertex = cgltf_accessor_read_index(accessor, idx);
                    if (vertex >= vertCount) {   // the GPU would read past the vertex buffer
                        return malformed(where + "indices: accessor " + a + ": index " +
                                         std::to_string(idx) + " names vertex " +
                                         std::to_string(vertex) + ", but the primitive has " +
                                         std::to_string(vertCount) + " vertices");
                    }
                    indices[idx] = static_cast<uint32_t>(vertex);
                }
            }

            if (isSkinned) {
                // #796: every joint index must name a joint of the skin (weighted or not: the
                // shader reads u_bones at all four); then it becomes its bone's index (#798)
                for (size_t v = 0; v < joints.size(); ++v) {
                    const float* j = &joints[v].x;
                    for (int c = 0; c < 4; ++c) {
                        if (j[c] >= static_cast<float>(joint_count)) {
                            lastError_ = path + ": vertex " + std::to_string(v) + " of mesh " +
                                std::to_string(i) + " names joint " +
                                std::to_string(static_cast<long long>(j[c])) + ", but the skin has " +
                                std::to_string(joint_count) + " joints";
                            lastErrorIsValue_ = true;
                            return nullptr;
                        }
                    }
                    joints[v] = vec4(float(bone_of_joint[static_cast<size_t>(j[0])]),
                                     float(bone_of_joint[static_cast<size_t>(j[1])]),
                                     float(bone_of_joint[static_cast<size_t>(j[2])]),
                                     float(bone_of_joint[static_cast<size_t>(j[3])]));
                }
                // Create skinned mesh with bone data
                std::vector<SkinnedVertex> skinnedVertices;
                skinnedVertices.reserve(vertCount);
                for (size_t v = 0; v < vertCount; ++v) {
                    SkinnedVertex sv;
                    sv.position = positions[v];
                    sv.texcoord = texcoords[v];
                    sv.normal = normals[v];
                    sv.color = colors[v];
                    sv.bone_ids = joints[v];
                    sv.bone_weights = weights[v];
                    skinnedVertices.push_back(sv);

                    // Also track for bounds calculation
                    MeshVertex mv;
                    mv.position = positions[v];
                    mv.texcoord = texcoords[v];
                    mv.normal = normals[v];
                    mv.color = colors[v];
                    allVertices.push_back(mv);
                }
                model->skinned_meshes_.push_back(model->createSkinnedMesh(skinnedVertices, indices));
                model->skinned_meshes_.back().has_uvs = hasUVs;
                model->skinned_meshes_.back().material_index = materialIndex;
                model->skinned_meshes_.back().unlit = primUnlit;
            } else {
                // Interleave vertex data for regular mesh
                std::vector<MeshVertex> vertices;
                vertices.reserve(vertCount);
                for (size_t v = 0; v < vertCount; ++v) {
                    MeshVertex mv;
                    mv.position = positions[v];
                    mv.texcoord = texcoords[v];
                    mv.normal = normals[v];
                    mv.color = colors[v];
                    vertices.push_back(mv);
                    allVertices.push_back(mv);
                }
                model->meshes_.push_back(createMesh(vertices, indices));
                model->meshes_.back().has_uvs = hasUVs;
                model->meshes_.back().material_index = materialIndex;
                model->meshes_.back().unlit = primUnlit;
            }
        }
    }

    // Compute bounds from all vertices
    model->computeBounds(allVertices);

    // Load skeleton and animations if present
    if (model->has_skeleton_) {
        cgltf_accessor* ibm = data->skins[0].inverse_bind_matrices;
        if (ibm && ibm->count > 0 && joint_count > 0) {
            std::string why = reads.accessorProblem(ibm);
            if (why.empty() && ibm->type != cgltf_type_mat4) {
                why = "accessor " + std::to_string(cgltf_accessor_index(data, ibm)) + " is not MAT4";
            }
            if (!why.empty()) return malformed("skin 0: inverseBindMatrices: " + why);
        }
        std::vector<const void*> node_ptrs;
        model->loadSkeleton(data, bone_of_joint, node_ptrs);
        if (!model->loadAnimations(data, bone_of_joint, node_ptrs, reads)) {
            lastError_ = path + ": " + lastError_;
            lastErrorIsValue_ = true;
            return nullptr;
        }
    }

    return model;
}

// =============================================================================
// Material Loading from glTF (#805)
// =============================================================================

namespace {

std::string lowerExtension(const std::string& name)
{
    const size_t dot = name.find_last_of('.');
    const size_t slash = name.find_last_of("/\\");
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return "";
    std::string ext = name.substr(dot + 1);
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext;
}

UvWrap wrapOf(const cgltf_wrap_mode& stored)
{
    // cgltf stores whatever number the file has, which may be no value of the enum (#842)
    static_assert(sizeof(stored) == sizeof(int));
    int mode;
    std::memcpy(&mode, &stored, sizeof(mode));
    switch (mode) {
        case cgltf_wrap_mode_clamp_to_edge: return UvWrap::Clamp;
        case cgltf_wrap_mode_mirrored_repeat: return UvWrap::Mirror;
        default: return UvWrap::Repeat;   // REPEAT, glTF's default when unset, and any other number
    }
}

/// Decode one glTF image (PNG or JPEG: a bufferView, a data: URI, or a file relative to the
/// model). On failure returns false with `error` saying why (the caller names the material).
bool decodeImage(const cgltf_options& options, const cgltf_image& img, const std::string& path,
                 mcrf::Image& out, std::string& source, std::string& error)
{
    std::string mime = img.mime_type ? img.mime_type : "";
    std::string decodeError;
    auto checkMime = [&](const std::string& what) {
        if (mime == "image/png" || mime == "image/jpeg") return true;
        error = mime.empty()
            ? "cannot tell the type of " + what + " (PNG and JPEG only: give mimeType or a .png/.jpg name)"
            : what + " is '" + mime + "'; only image/png and image/jpeg are supported";
        return false;
    };

    if (img.buffer_view) {
        source = path + " (embedded image)";
        if (!checkMime("the embedded image")) return false;
        const uint8_t* bytes = cgltf_buffer_view_data(img.buffer_view);
        if (!bytes) {
            error = "embedded image's buffer has no data";
            return false;
        }
        if (!out.loadFromMemory(bytes, img.buffer_view->size, &decodeError)) {
            error = "could not decode the embedded " + mime + " image: " + decodeError;
            return false;
        }
        return true;
    }
    if (!img.uri) {
        error = "image has neither a uri nor a bufferView";
        return false;
    }

    const std::string uri = img.uri;
    if (uri.compare(0, 5, "data:") == 0) {
        source = path + " (data: URI image)";
        const size_t comma = uri.find(',');
        const std::string header = comma == std::string::npos ? "" : uri.substr(5, comma - 5);
        const size_t semi = header.find(';');
        if (comma == std::string::npos || semi == std::string::npos ||
            header.substr(semi + 1) != "base64") {
            error = "data: URI image is not base64";
            return false;
        }
        if (mime.empty()) mime = header.substr(0, semi);
        if (!checkMime("the data: URI image")) return false;
        const char* b64 = uri.c_str() + comma + 1;
        size_t len = std::strlen(b64);
        size_t padding = 0;
        while (padding < 2 && padding < len && b64[len - 1 - padding] == '=') ++padding;
        const cgltf_size size = len / 4 * 3 - padding;
        void* bytes = nullptr;
        if (len % 4 != 0 || cgltf_load_buffer_base64(&options, size, b64, &bytes) != cgltf_result_success) {
            error = "data: URI image is not valid base64";
            return false;
        }
        const bool ok = out.loadFromMemory(bytes, size, &decodeError);
        std::free(bytes);   // cgltf_load_buffer_base64 allocates with malloc (no allocator given)
        if (!ok) {
            error = "could not decode the data: URI " + mime + " image: " + decodeError;
            return false;
        }
        return true;
    }

    // A file, relative to the model's directory; the URI is percent-encoded
    std::vector<char> decoded(uri.begin(), uri.end());
    decoded.push_back('\0');
    cgltf_decode_uri(decoded.data());
    const std::string rel = decoded.data();
    const size_t slash = path.find_last_of("/\\");
    const std::string file = (slash == std::string::npos ? std::string() : path.substr(0, slash + 1)) + rel;
    source = file;
    if (mime.empty()) {
        const std::string ext = lowerExtension(rel);
        if (ext == "png") mime = "image/png";
        else if (ext == "jpg" || ext == "jpeg") mime = "image/jpeg";
    }
    if (!checkMime("image '" + uri + "'")) return false;
    if (FILE* f = std::fopen(file.c_str(), "rb")) {
        std::fclose(f);
    } else {
        error = "image file '" + file + "' (uri '" + uri + "') cannot be opened: " + std::strerror(errno);
        return false;
    }
    if (!out.loadFromFile(file, &decodeError)) {
        error = "could not decode " + mime + " image '" + file + "': " + decodeError;
        return false;
    }
    return true;
}

}  // namespace

bool Model3D::loadMaterials(void* cgltf_data_ptr, const std::string& path, const GltfReads& reads)
{
    cgltf_data* data = static_cast<cgltf_data*>(cgltf_data_ptr);
    cgltf_options options = {};
    // One texture per image, shared by the materials that name it
    std::vector<std::shared_ptr<PyTexture>> byImage(data->images_count);

    materials_.clear();
    materials_.reserve(data->materials_count);
    for (size_t m = 0; m < data->materials_count; ++m) {
        const cgltf_material& mat = data->materials[m];
        ModelMaterial out;
        out.name = mat.name ? mat.name : "";
        auto fail = [&](const std::string& why) {
            lastError_ = path + ": material " + std::to_string(m) + " '" + out.name +
                         "': baseColorTexture: " + why;
            lastErrorIsValue_ = false;
            return false;
        };

        const cgltf_texture_view& view = mat.pbr_metallic_roughness.base_color_texture;
        if (mat.has_pbr_metallic_roughness && view.texture) {
            if (view.texcoord != 0) {
                return fail("uses TEXCOORD_" + std::to_string(view.texcoord) +
                            "; the loader reads TEXCOORD_0 only");
            }
            if (view.has_transform) {
                return fail("uses KHR_texture_transform, which the loader does not apply");
            }
            const cgltf_texture& tex = *view.texture;
            if (!tex.image) {
                return fail("its texture has no PNG or JPEG image (EXT_texture_webp, "
                            "KHR_texture_basisu and other image extensions are not supported)");
            }
            const size_t imageIndex = static_cast<size_t>(tex.image - data->images);
            if (!byImage[imageIndex]) {
                // #842 (a buffer with no data is decodeImage's to report)
                const cgltf_buffer_view* embedded = tex.image->buffer_view;
                if (embedded && embedded->buffer->data) {
                    std::string problem = reads.viewProblem(embedded);
                    if (problem.empty() && embedded->size > static_cast<size_t>(INT_MAX)) {
                        problem = "the embedded image is bigger than 2 GiB";
                    }
                    if (!problem.empty()) {
                        fail(problem);
                        lastErrorIsValue_ = true;
                        return false;
                    }
                }
                mcrf::Image pixels;
                std::string source, why;
                if (!decodeImage(options, *tex.image, path, pixels, source, why)) return fail(why);
                const auto size = pixels.size();
                try {
                    byImage[imageIndex] = PyTexture::fromImageOrThrow(
                        std::move(pixels), int(size.x), int(size.y), source);
                } catch (const std::invalid_argument& e) {
                    return fail(e.what());
                }
            }
            out.texture = byImage[imageIndex];
            if (tex.sampler) {
                out.wrap_s = wrapOf(tex.sampler->wrap_s);
                out.wrap_t = wrapOf(tex.sampler->wrap_t);
            }
        }
        materials_.push_back(std::move(out));
    }
    return true;
}

// =============================================================================
// Skeleton Loading from glTF
// =============================================================================

int Model3D::findJointIndex(void* cgltf_skin_ptr, void* node_ptr)
{
    cgltf_skin* skin = static_cast<cgltf_skin*>(cgltf_skin_ptr);
    cgltf_node* node = static_cast<cgltf_node*>(node_ptr);

    if (!skin || !node) return -1;

    for (size_t i = 0; i < skin->joints_count; i++) {
        if (skin->joints[i] == node) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

namespace {

/// The joint whose bone is the parent of `joint`'s: the nearest ancestor node that is a joint
/// of the skin (#801: not only its direct parent), as a joint index, or -1. `between`, if
/// given, gets the non-joint nodes passed on the way (all the way up for a root), nearest
/// first. No node cycle may be left among the ancestors (jointOrder refuses one).
int parentJoint(const cgltf_skin* skin, const cgltf_node* joint,
                std::vector<const cgltf_node*>* between = nullptr)
{
    for (const cgltf_node* p = joint->parent; p; p = p->parent) {
        for (size_t i = 0; i < skin->joints_count; i++) {
            if (skin->joints[i] == p) return static_cast<int>(i);
        }
        if (between) between->push_back(p);
    }
    return -1;
}

/// A node's local transform and its components (#795): the file's T / R / S, or its matrix
/// kept as it is and decomposed.
mat4 nodeLocal(const cgltf_node* node, BoneTRS& trs)
{
    if (node->has_matrix) {
        mat4 m;
        for (int j = 0; j < 16; j++) m.m[j] = node->matrix[j];
        decomposeTRS(m, trs.t, trs.r, trs.s);
        return m;
    }
    trs = BoneTRS{};
    if (node->has_translation) {
        trs.t = vec3(node->translation[0], node->translation[1], node->translation[2]);
    }
    if (node->has_rotation) {
        trs.r = quat(node->rotation[0], node->rotation[1], node->rotation[2], node->rotation[3]);
    }
    if (node->has_scale) {
        trs.s = vec3(node->scale[0], node->scale[1], node->scale[2]);
    }
    return trs.toMatrix();
}

}  // namespace

bool Model3D::jointOrder(void* cgltf_skin_ptr, size_t node_count, std::vector<int>& bone_of_joint)
{
    cgltf_skin* skin = static_cast<cgltf_skin*>(cgltf_skin_ptr);
    const size_t n = skin->joints_count;
    // A node cycle (the parse does not refuse one) would make the parent walk below endless:
    // a chain longer than the node count is a cycle.
    for (size_t i = 0; i < n; ++i) {
        size_t steps = 0;
        for (const cgltf_node* p = skin->joints[i]->parent; p; p = p->parent) {
            if (++steps > node_count) {
                const char* name = skin->joints[i]->name;
                lastError_ = std::string("skin joint ") + std::to_string(i) +
                             (name ? std::string(" ('") + name + "')" : std::string()) +
                             " has a node cycle among its ancestors; a skeleton's parents must form a tree";
                return false;
            }
        }
    }
    std::vector<int> parent(n);
    for (size_t i = 0; i < n; ++i) parent[i] = parentJoint(skin, skin->joints[i]);
    // Stable parent-first order: each joint in file order, after its unplaced ancestors. A
    // file already parent-first keeps its order. (No joint cycle: the node walk refused one.)
    bone_of_joint.assign(n, -1);
    int next = 0;
    std::vector<int> chain;
    for (size_t i = 0; i < n; ++i) {
        chain.clear();
        for (int j = static_cast<int>(i); j >= 0 && bone_of_joint[j] < 0; j = parent[j])
            chain.push_back(j);
        for (auto it = chain.rbegin(); it != chain.rend(); ++it) bone_of_joint[*it] = next++;
    }
    return true;
}

void Model3D::loadSkeleton(void* cgltf_data_ptr, const std::vector<int>& bone_of_joint,
                           std::vector<const void*>& node_ptrs)
{
    cgltf_data* data = static_cast<cgltf_data*>(cgltf_data_ptr);
    if (!data || data->skins_count == 0) {
        has_skeleton_ = false;
        return;
    }

    cgltf_skin* skin = &data->skins[0];  // Use first skin

    // Resize skeleton
    skeleton_.bones.resize(skin->joints_count);
    default_bone_transforms_.resize(skin->joints_count);

    // Load bone hierarchy: file joint i is bone bone_of_joint[i], parents first (#798)
    for (size_t i = 0; i < skin->joints_count; i++) {
        cgltf_node* joint = skin->joints[i];
        const int b = bone_of_joint[i];
        Bone& bone = skeleton_.bones[b];

        // Name
        bone.name = joint->name ? joint->name : ("bone_" + std::to_string(i));

        // The parent bone, and the non-joint nodes on the way to it (#801): kept as nodes
        // rather than multiplied into this bone's rest, so that a clip can animate them, the
        // bone's own channels and poses stay relative to its own node, and a chain that
        // shears (which no T / R / S rest can hold) composes exactly.
        std::vector<const cgltf_node*> between;
        const int parent_joint = parentJoint(skin, joint, &between);
        bone.parent_index = parent_joint < 0 ? -1 : bone_of_joint[parent_joint];
        for (auto it = between.rbegin(); it != between.rend(); ++it) {
            auto known = std::find(node_ptrs.begin(), node_ptrs.end(), *it);
            bone.via.push_back(static_cast<int>(known - node_ptrs.begin()));
            if (known != node_ptrs.end()) continue;   // shared with another bone
            node_ptrs.push_back(*it);
            SkeletonNode node;
            node.local_transform = nodeLocal(*it, node.rest);
            skeleton_.nodes.push_back(node);
        }

        // Local transform, and its components (#795)
        BoneTRS rest;
        bone.local_transform = nodeLocal(joint, rest);
        bone.rest_translation = rest.t;
        bone.rest_rotation = rest.r;
        bone.rest_scale = rest.s;

        default_bone_transforms_[b] = bone.local_transform;
    }
    for (const SkeletonNode& node : skeleton_.nodes) {
        default_bone_transforms_.push_back(node.local_transform);   // the slots after the bones
    }
    for (size_t b = 0; b < skeleton_.bones.size(); b++) {
        if (skeleton_.bones[b].parent_index < 0) skeleton_.root_bones.push_back(static_cast<int>(b));
    }

    // Inverse bind matrices. A skin with no accessor for them (or a short one) would
    // leave the rest at mat4()'s all-zeros, and global * zero collapses every skinned
    // vertex to the origin. Default each joint to the inverse of its bind-pose global
    // transform, so the bind pose reproduces the authored vertex positions; the
    // accessor, where present, then overwrites with the authored values (#614).
    {
        std::vector<mat4> bind_global;
        skeleton_.computeGlobalTransforms(default_bone_transforms_, bind_global);
        for (size_t b = 0; b < skeleton_.bones.size(); b++) {
            skeleton_.bones[b].inverse_bind_matrix = bind_global[b].inverse();
        }
    }
    if (skin->inverse_bind_matrices) {
        cgltf_accessor* ibm = skin->inverse_bind_matrices;
        for (size_t i = 0; i < skin->joints_count && i < ibm->count; i++) {
            float mat_data[16];
            cgltf_accessor_read_float(ibm, i, mat_data, 16);

            // cgltf gives us column-major matrices (same as our mat4); entry i is joint i's
            for (int j = 0; j < 16; j++) {
                skeleton_.bones[bone_of_joint[i]].inverse_bind_matrix.m[j] = mat_data[j];
            }
        }
    }

    has_skeleton_ = true;
    computeRestIsBind();
}

void Model3D::computeRestIsBind()
{
    rest_is_bind_ = true;
    std::vector<mat4> global, skin;
    skeleton_.computeGlobalTransforms(default_bone_transforms_, global);
    skeleton_.computeBoneMatrices(global, skin);
    const mat4 id = mat4::identity();
    for (const mat4& m : skin) {
        for (int j = 0; j < 16; j++) {
            if (std::fabs(m.m[j] - id.m[j]) > 1e-4f) { rest_is_bind_ = false; return; }
        }
    }
}

// =============================================================================
// Animation Loading from glTF
// =============================================================================

bool Model3D::loadAnimations(void* cgltf_data_ptr, const std::vector<int>& bone_of_joint,
                             const std::vector<const void*>& node_ptrs, GltfReads& reads)
{
    cgltf_data* data = static_cast<cgltf_data*>(cgltf_data_ptr);
    if (!data || data->skins_count == 0) return true;

    cgltf_skin* skin = &data->skins[0];

    for (size_t i = 0; i < data->animations_count; i++) {
        cgltf_animation* anim = &data->animations[i];

        AnimationClip clip;
        clip.name = anim->name ? anim->name : ("animation_" + std::to_string(i));
        clip.duration = 0.0f;

        for (size_t j = 0; j < anim->channels_count; j++) {
            cgltf_animation_channel* chan = &anim->channels[j];
            cgltf_animation_sampler* sampler = chan->sampler;

            if (!sampler || !chan->target_node) continue;

            AnimationChannel channel;
            const int joint = findJointIndex(skin, chan->target_node);
            if (joint >= 0) {
                channel.bone_index = bone_of_joint[joint];   // #798: the joint's bone
            } else {
                // #801: a non-joint node above a joint (Blender's Armature) moves the skeleton
                auto node = std::find(node_ptrs.begin(), node_ptrs.end(), chan->target_node);
                if (node == node_ptrs.end()) continue;  // No joint is below it: moves no bone
                channel.bone_index = static_cast<int>(skeleton_.bones.size() +
                                                      (node - node_ptrs.begin()));
            }

            // Determine path type
            switch (chan->target_path) {
                case cgltf_animation_path_type_translation:
                    channel.path = AnimationChannel::Path::Translation;
                    break;
                case cgltf_animation_path_type_rotation:
                    channel.path = AnimationChannel::Path::Rotation;
                    break;
                case cgltf_animation_path_type_scale:
                    channel.path = AnimationChannel::Path::Scale;
                    break;
                default:
                    continue;  // Skip unsupported paths (weights, etc.)
            }

            const char* mode = "LINEAR";
            if (sampler->interpolation == cgltf_interpolation_type_step) {
                channel.interpolation = AnimationChannel::Interpolation::Step;
                mode = "STEP";
            } else if (sampler->interpolation == cgltf_interpolation_type_cubic_spline) {
                channel.interpolation = AnimationChannel::Interpolation::CubicSpline;
                mode = "CUBICSPLINE";
            }

            // #838: sampling indexes the values by key, so the two must fit together. (The
            // parse refuses a sampler with no input or output.)
            cgltf_accessor* input = sampler->input;
            cgltf_accessor* output = sampler->output;
            const bool rotation = channel.path == AnimationChannel::Path::Rotation;
            auto fail = [&](const std::string& why) {
                const char* target = rotation ? "rotation"
                    : channel.path == AnimationChannel::Path::Scale ? "scale" : "translation";
                lastError_ = "clip '" + clip.name + "', channel " + std::to_string(j) + " (" +
                             target + (chan->target_node->name
                                 ? std::string(" of '") + chan->target_node->name + "'"
                                 : std::string()) + "): " + why;
                return false;
            };
            const size_t per_key =
                channel.interpolation == AnimationChannel::Interpolation::CubicSpline ? 3 : 1;
            if (input->count == 0) return fail("it has no keys");
            if (input->type != cgltf_type_scalar) return fail("its key times are not SCALAR");
            if (output->type != (rotation ? cgltf_type_vec4 : cgltf_type_vec3)) {
                return fail(rotation ? "its values are not VEC4" : "its values are not VEC3");
            }
            if (output->count != input->count * per_key) {
                return fail(std::to_string(output->count) + " values for " +
                            std::to_string(input->count) + " keys; " + mode + " needs " +
                            std::to_string(input->count * per_key) +
                            (per_key == 3 ? " (in-tangent, value and out-tangent for each key)"
                                          : " (one for each key)"));
            }

            // #842: and both must be there to read
            std::string why = reads.accessorProblem(input);
            if (!why.empty()) return fail("key times: " + why);
            why = reads.accessorProblem(output);
            if (!why.empty()) return fail("values: " + why);
            if (!reads.afford(output->count)) {
                return fail("values: accessor " + std::to_string(cgltf_accessor_index(data, output)) +
                            "'s " + std::to_string(output->count) + GltfReads::TOO_MANY);
            }

            // Load keyframe times. Two keys at one time are let through (a jump in a LINEAR clip)
            channel.times.resize(input->count);
            for (size_t k = 0; k < input->count; k++) {
                cgltf_accessor_read_float(input, k, &channel.times[k], 1);
                if (!std::isfinite(channel.times[k])) {
                    return fail("key " + std::to_string(k) + " has a time that is not finite");
                }
                if (k > 0 && channel.times[k] < channel.times[k - 1]) {
                    return fail("key " + std::to_string(k) + " is earlier than the key before it");
                }
            }
            clip.duration = std::max(clip.duration, channel.times.back());

            // Load keyframe values
            if (rotation) {
                channel.rotations.resize(output->count);
                for (size_t k = 0; k < output->count; k++) {
                    float v[4];
                    cgltf_accessor_read_float(output, k, v, 4);
                    // glTF stores quaternions as (x, y, z, w)
                    channel.rotations[k] = quat(v[0], v[1], v[2], v[3]);
                }
            } else {
                std::vector<vec3>& target = (channel.path == AnimationChannel::Path::Translation)
                    ? channel.translations : channel.scales;
                target.resize(output->count);
                for (size_t k = 0; k < output->count; k++) {
                    float v[3];
                    cgltf_accessor_read_float(output, k, v, 3);
                    target[k] = vec3(v[0], v[1], v[2]);
                }
            }

            clip.channels.push_back(std::move(channel));
        }

        if (!clip.channels.empty()) {
            animation_clips_.push_back(std::move(clip));
        }
    }
    return true;
}

// =============================================================================
// Skinned Mesh Creation
// =============================================================================

SkinnedMesh Model3D::createSkinnedMesh(const std::vector<SkinnedVertex>& vertices,
                                        const std::vector<uint32_t>& indices)
{
    SkinnedMesh mesh;
    mesh.vertex_count = static_cast<int>(vertices.size());
    mesh.index_count = static_cast<int>(indices.size());
    mesh.is_skinned = true;
    mesh.pending_vertices = vertices;
    mesh.pending_indices = indices;
    return mesh;
}

// =============================================================================
// Skinned Rendering
// =============================================================================

void Model3D::renderSkinned(unsigned int shader, const mat4& model,
                            const mat4& view, const mat4& projection,
                            const std::vector<mat4>& bone_matrices, const vec4* tint,
                            bool unlit, const DrawCells* cells)
{
#ifdef MCRF_HAS_GL
    if (!gl::isGLReady()) return;

    // Calculate MVP
    mat4 mvp = projection * view * model;

    // Set uniforms
    int mvpLoc = glGetUniformLocation(shader, "u_mvp");
    int bonesLoc = glGetUniformLocation(shader, "u_bones");

    if (mvpLoc >= 0) glUniformMatrix4fv(mvpLoc, 1, GL_FALSE, mvp.data());
    setModelUniforms(shader, model);

    uploadPending();  // first draw: create the GPU buffers (render thread, context current)

    int tintOnLoc = beginTint(shader, tint);
    SurfaceState surface(shader, *this, cells);

    // Upload bone matrices. Loading refuses a skeleton bigger than u_bones (#796).
    if (bonesLoc >= 0 && !bone_matrices.empty()) {
        int count = std::min(static_cast<int>(bone_matrices.size()), MAX_BONES);
        glUniformMatrix4fv(bonesLoc, count, GL_FALSE, bone_matrices[0].data());
    }

    // For now, fall back to regular rendering for non-skinned meshes
    // TODO: Add skinned mesh rendering with bone weight attributes

    // Render skinned meshes
    for (const auto& mesh : skinned_meshes_) {
        if (mesh.vertex_count == 0) continue;

        if (!surface.apply(mesh.material_index, mesh.has_uvs, unlit || mesh.unlit)) continue;
        glBindVertexArray(mesh.vao);
        if (mesh.index_count > 0) {
            glDrawElements(GL_TRIANGLES, mesh.index_count, GL_UNSIGNED_INT, 0);
        } else {
            glDrawArrays(GL_TRIANGLES, 0, mesh.vertex_count);
        }
        glBindVertexArray(0);
    }

    // Also render regular meshes (may not have skinning)
    for (const auto& mesh : meshes_) {
        if (mesh.vertex_count == 0) continue;

        if (!surface.apply(mesh.material_index, mesh.has_uvs, unlit || mesh.unlit)) continue;
        glBindVertexArray(mesh.vao);
        if (mesh.index_count > 0) {
            glDrawElements(GL_TRIANGLES, mesh.index_count, GL_UNSIGNED_INT, 0);
        } else {
            glDrawArrays(GL_TRIANGLES, 0, mesh.vertex_count);
        }
        glBindVertexArray(0);
    }

    surface.end();
    if (tint && tintOnLoc >= 0) glUniform1f(tintOnLoc, 0.0f);
#endif
}

// =============================================================================
// Python API Implementation
// =============================================================================


int Model3D::init(PyObject* self, PyObject* args, PyObject* kwds)
{
    static const char* kwlist[] = {"path", NULL};

    const char* path = nullptr;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|s", const_cast<char**>(kwlist), &path)) {
        return -1;
    }

    PyModel3DObject* obj = (PyModel3DObject*)self;

    if (path && path[0] != '\0') {
        // Load from file
        obj->data = Model3D::load(path);
        if (!obj->data) {
            PyErr_SetString(Model3D::lastErrorIsValue() ? PyExc_ValueError : PyExc_RuntimeError,
                            Model3D::getLastError().c_str());
            return -1;
        }
    } else {
        // Empty model
        obj->data = std::make_shared<Model3D>();
    }

    // #430: the model the user built comes back as this very object
    if (mcrf::register_wrapper(obj->data->serial_number, self) < 0) return -1;

    return 0;
}

PyObject* Model3D::pyobject_for(const std::shared_ptr<Model3D>& model, PyTypeObject* type)
{
    if (!model) Py_RETURN_NONE;
    if (!type) type = &mcrfpydef::PyModel3DType;
    return mcrf::cached_wrapper<PyModel3DObject>(model->serial_number, type,
        [&](PyModel3DObject* o) {
            // tp_alloc zero-fills; construct the shared_ptr in place.
            new (&o->data) std::shared_ptr<Model3D>(model);
            o->weakreflist = nullptr;
        });
}

PyObject* Model3D::repr(PyObject* self)
{
    PyModel3DObject* obj = (PyModel3DObject*)self;
    if (!obj->data) {
        return PyUnicode_FromString("<Model3D (null)>");
    }

    char buf[256];
    snprintf(buf, sizeof(buf), "<Model3D '%s' verts=%d tris=%d%s>",
             obj->data->getName().c_str(),
             obj->data->getVertexCount(),
             obj->data->getTriangleCount(),
             obj->data->hasSkeleton() ? " skeletal" : "");
    return PyUnicode_FromString(buf);
}

// color= for the procedural primitives: None (or absent) = white vertex colour.
static bool primitive_color(PyObject* color_obj, vec4& out)
{
    out = vec4(1, 1, 1, 1);
    if (!color_obj || color_obj == Py_None) return true;
    mcrf::Color c;
    if (!PyColor::to_color(color_obj, c)) return false;
    out = vec4(c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f);
    return true;
}

PyObject* Model3D::py_cube(PyObject* cls, PyObject* args, PyObject* kwds)
{
    static const char* kwlist[] = {"size", "color", NULL};
    float size = 1.0f;
    PyObject* color_obj = nullptr;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|fO", const_cast<char**>(kwlist), &size, &color_obj)) {
        return NULL;
    }
    vec4 color;
    if (!primitive_color(color_obj, color)) return NULL;

    // Create new Python object
    PyTypeObject* type = (PyTypeObject*)cls;
    // A brand-new model (serial 0): allocates `cls` and registers it.
    return pyobject_for(Model3D::cube(size, color), type);
}

PyObject* Model3D::py_plane(PyObject* cls, PyObject* args, PyObject* kwds)
{
    static const char* kwlist[] = {"width", "depth", "segments", "color", NULL};
    float width = 1.0f;
    float depth = 1.0f;
    int segments = 1;
    PyObject* color_obj = nullptr;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|ffiO", const_cast<char**>(kwlist),
            &width, &depth, &segments, &color_obj)) {
        return NULL;
    }
    vec4 color;
    if (!primitive_color(color_obj, color)) return NULL;

    PyTypeObject* type = (PyTypeObject*)cls;
    // A brand-new model (serial 0): allocates `cls` and registers it.
    return pyobject_for(Model3D::plane(width, depth, segments, color), type);
}

PyObject* Model3D::py_sphere(PyObject* cls, PyObject* args, PyObject* kwds)
{
    static const char* kwlist[] = {"radius", "segments", "rings", "color", NULL};
    float radius = 0.5f;
    int segments = 16;
    int rings = 12;
    PyObject* color_obj = nullptr;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|fiiO", const_cast<char**>(kwlist),
            &radius, &segments, &rings, &color_obj)) {
        return NULL;
    }
    vec4 color;
    if (!primitive_color(color_obj, color)) return NULL;

    PyTypeObject* type = (PyTypeObject*)cls;
    // A brand-new model (serial 0): allocates `cls` and registers it.
    return pyobject_for(Model3D::sphere(radius, segments, rings, color), type);
}

// Cylinder and cone: segments >= 3, radius and height finite and > 0 (#622).
static PyObject* round_primitive(PyObject* cls, PyObject* args, PyObject* kwds, bool is_cone)
{
    static const char* kwlist[] = {"radius", "height", "segments", "color", NULL};
    float radius = 0.5f;
    float height = 1.0f;
    int segments = 12;
    PyObject* color_obj = nullptr;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|ffiO", const_cast<char**>(kwlist),
            &radius, &height, &segments, &color_obj)) {
        return NULL;
    }
    if (segments < 3) {
        PyErr_Format(PyExc_ValueError, "segments must be at least 3, got %d", segments);
        return NULL;
    }
    if (!std::isfinite(radius) || radius <= 0.0f) {
        PyErr_SetString(PyExc_ValueError, "radius must be finite and > 0");
        return NULL;
    }
    if (!std::isfinite(height) || height <= 0.0f) {
        PyErr_SetString(PyExc_ValueError, "height must be finite and > 0");
        return NULL;
    }
    vec4 color;
    if (!primitive_color(color_obj, color)) return NULL;
    auto model = is_cone ? Model3D::cone(radius, height, segments, color)
                         : Model3D::cylinder(radius, height, segments, color);
    if (!model) {  // the generated faces are always valid; this would be an engine bug
        PyErr_SetString(PyExc_RuntimeError, "failed to build the primitive");
        return NULL;
    }
    return Model3D::pyobject_for(model, (PyTypeObject*)cls);
}

PyObject* Model3D::py_cylinder(PyObject* cls, PyObject* args, PyObject* kwds)
{
    return round_primitive(cls, args, kwds, false);
}

PyObject* Model3D::py_cone(PyObject* cls, PyObject* args, PyObject* kwds)
{
    return round_primitive(cls, args, kwds, true);
}

namespace {
// Re-raise the pending exception as the same type, its message prefixed with `what`
// (e.g. "face_colors[2]: ..."), so an error names the element that caused it.
void prefix_error(const std::string& what)
{
    PyObject* exc = PyErr_GetRaisedException();
    if (!exc) return;
    PyErr_Format((PyObject*)Py_TYPE(exc), "%s: %S", what.c_str(), exc);
    Py_DECREF(exc);
}

// A list (new reference) of the items of a sequence or iterable; str/bytes are refused.
PyObject* as_items(PyObject* obj, const std::string& what, const char* expected)
{
    if (PyUnicode_Check(obj) || PyBytes_Check(obj) || PyByteArray_Check(obj)) {
        PyErr_Format(PyExc_TypeError, "%s must be %s, not %s", what.c_str(), expected,
                     Py_TYPE(obj)->tp_name);
        return nullptr;
    }
    PyObject* list = PySequence_List(obj);
    if (!list) {
        PyErr_Clear();  // replaced by the message naming the element
        PyErr_Format(PyExc_TypeError, "%s must be %s, not %s", what.c_str(), expected,
                     Py_TYPE(obj)->tp_name);
    }
    return list;
}

// `n` numbers from a sequence (TypeError if not numbers, ValueError if the count is wrong).
bool parse_numbers(PyObject* obj, Py_ssize_t n, float* out, const std::string& what)
{
    const char* expected = n == 3 ? "a sequence of 3 numbers (x, y, z)"
                         : n == 4 ? "a sequence of 4 numbers (x, y, z, w)"
                         : "a sequence of 2 numbers (u, v)";
    mcrf::PyRef items(as_items(obj, what, expected));
    if (!items) return false;
    if (PyList_GET_SIZE(items.get()) != n) {
        PyErr_Format(PyExc_ValueError, "%s has %zd values; expected %zd", what.c_str(),
                     PyList_GET_SIZE(items.get()), n);
        return false;
    }
    for (Py_ssize_t i = 0; i < n; ++i) {
        PyObject* item = PyList_GET_ITEM(items.get(), i);
        // Non-numbers name their type, as before: to_float's TypeError does not.
        if (!PyNumber_Check(item) && !PyIndex_Check(item)) {
            PyErr_Format(PyExc_TypeError, "%s must hold numbers, not %s", what.c_str(),
                         Py_TYPE(item)->tp_name);
            return false;
        }
        // Anything real-valued (float, int, numpy scalars: __float__ / __index__), through
        // mcrf::to_float: nan/inf is ValueError, a finite value beyond float range is
        // OverflowError ("out of range"), not "not finite".
        if (!mcrf::to_float(item, out[i], what.c_str())) return false;
    }
    return true;
}

bool parse_color(PyObject* obj, vec4& out, const std::string& what)
{
    mcrf::Color c;
    if (!PyColor::to_color(obj, c)) { prefix_error(what); return false; }
    out = vec4(c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f);
    return true;
}

// One colour (a Color, a name, or a tuple of ints) rather than a sequence of colours.
bool is_single_color(PyObject* obj)
{
    if (PyObject_TypeCheck(obj, &mcrfpydef::PyColorType) || PyUnicode_Check(obj)) return true;
    if (!PyTuple_Check(obj) || PyTuple_GET_SIZE(obj) == 0) return false;
    for (Py_ssize_t i = 0; i < PyTuple_GET_SIZE(obj); ++i)
        if (!PyLong_Check(PyTuple_GET_ITEM(obj, i))) return false;
    return true;
}

bool parse_color_list(PyObject* obj, std::vector<vec4>& out, const char* name)
{
    mcrf::PyRef items(as_items(obj, name, "a sequence of colours"));
    if (!items) return false;
    Py_ssize_t n = PyList_GET_SIZE(items.get());
    out.resize(n);
    for (Py_ssize_t i = 0; i < n; ++i) {
        std::string what = std::string(name) + "[" + std::to_string(i) + "]";
        if (!parse_color(PyList_GET_ITEM(items.get(), i), out[i], what)) return false;
    }
    return true;
}

// Bulk input (#621): an object with the buffer protocol (array.array, memoryview, bytes, a numpy
// array) read as a flat run of values, C-contiguous, either 1-D (length a multiple of 3) or 2-D
// with 3 columns. The native layout ('f' / 'I', itemsize 4) is copied verbatim; any other
// arithmetic format is converted by value, element by element: a float target accepts 'd' and the
// integer formats, an integer target accepts the integer formats only. Converted values get the
// list path's checks, naming the flat index: a non-finite double is ValueError, a double beyond
// float range is OverflowError, an integer outside uint32 range is IndexError. Raw bytes (format
// 'B': bytes, bytearray) are read as native-endian 4-byte values. A typed 'B' buffer converts by
// value like the other integer formats (it is never reinterpreted as raw 4-byte values); 'e' and
// a non-native byte order are TypeErrors. `out` receives the values.
static_assert(sizeof(vec3) == 3 * sizeof(float), "vec3 is three packed floats");

// Only bytes / bytearray (or a memoryview of one) are raw byte data: a typed 'B' buffer
// (array('B'), numpy uint8) is data of another type and is never reinterpreted.
static bool is_bytes_like(PyObject* obj)
{
    if (PyBytes_Check(obj) || PyByteArray_Check(obj)) return true;
    if (!PyMemoryView_Check(obj)) return false;
    PyObject* base = PyMemoryView_GET_BUFFER(obj)->obj;
    return base && (PyBytes_Check(base) || PyByteArray_Check(base));
}

static bool read_signed_value(const char* p, Py_ssize_t size, long long& v)
{
    switch (size) {
        case 1: { int8_t t; std::memcpy(&t, p, 1); v = t; return true; }
        case 2: { int16_t t; std::memcpy(&t, p, 2); v = t; return true; }
        case 4: { int32_t t; std::memcpy(&t, p, 4); v = t; return true; }
        case 8: { int64_t t; std::memcpy(&t, p, 8); v = t; return true; }
        default: return false;
    }
}

static bool read_unsigned_value(const char* p, Py_ssize_t size, unsigned long long& v)
{
    switch (size) {
        case 1: { uint8_t t; std::memcpy(&t, p, 1); v = t; return true; }
        case 2: { uint16_t t; std::memcpy(&t, p, 2); v = t; return true; }
        case 4: { uint32_t t; std::memcpy(&t, p, 4); v = t; return true; }
        case 8: { uint64_t t; std::memcpy(&t, p, 8); v = t; return true; }
        default: return false;
    }
}

// Whether the buffer's single-character format converts by value into a target of `code`
// ('f': 'd' and the integer formats; 'I': the integer formats). The native code itself is
// owned by the verbatim path, and untyped 'B' (bytes / bytearray) is owned by the raw path;
// a typed 'B' converts by value like the other 1-byte integer format.
static bool convertible_format(char fmt, char code, Py_ssize_t itemsize)
{
    switch (fmt) {
        case 'd': return code == 'f' && itemsize == 8;
        case 'B': return itemsize == 1;
        case 'b': case 'h': case 'i': case 'l': case 'q': case 'n':
        case 'H': case 'L': case 'Q': case 'N':
            return itemsize == 1 || itemsize == 2 || itemsize == 4 || itemsize == 8;
        case 'I': return code == 'f';
        default: return false;
    }
}

static bool is_signed_format(char fmt)
{
    return fmt == 'b' || fmt == 'h' || fmt == 'i' || fmt == 'l' || fmt == 'q' || fmt == 'n';
}

template <typename T>
bool read_buffer3(PyObject* obj, const char* what, char code, std::vector<T>& out, int columns = 3)
{
    const char* want = code == 'f' ? "float32 ('f')" : "uint32 ('I')";
    Py_buffer view;
    if (PyObject_GetBuffer(obj, &view, PyBUF_FORMAT | PyBUF_C_CONTIGUOUS) < 0) {
        PyErr_Clear();
        // Report the real cause: if the buffer can be had with strides, contiguity was the problem;
        // otherwise the exception of the second attempt (released memoryview, MemoryError...) is it.
        if (PyObject_GetBuffer(obj, &view, PyBUF_FULL_RO) < 0) {
            prefix_error(what);
            return false;
        }
        PyBuffer_Release(&view);
        PyErr_Format(PyExc_ValueError, "%s buffer must be C-contiguous", what);
        return false;
    }
    struct Release { Py_buffer* v; ~Release() { PyBuffer_Release(v); } } release{&view};
    const bool bytes_like = is_bytes_like(obj);
    const char* f = view.format ? view.format : "B";
    // An explicit byte order is fine when it is the host's ('<' little-endian, '>' big-endian);
    // the opposite order stays in the string and fails the format check below.
    const char native_order = std::endian::native == std::endian::little ? '<' : '>';
    if (*f == '@' || *f == '=' || *f == native_order) ++f;
    const bool raw = bytes_like && f[0] == 'B' && f[1] == '\0';
    const bool typed = f[0] == code && f[1] == '\0' && view.itemsize == 4;
    const bool convert = !raw && !typed && f[1] == '\0' && convertible_format(f[0], code, view.itemsize);
    if (!raw && !typed && !convert) {
        PyErr_Format(PyExc_TypeError, "%s buffer has format '%s' (itemsize %zd); expected host-order %s "
                     "(or bytes / bytearray of it)", what, view.format ? view.format : "B", view.itemsize, want);
        return false;
    }
    if (view.ndim > 2 || view.ndim < 1 || (view.ndim == 2 && view.shape[1] != columns && !raw)) {
        PyErr_Format(PyExc_ValueError, "%s buffer must be 1-D, or 2-D with %d columns (it has %d "
                     "dimension(s)%s)", what, columns, view.ndim,
                     view.ndim == 2 ? " and a different column count" : "");
        return false;
    }
    if (raw && view.ndim != 1) {
        PyErr_Format(PyExc_ValueError, "%s raw byte buffer must be 1-D", what);
        return false;
    }
    Py_ssize_t count = raw ? view.len / 4 : view.len / view.itemsize;
    if (raw && view.len % (4 * columns) != 0) {
        PyErr_Format(PyExc_ValueError, "%s byte buffer has %zd bytes; expected a multiple of %d "
                     "(%d 4-byte values per element)", what, view.len, 4 * columns, columns);
        return false;
    }
    if (count % columns != 0) {
        PyErr_Format(PyExc_ValueError, "%s buffer has %zd values; the length must be a multiple of %d",
                     what, count, columns);
        return false;
    }
    out.resize(count);
    if (!convert) {
        if (count) std::memcpy(out.data(), view.buf, count * sizeof(T));
        return true;
    }
    // Converted by value, element by element, with the list path's checks, naming the flat index.
    const char* base = static_cast<const char*>(view.buf);
    const bool to_float_target = code == 'f';
    for (Py_ssize_t i = 0; i < count; ++i) {
        const char* p = base + i * view.itemsize;
        std::string at = std::string(what) + "[" + std::to_string(i) + "]";
        if (to_float_target) {
            double d = 0;
            if (f[0] == 'd') {
                std::memcpy(&d, p, sizeof(d));
            } else if (is_signed_format(f[0])) {
                long long v = 0;
                if (!read_signed_value(p, view.itemsize, v)) return false;
                d = static_cast<double>(v);
            } else {
                unsigned long long v = 0;
                if (!read_unsigned_value(p, view.itemsize, v)) return false;
                d = static_cast<double>(v);
            }
            if (!std::isfinite(d)) {
                PyErr_Format(PyExc_ValueError, "%s must be finite (got %s)", at.c_str(),
                             std::isnan(d) ? "nan" : (d > 0 ? "inf" : "-inf"));
                return false;
            }
            if (std::fabs(d) > static_cast<double>(FLT_MAX)) {
                PyErr_Format(PyExc_OverflowError, "%s is out of range for a float", at.c_str());
                return false;
            }
            out[i] = static_cast<float>(d);
        } else if (is_signed_format(f[0])) {
            long long v = 0;
            if (!read_signed_value(p, view.itemsize, v)) return false;
            if (v < 0 || v > static_cast<long long>(UINT32_MAX)) {
                PyErr_Format(PyExc_IndexError, "%s = %lld is out of range for uint32", at.c_str(), v);
                return false;
            }
            out[i] = static_cast<uint32_t>(v);
        } else {
            unsigned long long v = 0;
            if (!read_unsigned_value(p, view.itemsize, v)) return false;
            if (v > UINT32_MAX) {
                PyErr_Format(PyExc_IndexError, "%s = %llu is out of range for uint32", at.c_str(), v);
                return false;
            }
            out[i] = static_cast<uint32_t>(v);
        }
    }
    return true;
}

bool buffer_wanted(PyObject* obj)
{
    return PyObject_CheckBuffer(obj) != 0;
}
}  // namespace

bool read_float_groups(PyObject* obj, const char* what, int columns, std::vector<float>& out)
{
    if (buffer_wanted(obj) && !PyUnicode_Check(obj)) {
        return read_buffer3(obj, what, 'f', out, columns);
    }
    mcrf::PyRef items(as_items(obj, what, "a sequence of number tuples or a buffer"));
    if (!items) return false;
    const Py_ssize_t n = PyList_GET_SIZE(items.get());
    out.resize(static_cast<size_t>(n) * columns);
    for (Py_ssize_t i = 0; i < n; ++i) {
        std::string at = std::string(what) + "[" + std::to_string(i) + "]";
        if (!parse_numbers(PyList_GET_ITEM(items.get(), i), columns, &out[i * columns], at)) return false;
    }
    return true;
}

bool read_index_values(PyObject* obj, const char* what, std::vector<uint32_t>& out)
{
    if (buffer_wanted(obj) && !PyUnicode_Check(obj)) {
        return read_buffer3(obj, what, 'I', out, 1);
    }
    mcrf::PyRef items(as_items(obj, what, "a sequence of ints or a buffer"));
    if (!items) return false;
    const Py_ssize_t n = PyList_GET_SIZE(items.get());
    out.resize(n);
    for (Py_ssize_t i = 0; i < n; ++i) {
        PyObject* item = PyList_GET_ITEM(items.get(), i);
        if (PyBool_Check(item) || !PyIndex_Check(item)) {
            PyErr_Format(PyExc_TypeError, "%s[%zd] must be an int, not %s", what, i,
                         Py_TYPE(item)->tp_name);
            return false;
        }
        mcrf::PyRef v(PyNumber_Index(item));
        if (!v) return false;
        const long long x = PyLong_AsLongLong(v.get());
        if (x == -1 && PyErr_Occurred()) return false;
        if (x < 0 || x > static_cast<long long>(UINT32_MAX)) {
            PyErr_Format(PyExc_IndexError, "%s[%zd] = %lld is out of range", what, i, x);
            return false;
        }
        out[i] = static_cast<uint32_t>(x);
    }
    return true;
}

// (x, y, z) triples from read_buffer3's flat values. An empty vector's data() may be null, which
// memcpy may not be given even for 0 bytes (#740).
static void copy_vec3s(const std::vector<float>& flat, std::vector<vec3>& out)
{
    static_assert(sizeof(vec3) == 3 * sizeof(float));
    out.resize(flat.size() / 3);
    if (!out.empty()) std::memcpy(out.data(), flat.data(), flat.size() * sizeof(float));
}

PyObject* Model3D::py_from_mesh(PyObject* cls, PyObject* args, PyObject* kwds)
{
    static const char* kwlist[] = {"vertices", "faces", "face_colors", "vertex_colors", "uvs",
                                   "normals", "smooth", "unlit", "texture", "name",
                                   "bones", "joints", "weights", "materials", "face_materials",
                                   NULL};
    PyObject* vertices_obj = nullptr;
    PyObject* faces_obj = nullptr;
    PyObject* face_colors_obj = Py_None;
    PyObject* vertex_colors_obj = Py_None;
    PyObject* uvs_obj = Py_None;
    PyObject* normals_obj = Py_None;
    PyObject* smooth_obj = Py_None;
    PyObject* unlit_obj = Py_None;
    PyObject* texture_obj = Py_None;
    PyObject* name_obj = nullptr;
    PyObject* bones_obj = Py_None;
    PyObject* joints_obj = Py_None;
    PyObject* weights_obj = Py_None;
    PyObject* materials_obj = Py_None;
    PyObject* face_materials_obj = Py_None;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "OO|$OOOOOOOOOOOOO", const_cast<char**>(kwlist),
            &vertices_obj, &faces_obj, &face_colors_obj, &vertex_colors_obj, &uvs_obj,
            &normals_obj, &smooth_obj, &unlit_obj, &texture_obj, &name_obj,
            &bones_obj, &joints_obj, &weights_obj, &materials_obj, &face_materials_obj)) {
        return NULL;
    }
    const char* name = "mesh";
    if (name_obj) {
        if (!PyUnicode_Check(name_obj)) {
            PyErr_Format(PyExc_TypeError, "name must be a str, not %s", Py_TYPE(name_obj)->tp_name);
            return NULL;
        }
        name = PyUnicode_AsUTF8(name_obj);
        if (!name) return NULL;
    }

    FaceMeshInput in;
    if (smooth_obj != Py_None) {
        int smooth = PyObject_IsTrue(smooth_obj);
        if (smooth < 0) return NULL;
        in.smooth = smooth != 0;
    }

    if (buffer_wanted(vertices_obj)) {
        std::vector<float> flat;
        if (!read_buffer3(vertices_obj, "vertices", 'f', flat)) return NULL;
        copy_vec3s(flat, in.vertices);
    } else {
        mcrf::PyRef items(as_items(vertices_obj, "vertices", "a sequence of (x, y, z)"));
        if (!items) return NULL;
        Py_ssize_t n = PyList_GET_SIZE(items.get());
        in.vertices.resize(n);
        for (Py_ssize_t i = 0; i < n; ++i) {
            if (!parse_numbers(PyList_GET_ITEM(items.get(), i), 3, &in.vertices[i].x,
                               "vertices[" + std::to_string(i) + "]")) return NULL;
        }
    }
    if (buffer_wanted(faces_obj)) {
        std::vector<uint32_t> flat;
        if (!read_buffer3(faces_obj, "faces", 'I', flat)) return NULL;
        in.faces.resize(flat.size() / 3);
        for (size_t f = 0; f < in.faces.size(); ++f)
            in.faces[f] = {flat[3 * f], flat[3 * f + 1], flat[3 * f + 2]};
    } else {
        mcrf::PyRef items(as_items(faces_obj, "faces", "a sequence of index sequences"));
        if (!items) return NULL;
        Py_ssize_t n = PyList_GET_SIZE(items.get());
        in.faces.resize(n);
        for (Py_ssize_t f = 0; f < n; ++f) {
            std::string what = "faces[" + std::to_string(f) + "]";
            mcrf::PyRef corners(as_items(PyList_GET_ITEM(items.get(), f), what,
                                         "a sequence of vertex indices"));
            if (!corners) return NULL;
            Py_ssize_t nc = PyList_GET_SIZE(corners.get());
            in.faces[f].resize(nc);
            for (Py_ssize_t c = 0; c < nc; ++c) {
                PyObject* item = PyList_GET_ITEM(corners.get(), c);
                std::string cw = what + "[" + std::to_string(c) + "]";
                // An int or anything with __index__ (numpy integers); a float is refused.
                if (!PyIndex_Check(item)) {
                    PyErr_Format(PyExc_TypeError, "%s must be an int, not %s", cw.c_str(),
                                 Py_TYPE(item)->tp_name);
                    return NULL;
                }
                mcrf::PyRef index(PyNumber_Index(item));
                if (!index) { prefix_error(cw); return NULL; }
                int overflow = 0;
                long long v = PyLong_AsLongLongAndOverflow(index.get(), &overflow);
                if (overflow) {
                    PyErr_Format(PyExc_IndexError, "%s = %S is out of range for %zd vertices",
                                 cw.c_str(), index.get(), (Py_ssize_t)in.vertices.size());
                    return NULL;
                }
                if (v == -1 && PyErr_Occurred()) return NULL;
                in.faces[f][c] = v;
            }
        }
    }

    if (normals_obj != Py_None && buffer_wanted(normals_obj)) {
        std::vector<float> flat;
        if (!read_buffer3(normals_obj, "normals", 'f', flat)) return NULL;
        copy_vec3s(flat, in.normals);
        if (in.normals.empty() && !in.vertices.empty()) {
            PyErr_Format(PyExc_ValueError, "normals has 0 entries for %zd vertices (one per vertex)",
                         (Py_ssize_t)in.vertices.size());
            return NULL;
        }
    } else if (normals_obj != Py_None) {
        mcrf::PyRef items(as_items(normals_obj, "normals", "a sequence of (x, y, z), one per vertex"));
        if (!items) return NULL;
        Py_ssize_t n = PyList_GET_SIZE(items.get());
        in.normals.resize(n);
        for (Py_ssize_t i = 0; i < n; ++i) {
            if (!parse_numbers(PyList_GET_ITEM(items.get(), i), 3, &in.normals[i].x,
                               "normals[" + std::to_string(i) + "]")) return NULL;
        }
        if (n == 0 && !in.vertices.empty()) {
            PyErr_Format(PyExc_ValueError, "normals has 0 entries for %zd vertices (one per vertex)",
                         (Py_ssize_t)in.vertices.size());
            return NULL;
        }
    }

    if (normals_obj != Py_None && in.smooth) {   // given at all, even empty
        PyErr_SetString(PyExc_ValueError, "give normals or smooth=True, not both (smooth computes normals)");
        return NULL;
    }

    if (face_colors_obj != Py_None) {
        if (is_single_color(face_colors_obj)) {
            in.face_colors.resize(1);
            if (!parse_color(face_colors_obj, in.face_colors[0], "face_colors")) return NULL;
        } else if (!parse_color_list(face_colors_obj, in.face_colors, "face_colors")) {
            return NULL;
        }
        if (in.face_colors.empty() && !in.faces.empty()) {
            PyErr_SetString(PyExc_ValueError, "face_colors is empty; give one colour, or one per face");
            return NULL;
        }
    }
    if (vertex_colors_obj != Py_None &&
        !parse_color_list(vertex_colors_obj, in.vertex_colors, "vertex_colors")) {
        return NULL;
    }
    if (face_colors_obj != Py_None && vertex_colors_obj != Py_None) {
        PyErr_SetString(PyExc_ValueError, "give face_colors or vertex_colors, not both");
        return NULL;
    }

    if (uvs_obj != Py_None) {
        mcrf::PyRef items(as_items(uvs_obj, "uvs", "a sequence (one per face) of (u, v) sequences"));
        if (!items) return NULL;
        Py_ssize_t n = PyList_GET_SIZE(items.get());
        in.uvs.resize(n);
        for (Py_ssize_t f = 0; f < n; ++f) {
            std::string what = "uvs[" + std::to_string(f) + "]";
            if (PyList_GET_ITEM(items.get(), f) == Py_None) continue;   // untextured face
            mcrf::PyRef corners(as_items(PyList_GET_ITEM(items.get(), f), what,
                                         "a sequence of (u, v), one per corner of the face"));
            if (!corners) return NULL;
            Py_ssize_t nc = PyList_GET_SIZE(corners.get());
            if (nc == 0) {
                PyErr_Format(PyExc_ValueError, "%s is empty; give one (u, v) per corner, or None "
                             "for an untextured face", what.c_str());
                return NULL;
            }
            in.uvs[f].resize(nc);
            for (Py_ssize_t c = 0; c < nc; ++c) {
                if (!parse_numbers(PyList_GET_ITEM(corners.get(), c), 2, &in.uvs[f][c].x,
                                   what + "[" + std::to_string(c) + "]")) return NULL;
            }
        }
        // A face count mismatch is reported by fromFaces; an empty uvs for no faces is fine.
        if (n == 0 && !in.faces.empty()) {
            PyErr_Format(PyExc_ValueError, "uvs has 0 entries for %zd faces (one per face)",
                         in.faces.size());
            return NULL;
        }
    }

    if (unlit_obj != Py_None) {
        if (PyBool_Check(unlit_obj)) {
            if (unlit_obj == Py_True) in.unlit.assign(in.faces.size(), true);
        } else {
            mcrf::PyRef items(as_items(unlit_obj, "unlit", "a bool or a sequence of bools (one per face)"));
            if (!items) return NULL;
            Py_ssize_t n = PyList_GET_SIZE(items.get());
            for (Py_ssize_t i = 0; i < n; ++i) {
                PyObject* item = PyList_GET_ITEM(items.get(), i);
                if (!PyBool_Check(item)) {
                    PyErr_Format(PyExc_TypeError, "unlit[%zd] must be a bool, not %s", i,
                                 Py_TYPE(item)->tp_name);
                    return NULL;
                }
                in.unlit.push_back(item == Py_True);
            }
            if (n == 0 && !in.faces.empty()) {
                PyErr_Format(PyExc_ValueError, "unlit has 0 entries for %zd faces (one per face)",
                             in.faces.size());
                return NULL;
            }
        }
    }

    // Skinning (#791): bones, and per vertex up to 4 joint indices + weights
    if (bones_obj != Py_None) {
        mcrf::PyRef items(as_items(bones_obj, "bones",
            "a sequence of (name, parent[, translation[, rotation[, scale]]])"));
        if (!items) return NULL;
        const Py_ssize_t n = PyList_GET_SIZE(items.get());
        if (n == 0) {
            PyErr_SetString(PyExc_ValueError, "bones is empty; a skeleton needs at least one bone");
            return NULL;
        }
        in.bones.resize(n);
        for (Py_ssize_t b = 0; b < n; ++b) {
            std::string what = "bones[" + std::to_string(b) + "]";
            PyObject* item = PyList_GET_ITEM(items.get(), b);
            if (!PyTuple_Check(item) || PyTuple_GET_SIZE(item) < 2 || PyTuple_GET_SIZE(item) > 5) {
                PyErr_Format(PyExc_TypeError, "%s must be a tuple (name, parent[, translation[, "
                             "rotation[, scale]]])", what.c_str());
                return NULL;
            }
            auto& bone = in.bones[b];
            PyObject* nm = PyTuple_GET_ITEM(item, 0);
            if (!PyUnicode_Check(nm)) {
                PyErr_Format(PyExc_TypeError, "%s name must be a str, not %s", what.c_str(),
                             Py_TYPE(nm)->tp_name);
                return NULL;
            }
            const char* s = PyUnicode_AsUTF8(nm);
            if (!s) return NULL;
            bone.name = s;
            PyObject* par = PyTuple_GET_ITEM(item, 1);
            if (PyBool_Check(par) || !PyLong_Check(par)) {
                PyErr_Format(PyExc_TypeError, "%s parent must be an int (-1 for a root), not %s",
                             what.c_str(), Py_TYPE(par)->tp_name);
                return NULL;
            }
            int overflow = 0;
            bone.parent = PyLong_AsLongLongAndOverflow(par, &overflow);
            if (overflow) bone.parent = static_cast<long long>(n);  // refused as a forward reference
            const Py_ssize_t sz = PyTuple_GET_SIZE(item);
            if (sz > 2 && PyTuple_GET_ITEM(item, 2) != Py_None &&
                !parse_numbers(PyTuple_GET_ITEM(item, 2), 3, &bone.t.x, what + " translation")) return NULL;
            if (sz > 3 && PyTuple_GET_ITEM(item, 3) != Py_None) {
                float q[4];
                if (!parse_numbers(PyTuple_GET_ITEM(item, 3), 4, q, what + " rotation")) return NULL;
                bone.r = quat(q[0], q[1], q[2], q[3]);
            }
            if (sz > 4 && PyTuple_GET_ITEM(item, 4) != Py_None &&
                !parse_numbers(PyTuple_GET_ITEM(item, 4), 3, &bone.s.x, what + " scale")) return NULL;
        }
    }
    // joints / weights: a buffer of 4 per vertex, or per vertex a sequence of 1 to 4 (padded
    // with joint 0 at weight 0)
    // Joint indices stay integers (ji); weights are floats (out).
    auto read_groups4 = [&](PyObject* obj, const char* what, bool ints,
                            std::vector<std::array<float, 4>>& out,
                            std::vector<std::array<uint32_t, 4>>& ji) -> bool {
        if (buffer_wanted(obj)) {
            std::vector<float> f;
            std::vector<uint32_t> u;
            if (ints ? !read_buffer3(obj, what, 'I', u, 4) : !read_buffer3(obj, what, 'f', f, 4)) return false;
            const size_t n = (ints ? u.size() : f.size()) / 4;
            if (ints) {
                ji.resize(n);
                for (size_t i = 0; i < n * 4; ++i) ji[i / 4][i % 4] = u[i];
            } else {
                out.resize(n);
                for (size_t i = 0; i < n * 4; ++i) out[i / 4][i % 4] = f[i];
            }
            return true;
        }
        mcrf::PyRef items(as_items(obj, what, "a sequence (one per vertex) of 1 to 4 values, or a buffer"));
        if (!items) return false;
        const Py_ssize_t n = PyList_GET_SIZE(items.get());
        if (ints) ji.assign(n, {0, 0, 0, 0});
        else out.assign(n, {0, 0, 0, 0});
        for (Py_ssize_t v = 0; v < n; ++v) {
            std::string at = std::string(what) + "[" + std::to_string(v) + "]";
            mcrf::PyRef vals(as_items(PyList_GET_ITEM(items.get(), v), at, "a sequence of 1 to 4 values"));
            if (!vals) return false;
            const Py_ssize_t k = PyList_GET_SIZE(vals.get());
            if (k < 1 || k > 4) {
                PyErr_Format(PyExc_ValueError, "%s has %zd values; give 1 to 4", at.c_str(), k);
                return false;
            }
            for (Py_ssize_t c = 0; c < k; ++c) {
                PyObject* x = PyList_GET_ITEM(vals.get(), c);
                std::string cw = at + "[" + std::to_string(c) + "]";
                if (ints) {
                    if (PyBool_Check(x) || !PyIndex_Check(x)) {
                        PyErr_Format(PyExc_TypeError, "%s must be an int, not %s", cw.c_str(),
                                     Py_TYPE(x)->tp_name);
                        return false;
                    }
                    mcrf::PyRef iv(PyNumber_Index(x));
                    if (!iv) return false;
                    int ov = 0;
                    long long j = PyLong_AsLongLongAndOverflow(iv.get(), &ov);
                    if (j == -1 && PyErr_Occurred()) return false;
                    if (ov || j < 0 || j > 0xFFFFFFFFLL) {
                        PyErr_Format(PyExc_IndexError, "%s = %S names no bone", cw.c_str(), iv.get());
                        return false;
                    }
                    ji[v][c] = static_cast<uint32_t>(j);
                } else if (!mcrf::to_float(x, out[v][c], cw.c_str())) {
                    return false;
                }
            }
        }
        return true;
    };
    std::vector<std::array<float, 4>> unused_f, wg;
    std::vector<std::array<uint32_t, 4>> jg, unused_u;
    if (joints_obj != Py_None && !read_groups4(joints_obj, "joints", true, unused_f, jg)) return NULL;
    if (weights_obj != Py_None && !read_groups4(weights_obj, "weights", false, wg, unused_u)) return NULL;
    if (!jg.empty() && !wg.empty() && !buffer_wanted(joints_obj) && !buffer_wanted(weights_obj)) {
        // per-vertex sequences must pair up (a short one pads with weight 0 at joint 0)
        mcrf::PyRef ji(as_items(joints_obj, "joints", "")), wi(as_items(weights_obj, "weights", ""));
        if (!ji || !wi) return NULL;
        const Py_ssize_t n = std::min(PyList_GET_SIZE(ji.get()), PyList_GET_SIZE(wi.get()));
        for (Py_ssize_t v = 0; v < n; ++v) {
            const Py_ssize_t a = PySequence_Size(PyList_GET_ITEM(ji.get(), v));
            const Py_ssize_t b = PySequence_Size(PyList_GET_ITEM(wi.get(), v));
            if (a != b) {
                PyErr_Format(PyExc_ValueError, "joints[%zd] has %zd values but weights[%zd] has %zd",
                             v, a, v, b);
                return NULL;
            }
        }
    }
    in.joints.resize(jg.size());
    for (size_t v = 0; v < jg.size(); ++v)
        in.joints[v] = jg[v];
    in.weights.resize(wg.size());
    for (size_t v = 0; v < wg.size(); ++v) in.weights[v] = vec4(wg[v][0], wg[v][1], wg[v][2], wg[v][3]);
    if ((bones_obj != Py_None || joints_obj != Py_None || weights_obj != Py_None) &&
        (bones_obj == Py_None || joints_obj == Py_None || weights_obj == Py_None)) {
        PyErr_SetString(PyExc_ValueError, "a skinned mesh needs bones, joints and weights together");
        return NULL;
    }

    std::shared_ptr<PyTexture> texture;
    if (texture_obj != Py_None) {
        if (!PyObject_TypeCheck(texture_obj, &mcrfpydef::PyTextureType) ||
            !((PyTextureObject*)texture_obj)->data) {
            PyErr_Format(PyExc_TypeError, "texture must be a Texture or None, not %s",
                         Py_TYPE(texture_obj)->tp_name);
            return NULL;
        }
        if (uvs_obj == Py_None) {
            PyErr_SetString(PyExc_ValueError,
                            "texture needs uvs: give one (u, v) per corner of every face");
            return NULL;
        }
        texture = ((PyTextureObject*)texture_obj)->data;
    }

    // Materials (#811): (name, texture or None) each, and one material index per face
    if (materials_obj != Py_None) {
        mcrf::PyRef items(as_items(materials_obj, "materials",
                                   "a sequence of (name, texture or None)"));
        if (!items) return NULL;
        const Py_ssize_t n = PyList_GET_SIZE(items.get());
        if (n == 0) {
            PyErr_SetString(PyExc_ValueError, "materials is empty; give at least one (name, texture or None)");
            return NULL;
        }
        in.materials.resize(n);
        for (Py_ssize_t m = 0; m < n; ++m) {
            PyObject* item = PyList_GET_ITEM(items.get(), m);
            if (!PyTuple_Check(item) || PyTuple_GET_SIZE(item) != 2) {
                PyErr_Format(PyExc_TypeError, "materials[%zd] must be a tuple (name, texture or None)", m);
                return NULL;
            }
            PyObject* nm = PyTuple_GET_ITEM(item, 0);
            if (!PyUnicode_Check(nm)) {
                PyErr_Format(PyExc_TypeError, "materials[%zd] name must be a str, not %s", m,
                             Py_TYPE(nm)->tp_name);
                return NULL;
            }
            const char* ms = PyUnicode_AsUTF8(nm);
            if (!ms) return NULL;
            in.materials[m].name = ms;
            PyObject* tx = PyTuple_GET_ITEM(item, 1);
            if (tx != Py_None) {
                if (!PyObject_TypeCheck(tx, &mcrfpydef::PyTextureType) || !((PyTextureObject*)tx)->data) {
                    PyErr_Format(PyExc_TypeError, "materials[%zd] texture must be a Texture or None, not %s",
                                 m, Py_TYPE(tx)->tp_name);
                    return NULL;
                }
                in.materials[m].texture = ((PyTextureObject*)tx)->data;
            }
        }
    }
    if (face_materials_obj != Py_None) {
        mcrf::PyRef items(as_items(face_materials_obj, "face_materials",
                                   "a sequence of material indices, one per face"));
        if (!items) return NULL;
        const Py_ssize_t n = PyList_GET_SIZE(items.get());
        if (n == 0 && !in.faces.empty()) {
            PyErr_Format(PyExc_ValueError, "face_materials has 0 entries for %zd faces (one per face)",
                         (Py_ssize_t)in.faces.size());
            return NULL;
        }
        in.face_materials.resize(n);
        for (Py_ssize_t f = 0; f < n; ++f) {
            PyObject* item = PyList_GET_ITEM(items.get(), f);
            if (PyBool_Check(item) || !PyIndex_Check(item)) {
                PyErr_Format(PyExc_TypeError, "face_materials[%zd] must be an int, not %s", f,
                             Py_TYPE(item)->tp_name);
                return NULL;
            }
            mcrf::PyRef index(PyNumber_Index(item));
            if (!index) return NULL;
            int overflow = 0;
            long long v = PyLong_AsLongLongAndOverflow(index.get(), &overflow);
            if (v == -1 && PyErr_Occurred()) return NULL;
            in.face_materials[f] = overflow ? -1 : v;   // overflow: refused as out of range
        }
    }

    BuildError kind;
    std::string message;
    auto model = fromFaces(in, kind, message);
    if (!model) {
        PyErr_SetString(kind == BuildError::Index ? PyExc_IndexError : PyExc_ValueError,
                        message.c_str());
        return NULL;
    }
    if (texture && !model->hasUVs()) {
        PyErr_SetString(PyExc_ValueError,
                        "texture needs uvs: every uvs entry is None, so no face can show it");
        return NULL;
    }
    model->name_ = name;
    model->texture_ = texture;
    return pyobject_for(model, (PyTypeObject*)cls);
}

PyObject* Model3D::get_texture(PyObject* self, void* closure)
{
    PyModel3DObject* obj = (PyModel3DObject*)self;
    if (!obj->data || !obj->data->texture_) Py_RETURN_NONE;
    return obj->data->texture_->pyObject();
}

int Model3D::set_texture(PyObject* self, PyObject* value, void* closure)
{
    PyModel3DObject* obj = (PyModel3DObject*)self;
    if (!value) {
        PyErr_SetString(PyExc_TypeError, "cannot delete texture; set it to None");
        return -1;
    }
    if (value == Py_None) {
        obj->data->texture_.reset();
        return 0;
    }
    if (!PyObject_TypeCheck(value, &mcrfpydef::PyTextureType) || !((PyTextureObject*)value)->data) {
        PyErr_Format(PyExc_TypeError, "texture must be a Texture or None, not %s",
                     Py_TYPE(value)->tp_name);
        return -1;
    }
    if (!obj->data->hasUVs()) {
        PyErr_Format(PyExc_ValueError,
                     "model '%s' has no UVs, so a texture cannot be drawn on it "
                     "(build it with from_mesh(..., uvs=...))", obj->data->getName().c_str());
        return -1;
    }
    obj->data->texture_ = ((PyTextureObject*)value)->data;
    return 0;
}

PyObject* Model3D::get_material_names(PyObject* self, void* closure)
{
    PyModel3DObject* obj = (PyModel3DObject*)self;
    if (!obj->data) return PyTuple_New(0);
    const auto& mats = obj->data->materials_;
    mcrf::PyRef tuple(PyTuple_New(static_cast<Py_ssize_t>(mats.size())));
    if (!tuple) return NULL;
    for (size_t i = 0; i < mats.size(); ++i) {
        PyObject* name = PyUnicode_DecodeUTF8(mats[i].name.data(),
                                              static_cast<Py_ssize_t>(mats[i].name.size()), "strict");
        if (!name) return NULL;
        PyTuple_SET_ITEM(tuple.get(), static_cast<Py_ssize_t>(i), name);
    }
    return tuple.release();
}

PyObject* Model3D::get_textures(PyObject* self, void* closure)
{
    PyModel3DObject* obj = (PyModel3DObject*)self;
    if (!obj->data) return PyTuple_New(0);
    const auto& mats = obj->data->materials_;
    mcrf::PyRef tuple(PyTuple_New(static_cast<Py_ssize_t>(mats.size())));
    if (!tuple) return NULL;
    for (size_t i = 0; i < mats.size(); ++i) {
        PyObject* tex = PyTexture::pyobject_for(mats[i].texture);   // None for nullptr
        if (!tex) return NULL;
        PyTuple_SET_ITEM(tuple.get(), static_cast<Py_ssize_t>(i), tex);
    }
    return tuple.release();
}

PyObject* Model3D::get_vertex_count(PyObject* self, void* closure)
{
    PyModel3DObject* obj = (PyModel3DObject*)self;
    if (!obj->data) {
        Py_RETURN_NONE;
    }
    return PyLong_FromLong(obj->data->getVertexCount());
}

PyObject* Model3D::get_triangle_count(PyObject* self, void* closure)
{
    PyModel3DObject* obj = (PyModel3DObject*)self;
    if (!obj->data) {
        Py_RETURN_NONE;
    }
    return PyLong_FromLong(obj->data->getTriangleCount());
}

PyObject* Model3D::get_has_skeleton(PyObject* self, void* closure)
{
    PyModel3DObject* obj = (PyModel3DObject*)self;
    if (!obj->data) {
        Py_RETURN_FALSE;
    }
    return PyBool_FromLong(obj->data->hasSkeleton());
}

PyObject* Model3D::get_bounds(PyObject* self, void* closure)
{
    PyModel3DObject* obj = (PyModel3DObject*)self;
    if (!obj->data) {
        Py_RETURN_NONE;
    }

    auto [min, max] = obj->data->getBounds();
    PyObject* minTuple = Py_BuildValue("(fff)", min.x, min.y, min.z);
    PyObject* maxTuple = Py_BuildValue("(fff)", max.x, max.y, max.z);

    if (!minTuple || !maxTuple) {
        Py_XDECREF(minTuple);
        Py_XDECREF(maxTuple);
        return NULL;
    }

    PyObject* result = PyTuple_Pack(2, minTuple, maxTuple);
    Py_DECREF(minTuple);
    Py_DECREF(maxTuple);
    return result;
}

PyObject* Model3D::get_name(PyObject* self, void* closure)
{
    PyModel3DObject* obj = (PyModel3DObject*)self;
    if (!obj->data) {
        Py_RETURN_NONE;
    }
    return PyUnicode_FromString(obj->data->getName().c_str());
}

PyObject* Model3D::get_mesh_count(PyObject* self, void* closure)
{
    PyModel3DObject* obj = (PyModel3DObject*)self;
    if (!obj->data) {
        return PyLong_FromLong(0);
    }
    return PyLong_FromLong(static_cast<long>(obj->data->getMeshCount()));
}

PyObject* Model3D::get_bone_count(PyObject* self, void* closure)
{
    PyModel3DObject* obj = (PyModel3DObject*)self;
    if (!obj->data) {
        return PyLong_FromLong(0);
    }
    return PyLong_FromLong(static_cast<long>(obj->data->getBoneCount()));
}

PyObject* Model3D::get_animation_clips(PyObject* self, void* closure)
{
    PyModel3DObject* obj = (PyModel3DObject*)self;
    if (!obj->data) {
        return PyList_New(0);
    }

    auto names = obj->data->getAnimationClipNames();
    PyObject* list = PyList_New(names.size());
    if (!list) return NULL;

    for (size_t i = 0; i < names.size(); i++) {
        PyObject* name = PyUnicode_FromString(names[i].c_str());
        if (!name) {
            Py_DECREF(list);
            return NULL;
        }
        PyList_SET_ITEM(list, i, name);  // Steals reference
    }

    return list;
}

// =============================================================================
// Bone introspection (#791)
// =============================================================================

int Model3D::resolveBone(PyObject* key) const
{
    const int n = static_cast<int>(skeleton_.bones.size());
    if (PyUnicode_Check(key)) {
        const char* name = PyUnicode_AsUTF8(key);
        if (!name) return -1;
        const int i = skeleton_.findUniqueBone(name);
        if (i == -2) {
            PyErr_Format(PyExc_ValueError,
                "bone name %R is ambiguous: several bones of model '%s' share it; use its index",
                key, name_.c_str());
            return -1;
        }
        if (i < 0) {
            PyErr_Format(PyExc_ValueError, "model '%s' has no bone named %R", name_.c_str(), key);
            return -1;
        }
        return i;
    }
    if (PyIndex_Check(key) && !PyBool_Check(key)) {
        const Py_ssize_t i = PyNumber_AsSsize_t(key, PyExc_IndexError);
        if (i == -1 && PyErr_Occurred()) {
            if (PyErr_ExceptionMatches(PyExc_IndexError)) {
                PyErr_Clear();
            } else {
                return -1;
            }
        } else if (i >= 0 && i < n) {
            return static_cast<int>(i);
        }
        PyErr_Format(PyExc_ValueError, "bone index %R out of range: model '%s' has %d bones",
                     key, name_.c_str(), n);
        return -1;
    }
    PyErr_Format(PyExc_TypeError, "a bone is a name (str) or an index (int), not %s",
                 Py_TYPE(key)->tp_name);
    return -1;
}

PyObject* Model3D::py_bone_index(PyObject* self, PyObject* arg)
{
    PyModel3DObject* obj = (PyModel3DObject*)self;
    if (!PyUnicode_Check(arg)) {
        PyErr_Format(PyExc_TypeError, "bone_index() takes a bone name (str), not %s",
                     Py_TYPE(arg)->tp_name);
        return NULL;
    }
    const int i = obj->data->resolveBone(arg);
    if (i < 0) return NULL;
    return PyLong_FromLong(i);
}

PyObject* Model3D::get_bone_names(PyObject* self, void* closure)
{
    const auto& bones = ((PyModel3DObject*)self)->data->skeleton_.bones;
    PyObject* t = PyTuple_New(static_cast<Py_ssize_t>(bones.size()));
    if (!t) return NULL;
    for (size_t i = 0; i < bones.size(); i++) {
        PyObject* s = PyUnicode_FromString(bones[i].name.c_str());
        if (!s) { Py_DECREF(t); return NULL; }
        PyTuple_SET_ITEM(t, i, s);
    }
    return t;
}

PyObject* Model3D::get_bone_parents(PyObject* self, void* closure)
{
    const auto& bones = ((PyModel3DObject*)self)->data->skeleton_.bones;
    PyObject* t = PyTuple_New(static_cast<Py_ssize_t>(bones.size()));
    if (!t) return NULL;
    for (size_t i = 0; i < bones.size(); i++) {
        PyObject* v = PyLong_FromLong(bones[i].parent_index);
        if (!v) { Py_DECREF(t); return NULL; }
        PyTuple_SET_ITEM(t, i, v);
    }
    return t;
}

PyObject* Model3D::get_bone_rest(PyObject* self, void* closure)
{
    const auto& bones = ((PyModel3DObject*)self)->data->skeleton_.bones;
    PyObject* t = PyTuple_New(static_cast<Py_ssize_t>(bones.size()));
    if (!t) return NULL;
    for (size_t i = 0; i < bones.size(); i++) {
        const Bone& b = bones[i];
        PyObject* v = Py_BuildValue("((fff)(ffff)(fff))",
            b.rest_translation.x, b.rest_translation.y, b.rest_translation.z,
            b.rest_rotation.x, b.rest_rotation.y, b.rest_rotation.z, b.rest_rotation.w,
            b.rest_scale.x, b.rest_scale.y, b.rest_scale.z);
        if (!v) { Py_DECREF(t); return NULL; }
        PyTuple_SET_ITEM(t, i, v);
    }
    return t;
}

// Method and property tables
PyMethodDef Model3D::methods[] = {
    {"bone_index", (PyCFunction)py_bone_index, METH_O,
     MCRF_METHOD(Model3D, bone_index,
         MCRF_SIG("(name: str)", "int"),
         MCRF_DESC("The index of the bone called name: its position in bone_names, the number "
                   "Entity3D.set_bone_poses() and the animate() property 'bone[INDEX].rotation' take. "
                   "It looks up names only: use it for a glTF bone whose name is all digits, which "
                   "'bone[NAME]' would read as an index.")
         MCRF_ARGS_START
         MCRF_ARG("name", "A bone name, as in bone_names")
         MCRF_RETURNS("The bone's index (int)")
         MCRF_RAISES("ValueError", "no bone has that name, or several do (a glTF file may repeat a name: use the index)")
     )},
    {"cube", (PyCFunction)py_cube, METH_VARARGS | METH_KEYWORDS | METH_CLASS,
     "cube(size: float = 1.0, color: Color | tuple[int, int, int] | tuple[int, int, int, int] | str | None = None) -> Model3D\n\nCreate a cube centered at origin. color (Color, tuple or name) is baked into the vertex colour; default white.\n\nRaises:\n    RuntimeError: no display, or OpenGL unavailable (the meshes are uploaded to the GPU now)."},
    {"plane", (PyCFunction)py_plane, METH_VARARGS | METH_KEYWORDS | METH_CLASS,
     "plane(width: float = 1.0, depth: float = 1.0, segments: int = 1, color: Color | tuple[int, int, int] | tuple[int, int, int, int] | str | None = None) -> Model3D\n\nCreate a flat plane. color is baked into the vertex colour; default white.\n\nRaises:\n    RuntimeError: no display, or OpenGL unavailable (the meshes are uploaded to the GPU now)."},
    {"sphere", (PyCFunction)py_sphere, METH_VARARGS | METH_KEYWORDS | METH_CLASS,
     "sphere(radius: float = 0.5, segments: int = 16, rings: int = 12, color: Color | tuple[int, int, int] | tuple[int, int, int, int] | str | None = None) -> Model3D\n\nCreate a UV sphere. color is baked into the vertex colour; default white.\n\nRaises:\n    RuntimeError: no display, or OpenGL unavailable (the meshes are uploaded to the GPU now)."},
    {"cylinder", (PyCFunction)py_cylinder, METH_VARARGS | METH_KEYWORDS | METH_CLASS,
     MCRF_METHOD(Model3D, cylinder,
         MCRF_SIG("(radius: float = 0.5, height: float = 1.0, segments: int = 12, color: Color | tuple[int, int, int] | tuple[int, int, int, int] | str | None = None)", "Model3D"),
         MCRF_DESC("A capped cylinder: axis along +y, centred on the origin (y from -height/2 to height/2), "
                   "flat-shaded sides. 4 * segments - 4 triangles. color is baked into the vertex colour; default white. "
                   "Has UVs: u runs round the side from +z, v down from the top; each cap maps onto the texture's inscribed circle.")
         MCRF_RAISES("ValueError", "segments < 3, or radius or height not finite and > 0")
     )},
    {"cone", (PyCFunction)py_cone, METH_VARARGS | METH_KEYWORDS | METH_CLASS,
     MCRF_METHOD(Model3D, cone,
         MCRF_SIG("(radius: float = 0.5, height: float = 1.0, segments: int = 12, color: Color | tuple[int, int, int] | tuple[int, int, int, int] | str | None = None)", "Model3D"),
         MCRF_DESC("A capped cone: apex up at y = height/2, base at y = -height/2, centred on the origin, "
                   "flat-shaded sides. 2 * segments - 2 triangles. color is baked into the vertex colour; default white. Has UVs.")
         MCRF_RAISES("ValueError", "segments < 3, or radius or height not finite and > 0")
     )},
    {"from_mesh", (PyCFunction)py_from_mesh, METH_VARARGS | METH_KEYWORDS | METH_CLASS,
     MCRF_METHOD(Model3D, from_mesh,
         MCRF_SIG("(vertices: Sequence[tuple[float, float, float]] | Buffer, faces: Sequence[Sequence[int]] | Buffer, *, "
                  "face_colors: Color | tuple[int, int, int] | tuple[int, int, int, int] | str | None | Sequence[Color | tuple[int, int, int] | tuple[int, int, int, int] | str] = None, "
                  "vertex_colors: Sequence[Color | tuple[int, int, int] | tuple[int, int, int, int] | str] | None = None, "
                  "uvs: Sequence[Sequence[tuple[float, float]] | None] | None = None, "
                  "normals: Sequence[tuple[float, float, float]] | Buffer | None = None, smooth: bool = False, "
                  "unlit: bool | Sequence[bool] | None = None, texture: Texture | None = None, name: str = 'mesh', "
                  "bones: Sequence[tuple[str, int] | tuple[str, int, tuple[float, float, float]] | tuple[str, int, tuple[float, float, float], tuple[float, float, float, float]] | tuple[str, int, tuple[float, float, float], tuple[float, float, float, float], tuple[float, float, float]]] | None = None, "
                  "joints: Sequence[Sequence[int]] | Buffer | None = None, weights: Sequence[Sequence[float]] | Buffer | None = None, "
                  "materials: Sequence[tuple[str, Texture | None]] | None = None, face_materials: Sequence[int] | None = None)", "Model3D"),
         MCRF_DESC("Build a model from vertex positions and faces. The given coordinates are in the model's own "
                   "space: their origin is the pivot it is placed, rotated and scaled about. A face is 3 or more "
                   "vertex indices: a planar, convex polygon, fan-triangulated from its first corner. "
                   "Counter-clockwise seen from outside is the front; back faces are culled (not drawn).")
         MCRF_LINK("docs/3D_SYSTEM_GUIDE.md", "Building models from data")
         MCRF_NOTE("Bulk input: vertices, normals and faces may be C-contiguous buffers; float64 and "
                   "integer formats are converted by value, with the same finite and range checks as the "
                   "sequence path. face_colors, vertex_colors and uvs take sequences only.")
         MCRF_ARGS_START
         MCRF_ARG("vertices", "(x, y, z) per vertex, finite numbers: anything with __float__ or __index__ (int, float, bool, numpy scalars)")
         MCRF_ARG("faces", "per face, a sequence of 3+ indices into vertices: ints or anything with __index__ (numpy integers; a float is a TypeError)")
         MCRF_ARG("face_colors", "one colour for every face, or one per face. Not with vertex_colors. Default white")
         MCRF_ARG("vertex_colors", "one colour per vertex, interpolated across faces. Not with face_colors")
         MCRF_ARG("uvs", "per face, one (u, v) per corner, 0..1 across the whole texture with (0, 0) its "
                         "top-left pixel (v runs down like image rows), or None for a face drawn untextured. "
                         "Values outside 0..1 clamp to the edge texels")
         MCRF_ARG("normals", "one (x, y, z) per vertex, finite and not zero (normalized for you), used for "
                             "lighting instead of the computed normals; interpolated across a face. Length must "
                             "equal vertices. Not with smooth=True (ValueError: smooth computes normals); "
                             "smooth=False is fine. Does not change which side of a face is the front (winding)")
         MCRF_ARG("smooth", "False: flat shading, each face lit by its own normal. True: a vertex's normal is "
                            "the area-weighted average of the faces using it (a corner whose faces cancel, "
                            "back to back, keeps its face's normal)")
         MCRF_ARG("unlit", "True for every face, or one bool per face: those faces draw at full brightness "
                           "(ambient + light colour, as billboards), whatever the light direction; still fogged")
         MCRF_ARG("texture", "a Texture sampled (nearest) on the faces with uvs; needs uvs. The texel colour "
                             "multiplies the face/vertex colour and the per-draw tint (add_mesh color=, Entity3D.color)")
         MCRF_ARG("name", "the model's name")
         MCRF_ARG("materials", "named materials, (name, texture or None) each, listed by Model3D.material_names / "
                               "textures; a name is not empty, not all digits, and unique. A material's texture is "
                               "drawn on its faces with uvs (clamped). texture= is an override drawn over every "
                               "material while set, as for a glTF model. Needs face_materials")
         MCRF_ARG("face_materials", "one material index per face (0..len(materials)-1); faces of different "
                                    "materials become different submeshes. A face of a textured material needs uvs. "
                                    "Lets an Entity3D pick a sprite cell per material (set_material_cell)")
         MCRF_ARG("bones", "a skeleton, making a skinned model: per bone (name, parent[, translation[, rotation[, scale]]]), "
                           "parent -1 for a root or an earlier bone's index, the rest transform relative to the parent "
                           "(a name is not empty and not all digits; scale factors non-zero) "
                           "(rotation a quaternion (x, y, z, w)). At most 64 bones, names unique. The vertices are given "
                           "in the rest pose. Needs joints and weights")
         MCRF_ARG("joints", "per vertex 1 to 4 bone indices (a buffer: 4 per vertex)")
         MCRF_ARG("weights", "per vertex as many weights as joints, >= 0, not all zero; normalised to sum 1 "
                             "(a buffer: 4 per vertex)")
         MCRF_RETURNS("a new Model3D. Bounds cover the vertices the faces use. Lit/unlit and textured/untextured "
                      "faces, and faces of different materials, become separate submeshes (mesh_count)")
         MCRF_RAISES("TypeError", "a value of the wrong type or a buffer of the wrong format; IndexError: an index out of range; ValueError: wrong "
                     "lengths (a buffer not a multiple of 3, normals not one per vertex), a zero normal, normals together with smooth=True, fewer than 3 corners, a repeated index, non-finite numbers, a zero-area, non-planar "
                     "(a corner farther than 1e-3 x the face's longest edge from its plane) or non-convex face "
                     "(including a corner collinear with the first, which leaves an empty fan triangle), both "
                     "colour arguments, or a texture without uvs; materials without face_materials (or the reverse), a face_materials length that is not one per face, an empty, all-digit or repeated material name, a face of a textured material without uvs (IndexError: a face_materials index out of range). Skinning: more than 64 bones, a repeated or empty bone "
                     "name, a parent that is not -1 or an earlier bone, bones without joints and weights (or the reverse), "
                     "a joint index naming no bone (IndexError) or bad weights. The message names the offending index")
     )},
    {NULL}
};

PyGetSetDef Model3D::getsetters[] = {
    {"texture", get_texture, set_texture,
     MCRF_PROPERTY(texture,
         "Override texture drawn on every face that has UVs (Texture | None). Nearest sampling; the texel "
         "colour multiplies the vertex colour and the per-draw tint, and follows Viewport3D.enable_affine. "
         "Primitives (cube, plane, sphere, cylinder, cone) and glTF meshes with TEXCOORD_0 have UVs. "
         "While set it replaces the material textures a glTF file brought (see textures); None removes "
         "the override, so each mesh draws its own material's texture again. None after loading. "
         "Setting a Texture on a model without UVs raises ValueError."), NULL},
    {"material_names", get_material_names, NULL,
     MCRF_PROPERTY(material_names,
         "Material names (tuple[str, ...], read-only), by glTF material index; '' for a material the "
         "file gives no name. Empty for a model not loaded from a file."), NULL},
    {"textures", get_textures, NULL,
     MCRF_PROPERTY(textures,
         "Each material's base colour texture (tuple[Texture | None, ...], read-only), by glTF material "
         "index, decoded from the file's PBR base colour texture slot (PNG or JPEG); None for a "
         "material without one. Materials naming the same image share one Texture. The texture override "
         "does not change this."), NULL},
    {"vertex_count", get_vertex_count, NULL, "Total vertex count across all meshes (int, read-only)", NULL},
    {"triangle_count", get_triangle_count, NULL, "Total triangle count across all meshes (int, read-only)", NULL},
    {"has_skeleton", get_has_skeleton, NULL, "Whether model has skeletal animation data (bool, read-only)", NULL},
    {"bounds", get_bounds, NULL, "Axis-aligned bounding box (tuple[tuple[float, float, float], tuple[float, float, float]], read-only) as ((min_x, min_y, min_z), (max_x, max_y, max_z))", NULL},
    {"name", get_name, NULL, "Model name (str, read-only)", NULL},
    {"mesh_count", get_mesh_count, NULL, "Number of submeshes (int, read-only)", NULL},
    {"bone_count", get_bone_count, NULL, "Number of bones in skeleton (int, read-only)", NULL},
    {"animation_clips", get_animation_clips, NULL, "List of animation clip names (list[str], read-only)", NULL},
    {"bone_names", get_bone_names, NULL,
     MCRF_PROPERTY(bone_names,
         "Bone names (tuple[str, ...], read-only), by bone index. Bones are parent-first: a glTF "
         "skin that lists a child joint before its parent is reordered at load (one already "
         "parent-first keeps its order). A glTF joint with no name is 'bone_<joint index in the "
         "file>'. Only the skin's joints are bones: other nodes above them move the skeleton but "
         "are not listed. Empty for a model without a skeleton."), NULL},
    {"bone_parents", get_bone_parents, NULL,
     MCRF_PROPERTY(bone_parents,
         "Each bone's parent index (tuple[int, ...], read-only), by bone index; -1 for a root bone. "
         "A parent always has a smaller index than its children."), NULL},
    {"bone_rest", get_bone_rest, NULL,
     MCRF_PROPERTY(bone_rest,
         "Each bone's rest pose relative to its parent (tuple[tuple[tuple[float, float, float], "
         "tuple[float, float, float, float], tuple[float, float, float]], ...], read-only), by bone index: "
         "(translation, rotation, scale), the rotation a unit quaternion (x, y, z, w), w last as in glTF. "
         "For a glTF joint it is the joint node's own transform: a node that is not a joint above it (Blender's "
         "'Armature') also moves the bone, and is not included."), NULL},
    {NULL}
};

} // namespace mcrf
