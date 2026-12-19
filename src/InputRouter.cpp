#include "InputRouter.h"
#include "UIDrawable.h"
#include "PyWrap.h"
#include "McRFPy_API.h"
#include <algorithm>

namespace mcrf {

unsigned hitMask(HitClass cls)
{
    switch (cls) {
        case HitClass::Click:  return inputBit(InputKind::MouseButton);
        case HitClass::Hover:  return kHoverKinds;
        case HitClass::Scroll: return inputBit(InputKind::Scroll);
    }
    return 0;
}

namespace {

// Descend `kids` (draw order: the last is on top) at `p`, a point in the kids' parent space.
// On a hit, `rev` holds the path from the target up to the first of these kids (reversed).
bool descend(const Children& kids, sf::Vector2f p, unsigned mask, HitPath& rev, HitPath* passive)
{
    for (auto it = kids.rbegin(); it != kids.rend(); ++it) {
        const auto& child = *it;
        if (!child || !child->visible) continue;
        const sf::Vector2f local = child->parentToLocal(p);
        const bool inside = child->containsLocal(local);
        // A child drawn outside an unclipped parent is still where it is drawn (plan row 9).
        if ((inside || !child->clipsChildren()) && child->childrenHitAt(local)) {
            if (auto grand = child->inputChildren()) {
                if (descend(*grand, child->localToChildren(local), mask, rev, passive)) {
                    rev.push_back({child, local});
                    return true;
                }
            }
        }
        if (inside) {
            if (child->inputInterest() & mask) {
                rev.push_back({child, local});
                return true;
            }
            if (passive) passive->push_back({child, local});
        }
    }
    return false;
}

}  // namespace

HitPath hitTest(const InputRoot& root, sf::Vector2f pos, HitClass cls, HitPath* passive)
{
    HitPath rev;
    if (!root.children || !root.visible) return rev;
    descend(*root.children, pos - root.offset, hitMask(cls), rev, passive);
    std::reverse(rev.begin(), rev.end());
    return rev;
}

bool stillLinked(const InputRoot& root, const UIDrawable* parent, const UIDrawable& child)
{
    if (parent) return child.getParent().get() == parent;
    if (!root.children || child.getParent()) return false;
    for (const auto& c : *root.children)
        if (c.get() == &child) return true;
    return false;
}

InputEvent inRootSpace(const InputRoot& root, const InputEvent& ev)
{
    InputEvent e = ev;
    if (root.space == InputRoot::Space::Window) e.pos = e.local = ev.pixel;
    return e;
}

const InputRoot* rootOf(const std::vector<InputRoot>& stack, const UIDrawable& node)
{
    std::shared_ptr<UIDrawable> top;
    for (auto p = node.getParent(); p; p = p->getParent()) top = p;
    const UIDrawable& t = top ? *top : node;
    for (const auto& root : stack)
        if (stillLinked(root, nullptr, t)) return &root;
    return nullptr;
}

bool globalToLocal(const InputRoot& root, const UIDrawable& node, sf::Vector2f pos, sf::Vector2f& out)
{
    // The chain from the root member down to `node`.
    std::vector<std::shared_ptr<UIDrawable>> up;
    for (auto p = node.getParent(); p; p = p->getParent()) up.push_back(p);
    const UIDrawable* top = up.empty() ? &node : up.back().get();
    if (!stillLinked(root, nullptr, *top)) return false;
    sf::Vector2f p = pos - root.offset;
    for (auto it = up.rbegin(); it != up.rend(); ++it)
        p = (*it)->localToChildren((*it)->parentToLocal(p));
    out = node.parentToLocal(p);
    return true;
}

InputResult bubble(const InputRoot& root, const HitPath& path, const InputEvent& ev, bool over,
                   const std::function<void(const HitNode&)>& before, const HopHook& after)
{
    if (path.empty()) return InputResult::Pass;
    UIDrawable* target = path.back().node.get();
    InputResult result = InputResult::Pass;
    for (size_t i = path.size(); i-- > 0;) {
        const auto& hop = path[i];
        if (i + 1 < path.size() && !stillLinked(root, hop.node.get(), *path[i + 1].node)) break;
        if (i == 0 && path.size() > 1 && !stillLinked(root, nullptr, *hop.node)) break;
        if (before) before(hop);
        result = deliver(*hop.node, ev, hop.local, target, over);
        if (after) after(hop, result);
        if (result != InputResult::Pass || McRFPy_API::exitPending()) break;   // #557
    }
    return result;
}

InputResult bubbleButton(WindowInput::Capture& capture, const InputRoot& root, const HitPath& path,
                         const InputEvent& ev, bool press, unsigned bit)
{
    const bool window_space = root.space == InputRoot::Space::Window;
    if (press) {
        // Every drawable on the path observes the press first (UIDrawable::pressWithin).
        for (const HitNode& hop : path) hop.node->pressWithin(ev);
    }
    bool own_capture = press;
    const InputResult result = bubble(root, path, ev, true,
        [&](const HitNode& hop) {
            if (own_capture) capture = WindowInput::Capture{hop.node, bit, ev.serial, window_space};
        },
        [&](const HitNode& hop, InputResult r) {
            if (!own_capture) return;
            if (capture.serial != ev.serial || capture.holder.lock() != hop.node) own_capture = false;
            else if (r != InputResult::Consumed) capture = WindowInput::Capture{};
        });
    // Nobody consumed it (or a handler raised): no capture (4.5, 7).
    if (own_capture && result != InputResult::Consumed) capture = WindowInput::Capture{};
    return result;
}

void sendFocus(WindowInput& in, InputRoot::Space space, UIDrawable& d, InputKind kind)
{
    InputEvent ev;
    ev.kind = kind;
    ev.window = in.id;
    ev.serial = ++in.event_serial;
    ev.mods = in.mods;
    ev.pos = space == InputRoot::Space::Window ? in.pointer_px : in.pointer;
    ev.pixel = in.pointer_px;
    ev.local = ev.pos;
    ev.buttons_down = in.buttons_down;
    deliver(d, ev, ev.pos, &d, true);
}

InputResult deliver(UIDrawable& node, const InputEvent& ev, sf::Vector2f local,
                    UIDrawable* target, bool over)
{
    InputEvent e = ev;
    e.local = local;
    e.target = target;
    e.over = over;
    InputResult r = node.onInput(e);
    if (PyErr_Occurred()) {   // plan 7: a native onInput must not return with an error set
        print_callback_error("Input handler");
        r = InputResult::Failed;
    }
    return r;
}

}  // namespace mcrf
