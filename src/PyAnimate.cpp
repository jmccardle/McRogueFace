#include "PyAnimate.h"
#include "PyAnimation.h"
#include "PyColor.h"
#include "PyEasing.h"
#include "PyWrap.h"
#include <cmath>
#include <cstring>

namespace mcrf {

AnimationCapture*& animation_capture()
{
    static AnimationCapture* slot = nullptr;   // GIL-protected
    return slot;
}

bool parse_animate_args(PyObject* args, PyObject* kwds, AnimateArgs& out)
{
    static const char* keywords[] = {"property", "target", "duration", "easing", "delta", "loop",
                                     "callback", "conflict_mode", "hold", nullptr};
    PyObject* easing_arg = Py_None;
    int delta = 0;
    int loop = 0;
    PyObject* callback = nullptr;
    const char* conflict_mode = nullptr;
    PyObject* hold = Py_None;

    double duration_d = 0.0;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "sOd|OppOsO", const_cast<char**>(keywords),
                                     &out.property, &out.target, &duration_d,
                                     &easing_arg, &delta, &loop, &callback, &conflict_mode,
                                     &hold)) {
        return false;
    }
    if (!parse_hold(hold, out.hold)) return false;
    // A duration is a finite, non-negative number of seconds: nan jumps to the end and inf never
    // progresses (#540 item 12); a negative one has no meaning.
    if (!mcrf::require_finite(duration_d, "duration")) return false;
    if (duration_d < 0.0) {
        mcrf::raise_got(PyExc_ValueError, "duration must not be negative", duration_d);
        return false;
    }
    out.duration = static_cast<float>(duration_d);
    if (callback && callback != Py_None && !PyCallable_Check(callback)) {
        PyErr_SetString(PyExc_TypeError, "callback must be callable");
        return false;
    }
    out.callback = (callback == Py_None) ? nullptr : callback;
    out.delta = delta != 0;
    out.loop = loop != 0;

    if (!PyEasing::from_arg(easing_arg, &out.easing, nullptr)) return false;

    out.conflict = AnimationConflictMode::REPLACE;
    if (conflict_mode) {
        if (strcmp(conflict_mode, "replace") == 0) {
            out.conflict = AnimationConflictMode::REPLACE;
        } else if (strcmp(conflict_mode, "queue") == 0) {
            out.conflict = AnimationConflictMode::QUEUE;
        } else if (strcmp(conflict_mode, "error") == 0) {
            out.conflict = AnimationConflictMode::RAISE_ERROR;
        } else {
            PyErr_Format(PyExc_ValueError,
                "Invalid conflict_mode '%s'. Must be 'replace', 'queue', or 'error'.", conflict_mode);
            return false;
        }
    }
    return true;
}

bool parse_hold(PyObject* value, double& out)
{
    out = 0.0;
    if (!value || value == Py_None) return true;
    if (PyBool_Check(value) || (!PyFloat_Check(value) && !PyLong_Check(value))) {
        PyErr_Format(PyExc_TypeError, "hold must be a number of seconds or None, not %s",
                     Py_TYPE(value)->tp_name);
        return false;
    }
    const double h = PyFloat_AsDouble(value);
    if (h == -1.0 && PyErr_Occurred()) return false;
    if (!mcrf::require_finite(h, "hold")) return false;
    if (!(h > 0.0)) {
        mcrf::raise_got(PyExc_ValueError, "hold must be greater than 0 (None: continuous)", h);
        return false;
    }
    // The animation clock counts whole microseconds, in 64 bits.
    if (h > 1e12) {
        mcrf::raise_got(PyExc_ValueError, "hold must be at most 1e12 seconds", h);
        return false;
    }
    if (std::llround(h * 1e6) < 1) {
        mcrf::raise_got(PyExc_ValueError, "hold must be at least one microsecond", h);
        return false;
    }
    out = h;
    return true;
}

static bool is_number(PyObject* v) { return PyFloat_Check(v) || PyLong_Check(v); }

