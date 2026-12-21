#pragma once
// #731: the one place in the SDL3 backend that says which GL header a build uses (plan section
// 4). Desktop: the glad loader generated for OpenGL 3.3 core + OpenGL ES 3.0 (src/3d/glad),
// loaded by Sdl3Context.cpp from whichever of the two contexts it made. Web (step B7):
// Emscripten's <GLES3/gl3.h>.
//
// Rule for code that includes this: only the GLES 3.0 subset of GL 3.3 (no glPolygonMode, no
// glGetTexImage, no GL_BGRA, no GL_QUADS, no client-side arrays, always a VAO, sized internal
// formats, glReadPixels as GL_RGBA/GL_UNSIGNED_BYTE only, precision qualifiers in every
// shader). The `MCRF_GL=es` run (Sdl3Context.cpp) enforces it on desktop.

#if defined(__EMSCRIPTEN__)
#include <GLES3/gl3.h>
#else
#include <glad/glad.h>
#endif
