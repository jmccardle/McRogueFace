#include "Display.h"
#include "platform/Platform.h"   // platform::displayAvailable

namespace mcrf {

NoDisplayError::NoDisplayError(const std::string& what) : std::runtime_error(what) {}

bool display_available()
{
    // The backend's answer (Platform.h), asked once: the engine links no window-system library
    // (#732: SDL opens X11 or Wayland itself, with dlopen).
    static const bool available = platform::displayAvailable();
    return available;
}

std::string no_display_message(const char* what)
{
    return std::string(what) + " needs a display, and none is available (neither an X server "
           "(DISPLAY) nor a Wayland compositor (WAYLAND_DISPLAY) can be reached). Pure-Python work "
           "runs without one; to render headlessly, run under a virtual display: xvfb-run -a "
           "mcrogueface ...";
}

void require_display(const char* what)
{
    if (!display_available()) throw NoDisplayError(no_display_message(what));
}

bool require_display_py(const char* what)
{
    if (display_available()) return true;
    PyErr_SetString(PyExc_RuntimeError, no_display_message(what).c_str());
    return false;
}

} // namespace mcrf
