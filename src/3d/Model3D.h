// Model3D.h - 3D model resource for McRogueFace
// Supports loading from glTF 2.0 (.glb) files and procedural primitives

#pragma once

#include "Common.h"
#include "Math3D.h"
#include "MeshLayer.h"  // For MeshVertex
#include "Python.h"
#include "structmember.h"
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class PyTexture;

namespace mcrf {

// Forward declarations
class Shader3D;

// =============================================================================
// UVCell - the part of a texture one draw maps its 0..1 UVs onto (#742)
// =============================================================================

/// Per-draw UV mapping: the shader samples offset + uv * scale, clamped to `clamp`
/// (min.xy, max.xy). The default is the whole texture. Entity3D.sprite_index passes a sprite
/// cell for each draw, so entities sharing a model each draw their own cell.
struct UVCell {
    vec2 offset{0.0f, 0.0f};
    vec2 scale{1.0f, 1.0f};
    vec4 clamp{0.0f, 0.0f, 1.0f, 1.0f};

    /// Sprite cell `index` of `tex`, counted row-major as Billboard counts (tex's sprite
    /// width/height), sampling clamped half a texel inside the cell so nothing bleeds in from
    /// its neighbours. False (out unchanged) if the texture has no such cell.
    static bool forSprite(const PyTexture& tex, int index, UVCell& out);
};

// =============================================================================
// DrawCells - which sprite cell each submesh of one draw shows (#742, #811)
// =============================================================================

/// Per-draw cell selection, owned by the caller (an Entity3D) for the duration of a draw:
/// a submesh shows its material's cell when `by_material` has one (>= 0) for its material
/// index, otherwise the whole-model cell `whole` (>= 0), otherwise its whole texture. Cells
/// apply to the textured submeshes (a texture in effect and UVs) only.
struct DrawCells {
    int whole = -1;                                   // Entity3D.sprite_index; -1: none
    const std::vector<int>* by_material = nullptr;    // per material index; -1: none
    /// True if `material_index` has a cell of its own
    bool hasMaterialCell(int material_index) const {
        return by_material && material_index >= 0 &&
               static_cast<size_t>(material_index) < by_material->size() &&
               (*by_material)[material_index] >= 0;
    }
    /// The cell a submesh of `material_index` shows, -1 for its whole texture
    int cellFor(int material_index) const {
        return hasMaterialCell(material_index) ? (*by_material)[material_index] : whole;
    }
};

// =============================================================================
// Bone - Single bone in a skeleton
// =============================================================================

struct Bone {
    std::string name;
    int parent_index = -1;       // -1 for root bones
    /// The non-joint nodes between the parent bone (for a root, the top of the file's node
    /// tree) and this bone, outermost first, as indices into Skeleton::nodes (#801). Empty
    /// unless a glTF file has such nodes.
    std::vector<int> via;
    mat4 inverse_bind_matrix;    // Transforms from model space to bone space
    mat4 local_transform;        // Default local transform (rest pose)
    // The rest pose as translation / rotation / scale (#795): set with local_transform,
    // decomposed once if the file gave a matrix. Every component a clip (or a pose) does not
    // set falls back to these.
    vec3 rest_translation = vec3(0, 0, 0);
    quat rest_rotation;
    vec3 rest_scale = vec3(1, 1, 1);
};

/// One bone's local transform as components (#795, #791).
struct BoneTRS {
    vec3 t = vec3(0, 0, 0);
    quat r;
    vec3 s = vec3(1, 1, 1);
    mat4 toMatrix() const { return mat4::translate(t) * r.toMatrix() * mat4::scale(s); }
};

/// A glTF node that is not a joint of the skin but is above one (#801): Blender's "Armature",
/// a scene root, an empty between two joints. A joint's global transform includes it, and a
/// clip may animate it; it is not a bone (no name, index or pose in the API).
struct SkeletonNode {
    BoneTRS rest;
    mat4 local_transform;   // rest as a matrix: exactly the file's, if it gave one
};

/// Bits of BoneTRS components set by a layer above the rest pose.
enum : unsigned char { BONE_T = 1, BONE_R = 2, BONE_S = 4 };

/// Split an affine matrix (no shear) into T * R * S. A negative determinant is put in the
/// x scale. Used for a glTF node given as a matrix.
void decomposeTRS(const mat4& m, vec3& t, quat& r, vec3& s);

// =============================================================================
// Skeleton - Bone hierarchy for skeletal animation
// =============================================================================

struct Skeleton {
    std::vector<Bone> bones;
    std::vector<int> root_bones;  // Indices of bones with parent_index == -1
    std::vector<SkeletonNode> nodes;  // Non-joint ancestors of the bones (#801, Bone::via)

