#include "Animation.h"
#include "PyAnimate.h"
#include "PyWrap.h"
#include "UIDrawable.h"
#include "UIEntity.h"
#include "3d/Entity3D.h"
#include "GridLayers.h"   // #701: layer targets
#include "PyAnimation.h"
#include "AnimationSequence.h"
#include "McRFPy_API.h"
#include "GameEngine.h"
#include "PythonObjectCache.h"
// #229 - Includes for animation callback target conversion
#include "UIFrame.h"
#include "UICaption.h"
#include "UISprite.h"
#include "PyGridData.h"
#include "UIGridView.h"
#include "UILine.h"
#include "UICircle.h"
#include "UIArc.h"
#include <cmath>
#include <algorithm>
#include <unordered_map>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

// Forward declaration of PyAnimation type
namespace mcrfpydef {
    extern PyTypeObject PyAnimationType;
}

// Animation implementation
Animation::Animation(const std::string& targetProperty,
                     const AnimationValue& targetValue,
                     float duration,
                     EasingFunction easingFunc,
                     bool delta,
                     bool loop,
                     PyObject* callback)
    : targetProperty(targetProperty)
    , targetValue(targetValue)
    , duration(duration)
    , easingFunc(easingFunc)
    , delta(delta)
    , loop(loop)
    , pythonCallback(callback)
{
    // Increase reference count for Python callback
    if (pythonCallback) {
        Py_INCREF(pythonCallback);
    }

    // #342 - Scalar-float animations (the overwhelmingly common case: x, y, w, h,
    // opacity, rotation, color channels...) can interpolate and apply without the
    // two per-frame std::variant visits. startValue is always float-holding for a
    // float targetValue (start() only writes float there), so the fast path is safe.
    isSimpleFloatAnim = std::holds_alternative<float>(targetValue);
}

Animation::~Animation() {
    // Decrease reference count for Python callback if we still own it
    // Skipped once the interpreter is gone (#468: mcrf::python_alive()).
    PyObject* callback = pythonCallback;
    if (callback && mcrf::python_alive()) {
        pythonCallback = nullptr;

        PyGILState_STATE gstate = PyGILState_Ensure();
        Py_DECREF(callback);
        PyGILState_Release(gstate);
    }

    // Clean up cache entry (a no-op once Python is gone)
    if (serial_number != 0) {
        mcrf::unregister_wrapper(serial_number);
    }
}

// #426: read/write a property in the variant alternative the animation runs in. The
// alternative was chosen from the property's own type when the animation was created
// (PyAnimate.h), so exactly one getProperty/setProperty overload answers for the name.
// A frame list (vector<int>) animates an int property.
template <class Target>
static void readProperty(const Target& t, const std::string& name, const AnimationValue& like,
                         AnimationValue& out)
{
    std::visit([&](const auto& v) {
        using T = std::decay_t<decltype(v)>;
        if constexpr (std::is_same_v<T, std::vector<int>>) {
            int value;
            if (t.getProperty(name, value)) out = value;
        } else if constexpr (mcrf::has_get_property<Target, T>::value) {
            T value;
            if (t.getProperty(name, value)) out = value;
        }
    }, like);
}

template <class Target>
static void writeProperty(Target& t, const std::string& name, const AnimationValue& value)
{
    std::visit([&](const auto& v) {
        using T = std::decay_t<decltype(v)>;
        if constexpr (!std::is_same_v<T, std::vector<int>>  // interpolate() yields an int
                      && mcrf::has_set_property<Target, T>::value) {
            t.setProperty(name, v);
        }
    }, value);
}

void Animation::resetForStart() {
    elapsed = 0.0f;
    originSet = false;           // #806
    callbackTriggered = false;
    waitingInstant = isInstant();   // #803: until begin()
    completedWaiting = false;
}

void Animation::begin() {
    if (!waitingInstant) return;
    waitingInstant = false;
    applyEndValue();
    if (pythonCallback) triggerCallback();
    callbackTriggered = true;
}

void Animation::applyEndValue() {
    // Through the easing: 1.0 for a standard one, 0.0 for a ping-pong one, which so ends at
    // its start value.
    AnimationValue finalValue = interpolate(easingFunc(1.0f));
    if (auto target = targetWeak.lock()) applyValue(target.get(), finalValue);
    else if (auto entity = entityTargetWeak.lock()) applyValue(entity.get(), finalValue);
    else if (auto entity3d = entity3dTargetWeak.lock()) applyValue(entity3d.get(), finalValue);
    else if (auto layer = layerTargetWeak.lock()) applyValue(layer.get(), finalValue);
}

void Animation::start(std::shared_ptr<UIDrawable> target) {
    if (!target) return;

    targetWeak = target;
    resetForStart();

    readProperty(*target, targetProperty, targetValue, startValue);
}

void Animation::startEntity(std::shared_ptr<UIEntity> target) {
    if (!target) return;

    entityTargetWeak = target;
    resetForStart();

    readProperty(*target, targetProperty, targetValue, startValue);
}

void Animation::startEntity3D(std::shared_ptr<mcrf::Entity3D> target) {
    if (!target) return;

    entity3dTargetWeak = target;
    resetForStart();

    // Capture the starting value from the entity (float, int, and the bone poses' AnimQuat /
    // AnimVec3, #791)
    readProperty(*target, targetProperty, targetValue, startValue);
}

void Animation::startLayer(std::shared_ptr<GridLayer> target) {
    if (!target) return;

    layerTargetWeak = target;
    resetForStart();

    readProperty(*target, targetProperty, targetValue, startValue);
}

// #802: the end a delta animation reaches from `start`, checked by the target as animate()
// checks it (PyAnimate.h: float, Vector2f and AnimVec3 ends). False with the error set.
template <class Target>
static bool checkDeltaEnd(const Target& t, const std::string& name, const AnimationValue& start,
                          const AnimationValue& delta)
{
    if (const float* d = std::get_if<float>(&delta)) {
        const float* s = std::get_if<float>(&start);
        return !s || t.checkFloatTarget(name, *s + *d);
    }
    if (const mcrf::Vector2f* d = std::get_if<mcrf::Vector2f>(&delta)) {
        const mcrf::Vector2f* s = std::get_if<mcrf::Vector2f>(&start);
        return !s || t.checkVec2Target(name, *s + *d);
    }
    if constexpr (mcrf::has_get_property<Target, AnimVec3>::value) {
        if (const AnimVec3* d = std::get_if<AnimVec3>(&delta)) {
            const AnimVec3* s = std::get_if<AnimVec3>(&start);
            return !s || t.checkVec3Target(name, AnimVec3{s->x + d->x, s->y + d->y, s->z + d->z});
        }
    }
    return true;
}

// #742/#811: an int target value (or a frame list) checked as animate() checks it, from the
// target's current value (Target::checkIntTarget, when it has one).
template <class Target>
static bool checkIntEnd(const Target& t, const std::string& name, const AnimationValue& target,
                        bool delta)
{
    if constexpr (mcrf::has_check_int_target<Target>::value) {
        if (const int* v = std::get_if<int>(&target))
            return t.checkIntTarget(name, std::vector<int>{*v}, false, delta);
        if (const std::vector<int>* v = std::get_if<std::vector<int>>(&target))
            return t.checkIntTarget(name, *v, true, delta);
    }
    (void)t; (void)name; (void)target; (void)delta;
    return true;
}

