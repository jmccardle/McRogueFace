#pragma once
#include "Python.h"
#include "McRFPy_Doc.h"
#include "InputDocs.h"
#include "PyPositionHelper.h"
#include "PyWrap.h"
#include <memory>

class UIEntity;
typedef struct {
    PyObject_HEAD
    std::shared_ptr<UIEntity> data;
    PyObject* weakreflist;  // Weak reference support
} PyUIEntityObject;

class UIFrame;
typedef struct {
    PyObject_HEAD
    std::shared_ptr<UIFrame> data;
    PyObject* weakreflist;  // Weak reference support
} PyUIFrameObject;

class UICaption;
typedef struct {
    PyObject_HEAD
    std::shared_ptr<UICaption> data;
    PyObject* font;
    PyObject* weakreflist;  // Weak reference support
} PyUICaptionObject;

class GridData;
class UIGridView;
typedef struct {
    PyObject_HEAD
    std::shared_ptr<GridData> data;
    PyObject* weakreflist;  // Weak reference support
} PyGridDataObject;

class UISprite;
typedef struct {
    PyObject_HEAD
    std::shared_ptr<UISprite> data;
    PyObject* weakreflist;  // Weak reference support
} PyUISpriteObject;

// Common Python method implementations for UIDrawable-derived classes
// These template functions provide shared functionality for Python bindings

// move method implementation (#98)
template<typename T>
static PyObject* UIDrawable_move(T* self, PyObject* args, PyObject* kwds)
{
    float dx, dy;
    if (!PyPosition_ParseFloat(args, kwds, &dx, &dy)) {
        return NULL;
    }

    // dx and dy are finite floats, but position + delta can still leave float range (#540)
    if (!mcrf::require_finite((double)self->data->position.x + dx, "x") ||
        !mcrf::require_finite((double)self->data->position.y + dy, "y")) return NULL;
    self->data->move(dx, dy);
    Py_RETURN_NONE;
}

// resize method implementation (#98)
template<typename T>
static PyObject* UIDrawable_resize(T* self, PyObject* args, PyObject* kwds)
{
    float w, h;
    if (!PyPosition_ParseFloat(args, kwds, &w, &h)) {
        return NULL;
    }

    if (!self->data->checkSize({w, h})) return NULL;  // a Grid's camera invariant (#558)
    self->data->assignSize({w, h});  // #820: the setters' path (realigns, repaints)
    Py_RETURN_NONE;
}

// animate method implementation - shorthand for creating and starting animations
// This free function is implemented in UIDrawable.cpp
// We use a free function instead of UIDrawable::animate_helper to avoid incomplete type issues
class UIDrawable;
PyObject* UIDrawable_animate_impl(std::shared_ptr<UIDrawable> target, const char* type_name,
                                  PyObject* args, PyObject* kwds);

template<typename T>
static PyObject* UIDrawable_animate(T* self, PyObject* args, PyObject* kwds)
{
    return UIDrawable_animate_impl(self->data, Py_TYPE(self)->tp_name, args, kwds);
}

// #730: drawable.focus() / drawable.unfocus(). Free functions (UIDrawable.cpp), as for
// animate: UIDrawable is incomplete here.
PyObject* UIDrawable_focus_impl(const std::shared_ptr<UIDrawable>& target, bool focus);

template<typename T>
static PyObject* UIDrawable_focus(T* self, PyObject* Py_UNUSED(args))
{
    return UIDrawable_focus_impl(self->data, true);
}

template<typename T>
static PyObject* UIDrawable_unfocus(T* self, PyObject* Py_UNUSED(args))
{
    return UIDrawable_focus_impl(self->data, false);
}

// #730: drawable.to_local(pos) / to_global(pos) (UIDrawable.cpp).
PyObject* UIDrawable_convert_impl(const std::shared_ptr<UIDrawable>& target, PyObject* pos, bool to_local);

template<typename T>
static PyObject* UIDrawable_to_local(T* self, PyObject* pos)
{
    return UIDrawable_convert_impl(self->data, pos, true);
}

