#!/usr/bin/env python3
"""Proves every lint_bindings.py rule still has teeth: each fixture below must
produce exactly the expected findings, and the corrected form must produce none.
Run with the .venv-audit interpreter; exits nonzero on any mismatch."""
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import lint_bindings as lb  # noqa: E402

CASES = [
    # (name, source, expected sorted list of (rule, detail-prefix))
    ("identity alloc outside converter", """
PyObject* Foo::find(PyObject* self) {
    PyTypeObject* entity_type = &mcrfpydef::PyUIEntityType;
    auto o = (PyUIEntityObject*)entity_type->tp_alloc(entity_type, 0);
    return (PyObject*)o;
}""", [("identity-alloc", "tp_alloc PyUIEntityType")]),
    ("constructor allocates caller type: ok", """
PyObject* Foo::pynew(PyTypeObject* type, PyObject* a, PyObject* k) {
    return type->tp_alloc(type, 0);
}""", []),
    ("classmethod cast of cls: ok", """
PyObject* Foo::make(PyObject* cls, PyObject* a) {
    PyTypeObject* type = (PyTypeObject*)cls;
    return type->tp_alloc(type, 0);
}""", []),
    ("value type alloc: ok", """
PyObject* Foo::copy(PyObject* self) {
    auto type = &mcrfpydef::PyVectorType;
    return type->tp_alloc(type, 0);
}""", []),
    ("switch reassigns type: nearest assignment wins", """
static PyObject* conv(int k) {
    PyTypeObject* type = nullptr;
    switch (k) {
        case 0: { type = &mcrfpydef::PyVectorType; return type->tp_alloc(type, 0); }
        case 1: { type = &mcrfpydef::PyUIFrameType; return type->tp_alloc(type, 0); }
    }
    return nullptr;
}""", [("identity-alloc", "tp_alloc PyUIFrameType")]),
    ("identity wrapper built through pynew()", """
PyObject* PyFont::pyObject() {
    PyTypeObject* type = &mcrfpydef::PyFontType;
    PyObject* obj = PyFont::pynew(type, Py_None, Py_None);
    return obj;
}""", [("identity-alloc", "pynew PyFontType")]),
    ("C++ members without tp_dealloc", """
inline PyTypeObject PyFooType = {
    .tp_name = "mcrfpy.Foo",
    .tp_basicsize = sizeof(PyUIGridPointObject),
    .tp_itemsize = 0,
};""", [("missing-dealloc", "PyUIGridPointObject has C++ members")]),
    ("C++ members with tp_dealloc: ok", """
inline PyTypeObject PyFooType = {
    .tp_name = "mcrfpy.Foo",
    .tp_basicsize = sizeof(PyUIGridPointObject),
    .tp_itemsize = 0,
    .tp_dealloc = foo_dealloc,
};""", []),
    ("traverse reports a co-owned object's callbacks (#441)", """
inline PyTypeObject PyFooType = {
    .tp_name = "mcrfpy.Foo",
    .tp_traverse = [](PyObject* self, visitproc visit, void* arg) -> int {
        PyUIFrameObject* obj = (PyUIFrameObject*)self;
        if (obj->data && obj->data->click_callable) Py_VISIT(obj->data->click_callable->borrow());
        return 0;
    },
    .tp_clear = [](PyObject* self) -> int {
        ((PyUIFrameObject*)self)->data->click_unregister();
        return 0;
    },
};""", [("traverse-unguarded", ".tp_clear reaches"), ("traverse-unguarded", ".tp_traverse reaches")]),
    ("traverse behind the ownership guard: ok", """
inline PyTypeObject PyFooType = {
    .tp_name = "mcrfpy.Foo",
    .tp_traverse = [](PyObject* self, visitproc visit, void* arg) -> int {
        return UIDrawable::traverseWrapper(self, ((PyUIFrameObject*)self)->data, visit, arg);
    },
    .tp_clear = [](PyObject* self) -> int {
        auto& d = ((PyFooObject*)self)->data;
        if (d && mcrf::owns_exclusively(d.use_count(), 0)) d->clearOwned();
        return 0;
    },
};""", []),
    ("traverse of the wrapper's own fields: ok", """
inline PyTypeObject PyFooType = {
    .tp_name = "mcrfpy.Foo",
    .tp_traverse = [](PyObject* self, visitproc visit, void* arg) -> int {
        Py_VISIT(((PyFooObject*)self)->owner);
        return 0;
    },
};""", []),
    ("unclassified type", """
PyObject* f() { auto t = &mcrfpydef::PyBrandNewType; return t->tp_alloc(t, 0); }
""", [("unclassified", "tp_alloc PyBrandNewType")]),
    ("cached_wrapper converter: ok", """
PyObject* PyFoo::pyobject_for(const std::shared_ptr<Foo>& f) {
    return mcrf::cached_wrapper<PyUIFrameObject>(f->serial_number, &mcrfpydef::PyUIFrameType,
        [&](PyUIFrameObject* o) { o->data = f; });
}""", []),
    ("hand-rolled converter, even a pyobject_for", """
PyObject* UIDrawable::pyobject_for(std::shared_ptr<UIDrawable> d) {
    PyObject* c = PythonObjectCache::getInstance().lookup(d->serial_number);
    auto t = &mcrfpydef::PyUIFrameType; return t->tp_alloc(t, 0);
}""", [("cache-direct", "PythonObjectCache.lookup"), ("identity-alloc", "tp_alloc PyUIFrameType")]),
    ("direct cache use", """
int Foo::init(PyObject* self) {
    self->serial = PythonObjectCache::getInstance().assignSerial();
    return 0;
}""", [("cache-direct", "PythonObjectCache.assignSerial")]),
    ("borrowed sink with inline new ref", """
PyObject* m() { PyObject* d = PyDict_New();
    PyDict_SetItemString(d, "fps", PyLong_FromLong(60)); return d; }
""", [("borrowed-leak", "PyDict_SetItemString(..., PyLong_FromLong")]),
    ("borrowed sink with owned temp: ok", """
PyObject* m() { PyObject* d = PyDict_New(); PyObject* v = PyLong_FromLong(60);
    PyDict_SetItemString(d, "fps", v); Py_DECREF(v); return d; }
""", []),
    ("new ref inline to an arbitrary call", """
PyObject* f(PyObject* self, PyObject* kw) { return _click(self, PyTuple_New(0), kw); }
""", [("borrowed-leak", "_click(..., PyTuple_New")]),
    ("stealing sinks and N format: ok", """
void f(PyObject* t, double x) {
    PyTuple_SetItem(t, 0, PyFloat_FromDouble(x));
    Py_DECREF(PyObject_CallObject(t, NULL));
    PyObject* r = Py_BuildValue("(N)", PyLong_FromLong(1));
}""", []),
    ("from_arg never released", """
int Foo::set_pos(PyObject* self, PyObject* value, void*) {
    PyVectorObject* vec = PyVector::from_arg(value);
    if (!vec) return -1;
    use(vec->data); return 0;
}""", [("from-arg-owner", "vec = PyVector::from_arg")]),
    ("from_arg field returned is not ownership transfer", """
mcrf::Vector2f conv(PyObject* obj) {
    PyVectorObject* vec = PyVector::from_arg(obj);
    if (!vec) return mcrf::Vector2f(0, 0);
    return vec->data;
}""", [("from-arg-owner", "vec = PyVector::from_arg")]),
    ("from_arg returned to caller: ok", """
PyVectorObject* conv(PyObject* obj) {
    PyVectorObject* vec = PyVector::from_arg(obj);
    return vec;
}""", []),
    ("from_arg released: ok", """
int Foo::set_pos(PyObject* self, PyObject* value, void*) {
    PyVectorObject* vec = PyVector::from_arg(value);
    if (!vec) return -1;
    use(vec->data); Py_DECREF(vec); return 0;
}""", []),
    ("pin read as wrapper / release outside owner", """
void fire(std::shared_ptr<UIEntity>& e) {
    if (e->pyobject) call(e->pyobject);
    e->releasePyIdentity();
}""", [("pin-direct", "read pyobject"), ("pin-direct", "read pyobject"),
       ("pin-direct", "releasePyIdentity() call")]),
    ("entity pushed without leaving its old grid", """
void attach(std::shared_ptr<GridData> g, std::shared_ptr<UIEntity> e) {
    g->entities->push_back(e);
    e->setGrid(g);
}""", [("entity-unlinked", "g->entities->push_back")]),
    ("entity pushed after removeFromGrid: ok", """
void UIEntity::moveTo(std::shared_ptr<GridData> g) {
    removeFromGrid();
    g->entities->insert(g->entities->begin(), shared_from_this());
}""", []),
    ("link without the cycle check", """
int Foo::init(PyObject* self, PyObject* args) {
    child->setParent(self_data);
    vec->push_back(child);
    link_child(coll, child);
    return 0;
}""", [("adopt-unchecked", "child->setParent()"), ("adopt-unchecked", "link_child()")]),
    ("tp_name compared with strcmp (#559)", """
int Binding::init(PyObject* self, PyObject* target) {
    const char* type_name = Py_TYPE(target)->tp_name;
    if (strcmp(type_name, "mcrfpy.Frame") == 0) return 1;
    return 0;
}""", [("type-by-name", "strcmp() on tp_name")]),
    ("tp_name compared with a literal, and used in a message: only the compare is flagged", """
PyObject* f(PyObject* o) {
    if (std::string(Py_TYPE(o)->tp_name) == "mcrfpy.Frame") return nullptr;
    PyErr_Format(PyExc_TypeError, "got %s", Py_TYPE(o)->tp_name);
    return nullptr;
}""", [("type-by-name", "tp_name compared with a string literal")]),
    ("a type fetched from the module at call time (#559)", """
PyObject* g(PyObject* o) {
    PyTypeObject* t = (PyTypeObject*)PyObject_GetAttrString(McRFPy_API::mcrf_module, "VoxelGrid");
    if (!PyObject_TypeCheck(o, t)) return nullptr;
    return o;
}""", [("type-by-name", "type looked up in the module at call time")]),
    ("static type check, and a tp_name in a message only: ok", """
PyObject* h(PyObject* o) {
    if (!PyObject_TypeCheck(o, &mcrfpydef::PyVoxelGridType)) {
        PyErr_Format(PyExc_TypeError, "not a VoxelGrid: %s", Py_TYPE(o)->tp_name);
        return nullptr;
    }
    return o;
}""", []),
    ("bounds check, then a conversion, then the write (#558)", """
PyObject* Layer::set(PyColorLayerObject* self, PyObject* pos_obj, PyObject* color_obj) {
    int x, y;
    if (!PyPosition_FromObjectInt(pos_obj, &x, &y)) return NULL;
    if (x < 0 || x >= self->data->grid_x || y < 0 || y >= self->data->grid_y) return NULL;
    mcrf::Color color;
    if (!PyColor::to_color(color_obj, color)) return NULL;
    self->data->at(x, y) = color;
    Py_RETURN_NONE;
}""", [("check-then-convert", "self->data checked before PyColor::to_color()")]),
    ("convert first, then check and write: ok; re-check after the conversion: ok", """
PyObject* Layer::set(PyColorLayerObject* self, PyObject* pos_obj, PyObject* color_obj) {
    int x, y;
    if (!PyPosition_FromObjectInt(pos_obj, &x, &y)) return NULL;
    mcrf::Color color;
    if (!PyColor::to_color(color_obj, color)) return NULL;
    if (x < 0 || x >= self->data->grid_x || y < 0 || y >= self->data->grid_y) return NULL;
    self->data->at(x, y) = color;
    Py_RETURN_NONE;
}
PyObject* Layer::set2(PyColorLayerObject* self, PyObject* pos_obj, PyObject* color_obj) {
    int x, y;
    if (!PyPosition_FromObjectInt(pos_obj, &x, &y)) return NULL;
    if (x >= self->data->grid_x) return NULL;
    if (!WarnTileIndexAbove(*self->data, 3)) return NULL;
    if (x >= self->data->grid_x) return NULL;
    self->data->at(x, y) = 1;
    Py_RETURN_NONE;
}""", []),
    ("null checks and call-result checks are not bounds checks: ok", """
PyObject* Layer::f(PyColorLayerObject* self, PyObject* a) {
    if (!self->data) return NULL;
    if (apply(self->data, a) < 0) return NULL;
    int x;
    if (!PyPosition_FromObjectInt(a, &x, &x)) return NULL;
    self->data->at(x, 0) = 1;
    return nullptr;
}""", []),
    ("link after the cycle check, unlink, and the helper itself: ok", """
static void link_child(Coll* self, std::shared_ptr<UIDrawable> d) { d->setParent(self->owner.lock()); }
PyObject* append(Coll* self, PyObject* o) {
    if (!can_link(self, d)) return NULL;
    link_child(self, d);
    old->setParent(nullptr);
    Py_RETURN_NONE;
}
int set_parent(PyObject* self, PyObject* value) {
    if (!UIDrawable::canAdopt(p, d.get())) return -1;
    d->setParent(p);
    return 0;
}
bool Entity3D::moveToParent(const std::shared_ptr<Entity3D>& parent) {
    if (!parent->canAdopt(this)) return false;
    setParent(parent);
    return true;
}
void Entity3D::setParent(const std::shared_ptr<Entity3D>& p) { parent_ = p; }""", []),
    ("#653: a member function linking itself without the cycle check", """
bool Entity3D::moveToParent(const std::shared_ptr<Entity3D>& parent) {
    removeFromViewport();
    setParent(parent);
    return true;
}""", [("adopt-unchecked", "setParent() without canAdopt")]),
    ("#653: an Entity3D children_ insert needs the remove first", """
void Entity3D::adopt(const std::shared_ptr<Entity3D>& c) {
    children_->push_back(c);
}""", [("entity-unlinked", "children_->push_back() without")]),
    ("#754: backend value / input-enum types spelled sf::", """
// sf::Vector2f in a comment is fine
void f(sf::Keyboard::Key k, const sf::FloatRect& r) {
    std::vector<sf::Vector2i> cells;
    sf::Color c = sf::Color::White;
    if (k == sf::Keyboard::A && sf::Mouse::isButtonPressed(sf::Mouse::Left)) {}
    sf::Uint8 a = 0;
    const char* s = "sf::Color";
}""", [("backend-type", "sf::Keyboard::Key: use mcrf::Key"),
       ("backend-type", "sf::FloatRect: use mcrf::FloatRect"),
       ("backend-type", "sf::Vector2i: use mcrf::Vector2i"),
       ("backend-type", "sf::Color: use mcrf::Color"),
       ("backend-type", "sf::Color::White: use mcrf::Color"),
       ("backend-type", "sf::Keyboard::A: use mcrf::Key::A"),
       ("backend-type", "sf::Mouse::Left: use mcrf::MouseButton::Left"),
       ("backend-type", "sf::Uint8: use std::uint8_t"),
       ("backend-leak", "sf::Mouse")]),   # #755: an input query is not a type, but it is SFML
    ("#754: engine names, input queries and render objects: ok", """
void f(mcrf::Key k, const mcrf::FloatRect& r, sf::RenderTarget& t) {
    mcrf::Color c = mcrf::Color::White;
    if (k == mcrf::Key::A && sf::Mouse::isButtonPressed(mcrf::MouseButton::Left)) {}
    bool held = sf::Keyboard::isKeyPressed(mcrf::Key::LShift);
    std::uint8_t a = 0;
    if (ev.type == sf::Event::KeyPressed) {}
}""", [("backend-leak", "sf::RenderTarget"), ("backend-leak", "sf::Mouse"),
       ("backend-leak", "sf::Keyboard"), ("backend-leak", "sf::Event")]),
    ("#755: the backend leaking into engine code", """
#include <SFML/Graphics.hpp>
#include "backend/sdl3/Sdl3Device.h"
#include "render/RenderContext.h"
namespace sf { class RenderTarget; }
using namespace sf;
void f(mcrf::render::RenderContext& ctx, std::unique_ptr<sf::RenderTexture> rt) {
    sf::RenderTarget& t = ctx.legacyTarget();
    t.draw(sf::Sprite(), sf::BlendMode(sf::BlendMode::One, sf::BlendMode::Zero));
    sf::Color c = sf::Color::Red;   // a value type: backend-type's, reported once
    // sf::Shader in a comment, and "sf::Shader" in a string, are not code
    const char* s = "sf::Shader";
}""", [("backend-leak", "#include <SFML/Graphics.hpp>"),
       ("backend-leak", '#include "backend/sdl3/Sdl3Device.h": engine code includes no backend header'),
       ("backend-leak", "namespace sf"), ("backend-leak", "using namespace sf"),
       ("backend-leak", "sf::RenderTexture"), ("backend-leak", "sf::RenderTarget"),
       ("backend-leak", "sf::Sprite"), ("backend-leak", "sf::BlendMode"),
       ("backend-leak", "sf::BlendMode"), ("backend-leak", "sf::BlendMode"),
       ("backend-type", "sf::Color: use mcrf::Color"),
       ("backend-type", "sf::Color::Red: use mcrf::Color")]),
    ("#755: engine code on the render interface: ok", """
#include "render/RenderContext.h"
#include "render/DeviceFactory.h"
void f(mcrf::render::RenderContext& ctx, const std::vector<mcrf::render::Vertex>& v) {
    ctx.draw(v, {}, {mcrf::render::ShaderHandle{}, mcrf::render::Blend::Premultiplied});
    namespace mr = mcrf::render;
}""", []),
]

