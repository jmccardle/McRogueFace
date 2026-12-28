#pragma once
#include "ChildZ.h"
#include "Common.h"
#include "render/RenderContext.h"   // #755: what render() draws through
#include "render/Geometry.h"        // #755 S5: render::Sprite (the cache composite)
#include "Python.h"
#include "structmember.h"
#include "Resources.h"
#include <cstring>
#include <list>
#include <memory>
#include <optional>

#include "PyCallable.h"
#include "InputEvent.h"
#include "PyTexture.h"
#include "PyColor.h"
#include "PyWrap.h"
#include "PyVector.h"
#include "PyFont.h"
#include "PyAlignment.h"

#include "Resources.h"
#include "UIBase.h"

// Forward declarations for shader support (#106)
class UniformCollection;
// PyShaderObject is a typedef, forward declare as a struct with explicit typedef
typedef struct PyShaderObjectStruct PyShaderObject;

class UIFrame; class UICaption; class UISprite; class UIEntity; class GridData; class Scene;

enum PyObjectsEnum : int
{
    UIFRAME = 1,
    UICAPTION,
    UISPRITE,
    // #361: no UIGRID. GridData is not a UIDrawable, so it has no derived_type()
    // and can never appear in a scene graph. Every grid node IS a UIGRIDVIEW.
    UILINE,
    UICIRCLE,
    UIARC,
    UIPARTICLEEMITTER,  // #107
    UIVIEWPORT3D,
    UIGRIDVIEW,  // #252: rendering view for GridData
    UITEXTAREA,  // #730: TextArea (log and document modes)
    UITEXTINPUT, // #730: TextInput (UITextArea in input mode)
    UIBUTTON,    // #730: Button
    UIPANEL,     // #730: Panel
    UINATIVE,    // #730: engine-owned native drawables (mcrf::Tooltip): never wrapped (to_python refuses)
    UISCROLLVIEW,  // #730: ScrollView (a UIFrame subclass; Python: a Frame subtype)
    UITREEVIEW,    // #730: TreeView
};

// #730: the kinds whose C++ class is UIFrame or derives from it (children, children_z, ...).
inline bool isFrameKind(PyObjectsEnum t) { return t == PyObjectsEnum::UIFRAME || t == PyObjectsEnum::UISCROLLVIEW; }

class UIDrawable
{
public:
    // Draws this drawable in its parent's space, which is ctx.transform() * translate(offset)
    // (#812: a turned ancestor has pushed its transform; see enterChildSpace and
    // RenderContext.h's transform-stack note).
    virtual void render(mcrf::Vector2f, mcrf::render::RenderContext&) = 0;
    virtual PyObjectsEnum derived_type() = 0;

    // #730: the input callables assigned through the properties (on_click, on_enter, ...), in one
    // lazily allocated block: most drawables have none. Reported by traverseOwned()/clearOwned()
    // (#441). A held callable is never None: assigning None drops it.
    struct InputHooks {
        std::unique_ptr<PyClickCallable> click;
        std::unique_ptr<PyHoverCallable> enter;   // #140, #230 - position-only
        std::unique_ptr<PyHoverCallable> exit;    // #140, #230 - position-only
        std::unique_ptr<PyHoverCallable> move;    // #141, #230 - position-only
        std::unique_ptr<PyCallable> scroll;       // #730 - on_scroll(pos, delta)
        std::unique_ptr<PyCallable> key;          // #730 - on_key(key, action), focus chain
        std::unique_ptr<PyCallable> text;         // #730 - on_text(text), focus chain
        std::unique_ptr<PyCallable> focus;        // #730 - on_focus()
        std::unique_ptr<PyCallable> unfocus;      // #730 - on_unfocus()
        InputHooks() = default;
        InputHooks(const InputHooks& other);      // deep copy (UIDrawable's copy semantics)
    };
    std::unique_ptr<InputHooks> input_hooks;
    InputHooks& hooks();                          // allocates the block on first use
    PyClickCallable* clickCallable() const { return input_hooks ? input_hooks->click.get() : nullptr; }
    PyHoverCallable* enterCallable() const { return input_hooks ? input_hooks->enter.get() : nullptr; }
    PyHoverCallable* exitCallable() const { return input_hooks ? input_hooks->exit.get() : nullptr; }
    PyHoverCallable* moveCallable() const { return input_hooks ? input_hooks->move.get() : nullptr; }
    PyCallable* scrollCallable() const { return input_hooks ? input_hooks->scroll.get() : nullptr; }
    PyCallable* keyCallable() const { return input_hooks ? input_hooks->key.get() : nullptr; }
    PyCallable* textCallable() const { return input_hooks ? input_hooks->text.get() : nullptr; }
    PyCallable* focusCallable() const { return input_hooks ? input_hooks->focus.get() : nullptr; }
    PyCallable* unfocusCallable() const { return input_hooks ? input_hooks->unfocus.get() : nullptr; }

