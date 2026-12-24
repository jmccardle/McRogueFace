// Shader3D.h - Shader management for McRogueFace 3D
// Handles loading, compiling, and uniform management for PS1-style shaders

#pragma once

#include "Math3D.h"
#include <string>
#include <unordered_map>

// The most bones a skinned model may have (#796): the length of the skinning shader's
// u_bones array, written into its source from this macro, and the limit the glTF loader and
// Model3D.from_mesh check. The bone matrices of a bigger skeleton would index past the array.
#define MCRF_MAX_BONES 64
#define MCRF_STR_(x) #x
#define MCRF_STR(x) MCRF_STR_(x)

namespace mcrf {

constexpr int MAX_BONES = MCRF_MAX_BONES;

class Shader3D {
public:
    Shader3D();
    ~Shader3D();

    // Load and compile the PS1 shaders from the embedded sources
    bool loadPS1Shaders();

    // Load skinned (skeletal animation) shaders
    bool loadPS1SkinnedShaders();

    // Load from custom source strings, written in the common subset of GLSL 3.30 and GLSL ES
    // 3.00 with no #version line: the version line (and on GLES the default float precision)
    // is put in front of each (#731).
    bool load(const char* vertexSource, const char* fragmentSource);

    // Bind/unbind shader for rendering
    void bind();
    void unbind();

    // Check if shader is valid
    bool isValid() const { return program_ != 0; }

    // Get the raw shader program ID (for glGetUniformLocation in Entity3D)
    unsigned int getProgram() const { return program_; }

    // Uniform setters (cached location lookup)
    void setUniform(const std::string& name, float value);
    void setUniform(const std::string& name, int value);
    void setUniform(const std::string& name, bool value);
    void setUniform(const std::string& name, const vec2& value);
    void setUniform(const std::string& name, const vec3& value);
    void setUniform(const std::string& name, const vec4& value);
    void setUniform(const std::string& name, const mat4& value);

    // Get attribute location for VBO setup
    int getAttribLocation(const std::string& name);

    // Standard attribute locations for PS1 shaders
    static constexpr int ATTRIB_POSITION = 0;
    static constexpr int ATTRIB_TEXCOORD = 1;
    static constexpr int ATTRIB_NORMAL = 2;
    static constexpr int ATTRIB_COLOR = 3;
    // Skinned shader only (a_bone_ids, a_bone_weights): bound like the others (#731), not
    // left to the linker, which the skinned vertex arrays used to assume put them at 4 and 5.
    static constexpr int ATTRIB_BONE_IDS = 4;
    static constexpr int ATTRIB_BONE_WEIGHTS = 5;

private:
    unsigned int program_ = 0;
    std::unordered_map<std::string, int> uniformCache_;

    int getUniformLocation(const std::string& name);
};

// Sets u_model and u_normal_matrix (the inverse-transpose of the model's upper 3x3, so
// normals stay perpendicular to surfaces under non-uniform scale) on `program`, which must be
// bound. Every draw that sets a model matrix goes through this.
void setModelUniforms(unsigned int program, const mat4& model);

// =============================================================================
// Embedded PS1 Shader Sources
// =============================================================================

namespace shaders {

// One source per program, for desktop GL and GLES alike (#731); no #version line.
extern const char* PS1_VERTEX;
extern const char* PS1_FRAGMENT;
extern const char* PS1_SKINNED_VERTEX;

} // namespace shaders

} // namespace mcrf
