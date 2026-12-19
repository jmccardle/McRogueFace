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
    // The overlay as the router's root: the root frame alone, in window pixels. The root has no
    // handlers, so it is never a target; it is the outermost ancestor on every overlay path.
    InputRoot inputRoot() const;

    // The window was resized (or created): the root spans `size` window pixels.
    void resize(sf::Vector2u size);
    // Draw the content in window pixels onto `target` (the window, never a capture target);
    // nothing, and no view change, when the overlay is empty.
    void draw(sf::RenderTarget& target);

    // #468: drop the content (and the focus). The root itself stays.
    void release();

private:
    WindowId id_;
    std::shared_ptr<UIFrame> root_;
    std::shared_ptr<std::vector<std::shared_ptr<UIDrawable>>> members_;   // {root_}
};

}  // namespace mcrf
