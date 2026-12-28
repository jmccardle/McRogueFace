// #730: _mcrf_testhooks, the testing hooks for the native widget paths Python cannot reach:
// widgets owned by the engine overlay (which is invisible to Python by construction) and the
// native scene-explorer model. They build and inspect native objects in C++ and return plain
// Python values (dicts, lists, str): they never make a Python wrapper for an engine object, so a
// test can also check that the native paths make none.
//
// Compiled only with -DMCRF_TEST_HOOKS=ON (CMakeLists.txt), as a builtin module of its own: never
// part of mcrfpy, never in a release or package (runtime.check_no_test_hooks refuses a binary that
// carries this module's name). Tests that import it run only on such a build (tests/run_tests.py).
#include "testhooks/TestHooks.h"
#ifdef MCRF_TEST_HOOKS   // (the fuzz harness shares the source list, without the define)
#include "EngineOverlay.h"
#include "GameEngine.h"
#include "McRFPy_API.h"
#include "McRFPy_Automation.h"   // #732 S2: windowArg
#include "PyWrap.h"
#include "McRFPy_Doc.h"
#include "TerminalLayer.h"
#include "PyTray.h"   // #732 S4a: tray_click
#include "UIFrame.h"
#include "widgets/SceneTreeModel.h"
#include "widgets/UIButton.h"
#include "widgets/UIPanel.h"
#include "widgets/UITreeView.h"
#include "widgets/TreeNode.h"
#include "widgets/UITextArea.h"
#include "widgets/WidgetCommon.h"
#include "devtools/PyExec.h"
#include "devtools/DevTools.h"
#include "devtools/ConsolePanel.h"
#include "devtools/EditorPanel.h"
#include "devtools/ExplorerPanel.h"
#include "render/Texture.h"   // #755
#include "render/text/Font.h"
#include "render/text/TextLayout.h"
#include "testhooks/BackendReference.h"   // #755 S11: the backend's reference side of render_context_probe
#include <cstring>
#include <functional>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {

// Weak: the overlay owns what the probe opened (the probe holds nothing at exit).
struct OverlayPanel {
    std::weak_ptr<UIPanel> panel;
    std::weak_ptr<UITextArea> target;
    int resized = 0;   // #749: resize_hook calls
};
OverlayPanel& overlayPanel()
{
    static OverlayPanel s;
    return s;
}

// Draw `d` into a throwaway render target of `size` (#755 S5), so that its cells are current;
// false with a RuntimeError naming `hook` when the target cannot be made.
bool drawOffscreen(UIDrawable& d, mcrf::Vector2u size, const char* hook)
{
    try {
        const mcrf::render::Target rt = mcrf::render::Target::create(size);
        auto& ctx = McRFPy_API::game->renderContext();
        auto pass = ctx.beginPass(rt, mcrf::Color::Transparent, mcrf::render::View::pixels(size));
        d.render({0.f, 0.f}, ctx);
    } catch (const mcrf::render::DeviceError& e) {
        PyErr_Format(PyExc_RuntimeError, "_mcrf_testhooks.%s: no render target: %s", hook, e.what());
        return false;
    }
    return true;
}