    // #730: the kinds of input this drawable HANDLES now, one mcrf::inputBit per InputKind: a
    // property callable is set, or its Python subclass defines the method (class MRO or instance
    // __dict__, pythonHandlers()). Handling a kind is what makes a drawable a target for it
    // (InputRouter's hit-test: per-kind opacity). Runs no Python code. Overrides OR in their own.
    virtual unsigned inputInterest() const;
    // Kinds this drawable observes natively without being a target for them (Grid: hover).
    virtual unsigned inputTracks() const { return 0; }
    // #730 (plan-730 §1.2): a press whose target is this drawable leaves the keyboard focus where
    // it is (a Button: clicking a toolbar button keeps typing in the text field).
    virtual bool keepsFocusOnPress() const { return false; }
    // #730: a mouse-button press whose hit path runs through this drawable (it or a descendant
    // is under the pointer), told before the press is dispatched, whoever then consumes it. An
    // observation, not an event: C++ only (never Python), it cannot consume, and it must not
    // change the tree's membership. A Panel raises itself here, so a press its content takes
    // still brings it to the front.
    virtual void pressWithin(const mcrf::InputEvent& ev) { (void)ev; }
    // #730: receive one event the router delivers (ev.local is in this drawable's local space,
    // ev.target is the deepest node of the path, ev.over is false for a captured event made
    // elsewhere). Consumed or Failed stops the bubble (mcrf::InputResult). Default: pythonInput.
    // Must not return with a Python error set.
    virtual mcrf::InputResult onInput(const mcrf::InputEvent& ev);
    // #730 (plan 6.1): drag with the left button. A draggable drawable is click-opaque (its
    // interest has MouseButton and MouseMove); a left press that reaches it unconsumed (its
    // on_click passed, or it has none) is consumed, so it captures the mouse (#590); captured
    // motion moves it by the pointer delta in its parent's space (the grabbed point stays under
    // the pointer, rotation included), before on_move runs (a game clamps there); the left
    // release ends it. No bounds. Under the engine overlay a move calls markHoverDirty().
    // Overrides of onInput that end in UIDrawable::onInput get it for free.
    bool draggable() const { return draggable_; }
    void setDraggable(bool on);                   // off ends a drag in progress
    bool dragging() const { return dragging_; }
    // #730: the children the hit-test descends into, in draw order (sorted by z_index first if
    // that is pending, as render() would), or null for a drawable that has none.
    virtual std::shared_ptr<std::vector<std::shared_ptr<UIDrawable>>> inputChildren() { return nullptr; }
    // #730: `child`, whose parent is this drawable, is leaving it (removeFromParent). An owner
    // that keeps such children outside a Frame's or GridView's children vector (a Panel's
    // content and title-bar buttons) drops it here. Called before the parent link is cleared.
    virtual void releaseChild(UIDrawable* child) {}
    // #730: whether the hit-test descends into the children at `local` (this drawable's local
    // space). False keeps them from a region the drawable handles itself (a ScrollView's
    // scrollbars): there the drawable is tested as if it had no children.
    virtual bool childrenHitAt(mcrf::Vector2f local) const { return true; }
    // Sort a children vector by z_index (stable: equal z keeps insertion order) if `need_sort`,
    // and clear it: the order render() draws, and the hit-test tests, them in.
    static void sortByZIndex(std::vector<std::shared_ptr<UIDrawable>>& kids, bool& need_sort);

    // #730: the Python handler names, one bit each, as pythonHandlers() reports them.
    enum Handler : unsigned {
        H_ON_CLICK = 1u << 0, H_ON_ENTER = 1u << 1, H_ON_EXIT = 1u << 2, H_ON_MOVE = 1u << 3,
        H_ON_CELL_CLICK = 1u << 4, H_ON_CELL_ENTER = 1u << 5, H_ON_CELL_EXIT = 1u << 6,
        H_ON_SCROLL = 1u << 7,
        H_ON_KEY = 1u << 8, H_ON_TEXT = 1u << 9, H_ON_FOCUS = 1u << 10, H_ON_UNFOCUS = 1u << 11,
    };
    static constexpr int kHandlerCount = 12;
    static const char* handlerName(int i);        // the attribute name of bit (1 << i)
    // The handler methods its Python subclass gives this drawable now: looked up as attribute
    // lookup would find them (the first class in the MRO that has the name, unless the instance
    // __dict__ shadows a non-data attribute there), without running any Python code. 0 for a
    // drawable whose wrapper is not a Python subclass. The class part is cached per drawable,
    // keyed by the wrapper's type, its version tag and the handler epoch; the instance
    // __dict__ is read every time.
    unsigned pythonHandlers() const;
    // The metaclass hook (McRFPy_API.cpp) calls this when a handler name or __bases__ changes on
    // any drawable class: every cached class lookup, subclasses' included, is redone.
    static void handlerClassesChanged() { ++handler_epoch; }
    static bool isHandlerName(const char* name);
    // Call the subclass method `name` with `args` (a borrowed tuple). Fetched at call time.
    // `what` names it in the error report (nullptr: the generic callback report). Pass when no
    // callable method is found; otherwise the handler's result under the one return rule.
    mcrf::InputResult callPythonMethod(const char* name, PyObject* args, const char* what = nullptr);

    void click_register(PyObject*);
    void click_unregister();

    // asGridData: non-null only for drawables that own or view grid data.
    // (#357 find/findAll uses this same primitive.)
    virtual GridData* asGridData() { return nullptr; }

    // #140 - Mouse enter/exit callbacks
    void on_enter_register(PyObject*);
    void on_enter_unregister();
    void on_exit_register(PyObject*);
    void on_exit_unregister();

    // #141 - Mouse move callback
    void on_move_register(PyObject*);
    void on_move_unregister();
    // #730 - the wheel: on_scroll(pos: Vector, delta: Vector)
    void on_scroll_register(PyObject*);
    void on_scroll_unregister();
    // #730 - keyboard focus: on_key, on_text, on_focus, on_unfocus (all four dropped at once)
    void focus_hooks_unregister();

    // #140, #730: on the window's hover path or in its passive set (PyScene::routeHover)
    bool hovered = false;

    UIDrawable();
    virtual ~UIDrawable();
    