    /// Entries in an array of local transforms: the bones, by index, then `nodes`. A node's
    /// slot is bones.size() + its index; that is what a clip channel animating it names.
    size_t slotCount() const { return bones.size() + nodes.size(); }

    /// Find bone by name, returns -1 if not found
    int findBone(const std::string& name) const {
        for (size_t i = 0; i < bones.size(); i++) {
            if (bones[i].name == name) return static_cast<int>(i);
        }
        return -1;
    }

    /// #791: the one bone called `name`: -1 if none, -2 if several bones share the name (a
    /// glTF file may repeat names; a name lookup there would be a guess).
    int findUniqueBone(const std::string& name) const {
        int found = -1;
        for (size_t i = 0; i < bones.size(); i++) {
            if (bones[i].name != name) continue;
            if (found >= 0) return -2;
            found = static_cast<int>(i);
        }
        return found;
    }

    /// Compute global (model-space) transforms for all bones, in index order: every parent
    /// is an earlier bone (from_mesh refuses otherwise; the glTF loader reorders, #798).
    /// `local_transforms` has slotCount() entries, `global_out` one per bone.
    void computeGlobalTransforms(const std::vector<mat4>& local_transforms,
                                  std::vector<mat4>& global_out) const {
        global_out.resize(bones.size());
        for (size_t i = 0; i < bones.size(); i++) {
            mat4 local = local_transforms[i];
            const std::vector<int>& via = bones[i].via;
            for (auto n = via.rbegin(); n != via.rend(); ++n)
                local = local_transforms[bones.size() + *n] * local;
            global_out[i] = bones[i].parent_index < 0
                ? local : global_out[bones[i].parent_index] * local;
        }
    }

    /// Compute final bone matrices for shader (global * inverse_bind)
    void computeBoneMatrices(const std::vector<mat4>& global_transforms,
                              std::vector<mat4>& matrices_out) const {
        matrices_out.resize(bones.size());
        for (size_t i = 0; i < bones.size(); i++) {
            matrices_out[i] = global_transforms[i] * bones[i].inverse_bind_matrix;
        }
    }
};

// =============================================================================
// AnimationChannel - Animates a single property of a single bone
// =============================================================================

struct AnimationChannel {
    int bone_index = -1;   // a skeleton slot: a bone, or past them a non-joint node (#801)

    enum class Path {
        Translation,
        Rotation,
        Scale
    } path = Path::Translation;

    /// How values between two keys are found (the glTF sampler's "interpolation", #838)
    enum class Interpolation {
        Linear,      // lerp; rotations slerp, the shorter way round
        Step,        // the value of the key at or before the time
        CubicSpline  // Hermite spline through the keys, with their tangents
    } interpolation = Interpolation::Linear;

    // Keyframe times (shared for all values in this channel)
    std::vector<float> times;

    // Keyframe values (only one of these is populated based on path): one per key, or for
    // CubicSpline three per key (in-tangent, value, out-tangent), as glTF stores them
    std::vector<vec3> translations;
    std::vector<quat> rotations;
    std::vector<vec3> scales;

    /// Sample the channel at a given time, returning the interpolated transform component
    /// For Translation/Scale: writes to trans_out
    /// For Rotation: writes to rot_out
    void sample(float time, vec3& trans_out, quat& rot_out, vec3& scale_out) const;
};

// =============================================================================
// AnimationClip - Named animation containing multiple channels
// =============================================================================

struct AnimationClip {
    std::string name;
    float duration = 0.0f;
    std::vector<AnimationChannel> channels;

