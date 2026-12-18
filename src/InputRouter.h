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

// One root to hit-test: a scene's drawables, and the offset render() draws them at.
struct InputRoot {
    std::shared_ptr<Children> children;
    sf::Vector2f offset{0.f, 0.f};
};

struct HitNode {
    std::shared_ptr<UIDrawable> node;
    sf::Vector2f local;            // the point in node's local space
};
using HitPath = std::vector<HitNode>;   // root first; back() is the target

// The topmost drawable of class `cls` at `pos` (game coordinates) and its ancestors, root
// first; empty if none. Children are tested in the space they are drawn in, a clipping
// drawable's children only inside it, invisible drawables and their subtrees not at all.
// `passive` (hover, step 5) collects the transparent drawables containing the point that were
// reached before the target.
HitPath hitTest(const InputRoot& root, sf::Vector2f pos, HitClass cls, HitPath* passive = nullptr);

// `node`'s local-space position of `pos`, through every ancestor's transform (the space
// hit-testing uses). False when `node` is no longer under `root` (detached).
bool globalToLocal(const InputRoot& root, const UIDrawable& node, sf::Vector2f pos, sf::Vector2f& out);

// Whether `child` is still a child of `parent` (null: a member of `root`).
bool stillLinked(const InputRoot& root, const UIDrawable* parent, const UIDrawable& child);

// Deliver `ev` to one node with its per-delivery fields set. A native onInput that left a
// Python error set is reported as a failure of that handler.
InputResult deliver(UIDrawable& node, const InputEvent& ev, sf::Vector2f local,
                    UIDrawable* target, bool over);

// #730: the one return rule for a handler's return value (a new reference, or null when it
// raised). Truthy consumes; falsy passes; a raise (reported under `what`, or the generic
// report for nullptr) fails.
InputResult input_result(PyObject* result, const char* what);

// (pos: Vector, button: MouseButton, action: InputState) for a button or (legacy, until step 6)
// wheel event. New reference, or null with the (engine-side) error printed.
PyObject* click_args(const InputEvent& ev, sf::Vector2f pos);

}  // namespace mcrf
