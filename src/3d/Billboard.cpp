// Billboard.cpp - Camera-facing 3D sprite implementation

#include "Billboard.h"
#include "PyWrap.h"
#include "Shader3D.h"
#include "MeshLayer.h"  // For MeshVertex
#include "../platform/GLContext.h"
#include "../PyTexture.h"
#include <cmath>
#include <iostream>

// GL headers based on backend
#if defined(MCRF_SDL2)
    #ifdef __EMSCRIPTEN__
        #include <GLES2/gl2.h>
    #else
        #include <GL/gl.h>
        #include <GL/glext.h>
    #endif
    #define MCRF_HAS_GL 1
#elif !defined(MCRF_HEADLESS)
    #include <glad/glad.h>
    #define MCRF_HAS_GL 1
#endif

namespace mcrf {

// Static members
unsigned int Billboard::sharedVBO_ = 0;
unsigned int Billboard::sharedEBO_ = 0;
bool Billboard::geometryInitialized_ = false;

// =============================================================================
// Constructor / Destructor
// =============================================================================

Billboard::Billboard()
    : texture_()
    , spriteIndex_(0)
    , position_(0, 0, 0)
    , scale_(1.0f)
    , facing_(BillboardFacing::CameraY)
    , theta_(0.0f)
    , phi_(0.0f)
    , opacity_(1.0f)
    , visible_(true)
    , tilesPerRow_(1)
    , tilesPerCol_(1)
{}

Billboard::Billboard(std::shared_ptr<PyTexture> texture, int spriteIndex, const vec3& pos,
                     float scale, BillboardFacing facing)
    : texture_(texture)
    , spriteIndex_(spriteIndex)
    , position_(pos)
    , scale_(scale)
    , facing_(facing)
    , theta_(0.0f)
    , phi_(0.0f)
    , opacity_(1.0f)
    , visible_(true)
    , tilesPerRow_(1)
    , tilesPerCol_(1)
{}

Billboard::~Billboard() {
    // Texture is not owned, don't delete it
    if (serial_number != 0) mcrf::unregister_wrapper(serial_number);
}

PyObject* Billboard::pyobject_for(const std::shared_ptr<Billboard>& billboard) {
    if (!billboard) Py_RETURN_NONE;
    return mcrf::cached_wrapper<PyBillboardObject>(billboard->serial_number,
        &mcrfpydef::PyBillboardType, [&](PyBillboardObject* o) {
            // tp_alloc zero-fills; construct the shared_ptr in place.
            new (&o->data) std::shared_ptr<Billboard>(billboard);
            o->weakreflist = nullptr;
        });
}

// =============================================================================
// Configuration
// =============================================================================

void Billboard::setSpriteSheetLayout(int tilesPerRow, int tilesPerCol) {
    tilesPerRow_ = tilesPerRow > 0 ? tilesPerRow : 1;
    tilesPerCol_ = tilesPerCol > 0 ? tilesPerCol : 1;
}

// =============================================================================
// Static Geometry Management
// =============================================================================

void Billboard::initSharedGeometry() {
#ifdef MCRF_HAS_GL
    if (geometryInitialized_ || !gl::isGLReady()) {
        return;
    }

    // Create a unit quad centered at origin, facing +Z
    // Vertices: position (3) + texcoord (2) + normal (3) + color (4) = 12 floats
    MeshVertex vertices[4] = {
        // Bottom-left
        MeshVertex(vec3(-0.5f, -0.5f, 0.0f), vec2(0, 1), vec3(0, 0, 1), vec4(1, 1, 1, 1)),
        // Bottom-right
        MeshVertex(vec3( 0.5f, -0.5f, 0.0f), vec2(1, 1), vec3(0, 0, 1), vec4(1, 1, 1, 1)),
        // Top-right
        MeshVertex(vec3( 0.5f,  0.5f, 0.0f), vec2(1, 0), vec3(0, 0, 1), vec4(1, 1, 1, 1)),
        // Top-left
        MeshVertex(vec3(-0.5f,  0.5f, 0.0f), vec2(0, 0), vec3(0, 0, 1), vec4(1, 1, 1, 1)),
    };

    unsigned short indices[6] = {
        0, 1, 2,  // First triangle
        2, 3, 0   // Second triangle
    };

    glGenBuffers(1, &sharedVBO_);
    glBindBuffer(GL_ARRAY_BUFFER, sharedVBO_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    glGenBuffers(1, &sharedEBO_);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, sharedEBO_);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(indices), indices, GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);