    /// Sample the clip at `time` into `trs` (one per skeleton slot, already holding the values below
    /// this layer: the rest pose), setting in `mask` the components the clip animates
    /// (BONE_T / BONE_R / BONE_S). Components it does not animate are left as they are (#795).
    void sample(float time, std::vector<BoneTRS>& trs, std::vector<unsigned char>& mask) const;
};

// =============================================================================
// SkinnedVertex - Vertex with bone weights for skeletal animation
// =============================================================================

struct SkinnedVertex {
    vec3 position;
    vec2 texcoord;
    vec3 normal;
    vec4 color;
    vec4 bone_ids;      // Up to 4 bone indices (as floats for GLES2 compatibility)
    vec4 bone_weights;  // Corresponding weights (should sum to 1.0)
};

// =============================================================================
// SkinnedMesh - Submesh with skinning data
// =============================================================================

struct SkinnedMesh {
    unsigned int vbo = 0;
    unsigned int ebo = 0;
    unsigned int vao = 0;      // reads vbo and ebo; made with them (#731)
    int vertex_count = 0;
    int index_count = 0;
    int material_index = -1;
    bool is_skinned = false;    // True if this mesh has bone weights
    bool has_uvs = false;       // Texcoords are meaningful: Model3D.texture applies (#652)
    bool unlit = false;         // Drawn at full brightness (from_mesh unlit=, #791)
    // CPU-side data awaiting upload: the GPU buffers are created at the first draw, on the
    // render thread with its context current (Model3D::uploadPending). Freed once uploaded.
    std::vector<SkinnedVertex> pending_vertices;
    std::vector<uint32_t> pending_indices;

    SkinnedMesh() = default;
    ~SkinnedMesh() = default;

    SkinnedMesh(const SkinnedMesh&) = delete;
    SkinnedMesh& operator=(const SkinnedMesh&) = delete;
    SkinnedMesh(SkinnedMesh&& other) noexcept;
    SkinnedMesh& operator=(SkinnedMesh&& other) noexcept;
};

// =============================================================================
// ModelMesh - Single submesh within a Model3D (legacy non-skinned)
// =============================================================================

struct ModelMesh {
    unsigned int vbo = 0;      // Vertex buffer object
    unsigned int ebo = 0;      // Element (index) buffer object
    unsigned int vao = 0;      // Vertex array reading vbo and ebo; made with them (#731)
    int vertex_count = 0;      // Number of vertices
    int index_count = 0;       // Number of indices (0 if non-indexed)
    int material_index = -1;   // Index into materials array (-1 = no material)
    bool has_uvs = false;      // Texcoords are meaningful: Model3D.texture applies (#652)
    bool unlit = false;        // Drawn at full brightness, no directional term (#654)
    // CPU-side data awaiting upload: the GPU buffers are created at the first draw, on the
    // render thread with its context current (Model3D::uploadPending). Freed once uploaded.
    std::vector<MeshVertex> pending_vertices;
    std::vector<uint32_t> pending_indices;

    ModelMesh() = default;
    ~ModelMesh() = default;

    // Move only
    ModelMesh(const ModelMesh&) = delete;
    ModelMesh& operator=(const ModelMesh&) = delete;
    ModelMesh(ModelMesh&& other) noexcept;
    ModelMesh& operator=(ModelMesh&& other) noexcept;
};

// =============================================================================
// ModelMaterial - a glTF material as the loader keeps it (#805)
// =============================================================================

/// How a texture coordinate outside 0..1 samples, per axis (the shader's u_uv_wrap)
enum class UvWrap : int { Clamp = 0, Repeat = 1, Mirror = 2 };

struct ModelMaterial {
    std::string name;                     // "" when the file gives none
    std::shared_ptr<PyTexture> texture;   // baseColorTexture; nullptr = none
    UvWrap wrap_s = UvWrap::Repeat;       // the texture's sampler (glTF default: REPEAT)
    UvWrap wrap_t = UvWrap::Repeat;
};

// =============================================================================
// Model3D - 3D model resource
// =============================================================================

struct GltfReads;   // Model3D.cpp: the bounds of what the glTF loader reads (#842)

class Model3D : public std::enable_shared_from_this<Model3D> {
public:
    // Python integration
    PyObject* self = nullptr;
    uint64_t serial_number = 0;

    Model3D();
    ~Model3D();

    // No copy, allow move
    Model3D(const Model3D&) = delete;
    Model3D& operator=(const Model3D&) = delete;
    Model3D(Model3D&& other) noexcept;
    Model3D& operator=(Model3D&& other) noexcept;

    // =========================================================================
    // Loading
    // =========================================================================

