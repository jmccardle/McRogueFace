// Shader3D.cpp - Shader management implementation

#include "Shader3D.h"
#include "../platform/GLContext.h"
#include <cmath>

#include "GL.h"   // the GL header, and MCRF_HAS_GL (#731)

namespace mcrf {

// ======================================================================// Embedded Shader Sources
// ======================================================================
namespace shaders {

// One source per program (#731), the common subset of GLSL 3.30 and GLSL ES 3.00. Shader3D
// puts the version line (and, for GLES, the default precision) in front at compile time:
// see versionHeader().

const char* PS1_VERTEX = R"(
uniform mat4 u_model;
uniform mat4 u_view;
uniform mat4 u_projection;
uniform vec2 u_resolution;
uniform bool u_enable_snap;
uniform float u_fog_start;
uniform float u_fog_end;
uniform vec3 u_light_dir;    // direction the light travels, unit length (#586)
uniform vec3 u_light_color;  // directional light colour (#586)
uniform vec3 u_ambient;
uniform float u_tint_on;   // 1.0: multiply u_tint into the vertex colour (per-instance tint, #609)
uniform vec4 u_tint;
// Inverse-transpose of u_model's upper 3x3, computed on the CPU (setModelUniforms): correct
// normals under non-uniform scale.
uniform mat3 u_normal_matrix;
// 1.0: fog on (enable_fog). 0.0: no fog contribution at any distance.
uniform float u_fog_on;
// 1.0: billboard shading -- ambient + light colour, no directional term, so the result does
// not depend on where the camera is.
uniform float u_unlit;
// 1.0: PS1 affine (screen-linear) texture mapping. 0.0: perspective-correct.
uniform float u_affine;

in vec3 a_position;
in vec2 a_texcoord;
in vec3 a_normal;
in vec4 a_color;

out vec4 v_color;
out vec2 v_texcoord;   // the mesh's texture coordinate (before the cell mapping) times v_w
out float v_w;         // affine: clip w; otherwise 1
out float v_fog;

void main() {
    vec4 worldPos = u_model * vec4(a_position, 1.0);
    vec4 viewPos = u_view * worldPos;
    vec4 clipPos = u_projection * viewPos;

    if (u_enable_snap) {
        vec4 ndc = clipPos;
        ndc.xyz /= ndc.w;
        vec2 grid = u_resolution * 0.5;
        ndc.xy = floor(ndc.xy * grid + 0.5) / grid;
        ndc.xyz *= clipPos.w;
        clipPos = ndc;
    }

    gl_Position = clipPos;

    vec3 worldNormal = normalize(u_normal_matrix * a_normal);
    float diffuse = max(dot(worldNormal, -u_light_dir), 0.0);
    vec3 lighting = u_unlit > 0.5 ? clamp(u_ambient + u_light_color, 0.0, 1.0)
                                  : u_ambient + u_light_color * diffuse;
    v_color = vec4(a_color.rgb * lighting, a_color.a);
    if (u_tint_on > 0.5) v_color *= u_tint;

    // Affine (PS1): interpolate uv*w and w (perspective-correct, as every varying is) and
    // divide per fragment, which is screen-linear. GLSL ES 3.00 has no noperspective, so this
    // is how every platform does it (#731). Otherwise weight 1, and the fragment shader uses
    // v_texcoord as it is.
    float uvWeight = u_affine > 0.5 ? clipPos.w : 1.0;
    v_texcoord = a_texcoord * uvWeight;
    v_w = uvWeight;

    float depth = -viewPos.z;
    v_fog = u_fog_on * clamp((depth - u_fog_start) / (u_fog_end - u_fog_start), 0.0, 1.0);
}
)";

const char* PS1_FRAGMENT = R"(
uniform sampler2D u_texture;
uniform bool u_has_texture;
// Texture-space rect (min.xy, max.xy) a draw may sample (#582): a billboard sets its sprite
// cell inset by half a texel, so neither nearest nor linear filtering reaches a neighbouring
// cell. Default (0,0,1,1) = whole texture.
uniform vec4 u_uv_clamp;
// How a texture coordinate outside 0..1 samples, per axis (#805, a glTF sampler's wrapS/wrapT):
// 0 clamp (the default, and every draw but a glTF material's), 1 repeat, 2 mirrored repeat.
// Applied to the mesh's own coordinate, before the cell mapping and u_uv_clamp. Done here, not with GL wrap state, because every engine texture
// is CLAMP_TO_EDGE and one texture may be drawn with different wraps.
uniform vec2 u_uv_wrap;
// Sprite-cell mapping (#582, #742, #811): the wrapped texture coordinate is mapped to
// u_uv_offset + uv * u_uv_scale, then clamped to u_uv_clamp. Mapped here, after the wrap, so a
// REPEAT material repeats within its cell rather than across the atlas. Identity (0,0)/(1,1)
// is set at link time and at the start of every Viewport3D pass.
uniform vec2 u_uv_offset;
uniform vec2 u_uv_scale;
uniform bool u_enable_dither;
uniform vec3 u_fog_color;
uniform float u_affine;

in vec4 v_color;
in vec2 v_texcoord;
in float v_w;
in float v_fog;

out vec4 fragColor;

const int bayerMatrix[16] = int[16](0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5);

float getBayerValue(vec2 fragCoord) {
    int x = int(mod(fragCoord.x, 4.0));
    int y = int(mod(fragCoord.y, 4.0));
    return float(bayerMatrix[y * 4 + x]) / 16.0;
}

vec3 quantize15bit(vec3 color) {
    return floor(color * 31.0 + 0.5) / 31.0;
}

void main() {
    vec4 color;
    if (u_has_texture) {
        vec2 uv = u_affine > 0.5 ? v_texcoord / v_w : v_texcoord;
        vec2 rep = fract(uv);
        vec2 mir = 1.0 - abs(mod(uv, 2.0) - 1.0);
        uv = mix(uv, mix(rep, mir, step(1.5, u_uv_wrap)), step(0.5, u_uv_wrap));
        uv = u_uv_offset + uv * u_uv_scale;
        vec4 texColor = texture(u_texture, clamp(uv, u_uv_clamp.xy, u_uv_clamp.zw));
        if (texColor.a < 0.5) discard;
        color = texColor * v_color;
    } else {
        color = v_color;
    }

    if (u_enable_dither) {
        float threshold = getBayerValue(gl_FragCoord.xy);
        vec3 dithered = color.rgb + (threshold - 0.5) / 31.0;
        color.rgb = quantize15bit(dithered);
    } else {
        color.rgb = quantize15bit(color.rgb);
    }

    color.rgb = mix(color.rgb, u_fog_color, v_fog);
    // The viewport's framebuffer holds premultiplied colour (see Viewport3D::blitToScreen)
    fragColor = vec4(color.rgb * color.a, color.a);
}
)";