    geometryInitialized_ = true;
#endif
}

void Billboard::cleanupSharedGeometry() {
#ifdef MCRF_HAS_GL
    if (sharedVBO_ != 0 && gl::isGLReady()) {
        glDeleteBuffers(1, &sharedVBO_);
        sharedVBO_ = 0;
    }
    if (sharedEBO_ != 0 && gl::isGLReady()) {
        glDeleteBuffers(1, &sharedEBO_);
        sharedEBO_ = 0;
    }
    geometryInitialized_ = false;
#endif
}

// =============================================================================
// Rendering
// =============================================================================

mat4 Billboard::computeModelMatrix(const vec3& cameraPos, const mat4& view) {
    mat4 model = mat4::identity();

    // First translate to world position
    model = model * mat4::translate(position_);

    // Apply rotation based on facing mode
    switch (facing_) {
        case BillboardFacing::Camera: {
            // Full rotation to face camera
            // Extract camera right and up vectors from view matrix
            vec3 right(view.m[0], view.m[4], view.m[8]);
            vec3 up(view.m[1], view.m[5], view.m[9]);

            // Build rotation matrix that makes the quad face the camera
            // The quad is initially facing +Z, we need to rotate it
            mat4 rotation;
            rotation.m[0] = right.x;   rotation.m[4] = up.x;   rotation.m[8]  = -view.m[2];  rotation.m[12] = 0;
            rotation.m[1] = right.y;   rotation.m[5] = up.y;   rotation.m[9]  = -view.m[6];  rotation.m[13] = 0;
            rotation.m[2] = right.z;   rotation.m[6] = up.z;   rotation.m[10] = -view.m[10]; rotation.m[14] = 0;
            rotation.m[3] = 0;         rotation.m[7] = 0;      rotation.m[11] = 0;           rotation.m[15] = 1;

            model = model * rotation;
            break;
        }

        case BillboardFacing::CameraY: {
            // Only Y-axis rotation to face camera (stays upright)
            vec3 toCamera(cameraPos.x - position_.x, 0, cameraPos.z - position_.z);
            float length = std::sqrt(toCamera.x * toCamera.x + toCamera.z * toCamera.z);
            if (length > 0.001f) {
                float angle = std::atan2(toCamera.x, toCamera.z);
                model = model * mat4::rotateY(angle);
            }
            break;
        }

        case BillboardFacing::Fixed: {
            // Use theta (Y rotation) and phi (X tilt)
            model = model * mat4::rotateY(radians(theta_));
            model = model * mat4::rotateX(radians(phi_));
            break;
        }
    }

    // Apply scale
    model = model * mat4::scale(vec3(scale_, scale_, scale_));

    return model;
}