mcrf::EngineOverlay* overlayOrRaise()
{
    if (!McRFPy_API::game) {
        PyErr_SetString(PyExc_RuntimeError, "_mcrf_testhooks: no engine");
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

PyObject* panelOpen(PyObject*, PyObject* args)
{
    float x, y, w, h;
    if (!PyArg_ParseTuple(args, "ffff", &x, &y, &w, &h)) return nullptr;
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
        panel->resize_hook = [](mcrf::Vector2f) { ++overlayPanel().resized; };   // #749
    } catch (const std::exception& e) {
        PyErr_Format(PyExc_RuntimeError, "_mcrf_testhooks: %s", e.what());
        return nullptr;
    }
    Py_RETURN_NONE;
}

PyObject* panelState(PyObject*, PyObject*)
{
    auto panel = overlayPanel().panel.lock();
    auto target = overlayPanel().target.lock();
    if (!panel || !target) {
        PyErr_SetString(PyExc_RuntimeError, "_mcrf_testhooks: no overlay panel open");
        return nullptr;
    }
    auto* overlay = overlayOrRaise();
    if (!overlay) return nullptr;
    PyObject* d = PyDict_New();
    if (!d) return nullptr;
    bool ok = true;
    ok &= mcrf::dict_steal(d, "x", PyFloat_FromDouble(panel->position.x)) == 0;
    ok &= mcrf::dict_steal(d, "y", PyFloat_FromDouble(panel->position.y)) == 0;
    ok &= mcrf::dict_steal(d, "w", PyFloat_FromDouble(panel->layoutBounds().width)) == 0;
    ok &= mcrf::dict_steal(d, "h", PyFloat_FromDouble(panel->layoutBounds().height)) == 0;
    ok &= mcrf::dict_steal(d, "resized", PyLong_FromLong(overlayPanel().resized)) == 0;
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

PyObject* panelWrappers(PyObject*, PyObject*)
{
    auto panel = overlayPanel().panel.lock();
    if (!panel) {
        PyErr_SetString(PyExc_RuntimeError, "_mcrf_testhooks: no overlay panel open");
        return nullptr;
    }
    int n = liveWrapper(panel.get()) + liveWrapper(overlayPanel().target.lock().get());
    if (auto parts = panel->inputChildren())
        for (const auto& p : *parts) n += liveWrapper(p.get());
    return PyLong_FromLong(n);
}

// #749: what a window resize does, headless: the main window's (offscreen) size changes and a
// Resized event goes through the engine's front door (routeEvent -> updateViewport -> the
// overlay root -> every overlay panel's re-fit).
PyObject* windowResize(PyObject*, PyObject* args)
{
    unsigned w, h;
    if (!PyArg_ParseTuple(args, "II", &w, &h)) return nullptr;
    auto* game = McRFPy_API::game;
    if (!game || !game->isHeadless()) {
        PyErr_SetString(PyExc_RuntimeError, "_mcrf_testhooks.window_resize: headless only (a window is resized by its system)");
        return nullptr;
    }
    game->mainWindow().offscreen_size = {w, h};
    mcrf::platform::RawEvent ev;
    ev.type = mcrf::platform::RawEvent::Type::Resized;
    ev.size = {w, h};
    game->routeEvent(ev, true);
    if (McRFPy_API::propagatePendingExit()) return nullptr;
    Py_RETURN_NONE;
}

PyObject* panelRemove(PyObject*, PyObject*)
{
    auto panel = overlayPanel().panel.lock();
    auto* overlay = overlayOrRaise();
    if (!overlay) return nullptr;
    if (panel) overlay->remove(panel);
    overlayPanel() = {};
    Py_RETURN_NONE;
}

// ---- the native scene explorer's model ------------------------------------------------------

mcrf::SceneTreeModel& explorer()
{
    static mcrf::SceneTreeModel model;   // holds no Python object: safe to destroy at exit
    return model;
}

// Every row, depth first, every item expanded.
void explorerWalk(mcrf::TreeKey key, int depth, std::vector<std::pair<mcrf::TreeKey, int>>& out)
{
    std::vector<mcrf::TreeKey> kids;
    explorer().children(key, kids);
    for (auto k : kids) {
        out.emplace_back(k, depth);
        explorerWalk(k, depth + 1, out);
    }
}

const char* backingName(mcrf::Backing b)
{
    switch (b) {
        case mcrf::Backing::Python: return "python";
        case mcrf::Backing::CppOnly: return "cpp";
        default: return "none";
    }
}

// explorer_rows -> {"rows": [(depth, label, detail, backing, checked, emphasized), ...],
//                   "wrappers_before": n, "wrappers_after": n}
PyObject* explorerRows(PyObject*, PyObject*)
{
    const size_t before = mcrf::live_wrappers().size();
    explorer().refresh();
    std::vector<std::pair<mcrf::TreeKey, int>> keys;
    explorerWalk(0, 0, keys);
    std::vector<mcrf::TreeRow> rows;
    rows.reserve(keys.size());
    for (auto& [k, depth] : keys) rows.push_back(explorer().row(k));
    const size_t after = mcrf::live_wrappers().size();   // before any Python object is made here
    mcrf::PyRef list(PyList_New(0));
    if (!list) return nullptr;
    for (size_t i = 0; i < rows.size(); ++i) {
        const auto& r = rows[i];
        mcrf::PyRef checked(r.checked ? PyBool_FromLong(*r.checked) : Py_NewRef(Py_None));
        mcrf::PyRef t(Py_BuildValue("(issssOO)", keys[i].second, r.label.c_str(), r.detail.c_str(),
                                    backingName(r.backing), r.icon.c_str(), checked.get(),
                                    r.emphasized ? Py_True : Py_False));
        if (!t || PyList_Append(list.get(), t.get()) < 0) return nullptr;
    }
    mcrf::PyRef d(PyDict_New());
    if (!d || mcrf::dict_steal(d.get(), "rows", list.release()) < 0 ||
        mcrf::dict_steal(d.get(), "wrappers_before", PyLong_FromSize_t(before)) < 0 ||
        mcrf::dict_steal(d.get(), "wrappers_after", PyLong_FromSize_t(after)) < 0)
        return nullptr;
    return d.release();
}

// The key of row `index` of the last walk order (re-walked: the model's keys are stable).
bool explorerKey(Py_ssize_t index, mcrf::TreeKey& key)
{
    std::vector<std::pair<mcrf::TreeKey, int>> keys;
    explorerWalk(0, 0, keys);
    if (index < 0 || static_cast<size_t>(index) >= keys.size()) {
        PyErr_SetString(PyExc_IndexError, "_mcrf_testhooks: explorer row out of range");
        return false;
    }
    key = keys[static_cast<size_t>(index)].first;
    return true;
}

// explorer_describe, index -> (describe text, wrappers before, wrappers after)
PyObject* explorerDescribe(PyObject*, PyObject* args)
{
    Py_ssize_t index;
    if (!PyArg_ParseTuple(args, "n", &index)) return nullptr;
    mcrf::TreeKey key;
    if (!explorerKey(index, key)) return nullptr;
    const size_t before = mcrf::live_wrappers().size();
    const std::string text = explorer().describe(key);
    const size_t after = mcrf::live_wrappers().size();
    return Py_BuildValue("(snn)", text.c_str(), (Py_ssize_t)before, (Py_ssize_t)after);
}

// explorer_check, index, bool -> bool (the model took it)
PyObject* explorerCheck(PyObject*, PyObject* args)
{
    Py_ssize_t index;
    int on;
    if (!PyArg_ParseTuple(args, "np", &index, &on)) return nullptr;
    mcrf::TreeKey key;
    if (!explorerKey(index, key)) return nullptr;
    return PyBool_FromLong(explorer().setChecked(key, on != 0));
}

PyObject* explorerGeneration(PyObject*, PyObject*)
{
    return PyLong_FromUnsignedLongLong(explorer().generation());
}

// treeview_model, view -> {"entries": keys the view's NodeTreeModel holds, "generation": g}
PyObject* treeviewModel(PyObject*, PyObject* view)
{
    if (!PyObject_TypeCheck(view, &mcrfpydef::PyUITreeViewType)) {
        PyErr_SetString(PyExc_TypeError, "_mcrf_testhooks.treeview_model: a TreeView");
        return nullptr;
    }
    auto& v = reinterpret_cast<PyUITreeViewObject*>(view)->data;
    mcrf::NodeTreeModel* m = v ? v->nodeModel() : nullptr;
    if (!m) {
        PyErr_SetString(PyExc_RuntimeError, "_mcrf_testhooks.treeview_model: no node model");
        return nullptr;
    }
    return Py_BuildValue("{s:n,s:K}", "entries", (Py_ssize_t)m->entryCount(), "generation",
                         (unsigned long long)m->generation());
}

// ---- a native TreeView over the explorer model, on the overlay ---------------------------------

std::weak_ptr<UITreeView>& overlayTree()
{
    static std::weak_ptr<UITreeView> s;
    return s;
}

// tree_open, x, y, w, h -> None: a TreeView of a SceneTreeModel (every scene expanded).
PyObject* treeOpen(PyObject*, PyObject* args)
{
    float x, y, w, h;
    if (!PyArg_ParseTuple(args, "ffff", &x, &y, &w, &h)) return nullptr;
    auto* overlay = overlayOrRaise();
    if (!overlay) return nullptr;
    try {
        auto model = std::make_shared<mcrf::SceneTreeModel>();
        auto view = UITreeView::create({w, h}, model);
        // The explorer's wiring: the view reports a check-box toggle, the inspector acts on it.
        std::weak_ptr<mcrf::SceneTreeModel> inspector = model;
        view->check_hook = [inspector](mcrf::TreeKey key, bool on) {
            if (auto m = inspector.lock()) m->setChecked(key, on);
        };
        view->position = {x, y};
        std::vector<mcrf::TreeKey> scenes;
        model->children(0, scenes);
        for (auto k : scenes) view->expand(k);
        overlay->add(view);
        overlayTree() = view;
    } catch (const std::exception& e) {
        PyErr_Format(PyExc_RuntimeError, "_mcrf_testhooks: %s", e.what());
        return nullptr;
    }
    Py_RETURN_NONE;
}

// tree_state -> {"rows": n, "selected": label or None, "wrappers": n, "screen": str, "title": str}
// (draws the tree offscreen first)
PyObject* treeState(PyObject*, PyObject*)
{
    auto view = overlayTree().lock();
    if (!view) {
        PyErr_SetString(PyExc_RuntimeError, "_mcrf_testhooks: no overlay tree open");
        return nullptr;
    }
    const size_t wrappers = mcrf::live_wrappers().size();
    const int rows = view->visibleRowCount();
    mcrf::PyRef sel(view->selected() ? PyUnicode_FromString(view->model()->row(view->selected()).label.c_str())
                                     : Py_NewRef(Py_None));
    {   // the overlay is not in automation.screenshot(): draw the tree offscreen so its cells are current
        const mcrf::FloatRect b = view->layoutBounds();
        if (!drawOffscreen(*view, mcrf::Vector2u(static_cast<unsigned>(b.left + b.width) + 1,
                                                 static_cast<unsigned>(b.top + b.height) + 1), "tree_state"))
            return nullptr;
    }
    TerminalLayer* term = view->surface().term();
    const std::string screen = term ? term->screenText() : std::string();
    const std::string title = term ? term->title() : std::string();
    return Py_BuildValue("{s:i,s:O,s:n,s:s#,s:s#}", "rows", rows, "selected", sel.get(), "wrappers",
                         (Py_ssize_t)wrappers, "screen", screen.data(), (Py_ssize_t)screen.size(), "title",
                         title.data(), (Py_ssize_t)title.size());
}

// textarea_screen, widget -> {"screen": its cells' text, "title": its terminal's title}
PyObject* textareaScreen(PyObject*, PyObject* obj)
{
    if (!PyObject_TypeCheck(obj, &mcrfpydef::PyUITextAreaType) && !PyObject_TypeCheck(obj, &mcrfpydef::PyUITextInputType)) {
        PyErr_SetString(PyExc_TypeError, "_mcrf_testhooks.textarea_screen: a TextArea or TextInput");
        return nullptr;
    }
    auto& w = reinterpret_cast<PyUITextAreaObject*>(obj)->data;
    TerminalLayer* term = w ? w->surface().term() : nullptr;
    if (!term) {
        PyErr_SetString(PyExc_RuntimeError, "_mcrf_testhooks.textarea_screen: not laid out yet");
        return nullptr;
    }
    const std::string screen = term->screenText(), title = term->title();
    return Py_BuildValue("{s:s#,s:s#}", "screen", screen.data(), (Py_ssize_t)screen.size(), "title", title.data(),
                         (Py_ssize_t)title.size());
}

PyObject* treeRemove(PyObject*, PyObject*)
{
    auto* overlay = overlayOrRaise();
    if (!overlay) return nullptr;
    if (auto view = overlayTree().lock()) overlay->remove(view);
    overlayTree().reset();
    Py_RETURN_NONE;
}

// ---- the developer tools' executor (mcrf::PyExec) -------------------------------------------

// console_exec, src, mode ("single" | "eval_or_exec"), colour=False ->
//     {"result": str, "out": str, "err": str, "chunks": [("out" | "err", text), ...]}
PyObject* consoleExec(PyObject*, PyObject* args)
{
    const char* src;
    const char* mode_name;
    int colour = 0;
    if (!PyArg_ParseTuple(args, "ss|p", &src, &mode_name, &colour)) return nullptr;
    mcrf::PyExec::Mode mode;
    if (std::string(mode_name) == "single") mode = mcrf::PyExec::Mode::Single;
    else if (std::string(mode_name) == "eval_or_exec") mode = mcrf::PyExec::Mode::EvalOrExec;
    else {
        PyErr_SetString(PyExc_ValueError, "_mcrf_testhooks.console_exec: mode is 'single' or 'eval_or_exec'");
        return nullptr;
    }
    auto channel = std::make_shared<mcrf::ConsoleChannel>();
    const auto result = mcrf::PyExec::run(src, mode, "<console>", channel, colour != 0);
    if (PyErr_Occurred()) {   // PyExec's promise: never an error left set
        PyErr_SetString(PyExc_AssertionError, "_mcrf_testhooks.console_exec: PyExec left an error set");
        return nullptr;
    }
    const char* names[] = {"done", "incomplete", "error", "exit", "refused"};
    std::string out, err;
    mcrf::PyRef chunks(PyList_New(0));
    if (!chunks) return nullptr;
    for (const auto& c : channel->take()) {
        const bool is_out = c.stream == mcrf::ConsoleChannel::Stream::Out;
        (is_out ? out : err) += c.text;
        mcrf::PyRef t(Py_BuildValue("(ss#)", is_out ? "out" : "err", c.text.data(), (Py_ssize_t)c.text.size()));
        if (!t || PyList_Append(chunks.get(), t.get()) < 0) return nullptr;
    }
    return Py_BuildValue("{s:s,s:s#,s:s#,s:O}", "result", names[static_cast<int>(result)], "out", out.data(),
                         (Py_ssize_t)out.size(), "err", err.data(), (Py_ssize_t)err.size(), "chunks", chunks.get());
}

// ---- the developer tools (mcrf::DevTools) -------------------------------------------------------

PyObject* strList(const std::vector<std::string>& v)
{
    mcrf::PyRef list(PyList_New(0));
    if (!list) return nullptr;
    for (const auto& s : v) {
        mcrf::PyRef o(mcrf::widgets::pyStr(s));
        if (!o || PyList_Append(list.get(), o.get()) < 0) return nullptr;
    }
    return list.release();
}

int panelWrapperCount(UIPanel* panel)
{
    if (!panel) return 0;
    int n = liveWrapper(panel) + liveWrapper(panel->content().get());
    if (auto parts = panel->inputChildren())
        for (const auto& p : *parts) n += liveWrapper(p.get());
    if (auto c = panel->content())
        for (const auto& k : *c->children) n += liveWrapper(k.get());
    return n;
}

// console_state -> {"enabled", "owns_focus", "font_size", "ticking", "wrappers",
//                   "console": None | {"visible", "focused", "focus", "log", "last_run", "input",
//                                      "block", "prompt", "history", "colour", "title", "pos", "size"}}
PyObject* consoleState(PyObject*, PyObject*)
{
    if (!McRFPy_API::game) {
        PyErr_SetString(PyExc_RuntimeError, "_mcrf_testhooks: no engine");
        return nullptr;
    }
    auto& tools = McRFPy_API::game->devTools();
    auto& overlay = tools.overlay();
    mcrf::PyRef console(Py_NewRef(Py_None));
    if (auto* c = tools.console()) {
        auto f = overlay.focus();
        const char* focus = !f ? "none" : f == c->input() ? "input" : f == c->log() ? "log"
                          : mcrf::widgets::isWithin(*f, *c) ? "panel" : "other";
        mcrf::PyRef block(strList(c->block()));
        mcrf::PyRef history(block ? strList(c->input()->history) : nullptr);
        if (!history) return nullptr;
        const std::string log = c->log()->logText(), input = c->input()->text(), last = c->lastRunBytes();
        const mcrf::Vector2f es = c->expandedSize();
        console = mcrf::PyRef(Py_BuildValue(
            "{s:O,s:O,s:s,s:s#,s:s#,s:s#,s:O,s:s,s:O,s:O,s:s,s:(ff),s:(ff),s:(ff)}", "visible",
            tools.consoleVisible() ? Py_True : Py_False, "focused", tools.focusWithin(c) ? Py_True : Py_False,
            "focus", focus, "log", log.data(), (Py_ssize_t)log.size(), "last_run", last.data(),
            (Py_ssize_t)last.size(), "input", input.data(), (Py_ssize_t)input.size(), "block", block.get(), "prompt",
            c->prompt().c_str(), "history", history.get(), "colour", c->colour() ? Py_True : Py_False, "title",
            c->title.c_str(), "pos", c->position.x, c->position.y, "size", es.x, es.y, "input_pos",
            c->input()->position.x, c->input()->position.y));
        if (!console) return nullptr;
    }
    // Every title-bar button of a tool, as "<tool>:<icon>": its rect in window pixels.
    mcrf::PyRef buttons(PyDict_New());
    if (!buttons) return nullptr;
    const std::pair<const char*, UIPanel*> panels[] = {
        {"console", tools.console()}, {"editor", tools.editor()}, {"explorer", tools.explorer()}};
    for (const auto& [tool, panel] : panels) {
        if (!panel) continue;
        if (auto parts = panel->inputChildren())
            for (const auto& part : *parts) {
                if (!part || part->derived_type() != PyObjectsEnum::UIBUTTON || !part->visible) continue;
                auto* b = static_cast<UIButton*>(part.get());
                const mcrf::FloatRect r = b->layoutBounds();
                mcrf::PyRef rect(Py_BuildValue("(ffff)", panel->position.x + r.left, panel->position.y + r.top,
                                               r.width, r.height));
                const std::string key = std::string(tool) + ":" + b->icon;
                if (!rect || PyDict_SetItemString(buttons.get(), key.c_str(), rect.get()) < 0) return nullptr;
            }
    }
    if (auto* c = tools.console(); c && console.get() != Py_None) {
        if (PyDict_SetItemString(console.get(), "log_scroll", mcrf::PyRef(PyLong_FromLongLong(c->log()->scrollOffset())).get()) < 0)
            return nullptr;
        const mcrf::FloatRect lr = c->log()->layoutBounds();
        auto content = c->content();
        mcrf::PyRef rect(Py_BuildValue("(ffff)", c->position.x + content->position.x + lr.left,
                                       c->position.y + content->position.y + lr.top, lr.width, lr.height));
        if (!rect || PyDict_SetItemString(console.get(), "log_rect", rect.get()) < 0) return nullptr;
    }
    mcrf::PyRef editor(Py_NewRef(Py_None));
    if (auto* e = tools.editor()) {
        const std::string text = e->editor()->text();
        const mcrf::Vector2f es = e->expandedSize();
        editor = mcrf::PyRef(Py_BuildValue("{s:O,s:O,s:O,s:s#,s:s,s:s,s:(ff),s:(ff)}", "visible",
                                           tools.editorVisible() ? Py_True : Py_False, "open",
                                           tools.editorOpen() ? Py_True : Py_False, "focused",
                                           tools.focusWithin(e) ? Py_True : Py_False, "text", text.data(),
                                           (Py_ssize_t)text.size(), "syntax", e->editor()->syntax().c_str(), "title",
                                           e->title.c_str(), "pos", e->position.x, e->position.y, "size", es.x, es.y));
        if (!editor) return nullptr;
    }
    mcrf::PyRef explorer(Py_NewRef(Py_None));
    if (auto* x = tools.explorer()) {
        auto& tree = *x->tree();
        const int view_rows = tree.visibleRowCount();   // before anything below re-reads the model
        auto& model = *x->model();
        mcrf::PyRef rows(PyList_New(0));
        if (!rows) return nullptr;
        // The rows as the view shows them: the model walked through the view's expansion.
        std::function<bool(mcrf::TreeKey, int)> walk = [&](mcrf::TreeKey key, int depth) {
            std::vector<mcrf::TreeKey> kids;
            model.children(key, kids);
            for (mcrf::TreeKey k : kids) {
                const mcrf::TreeRow r = model.row(k);
                mcrf::PyRef row(Py_BuildValue("(issOO)", depth, r.label.c_str(), r.detail.c_str(),
                                              r.checked ? (*r.checked ? Py_True : Py_False) : Py_None,
                                              tree.isSelected(k) ? Py_True : Py_False));
                if (!row || PyList_Append(rows.get(), row.get()) < 0) return false;
                if (tree.isExpanded(k) && !walk(k, depth + 1)) return false;
            }
            return true;
        };
        if (!walk(0, 0)) return nullptr;
        const std::string detail = x->detail()->text();
        const mcrf::FloatRect tr = tree.layoutBounds();
        // the overlay is not in automation.screenshot(): draw the tree offscreen so its cells are current
        if (!drawOffscreen(tree, mcrf::Vector2u(static_cast<unsigned>(tr.left + tr.width) + 1,
                                                static_cast<unsigned>(tr.top + tr.height) + 1), "console_state"))
            return nullptr;
        TerminalLayer* term = tree.surface().term();
        const std::string screen = term ? term->screenText() : std::string();
        auto content = x->content();
        const mcrf::Vector2f es = x->expandedSize();
        explorer = mcrf::PyRef(Py_BuildValue(
            "{s:s#,s:i,s:(ii),s:O,s:O,s:s,s:s#,s:O,s:O,s:(ffff),s:(ff),s:(ff),s:i}", "screen", screen.data(),
            (Py_ssize_t)screen.size(), "view_rows", view_rows, "cell", tree.cellSize().x, tree.cellSize().y, "visible",
            tools.explorerVisible() ? Py_True : Py_False, "focused", tools.focusWithin(x) ? Py_True : Py_False,
            "title", x->title.c_str(), "detail", detail.data(), (Py_ssize_t)detail.size(), "auto",
            x->autoRefresh() ? Py_True : Py_False, "rows", rows.get(), "tree_rect",
            x->position.x + content->position.x + tr.left, x->position.y + content->position.y + tr.top, tr.width,
            tr.height, "pos", x->position.x, x->position.y, "size", es.x, es.y, "row_height", tree.cellSize().y));
        if (!explorer) return nullptr;
    }
    int wrappers = panelWrapperCount(tools.console()) + panelWrapperCount(tools.editor()) +
                   panelWrapperCount(tools.explorer());
    if (auto* x = tools.explorer())
        for (const auto& w : x->widgets()) wrappers += liveWrapper(w.get());
    if (auto* c = tools.console())
        for (const auto& w : c->widgets()) wrappers += liveWrapper(w.get());
    if (auto* e = tools.editor())
        for (const auto& w : e->widgets()) wrappers += liveWrapper(w.get());
    return Py_BuildValue("{s:O,s:O,s:O,s:O,s:O,s:I,s:O,s:i,s:O}", "explorer", explorer.get(), "editor", editor.get(), "buttons", buttons.get(), "enabled",
                         McRFPy_API::game->devToolsEnabled() ? Py_True : Py_False, "owns_focus",
                         tools.ownsFocus() ? Py_True : Py_False, "font_size", tools.effectiveFontSize(), "ticking",
                         tools.ticking() ? Py_True : Py_False, "wrappers", wrappers, "console", console.get());
}

// window_image, path -> None: what the window shows, saved as an image: the frame
// automation.screenshot() captures (captureFrame), then the engine overlay drawn on top as a
// second pass, as doFrame draws it (#755 S5: no readback and re-upload in between). The
// screenshot never has the overlay; this does.
PyObject* windowImage(PyObject*, PyObject* arg)
{
    const char* path = PyUnicode_Check(arg) ? PyUnicode_AsUTF8(arg) : nullptr;
    if (!path || !McRFPy_API::game) {
        PyErr_SetString(PyExc_TypeError, "_mcrf_testhooks.window_image: a path (str), with an engine");
        return nullptr;
    }
    mcrf::Image shown;
    if (!McRFPy_API::game->captureFrame(shown, /*with_overlay=*/true)) return nullptr;
    std::string why;
    if (!shown.saveToFile(path, &why)) {
        PyErr_Format(PyExc_RuntimeError, "_mcrf_testhooks.window_image: could not save %s: %s", path, why.c_str());
        return nullptr;
    }
    Py_RETURN_NONE;
}

// window_pixels, window=None -> (width, height, bytes): #732 S2. The window's frame as the
// capture holds it: what window_image draws (the scene re-rendered into the capture target, then
// the engine overlay; no profiler), read back with no conversion, so a transparent window's bytes
// are premultiplied RGBA (a screenshot's are straight alpha). Rows top to bottom.
PyObject* windowPixels(PyObject*, PyObject* args, PyObject* kwargs)
{
    static const char* kwlist[] = {"window", nullptr};
    PyObject* window_obj = Py_None;
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "|O", const_cast<char**>(kwlist), &window_obj))
        return nullptr;
    mcrf::WindowId id = 0;
    if (!McRFPy_Automation::windowArg(window_obj, id)) return nullptr;
    if (!McRFPy_API::game) {
        PyErr_SetString(PyExc_RuntimeError, "_mcrf_testhooks.window_pixels: no engine");
        return nullptr;
    }
    mcrf::Image shown;
    if (!McRFPy_API::game->captureFrame(McRFPy_API::game->window(id), shown, /*with_overlay=*/true,
                                        /*premultiplied=*/true))
        return nullptr;
    return Py_BuildValue("(IIy#)", shown.size().x, shown.size().y,
                         reinterpret_cast<const char*>(shown.pixels()), (Py_ssize_t)shown.byteSize());
}

