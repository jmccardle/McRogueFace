// GLContext.cpp - platform/GLContext.h over any current GL context (#731)
//
// Needs only a current context and, on desktop, loaded function pointers: whichever backend
// made the context calls initGL() on it (the SFML backend in RenderDevice::runNative, before
// the 3D code runs). Written to the common subset of GL 3.3 core and GLES 3.0. The null
// backend has its own (backend/null/NullGLContext.cpp): there is no GL there.

#include "../3d/GL.h"

#ifdef MCRF_HAS_GL

#include "GLContext.h"
#include <vector>
#include <cstdio>
#include <cstring>

namespace mcrf {
namespace gl {

// =============================================================================
// State tracking
// =============================================================================

static bool s_gladInitialized = false;   // initGL() succeeded: GL may be called
// A failed load is remembered: every caller asks after making a context current, so a retry
// would only fail again -- once per frame, printing each time.
static bool s_gladFailed = false;
static bool s_isGLES = false;

struct GLState {
    GLboolean depthTest;
    GLboolean depthWrite;
    GLenum depthFunc;
    GLboolean cullFace;
    GLenum cullMode;
    GLboolean blend;
    // Separate RGB/alpha factors and equations: a pass may use glBlendFuncSeparate (the
    // billboard pass does), and plain glBlendFunc would collapse them on restore.
    GLint blendSrcRGB, blendDstRGB, blendSrcAlpha, blendDstAlpha;
    GLint blendEqRGB, blendEqAlpha;
    GLint viewport[4];
    GLint boundFBO;
    GLint boundProgram;
    GLint boundTexture;
};

static std::vector<GLState> stateStack;

// =============================================================================
// Initialization
// =============================================================================

bool initGL() {
    if (s_gladInitialized) {
        return true;
    }
    if (s_gladFailed) {
        return false;
    }

#ifdef MCRF_GL_LOADER_GLAD
    // Load GL function pointers via GLAD: the caller has made a context current.
    if (!gladLoadGL()) {
        fprintf(stderr, "GLContext: failed to load the GL functions (GLAD)\n");
        s_gladFailed = true;
        return false;
    }
#endif
    const GLubyte* version = glGetString(GL_VERSION);
    if (!version) {
        fprintf(stderr, "GLContext: initGL() called with no current GL context\n");
        s_gladFailed = true;
        return false;
    }
    // "OpenGL ES 3.0 ..." (GLES and WebGL 2), "4.5 (Compatibility Profile) Mesa ..." (desktop)
    s_isGLES = std::strncmp(reinterpret_cast<const char*>(version), "OpenGL ES", 9) == 0;

    s_gladInitialized = true;
    return true;
}

bool isGLES() {
    return s_isGLES;
}

bool isGLReady() {
    return s_gladInitialized;
}

// =============================================================================
// FBO Management
// =============================================================================

unsigned int createFramebuffer(int width, int height, unsigned int* colorTex, unsigned int* depthRB) {
    if (!s_gladInitialized) return 0;

    GLuint fbo, tex, depth = 0;

    // Create FBO
    // Restore the caller's binding afterwards, not 0: it may be a RenderTexture's FBO (#606).
    GLint previousFBO = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previousFBO);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);

    // Create color texture
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);

    // Create depth renderbuffer if requested
    if (depthRB) {
        glGenRenderbuffers(1, &depth);
        glBindRenderbuffer(GL_RENDERBUFFER, depth);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, width, height);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth);
        *depthRB = depth;
    }

    // Check completeness
    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        fprintf(stderr, "GLContext: Framebuffer incomplete: 0x%x\n", status);
        glBindFramebuffer(GL_FRAMEBUFFER, previousFBO);
        if (depth) glDeleteRenderbuffers(1, &depth);
        glDeleteTextures(1, &tex);
        glDeleteFramebuffers(1, &fbo);
        return 0;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, previousFBO);
    *colorTex = tex;
    return fbo;
}