bool Animation::checkIntEnds() const {
    if (auto entity3d = entity3dTargetWeak.lock())
        return checkIntEnd(*entity3d, targetProperty, targetValue, delta);
    return true;
}

bool Animation::recaptureStart() {
    elapsed = 0.0f;
    originSet = false;   // #806: it starts now
    auto restart = [this](const auto& t) {
        readProperty(t, targetProperty, targetValue, startValue);
        if (!checkIntEnd(t, targetProperty, targetValue, delta)) return false;
        return !delta || checkDeltaEnd(t, targetProperty, startValue, targetValue);
    };
    if (auto target = targetWeak.lock()) return restart(*target);
    if (auto entity = entityTargetWeak.lock()) return restart(*entity);
    if (auto entity3d = entity3dTargetWeak.lock()) return restart(*entity3d);
    if (auto layer = layerTargetWeak.lock()) return restart(*layer);
    return true;
}

bool AnimationManager::startQueued(const std::shared_ptr<Animation>& anim,
                                   std::vector<PyObject*>& errors) {
    PyGILState_STATE gstate = PyGILState_Ensure();
    const bool ok = anim->recaptureStart();
    if (!ok) {
        anim->stop();   // dropped: it never writes
        PyObject* exc = PyErr_GetRaisedException();
        if (exc) errors.push_back(exc);
    }
    PyGILState_Release(gstate);
    return ok;
}

void AnimationManager::reportStartErrors(std::vector<PyObject*>& errors) {
    if (errors.empty()) return;
    std::vector<PyObject*> todo;
    todo.swap(errors);
    PyGILState_STATE gstate = PyGILState_Ensure();
    // As a raising callback's error (#569): deferred inside a frame, printed outside one.
    for (PyObject* exc : todo) {
        PyErr_SetRaisedException(exc);
        mcrf::print_callback_error("queued Animation");
    }
    PyGILState_Release(gstate);
}

bool Animation::hasValidTarget() const {
    return !targetWeak.expired() || !entityTargetWeak.expired() || !entity3dTargetWeak.expired()
        || !layerTargetWeak.expired();
}

void Animation::clearCallback() {
    // Safely clear the callback when PyAnimation is being destroyed
    PyObject* callback = pythonCallback;
    if (callback) {
        pythonCallback = nullptr;
        callbackTriggered = true; // Prevent future triggering
        
        PyGILState_STATE gstate = PyGILState_Ensure();
        Py_DECREF(callback);
        PyGILState_Release(gstate);
    }
}

void Animation::complete() {
    // Jump to end of animation
    elapsed = duration;
    if (waitingInstant) completedWaiting = true;
    applyEndValue();
}

void Animation::stop() {
    // Mark as stopped - no final value applied, no callback triggered
    stopped = true;
    // AnimationManager will remove this on next update() call
}

bool Animation::update(float deltaTime) {
    // Check if animation was stopped
    if (stopped) {
        return false;  // Signal removal from AnimationManager
    }

    // Try to lock weak_ptr to get shared_ptr
    std::shared_ptr<UIDrawable> target = targetWeak.lock();
    std::shared_ptr<UIEntity> entity = entityTargetWeak.lock();
    std::shared_ptr<mcrf::Entity3D> entity3d = entity3dTargetWeak.lock();
    std::shared_ptr<GridLayer> layer = layerTargetWeak.lock();   // #701

    // If all are null, target was destroyed
    if (!target && !entity && !entity3d && !layer) {
        return false;  // Remove this animation
    }

    // Handle already-complete animations (e.g., duration=0)
    // Apply final value once before returning
    if (isComplete()) {
        if (!callbackTriggered) {
            // Apply final value through easing function
            float finalT = easingFunc(1.0f);
            AnimationValue finalValue = interpolate(finalT);
            if (target) {
                applyValue(target.get(), finalValue);
            } else if (entity) {
                applyValue(entity.get(), finalValue);
            } else if (entity3d) {
                applyValue(entity3d.get(), finalValue);
            } else if (layer) {
                applyValue(layer.get(), finalValue);
            }
            // Trigger callback
            if (pythonCallback) {
                triggerCallback();
            }
            callbackTriggered = true;
        }
        return false;
    }

    elapsed += deltaTime;
    if (holdMicros > 0 && !originSet) {
        // #806: local time 0 is `elapsed` before the clock's now (this update has already moved
        // the clock, or, for a chain step, the step's time runs to the end of the frame).
        originMicros = AnimationManager::getInstance().clockMicros()
                     - std::llround(static_cast<double>(elapsed) * 1e6);
        originSet = true;
    }
    if (loop && duration > 0.0f) {
        while (elapsed >= duration) elapsed -= duration;
    } else {
        elapsed = std::min(elapsed, duration);
    }

    // Calculate easing value (0.0 to 1.0)
    float t = duration > 0 ? elapsed / duration : 1.0f;
    // #806: held, it shows the sample at the last boundary; the end lands when it ends.
    if (holdMicros > 0 && !isComplete()) t = heldProgress();
    float easedT = easingFunc(t);

    // Apply to whichever target is valid
    if (isSimpleFloatAnim) {
        // #342 - fast path: direct float interpolate + setProperty, skipping the
        // two per-frame std::variant visits (interpolate() and applyValue()).
        float v = interpolateFloat(easedT);
        if (target) {
            target->setProperty(targetProperty, v);
        } else if (entity) {
            entity->setProperty(targetProperty, v);
        } else if (entity3d) {
            entity3d->setProperty(targetProperty, v);
        } else if (layer) {
            layer->setProperty(targetProperty, v);
        }
    } else {
        AnimationValue currentValue = interpolate(easedT);
        if (target) {
            applyValue(target.get(), currentValue);
        } else if (entity) {
            applyValue(entity.get(), currentValue);
        } else if (entity3d) {
            applyValue(entity3d.get(), currentValue);
        } else if (layer) {
            applyValue(layer.get(), currentValue);
        }
    }

    // Trigger callback when animation completes
    // Check pythonCallback again in case it was cleared during update
    if (isComplete() && !callbackTriggered && pythonCallback) {
        triggerCallback();
    }

    return !isComplete();
}

void Animation::setHold(double seconds) {
    holdSeconds = seconds;
    holdMicros = seconds > 0.0 ? std::llround(seconds * 1e6) : 0;
    originSet = false;
}

float Animation::heldProgress() const {
    if (!originSet) return 0.0f;   // not advanced since it started: its start value
    const int64_t durationMicros = std::llround(static_cast<double>(duration) * 1e6);
    if (durationMicros <= 0) return 1.0f;
    const int64_t now = AnimationManager::getInstance().clockMicros();
    // The last boundary at or before now (floor division: the clock is never negative)
    const int64_t boundary = (now / holdMicros) * holdMicros;
    int64_t local = boundary - originMicros;
    if (local <= 0) return 0.0f;   // no boundary since it started: its start value
    if (loop) local %= durationMicros;
    else if (local > durationMicros) local = durationMicros;
    return static_cast<float>(static_cast<double>(local) / static_cast<double>(durationMicros));
}