template<typename T>
static PyObject* UIDrawable_to_global(T* self, PyObject* pos)
{
    return UIDrawable_convert_impl(self->data, pos, false);
}

// Macro to add common UIDrawable methods to a method array (without animate - for base types)
// #185: Removed get_bounds method - use .bounds property instead
#define UIDRAWABLE_METHODS_BASE \
    {"move", (PyCFunction)UIDrawable_move<PyObjectType>, METH_VARARGS | METH_KEYWORDS, \
     MCRF_METHOD(Drawable, move, \
         MCRF_SIG("(dx, dy) or (delta)", "None"), \
         MCRF_DESC("Move the element by a relative offset."), \
         MCRF_ARGS_START \
         MCRF_ARG("dx", "Horizontal offset in pixels (or use delta)") \
         MCRF_ARG("dy", "Vertical offset in pixels (or use delta)") \
         MCRF_ARG("delta", "Offset as tuple, list, or Vector: (dx, dy)") \
         MCRF_NOTE("Accepts move(dx, dy), move((dx, dy)), move(Vector), or move(pos=(dx, dy)).") \
     )}, \
    {"resize", (PyCFunction)UIDrawable_resize<PyObjectType>, METH_VARARGS | METH_KEYWORDS, \
     MCRF_METHOD(Drawable, resize, \
         MCRF_SIG("(width, height) or (size)", "None"), \
         MCRF_DESC("Resize the element to new dimensions."), \
         MCRF_ARGS_START \
         MCRF_ARG("width", "New width in pixels (or use size)") \
         MCRF_ARG("height", "New height in pixels (or use size)") \
         MCRF_ARG("size", "Size as tuple, list, or Vector: (width, height)") \
         MCRF_NOTE("Accepts resize(w, h), resize((w, h)), resize(Vector), or resize(pos=(w, h)).") \
     )}

