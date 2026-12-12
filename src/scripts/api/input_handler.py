"""Input action handling for the McRogueFace Game API.

An action from a client is handled in two phases:

1. ``plan_action(data)`` validates ALL of it and turns it into a list of steps. It reads
   the scene (affordances, grids) but injects nothing, so a bad action changes nothing.
2. ``run_plan(steps, lock)`` performs the steps. Each injection (one key or button going
   down or up, one pointer move, one typed string) runs inside its own ``with lock():``
   and every wait happens outside it, so the game is never paused across a wait
   (``mcrfpy.lock()`` is a mutation-only critical section). If a step fails, whatever
   the action still holds down is released before the error leaves.

Only the automation primitives that do not sleep are used (keyDown/keyUp,
mouseDown/mouseUp, moveTo without a duration, typewrite without an interval).
"""

import math
import string
import time
from typing import Any, Callable, Dict, List, Optional, Tuple

import mcrfpy

from .affordances import find_affordance_by_id, find_affordance_by_label
from .introspection import get_global_bounds

# The longest an action may take in waits (interval / duration), and its largest counts.
MAX_ACTION_SECONDS = 2.0
MAX_CLICKS = 10
MAX_HOTKEY_KEYS = 8
MAX_COORDINATE = 1_000_000
DRAG_STEPS_PER_SECOND = 60

BUTTONS = ("left", "right", "middle")

# Key names automation.keyDown()/keyUp() accept: a mirror of stringToKey() in
# src/McRFPy_Automation.cpp, kept here so that an action can be refused before any of it
# is sent. tests/regression/issue_724_api_server_actions_test.py presses every one.
KEY_NAMES = frozenset(
    list(string.ascii_lowercase) + list(string.digits)
    + [f"f{n}" for n in range(1, 16)]
    + ["escape", "esc", "enter", "return", "space", " ", "tab", "\t", "backspace",
       "delete", "del", "insert", "home", "end", "pageup", "pgup", "pagedown", "pgdn",
       "left", "right", "up", "down",
       "ctrl", "ctrlleft", "ctrlright", "alt", "altleft", "altright",
       "shift", "shiftleft", "shiftright", "win", "winleft", "winright", "command",
       ",", ".", "/", "\\", ";", "'", "[", "]", "-", "=", "`", "grave"]
    + [f"num{n}" for n in range(10)]
    + ["add", "subtract", "multiply", "divide", "pause"])

# Names clients use that keyDown() spells differently.
KEY_ALIASES = {"control": "ctrl"}

# Characters automation.typewrite() can type (charToKeyStroke() in the same file).
TYPEABLE = frozenset(string.ascii_letters + string.digits + " \n\t"
                     + ",<.>/?;:'\"[{]}\\|-_=+`~)!@#$%^&*(")

Step = Tuple[Any, ...]
Plan = Tuple[List[Step], Dict[str, Any]]


# --------------------------------------------------------------------- validation
def _number(data: Dict[str, Any], field: str, what: str) -> float:
    value = data.get(field)
    if value is None:
        raise ValueError(f"{what} requires '{field}'")
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise ValueError(f"'{field}' must be a number")
    try:
        value = float(value)
    except OverflowError:
        raise ValueError(f"'{field}' is out of range") from None
    if not math.isfinite(value) or abs(value) > MAX_COORDINATE:
        raise ValueError(f"'{field}' is out of range")
    return value


def _coord(data: Dict[str, Any], field: str, what: str) -> int:
    """A pixel coordinate: a finite number within +/-MAX_COORDINATE, as an int."""
    return int(_number(data, field, what))


def _integer(value: Any, field: str, low: int, high: int) -> int:
    if isinstance(value, bool) or not isinstance(value, int) or not low <= value <= high:
        raise ValueError(f"'{field}' must be an integer from {low} to {high}")
    return value


def _delay(data: Dict[str, Any], field: str, repeats: int = 1) -> float:
    """A client-supplied interval/duration in seconds, bounded by MAX_ACTION_SECONDS."""
    value = data.get(field, 0)
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise ValueError(f"'{field}' must be a number of seconds")
    try:
        value = float(value)
    except OverflowError:
        value = math.inf
    if not 0 <= value * max(repeats, 1) <= MAX_ACTION_SECONDS:   # False for NaN too
        raise ValueError(f"'{field}' would make this action take longer than "
                         f"{MAX_ACTION_SECONDS:g} seconds (or is negative)")
    return value