bool animation_target(PyObject* value, AnimKind kind, const char* property, AnimationValue& out)
{
    switch (kind) {
        case AnimKind::Float:
            if (!is_number(value)) break;
            {
                // #540 item 12: a nan / inf target is an error, as for assignment
                float f;
                if (!to_float(value, f, property)) return false;
                out = f;
            }
            return true;

        case AnimKind::Int:
            if (PyLong_Check(value)) {
                const long v = PyLong_AsLong(value);
                if (v == -1 && PyErr_Occurred()) return false;
                out = static_cast<int>(v);
                return true;
            }
            if (PyList_Check(value)) {
                // A list of ints steps through those values over the duration (sprite frames).
                std::vector<int> frames;
                for (Py_ssize_t i = 0; i < PyList_Size(value); i++) {
                    PyObject* item = PyList_GetItem(value, i);
                    if (!PyLong_Check(item)) {
                        PyErr_Format(PyExc_TypeError,
                            "'%s' frame list must contain only integers", property);
                        return false;
                    }
                    frames.push_back(static_cast<int>(PyLong_AsLong(item)));
                }
                if (frames.empty()) {
                    PyErr_Format(PyExc_ValueError, "'%s' frame list must not be empty", property);
                    return false;
                }
                out = frames;
                return true;
            }
            break;

        case AnimKind::Vector: {
            mcrf::Vector2f v;
            if (!to_vector2f(value, v, property)) return false;
            out = v;
            return true;
        }

        case AnimKind::Color: {
            // A Color, an (r, g, b[, a]) tuple or a colour string (#458, #507), converted
            // exactly as assignment does (#450). Other types break out to the TypeError
            // that names the property.
            if (!PyObject_TypeCheck(value, &mcrfpydef::PyColorType) && !PyTuple_Check(value)
                && !PyUnicode_Check(value)) break;
            mcrf::Color color;
            if (!PyColor::to_color(value, color)) return false;
            out = color;
            return true;
        }

        case AnimKind::String:
            if (!PyUnicode_Check(value)) break;
            {
                const char* s = PyUnicode_AsUTF8(value);
                if (!s) return false;
                out = std::string(s);
            }
            return true;

        case AnimKind::Quat:
        case AnimKind::Vec3: {
            // #791: a tuple or list of 4 (x, y, z, w) / 3 finite numbers. A rotation is made unit
            // length (a zero one has no direction: ValueError).
            if (!PyTuple_Check(value) && !PyList_Check(value)) break;
            const Py_ssize_t want = kind == AnimKind::Quat ? 4 : 3;
            if (PySequence_Size(value) != want) {
                PyErr_Format(PyExc_ValueError, "animation target for '%s' must have %zd numbers, got %zd",
                             property, want, PySequence_Size(value));
                return false;
            }
            float c[4] = {0, 0, 0, 0};
            for (Py_ssize_t i = 0; i < want; i++) {
                PyRef item(PySequence_GetItem(value, i));
                if (!item) return false;
                if (!is_number(item.get())) {
                    PyErr_Format(PyExc_TypeError,
                        "animation target for '%s' must hold numbers, not %s", property,
                        Py_TYPE(item.get())->tp_name);
                    return false;
                }
                if (!to_float(item.get(), c[i], property)) return false;
            }
            if (kind == AnimKind::Vec3) {
                out = AnimVec3{c[0], c[1], c[2]};
                return true;
            }
            const float len = std::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2] + c[3] * c[3]);
            if (!(len > 1e-6f)) {
                PyErr_Format(PyExc_ValueError, "animation target for '%s' is a zero quaternion", property);
                return false;
            }
            out = AnimQuat{c[0] / len, c[1] / len, c[2] / len, c[3] / len};
            return true;
        }

        case AnimKind::None:
            break;
    }

    static const char* const takes[] = {
        "", "a number", "an int, or a list of ints", "a Vector or (x, y)",
        "a Color, an (r, g, b[, a]) tuple or a color string", "a str",
        "a quaternion (x, y, z, w) tuple", "an (x, y, z) tuple"};
    PyErr_Format(PyExc_TypeError, "animation target for '%s' must be %s, not %s",
                 property, takes[static_cast<int>(kind)], Py_TYPE(value)->tp_name);
    return false;
}

void raise_not_animatable(const char* type_name, const char* property)
{
    // Names animate() accepted before #423/#426 that are not attributes.
    struct Hint { const char* type; const char* name; const char* hint; };
    static const Hint hints[] = {
        {nullptr,   "position",        "use 'pos'"},
        {nullptr,   "origin_x",        "use 'origin'"},
        {nullptr,   "origin_y",        "use 'origin'"},
        {"Caption", "size",            "use 'font_size' (Caption.size is the read-only text size)"},
        {"Caption", "w",               "Caption.w is read-only"},
        {"Caption", "h",               "Caption.h is read-only"},
        {"Line",    "start_x",         "use 'start'"},
        {"Line",    "start_y",         "use 'start'"},
        {"Line",    "end_x",           "use 'end'"},
        {"Line",    "end_y",           "use 'end'"},
        {"Entity",  "draw_x",          "use 'draw_pos' for tile coordinates, or 'x' for pixels"},
        {"Entity",  "draw_y",          "use 'draw_pos' for tile coordinates, or 'y' for pixels"},
        {"Entity3D", "x",              "use 'world_x' (Entity3D.pos is the integer cell)"},
        {"Entity3D", "y",              "use 'world_y' (Entity3D.pos is the integer cell)"},
        {"Entity3D", "z",              "use 'world_z' (Entity3D.pos is the integer cell)"},
        {"Entity3D", "rot_y",          "use 'rotation'"},
        {"Entity3D", "color",          "Entity3D.color is not animatable"},
        {"Entity",  "sprite_scale",    "an entity's sprite is scaled by its grid's zoom"},
    };
    // tp_name is "mcrfpy.Frame"; report the name users write.
    const char* dot = std::strrchr(type_name, '.');
    const char* short_name = dot ? dot + 1 : type_name;
    for (const auto& h : hints) {
        if (std::strcmp(h.name, property) == 0 && (!h.type || std::strcmp(h.type, short_name) == 0)) {
            PyErr_Format(PyExc_ValueError, "'%s' is not an animatable property of %s; %s",
                         property, short_name, h.hint);
            return;
        }
    }
    PyErr_Format(PyExc_ValueError, "'%s' is not an animatable property of %s",
                 property, short_name);
}

PyObject* launch_animation(const std::shared_ptr<Animation>& animation, AnimationConflictMode conflict)
{
    AnimationManager::getInstance().addAnimation(animation, conflict);
    if (PyErr_Occurred()) return nullptr;  // conflict_mode='error' found a running animation

    PyTypeObject* type = &mcrfpydef::PyAnimationType;
    auto* wrapper = (PyAnimationObject*)type->tp_alloc(type, 0);
    if (!wrapper) return nullptr;
    wrapper->data = animation;
    return (PyObject*)wrapper;
}

} // namespace mcrf