// Macro to add common UIDrawable methods to a method array (includes animate for UIDrawable derivatives)
#define UIDRAWABLE_METHODS \
    UIDRAWABLE_METHODS_BASE, \
    {"animate", (PyCFunction)UIDrawable_animate<PyObjectType>, METH_VARARGS | METH_KEYWORDS, \
     MCRF_METHOD(Drawable, animate, \
         MCRF_SIG("(property: str, target: Any, duration: float, easing=None, delta=False, loop=False, callback=None, conflict_mode='replace', hold=None)", "Animation"), \
         MCRF_DESC("Create and start an animation on this drawable's property."), \
         MCRF_ARGS_START \
         MCRF_ARG("property", "Name of the attribute to animate (e.g., 'x', 'pos', 'fill_color', 'opacity'), or one channel of a Color attribute ('fill_color.r')") \
         MCRF_ARG("target", "Target value, of the attribute's type: a number, a Vector or (x, y), a Color, (r, g, b[, a]) or a color string, an int (or list of ints to step through), or a str") \
         MCRF_ARG("duration", "Animation duration in seconds. 0 sets the value and runs the callback as soon as the animation starts: before animate() returns, or, queued behind another, when its turn comes") \
         MCRF_ARG("easing", "Easing function: Easing enum value, string name, or None for linear") \
         MCRF_ARG("delta", "If True, target is relative to current value; if False, target is absolute") \
         MCRF_ARG("loop", "If True, animation repeats from start when it reaches the end (default False)") \
         MCRF_ARG("callback", "Optional callable invoked when animation completes (not called for looping animations)") \
         MCRF_ARG("conflict_mode", "'replace' (default), 'queue', or 'error' if property already animating (or held by a running AnimationChain/AnimationGroup step, which 'replace' cancels: only that step). 'queue' waits for it, and for any queued before this one, to end; for a chain or group step it waits only for that step and is next in line: it takes the property when the step ends, and a step beginning on it in that same instant is cancelled instead (its time still runs out, later steps take it back); behind a looping plain animation it never runs until that one is stopped") \
         MCRF_ARG("hold", "Pose rate (#806): seconds each value is held, or None (default) for continuous. The value is sampled only at whole multiples of hold on the engine's animation clock (the time frames have advanced animations by, from 0 at startup), so animations with the same hold change on the same frames wherever they started; before the first multiple after the start it shows the start value, and the end value lands exactly at the end. Must be finite and at least one microsecond") \
         MCRF_RETURNS("Animation object for monitoring progress") \
         MCRF_RAISES("ValueError", "If the name is not an animatable attribute of this drawable") \
         MCRF_RAISES("TypeError", "If the target is not of the attribute's type, or hold is not a number or None") \
         MCRF_NOTE("This is a convenience method that creates an Animation, starts it, and adds it to the AnimationManager.") \
         MCRF_NOTE("A Grid camera value (zoom, size, center) whose END value is outside its limits raises ValueError; an elastic or back easing that overshoots a limit shows the limit value for those ticks, then rejoins its curve.") \
     )}, \
    {"focus", (PyCFunction)UIDrawable_focus<PyObjectType>, METH_NOARGS, \
     MCRF_METHOD(Drawable, focus, \
         MCRF_SIG("()", "None"), \
         MCRF_DESC("Give this drawable its scene's keyboard focus: keys and text that the scene's on_key / on_text do not consume come to its on_key / on_text, then bubble to its ancestors."), \
         MCRF_RAISES("RuntimeError", "If the drawable is not in a scene, or it or an ancestor is hidden") \
         MCRF_NOTE("The previously focused drawable's on_unfocus runs first, then this one's on_focus. A no-op if it is already focused. There is no Tab traversal: move the focus from your own on_key.") \
         MCRF_INPUT_GUIDE \
     )}, \
    {"unfocus", (PyCFunction)UIDrawable_unfocus<PyObjectType>, METH_NOARGS, \
     MCRF_METHOD(Drawable, unfocus, \
         MCRF_SIG("()", "None"), \
         MCRF_DESC("If this drawable has its scene's keyboard focus, clear it (on_unfocus runs). Otherwise nothing happens.") \
     )}, \
    {"to_local", (PyCFunction)UIDrawable_to_local<PyObjectType>, METH_O, \
     MCRF_METHOD(Drawable, to_local, \
         MCRF_SIG("(pos: Vector)", "Vector"), \
         MCRF_DESC("The point pos, in game coordinates (as on_click receives it), in this drawable's own local space: origin is at its pos, (0, 0) is its top-left (a Sprite's local units are texture pixels)."), \
         MCRF_ARGS_START \
         MCRF_ARG("pos", "A point in game coordinates: (x, y) or Vector") \
         MCRF_RETURNS("Vector: the same point in local coordinates") \
         MCRF_NOTE("The exact transform the click test uses: every ancestor's position, rotation and origin, a ScrollView's scroll, a Grid's camera and the scene's pos. to_global is its inverse.") \
         MCRF_INPUT_GUIDE \
     )}, \
    {"to_global", (PyCFunction)UIDrawable_to_global<PyObjectType>, METH_O, \
     MCRF_METHOD(Drawable, to_global, \
         MCRF_SIG("(pos: Vector)", "Vector"), \
         MCRF_DESC("The point pos, in this drawable's local space, in game coordinates (the space on_click's pos is in)."), \
         MCRF_ARGS_START \
         MCRF_ARG("pos", "A point in local coordinates: (x, y) or Vector") \
         MCRF_RETURNS("Vector: the same point in game coordinates") \
         MCRF_NOTE("The inverse of to_local. global_position is the parent's version of this applied to pos.") \
     )}, \
    {"realign", (PyCFunction)UIDrawable::py_realign, METH_NOARGS, \
     MCRF_METHOD(Drawable, realign, \
         MCRF_SIG("()", "None"), \
         MCRF_DESC("Reapply alignment relative to parent, useful for responsive layouts."), \
         MCRF_NOTE("Call this to recalculate position after parent changes size. " \
                   "For elements with align=None, this has no effect.") \
     )}

// Legacy macro for backwards compatibility - same as UIDRAWABLE_METHODS
#define UIDRAWABLE_METHODS_FULL UIDRAWABLE_METHODS

