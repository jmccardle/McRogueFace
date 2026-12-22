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

PyScene::PyScene(GameEngine* g) : Scene(g)
{
    // #730: mouse buttons and the wheel no longer go through actions: GameEngine::processEvent
    // hands their InputEvent to routeButton() / routeScroll().

    // console (` / ~ key) - don't hard code.
    //registerAction(ActionCode::KEY + mcrf::Key::Grave, "debug_menu");
}

void PyScene::update()
{
}

mcrf::InputRoot PyScene::inputRoot()
{
    UIDrawable::sortByZIndex(*ui_elements, ui_elements_need_sort);   // the order render() draws in
    return mcrf::InputRoot{ui_elements, position, mcrf::InputRoot::Space::Game, visible};
}

void PyScene::routeButton(const mcrf::InputEvent& ev)
{
    // #730: the window (GameEngine::routeButton) has already given a captured event to the
    // capture's holder and offered this one to the engine overlay.
    auto& capture = game->windowInput(ev.window).capture;
    const bool button = ev.button < mcrf::MouseButton::ButtonCount;
    const bool press = button && ev.state == mcrf::KeyState::Pressed;
    const unsigned bit = button ? 1u << ev.button : 0u;

    // #730 (plan row 23): an invisible scene is not drawn, so it takes no pointer input.
    if (!visible) {
        if (press) validFocus();   // plan 5 (S6): every press checks the focus
        return;
    }
    const mcrf::InputRoot root = inputRoot();
    const mcrf::HitPath path = mcrf::hitTest(root, ev.pos, mcrf::HitClass::Click);

    // #730 (plan 5, decision Q5): a press focuses the deepest drawable on its Click path that
    // handles a click AND keys or text, else nothing, before the press is dispatched. A
    // drawable with no click handler is never focused by clicking, even as an ancestor.
    // A press on a drawable that keeps the focus (a Button) leaves it where it is.
    if (press && !(!path.empty() && path.back().node->keepsFocusOnPress())) {
        std::shared_ptr<UIDrawable> focusable;
        for (auto it = path.rbegin(); it != path.rend() && !focusable; ++it)
            if (takesFocusByClick(*it->node)) focusable = it->node;
        setFocus(focusable);
        if (McRFPy_API::exitPending()) return;               // #557 (plan 7)
        if (!game->windowShowing(this)) return;              // a focus callback left this scene
    }
    if (path.empty()) return;

    // The target, then each ancestor, until one consumes it (plan 3.3); a consumed press
    // captures the mouse for its consumer (4.5).
    mcrf::bubbleButton(capture, root, path, ev, press, bit);
}

void PyScene::routeScroll(const mcrf::InputEvent& ev)
{
    // Wherever the pointer is, whatever holds the capture (plan 4.5: the wheel is never captured).
    if (!visible) return;   // plan row 23: an invisible scene takes no pointer input
    const mcrf::InputRoot root = inputRoot();
    const mcrf::HitPath path = mcrf::hitTest(root, ev.pos, mcrf::HitClass::Scroll);
    // The target, then each ancestor, until one consumes it (plan 3.3).
    mcrf::bubble(root, path, ev, true);
}

// ============================================================================
// #730 (plan 5): keyboard focus
// ============================================================================

bool PyScene::inScene(const UIDrawable& d)
{
    std::shared_ptr<UIDrawable> top;
    for (auto p = d.getParent(); p; p = p->getParent()) top = p;
    const UIDrawable& t = top ? *top : d;
    if (t.parent_scene.lock().get() != this) return false;
    for (const auto& e : *ui_elements)
        if (e.get() == &t) return true;
    return false;
}

bool PyScene::focusable(const UIDrawable& d)
{
    if (!d.visible) return false;
    for (auto p = d.getParent(); p; p = p->getParent())
        if (!p->visible) return false;
    return inScene(d);
}

