#pragma once
// #423, #426: the one front end for every animate() method.
//
// Rule: every name animate() accepts is a readable attribute of the object, animated in
// that attribute's units and type. The property's type is read from the object itself
// (which getProperty() overload answers for the name), and the target is converted the
// way assigning that attribute converts it: a Vector property takes a Vector, tuple or
// list, a Color property takes a Color, tuple, list or int, and so on.

#include "Common.h"
#include "Python.h"
#include "Animation.h"
#include <functional>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

namespace mcrf {

// Quat: a rotation (x, y, z, w); Vec3: (x, y, z) (#791, Entity3D's bone poses).
enum class AnimKind { None, Float, Int, Vector, Color, String, Quat, Vec3 };

// The type of an animatable property, or None when the object doesn't animate `name`.
// Target needs hasProperty() and the five getProperty() overloads; the AnimQuat / AnimVec3
// ones are optional (has_get_property).
template <class Target>
AnimKind animation_kind(const Target& t, const std::string& name)
{
    if (!t.hasProperty(name)) return AnimKind::None;
    // Shader uniforms are floats that exist once first set.
    if (name.compare(0, 7, "shader.") == 0) return AnimKind::Float;
    float f; int i; mcrf::Vector2f v; mcrf::Color c; std::string s;
    if (t.getProperty(name, f)) return AnimKind::Float;
    if (t.getProperty(name, i)) return AnimKind::Int;
    if (t.getProperty(name, v)) return AnimKind::Vector;
    if (t.getProperty(name, c)) return AnimKind::Color;
    if (t.getProperty(name, s)) return AnimKind::String;
    if constexpr (has_get_property<Target, AnimQuat>::value) {
        AnimQuat q;
        if (t.getProperty(name, q)) return AnimKind::Quat;
    }
    if constexpr (has_get_property<Target, AnimVec3>::value) {
        AnimVec3 v3;
        if (t.getProperty(name, v3)) return AnimKind::Vec3;
    }
    return AnimKind::None;
}

// #791: a target may spell one property several ways (Entity3D: "bone[arm].rotation" and
// "bone[3].rotation" are one claim). Its normalizeAnimProperty(name) rewrites `name` to the one
// spelling the animation runs (and is locked) under, or returns false with a Python error
// set. Targets without it keep the name as given.
template <class Target, class = void>
struct has_normalize_property : std::false_type {};
template <class Target>
struct has_normalize_property<Target, std::void_t<decltype(std::declval<const Target&>()
    .normalizeAnimProperty(std::declval<std::string&>()))>> : std::true_type {};

template <class Target>
bool normalize_anim_property(const Target& t, std::string& name)
{
    if constexpr (has_normalize_property<Target>::value) {
        return t.normalizeAnimProperty(name);
    } else {
        (void)t; (void)name;
        return true;
    }
}

// #742: a target may check where an int animation ends (or every frame of a frame list) with
// checkIntTarget(name, values, frame_list, delta), raising and returning false if assigning
// would refuse it. Targets without it accept any int.
template <class Target, class = void>
struct has_check_int_target : std::false_type {};
template <class Target>
struct has_check_int_target<Target, std::void_t<decltype(std::declval<const Target&>()
    .checkIntTarget(std::declval<const std::string&>(), std::declval<const std::vector<int>&>(),
                    false, false))>> : std::true_type {};

struct AnimateArgs {
    const char* property = nullptr;
    PyObject* target = nullptr;   // borrowed
    float duration = 0.0f;
    EasingFunction easing;
    bool delta = false;
    bool loop = false;
    PyObject* callback = nullptr; // borrowed; nullptr for None
    AnimationConflictMode conflict = AnimationConflictMode::REPLACE;
    double hold = 0.0;            // #806: seconds; 0 = continuous (hold=None)
};

// #806: a hold= value: None (out = 0, continuous) or a finite number of seconds, at least one
// microsecond (the animation clock's unit). TypeError for a non-number, ValueError otherwise.
bool parse_hold(PyObject* value, double& out);

// Parses animate(property, target, duration, easing=None, delta=False, loop=False,
// callback=None, conflict_mode='replace', hold=None). Sets a Python error and returns false on failure.
bool parse_animate_args(PyObject* args, PyObject* kwds, AnimateArgs& out);

// Converts `value` to a target for a property of type `kind`. Raises TypeError naming
// the property and the type it takes.
bool animation_target(PyObject* value, AnimKind kind, const char* property, AnimationValue& out);

// ValueError: `property` is not an animatable property of `type_name`, with a pointer to
// the replacement for names that animate() used to accept.
void raise_not_animatable(const char* type_name, const char* property);

// Adds a started animation to the manager and returns its Python wrapper.
PyObject* launch_animation(const std::shared_ptr<Animation>& animation, AnimationConflictMode conflict);

// #797: an AnimationChain/AnimationGroup step is built by the target's own animate(), so it
// takes exactly what animate() takes. While a capture is installed, animate() validates and
// builds the Animation as usual, but instead of starting it hands it over here (with how to
// start it on its target, held weakly) and returns None. One animate() call per capture.
struct AnimationCapture {
    std::shared_ptr<Animation> animation;
    std::function<void(Animation&)> start;
    std::weak_ptr<void> target;
};
AnimationCapture*& animation_capture();

// The shared body of every animate(): parse, type the target from the property, build the
// Animation, `start(animation, target)` it and launch it.
template <class Target, class Start>
PyObject* animate(const std::shared_ptr<Target>& target, const char* type_name,
                  PyObject* args, PyObject* kwds, Start start)
{
    // #797: taken at entry, so an animate() that user code runs while this one converts its
    // arguments (a __float__, a colour's __index__) is an ordinary animate().
    AnimationCapture* capture = animation_capture();
    animation_capture() = nullptr;
    AnimateArgs a;
    if (!parse_animate_args(args, kwds, a)) return nullptr;
    std::string property = a.property;
    if (!normalize_anim_property(*target, property)) return nullptr;
    const AnimKind kind = animation_kind(*target, property);
    if (kind == AnimKind::None) {
        raise_not_animatable(type_name, a.property);
        return nullptr;
    }
    AnimationValue value;
    if (!animation_target(a.target, kind, a.property, value)) return nullptr;
    // Where the animation ends must be a value assigning would accept (#463).
    if (kind == AnimKind::Float) {
        float end = std::get<float>(value);
        float current = 0.0f;
        if (a.delta && target->getProperty(property, current)) end += current;
        if (!target->checkFloatTarget(property, end)) return nullptr;
    }
    if (kind == AnimKind::Vector) {
        mcrf::Vector2f end = std::get<mcrf::Vector2f>(value);
        mcrf::Vector2f current;
        if (a.delta && target->getProperty(property, current)) end += current;
        if (!target->checkVec2Target(property, end)) return nullptr;
    }
    if constexpr (has_check_int_target<Target>::value) {
        if (kind == AnimKind::Int) {
            const bool frames = std::holds_alternative<std::vector<int>>(value);
            const std::vector<int> ends = frames ? std::get<std::vector<int>>(value)
                                                 : std::vector<int>{std::get<int>(value)};
            if (!target->checkIntTarget(property, ends, frames, a.delta)) return nullptr;
        }
    }
    if constexpr (has_get_property<Target, AnimVec3>::value) {
        if (kind == AnimKind::Vec3) {
            AnimVec3 end = std::get<AnimVec3>(value);
            AnimVec3 current;
            if (a.delta && target->getProperty(property, current)) {
                end.x += current.x; end.y += current.y; end.z += current.z;
            }
            if (!target->checkVec3Target(property, end)) return nullptr;
        }
    }
    auto animation = std::make_shared<Animation>(property, value, a.duration, a.easing,
                                                 a.delta, a.loop, a.callback);
    if (a.hold > 0.0) animation->setHold(a.hold);   // #806
    if (capture) {   // #797: a chain/group step
        capture->animation = animation;
        capture->target = std::shared_ptr<void>(target);
        std::weak_ptr<Target> weak = target;
        capture->start = [weak, start](Animation& anim) {
            if (auto t = weak.lock()) start(anim, t);
        };
        Py_RETURN_NONE;
    }
    start(*animation, target);
    return launch_animation(animation, a.conflict);
}

} // namespace mcrf
