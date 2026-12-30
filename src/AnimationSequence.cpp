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

void AnimationSequence::finalize()
{
    cycle = 0.0;
    pythonFree = true;
    for (const auto& s : steps) {
        double d = 0.0;
        switch (s.type) {
            case Step::Type::Animate:
            case Step::Type::Delay:  d = s.duration; break;
            case Step::Type::Call:   d = 0.0; pythonFree = false; break;
            case Step::Type::Nested:
                d = s.nested->cycle;
                if (!s.nested->pythonFree || s.nested->callback.get()) pythonFree = false;
                break;
        }
        cycle = (kind == Kind::Chain) ? cycle + d : std::max(cycle, d);
    }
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

void AnimationSequence::applyHold(double seconds)
{
    if (holdSet) return;
    hold = seconds;
    holdSet = true;
    for (auto& s : steps) {
        if (s.type == Step::Type::Animate && !s.holdSet) {
            s.anim->setHold(seconds);
            s.holdSet = true;
        } else if (s.type == Step::Type::Nested) {
            s.nested->applyHold(seconds);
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
        s.elapsed = 0.0;
        s.claimed = false;
        s.cancelled = false;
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
    // The engine holds this one. Nothing is claimed here: each step claims its (target,
    // property) when it begins and releases it when it ends (#800).
    AnimationManager::getInstance().listSequence(shared_from_this());
    pin.sync(true, serial_number);

    Ctx c{this, generation, true};
    Adv r;
    {
        RunScope scope(runDepth);
        r = begin(c);
        // Steps that take no time (callables, zero durations) run now, not at the next frame.
        if (r == Adv::Running) {
            double left = 0.0;
            r = advance(c, 0.0, left);
        }
    }
    if (r == Adv::Done && alive(c)) finishRoot(c);
    AnimationManager::getInstance().endInstant();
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
    double left = 0.0;
    // Infinite time: every remaining step of this pass runs to its end, in order
    // (animations jump to their end value, callables are called); a loop ends.
    Adv r;
    {
        RunScope scope(runDepth);
        r = advance(c, std::numeric_limits<double>::infinity(), left);
    }
    if (r == Adv::Done && alive(c)) finishRoot(c);
    AnimationManager::getInstance().endInstant();
    return !c.raised;
}

void AnimationSequence::frameUpdate(double dt)
{
    if (!running) return;
    Ctx c{this, generation, false};
    double left = 0.0;
    Adv r;
    {
        RunScope scope(runDepth);
        r = advance(c, dt, left);
    }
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
    s.elapsed = 0.0;
    s.done = false;
    switch (s.type) {
        case Step::Type::Animate: {
            auto t = s.target.lock();
            if (!t) {                   // as a plain animation whose target is gone: it ends
                c.root->stopRoot();
                return Adv::Aborted;
            }
            // #800: claims the property for this step only, as animate() with REPLACE would:
            // an animation on it is replaced, another chain or group step holding it cancelled.
            // A queued animation that took the property from a step in this same instant is
            // next in line: this step yields, cancelled from the start (its time still runs).
            s.cancelled = false;
            if (!AnimationManager::getInstance().claimStep(c.root->shared_from_this(), this,
                                                           static_cast<size_t>(&s - steps.data()),
                                                           t.get(), s.property)) {
                s.cancelled = true;
                return Adv::Running;
            }
            s.claimed = true;
            s.starter(*s.anim);         // takes its start value now, as animate() does
            // #742/#811: an int step's ends were checked when the step was built; the value it
            // starts from may have changed since (a sprite_index now None, a delta end now out
            // of range): checked again, as a queued animation is (#802).
            if (!s.anim->checkIntEnds()) {
                return afterPython(c, nullptr,
                                   kind == Kind::Chain ? "AnimationChain step" : "AnimationGroup step");
            }
            s.anim->begin();   // #803: a zero-duration step writes now (steps have no callback)
            return Adv::Running;
        }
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

AnimationSequence::Adv AnimationSequence::advanceStep(Ctx& c, Step& s, double dt, double& leftover)
{
    switch (s.type) {
        case Step::Type::Animate:
        case Step::Type::Delay: {
            // A cancelled step (#800) writes nothing more: it only runs out its time.
            const bool writes = s.type == Step::Type::Animate && !s.cancelled;
            if (writes && s.target.expired()) {
                c.root->stopRoot();
                return Adv::Aborted;
            }
            const double remaining = s.duration - s.elapsed;
            if (dt >= remaining) {
                if (writes) s.anim->complete();   // its end value, through its easing
                s.elapsed = s.duration;
                if (s.type == Step::Type::Animate) {
                    // #803: an animation queued on the property may take it, run its callback and
                    // be done, all in here.
                    const bool wasPending = McRFPy_API::exitPending();
                    releaseStep(s);
                    if (!alive(c)) return Adv::Aborted;   // that callback stopped this run
                    if (!wasPending && McRFPy_API::exitPending()) {
                        // It raised (#569): the frame is unwinding, but this sequence did not
                        // fail. If the run goes on, the next frame goes on from the end of
                        // this step, which has nothing left to write.
                        s.cancelled = true;
                        return Adv::Running;
                    }
                }
                leftover = dt - remaining;
                return Adv::Done;
            }
            s.elapsed += dt;
            if (writes) s.anim->update(static_cast<float>(dt));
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

void AnimationSequence::releaseStep(Step& s)
{
    if (!s.claimed) return;
    if (auto t = s.target.lock())
        AnimationManager::getInstance().releaseStep(this, static_cast<size_t>(&s - steps.data()),
                                                    t.get(), s.property);
    s.claimed = false;   // a gone target's entry goes when the root stops (releaseClaims)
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

// At the start of a new pass of a loop: skip whole passes when nothing in them calls
// Python (they would only repeat the same values), and stop when a pass made no progress
// (dt did not shrink: only for a pass far shorter than the precision of dt). Returns false
// when the rest of dt is dropped.
bool AnimationSequence::newPass(double& dt, double& passStart) const
{
    if (pythonFree && cycle > 0.0 && dt >= cycle) dt = std::fmod(dt, cycle);
    if (!(dt < passStart)) return false;
    passStart = dt;
    return true;
}

AnimationSequence::Adv AnimationSequence::advance(Ctx& c, double dt, double& leftover)
{
    double passStart = std::numeric_limits<double>::infinity();
    if (kind == Kind::Chain) {
        while (true) {
            double left = 0.0;
            Adv r = advanceStep(c, steps[index], dt, left);
            if (r != Adv::Done) return r;
            dt = left;
            if (++index >= steps.size()) {
                if (loop && !c.completing) {
                    index = 0;
                    if (!newPass(dt, passStart)) {
                        if (beginStep(c, steps[0]) == Adv::Aborted) return Adv::Aborted;
                        return Adv::Running;
                    }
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
        double minLeft = dt;
        for (auto& s : steps) {
            if (s.done) continue;
            double left = 0.0;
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
            const bool progress = newPass(dt, passStart);
            if (begin(c) == Adv::Aborted) return Adv::Aborted;
            if (!progress) return Adv::Running;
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