def _button(data: Dict[str, Any]) -> str:
    button = data.get("button", "left")
    if button not in BUTTONS:
        raise ValueError("'button' must be 'left', 'right' or 'middle'")
    return button


def _key(name: Any) -> str:
    """A client's key name as keyDown() spells it, or ValueError."""
    if not isinstance(name, str):
        raise ValueError("a key must be a string")
    key = name if name in (" ", "\t") else name.strip().lower()
    key = KEY_ALIASES.get(key, key)
    if key not in KEY_NAMES:
        raise ValueError(f"Unknown key: {name[:40]}")
    return key


def _click_steps(x: int, y: int, button: str, clicks: int = 1,
                 interval: float = 0.0) -> List[Step]:
    steps: List[Step] = [("move", x, y)]
    for i in range(clicks):
        if i and interval > 0:
            steps.append(("sleep", interval))
        steps.append(("mouse_down", x, y, button))
        steps.append(("mouse_up", x, y, button))
    return steps


# ------------------------------------------------------------------------ planning
def plan_action(action_data: Dict[str, Any]) -> Plan:
    """Validate an action completely and return (steps, result). Injects nothing.

    Reads the scene, so call it inside mcrfpy.lock() from a background thread.

    Raises:
        ValueError: the action is unknown, incomplete or out of range.
    """
    action = action_data.get("action")
    planner = _PLANNERS.get(action) if isinstance(action, str) else None
    if planner is None:
        raise ValueError(f"Unknown action: {str(action)[:40]}")
    return planner(action_data)


def plan_click(data: Dict[str, Any]) -> Plan:
    """Mouse click at coordinates.

    Required: x, y. Optional: button ('left'/'right'/'middle'), clicks (1-10),
    interval (seconds between clicks).
    """
    x, y = _coord(data, "x", "click"), _coord(data, "y", "click")
    button = _button(data)
    clicks = _integer(data.get("clicks", 1), "clicks", 1, MAX_CLICKS)
    interval = _delay(data, "interval", repeats=clicks - 1)
    return _click_steps(x, y, button, clicks, interval), {
        "success": True, "action": "click", "x": x, "y": y,
        "button": button, "clicks": clicks}


def plan_click_affordance(data: Dict[str, Any]) -> Plan:
    """Click an affordance by 'id' or by 'label' (case-insensitive substring)."""
    button = _button(data)
    if "id" in data:
        affordance_id = _integer(data["id"], "id", 0, 10**9)
        affordance = find_affordance_by_id(affordance_id)
        if not affordance:
            raise ValueError(f"Affordance with ID {affordance_id} not found")
    elif "label" in data:
        label = data["label"]
        if not isinstance(label, str) or not label:
            raise ValueError("'label' must be a non-empty string")
        affordance = find_affordance_by_label(label, fuzzy=True)
        if not affordance:
            raise ValueError(f"Affordance with label '{label[:40]}' not found")
    else:
        raise ValueError("click_affordance requires 'id' or 'label'")

    bounds = affordance["bounds"]
    center_x = bounds["x"] + bounds["w"] / 2
    center_y = bounds["y"] + bounds["h"] / 2
    return _click_steps(int(center_x), int(center_y), button), {
        "success": True, "action": "click_affordance",
        "affordance_id": affordance["id"], "affordance_label": affordance.get("label"),
        "x": center_x, "y": center_y, "button": button}


def plan_type(data: Dict[str, Any]) -> Plan:
    """Type 'text' (characters a US keyboard types); optional 'interval' between keys."""
    text = data.get("text")
    if not isinstance(text, str):
        raise ValueError("type requires 'text' as a string")
    for index, ch in enumerate(text):
        if ch not in TYPEABLE:
            raise ValueError(f"type: no key types the character at index {index}; "
                             "use 'key' or 'hotkey' for keys that are not characters")
    interval = _delay(data, "interval", repeats=len(text) - 1)
    steps: List[Step] = []
    if interval > 0:
        for i, ch in enumerate(text):
            if i:
                steps.append(("sleep", interval))
            steps.append(("type", ch))
    elif text:
        steps.append(("type", text))
    return steps, {"success": True, "action": "type", "text": text, "length": len(text)}


