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
#include "InputRouter.h"        // #730
#include <algorithm>
#include <functional>

// #730: the events of the hover walk, for UIDrawable::onInput (step 5 replaces the walk).
static mcrf::InputEvent pointer_event(mcrf::InputKind kind, sf::Vector2f pos)
{
    mcrf::InputEvent ev;
    ev.kind = kind;
    ev.pos = ev.local = pos;
    return ev;
}

PyScene::PyScene(GameEngine* g) : Scene(g)
{
    // #730: mouse buttons and the wheel no longer go through actions: GameEngine::processEvent
    // hands their InputEvent to routeButton().

    // console (` / ~ key) - don't hard code.
    //registerAction(ActionCode::KEY + sf::Keyboard::Grave, "debug_menu");
}

void PyScene::update()
{
}

mcrf::InputRoot PyScene::inputRoot()
{
    UIDrawable::sortByZIndex(*ui_elements, ui_elements_need_sort);   // the order render() draws in
    return mcrf::InputRoot{ui_elements, position};
}

void PyScene::routeButton(const mcrf::InputEvent& ev)
{
    auto& capture = game->windowInput(ev.window).capture;
    const bool button = ev.kind == mcrf::InputKind::MouseButton && ev.button < sf::Mouse::ButtonCount;
    const bool press = button && ev.state == mcrf::KeyState::Pressed;
    const unsigned bit = button ? 1u << ev.button : 0u;

    // #590: while a drawable holds the mouse capture, every button event is its own, wherever
    // the pointer is (the wheel is never captured). Its last captured button's release ends it.
    if (button && capture.buttons) {
        auto holder = capture.holder.lock();
        if (holder || !press) {
            if (press) capture.buttons |= bit;
            else capture.buttons &= ~bit;
            if (!capture.buttons) capture = mcrf::WindowInput::Capture{};
            // A holder that no longer exists: the releases of its buttons go to nobody.
            if (holder) deliverCaptured(*holder, ev);
            return;
        }
        capture = mcrf::WindowInput::Capture{};   // a press, and the holder is gone: a fresh click
    }

    // #730 (plan row 23): an invisible scene is not drawn, so it takes no pointer input.
    if (!visible) return;
    const mcrf::InputRoot root = inputRoot();
    const mcrf::HitPath path = mcrf::hitTest(root, ev.pos, mcrf::HitClass::Click);
    if (path.empty()) return;
    UIDrawable* target = path.back().node.get();

    // The target, then each ancestor, until one consumes it (plan 3.3). A press is captured by
    // the node that consumes it (4.5): the capture is set on each node before its handler runs,
    // so whatever the handler does (an injected release included) finds it, and it stays only if
    // the handler consumed the press. The outer dispatch touches it only while it is its own
    // (tagged with this press's serial): a nested event may have ended or replaced it (S2).
    bool own_capture = press;
    mcrf::InputResult result = mcrf::InputResult::Pass;
    for (size_t i = path.size(); i-- > 0;) {
        const auto& hop = path[i];
        // Deliver only while the link to the node called before is intact (S3); a node taken
        // out of the root list is not a root member any more either.
        if (i + 1 < path.size() && !mcrf::stillLinked(root, hop.node.get(), *path[i + 1].node)) break;
        if (i == 0 && path.size() > 1 && !mcrf::stillLinked(root, nullptr, *hop.node)) break;
        if (own_capture) capture = mcrf::WindowInput::Capture{hop.node, bit, ev.serial};
        result = mcrf::deliver(*hop.node, ev, hop.local, target, true);
        if (own_capture) {
            if (capture.serial != ev.serial || capture.holder.lock() != hop.node) own_capture = false;
            else if (result != mcrf::InputResult::Consumed) capture = mcrf::WindowInput::Capture{};
        }
        if (result != mcrf::InputResult::Pass || McRFPy_API::exitPending()) break;   // #557
    }
    // Nobody consumed it (or a handler raised): no capture (4.5, 7).
    if (own_capture && result != mcrf::InputResult::Consumed) capture = mcrf::WindowInput::Capture{};
}

void PyScene::deliverCaptured(UIDrawable& holder, const mcrf::InputEvent& ev)
{
    // The holder is the target. `over`: a click here would reach the holder itself (it is the
    // target of the click hit path), which is when a grid reports the cell under the pointer.
    const mcrf::InputRoot root = inputRoot();
    sf::Vector2f local = ev.pos;
    bool over = false;
    if (visible && mcrf::globalToLocal(root, holder, ev.pos, local)) {
        const mcrf::HitPath path = mcrf::hitTest(root, ev.pos, mcrf::HitClass::Click);
        over = !path.empty() && path.back().node.get() == &holder;
    }
    mcrf::deliver(holder, ev, local, &holder, over);
}

void PyScene::doAction(std::string name, std::string type)
{
    if ACTIONONCE("debug_menu") {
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
    holder->onInput(pointer_event(mcrf::InputKind::MouseMove, mousepos));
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
    // convention the hit-test uses. At the top level that is the global/scene space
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

        // #689, #692: hover tests the drawn shape, as the click test does: the point in
        // the drawable's local space (UIDrawable::localToParent), against its hit shape.
        bool is_inside = hit_allowed && drawable->containsLocal(drawable->parentToLocal(point));
        bool was_hovered = drawable->hovered;

        if (is_inside && !was_hovered) {
            // Mouse entered
            drawable->hovered = true;
            // #184, #730: the property callable, else the Python subclass method (pythonInput)
            drawable->onInput(pointer_event(mcrf::InputKind::MouseEnter, mousepos));
        } else if (!is_inside && was_hovered) {
            // Mouse exited
            drawable->hovered = false;
            drawable->onInput(pointer_event(mcrf::InputKind::MouseExit, mousepos));
        }

        // #141 - on_move while the mouse is inside (#730: pythonInput, as above)
        if (is_inside && drawable != captured)   // #590: the capture's holder gets it after the walk
            drawable->onInput(pointer_event(mcrf::InputKind::MouseMove, mousepos));

        // #355 - cell enter/exit (no-op for non-grid drawables)
        drawable->updateHover(point, hit_allowed);

        // Process children for Frame elements (children are positioned relative
        // to the frame's own position).
        if (drawable->derived_type() == PyObjectsEnum::UIFRAME) {
            auto frame = static_cast<UIFrame*>(drawable);
            // #730: the space the children are drawn in (rendersToTexture)
            walkChildren(frame->children, frame->localToChildren(frame->parentToLocal(point)), hit_allowed);
        }
        // #355 - Grid overlay children live in GRID-WORLD PIXEL coordinates, so the
        // mouse point must go through the view's camera exactly as the click hit-test
        // does. Children are always visited (even when the mouse is outside the view)
        // so a child that was hovered still receives its on_exit.
        else if (drawable->derived_type() == PyObjectsEnum::UIGRIDVIEW) {
            auto view = static_cast<UIGridView*>(drawable);
            if (view->children) {
                sf::Vector2f local = view->parentToLocal(point);
                sf::Vector2f grid_world = view->localToChildren(local);
                bool inside_view = hit_allowed && view->containsLocal(local);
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
    UIDrawable::sortByZIndex(*ui_elements, ui_elements_need_sort);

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