void Billboard::render(unsigned int shader, const mat4& view, const mat4& projection,
                       const vec3& cameraPos) {
#ifdef MCRF_HAS_GL
    if (!visible_ || !gl::isGLReady()) {
        return;
    }

    // Initialize shared geometry if needed
    if (!geometryInitialized_) {
        initSharedGeometry();
    }

    if (sharedVBO_ == 0 || sharedEBO_ == 0) {
        return;
    }

    // Compute model matrix
    mat4 model = computeModelMatrix(cameraPos, view);

    // Set model matrix uniform
    setModelUniforms(shader, model);

    // Opacity scales alpha (#614) through the per-draw tint (#609); the billboard pass blends.
    // Switched back off after the draw.
    int tintOnLoc = glGetUniformLocation(shader, "u_tint_on");
    int tintLoc = glGetUniformLocation(shader, "u_tint");
    glUniform1f(tintOnLoc, 1.0f);
    glUniform4f(tintLoc, 1.0f, 1.0f, 1.0f, opacity_);

    // Handle texture. Every draw sets the full texture state it depends on (#582, #608):
    // u_has_texture, the sprite cell's UV mapping and its sampling clamp.
    const sf::Texture* sfTexture = texture_ ? texture_->getSFMLTexture() : nullptr;
    bool hasTexture = (sfTexture != nullptr);
    int hasTexLoc = glGetUniformLocation(shader, "u_has_texture");
    int uvOffsetLoc = glGetUniformLocation(shader, "u_uv_offset");
    int uvScaleLoc = glGetUniformLocation(shader, "u_uv_scale");
    int uvClampLoc = glGetUniformLocation(shader, "u_uv_clamp");
    glUniform1i(hasTexLoc, hasTexture ? 1 : 0);

    if (hasTexture) {
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, sfTexture->getNativeHandle());

        // Use PyTexture's sprite sheet configuration
        int sheetW = texture_->sprite_width > 0 ? texture_->sprite_width : 1;
        int sheetH = texture_->sprite_height > 0 ? texture_->sprite_height : 1;
        mcrf::Vector2u texSize = sfTexture->getSize();
        int tilesPerRow = texSize.x / sheetW;
        int tilesPerCol = texSize.y / sheetH;
        if (tilesPerRow < 1) tilesPerRow = 1;
        if (tilesPerCol < 1) tilesPerCol = 1;

        // Calculate sprite UV offset
        float tileU = 1.0f / tilesPerRow;
        float tileV = 1.0f / tilesPerCol;
        int tileX = spriteIndex_ % tilesPerRow;
        int tileY = spriteIndex_ / tilesPerRow;
        float u0 = tileX * tileU;
        float v0 = tileY * tileV;

        // The quad's UVs (0..1) map onto the cell; sampling is clamped to the centres of the
        // cell's edge texels, so a fragment on the cell border never reads its neighbour.
        float halfTexelU = 0.5f / static_cast<float>(texSize.x);
        float halfTexelV = 0.5f / static_cast<float>(texSize.y);
        glUniform2f(uvOffsetLoc, u0, v0);
        glUniform2f(uvScaleLoc, tileU, tileV);
        glUniform4f(uvClampLoc, u0 + halfTexelU, v0 + halfTexelV,
                    u0 + tileU - halfTexelU, v0 + tileV - halfTexelV);
    } else {
        glUniform2f(uvOffsetLoc, 0.0f, 0.0f);
        glUniform2f(uvScaleLoc, 1.0f, 1.0f);
        glUniform4f(uvClampLoc, 0.0f, 0.0f, 1.0f, 1.0f);
    }

    // Bind VBO
    glBindBuffer(GL_ARRAY_BUFFER, sharedVBO_);

    // Set up vertex attributes
    int stride = sizeof(MeshVertex);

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

    // Bind EBO and draw
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, sharedEBO_);
    glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, 0);
    glUniform1f(tintOnLoc, 0.0f);

    // Cleanup
    glDisableVertexAttribArray(Shader3D::ATTRIB_POSITION);
    glDisableVertexAttribArray(Shader3D::ATTRIB_TEXCOORD);
    glDisableVertexAttribArray(Shader3D::ATTRIB_NORMAL);
    glDisableVertexAttribArray(Shader3D::ATTRIB_COLOR);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);

    // Unbind texture and leave the untextured defaults for whatever draws next
    if (hasTexture) {
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    glUniform1i(hasTexLoc, 0);
    glUniform2f(uvOffsetLoc, 0.0f, 0.0f);
    glUniform2f(uvScaleLoc, 1.0f, 1.0f);
    glUniform4f(uvClampLoc, 0.0f, 0.0f, 1.0f, 1.0f);
#endif
}

// =============================================================================
// Python API
// =============================================================================

