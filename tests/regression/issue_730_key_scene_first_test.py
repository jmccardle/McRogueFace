"""Regression test for #730 (step 7): keys go to scene.on_key first, then the focused drawable.

Plan section 5, John's decision: scene.on_key ALWAYS runs first. A truthy return consumes the
key; None or False passes it to the scene's focused drawable's on_key, then to each of that
drawable's ancestors, until one returns something truthy. Only a truthy return consumes.

Also covered:
- the Scene subclass method on_key is "the scene" too, with the same return rule;
- a drawable subclass method on_key is a drawable handler like the property;
- an ancestor with no key handler is skipped, not a stop;
- each event routes on its own: a scene that consumes a PRESS does not hide the RELEASE;
- key repeat (#549) arrives as REPEATED at the focused drawable;
- a scene.on_key that changes the current scene stops the key (it belonged to the old scene);
- a handler that raised consumes the key (continue mode, review S4);
- with nothing focused, keys reach the scene only.
"""
import io
import sys
import mcrfpy
from mcrfpy import automation

K, S = mcrfpy.Key, mcrfpy.InputState
failures = []


def check(cond, msg):
    print(("ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


log = []


def handler(name, ret=None, action=None):
    def on_key(key, state):
        log.append((name, key, state))
        if action:
            action()
        return ret
    return on_key


def names():
    return [n for n, _, _ in log]


def press(k):
    automation.keyDown(k)


def release(k):
    automation.keyUp(k)


scene = mcrfpy.Scene("t730_key_first")
scene.activate()


def build(scene_ret=None, inner_ret=None, mid=True, mid_ret=None, outer_ret=None):
    """outer > mid > inner; inner focused."""
    while len(scene.children):
        scene.children.pop()
    log.clear()
    outer = mcrfpy.Frame(pos=(0, 0), size=(300, 300))
    m = mcrfpy.Frame(pos=(10, 10), size=(200, 200))
    inner = mcrfpy.Frame(pos=(10, 10), size=(50, 50))
    outer.on_key = handler("outer", outer_ret)
    if mid:
        m.on_key = handler("mid", mid_ret)
    inner.on_key = handler("inner", inner_ret)
    outer.children.append(m)
    m.children.append(inner)
    scene.children.append(outer)
    scene.on_key = handler("scene", scene_ret)
    inner.focus()
    return outer, m, inner


# --- the scene first ------------------------------------------------------------------------
build(scene_ret=True)
press("a")
check(names() == ["scene"], "a truthy scene.on_key consumes the key: %r" % names())

for falsy in (None, False, 0, ""):
    build(scene_ret=falsy)
    press("a")
    check(names() == ["scene", "inner", "mid", "outer"],
          "scene.on_key returning %r passes the key to the focus chain: %r" % (falsy, names()))

build(scene_ret=1)
press("a")
check(names() == ["scene"], "scene.on_key returning 1 (truthy, not a bool) consumes: %r" % names())

# --- bubbling up from the focused drawable ---------------------------------------------------
build(inner_ret=True)
press("a")
check(names() == ["scene", "inner"], "a truthy focused on_key stops the bubble: %r" % names())

build(mid_ret="yes")
press("a")
check(names() == ["scene", "inner", "mid"], "a truthy ancestor stops the bubble: %r" % names())

build(mid=False)
press("a")
check(names() == ["scene", "inner", "outer"], "an ancestor with no on_key is skipped: %r" % names())

build()
press("b")
check(log and log[-1][1] == K.B and log[-1][2] == S.PRESSED,
      "the focused chain gets (Key, InputState): %r" % (log[-1:],))

# Each event routes on its own: the scene consumes PRESSED only.
build()
scene.on_key = lambda key, state: log.append(("scene", key, state)) or state == S.PRESSED
press("c")
release("c")
check(names() == ["scene", "scene", "inner", "mid", "outer"],
      "a consumed PRESS does not hide its RELEASE from the focus chain: %r" % names())
check([s for n, _, s in log if n == "inner"] == [S.RELEASED], "inner saw only the release")

# Key repeat (#549): a second press of a held key is REPEATED at the focused drawable.
build()
press("d")
press("d")
release("d")
inner_states = [s for n, _, s in log if n == "inner"]
check(inner_states == [S.PRESSED, S.REPEATED, S.RELEASED],
      "the focused drawable sees PRESSED, REPEATED, RELEASED: %r" % inner_states)

# --- subclass methods ------------------------------------------------------------------------
class KeyFrame(mcrfpy.Frame):
    def __init__(self, tag, ret, **kw):
        super().__init__(**kw)
        self.tag, self.ret = tag, ret

    def on_key(self, key, state):
        log.append((self.tag, key, state))
        return self.ret


while len(scene.children):
    scene.children.pop()
log.clear()
parent = KeyFrame("sub-parent", True, pos=(0, 0), size=(100, 100))
child = KeyFrame("sub-child", None, pos=(0, 0), size=(10, 10))
parent.children.append(child)
scene.children.append(parent)
scene.on_key = handler("scene")
child.focus()
press("e")
check(names() == ["scene", "sub-child", "sub-parent"],
      "subclass on_key methods are handlers, with the same return rule: %r" % names())


class KeyScene(mcrfpy.Scene):
    def __init__(self, name, ret):
        super().__init__(name)
        self.ret = ret

    def on_key(self, key, state):
        log.append(("scene-method", key, state))
        return self.ret


for ret, expect in ((True, ["scene-method"]), (None, ["scene-method", "leaf"])):
    s2 = KeyScene("t730_key_first_sub_%s" % ret, ret)
    leaf = mcrfpy.Frame(pos=(0, 0), size=(10, 10))
    leaf.on_key = handler("leaf")
    s2.children.append(leaf)
    s2.activate()
    leaf.focus()
    log.clear()
    press("f")
    check(names() == expect, "a Scene subclass on_key returning %r: %r" % (ret, names()))
scene.activate()

# --- a scene.on_key that changes the scene stops the key -------------------------------------
other = mcrfpy.Scene("t730_key_first_other")
outer, m, inner = build()


def switch(key, state):
    log.append(("scene", key, state))
    other.activate()


scene.on_key = switch
press("g")
check(names() == ["scene"], "a scene.on_key that switched scenes stops the key: %r" % names())
check(mcrfpy.current_scene is other, "the switch happened")
scene.activate()

# --- no focus: the scene only ----------------------------------------------------------------
outer, m, inner = build()
inner.unfocus()
press("h")
check(names() == ["scene"], "with nothing focused only the scene sees keys: %r" % names())

# --- a raising handler consumes (continue mode) ----------------------------------------------
outer, m, inner = build()


def boom(key, state):
    log.append(("inner", key, state))
    raise RuntimeError("inner on_key failed")


inner.on_key = boom
mcrfpy.config.exit_on_exception = False
real_stderr, sys.stderr = sys.stderr, io.StringIO()
try:
    press("i")
finally:
    captured, sys.stderr = sys.stderr.getvalue(), real_stderr
    mcrfpy.config.exit_on_exception = True
check(names() == ["scene", "inner"], "a raising on_key consumes the key: %r" % names())
check("inner on_key failed" in captured, "the raise was reported on stderr")

build(scene_ret=None)
scene.on_key = lambda key, state: log.append(("scene", key, state)) or 1 / 0
mcrfpy.config.exit_on_exception = False
real_stderr, sys.stderr = sys.stderr, io.StringIO()
try:
    press("j")
finally:
    captured, sys.stderr = sys.stderr.getvalue(), real_stderr
    mcrfpy.config.exit_on_exception = True
check(names() == ["scene"], "a raising scene.on_key consumes the key: %r" % names())

if failures:
    print("FAIL: %d check(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
