// EngineWindow.cpp -- the Python half of a window's lifetime (#731 B6). See EngineWindow.h.
#include "EngineWindow.h"

namespace mcrf {

EngineWindow::~EngineWindow()
{
    releasePython();
    if (serial) unregister_wrapper(serial);   // a no-op once the interpreter is gone
}

void EngineWindow::syncIdentityPin(bool pinned)
{
    identity_pin.sync(pinned, serial);
}

void EngineWindow::releasePython()
{
    if (python_alive()) {
        Py_CLEAR(on_focus);
        Py_CLEAR(on_unfocus);
    } else {   // the interpreter is gone, and the objects with it
        on_focus = on_unfocus = nullptr;
    }
    identity_pin.release();
}

} // namespace mcrf
