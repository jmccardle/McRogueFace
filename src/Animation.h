#pragma once

#include <cstdint>
#include <string>
#include <functional>
#include <memory>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>
#include "Common.h"
#include "Python.h"

// Forward declarations
class UIDrawable;
class UIEntity;
class AnimationSequence;  // #797
namespace mcrf { class Entity3D; }
class GridLayer;          // #701

/**
 * ConflictMode - How to handle multiple animations on the same property (#120)
 */
enum class AnimationConflictMode {
    REPLACE,       // Stop/complete existing animation, start new one (default)
    QUEUE,         // Queue new animation to run after existing one completes
    RAISE_ERROR    // Raise an error if property is already being animated
                   // Note: Can't use ERROR as it conflicts with Windows macro
};

// Forward declare namespace
namespace EasingFunctions {
    float linear(float t);
}

// Easing function type
typedef std::function<float(float)> EasingFunction;

// #791: a rotation as a unit quaternion (x, y, z, w), interpolated by shortest-path slerp,
// and a 3-component vector, interpolated linearly (bone poses: "bone[NAME].rotation" /
// ".translation" / ".scale"). Plain structs: Animation.h stays free of the 3D headers.
struct AnimQuat {
    float x = 0.0f, y = 0.0f, z = 0.0f, w = 1.0f;
    bool operator==(const AnimQuat& o) const { return x == o.x && y == o.y && z == o.z && w == o.w; }
};
struct AnimVec3 {
    float x = 0.0f, y = 0.0f, z = 0.0f;
    bool operator==(const AnimVec3& o) const { return x == o.x && y == o.y && z == o.z; }
};

// Animation target value can be various types
typedef std::variant<
    float,                    // Single float value
    int,                      // Single integer value
    std::vector<int>,         // List of integers (for sprite animation)
    mcrf::Color,                // Color animation
    mcrf::Vector2f,             // Vector animation
    std::string,              // String animation (for text)
    AnimQuat,                 // Rotation, slerped (#791)
    AnimVec3                  // 3-vector, lerped (#791)
> AnimationValue;

namespace mcrf {
// Whether Target has getProperty(name, V&) / setProperty(name, const V&) for value type V:
// the value types only some targets animate (AnimQuat, AnimVec3: Entity3D's bone poses).
template <class Target, class V, class = void>
struct has_get_property : std::false_type {};
template <class Target, class V>
struct has_get_property<Target, V, std::void_t<decltype(std::declval<const Target&>().getProperty(
    std::declval<const std::string&>(), std::declval<V&>()))>> : std::true_type {};
template <class Target, class V, class = void>
struct has_set_property : std::false_type {};
template <class Target, class V>
struct has_set_property<Target, V, std::void_t<decltype(std::declval<Target&>().setProperty(
    std::declval<const std::string&>(), std::declval<const V&>()))>> : std::true_type {};

/// Shortest-path slerp of unit quaternions (a, b at t); the result is normalised.
AnimQuat slerp(const AnimQuat& a, const AnimQuat& b, float t);
}

class Animation {
public:
    // Constructor
    Animation(const std::string& targetProperty,
              const AnimationValue& targetValue,
              float duration,
              EasingFunction easingFunc = EasingFunctions::linear,
              bool delta = false,
              bool loop = false,
              PyObject* callback = nullptr);
    
    // Destructor - cleanup Python callback reference
    ~Animation();
    
    // start*(): put the animation on a target and read its start value. Nothing is written yet
    // and no callback runs, a zero duration included (#803): begin() does that, once the
    // animation actually starts.
    // Apply this animation to a drawable
    void start(std::shared_ptr<UIDrawable> target);
    
    // Apply this animation to an entity (special case since Entity doesn't inherit from UIDrawable)
    void startEntity(std::shared_ptr<UIEntity> target);

    // Apply this animation to a 3D entity
    void startEntity3D(std::shared_ptr<mcrf::Entity3D> target);

    // #701: apply this animation to a grid layer (ColorLayer, TileLayer, TerminalLayer: "offset")
    void startLayer(std::shared_ptr<GridLayer> target);
    
    // #802: a queued animation leaving the queue starts now, as an immediate one does: its
    // start value is read again from the target it was started on (a bone component: the
    // current pose; a delta: relative to that value). Main thread, inside the manager.
    // A delta's end is validated again from the new start, as animate() validated it; when
    // it is no longer valid this returns false with the exception set (caller holds the GIL).
    bool recaptureStart();

