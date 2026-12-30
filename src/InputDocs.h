#pragma once
// #730: the docstrings of the input callbacks, written once. Every drawable type that
// defines one of these properties uses the string from here, so the return rule cannot
// drift between types. The first parenthesised group is the type the stub generator
// reads (tools/generate_stubs_v2.py). Detail lives in docs/input.md.
#include "McRFPy_Doc.h"

#define MCRF_INPUT_GUIDE MCRF_LINK("docs/input.md", "Input guide: the event model")

#define MCRF_DOC_ON_CLICK_BODY \
    "Mouse button handler (Callable | None), called with (pos: Vector, button: MouseButton, action: InputState), " \
    "pos in game coordinates. A press or release goes to the topmost drawable under the pointer that has a click " \
    "handler (one without is transparent to clicks), then to each ancestor until a handler returns a truthy value; " \
    "None or False passes it on. A press a handler consumes captures the mouse for that drawable (mcrfpy.mouse.capture): " \
    "until its buttons are released, every press and release goes to it alone and every motion reaches its on_move, " \
    "wherever the pointer is. " \
    "An unconsumed press captures nothing. A raise counts as consumed. A drawable with on_click and on_key or on_text " \
    "takes the keyboard focus when clicked. A subclass may define on_click(self, pos, button, action) instead."

#define MCRF_DOC_ON_CLICK MCRF_DOC_ON_CLICK_BODY MCRF_INPUT_GUIDE

// A Grid: the cell handler is the first stop of a click on the view itself.
#define MCRF_DOC_ON_CLICK_GRID \
    MCRF_DOC_ON_CLICK_BODY \
    " On a Grid, a click on a cell runs on_cell_click first; on_click runs only if that returned a falsy value. " \
    "A click bubbling up from a child of the grid reaches on_click only." \
    MCRF_INPUT_GUIDE

// Grid cell callbacks (UIGridView)
#define MCRF_DOC_ON_CELL_CLICK \
    "Cell click handler (Callable | None), called with (cell_pos: Vector, button: MouseButton, action: InputState) " \
    "for a press or release on a cell of this view. It runs before the view's on_click: a truthy return consumes the " \
    "click (on_click and the ancestors do not see it, and a consumed press captures the mouse for the grid); None or " \
    "False passes it to on_click, then up through the ancestors. Under the capture, a release made over the grid " \
    "reaches it too, one made elsewhere reaches on_click only. The wheel never reaches it (see on_scroll). " \
    "A subclass may define on_cell_click(self, cell_pos, button, action) instead." \
    MCRF_INPUT_GUIDE

#define MCRF_DOC_ON_CELL_ENTER \
    "Called with (cell_pos: Vector) when the pointer moves onto a cell of this view (Callable | None); " \
    "hovered_cell is already that cell. Hover rules apply: a drawable with a hover handler covering the grid " \
    "takes the pointer off its cells. The return value is not read. " \
    "A subclass may define on_cell_enter(self, cell_pos) instead." \
    MCRF_INPUT_GUIDE

#define MCRF_DOC_ON_CELL_EXIT \
    "Called with (cell_pos: Vector) when the pointer leaves a cell of this view (Callable | None); hovered_cell " \
    "is already the new cell, or None. The return value is not read. " \
    "A subclass may define on_cell_exit(self, cell_pos) instead." \
    MCRF_INPUT_GUIDE

#define MCRF_DOC_ON_ENTER \
    "Called with (pos: Vector) when the pointer starts hovering this drawable (Callable | None). " \
    "The hovered drawables are the topmost one under the pointer that has a hover handler (on_enter, on_exit or on_move) " \
    "and its ancestors; one without hover handlers does not block hover. Fired outermost first. " \
    "Hover cannot be consumed: the return value is not read. A subclass may define on_enter(self, pos) instead." \
    MCRF_INPUT_GUIDE

#define MCRF_DOC_ON_EXIT \
    "Called with (pos: Vector) when the pointer stops hovering this drawable (Callable | None): it moved off, " \
    "something with a hover handler now covers it, the drawable was hidden or removed (noticed at the next pointer event), " \
    "the window lost the pointer, or the scene stopped being current. Fired deepest first. " \
    "The return value is not read. A subclass may define on_exit(self, pos) instead." \
    MCRF_INPUT_GUIDE

#define MCRF_DOC_ON_MOVE \
    "Called with (pos: Vector) for each pointer motion while this drawable is hovered, or while it holds the " \
    "mouse capture wherever the pointer is (Callable | None). Called often: keep it fast. " \
    "The return value is not read. A subclass may define on_move(self, pos) instead." \
    MCRF_INPUT_GUIDE

#define MCRF_DOC_ON_SCROLL \
    "Mouse wheel handler (Callable | None), called with (pos: Vector, delta: Vector): pos in game coordinates, " \
    "delta in notches as floats, +y up and +x right, one axis per event. The wheel goes to the topmost drawable " \
    "under the pointer that has on_scroll (click-only and hover-only drawables do not block it), then to each " \
    "ancestor until one returns a truthy value; None or False passes it on. It never captures the mouse, never " \
    "moves hover or focus, and never reaches on_click. Inside a Grid's on_scroll, hovered_cell is the cell under the " \
    "pointer. A subclass may define on_scroll(self, pos, delta) instead." \
    MCRF_INPUT_GUIDE

#define MCRF_DOC_ON_KEY \
    "Keyboard handler while focused (Callable | None), called with (key: Key, action: InputState). " \
    "A key goes to the scene's on_key first; if that does not return a truthy value, it goes to the focused " \
    "drawable's on_key, then to each ancestor's, until one returns a truthy value. PRESSED, REPEATED and RELEASED " \
    "are routed separately; a key still held when the window loses focus gets its RELEASED then, with window.focused already False. A drawable with on_key (or on_text) and on_click takes the focus when clicked; " \
    "focus() gives it the focus from code. A subclass may define on_key(self, key, action) instead." \
    MCRF_INPUT_GUIDE

#define MCRF_DOC_ON_TEXT \
    "Text-entry handler while focused (Callable | None), called with (text: str). Routed as on_key is: the " \
    "scene's on_text first, then the focused drawable and its ancestors until one returns a truthy value. " \
    "The text of a keystroke whose key the scene's on_key consumed is not delivered here. " \
    "A subclass may define on_text(self, text) instead." \
    MCRF_INPUT_GUIDE

#define MCRF_DOC_ON_FOCUS \
    "Called with no arguments when this drawable gets its scene's keyboard focus, or when its scene becomes current " \
    "again while it holds it (Callable | None). The return value is not read. " \
    "A subclass may define on_focus(self) instead." \
    MCRF_INPUT_GUIDE

#define MCRF_DOC_ON_UNFOCUS \
    "Called with no arguments when this drawable loses its scene's keyboard focus (Callable | None): another " \
    "drawable was focused, unfocus() or scene.focused = None cleared it, a press landed on something that does not " \
    "take the focus, its scene stopped being current (the scene remembers the focus), or it was removed or hidden " \
    "(noticed at the next key, press, or read of focused). The return value is not read. " \
    "A subclass may define on_unfocus(self) instead." \
    MCRF_INPUT_GUIDE
