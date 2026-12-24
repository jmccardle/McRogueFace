#include "AnimationSequence.h"
#include "Animation.h"
#include "McRFPy_API.h"
#include <algorithm>
#include <cmath>
#include <limits>

// #797: see AnimationSequence.h.

void PyOwned::reset()
{
    PyObject* t = p;
    p = nullptr;
    if (!t || !mcrf::python_alive()) return;
    PyGILState_STATE g = PyGILState_Ensure();
    Py_DECREF(t);
    PyGILState_Release(g);
}

AnimationSequence::AnimationSequence(Kind kind, bool loop) : kind(kind), loop(loop) {}

AnimationSequence::~AnimationSequence()
{
    // A nested sequence whose wrapper outlives this one is free again (and never points here).
    for (auto& s : steps)
        if (s.nested && s.nested->parent == this) s.nested->parent = nullptr;
    if (serial_number != 0) mcrf::unregister_wrapper(serial_number);
}

float AnimationSequence::cycleDuration() const
{
    float total = 0.0f;
    for (const auto& s : steps) {
        float d = 0.0f;
        switch (s.type) {
            case Step::Type::Animate:
            case Step::Type::Delay:  d = s.duration; break;
            case Step::Type::Call:   d = 0.0f; break;
            case Step::Type::Nested: d = s.nested->cycleDuration(); break;
        }
        total = (kind == Kind::Chain) ? total + d : std::max(total, d);
    }
    return total;
}

void AnimationSequence::collectKeys(std::vector<std::pair<void*, std::string>>& out, bool& dead) const
{
    for (const auto& s : steps) {
        if (s.type == Step::Type::Animate) {
            auto t = s.target.lock();
            if (!t) { dead = true; continue; }
            std::pair<void*, std::string> key{t.get(), s.property};
            if (std::find(out.begin(), out.end(), key) == out.end()) out.push_back(key);
        } else if (s.type == Step::Type::Nested) {
            s.nested->collectKeys(out, dead);
        }
    }
}

bool AnimationSequence::isActive() const
{
    const AnimationSequence* root = rootOf();
    return root->running && (parent == nullptr || active);
}

void AnimationSequence::resetRun()
{
    active = false;
    index = 0;
    for (auto& s : steps) {
        s.done = false;
        s.elapsed = 0.0f;
        if (s.type == Step::Type::Nested) s.nested->resetRun();
    }
}

// ---------------------------------------------------------------------------
// Root control
// ---------------------------------------------------------------------------

bool AnimationSequence::start()
{
    if (running) stopRoot();   // started again: from the top (no callback for the old run)

    std::vector<std::pair<void*, std::string>> keys;
    bool dead = false;
    collectKeys(keys, dead);
    if (dead) {
        PyErr_SetString(PyExc_RuntimeError,
            "cannot start: the target of one of its steps no longer exists");
        return false;
    }

    resetRun();
    running = true;
    ++generation;
    // Claims every (target, property): running animations on them are replaced, an older
    // chain or group holding any of them stops. Then the engine holds this one.
    AnimationManager::getInstance().startSequence(shared_from_this(), keys);
    pin.sync(true, serial_number);

    Ctx c{this, generation, true};
    Adv r = begin(c);
    // Steps that take no time (callables, zero durations) run now, not at the next frame.
    if (r == Adv::Running) {
        float left = 0.0f;
        r = advance(c, 0.0f, left);
    }
    if (r == Adv::Done && alive(c)) finishRoot(c);
    return !c.raised;
}

void AnimationSequence::stop()
{
    stopRoot();
}

bool AnimationSequence::complete()
{
    if (!running) return true;
    Ctx c{this, generation, true};
    c.completing = true;
    float left = 0.0f;
    // Infinite time: every remaining step of this pass runs to its end, in order
    // (animations jump to their end value, callables are called); a loop ends.
    Adv r = advance(c, std::numeric_limits<float>::infinity(), left);
    if (r == Adv::Done && alive(c)) finishRoot(c);
    return !c.raised;
}

