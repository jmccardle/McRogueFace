#pragma once
// #797: engine-native AnimationChain / AnimationGroup.
//
// A sequence is a tree of steps run on the simulation clock with no Python per step:
//   * a chain runs its steps one after another, a group runs them together and is done
//     when every one is;
//   * a step is a property animation (built by the target's own animate(), so every
//     target and property animate() takes works), a delay, a Python callable (called with
//     no arguments), or a nested chain or group.
// Only the outermost sequence (the root) is started, stopped and held by the engine
// (AnimationManager). A (target, property) is claimed per step (#800): only while a step is
// animating it, as a plain animate() would claim it. Another claim on it cancels only that
// step, which then runs out its time writing nothing; the sequence goes on. A step's leftover
// time carries into the next step within the same frame, so a loop never drifts.

#include "Common.h"
#include "Python.h"
#include "PyWrap.h"
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

class Animation;

// One strong reference to a Python object, released (GIL held) only while Python lives.
class PyOwned {
public:
    PyOwned() = default;
    explicit PyOwned(PyObject* borrowed) : p(borrowed) { Py_XINCREF(p); }
    ~PyOwned() { reset(); }
    PyOwned(const PyOwned&) = delete;
    PyOwned& operator=(const PyOwned&) = delete;
    PyOwned(PyOwned&& o) noexcept : p(o.p) { o.p = nullptr; }
    PyOwned& operator=(PyOwned&& o) noexcept {
        if (this != &o) { reset(); p = o.p; o.p = nullptr; }
        return *this;
    }
    PyObject* get() const { return p; }
    void reset();   // takes the GIL
private:
    PyObject* p = nullptr;
};

class AnimationSequence : public std::enable_shared_from_this<AnimationSequence> {
public:
    enum class Kind { Chain, Group };

    struct Step {
        enum class Type { Animate, Delay, Call, Nested } type = Type::Delay;
        // Animate: the unstarted Animation the target's animate() built, and how to start
        // it on that target (captures the start value, as animate() does).
        std::shared_ptr<Animation> anim;
        std::function<void(Animation&)> starter;
        std::weak_ptr<void> target;
        std::string property;
        double duration = 0.0;          // Animate, Delay
        PyOwned callable;               // Call
        std::shared_ptr<AnimationSequence> nested;  // Nested
        // run state
        double elapsed = 0.0;           // time is kept in double: a wide step over tiny
        bool done = false;              // steps must still shrink (#797 review)
        bool claimed = false;           // Animate: holds its (target, property) now (#800)
        bool cancelled = false;         // Animate: another claim took it; writes nothing more
        bool holdSet = false;           // Animate: has a hold (#806) of its own or inherited
    };

    // Outcome of advancing a step or sequence by some time.
    enum class Adv { Running, Done, Aborted };

    AnimationSequence(Kind kind, bool loop);
    ~AnimationSequence();

    Kind kind;
    bool loop;
    PyOwned callback;
    std::vector<Step> steps;      // fixed after construction
    AnimationSequence* parent = nullptr;  // set when nested; the parent owns this one
    // #806: the pose rate this sequence gives its steps (0 = none of its own).
    double hold = 0.0;
    bool holdSet = false;         // has a hold, its own or inherited from a parent
    // Give `seconds` to every Animate step and nested sequence that has no hold yet
    // (nested ones pass it on). Called once the steps are set, before finalize's parent links.
    void applyHold(double seconds);
    uint64_t serial_number = 0;   // wrapper cache key

    // Seconds one pass takes (chain: sum, group: longest).
    double cycleDuration() const { return cycle; }
    // Call once the steps (and nested parents) are set: caches the pass time, and whether a
    // pass calls Python (a callable step, or a nested sequence's callback).
    void finalize();
    // True while this root is advancing its steps (start(), complete(), a frame): its own
    // start() and complete() are refused then (stop() is the way out).
    bool inRun() const { return runDepth > 0; }

    // Every (target, property) the steps animate, nested steps included. A target that no
    // longer exists is reported through `dead`.
    void collectKeys(std::vector<std::pair<void*, std::string>>& out, bool& dead) const;

    // #800: AnimationManager's view of a step's claim (`i` indexes this sequence's steps).
    bool stepHolds(size_t i) const { return i < steps.size() && steps[i].claimed; }
    void dropStepClaim(size_t i) { if (i < steps.size()) steps[i].claimed = false; }
    // Another claim took the step's property: it writes nothing more and runs out its time.
    void cancelStep(size_t i) {
        if (i < steps.size()) { steps[i].claimed = false; steps[i].cancelled = true; }
    }

    // ---- root control (Python's start/stop/complete) ----
    // Each returns false with a Python error set when a step's callable raised (or a
    // target is gone at start); the sequence is then stopped.
    bool start();
    void stop();
    bool complete();
    bool isRunning() const { return running; }   // a root that is running
    bool isActive() const;                        // running, nested: its part is running now

    // Called by AnimationManager once per frame for a running root.
    void frameUpdate(double dt);

    // AnimationManager bookkeeping
    bool listed = false;          // in AnimationManager's active or pending list

    // #468 / #441: report or drop the Python objects this sequence holds (and those of
    // nested sequences only it owns).
    int visitPython(visitproc visit, void* arg) const;
    void clearPython();

    // Stop without a callback, from AnimationManager (teardown).
    void stopFromManager() { stopRoot(); }

private:
    // Per-call context: which root, which run of it, and whether a raise propagates to the
    // caller (start/complete) or goes to the #569 callback-error path (a frame).
    struct Ctx {
        AnimationSequence* root;
        uint64_t generation;
        bool propagate;
        bool raised = false;      // a propagating error is set
        bool completing = false;  // complete(): run every remaining step instantly
    };

    double cycle = 0.0;            // finalize()
    bool pythonFree = true;        // finalize(): no Python in a pass, so whole passes can be skipped
    int runDepth = 0;              // root only: inside begin()/advance()
    bool running = false;          // root only
    uint64_t generation = 0;       // root only: bumped on every start/stop/finish
    bool active = false;           // this (sub)sequence has begun and not finished
    size_t index = 0;              // chain: the current step
    mcrf::PyIdentityPin pin;       // root only: the wrapper, while running

    AnimationSequence* rootOf() { return parent ? parent->rootOf() : this; }
    const AnimationSequence* rootOf() const { return parent ? parent->rootOf() : this; }

    void resetRun();               // forget a previous run's progress (this and nested)
    bool alive(const Ctx& c) const { return c.root->running && c.root->generation == c.generation; }

    Adv begin(Ctx& c);
    Adv advance(Ctx& c, double dt, double& leftover);
    Adv beginStep(Ctx& c, Step& s);
    Adv advanceStep(Ctx& c, Step& s, double dt, double& leftover);
    void releaseStep(Step& s);     // an Animate step ended: its claim, if it still holds it
    // A Python call made (result: its new reference or null, released here): decide what
    // happens to the run. Returns Aborted or Running.
    Adv afterPython(Ctx& c, PyObject* result, const char* what);
    bool newPass(double& dt, double& passStart) const;
    struct RunScope {
        int& depth;
        explicit RunScope(int& d) : depth(d) { ++depth; }
        ~RunScope() { --depth; }
    };
    Adv finishSelf(Ctx& c);        // a nested sequence's callback
    void finishRoot(Ctx& c);
    void stopRoot();
};
