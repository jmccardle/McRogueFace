// #730: mcrf::Theme and mcrfpy.Theme -- see Theme.h.
#include "Theme.h"
#include "McRFPy_API.h"
#include "McRFPy_Doc.h"
#include "PyColor.h"
#include "PyFont.h"
#include "PyWrap.h"
#include <atomic>
#include <cmath>
#include <cstring>
#include <sstream>

namespace mcrf {

uint64_t Theme::nextGeneration()
{
    static std::atomic<uint64_t> counter{0};
    return ++counter;
}

std::array<mcrf::Color, 16> Theme::defaultAnsi()
{
    // libghostty-vt's built-in palette 0-15, which a TerminalLayer starts with: a theme left at
    // its defaults changes nothing in the widgets' terminals.
    return {mcrf::Color(29, 31, 33),    mcrf::Color(204, 102, 102), mcrf::Color(181, 189, 104), mcrf::Color(240, 198, 116),
            mcrf::Color(129, 162, 190), mcrf::Color(178, 148, 187), mcrf::Color(138, 190, 183), mcrf::Color(197, 200, 198),
            mcrf::Color(102, 102, 102), mcrf::Color(213, 78, 83),   mcrf::Color(185, 202, 74),  mcrf::Color(231, 197, 71),
            mcrf::Color(122, 166, 218), mcrf::Color(195, 151, 216), mcrf::Color(112, 192, 177), mcrf::Color(234, 234, 234)};
}

Theme::~Theme()
{
    if (serial_number != 0) mcrf::unregister_wrapper(serial_number);
}

void Theme::reset()
{
#define MCRF_THEME_RESET_COLOUR(name, r, g, b, a, doc) name = mcrf::Color(r, g, b, a);
    MCRF_THEME_COLOURS(MCRF_THEME_RESET_COLOUR)
#undef MCRF_THEME_RESET_COLOUR
#define MCRF_THEME_RESET_FLOAT(name, dflt, doc) name = dflt;
    MCRF_THEME_FLOATS(MCRF_THEME_RESET_FLOAT)
#undef MCRF_THEME_RESET_FLOAT
    font.reset();
    font_size = 16;
    ansi = defaultAnsi();
    touch();
}

void Theme::assign(const Theme& o)
{
    if (&o == this) { touch(); return; }
#define MCRF_THEME_ASSIGN_COLOUR(name, r, g, b, a, doc) name = o.name;
    MCRF_THEME_COLOURS(MCRF_THEME_ASSIGN_COLOUR)
#undef MCRF_THEME_ASSIGN_COLOUR
#define MCRF_THEME_ASSIGN_FLOAT(name, dflt, doc) name = o.name;
    MCRF_THEME_FLOATS(MCRF_THEME_ASSIGN_FLOAT)
#undef MCRF_THEME_ASSIGN_FLOAT
    font = o.font;
    font_size = o.font_size;
    ansi = o.ansi;
    touch();
}

std::shared_ptr<PyFont> Theme::effectiveFont() const
{
    return font ? font : McRFPy_API::defaultFont();
}

const std::shared_ptr<Theme>& theme()
{
    static const std::shared_ptr<Theme> global = std::make_shared<Theme>();
    return global;
}

void releaseThemeReferences()
{
    theme()->font.reset();
}

}  // namespace mcrf

// =============================================================================
// Python: mcrfpy.Theme
// =============================================================================