// Macro for handling alignment in constructors
// Usage: UIDRAWABLE_PROCESS_ALIGNMENT(self->data, align_obj, margin, horiz_margin, vert_margin)
// Returns -1 on error (suitable for use in tp_init functions)
#define UIDRAWABLE_PROCESS_ALIGNMENT(self_data, align_obj, margin, horiz_margin, vert_margin) \
    do { \
        if ((align_obj) && (align_obj) != Py_None) { \
            AlignmentType _align; \
            if (!PyAlignment::from_arg(align_obj, &_align)) { \
                return -1; \
            } \
            if (!UIDrawable::validateMargins(_align, margin, horiz_margin, vert_margin)) { \
                return -1; \
            } \
            (self_data)->align_type = _align; \
            (self_data)->align_margin = margin; \
            (self_data)->align_horiz_margin = horiz_margin; \
            (self_data)->align_vert_margin = vert_margin; \
        } \
    } while (0)

// Macro for auto-attaching a newly constructed UI drawable to a parent's children.
// Usage: UIDRAWABLE_ATTACH_TO_PARENT(parent_obj, self);
// parent_obj must be a Frame, Scene, or Grid (anything with a .children UICollection).
// Returns -1 on error (suitable for use in tp_init functions). No-op when parent_obj is null/None.
#define UIDRAWABLE_ATTACH_TO_PARENT(parent_obj, self) \
    do { \
        if ((parent_obj) && (parent_obj) != Py_None) { \
            if (!PyObject_TypeCheck((parent_obj), &mcrfpydef::PyUIFrameType) && \
                !PyObject_TypeCheck((parent_obj), &mcrfpydef::PySceneType) && \
                !PyObject_TypeCheck((parent_obj), &mcrfpydef::PyGridDataType) && \
                !PyObject_TypeCheck((parent_obj), &mcrfpydef::PyUIGridViewType)) { \
                PyErr_SetString(PyExc_TypeError, "parent must be a Frame, Scene, or Grid"); \
                return -1; \
            } \
            PyObject* _children = PyObject_GetAttrString((parent_obj), "children"); \
            if (!_children) { \
                return -1; \
            } \
            PyObject* _result = PyObject_CallMethod(_children, "append", "O", (PyObject*)(self)); \
            Py_DECREF(_children); \
            if (!_result) { \
                return -1; \
            } \
            Py_DECREF(_result); \
        } \
    } while (0)

// Property getters/setters for visible and opacity
template<typename T>
static PyObject* UIDrawable_get_visible(T* self, void* closure)
{
    return PyBool_FromLong(self->data->visible);
}

template<typename T>
static int UIDrawable_set_visible(T* self, PyObject* value, void* closure)
{
    if (!PyBool_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "visible must be a boolean");
        return -1;
    }
    const int truth_ = PyObject_IsTrue(value);
    if (truth_ < 0) return -1;
    self->data->assignVisible(truth_ != 0);  // #739: invalidates caching ancestors
    return 0;
}

template<typename T>
static PyObject* UIDrawable_get_opacity(T* self, void* closure)
{
    return PyFloat_FromDouble(self->data->opacity);
}

template<typename T>
static int UIDrawable_set_opacity(T* self, PyObject* value, void* closure)
{
    float opacity;
    if (!mcrf::to_float(value, opacity, "opacity")) return -1;  // #540 item 12
    
    self->data->assignOpacity(opacity);  // #426: clamps; shared with animation
    return 0;
}

// #730 (plan 6.1): draggable
template<typename T>
static PyObject* UIDrawable_get_draggable(T* self, void* closure)
{
    return PyBool_FromLong(self->data->draggable());
}

template<typename T>
static int UIDrawable_set_draggable(T* self, PyObject* value, void* closure)
{
    if (!value || !PyBool_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "draggable must be a boolean");
        return -1;
    }
    self->data->setDraggable(value == Py_True);
    return 0;
}

