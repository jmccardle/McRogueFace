#include "PyScene.h"
#include "PyWrap.h"
#include "ActionCode.h"
#include "Resources.h"
#include "PyCallable.h"
#include "UIFrame.h"
#include "PyGridData.h"
#include "UIGridView.h"
#include "McRFPy_Automation.h"  // #111 - For simulated mouse position
#include "PythonObjectCache.h"  // #184 - For subclass callback support
#include "McRFPy_API.h"         // For Vector type access
#include "PyVector.h"           // For direct PyVectorType reference
#include "PyMouseButton.h"      // For MouseButton enum
#include "PyInputState.h"       // For InputState enum
#include <algorithm>
#include <functional>

// ============================================================================
// #184: Helper functions for calling Python subclass methods
// ============================================================================

// Try to call a Python method on a UIDrawable subclass
// Returns true if a method was found and called, false otherwise
// Signature matches property callbacks: (Vector, MouseButton, InputState)
static bool tryCallPythonMethod(UIDrawable* drawable, const char* method_name,
                                 sf::Vector2f mousepos, const char* button, const char* action) {
    if (!drawable->is_python_subclass) return false;

    PyObject* pyObj = mcrf::live_wrapper(drawable->serial_number);
    if (!pyObj) return false;

    // Check and refresh cache if needed
    PyObject* type = (PyObject*)Py_TYPE(pyObj);
    if (!drawable->isCallbackCacheValid(type)) {
        drawable->refreshCallbackCache(pyObj);
    }

    // Check if this method exists in the cache
    bool has_method = false;
    if (strcmp(method_name, "on_click") == 0) {
        has_method = drawable->callback_cache.has_on_click;
    } else if (strcmp(method_name, "on_enter") == 0) {
        has_method = drawable->callback_cache.has_on_enter;
    } else if (strcmp(method_name, "on_exit") == 0) {
        has_method = drawable->callback_cache.has_on_exit;
    } else if (strcmp(method_name, "on_move") == 0) {
        has_method = drawable->callback_cache.has_on_move;
    }

    if (!has_method) {
        Py_DECREF(pyObj);
        return false;
    }

    // Get the method
    PyObject* method = PyObject_GetAttrString(pyObj, method_name);
    bool called = false;

    if (method && PyCallable_Check(method) && method != Py_None) {
        // Create Vector object for position (matches property callback signature)
        PyObject* pos = PyObject_CallFunction((PyObject*)&mcrfpydef::PyVectorType, "ff", mousepos.x, mousepos.y);
        if (!pos) {
            PyErr_Print();
            PyErr_Clear();
            Py_XDECREF(method);
            Py_DECREF(pyObj);
            return false;
        }

        // (#231, #232, #428) The shared conversions. Hover events take the overload
        // below, so only real button names arrive here; anything else is reported.
        PyObject* button_enum = PyMouseButton::from_action_name(button);
        PyObject* action_enum = button_enum ? PyInputState::from_action_type(action) : nullptr;
        if (!action_enum) {
            Py_DECREF(pos);
            Py_XDECREF(button_enum);
            std::cerr << "on_click not called:" << std::endl;
            PyErr_Print();
            Py_XDECREF(method);
            Py_DECREF(pyObj);
            return false;
        }

        // Call with (Vector, MouseButton, InputState) signature
        PyObject* args = Py_BuildValue("(OOO)", pos, button_enum, action_enum);
        Py_DECREF(pos);
        Py_DECREF(button_enum);
        Py_DECREF(action_enum);

        PyObject* result = PyObject_Call(method, args, NULL);
        Py_DECREF(args);

        if (result) {
            Py_DECREF(result);
            called = true;
        } else {
            mcrf::print_callback_exception();
        }
    }

    PyErr_Clear();
    Py_XDECREF(method);
    Py_DECREF(pyObj);

    return called;
}

