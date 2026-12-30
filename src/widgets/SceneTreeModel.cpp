#include <stdexcept>
#include "widgets/SceneTreeModel.h"
#include "GameEngine.h"
#include "GridData.h"
#include "McRFPy_API.h"
#include "PyWrap.h"
#include "UIDrawable.h"
#include "UIEntity.h"
#include "UIGridView.h"
#include "widgets/UIPanel.h"
#include <algorithm>
#include <cstdio>
#include <sstream>

namespace mcrf {

namespace {

GameEngine* engine() { return McRFPy_API::game; }

bool hasWrapper(uint64_t serial)
{
    if (serial == 0) return false;
    PyRef w(live_wrapper(serial));
    return static_cast<bool>(w);
}

std::string address(const void* p)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "@%p", p);
    return buf;
}

std::string num(float v)
{
    std::ostringstream ss;
    ss << v;
    return ss.str();
}

// repr(obj) as text. A raise is shown, not reported as a callback failure; a SystemExit is
// deferred as in the console (print_console_exception).
std::string reprText(PyObject* obj)
{
    PyRef r(PyObject_Repr(obj));
    if (r) {
        Py_ssize_t n = 0;
        const char* s = PyUnicode_AsUTF8AndSize(r.get(), &n);
        if (s) return std::string(s, static_cast<size_t>(n));
    }
    if (PyErr_ExceptionMatches(PyExc_SystemExit)) {
        print_console_exception();
        return "<repr raised SystemExit>";
    }
    PyObject* exc = PyErr_GetRaisedException();
    std::string text = "<repr raised ";
    text += exc ? Py_TYPE(exc)->tp_name : "an error";
    if (exc) {
        PyRef msg(PyObject_Str(exc));
        const char* m = msg ? PyUnicode_AsUTF8(msg.get()) : nullptr;
        if (m && *m) text += std::string(": ") + m;
        else PyErr_Clear();
    }
    Py_XDECREF(exc);
    return text + ">";
}

// The drawables listed under a drawable: what the hit-test descends into.
std::shared_ptr<std::vector<std::shared_ptr<UIDrawable>>> subDrawables(UIDrawable& d)
{
    return d.inputChildren();
}

std::shared_ptr<std::vector<std::shared_ptr<UIEntity>>> entitiesOf(UIDrawable& d)
{
    if (d.derived_type() != PyObjectsEnum::UIGRIDVIEW) return nullptr;
    GridData* g = d.asGridData();
    return g ? g->entities : nullptr;
}

// A minimized Panel keeps its parts' visibility to restore: the check box is that (UIPanel).
UIPanel* panelOf(const UIDrawable& d)
{
    auto p = d.getParent();
    return p && p->derived_type() == PyObjectsEnum::UIPANEL ? static_cast<UIPanel*>(p.get()) : nullptr;
}

}  // namespace

const char* SceneTreeModel::typeName(const UIDrawable& d)
{
    switch (const_cast<UIDrawable&>(d).derived_type()) {
        case PyObjectsEnum::UIFRAME: return "Frame";
        case PyObjectsEnum::UICAPTION: return "Caption";
        case PyObjectsEnum::UISPRITE: return "Sprite";
        case PyObjectsEnum::UIGRIDVIEW: return "Grid";
        case PyObjectsEnum::UILINE: return "Line";
        case PyObjectsEnum::UICIRCLE: return "Circle";
        case PyObjectsEnum::UIARC: return "Arc";
        case PyObjectsEnum::UIPARTICLEEMITTER: return "ParticleEmitter";
        case PyObjectsEnum::UIVIEWPORT3D: return "Viewport3D";
        case PyObjectsEnum::UITEXTAREA: return "TextArea";
        case PyObjectsEnum::UITEXTINPUT: return "TextInput";
        case PyObjectsEnum::UIBUTTON: return "Button";
        case PyObjectsEnum::UIPANEL: return "Panel";
        case PyObjectsEnum::UISCROLLVIEW: return "ScrollView";
        case PyObjectsEnum::UITREEVIEW: return "TreeView";
        case PyObjectsEnum::UINATIVE: return "Native";
    }
    // #825: no catch-all name: a new kind must be named above (-Wswitch flags it).
    throw std::logic_error("SceneTreeModel::typeName: unhandled PyObjectsEnum");
}