// console_font_size, px -> int: DevTools::setFontSize(px) (what ⊖/⊕ call), the size in effect
// returned. Lets a test reach the ends of the range without building every size's atlas.
PyObject* consoleFontSize(PyObject*, PyObject* arg)
{
    const long px = PyLong_AsLong(arg);
    if (px == -1 && PyErr_Occurred()) return nullptr;
    if (!McRFPy_API::game || px < 0) {
        PyErr_SetString(PyExc_ValueError, "_mcrf_testhooks.console_font_size: a size >= 0, with an engine");
        return nullptr;
    }
    auto& tools = McRFPy_API::game->devTools();
    tools.setFontSize(static_cast<unsigned>(px));
    return PyLong_FromUnsignedLong(tools.effectiveFontSize());
}

// console_fault, widget ("input" | "log") -> None: a terminal fault of that console widget, as
// libghostty-vt would report one (decision N3: reported, never fatal).
PyObject* consoleFault(PyObject*, PyObject* arg)
{
    const char* which = PyUnicode_Check(arg) ? PyUnicode_AsUTF8(arg) : nullptr;
    auto* c = McRFPy_API::game ? McRFPy_API::game->devTools().console() : nullptr;
    if (!which || !c) {
        PyErr_SetString(PyExc_RuntimeError, "_mcrf_testhooks.console_fault: open the console first; 'input' or 'log'");
        return nullptr;
    }
    const auto& w = std::string(which) == "log" ? c->log() : c->input();
    TerminalLayer* term = w->surface().term();
    if (!term) {
        PyErr_SetString(PyExc_RuntimeError, "_mcrf_testhooks.console_fault: no terminal");
        return nullptr;
    }
    term->reportError(std::runtime_error("forced fault"));
    if (PyErr_Occurred()) return nullptr;
    Py_RETURN_NONE;
}

