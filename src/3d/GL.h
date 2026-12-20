// GL.h -- the one place that says which GL header the 3D code is built against (#731).
//
// Every file that calls GL directly (src/3d/*.cpp, src/platform/GLContext.cpp) includes this
// and nothing else for GL. It defines MCRF_HAS_GL when the build has GL at all:
//   - the null backend (MCRF_BACKEND_NULL): no GL; 3D compiles without it and never draws.
//   - the web (Emscripten, WebGL 2): <GLES3/gl3.h>, linked directly, no loader.
//   - desktop: glad (src/3d/glad), loaded by gl::initGL() on a current context.
//   - desktop over the SDL2 shim: the system's headers (not shipped).
// Code written against it uses only what GL 3.3 core and GLES 3.0 both have; which one a
// context is, at run time, is gl::isGLES() (platform/GLContext.h).

#pragma once

#if defined(MCRF_BACKEND_NULL)
    // No GL in this build.
#elif defined(__EMSCRIPTEN__)
    #include <GLES3/gl3.h>
    #define MCRF_HAS_GL 1
#elif defined(MCRF_SDL2)
    // Desktop over the SDL2 shim (not a shipped configuration): the system's GL headers and
    // library, no loader, as before #731.
    #define GL_GLEXT_PROTOTYPES 1
    #include <GL/gl.h>
    #include <GL/glext.h>
    #define MCRF_HAS_GL 1
#else
    #include <glad/glad.h>
    #define MCRF_HAS_GL 1
    #define MCRF_GL_LOADER_GLAD 1
#endif