def plan_key(data: Dict[str, Any]) -> Plan:
    """Press and release one key ('ESCAPE', 'SPACE', 'W', 'F1', ...)."""
    if data.get("key") is None:
        raise ValueError("key requires 'key' field")
    key = _key(data["key"])
    return [("key_down", key), ("key_up", key)], {
        "success": True, "action": "key", "key": str(data["key"]).upper()}


def plan_hotkey(data: Dict[str, Any]) -> Plan:
    """Press 'keys' together (['ctrl', 's']): down in order, up in reverse."""
    keys = data.get("keys")
    if not isinstance(keys, list) or not 1 <= len(keys) <= MAX_HOTKEY_KEYS:
        raise ValueError(f"hotkey requires 'keys' as a list of 1 to {MAX_HOTKEY_KEYS} keys")
    names = [_key(key) for key in keys]
    if len(set(names)) != len(names):
        raise ValueError("hotkey 'keys' names a key twice")
    steps: List[Step] = [("key_down", name) for name in names]
    steps += [("key_up", name) for name in reversed(names)]
    return steps, {"success": True, "action": "hotkey", "keys": keys}


def _find_grid(element, name: Optional[str], depth: int = 0):
    if isinstance(element, mcrfpy.Grid) and (name is None or element.name == name):
        return element
    if depth < 10 and not isinstance(element, mcrfpy.Grid) and hasattr(element, "children"):
        for child in element.children:
            found = _find_grid(child, name, depth + 1)
            if found is not None:
                return found
    return None


def plan_grid_click(data: Dict[str, Any]) -> Plan:
    """Click the middle of a grid cell.

    Required: cell {'x', 'y'}. Optional: grid_id (the grid's name; default: the first
    grid in the scene), button. The cell must be on screen in that grid's view.
    """
    cell = data.get("cell")
    if not isinstance(cell, dict):
        raise ValueError("grid_click requires 'cell' with 'x' and 'y'")
    grid_name = data.get("grid_id")
    if grid_name is not None and not isinstance(grid_name, str):
        raise ValueError("'grid_id' must be a string")
    button = _button(data)

    scene = mcrfpy.current_scene
    target = None
    if scene is not None:
        for element in scene.children:
            target = _find_grid(element, grid_name)
            if target is not None:
                break
    if target is None:
        raise ValueError("Grid not found" + (f": {grid_name[:40]}" if grid_name else ""))

    grid_w, grid_h = int(target.grid_size.x), int(target.grid_size.y)
    cell_x = _integer(cell.get("x"), "cell.x", 0, grid_w - 1)
    cell_y = _integer(cell.get("y"), "cell.y", 0, grid_h - 1)
    if target.camera_rotation:
        raise ValueError("grid_click does not support a rotated grid camera")

    # The view shows grid pixel `center` at the middle of its box, scaled by zoom.
    box = get_global_bounds(target)
    cell_size, center, zoom = target.render_cell_size, target.center, float(target.zoom)
    pixel_x = box["x"] + box["w"] / 2 + ((cell_x + 0.5) * cell_size.x - center.x) * zoom
    pixel_y = box["y"] + box["h"] / 2 + ((cell_y + 0.5) * cell_size.y - center.y) * zoom
    if not (box["x"] <= pixel_x < box["x"] + box["w"]
            and box["y"] <= pixel_y < box["y"] + box["h"]):
        raise ValueError(f"cell ({cell_x}, {cell_y}) is outside the grid's visible area")

    return _click_steps(int(pixel_x), int(pixel_y), button), {
        "success": True, "action": "grid_click",
        "cell": {"x": cell_x, "y": cell_y},
        "pixel": {"x": pixel_x, "y": pixel_y}, "button": button}


def plan_move(data: Dict[str, Any]) -> Plan:
    """Move the pointer to x, y; optional 'duration' to wait afterwards."""
    x, y = _coord(data, "x", "move"), _coord(data, "y", "move")
    duration = _delay(data, "duration")
    steps: List[Step] = [("move", x, y)]
    if duration > 0:
        steps.append(("sleep", duration))
    return steps, {"success": True, "action": "move", "x": x, "y": y, "duration": duration}