    // Copy constructor and assignment operator
    UIDrawable(const UIDrawable& other);
    UIDrawable& operator=(const UIDrawable& other);
    
    // Move constructor and assignment operator
    UIDrawable(UIDrawable&& other) noexcept;
    UIDrawable& operator=(UIDrawable&& other) noexcept;

    static PyObject* get_click(PyObject* self, void* closure);
    static int set_click(PyObject* self, PyObject* value, void* closure);
    // #140 - Python API for on_enter/on_exit callbacks
    static PyObject* get_on_enter(PyObject* self, void* closure);
    static int set_on_enter(PyObject* self, PyObject* value, void* closure);
    static PyObject* get_on_exit(PyObject* self, void* closure);
    static int set_on_exit(PyObject* self, PyObject* value, void* closure);
    static PyObject* get_hovered(PyObject* self, void* closure);
    // #141 - Python API for on_move callback
    static PyObject* get_on_move(PyObject* self, void* closure);
    static int set_on_move(PyObject* self, PyObject* value, void* closure);
    // #730 - Python API for on_scroll callback
    static PyObject* get_on_scroll(PyObject* self, void* closure);
    static int set_on_scroll(PyObject* self, PyObject* value, void* closure);
    // #730 - keyboard focus: on_key, on_text, on_focus, on_unfocus (closure: the type enum)
    static PyObject* get_on_key(PyObject* self, void* closure);
    static int set_on_key(PyObject* self, PyObject* value, void* closure);
    static PyObject* get_on_text(PyObject* self, void* closure);
    static int set_on_text(PyObject* self, PyObject* value, void* closure);
    static PyObject* get_on_focus(PyObject* self, void* closure);
    static int set_on_focus(PyObject* self, PyObject* value, void* closure);
    static PyObject* get_on_unfocus(PyObject* self, void* closure);
    static int set_on_unfocus(PyObject* self, PyObject* value, void* closure);
    static PyObject* get_focused(PyObject* self, void* closure);
    // #730 - drawable.focus() / drawable.unfocus() (UIDRAWABLE_METHODS)
    static PyObject* py_focus(const std::shared_ptr<UIDrawable>& self);
    static PyObject* py_unfocus(const std::shared_ptr<UIDrawable>& self);
    // #730: the scene this drawable is in (through its top ancestor's scene link), or null.
    std::shared_ptr<Scene> owningScene() const;
    static PyObject* get_int(PyObject* self, void* closure);
    static int set_int(PyObject* self, PyObject* value, void* closure);
    static PyObject* get_name(PyObject* self, void* closure);
    static int set_name(PyObject* self, PyObject* value, void* closure);
    
    // Common position getters/setters for Python API
    static PyObject* get_float_member(PyObject* self, void* closure);
    static int set_float_member(PyObject* self, PyObject* value, void* closure);
    static PyObject* get_pos(PyObject* self, void* closure);
    static int set_pos(PyObject* self, PyObject* value, void* closure);

    // Rotation getters/setters for Python API
    static PyObject* get_size_vec(PyObject* self, void* closure);
    static int set_size_vec(PyObject* self, PyObject* value, void* closure);
    static PyObject* get_rotation(PyObject* self, void* closure);
    static int set_rotation(PyObject* self, PyObject* value, void* closure);
    static PyObject* get_origin(PyObject* self, void* closure);
    static int set_origin(PyObject* self, PyObject* value, void* closure);

    // #221 - Grid coordinate properties (only valid when the parent is a Grid/UIGridView)
    static PyObject* get_grid_pos(PyObject* self, void* closure);
    static int set_grid_pos(PyObject* self, PyObject* value, void* closure);
    static PyObject* get_grid_size(PyObject* self, void* closure);
    static int set_grid_size(PyObject* self, PyObject* value, void* closure);
    
    // Z-order for rendering (lower values rendered first, higher values on top)
    int z_index = 0;
    // #552: true once a z_index was chosen (setter, constructor argument, animation). A collection
    // append only assigns the next free z_index (insertion order) to a drawable that has none.
    bool z_index_explicit = false;
    // The ChildZ of the collection this drawable is a member of (scene, Frame or Grid), or nullptr.
    ChildZ* ownerZ() const;
    // Report a z_index change (z_index already holds the new value) to the owner's ChildZ.
    void noteZChanged(int old_z);
    
    // Notification for z_index changes
    void notifyZIndexChanged();
    void markParentChildrenNeedSort();   // #552
    // tp_init: store the constructor's z_index; `kwlist` is the nullptr-terminated keyword list.
    void initZIndex(int z, PyObject* args, PyObject* kwds, const char* const* kwlist);
    
    // Name for finding elements
    std::string name;

    // Position in pixel coordinates (moved from derived classes)
    mcrf::Vector2f position;

    // Rotation in degrees (clockwise around origin)
    float rotation = 0.0f;

    // The anchor (#692): the local point (unscaled units) that `position` places, and that
    // rotation and scale turn and grow the drawable about.
    mcrf::Vector2f origin;

    // Parent-child hierarchy (#122)
    std::weak_ptr<UIDrawable> parent;

    // Scene parent tracking (#183): the scene whose children this is, if top-level.
    // The scene itself, not its name (#464): a name can be given to another scene,
    // and the old scene's children must stay with the old scene.
    std::weak_ptr<Scene> parent_scene;

    // Set the parent of this drawable (called by collections when adding)
    void setParent(std::shared_ptr<UIDrawable> new_parent);

