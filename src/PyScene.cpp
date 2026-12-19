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
    //registerAction(ActionCode::KEY + sf::Keyboard::Grave, "debug_menu");
}

void PyScene::update()
{
}

mcrf::InputRoot PyScene::inputRoot()
{
    UIDrawable::sortByZIndex(*ui_elements, ui_elements_need_sort);   // the order render() draws in
    return mcrf::InputRoot{ui_elements, position, mcrf::InputRoot::Space::Game};
}

void PyScene::routeButton(const mcrf::InputEvent& ev)
{
    auto& capture = game->windowInput(ev.window).capture;
    const bool button = ev.button < sf::Mouse::ButtonCount;
    const bool press = button && ev.state == mcrf::KeyState::Pressed;
    const unsigned bit = button ? 1u << ev.button : 0u;

    // #590: while a drawable holds the mouse capture, every button event is its own, wherever
    // the pointer is. Its last captured button's release ends it.
    if (button && capture.buttons) {
        auto holder = capture.holder.lock();
        if (holder || !press) {
            if (press) capture.buttons |= bit;
            else capture.buttons &= ~bit;
            if (!capture.buttons) capture = mcrf::WindowInput::Capture{};
            // A holder that no longer exists: the releases of its buttons go to nobody.
            if (holder) deliverCaptured(*holder, ev);
            // #730 (plan 5, S6): every press checks the focus. A press the capture takes is
            // part of the holder's gesture: it does not move the focus.
            if (press && !McRFPy_API::exitPending()) validFocus();
            return;
        }
        capture = mcrf::WindowInput::Capture{};   // a press, and the holder is gone: a fresh click
    }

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
    if (press) {
        std::shared_ptr<UIDrawable> focusable;
        for (auto it = path.rbegin(); it != path.rend() && !focusable; ++it)
            if (takesFocusByClick(*it->node)) focusable = it->node;
        setFocus(focusable);
        if (McRFPy_API::exitPending()) return;               // #557 (plan 7)
        if (game->currentScene() != this) return;            // a focus callback left this scene
    }
    if (path.empty()) return;

    // The target, then each ancestor, until one consumes it (plan 3.3). A press is captured by
    // the node that consumes it (4.5): the capture is set on each node before its handler runs,
    // so whatever the handler does (an injected release included) finds it, and it stays only if
    // the handler consumed the press. The outer dispatch touches it only while it is its own
    // (tagged with this press's serial): a nested event may have ended or replaced it (S2).
    bool own_capture = press;
    const mcrf::InputResult result = mcrf::bubble(root, path, ev, true,
        [&](const mcrf::HitNode& hop) {
            if (own_capture) capture = mcrf::WindowInput::Capture{hop.node, bit, ev.serial};
        },
        [&](const mcrf::HitNode& hop, mcrf::InputResult r) {
            if (!own_capture) return;
            if (capture.serial != ev.serial || capture.holder.lock() != hop.node) own_capture = false;
            else if (r != mcrf::InputResult::Consumed) capture = mcrf::WindowInput::Capture{};
        });
    // Nobody consumed it (or a handler raised): no capture (4.5, 7).
    if (own_capture && result != mcrf::InputResult::Consumed) capture = mcrf::WindowInput::Capture{};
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

namespace {
void sendFocus(GameEngine* game, UIDrawable& d, mcrf::InputKind kind)
{
    auto& in = game->windowInput(0);
    mcrf::InputEvent ev;
    ev.kind = kind;
    ev.window = in.id;
    ev.serial = ++in.event_serial;
    ev.mods = in.mods;
    ev.pos = ev.local = in.pointer;
    ev.pixel = in.pointer_px;
    ev.buttons_down = in.buttons_down;
    mcrf::deliver(d, ev, ev.pos, &d, true);
}
}  // namespace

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
    if (owed) sendFocus(game, *old, mcrf::InputKind::FocusOut);
    if (McRFPy_API::exitPending() || focus_serial != serial || !d) return;   // #557; overtaken
    if (game->currentScene() != this) return;   // remembered; resumeFocus() delivers it
    focus_notified = true;
    sendFocus(game, *d, mcrf::InputKind::FocusIn);
}