AnimationValue Animation::getCurrentValue() const {
    float t = duration > 0 ? elapsed / duration : 1.0f;
    if (holdMicros > 0 && !isComplete()) t = heldProgress();   // #806: the value on show
    float easedT = easingFunc(t);
    return interpolate(easedT);
}

float Animation::interpolateFloat(float t) const {
    // #342 - mirrors the float branch of interpolate() without the std::visit.
    const float* start = std::get_if<float>(&startValue);
    const float* tgt = std::get_if<float>(&targetValue);
    if (!tgt) return start ? *start : 0.0f;   // unreachable when isSimpleFloatAnim
    if (!start) return *tgt;                  // matches interpolate()'s type-mismatch return
    if (delta) return *start + *tgt * t;
    return *start + (*tgt - *start) * t;
}

AnimationValue Animation::interpolate(float t) const {
    // Visit the variant to perform type-specific interpolation
    return std::visit([this, t](const auto& target) -> AnimationValue {
        using T = std::decay_t<decltype(target)>;
        
        if constexpr (std::is_same_v<T, float>) {
            // Interpolate float
            const float* start = std::get_if<float>(&startValue);
            if (!start) return target;  // Type mismatch
            
            if (delta) {
                return *start + target * t;
            } else {
                return *start + (target - *start) * t;
            }
        }
        else if constexpr (std::is_same_v<T, int>) {
            // Interpolate integer
            const int* start = std::get_if<int>(&startValue);
            if (!start) return target;
            
            float result;
            if (delta) {
                result = *start + target * t;
            } else {
                result = *start + (target - *start) * t;
            }
            return static_cast<int>(std::round(result));
        }
        else if constexpr (std::is_same_v<T, std::vector<int>>) {
            // For sprite animation, interpolate through the list
            if (target.empty()) return target;
            
            // Map t to an index in the vector
            size_t index = static_cast<size_t>(t * (target.size() - 1));
            index = std::min(index, target.size() - 1);
            return static_cast<int>(target[index]);
        }
        else if constexpr (std::is_same_v<T, mcrf::Color>) {
            // Interpolate color
            const mcrf::Color* start = std::get_if<mcrf::Color>(&startValue);
            if (!start) return target;
            
            mcrf::Color result;
            if (delta) {
                result.r = std::clamp(start->r + target.r * t, 0.0f, 255.0f);
                result.g = std::clamp(start->g + target.g * t, 0.0f, 255.0f);
                result.b = std::clamp(start->b + target.b * t, 0.0f, 255.0f);
                result.a = std::clamp(start->a + target.a * t, 0.0f, 255.0f);
            } else {
                result.r = start->r + (target.r - start->r) * t;
                result.g = start->g + (target.g - start->g) * t;
                result.b = start->b + (target.b - start->b) * t;
                result.a = start->a + (target.a - start->a) * t;
            }
            return result;
        }
        else if constexpr (std::is_same_v<T, mcrf::Vector2f>) {
            // Interpolate vector
            const mcrf::Vector2f* start = std::get_if<mcrf::Vector2f>(&startValue);
            if (!start) return target;
            
            if (delta) {
                return mcrf::Vector2f(start->x + target.x * t, 
                                    start->y + target.y * t);
            } else {
                return mcrf::Vector2f(start->x + (target.x - start->x) * t,
                                    start->y + (target.y - start->y) * t);
            }
        }
        else if constexpr (std::is_same_v<T, std::string>) {
            // For text, show characters based on t
            const std::string* start = std::get_if<std::string>(&startValue);
            if (!start) return target;
            
            // If delta mode, append characters from target
            if (delta) {
                size_t chars = static_cast<size_t>(target.length() * t);
                return *start + target.substr(0, chars);
            } else {
                // Transition from start text to target text
                if (t < 0.5f) {
                    // First half: remove characters from start
                    size_t chars = static_cast<size_t>(start->length() * (1.0f - t * 2.0f));
                    return start->substr(0, chars);
                } else {
                    // Second half: add characters to target
                    size_t chars = static_cast<size_t>(target.length() * ((t - 0.5f) * 2.0f));
                    return target.substr(0, chars);
                }
            }
        }
        
        else if constexpr (std::is_same_v<T, AnimQuat>) {
            // #791: shortest-path slerp. delta: the target is a rotation applied after the
            // start one, start * slerp(identity, target, t).
            const AnimQuat* start = std::get_if<AnimQuat>(&startValue);
            if (!start) return target;
            if (delta) {
                const AnimQuat d = mcrf::slerp(AnimQuat{}, target, t);
                const AnimQuat& a = *start;
                return AnimQuat{a.w * d.x + a.x * d.w + a.y * d.z - a.z * d.y,
                                a.w * d.y - a.x * d.z + a.y * d.w + a.z * d.x,
                                a.w * d.z + a.x * d.y - a.y * d.x + a.z * d.w,
                                a.w * d.w - a.x * d.x - a.y * d.y - a.z * d.z};
            }
            return mcrf::slerp(*start, target, t);
        }
        else if constexpr (std::is_same_v<T, AnimVec3>) {
            const AnimVec3* start = std::get_if<AnimVec3>(&startValue);
            if (!start) return target;
            if (delta) {
                return AnimVec3{start->x + target.x * t, start->y + target.y * t,
                                start->z + target.z * t};
            }
            return AnimVec3{start->x + (target.x - start->x) * t,
                            start->y + (target.y - start->y) * t,
                            start->z + (target.z - start->z) * t};
        }

        return target;  // Fallback
    }, targetValue);
}

AnimQuat mcrf::slerp(const AnimQuat& a, const AnimQuat& b, float t)
{
    float dot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    AnimQuat c = b;
    if (dot < 0.0f) {  // the other hemisphere: the same rotation the short way round
        c = AnimQuat{-b.x, -b.y, -b.z, -b.w};
        dot = -dot;
    }
    float s0, s1;
    if (dot > 0.9995f) {  // nearly equal: lerp (normalised below)
        s0 = 1.0f - t;
        s1 = t;
    } else {
        const float theta0 = std::acos(std::min(dot, 1.0f));
        const float sin0 = std::sin(theta0);
        s0 = std::sin((1.0f - t) * theta0) / sin0;
        s1 = std::sin(t * theta0) / sin0;
    }
    AnimQuat r{a.x * s0 + c.x * s1, a.y * s0 + c.y * s1, a.z * s0 + c.z * s1,
               a.w * s0 + c.w * s1};
    const float len = std::sqrt(r.x * r.x + r.y * r.y + r.z * r.z + r.w * r.w);
    if (len > 0.0f) {
        r.x /= len; r.y /= len; r.z /= len; r.w /= len;
    }
    return r;
}

void Animation::applyValue(UIDrawable* target, const AnimationValue& value) {
    if (target) writeProperty(*target, targetProperty, value);
}

void Animation::applyValue(UIEntity* entity, const AnimationValue& value) {
    if (entity) writeProperty(*entity, targetProperty, value);
}