    // #803: the animation starts now, from the start value just read: at once from
    // addAnimation(), when it leaves the queue, or as a chain step. One that takes no time
    // writes its end value and runs its callback here; any other has nothing to do until
    // update(). May run Python: the caller must not be holding an iterator into a list that
    // animate() or a chain can change.
    void begin();
    // Takes no time: it ends in the instant it starts (one that loops goes on writing).
    bool isInstant() const { return duration <= 0.0f; }
    // Instant, on its target, and begin() has not run: it is waiting in the queue.
    bool isWaitingInstant() const { return waitingInstant; }

    // #742/#811: an int animation's ends checked again against its target now that it starts
    // (the start value was just read): a target's checkIntTarget() (Entity3D: sprite_index,
    // material[i].sprite_index; a None start, a delta end out of range). False with the
    // exception set (caller holds the GIL). Every other animation passes.
    bool checkIntEnds() const;

    // Complete the animation immediately (jump to final value)
    void complete();

    // Stop the animation without completing (no final value applied, no callback)
    void stop();

    // Update animation (called each frame)
    // Returns true if animation is still running, false if complete
    bool update(float deltaTime);
    
    // Get current interpolated value
    AnimationValue getCurrentValue() const;
    
    // Check if animation has valid target
    bool hasValidTarget() const;
    
    // Clear the callback (called when PyAnimation is deallocated)
    void clearCallback();
    // #468: report the callback to the GC (the wrapper's tp_traverse; PyAnimation.cpp
    // says when it may).
    int visitCallback(visitproc visit, void* arg) const {
        if (pythonCallback) Py_VISIT(pythonCallback);
        return 0;
    }
    
    // Animation properties
    std::string getTargetProperty() const { return targetProperty; }
    float getDuration() const { return duration; }
    float getElapsed() const { return elapsed; }
    // #803: an instant one still waiting its turn is not complete (unless complete() was called).
    bool isComplete() const {
        return (!loop && elapsed >= duration && (!waitingInstant || completedWaiting)) || stopped;
    }
    bool isStopped() const { return stopped; }
    bool isDelta() const { return delta; }
    bool isLooping() const { return loop; }

    // #806: a pose rate. With a hold of h seconds (> 0; 0 = continuous, the default) the
    // animation shows its eased value sampled only at whole multiples of h on the animation
    // clock (AnimationManager::clockMicros()), and keeps that sample in between, so animations
    // with the same hold change on the same frames wherever they started. Before the first
    // boundary after its start it shows its start value; its end value lands exactly at the
    // end. The caller validates `seconds` (finite, at least one microsecond).
    void setHold(double seconds);
    double getHold() const { return holdSeconds; }
    bool isHeld() const { return holdMicros > 0; }

    // Get raw target pointer for property locking (#120)
    void* getTargetPtr() const {
        if (auto sp = targetWeak.lock()) return sp.get();
        if (auto sp = entityTargetWeak.lock()) return sp.get();
        if (auto sp = entity3dTargetWeak.lock()) return sp.get();
        if (auto sp = layerTargetWeak.lock()) return sp.get();
        return nullptr;
    }
    
private:
    std::string targetProperty;    // Property name to animate (e.g., "x", "color.r", "sprite_index")
    AnimationValue startValue;     // Starting value (captured when animation starts)
    AnimationValue targetValue;    // Target value to animate to
    float duration;                // Animation duration in seconds
    float elapsed = 0.0f;          // Elapsed time
    EasingFunction easingFunc;     // Easing function to use
    bool delta;                    // If true, targetValue is relative to start
    bool loop;                     // If true, animation repeats from start when complete
    bool stopped = false;          // If true, animation was stopped without completing
    bool waitingInstant = false;   // #803: isWaitingInstant()
    bool completedWaiting = false; // #803: complete() was called on it while it waited
    
    // RAII: Use weak_ptr for safe target tracking
    std::weak_ptr<UIDrawable> targetWeak;
    std::weak_ptr<UIEntity> entityTargetWeak;
    std::weak_ptr<mcrf::Entity3D> entity3dTargetWeak;
    std::weak_ptr<GridLayer> layerTargetWeak;   // #701

    // #342 - Fast path: a scalar-float animation (targetValue holds float) can
    // interpolate and apply directly, skipping the two per-frame std::variant
    // std::visit dispatches (interpolate() + applyValue()), which profiling
    // showed to be ~13% of the animation hot path. Set once at construction.
    bool isSimpleFloatAnim = false;

    // #806: pose rate (setHold). originMicros is where local time 0 falls on the animation
    // clock, fixed at the first update after a start (so a chain step that began part way
    // through a frame is placed where it began).
    double holdSeconds = 0.0;
    int64_t holdMicros = 0;
    bool originSet = false;
    int64_t originMicros = 0;
    // The progress (0..1, before easing) of the sample on show now.
    float heldProgress() const;
    
    // Callback support
    PyObject* pythonCallback = nullptr;  // Python callback function (we own a reference)
    bool callbackTriggered = false;      // Ensure callback only fires once
    PyObject* pyAnimationWrapper = nullptr; // Weak reference to PyAnimation if created from Python
    