#define MCRF_DOC_DRAGGABLE \
    "Whether a left-button drag moves it (bool, default False). A draggable drawable takes clicks " \
    "(it is not click-through). A left press that reaches it unconsumed (on_click passed, or there is " \
    "none) is consumed and captures the mouse; while the button is held, it follows the pointer, " \
    "in its parent's coordinates, wherever the pointer goes; the release ends the drag. on_click sees the " \
    "press and the release (the drop) and can veto the drag by consuming the press; on_move runs after " \
    "each move, so it can clamp. No bounds. Setting False ends a drag in progress. On a widget, a press " \
    "the widget acts on keeps its action (a TreeView row, a ScrollView scrollbar) and the others drag; " \
    "a Button or TextArea acts on every press, so there the drag takes the left button instead."

// Macro to add common UIDrawable properties to a getsetters array
#define UIDRAWABLE_GETSETTERS \
    {"visible", (getter)UIDrawable_get_visible<PyObjectType>, (setter)UIDrawable_set_visible<PyObjectType>, \
     MCRF_PROPERTY(visible, \
         "Whether the object is visible (bool). " \
         "An invisible drawable and its children are not rendered and take no pointer input." \
     ), NULL}, \
    {"opacity", (getter)UIDrawable_get_opacity<PyObjectType>, (setter)UIDrawable_set_opacity<PyObjectType>, \
     MCRF_PROPERTY(opacity, \
         "Opacity level (0.0 = transparent, 1.0 = opaque). " \
         "Automatically clamped to valid range [0.0, 1.0]." \
     ), NULL}, \
    {"draggable", (getter)UIDrawable_get_draggable<PyObjectType>, (setter)UIDrawable_set_draggable<PyObjectType>, \
     MCRF_PROPERTY(draggable, MCRF_DOC_DRAGGABLE), NULL}

