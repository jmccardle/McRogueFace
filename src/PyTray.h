#pragma once
// PyTray.h -- mcrfpy.Tray, TrayEntry and TrayMenu: a tray icon and its menu (#732 S4a).
//
// The native tray is platform::Tray (src/platform/Platform.h; backend/sdl3/Sdl3Tray.cpp). All
// three are identity types (src/PyWrap.h): one wrapper per object, pinned while its tray is open,
// so a callback's `entry` argument is the object add() returned. The engine holds every open tray
// (mcrfpy.trays); close() releases the tray, its entries, their callbacks and the icon, and
// closeAll() does that for every tray at exit (GameEngine::cleanup, release_python_references,
// #468).
//
// A click is queued by the backend (SDL calls the entry's callback from inside its event pump)
// and dispatched by dispatchClicks() after the frame's event poll, each on_click(entry) through
// mcrf::print_callback_error (#569: a raising callback fails the run).

#include "Common.h"
#include "Python.h"
#include "PyWrap.h"
#include "platform/Platform.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace mcrf {

struct TrayData;

struct TrayEntryData {
    ~TrayEntryData();
    uint64_t serial = 0;                       // wrapper cache (#430)
    platform::TrayEntryId id = 0;
    platform::TrayEntryKind kind = platform::TrayEntryKind::Button;
    std::weak_ptr<TrayData> tray;
    PyObject* on_click = nullptr;              // strong; released at close
    PyIdentityPin pin;                         // the wrapper, while the tray is open
};

struct TrayMenuData {
    ~TrayMenuData();
    uint64_t serial = 0;
    platform::TrayEntryId id = 0;              // its Submenu entry; 0: the tray's top menu
    std::weak_ptr<TrayData> tray;
    std::vector<std::shared_ptr<TrayEntryData>> entries;   // in order (separators are not kept)
    std::vector<std::shared_ptr<TrayMenuData>> submenus;
    PyIdentityPin pin;
};

struct TrayData {
    ~TrayData();
    uint64_t serial = 0;
    std::unique_ptr<platform::Tray> native;    // null once closed
    std::shared_ptr<TrayMenuData> menu;        // the top menu
    PyObject* icon = nullptr;                  // what was given (Texture or str); strong
    std::string tooltip;
    PyIdentityPin pin;
};

// Can this run make a tray? false with the reason (one sentence) in `why`, in this order: what
// the build lacks (the null backend, the web), --headless, and only then (Linux) the
// AppIndicator / GTK 3 libraries missing. The first two load nothing; the last loads the
// libraries to find out (platform::trayAvailable). With no engine, a windowed run's answer.
// mcrfpy.capabilities.tray and its why() (Capabilities.cpp) read it.
bool trayCapability(std::string* why);

} // namespace mcrf

typedef struct {
    PyObject_HEAD
    std::shared_ptr<mcrf::TrayData> data;
    PyObject* weakreflist;
} PyTrayObject;

typedef struct {
    PyObject_HEAD
    std::shared_ptr<mcrf::TrayEntryData> data;
    PyObject* weakreflist;
} PyTrayEntryObject;

typedef struct {
    PyObject_HEAD
    std::shared_ptr<mcrf::TrayMenuData> data;
    PyObject* weakreflist;
} PyTrayMenuObject;

class PyTray {
public:
    static PyObject* pynew(PyTypeObject* type, PyObject* args, PyObject* kwds);
    static int init(PyTrayObject* self, PyObject* args, PyObject* kwds);
    static void dealloc(PyTrayObject* self);
    static PyObject* repr(PyTrayObject* self);

    static PyGetSetDef getsetters[];
    static PyMethodDef methods[];

    // The open trays' wrappers, oldest first (mcrfpy.trays). New reference.
    static PyObject* open_trays();
    // Run the queued clicks' on_click callbacks (GameEngine::doFrame, after the event poll).
    static void dispatchClicks();
    // Close every open tray (exit). Safe after the interpreter is gone (then only the native
    // trays are removed).
    static void closeAll();
};

class PyTrayEntry {
public:
    static PyObject* pyobject_for(const std::shared_ptr<mcrf::TrayEntryData>& entry);
    static void dealloc(PyTrayEntryObject* self);
    static PyObject* repr(PyTrayEntryObject* self);
    // _mcrf_testhooks.tray_click: as a user's click (a checkbox toggles; the click is queued).
    // false with a Python error set.
    static bool click(PyObject* entry);

    static PyGetSetDef getsetters[];
};

