// PyTray.cpp -- mcrfpy.Tray, TrayEntry, TrayMenu (#732 S4a). See PyTray.h.
#include "PyTray.h"

#include "GameEngine.h"
#include "McRFPy_API.h"
#include "McRFPy_Doc.h"
#include "Capability.h"   // warnOnce
#include "PyTexture.h"
#include "render/Image.h"
#include "render/Texture.h"   // render::onDeviceThread

#include <algorithm>
#include <functional>
#include <new>
#include <unordered_map>

namespace P = mcrf::platform;

namespace {

// Every open tray, oldest first (mcrfpy.trays), and its entries by id (for the click queue).
std::vector<std::shared_ptr<mcrf::TrayData>>& openTrays()
{
    static std::vector<std::shared_ptr<mcrf::TrayData>> trays;
    return trays;
}

std::unordered_map<P::TrayEntryId, std::weak_ptr<mcrf::TrayEntryData>>& entriesById()
{
    static std::unordered_map<P::TrayEntryId, std::weak_ptr<mcrf::TrayEntryData>> entries;
    return entries;
}

const char* const kClosed = "the tray is closed";

// Runs `work` on the device thread (SDL's tray calls are main-thread only): at once there, or
// for a thread holding mcrfpy.lock() through GameEngine::runOnDeviceThread. A platform failure
// (TrayError) becomes RuntimeError, any other C++ exception SystemError: none reaches CPython.
// false with a Python error set.
bool onDevice(const char* what, const std::function<void()>& work)
{
    GameEngine* game = McRFPy_API::game;
    if (!game) {
        PyErr_Format(PyExc_RuntimeError, "%s: no game engine is running", what);
        return false;
    }
    if (!mcrf::render::onDeviceThread() && !FrameLock::heldByCurrentThread()) {
        PyErr_Format(PyExc_RuntimeError,
            "%s: called on a thread other than the engine's main thread without holding "
            "mcrfpy.lock(); tray calls run on the main thread, which makes them for a thread "
            "inside a `with mcrfpy.lock():` block", what);
        return false;
    }
    return game->runOnDeviceThread(what, [&] {
        try {
            work();
            return true;
        } catch (const P::TrayError& e) {
            PyErr_SetString(PyExc_RuntimeError, e.what());
            return false;
        } catch (const std::exception& e) {
            PyErr_Format(PyExc_SystemError, "%s: internal error: %s", what, e.what());
            return false;
        } catch (...) {
            PyErr_Format(PyExc_SystemError, "%s: internal error (an unknown C++ exception)", what);
            return false;
        }
    });
}

// The tray of an entry or menu, if it is still open; else RuntimeError.
std::shared_ptr<mcrf::TrayData> liveTray(const std::weak_ptr<mcrf::TrayData>& weak)
{
    auto tray = weak.lock();
    if (!tray || !tray->native) {
        PyErr_SetString(PyExc_RuntimeError, kClosed);
        return nullptr;
    }
    return tray;
}

// An icon argument (a Texture, or an image file's path) as pixels. false with a Python error.
bool iconImage(PyObject* icon, mcrf::Image& out)
{
    if (PyObject_TypeCheck(icon, &mcrfpydef::PyTextureType)) {
        auto& tex = ((PyTextureObject*)icon)->data;
        if (!tex) {
            PyErr_SetString(PyExc_ValueError, "icon: the Texture is not initialised");
            return false;
        }
        out = tex->pixelImage();
        if (!out.pixels()) {
            PyErr_SetString(PyExc_ValueError, "icon: the Texture has no pixels");
            return false;
        }
        return true;
    }
    if (PyUnicode_Check(icon)) {
        const char* path = PyUnicode_AsUTF8(icon);
        if (!path) return false;
        std::string error;
        if (!out.loadFromFile(path, &error)) {
            PyErr_Format(PyExc_IOError, "Failed to load tray icon from file: %s (%s)", path, error.c_str());
            return false;
        }
        return true;
    }
    PyErr_Format(PyExc_TypeError, "icon must be a Texture or a file path (str), not %s",
                 Py_TYPE(icon)->tp_name);
    return false;
}

bool checkCallable(PyObject* value, const char* what)
{
    if (value && value != Py_None && !PyCallable_Check(value)) {
        PyErr_Format(PyExc_TypeError, "%s must be callable or None", what);
        return false;
    }
    return true;
}

// Release what a menu holds: callbacks, pins, the id table's entries. Recursive.
void releaseMenu(mcrf::TrayMenuData& menu)
{
    for (auto& e : menu.entries) {
        entriesById().erase(e->id);
        if (mcrf::python_alive()) {
            Py_CLEAR(e->on_click);
            e->pin.release();
        }
    }
    for (auto& sub : menu.submenus) releaseMenu(*sub);
    if (mcrf::python_alive()) menu.pin.release();
}

// Forget one tray whose native icon is closed already: every Python reference it held. `tray` by
// value: releasing the pins may free the wrappers, and with them the last other owner.
void releaseTray(std::shared_ptr<mcrf::TrayData> tray)
{
    if (!tray->native) return;
    tray->native.reset();
    auto& open = openTrays();
    open.erase(std::remove(open.begin(), open.end(), tray), open.end());
    if (tray->menu) releaseMenu(*tray->menu);
    if (mcrf::python_alive()) {
        Py_CLEAR(tray->icon);
        tray->pin.release();
    }
}

// An entry or submenu added to `menu`. Returns the new wrapper (TrayEntry or TrayMenu), or
// nullptr with an error set.
PyObject* addEntry(const std::shared_ptr<mcrf::TrayMenuData>& menu, P::TrayEntryKind kind,
                   const std::string& label, bool checked, bool enabled, PyObject* on_click)
{
    auto tray = liveTray(menu->tray);
    if (!tray) return nullptr;
    P::TrayEntryId id = 0;
    if (!onDevice("Tray.add", [&] {
            id = tray->native->add(menu->id, kind, label, checked);
            if (!enabled) tray->native->setEnabled(id, false);
        })) return nullptr;
    if (kind == P::TrayEntryKind::Separator) Py_RETURN_NONE;

    auto entry = std::make_shared<mcrf::TrayEntryData>();
    entry->id = id;
    entry->kind = kind;
    entry->tray = tray;
    menu->entries.push_back(entry);
    entriesById()[id] = entry;
    if (on_click && on_click != Py_None) entry->on_click = Py_NewRef(on_click);
    if (kind != P::TrayEntryKind::Submenu) return PyTrayEntry::pyobject_for(entry);

    auto sub = std::make_shared<mcrf::TrayMenuData>();
    sub->id = id;
    sub->tray = tray;
    menu->submenus.push_back(sub);
    return PyTrayMenu::pyobject_for(sub);
}

// add / add_separator / add_submenu, shared by Tray and TrayMenu.
PyObject* menuAdd(const std::shared_ptr<mcrf::TrayMenuData>& menu, PyObject* args, PyObject* kwds)
{
    static const char* kw[] = {"label", "on_click", "checked", "enabled", nullptr};
    const char* label = nullptr;
    PyObject* on_click = Py_None;
    PyObject* checked = Py_None;
    int enabled = 1;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "s|OOp", const_cast<char**>(kw), &label,
                                     &on_click, &checked, &enabled))
        return nullptr;
    if (!checkCallable(on_click, "on_click")) return nullptr;
    if (checked != Py_None && !PyBool_Check(checked)) {
        PyErr_SetString(PyExc_TypeError, "checked must be a bool (a checkbox entry) or None (a plain entry)");
        return nullptr;
    }
    const auto kind = checked == Py_None ? P::TrayEntryKind::Button : P::TrayEntryKind::Checkbox;
    return addEntry(menu, kind, label, checked == Py_True, enabled != 0, on_click);
}

