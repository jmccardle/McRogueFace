#!/usr/bin/env python3
"""Real-browser key-input tests for the web build (#495, #496, #497, #503, #730, #815, #821).

Automates docs/web-key-test-sheet.md: Playwright presses real keys in headless
Chromium, SDL3's emscripten backend turns them into events, and a scene's
``on_key`` / ``on_text`` log is read back through ``run_python_string_with_output``.
Reuses the server and ccall helpers of run_wasm_tests.py.

Usage (same setup as run_wasm_tests.py, see tests/wasm/README.md):
    python run_wasm_key_tests.py [--build-dir DIR] [--url URL] [--headed] [-v]

Not automated (needs a real IME / OS keyboard; stays on the sheet): non-ASCII text, dead
keys and IME commits (sheet #6) -- CDP insertText never reaches SDL's keypress path --
browser shortcuts (#14), other layouts.

Exit code 0 = all passed, 1 = a test failed, 2 = harness/setup error.
"""
import argparse
import json
import sys
from pathlib import Path

from run_wasm_tests import (DEFAULT_BUILD_DIR, RUNTIME_READY_INIT_SCRIPT, _Server, _free_port, rp,
                            wait_runtime_ready)

SETUP = r'''
import json, mcrfpy
_s = mcrfpy.Scene("keytest"); _s.activate()
_log = []
def _on_key(k, a):
    kb = mcrfpy.keyboard
    _log.append(["key", k.name, a.name, kb.shift, kb.ctrl, kb.alt, kb.system])
def _on_text(t):
    _log.append(["text", t])
_s.on_key = _on_key
_s.on_text = _on_text
'''


def log(page):
    """Let the frame loop deliver queued events, then return and clear the log."""
    page.wait_for_timeout(150)
    out = rp(page, "print(json.dumps(_log)); _log.clear()").strip()
    return json.loads(out.splitlines()[-1])


def keys(entries):
    return [(e[1], e[2]) for e in entries if e[0] == "key"]


def nontext(entries):
    """Key and focus entries, a key's modifiers dropped."""
    return [e[:3] for e in entries if e[0] != "text"]


def texts(entries):
    return [e[1] for e in entries if e[0] == "text"]


def t_text_between_press_and_release(page):
    page.keyboard.press("a")
    ev = log(page)
    kinds = [e[0] for e in ev]
    ok = (texts(ev) == ["a"] and keys(ev) == [("A", "PRESSED"), ("A", "RELEASED")]
          and kinds.index("text") > kinds.index("key"))
    return ok, f"{ev}"


def t_shift_text_and_modifier(page):
    page.keyboard.press("Shift+A")
    ev = log(page)
    a_events = [e for e in ev if e[0] == "key" and e[1] == "A"]
    ok = (texts(ev) == ["A"] and a_events and all(e[3] for e in a_events))
    return ok, f"{ev}"


def t_shift_digit(page):
    page.keyboard.press("Shift+Digit1")
    ev = log(page)
    return texts(ev) == ["!"], f"{ev}"


def t_control_keys_make_no_text(page):
    for k in ("Enter", "Tab", "Backspace", "Escape", "Delete"):
        page.keyboard.press(k)
    ev = log(page)
    return (not texts(ev) and len(keys(ev)) == 10), f"{ev}"


def t_modifiers_follow_event(page):
    result = []
    for mod, idx in (("Control", 4), ("Alt", 5), ("Shift", 3)):
        page.keyboard.down(mod)
        page.keyboard.press("b")
        page.keyboard.up(mod)
        ev = log(page)
        b = [e for e in ev if e[0] == "key" and e[1] == "B"]
        result.append(bool(b) and all(e[idx] for e in b))
    page.keyboard.press("b")
    ev = log(page)
    after = [e for e in ev if e[0] == "key" and e[1] == "B"]
    result.append(bool(after) and not any(e[3] or e[4] or e[5] for e in after))
    return all(result), f"ctrl/alt/shift held then clear -> {result}"


def t_focus_loss_clears_modifiers(page):
    page.keyboard.down("Control")
    log(page)
    page.evaluate("window.dispatchEvent(new Event('blur'))")
    page.wait_for_timeout(100)
    state = rp(page, "print(mcrfpy.keyboard.ctrl)").strip()
    page.keyboard.up("Control")
    # A browser that blurs the page focuses it again when the user comes back. Without that
    # half, SDL3 keeps the window unfocused, and an unfocused window gets no text (#731 B7).
    page.evaluate("window.dispatchEvent(new Event('focus'))")
    log(page)
    return state == "False", f"keyboard.ctrl after blur with Ctrl down -> {state}"


