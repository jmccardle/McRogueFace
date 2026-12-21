#include "widgets/WidgetCommon.h"
#include "EngineOverlay.h"
#include "GameEngine.h"
#include "PyScene.h"
#include "UIDrawable.h"
#include "McRFPy_API.h"
#include "PyFont.h"
#include "PyWrap.h"
#include "Theme.h"
#include "Utf8.h"
#include <ghostty/vt.h>

namespace mcrf {
namespace widgets {

std::u32string decode(std::string_view utf8)
{
    const std::string s(utf8);
    std::u32string out;
    out.reserve(s.size());
    size_t i = 0;
    while (i < s.size()) out.push_back(utf8::next_codepoint(s, i));
    return out;
}

void appendUtf8(std::string& out, uint32_t cp)
{
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

std::string encode(std::u32string_view text)
{
    std::string out;
    out.reserve(text.size());
    for (char32_t c : text) appendUtf8(out, static_cast<uint32_t>(c));
    return out;
}

int cellWidth(uint32_t cp)
{
    if (cp < 0x7F) return cp >= 0x20 ? 1 : 0;
    const int w = ghostty_unicode_codepoint_width(cp);
    return w > 2 ? 2 : w;
}

int controlPicture(char32_t cp, char32_t (&out)[2])
{
    if (cp < 0x20) {
        out[0] = 0x2400 + cp;
        return 1;
    }
    if (cp == 0x7F) {
        out[0] = 0x2421;
        return 1;
    }
    if (cp >= 0x80 && cp < 0xA0) {
        out[0] = 0x241B;
        out[1] = cp - 0x40;
        return 2;
    }
    return 0;
}

bool textOrBytes(PyObject* value, std::string& out, const char* what)
{
    if (PyBytes_Check(value)) {
        out.assign(PyBytes_AS_STRING(value), static_cast<size_t>(PyBytes_GET_SIZE(value)));
        return true;
    }
    if (PyUnicode_Check(value)) return pyString(value, out, what);
    PyErr_Format(PyExc_TypeError, "%s must be a str or bytes, not %.200s", what, Py_TYPE(value)->tp_name);
    return false;
}

bool pyString(PyObject* value, std::string& out, const char* what)
{
    if (!PyUnicode_Check(value)) {
        PyErr_Format(PyExc_TypeError, "%s must be a str, not %.200s", what, Py_TYPE(value)->tp_name);
        return false;
    }
    Py_ssize_t n = 0;
    const char* s = PyUnicode_AsUTF8AndSize(value, &n);
    if (!s) return false;   // lone surrogates are not text (#477)
    out.assign(s, static_cast<size_t>(n));
    return true;
}

std::shared_ptr<PyFont> effectiveFont(const FontChoice& own, const Theme& theme)
{
    return own.font ? own.font : theme.effectiveFont();
}

unsigned effectiveFontSize(const FontChoice& own, const Theme& theme)
{
    return own.size ? own.size : theme.font_size;
}

PyObject* themeToPython(const std::shared_ptr<Theme>& own)
{
    if (!own) Py_RETURN_NONE;
    return PyTheme::pyobject_for(own);
}

bool themeFromPython(PyObject* value, std::shared_ptr<Theme>& out)
{
    if (!value || value == Py_None) { out.reset(); return true; }
    if (!PyObject_TypeCheck(value, &mcrfpydef::PyThemeType)) {
        PyErr_Format(PyExc_TypeError, "theme must be a Theme or None, not %.200s", Py_TYPE(value)->tp_name);
        return false;
    }
    out = reinterpret_cast<PyThemeObject*>(value)->data;
    return true;
}

PyObject* fontToPython(const FontChoice& own)
{
    return PyFont::pyobject_for(own.font);   // None while unset
}

bool fontFromPython(PyObject* value, FontChoice& own)
{
    if (!value || value == Py_None) { own.font.reset(); return true; }
    if (!PyObject_TypeCheck(value, &mcrfpydef::PyFontType)) {
        PyErr_Format(PyExc_TypeError, "font must be a Font or None, not %.200s", Py_TYPE(value)->tp_name);
        return false;
    }
    own.font = reinterpret_cast<PyFontObject*>(value)->data;
    return true;
}

PyObject* fontSizeToPython(const FontChoice& own)
{
    if (!own.size) Py_RETURN_NONE;
    return PyLong_FromUnsignedLong(own.size);
}

bool fontSizeFromPython(PyObject* value, FontChoice& own)
{
    if (!value || value == Py_None) { own.size = 0; return true; }
    if (!PyLong_Check(value) || PyBool_Check(value)) {
        PyErr_Format(PyExc_TypeError, "font_size must be an int or None, not %.200s", Py_TYPE(value)->tp_name);
        return false;
    }
    int overflow = 0;
    const long v = PyLong_AsLongAndOverflow(value, &overflow);
    if (v == -1 && PyErr_Occurred()) return false;
    if (overflow || v < 1 || v > 2048) {
        PyErr_Format(PyExc_ValueError, "font_size must be between 1 and 2048 pixels, got %R", value);
        return false;
    }
    own.size = static_cast<unsigned>(v);
    return true;
}

void callIgnoringResult(PyObject* callable, std::initializer_list<PyObject*> args, const char* what)
{
    if (!callable) return;
    PyRef cb(Py_NewRef(callable));   // the callback may replace itself
    PyRef r(PyObject_Vectorcall(cb.get(), const_cast<PyObject* const*>(args.begin()), args.size(), nullptr));
    if (!r) mcrf::print_callback_error(what);
}

bool refuseDelete(PyObject* value, const char* name)
{
    if (value) return false;
    PyErr_Format(PyExc_AttributeError, "cannot delete %s", name);
    return true;
}

bool pyBool(PyObject* value, bool& out, const char* name)
{
    if (!PyBool_Check(value)) {
        PyErr_Format(PyExc_TypeError, "%s must be a bool, not %.200s", name, Py_TYPE(value)->tp_name);
        return false;
    }
    out = value == Py_True;
    return true;
}

PyObject* pyStr(const std::string& utf8)
{
    return PyUnicode_DecodeUTF8(utf8.data(), static_cast<Py_ssize_t>(utf8.size()), "replace");
}

bool pyLabel(PyObject* value, std::string& out, const char* name)
{
    std::string s;
    if (!pyString(value, s, name)) return false;
    for (char32_t c : decode(s)) {
        if (c < 0x20 || (c >= 0x7F && c < 0xA0)) {
            PyErr_Format(PyExc_ValueError, "%s is one line with no control characters", name);
            return false;
        }
    }
    out = std::move(s);   // only a valid label replaces the old one
    return true;
}

bool setCallable(std::unique_ptr<PyCallable>& c, PyObject* value, const char* name)
{
    if (value == Py_None) {
        c.reset();
        return true;
    }
    if (!PyCallable_Check(value)) {
        PyErr_Format(PyExc_TypeError, "%s must be callable or None", name);
        return false;
    }
    c = std::make_unique<PyCallable>(value);
    return true;
}

PyObject* getCallable(const std::unique_ptr<PyCallable>& c)
{
    if (c && !c->isNone()) return Py_NewRef(c->borrow());
    Py_RETURN_NONE;
}

bool isWithin(const UIDrawable& d, const UIDrawable& ancestor)
{
    if (&d == &ancestor) return true;
    for (auto p = d.getParent(); p; p = p->getParent())
        if (p.get() == &ancestor) return true;
    return false;
}

std::shared_ptr<UIDrawable> rootFocus(const UIDrawable& d)
{
    if (auto* game = McRFPy_API::game) {
        auto& overlay = game->overlay();
        if (overlay.contains(d)) return overlay.focus();
    }
    auto scene = d.owningScene();
    return scene ? scene->focus.lock() : nullptr;
}

bool focusWithin(const UIDrawable& d)
{
    auto f = rootFocus(d);
    return f && isWithin(*f, d);
}

bool requestFocus(const std::shared_ptr<UIDrawable>& d)
{
    if (!d) return false;
    auto* game = McRFPy_API::game;
    if (!game) return false;
    // #732 S5a: the overlay of the window that holds it
    if (mcrf::EngineWindow* w = game->windowWithOverlayContent(*d)) {
        if (!w->overlay.focusable(*d)) return false;
        w->overlay.setFocus(w->input, d);
        return true;
    }
    auto scene = d->owningScene();
    auto* pyscene = scene ? dynamic_cast<PyScene*>(scene.get()) : nullptr;
    if (!pyscene || !pyscene->focusable(*d)) return false;
    pyscene->setFocus(d);
    return true;
}

}  // namespace widgets
}  // namespace mcrf