namespace {

// One index per field (colours first, then floats), carried in the getset closure.
enum ColourField : intptr_t {
#define MCRF_THEME_ENUM_COLOUR(name, r, g, b, a, doc) CF_##name,
    MCRF_THEME_COLOURS(MCRF_THEME_ENUM_COLOUR)
#undef MCRF_THEME_ENUM_COLOUR
    CF_COUNT
};
enum FloatField : intptr_t {
#define MCRF_THEME_ENUM_FLOAT(name, dflt, doc) FF_##name,
    MCRF_THEME_FLOATS(MCRF_THEME_ENUM_FLOAT)
#undef MCRF_THEME_ENUM_FLOAT
    FF_COUNT
};

mcrf::Color& colour_field(mcrf::Theme& t, intptr_t i)
{
    switch (i) {
#define MCRF_THEME_CASE_COLOUR(name, r, g, b, a, doc) case CF_##name: return t.name;
        MCRF_THEME_COLOURS(MCRF_THEME_CASE_COLOUR)
#undef MCRF_THEME_CASE_COLOUR
    }
    return t.text;   // unreachable: the closure is one of the enum values
}

float& float_field(mcrf::Theme& t, intptr_t i)
{
    switch (i) {
#define MCRF_THEME_CASE_FLOAT(name, dflt, doc) case FF_##name: return t.name;
        MCRF_THEME_FLOATS(MCRF_THEME_CASE_FLOAT)
#undef MCRF_THEME_CASE_FLOAT
    }
    return t.padding;   // unreachable
}

const char* float_name(intptr_t i)
{
    switch (i) {
#define MCRF_THEME_NAME_FLOAT(name, dflt, doc) case FF_##name: return #name;
        MCRF_THEME_FLOATS(MCRF_THEME_NAME_FLOAT)
#undef MCRF_THEME_NAME_FLOAT
    }
    return "?";
}

mcrf::Theme* theme_of(PyObject* self)
{
    auto* o = reinterpret_cast<PyThemeObject*>(self);
    if (!o->data) {
        PyErr_SetString(PyExc_RuntimeError, "Theme is not initialized");
        return nullptr;
    }
    return o->data.get();
}

bool refuse_delete(PyObject* value, const char* name)
{
    if (value) return false;
    PyErr_Format(PyExc_TypeError, "cannot delete Theme.%s", name);
    return true;
}

PyObject* get_colour(PyObject* self, void* closure)
{
    auto* t = theme_of(self);
    if (!t) return nullptr;
    return PyColor(colour_field(*t, reinterpret_cast<intptr_t>(closure))).pyObject();
}

int set_colour(PyObject* self, PyObject* value, void* closure)
{
    auto* t = theme_of(self);
    if (!t) return -1;
    if (refuse_delete(value, "colour")) return -1;
    mcrf::Color c;
    if (!PyColor::to_color(value, c)) return -1;   // #450
    colour_field(*t, reinterpret_cast<intptr_t>(closure)) = c;
    t->touch();
    return 0;
}

PyObject* get_float(PyObject* self, void* closure)
{
    auto* t = theme_of(self);
    if (!t) return nullptr;
    return PyFloat_FromDouble(float_field(*t, reinterpret_cast<intptr_t>(closure)));
}

int set_float(PyObject* self, PyObject* value, void* closure)
{
    auto* t = theme_of(self);
    if (!t) return -1;
    const intptr_t i = reinterpret_cast<intptr_t>(closure);
    const char* name = float_name(i);
    if (refuse_delete(value, name)) return -1;
    float v;
    if (!mcrf::to_float(value, v, name)) return -1;
    if (v < 0.0f) {
        PyErr_Format(PyExc_ValueError, "Theme.%s must be >= 0, got %R", name, value);
        return -1;
    }
    float_field(*t, i) = v;
    t->touch();
    return 0;
}

PyObject* get_font(PyObject* self, void*)
{
    auto* t = theme_of(self);
    if (!t) return nullptr;
    return PyFont::pyobject_for(t->font);   // None while unset (mcrfpy.default_font is used)
}

int set_font(PyObject* self, PyObject* value, void*)
{
    auto* t = theme_of(self);
    if (!t) return -1;
    if (refuse_delete(value, "font")) return -1;
    if (value == Py_None) {
        t->font.reset();
    } else if (PyObject_TypeCheck(value, &mcrfpydef::PyFontType)) {
        t->font = reinterpret_cast<PyFontObject*>(value)->data;
    } else {
        PyErr_Format(PyExc_TypeError, "Theme.font must be a Font or None, not %.200s", Py_TYPE(value)->tp_name);
        return -1;
    }
    t->touch();
    return 0;
}

PyObject* get_font_size(PyObject* self, void*)
{
    auto* t = theme_of(self);
    if (!t) return nullptr;
    return PyLong_FromUnsignedLong(t->font_size);
}

int set_font_size(PyObject* self, PyObject* value, void*)
{
    auto* t = theme_of(self);
    if (!t) return -1;
    if (refuse_delete(value, "font_size")) return -1;
    if (!PyLong_Check(value) || PyBool_Check(value)) {
        PyErr_Format(PyExc_TypeError, "Theme.font_size must be an int, not %.200s", Py_TYPE(value)->tp_name);
        return -1;
    }
    int overflow = 0;
    long v = PyLong_AsLongAndOverflow(value, &overflow);
    if (v == -1 && PyErr_Occurred()) return -1;
    if (overflow || v < 1 || v > 2048) {
        PyErr_Format(PyExc_ValueError, "Theme.font_size must be between 1 and 2048 pixels, got %R", value);
        return -1;
    }
    t->font_size = static_cast<unsigned>(v);
    t->touch();
    return 0;
}

PyObject* get_ansi(PyObject* self, void*)
{
    auto* t = theme_of(self);
    if (!t) return nullptr;
    PyObject* tup = PyTuple_New(16);
    if (!tup) return nullptr;
    for (Py_ssize_t i = 0; i < 16; ++i) {
        PyObject* c = PyColor(t->ansi[static_cast<size_t>(i)]).pyObject();
        if (!c) { Py_DECREF(tup); return nullptr; }
        PyTuple_SET_ITEM(tup, i, c);
    }
    return tup;
}

int set_ansi(PyObject* self, PyObject* value, void*)
{
    auto* t = theme_of(self);
    if (!t) return -1;
    if (refuse_delete(value, "ansi")) return -1;
    if (PyUnicode_Check(value) || PyBytes_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "Theme.ansi must be a sequence of 16 colours");
        return -1;
    }
    mcrf::PyRef seq(PySequence_Fast(value, "Theme.ansi must be a sequence of 16 colours"));
    if (!seq) return -1;
    if (PySequence_Fast_GET_SIZE(seq.get()) != 16) {
        PyErr_Format(PyExc_ValueError, "Theme.ansi must have 16 colours, got %zd", PySequence_Fast_GET_SIZE(seq.get()));
        return -1;
    }
    std::array<mcrf::Color, 16> colours;
    for (Py_ssize_t i = 0; i < 16; ++i) {
        if (!PyColor::to_color(PySequence_Fast_GET_ITEM(seq.get(), i), colours[static_cast<size_t>(i)])) return -1;
    }
    t->ansi = colours;   // all or nothing
    t->touch();
    return 0;
}