// =============================================================================
// Skinned vertex shader (skeletal animation); PS1_FRAGMENT is its fragment shader
// =============================================================================
const char* PS1_SKINNED_VERTEX = R"(
uniform mat4 u_model;
uniform mat4 u_view;
uniform mat4 u_projection;
uniform mat4 u_bones[)" MCRF_STR(MCRF_MAX_BONES) R"(];
uniform vec2 u_resolution;
uniform bool u_enable_snap;
uniform float u_fog_start;
uniform float u_fog_end;
uniform vec3 u_light_dir;    // direction the light travels, unit length (#586)
uniform vec3 u_light_color;  // directional light colour (#586)
uniform vec3 u_ambient;
uniform float u_tint_on;   // 1.0: multiply u_tint into the vertex colour (Entity3D.color, #614)
uniform vec4 u_tint;
// Inverse-transpose of u_model's upper 3x3, computed on the CPU (setModelUniforms): correct
// normals under non-uniform scale.
uniform mat3 u_normal_matrix;
// 1.0: fog on (enable_fog). 0.0: no fog contribution at any distance.
uniform float u_fog_on;
// 1.0: billboard shading -- ambient + light colour, no directional term, so the result does
// not depend on where the camera is.
uniform float u_unlit;
// 1.0: PS1 affine (screen-linear) texture mapping. 0.0: perspective-correct.
uniform float u_affine;

in vec3 a_position;
in vec2 a_texcoord;
in vec3 a_normal;
in vec4 a_color;
in vec4 a_bone_ids;      // bone indices, as floats
in vec4 a_bone_weights;

out vec4 v_color;
out vec2 v_texcoord;   // the mesh's texture coordinate (before the cell mapping) times v_w
out float v_w;         // affine: clip w; otherwise 1
out float v_fog;