void AnimationSequence::frameUpdate(float dt)
{
    if (!running) return;
    Ctx c{this, generation, false};
    float left = 0.0f;
    Adv r = advance(c, dt, left);
    if (r == Adv::Done && alive(c)) finishRoot(c);
}

void AnimationSequence::stopRoot()
{
    if (!running) return;
    running = false;
    ++generation;
    AnimationManager::getInstance().releaseClaims(this);
    pin.release();   // last: may drop the wrapper, which may run Python
}

void AnimationSequence::finishRoot(Ctx& c)
{
    running = false;
    active = false;
    ++generation;
    AnimationManager::getInstance().releaseClaims(this);
    pin.release();
    if (!callback.get() || McRFPy_API::exitPending()) return;
    PyOwned hold(callback.get());   // the callback may restart or clear this sequence
    PyObject* result = PyObject_CallNoArgs(hold.get());
    if (result) {
        Py_DECREF(result);
    } else if (c.propagate) {
        c.raised = true;
    } else {
        mcrf::print_callback_error(kind == Kind::Chain ? "AnimationChain" : "AnimationGroup");
    }
}

// ---------------------------------------------------------------------------
// Stepping
// ---------------------------------------------------------------------------

AnimationSequence::Adv AnimationSequence::afterPython(Ctx& c, PyObject* result, const char* what)
{
    if (!result) {
        if (c.propagate) {
            // Raised to the caller of start()/complete(): stop this run first, keeping the error.
            PyObject* exc = PyErr_GetRaisedException();
            if (alive(c)) c.root->stopRoot();
            PyErr_SetRaisedException(exc);
            c.raised = true;
        } else {
            mcrf::print_callback_error(what);   // #569
            if (alive(c)) c.root->stopRoot();
        }
        return Adv::Aborted;
    }
    Py_DECREF(result);
    if (!alive(c)) return Adv::Aborted;   // the call stopped or restarted the run
    if (McRFPy_API::exitPending()) {       // #557: the frame is unwinding to exit
        c.root->stopRoot();
        return Adv::Aborted;
    }
    return Adv::Running;
}

AnimationSequence::Adv AnimationSequence::begin(Ctx& c)
{
    active = true;
    if (kind == Kind::Chain) {
        index = 0;
        return beginStep(c, steps[0]);
    }
    for (auto& s : steps) s.done = false;
    for (auto& s : steps) {
        if (beginStep(c, s) == Adv::Aborted) return Adv::Aborted;
    }
    return Adv::Running;
}

AnimationSequence::Adv AnimationSequence::beginStep(Ctx& c, Step& s)
{
    s.elapsed = 0.0f;
    s.done = false;
    switch (s.type) {
        case Step::Type::Animate:
            if (s.target.expired()) {   // as a plain animation whose target is gone: it ends
                c.root->stopRoot();
                return Adv::Aborted;
            }
            s.starter(*s.anim);         // takes its start value now, as animate() does
            return Adv::Running;
        case Step::Type::Delay:
            return Adv::Running;
        case Step::Type::Call: {
            if (!s.callable.get()) return Adv::Running;   // cleared by the GC (#468)
            if (McRFPy_API::exitPending()) {
                c.root->stopRoot();
                return Adv::Aborted;
            }
            PyOwned hold(s.callable.get());
            PyObject* result = PyObject_CallNoArgs(hold.get());   // afterPython() releases it
            return afterPython(c, result,
                               kind == Kind::Chain ? "AnimationChain step" : "AnimationGroup step");
        }
        case Step::Type::Nested:
            return s.nested->begin(c);
    }
    return Adv::Running;
}