void Animation::applyValue(mcrf::Entity3D* entity, const AnimationValue& value) {
    if (!entity) return;
    // #742/#811: an int animation's ends were checked (animate(), and again when it started);
    // an easing that overshoots (back, elastic) passes beyond them, so keep the value between
    // them. Never against the live texture: a texture that shrank since must reach the
    // draw-time warning, not be hidden by a clamp. A frame list only yields its own frames.
    if (const int* v = std::get_if<int>(&value)) {
        const int* tv = std::get_if<int>(&targetValue);
        const int* sv = std::get_if<int>(&startValue);
        if (tv && sv) {
            const int end = delta ? *sv + *tv : *tv;
            writeProperty(*entity, targetProperty,
                          AnimationValue(std::clamp(*v, std::min(*sv, end), std::max(*sv, end))));
            return;
        }
    }
    writeProperty(*entity, targetProperty, value);
}

void Animation::applyValue(GridLayer* layer, const AnimationValue& value) {
    if (layer) writeProperty(*layer, targetProperty, value);
}

// #701: a layer target's wrapper. A layer in a grid has a pinned wrapper (#651), and one that
// is not is alive only through its wrapper, so the live one is the layer's own object.
static PyObject* convertLayerToPython(const std::shared_ptr<GridLayer>& layer) {
    if (PyObject* live = mcrf::live_wrapper(layer->serial_number)) return live;
    return PyGridLayerAPI::pyobject_for(layer, nullptr);
}

// #229 - Helper to convert UIDrawable target to Python object
static PyObject* convertDrawableToPython(std::shared_ptr<UIDrawable> drawable) {
    return mcrf::to_python(drawable);
}

// #229 - Helper to convert UIEntity target to Python object
static PyObject* convertEntityToPython(std::shared_ptr<UIEntity> entity) {
    return mcrf::to_python(entity);
}

// Helper to convert Entity3D target to Python object (#430: cache-aware, so a
// subclass instance comes back as itself)
static PyObject* convertEntity3DToPython(std::shared_ptr<mcrf::Entity3D> entity) {
    return mcrf::Entity3D::pyobject_for(entity);
}

// #229 - Helper to convert AnimationValue to Python object
static PyObject* animationValueToPython(const AnimationValue& value) {
    return std::visit([](const auto& val) -> PyObject* {
        using T = std::decay_t<decltype(val)>;

        if constexpr (std::is_same_v<T, float>) {
            return PyFloat_FromDouble(val);
        }
        else if constexpr (std::is_same_v<T, int>) {
            return PyLong_FromLong(val);
        }
        else if constexpr (std::is_same_v<T, std::vector<int>>) {
            // Sprite frame list - return current frame as int
            // (the interpolate function returns the current frame)
            if (!val.empty()) {
                return PyLong_FromLong(val.back());
            }
            return PyLong_FromLong(0);
        }
        else if constexpr (std::is_same_v<T, mcrf::Color>) {
            return Py_BuildValue("(iiii)", val.r, val.g, val.b, val.a);
        }
        else if constexpr (std::is_same_v<T, mcrf::Vector2f>) {
            return Py_BuildValue("(ff)", val.x, val.y);
        }
        else if constexpr (std::is_same_v<T, std::string>) {
            return PyUnicode_FromString(val.c_str());
        }
        else if constexpr (std::is_same_v<T, AnimQuat>) {
            return Py_BuildValue("(ffff)", val.x, val.y, val.z, val.w);
        }
        else if constexpr (std::is_same_v<T, AnimVec3>) {
            return Py_BuildValue("(fff)", val.x, val.y, val.z);
        }

        Py_RETURN_NONE;
    }, value);
}

void Animation::triggerCallback() {
    if (!pythonCallback) return;
    if (McRFPy_API::exitPending()) return;  // #557: the frame is unwinding to exit

    // Ensure we only trigger once
    if (callbackTriggered) return;
    callbackTriggered = true;

    PyGILState_STATE gstate = PyGILState_Ensure();

    // #229 - Pass (target, property, final_value). A target that no longer exists is
    // passed as None; a target that exists but can't be converted is an error, reported
    // here rather than handed to the callback as a pending exception (#430).
    PyObject* targetObj = nullptr;
    if (auto drawable = targetWeak.lock()) {
        targetObj = convertDrawableToPython(drawable);
    } else if (auto entity = entityTargetWeak.lock()) {
        targetObj = convertEntityToPython(entity);
    } else if (auto entity3d = entity3dTargetWeak.lock()) {
        targetObj = convertEntity3DToPython(entity3d);
    } else if (auto layer = layerTargetWeak.lock()) {
        targetObj = convertLayerToPython(layer);
    } else {
        targetObj = Py_NewRef(Py_None);
    }
    if (!targetObj) {
        PyErr_Print();
        PyGILState_Release(gstate);
        return;
    }

    // Property name
    PyObject* propertyObj = PyUnicode_FromString(targetProperty.c_str());
    if (!propertyObj) {
        Py_DECREF(targetObj);
        PyErr_Print();
        PyGILState_Release(gstate);
        return;
    }

    // Final value (interpolated through easing function at t=1.0)
    // For ping-pong easings, this returns the start value (easingFunc(1.0) = 0.0)
    PyObject* valueObj = animationValueToPython(interpolate(easingFunc(1.0f)));
    if (!valueObj) {
        Py_DECREF(targetObj);
        Py_DECREF(propertyObj);
        PyErr_Print();
        PyGILState_Release(gstate);
        return;
    }

    PyObject* args = Py_BuildValue("(OOO)", targetObj, propertyObj, valueObj);
    Py_DECREF(targetObj);
    Py_DECREF(propertyObj);
    Py_DECREF(valueObj);

    if (!args) {
        PyErr_Print();
        PyGILState_Release(gstate);
        return;
    }

    PyObject* result = PyObject_CallObject(pythonCallback, args);
    Py_DECREF(args);

    if (!result) {
        mcrf::print_callback_error("Animation");
    } else {
        Py_DECREF(result);
    }

    PyGILState_Release(gstate);
}