def t_focus_loss_releases_held_keys(page):
    # #815: a click elsewhere on the page takes the focus from the canvas (where SDL reads the
    # keys) but not from the page's window, so no window blur happens. A key held then gets its
    # RELEASED at that moment, before window.on_unfocus, and Window.focused is False; clicking
    # the canvas again is on_focus. The key's real release, made where the canvas cannot see it
    # (on the other element, or on the canvas after it is focused again), is not a second one,
    # and the next press of it is a PRESSED.
    rp(page, "mcrfpy.window.on_unfocus = lambda: _log.append(['unfocus'])\n"
             "mcrfpy.window.on_focus = lambda: _log.append(['focus'])")
    page.evaluate("""() => {
        const el = document.createElement('input');
        el.id = 'other815';
        el.style.cssText = 'position:fixed;left:0;top:0;width:60px;height:20px;z-index:99999';
        document.body.appendChild(el);
    }""")
    out = []
    try:
        page.click("canvas")
        log(page)
        page.keyboard.down("d")
        held = log(page)
        page.click("#other815")                  # a real pointer press on another element
        at_blur = log(page)
        focused_away = rp(page, "print(mcrfpy.window.focused)").strip().splitlines()[-1]
        page.keyboard.up("d")                    # released while the other element has the keys
        page.click("canvas")
        back = log(page)
        focused_back = rp(page, "print(mcrfpy.window.focused)").strip().splitlines()[-1]
        page.keyboard.down("e")                  # held again, away and back...
        page.click("#other815")
        page.click("canvas")
        e_cycle = log(page)
        page.keyboard.up("e")                    # ...and released on the canvas this time
        e_up = log(page)
        page.keyboard.press("d")
        again = log(page)
    finally:
        rp(page, "mcrfpy.window.on_unfocus = None\nmcrfpy.window.on_focus = None")
        page.evaluate("() => document.getElementById('other815').remove()")
        page.click("canvas")
        log(page)
    ok = (keys(held) == [("D", "PRESSED")]
          and nontext(at_blur) == [["key", "D", "RELEASED"], ["unfocus"]]
          and focused_away == "False"
          and back == [["focus"]] and focused_back == "True"
          and nontext(e_cycle) == [["key", "E", "PRESSED"], ["key", "E", "RELEASED"],
                                   ["unfocus"], ["focus"]]
          and e_up == []
          and keys(again) == [("D", "PRESSED"), ("D", "RELEASED")])
    return ok, (f"held {held}; at the other element's click {at_blur}, focused={focused_away}; "
                f"after the real release and the canvas click {back}, focused={focused_back}; "
                f"E away and back {e_cycle}; E's real release {e_up}; D again {again}")


def t_focus_loss_release_sees_unfocused(page):
    # #821: the RELEASED a focus loss causes is delivered with Window.focused False (then
    # on_unfocus), so a hold-to-act control can cancel instead of acting; a real release while
    # focused sees True. Both web focus losses: a click on another element of the page (the
    # canvas's blur, #815) and the page's window blur (SDL's own handler). SDL queues the
    # key-ups of both before the FOCUS_LOST.
    rp(page, "_s.on_key = lambda k, a: _log.append(['key', k.name, a.name, mcrfpy.window.focused])\n"
             "mcrfpy.window.on_unfocus = lambda: _log.append(['unfocus', mcrfpy.window.focused])\n"
             "mcrfpy.window.on_focus = lambda: _log.append(['focus', mcrfpy.window.focused])")
    page.evaluate("""() => {
        const el = document.createElement('input');
        el.id = 'other821';
        el.style.cssText = 'position:fixed;left:0;top:0;width:60px;height:20px;z-index:99999';
        document.body.appendChild(el);
    }""")
    try:
        page.click("canvas")
        log(page)
        page.keyboard.press("b")                 # a real keystroke while focused
        real = [e for e in log(page) if e[0] != "text"]
        page.keyboard.down("d")
        log(page)
        page.click("#other821")                  # the canvas's blur
        canvas_blur = log(page)
        page.keyboard.up("d")
        page.click("canvas")
        log(page)
        page.keyboard.down("e")
        log(page)
        page.evaluate("window.dispatchEvent(new Event('blur'))")   # the page window's blur
        window_blur = log(page)
        page.keyboard.up("e")
        page.evaluate("window.dispatchEvent(new Event('focus'))")
        page.click("canvas")
        log(page)
    finally:
        rp(page, "_s.on_key = _on_key\n"
                 "mcrfpy.window.on_unfocus = None\nmcrfpy.window.on_focus = None")
        page.evaluate("() => document.getElementById('other821').remove()")
        page.click("canvas")
        log(page)
    ok = (real == [["key", "B", "PRESSED", True], ["key", "B", "RELEASED", True]]
          and canvas_blur == [["key", "D", "RELEASED", False], ["unfocus", False]]
          and window_blur == [["key", "E", "RELEASED", False], ["unfocus", False]])
    return ok, (f"real keystroke {real}; canvas blur {canvas_blur}; window blur {window_blur}")