class PyTrayMenu {
public:
    static PyObject* pyobject_for(const std::shared_ptr<mcrf::TrayMenuData>& menu);
    static void dealloc(PyTrayMenuObject* self);
    static PyObject* repr(PyTrayMenuObject* self);

    static PyGetSetDef getsetters[];
    static PyMethodDef methods[];
};

namespace mcrfpydef {

inline PyTypeObject PyTrayType = {
    .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
    .tp_name = "mcrfpy.Tray",
    .tp_basicsize = sizeof(PyTrayObject),
    .tp_itemsize = 0,
    .tp_dealloc = (destructor)PyTray::dealloc,
    .tp_repr = (reprfunc)PyTray::repr,
    .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE,
    .tp_doc = PyDoc_STR(
        "Tray(icon: Texture | str, tooltip: str = '')\n\n"
        "An icon in the system tray (Windows' notification area, the macOS menu bar, Linux "
        "AppIndicator) with a menu. The engine keeps an open tray (mcrfpy.trays) until close() or "
        "the end of the run. Menu clicks call each entry's on_click(entry) after the frame's input, "
        "like any callback (a raise fails the run).\n\n"
        "Args:\n"
        "    icon: a Texture (its whole image) or the path of an image file.\n"
        "    tooltip: text shown on hover where the system shows one (not on Linux: AppIndicator "
        "has no tooltips).\n\n"
        "Raises:\n"
        "    RuntimeError: the system cannot make a tray: under --headless, on the null backend "
        "and the web, and on Linux without the optional host packages (GTK 3 and "
        "ayatana-appindicator; the message names them). A tray that was made may still be "
        "invisible: some desktops (GNOME without an extension) show no tray icons.\n\n"
        "Example:\n"
        "    tray = mcrfpy.Tray(icon=mcrfpy.default_texture, tooltip='Pet')\n"
        "    tray.add('Quit', on_click=lambda entry: mcrfpy.exit())\n"),
    .tp_weaklistoffset = offsetof(PyTrayObject, weakreflist),
    .tp_methods = nullptr,   // set in McRFPy_API.cpp
    .tp_getset = nullptr,
    .tp_init = (initproc)PyTray::init,
    .tp_new = PyTray::pynew,
};

inline PyTypeObject PyTrayEntryType = {
    .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
    .tp_name = "mcrfpy.TrayEntry",
    .tp_basicsize = sizeof(PyTrayEntryObject),
    .tp_itemsize = 0,
    .tp_dealloc = (destructor)PyTrayEntry::dealloc,
    .tp_repr = (reprfunc)PyTrayEntry::repr,
    .tp_flags = Py_TPFLAGS_DEFAULT,
    .tp_doc = PyDoc_STR(
        "TrayEntry()\n\n"
        "One entry of a tray menu, made by Tray.add() or TrayMenu.add(); not constructed "
        "directly (TypeError). Its properties read and write the system menu; on a closed tray "
        "they raise RuntimeError.\n"),
    .tp_weaklistoffset = offsetof(PyTrayEntryObject, weakreflist),
    .tp_getset = nullptr,
    .tp_new = [](PyTypeObject*, PyObject*, PyObject*) -> PyObject* {
        PyErr_SetString(PyExc_TypeError, "TrayEntry cannot be created directly: use Tray.add()");
        return nullptr;
    },
};

inline PyTypeObject PyTrayMenuType = {
    .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
    .tp_name = "mcrfpy.TrayMenu",
    .tp_basicsize = sizeof(PyTrayMenuObject),
    .tp_itemsize = 0,
    .tp_dealloc = (destructor)PyTrayMenu::dealloc,
    .tp_repr = (reprfunc)PyTrayMenu::repr,
    .tp_flags = Py_TPFLAGS_DEFAULT,
    .tp_doc = PyDoc_STR(
        "TrayMenu()\n\n"
        "A submenu of a tray, made by Tray.add_submenu() or TrayMenu.add_submenu(); not "
        "constructed directly (TypeError). It has add(), add_separator() and add_submenu() as a "
        "Tray does; label and enabled are those of the entry that opens it.\n"),
    .tp_weaklistoffset = offsetof(PyTrayMenuObject, weakreflist),
    .tp_methods = nullptr,
    .tp_getset = nullptr,
    .tp_new = [](PyTypeObject*, PyObject*, PyObject*) -> PyObject* {
        PyErr_SetString(PyExc_TypeError, "TrayMenu cannot be created directly: use Tray.add_submenu()");
        return nullptr;
    },
};

} // namespace mcrfpydef
