#pragma once
// #451: whether this process can create GL resources.
//
// The desktop build creates every texture through a GL context, which needs a window system
// (X11, or native Wayland) on Linux. Anything that is about to create one checks
// display_available() first and raises instead of failing deep in the backend. The backend
// answers (platform::displayAvailable); the null backend and the web always have what they need.

#include "Python.h"
#include <stdexcept>
#include <string>

namespace mcrf {

struct NoDisplayError : std::runtime_error {
    explicit NoDisplayError(const std::string& what);
};

// Probed once, then cached.
bool display_available();

// The message for `what` needing a display ("rendering a frame", "Texture()", ...).
std::string no_display_message(const char* what);

// Throws NoDisplayError when there is no display.
void require_display(const char* what);

// Python entry points: sets RuntimeError and returns false when there is no display.
bool require_display_py(const char* what);

} // namespace mcrf