// #230: Overload for hover events that take only position (no button/action)
static bool tryCallPythonMethod(UIDrawable* drawable, const char* method_name,
                                 sf::Vector2f mousepos) {
    if (!drawable->is_python_subclass) return false;

    PyObject* pyObj = mcrf::live_wrapper(drawable->serial_number);
    if (!pyObj) return false;

    // Check and refresh cache if needed
    PyObject* type = (PyObject*)Py_TYPE(pyObj);
    if (!drawable->isCallbackCacheValid(type)) {
        drawable->refreshCallbackCache(pyObj);
    }

    // Check if this method exists in the cache
    bool has_method = false;
    if (strcmp(method_name, "on_enter") == 0) {
        has_method = drawable->callback_cache.has_on_enter;
    } else if (strcmp(method_name, "on_exit") == 0) {
        has_method = drawable->callback_cache.has_on_exit;
    } else if (strcmp(method_name, "on_move") == 0) {
        has_method = drawable->callback_cache.has_on_move;
    }

    if (!has_method) {
        Py_DECREF(pyObj);
        return false;
    }

    // Get the method
    PyObject* method = PyObject_GetAttrString(pyObj, method_name);
    bool called = false;

    if (method && PyCallable_Check(method) && method != Py_None) {
        // Create Vector object for position
        PyObject* pos = PyObject_CallFunction((PyObject*)&mcrfpydef::PyVectorType, "ff", mousepos.x, mousepos.y);
        if (!pos) {
            PyErr_Print();   // building the argument failed: engine error, not user code
            PyErr_Clear();
            Py_XDECREF(method);
            Py_DECREF(pyObj);
            return false;
        }

        // #230: Call with just (Vector) signature for hover events
        PyObject* args = Py_BuildValue("(O)", pos);
        Py_DECREF(pos);

        PyObject* result = PyObject_Call(method, args, NULL);
        Py_DECREF(args);

        if (result) {
            Py_DECREF(result);
            called = true;
        } else {
            mcrf::print_callback_exception();
        }
    }

    PyErr_Clear();
    Py_XDECREF(method);
    Py_DECREF(pyObj);

    return called;
}

// Check if a UIDrawable can potentially handle an event
// (has either a callable property OR is a Python subclass that might have a method)
static bool canHandleEvent(UIDrawable* drawable, const char* event_type) {
    // Check for property-assigned callable first
    if (strcmp(event_type, "click") == 0) {
        if (drawable->click_callable && !drawable->click_callable->isNone()) return true;
    } else if (strcmp(event_type, "enter") == 0) {
        if (drawable->on_enter_callable && !drawable->on_enter_callable->isNone()) return true;
    } else if (strcmp(event_type, "exit") == 0) {
        if (drawable->on_exit_callable && !drawable->on_exit_callable->isNone()) return true;
    } else if (strcmp(event_type, "move") == 0) {
        if (drawable->on_move_callable && !drawable->on_move_callable->isNone()) return true;
    }

    // If it's a Python subclass, it might have a method
    return drawable->is_python_subclass;
}

// ============================================================================

PyScene::PyScene(GameEngine* g) : Scene(g)
{
    // mouse events
    registerAction(ActionCode::MOUSEBUTTON + sf::Mouse::Left, "left");
    registerAction(ActionCode::MOUSEBUTTON + sf::Mouse::Right, "right");
    registerAction(ActionCode::MOUSEBUTTON + sf::Mouse::Middle, "middle");
    registerAction(ActionCode::MOUSEBUTTON + sf::Mouse::XButton1, "x1");  // #428: MouseButton.X1
    registerAction(ActionCode::MOUSEBUTTON + sf::Mouse::XButton2, "x2");  // existed but never fired
    registerAction(ActionCode::MOUSEWHEEL + ActionCode::WHEEL_DEL, "wheel_up");
    registerAction(ActionCode::MOUSEWHEEL + ActionCode::WHEEL_NEG + ActionCode::WHEEL_DEL, "wheel_down");
    // #548: horizontal wheel (sf::Mouse::HorizontalWheel = 1 -> WHEEL_NUM bit). Delta > 0 is left.
    registerAction(ActionCode::MOUSEWHEEL + ActionCode::WHEEL_NUM + ActionCode::WHEEL_DEL, "wheel_left");
    registerAction(ActionCode::MOUSEWHEEL + ActionCode::WHEEL_NUM + ActionCode::WHEEL_NEG + ActionCode::WHEEL_DEL, "wheel_right");

    // console (` / ~ key) - don't hard code.
    //registerAction(ActionCode::KEY + sf::Keyboard::Grave, "debug_menu");
}

