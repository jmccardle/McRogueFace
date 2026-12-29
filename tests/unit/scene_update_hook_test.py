"""#823: Scene.update(dt) is a documented base method; subclasses' is called once per frame."""
import mcrfpy, sys

assert "update" in dir(mcrfpy.Scene), "Scene.update missing"
doc = mcrfpy.Scene.update.__doc__
assert doc and "dt" in doc and "float" in doc, doc

calls = []

class Counting(mcrfpy.Scene):
    def update(self, dt):
        calls.append(dt)

class NoOverride(mcrfpy.Scene):
    pass

class Raising(mcrfpy.Scene):
    def update(self, dt):
        raise ValueError("boom")

# subclass update: once per step(), with the step's dt in seconds
c = Counting("c")
c.activate()
mcrfpy.step(0.25)
mcrfpy.step(0.5)
assert calls == [0.25, 0.5], calls  # exact in float32

# the base no-op is never called: no Python-level update call is seen by the profiler
events = []
def prof(frame, event, arg):
    if event in ("call", "c_call") and getattr(arg, "__name__", frame.f_code.co_name) == "update":
        events.append(event)
n = NoOverride("n"); n.activate()
b = mcrfpy.Scene("b"); b.activate()
sys.setprofile(prof)
mcrfpy.step(0.1)
n.activate(); mcrfpy.step(0.1)
sys.setprofile(None)
assert events == [], events
# the base method itself works if called by hand, and checks its argument
b.update(0.1)
try:
    b.update()
    raise AssertionError("update() without dt must raise")
except TypeError:
    pass

# an instance attribute named update on a subclass still counts
got = []
n.update = lambda dt: got.append(dt)
n.activate(); mcrfpy.step(0.2)
assert len(got) == 1 and abs(got[0] - 0.2) < 1e-6, got

# a raising update is re-raised from step() (#569)
r = Raising("r"); r.activate()
try:
    mcrfpy.step(0.1)
    raise AssertionError("step() should re-raise")
except ValueError as e:
    assert str(e) == "boom"
print("PASS")
sys.exit(0)
