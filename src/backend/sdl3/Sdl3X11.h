#pragma once
// Sdl3X11.h -- the X11 calls SDL does not make (#732 S1, plan-732 Q2).
//
// Xlib is reached through SDL_LoadObject("libX11.so.6") and function pointers, in one file
// (Sdl3X11.cpp, compiled on Linux only), so this backend adds no DT_NEEDED for it: SDL itself
// opens libX11 the same way. Everything here is for the X11 video driver; callers check
// SDL_GetCurrentVideoDriver() first. Device thread only, as windows are.
//
//   * The visual (Q1, settled by spike S0): every X11 window of the engine, and the GL context's
//     hidden carrier window, is created with SDL_WINDOW_TRANSPARENT, so all of them share the
//     32-bit ARGB visual (one GL context cannot present to a 24-bit and a 32-bit window on Mesa's
//     software rasteriser). A window whose `transparent` is False is held opaque: the device
//     masks alpha writes on its backbuffer, and _NET_WM_OPAQUE_REGION covers the whole window,
//     kept right on every resize (without it the spike's on-screen benchmark lost 3-7%).
//     MCRF_X11_VISUAL=default keeps the 24-bit visual (a diagnosis switch, never a fallback):
//     transparency is then reported absent.
//   * The capability probes: a compositing manager (the owner of _NET_WM_CM_S<screen>), a
//     window manager and the atoms it lists in _NET_SUPPORTED, an ARGB visual.

#if defined(__linux__) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
#define MCRF_SDL3_X11 1
#endif

#include <string>

struct SDL_Window;

namespace mcrf::platform::sdl3::x11 {

// MCRF_X11_VISUAL: unset (or "argb") = every window on the ARGB visual; "default" = SDL's own
// choice (24-bit). Any other value throws render::DeviceError naming the two (as MCRF_GL does).
// Read once.
bool argbVisual();

// libX11 could be loaded and has every function used here. false, with the reason in `why`.
bool available(std::string* why);

// The depth of `window`'s X visual (32 on the ARGB visual); 0 when it cannot be read.
int depth(SDL_Window* window);

// Mark `window` opaque to the compositor (_NET_WM_OPAQUE_REGION = the whole window, and
// _NET_WM_BYPASS_COMPOSITOR as SDL sets it for a normal window), or translucent (the region
// removed, and _NET_WM_BYPASS_COMPOSITOR = 2: a translucent window must be composited).
// Call again after every size change of an opaque window.
void setOpaque(SDL_Window* window, bool opaque);

// "" when a compositing manager runs on the default screen, else why not (one clause).
std::string compositor();
// "" when a running window manager lists `atom` in _NET_SUPPORTED, else why not.
std::string wmSupports(const char* atom);
// "" when the display has a 32-bit TrueColor visual, else why not.
std::string argbVisualAvailable();

} // namespace mcrf::platform::sdl3::x11