namespace {
// sprite_index names a cell of the texture's sheet: 0 <= index < texture.sprite_count. With no
// texture (an untextured quad) only the lower bound applies. Checked wherever either side
// changes: the constructor, sprite_index, texture. IndexError, as for a list.
bool checkSpriteIndex(long index, const std::shared_ptr<PyTexture>& tex) {
    if (index < 0) {
        PyErr_Format(PyExc_IndexError, "sprite_index must be >= 0, got %ld", index);
        return false;
    }
    if (tex && tex->getSpriteCount() <= 0) {
        PyErr_Format(PyExc_IndexError, "sprite_index %ld is out of range: the texture has no sprites "
                     "(did it load?)", index);
        return false;
    }
    if (tex && index >= tex->getSpriteCount()) {
        PyErr_Format(PyExc_IndexError,
                     "sprite_index %ld is out of range: the texture has %d sprites (0..%d)",
                     index, tex->getSpriteCount(), tex->getSpriteCount() - 1);
        return false;
    }
    return true;
}

// scale: finite and > 0 (#609).
bool checkScale(float s) {
    if (!(s > 0.0f) || !std::isfinite(s)) {
        PyErr_Format(PyExc_ValueError, "scale must be finite and > 0, got %R",
                     mcrf::PyRef(PyFloat_FromDouble(s)).get());
        return false;
    }
    return true;
}

// pos: an (x, y, z) tuple of finite numbers.
bool parsePos(PyObject* value, vec3& out) {
    if (!PyTuple_Check(value) || PyTuple_Size(value) != 3) {
        PyErr_SetString(PyExc_TypeError, "pos must be a tuple of (x, y, z)");
        return false;
    }
    float c[3];
    for (int i = 0; i < 3; i++)
        if (!mcrf::to_float(PyTuple_GetItem(value, i), c[i], "pos")) return false;
    out = vec3(c[0], c[1], c[2]);
    return true;
}
}  // namespace

PyGetSetDef Billboard::getsetters[] = {
    {"texture", Billboard::get_texture, Billboard::set_texture,
     "Sprite sheet texture (Texture | None)", NULL},
    {"sprite_index", Billboard::get_sprite_index, Billboard::set_sprite_index,
     "Index into the texture's sprite sheet (int, 0 <= index < texture.sprite_count; "
     "IndexError otherwise, also when a texture assignment would leave it out of range)", NULL},
    {"pos", Billboard::get_pos, Billboard::set_pos,
     "World position (tuple[float, float, float]) as (x, y, z); finite numbers", NULL},
    {"scale", Billboard::get_scale, Billboard::set_scale,
     "Uniform scale factor (float, finite and > 0)", NULL},
    {"facing", Billboard::get_facing, Billboard::set_facing,
     "Facing mode: 'camera', 'camera_y', or 'fixed' (str)", NULL},
    {"theta", Billboard::get_theta, Billboard::set_theta,
     "Horizontal rotation for 'fixed' mode in degrees (float)", NULL},
    {"phi", Billboard::get_phi, Billboard::set_phi,
     "Vertical tilt for 'fixed' mode in degrees (float)", NULL},
    {"opacity", Billboard::get_opacity, Billboard::set_opacity,
     "Opacity (float) from 0.0 (transparent) to 1.0 (opaque). Must be finite; clamped to the range, like a 2D drawable's.", NULL},
    {"visible", Billboard::get_visible, Billboard::set_visible,
     "Visibility state (bool)", NULL},
    {NULL}
};

int Billboard::init(PyObject* self, PyObject* args, PyObject* kwds) {
    PyBillboardObject* selfObj = (PyBillboardObject*)self;

    static const char* kwlist[] = {"texture", "sprite_index", "pos", "scale", "facing", "opacity", "visible", NULL};

    PyObject* textureObj = nullptr;
    long spriteIndex = 0;
    PyObject* posObj = nullptr;
    float scale = 1.0f;
    const char* facingStr = "camera_y";
    float opacity = 1.0f;
    int visible = 1;  // Default to True

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|OlOfsfp", const_cast<char**>(kwlist),
                                     &textureObj, &spriteIndex, &posObj, &scale, &facingStr, &opacity, &visible)) {
        return -1;
    }

    // Handle texture
    std::shared_ptr<PyTexture> tex;
    if (textureObj && textureObj != Py_None) {
        PyTypeObject* textureType = &mcrfpydef::PyTextureType;
        if (PyObject_TypeCheck(textureObj, (PyTypeObject*)textureType)) {
            tex = ((PyTextureObject*)textureObj)->data;
        } else {
            PyErr_SetString(PyExc_TypeError, "texture must be a Texture object or None");
            return -1;
        }
    }
    if (!checkSpriteIndex(spriteIndex, tex)) return -1;
    if (!checkScale(scale)) return -1;
    if (!std::isfinite(opacity)) {
        PyErr_SetString(PyExc_ValueError, "opacity must be finite");
        return -1;
    }
    vec3 pos(0.0f, 0.0f, 0.0f);
    if (posObj && posObj != Py_None && !parsePos(posObj, pos)) return -1;

    if (tex) selfObj->data->setTexture(tex);
    selfObj->data->setSpriteIndex(static_cast<int>(spriteIndex));
    selfObj->data->setScale(scale);
    selfObj->data->setPosition(pos);

    // Handle facing mode
    std::string facing(facingStr);
    if (facing == "camera") {
        selfObj->data->setFacing(BillboardFacing::Camera);
    } else if (facing == "camera_y") {
        selfObj->data->setFacing(BillboardFacing::CameraY);
    } else if (facing == "fixed") {
        selfObj->data->setFacing(BillboardFacing::Fixed);
    } else {
        PyErr_SetString(PyExc_ValueError, "facing must be 'camera', 'camera_y', or 'fixed'");
        return -1;
    }

    // Apply opacity and visibility
    selfObj->data->setOpacity(opacity);
    selfObj->data->setVisible(visible != 0);

    // #430: the billboard the user built comes back as this very object
    if (mcrf::register_wrapper(selfObj->data->serial_number, self) < 0) return -1;

    return 0;
}