void SceneTreeModel::refresh()
{
    ++generation_;
    for (auto it = entries_.begin(); it != entries_.end();) {
        const Entry& e = it->second;
        const bool gone = (e.kind == Kind::Drawable && e.drawable.expired()) ||
                          (e.kind == Kind::Entity && e.entity.expired()) ||
                          (e.kind == Kind::Scene && !(engine() && engine()->getScene(e.scene)));
        if (!gone) {
            ++it;
            continue;
        }
        if (e.kind == Kind::Scene) scene_keys_.erase(e.scene);
        auto o = object_keys_.find(e.object);
        if (o != object_keys_.end() && o->second == it->first) object_keys_.erase(o);
        it = entries_.erase(it);
    }
}

const SceneTreeModel::Entry* SceneTreeModel::entry(TreeKey key) const
{
    auto it = entries_.find(key);
    return it == entries_.end() ? nullptr : &it->second;
}

TreeKey SceneTreeModel::keyForScene(const std::string& name)
{
    auto it = scene_keys_.find(name);
    if (it != scene_keys_.end()) return it->second;
    const TreeKey k = next_key_++;
    Entry e{Kind::Scene};
    e.scene = name;
    entries_.emplace(k, std::move(e));
    scene_keys_.emplace(name, k);
    return k;
}

TreeKey SceneTreeModel::keyFor(const std::shared_ptr<UIDrawable>& d, TreeKey parent)
{
    auto it = object_keys_.find(d.get());
    if (it != object_keys_.end()) {
        auto e = entries_.find(it->second);
        if (e != entries_.end() && e->second.kind == Kind::Drawable && e->second.drawable.lock() == d) {
            e->second.parent = parent;   // it may have moved since it was last listed
            return it->second;
        }
        if (e != entries_.end()) entries_.erase(e);   // an old object at a reused address
    }
    const TreeKey k = next_key_++;
    Entry e{Kind::Drawable, parent};
    e.drawable = d;
    e.object = d.get();
    entries_.emplace(k, std::move(e));
    object_keys_[d.get()] = k;
    return k;
}

TreeKey SceneTreeModel::keyFor(const std::shared_ptr<UIEntity>& ent, TreeKey parent)
{
    auto it = object_keys_.find(ent.get());
    if (it != object_keys_.end()) {
        auto e = entries_.find(it->second);
        if (e != entries_.end() && e->second.kind == Kind::Entity && e->second.entity.lock() == ent) {
            e->second.parent = parent;
            return it->second;
        }
        if (e != entries_.end()) entries_.erase(e);
    }
    const TreeKey k = next_key_++;
    Entry e{Kind::Entity, parent};
    e.entity = ent;
    e.object = ent.get();
    entries_.emplace(k, std::move(e));
    object_keys_[ent.get()] = k;
    return k;
}

bool SceneTreeModel::valid(TreeKey key) const
{
    if (key == 0) return true;
    const Entry* e = entry(key);
    if (!e) return false;
    switch (e->kind) {
        case Kind::Scene: return engine() && engine()->getScene(e->scene) != nullptr;
        case Kind::Drawable: return !e->drawable.expired();
        case Kind::Entity: return !e->entity.expired();
    }
    return false;
}

bool SceneTreeModel::hasChildren(TreeKey key) const
{
    if (key == 0) return engine() && !engine()->getSceneNames().empty();
    const Entry* e = entry(key);
    if (!e) return false;
    if (e->kind == Kind::Scene) {
        auto ui = engine() ? engine()->scene_ui(e->scene) : nullptr;
        return ui && !ui->empty();
    }
    if (e->kind == Kind::Drawable) {
        auto d = e->drawable.lock();
        if (!d) return false;
        auto kids = subDrawables(*d);
        auto ents = entitiesOf(*d);
        return (kids && !kids->empty()) || (ents && !ents->empty());
    }
    return false;
}

void SceneTreeModel::children(TreeKey key, std::vector<TreeKey>& out)
{
    out.clear();
    if (!engine()) return;
    if (key == 0) {
        auto names = engine()->getSceneNames();
        std::sort(names.begin(), names.end());
        for (const auto& n : names) out.push_back(keyForScene(n));
        return;
    }
    const Entry* e = entry(key);
    if (!e) return;
    if (e->kind == Kind::Scene) {
        auto ui = engine()->scene_ui(e->scene);
        if (!ui) return;
        const std::vector<std::shared_ptr<UIDrawable>> copy = *ui;   // keyFor() may rehash entries_
        for (const auto& d : copy)
            if (d) out.push_back(keyFor(d, key));
        return;
    }
    if (e->kind == Kind::Drawable) {
        auto d = e->drawable.lock();
        if (!d) return;
        if (auto kids = subDrawables(*d)) {
            const std::vector<std::shared_ptr<UIDrawable>> copy = *kids;
            for (const auto& c : copy)
                if (c) out.push_back(keyFor(c, key));
        }
        if (auto ents = entitiesOf(*d)) {
            const std::vector<std::shared_ptr<UIEntity>> copy = *ents;
            for (const auto& en : copy)
                if (en) out.push_back(keyFor(en, key));
        }
    }
}

