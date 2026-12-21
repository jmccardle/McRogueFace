#pragma once
// #731 B0/B3: the SDL3 backend's own window type, for its device. platform::Window (Platform.h) is
// the engine's interface and names no backend type; the device (Sdl3Device.cpp) needs the
// SDL_Window behind the window Sdl3Platform.cpp made, which this returns.

#include "platform/Platform.h"

#include <cstdint>

struct SDL_Window;

namespace mcrf::platform::sdl3 {

// The SDL_Window behind `window`; nullptr while it is not open. Throws std::logic_error when
// `window` was not made by this backend's createWindow() (one backend per build: it always is).
SDL_Window* sdlWindowOf(Window& window);

// The open window whose SDL_Window has the id `id` (SDL_GetWindowID), or nullptr when no window
// this backend made has it open now: closed, destroyed, or never one of ours. SDL never reuses
// a window id (SDL_GetNextObjectID), so an id names one SDL_Window for the whole run. The device
// keeps its surfaces' windows by id and resolves them here, so a window freed or closed without
// destroySurface() is reported (render::DeviceError), never dereferenced (#731 B6). Device
// thread, as windows are.
Window* windowWithId(std::uint32_t id);

// Vsync is the window's setting (Platform.h) but takes effect when the device presents (#731 B3
// leaves it to it). applyVsync(window) sets the swap interval the window asks for on the GL
// context that is current. Call it once the device's context is made current on this window
// (setVsync() applies it itself while a context is current). false, with a warnOnce, when the
// driver refuses; the window's vsync() then reads false. (The frame limit is the engine's, once
// per frame: platform::Window::waitForFrameLimit(), #732 S5a.)
bool applyVsync(Window& window);
// #732 S5a: whether the window's vsync still has to be applied (applyVsync) on its drawable:
// at first, and after a setVsync() made while the context was current on another window.
bool vsyncPending(Window& window);
// Set a swap interval on the context, which must be current on `window`. THE place an interval
// is set (vsync included): it remembers the last one per drawable and for the context, and calls
// the driver when either differs. false when the driver refuses.
bool setSwapInterval(Window& window, int interval);

// SDL is initialised lazily, one subsystem at a time, when something first needs it: a run that
// never opens a window needs no display. Throws mcrf::NoDisplayError with SDL's message when
// the video subsystem cannot start. Counted by SDL; quitVideo() releases one reference.
void initVideo();
void quitVideo();

} // namespace mcrf::platform::sdl3