// Easing functions implementation
namespace EasingFunctions {

float linear(float t) {
    return t;
}

float easeIn(float t) {
    return t * t;
}

float easeOut(float t) {
    return t * (2.0f - t);
}

float easeInOut(float t) {
    return t < 0.5f ? 2.0f * t * t : -1.0f + (4.0f - 2.0f * t) * t;
}

// Quadratic
float easeInQuad(float t) {
    return t * t;
}

float easeOutQuad(float t) {
    return t * (2.0f - t);
}

float easeInOutQuad(float t) {
    return t < 0.5f ? 2.0f * t * t : -1.0f + (4.0f - 2.0f * t) * t;
}

// Cubic
float easeInCubic(float t) {
    return t * t * t;
}

float easeOutCubic(float t) {
    float t1 = t - 1.0f;
    return t1 * t1 * t1 + 1.0f;
}

float easeInOutCubic(float t) {
    return t < 0.5f ? 4.0f * t * t * t : (t - 1.0f) * (2.0f * t - 2.0f) * (2.0f * t - 2.0f) + 1.0f;
}

// Quartic
float easeInQuart(float t) {
    return t * t * t * t;
}

float easeOutQuart(float t) {
    float t1 = t - 1.0f;
    return 1.0f - t1 * t1 * t1 * t1;
}

float easeInOutQuart(float t) {
    return t < 0.5f ? 8.0f * t * t * t * t : 1.0f - 8.0f * (t - 1.0f) * (t - 1.0f) * (t - 1.0f) * (t - 1.0f);
}

// Sine
float easeInSine(float t) {
    return 1.0f - std::cos(t * M_PI / 2.0f);
}

float easeOutSine(float t) {
    return std::sin(t * M_PI / 2.0f);
}

float easeInOutSine(float t) {
    return 0.5f * (1.0f - std::cos(M_PI * t));
}

// Exponential
float easeInExpo(float t) {
    return t == 0.0f ? 0.0f : std::pow(2.0f, 10.0f * (t - 1.0f));
}

float easeOutExpo(float t) {
    return t == 1.0f ? 1.0f : 1.0f - std::pow(2.0f, -10.0f * t);
}

float easeInOutExpo(float t) {
    if (t == 0.0f) return 0.0f;
    if (t == 1.0f) return 1.0f;
    if (t < 0.5f) {
        return 0.5f * std::pow(2.0f, 20.0f * t - 10.0f);
    } else {
        return 1.0f - 0.5f * std::pow(2.0f, -20.0f * t + 10.0f);
    }
}

// Circular
float easeInCirc(float t) {
    return 1.0f - std::sqrt(1.0f - t * t);
}

float easeOutCirc(float t) {
    float t1 = t - 1.0f;
    return std::sqrt(1.0f - t1 * t1);
}

float easeInOutCirc(float t) {
    if (t < 0.5f) {
        return 0.5f * (1.0f - std::sqrt(1.0f - 4.0f * t * t));
    } else {
        return 0.5f * (std::sqrt(1.0f - (2.0f * t - 2.0f) * (2.0f * t - 2.0f)) + 1.0f);
    }
}

// Elastic
float easeInElastic(float t) {
    if (t == 0.0f) return 0.0f;
    if (t == 1.0f) return 1.0f;
    float p = 0.3f;
    float a = 1.0f;
    float s = p / 4.0f;
    float t1 = t - 1.0f;
    return -(a * std::pow(2.0f, 10.0f * t1) * std::sin((t1 - s) * (2.0f * M_PI) / p));
}

float easeOutElastic(float t) {
    if (t == 0.0f) return 0.0f;
    if (t == 1.0f) return 1.0f;
    float p = 0.3f;
    float a = 1.0f;
    float s = p / 4.0f;
    return a * std::pow(2.0f, -10.0f * t) * std::sin((t - s) * (2.0f * M_PI) / p) + 1.0f;
}

float easeInOutElastic(float t) {
    if (t == 0.0f) return 0.0f;
    if (t == 1.0f) return 1.0f;
    float p = 0.45f;
    float a = 1.0f;
    float s = p / 4.0f;
    
    if (t < 0.5f) {
        float t1 = 2.0f * t - 1.0f;
        return -0.5f * (a * std::pow(2.0f, 10.0f * t1) * std::sin((t1 - s) * (2.0f * M_PI) / p));
    } else {
        float t1 = 2.0f * t - 1.0f;
        return a * std::pow(2.0f, -10.0f * t1) * std::sin((t1 - s) * (2.0f * M_PI) / p) * 0.5f + 1.0f;
    }
}

// Back (overshooting)
float easeInBack(float t) {
    const float s = 1.70158f;
    return t * t * ((s + 1.0f) * t - s);
}

float easeOutBack(float t) {
    const float s = 1.70158f;
    float t1 = t - 1.0f;
    return t1 * t1 * ((s + 1.0f) * t1 + s) + 1.0f;
}

float easeInOutBack(float t) {
    const float s = 1.70158f * 1.525f;
    if (t < 0.5f) {
        return 0.5f * (4.0f * t * t * ((s + 1.0f) * 2.0f * t - s));
    } else {
        float t1 = 2.0f * t - 2.0f;
        return 0.5f * (t1 * t1 * ((s + 1.0f) * t1 + s) + 2.0f);
    }
}

// Bounce
float easeOutBounce(float t) {
    if (t < 1.0f / 2.75f) {
        return 7.5625f * t * t;
    } else if (t < 2.0f / 2.75f) {
        float t1 = t - 1.5f / 2.75f;
        return 7.5625f * t1 * t1 + 0.75f;
    } else if (t < 2.5f / 2.75f) {
        float t1 = t - 2.25f / 2.75f;
        return 7.5625f * t1 * t1 + 0.9375f;
    } else {
        float t1 = t - 2.625f / 2.75f;
        return 7.5625f * t1 * t1 + 0.984375f;
    }
}

float easeInBounce(float t) {
    return 1.0f - easeOutBounce(1.0f - t);
}

float easeInOutBounce(float t) {
    if (t < 0.5f) {
        return 0.5f * easeInBounce(2.0f * t);
    } else {
        return 0.5f * easeOutBounce(2.0f * t - 1.0f) + 0.5f;
    }
}

// Ping-pong easing functions (0 -> 1 -> 0)
// These are designed for looping animations where the value should
// smoothly return to the start position each cycle.

float pingPong(float t) {
    // Linear triangle wave: 0 -> 1 -> 0
    return 1.0f - std::fabs(2.0f * t - 1.0f);
}

float pingPongSmooth(float t) {
    // Sine bell curve: smooth acceleration and deceleration
    return std::sin(static_cast<float>(M_PI) * t);
}

float pingPongEaseIn(float t) {
    // Quadratic ease at rest positions (smooth departure/return, sharp peak)
    float pp = 1.0f - std::fabs(2.0f * t - 1.0f);
    return pp * pp;
}

float pingPongEaseOut(float t) {
    // Ease-out at peak (sharp departure, smooth turnaround)
    float pp = 1.0f - std::fabs(2.0f * t - 1.0f);
    return pp * (2.0f - pp);
}

float pingPongEaseInOut(float t) {
    // sin^2: smooth everywhere including at loop seam
    float s = std::sin(static_cast<float>(M_PI) * t);
    return s * s;
}

// Get easing function by name
EasingFunction getByName(const std::string& name) {
    static std::unordered_map<std::string, EasingFunction> easingMap = {
        {"linear", linear},
        {"easeIn", easeIn},
        {"easeOut", easeOut},
        {"easeInOut", easeInOut},
        {"easeInQuad", easeInQuad},
        {"easeOutQuad", easeOutQuad},
        {"easeInOutQuad", easeInOutQuad},
        {"easeInCubic", easeInCubic},
        {"easeOutCubic", easeOutCubic},
        {"easeInOutCubic", easeInOutCubic},
        {"easeInQuart", easeInQuart},
        {"easeOutQuart", easeOutQuart},
        {"easeInOutQuart", easeInOutQuart},
        {"easeInSine", easeInSine},
        {"easeOutSine", easeOutSine},
        {"easeInOutSine", easeInOutSine},
        {"easeInExpo", easeInExpo},
        {"easeOutExpo", easeOutExpo},
        {"easeInOutExpo", easeInOutExpo},
        {"easeInCirc", easeInCirc},
        {"easeOutCirc", easeOutCirc},
        {"easeInOutCirc", easeInOutCirc},
        {"easeInElastic", easeInElastic},
        {"easeOutElastic", easeOutElastic},
        {"easeInOutElastic", easeInOutElastic},
        {"easeInBack", easeInBack},
        {"easeOutBack", easeOutBack},
        {"easeInOutBack", easeInOutBack},
        {"easeInBounce", easeInBounce},
        {"easeOutBounce", easeOutBounce},
        {"easeInOutBounce", easeInOutBounce},
        {"pingPong", pingPong},
        {"pingPongSmooth", pingPongSmooth},
        {"pingPongEaseIn", pingPongEaseIn},
        {"pingPongEaseOut", pingPongEaseOut},
        {"pingPongEaseInOut", pingPongEaseInOut}
    };
    
    auto it = easingMap.find(name);
    if (it != easingMap.end()) {
        return it->second;
    }
    return linear;  // Default to linear
}

} // namespace EasingFunctions