PyObject* menuAddSeparator(const std::shared_ptr<mcrf::TrayMenuData>& menu)
{
    return addEntry(menu, P::TrayEntryKind::Separator, "", false, true, nullptr);
}

PyObject* menuAddSubmenu(const std::shared_ptr<mcrf::TrayMenuData>& menu, PyObject* args, PyObject* kwds)
{
    static const char* kw[] = {"label", "enabled", nullptr};
    const char* label = nullptr;
    int enabled = 1;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "s|p", const_cast<char**>(kw), &label, &enabled))
        return nullptr;
    return addEntry(menu, P::TrayEntryKind::Submenu, label, false, enabled != 0, nullptr);
}

// The entry `id` of a live tray: a label / enabled / checked read or write.
template <typename F>
bool withEntry(const std::weak_ptr<mcrf::TrayData>& weak, P::TrayEntryId id, const char* what, F&& f)
{
    auto tray = liveTray(weak);
    if (!tray) return false;
    return onDevice(what, [&] { f(*tray->native, id); });
}

PyObject* getLabel(const std::weak_ptr<mcrf::TrayData>& tray, P::TrayEntryId id)
{
    std::string label;
    if (!withEntry(tray, id, "label", [&](P::Tray& t, P::TrayEntryId i) { label = t.label(i); })) return nullptr;
    return PyUnicode_FromStringAndSize(label.data(), Py_ssize_t(label.size()));
}