void PyScene::update()
{
}

// A click resolved to `target` (click_at): its on_click (property, else subclass method), then
// its cells (#355). True when the target took it, which ends the search for a target.
static bool deliver_click(UIDrawable* target, sf::Vector2f mousepos,
                          const std::string& button, const std::string& type)
{
    // #184: Try property-assigned callable first (fast path)
    if (target->click_callable && !target->click_callable->isNone()) {
        target->click_callable->call(mousepos, button, type);
        target->dispatchCellClick(button, type);     // #355 (no-op unless grid view)
        return true;
    }
    // #184: Try Python subclass method
    if (tryCallPythonMethod(target, "on_click", mousepos, button.c_str(), type.c_str())) {
        target->dispatchCellClick(button, type);     // #355
        return true;
    }
    // #355: cell click fires even without a whole-grid on_click handler
    if (target->dispatchCellClick(button, type)) return true;
    // Element claimed the click but had no handler - still stop propagation
    // (This maintains consistent behavior for subclasses that don't define on_click)
    return target->is_python_subclass;
}

// #590: the owning pointer of a drawable click_at() resolved (a raw pointer into the tree under
// `top`): `top` itself, or its parent's child. Null for a target no collection owns (an entity's
// sprite, which cannot take clicks from Python today): such a target captures nothing.
static std::shared_ptr<UIDrawable> owning_handle(UIDrawable* target, const std::shared_ptr<UIDrawable>& top)
{
    if (target == top.get()) return top;
    auto parent = target->getParent();
    if (!parent) return nullptr;
    std::shared_ptr<std::vector<std::shared_ptr<UIDrawable>>> children;
    if (parent->derived_type() == PyObjectsEnum::UIFRAME)
        children = static_cast<UIFrame*>(parent.get())->children;
    else if (parent->derived_type() == PyObjectsEnum::UIGRIDVIEW)
        children = static_cast<UIGridView*>(parent.get())->children;
    if (!children) return nullptr;
    for (const auto& child : *children)
        if (child.get() == target) return child;
    return nullptr;
}

// #590: the mouse buttons a capture holds (sf::Mouse::Button order); the wheel is never captured.
static int capture_button(const std::string& name)
{
    if (name == "left") return sf::Mouse::Left;
    if (name == "right") return sf::Mouse::Right;
    if (name == "middle") return sf::Mouse::Middle;
    if (name == "x1") return sf::Mouse::XButton1;
    if (name == "x2") return sf::Mouse::XButton2;
    return -1;
}