void PyScene::suspendFocus()
{
    auto f = focus.lock();
    if (!f || !focus_notified) return;
    focus_notified = false;
    ++focus_serial;
    sendFocus(game, *f, mcrf::InputKind::FocusOut);
}

void PyScene::resumeFocus()
{
    if (game->currentScene() != this || focus_notified) return;
    auto f = focus.lock();
    if (!f || !focusable(*f)) return;   // removed or hidden while away: cleared lazily
    focus_notified = true;
    ++focus_serial;
    sendFocus(game, *f, mcrf::InputKind::FocusIn);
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
    if (!f || McRFPy_API::exitPending() || game->currentScene() != this) return;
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

// #730 (plan 4.4): hover from the one hit-test.
void PyScene::routeHover(const mcrf::InputEvent& ev)
{
    auto& in = game->windowInput(ev.window);
    in.hover_pos = ev.pos;   // #363: what a window leave reports
    in.hover_px = ev.pixel;
    hoverTo(ev, true);
}

void PyScene::clearHover(mcrf::WindowId window, sf::Vector2f pos, sf::Vector2f pixel)
{
    auto& in = game->windowInput(window);
    mcrf::InputEvent ev;
    ev.kind = mcrf::InputKind::MouseExit;
    ev.window = in.id;
    ev.serial = ++in.event_serial;   // an event of its own: it replaces the hover state
    ev.mods = in.mods;
    ev.pos = ev.local = pos;
    ev.pixel = pixel;
    ev.buttons_down = in.buttons_down;
    hoverTo(ev, false);
}

namespace {
unsigned depthOf(const UIDrawable& d)
{
    unsigned n = 0;
    for (auto p = d.getParent(); p; p = p->getParent()) ++n;
    return n;
}
}  // namespace

void PyScene::hoverTo(const mcrf::InputEvent& ev, bool over)
{
    using mcrf::InputKind;
    auto& in = game->windowInput(ev.window);
    const mcrf::InputRoot root = inputRoot();

    // The new hovered set: the hover path (root first), then the passive set. An invisible
    // scene is not drawn, so it hovers nothing (row 23).
    mcrf::HitPath path, passive;
    if (over && visible) path = mcrf::hitTest(root, ev.pos, mcrf::HitClass::Hover, &passive);
    UIDrawable* target = path.empty() ? nullptr : path.back().node.get();
    struct Now { std::shared_ptr<UIDrawable> node; unsigned depth; };
    std::vector<Now> now;
    now.reserve(path.size() + passive.size());
    for (const auto& hop : path) now.push_back({hop.node, depthOf(*hop.node)});
    for (const auto& hop : passive) now.push_back({hop.node, depthOf(*hop.node)});
    auto in_now = [&](const UIDrawable* d) {
        for (const auto& n : now) if (n.node.get() == d) return true;
        return false;
    };

    // State first, callbacks second (review S2): the new state and every `hovered` bit are
    // committed before any callback runs, so a nested event (an injected motion, a scene switch)
    // diffs against it. `left` holds the drawables owed an exit; the dispatch keeps them alive.
    std::vector<Now> left;
    std::vector<mcrf::WindowInput::Hovered> next;
    next.reserve(now.size());
    for (const auto& h : in.hover) {
        auto n = h.node.lock();
        if (!n) continue;
        if (in_now(n.get())) continue;
        n->hovered = false;
        if (h.notified) left.push_back({n, h.depth});
    }
    std::vector<Now> entered;
    for (const auto& n : now) {
        bool notified = false;
        for (const auto& h : in.hover)
            if (h.node.lock() == n.node) { notified = h.notified; break; }
        if (!notified) entered.push_back(n);   // owed its enter (a nested event may have kept one owed)
        n.node->hovered = true;
        next.push_back({n.node, n.depth, notified});
    }
    in.hover = std::move(next);
    in.hover_serial = ev.serial;
    std::stable_sort(left.begin(), left.end(), [](const Now& a, const Now& b) { return a.depth > b.depth; });
    std::stable_sort(entered.begin(), entered.end(), [](const Now& a, const Now& b) { return a.depth < b.depth; });

    auto handles = [](UIDrawable& d, InputKind k) {
        return ((d.inputInterest() | d.inputTracks()) & mcrf::inputBit(k)) != 0;
    };
    auto send = [&](UIDrawable& d, InputKind k, sf::Vector2f local, bool on_path) {
        mcrf::InputEvent e = ev;
        e.kind = k;
        mcrf::deliver(d, e, local, target, on_path);
    };
    // The entry of `d` in the CURRENT state (a nested event may have replaced it), or null.
    auto entry = [&](const UIDrawable* d) -> mcrf::WindowInput::Hovered* {
        for (auto& h : in.hover) if (h.node.lock().get() == d) return &h;
        return nullptr;
    };

    // 1. Exits, deepest first, to every drawable that left and was entered, attached or not
    //    (row 20: removed or hidden while hovered). Owed whatever a nested event did since.
    for (const auto& l : left) {
        if (McRFPy_API::exitPending()) return;   // #557
        if (!handles(*l.node, InputKind::MouseExit)) continue;
        sf::Vector2f local = ev.pos;
        mcrf::globalToLocal(root, *l.node, ev.pos, local);
        send(*l.node, InputKind::MouseExit, local, false);
    }

    // 2. Enters, outermost first, to the drawables that came and are still hovered (a nested
    //    event may have exited them already: then they are owed nothing) and still attached
    //    (S3). One detached by an earlier callback gets nothing and is no longer hovered.
    for (const auto& n : entered) {
        if (McRFPy_API::exitPending()) return;
        auto* h = entry(n.node.get());
        if (!h || h->notified) continue;
        sf::Vector2f local;
        if (!mcrf::globalToLocal(root, *n.node, ev.pos, local)) {
            n.node->hovered = false;
            in.hover.erase(in.hover.begin() + (h - in.hover.data()));
            continue;
        }
        h->notified = true;
        if (handles(*n.node, InputKind::MouseEnter)) send(*n.node, InputKind::MouseEnter, local, true);
    }

    // 3. Moves, outermost first, to every hovered drawable, unless a nested event has replaced
    //    this state (its own moves are the current ones). The capture's holder gets its move
    //    once, below, wherever the pointer is (#590).
    if (!over) return;
    auto holder = game->mouseCaptureHolder();
    std::vector<Now> moved = now;
    std::stable_sort(moved.begin(), moved.end(), [](const Now& a, const Now& b) { return a.depth < b.depth; });
    for (const auto& n : moved) {
        if (McRFPy_API::exitPending() || in.hover_serial != ev.serial) return;
        if (n.node == holder || !handles(*n.node, InputKind::MouseMove)) continue;
        auto* h = entry(n.node.get());
        sf::Vector2f local;
        if (!h || !h->notified || !mcrf::globalToLocal(root, *n.node, ev.pos, local)) continue;
        send(*n.node, InputKind::MouseMove, local, true);
    }
    if (!holder || McRFPy_API::exitPending() || in.hover_serial != ev.serial) return;
    // `over`: the holder is hovered, so a grid holder reports the cell under the pointer.
    sf::Vector2f local = ev.pos;
    const bool attached = mcrf::globalToLocal(root, *holder, ev.pos, local);
    const auto* h = entry(holder.get());
    mcrf::InputEvent e = ev;
    e.kind = InputKind::MouseMove;
    mcrf::deliver(*holder, e, local, holder.get(), attached && h && h->notified);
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