// render_context_probe -> dict (#755): the engine's RenderContext and its device against the
// backend drawing the same thing directly in raw GL, offscreen (testhooks/BackendReference.h). Each entry is True when the two images are
// byte-identical (or the device behaved as specified).
PyObject* renderContextProbe(PyObject*, PyObject*)
{
    if (!McRFPy_API::game) {
        PyErr_SetString(PyExc_RuntimeError, "_mcrf_testhooks.render_context_probe: no engine");
        return nullptr;
    }
    namespace R = mcrf::render;
    R::RenderContext& ctx = McRFPy_API::game->renderContext();
    R::RenderDevice& dev = ctx.device();
    const unsigned W = 64, H = 48;
    const mcrf::Color bg(40, 90, 160, 200);
    // #755 S5: the context draws into a device target (a pass cleared with bg); the
    // reference is the backend library drawing into its own render texture, cleared the same.
    namespace ref = mcrf::testhooks::reference;
    const mcrf::Vector2u WH(W, H);
    const mcrf::IntRect whole(0, 0, int(W), int(H));
    auto same = [&](const R::Target& a, const mcrf::Image& b) { return dev.read(a.handle(), whole) == b; };
    // A checker pattern with alpha, uploaded to the device and to the reference's texture.
    const unsigned TW = 8, TH = 8;
    std::vector<std::uint8_t> px(TW * TH * 4);
    for (unsigned y = 0; y < TH; ++y)
        for (unsigned x = 0; x < TW; ++x) {
            std::uint8_t* p = &px[(y * TW + x) * 4];
            p[0] = std::uint8_t(x * 32); p[1] = std::uint8_t(y * 32); p[2] = ((x + y) & 1) ? 255 : 0;
            p[3] = std::uint8_t(128 + x * 16);
        }
    mcrf::PyRef out(PyDict_New());
    if (!out) return nullptr;
    try {
        const R::TextureHandle tex = dev.createTexture({mcrf::Vector2u(TW, TH)});
        dev.upload(tex, mcrf::IntRect(0, 0, TW, TH), px.data(), TW * 4);
        const mcrf::Vector2u TWH(TW, TH);

        // 1. a transformed, coloured triangle list
        const R::Vertex tri[] = {
            {{2.f, 3.f}, mcrf::Color(255, 0, 0, 255), {0.f, 0.f}},
            {{40.f, 5.5f}, mcrf::Color(0, 255, 0, 128), {0.f, 0.f}},
            {{10.25f, 30.f}, mcrf::Color(0, 0, 255, 200), {0.f, 0.f}},
        };
        const R::Affine2D xf = R::Affine2D::translate({7.5f, 4.f}) * R::Affine2D::rotate(17.f, {20.f, 15.f}) *
                               R::Affine2D::scale({1.1f, 0.9f});
        {
            R::Target a = R::Target::create(WH);
            {
                auto pass = ctx.beginPass(a, bg, R::View::pixels(WH));
                auto t = ctx.push(xf);
                ctx.draw(tri, 3);
            }
            mcrf::dict_steal(out.get(), "triangles",
                             PyBool_FromLong(same(a, ref::triangles(WH, bg, tri, 3, xf))));
        }
        // 2. each blend state, textured, against the blend mode it names (spelled out by
        //    the reference, independently of the device's definitions, #562/#563)
        const R::Blend blends[] = {R::Blend::Alpha, R::Blend::Add, R::Blend::CachePaint,
                                   R::Blend::Premultiplied};
        bool all_blends = true;
        for (const R::Blend blend : blends) {
            const R::Vertex quad[] = {
                {{4.f, 4.f}, mcrf::Color(255, 255, 255, 180), {0.f, 0.f}},
                {{36.f, 4.f}, mcrf::Color(255, 200, 255, 180), {8.f, 0.f}},
                {{4.f, 36.f}, mcrf::Color(200, 255, 255, 180), {0.f, 8.f}},
                {{4.f, 36.f}, mcrf::Color(200, 255, 255, 180), {0.f, 8.f}},
                {{36.f, 4.f}, mcrf::Color(255, 200, 255, 180), {8.f, 0.f}},
                {{36.f, 36.f}, mcrf::Color(255, 255, 255, 180), {8.f, 8.f}},
            };
            R::Target a = R::Target::create(WH);
            {
                auto pass = ctx.beginPass(a, bg, R::View::pixels(WH));
                R::Pipeline p;
                p.blend = blend;
                ctx.draw(quad, 6, tex, p);
            }
            all_blends = all_blends && same(a, ref::texturedList(WH, bg, quad, 6, blend, px.data(), TWH));
        }
        mcrf::dict_steal(out.get(), "blends", PyBool_FromLong(all_blends));
        // 3. drawTexture against an sf::Sprite of the same rect, colour, position and scale:
        //    on whole pixels, then at a fractional position and scale.
        //    A rotation goes through the context's transform stack, as a Sprite's through its own.
        auto spriteCase = [&](mcrf::Vector2f pos, mcrf::Vector2f scale, float degrees = 0.f) {
            R::Target a = R::Target::create(WH);
            const mcrf::Color c(255, 255, 255, 220);
            {
                auto pass = ctx.beginPass(a, bg, R::View::pixels(WH));
                auto t = ctx.push(R::Affine2D::rotate(degrees, pos));
                ctx.drawTexture(tex, mcrf::FloatRect(2.f, 1.f, 5.f, 6.f),
                                mcrf::FloatRect(pos.x, pos.y, 5.f * scale.x, 6.f * scale.y), c, R::Blend::Alpha);
            }
            return same(a, ref::sprite(WH, bg, px.data(), TWH, mcrf::IntRect(2, 1, 5, 6), pos, scale,
                                       degrees, c));
        };
        mcrf::dict_steal(out.get(), "texture_whole", PyBool_FromLong(spriteCase({6.f, 5.f}, {3.f, 4.f})));
        mcrf::dict_steal(out.get(), "texture_fractional",
                         PyBool_FromLong(spriteCase({6.37f, 5.61f}, {2.71f, 3.33f})));
        mcrf::dict_steal(out.get(), "texture_rotated",
                         PyBool_FromLong(spriteCase({20.37f, 8.61f}, {2.71f, 3.33f}, 23.f)));
        // 4. upload then read back
        const mcrf::Image back = dev.read(tex, mcrf::IntRect(0, 0, TW, TH));
        mcrf::dict_steal(out.get(), "roundtrip",
                         PyBool_FromLong(back == mcrf::Image(mcrf::Vector2u(TW, TH), px.data())));
        const mcrf::Image part = dev.read(tex, mcrf::IntRect(3, 2, 2, 3));
        bool part_ok = part.size() == mcrf::Vector2u(2, 3);
        for (unsigned y = 0; part_ok && y < 3; ++y)
            part_ok = std::memcmp(part.pixels() + y * 2 * 4, &px[((y + 2) * TW + 3) * 4], 8) == 0;
        mcrf::dict_steal(out.get(), "read_region", PyBool_FromLong(part_ok));
        dev.destroyTexture(tex);
        // 5. a fragment shader that does not compile raises ShaderError with the info log
        bool shader_error = false;
        if (dev.caps().shaders) {
            try {
                dev.createShader("void main() { this is not glsl; }");
            } catch (const R::ShaderError& e) {
                shader_error = std::string(e.what()).size() > 0;
            }
        }
        mcrf::dict_steal(out.get(), "shader_error", PyBool_FromLong(shader_error));
        // 6. no scope open: no target to draw into
        bool no_target = false;
        R::RenderContext bare(dev, ctx.surface());   // #731 B6: a context is for a surface
        try {
            (void)bare.targetSize();
        } catch (const std::logic_error&) {
            no_target = true;
        }
        mcrf::dict_steal(out.get(), "no_target_raises", PyBool_FromLong(no_target));
        mcrf::dict_steal(out.get(), "scope_balanced", PyBool_FromLong(!ctx.hasTarget()));
    } catch (const std::exception& e) {
        PyErr_Format(PyExc_RuntimeError, "_mcrf_testhooks.render_context_probe: %s", e.what());
        return nullptr;
    }
    return out.release();
}