def t_grave_and_f4_are_the_tools(page):
    # #730: the developer tools are native and on by default on the web: Grave opens the
    # console (focused), F4 the explorer; neither key, nor anything typed while a tool has the
    # focus, reaches on_key/on_text. With set_dev_console(False) both keys are the game's.
    page.keyboard.press("Backquote")
    page.keyboard.press("F4")
    page.keyboard.press("a")
    tools = log(page)
    rp(page, "mcrfpy.set_dev_console(False)")
    page.keyboard.press("Backquote")
    page.keyboard.press("F4")
    off = [k for k, _ in keys(log(page))]
    rp(page, "mcrfpy.set_dev_console(True)")
    return (tools == [] and "GRAVE" in off and "F4" in off), f"tools on: {tools}; off: {off}"


def t_f3_press_release_consistent(page):
    """F3 may be swallowed by the profiler overlay or reach on_key; press and
    release must go the same way (#503). Reports which."""
    page.keyboard.press("F3")
    ev = log(page)
    got = keys(ev)
    return got in ([], [("F3", "PRESSED"), ("F3", "RELEASED")]), \
        f"F3 {'reached on_key' if got else 'swallowed (overlay)'}: {got}"


def t_profiler_key_none_releases_f3(page):
    rp(page, "mcrfpy.window.profiler_key = None")
    page.keyboard.press("F3")
    ev = log(page)
    return keys(ev) == [("F3", "PRESSED"), ("F3", "RELEASED")], f"{ev}"


def t_profiler_key_rebind(page):
    rp(page, "mcrfpy.window.profiler_key = mcrfpy.Key.F6")
    page.keyboard.press("F3")
    f3 = keys(log(page))
    page.keyboard.press("F6")
    f6 = keys(log(page))
    rp(page, "mcrfpy.window.profiler_key = mcrfpy.Key.F3")
    return (f3 == [("F3", "PRESSED"), ("F3", "RELEASED")] and f6 in
            ([], [("F6", "PRESSED"), ("F6", "RELEASED")])), f"F3 -> {f3}; F6 -> {f6}"


def t_printable_hotkey_swallows_text(page):
    # #508: a printable hotkey's keystroke is press, text, release; all three belong to the
    # tool. The F-key tests above can't see this: F-keys type no text.
    rp(page, "mcrfpy.window.profiler_key = mcrfpy.Key.P")
    page.keyboard.press("p")
    on = log(page)
    page.keyboard.press("p")
    off = log(page)
    rp(page, "mcrfpy.window.profiler_key = mcrfpy.Key.F3")
    page.keyboard.press("p")
    plain = log(page)
    return (on == [] and off == [] and texts(plain) == ["p"]), \
        f"profiler_key=P: p -> {on}, again -> {off}; profiler_key=F3: p -> {plain}"

def t_shared_key_rejected(page):
    out = rp(page, (
        "try:\n"
        "    mcrfpy.window.console_key = mcrfpy.window.profiler_key\n"
        "    print('no error')\n"
        "except Exception as e:\n"
        "    print(type(e).__name__)\n"
    )).strip()
    return out == "ValueError", f"console_key = profiler_key -> {out!r}"


def t_editor_keeps_its_keys(page):
    """#731 B7 (plan section 10, risk R7): the playground's code editor gets its own keystrokes.
    Typed into the editor, letters, Backspace and the console key edit the code and reach
    neither on_key/on_text nor the developer tools; clicked back, the canvas has the keyboard
    again. (SDL3 reads keys from the canvas only, SDL_HINT_EMSCRIPTEN_KEYBOARD_ELEMENT.)"""
    if not page.locator(".CodeMirror").count():
        return False, "this page has no code editor (the key tests run on the playground)"
    get = "() => document.querySelector('.CodeMirror').CodeMirror.getValue()"
    before = page.evaluate(get)
    try:
        page.evaluate("() => { const cm = document.querySelector('.CodeMirror').CodeMirror;"
                      " cm.focus(); cm.setCursor(cm.lineCount(), 0); }")
        page.keyboard.type("zqx")
        page.keyboard.press("Backspace")
        page.keyboard.press("Backquote")
        typed = page.evaluate(get)
        in_editor = log(page)
    finally:
        page.evaluate("(v) => document.querySelector('.CodeMirror').CodeMirror.setValue(v)", before)
    page.click("canvas")
    page.keyboard.press("a")
    on_canvas = log(page)
    # A Backquote that reached the engine would have opened the console, which would then take
    # the "a": the canvas's "a" reaching on_text shows the console stayed closed.
    ok = typed.endswith("zq`") and in_editor == [] and texts(on_canvas) == ["a"]
    return ok, (f"editor ends {typed[-6:]!r} (want 'zq`'); game saw {in_editor} while typing in "
                f"the editor; then on the canvas: {on_canvas}")