    // #442: may `child` become a child of `new_parent`? False, with ValueError set,
    // when `new_parent` is `child` or one of its descendants: the parent chain would
    // loop and every upward walk (markContentDirty, global position, alignment)
    // would recurse forever. Every path that links a child calls this BEFORE it
    // mutates anything; a null parent (scene collection) always may.
    static bool canAdopt(const std::shared_ptr<UIDrawable>& new_parent, const UIDrawable* child);

    // Set the parent scene (called by UICollection when adding to scene)
    void setParentScene(const std::weak_ptr<Scene>& scene);

    // Get the parent drawable (returns nullptr if no parent or expired)
    std::shared_ptr<UIDrawable> getParent() const;

    // Remove this drawable from its current parent's children (or scene)
    void removeFromParent();

    // #373: strong ref to this drawable's Python wrapper, held for exactly as long as
    // the drawable is a member of a children collection (a Frame's, a GridView's, or a
    // Scene's). PythonObjectCache holds only weakrefs, so without this a subclass
    // wrapper that Python stops referencing is collected while C++ still owns the
    // object -- and the next .parent / find() / indexing lookup misses the cache and
    // hands back a freshly allocated BASE-type wrapper, silently dropping the subclass
    // and every attribute the user set on it.
    //
    // Membership is the boundary, exactly as grid membership is for UIEntity (#266).
    // It is represented by the parent link, so the pin is re-evaluated in setParent()
    // and setParentScene() -- the two choke points every collection mutator goes
    // through -- and by pyobject_for() when it makes a wrapper for a contained object.
    // #443: plain wrappers are pinned too. Otherwise a contained object with a live
    // wrapper has two owners (its collection and that wrapper), neither of which can
    // report its callbacks to the cycle collector (#441), so a cycle through it leaks.
    //
    // The pin is a reference cycle (wrapper -> shared_ptr -> drawable -> wrapper) that
    // Python's GC cannot see through the C++ side, so it MUST be released on the way
    // out. Every exit is covered: unlinking calls setParent(nullptr), and an owner
    // destroyed while still holding children releases its children's pins first.
    mcrf::PyIdentityPin py_identity;

    // Acquire or drop py_identity to match the current parent link. Idempotent.
    void updatePyIdentityPin();

    // Unconditionally drop the pin. Called by an owner tearing down its children vector.
    void releasePyIdentity();

    // #373: an owner (Frame, GridView, Scene) destroyed while it still holds children
    // must drop their pins. Nothing calls setParent(nullptr) on that path -- the vector
    // simply dies -- so without this the wrapper <-> drawable cycle would strand the
    // entire subtree in memory. Releasing a child's pin cannot free it here: the vector
    // still holds a strong ref. It dies with the vector, and its own destructor then
    // releases the next level down.
    static void releaseChildPins(const std::shared_ptr<std::vector<std::shared_ptr<UIDrawable>>>& children);

    // #441: report to / drop for the cycle collector the Python objects this drawable
    // owns: its callbacks, plus whatever its children own. Only called once the caller
    // has established exclusive ownership (mcrf::owns_exclusively, PyWrap.h). Types
    // with more Python state (children, cell callbacks, a cached wrapper) extend these.
    virtual int traverseOwned(visitproc visit, void* arg);
    virtual void clearOwned();

    // tp_traverse / tp_clear for every drawable wrapper type. Templates so use_count()
    // is read on the wrapper's own shared_ptr: converting it to shared_ptr<UIDrawable>
    // would make a temporary copy and count one owner too many.
    template <typename T>
    static int traverseWrapper(PyObject* self, const std::shared_ptr<T>& data,
                               visitproc visit, void* arg) {
        if (!data || !mcrf::owns_exclusively(data.use_count(), data->py_identity.holds(self) ? 1 : 0))
            return 0;
        return data->traverseOwned(visit, arg);
    }
    template <typename T>
    static int clearWrapper(PyObject* self, const std::shared_ptr<T>& data) {
        if (data && mcrf::owns_exclusively(data.use_count(), data->py_identity.holds(self) ? 1 : 0))
            data->clearOwned();
        return 0;
    }

    // A children vector's share, for the Frame / GridView (owner) or Scene (scene) that
    // holds it. A pinned child is reported through its pin (its own wrapper reports what
    // it holds); an unwrapped child that only the vector owns is descended into.
    static int traverseChildren(const std::shared_ptr<std::vector<std::shared_ptr<UIDrawable>>>& children,
                                const UIDrawable* owner, const Scene* scene,
                                visitproc visit, void* arg);
    static void clearChildren(const std::shared_ptr<std::vector<std::shared_ptr<UIDrawable>>>& children,
                              const UIDrawable* owner, const Scene* scene);

    // Get the global (game) position of `pos`: the parent chain's transform, as drawn and
    // hit-tested (#102, #730: rotation/origin, a ScrollView's scroll, a Grid's camera, scene.pos).
    mcrf::Vector2f get_global_position() const;

    // #730: coordinate spaces, ONE implementation for the click test's chain (mcrf::globalToLocal),
    // Python's to_local / to_global, global_position / global_bounds and TreeView.node_at.
    // Game coordinates: what on_click's pos is in (the scene's space, scene.pos included).
    // Root space: the space of the root's members (game coordinates less the scene's pos; window
    // pixels under the engine overlay). Local space: ev.local's (see localToParentPoint).
    mcrf::Vector2f rootToLocal(mcrf::Vector2f p) const;      // root space -> local
    mcrf::Vector2f localToRoot(mcrf::Vector2f local) const;  // local -> root space
    mcrf::Vector2f sceneOffset() const;                    // the pos of the scene holding it (else 0)
    mcrf::Vector2f globalToLocal(mcrf::Vector2f game) const { return rootToLocal(game - sceneOffset()); }
    mcrf::Vector2f localToGlobal(mcrf::Vector2f local) const { return localToRoot(local) + sceneOffset(); }
    // A point in this drawable's PARENT space (where `position` is) in game coordinates.
    mcrf::Vector2f parentSpaceToGlobal(mcrf::Vector2f p) const;