// render_targets_probe -> dict (#755 S5): render targets, passes and transients. Each entry is
// True when the device behaved as specified: rows read back top-down whatever the device
// stores, and a target sampled into another keeps its orientation; a nested pass on another
// target, and a view pushed on this one, leave the outer pass's view as it was; transient
// targets are distinct within a frame and pooled after it.
PyObject* renderTargetsProbe(PyObject*, PyObject*)
{
    if (!McRFPy_API::game) {
        PyErr_SetString(PyExc_RuntimeError, "_mcrf_testhooks.render_targets_probe: no engine");
        return nullptr;
    }
    namespace R = mcrf::render;
    R::RenderContext& ctx = McRFPy_API::game->renderContext();
    R::RenderDevice& dev = ctx.device();
    const unsigned W = 64, H = 48;
    const mcrf::Vector2u WH(W, H);
    const mcrf::IntRect whole(0, 0, int(W), int(H));
    const mcrf::Color bg(40, 90, 160, 200);
    const R::Vertex tri[] = {
        {{2.f, 3.f}, mcrf::Color(255, 0, 0, 255), {0.f, 0.f}},
        {{40.f, 5.5f}, mcrf::Color(0, 255, 0, 128), {0.f, 0.f}},
        {{10.25f, 30.f}, mcrf::Color(0, 0, 255, 200), {0.f, 0.f}},
    };
    mcrf::PyRef out(PyDict_New());
    if (!out) return nullptr;
    try {
        {
            R::Target a = R::Target::create(WH), b = R::Target::create(WH);
            const mcrf::Color red(255, 0, 0, 255);
            const R::Vertex top[] = {{{0.f, 0.f}, red}, {{4.f, 0.f}, red}, {{0.f, 2.f}, red},
                                     {{0.f, 2.f}, red}, {{4.f, 0.f}, red}, {{4.f, 2.f}, red}};
            {
                auto pass = ctx.beginPass(a, bg, R::View::pixels(WH));
                ctx.draw(top, 6);
            }
            {
                auto pass = ctx.beginPass(b, mcrf::Color::Transparent, R::View::pixels(WH));
                const mcrf::FloatRect all(0.f, 0.f, float(W), float(H));
                ctx.drawTexture(a.handle(), all, all, mcrf::Color::White, R::Blend::Premultiplied);
            }
            const mcrf::Image ia = dev.read(a.handle(), whole), ib = dev.read(b.handle(), whole);
            mcrf::dict_steal(out.get(), "target_orientation",
                             PyBool_FromLong(ia.getPixel(0, 0) == red && ia.getPixel(3, 1) == red &&
                                             ia.getPixel(0, H - 1) == bg && ia.getPixel(4, 0) == bg &&
                                             ia == ib));
        }
        {
            // The outer pass's view is offset; draws after a nested pass and after a pushed
            // view must land where the same draws land with neither.
            const R::View offset_view{mcrf::FloatRect(-5.f, -3.f, float(W), float(H)), whole};
            R::Target a = R::Target::create(WH), ref = R::Target::create(WH), inner = R::Target::create(WH);
            auto drawAll = [&](bool nest) {
                ctx.draw(tri, 3);
                if (nest) {
                    { auto p2 = ctx.beginPass(inner, mcrf::Color::Transparent, R::View::pixels(WH)); ctx.draw(tri, 3); }
                    { auto v = ctx.pushView(R::View::pixels(WH)); }
                }
                auto t = ctx.push(R::Affine2D::translate({10.f, 6.f}));
                ctx.draw(tri, 3);
            };
            { auto pass = ctx.beginPass(a, bg, offset_view); drawAll(true); }
            { auto pass = ctx.beginPass(ref, bg, offset_view); drawAll(false); }
            mcrf::dict_steal(out.get(), "nested_view_restored",
                             PyBool_FromLong(dev.read(a.handle(), whole) == dev.read(ref.handle(), whole)));
        }
        {
            // Transients: distinct within a frame, pooled after it.
            R::Target host = R::Target::create(WH);
            R::TextureHandle first, second;
            {
                auto pass = ctx.beginPass(host, bg, R::View::pixels(WH));
                first = ctx.transient(WH).handle();
                second = ctx.transient(WH).handle();
            }
            R::TextureHandle again;
            {
                auto pass = ctx.beginPass(host, bg, R::View::pixels(WH));
                again = ctx.transient(WH).handle();
            }
            mcrf::dict_steal(out.get(), "transients",
                             PyBool_FromLong(first && second && first != second && (again == first || again == second)));
        }
        mcrf::dict_steal(out.get(), "scope_balanced", PyBool_FromLong(!ctx.hasTarget()));
    } catch (const std::exception& e) {
        PyErr_Format(PyExc_RuntimeError, "_mcrf_testhooks.render_targets_probe: %s", e.what());
        return nullptr;
    }
    return out.release();
}

// window_gone_probe -> dict (#731 B6): a window freed before its render surface, on a device
// and windows of the probe's own (BackendReference.h, window_gone). On a backend that has the
// case: {"supported": True, "acquire_error": str, "texture_error": str, "recovered": bool,
// "torn_down": bool}; the errors are "" when nothing raised. On one that does not:
// {"supported": False, "reason": str}.
PyObject* windowGoneProbe(PyObject*, PyObject*)
{
    if (!McRFPy_API::game) {
        PyErr_SetString(PyExc_RuntimeError, "_mcrf_testhooks.window_gone_probe: no engine");
        return nullptr;
    }
    mcrf::PyRef out(PyDict_New());
    if (!out) return nullptr;
    mcrf::testhooks::reference::WindowGoneReport r;
    try {
        r = mcrf::testhooks::reference::window_gone();
    } catch (const mcrf::render::DeviceError& e) {
        PyErr_Format(PyExc_RuntimeError, "_mcrf_testhooks.window_gone_probe: %s", e.what());
        return nullptr;
    } catch (const std::runtime_error& e) {
        if (mcrf::dict_steal(out.get(), "supported", PyBool_FromLong(0)) < 0 ||
            mcrf::dict_steal(out.get(), "reason", PyUnicode_FromString(e.what())) < 0)
            return nullptr;
        return out.release();
    } catch (const std::exception& e) {
        PyErr_Format(PyExc_RuntimeError, "_mcrf_testhooks.window_gone_probe: %s", e.what());
        return nullptr;
    }
    if (mcrf::dict_steal(out.get(), "supported", PyBool_FromLong(1)) < 0 ||
        mcrf::dict_steal(out.get(), "acquire_error", PyUnicode_FromString(r.acquire_error.c_str())) < 0 ||
        mcrf::dict_steal(out.get(), "texture_error", PyUnicode_FromString(r.texture_error.c_str())) < 0 ||
        mcrf::dict_steal(out.get(), "recovered", PyBool_FromLong(r.recovered)) < 0 ||
        mcrf::dict_steal(out.get(), "torn_down", PyBool_FromLong(r.torn_down)) < 0)
        return nullptr;
    return out.release();
}

// read_unreadable_target_probe -> dict (#731 T5): a render target whose storage is gone (the
// backend's make_unreadable) is read through the device. On a backend that can make one:
// {"supported": True, "raised": bool, "error": str | None, "black": bool | None,
//  "device_ok_after": bool}. "raised" is True when read() threw DeviceError (its message in
// "error"); otherwise "black" says whether the image it returned was all zero. "device_ok_after": a new target drawn and read afterwards has its pixels. On a
// backend that cannot: {"supported": False, "reason": str}.
PyObject* readUnreadableTargetProbe(PyObject*, PyObject*)
{
    if (!McRFPy_API::game) {
        PyErr_SetString(PyExc_RuntimeError, "_mcrf_testhooks.read_unreadable_target_probe: no engine");
        return nullptr;
    }
    namespace R = mcrf::render;
    R::RenderContext& ctx = McRFPy_API::game->renderContext();
    R::RenderDevice& dev = ctx.device();
    const mcrf::Vector2u WH(32, 24);
    const mcrf::IntRect whole(0, 0, 32, 24);
    const mcrf::Color fill(200, 40, 90, 255);
    mcrf::PyRef out(PyDict_New());
    if (!out) return nullptr;
    try {
        R::Target t = R::Target::create(WH);
        { auto pass = ctx.beginPass(t, fill, R::View::pixels(WH)); }
        try {
            mcrf::testhooks::reference::make_unreadable(dev, t.handle());
        } catch (const R::DeviceError&) {
            throw;
        } catch (const std::runtime_error& e) {
            mcrf::dict_steal(out.get(), "supported", PyBool_FromLong(0));
            mcrf::dict_steal(out.get(), "reason", PyUnicode_FromString(e.what()));
            return out.release();
        }
        mcrf::dict_steal(out.get(), "supported", PyBool_FromLong(1));
        try {
            const mcrf::Image img = dev.read(t.handle(), whole);
            bool black = true;
            const std::uint8_t* px = img.pixels();
            for (std::size_t i = 0, n = std::size_t(img.size().x) * img.size().y * 4; i < n; ++i)
                if (px[i]) { black = false; break; }
            mcrf::dict_steal(out.get(), "raised", PyBool_FromLong(0));
            Py_INCREF(Py_None);
            mcrf::dict_steal(out.get(), "error", Py_None);
            mcrf::dict_steal(out.get(), "black", PyBool_FromLong(black));
        } catch (const R::DeviceError& e) {
            mcrf::dict_steal(out.get(), "raised", PyBool_FromLong(1));
            mcrf::dict_steal(out.get(), "error", PyUnicode_FromString(e.what()));
            Py_INCREF(Py_None);
            mcrf::dict_steal(out.get(), "black", Py_None);
        }
        R::Target ok = R::Target::create(WH);
        { auto pass = ctx.beginPass(ok, fill, R::View::pixels(WH)); }
        const mcrf::Image back = dev.read(ok.handle(), whole);
        mcrf::dict_steal(out.get(), "device_ok_after",
                         PyBool_FromLong(back.getPixel(0, 0) == fill && back.getPixel(31, 23) == fill));
    } catch (const std::exception& e) {
        PyErr_Format(PyExc_RuntimeError, "_mcrf_testhooks.read_unreadable_target_probe: %s", e.what());
        return nullptr;
    }
    return out.release();
}