    // Python object cache support
    uint64_t serial_number = 0;
    
    // Common to start*(): a fresh run on a target just set.
    void resetForStart();
    // Apply the end value (through the easing) to whichever target is alive.
    void applyEndValue();

    // Helper to interpolate between values
    AnimationValue interpolate(float t) const;

    // #342 - Direct scalar-float interpolation, no std::variant visit. Returns
    // the eased value; only valid when isSimpleFloatAnim is true.
    float interpolateFloat(float easedT) const;
    
    // Helper to apply value to target
    void applyValue(UIDrawable* target, const AnimationValue& value);
    void applyValue(UIEntity* entity, const AnimationValue& value);
    void applyValue(mcrf::Entity3D* entity, const AnimationValue& value);
    void applyValue(GridLayer* layer, const AnimationValue& value);
    
    // Trigger callback when animation completes
    void triggerCallback();
};

// Easing functions library
namespace EasingFunctions {
    // Basic easing functions
    float linear(float t);
    float easeIn(float t);
    float easeOut(float t);
    float easeInOut(float t);
    
    // Advanced easing functions
    float easeInQuad(float t);
    float easeOutQuad(float t);
    float easeInOutQuad(float t);
    
    float easeInCubic(float t);
    float easeOutCubic(float t);
    float easeInOutCubic(float t);
    
    float easeInQuart(float t);
    float easeOutQuart(float t);
    float easeInOutQuart(float t);
    
    float easeInSine(float t);
    float easeOutSine(float t);
    float easeInOutSine(float t);
    
    float easeInExpo(float t);
    float easeOutExpo(float t);
    float easeInOutExpo(float t);
    
    float easeInCirc(float t);
    float easeOutCirc(float t);
    float easeInOutCirc(float t);
    
    float easeInElastic(float t);
    float easeOutElastic(float t);
    float easeInOutElastic(float t);
    
    float easeInBack(float t);
    float easeOutBack(float t);
    float easeInOutBack(float t);
    
    float easeInBounce(float t);
    float easeOutBounce(float t);
    float easeInOutBounce(float t);

    // Ping-pong easing functions (0 -> 1 -> 0, for looping animations)
    float pingPong(float t);
    float pingPongSmooth(float t);
    float pingPongEaseIn(float t);
    float pingPongEaseOut(float t);
    float pingPongEaseInOut(float t);

    // Get easing function by name
    EasingFunction getByName(const std::string& name);
}

// Animation manager to handle active animations
class AnimationManager {
public:
    static AnimationManager& getInstance();

    // Add an animation to be managed
    // conflict_mode determines behavior when property is already animated (#120)
    void addAnimation(std::shared_ptr<Animation> animation,
                     AnimationConflictMode conflict_mode = AnimationConflictMode::REPLACE);

    // Update all animations
    void update(float deltaTime);

    // #806: the animation clock, in whole microseconds: the sum of the frame times update()
    // was given (each rounded to the microsecond), 0 at startup. Every frame path (doFrame,
    // step(), advance()) advances animations through update(), so this is the one clock all
    // animations share; a held animation's boundaries are multiples of its hold on it.
    int64_t clockMicros() const { return clock_us; }

    // Clear all animations (optionally completing them first)
    void clear(bool completeAnimations = false);

    // Get/set default conflict mode
    AnimationConflictMode getDefaultConflictMode() const { return defaultConflictMode; }
    void setDefaultConflictMode(AnimationConflictMode mode) { defaultConflictMode = mode; }

    // Check if a property is currently being animated on a target
    bool isPropertyAnimating(void* target, const std::string& property) const;

    // Get active animation count (for debugging/testing)
    size_t getActiveAnimationCount() const { return activeAnimations.size(); }

    // Get all active animations (for mcrfpy.animations)
    const std::vector<std::shared_ptr<Animation>>& getActiveAnimations() const { return activeAnimations; }
    // Animations started during update(), joining the active list after it (#791)
    const std::vector<std::shared_ptr<Animation>>& getPendingAnimations() const { return pendingAnimations; }

