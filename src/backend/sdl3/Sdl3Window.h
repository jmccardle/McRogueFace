#pragma once
// #731 B0: the SDL3 backend's own window type, for its device. platform::Window (Platform.h) is
// the engine's interface and names no backend type; the device (Sdl3Device.cpp) needs the
// SDL_Window behind the window Sdl3Platform.cpp made, which this returns.

#include "platform/Platform.h"

struct SDL_Window;

namespace mcrf::platform::sdl3 {

// The SDL_Window behind `window`; nullptr while it is not open. Throws std::logic_error when
// `window` was not made by this backend's createWindow() (one backend per build: it always is).
SDL_Window* sdlWindowOf(Window& window);

// SDL is initialised lazily, one subsystem at a time, when something first needs it: a run that
// never opens a window needs no display. Throws mcrf::NoDisplayError with SDL's message when
// the video subsystem cannot start. Counted by SDL; quitVideo() releases one reference.
void initVideo();
void quitVideo();

} // namespace mcrf::platform::sdl3