// render_shaders_probe -> dict (#755 S6): shader handles and per-draw uniform snapshots on the
// engine's device. "dialect" is caps().shader_dialect; every other entry is True when the
// device behaved as specified: two draws with one program and different snapshots each get
// their own values (the snapshot is per draw, not program state set between draws); in one
// snapshot the later value of a name wins; a compile error is a ShaderError carrying the info
// log; a Shader released on another thread is still drawable until the device thread
// collects it, and destroyed exactly then.
PyObject* renderShadersProbe(PyObject*, PyObject*)
{
    if (!McRFPy_API::game) {
        PyErr_SetString(PyExc_RuntimeError, "_mcrf_testhooks.render_shaders_probe: no engine");
        return nullptr;
    }
    namespace R = mcrf::render;
    R::RenderContext& ctx = McRFPy_API::game->renderContext();
    R::RenderDevice& dev = ctx.device();
    mcrf::PyRef out(PyDict_New());
    if (!out) return nullptr;
    mcrf::dict_steal(out.get(), "dialect", PyUnicode_FromString(dev.caps().shader_dialect));
    if (!dev.caps().shaders) return out.release();
    const unsigned W = 32, H = 16;
    const mcrf::Vector2u WH(W, H);
    const mcrf::IntRect whole(0, 0, int(W), int(H));
    const char* src =
        "uniform vec4 col;\n"
        "void main() { mcrf_out = col; }\n";
    const std::uint32_t col = R::internUniform("col");
    auto value = [col](float r, float g, float b) {
        R::Uniform u; u.name = col; u.count = 4; u.v[0] = r; u.v[1] = g; u.v[2] = b; u.v[3] = 1.f; return u;
    };
    auto quad = [](float x0, float x1, float h) {
        const mcrf::Color w = mcrf::Color::White;
        return std::vector<R::Vertex>{{{x0, 0.f}, w}, {{x1, 0.f}, w}, {{x0, h}, w},
                                      {{x0, h}, w}, {{x1, 0.f}, w}, {{x1, h}, w}};
    };
    try {
        R::Shader sh = R::Shader::create(src);
        R::Pipeline p;
        p.shader = sh.handle();
        {
            R::Target t = R::Target::create(WH);
            {
                auto pass = ctx.beginPass(t, mcrf::Color::Black, R::View::pixels(WH));
                const R::UniformSpan red = ctx.uniforms({value(1.f, 0.f, 0.f)});
                const R::UniformSpan blue = ctx.uniforms({value(0.f, 0.f, 1.f)});
                ctx.draw(quad(0.f, 16.f, float(H)), {}, p, red);
                ctx.draw(quad(16.f, 32.f, float(H)), {}, p, blue);
            }
            const mcrf::Image img = dev.read(t.handle(), whole);
            mcrf::dict_steal(out.get(), "snapshot_per_draw",
                             PyBool_FromLong(img.getPixel(4, 8) == mcrf::Color(255, 0, 0, 255) &&
                                             img.getPixel(28, 8) == mcrf::Color(0, 0, 255, 255)));
        }
        {
            R::Target t = R::Target::create(WH);
            {
                auto pass = ctx.beginPass(t, mcrf::Color::Black, R::View::pixels(WH));
                const R::UniformSpan both = ctx.uniforms({value(1.f, 0.f, 0.f), value(0.f, 1.f, 0.f)});
                ctx.draw(quad(0.f, 32.f, float(H)), {}, p, both);
            }
            mcrf::dict_steal(out.get(), "later_value_wins",
                             PyBool_FromLong(dev.read(t.handle(), whole).getPixel(8, 8) ==
                                             mcrf::Color(0, 255, 0, 255)));
        }
        {
            bool raised = false;
            try {
                R::Shader bad = R::Shader::create("void main() { this is not glsl }");
            } catch (const R::ShaderError& e) {
                raised = std::strlen(e.what()) > 0;
            }
            mcrf::dict_steal(out.get(), "compile_error", PyBool_FromLong(raised));
        }
        {
            // Released on another thread: queued, so still drawable here, until collected
            // (making a texture or shader collects: the target is made first).
            R::Target t = R::Target::create(WH);
            R::Shader moved = R::Shader::create(src);
            const R::ShaderHandle h = moved.handle();
            std::thread([m = std::move(moved)]() mutable { m.reset(); }).join();
            bool drawable = false;
            {
                auto pass = ctx.beginPass(t, mcrf::Color::Black, R::View::pixels(WH));
                R::Pipeline q;
                q.shader = h;
                ctx.draw(quad(0.f, 32.f, float(H)), {}, q, ctx.uniforms({value(1.f, 1.f, 0.f)}));
                drawable = true;
            }
            drawable = drawable && dev.read(t.handle(), whole).getPixel(8, 8) == mcrf::Color(255, 255, 0, 255);
            R::collectReleased();
            bool destroyed = false;
            try {
                dev.destroyShader(h);   // a second destroy: the device no longer has it
            } catch (const R::DeviceError&) {
                destroyed = true;
            }
            mcrf::dict_steal(out.get(), "release_offthread", PyBool_FromLong(drawable && destroyed));
        }
        mcrf::dict_steal(out.get(), "scope_balanced", PyBool_FromLong(!ctx.hasTarget()));
    } catch (const std::exception& e) {
        PyErr_Format(PyExc_RuntimeError, "_mcrf_testhooks.render_shaders_probe: %s", e.what());
        return nullptr;
    }
    return out.release();
}