int setLabel(const std::weak_ptr<mcrf::TrayData>& tray, P::TrayEntryId id, PyObject* value)
{
    if (!value || !PyUnicode_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "label must be a str");
        return -1;
    }
    const char* text = PyUnicode_AsUTF8(value);
    if (!text) return -1;
    const std::string label = text;
    return withEntry(tray, id, "label", [&](P::Tray& t, P::TrayEntryId i) { t.setLabel(i, label); }) ? 0 : -1;
}

PyObject* getEnabled(const std::weak_ptr<mcrf::TrayData>& tray, P::TrayEntryId id)
{
    bool enabled = false;
    if (!withEntry(tray, id, "enabled", [&](P::Tray& t, P::TrayEntryId i) { enabled = t.enabled(i); })) return nullptr;
    return PyBool_FromLong(enabled);
}

int setEnabled(const std::weak_ptr<mcrf::TrayData>& tray, P::TrayEntryId id, PyObject* value)
{
    if (!value || !PyBool_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "enabled must be a bool");
        return -1;
    }
    const bool enabled = value == Py_True;
    return withEntry(tray, id, "enabled", [&](P::Tray& t, P::TrayEntryId i) { t.setEnabled(i, enabled); }) ? 0 : -1;
}

} // namespace

// -- C++ objects --

mcrf::TrayEntryData::~TrayEntryData() { if (serial) mcrf::unregister_wrapper(serial); }
mcrf::TrayMenuData::~TrayMenuData() { if (serial) mcrf::unregister_wrapper(serial); }
mcrf::TrayData::~TrayData()
{
    // `native`, if still set, removes its icon in its own destructor (never reached while the
    // engine holds the tray: open trays are held).
    if (serial) mcrf::unregister_wrapper(serial);
}

bool mcrf::trayCapability(std::string* why)
{
    // The reasons that load nothing first: what the build lacks (the null backend, the web; the
    // more lasting reason), then --headless. Only a run that could have a tray loads the system's
    // libraries to see whether they are installed (Linux: AppIndicator and GTK 3). With no engine
    // (mcrogueface --capabilities) the answer is a windowed run's, as for the window rows.
    if (!P::trayInBuild(why)) return false;
    GameEngine* game = McRFPy_API::game;
    if (game && game->isHeadless()) {
        if (why) *why = "the run is headless (--headless): a tray icon needs the window system";
        return false;
    }
    return P::trayAvailable(why);
}

// -- Tray --

PyObject* PyTray::pynew(PyTypeObject* type, PyObject*, PyObject*)
{
    auto* self = (PyTrayObject*)type->tp_alloc(type, 0);
    if (!self) return nullptr;
    new (&self->data) std::shared_ptr<mcrf::TrayData>();
    self->weakreflist = nullptr;
    return (PyObject*)self;
}

