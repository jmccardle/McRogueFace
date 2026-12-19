"""#613 follow-up: keys the developer console owns are not "held" for the game.

mcrfpy.keyboard[key] / .pressed report the keys held per the key events the GAME was given.
The held set used to be updated before the developer tools filtered the event, so a key
typed into the console read as held, and a key whose release the console swallowed stayed
held for good. "Has the keyboard" is "holds the engine overlay's focus" since the console became
native (#730): opening it focuses its input line. Now:
  * a key pressed while the console has the keyboard is not held (and on_key never saw it);
  * nothing is held while the console has the keyboard;
  * the held set is cleared when the console takes the keyboard, so a key held across the
    opening is not held while the console has it (its release is still the game's, #730);
  * the dev hotkeys themselves are never held for the game;
  * #549 is unchanged: a second press of a held key is REPEATED, and holding the console
    key does not re-toggle the console.

The developer tools are enabled by default only with a window (#730, D1), so the scenarios run
in a windowed child (a display is needed, as for the rest of the suite); the timeout is only a
hang detector.
"""
import json
import os
import subprocess
import sys
import tempfile

DETECTOR_TIMEOUT = 30 * float(os.environ.get("MCRF_TIMEOUT_MULTIPLIER", "1"))
failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


CHILD = r'''
import json, sys
import mcrfpy
from mcrfpy import automation
K = mcrfpy.Key
kb = mcrfpy.keyboard
seen = []
scene = mcrfpy.Scene("child")
scene.on_key = lambda k, s: seen.append([k.name, s.name])
mcrfpy.current_scene = scene
r = {}

def held():
    return sorted(k.name for k in kb.pressed)

def go(timer, runtime):
    timer.stop()
    # 1. typed into the open console: not held, not seen
    automation.keyDown("`"); automation.keyUp("`")          # open
    del seen[:]
    automation.keyDown("w")
    r["in_console_w"] = [kb[K.W], held(), list(seen)]
    automation.keyUp("w")
    automation.keyDown("`"); automation.keyUp("`")          # close
    # 2. held by the game, console opens, released, console closes: not stuck
    del seen[:]
    automation.keyDown("w")
    r["game_w"] = [kb[K.W], held(), list(seen)]
    automation.keyDown("`"); automation.keyUp("`")          # open
    r["w_while_open"] = [kb[K.W], held()]
    automation.keyUp("w")                                   # the game's release (#730)
    automation.keyDown("`"); automation.keyUp("`")          # close
    r["w_after_close"] = [kb[K.W], held()]
    # 3. held across open+close with no release: cleared when the console took the keyboard;
    #    the next auto-repeat (the key is still down) is REPEATED and holds it again
    automation.keyDown("d")
    automation.keyDown("`"); automation.keyUp("`")
    automation.keyDown("`"); automation.keyUp("`")
    r["d_after_console"] = [kb[K.D], held()]
    del seen[:]
    automation.keyDown("d")
    r["d_repeat"] = [kb[K.D], list(seen)]
    automation.keyUp("d")
    r["d_released"] = [kb[K.D], held()]
    # 4. #549 outside the console: PRESSED, REPEATED, RELEASED
    del seen[:]
    automation.keyDown("a"); automation.keyDown("a"); automation.keyUp("a")
    r["a_549"] = list(seen)
    # 5. the console hotkey held down: never held for the game, a repeat does not re-toggle
    automation.keyDown("`")                                  # opens
    automation.keyDown("`")                                  # auto-repeat: still open
    r["grave_held"] = [kb[K.GRAVE], held()]
    automation.keyUp("`")
    del seen[:]
    automation.keyDown("b"); automation.keyUp("b")           # console still open: swallowed
    r["b_console_still_open"] = list(seen)
    print("RESULT " + json.dumps(r), flush=True)
    sys.exit(0)

mcrfpy.Timer("go", go, 50)
'''

with tempfile.TemporaryDirectory(prefix="mcrf613_", dir=os.getcwd()) as tmp:
    path = os.path.join(tmp, "child.py")
    with open(path, "w") as fh:
        fh.write(CHILD)
    try:
        p = subprocess.run([sys.executable, "--exec", path], capture_output=True, text=True,
                           timeout=DETECTOR_TIMEOUT, cwd=tmp, stdin=subprocess.DEVNULL)
    except subprocess.TimeoutExpired:
        print("FAIL: windowed child hung")
        sys.exit(1)

lines = [ln for ln in p.stdout.splitlines() if ln.startswith("RESULT ")]
if p.returncode != 0 or not lines:
    print("FAIL: windowed child rc=%d\n%s\n%s" % (p.returncode, p.stdout[-1500:], p.stderr[-1500:]))
    sys.exit(1)
r = json.loads(lines[0][len("RESULT "):])
print(r)

check(r["in_console_w"] == [False, [], []], "key typed into the console: not held, not seen: %r" % r["in_console_w"])
check(r["game_w"] == [True, ["W"], [["W", "PRESSED"]]], "key pressed for the game: held: %r" % r["game_w"])
check(r["w_while_open"] == [False, []], "nothing is held while the console has the keyboard: %r" % r["w_while_open"])
check(r["w_after_close"] == [False, []], "released while the console had the keyboard: not stuck held: %r" % r["w_after_close"])
check(r["d_after_console"] == [False, []], "held across open+close: cleared when the console took it: %r"
      % r["d_after_console"])
check(r["d_repeat"] == [True, [["D", "REPEATED"]]], "#549: the next auto-repeat is REPEATED, held again: %r"
      % r["d_repeat"])
check(r["d_released"] == [False, []], "then released: %r" % r["d_released"])
check(r["a_549"] == [["A", "PRESSED"], ["A", "REPEATED"], ["A", "RELEASED"]], "#549 sequence: %r" % r["a_549"])
check(r["grave_held"] == [False, []], "the console hotkey is never held for the game: %r" % r["grave_held"])
check(r["b_console_still_open"] == [], "a repeat of the console key did not close it: %r" % r["b_console_still_open"])

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