// render_deferred_probe -> dict (#755 S8): the deferred frame. Each entry is True when a frame
// recorded and submitted later drew what immediate execution drew:
//   write_after_sample: a target drawn, sampled, drawn again and sampled again in one frame:
//     each sample sees the contents it was recorded after (the outer pass is split);
//   view_order: draws before, inside and after a pushed view on one target land in order;
//   transients: two transients lent in one frame keep their own contents until the submit;
//   uniforms_growth: a uniform span recorded before the arena grew still names its values;
//   release_texture / release_shader: released (device thread) after a draw names them, they
//     are drawn, and destroyed after the submit;
//   glyph_growth / glyph_dirty: a text drawn before a later text in the same frame grows its
//     glyph page, or adds glyphs to it, draws as it does alone (the page gets a new texture;
//     the old one lives until the submit);
//   read_in_pass: a readback inside an open pass reads the submitted target, and the open
//     pass resumes as if nothing happened;
//   native_flushed: runNative's work runs with nothing recorded left unsubmitted;
//   two_contexts (#731 B6): a second context on a second offscreen surface. A texture released
//     while only that context has recorded a draw of it survives the engine context's submit,
//     is drawn by the second context's, and is destroyed after it; the second surface's
//     backbuffer has what its pass drew, at its own size.
PyObject* renderDeferredProbe(PyObject*, PyObject*)
{
    if (!McRFPy_API::game) {
        PyErr_SetString(PyExc_RuntimeError, "_mcrf_testhooks.render_deferred_probe: no engine");
        return nullptr;
    }
    namespace R = mcrf::render;
    R::RenderContext& ctx = McRFPy_API::game->renderContext();
    R::RenderDevice& dev = ctx.device();
    const unsigned W = 64, H = 32;
    const mcrf::Vector2u WH(W, H);
    const mcrf::IntRect whole(0, 0, int(W), int(H));
    const mcrf::Color red(255, 0, 0, 255), green(0, 255, 0, 255), blue(0, 0, 255, 255);
    const mcrf::Color bg(40, 90, 160, 255);
    auto rect = [](float x0, float y0, float x1, float y1, mcrf::Color c) {
        return std::vector<R::Vertex>{{{x0, y0}, c, {x0, y0}}, {{x1, y0}, c, {x1, y0}}, {{x0, y1}, c, {x0, y1}},
                                      {{x0, y1}, c, {x0, y1}}, {{x1, y0}, c, {x1, y0}}, {{x1, y1}, c, {x1, y1}}};
    };
    auto sampled = [&](float x0, float x1) {   // the whole of a WH target, onto [x0, x1) x [0, H)
        auto v = rect(x0, 0.f, x1, float(H), mcrf::Color::White);
        for (auto& q : v) q.uv = {q.pos.x == x0 ? 0.f : float(W), q.pos.y};
        return v;
    };
    mcrf::PyRef out(PyDict_New());
    if (!out) return nullptr;
    try {
        {
            R::Target a = R::Target::create(WH), x = R::Target::create(WH);
            {
                auto pass = ctx.beginPass(a, bg, R::View::pixels(WH));
                { auto p = ctx.beginPass(x, red, R::View::pixels(WH)); }
                ctx.draw(sampled(0.f, 32.f), x.handle());
                { auto p = ctx.beginPass(x, blue, R::View::pixels(WH)); }
                ctx.draw(sampled(32.f, 64.f), x.handle());
            }
            const mcrf::Image img = dev.read(a.handle(), whole);
            mcrf::dict_steal(out.get(), "write_after_sample",
                             PyBool_FromLong(img.getPixel(8, 8) == red && img.getPixel(40, 8) == blue));
        }
        {
            R::Target a = R::Target::create(WH);
            {
                auto pass = ctx.beginPass(a, bg, R::View::pixels(WH));
                ctx.draw(rect(0.f, 0.f, 48.f, 32.f, red));
                {
                    // the right half of the target, in a view of half the width
                    auto v = ctx.pushView({mcrf::FloatRect(0.f, 0.f, 32.f, 32.f), mcrf::IntRect(32, 0, 32, 32)});
                    ctx.draw(rect(0.f, 0.f, 32.f, 32.f, green));
                }
                ctx.draw(rect(40.f, 0.f, 56.f, 16.f, blue));
            }
            const mcrf::Image img = dev.read(a.handle(), whole);
            mcrf::dict_steal(out.get(), "view_order",
                             PyBool_FromLong(img.getPixel(8, 8) == red && img.getPixel(36, 24) == green &&
                                             img.getPixel(44, 8) == blue && img.getPixel(60, 24) == green));
        }
        {
            R::Target a = R::Target::create(WH);
            {
                auto pass = ctx.beginPass(a, bg, R::View::pixels(WH));
                R::Target& t1 = ctx.transient(WH);
                { auto p = ctx.beginPass(t1, red, R::View::pixels(WH)); }
                R::Target& t2 = ctx.transient(WH);
                { auto p = ctx.beginPass(t2, green, R::View::pixels(WH)); }
                ctx.draw(sampled(0.f, 32.f), t1.handle());
                ctx.draw(sampled(32.f, 64.f), t2.handle());
            }
            const mcrf::Image img = dev.read(a.handle(), whole);
            mcrf::dict_steal(out.get(), "transients",
                             PyBool_FromLong(img.getPixel(8, 8) == red && img.getPixel(40, 8) == green));
        }
        if (!dev.caps().shaders) throw std::runtime_error("the device has no shaders");
        const std::uint32_t col = R::internUniform("col");
        auto value = [col](float r, float g, float b) {
            R::Uniform u; u.name = col; u.count = 4; u.v[0] = r; u.v[1] = g; u.v[2] = b; u.v[3] = 1.f; return u;
        };
        const char* src = "uniform vec4 col;\nvoid main() { mcrf_out = col; }\n";
        {
            R::Shader sh = R::Shader::create(src);
            R::Pipeline p;
            p.shader = sh.handle();
            R::Target a = R::Target::create(WH);
            {
                auto pass = ctx.beginPass(a, bg, R::View::pixels(WH));
                const R::UniformSpan first = ctx.uniforms({value(1.f, 0.f, 0.f)});
                std::vector<R::Uniform> filler(20000, value(0.f, 1.f, 0.f));
                (void)ctx.uniforms(filler);   // the arena reallocates
                ctx.draw(rect(0.f, 0.f, 32.f, 32.f, mcrf::Color::White), {}, p, first);
                ctx.draw(rect(32.f, 0.f, 64.f, 32.f, mcrf::Color::White), {}, p, ctx.uniforms({value(0.f, 0.f, 1.f)}));
            }
            const mcrf::Image img = dev.read(a.handle(), whole);
            mcrf::dict_steal(out.get(), "uniforms_growth",
                             PyBool_FromLong(img.getPixel(8, 8) == red && img.getPixel(40, 8) == blue));
        }
        {
            // A 2x1 texture: red, green. Drawn, then released, in the same pass.
            R::TextureDesc d;
            d.size = mcrf::Vector2u(2, 1);
            R::Texture tex = R::Texture::create(d);
            const std::uint8_t px[8] = {255, 0, 0, 255, 0, 255, 0, 255};
            dev.upload(tex.handle(), mcrf::IntRect(0, 0, 2, 1), px, 8);
            const R::TextureHandle h = tex.handle();
            R::Target a = R::Target::create(WH);
            bool alive_in_pass = false;
            {
                auto pass = ctx.beginPass(a, bg, R::View::pixels(WH));
                auto v = rect(0.f, 0.f, 64.f, 32.f, mcrf::Color::White);
                for (auto& q : v) q.uv = {q.pos.x == 0.f ? 0.f : 2.f, q.pos.y == 0.f ? 0.f : 1.f};
                ctx.draw(v, h);
                tex.reset();   // on the device thread, while the draw is recorded
                (void)dev.textureSize(h);   // throws DeviceError if it was destroyed
                alive_in_pass = true;
            }
            bool destroyed = false;
            try { (void)dev.textureSize(h); } catch (const R::DeviceError&) { destroyed = true; }
            const mcrf::Image img = dev.read(a.handle(), whole);
            mcrf::dict_steal(out.get(), "release_texture",
                             PyBool_FromLong(alive_in_pass && destroyed && img.getPixel(8, 8) == red &&
                                             img.getPixel(56, 8) == green));
        }
        {
            R::Shader sh = R::Shader::create(src);
            const R::ShaderHandle h = sh.handle();
            R::Target a = R::Target::create(WH);
            {
                auto pass = ctx.beginPass(a, bg, R::View::pixels(WH));
                R::Pipeline p;
                p.shader = h;
                ctx.draw(rect(0.f, 0.f, 64.f, 32.f, mcrf::Color::White), {}, p, ctx.uniforms({value(0.f, 1.f, 0.f)}));
                sh.reset();   // a `.shader = None` from a binding, mid-render
            }
            bool destroyed = false;
            try { dev.destroyShader(h); } catch (const R::DeviceError&) { destroyed = true; }
            mcrf::dict_steal(out.get(), "release_shader",
                             PyBool_FromLong(destroyed && dev.read(a.handle(), whole).getPixel(8, 8) == green));
        }
        {
            // Text A, then (same size, same frame) text B: B's new glyphs grow A's page (or are
            // added to it), A must draw as it draws alone afterwards (same page texels).
            auto font = std::make_shared<R::text::Font>(McRFPy_API::engineFontPath().string());
            auto glyphCase = [&](unsigned size, const char* more, bool expect_growth) {
                const mcrf::Vector2u TS(160, 64);
                const mcrf::IntRect left(0, 0, 80, 64);
                R::text::TextLayout a, b;
                a.setFont(font); a.setCharacterSize(size); a.setString("Ag");
                b.setFont(font); b.setCharacterSize(size); b.setString(more);
                R::Target t = R::Target::create(TS), ref = R::Target::create(TS);
                (void)a.localBounds();   // A's glyphs first
                R::TextureHandle page_before;
                mcrf::Vector2u size_before = font->cache().page(size).pixels.size();
                {
                    auto pass = ctx.beginPass(t, mcrf::Color::Black, R::View::pixels(TS));
                    a.draw(ctx, R::Affine2D::translate({2.f, 2.f}));
                    page_before = font->pageTexture(size);
                    b.draw(ctx, R::Affine2D::translate({90.f, 2.f}));
                }
                const bool grew = font->cache().page(size).pixels.size() != size_before;
                const bool new_texture = font->pageTexture(size) != page_before;
                {
                    auto pass = ctx.beginPass(ref, mcrf::Color::Black, R::View::pixels(TS));
                    a.draw(ctx, R::Affine2D::translate({2.f, 2.f}));
                }
                const mcrf::Image ia = dev.read(t.handle(), left), ib = dev.read(ref.handle(), left);
                bool inked = false;
                for (unsigned y = 0; y < 64 && !inked; ++y)
                    for (unsigned x = 0; x < 80 && !inked; ++x) inked = ia.getPixel(x, y) != mcrf::Color::Black;
                return grew == expect_growth && new_texture && inked && ia == ib;
            };
            mcrf::dict_steal(out.get(), "glyph_growth",
                             PyBool_FromLong(glyphCase(41, "BCDEFHIJKLMNOPQRSTUVWXYZbcdefhijklmnopqrstuvwxyz0123456789", true)));
            mcrf::dict_steal(out.get(), "glyph_dirty", PyBool_FromLong(glyphCase(43, "Bc", false)));
        }
        {
            R::Target a = R::Target::create(WH), x = R::Target::create(WH);
            bool read_ok = false;
            {
                auto pass = ctx.beginPass(a, bg, R::View::pixels(WH));
                ctx.draw(rect(0.f, 0.f, 32.f, 32.f, green));
                { auto p = ctx.beginPass(x, red, R::View::pixels(WH)); }
                read_ok = ctx.read(x.handle(), whole).getPixel(4, 4) == red;
                ctx.draw(sampled(32.f, 64.f), x.handle());
            }
            const mcrf::Image img = dev.read(a.handle(), whole);
            mcrf::dict_steal(out.get(), "read_in_pass",
                             PyBool_FromLong(read_ok && img.getPixel(8, 8) == green && img.getPixel(40, 8) == red));
        }
        if (dev.caps().native_gl) {
            R::Target a = R::Target::create(WH);
            bool flushed = false;
            {
                auto pass = ctx.beginPass(a, bg, R::View::pixels(WH));
                ctx.draw(rect(0.f, 0.f, 32.f, 32.f, green));
                ctx.runNative([&] { flushed = !ctx.hasRecordedWrite(a.handle()); });
                ctx.draw(rect(32.f, 0.f, 64.f, 32.f, blue));
            }
            const mcrf::Image img = dev.read(a.handle(), whole);
            mcrf::dict_steal(out.get(), "native_flushed",
                             PyBool_FromLong(flushed && img.getPixel(8, 8) == green && img.getPixel(40, 8) == blue));
        } else {
            throw std::runtime_error("the device has no native GL");
        }
        {
            const mcrf::Vector2u S2(48, 24);
            const R::SurfaceId s2 = dev.createSurface(nullptr, S2);
            bool alive_after_other = false, destroyed = false, drawn = false, backbuffer = false;
            {
                R::RenderContext ctx2(dev, s2);
                R::TextureDesc d;
                d.size = mcrf::Vector2u(2, 1);
                R::Texture tex = R::Texture::create(d);
                const std::uint8_t px[8] = {255, 0, 0, 255, 0, 255, 0, 255};
                dev.upload(tex.handle(), mcrf::IntRect(0, 0, 2, 1), px, 8);
                const R::TextureHandle h = tex.handle();
                R::Target b = R::Target::create(WH), a = R::Target::create(WH);
                {
                    auto pass2 = ctx2.beginPass(b, bg, R::View::pixels(WH));
                    auto v = rect(0.f, 0.f, 64.f, 32.f, mcrf::Color::White);
                    for (auto& q : v) q.uv = {q.pos.x == 0.f ? 0.f : 2.f, q.pos.y == 0.f ? 0.f : 1.f};
                    ctx2.draw(v, h);
                    tex.reset();   // queued: ctx2 names it
                    {   // the engine's context draws and submits a whole frame meanwhile
                        auto pass = ctx.beginPass(a, bg, R::View::pixels(WH));
                        ctx.draw(rect(0.f, 0.f, 32.f, 32.f, green));
                    }
                    (void)dev.textureSize(h);   // throws DeviceError if that submit freed it
                    alive_after_other = true;
                }
                try { (void)dev.textureSize(h); } catch (const R::DeviceError&) { destroyed = true; }
                const mcrf::Image img = dev.read(b.handle(), whole);
                drawn = img.getPixel(8, 8) == red && img.getPixel(56, 8) == green;
                {
                    auto pass2 = ctx2.beginBackbufferPass(blue, R::View::pixels(S2));
                    ctx2.draw(rect(0.f, 0.f, 24.f, 24.f, red));
                }
                const mcrf::Image bb = ctx2.read({}, mcrf::IntRect(0, 0, int(S2.x), int(S2.y)));
                backbuffer = bb.size() == S2 && dev.backbufferSize(s2) == S2 &&
                             bb.getPixel(4, 4) == red && bb.getPixel(40, 20) == blue &&
                             !ctx2.hasTarget();
            }
            dev.destroySurface(s2);
            mcrf::dict_steal(out.get(), "two_contexts",
                             PyBool_FromLong(alive_after_other && destroyed && drawn && backbuffer));
        }
        mcrf::dict_steal(out.get(), "scope_balanced", PyBool_FromLong(!ctx.hasTarget()));
    } catch (const std::exception& e) {
        PyErr_Format(PyExc_RuntimeError, "_mcrf_testhooks.render_deferred_probe: %s", e.what());
        return nullptr;
    }
    return out.release();
}