int PyTray::init(PyTrayObject* self, PyObject* args, PyObject* kwds)
{
    static const char* kw[] = {"icon", "tooltip", nullptr};
    PyObject* icon = nullptr;
    const char* tooltip = "";
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "O|s", const_cast<char**>(kw), &icon, &tooltip))
        return -1;
    if (self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Tray.__init__: this tray was already made");
        return -1;
    }
    std::string why;
    if (!mcrf::trayCapability(&why)) {
        // The sentence mcrfpy.capabilities.why("tray") gives (Capabilities.h).
        PyErr_Format(PyExc_RuntimeError, "tray is not available: %s", why.c_str());
        return -1;
    }
    mcrf::Image image;
    if (!iconImage(icon, image)) return -1;

    auto tray = std::make_shared<mcrf::TrayData>();
    tray->tooltip = tooltip;
    if (!onDevice("Tray()", [&] { tray->native = P::createTray(image, tray->tooltip); })) return -1;
    if (!tray->tooltip.empty() && !tray->native->tooltipShown())
        mcrf::warnOnce("tray tooltips", "AppIndicator, the Linux tray, shows none; Tray.tooltip is kept but not displayed");
    tray->icon = Py_NewRef(icon);
    tray->menu = std::make_shared<mcrf::TrayMenuData>();
    tray->menu->tray = tray;
    self->data = tray;
    if (mcrf::register_wrapper(tray->serial, (PyObject*)self) < 0) {
        PyObject* raised = PyErr_GetRaisedException();
        if (!onDevice("Tray()", [&] { tray->native->close(); })) PyErr_Clear();   // keep the first error
        releaseTray(tray);
        PyErr_SetRaisedException(raised);
        return -1;
    }
    tray->pin.sync(true, tray->serial);
    openTrays().push_back(tray);
    return 0;
}

void PyTray::dealloc(PyTrayObject* self)
{
    // An open tray's pin keeps its wrapper; this is a closed (or never made) one.
    if (self->weakreflist) PyObject_ClearWeakRefs((PyObject*)self);
    self->data.~shared_ptr();
    Py_TYPE(self)->tp_free((PyObject*)self);
}

PyObject* PyTray::repr(PyTrayObject* self)
{
    if (!self->data) return PyUnicode_FromString("<Tray (not made)>");
    if (!self->data->native) return PyUnicode_FromString("<Tray (closed)>");
    return PyUnicode_FromFormat("<Tray tooltip=%R entries=%zd>",
                                mcrf::PyRef(PyUnicode_FromString(self->data->tooltip.c_str())).get(),
                                Py_ssize_t(self->data->menu->entries.size()));
}

static std::shared_ptr<mcrf::TrayData> liveSelf(PyTrayObject* self)
{
    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Tray.__init__ was not called");
        return nullptr;
    }
    if (!self->data->native) {
        PyErr_SetString(PyExc_RuntimeError, kClosed);
        return nullptr;
    }
    return self->data;
}

static PyObject* tray_add(PyTrayObject* self, PyObject* args, PyObject* kwds)
{
    auto tray = liveSelf(self);
    return tray ? menuAdd(tray->menu, args, kwds) : nullptr;
}

static PyObject* tray_add_separator(PyTrayObject* self, PyObject*)
{
    auto tray = liveSelf(self);
    return tray ? menuAddSeparator(tray->menu) : nullptr;
}

static PyObject* tray_add_submenu(PyTrayObject* self, PyObject* args, PyObject* kwds)
{
    auto tray = liveSelf(self);
    return tray ? menuAddSubmenu(tray->menu, args, kwds) : nullptr;
}

static PyObject* tray_close(PyTrayObject* self, PyObject*)
{
    if (!self->data || !self->data->native) Py_RETURN_NONE;   // idempotent
    std::shared_ptr<mcrf::TrayData> tray = self->data;
    if (!onDevice("Tray.close", [&] { tray->native->close(); })) return nullptr;
    releaseTray(tray);
    Py_RETURN_NONE;
}

static PyObject* tray_get_icon(PyTrayObject* self, void*)
{
    auto tray = liveSelf(self);
    return tray ? Py_NewRef(tray->icon) : nullptr;
}

static int tray_set_icon(PyTrayObject* self, PyObject* value, void*)
{
    auto tray = liveSelf(self);
    if (!tray) return -1;
    if (!value) {
        PyErr_SetString(PyExc_TypeError, "icon cannot be deleted");
        return -1;
    }
    mcrf::Image image;
    if (!iconImage(value, image)) return -1;
    if (!onDevice("Tray.icon", [&] { tray->native->setIcon(image); })) return -1;
    Py_SETREF(tray->icon, Py_NewRef(value));
    return 0;
}

static PyObject* tray_get_tooltip(PyTrayObject* self, void*)
{
    auto tray = liveSelf(self);
    return tray ? PyUnicode_FromStringAndSize(tray->tooltip.data(), Py_ssize_t(tray->tooltip.size())) : nullptr;
}