    /// Load model from glTF 2.0 binary file (.glb)
    /// @param path Path to the .glb file
    /// @return Shared pointer to loaded model, or nullptr on failure
    static std::shared_ptr<Model3D> load(const std::string& path);

    /// Get last error message from load()
    static const std::string& getLastError() { return lastError_; }
    /// True when load()'s failure is in the file's content (a ValueError), not in reading it
    static bool lastErrorIsValue() { return lastErrorIsValue_; }

    // =========================================================================
    // Procedural Primitives
    // =========================================================================

    /// Create a unit cube (1x1x1 centered at origin)
    static std::shared_ptr<Model3D> cube(float size = 1.0f, const vec4& color = vec4(1, 1, 1, 1));

    /// Create a flat plane
    /// @param width Size along X axis
    /// @param depth Size along Z axis
    /// @param segments Subdivisions (1 = single quad)
    static std::shared_ptr<Model3D> plane(float width = 1.0f, float depth = 1.0f, int segments = 1,
                                          const vec4& color = vec4(1, 1, 1, 1));

    /// Create a UV sphere
    /// @param radius Sphere radius
    /// @param segments Horizontal segments (longitude)
    /// @param rings Vertical rings (latitude)
    static std::shared_ptr<Model3D> sphere(float radius = 0.5f, int segments = 16, int rings = 12,
                                           const vec4& color = vec4(1, 1, 1, 1));

    /// Capped cylinder, axis +y, centred on the origin, flat-shaded sides (#622).
    /// Requires segments >= 3 and finite radius, height > 0 (the binding checks).
    static std::shared_ptr<Model3D> cylinder(float radius, float height, int segments,
                                             const vec4& color);

    /// Capped cone, apex up (+y), centred on the origin, flat-shaded sides (#622).
    static std::shared_ptr<Model3D> cone(float radius, float height, int segments,
                                         const vec4& color);

    // =========================================================================
    // Building from data (#621)
    // =========================================================================

    /// Geometry for fromFaces(). Faces are convex polygons (3+ corners), fan-triangulated
    /// from their first corner; counter-clockwise seen from outside is the front.
    struct FaceMeshInput {
        std::vector<vec3> vertices;
        std::vector<std::vector<long long>> faces;   // vertex indices, checked by fromFaces
        std::vector<vec4> face_colors;     // empty, one for all faces, or one per face
        std::vector<vec4> vertex_colors;   // empty or one per vertex (not with face_colors)
        std::vector<vec3> normals;         // empty or one per vertex; overrides flat/smooth (not with smooth)
        std::vector<std::vector<vec2>> uvs;  // empty, or per face one (u, v) per corner
        std::vector<bool> unlit;           // empty or one per face
        bool smooth = false;
        // Skinning (#791): empty, or a skeleton (parents before children, at most MAX_BONES)
        // and per vertex 4 joint indices + 4 weights (normalised to sum 1 by fromFaces).
        struct BoneInput {
            std::string name;
            long long parent = -1;
            vec3 t = vec3(0, 0, 0);
            quat r;                         // unit length (the binding normalises)
            vec3 s = vec3(1, 1, 1);
        };
        std::vector<BoneInput> bones;
        std::vector<std::array<uint32_t, 4>> joints;   // empty or one per vertex
        std::vector<vec4> weights;                      // empty or one per vertex
        // Materials (#811): empty, or named materials (a texture or none) and one material
        // index per face. Faces of different materials become different submeshes.
        struct MaterialInput {
            std::string name;
            std::shared_ptr<PyTexture> texture;   // nullptr: the material has none
        };
        std::vector<MaterialInput> materials;
        std::vector<long long> face_materials;          // empty, or one per face
    };

    enum class BuildError { None, Value, Index };

    /// Build a model from vertex/face data. On failure returns nullptr with `kind` and
    /// `message` describing the first offending element (by its index).
    static std::shared_ptr<Model3D> fromFaces(const FaceMeshInput& in, BuildError& kind,
                                              std::string& message);

    // =========================================================================
    // Model Information
    // =========================================================================

    /// Get model name (from file or "primitive")
    const std::string& getName() const { return name_; }
    void setName(const std::string& n) { name_ = n; }

    /// Get total vertex count across all meshes
    int getVertexCount() const;