void main() {
    ivec4 bone_ids = ivec4(a_bone_ids);

    mat4 skin_matrix =
        u_bones[bone_ids.x] * a_bone_weights.x +
        u_bones[bone_ids.y] * a_bone_weights.y +
        u_bones[bone_ids.z] * a_bone_weights.z +
        u_bones[bone_ids.w] * a_bone_weights.w;

    vec4 skinned_pos = skin_matrix * vec4(a_position, 1.0);
    vec3 skinned_normal = mat3(skin_matrix) * a_normal;

    vec4 worldPos = u_model * skinned_pos;
    vec4 viewPos = u_view * worldPos;
    vec4 clipPos = u_projection * viewPos;

    if (u_enable_snap) {
        vec4 ndc = clipPos;
        ndc.xyz /= ndc.w;
        vec2 grid = u_resolution * 0.5;
        ndc.xy = floor(ndc.xy * grid + 0.5) / grid;
        ndc.xyz *= clipPos.w;
        clipPos = ndc;
    }

    gl_Position = clipPos;

    vec3 worldNormal = normalize(u_normal_matrix * skinned_normal);
    float diffuse = max(dot(worldNormal, -u_light_dir), 0.0);
    vec3 lighting = u_unlit > 0.5 ? clamp(u_ambient + u_light_color, 0.0, 1.0)
                                  : u_ambient + u_light_color * diffuse;
    v_color = vec4(a_color.rgb * lighting, a_color.a);
    if (u_tint_on > 0.5) v_color *= u_tint;

    // Affine as in PS1_VERTEX (the sprite-cell mapping is PS1_FRAGMENT's)
    float uvWeight = u_affine > 0.5 ? clipPos.w : 1.0;
    v_texcoord = a_texcoord * uvWeight;
    v_w = uvWeight;

    float depth = -viewPos.z;
    v_fog = u_fog_on * clamp((depth - u_fog_start) / (u_fog_end - u_fog_start), 0.0, 1.0);
}
)";

} // namespace shaders

void setModelUniforms(unsigned int program, const mat4& model) {
#ifdef MCRF_HAS_GL
    // Upper 3x3, column-major: a(c, r)
    auto a = [&](int c, int r) { return static_cast<double>(model.at(c, r)); };
    // Cofactor matrix C (C(c,r) = cofactor of element (c,r)); inverse-transpose = C / det.
    double cof[3][3];
    for (int c = 0; c < 3; c++) {
        for (int r = 0; r < 3; r++) {
            int c1 = (c + 1) % 3, c2 = (c + 2) % 3, r1 = (r + 1) % 3, r2 = (r + 2) % 3;
            cof[c][r] = a(c1, r1) * a(c2, r2) - a(c1, r2) * a(c2, r1);
        }
    }
    double det = a(0, 0) * cof[0][0] + a(0, 1) * cof[0][1] + a(0, 2) * cof[0][2];
    // A singular model (a zero scale) has no normal matrix; its geometry is flat or a point,
    // so any direction will do. Scale setters reject zero, so only a degenerate rotation
    // matrix supplied some other way gets here.
    double inv = (det != 0.0 && std::isfinite(det)) ? 1.0 / det : 1.0;
    float nm[9];
    for (int c = 0; c < 3; c++)
        for (int r = 0; r < 3; r++)
            nm[c * 3 + r] = static_cast<float>(cof[c][r] * inv);

    int modelLoc = glGetUniformLocation(program, "u_model");
    if (modelLoc >= 0) glUniformMatrix4fv(modelLoc, 1, GL_FALSE, model.data());
    int normalLoc = glGetUniformLocation(program, "u_normal_matrix");
    if (normalLoc >= 0) glUniformMatrix3fv(normalLoc, 1, GL_FALSE, nm);
#else
    (void)program; (void)model;
#endif
}

// ======================================================================// Shader3D Implementation
// ======================================================================
Shader3D::Shader3D() = default;

Shader3D::~Shader3D() {
    if (program_ != 0) {
        gl::deleteProgram(program_);
    }
}

// The lines in front of every 3D shader source (#731): GLSL 3.30 core on desktop GL, GLSL ES
// 3.00 with a default float precision on GLES (WebGL 2, or a GLES 3.0 context on desktop).
static const char* versionHeader() {
    return gl::isGLES() ? "#version 300 es\nprecision highp float;\nprecision highp sampler2D;\n" : "#version 330 core\n";
}

bool Shader3D::loadPS1Shaders() {
    return load(shaders::PS1_VERTEX, shaders::PS1_FRAGMENT);
}

bool Shader3D::loadPS1SkinnedShaders() {
    return load(shaders::PS1_SKINNED_VERTEX, shaders::PS1_FRAGMENT);
}

