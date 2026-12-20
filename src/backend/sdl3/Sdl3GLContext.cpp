// Sdl3GLContext.cpp -- platform/GLContext.h for the SDL3 backend (#731), B0 SKELETON.
// There is no GL context until the device makes one (step B4). initGL() and isGLReady() say so,
// and 3D (compiled with glad in this build) never gets past them: a Viewport3D raises at its
// first draw, which the B0 device refuses first. When step B2's single src/platform/GLContext.cpp
// lands, this file goes: that one needs only a current context, which B4's device provides.

#include "platform/GLContext.h"

namespace mcrf {
namespace gl {

bool initGL() {
    return false;
}

bool isGLReady() {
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
    return "the SDL3 backend has no GL context yet (#731 step B4)";
}

bool checkError(const char* operation) {
    return false;
}

} // namespace gl
} // namespace mcrf

