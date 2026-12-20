// NullGLContext.cpp -- platform/GLContext.h for the null backend (#755 S12): there is no GL.
// initGL() and isGLReady() say so, and 3D (compiled without GL here, MCRF_BACKEND_NULL) never
// gets past them: a Viewport3D raises at its first draw, which the null device refuses first.

#include "platform/GLContext.h"

namespace mcrf {
namespace gl {

bool initGL() {
    return false;
}

bool isGLReady() {
    return false;
}

bool isGLES() {
    return false;
}

unsigned int createFramebuffer(int width, int height, unsigned int* colorTex, unsigned int* depthRB) {
    if (colorTex) *colorTex = 0;
    if (depthRB) *depthRB = 0;
    return 0;
}

unsigned int createFramebufferForTexture(unsigned int, int, int, unsigned int* depthRB) {
    if (depthRB) *depthRB = 0;
    return 0;
}

void bindFramebuffer(unsigned int fbo) {}
void bindDefaultFramebuffer() {}
unsigned int boundFramebuffer() { return 0; }
void deleteFramebuffer(unsigned int fbo, unsigned int colorTex, unsigned int depthRB) {}

unsigned int compileShader(unsigned int type, const char* source) {
    return 0;
}

unsigned int linkProgram(unsigned int vertShader, unsigned int fragShader) {
    return 0;
}

void deleteProgram(unsigned int program) {}
void pushState() {}
void popState() {}
void setup3DState() {}
void restore2DState() {}
void setDepthTest(bool enable) {}
void setDepthWrite(bool enable) {}
void setDepthFunc(unsigned int func) {}
void clearDepth() {}
void setCulling(bool enable) {}
void setCullFace(unsigned int face) {}

const char* getErrorString() {
    return "the null backend has no GL context";
}

bool checkError(const char* operation) {
    return false;
}

} // namespace gl
} // namespace mcrf