    /// Get total triangle count across all meshes
    int getTriangleCount() const;

    /// Get axis-aligned bounding box
    /// @return Pair of (min, max) corners
    std::pair<vec3, vec3> getBounds() const { return {bounds_min_, bounds_max_}; }

    /// Check if model has skeletal animation data
    bool hasSkeleton() const { return has_skeleton_; }

    /// True if the rest pose skins every vertex where it was given (rest global x inverse
    /// bind is the identity for every bone): then the unposed model needs no skinning to
    /// draw or bound its rest pose (#791)
    bool restIsBind() const { return rest_is_bind_; }

    /// True if any submesh has meaningful texcoords, i.e. a texture can be drawn (#652)
    bool hasUVs() const;

    /// Texture drawn on the submeshes that have UVs (#652); nullptr = untextured.
    /// The binding refuses a texture for a model without UVs.
    /// This is the override (#805): when set it is drawn on every mesh, in place of the
    /// material textures a glTF file brought; nullptr draws each mesh's material texture.
    std::shared_ptr<PyTexture> getTexture() const { return texture_; }
    void setTexture(std::shared_ptr<PyTexture> tex) { texture_ = std::move(tex); }

    /// Materials by glTF material index (#805); empty for a model not loaded from a file.
    /// Each mesh's material_index names one of them (-1: the glTF default material).
    const std::vector<ModelMaterial>& getMaterials() const { return materials_; }
    /// The material a mesh's material_index names, or nullptr for -1
    const ModelMaterial* materialAt(int index) const {
        return index >= 0 && static_cast<size_t>(index) < materials_.size() ? &materials_[index] : nullptr;
    }

    /// #811: the texture a submesh of `material_index` draws (with UVs): the override when
    /// set, else the material's texture; nullptr = untextured.
    PyTexture* textureFor(int material_index) const {
        if (texture_) return texture_.get();
        const ModelMaterial* mat = materialAt(material_index);
        return mat ? mat->texture.get() : nullptr;
    }
    /// #811: the index of the one material named `name`; -1 if none is, -2 if several are.
    int findMaterial(const std::string& name) const;
    /// #811: (material_index, has_uvs) of every submesh, skinned and static
    std::vector<std::pair<int, bool>> surfaces() const;

    /// Get number of submeshes (regular + skinned)
    size_t getMeshCount() const { return meshes_.size() + skinned_meshes_.size(); }

    // =========================================================================
    // Skeleton & Animation
    // =========================================================================

    /// Get skeleton (may be empty if no skeleton)
    const Skeleton& getSkeleton() const { return skeleton_; }

    /// Get number of bones
    size_t getBoneCount() const { return skeleton_.bones.size(); }

    /// Get animation clips
    const std::vector<AnimationClip>& getAnimationClips() const { return animation_clips_; }

    /// Get animation clip names
    std::vector<std::string> getAnimationClipNames() const {
        std::vector<std::string> names;
        for (const auto& clip : animation_clips_) {
            names.push_back(clip.name);
        }
        return names;
    }

    /// Find animation clip by name (returns nullptr if not found)
    const AnimationClip* findClip(const std::string& name) const {
        for (const auto& clip : animation_clips_) {
            if (clip.name == name) return &clip;
        }
        return nullptr;
    }

    /// Get default bone transforms (rest pose)
    const std::vector<mat4>& getDefaultBoneTransforms() const { return default_bone_transforms_; }

    // =========================================================================
    // Rendering
    // =========================================================================

    /// Render all meshes
    /// @param shader Shader program handle (already bound)
    /// @param model Model transformation matrix
    /// @param view View matrix
    /// @param projection Projection matrix
    /// @param tint Optional per-draw colour multiplied into every vertex colour (nullptr = none)
    /// @param unlit Draw every submesh unlit (Entity3D.unlit, #654); otherwise per submesh
    /// Expects the pass defaults (Viewport3D::beginPass: untextured, lit, identity UV mapping)
    /// and leaves them so: the texture and u_unlit are set per submesh and reset afterwards.
    /// @param cells Sprite cells of this draw (#742, #811): nullptr = every texture whole.
    /// Applies per submesh to the textured ones (those with UVs and a texture in effect); a
    /// cell the submesh's texture does not have (the texture changed after it was checked)
    /// skips that submesh, with a warning once. The mapping is restored to identity afterwards.
    void render(unsigned int shader, const mat4& model, const mat4& view, const mat4& projection,
                const vec4* tint = nullptr, bool unlit = false, const DrawCells* cells = nullptr);