static int tray_set_tooltip(PyTrayObject* self, PyObject* value, void*)
{
    auto tray = liveSelf(self);
    if (!tray) return -1;
    if (!value || !PyUnicode_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "tooltip must be a str");
        return -1;
    }
    const char* text = PyUnicode_AsUTF8(value);
    if (!text) return -1;
    const std::string tooltip = text;
    if (!onDevice("Tray.tooltip", [&] { tray->native->setTooltip(tooltip); })) return -1;
    tray->tooltip = tooltip;
    if (!tooltip.empty() && !tray->native->tooltipShown())
        mcrf::warnOnce("tray tooltips", "AppIndicator, the Linux tray, shows none; Tray.tooltip is kept but not displayed");
    return 0;
}

static PyObject* tray_get_closed(PyTrayObject* self, void*)
{
    return PyBool_FromLong(!self->data || !self->data->native);
}

static PyObject* tray_get_entries(PyTrayObject* self, void*)
{
    auto tray = liveSelf(self);
    if (!tray) return nullptr;
    mcrf::PyRef out(PyTuple_New(Py_ssize_t(tray->menu->entries.size())));
    if (!out) return nullptr;
    // Entries and submenus in menu order: a submenu's entry is shown as its TrayMenu.
    Py_ssize_t i = 0;
    for (auto& e : tray->menu->entries) {
        PyObject* item = nullptr;
        if (e->kind == P::TrayEntryKind::Submenu) {
            for (auto& sub : tray->menu->submenus)
                if (sub->id == e->id) item = PyTrayMenu::pyobject_for(sub);
        } else {
            item = PyTrayEntry::pyobject_for(e);
        }
        if (!item) return nullptr;
        PyTuple_SET_ITEM(out.get(), i++, item);
    }
    return out.release();
}

PyGetSetDef PyTray::getsetters[] = {
    {"icon", (getter)tray_get_icon, (setter)tray_set_icon,
     MCRF_PROPERTY(icon, "The icon (Texture | str): what was given, a Texture or an image file's path. "
                         "Assigning either replaces the icon shown."), NULL},
    {"tooltip", (getter)tray_get_tooltip, (setter)tray_set_tooltip,
     MCRF_PROPERTY(tooltip, "Hover text (str). Not shown on Linux: AppIndicator has no tooltips "
                            "(a warning says so once)."), NULL},
    {"closed", (getter)tray_get_closed, NULL,
     MCRF_PROPERTY(closed, "True once close() was called or the run ended (bool, read-only). Every "
                           "other property and method of a closed tray raises RuntimeError."), NULL},
    {"entries", (getter)tray_get_entries, NULL,
     MCRF_PROPERTY(entries, "The top menu's entries in order (tuple, read-only): TrayEntry and "
                            "TrayMenu objects; separators are not listed."), NULL},
    {NULL}};

PyMethodDef PyTray::methods[] = {
    {"add", (PyCFunction)tray_add, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Tray, add,
         MCRF_SIG("(label: str, on_click: Callable[[TrayEntry], Any] | None = None, checked: bool | None = None, enabled: bool = True)", "TrayEntry"),
         MCRF_DESC("Append an entry to the menu. With checked=True or False it is a checkbox: a click toggles it before on_click runs."),
         MCRF_ARGS_START
         MCRF_ARG("label", "The entry's text")
         MCRF_ARG("on_click", "Called as on_click(entry) after the frame's input when the entry is clicked")
         MCRF_ARG("checked", "None for a plain entry; a bool makes a checkbox entry in that state")
         MCRF_ARG("enabled", "False shows it greyed out; it cannot be clicked")
         MCRF_RETURNS("The new TrayEntry")
         MCRF_RAISES("RuntimeError", "The tray is closed")
     )},
    {"add_separator", (PyCFunction)tray_add_separator, METH_NOARGS,
     MCRF_METHOD(Tray, add_separator,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Append a separator line to the menu."),
         MCRF_RAISES("RuntimeError", "The tray is closed")
     )},
    {"add_submenu", (PyCFunction)tray_add_submenu, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Tray, add_submenu,
         MCRF_SIG("(label: str, enabled: bool = True)", "TrayMenu"),
         MCRF_DESC("Append an entry that opens a submenu."),
         MCRF_ARGS_START
         MCRF_ARG("label", "The entry's text")
         MCRF_ARG("enabled", "False shows it greyed out")
         MCRF_RETURNS("The submenu, a TrayMenu, with add(), add_separator() and add_submenu()")
         MCRF_RAISES("RuntimeError", "The tray is closed")
     )},
    {"close", (PyCFunction)tray_close, METH_NOARGS,
     MCRF_METHOD(Tray, close,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Remove the icon and its menu, and release every callback. Closing a closed tray does nothing."),
         MCRF_NOTE("The engine closes every open tray when the run ends.")
     )},
    {NULL}};