// AnimationManager implementation
AnimationManager& AnimationManager::getInstance() {
    static AnimationManager instance;
    return instance;
}

void* AnimationManager::getAnimationTarget(const std::shared_ptr<Animation>& anim) const {
    return anim ? anim->getTargetPtr() : nullptr;
}

// #804: a lock is held while its animation runs: one that is complete or stopped holds
// nothing, however many references (a Python Animation object) keep it alive.
static bool lockHeld(const std::weak_ptr<Animation>& lock) {
    auto anim = lock.lock();
    return anim && !anim->isComplete();
}

bool AnimationManager::isPropertyAnimating(void* target, const std::string& property) const {
    if (!target) return false;
    PropertyKey key{target, property};
    if (claimHolder(key)) return true;   // #797: a running chain or group claims it
    auto it = propertyLocks.find(key);
    if (it == propertyLocks.end()) return false;
    return lockHeld(it->second);
}

// #797, #800 -----------------------------------------------------------------
void AnimationManager::cancelClaim(void* target, const std::string& property) {
    auto it = claims.find(PropertyKey{target, property});
    if (it == claims.end()) return;
    StepClaim held = it->second;
    claims.erase(it);
    auto root = held.root.lock();
    if (root && root->isRunning() && held.owner->stepHolds(held.index))
        held.owner->cancelStep(held.index);
}

std::shared_ptr<AnimationSequence> AnimationManager::claimHolder(const PropertyKey& key) const {
    auto it = claims.find(key);
    if (it == claims.end()) return nullptr;
    auto root = it->second.root.lock();
    if (!root || !root->isRunning() || !it->second.owner->stepHolds(it->second.index))
        return nullptr;
    return root;
}

void AnimationManager::listSequence(const std::shared_ptr<AnimationSequence>& root) {
    if (root->listed) return;
    root->listed = true;
    (isUpdating ? pendingSequences : activeSequences).push_back(root);
}

bool AnimationManager::claimStep(const std::shared_ptr<AnimationSequence>& root,
                                 AnimationSequence* owner, size_t index, void* target,
                                 const std::string& property) {
    PropertyKey key{target, property};
    auto lockIt = propertyLocks.find(key);
    // A queued animation that took the property from a step in this instant is next in line:
    // the step yields to it.
    if (auto h = handoffs.find(key); h != handoffs.end()) {
        auto queued = h->second.lock();
        const bool yields = queued && !queued->isComplete() && lockIt != propertyLocks.end()
                            && lockIt->second.lock() == queued;
        handoffs.erase(h);   // only the first step to begin at the handover gives way
        if (yields) return false;
    }
    // An animation on the property is replaced, as addAnimation()'s REPLACE does.
    // Held to the end: dropping it may run Python, once the property has its new owner (#840).
    std::shared_ptr<Animation> existing;
    if (lockIt != propertyLocks.end()) {
        existing = lockIt->second.lock();
        if (existing && !existing->isComplete()) {
            if (isUpdating) {
                existing->stop();
            } else {
                existing->complete();
                activeAnimations.erase(
                    std::remove(activeAnimations.begin(), activeAnimations.end(), existing),
                    activeAnimations.end());
            }
        }
        propertyLocks.erase(lockIt);
    }
    // Another step holding it (of any chain or group, this one's included) is cancelled.
    auto it = claims.find(key);
    if (it != claims.end() && !(it->second.owner == owner && it->second.index == index))
        cancelClaim(target, property);
    claims[key] = StepClaim{root, owner, index};
    return true;
}

bool AnimationManager::heldByOther(const PropertyKey& key, const Animation* self) const {
    if (claimHolder(key)) return true;
    auto it = propertyLocks.find(key);
    if (it == propertyLocks.end() || !lockHeld(it->second)) return false;
    return it->second.lock().get() != self;
}

bool AnimationManager::waitingFor(const PropertyKey& key, size_t count) const {
    for (size_t i = 0; i < count && i < animationQueue.size(); ++i) {
        const auto& [waitKey, anim] = animationQueue[i];
        if (waitKey == key && anim && !anim->isStopped() && anim->hasValidTarget()) return true;
    }
    return false;
}

bool AnimationManager::anyWaitingFor(const PropertyKey& key) const {
    if (waitingFor(key, animationQueue.size())) return true;
    auto lockIt = propertyLocks.find(key);
    const auto holder = lockIt == propertyLocks.end() ? nullptr : lockIt->second.lock();
    for (const auto& anim : pendingAnimations) {
        if (!anim || anim->isStopped() || anim->getTargetPtr() != key.target
            || anim->getTargetProperty() != key.property) continue;
        // Pending are those that started during the update, and those that wait: an instant one
        // knows which it is, any other took the property's lock when it started.
        if (anim->isInstant() ? anim->isWaitingInstant() : anim != holder) return true;
    }
    return false;
}

void AnimationManager::runInstant(const PropertyKey& key, const std::shared_ptr<Animation>& anim) {
    anim->begin();
    if (!anim->hasValidTarget()) return;   // the callback dropped the target
    if (!heldByOther(key, anim.get())) {
        propertyLocks[key] = anim;
    } else if (!anim->isComplete()) {
        anim->stop();   // a looping one, replaced from its own callback
        return;
    }
    (isUpdating ? pendingAnimations : activeAnimations).push_back(anim);
}

bool AnimationManager::handOff(const PropertyKey& key) {
    std::shared_ptr<Animation> next;
    // Queued before this update (oldest first), then queued during it (no lock of their own:
    // a 'replace' made during the update holds its lock, or was stopped).
    // Each starts from the value the step left (#802); one whose delta end is no longer
    // valid is dropped (reported below) and the next in line is tried.
    // #803: an instant one is over as it starts, so the next in line is tried after it too. Its
    // callback may have changed the lists (the search starts again) or given the property to
    // something else (then nobody else takes it).
    std::vector<PyObject*> errors;
    auto candidate = [](const std::shared_ptr<Animation>& anim) {
        return anim && !anim->isComplete() && anim->hasValidTarget();
    };
    while (!next) {
        std::shared_ptr<Animation> found;
        bool fromPending = false;
        for (const auto& [waitKey, anim] : animationQueue) {
            if (waitKey == key && candidate(anim)) { found = anim; break; }
        }
        if (!found) {
            for (auto& anim : pendingAnimations) {
                if (!candidate(anim) || anim->getTargetPtr() != key.target
                    || anim->getTargetProperty() != key.property) continue;
                found = anim;
                fromPending = true;
                break;
            }
        }
        if (!found) break;
        // #557: the frame is unwinding. An instant one would lose its callback: it keeps its
        // place, and so does everything behind it.
        if (found->isInstant() && McRFPy_API::exitPending()) break;
        if (!fromPending) {
            animationQueue.erase(std::find_if(animationQueue.begin(), animationQueue.end(),
                [&found](const auto& entry) { return entry.second == found; }));
        }
        if (!startQueued(found, errors)) continue;   // stopped: the pending pass skips it
        if (found->isInstant()) {
            if (fromPending)   // runInstant() lists it again
                std::replace(pendingAnimations.begin(), pendingAnimations.end(), found,
                             std::shared_ptr<Animation>());
            runInstant(key, found);
            if (heldByOther(key, found.get())) break;
            if (found->isComplete() || !found->hasValidTarget()) continue;
        } else if (!fromPending) {
            (isUpdating ? pendingAnimations : activeAnimations).push_back(found);
        }
        next = found;
    }
    if (next) {
        propertyLocks[key] = next;
        handoffs[key] = next;
    }
    reportStartErrors(errors);
    return next != nullptr;
}

