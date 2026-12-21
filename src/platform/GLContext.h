// GLContext.h - OpenGL context abstraction for McRogueFace 3D
// Implemented by platform/GLContext.cpp over any current GL context (GL 3.3 core / GLES 3.0
// subset, #731), and by backend/null/NullGLContext.cpp where there is no GL.

#pragma once

#include "../3d/Math3D.h"

namespace mcrf {
namespace gl {

// =============================================================================
// Initialization
// =============================================================================

// Called by the backend that made the GL context, with that context current (the SDL3
// backend does it in RenderDevice::runNative, before the 3D work): loads the GL function
// pointers where the build needs a loader (glad, desktop) and records isGLES(). Returns true
// if GL is ready to use; a no-op after the first success, and a failure is remembered.
bool initGL();

// Check if GL is initialized and ready
bool isGLReady();

// True when the context initGL() found is OpenGL ES (GLES 3.0, WebGL 2), false for desktop GL.
// Decides the GLSL version line the 3D shaders are compiled with (#731). Meaningful only
// once isGLReady().
bool isGLES();

// =============================================================================
// Framebuffer Object (FBO) Management
// =============================================================================

// Create a framebuffer with color texture and optional depth renderbuffer
// Returns FBO id, sets colorTex to the color attachment texture
// depthRB is optional - pass nullptr if depth buffer not needed
unsigned int createFramebuffer(int width, int height, unsigned int* colorTex, unsigned int* depthRB = nullptr);

// Create a framebuffer that renders into an existing colour texture (not owned: the
// framebuffer never deletes it), with an optional depth renderbuffer. Returns 0 on failure.
// The caller's framebuffer and renderbuffer bindings are restored. Used by Viewport3D to
// render straight into the sf::Texture it draws, with no CPU readback (#612).
unsigned int createFramebufferForTexture(unsigned int colorTex, int width, int height, unsigned int* depthRB = nullptr);

// Bind a framebuffer for rendering
void bindFramebuffer(unsigned int fbo);

// Bind the default framebuffer (screen)
void bindDefaultFramebuffer();

// The framebuffer currently bound (GL_FRAMEBUFFER_BINDING). Code that binds its own FBO
// while drawing into a target must rebind THIS afterwards, not 0: the target may itself be
// an FBO (a RenderTexture: the #568 screenshot target, a clip/cache parent), #606.
unsigned int boundFramebuffer();

// Delete a framebuffer and its attachments
void deleteFramebuffer(unsigned int fbo, unsigned int colorTex, unsigned int depthRB);

// =============================================================================
// Shader Compilation
// =============================================================================

// Compile a vertex or fragment shader from source
// type should be GL_VERTEX_SHADER or GL_FRAGMENT_SHADER
unsigned int compileShader(unsigned int type, const char* source);

// Link vertex and fragment shaders into a program
// Returns program id, or 0 on failure
unsigned int linkProgram(unsigned int vertShader, unsigned int fragShader);

// Delete a shader program
void deleteProgram(unsigned int program);

// =============================================================================
// GL State Management (for mixing raw GL with the device's drawing)
// =============================================================================

// Save current OpenGL state before custom 3D rendering
// This includes blend mode, depth test, culling, bound textures, etc.
void pushState();

// Restore OpenGL state after custom 3D rendering
void popState();

// =============================================================================
// 3D Rendering State Setup
// =============================================================================

// Set up GL state for 3D rendering (depth test, culling, etc.)
void setup3DState();

// Restore GL state for 2D rendering (disable depth, etc.)
void restore2DState();

// =============================================================================
// Depth Buffer Operations
// =============================================================================

// Enable/disable depth testing
void setDepthTest(bool enable);

// Enable/disable depth writing
void setDepthWrite(bool enable);

// Set depth test function (GL_LESS, GL_LEQUAL, etc.)
void setDepthFunc(unsigned int func);

// Clear the depth buffer
void clearDepth();

// =============================================================================
// Face Culling
// =============================================================================

// Enable/disable face culling
void setCulling(bool enable);

// Set which face to cull (GL_BACK, GL_FRONT, GL_FRONT_AND_BACK)
void setCullFace(unsigned int face);

// =============================================================================
// Utility
// =============================================================================

// Get last GL error as string (for debugging)
const char* getErrorString();

// Check for GL errors and log them
bool checkError(const char* operation);

} // namespace gl
} // namespace mcrf