    // #369: the single cache-aware C++ -> Python wrapper conversion for drawables.
    // Returns the live wrapper for this drawable if one exists (preserving object
    // identity and any Python subclass), otherwise allocates one and registers it.
    // Returns a new reference, or nullptr with an exception set.
    static PyObject* pyobject_for(std::shared_ptr<UIDrawable> drawable);

    // Python API for parent/global_position
    static PyObject* get_parent(PyObject* self, void* closure);
    static int set_parent(PyObject* self, PyObject* value, void* closure);
    static PyObject* get_global_pos(PyObject* self, void* closure);

    // Python API for hit testing (#138)
    static PyObject* get_bounds_py(PyObject* self, void* closure);
    static PyObject* get_global_bounds_py(PyObject* self, void* closure);

    // Alignment system - position children relative to parent bounds
    AlignmentType align_type = AlignmentType::NONE;
    float align_margin = 0.0f;         // General margin for all edges
    float align_horiz_margin = -1.0f;  // Horizontal margin override (-1 = use align_margin)
    float align_vert_margin = -1.0f;   // Vertical margin override (-1 = use align_margin)

    // Apply alignment: recalculate position from parent bounds
    void applyAlignment();

    // #820: THE notification that the box alignment places changed (its size, or where it sits
    // relative to `position`: origin, a Caption's text or metrics, a Sprite's scale or texture,
    // a shape's radius or thickness, w / h). Every setter and animation path that changes what
    // alignmentBounds() returns calls this, never applyAlignment() itself. It realigns an aligned
    // drawable and does nothing for one that is not aligned.
    void layoutChanged();

    // #820: the box alignment places, in parent coordinates for the current `position`, at
    // rotation 0 and origin (0, 0). layoutBounds() for every kind but a Caption, whose aligned
    // box is its font's line box (UICaption::lineBox), not the ink box `bounds` reports.
    virtual mcrf::FloatRect alignmentBounds() const { return layoutBounds(); }

    // User-callable realignment: reapply alignment to self (useful for responsive layouts)
    void realign();

    // Python API: realign method
    static PyObject* py_realign(PyObject* self, PyObject* args);

    // Setters that trigger realignment
    void setAlignment(AlignmentType align);
    AlignmentType getAlignment() const { return align_type; }

    // Python API for alignment properties
    static PyObject* get_align(PyObject* self, void* closure);
    static int set_align(PyObject* self, PyObject* value, void* closure);
    static PyObject* get_margin(PyObject* self, void* closure);
    static int set_margin(PyObject* self, PyObject* value, void* closure);
    static PyObject* get_horiz_margin(PyObject* self, void* closure);
    static int set_horiz_margin(PyObject* self, PyObject* value, void* closure);
    static PyObject* get_vert_margin(PyObject* self, void* closure);
    static int set_vert_margin(PyObject* self, PyObject* value, void* closure);

    // Validate margin settings (raises ValueError for invalid combinations)
    static bool validateMargins(AlignmentType align, float margin, float horiz_margin, float vert_margin, bool set_error = true);

    // New properties for Phase 1
    bool visible = true;      // #87 - visibility flag
    float opacity = 1.0f;     // #88 - opacity (0.0 = transparent, 1.0 = opaque)
    
    // Geometry (#692, #730). ONE convention for every drawable, SFML's (and 0.6.0's) anchor:
    //     parent = position + R(rotation) * S(localScale()) * (local - origin)
    // `origin` is a point in local space, in unscaled units (a Sprite's are texture pixels):
    // `position` is where it lands, and rotation and scale turn and grow the drawable about it.
    // Local (0, 0) is the top-left of a box (a Circle's or Arc's centre, a Line's midpoint), so
    // with origin (0, 0) `position` is that point. render(), the click and hover tests and
    // `bounds` all derive from localToParent(); no type keeps transform code of its own.
    mcrf::render::Affine2D localToParent() const;
    // S in the formula above: how many drawn pixels one local unit is. Only a Sprite scales.
    virtual mcrf::Vector2f localScale() const { return {1.f, 1.f}; }
    // Where the unrotated drawable's local (0, 0) lies relative to `position`, in parent
    // pixels: -S * origin. Geometry kept in layout coordinates is drawn shifted by it.
    mcrf::Vector2f anchorShift() const {
        const mcrf::Vector2f s = localScale();
        return mcrf::Vector2f(-s.x * origin.x, -s.y * origin.y);
    }
    mcrf::Vector2f localToParentPoint(mcrf::Vector2f local) const;   // localToParent() applied to one point
    mcrf::Vector2f parentToLocal(mcrf::Vector2f p) const;             // its inverse
    // The axis-aligned parent-space box of local points (the corners of a shape, its extremes).
    mcrf::FloatRect boundsOfLocalPoints(const mcrf::Vector2f* pts, size_t n) const;
    // What is drawn, in local space.
    virtual mcrf::FloatRect localBounds() const = 0;
    // The hit shape, in local space (default: localBounds()).
    virtual bool containsLocal(mcrf::Vector2f local) const { return localBounds().contains(local); }
    // The size API (#89, Review B1): the box at `position` with the drawn size, independent of
    // origin and rotation. w / h / size, alignment, animation and grid_size read it.
    virtual mcrf::FloatRect layoutBounds() const = 0;
    // The axis-aligned box of what is drawn, in parent space: `bounds`. The default transforms
    // localBounds(); shapes that are not boxes (Circle, Arc, Line) give their exact box.
    virtual mcrf::FloatRect drawnBounds() const;
    // Children: the space children are placed in, from a point in this drawable's local space,
    // and whether they are clipped to localBounds().
    virtual mcrf::Vector2f localToChildren(mcrf::Vector2f local) const { return local; }
    virtual mcrf::Vector2f childrenToLocal(mcrf::Vector2f c) const { return c; }   // its exact inverse
    // #812: whether localToChildren is a pure translation (true for the identity and a Frame's or
    // ScrollView's offset). An override of localToChildren that scales or turns overrides this.
    virtual bool childrenSpaceIsTranslation() const { return true; }
    // Whether every link from this drawable's parent space up to game coordinates is a translation
    // (no ancestor turned or scaled, no zoomed or turned Grid camera): global_bounds' fast path.
    bool parentChainIsTranslation() const;
    virtual bool clipsChildren() const { return false; }
    // The draw transform for geometry kept in layout coordinates -- the shape / sprite / text /
    // vertex positions each type stores: position + S * local, never carrying origin or
    // rotation. It is translate(offset) * localToParent() * S^-1 * translate(-position), built
    // without the inverse: translate(offset) * [rotate about position] * translate(anchorShift()).
    // #755: with origin (0, 0) it is combined step for step as the sf::Transform it replaced
    // (drawTransform, gone in S4) was, so the matrix is the same to the last bit.
    mcrf::render::Affine2D drawAffine(mcrf::Vector2f offset) const;

