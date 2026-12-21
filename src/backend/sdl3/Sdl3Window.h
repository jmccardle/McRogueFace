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

// Vsync and the frame limit are the window's settings (Platform.h) but take effect when the
// device presents (#731 B3 leaves both to it):
//   * applyVsync(window): sets the swap interval the window asks for on the GL context that is
//     current. Call it once the device's context is made current on this window (setVsync()
//     applies it itself while a context is current). false, with a warnOnce, when the driver
//     refuses; the window's vsync() then reads false.
//   * waitForFrameLimit(window): call right after each swap; sleeps out what is left of
//     1/framerateLimit() since the previous call, as SFML's display() did. No-op at limit 0.
bool applyVsync(Window& window);
void waitForFrameLimit(Window& window);

// #732 S1. The native window behind a platform window can be re-created in place (a style SDL
// sets only at creation: Platform.h). The render device keeps its surfaces' windows by
// SDL_WindowID and its GL context may live on that window, so the platform tells it, through the
// one listener the device registers (null: none):
//   * nativeWindowGoing(id): the SDL window `id` is about to be destroyed; a context made on it
//     must move off it now (GLContext::rehome()). May throw: the window is then kept.
//   * nativeWindowReplaced(old_id, new_id): its replacement exists, same pixel format; surfaces
//     naming old_id name new_id, and a context that lived on the old window moves onto it.
class NativeWindowListener {
public:
    virtual void nativeWindowGoing(std::uint32_t id) = 0;
    virtual void nativeWindowReplaced(std::uint32_t old_id, std::uint32_t new_id) = 0;

protected:
    ~NativeWindowListener() = default;
};
void setNativeWindowListener(NativeWindowListener* listener);

// The flags every SDL window the backend makes needs for the shared visual (Sdl3X11.h):
// SDL_WINDOW_TRANSPARENT when the video driver is X11 and MCRF_X11_VISUAL allows the ARGB visual
// (SDL picks the 32-bit visual for it), else 0. Call it once video is up: it reads the current
// driver and starts nothing. The window and both GL carrier sites use it.
std::uint64_t visualWindowFlags();

// #732 S1 (Q3): called by the device right before each swap of `window`; the first maps the
// window unless the engine hid it.
void presenting(Window& window);

// SDL is initialised lazily, one subsystem at a time, when something first needs it: a run that
// never opens a window needs no display. Throws mcrf::NoDisplayError with SDL's message when
// the video subsystem cannot start. Counted by SDL; quitVideo() releases one reference.
void initVideo();
void quitVideo();

} // namespace mcrf::platform::sdl3