# (name, path the source is linted as, source, expected): the backend-leak rules by place.
PLACED_CASES = [
    ("#731: the SDL3 backend may include SDL and its own headers", "src/backend/sdl3/Sdl3Device.cpp", """
#include <SDL3/SDL.h>
#include <SDL3_mixer/SDL_mixer.h>
#include "backend/sdl3/Sdl3GL.h"
#include "render/DeviceFactory.h"
void f(SDL_Window* w) {}""", []),
    ("#731: SFML is nowhere, the SDL3 backend included", "src/backend/sdl3/Sdl3Device.cpp", """
#include <SFML/Graphics.hpp>
namespace sf { class RenderTarget; }
void f(sf::RenderTarget& t) { t.draw(sf::Sprite()); sf::Color c; }""",
     [("backend-leak", "#include <SFML/Graphics.hpp>"), ("backend-leak", "namespace sf"),
      ("backend-leak", "sf::RenderTarget"), ("backend-leak", "sf::Sprite"),
      ("backend-type", "sf::Color: use mcrf::Color")]),
    ("#731: src/platform/ is engine code: no SFML, no SDL", "src/platform/GLContext.cpp", """
#include <SDL3/SDL_video.h>
#include "SDL.h"
namespace sf { class RenderTarget; }
void f(sf::RenderTexture& t) { sf::Vector2f v; }""",
     [("backend-leak", "#include <SDL3/SDL_video.h>: SDL, for src/backend/sdl3/ only"),
      ("backend-leak", '#include "SDL.h": SDL, for src/backend/sdl3/ only'),
      ("backend-leak", "namespace sf"), ("backend-leak", "sf::RenderTexture"),
      ("backend-type", "sf::Vector2f: use mcrf::Vector2f")]),
    ("#731: engine code includes no SDL", "src/GameEngine.cpp", """
#include "platform/Platform.h"
#include "platform/GLContext.h"
#include <SDL3/SDL_events.h>
#include <SDL3_mixer/SDL_mixer.h>
""",
     [("backend-leak", "#include <SDL3/SDL_events.h>: SDL, for src/backend/sdl3/ only"),
      ("backend-leak", "#include <SDL3_mixer/SDL_mixer.h>: SDL, for src/backend/sdl3/ only")]),
    ("#755 S11: no engine file includes a backend header, the old factory neither", "src/render/DeviceFactory.cpp", """
#include "backend/sdl3/Sdl3Device.h"
std::unique_ptr<RenderDevice> createDevice(std::function<sf::RenderTarget&()> b) { return {}; }""",
     [("backend-leak", '#include "backend/sdl3/Sdl3Device.h": engine code includes no backend header'),
      ("backend-leak", "sf::RenderTarget")]),
    ("#755: another backend directory may include its own headers, not SDL or SFML", "src/backend/null/NullDevice.cpp", """
#include "backend/null/NullDevice.h"
#include <SDL3/SDL.h>
#include <SFML/Graphics.hpp>""",
     [("backend-leak", "#include <SDL3/SDL.h>: SDL, for src/backend/sdl3/ only"),
      ("backend-leak", "#include <SFML/Graphics.hpp>")]),
    ("#755 S12: a backend includes only its own headers", "src/backend/null/NullDevice.cpp", """
#include "backend/sdl3/Sdl3Keys.h"
#include "backend/null/NullThing.h"
#include "render/DeviceFactory.h"
""",
     [("backend-leak", '#include "backend/sdl3/Sdl3Keys.h": a backend includes only its own headers')]),
    ("#755 S11: EngineTypes.h is engine code: an alias of a backend type is backend-type's", "src/EngineTypes.h", """
namespace mcrf { using Vector2f = sf::Vector2f; using Key = sf::Keyboard::Key; }""",
     [("backend-type", "sf::Vector2f: use mcrf::Vector2f"), ("backend-type", "sf::Keyboard::Key: use mcrf::Key")]),
    ("#755 S11: Common.h includes no backend", "src/Common.h", """
#include <SFML/Graphics.hpp>
#include <SDL3/SDL.h>
#include "EngineTypes.h"
""",
     [("backend-leak", "#include <SFML/Graphics.hpp>"),
      ("backend-leak", "#include <SDL3/SDL.h>: SDL, for src/backend/sdl3/ only")]),
    ("#755 S7: the engine's text API takes the engine's UTF-8 std::string: ok", "src/UICaption.cpp", """
void UICaption::f(const std::string& utf8) { text.setString(utf8); label_.setString(W::encode(s)); }""", []),
]