    /// Render with skeletal animation
    /// @param shader Shader program handle (already bound, should be skinned shader)
    /// @param model Model transformation matrix
    /// @param view View matrix
    /// @param projection Projection matrix
    /// @param bone_matrices Final bone matrices (global * inverse_bind)
    /// @param tint Optional per-draw colour multiplied into every vertex colour (nullptr = none)
    void renderSkinned(unsigned int shader, const mat4& model, const mat4& view,
                       const mat4& projection, const std::vector<mat4>& bone_matrices,
                       const vec4* tint = nullptr, bool unlit = false,
                       const DrawCells* cells = nullptr);

    // =========================================================================
    // Python API
    // =========================================================================

    static int init(PyObject* self, PyObject* args, PyObject* kwds);

    /// #430: the one way to hand a Model3D to Python -- the live wrapper if there is
    /// one, else a new `type` instance (default: Model3D) registered under the model's
    /// serial. nullptr input returns None. New reference, or nullptr with an error set.
    static PyObject* pyobject_for(const std::shared_ptr<Model3D>& model,
                                  PyTypeObject* type = nullptr);
    static PyObject* repr(PyObject* self);

    // Class methods (static constructors)
    static PyObject* py_cube(PyObject* cls, PyObject* args, PyObject* kwds);
    static PyObject* py_plane(PyObject* cls, PyObject* args, PyObject* kwds);
    static PyObject* py_sphere(PyObject* cls, PyObject* args, PyObject* kwds);
    static PyObject* py_cylinder(PyObject* cls, PyObject* args, PyObject* kwds);
    static PyObject* py_cone(PyObject* cls, PyObject* args, PyObject* kwds);
    static PyObject* py_from_mesh(PyObject* cls, PyObject* args, PyObject* kwds);

    // Property getters
    static PyObject* get_vertex_count(PyObject* self, void* closure);
    static PyObject* get_triangle_count(PyObject* self, void* closure);
    static PyObject* get_has_skeleton(PyObject* self, void* closure);
    static PyObject* get_bounds(PyObject* self, void* closure);
    static PyObject* get_name(PyObject* self, void* closure);
    static PyObject* get_mesh_count(PyObject* self, void* closure);
    static PyObject* get_bone_count(PyObject* self, void* closure);
    static PyObject* get_animation_clips(PyObject* self, void* closure);
    // Bone introspection (#791)
    static PyObject* get_bone_names(PyObject* self, void* closure);
    static PyObject* get_bone_parents(PyObject* self, void* closure);
    static PyObject* get_bone_rest(PyObject* self, void* closure);
    static PyObject* py_bone_index(PyObject* self, PyObject* arg);
    /// Resolve a bone named or numbered by `key` (str or int) to its index; -1 with a Python
    /// error set (ValueError: no such bone, an ambiguous name, or an index out of range;
    /// TypeError: neither). Shared by bone_index() and Entity3D's bone poses.
    int resolveBone(PyObject* key) const;
    static PyObject* get_texture(PyObject* self, void* closure);
    static int set_texture(PyObject* self, PyObject* value, void* closure);
    static PyObject* get_material_names(PyObject* self, void* closure);
    static PyObject* get_textures(PyObject* self, void* closure);

    static PyMethodDef methods[];
    static PyGetSetDef getsetters[];

private:
    // Model data
    std::string name_;
    std::vector<ModelMesh> meshes_;
    std::vector<SkinnedMesh> skinned_meshes_;  // Skinned meshes with bone weights

    // Bounds
    vec3 bounds_min_ = vec3(0, 0, 0);
    vec3 bounds_max_ = vec3(0, 0, 0);

    // Skeletal animation data
    bool has_skeleton_ = false;
    bool rest_is_bind_ = true;   // see restIsBind(); set by computeRestIsBind()
    void computeRestIsBind();
    Skeleton skeleton_;
    std::vector<AnimationClip> animation_clips_;
    std::vector<mat4> default_bone_transforms_;  // Rest pose local transforms, per skeleton slot