    // #812: the space this drawable's children are drawn in, given the offset it was rendered at
    // and its children offset (a ScrollView's scroll). A drawable's placement applies to its
    // whole subtree, so a child at children-space p is drawn at
    // translate(offset) * localToParent() * (p + children_offset) on every path: the matrix the
    // texture path composites its cache with. A pure translation (rotation 0, scale 1) pushes
    // nothing and returns today's summed offset, so such a chain draws bit for bit as before;
    // otherwise that transform is pushed on ctx until the ChildSpace is destroyed (LIFO with
    // the caller's other scopes: keep it a local of the draw), and the offset is
    // children_offset alone.
    struct ChildSpace {
        std::optional<mcrf::render::RenderContext::TransformScope> pushed;
        mcrf::Vector2f offset;
    };
    ChildSpace enterChildSpace(mcrf::Vector2f offset, mcrf::render::RenderContext& ctx,
                               mcrf::Vector2f children_offset) const;

    virtual void move(float dx, float dy) = 0;     // #98 - move by offset
    virtual void resize(float w, float h) = 0;     // #98 - resize to dimensions
    // #749: the box this drawable lives in was resized: its parent's (UIFrame::resize,
    // UIGridView::applySize), the game resolution for a scene's own children
    // (GameEngine::setGameResolution), or the engine overlay's window. Alignment is re-applied
    // by those callers already; this is for drawables that keep themselves inside it (a Panel
    // with keep_inside, every Panel on the engine overlay). Default: nothing.
    virtual void containerResized() {}

    // #812: global_bounds is the axis-aligned box of what is drawn, in game coordinates: the
    // local shape taken through the whole chain, never a box of drawnBounds()' box (under a turned
    // ancestor that box of a box is up to twice the area). localToGlobalAffine() is localToGlobal()
    // as one matrix (it is affine: every link -- placement, a ScrollView's scroll, a Grid's camera
    // and zoom, the scene's pos -- is), sampled at the local box so its float error is the
    // chain's own. boundsUnder(m) is the box of the local shape under any affine m; the default
    // takes localBounds()' corners, and shapes that are not boxes (Circle, Arc, Line) give their
    // exact box.
    mcrf::render::Affine2D localToGlobalAffine() const;
    // The same chain stopped at an ancestor: from local space into `ancestor`'s children space
    // (ScrollView::scrollTo, #812). `ancestor` must be an ancestor of this drawable.
    mcrf::render::Affine2D localToAncestorAffine(const UIDrawable* ancestor) const;
    virtual mcrf::FloatRect boundsUnder(const mcrf::render::Affine2D& m) const;
    static mcrf::FloatRect boxOfPoints(const mcrf::render::Affine2D& m, const mcrf::Vector2f* pts, size_t n);

    // Hit testing (#138)
    mcrf::FloatRect get_global_bounds() const;       // what is drawn, in screen coordinates
    bool contains_point(float x, float y) const;   // Hit test using global bounds
    
    // Called when position changes to allow derived classes to sync
    virtual void onPositionChanged() {}
    
    // #426: the properties drawable types share. Attribute assignment and animation
    // both write them through these setters, so `d.x = v` and `d.animate("x", v, ...)`
    // cannot drift apart.
    void assignPosition(mcrf::Vector2f p);
    void assignSize(mcrf::Vector2f s);
    void assignRotation(float degrees);
    void assignOrigin(mcrf::Vector2f o);
    void assignOpacity(float o);
    void assignVisible(bool v);   // #739: repaints a caching/clipping ancestor
    void assignZIndex(int z);

    // Which shared groups a type exposes as Python attributes, and so as animation
    // targets. UIDrawable's setProperty/getProperty/hasProperty handle exactly these.
    enum SharedProperty : unsigned {
        SHARED_POSITION = 1u << 0,  // x, y, pos
        SHARED_SIZE     = 1u << 1,  // w, h, size (only where they are writable)
        SHARED_ROTATION = 1u << 2,  // rotation, origin
        SHARED_OPACITY  = 1u << 3,  // opacity
        SHARED_Z_INDEX  = 1u << 4,  // z_index
    };
    virtual unsigned sharedProperties() const {
        return SHARED_POSITION | SHARED_ROTATION | SHARED_OPACITY | SHARED_Z_INDEX;
    }