TESTS = [
    ("text_between_press_and_release", t_text_between_press_and_release),
    ("shift_text_and_modifier", t_shift_text_and_modifier),
    ("shift_digit", t_shift_digit),
    ("control_keys_make_no_text", t_control_keys_make_no_text),
    ("modifiers_follow_event", t_modifiers_follow_event),
    ("focus_loss_clears_modifiers", t_focus_loss_clears_modifiers),
    ("focus_loss_releases_held_keys", t_focus_loss_releases_held_keys),
    ("focus_loss_release_sees_unfocused", t_focus_loss_release_sees_unfocused),
    ("grave_and_f4_are_the_tools", t_grave_and_f4_are_the_tools),
    ("f3_press_release_consistent", t_f3_press_release_consistent),
    ("profiler_key_none_releases_f3", t_profiler_key_none_releases_f3),
    ("profiler_key_rebind", t_profiler_key_rebind),
    ("printable_hotkey_swallows_text", t_printable_hotkey_swallows_text),
    ("shared_key_rejected", t_shared_key_rejected),
    ("editor_keeps_its_keys", t_editor_keeps_its_keys),
]


def run(url, headed, timeout_ms, verbose):
    try:
        from playwright.sync_api import sync_playwright
    except ImportError:
        print("ERROR: playwright not installed. See tests/wasm/README.md.", file=sys.stderr)
        return 2
    page_errors = []
    with sync_playwright() as p:
        browser = p.chromium.launch(headless=not headed)
        page = browser.new_page()
        page.on("pageerror", lambda e: page_errors.append(str(e)))
        page.add_init_script(RUNTIME_READY_INIT_SCRIPT)
        page.goto(url, timeout=timeout_ms, wait_until="load")
        try:
            wait_runtime_ready(page, timeout_ms)
        except Exception as e:
            print(f"[key-test] FATAL: runtime never became ready: {e}", file=sys.stderr)
            browser.close()
            return 2
        # The playground's start overlay covers the canvas and, on Start, runs the editor's
        # demo code; dismiss it first so that code cannot replace our scene afterwards.
        if page.locator("#clickOverlay").is_visible():
            page.wait_for_selector("#startBtn:not([disabled])", timeout=timeout_ms)
            page.click("#startBtn")
            page.wait_for_timeout(500)
        out = rp(page, SETUP)
        if "Error" in out or "Traceback" in out:
            print(f"[key-test] FATAL: setup failed: {out}", file=sys.stderr)
            browser.close()
            return 2
        page.click("canvas")  # SDL listens for keys once the page has focus
        log(page)
        passed = failed = 0
        for name, fn in TESTS:
            try:
                ok, detail = fn(page)
            except Exception as e:
                ok, detail = False, f"raised {type(e).__name__}: {e}"
            passed, failed = passed + bool(ok), failed + (not ok)
            if not ok or verbose:
                print(f"  [{'PASS' if ok else 'FAIL'}] {name}: {detail}")
            else:
                print(f"  [PASS] {name}")
        browser.close()
    if page_errors:
        print(f"\n[key-test] {len(page_errors)} uncaught page error(s): {page_errors}",
              file=sys.stderr)
        failed += 1
    print(f"\n[key-test] {passed} passed, {failed} failed")
    return 0 if failed == 0 else 1


def main():
    ap = argparse.ArgumentParser(description="Real-browser key tests for the web build")
    ap.add_argument("--build-dir", type=Path, default=DEFAULT_BUILD_DIR)
    ap.add_argument("--url", default=None)
    ap.add_argument("--headed", action="store_true")
    ap.add_argument("--timeout", type=int, default=60000)
    ap.add_argument("-v", "--verbose", action="store_true")
    args = ap.parse_args()
    if args.url:
        return run(args.url, args.headed, args.timeout, args.verbose)
    entry = next((args.build_dir / n for n in ("index.html", "mcrogueface.html")
                  if (args.build_dir / n).is_file()), None)
    if entry is None:
        print(f"ERROR: no web build in {args.build_dir}; run 'make playground'.", file=sys.stderr)
        return 2
    with _Server(args.build_dir, _free_port()) as srv:
        return run(f"http://127.0.0.1:{srv.port}/{entry.name}", args.headed,
                   args.timeout, args.verbose)


if __name__ == "__main__":
    sys.exit(main())
