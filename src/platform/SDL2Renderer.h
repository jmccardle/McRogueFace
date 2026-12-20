// SDL2Renderer.h - the OpenGL ES 2 state behind the web shim (SDL2Types.h). It handles:
// - SDL2 / SDL2_mixer initialisation and the GL resources made once a context exists
// - the two built-in programs (untextured, textured) and fragment-only custom programs
// - textures and framebuffer objects (render textures)
// - the viewport/projection stack for drawing into a render texture
//
// Part of the web shim (#755 option A); only SDL2Renderer.cpp and GLContext_SDL2.cpp use it.

#pragma once

#ifdef MCRF_SDL2

#include <string>
#include <vector>
#include "SDL2Types.h"  // BlendMode

namespace sf {

// =============================================================================
// SDL2 Renderer - Singleton managing OpenGL ES 2 state
// =============================================================================

class SDL2Renderer {
public:
    // Singleton access
    static SDL2Renderer& getInstance();

    // Initialization
    bool init();         // Initialize SDL2 (call before window creation)
    bool initGL();       // Initialize OpenGL resources (call after GL context exists)
    bool isInitialized() const { return initialized_; }
    bool isGLInitialized() const { return glInitialized_; }

    // Built-in shader programs
    enum class ShaderType {
        Shape,      // untextured: vertex colour only
        Sprite      // textured: texture * vertex colour
    };

    // Compile a custom shader program
    unsigned int compileShader(const std::string& vertexSource, const std::string& fragmentSource);
    void deleteShaderProgram(unsigned int programId);

    // Texture management
    unsigned int createTexture(unsigned int width, unsigned int height, const unsigned char* pixels = nullptr);
    void updateTexture(unsigned int textureId, unsigned int x, unsigned int y,
                       unsigned int width, unsigned int height, const unsigned char* pixels);
    void deleteTexture(unsigned int textureId);
    void setTextureSmooth(unsigned int textureId, bool smooth);

    // FBO management
    unsigned int createFBO(unsigned int width, unsigned int height, unsigned int& colorTexture);
    void deleteFBO(unsigned int fboId);
    void bindFBO(unsigned int fboId);
    void unbindFBO();

    // Render state management
    void setProjection(float left, float right, float bottom, float top);
    void clear(float r, float g, float b, float a);

    // Drawing primitives.
    // programOverride: when non-zero, use this custom GL program instead of the
    // built-in one selected by shaderType (how a user mcrfpy.Shader reaches the
    // draw call). The program must honor the built-in attribute/uniform contract
    // (a_position=0, a_color=1, a_texcoord=2; u_projection; u_texture on unit 0).
    void drawTriangles(const float* vertices, size_t vertexCount,
                       const float* colors, const float* texCoords,
                       unsigned int textureId = 0,
                       ShaderType shaderType = ShaderType::Shape,
                       unsigned int programOverride = 0,
                       const BlendMode& blend = BlendAlpha);

    // #562: set the GL blend state from an sf::BlendMode (separate colour/alpha factors and
    // equations). Called per draw so a RenderStates' blendMode is honoured.
    void applyBlendMode(const BlendMode& blend);

    // Most recent shader compile/link InfoLog (empty on success). Lets the
    // Python binding surface the real GL error instead of failing silently.
    const std::string& getLastShaderError() const { return lastShaderError_; }

    // Push/pop viewport and projection for RenderTexture
    void pushRenderState(unsigned int width, unsigned int height);
    void popRenderState();

private:
    SDL2Renderer() = default;
    ~SDL2Renderer() = default;
    SDL2Renderer(const SDL2Renderer&) = delete;
    SDL2Renderer& operator=(const SDL2Renderer&) = delete;

    bool initialized_ = false;
    bool glInitialized_ = false;

    // Built-in shader programs
    unsigned int shapeProgram_ = 0;
    unsigned int spriteProgram_ = 0;

    // Current projection matrix (4x4 orthographic)
    float projectionMatrix_[16] = {0};

    // FBO stack for nested render-to-texture
    std::vector<unsigned int> fboStack_;

    // Viewport/projection stack for nested rendering
    struct RenderState {
        int viewport[4];  // x, y, width, height
        float projection[16];
    };
    std::vector<RenderState> renderStateStack_;

    // Most recent shader compile/link error (InfoLog), for Fail-Early reporting.
    std::string lastShaderError_;

    // Helper functions
    bool compileAndLinkProgram(const char* vertexSrc, const char* fragmentSrc, unsigned int& programOut);
    unsigned int compileShaderStage(unsigned int type, const char* source);
    bool initBuiltinShaders();
};

} // namespace sf

#endif // MCRF_SDL2
