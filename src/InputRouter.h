#pragma once
// #730: the input router. One hit-test for every pointer class (plan 4.3), and the delivery
// of one event along a hit path: the target, then each ancestor, until one consumes it (3.3).
//
// No Python runs during a hit-test, so the tree cannot change under it, and it writes no
// drawable state (it only sorts a children vector whose z_index order is pending, as render
// would). Delivery runs Python; the path holds shared_ptrs, so every node stays alive, and a
// node is called only while the link below it (to the node called before) is intact.

#include "Common.h"
#include "Python.h"
#include "InputEvent.h"
#include <functional>
#include <memory>
#include <vector>

class UIDrawable;

namespace mcrf {

// The classes of pointer event, each with its own opacity: a drawable is a target for a class
// only if it handles one of the class's kinds (inputInterest). Per-kind opacity: a hover-only
// highlight over a button does not take the button's clicks.
enum class HitClass { Click, Hover, Scroll };
unsigned hitMask(HitClass cls);

using Children = std::vector<std::shared_ptr<UIDrawable>>;

// One root to hit-test: a scene's drawables, and the offset render() draws them at, or the
// engine overlay's root (#730). `space` is the coordinate space the root is drawn in: a scene's
// is game coordinates (InputEvent::pos), the overlay's window pixels (InputEvent::pixel).
// `visible` false: the root is not drawn (an invisible scene, row 23), so hitTest finds nothing
// in it; its drawables are still under it (globalToLocal, rootOf).
struct InputRoot {
    enum class Space { Game, Window };
    std::shared_ptr<Children> children;
    mcrf::Vector2f offset{0.f, 0.f};
    Space space = Space::Game;
    bool visible = true;
};

// `ev`'s position in `root`'s space.
inline mcrf::Vector2f pointIn(const InputRoot& root, const InputEvent& ev)
{
    return root.space == InputRoot::Space::Window ? ev.pixel : ev.pos;
}
// `ev` as `root`'s handlers see it: `pos` (and `local`, until a delivery sets it) in the
// root's space. A scene's root sees the event unchanged.
InputEvent inRootSpace(const InputRoot& root, const InputEvent& ev);

struct HitNode {
    std::shared_ptr<UIDrawable> node;
    mcrf::Vector2f local;            // the point in node's local space
};
using HitPath = std::vector<HitNode>;   // root first; back() is the target

// The topmost drawable of class `cls` at `pos` (game coordinates) and its ancestors, root
// first; empty if none. Children are tested in the space they are drawn in, a clipping
// drawable's children only inside it, invisible drawables and their subtrees not at all.
// `passive` (hover, step 5) collects the transparent drawables containing the point that were
// reached before the target.
HitPath hitTest(const InputRoot& root, mcrf::Vector2f pos, HitClass cls, HitPath* passive = nullptr);

// `node`'s local-space position of `pos`, through every ancestor's transform (the space
// hit-testing uses). False when `node` is no longer under `root` (detached).
bool globalToLocal(const InputRoot& root, const UIDrawable& node, mcrf::Vector2f pos, mcrf::Vector2f& out);

// Whether `child` is still a child of `parent` (null: a member of `root`).
bool stillLinked(const InputRoot& root, const UIDrawable* parent, const UIDrawable& child);

// #730: the root of `stack` that `node` is attached under (the one whose member is the node's
// top ancestor), or null when it is under none of them (detached).
const InputRoot* rootOf(const std::vector<InputRoot>& stack, const UIDrawable& node);

// #730 (plan 3.3): deliver `ev` along `path` (root first; back() is the target) from the target
// up to the root, until a node consumes it or fails, an exit is pending (#557), or the link to
// the node called before is broken (S3): a node taken out of its parent (or out of the root
// list) since the path was found stops the bubble there. `before` runs before each delivery and
// `after` after it (the mouse capture of a press). Returns the last delivery's result (Pass if
// none ran or every node passed). One loop for clicks, the wheel, keys and text.
using HopHook = std::function<void(const HitNode&, InputResult)>;
InputResult bubble(const InputRoot& root, const HitPath& path, const InputEvent& ev, bool over,
                   const std::function<void(const HitNode&)>& before = nullptr,
                   const HopHook& after = nullptr);

// #590, #730: a button event hit-tested on `root` (`path`, non-empty): bubbled as above, and a
// press is captured by the node that consumes it. The capture is set on each node before its
// handler runs, so whatever the handler does (an injected release included) finds it, and it
// stays only if the handler consumed the press. The outer dispatch touches it only while it is
// its own (tagged with the press's serial): a nested event may have ended or replaced it (S2).
// `bit`: the press's button bit. Shared by the scene and the engine overlay.
InputResult bubbleButton(WindowInput::Capture& capture, const InputRoot& root, const HitPath& path,
                         const InputEvent& ev, bool press, unsigned bit);

// #730 (plan 5): a FocusIn / FocusOut for `d`, an event of its own (the next serial), at the last
// pointer position in the space of the root `d` is under.
void sendFocus(WindowInput& in, InputRoot::Space space, UIDrawable& d, InputKind kind);

// Deliver `ev` to one node with its per-delivery fields set. A native onInput that left a
// Python error set is reported as a failure of that handler.
InputResult deliver(UIDrawable& node, const InputEvent& ev, mcrf::Vector2f local,
                    UIDrawable* target, bool over);

// #730: the one return rule for a handler's return value (a new reference, or null when it
// raised). Truthy consumes; falsy passes; a raise (reported under `what`, or the generic
// report for nullptr) fails.
InputResult input_result(PyObject* result, const char* what);

// (pos: Vector, button: MouseButton, action: InputState) for a button event. New reference, or null with the (engine-side) error printed.
PyObject* click_args(const InputEvent& ev, mcrf::Vector2f pos);
// (key: Key, action: InputState) for a key event, (text: str) for a text event: what
// scene.on_key / scene.on_text and every drawable's on_key / on_text receive. New reference,
// or null with the (engine-side) error printed.
PyObject* key_args(const InputEvent& ev);
PyObject* text_args(const InputEvent& ev);

}  // namespace mcrf