void AnimationManager::endInstant() {
    if (!isUpdating) handoffs.clear();
}

void AnimationManager::releaseStep(AnimationSequence* owner, size_t index, void* target,
                                   const std::string& property) {
    PropertyKey key{target, property};
    auto it = claims.find(key);
    owner->dropStepClaim(index);
    if (it == claims.end() || it->second.owner != owner || it->second.index != index) return;
    claims.erase(it);
    // #800: an animation queued behind this step is next in line, ahead of the next step.
    handOff(key);
}

void AnimationManager::releaseClaims(AnimationSequence* root) {
    for (auto it = claims.begin(); it != claims.end(); ) {
        auto holder = it->second.root.lock();
        if (!holder) {
            it = claims.erase(it);
        } else if (holder.get() == root) {
            it->second.owner->dropStepClaim(it->second.index);
            it = claims.erase(it);
        } else {
            ++it;
        }
    }
}

std::vector<std::shared_ptr<AnimationSequence>> AnimationManager::runningSequences() const {
    std::vector<std::shared_ptr<AnimationSequence>> out;
    for (const auto* list : {&activeSequences, &pendingSequences})
        for (const auto& seq : *list)
            if (seq && seq->isRunning()) out.push_back(seq);
    return out;
}

void AnimationManager::cleanupPropertyLocks() {
    // Remove expired locks
    for (auto it = propertyLocks.begin(); it != propertyLocks.end(); ) {
        if (!lockHeld(it->second)) {   // #804
            it = propertyLocks.erase(it);
        } else {
            ++it;
        }
    }
}

void AnimationManager::processQueue() {
    // Try to start queued animations whose properties are now free
    std::vector<PyObject*> errors;
    for (size_t i = 0; i < animationQueue.size(); ) {
        const PropertyKey& key = animationQueue[i].first;
        const auto& anim = animationQueue[i].second;

        // Check if property is now free
        auto lockIt = propertyLocks.find(key);
        bool propertyFree = ((lockIt == propertyLocks.end()) || !lockHeld(lockIt->second))
                            && !claimHolder(key);   // #797

        if (!anim || anim->isStopped() || !anim->hasValidTarget()) {
            // #800: stopped while queued (a step took the property): it never runs. Or its
            // target was destroyed. Let go of it only once it is out of the queue: a finalizer
            // of its callback may change the queue (#840), which is then looked at from the top.
            std::shared_ptr<Animation> dropped = anim;
            animationQueue.erase(animationQueue.begin() + i);
            const size_t left = animationQueue.size();
            dropped.reset();
            if (animationQueue.size() != left) i = 0;
        } else if (!propertyFree) {
            ++i;
        } else if (McRFPy_API::exitPending() && (anim->isInstant() || waitingFor(key, i))) {
            // #557, #803: the frame is unwinding. An instant one would lose its callback: it
            // starts at the next update, if there is one, and nothing passes it.
            ++i;
        } else {
            // Property is free, start the animation: from the value it has now (#802)
            const PropertyKey startedKey = key;   // `key` and `anim` die with the entry
            const std::shared_ptr<Animation> started = anim;
            animationQueue.erase(animationQueue.begin() + i);
            if (!startQueued(started, errors)) continue;
            if (started->isInstant()) {
                // #803: over as it starts, so the next one waiting for the property goes now
                // too. Its callback may have changed the queue: look at it from the top.
                runInstant(startedKey, started);
                i = 0;
            } else {
                propertyLocks[startedKey] = started;
                activeAnimations.push_back(started);
            }
        }
    }
    reportStartErrors(errors);
}

void AnimationManager::addAnimation(std::shared_ptr<Animation> animation,
                                    AnimationConflictMode conflict_mode) {
    if (!animation || !animation->hasValidTarget()) {
        return;
    }

    void* target = getAnimationTarget(animation);
    std::string property = animation->getTargetProperty();
    PropertyKey key{target, property};

    // #797, #800: a chain or group step holds the property. The new animation takes it as
    // it would from another animation; replacing cancels only that step (no callback).
    if (claimHolder(key)) {
        switch (conflict_mode) {
            case AnimationConflictMode::REPLACE:
                cancelClaim(target, property);
                break;
            case AnimationConflictMode::QUEUE:
                if (isUpdating) pendingAnimations.push_back(animation);
                else animationQueue.emplace_back(key, animation);
                return;
            case AnimationConflictMode::RAISE_ERROR: {
                PyGILState_STATE gstate = PyGILState_Ensure();
                PyErr_Format(PyExc_RuntimeError,
                    "Animation conflict: property '%s' is being animated by a step of a running "
                    "AnimationChain or AnimationGroup. Use conflict_mode='replace' to cancel that "
                    "step or 'queue' to wait for it.",
                    property.c_str());
                PyGILState_Release(gstate);
                return;
            }
        }
    }

    // Check for existing animation on this property (#120)
    auto existingIt = propertyLocks.find(key);
    // A stopped animation never writes again (#736): it is only waiting for update() to
    // sweep it, so it neither conflicts with the new one nor gets completed to its end value.
    // #804: one that finished holds nothing either, even while Python keeps it.
    bool hasExisting = (existingIt != propertyLocks.end()) && lockHeld(existingIt->second);

    // Held to the end: dropping it may run Python, once the property has its new owner (#840).
    std::shared_ptr<Animation> existingAnim;
    if (hasExisting) {
        existingAnim = existingIt->second.lock();

        switch (conflict_mode) {
            case AnimationConflictMode::REPLACE:
                if (existingAnim) {
                    if (isUpdating) {
                        // During update, just stop the animation without completing
                        // to avoid recursive callback issues and iterator invalidation.
                        // The update loop will clean up stopped animations.
                        existingAnim->stop();
                    } else {
                        // Outside update loop, complete the animation (jump to final value)
                        // and remove it safely
                        existingAnim->complete();
                        activeAnimations.erase(
                            std::remove(activeAnimations.begin(), activeAnimations.end(), existingAnim),
                            activeAnimations.end()
                        );
                    }
                }
                // Fall through to add the new animation
                break;

            case AnimationConflictMode::QUEUE:
                // Add to queue - will start when existing completes
                if (isUpdating) {
                    // Also defer queue additions during update
                    pendingAnimations.push_back(animation);
                } else {
                    animationQueue.emplace_back(key, animation);
                }
                return;  // Don't add to active animations yet

            case AnimationConflictMode::RAISE_ERROR:
                // Raise Python exception
                PyGILState_STATE gstate = PyGILState_Ensure();
                PyErr_Format(PyExc_RuntimeError,
                    "Animation conflict: property '%s' is already being animated on this target. "
                    "Use conflict_mode='replace' to override or 'queue' to wait.",
                    property.c_str());
                PyGILState_Release(gstate);
                return;
        }
    }

    // #841: the property is free, but others are waiting for it (the one ahead of them ended or
    // was stopped, and the queue has not moved up yet): this one goes behind them.
    if (conflict_mode == AnimationConflictMode::QUEUE && anyWaitingFor(key)) {
        if (isUpdating) pendingAnimations.push_back(animation);
        else animationQueue.emplace_back(key, animation);
        return;
    }

    // It starts now. #803: an instant one writes and calls back here, after whatever held the
    // property let go of it (a refused or queued one never got this far).
    if (animation->isInstant()) {
        runInstant(key, animation);
        return;
    }

    // Register property lock and add animation
    propertyLocks[key] = animation;

    if (isUpdating) {
        // Defer adding during update to avoid iterator invalidation
        pendingAnimations.push_back(animation);
    } else {
        activeAnimations.push_back(animation);
    }
}