// #122 & #102: Macro for parent/global_position properties (requires closure with type enum)
// These need the PyObjectsEnum value in closure, so they're added separately in each class
#define UIDRAWABLE_PARENT_GETSETTERS(type_enum) \
    {"parent", (getter)UIDrawable::get_parent, (setter)UIDrawable::set_parent, \
     MCRF_PROPERTY(parent, \
         "Parent drawable. " \
         "Get: Returns the parent Frame/Grid if nested, or None if at scene level. " \
         "Set: Assign a Frame/Grid to reparent, or None to remove from parent." \
     ), (void*)type_enum}, \
    {"global_position", (getter)UIDrawable::get_global_pos, NULL, \
     MCRF_PROPERTY(global_position, \
         "Where pos is in game coordinates (Vector, read-only), the space on_click's pos is in: " \
         "every ancestor's position, rotation and origin, a ScrollView's scroll, a Grid's camera and the scene's pos applied. " \
         "For an unrotated drawable it equals to_global((0, 0)); to_local / to_global convert any point." \
     ), (void*)type_enum}, \
    {"bounds", (getter)UIDrawable::get_bounds_py, NULL, \
     MCRF_PROPERTY(bounds, \
         "Axis-aligned bounding box (tuple, read-only) as a (pos, size) pair of Vectors: (Vector(x, y), Vector(width, height)). " \
         "It is the box of what is drawn, in its parent's coordinates, rotation included, and its corner is not always pos: " \
         "a Frame (its box, not its outline), Sprite, Grid or Viewport3D starts at pos; a Circle is centred on pos (the outline included); " \
         "an Arc's box is its sector around pos (thickness included); " \
         "a Line's box surrounds its endpoints widened by thickness, around pos (its midpoint); " \
         "a Caption's box is its glyphs, which start past pos by their bearing (turned, the box of its turned glyph box). A click inside the box, on the shape, hits it. " \
         "w, h and size stay the unrotated size." \
     ), (void*)type_enum}, \
    {"global_bounds", (getter)UIDrawable::get_global_bounds_py, NULL, \
     MCRF_PROPERTY(global_bounds, \
         "Axis-aligned bounding box in screen coordinates (tuple, read-only) as a (pos, size) pair of Vectors: (Vector(x, y), Vector(width, height)). " \
         "It is the box of what is drawn, as bounds is, but through every ancestor: the drawable's own shape taken through the same transform as global_position " \
         "(each ancestor's position, rotation and origin, a ScrollView's scroll, a Grid's camera, the scene's pos), so it stays tight under turned parents " \
         "(a Circle keeps 2r x 2r; a Line, an Arc, a Frame are their exact turned shape's box; a Caption is its turned glyph box). " \
         "With no turned or zoomed ancestor it is bounds moved by the chain, size exact; with no parent and the scene at (0, 0) it equals bounds." \
     ), (void*)type_enum}, \
    {"on_enter", (getter)UIDrawable::get_on_enter, (setter)UIDrawable::set_on_enter, \
     MCRF_PROPERTY(on_enter, \
         MCRF_DOC_ON_ENTER \
     ), (void*)type_enum}, \
    {"on_exit", (getter)UIDrawable::get_on_exit, (setter)UIDrawable::set_on_exit, \
     MCRF_PROPERTY(on_exit, \
         MCRF_DOC_ON_EXIT \
     ), (void*)type_enum}, \
    {"hovered", (getter)UIDrawable::get_hovered, NULL, \
     MCRF_PROPERTY(hovered, \
         "Whether the pointer is hovering this drawable (bool, read-only): it is the topmost drawable under the " \
         "pointer that has a hover handler, an ancestor of it, or a drawable without hover handlers above it " \
         "that contains the pointer. Set before on_enter / on_exit run." \
     ), (void*)type_enum}, \
    {"on_move", (getter)UIDrawable::get_on_move, (setter)UIDrawable::set_on_move, \
     MCRF_PROPERTY(on_move, \
         MCRF_DOC_ON_MOVE \
     ), (void*)type_enum}, \
    {"on_scroll", (getter)UIDrawable::get_on_scroll, (setter)UIDrawable::set_on_scroll, \
     MCRF_PROPERTY(on_scroll, \
         MCRF_DOC_ON_SCROLL \
     ), (void*)type_enum}, \
    {"on_key", (getter)UIDrawable::get_on_key, (setter)UIDrawable::set_on_key, \
     MCRF_PROPERTY(on_key, \
         MCRF_DOC_ON_KEY \
     ), (void*)type_enum}, \
    {"on_text", (getter)UIDrawable::get_on_text, (setter)UIDrawable::set_on_text, \
     MCRF_PROPERTY(on_text, \
         MCRF_DOC_ON_TEXT \
     ), (void*)type_enum}, \
    {"on_focus", (getter)UIDrawable::get_on_focus, (setter)UIDrawable::set_on_focus, \
     MCRF_PROPERTY(on_focus, \
         MCRF_DOC_ON_FOCUS \
     ), (void*)type_enum}, \
    {"on_unfocus", (getter)UIDrawable::get_on_unfocus, (setter)UIDrawable::set_on_unfocus, \
     MCRF_PROPERTY(on_unfocus, \
         MCRF_DOC_ON_UNFOCUS \
     ), (void*)type_enum}, \
    {"focused", (getter)UIDrawable::get_focused, NULL, \
     MCRF_PROPERTY(focused, \
         "Whether this drawable has its scene's keyboard focus (bool, read-only). " \
         "Reading it ends a focus whose drawable was removed or hidden." \
     ), (void*)type_enum}