PyObject* PyTray::open_trays()
{
    const auto& open = openTrays();
    mcrf::PyRef out(PyTuple_New(Py_ssize_t(open.size())));
    if (!out) return nullptr;
    for (size_t i = 0; i < open.size(); ++i) {
        PyObject* w = mcrf::live_wrapper(open[i]->serial);   // pinned while open
        if (!w) {
            PyErr_SetString(PyExc_SystemError, "an open tray has no wrapper");
            return nullptr;
        }
        PyTuple_SET_ITEM(out.get(), Py_ssize_t(i), w);
    }
    return out.release();
}

void PyTray::dispatchClicks()
{
    // Only the clicks queued before this call: one a callback causes (a test hook's click) waits
    // for the next frame, as every input does.
    std::vector<P::TrayEntryId> clicks;
    for (P::TrayEntryId id = 0; P::pollTrayClick(id);) clicks.push_back(id);
    for (P::TrayEntryId id : clicks) {
        if (McRFPy_API::exitPending()) break;
        auto it = entriesById().find(id);
        if (it == entriesById().end()) continue;    // its tray closed after the click
        auto entry = it->second.lock();
        if (!entry || !entry->on_click) continue;
        mcrf::PyRef fn(Py_NewRef(entry->on_click));   // the callback may clear it (close())
        mcrf::PyRef arg(PyTrayEntry::pyobject_for(entry));
        if (!arg) {
            mcrf::print_callback_error("TrayEntry.on_click");
            continue;
        }
        mcrf::PyRef result(PyObject_CallOneArg(fn.get(), arg.get()));
        if (!result) mcrf::print_callback_error("TrayEntry.on_click");
    }
}

void PyTray::closeAll()
{
    auto open = openTrays();   // a copy: releaseTray edits the list
    for (auto& tray : open) {
        tray->native->close();
        releaseTray(tray);
    }
}

// -- TrayEntry --

PyObject* PyTrayEntry::pyobject_for(const std::shared_ptr<mcrf::TrayEntryData>& entry)
{
    PyObject* w = mcrf::cached_wrapper<PyTrayEntryObject>(entry->serial, &mcrfpydef::PyTrayEntryType,
        [&](PyTrayEntryObject* obj) {
            new (&obj->data) std::shared_ptr<mcrf::TrayEntryData>(entry);
            obj->weakreflist = nullptr;
        });
    // Pinned while its tray is open.
    auto tray = entry->tray.lock();
    if (w && tray && tray->native) entry->pin.sync(true, entry->serial);
    return w;
}

void PyTrayEntry::dealloc(PyTrayEntryObject* self)
{
    if (self->weakreflist) PyObject_ClearWeakRefs((PyObject*)self);
    self->data.~shared_ptr();
    Py_TYPE(self)->tp_free((PyObject*)self);
}

PyObject* PyTrayEntry::repr(PyTrayEntryObject* self)
{
    auto tray = self->data->tray.lock();
    if (!tray || !tray->native) return PyUnicode_FromString("<TrayEntry (tray closed)>");
    PyObject* label = getLabel(self->data->tray, self->data->id);
    if (!label) return nullptr;
    PyObject* r = PyUnicode_FromFormat("<TrayEntry %R>", label);
    Py_DECREF(label);
    return r;
}

bool PyTrayEntry::click(PyObject* entry)
{
    if (!PyObject_TypeCheck(entry, &mcrfpydef::PyTrayEntryType)) {
        PyErr_SetString(PyExc_TypeError, "tray_click: expected a TrayEntry");
        return false;
    }
    auto& data = ((PyTrayEntryObject*)entry)->data;
    return withEntry(data->tray, data->id, "tray_click", [](P::Tray& t, P::TrayEntryId i) { t.click(i); });
}