def plan_drag(data: Dict[str, Any]) -> Plan:
    """Press at the start, move to end_x, end_y, release.

    Required: end_x, end_y. Optional: start_x and start_y (default: where the pointer
    is), button, duration (the pointer then travels in steps).
    """
    end_x, end_y = _coord(data, "end_x", "drag"), _coord(data, "end_y", "drag")
    button = _button(data)
    duration = _delay(data, "duration")
    if (data.get("start_x") is None) != (data.get("start_y") is None):
        raise ValueError("drag takes both 'start_x' and 'start_y', or neither")
    if data.get("start_x") is not None:
        start_x, start_y = _coord(data, "start_x", "drag"), _coord(data, "start_y", "drag")
    else:
        position = mcrfpy.automation.position()
        start_x, start_y = int(position.x), int(position.y)

    steps: List[Step] = [("move", start_x, start_y), ("mouse_down", start_x, start_y, button)]
    count = max(1, int(duration * DRAG_STEPS_PER_SECOND))
    for i in range(1, count + 1):
        if duration > 0:
            steps.append(("sleep", duration / count))
        steps.append(("move", start_x + (end_x - start_x) * i // count,
                      start_y + (end_y - start_y) * i // count))
    steps.append(("mouse_up", end_x, end_y, button))
    return steps, {"success": True, "action": "drag", "end_x": end_x, "end_y": end_y,
                   "button": button, "duration": duration}


_PLANNERS: Dict[str, Callable[[Dict[str, Any]], Plan]] = {
    "click": plan_click,
    "click_affordance": plan_click_affordance,
    "type": plan_type,
    "key": plan_key,
    "hotkey": plan_hotkey,
    "grid_click": plan_grid_click,
    "move": plan_move,
    "drag": plan_drag,
}


# ----------------------------------------------------------------------- execution
def _inject(step: Step, held_keys: List[str], held_buttons: List[Tuple]) -> None:
    """One injection. Called with the frame lock held; must not wait."""
    kind = step[0]
    automation = mcrfpy.automation
    if kind == "key_down":
        automation.keyDown(step[1])
        held_keys.append(step[1])
    elif kind == "key_up":
        automation.keyUp(step[1])
        held_keys.remove(step[1])
    elif kind == "mouse_down":
        automation.mouseDown(pos=(step[1], step[2]), button=step[3])
        held_buttons.append(step[1:])
    elif kind == "mouse_up":
        automation.mouseUp(pos=(step[1], step[2]), button=step[3])
        held_buttons[:] = [held for held in held_buttons if held[2] != step[3]]
    elif kind == "move":
        automation.moveTo((step[1], step[2]))
    elif kind == "type":
        automation.typewrite(step[1])
    else:
        raise RuntimeError(f"unknown step {kind!r}")


def run_plan(steps: List[Step], lock: Callable = None, release_lock: Callable = None) -> None:
    """Perform a plan: each injection inside its own `with lock():`, waits outside.

    Args:
        steps: from plan_action().
        lock: context-manager factory for one injection (default: mcrfpy.lock).
        release_lock: the same, for releasing what is still held after a failure
            (default: `lock`); the API server passes one that works while it is stopping.
    """
    lock = lock or mcrfpy.lock
    release_lock = release_lock or lock
    held_keys: List[str] = []
    held_buttons: List[Tuple] = []
    try:
        for step in steps:
            if step[0] == "sleep":
                time.sleep(step[1])
                continue
            with lock():
                _inject(step, held_keys, held_buttons)
    except BaseException:
        if held_keys or held_buttons:
            try:
                with release_lock():
                    for x, y, button in reversed(held_buttons):
                        mcrfpy.automation.mouseUp(pos=(x, y), button=button)
                    for key in reversed(held_keys):
                        mcrfpy.automation.keyUp(key)
            except Exception:
                pass   # the original failure is the one to report
        raise


def execute_action(action_data: Dict[str, Any]) -> Dict[str, Any]:
    """Validate and perform an action from the thread that runs the game's frames.

    A background thread uses plan_action() and run_plan() as the API server does.

    Raises:
        ValueError: If action is invalid or missing required fields
    """
    with mcrfpy.lock():
        steps, result = plan_action(action_data)
    run_plan(steps)
    return result