// Alignment system - automatic positioning relative to parent bounds
#define UIDRAWABLE_ALIGNMENT_GETSETTERS(type_enum) \
    {"align", (getter)UIDrawable::get_align, (setter)UIDrawable::set_align, \
     MCRF_PROPERTY(align, \
         "Alignment relative to parent bounds (Alignment enum or None). " \
         "When set, pos is recalculated when the parent is assigned or resized, on realign(), and when " \
         "align, a margin, origin or the drawable's own size changes (a Caption's text, font_size, outline or " \
         "baseline; a Sprite's scale or texture; w / h; a radius or thickness; animations included). Alignment " \
         "places the box at rotation 0 (a Circle's or Line's extent; a Caption's line box: its advance wide, from " \
         "the first line's top, ascent above its baseline, to the last line's descent, so captions of one font and " \
         "size share a baseline; its bounds stay the ink), so pos is that box's top-left plus S * origin: an origin " \
         "never moves an aligned drawable, and rotation turns it about origin in place. Writing pos moves it until " \
         "the next realignment. Set to None to disable alignment and use manual positioning." \
     ), (void*)type_enum}, \
    {"margin", (getter)UIDrawable::get_margin, (setter)UIDrawable::set_margin, \
     MCRF_PROPERTY(margin, \
         "General margin from edge when aligned (float). " \
         "Applied to both horizontal and vertical edges unless overridden. " \
         "Invalid for CENTER alignment (raises ValueError)." \
     ), (void*)type_enum}, \
    {"horiz_margin", (getter)UIDrawable::get_horiz_margin, (setter)UIDrawable::set_horiz_margin, \
     MCRF_PROPERTY(horiz_margin, \
         "Horizontal margin override (float, 0 = use general margin). " \
         "Invalid for vertically-centered alignments (TOP_CENTER, BOTTOM_CENTER, CENTER)." \
     ), (void*)type_enum}, \
    {"vert_margin", (getter)UIDrawable::get_vert_margin, (setter)UIDrawable::set_vert_margin, \
     MCRF_PROPERTY(vert_margin, \
         "Vertical margin override (float, 0 = use general margin). " \
         "Invalid for horizontally-centered alignments (CENTER_LEFT, CENTER_RIGHT, CENTER)." \
     ), (void*)type_enum}

// Rotation support - rotation angle and transform origin
#define UIDRAWABLE_ROTATION_GETSETTERS(type_enum) \
    {"rotation", (getter)UIDrawable::get_rotation, (setter)UIDrawable::set_rotation, \
     MCRF_PROPERTY(rotation, \
         "Rotation angle in degrees (float), clockwise about pos, where origin is placed: a local point p is drawn at " \
         "pos + R(rotation)(S(p - origin)), S a Sprite's scale (1 for every other type). Rendering, clicks, hover, " \
         "the wheel and bounds all follow it. It applies to children too: a Frame's children turn with it about " \
         "origin (#812); to keep one upright, make it a sibling. Animatable." \
     ), (void*)type_enum}, \
    {"origin", (getter)UIDrawable::get_origin, (setter)UIDrawable::set_origin, \
     MCRF_PROPERTY(origin, \
         "Anchor point (Vector), in local unscaled units: the point of the drawable that pos places, and that " \
         "rotation and scale turn and grow it about. Local (0, 0) is the top-left (a Circle's or Arc's centre, " \
         "a Line's midpoint); a Sprite's origin is in texture pixels. Default (0, 0): pos is the top-left. " \
         "Set it to the centre, (w/2, h/2), to centre the drawable on pos and turn it in place. A Frame's children " \
         "stay in its local space, so they turn about origin with it." \
         MCRF_INPUT_GUIDE \
     ), (void*)type_enum}

// #106: Shader support - GPU-accelerated visual effects
#define UIDRAWABLE_SHADER_GETSETTERS(type_enum) \
    {"shader", (getter)UIDrawable::get_shader, (setter)UIDrawable::set_shader, \
     MCRF_PROPERTY(shader, \
         "Shader for GPU visual effects (Shader or None). " \
         "When set, the drawable is rendered through the shader program. " \
         "Set to None to disable shader effects." \
     ), (void*)type_enum}, \
    {"uniforms", (getter)UIDrawable::get_uniforms, NULL, \
     MCRF_PROPERTY(uniforms, \
         "Collection of shader uniforms (read-only access to collection). " \
         "Set uniforms via dict-like syntax: drawable.uniforms['name'] = value. " \
         "Supports float, vec2/3/4 tuples, PropertyBinding, and CallableBinding." \
     ), (void*)type_enum}

// UIEntity specializations are defined in UIEntity.cpp after UIEntity class is complete