PyObject* Billboard::repr(PyObject* self) {
    PyBillboardObject* obj = (PyBillboardObject*)self;
    if (!obj->data) {
        return PyUnicode_FromString("<Billboard (invalid)>");
    }

    vec3 pos = obj->data->getPosition();
    const char* facingStr = "unknown";
    switch (obj->data->getFacing()) {
        case BillboardFacing::Camera: facingStr = "camera"; break;
        case BillboardFacing::CameraY: facingStr = "camera_y"; break;
        case BillboardFacing::Fixed: facingStr = "fixed"; break;
    }

    // PyUnicode_FromFormat doesn't support %f, so use snprintf
    char buffer[256];
    snprintf(buffer, sizeof(buffer), "<Billboard pos=(%.2f, %.2f, %.2f) scale=%.2f facing='%s'>",
             pos.x, pos.y, pos.z, obj->data->getScale(), facingStr);
    return PyUnicode_FromString(buffer);
}

// Property implementations
PyObject* Billboard::get_texture(PyObject* self, void* closure) {
    PyBillboardObject* obj = (PyBillboardObject*)self;
    std::shared_ptr<PyTexture> tex = obj->data->getTexture();
    if (!tex) {
        Py_RETURN_NONE;
    }
    // Return the PyTexture's Python object
    return tex->pyObject();
}

int Billboard::set_texture(PyObject* self, PyObject* value, void* closure) {
    PyBillboardObject* obj = (PyBillboardObject*)self;
    if (value == Py_None) {
        obj->data->setTexture(nullptr);
        return 0;
    }
    PyTypeObject* textureType = &mcrfpydef::PyTextureType;
    if (PyObject_TypeCheck(value, (PyTypeObject*)textureType)) {
        PyTextureObject* texPy = (PyTextureObject*)value;
        if (texPy->data) {
            // The current sprite_index must name a cell of the new sheet; nothing changes if not
            if (!checkSpriteIndex(obj->data->getSpriteIndex(), texPy->data)) return -1;
            obj->data->setTexture(texPy->data);
            return 0;
        }
    }
    PyErr_SetString(PyExc_TypeError, "texture must be a Texture object or None");
    return -1;
}

PyObject* Billboard::get_sprite_index(PyObject* self, void* closure) {
    PyBillboardObject* obj = (PyBillboardObject*)self;
    return PyLong_FromLong(obj->data->getSpriteIndex());
}

int Billboard::set_sprite_index(PyObject* self, PyObject* value, void* closure) {
    PyBillboardObject* obj = (PyBillboardObject*)self;
    if (!PyLong_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "sprite_index must be an integer");
        return -1;
    }
    const long index = PyLong_AsLong(value);
    if (index == -1 && PyErr_Occurred()) return -1;
    if (!checkSpriteIndex(index, obj->data->getTexture())) return -1;
    obj->data->setSpriteIndex(static_cast<int>(index));
    return 0;
}

PyObject* Billboard::get_pos(PyObject* self, void* closure) {
    PyBillboardObject* obj = (PyBillboardObject*)self;
    vec3 pos = obj->data->getPosition();
    return Py_BuildValue("(fff)", pos.x, pos.y, pos.z);
}