bool PyScene::takesFocusByClick(const UIDrawable& d)
{
    using mcrf::InputKind; using mcrf::inputBit;
    const unsigned interest = d.inputInterest();
    return (interest & inputBit(InputKind::MouseButton)) &&
           (interest & (inputBit(InputKind::Key) | inputBit(InputKind::Text)));
}


void PyScene::setFocus(std::shared_ptr<UIDrawable> d)
{
    auto old = focus.lock();
    if (old == d) {
        if (!d) { focus.reset(); focus_notified = false; }   // an expired focus: owed nothing
        return;
    }
    const bool owed = old && focus_notified;
    focus = d;
    focus_notified = false;
    const uint64_t serial = ++focus_serial;
    // #732 S5a: the focus events are the window's that shows this scene. A focus is owed its
    // on_unfocus only while shown (leaving a window suspends it: suspendFocus()).
    if (owed) {
        if (mcrf::EngineWindow* w = game->windowShowing(this))
            mcrf::sendFocus(w->input, mcrf::InputRoot::Space::Game, *old, mcrf::InputKind::FocusOut);
    }
    if (McRFPy_API::exitPending() || focus_serial != serial || !d) return;   // #557; overtaken
    mcrf::EngineWindow* w = game->windowShowing(this);
    if (!w) return;   // remembered; resumeFocus() delivers it
    focus_notified = true;
    mcrf::sendFocus(w->input, mcrf::InputRoot::Space::Game, *d, mcrf::InputKind::FocusIn);
}

void PyScene::suspendFocus(mcrf::WindowInput& in)
{
    auto f = focus.lock();
    if (!f || !focus_notified) return;
    focus_notified = false;
    ++focus_serial;
    mcrf::sendFocus(in, mcrf::InputRoot::Space::Game, *f, mcrf::InputKind::FocusOut);
}

void PyScene::resumeFocus(mcrf::WindowInput& in)
{
    if (game->windowShowing(this) == nullptr || focus_notified) return;
    auto f = focus.lock();
    if (!f || !focusable(*f)) return;   // removed or hidden while away: cleared lazily
    focus_notified = true;
    ++focus_serial;
    mcrf::sendFocus(in, mcrf::InputRoot::Space::Game, *f, mcrf::InputKind::FocusIn);
}

std::shared_ptr<UIDrawable> PyScene::validFocus()
{
    auto f = focus.lock();
    if (f && focusable(*f)) return f;
    setFocus(nullptr);
    f = focus.lock();   // an on_unfocus may have focused something else
    return f && focusable(*f) ? f : nullptr;
}

void PyScene::routeFocusChain(const mcrf::InputEvent& ev)
{
    auto f = validFocus();
    if (!f || McRFPy_API::exitPending() || !game->windowShowing(this)) return;
    mcrf::HitPath path;   // root first: the scene's drawable down to the focused one
    for (auto n = f; n; n = n->getParent()) path.push_back({n, ev.pos});
    std::reverse(path.begin(), path.end());
    mcrf::bubble(inputRoot(), path, ev, true);
}

void PyScene::doAction(std::string name, std::string type)
{
    if ACTIONONCE("debug_menu") {
        McRFPy_API::REPL();
    }
}

void PyScene::render(mcrf::render::RenderContext& ctx)
{
    // #118: Skip rendering if scene is not visible
    if (!visible) {
        return;
    }

    // #755 S5: the frame's pass cleared the target (GameEngine::drawCurrentScene).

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
            e->render(position, ctx);

            // #118: Restore original opacity
            if (opacity < 1.0f) {
                e->opacity = original_opacity;
            }
        }
    }

    // #730: the popup layer, above every element (a copy: a popup's render may not change the
    // list, but nothing here should depend on that).
    const auto popups_now = popups;
    for (const auto& p : popups_now)
        if (p && p->visible) p->render(position, ctx);

    // Display is handled by GameEngine
}