// Every field by name, for the constructor's keywords.
int set_field_by_name(PyObject* self, PyObject* name, PyObject* value)
{
    // The getset table is the one definition of the fields: assign through it.
    const char* key = PyUnicode_Check(name) ? PyUnicode_AsUTF8(name) : nullptr;
    if (!key) return -1;
    for (PyGetSetDef* gs = PyTheme::getsetters; gs->name; ++gs) {
        if (std::strcmp(gs->name, key) == 0) return gs->set(self, value, gs->closure);
    }
    PyErr_Format(PyExc_TypeError, "Theme() got an unexpected keyword argument '%s'", key);
    return -1;
}

PyObject* theme_copy(PyObject* self, PyObject* Py_UNUSED(args))
{
    auto* t = theme_of(self);
    if (!t) return nullptr;
    auto c = std::make_shared<mcrf::Theme>();
    c->assign(*t);
    return PyTheme::pyobject_for(c);
}

PyObject* theme_update(PyObject* self, PyObject* other)
{
    auto* t = theme_of(self);
    if (!t) return nullptr;
    if (!PyObject_TypeCheck(other, &mcrfpydef::PyThemeType)) {
        PyErr_Format(PyExc_TypeError, "update() takes a Theme, not %.200s", Py_TYPE(other)->tp_name);
        return nullptr;
    }
    auto* o = theme_of(other);
    if (!o) return nullptr;
    t->assign(*o);
    Py_RETURN_NONE;
}

PyObject* theme_reset(PyObject* self, PyObject* Py_UNUSED(args))
{
    auto* t = theme_of(self);
    if (!t) return nullptr;
    t->reset();
    Py_RETURN_NONE;
}

}  // namespace

