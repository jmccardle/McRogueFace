// Sdl3Context.cpp -- the SDL3 backend's GL context (#731, plan section 4.1): Sdl3Context.h.

#include "backend/sdl3/Sdl3Context.h"
#include "backend/sdl3/Sdl3GL.h"
#include "backend/sdl3/Sdl3Window.h"   // initVideo / quitVideo
#include "render/RenderDevice.h"       // DeviceError
#include "Capability.h"                // warnOnce

#include <SDL3/SDL.h>

#include <cstdlib>
#include <string>

namespace mcrf::platform::sdl3 {

namespace {

using mcrf::render::DeviceError;

enum class Want { Either, Core, ES };

// MCRF_GL: unset or empty = core then ES; "core" or "es" = that one only.
#if defined(__EMSCRIPTEN__)
// The web has only WebGL 2, which is OpenGL ES 3.0 (#731 B7). SDL's Emscripten driver makes a
// WebGL 2 context for any major version 3 request whatever the profile, so a "core" attempt
// would succeed and the device would then compile `#version 330 core` shaders, which WebGL
// refuses: ES is the only request made here.
Want wanted()
{
    const char* v = std::getenv("MCRF_GL");   // Emscripten's ENV: unset unless a page sets it
    if (!v || !*v || std::string(v) == "es") return Want::ES;
    throw DeviceError("MCRF_GL='" + std::string(v) + "': the web build has only OpenGL ES 3.0 "
                      "(WebGL 2); it must be 'es' or unset");
}
#else
Want wanted()
{
    const char* v = std::getenv("MCRF_GL");
    if (!v || !*v) return Want::Either;
    const std::string s(v);
    if (s == "core") return Want::Core;
    if (s == "es") return Want::ES;
    throw DeviceError("MCRF_GL='" + s + "': it must be 'core' (OpenGL 3.3 core) or 'es' "
                      "(OpenGL ES 3.0), or unset (core, else ES)");
}
#endif

#if !defined(__EMSCRIPTEN__)
void* loadProc(const char* name)
{
    return reinterpret_cast<void*>(SDL_GL_GetProcAddress(name));
}
#endif

const char* glString(GLenum name)
{
    const GLubyte* s = glGetString(name);
    return s ? reinterpret_cast<const char*>(s) : "?";
}

// The context version asked for at SDL_GL_CreateContext. After applyPixelFormatAttributes(),
// whose SDL_GL_ResetAttributes() would undo it.
void applyContextAttributes(bool es)
{
    if (es) {
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, 0);
    } else {
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
        // Required on macOS, harmless elsewhere (plan 4.1).
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
    }
}

// Both, in the only order that keeps the version: for a window the context makes itself, and
// for the context.
void applyAllAttributes(bool es)
{
    applyPixelFormatAttributes();
    applyContextAttributes(es);
}

} // namespace

void applyPixelFormatAttributes()
{
    SDL_GL_ResetAttributes();
    SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
#if defined(__EMSCRIPTEN__)
    // The canvas is composited into the page: with an alpha channel (SDL asks WebGL for one
    // when ALPHA_SIZE > 0) a pixel the engine leaves translucent would show the page behind
    // it. A desktop window ignores its alpha, so the web asks for none.
    SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 0);
#else
    SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
#endif
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 0);
    SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 0);
    SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, 0);
    SDL_GL_SetAttribute(SDL_GL_FRAMEBUFFER_SRGB_CAPABLE, 0);
}

