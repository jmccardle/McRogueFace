"""#730 (native console): the developer tools' native state, read through _mcrf_testhooks.

console_state() reports plain data (never a wrapper): the log's text and the bytes of the last
run (SGR included), the input line, the block, the prompt, the history, the font size, the
title-bar buttons' rects and how many live Python wrappers the tools' parts have (always 0).
Runs headless with set_dev_console(True); input through automation inside a Timer callback.
"""
import sys

import _mcrf_testhooks as hooks
import mcrfpy
from mcrfpy import automation

errors = []


def check(cond, msg):
    print(("  ok: " if cond else "  FAIL: ") + msg)
    if not cond:
        errors.append(msg)


def st():
    return hooks.console_state()


def con():
    return hooks.console_state()["console"]


def tap(name):
    automation.keyDown(name)
    automation.keyUp(name)


def grave():
    tap("`")


def click_rect(rect, dx=0.5, dy=0.5):
    x, y, w, h = rect
    automation.click((x + w * dx, y + h * dy))


scene = mcrfpy.Scene("t730_native")
mcrfpy.current_scene = scene
mcrfpy.set_dev_console(True)
check(st()["console"] is None, "nothing is built before the console is first opened")
timers_before = len(mcrfpy.timers)
results = {}


def scenario(timer, runtime):
    timer.stop()
    grave()
    c = con()
    check(c["visible"] and c["focused"] and c["focus"] == "input", f"the hotkey opens it, input focused: {c['focus']}")
    check(c["log"].startswith("McRogueFace ") and "Python 3." in c["log"].splitlines()[0],
          f"one banner line: {c['log'].splitlines()[:1]}")
    check(c["title"] == f"Console {st()['font_size']}px", f"the size is in the title: {c['title']}")
    check(st()["wrappers"] == 0, "no part has a Python wrapper")
    # ---- echo, coloured traceback ----------------------------------------------------------
    automation.typewrite("1/0\n")
    c = con()
    check(">>> 1/0" in c["log"], "the line is echoed after the prompt")
    check("\x1b[33m>>> 1/0" in c["last_run"], "the echo is ANSI yellow")
    check("\x1b[" in c["last_run"].split("1/0", 1)[1], "the traceback carries SGR (coloured)")
    lines = c["log"].splitlines()
    tb = lines.index("Traceback (most recent call last):")
    check('File "<console>"' in lines[tb + 1], f"the first frame is the user's code: {lines[tb + 1]!r}")
    # ---- stderr red -----------------------------------------------------------------------------
    automation.typewrite("import sys; _ = sys.stderr.write('oops\\n')\n")
    check("\x1b[31moops\n" in con()["last_run"], f"stderr without its own colours is red: {con()['last_run']!r}")
    # ---- the block ---------------------------------------------------------------------------
    automation.typewrite("if True:\n")
    c = con()
    check(c["prompt"] == "... " and c["block"] == ["if True:"], f"an incomplete statement: {c['prompt']!r} {c['block']}")
    automation.typewrite("    zz = 3\n")
    automation.typewrite("\n")
    c = con()
    check(c["prompt"] == ">>> " and c["block"] == [], "an empty line ends the block")
    check("... " in c["log"], "block lines are echoed after '... '")
    # ---- Tab, Ctrl+C --------------------------------------------------------------------------
    tap("tab")
    check(con()["input"] == "    ", f"Tab inserts four spaces: {con()['input']!r}")
    automation.typewrite("abc")
    automation.hotkey("ctrl", "c")
    c = con()
    check(c["input"] == "" and "    abc^C" in c["log"], f"Ctrl+C with nothing selected clears the line: {c['input']!r}")
    automation.typewrite("if True:\n")
    automation.hotkey("ctrl", "c")
    check(con()["block"] == [] and con()["prompt"] == ">>> ", "and the block")
    # ---- history -----------------------------------------------------------------------------
    hist = con()["history"]
    check(hist[-1] == "if True:" and "1/0" in hist and "" not in hist, f"history: {hist}")
    # ---- PageUp / PageDown scroll the log; running a command jumps to the bottom -------------
    automation.typewrite("for i in range(200): print(i)\n")
    automation.typewrite("\n")
    tap("pageup")
    check(con()["log_scroll"] > 0, f"PageUp scrolls the log back: {con()['log_scroll']}")
    automation.typewrite("1\n")
    check(con()["log_scroll"] == 0, "running a command jumps to the bottom")
    # ---- a click on the log focuses it; typing goes to the input line -------------------------
    click_rect(con()["log_rect"], 0.5, 0.3)
    check(con()["focus"] == "log", f"a click on the log focuses it: {con()['focus']}")
    automation.typewrite("k")
    c = con()
    check(c["input"] == "k" and c["focus"] == "input", f"text typed at the log goes to the input: {c['input']!r} {c['focus']}")
    automation.hotkey("ctrl", "c")
    # ---- font size buttons --------------------------------------------------------------------
    size0 = st()["font_size"]
    b = st()["buttons"]
    click_rect(b["\u2295"])
    check(st()["font_size"] == size0 + 2 and con()["title"] == f"Console {size0 + 2}px",
          f"the larger button: {st()['font_size']} {con()['title']}")
    check(con()["focus"] == "input", "a title-bar button leaves the focus in the input")
    click_rect(st()["buttons"]["\u2296"])
    click_rect(st()["buttons"]["\u2296"])
    check(st()["font_size"] == size0 - 2, "the smaller button")
    for _ in range(20):
        click_rect(st()["buttons"]["\u2296"])
    check(st()["font_size"] == 8, f"clamped at 8: {st()['font_size']}")
    for _ in range(20):
        click_rect(st()["buttons"]["\u2295"])
    check(st()["font_size"] == 32, f"clamped at 32: {st()['font_size']}")
    # ---- colour toggle -------------------------------------------------------------------------
    click_rect(st()["buttons"]["\u25d0"])
    check(con()["colour"] is False, "the colour button turns the display plain")
    click_rect(st()["buttons"]["\u25d0"])
    check(con()["colour"] is True, "and back")
    # ---- clear ---------------------------------------------------------------------------------
    click_rect(st()["buttons"]["\u232b"])
    check(con()["log"].strip() == "", f"the clear button empties the log: {con()['log'][:60]!r}")
    # ---- N3: a widget fault goes to the log and stderr, never fails the run --------------------
    hooks.console_fault("input")
    check("forced fault" in con()["log"], "a fault of the input widget is shown in the log")
    hooks.console_fault("log")      # the log failing: stderr only
    # ---- Esc releases the focus; the close button hides, state kept --------------------------
    tap("escape")
    check(not con()["focused"] and con()["visible"] and not st()["owns_focus"], "Esc: unfocused, still open")
    automation.typewrite("1\n")     # reaches the game, not the console
    click_rect(st()["buttons"]["\u2715"])
    c = con()
    check(not c["visible"] and "forced fault" in c["log"], "the close button hides it; the log is kept")
    check(st()["ticking"] is False, "nothing ticks while every tool is hidden")
    grave()
    c = con()
    check(c["visible"] and c["focus"] == "input" and c["history"][-1] == "1", "reopened with its history")
    check(st()["wrappers"] == 0, "still no wrapper for any part")
    grave()
    results["done"] = True


mcrfpy.Timer("t730_native_go", scenario, 10)
for _ in range(10):
    mcrfpy.step(0.02)
    if results.get("done"):
        break
check(results.get("done"), "the scenario ran to the end")
check(len(mcrfpy.timers) == timers_before, "the tools made no Timer")

if errors:
    print(f"FAIL: {len(errors)} check(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
