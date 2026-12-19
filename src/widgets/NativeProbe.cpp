// #730: mcrfpy._native_probe, a testing hook for the native widget paths Python cannot reach:
// widgets owned by the engine overlay (which is invisible to Python by construction) and the
// native scene-explorer model. It builds and inspects native objects in C++ and returns plain
// Python values (dicts, lists, str): it never makes a Python wrapper for an engine object, so a
// test can also check that the native paths make none. Not API: tests only.
#include "widgets/NativeProbe.h"
#include "EngineOverlay.h"
#include "GameEngine.h"
#include "McRFPy_API.h"
#include "PyWrap.h"
#include "UIFrame.h"
#include "widgets/UIButton.h"
#include "widgets/UIPanel.h"
#include "widgets/UITextArea.h"
#include "widgets/WidgetCommon.h"
#include <iostream>
#include <memory>
#include <string>

namespace {

// Weak: the overlay owns what the probe opened (the probe holds nothing at exit).
struct OverlayPanel {
    std::weak_ptr<UIPanel> panel;
    std::weak_ptr<UITextArea> target;
};
OverlayPanel& overlayPanel()
{
    static OverlayPanel s;
    return s;
}

mcrf::EngineOverlay* overlayOrRaise()
{
    if (!McRFPy_API::game) {
        PyErr_SetString(PyExc_RuntimeError, "_native_probe: no engine");
        return nullptr;
    }
    return &McRFPy_API::game->overlay();
}

int liveWrapper(const UIDrawable* d)
{
    if (!d || d->serial_number == 0) return 0;
    mcrf::PyRef w(mcrf::live_wrapper(d->serial_number));
    return w ? 1 : 0;
}

PyObject* panelOpen(PyObject* args)
{
    const char* action = nullptr;
    float x, y, w, h;
    if (!PyArg_ParseTuple(args, "sffff", &action, &x, &y, &w, &h)) return nullptr;
    auto* overlay = overlayOrRaise();
    if (!overlay) return nullptr;
    try {
        auto panel = UIPanel::create({w, h}, "native");
        panel->position = {x, y};
        auto target = UITextArea::create(UITextArea::Mode::Document, {w - 20.f, h - panel->titleHeight() - 20.f});
        target->position = {10.f, 10.f};
        // N3: an overlay widget's terminal faults are reported, never fail the run.
        target->setErrorSink([](const std::string& msg) { std::cerr << "overlay TextArea: " << msg << std::endl; });
        UIFrame::addChild(panel->content(), target);
        panel->setFocusTarget(target);
        overlay->add(panel);
        overlayPanel() = {panel, target};
    } catch (const std::exception& e) {
        PyErr_Format(PyExc_RuntimeError, "_native_probe: %s", e.what());
        return nullptr;
    }
    Py_RETURN_NONE;
}

PyObject* panelState()
{
    auto panel = overlayPanel().panel.lock();
    auto target = overlayPanel().target.lock();
    if (!panel || !target) {
        PyErr_SetString(PyExc_RuntimeError, "_native_probe: no overlay panel open");
        return nullptr;
    }
    auto* overlay = overlayOrRaise();
    if (!overlay) return nullptr;
    PyObject* d = PyDict_New();
    if (!d) return nullptr;
    bool ok = true;
    ok &= mcrf::dict_steal(d, "x", PyFloat_FromDouble(panel->position.x)) == 0;
    ok &= mcrf::dict_steal(d, "y", PyFloat_FromDouble(panel->position.y)) == 0;
    ok &= mcrf::dict_steal(d, "h", PyFloat_FromDouble(panel->layoutBounds().height)) == 0;
    ok &= mcrf::dict_steal(d, "title_height", PyFloat_FromDouble(panel->titleHeight())) == 0;
    ok &= mcrf::dict_steal(d, "visible", PyBool_FromLong(panel->visible)) == 0;
    ok &= mcrf::dict_steal(d, "minimized", PyBool_FromLong(panel->minimized())) == 0;
    ok &= mcrf::dict_steal(d, "focus_within", PyBool_FromLong(panel->focusWithin())) == 0;
    ok &= mcrf::dict_steal(d, "target_focused", PyBool_FromLong(overlay->focus() == target)) == 0;
    ok &= mcrf::dict_steal(d, "target_text", mcrf::widgets::pyStr(target->text())) == 0;
    if (!ok) {
        Py_DECREF(d);
        return nullptr;
    }
    return d;
}

PyObject* panelWrappers()
{
    auto panel = overlayPanel().panel.lock();
    if (!panel) {
        PyErr_SetString(PyExc_RuntimeError, "_native_probe: no overlay panel open");
        return nullptr;
    }
    int n = liveWrapper(panel.get()) + liveWrapper(overlayPanel().target.lock().get());
    if (auto parts = panel->inputChildren())
        for (const auto& p : *parts) n += liveWrapper(p.get());
    return PyLong_FromLong(n);
}

PyObject* panelRemove()
{
    auto panel = overlayPanel().panel.lock();
    auto* overlay = overlayOrRaise();
    if (!overlay) return nullptr;
    if (panel) overlay->remove(panel);
    overlayPanel() = {};
    Py_RETURN_NONE;
}

}  // namespace

PyObject* mcrf::widgets::native_probe(PyObject*, PyObject* args)
{
    if (PyTuple_GET_SIZE(args) < 1 || !PyUnicode_Check(PyTuple_GET_ITEM(args, 0))) {
        PyErr_SetString(PyExc_TypeError, "_native_probe(action: str, ...)");
        return nullptr;
    }
    const std::string action = PyUnicode_AsUTF8(PyTuple_GET_ITEM(args, 0));
    if (action == "panel_open") return panelOpen(args);
    if (action == "panel_state") return panelState();
    if (action == "panel_wrappers") return panelWrappers();
    if (action == "panel_remove") return panelRemove();
    PyErr_Format(PyExc_ValueError, "_native_probe: unknown action '%s'", action.c_str());
    return nullptr;
}
