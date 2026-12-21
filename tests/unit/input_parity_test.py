#!/usr/bin/env python3
"""Input parity: mcrfpy.Key / MouseButton / InputState inventory + SDL3 backend audit (#389).

Every build is the SDL3 backend (#731), desktop and web; src/backend/sdl3/Sdl3Platform.cpp
turns SDL events into the engine's RawEvent. This test locks the Python-facing enum inventory
and checks, from the source, the parts of the translation that a desktop run cannot reach the
same way the web does.

Enum values. mcrf::Key / mcrf::MouseButton (src/EngineTypes.h) keep SFML 2.6's order
  (A=0..Z=25, Num0..Num9, Escape=36, ... Pause=100, KeyCount=101; Left/Right/Middle/
  XButton1/XButton2 = 0..4): EngineTypes.h's static_asserts, src/backend/sdl3/Sdl3Keys.h's
  and tests/integration/platform_key_table_x11_test.py (every key from a real X keyboard) pin
  them. They are mcrfpy.Key's and mcrfpy.MouseButton's values.

Keys. Sdl3Keys.h maps SDL keycodes to mcrf::Key; anything else is Key::Unknown (-1), i.e.
  mcrfpy.Key.UNKNOWN, a delivered member, not a silent zero.

Mouse buttons. buttonFrom() maps SDL_BUTTON_LEFT/RIGHT/MIDDLE/X1/X2 to the five
  MouseButtons; an unknown SDL button is dropped, never made a LEFT click. The wheel is not a
  MouseButton (#730): SDL_EVENT_MOUSE_WHEEL becomes MouseWheelScrolled, one axis per event.

Modifiers (#497). Key events carry modsFrom(SDL_KMOD_SHIFT/CTRL/ALT/GUI);
  mcrfpy.keyboard.{shift,ctrl,alt,system} report the modifiers of the key event being
  handled, never a hardware poll.

Text entry (#495). scene.on_text(text: str), one printable code point per call:
  SDL_EVENT_TEXT_INPUT is decoded code point by code point (an IME commit of several is one
  event per code point, the rest queued and drained by pollEvent). GameEngine::dispatchText
  drops C0/DEL/C1; those are keys, on on_key.

Developer-tool hotkeys (#496). Window.console_key / explorer_key. The developer tools are
  native (#730) and exist on every build; they are enabled by default with a window (desktop
  and web alike) and disabled under --headless unless mcrfpy.set_dev_console(True)
  (decision D1). Where they are disabled, every key, Grave and F4 included, reaches on_key.
"""

import mcrfpy
import sys


# Expected complete mcrfpy.Key inventory: name -> integer value.
# Values are mcrf::Key's, SFML 2.6's order (src/EngineTypes.h MCRF_KEY_LIST).
EXPECTED_KEYS = {
    # Letters A-Z = 0..25
    **{c: i for i, c in enumerate("ABCDEFGHIJKLMNOPQRSTUVWXYZ")},
    # Number row = 26..35
    **{f"NUM_{n}": 26 + n for n in range(10)},
    # Control keys
    "ESCAPE": 36, "LEFT_CONTROL": 37, "LEFT_SHIFT": 38, "LEFT_ALT": 39,
    "LEFT_SYSTEM": 40, "RIGHT_CONTROL": 41, "RIGHT_SHIFT": 42, "RIGHT_ALT": 43,
    "RIGHT_SYSTEM": 44, "MENU": 45,
    # Punctuation / symbols
    "LEFT_BRACKET": 46, "RIGHT_BRACKET": 47, "SEMICOLON": 48, "COMMA": 49,
    "PERIOD": 50, "APOSTROPHE": 51, "SLASH": 52, "BACKSLASH": 53, "GRAVE": 54,
    "EQUAL": 55, "HYPHEN": 56,
    # Whitespace / editing
    "SPACE": 57, "ENTER": 58, "BACKSPACE": 59, "TAB": 60,
    # Navigation
    "PAGE_UP": 61, "PAGE_DOWN": 62, "END": 63, "HOME": 64, "INSERT": 65, "DELETE": 66,
    # Numpad operators
    "ADD": 67, "SUBTRACT": 68, "MULTIPLY": 69, "DIVIDE": 70,
    # Arrows
    "LEFT": 71, "RIGHT": 72, "UP": 73, "DOWN": 74,
    # Numpad numbers = 75..84
    **{f"NUMPAD_{n}": 75 + n for n in range(10)},
    # Function keys F1..F15 = 85..99
    **{f"F{n}": 84 + n for n in range(1, 16)},
    # Misc
    "PAUSE": 100,
    # Unknown sentinel
    "UNKNOWN": -1,
}