AnimationSequence::Adv AnimationSequence::advanceStep(Ctx& c, Step& s, float dt, float& leftover)
{
    switch (s.type) {
        case Step::Type::Animate:
        case Step::Type::Delay: {
            if (s.type == Step::Type::Animate && s.target.expired()) {
                c.root->stopRoot();
                return Adv::Aborted;
            }
            const float remaining = s.duration - s.elapsed;
            if (dt >= remaining) {
                if (s.anim) s.anim->complete();   // its end value, through its easing
                s.elapsed = s.duration;
                leftover = dt - remaining;
                return Adv::Done;
            }
            s.elapsed += dt;
            if (s.anim) s.anim->update(dt);
            return Adv::Running;
        }
        case Step::Type::Call:
            leftover = dt;   // called when it began; takes no time
            return Adv::Done;
        case Step::Type::Nested:
            return s.nested->advance(c, dt, leftover);
    }
    return Adv::Running;
}

AnimationSequence::Adv AnimationSequence::finishSelf(Ctx& c)
{
    active = false;
    if (!callback.get()) return Adv::Running;
    if (McRFPy_API::exitPending()) {
        c.root->stopRoot();
        return Adv::Aborted;
    }
    PyOwned hold(callback.get());
    PyObject* result = PyObject_CallNoArgs(hold.get());   // afterPython() releases it
    return afterPython(c, result, kind == Kind::Chain ? "AnimationChain" : "AnimationGroup");
}

AnimationSequence::Adv AnimationSequence::advance(Ctx& c, float dt, float& leftover)
{
    if (kind == Kind::Chain) {
        while (true) {
            float left = 0.0f;
            Adv r = advanceStep(c, steps[index], dt, left);
            if (r != Adv::Done) return r;
            dt = left;
            if (++index >= steps.size()) {
                if (loop && !c.completing) {
                    index = 0;   // a positive cycle time (checked at construction) ends this loop
                } else {
                    if (parent) {
                        if (finishSelf(c) == Adv::Aborted) return Adv::Aborted;
                    } else {
                        active = false;
                    }
                    leftover = dt;
                    return Adv::Done;
                }
            }
            if (beginStep(c, steps[index]) == Adv::Aborted) return Adv::Aborted;
        }
    }

    // Group: every unfinished member gets the whole time; the group ends with the last of
    // them, so what is left over is the smallest leftover of those that ended now.
    while (true) {
        bool anyRunning = false;
        float minLeft = dt;
        for (auto& s : steps) {
            if (s.done) continue;
            float left = 0.0f;
            Adv r = advanceStep(c, s, dt, left);
            if (r == Adv::Aborted) return r;
            if (r == Adv::Running) {
                anyRunning = true;
            } else {
                s.done = true;
                minLeft = std::min(minLeft, left);
            }
        }
        if (anyRunning) return Adv::Running;
        dt = minLeft;
        if (loop && !c.completing) {
            if (begin(c) == Adv::Aborted) return Adv::Aborted;
            continue;
        }
        if (parent) {
            if (finishSelf(c) == Adv::Aborted) return Adv::Aborted;
        } else {
            active = false;
        }
        leftover = dt;
        return Adv::Done;
    }
}

// ---------------------------------------------------------------------------
// GC (#441, #468)
// ---------------------------------------------------------------------------

int AnimationSequence::visitPython(visitproc visit, void* arg) const
{
    if (callback.get()) Py_VISIT(callback.get());
    for (const auto& s : steps) {
        if (s.type == Step::Type::Call && s.callable.get()) Py_VISIT(s.callable.get());
        // A nested sequence another owner (its own wrapper) shares reports nothing here.
        if (s.type == Step::Type::Nested && mcrf::owns_exclusively(s.nested.use_count(), 0)) {
            int r = s.nested->visitPython(visit, arg);
            if (r) return r;
        }
    }
    return 0;
}

void AnimationSequence::clearPython()
{
    callback.reset();
    for (auto& s : steps) {
        if (s.type == Step::Type::Call) s.callable.reset();
        if (s.type == Step::Type::Nested && mcrf::owns_exclusively(s.nested.use_count(), 0))
            s.nested->clearPython();
    }
}
