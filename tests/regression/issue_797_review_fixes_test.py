"""#797 review fixes: AnimationChain / AnimationGroup.

1. A wide step() over a looping chain of tiny steps returns, at the right place
   (it used to spin forever: float leftover never shrank).
2. start() / complete() from inside the sequence's own run raise RuntimeError
   (complete() from a group's callable left members unbegun: x stayed 0).
3. A group refuses the same (target, property) twice (both wrote, the last won).
4. The #569 note's article follows the type name ("an AnimationChain step").
"""
import sys

import mcrfpy

failures = []


def check(cond, what):
    if not cond:
        failures.append(what)
        print("FAIL:", what)


scene = mcrfpy.Scene("r797")
mcrfpy.current_scene = scene
f = mcrfpy.Frame(pos=(0, 0), size=(10, 10))
scene.children.append(f)

# 1. 5000 s over a loop of two 1/8192 s steps (exact binary fractions: the end is known).
q = 1.0 / 8192
loop = mcrfpy.AnimationChain((f, "x", 100.0, q), (f, "x", 0.0, q), loop=True).start()
mcrfpy.step(5000.0)                  # a whole number of passes (step()'s dt is a float:
mcrfpy.step(q / 2)                   # the half step goes separately)
check(abs(f.x - 50.0) < 1e-3, "after a wide step the loop is half way up its first step (x=%r)" % f.x)
check(loop.running, "the loop still runs")
loop.stop()

# A loop with a callable cannot skip passes, but still ends (each pass runs once per its time).
calls = []
loop = mcrfpy.AnimationChain(lambda: calls.append(1), (f, "y", 10.0, 0.25), loop=True).start()
mcrfpy.step(10.0)
check(len(calls) == 41, "a callable in a loop runs once per pass (got %d)" % len(calls))
loop.stop()

# A nested group inside a looping chain skips whole passes too.
g2 = mcrfpy.Frame(pos=(0, 0), size=(10, 10))
scene.children.append(g2)
loop = mcrfpy.AnimationChain(mcrfpy.AnimationGroup((g2, "x", 64.0, q)), (g2, "x", 0.0, q),
                             loop=True).start()
mcrfpy.step(4000.0)
mcrfpy.step(q / 4)
check(abs(g2.x - 16.0) < 1e-3, "a nested group in a wide-stepped loop (x=%r)" % g2.x)
loop.stop()

# 2. complete() / start() of a sequence from inside its own run.
f.x = 0
errors = []
g = None


def cc():
    try:
        g.complete()
    except RuntimeError as e:
        errors.append(str(e))


done = []
g = mcrfpy.AnimationGroup(cc, (f, "x", 77.0, 1.0), callback=lambda: done.append(1))
g.start()
check(len(errors) == 1 and "inside" in errors[0], "complete() from its own step raises: %r" % errors)
mcrfpy.step(1.0)
check(f.x == 77.0 and done == [1], "the group still runs to its end (x=%r, done=%r)" % (f.x, done))


def restart():
    try:
        chain.start()
    except RuntimeError as e:
        errors.append(str(e))


errors.clear()
chain = mcrfpy.AnimationChain((f, "x", 10.0, 0.25), restart, (f, "x", 20.0, 0.25)).start()
mcrfpy.step(0.5)
check(len(errors) == 1, "start() from its own step raises: %r" % errors)
check(f.x == 20.0 and not chain.running, "the chain carried on to its end (x=%r)" % f.x)

stopped = mcrfpy.AnimationChain((f, "x", 30.0, 0.25), lambda: stopped.stop(), (f, "x", 99.0, 0.25))
stopped.start()
mcrfpy.step(0.5)
check(not stopped.running and f.x == 30.0, "stop() from its own step is allowed (x=%r)" % f.x)

# Restarting from the outermost callback (after the run) stays allowed.
runs = []
again = mcrfpy.AnimationChain((f, "x", 1.0, 0.25),
                              callback=lambda: (runs.append(1), len(runs) < 2 and again.start()))
again.start()
mcrfpy.step(0.25)
mcrfpy.step(0.25)
check(runs == [1, 1], "start() from the end callback restarts: %r" % runs)

# 3. The same (target, property) twice in a group.
for build, what in (
        (lambda: mcrfpy.AnimationGroup((f, "x", 1.0, 0.5), (f, "y", 1.0, 0.5), (f, "x", 2.0, 0.5)),
         "a group with x twice"),
        (lambda: mcrfpy.AnimationGroup((f, "x", 1.0, 0.5),
                                       mcrfpy.AnimationChain(mcrfpy.delay(1), (f, "x", 2.0, 0.5))),
         "a group with x in a member and in a nested chain")):
    try:
        build()
        check(False, what + " was accepted")
    except ValueError as e:
        check("1" in str(e) and ("3" in str(e) or "2" in str(e)), "%s: %s" % (what, e))
mcrfpy.AnimationChain((f, "x", 1.0, 0.5), (f, "x", 2.0, 0.5))   # sequential: fine
mcrfpy.AnimationGroup((f, "x", 1.0, 0.5), (g2, "x", 2.0, 0.5))  # other target: fine

# 4. The note.
def boom():
    raise KeyError("boom")


mcrfpy.AnimationChain((f, "x", 1.0, 0.25), boom).start()
try:
    mcrfpy.step(0.5)
    check(False, "the raise was not re-raised")
except KeyError as e:
    notes = getattr(e, "__notes__", [])
    check(any(n.startswith("raised in an AnimationChain step") for n in notes), "note: %r" % notes)

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