EXPECTED_MOUSE_BUTTONS = {
    "LEFT": 0, "RIGHT": 1, "MIDDLE": 2, "X1": 3, "X2": 4,
}

EXPECTED_INPUT_STATES = {
    "PRESSED": 0, "RELEASED": 1, "REPEATED": 2,
}


def _members(enum_cls):
    """Return {name: int_value} for every member of an IntEnum-style mcrfpy enum."""
    out = {}
    for name in dir(enum_cls):
        if name.startswith("_"):
            continue
        member = getattr(enum_cls, name)
        # Enum members are instances of the enum class; skip helper methods/attrs.
        if isinstance(member, enum_cls):
            out[name] = int(member)
    return out


def test_key_inventory():
    print("Testing mcrfpy.Key inventory...")
    assert hasattr(mcrfpy, "Key"), "mcrfpy.Key must exist"
    actual = _members(mcrfpy.Key)

    missing = set(EXPECTED_KEYS) - set(actual)
    extra = set(actual) - set(EXPECTED_KEYS)
    assert not missing, f"Key missing members: {sorted(missing)}"
    assert not extra, f"Key has unexpected members: {sorted(extra)}"

    for name, val in EXPECTED_KEYS.items():
        assert actual[name] == val, f"Key.{name} expected {val}, got {actual[name]}"

    print(f"  {len(actual)} Key members present with correct values")


def test_key_values_consistent():
    """Values must be unique and the real keys must be contiguous 0..KeyCount-1."""
    print("Testing mcrfpy.Key value consistency...")
    actual = _members(mcrfpy.Key)
    values = list(actual.values())
    assert len(values) == len(set(values)), "Key has duplicate integer values"

    real = sorted(v for v in values if v >= 0)
    assert real[0] == 0, f"Real Key values should start at 0, got {real[0]}"
    assert real == list(range(len(real))), "Real Key values must be contiguous 0..N-1"
    assert min(values) == -1, "UNKNOWN must be the only negative value (-1)"
    # This contiguous 0..100 range is mcrf::Key's (src/EngineTypes.h); each one's SDL source
    # is checked by platform_key_table_x11_test.py.
    print(f"  {len(real)} real keys contiguous 0..{real[-1]}, UNKNOWN=-1")


def test_mouse_button_inventory():
    print("Testing mcrfpy.MouseButton inventory...")
    assert hasattr(mcrfpy, "MouseButton"), "mcrfpy.MouseButton must exist"
    actual = _members(mcrfpy.MouseButton)

    missing = set(EXPECTED_MOUSE_BUTTONS) - set(actual)
    extra = set(actual) - set(EXPECTED_MOUSE_BUTTONS)
    assert not missing, f"MouseButton missing members: {sorted(missing)}"
    assert not extra, f"MouseButton has unexpected members: {sorted(extra)}"

    for name, val in EXPECTED_MOUSE_BUTTONS.items():
        assert actual[name] == val, f"MouseButton.{name} expected {val}, got {actual[name]}"

    values = list(actual.values())
    assert len(values) == len(set(values)), "MouseButton has duplicate integer values"
    # Physical buttons 0..4 are exactly what Sdl3Platform.cpp's buttonFrom() maps.
    print(f"  {len(actual)} MouseButton members present with correct values")


def test_input_state_inventory():
    print("Testing mcrfpy.InputState inventory...")
    assert hasattr(mcrfpy, "InputState"), "mcrfpy.InputState must exist"
    actual = _members(mcrfpy.InputState)

    missing = set(EXPECTED_INPUT_STATES) - set(actual)
    extra = set(actual) - set(EXPECTED_INPUT_STATES)
    assert not missing, f"InputState missing members: {sorted(missing)}"
    assert not extra, f"InputState has unexpected members: {sorted(extra)}"

    for name, val in EXPECTED_INPUT_STATES.items():
        assert actual[name] == val, f"InputState.{name} expected {val}, got {actual[name]}"
    print(f"  {len(actual)} InputState members present with correct values")