    // "<color>.r" / ".g" / ".b" / ".a": one channel of a Color attribute, animated as a
    // float. Returns the channel index (0-3) through `channel`.
    static bool colorChannelName(const std::string& name, const char* color, int& channel) {
        const size_t n = std::strlen(color);
        if (name.size() != n + 2 || name.compare(0, n, color) != 0 || name[n] != '.') return false;
        switch (name[n + 1]) {
            case 'r': channel = 0; return true;
            case 'g': channel = 1; return true;
            case 'b': channel = 2; return true;
            case 'a': channel = 3; return true;
        }
        return false;
    }
    static std::uint8_t& colorChannel(mcrf::Color& c, int channel) {
        return channel == 0 ? c.r : channel == 1 ? c.g : channel == 2 ? c.b : c.a;
    }

    // Animation support. Every animatable name is a readable attribute, animated in that
    // attribute's units and type (#423, #426). A subclass handles its own names and
    // passes the rest to these base versions, which handle the shared ones.
    virtual bool setProperty(const std::string& name, float value);
    virtual bool setProperty(const std::string& name, int value);
    virtual bool setProperty(const std::string& name, const mcrf::Color& value) { return false; }
    virtual bool setProperty(const std::string& name, const mcrf::Vector2f& value);
    virtual bool setProperty(const std::string& name, const std::string& value) { return false; }

    virtual bool getProperty(const std::string& name, float& value) const;
    virtual bool getProperty(const std::string& name, int& value) const;
    virtual bool getProperty(const std::string& name, mcrf::Color& value) const { return false; }
    virtual bool getProperty(const std::string& name, mcrf::Vector2f& value) const;
    virtual bool getProperty(const std::string& name, std::string& value) const { return false; }

    // Check if a property name is valid for animation on this drawable type
    virtual bool hasProperty(const std::string& name) const;

    // The value a float animation would end at, checked as assigning it is checked
    // (#463): false with a Python error set. Only properties with a range override it.
    virtual bool checkFloatTarget(const std::string& name, float final_value) const { return true; }
    // The same for a Vector2f animation target ("size", "center", ...)
    virtual bool checkVec2Target(const std::string& name, const mcrf::Vector2f& final_value) const { return true; }
    // A new size about to be assigned from Python (size, w, h, resize()): false with a Python error set
    // when the drawable cannot take it (a Grid whose camera arithmetic would overflow, #558).
    virtual bool checkSize(mcrf::Vector2f s) const { return true; }

    // #106: Shader uniform property helpers for animation support
    // These methods handle "shader.uniform_name" property paths
    bool setShaderProperty(const std::string& name, float value);
    bool getShaderProperty(const std::string& name, float& value) const;
    bool hasShaderProperty(const std::string& name) const;

    // Note: animate_helper is now a free function (UIDrawable_animate_impl) declared in UIBase.h
    // to avoid incomplete type issues with template instantiation.

    // Python object cache support
    uint64_t serial_number = 0;
    // #430: cache key for this drawable's children-collection wrapper (Frame.children,
    // GridView.children). The collection has no C++ object of its own, so its
    // identity lives on the owner.
    uint64_t children_serial = 0;

    // Python subclass callback support (#184)
    // Enables subclass method overrides like: class MyFrame(Frame): def on_click(self, ...): ...
    bool is_python_subclass = false;

protected:
    // The kinds the property callables and the on_click/on_enter/on_exit/on_move/on_scroll bits of
    // `methods` (pythonHandlers()) give. inputInterest() is this of pythonHandlers().
    unsigned drawableInterest(unsigned methods) const;
    // #730: deliver one event to Python: the property callable, else the subclass method, with
    // the arguments built from the event's enums (signatures unchanged). The handler's return
    // value is the consume signal (mcrf::InputResult). MouseButton goes to on_click, Scroll to
    // on_scroll(pos, delta); Enter/Exit/Move returns are not read.
    mcrf::InputResult pythonInput(const mcrf::InputEvent& ev);
    // #730: the drag gesture (see draggable()). `python` is pythonInput's result for a press.
    mcrf::InputResult dragInput(const mcrf::InputEvent& ev, mcrf::InputResult python);
    // #730: for widgets that override onInput, so `draggable` works on them too. The rule: a
    // left press the widget acts on keeps its action; one it does not act on (its Python
    // handler passed too) starts the drag. inDrag(): this event is the drag's motion or its
    // left release: hand it to UIDrawable::onInput (it moves before on_move runs).
    // startDrag(): from a left press the widget does not act on; Consumed if the drag began,
    // else Pass (not draggable, or the drawable cannot be located).
    bool inDrag(const mcrf::InputEvent& ev) const {
        return dragging_ && (ev.kind == mcrf::InputKind::MouseMove ||
                             (ev.kind == mcrf::InputKind::MouseButton && ev.button == mcrf::MouseButton::Left &&
                              ev.state == mcrf::KeyState::Released));
    }
    mcrf::InputResult startDrag(const mcrf::InputEvent& ev) { return dragInput(ev, mcrf::InputResult::Pass); }
    bool draggable_ = false;
    bool dragging_ = false;
    mcrf::Vector2f drag_grab_{};                    // the grabbed point, in local space

private:
    // #730: the class part of pythonHandlers(), valid for one (type, version tag, epoch). `type`
    // is only compared, never dereferenced: it holds no reference.
    struct HandlerCache {
        const void* type = nullptr;
        uint64_t epoch = 0;
        unsigned tag = 0;          // the type's tp_version_tag when computed (0: never valid)
        unsigned methods = 0;      // found as a non-None callable or descriptor in a Python class
        unsigned shadowable = 0;   // found as a non-data attribute: the instance __dict__ wins
    };
    mutable HandlerCache handler_cache;
    static inline uint64_t handler_epoch = 1;

protected:
    // RenderTexture support (opt-in)
    // #451: enableRenderTexture() records the size; the texture (a GL resource) is created
    // by realizeRenderTexture() when the drawable is first drawn. #755 S5: a device render
    // target, drawn into with ctx.beginPass() and composited with render_sprite.
    mcrf::render::Target render_texture;
    mcrf::Vector2u render_texture_size{0, 0};
    mcrf::render::Sprite render_sprite;
    bool use_render_texture = false;
    bool render_dirty = true;
    