GLContext::GLContext(SDL_Window* window)
{
    const Want want = wanted();
    initVideo();   // NoDisplayError when there is no display
    video_ = true;
    try {
        SDL_Window* on = window;
        if (!on) {
            applyAllAttributes(want == Want::ES);
            own_window_ = SDL_CreateWindow("McRogueFace GL", 1, 1, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN |
                                                             visualWindowFlags());
            if (!own_window_)
                throw DeviceError(std::string("could not create the hidden window that carries the GL "
                                              "context: ") + SDL_GetError());
            on = own_window_;
        }
        made_on_ = SDL_GetWindowID(on);

        std::string core_error, es_error;
        auto attempt = [&](bool es, std::string& error) -> bool {
            applyAllAttributes(es);
            context_ = SDL_GL_CreateContext(on);
            if (!context_) { error = SDL_GetError(); return false; }
#if !defined(__EMSCRIPTEN__)
            const int loaded = es ? gladLoadGLES2Loader(loadProc) : gladLoadGLLoader(loadProc);
            if (!loaded) {
                error = "the context was made but its GL functions could not be loaded";
                SDL_GL_DestroyContext(context_);
                context_ = nullptr;
                return false;
            }
#endif
            es_ = es;
            return true;
        };

        bool ok = false;
        if (want != Want::ES) ok = attempt(false, core_error);
        if (!ok && want != Want::Core) {
            ok = attempt(true, es_error);
            if (ok && want == Want::Either)
                mcrf::warnOnce("OpenGL 3.3 core",
                               "it could not be created (" + core_error + "); rendering on OpenGL ES 3.0");
        }
        if (!ok) {
            std::string msg = "no GL context: ";
            if (want != Want::ES) msg += "OpenGL 3.3 core failed (" + core_error + ")";
            if (want == Want::Either) msg += "; ";
            if (want != Want::Core) msg += "OpenGL ES 3.0 failed (" + es_error + ")";
            if (want != Want::Either) msg += " (forced by MCRF_GL)";
            throw DeviceError(msg);
        }
        current_ = made_on_;
        description_ = std::string(es_ ? "OpenGL ES 3.0" : "OpenGL 3.3 core") + " (" +
                       glString(GL_VERSION) + ", " + glString(GL_RENDERER) + ")";
    } catch (...) {
        if (context_) SDL_GL_DestroyContext(context_);
        context_ = nullptr;
        if (own_window_) SDL_DestroyWindow(own_window_);
        own_window_ = nullptr;
        quitVideo();
        video_ = false;
        throw;
    }
}

GLContext::~GLContext()
{
    if (context_) {
        SDL_GL_MakeCurrent(nullptr, nullptr);
        SDL_GL_DestroyContext(context_);
    }
    if (own_window_) SDL_DestroyWindow(own_window_);
    if (video_) quitVideo();
}

void GLContext::makeCurrent(SDL_Window* window)
{
    SDL_Window* w = window ? window : SDL_GetWindowFromID(made_on_);
    if (!w)
        throw DeviceError("the window the GL context was made on has been destroyed, and the "
                          "context was not moved off it first");
    const SDL_WindowID id = SDL_GetWindowID(w);
    if (id == current_ && SDL_GL_GetCurrentContext() == context_) return;
    if (!SDL_GL_MakeCurrent(w, context_))
        throw DeviceError(std::string("could not make the GL context current on the window: ") +
                          SDL_GetError());
    current_ = id;
}

void GLContext::rehome()
{
#if defined(__EMSCRIPTEN__)
    // The WebGL context belongs to its canvas (Sdl3Context.h): a new SDL window would be the
    // same canvas, resized to 1x1 (Emscripten_CreateWindow), and SDL_GL_MakeCurrent refuses a
    // context on any window but the one it was made on (Emscripten_GLES_MakeCurrent).
    throw DeviceError("the web's GL context belongs to its canvas and cannot move to another window");
#else
    if (!own_window_) {
        applyAllAttributes(es_);   // the one pixel format every window has
        own_window_ = SDL_CreateWindow("McRogueFace GL", 1, 1, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN |
                                                             visualWindowFlags());
        if (!own_window_)
            throw DeviceError(std::string("could not create the hidden window that carries the GL "
                                          "context: ") + SDL_GetError());
    }
    if (!SDL_GL_MakeCurrent(own_window_, context_))
        throw DeviceError(std::string("could not make the GL context current on its hidden window: ") +
                          SDL_GetError());
    made_on_ = current_ = SDL_GetWindowID(own_window_);
#endif
}

void GLContext::moveHome(SDL_Window* window)
{
    if (!SDL_GL_MakeCurrent(window, context_))
        throw DeviceError(std::string("could not make the GL context current on the re-created "
                                      "window: ") + SDL_GetError());
    made_on_ = current_ = SDL_GetWindowID(window);
}

void GLContext::swap(SDL_Window* window)
{
    if (!SDL_GL_SwapWindow(window))
        throw DeviceError(std::string("SDL_GL_SwapWindow failed: ") + SDL_GetError());
}

} // namespace mcrf::platform::sdl3