namespace PyTheme {

PyObject* pyobject_for(const std::shared_ptr<mcrf::Theme>& theme)
{
    if (!theme) Py_RETURN_NONE;
    return mcrf::cached_wrapper<PyThemeObject>(theme->serial_number, &mcrfpydef::PyThemeType,
        [&](PyThemeObject* o) {
            new (&o->data) std::shared_ptr<mcrf::Theme>(theme);
            o->weakreflist = nullptr;
        });
}

PyObject* get_global(PyObject*, void*)
{
    return pyobject_for(mcrf::theme());
}

void dealloc(PyThemeObject* self)
{
    if (self->weakreflist) PyObject_ClearWeakRefs(reinterpret_cast<PyObject*>(self));
    // Releasing the last owner runs ~Theme, which unregisters the serial.
    self->data.~shared_ptr<mcrf::Theme>();
    Py_TYPE(self)->tp_free(reinterpret_cast<PyObject*>(self));
}

PyObject* pynew(PyTypeObject* type, PyObject*, PyObject*)
{
    auto* self = reinterpret_cast<PyThemeObject*>(type->tp_alloc(type, 0));
    if (!self) return nullptr;
    new (&self->data) std::shared_ptr<mcrf::Theme>();
    self->weakreflist = nullptr;
    return reinterpret_cast<PyObject*>(self);
}

int init(PyThemeObject* self, PyObject* args, PyObject* kwds)
{
    if (args && PyTuple_GET_SIZE(args) > 0) {
        PyErr_SetString(PyExc_TypeError, "Theme() takes keyword arguments only (field=value)");
        return -1;
    }
    if (self->data) {
        // A re-run __init__ resets this theme in place: its identity (and, for mcrfpy.theme,
        // its being the global) is kept.
        self->data->reset();
    } else {
        self->data = std::make_shared<mcrf::Theme>();
        // A Theme the user built is THE wrapper for its mcrf::Theme (#430).
        if (mcrf::register_wrapper(self->data->serial_number, reinterpret_cast<PyObject*>(self)) < 0) return -1;
    }
    if (kwds) {
        PyObject *key, *value;
        Py_ssize_t pos = 0;
        while (PyDict_Next(kwds, &pos, &key, &value)) {
            if (set_field_by_name(reinterpret_cast<PyObject*>(self), key, value) < 0) return -1;
        }
    }
    return 0;
}

PyObject* repr(PyObject* self)
{
    auto* o = reinterpret_cast<PyThemeObject*>(self);
    if (!o->data) return PyUnicode_FromString("<Theme (uninitialized)>");
    const bool global = o->data == mcrf::theme();
    return PyUnicode_FromFormat("<Theme%s font_size=%u>", global ? " (mcrfpy.theme)" : "", o->data->font_size);
}

PyGetSetDef getsetters[] = {
    {"font", get_font, set_font,
     MCRF_PROPERTY(font, "Font the widgets draw text with (Font | None). None (the default) uses mcrfpy.default_font."),
     NULL},
    {"font_size", get_font_size, set_font_size,
     MCRF_PROPERTY(font_size, "Text size in pixels (int), 1 to 2048. Default 16. A change rebuilds the widgets' font atlas."),
     NULL},
    {"ansi", get_ansi, set_ansi,
     MCRF_PROPERTY(ansi, "The widgets' terminals' palette 0-15 (tuple[Color, ...], 16 entries). Assign a sequence of 16 colours; text already shown in palette colours is recoloured. Default: the terminal's built-in palette."),
     NULL},
#define MCRF_THEME_GETSET_FLOAT(name, dflt, doc) \
    {#name, get_float, set_float, MCRF_PROPERTY(name, doc " Must be >= 0."), reinterpret_cast<void*>(FF_##name)},
    MCRF_THEME_FLOATS(MCRF_THEME_GETSET_FLOAT)
#undef MCRF_THEME_GETSET_FLOAT
#define MCRF_THEME_GETSET_COLOUR(name, r, g, b, a, doc) \
    {#name, get_colour, set_colour, MCRF_PROPERTY(name, "Colour (Color). " doc " Default (" #r ", " #g ", " #b ", " #a ")."), \
     reinterpret_cast<void*>(CF_##name)},
    MCRF_THEME_COLOURS(MCRF_THEME_GETSET_COLOUR)
#undef MCRF_THEME_GETSET_COLOUR
    {NULL}
};

PyMethodDef methods[] = {
    {"copy", (PyCFunction)theme_copy, METH_NOARGS,
     MCRF_METHOD(Theme, copy,
         MCRF_SIG("()", "Theme"),
         MCRF_DESC("A new Theme with every field of this one."),
         MCRF_RETURNS("Theme: an independent copy (changing it does not change this one)")
     )},
    {"update", (PyCFunction)theme_update, METH_O,
     MCRF_METHOD(Theme, update,
         MCRF_SIG("(other: Theme)", "None"),
         MCRF_DESC("Set every field of this theme from another (to restore a copy())."),
         MCRF_ARGS_START
         MCRF_ARG("other", "The Theme to copy the fields from")
         MCRF_RETURNS("None")
         MCRF_RAISES("TypeError", "other is not a Theme")
     )},
    {"reset", (PyCFunction)theme_reset, METH_NOARGS,
     MCRF_METHOD(Theme, reset,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Every field back to its default."),
         MCRF_RETURNS("None")
     )},
    {NULL}
};

}  // namespace PyTheme