def test_ne_operator_gotcha():
    """IntEnum needs explicit __ne__ (known gotcha): int's inherited __ne__ broke
    string-name compares. Verify != behaves for same-enum and cross-type compares."""
    print("Testing __ne__ behavior (IntEnum gotcha)...")
    # Same enum
    assert mcrfpy.Key.A != mcrfpy.Key.ESCAPE
    assert not (mcrfpy.Key.A != mcrfpy.Key.A)
    assert mcrfpy.MouseButton.LEFT != mcrfpy.MouseButton.RIGHT
    assert not (mcrfpy.MouseButton.LEFT != mcrfpy.MouseButton.LEFT)
    assert mcrfpy.InputState.PRESSED != mcrfpy.InputState.RELEASED
    # Legacy string comparison removed (#306): != a string must be True, == False.
    assert mcrfpy.Key.ESCAPE != "Escape"
    assert mcrfpy.Key.ESCAPE != "ESCAPE"
    assert mcrfpy.MouseButton.LEFT != "left"
    assert mcrfpy.InputState.PRESSED != "start"
    assert not (mcrfpy.Key.ESCAPE == "ESCAPE")
    print("  __ne__ correct for same-enum and cross-type compares")


def test_text_and_modifier_surface():
    """The Python-visible #495/#496/#497 API exists on every backend (it is backend-agnostic)."""
    print("Testing text-entry / modifier / dev-hotkey surface...")
    from mcrfpy import automation
    assert hasattr(mcrfpy.Scene, "on_text"), "Scene.on_text must exist"
    assert hasattr(automation, "typeText"), "automation.typeText must exist"
    for name in ("console_key", "explorer_key", "profiler_key"):
        assert hasattr(mcrfpy.Window, name), f"Window.{name} must exist"
    for name in ("shift", "ctrl", "alt", "system"):
        assert isinstance(getattr(mcrfpy.keyboard, name), bool), f"keyboard.{name} must be a bool"
    print("  on_text, typeText, console_key/explorer_key and keyboard modifiers present")


def test_text_entry_audit():
    """Static audit of the SDL3 text and key translation (the web's is the same source)."""
    print("Auditing SDL_EVENT_TEXT_INPUT translation (source)...")
    import os
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..",
                        "src", "backend", "sdl3", "Sdl3Platform.cpp")
    with open(path, encoding="utf-8") as f:
        src = f.read()
    a = src.index("case SDL_EVENT_TEXT_INPUT")
    block = src[a:src.index("case SDL_EVENT_MOUSE_BUTTON_DOWN", a)]
    assert "next_codepoint" in block, "TEXT_INPUT must decode every code point"
    assert "pending.push_back" in block, "extra code points must be queued, not dropped"
    assert "text.text[0]" not in block, "TEXT_INPUT must not read only the first byte"
    start = src.index("bool pollEvent(RawEvent& event)")
    poll = src[start:src.index("\n}\n", start)]
    assert "pending.pop_front" in poll, "pollEvent must drain the queued code points"
    kb = src[src.index("case SDL_EVENT_KEY_DOWN"):a]
    assert "modsFrom(in.key.mod)" in kb, "SDL key events must carry their modifiers (#497)"
    mods = src[src.index("mcrf::Modifiers modsFrom"):]
    mods = mods[:mods.index("\n}\n")]
    for flag in ("SDL_KMOD_SHIFT", "SDL_KMOD_CTRL", "SDL_KMOD_ALT", "SDL_KMOD_GUI"):
        assert flag in mods, f"modsFrom must read {flag} (#497)"
    print("  TEXT_INPUT decodes all code points; key events carry all four modifiers")


def main():
    print("=" * 60)
    print("Input Parity Test (#389) -- Key / MouseButton / InputState")
    print("=" * 60)
    try:
        test_key_inventory()
        test_key_values_consistent()
        test_mouse_button_inventory()
        test_input_state_inventory()
        test_ne_operator_gotcha()
        test_text_and_modifier_surface()
        test_text_entry_audit()
        print()
        print("=" * 60)
        print("All tests PASSED")
        print("=" * 60)
        sys.exit(0)
    except AssertionError as e:
        print(f"\nTest FAILED: {e}")
        sys.exit(1)
    except Exception as e:
        import traceback
        traceback.print_exc()
        print(f"\nUnexpected error: {e}")
        sys.exit(1)


if __name__ == "__main__":
    main()