unsigned int createFramebufferForTexture(unsigned int colorTex, int width, int height, unsigned int* depthRB) {
    if (!s_gladInitialized || colorTex == 0) return 0;

    GLuint fbo = 0, depth = 0;
    // Restore the caller's binding afterwards, not 0: it may be a RenderTexture's FBO (#606).
    GLint previousFBO = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previousFBO);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colorTex, 0);

    if (depthRB) {
        GLint previousRB = 0;
        glGetIntegerv(GL_RENDERBUFFER_BINDING, &previousRB);
        glGenRenderbuffers(1, &depth);
        glBindRenderbuffer(GL_RENDERBUFFER, depth);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, width, height);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth);
        glBindRenderbuffer(GL_RENDERBUFFER, previousRB);
    }

    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, previousFBO);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        fprintf(stderr, "GLContext: Framebuffer incomplete: 0x%x\n", status);
        if (depth) glDeleteRenderbuffers(1, &depth);
        glDeleteFramebuffers(1, &fbo);
        return 0;
    }
    if (depthRB) *depthRB = depth;
    return fbo;
}

void bindFramebuffer(unsigned int fbo) {
    if (s_gladInitialized) {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    }
}

void bindDefaultFramebuffer() {
    if (s_gladInitialized) {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }
}

unsigned int boundFramebuffer() {
    if (!s_gladInitialized) return 0;
    GLint fbo = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fbo);
    return static_cast<unsigned int>(fbo);
}

void deleteFramebuffer(unsigned int fbo, unsigned int colorTex, unsigned int depthRB) {
    if (!s_gladInitialized) return;

    if (depthRB) {
        GLuint rb = depthRB;
        glDeleteRenderbuffers(1, &rb);
    }
    if (colorTex) {
        GLuint tex = colorTex;
        glDeleteTextures(1, &tex);
    }
    if (fbo) {
        GLuint f = fbo;
        glDeleteFramebuffers(1, &f);
    }
}

// =============================================================================
// Shader Compilation
// =============================================================================

unsigned int compileShader(unsigned int type, const char* source) {
    if (!s_gladInitialized) return 0;

    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);

    GLint success;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &success);
    if (!success) {
        GLchar infoLog[512];
        glGetShaderInfoLog(shader, 512, nullptr, infoLog);
        fprintf(stderr, "GLContext: Shader compilation failed:\n%s\n", infoLog);
        glDeleteShader(shader);
        return 0;
    }

    return shader;
}

unsigned int linkProgram(unsigned int vertShader, unsigned int fragShader) {
    if (!s_gladInitialized) return 0;

    GLuint program = glCreateProgram();
    glAttachShader(program, vertShader);
    glAttachShader(program, fragShader);
    glLinkProgram(program);

    GLint success;
    glGetProgramiv(program, GL_LINK_STATUS, &success);
    if (!success) {
        GLchar infoLog[512];
        glGetProgramInfoLog(program, 512, nullptr, infoLog);
        fprintf(stderr, "GLContext: Program linking failed:\n%s\n", infoLog);
        glDeleteProgram(program);
        return 0;
    }

    return program;
}

void deleteProgram(unsigned int program) {
    if (s_gladInitialized && program) {
        glDeleteProgram(program);
    }
}

// =============================================================================
// State Management
// =============================================================================

void pushState() {
    if (!s_gladInitialized) return;

    GLState state;

    state.depthTest = glIsEnabled(GL_DEPTH_TEST);
    glGetBooleanv(GL_DEPTH_WRITEMASK, &state.depthWrite);
    glGetIntegerv(GL_DEPTH_FUNC, (GLint*)&state.depthFunc);

    state.cullFace = glIsEnabled(GL_CULL_FACE);
    glGetIntegerv(GL_CULL_FACE_MODE, (GLint*)&state.cullMode);

    state.blend = glIsEnabled(GL_BLEND);
    glGetIntegerv(GL_BLEND_SRC_RGB, &state.blendSrcRGB);
    glGetIntegerv(GL_BLEND_DST_RGB, &state.blendDstRGB);
    glGetIntegerv(GL_BLEND_SRC_ALPHA, &state.blendSrcAlpha);
    glGetIntegerv(GL_BLEND_DST_ALPHA, &state.blendDstAlpha);
    glGetIntegerv(GL_BLEND_EQUATION_RGB, &state.blendEqRGB);
    glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &state.blendEqAlpha);

    glGetIntegerv(GL_VIEWPORT, state.viewport);
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &state.boundFBO);
    glGetIntegerv(GL_CURRENT_PROGRAM, &state.boundProgram);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &state.boundTexture);

    stateStack.push_back(state);
}