void PyScene::do_mouse_input(std::string button, std::string type)
{
    // #601: the position of the event being dispatched, in game coordinates (set by
    // GameEngine::processEvent). Asking the hardware cursor here put every injected click
    // wherever the real cursor happened to be.
    const sf::Vector2f mousepos = game->pointerPosition();

    // Only sort if z_index values have changed
    if (ui_elements_need_sort) {
        // Sort in ascending order (same as render)
        std::stable_sort(ui_elements->begin(), ui_elements->end(),
            [](const auto& a, const auto& b) { return a->z_index < b->z_index; });
        ui_elements_need_sort = false;
    }

    // #590: while a drawable holds the mouse capture, every button event is its own, wherever
    // the pointer is. Its last captured button's release ends the capture.
    const int b = capture_button(button);
    auto& capture = game->windowInput().capture;
    if (b >= 0 && capture.buttons) {
        auto holder = capture.holder.lock();
        if (holder || type != "start") {
            if (type == "start") capture.buttons |= 1u << b;
            else capture.buttons &= ~(1u << b);
            if (!capture.buttons) capture.holder.reset();
            // A holder that no longer exists: the releases of its buttons go to nobody.
            if (holder) deliver_captured(holder.get(), button, type);
            return;
        }
        capture = mcrf::WindowInput::Capture{};   // a press, and the holder is gone: a fresh click
    }
    
    // Check elements in reverse z-order (highest z_index first, top to bottom)
    // Use reverse iterators to go from end to beginning
    for (auto it = ui_elements->rbegin(); it != ui_elements->rend(); ++it) {
        const auto& element = *it;
        if (!element->visible) continue;

        if (auto target = element->click_at(sf::Vector2f(mousepos))) {
            // #590: a press the target takes captures the mouse for it. Set before its handler
            // runs, so whatever that handler does (an injected release included) finds it.
            // A target taking it through its cells alone is known only afterwards.
            const bool takes = (target->click_callable && !target->click_callable->isNone()) ||
                               target->is_python_subclass;
            auto capture_for = [&] {
                if (b < 0 || type != "start") return;
                if (auto handle = owning_handle(target, element)) {
                    capture.holder = handle;
                    capture.buttons = 1u << b;
                }
            };
            if (takes) capture_for();
            if (deliver_click(target, mousepos, button, type)) {
                if (!takes) capture_for();
                return; // Stop after first handler
            }
        }
    }
}

void PyScene::deliver_captured(UIDrawable* holder, const std::string& button, const std::string& type)
{
    const sf::Vector2f mousepos = game->pointerPosition();
    if (ui_elements_need_sort) {   // hit-test in the order do_mouse_input does
        std::stable_sort(ui_elements->begin(), ui_elements->end(),
            [](const auto& a, const auto& b) { return a->z_index < b->z_index; });
        ui_elements_need_sort = false;
    }
    // Over the holder: the click a press here would make, cells included.
    for (auto it = ui_elements->rbegin(); it != ui_elements->rend(); ++it) {
        const auto& element = *it;
        if (!element->visible) continue;
        if (auto target = element->click_at(mousepos)) {
            if (target == holder) {
                deliver_click(target, mousepos, button, type);
                return;
            }
            if ((target->click_callable && !target->click_callable->isNone()) || target->is_python_subclass)
                break;   // something else is on top here
        }
    }
    // Elsewhere: on_click only (a cell callback reports cells, and there is none here).
    if (holder->click_callable && !holder->click_callable->isNone()) {
        holder->click_callable->call(mousepos, button, type);
    } else {
        tryCallPythonMethod(holder, "on_click", mousepos, button.c_str(), type.c_str());
    }
}

void PyScene::doAction(std::string name, std::string type)
{
    if (name.compare("left") == 0 || name.compare("right") == 0 || name.compare("middle") == 0 ||
        name.compare("x1") == 0 || name.compare("x2") == 0 ||
        name.compare("wheel_up") == 0 || name.compare("wheel_down") == 0 ||
        name.compare("wheel_left") == 0 || name.compare("wheel_right") == 0) {
        do_mouse_input(name, type);
    }
    else if ACTIONONCE("debug_menu") {
        McRFPy_API::REPL();
    }
}

// #140 - Mouse enter/exit tracking
void PyScene::do_mouse_hover(sf::Vector2f mousepos)
{
    // Game coordinates: GameEngine::processEvent mapped a real event's window pixels (#601).
    game->windowInput().hover_pos = mousepos;   // #363: what a window leave reports
    // #590: the capture's holder gets every motion, wherever the pointer is. Held for the walk,
    // which then skips the holder's own on_move (it gets it once, here, after the walk).
    auto holder = game->mouseCaptureHolder();
    dispatch_hover(mousepos, true, holder.get());
    if (!holder || McRFPy_API::exitPending()) return;
    if (holder->on_move_callable && !holder->on_move_callable->isNone()) {
        holder->on_move_callable->call(mousepos);
    } else if (holder->is_python_subclass) {
        tryCallPythonMethod(holder.get(), "on_move", mousepos);
    }
}