bool Shader3D::load(const char* vertexSource, const char* fragmentSource) {
#ifdef MCRF_HAS_GL
    if (!gl::isGLReady()) {
        return false;
    }

    const std::string header = versionHeader();
    unsigned int vertShader = gl::compileShader(GL_VERTEX_SHADER, (header + vertexSource).c_str());
    if (vertShader == 0) {
        return false;
    }
    unsigned int fragShader = gl::compileShader(GL_FRAGMENT_SHADER, (header + fragmentSource).c_str());
    if (fragShader == 0) {
        glDeleteShader(vertShader);
        return false;
    }

    // Link program
    program_ = gl::linkProgram(vertShader, fragShader);

    // Clean up individual shaders (they're now part of the program)
    glDeleteShader(vertShader);
    glDeleteShader(fragShader);

    if (program_ == 0) {
        return false;
    }

    // Bind standard attribute locations
    glBindAttribLocation(program_, ATTRIB_POSITION, "a_position");
    glBindAttribLocation(program_, ATTRIB_TEXCOORD, "a_texcoord");
    glBindAttribLocation(program_, ATTRIB_NORMAL, "a_normal");
    glBindAttribLocation(program_, ATTRIB_COLOR, "a_color");
    // Names a program does not declare are ignored: only the skinned shader has these.
    glBindAttribLocation(program_, ATTRIB_BONE_IDS, "a_bone_ids");
    glBindAttribLocation(program_, ATTRIB_BONE_WEIGHTS, "a_bone_weights");

    // Re-link after binding attributes
    glLinkProgram(program_);

    uniformCache_.clear();

    // Uniforms start at zero after a link. A zero u_uv_scale / u_uv_clamp would collapse every
    // textured draw to one texel, so give the texture-mapping uniforms their identity values
    // here (GLSL ES has no uniform initialisers). Viewport3D re-applies them per pass.
    GLint previous = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &previous);
    glUseProgram(program_);
    setUniform("u_texture", 0);
    setUniform("u_has_texture", false);
    setUniform("u_uv_offset", vec2(0.0f, 0.0f));
    setUniform("u_uv_scale", vec2(1.0f, 1.0f));
    setUniform("u_uv_clamp", vec4(0.0f, 0.0f, 1.0f, 1.0f));
    setUniform("u_uv_wrap", vec2(0.0f, 0.0f));
    glUseProgram(static_cast<GLuint>(previous));
    return true;
#else
    (void)vertexSource; (void)fragmentSource;
    return false;
#endif
}

void Shader3D::bind() {
#ifdef MCRF_HAS_GL
    if (program_ != 0) {
        glUseProgram(program_);
    }
#endif
}

void Shader3D::unbind() {
#ifdef MCRF_HAS_GL
    glUseProgram(0);
#endif
}

int Shader3D::getUniformLocation(const std::string& name) {
    auto it = uniformCache_.find(name);
    if (it != uniformCache_.end()) {
        return it->second;
    }

#ifdef MCRF_HAS_GL
    int location = glGetUniformLocation(program_, name.c_str());
    uniformCache_[name] = location;
    return location;
#else
    return -1;
#endif
}

int Shader3D::getAttribLocation(const std::string& name) {
#ifdef MCRF_HAS_GL
    return glGetAttribLocation(program_, name.c_str());
#else
    return -1;
#endif
}

void Shader3D::setUniform(const std::string& name, float value) {
#ifdef MCRF_HAS_GL
    int loc = getUniformLocation(name);
    if (loc >= 0) {
        glUniform1f(loc, value);
    }
#endif
}

void Shader3D::setUniform(const std::string& name, int value) {
#ifdef MCRF_HAS_GL
    int loc = getUniformLocation(name);
    if (loc >= 0) {
        glUniform1i(loc, value);
    }
#endif
}

void Shader3D::setUniform(const std::string& name, bool value) {
#ifdef MCRF_HAS_GL
    int loc = getUniformLocation(name);
    if (loc >= 0) {
        glUniform1i(loc, value ? 1 : 0);
    }
#endif
}

void Shader3D::setUniform(const std::string& name, const vec2& value) {
#ifdef MCRF_HAS_GL
    int loc = getUniformLocation(name);
    if (loc >= 0) {
        glUniform2f(loc, value.x, value.y);
    }
#endif
}

void Shader3D::setUniform(const std::string& name, const vec3& value) {
#ifdef MCRF_HAS_GL
    int loc = getUniformLocation(name);
    if (loc >= 0) {
        glUniform3f(loc, value.x, value.y, value.z);
    }
#endif
}

void Shader3D::setUniform(const std::string& name, const vec4& value) {
#ifdef MCRF_HAS_GL
    int loc = getUniformLocation(name);
    if (loc >= 0) {
        glUniform4f(loc, value.x, value.y, value.z, value.w);
    }
#endif
}

void Shader3D::setUniform(const std::string& name, const mat4& value) {
#ifdef MCRF_HAS_GL
    int loc = getUniformLocation(name);
    if (loc >= 0) {
        glUniformMatrix4fv(loc, 1, GL_FALSE, value.m);
    }
#endif
}

} // namespace mcrf