void popState() {
    if (!s_gladInitialized || stateStack.empty()) return;

    GLState& state = stateStack.back();

    if (state.depthTest) glEnable(GL_DEPTH_TEST);
    else glDisable(GL_DEPTH_TEST);
    glDepthMask(state.depthWrite);
    glDepthFunc(state.depthFunc);

    if (state.cullFace) glEnable(GL_CULL_FACE);
    else glDisable(GL_CULL_FACE);
    glCullFace(state.cullMode);

    if (state.blend) glEnable(GL_BLEND);
    else glDisable(GL_BLEND);
    glBlendFuncSeparate(state.blendSrcRGB, state.blendDstRGB,
                        state.blendSrcAlpha, state.blendDstAlpha);
    glBlendEquationSeparate(state.blendEqRGB, state.blendEqAlpha);

    glViewport(state.viewport[0], state.viewport[1], state.viewport[2], state.viewport[3]);
    glBindFramebuffer(GL_FRAMEBUFFER, state.boundFBO);
    glUseProgram(state.boundProgram);
    glBindTexture(GL_TEXTURE_2D, state.boundTexture);

    stateStack.pop_back();
}

// =============================================================================
// 3D State Setup
// =============================================================================

void setup3DState() {
    if (!s_gladInitialized) return;

    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    // Every 3D pass composites "over" in the viewport framebuffer's premultiplied convention
    // (the fragment shader writes (rgb * a, a); see Viewport3D::blitToScreen). Opaque geometry
    // (a = 1) is unaffected; a translucent entity colour blends over what is behind it, never
    // over whatever blend state the 2D renderer left.
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    // Entity3D.depth_bias (#737) enables polygon offset per entity and disables it after;
    // every 3D pass starts without it, whatever happened before.
    glDisable(GL_POLYGON_OFFSET_FILL);
}

void restore2DState() {
    if (!s_gladInitialized) return;

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_POLYGON_OFFSET_FILL);  // #737: never reaches the 2D renderer
}

// =============================================================================
// Depth Operations
// =============================================================================

void setDepthTest(bool enable) {
    if (!s_gladInitialized) return;
    if (enable) glEnable(GL_DEPTH_TEST);
    else glDisable(GL_DEPTH_TEST);
}

void setDepthWrite(bool enable) {
    if (!s_gladInitialized) return;
    glDepthMask(enable ? GL_TRUE : GL_FALSE);
}

void setDepthFunc(unsigned int func) {
    if (!s_gladInitialized) return;
    glDepthFunc(func);
}

void clearDepth() {
    if (!s_gladInitialized) return;
    glClear(GL_DEPTH_BUFFER_BIT);
}

// =============================================================================
// Culling
// =============================================================================

void setCulling(bool enable) {
    if (!s_gladInitialized) return;
    if (enable) glEnable(GL_CULL_FACE);
    else glDisable(GL_CULL_FACE);
}

void setCullFace(unsigned int face) {
    if (!s_gladInitialized) return;
    glCullFace(face);
}

// =============================================================================
// Error Handling
// =============================================================================

const char* getErrorString() {
    if (!s_gladInitialized) return "GLAD not initialized";

    GLenum err = glGetError();
    switch (err) {
        case GL_NO_ERROR: return nullptr;
        case GL_INVALID_ENUM: return "GL_INVALID_ENUM";
        case GL_INVALID_VALUE: return "GL_INVALID_VALUE";
        case GL_INVALID_OPERATION: return "GL_INVALID_OPERATION";
        case GL_OUT_OF_MEMORY: return "GL_OUT_OF_MEMORY";
        case GL_INVALID_FRAMEBUFFER_OPERATION: return "GL_INVALID_FRAMEBUFFER_OPERATION";
        default: return "Unknown GL error";
    }
}

bool checkError(const char* operation) {
    const char* err = getErrorString();
    if (err) {
        fprintf(stderr, "GLContext: GL error after %s: %s\n", operation, err);
        return false;
    }
    return true;
}

} // namespace gl
} // namespace mcrf

#endif // MCRF_HAS_GL