int Billboard::set_pos(PyObject* self, PyObject* value, void* closure) {
    PyBillboardObject* obj = (PyBillboardObject*)self;
    vec3 pos;
    if (!parsePos(value, pos)) return -1;
    obj->data->setPosition(pos);
    return 0;
}

PyObject* Billboard::get_scale(PyObject* self, void* closure) {
    PyBillboardObject* obj = (PyBillboardObject*)self;
    return PyFloat_FromDouble(obj->data->getScale());
}

int Billboard::set_scale(PyObject* self, PyObject* value, void* closure) {
    PyBillboardObject* obj = (PyBillboardObject*)self;
    float scale;
    if (!mcrf::to_float(value, scale, "scale", /*check_finite=*/false)) return -1;
    if (!checkScale(scale)) return -1;
    obj->data->setScale(scale);
    return 0;
}

PyObject* Billboard::get_facing(PyObject* self, void* closure) {
    PyBillboardObject* obj = (PyBillboardObject*)self;
    switch (obj->data->getFacing()) {
        case BillboardFacing::Camera: return PyUnicode_FromString("camera");
        case BillboardFacing::CameraY: return PyUnicode_FromString("camera_y");
        case BillboardFacing::Fixed: return PyUnicode_FromString("fixed");
    }
    return PyUnicode_FromString("unknown");
}

int Billboard::set_facing(PyObject* self, PyObject* value, void* closure) {
    PyBillboardObject* obj = (PyBillboardObject*)self;
    if (!PyUnicode_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "facing must be a string");
        return -1;
    }
    const char* str = PyUnicode_AsUTF8(value);
    std::string facing(str);
    if (facing == "camera") {
        obj->data->setFacing(BillboardFacing::Camera);
    } else if (facing == "camera_y") {
        obj->data->setFacing(BillboardFacing::CameraY);
    } else if (facing == "fixed") {
        obj->data->setFacing(BillboardFacing::Fixed);
    } else {
        PyErr_SetString(PyExc_ValueError, "facing must be 'camera', 'camera_y', or 'fixed'");
        return -1;
    }
    return 0;
}

PyObject* Billboard::get_theta(PyObject* self, void* closure) {
    PyBillboardObject* obj = (PyBillboardObject*)self;
    return PyFloat_FromDouble(obj->data->getTheta());
}

int Billboard::set_theta(PyObject* self, PyObject* value, void* closure) {
    PyBillboardObject* obj = (PyBillboardObject*)self;
    float theta;
    if (!mcrf::to_float(value, theta, "theta")) return -1;
    obj->data->setTheta(theta);
    return 0;
}

PyObject* Billboard::get_phi(PyObject* self, void* closure) {
    PyBillboardObject* obj = (PyBillboardObject*)self;
    return PyFloat_FromDouble(obj->data->getPhi());
}

int Billboard::set_phi(PyObject* self, PyObject* value, void* closure) {
    PyBillboardObject* obj = (PyBillboardObject*)self;
    float phi;
    if (!mcrf::to_float(value, phi, "phi")) return -1;
    obj->data->setPhi(phi);
    return 0;
}

PyObject* Billboard::get_opacity(PyObject* self, void* closure) {
    PyBillboardObject* obj = (PyBillboardObject*)self;
    return PyFloat_FromDouble(obj->data->getOpacity());
}

int Billboard::set_opacity(PyObject* self, PyObject* value, void* closure) {
    PyBillboardObject* obj = (PyBillboardObject*)self;
    // As for a 2D drawable's opacity: finite, clamped to [0, 1]
    float opacity;
    if (!mcrf::to_float(value, opacity, "opacity")) return -1;
    obj->data->setOpacity(opacity);
    return 0;
}

PyObject* Billboard::get_visible(PyObject* self, void* closure) {
    PyBillboardObject* obj = (PyBillboardObject*)self;
    return PyBool_FromLong(obj->data->isVisible());
}

int Billboard::set_visible(PyObject* self, PyObject* value, void* closure) {
    PyBillboardObject* obj = (PyBillboardObject*)self;
    if (!PyBool_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "visible must be a boolean");
        return -1;
    }
    obj->data->setVisible(value == Py_True);
    return 0;
}

} // namespace mcrf
