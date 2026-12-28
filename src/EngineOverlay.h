#pragma once
// #730 (Milestone A, step 2): the engine overlay. One per window, owned by GameEngine beside the
// window's WindowInput: an engine-owned root drawn after the scene, its transitions and the
// profiler overlay, in window pixels (independent of game_resolution and the scaling mode).
//
// Invisible to user code by construction: it is not a Scene, not in any scene's children, not
// in mcrfpy.scenes / find() / screenshots (captureFrame() draws renderScene() only), and none of
// its drawables is ever given a Python wrapper. Rules for its content (native only):
//   - never create a Timer or an Animation for it (the launcher sweeps both); periodic work
//     ticks from GameEngine::doFrame, as TerminalLayer::tickAll does;
//   - never hand an overlay drawable to Python (no mcrf::to_python, no wrapper);
//   - add and remove only through add() / remove(), the membership choke point.
// It holds no Python reference today; GameEngine::releasePythonReferences() still empties it
// (#468), so the first content that ever holds a callable is released before CPython finalizes.

#include "Common.h"
#include "render/RenderContext.h"   // #755: what render() draws through
#include "InputEvent.h"
#include "InputRouter.h"
#include <memory>
#include <vector>

class UIDrawable;
class UIFrame;

namespace mcrf {

class EngineOverlay {
public:
    explicit EngineOverlay(WindowId window = 0);
    ~EngineOverlay();
    EngineOverlay(const EngineOverlay&) = delete;
    EngineOverlay& operator=(const EngineOverlay&) = delete;

    WindowId id() const { return id_; }
    // The root: a transparent frame the size of the window, with no handlers. Its children are
    // the overlay's content.
    const std::shared_ptr<UIFrame>& root() const { return root_; }
    bool empty() const;

    // The one membership choke point: `d` leaves wherever it was and goes on top of the
    // overlay's content (or at its own z_index if it has one).
    void add(const std::shared_ptr<UIDrawable>& d);
    // `d` leaves the overlay (no-op if it is not a direct member).
    void remove(const std::shared_ptr<UIDrawable>& d);
    // Whether `d` is attached under the root.
    bool contains(const UIDrawable& d) const;
    // Hover is hit-tested on pointer motion, so content that appears, disappears or moves under
    // a still pointer must say so: add() and remove() do, and content that changes its own
    // visibility or geometry calls markHoverDirty(). The engine then re-runs the hover diff at
    // the last pointer position once, at the start of the next frame
    // (GameEngine::refreshOverlayHover). takeHoverDirty() reads and clears the mark.
    void markHoverDirty() { hover_dirty_ = true; }
    bool takeHoverDirty() { const bool d = hover_dirty_; hover_dirty_ = false; return d; }
    // The overlay as the router's root: the root frame alone, in window pixels. The root has no
    // handlers, so it is never a target; it is the outermost ancestor on every overlay path.
    InputRoot inputRoot() const;

    // #730 (plan 3, decisions D2/D3): the overlay's own keyboard focus, never a scene's. A press
    // on overlay content focuses the deepest drawable on its Click path that handles a click
    // AND keys or text (else nothing); any other press clears it (GameEngine::routeButton).
    // While it is valid, key and text events go to its chain first; only a truthy return
    // consumes. A weak_ptr: no Python reference.
    // Whether `d` may hold the focus: under the root and visible up its chain (the root too).
    bool focusable(const UIDrawable& d) const;
    // Move the focus to `d` (null: none): the new state first, then the old drawable's FocusOut
    // (if it was given its FocusIn), then the new one's FocusIn, unless a callback moved the
    // focus again or an exit is pending (#557).
    void setFocus(WindowInput& in, std::shared_ptr<UIDrawable> d);
    // The focus as it stands, not validated (no handler runs): what a widget draws with.
    std::shared_ptr<UIDrawable> focus() const { return focus_.lock(); }
    // The focus, after ending it (with FocusOut) if it is no longer focusable. Null when none.
    std::shared_ptr<UIDrawable> validFocus(WindowInput& in);
    // A key or text event: to the focused drawable, then each ancestor, until one consumes it
    // (mcrf::bubble), in window pixels. Pass when nothing is focused.
    InputResult routeFocusChain(WindowInput& in, const InputEvent& ev);

    // The window was resized (or created): the root spans `size` window pixels. Its content is
    // told (UIDrawable::containerResized, through UIFrame::resize): every Panel on the overlay
    // is re-fitted inside the window (#749).
    void resize(mcrf::Vector2u size);
    // #755 S5: the overlay's own pass on the backbuffer (after the scene's, never in a
    // screenshot): window pixels, the root's size over the whole of a target of `target` size.
    mcrf::render::View view(mcrf::Vector2u target) const;
    // Draw the content into the current pass, which the caller opened in view(); nothing
    // when the overlay is empty.
    void draw(mcrf::render::RenderContext& ctx);

    // #468: drop the content (and the focus). The root itself stays.
    void release();

private:
    WindowId id_;
    std::shared_ptr<UIFrame> root_;
    std::shared_ptr<std::vector<std::shared_ptr<UIDrawable>>> members_;   // {root_}
    std::weak_ptr<UIDrawable> focus_;
    bool focus_notified_ = false;   // as Scene::focus_notified: owed a FocusOut
    uint64_t focus_serial_ = 0;     // focus changes: one a nested change overtook stops there
    bool hover_dirty_ = false;
};

}  // namespace mcrf