    // Texture for the submeshes with UVs (#652). PyTexture holds no Python references.
    // Since #805 an override: it replaces every mesh's material texture while set.
    std::shared_ptr<PyTexture> texture_;
    // glTF materials by index (#805): name, baseColorTexture and its sampler's wrap
    std::vector<ModelMaterial> materials_;

    // Error handling
    static std::string lastError_;
    static bool lastErrorIsValue_;

    // Helper methods
    /// load(), but for running out of memory, which load() turns into an error
    static std::shared_ptr<Model3D> loadFile(const std::string& path);
    void cleanupGPU();
    void computeBounds(const std::vector<MeshVertex>& vertices);

    /// A mesh holding vertex and index data for upload at its first draw. No GL here: a model
    /// can be built with no display, or on any thread (under mcrfpy.lock()).
    static ModelMesh createMesh(const std::vector<MeshVertex>& vertices,
                                const std::vector<uint32_t>& indices);
    static SkinnedMesh createSkinnedMesh(const std::vector<SkinnedVertex>& vertices,
                                          const std::vector<uint32_t>& indices);

    /// Create the VBO/EBO of every mesh not yet uploaded. Called by render()/renderSkinned(),
    /// i.e. on the render thread inside a viewport draw, where the GL context is current.
    void uploadPending();

    // glTF loading helpers
    // void* to avoid header dependency. bone_of_joint: file joint index -> bone (#798)
    // node_ptrs: the cgltf_node of each Skeleton::nodes entry (#801)
    void loadSkeleton(void* cgltf_data, const std::vector<int>& bone_of_joint,
                      std::vector<const void*>& node_ptrs);
    // False with lastError_ naming the clip and the channel (a ValueError) for a sampler whose
    // keys and values do not fit together (#838) or cannot be read (#842).
    bool loadAnimations(void* cgltf_data, const std::vector<int>& bone_of_joint,
                        const std::vector<const void*>& node_ptrs, GltfReads& reads);
    // #805: materials_ from the file (name, baseColorTexture decoded to a PyTexture, sampler
    // wrap). False with lastError_ naming the file and the material on any failure.
    bool loadMaterials(void* cgltf_data, const std::string& path, const GltfReads& reads);
    // #798: parent-first bone order for a skin's joints (file joint -> bone); false (and
    // lastError_) for a node cycle. Computed once, at load.
    static bool jointOrder(void* cgltf_skin, size_t node_count, std::vector<int>& bone_of_joint);
    static int findJointIndex(void* cgltf_skin, void* node);
};

/// Bulk numeric input (#621, #791): a buffer (float32 verbatim; float64 and integer formats
/// converted by value with finite / range checks; bytes as raw float32), 1-D or 2-D with
/// `columns` columns, or a sequence of `columns`-number sequences. `out` gets the flat values.
/// False with a Python error naming `what` and the offending index.
bool read_float_groups(PyObject* obj, const char* what, int columns, std::vector<float>& out);
/// The same for indices: a buffer of an integer format (uint32 verbatim) or a sequence of ints.
bool read_index_values(PyObject* obj, const char* what, std::vector<uint32_t>& out);

} // namespace mcrf

// =============================================================================
// Python type definition
// =============================================================================

typedef struct PyModel3DObject {
    PyObject_HEAD
    std::shared_ptr<mcrf::Model3D> data;
    PyObject* weakreflist;
} PyModel3DObject;