// #363 - The cursor left the window. sf::Event::MouseLeft carries no coordinates,
// and no further MouseMoved will arrive, so without this every drawable the mouse
// was over stays hovered forever: on_exit / on_cell_exit never fire and
// grid.hovered_cell keeps reporting a cell the cursor is nowhere near.
//
// This is the ordinary hover walk with hit_allowed=false at the root, which is
// exactly "the mouse is over nothing": every hovered drawable takes its normal exit
// path and none can enter. Exit callbacks get the last known cursor position -- the
// same convention the DOM's mouseleave uses; there is no more recent position to
// report, and inventing one would be a lie.
void PyScene::do_mouse_leave()
{
    dispatch_hover(game->windowInput().hover_pos, false);
}

void PyScene::dispatch_hover(sf::Vector2f mousepos, bool in_window, const UIDrawable* captured)
{
    // Helper function to process hover for a single drawable and its children.
    //
    // `point` is in the drawable's PARENT-local coordinate space -- the same
    // convention click_at() uses. At the top level that is the global/scene space
    // (identical to the old contains_point() behavior, since global position is
    // just the sum of ancestor positions). Descending into a Frame subtracts the
    // frame's position; descending into a Grid applies the view's camera
    // (localToGridWorld), which is what makes grid children hoverable at all (#355).
    //
    // `hit_allowed` is false while walking the children of a grid the mouse is NOT
    // over: the camera transform is affine, so an outside point still maps to some
    // grid-world coordinate, which could land on an off-screen child. Those subtrees
    // must only ever fire exits, never enters.
    //
    // #729: hover callbacks run DURING the walk and may change the very children vector
    // being walked (a tooltip appended in on_enter, removed in on_exit). Walking the live
    // vector was undefined behaviour: a removed child whose last reference went away was
    // freed under the walk (SIGILL, __cxa_pure_virtual), and an append could reallocate the
    // vector under the iterator. So every level walks a snapshot of its shared_ptrs, which
    // keeps each child alive until the walk is done, and skips a child that a callback
    // earlier in the walk took out of that collection (it is no longer under this parent, so
    // it gets no events from it). The check is O(1) while nothing changed.
    using Children = std::vector<std::shared_ptr<UIDrawable>>;
    std::function<void(UIDrawable*, sf::Vector2f, bool)> processHover;
    auto walkChildren = [&](const std::shared_ptr<Children>& live, sf::Vector2f point, bool hit_allowed) {
        if (!live) return;
        const Children snapshot = *live;
        for (size_t i = 0; i < snapshot.size(); ++i) {
            if (McRFPy_API::exitPending()) return;  // #557
            const auto& child = snapshot[i];
            const bool attached = (i < live->size() && (*live)[i] == child) ||
                                  std::find(live->begin(), live->end(), child) != live->end();
            if (attached) processHover(child.get(), point, hit_allowed);
        }
    };
    processHover = [&](UIDrawable* drawable, sf::Vector2f point, bool hit_allowed) {
        if (!drawable || !drawable->visible) return;
        if (McRFPy_API::exitPending()) return;  // #557: a hover callback asked to exit

        // #689: hover tests get_bounds() itself -- the rect `bounds` reports, in the
        // parent-local space `point` is in (global_bounds is the same rect moved by the
        // parent chain, #668). Never re-anchor it at `position`: a Circle's or Arc's pos
        // is its centre, a Line's its midpoint, and a Caption's ink starts past its pos.
        bool is_inside = hit_allowed && drawable->get_bounds().contains(point);
        bool was_hovered = drawable->hovered;

        if (is_inside && !was_hovered) {
            // Mouse entered
            drawable->hovered = true;
            // #184: Try property-assigned callable first, then Python subclass method
            // #230: Hover callbacks now take only (pos)
            if (drawable->on_enter_callable && !drawable->on_enter_callable->isNone()) {
                drawable->on_enter_callable->call(mousepos);
            } else if (drawable->is_python_subclass) {
                tryCallPythonMethod(drawable, "on_enter", mousepos);
            }
        } else if (!is_inside && was_hovered) {
            // Mouse exited
            drawable->hovered = false;
            // #184: Try property-assigned callable first, then Python subclass method
            // #230: Hover callbacks now take only (pos)
            if (drawable->on_exit_callable && !drawable->on_exit_callable->isNone()) {
                drawable->on_exit_callable->call(mousepos);
            } else if (drawable->is_python_subclass) {
                tryCallPythonMethod(drawable, "on_exit", mousepos);
            }
        }

        // #141 - Fire on_move if mouse is inside and has a move/on_move callback
        // #184: Try property-assigned callable first, then Python subclass method
        // #230: Hover callbacks now take only (pos)
        // Check is_python_subclass before function call to avoid overhead on hot path
        if (is_inside && drawable != captured) {   // #590: the capture's holder gets it after the walk
            if (drawable->on_move_callable && !drawable->on_move_callable->isNone()) {
                drawable->on_move_callable->call(mousepos);
            } else if (drawable->is_python_subclass) {
                tryCallPythonMethod(drawable, "on_move", mousepos);
            }
        }

        // #355 - cell enter/exit (no-op for non-grid drawables)
        drawable->updateHover(point, hit_allowed);

        // Process children for Frame elements (children are positioned relative
        // to the frame's own position).
        if (drawable->derived_type() == PyObjectsEnum::UIFRAME) {
            auto frame = static_cast<UIFrame*>(drawable);
            walkChildren(frame->children, point - frame->position, hit_allowed);
        }
        // #355 - Grid overlay children live in GRID-WORLD PIXEL coordinates, so the
        // mouse point must go through the view's camera exactly as UIGridView::click_at
        // does. Children are always visited (even when the mouse is outside the view)
        // so a child that was hovered still receives its on_exit.
        else if (drawable->derived_type() == PyObjectsEnum::UIGRIDVIEW) {
            auto view = static_cast<UIGridView*>(drawable);
            if (view->children) {
                sf::Vector2f local = point - view->box.getPosition();
                sf::Vector2f grid_world = view->localToGridWorld(local);
                bool inside_view = hit_allowed &&
                    sf::FloatRect(sf::Vector2f(0.f, 0.f), view->box.getSize()).contains(local);
                walkChildren(view->children, grid_world, inside_view);
            }
        }
    };

    // Process all top-level UI elements. in_window is false only on the #363
    // mouse-left-the-window path, where it propagates down as hit_allowed=false and
    // turns the whole walk into a pure exit sweep.
    walkChildren(ui_elements, mousepos, in_window);
}

void PyScene::render()
{
    // #118: Skip rendering if scene is not visible
    if (!visible) {
        return;
    }

    game->getRenderTarget().clear();

    // Only sort if z_index values have changed
    if (ui_elements_need_sort) {
        std::stable_sort(ui_elements->begin(), ui_elements->end(),
            [](const std::shared_ptr<UIDrawable>& a, const std::shared_ptr<UIDrawable>& b) {
                return a->z_index < b->z_index;
            });
        ui_elements_need_sort = false;
    }

    // Render in sorted order with scene-level transformations
    for (auto e: *ui_elements)
    {
        if (e) {
            // Track metrics
            game->metrics.uiElements++;
            if (e->visible) {
                game->metrics.visibleElements++;
                // Count this as a draw call (each visible element = 1+ draw calls)
                game->metrics.drawCalls++;
            }

            // #118: Apply scene-level opacity to element
            float original_opacity = e->opacity;
            if (opacity < 1.0f) {
                e->opacity = original_opacity * opacity;
            }

            // #118: Render with scene position offset
            e->render(position, game->getRenderTarget());

            // #118: Restore original opacity
            if (opacity < 1.0f) {
                e->opacity = original_opacity;
            }
        }
    }

    // Display is handled by GameEngine
}