def check(name, got, expected) -> bool:
    exp = sorted(expected)
    ok = len(got) == len(exp) and all(g[0] == e[0] and g[1].startswith(e[1]) for g, e in zip(got, exp))
    print(f"{'ok  ' if ok else 'FAIL'} {name}")
    if not ok:
        print(f"     expected {exp}\n     got      {got}")
    return ok


def main() -> int:
    failures = 0
    with tempfile.TemporaryDirectory(dir=lb.ROOT / "tools") as d:
        for i, (name, src, expected) in enumerate(CASES):
            p = Path(d) / f"case{i}.cpp"
            p.write_text(src)
            got = sorted((f.rule, f.detail) for f in lb.lint_file(p))
            failures += not check(name, got, expected)
    for name, rel, src, expected in PLACED_CASES:
        b = src.encode()
        tree = lb._PARSER.parse(b)
        got = sorted((f.rule, f.detail) for f in
                     lb.check_backend_types(b, tree, rel) + lb.check_backend_leak(b, tree, rel))
        failures += not check(name, got, expected)
    # #755 S11: a backend finding in Common.h / EngineTypes.h can never be baselined; #731:
    # nor can SFML anywhere. An SDL include outside its directory elsewhere can (empty baseline).
    hard = [("backend-leak|src/Common.h|<file-scope>|#include <SDL3/SDL.h>: SDL, for src/backend/sdl3/ only", True),
            ("backend-type|src/EngineTypes.h|<file-scope>|sf::Color: use mcrf::Color", True),
            ("backend-leak|src/UIFrame.cpp|f|sf::Sprite", True),
            ("backend-leak|src/UIFrame.cpp|<file-scope>|#include <SFML/Graphics.hpp>", True),
            ("backend-leak|src/UIFrame.cpp|<file-scope>|namespace sf", True),
            ("backend-type|src/backend/sdl3/Sdl3Device.cpp|f|sf::Vector2f: use mcrf::Vector2f", True),
            ("backend-leak|src/GameEngine.cpp|<file-scope>|#include <SDL3/SDL.h>: SDL, for src/backend/sdl3/ only", False),
            ("identity-alloc|src/Common.h|f|tp_alloc PyUIEntityType", False)]
    for key, want in hard:
        failures += not check(f"is_hard({key.split('|')[1]}, {key.split('|')[0]})",
                              [("hard", str(lb.is_hard(key)))], [("hard", str(want))])
    total = len(CASES) + len(PLACED_CASES) + len(hard)
    print(f"lint_bindings self-test: {total - failures}/{total} passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
