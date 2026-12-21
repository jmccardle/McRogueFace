#pragma once
// #731: the SDL3 backend's GL context (plan section 4.1). One per process, owned by the render
// device (Sdl3Device.cpp), made on the device thread.
//
// Which GL (decision Q2): OpenGL 3.3 core (forward-compatible), else OpenGL ES 3.0 with one
// warnOnce line, else DeviceError naming both failures. MCRF_GL=core or MCRF_GL=es forces one
// (no second attempt); any other value is an error. The device code is the GLES 3.0 subset of
// GL 3.3 (Sdl3GL.h), so both run the same code and must draw the same pixels (Q13: the shots
// on an ES context are byte-identical to the core run). The web build (B7) asks for ES 3.0 only,
// which is WebGL 2 (MCRF_GL may only be "es" there), with an opaque canvas.
//
// Where it lives: on the window of the first surface (#731 B6) when that is a window, else on a
// hidden 1x1 window of its own (--headless), made when the context is. Either way the context
// can be made current on another window of the same pixel format (makeCurrent): the device does
// that for a surface's window at every acquireBackbuffer(), so a window re-created in place
// (#757) is followed without a new context, and every window shares the one context's
// textures and shaders. When the window it was made on goes, rehome() moves it to a hidden
// window of its own, so the context, and everything made on it, outlives any one window. Except
// on the web: SDL's Emscripten driver makes the WebGL context on the window's canvas and refuses
// to make it current on any other window (SDL_emscriptenopengles.c, Emscripten_GLES_MakeCurrent),
// and every window it makes is that same canvas (SDL_emscriptenvideo.c, Emscripten_CreateWindow),
// so there is nowhere to move it and rehome() throws there. Attributes as SFML's defaults (plan
// 1.2 item 6): RGBA8, double buffer, no depth, no stencil, no multisampling, no sRGB.
//
// Windows it does not own are kept by SDL_WindowID, never by pointer (#731 B6): a platform
// window destroyed under the context is then a DeviceError, not a use after free.

#include <cstdint>
#include <string>

struct SDL_Window;
struct SDL_GLContextState;

namespace mcrf::platform::sdl3 {

// Sets SDL's GL attributes that choose a window's pixel format (SDL_GL_ResetAttributes, then
// RGBA8 (no alpha on the web), double buffer, no depth, stencil, multisampling or sRGB): the
// same for core and ES. A window's pixel format is fixed when it is created (a GLX visual, a
// WGL SetPixelFormat), and a context can be made current only on a window of its own pixel
// format (WGL refuses any other: the Windows quit error #731 B9 found). So every window gets it:
// the platform calls it right before every SDL_CreateWindow with SDL_WINDOW_OPENGL
// (Sdl3Platform.cpp, Sdl3Window::create; an in-place re-create (#757) and fullscreen keep the
// window), and GLContext before the hidden window it makes (constructor, rehome()). Both also
// take visualWindowFlags() (Sdl3Window.h, #732 S1): on X11, every window shares the ARGB
// visual. The context version (profile, major/minor, flags) is not part of it: GLContext sets that after this call,
// right before SDL_GL_CreateContext, since this call's reset clears it.
void applyPixelFormatAttributes();

class GLContext {
public:
    // Makes the context on `window` (the platform window), or on a hidden window of its own
    // when `window` is null, and loads the GL functions. Throws mcrf::NoDisplayError when SDL's
    // video cannot start, render::DeviceError when no context can be made or loaded.
    explicit GLContext(SDL_Window* window);
    ~GLContext();
    GLContext(const GLContext&) = delete;
    GLContext& operator=(const GLContext&) = delete;

    bool es() const { return es_; }
    // "OpenGL 3.3 core" or "OpenGL ES 3.0", then GL_VERSION and GL_RENDERER.
    const std::string& description() const { return description_; }

    // Make the context current on `window` (null: the window it was made on). Throws
    // render::DeviceError with SDL's message when it cannot be, or when `window` is null and the
    // window it was made on has been destroyed.
    void makeCurrent(SDL_Window* window);
    // Present `window`'s back buffer.
    void swap(SDL_Window* window);
    // The window it was made on is about to be destroyed: carry on on a hidden window of its own
    // (made now, unless it already lives on one), current there. Throws render::DeviceError,
    // always on the web (above).
    void rehome();
    // #732 S1: the window it was made on was re-created in place (after rehome()): live on
    // `window`, its replacement, from now on, current there. The hidden carrier made by rehome()
    // stays. Throws render::DeviceError.
    void moveHome(SDL_Window* window);

private:
    SDL_Window* own_window_ = nullptr;     // the hidden carrier (headless), or null
    std::uint32_t made_on_ = 0;            // SDL_WindowID of own_window_ or the platform window
    std::uint32_t current_ = 0;            // SDL_WindowID it was last made current on
    SDL_GLContextState* context_ = nullptr;
    bool es_ = false;
    bool video_ = false;                   // holds a reference on SDL's video subsystem
    std::string description_;
};

} // namespace mcrf::platform::sdl3