namespace mcrfpydef {

inline PyTypeObject PyModel3DType = {
    .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
    .tp_name = "mcrfpy.Model3D",
    .tp_basicsize = sizeof(PyModel3DObject),
    .tp_itemsize = 0,
    .tp_dealloc = (destructor)[](PyObject* self)
    {
        PyModel3DObject* obj = (PyModel3DObject*)self;
        PyObject_GC_UnTrack(self);
        if (obj->weakreflist != NULL) {
            PyObject_ClearWeakRefs(self);
        }
        obj->data.reset();
        Py_TYPE(self)->tp_free(self);
    },
    .tp_repr = mcrf::Model3D::repr,
    .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE | Py_TPFLAGS_HAVE_GC,
    .tp_doc = PyDoc_STR(
        "Model3D(path: str = \"\")\n\n"
        "A 3D model resource that can be rendered by Entity3D.\n\n"
        "Args:\n"
        "    path (str, optional): Path to .glb file to load. Omitted or empty creates an empty model (None is not accepted).\n\n"
        "Raises:\n"
        "    ValueError: a skin with more than 64 joints, or a vertex naming a joint the skin lacks,\n"
        "        an animation clip whose keys and values do not fit together, or data the file does not\n"
        "        hold (an accessor past its buffer, too few normals, an index past the vertices); the\n"
        "        message names the part at fault.\n"
        "    RuntimeError: a material texture that cannot be loaded (a missing file, an image that\n"
        "        does not decode, a type other than PNG or JPEG); the message names the material.\n"
        "    RuntimeError: loading a file (or cube/plane/sphere) with no display, or with\n"
        "        OpenGL unavailable: meshes are uploaded to the GPU when built (#585).\n\n"
        "Class Methods:\n"
        "    cube(size: float = 1.0, color: Color | tuple[int, int, int] | tuple[int, int, int, int] | str | None = None) -> Model3D: Create a cube (vertex colour white, or color)\n"
        "    plane(width: float = 1.0, depth: float = 1.0, segments: int = 1, color: Color | tuple[int, int, int] | tuple[int, int, int, int] | str | None = None) -> Model3D: Create a flat plane\n"
        "    sphere(radius: float = 0.5, segments: int = 16, rings: int = 12, color: Color | tuple[int, int, int] | tuple[int, int, int, int] | str | None = None) -> Model3D: Create a UV sphere\n"
        "    cylinder(radius: float = 0.5, height: float = 1.0, segments: int = 12, color: Color | tuple[int, int, int] | tuple[int, int, int, int] | str | None = None) -> Model3D: Capped cylinder, axis +y, centred\n"
        "    cone(radius: float = 0.5, height: float = 1.0, segments: int = 12, color: Color | tuple[int, int, int] | tuple[int, int, int, int] | str | None = None) -> Model3D: Capped cone, apex +y, centred\n"
        "    from_mesh(vertices, faces, *, face_colors=None, vertex_colors=None, uvs=None, smooth=False, unlit=None, texture=None, name='mesh', bones=None, joints=None, weights=None) -> Model3D: Build from vertex/face data, skinned with bones=\n\n"
        "Properties:\n"
        "    name (str, read-only): Model name\n"
        "    vertex_count (int, read-only): Total vertices across all meshes\n"
        "    triangle_count (int, read-only): Total triangles across all meshes\n"
        "    has_skeleton (bool, read-only): Whether model has skeletal animation data\n"
        "    bounds (tuple[tuple[float, float, float], tuple[float, float, float]], read-only): AABB as ((min_x, min_y, min_z), (max_x, max_y, max_z))\n"
        "    mesh_count (int, read-only): Number of submeshes\n"
        "    bone_count (int, read-only): Number of bones in skeleton\n"
        "    animation_clips (list[str], read-only): List of animation clip names\n"
        "    bone_names (tuple[str, ...], read-only): Bone names by index; bone_index(name) finds one\n"
        "    bone_parents (tuple[int, ...], read-only): Parent index per bone, -1 for a root\n"
        "    bone_rest (tuple, read-only): (translation, rotation (x, y, z, w), scale) per bone\n"
        "    texture (Texture | None): Override texture drawn on every face with UVs; None draws the material textures\n"
        "    material_names (tuple[str, ...], read-only): glTF material names by index ('' if unnamed)\n"
        "    textures (tuple[Texture | None, ...], read-only): Each glTF material's base colour texture"
    ),
    .tp_traverse = [](PyObject* self, visitproc visit, void* arg) -> int {
        return 0;
    },
    .tp_clear = [](PyObject* self) -> int {
        return 0;
    },
    .tp_methods = mcrf::Model3D::methods,
    .tp_getset = mcrf::Model3D::getsetters,
    .tp_init = mcrf::Model3D::init,
    .tp_new = [](PyTypeObject* type, PyObject* args, PyObject* kwds) -> PyObject*
    {
        PyModel3DObject* self = (PyModel3DObject*)type->tp_alloc(type, 0);
        if (self) {
            self->data = std::make_shared<mcrf::Model3D>();
            self->weakreflist = nullptr;
        }
        return (PyObject*)self;
    }
};

} // namespace mcrfpydef