static PyObject* entry_get_label(PyTrayEntryObject* self, void*) { return getLabel(self->data->tray, self->data->id); }
static int entry_set_label(PyTrayEntryObject* self, PyObject* v, void*) { return setLabel(self->data->tray, self->data->id, v); }
static PyObject* entry_get_enabled(PyTrayEntryObject* self, void*) { return getEnabled(self->data->tray, self->data->id); }
static int entry_set_enabled(PyTrayEntryObject* self, PyObject* v, void*) { return setEnabled(self->data->tray, self->data->id, v); }

static PyObject* entry_get_checked(PyTrayEntryObject* self, void*)
{
    if (!liveTray(self->data->tray)) return nullptr;
    if (self->data->kind != P::TrayEntryKind::Checkbox) Py_RETURN_NONE;
    bool checked = false;
    if (!withEntry(self->data->tray, self->data->id, "checked",
                   [&](P::Tray& t, P::TrayEntryId i) { checked = t.checked(i); })) return nullptr;
    return PyBool_FromLong(checked);
}

static int entry_set_checked(PyTrayEntryObject* self, PyObject* value, void*)
{
    if (!liveTray(self->data->tray)) return -1;
    if (self->data->kind != P::TrayEntryKind::Checkbox) {
        PyErr_SetString(PyExc_ValueError, "checked: this entry is not a checkbox (add it with checked=True or False)");
        return -1;
    }
    if (!value || !PyBool_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "checked must be a bool");
        return -1;
    }
    const bool checked = value == Py_True;
    return withEntry(self->data->tray, self->data->id, "checked",
                     [&](P::Tray& t, P::TrayEntryId i) { t.setChecked(i, checked); }) ? 0 : -1;
}

static PyObject* entry_get_on_click(PyTrayEntryObject* self, void*)
{
    if (!liveTray(self->data->tray)) return nullptr;
    return Py_NewRef(self->data->on_click ? self->data->on_click : Py_None);
}

static int entry_set_on_click(PyTrayEntryObject* self, PyObject* value, void*)
{
    if (!liveTray(self->data->tray)) return -1;
    if (!value) value = Py_None;
    if (!checkCallable(value, "on_click")) return -1;
    Py_XSETREF(self->data->on_click, value == Py_None ? nullptr : Py_NewRef(value));
    return 0;
}

PyGetSetDef PyTrayEntry::getsetters[] = {
    {"label", (getter)entry_get_label, (setter)entry_set_label,
     MCRF_PROPERTY(label, "The entry's text (str)."), NULL},
    {"enabled", (getter)entry_get_enabled, (setter)entry_set_enabled,
     MCRF_PROPERTY(enabled, "Whether it can be clicked (bool); a disabled entry is greyed out."), NULL},
    {"checked", (getter)entry_get_checked, (setter)entry_set_checked,
     MCRF_PROPERTY(checked, "A checkbox entry's state (bool | None): None for a plain entry, where "
                            "assigning raises ValueError. A user's click toggles it before on_click runs."), NULL},
    {"on_click", (getter)entry_get_on_click, (setter)entry_set_on_click,
     MCRF_PROPERTY(on_click, "Click callback (Callable | None): called as on_click(entry) after the "
                             "frame's input when the entry is clicked. Its return is not read; a raise "
                             "fails the run as any callback's does."), NULL},
    {NULL}};

// -- TrayMenu --

PyObject* PyTrayMenu::pyobject_for(const std::shared_ptr<mcrf::TrayMenuData>& menu)
{
    PyObject* w = mcrf::cached_wrapper<PyTrayMenuObject>(menu->serial, &mcrfpydef::PyTrayMenuType,
        [&](PyTrayMenuObject* obj) {
            new (&obj->data) std::shared_ptr<mcrf::TrayMenuData>(menu);
            obj->weakreflist = nullptr;
        });
    auto tray = menu->tray.lock();
    if (w && tray && tray->native) menu->pin.sync(true, menu->serial);
    return w;
}

void PyTrayMenu::dealloc(PyTrayMenuObject* self)
{
    if (self->weakreflist) PyObject_ClearWeakRefs((PyObject*)self);
    self->data.~shared_ptr();
    Py_TYPE(self)->tp_free((PyObject*)self);
}