TreeKey SceneTreeModel::parent(TreeKey key) const
{
    const Entry* e = entry(key);
    return e ? e->parent : 0;
}

TreeRow SceneTreeModel::row(TreeKey key)
{
    TreeRow r;
    const Entry* e = entry(key);
    if (!e) return r;
    switch (e->kind) {
        case Kind::Scene: {
            r.label = e->scene;
            const bool active = engine() && engine()->sceneName() == e->scene;
            r.emphasized = active;
            if (active) r.detail = "active";
            break;
        }
        case Kind::Drawable: {
            auto d = e->drawable.lock();
            if (!d) break;
            r.label = typeName(*d);
            if (!d->name.empty()) r.label += " \"" + d->name + "\"";
            auto kids = subDrawables(*d);
            auto ents = entitiesOf(*d);
            const size_t nk = kids ? kids->size() : 0, ne = ents ? ents->size() : 0;
            if (nk) r.detail = std::to_string(nk) + (nk == 1 ? " child" : " children");
            if (ne) r.detail += (r.detail.empty() ? "" : ", ") + std::to_string(ne) + (ne == 1 ? " entity" : " entities");
            if (UIPanel* panel = panelOf(*d)) r.checked = panel->partVisible(*d);
            else r.checked = d->visible;
            r.backing = hasWrapper(d->serial_number) ? Backing::Python : Backing::CppOnly;
            break;
        }
        case Kind::Entity: {
            auto en = e->entity.lock();
            if (!en) break;
            r.label = "Entity";
            r.detail = "(" + num(en->position.x) + ", " + num(en->position.y) + ")";
            r.backing = hasWrapper(en->serial_number) ? Backing::Python : Backing::CppOnly;
            break;
        }
    }
    return r;
}

bool SceneTreeModel::setChecked(TreeKey key, bool checked)
{
    const Entry* e = entry(key);
    if (!e || e->kind != Kind::Drawable) return false;
    auto d = e->drawable.lock();
    if (!d) return false;
    if (UIPanel* panel = panelOf(*d)) {
        panel->setPartVisible(*d, checked);
    } else if (d->visible != checked) {
        d->assignVisible(checked);
    }
    ++generation_;   // the row changed: views re-read it
    return true;
}

std::string SceneTreeModel::describe(TreeKey key)
{
    const Entry* e = entry(key);
    if (!e) return {};
    switch (e->kind) {
        case Kind::Scene:
            return "Scene \"" + e->scene + "\"" + (engine() && engine()->sceneName() == e->scene ? " (active)" : "");
        case Kind::Drawable: {
            auto d = e->drawable.lock();
            if (!d) return {};
            if (d->serial_number && python_alive()) {
                PyRef w(live_wrapper(d->serial_number));
                if (w) return reprText(w.get());
            }
            const mcrf::FloatRect b = d->layoutBounds();
            std::string s = typeName(*d);
            if (!d->name.empty()) s += " \"" + d->name + "\"";
            s += " " + address(d.get()) + " pos=(" + num(b.left) + ", " + num(b.top) + ") size=(" + num(b.width) +
                 ", " + num(b.height) + ")" + (d->visible ? "" : " hidden");
            return s;
        }
        case Kind::Entity: {
            auto en = e->entity.lock();
            if (!en) return {};
            if (en->serial_number && python_alive()) {
                PyRef w(live_wrapper(en->serial_number));
                if (w) return reprText(w.get());
            }
            return "Entity " + address(en.get()) + " at (" + num(en->position.x) + ", " + num(en->position.y) + ")";
        }
    }
    return {};
}

std::string SceneTreeModel::sceneName(TreeKey key) const
{
    const Entry* e = entry(key);
    return e && e->kind == Kind::Scene ? e->scene : std::string();
}

std::shared_ptr<UIDrawable> SceneTreeModel::drawableAt(TreeKey key) const
{
    const Entry* e = entry(key);
    return e && e->kind == Kind::Drawable ? e->drawable.lock() : nullptr;
}

std::shared_ptr<UIEntity> SceneTreeModel::entityAt(TreeKey key) const
{
    const Entry* e = entry(key);
    return e && e->kind == Kind::Entity ? e->entity.lock() : nullptr;
}

}  // namespace mcrf