// tray_click(entry): as a user's click on a tray menu entry (SDL_ClickTrayEntry, #732 S4a): a
// checkbox toggles at once; the click is queued and its on_click runs after the next frame's input.
PyObject* trayClick(PyObject*, PyObject* entry)
{
    if (!PyTrayEntry::click(entry)) return nullptr;
    Py_RETURN_NONE;
}

PyMethodDef methods[] = {
    {"tray_click", trayClick, METH_O,
     MCRF_METHOD(_mcrf_testhooks, tray_click, MCRF_SIG("(entry: TrayEntry)", "None"), MCRF_DESC("Click a tray menu entry as a user would (SDL_ClickTrayEntry): a checkbox toggles now, on_click runs after the next frame's input."))},
    {"panel_open", panelOpen, METH_VARARGS,
     MCRF_METHOD(_mcrf_testhooks, panel_open, MCRF_SIG("(x: float, y: float, w: float, h: float)", "None"), MCRF_DESC("Open a native Panel holding a TextArea on the engine overlay."))},
    {"panel_state", panelState, METH_NOARGS,
     MCRF_METHOD(_mcrf_testhooks, panel_state, MCRF_SIG("()", "dict"), MCRF_DESC("The overlay panel's position, size, visibility, minimized and focus state, and its TextArea's text."))},
    {"panel_wrappers", panelWrappers, METH_NOARGS,
     MCRF_METHOD(_mcrf_testhooks, panel_wrappers, MCRF_SIG("()", "int"), MCRF_DESC("How many live Python wrappers the overlay panel and its parts have."))},
    {"window_resize", windowResize, METH_VARARGS,
     MCRF_METHOD(_mcrf_testhooks, window_resize, MCRF_SIG("(w: int, h: int)", "None"), MCRF_DESC("Headless: resize the main window's offscreen surface and route a Resized event, as a window system's resize does."))},
    {"panel_remove", panelRemove, METH_NOARGS,
     MCRF_METHOD(_mcrf_testhooks, panel_remove, MCRF_SIG("()", "None"), MCRF_DESC("Take the overlay panel away."))},
    {"explorer_rows", explorerRows, METH_NOARGS,
     MCRF_METHOD(_mcrf_testhooks, explorer_rows, MCRF_SIG("()", "dict"), MCRF_DESC("Every row of the native explorer model, depth first, with the live wrapper count before and after."))},
    {"explorer_describe", explorerDescribe, METH_VARARGS,
     MCRF_METHOD(_mcrf_testhooks, explorer_describe, MCRF_SIG("(row: int)", "tuple[str, int, int]"), MCRF_DESC("The explorer's describe() text for a row, with the live wrapper count before and after."))},
    {"explorer_check", explorerCheck, METH_VARARGS,
     MCRF_METHOD(_mcrf_testhooks, explorer_check, MCRF_SIG("(row: int, on: bool)", "bool"), MCRF_DESC("Toggle a row's check box; True if the model took it."))},
    {"explorer_generation", explorerGeneration, METH_NOARGS,
     MCRF_METHOD(_mcrf_testhooks, explorer_generation, MCRF_SIG("()", "int"), MCRF_DESC("The explorer model's generation (views rebuild when it moves)."))},
    {"treeview_model", treeviewModel, METH_O,
     MCRF_METHOD(_mcrf_testhooks, treeview_model, MCRF_SIG("(view: TreeView)", "dict"), MCRF_DESC("The entry count and generation of a Python TreeView's node model."))},
    {"textarea_screen", textareaScreen, METH_O,
     MCRF_METHOD(_mcrf_testhooks, textarea_screen, MCRF_SIG("(widget: TextArea | TextInput)", "dict"), MCRF_DESC("The text of a TextArea's cells and its terminal's title."))},
    {"tree_open", treeOpen, METH_VARARGS,
     MCRF_METHOD(_mcrf_testhooks, tree_open, MCRF_SIG("(x: float, y: float, w: float, h: float)", "None"), MCRF_DESC("Open a native TreeView of the explorer model on the engine overlay."))},
    {"tree_state", treeState, METH_NOARGS,
     MCRF_METHOD(_mcrf_testhooks, tree_state, MCRF_SIG("()", "dict"), MCRF_DESC("The overlay tree's row count, selected label, live wrapper count, its cells' text (screen) and its terminal's title."))},
    {"tree_remove", treeRemove, METH_NOARGS,
     MCRF_METHOD(_mcrf_testhooks, tree_remove, MCRF_SIG("()", "None"), MCRF_DESC("Take the overlay tree away."))},
    {"console_exec", consoleExec, METH_VARARGS,
     MCRF_METHOD(_mcrf_testhooks, console_exec, MCRF_SIG("(src: str, mode: str, colour: bool = False)", "dict"), MCRF_DESC("Run src through the developer tools' executor (mcrf::PyExec) as '<console>'; its result and output."))},
    {"console_state", consoleState, METH_NOARGS,
     MCRF_METHOD(_mcrf_testhooks, console_state, MCRF_SIG("()", "dict"), MCRF_DESC("The developer tools' state: enabled, focus, font size, live wrappers of their parts, and the console's log, input, block, prompt and history."))},
    {"window_image", windowImage, METH_O,
     MCRF_METHOD(_mcrf_testhooks, window_image, MCRF_SIG("(path: str)", "None"), MCRF_DESC("Save what the window shows: the captured frame with the engine overlay drawn on top."))},
    {"window_pixels", (PyCFunction)(void (*)(void))windowPixels, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(_mcrf_testhooks, window_pixels, MCRF_SIG("(window: Window | None = None)", "tuple[int, int, bytes]"), MCRF_DESC("The window's frame as the capture holds it (re-rendered, with the engine overlay, no profiler), unconverted: a transparent window's bytes are premultiplied RGBA (#732 S2)."))},
    {"console_font_size", consoleFontSize, METH_O,
     MCRF_METHOD(_mcrf_testhooks, console_font_size, MCRF_SIG("(px: int)", "int"), MCRF_DESC("Set the developer tools' font size as the size buttons do (clamped 8..32); returns the size in effect."))},
    {"console_fault", consoleFault, METH_O,
     MCRF_METHOD(_mcrf_testhooks, console_fault, MCRF_SIG("(widget: str)", "None"), MCRF_DESC("Report a forced terminal fault from the console's 'input' or 'log' widget."))},
    {"render_context_probe", renderContextProbe, METH_NOARGS,
     MCRF_METHOD(_mcrf_testhooks, render_context_probe, MCRF_SIG("()", "dict"), MCRF_DESC("Draw through the engine's RenderContext and the backend's raw-GL reference, offscreen; which results are byte-identical (#755)."))},
    {"render_shaders_probe", renderShadersProbe, METH_NOARGS,
     MCRF_METHOD(_mcrf_testhooks, render_shaders_probe, MCRF_SIG("()", "dict"), MCRF_DESC("Shader handles and per-draw uniform snapshots on the engine's device (#755 S6): the dialect name, and each other entry True when the device behaved as specified."))},
    {"read_unreadable_target_probe", readUnreadableTargetProbe, METH_NOARGS,
     MCRF_METHOD(_mcrf_testhooks, read_unreadable_target_probe, MCRF_SIG("()", "dict"), MCRF_DESC("Reads a render target whose storage the backend took away (#731 T5): whether the device raised DeviceError or returned an image, and whether it still works after."))},
    {"window_gone_probe", windowGoneProbe, METH_NOARGS,
     MCRF_METHOD(_mcrf_testhooks, window_gone_probe, MCRF_SIG("()", "dict"), MCRF_DESC("Frees a window before its render surface, on a device of its own (#731 B6): the errors the device raised, and whether it recovered and tore down."))},
    {"render_targets_probe", renderTargetsProbe, METH_NOARGS,
     MCRF_METHOD(_mcrf_testhooks, render_targets_probe, MCRF_SIG("()", "dict"), MCRF_DESC("Render targets, passes and transient targets on the engine's RenderContext (#755 S5): each entry True when the device behaved as specified."))},
    {"render_deferred_probe", renderDeferredProbe, METH_NOARGS,
     MCRF_METHOD(_mcrf_testhooks, render_deferred_probe, MCRF_SIG("()", "dict"), MCRF_DESC("The deferred frame on the engine's RenderContext (#755 S8): each entry True when a frame recorded and submitted later drew what immediate execution drew."))},
    {nullptr, nullptr, 0, nullptr}};

PyModuleDef module = {PyModuleDef_HEAD_INIT, mcrf::testhooks::MODULE_NAME,
                      "Testing hooks (#730): only in a build configured with -DMCRF_TEST_HOOKS=ON.",
                      -1, methods, nullptr, nullptr, nullptr, nullptr};

}  // namespace

PyObject* mcrf::testhooks::PyInit()
{
    return PyModule_Create(&module);
}
#endif  // MCRF_TEST_HOOKS