    // Enable RenderTexture for this drawable
    void enableRenderTexture(unsigned int width, unsigned int height);
    // Creates the texture enableRenderTexture() asked for, if it doesn't exist yet. False
    // (and render textures off) when it can't be created.
    bool realizeRenderTexture();

    // Disable RenderTexture for this drawable (public for property setters)
public:
    void disableRenderTexture();

    // Shader support (#106)
    std::shared_ptr<PyShaderObject> shader;
    std::unique_ptr<UniformCollection> uniforms;
    bool shader_dynamic = false;  // True if shader uses time-varying effects

    // Mark this drawable as having dynamic shader effects
    // Propagates up to parent to invalidate caches
    void markShaderDynamic();

    // Python API for shader properties
    static PyObject* get_shader(PyObject* self, void* closure);
    static int set_shader(PyObject* self, PyObject* value, void* closure);
    static PyObject* get_uniforms(PyObject* self, void* closure);

protected:

public:
    // #144: Dirty flag system - content vs composite
    // content_dirty: THIS drawable's texture needs rebuild (color/text/sprite changed)
    // composite_dirty: Parent needs to re-composite children (position changed)

    // Mark content as dirty - texture needs rebuild, propagates up
    void markDirty();  // Legacy method - calls markContentDirty
    void markContentDirty();

    // Mark only composite as dirty - position changed, texture still valid
    // Only notifies parent, doesn't set own render_dirty
    void markCompositeDirty();

    // Check if this drawable needs redraw
    bool isDirty() const { return render_dirty; }
    bool isCompositeDirty() const { return composite_dirty; }

    // Clear dirty flags (called after rendering)
    void clearDirty() { render_dirty = false; composite_dirty = false; }

protected:
    bool composite_dirty = true;  // #144: Needs re-composite (child positions changed)
};

typedef struct {
    PyObject_HEAD
    std::shared_ptr<std::vector<std::shared_ptr<UIDrawable>>> data;
    std::weak_ptr<UIDrawable> owner;  // #122: Parent drawable (for Frame.children, Grid.children)
    std::weak_ptr<Scene> scene;       // #183/#464: the scene (for Scene.children); empty if not scene-level
    PyObject* weakreflist;            // #430: cacheable, so `f.children is f.children`
} PyUICollectionObject;

typedef struct {
    PyObject_HEAD
    std::shared_ptr<std::vector<std::shared_ptr<UIDrawable>>> data;
    int index;
    int start_size;
} PyUICollectionIterObject;

namespace mcrfpydef {

//TODO: add this method to class scope; move implementation to .cpp file
/*
static PyObject* PyUIDrawable_get_click(PyObject* self, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<long>(closure)); // trust me bro, it's an Enum
    PyObject* ptr;

    switch (objtype)
    {
        case PyObjectsEnum::UIFRAME:
            ptr = ((PyUIFrameObject*)self)->data->click_callable->borrow();
            break;
        case PyObjectsEnum::UICAPTION:
            ptr = ((PyUICaptionObject*)self)->data->click_callable->borrow();
            break;
        case PyObjectsEnum::UISPRITE:
            ptr = ((PyUISpriteObject*)self)->data->click_callable->borrow();
            break;
        case PyObjectsEnum::UIGRID:
            ptr = ((PyGridDataObject*)self)->data->click_callable->borrow();
            break;
        default:
            PyErr_SetString(PyExc_TypeError, "no idea how you did that; invalid UIDrawable derived instance for _get_click");
            return NULL;
    }
    if (ptr && ptr != Py_None)
        return ptr;
    else
        return Py_None;
}*/

//TODO: add this method to class scope; move implementation to .cpp file
/*
static int PyUIDrawable_set_click(PyObject* self, PyObject* value, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<long>(closure)); // trust me bro, it's an Enum
    UIDrawable* target;
    switch (objtype)
    {
        case PyObjectsEnum::UIFRAME:
            target = (((PyUIFrameObject*)self)->data.get());
            break;
        case PyObjectsEnum::UICAPTION:
            target = (((PyUICaptionObject*)self)->data.get());
            break;
        case PyObjectsEnum::UISPRITE:
            target = (((PyUISpriteObject*)self)->data.get());
            break;
        case PyObjectsEnum::UIGRID:
            target = (((PyGridDataObject*)self)->data.get());
            break;
        default:
            PyErr_SetString(PyExc_TypeError, "no idea how you did that; invalid UIDrawable derived instance for _set_click");
            return -1;
    }

	if (value == Py_None)
	{
		target->click_unregister();
	} else {
	    target->click_register(value);
	}
    return 0;
}
*/
}