void AnimationManager::update(float deltaTime) {
    // #806: the animation clock moves first, so "now" during this update is the frame's end.
    clock_us += std::llround(static_cast<double>(deltaTime) * 1e6);

    // Set flag to defer new animations
    isUpdating = true;

    // Over a list that stays put (#840): a callback may read it (mcrfpy.animations), and what
    // it starts is pending. The finished ones leave afterwards.
    std::vector<size_t> finished;
    for (size_t i = 0; i < activeAnimations.size(); ++i) {
        if (!activeAnimations[i] || !activeAnimations[i]->update(deltaTime)) finished.push_back(i);
    }
    if (!finished.empty()) {
        std::vector<std::shared_ptr<Animation>> running;
        running.reserve(activeAnimations.size() - finished.size());
        size_t next = 0;
        for (size_t i = 0; i < activeAnimations.size(); ++i) {
            if (next < finished.size() && finished[next] == i) ++next;
            else running.push_back(activeAnimations[i]);
        }
        // `running` takes the old list with it: dropping an animation may run Python (a
        // finalizer of its callback), which must find the list whole.
        activeAnimations.swap(running);
    }

    // #797: chains and groups, on the same clock. Started during this loop -> pending.
    for (size_t i = 0; i < activeSequences.size(); ++i) {
        if (McRFPy_API::exitPending()) break;   // #557: the frame is unwinding
        std::shared_ptr<AnimationSequence> seq = activeSequences[i];
        if (seq->isRunning()) seq->frameUpdate(deltaTime);
    }
    {
        // Likewise: the finished ones are dropped, with `running`, once the list is whole.
        std::vector<std::shared_ptr<AnimationSequence>> running;
        for (const auto& seq : activeSequences) {
            if (seq->isRunning()) running.push_back(seq);
            else seq->listed = false;
        }
        if (running.size() != activeSequences.size()) activeSequences.swap(running);
    }

    // Clean up expired property locks (#120)
    cleanupPropertyLocks();

    // Process queued animations - start any that are now unblocked (#120). Still updating: what
    // an instant one's callback starts (#803) is pending, as from any animation's callback.
    processQueue();

    // Add any animations that were created during update. By index: an instant one's callback
    // may add more, handled in this same pass.
    if (!pendingAnimations.empty()) {
        std::vector<PyObject*> startErrors;   // #802: reported once the list is done with
        for (size_t i = 0; i < pendingAnimations.size(); ++i) {
            // Taken out of the list: handOff(), from a callback, must not find it again.
            const std::shared_ptr<Animation> anim = std::move(pendingAnimations[i]);
            // #800: one a chain or group step replaced during this update never runs
            if (!anim || anim->isStopped() || !anim->hasValidTarget()) continue;
            const PropertyKey key{getAnimationTarget(anim), anim->getTargetProperty()};

            // #803: an instant one that ran during the update: listed until the next one,
            // unless something else has the property by now
            if (anim->isInstant() && !anim->isWaitingInstant()) {
                if (!heldByOther(key, anim.get())) activeAnimations.push_back(anim);
                continue;
            }

            // Check if this animation is already the property lock holder
            // (this happens when addAnimation was called during update)
            auto lockIt = propertyLocks.find(key);
            const bool isLockHolder = (lockIt != propertyLocks.end()) &&
                                      (lockIt->second.lock() == anim);
            const bool propertyFree = ((lockIt == propertyLocks.end()) ||
                                       !lockHeld(lockIt->second)) && !claimHolder(key);

            if (isLockHolder) {
                activeAnimations.push_back(anim);
            } else if (!propertyFree || waitingFor(key, animationQueue.size())
                       || (anim->isInstant() && McRFPy_API::exitPending())) {
                // Property still locked by another animation, or others are ahead of it, or
                // (#557) the frame is unwinding and it would lose its callback: queue it
                animationQueue.emplace_back(key, anim);
            } else if (startQueued(anim, startErrors)) {
                // Queued during the update and the property is free: it starts now (#802)
                if (anim->isInstant()) {
                    runInstant(key, anim);
                } else {
                    propertyLocks[key] = anim;
                    activeAnimations.push_back(anim);
                }
            }
        }
        pendingAnimations.clear();
        isUpdating = false;
        reportStartErrors(startErrors);
    }

    // Clear update flag
    isUpdating = false;

    handoffs.clear();   // #800: the instant is over

    // #797: chains and groups started during the update join now (a stopped one leaves)
    if (!pendingSequences.empty()) {
        auto started = std::move(pendingSequences);
        pendingSequences.clear();
        for (auto& seq : started) {
            if (seq->isRunning()) activeSequences.push_back(seq);
            else seq->listed = false;
        }
    }
}


void AnimationManager::clear(bool completeAnimations) {
    if (completeAnimations) {
        // Complete all animations before clearing
        for (auto& anim : activeAnimations) {
            if (anim) {
                anim->complete();
            }
        }
    }
    // Everything is out of the manager before any of it is dropped, which may run Python (#840).
    std::vector<std::shared_ptr<Animation>> active, pending;
    decltype(animationQueue) queued;
    active.swap(activeAnimations);
    pending.swap(pendingAnimations);
    queued.swap(animationQueue);
    propertyLocks.clear();

    // #797: running chains and groups stop (no callback) and the engine lets them go
    std::vector<std::shared_ptr<AnimationSequence>> sequences = std::move(activeSequences);
    activeSequences.clear();
    for (auto& seq : pendingSequences) sequences.push_back(seq);
    pendingSequences.clear();
    for (auto& seq : sequences) {
        seq->stopFromManager();
        seq->listed = false;
    }
    claims.clear();
    handoffs.clear();
    sequences.clear();
}