    // #797: chains and groups (AnimationSequence roots). listSequence() holds a started
    // `root` until it stops.
    void listSequence(const std::shared_ptr<AnimationSequence>& root);
    // #800: claims are per step. claimStep() gives (target, property) to step `index` of
    // `owner` (a sequence in `root`'s tree) as a plain animation with REPLACE would take it:
    // an animation running on it is replaced, another step holding it is cancelled.
    // releaseStep() drops it if that step still holds it; releaseClaims() drops every claim
    // of `root`'s steps.
    // Returns false, claiming nothing, when a queued animation took the property from a
    // step in this same instant (releaseStep): it is next in line, so the step yields (the
    // caller cancels it). Only the first step to begin there yields; a later one in the
    // same instant (a wide dt, complete()) claims as usual.
    bool claimStep(const std::shared_ptr<AnimationSequence>& root, AnimationSequence* owner,
                   size_t index, void* target, const std::string& property);
    // When the step held the property, the first animation queued on it (conflict_mode=
    // 'queue') takes it now, ahead of any step that begins in the same instant.
    void releaseStep(AnimationSequence* owner, size_t index, void* target,
                     const std::string& property);
    // The instant is over (end of update(), of a root's start() or complete() outside it):
    // queued animations that took a property from a step lose their precedence.
    void endInstant();
    void releaseClaims(AnimationSequence* root);
    // #791, #800: a direct write takes (target, property) (Entity3D::set_bone_pose): the
    // chain or group step holding it, if any, is cancelled (only that step, no callback).
    void cancelClaim(void* target, const std::string& property);
    // The running roots (for mcrfpy.animation_sequences), oldest first.
    std::vector<std::shared_ptr<AnimationSequence>> runningSequences() const;

private:
    AnimationManager() = default;
    std::vector<std::shared_ptr<Animation>> activeAnimations;
    std::vector<std::shared_ptr<Animation>> pendingAnimations; // Animations to add after update
    bool isUpdating = false; // Flag to track if we're in update loop
    int64_t clock_us = 0;    // #806: clockMicros()
    AnimationConflictMode defaultConflictMode = AnimationConflictMode::REPLACE;

    // Property lock tracking for conflict detection (#120)
    // Key: (target_ptr, property_name) -> weak reference to active animation
    struct PropertyKey {
        void* target;
        std::string property;

        bool operator==(const PropertyKey& other) const {
            return target == other.target && property == other.property;
        }
    };

    struct PropertyKeyHash {
        size_t operator()(const PropertyKey& key) const {
            return std::hash<void*>()(key.target) ^
                   (std::hash<std::string>()(key.property) << 1);
        }
    };

    std::unordered_map<PropertyKey, std::weak_ptr<Animation>, PropertyKeyHash> propertyLocks;

    // #797: running chains/groups and the (target, property) pairs they claim
    std::vector<std::shared_ptr<AnimationSequence>> activeSequences;
    std::vector<std::shared_ptr<AnimationSequence>> pendingSequences;  // started during update
    // #800: the step that holds a key: step `index` of `owner`, in the tree of `root`
    // (`owner` lives as long as `root` does).
    struct StepClaim {
        std::weak_ptr<AnimationSequence> root;
        AnimationSequence* owner = nullptr;
        size_t index = 0;
    };
    std::unordered_map<PropertyKey, StepClaim, PropertyKeyHash> claims;
    // Queued animations that took their property from a step in the current instant: a step
    // beginning on it now yields to them (claimStep).
    std::unordered_map<PropertyKey, std::weak_ptr<Animation>, PropertyKeyHash> handoffs;
    // The first queued animation on `key` (not stopped) takes the property; returns whether one did.
    bool handOff(const PropertyKey& key);
    // #802: ready a queued animation to start from the property's current value. False when its
    // delta end is no longer valid: it is stopped and the ValueError kept in `errors`, reported
    // by reportStartErrors() once the caller is done with its lists.
    bool startQueued(const std::shared_ptr<Animation>& anim, std::vector<PyObject*>& errors);
    void reportStartErrors(std::vector<PyObject*>& errors);
    // #803: start an instant animation on `key`, which is free: it writes, runs its callback
    // (which may change every list here) and is listed until the next update. It holds the
    // property only if it loops, and then only if its callback did not give it to another.
    void runInstant(const PropertyKey& key, const std::shared_ptr<Animation>& anim);
    // Whether an animation or a chain step holds `key`, other than `self`.
    bool heldByOther(const PropertyKey& key, const Animation* self) const;
    // Whether one of the first `count` queued animations is still waiting for `key`.
    bool waitingFor(const PropertyKey& key, size_t count) const;
    // #841: whether anything is waiting its turn on `key`, queued before or during this update.
    bool anyWaitingFor(const PropertyKey& key) const;
    // The running root one of whose steps holds `key` now, or null.
    std::shared_ptr<AnimationSequence> claimHolder(const PropertyKey& key) const;

    // Queued animations waiting for property to become available
    std::vector<std::pair<PropertyKey, std::shared_ptr<Animation>>> animationQueue;

    // Helper to get target pointer from animation
    void* getAnimationTarget(const std::shared_ptr<Animation>& anim) const;

    // Clean up expired property locks
    void cleanupPropertyLocks();

    // Process queued animations
    void processQueue();
};