PyObject* PyTrayMenu::repr(PyTrayMenuObject* self)
{
    auto tray = self->data->tray.lock();
    if (!tray || !tray->native) return PyUnicode_FromString("<TrayMenu (tray closed)>");
    PyObject* label = getLabel(self->data->tray, self->data->id);
    if (!label) return nullptr;
    PyObject* r = PyUnicode_FromFormat("<TrayMenu %R entries=%zd>", label,
                                       Py_ssize_t(self->data->entries.size()));
    Py_DECREF(label);
    return r;
}

static PyObject* menu_add(PyTrayMenuObject* self, PyObject* args, PyObject* kwds) { return menuAdd(self->data, args, kwds); }
static PyObject* menu_add_separator(PyTrayMenuObject* self, PyObject*) { return menuAddSeparator(self->data); }
static PyObject* menu_add_submenu(PyTrayMenuObject* self, PyObject* args, PyObject* kwds) { return menuAddSubmenu(self->data, args, kwds); }
static PyObject* menu_get_label(PyTrayMenuObject* self, void*) { return getLabel(self->data->tray, self->data->id); }
static int menu_set_label(PyTrayMenuObject* self, PyObject* v, void*) { return setLabel(self->data->tray, self->data->id, v); }
static PyObject* menu_get_enabled(PyTrayMenuObject* self, void*) { return getEnabled(self->data->tray, self->data->id); }
static int menu_set_enabled(PyTrayMenuObject* self, PyObject* v, void*) { return setEnabled(self->data->tray, self->data->id, v); }

static PyObject* menu_get_entries(PyTrayMenuObject* self, void*)
{
    if (!liveTray(self->data->tray)) return nullptr;
    auto& m = *self->data;
    mcrf::PyRef out(PyTuple_New(Py_ssize_t(m.entries.size())));
    if (!out) return nullptr;
    Py_ssize_t i = 0;
    for (auto& e : m.entries) {
        PyObject* item = nullptr;
        if (e->kind == P::TrayEntryKind::Submenu) {
            for (auto& sub : m.submenus)
                if (sub->id == e->id) item = PyTrayMenu::pyobject_for(sub);
        } else {
            item = PyTrayEntry::pyobject_for(e);
        }
        if (!item) return nullptr;
        PyTuple_SET_ITEM(out.get(), i++, item);
    }
    return out.release();
}

PyGetSetDef PyTrayMenu::getsetters[] = {
    {"label", (getter)menu_get_label, (setter)menu_set_label,
     MCRF_PROPERTY(label, "The text of the entry that opens it (str)."), NULL},
    {"enabled", (getter)menu_get_enabled, (setter)menu_set_enabled,
     MCRF_PROPERTY(enabled, "Whether the entry that opens it can be used (bool)."), NULL},
    {"entries", (getter)menu_get_entries, NULL,
     MCRF_PROPERTY(entries, "Its entries in order (tuple, read-only): TrayEntry and TrayMenu "
                            "objects; separators are not listed."), NULL},
    {NULL}};

PyMethodDef PyTrayMenu::methods[] = {
    {"add", (PyCFunction)menu_add, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(TrayMenu, add,
         MCRF_SIG("(label: str, on_click: Callable[[TrayEntry], Any] | None = None, checked: bool | None = None, enabled: bool = True)", "TrayEntry"),
         MCRF_DESC("Append an entry to the submenu; as Tray.add()."),
         MCRF_RETURNS("The new TrayEntry")
         MCRF_RAISES("RuntimeError", "The tray is closed")
     )},
    {"add_separator", (PyCFunction)menu_add_separator, METH_NOARGS,
     MCRF_METHOD(TrayMenu, add_separator,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Append a separator line to the submenu."),
         MCRF_RAISES("RuntimeError", "The tray is closed")
     )},
    {"add_submenu", (PyCFunction)menu_add_submenu, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(TrayMenu, add_submenu,
         MCRF_SIG("(label: str, enabled: bool = True)", "TrayMenu"),
         MCRF_DESC("Append an entry that opens a further submenu."),
         MCRF_RETURNS("The submenu, a TrayMenu")
         MCRF_RAISES("RuntimeError", "The tray is closed")
     )},
    {NULL}};
