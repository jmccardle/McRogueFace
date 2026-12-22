#pragma once

#include "Common.h"
#include "Scene.h"
#include "GameEngine.h"
#include "InputRouter.h"

class PyScene: public Scene
{

public:
    PyScene(GameEngine*);
    void update() override final;
    void doAction(std::string, std::string) override final;
    void render(mcrf::render::RenderContext& ctx) override final;

    // #730: a mouse button event that no capture took and the engine overlay did not cover
    // (GameEngine::routeButton): hit-tested (HitClass::Click) and bubbled from the target up to
    // the root until a handler consumes it; a consumed button press captures the mouse for its
    // consumer. The scene's half of the window's [overlay, scene] routing.
    void routeButton(const mcrf::InputEvent& ev);
    // #730 (plan 6): a wheel event: hit-tested at the pointer (HitClass::Scroll: only drawables
    // that handle the wheel are targets) and bubbled from the target up to the root until a
    // handler consumes it. Never captured, never moves hover or focus.
    void routeScroll(const mcrf::InputEvent& ev);
    // The scene's drawables as the router's root, sorted by z_index as render() draws them
    // (game coordinates; not hit-testable while the scene is invisible).
    mcrf::InputRoot inputRoot();

    // #730 (plan 5): keyboard focus.
    // Whether `d` is attached under this scene (its top ancestor is one of the scene's drawables).
    bool inScene(const UIDrawable& d);
    // Whether `d` may hold this scene's focus: attached under it and visible up its parent chain.
    bool focusable(const UIDrawable& d);
    // Whether a press on `d` focuses it: it handles a click (decision Q5) and keys or text.
    static bool takesFocusByClick(const UIDrawable& d);
    // Move the focus to `d` (null: none). The new state first, then the old drawable's
    // FocusOut (if it was given its FocusIn), then the new one's FocusIn, unless a callback
    // moved the focus again (then that change has delivered its own) or an exit is pending.
    // FocusIn only while a window shows this scene (#732 S5a: through that window's input): a
    // scene that is not shown remembers its focus, and resumeFocus() delivers it when it is.
    void setFocus(std::shared_ptr<UIDrawable> d);
    // The focus, after ending it (with FocusOut) if it is no longer focusable (removed, hidden,
    // destroyed: review S6). Runs Python. Null when nothing is focused.
    std::shared_ptr<UIDrawable> validFocus();
    // The scene stops / starts being shown in the window whose input `in` is
    // (GameEngine::leaveSceneInput / enterSceneInput). It keeps its focus: FocusOut on leaving,
    // FocusIn on returning if the drawable is still focusable (otherwise it is cleared lazily,
    // with nothing more owed).
    void suspendFocus(mcrf::WindowInput& in);
    void resumeFocus(mcrf::WindowInput& in);
    // A key or text event no scene handler consumed: to the focused drawable, then each of its
    // ancestors, until one consumes it (mcrf::bubble). Nothing when nothing is focused.
    void routeFocusChain(const mcrf::InputEvent& ev);

    // Dirty flag for z_index sorting optimization
    bool ui_elements_need_sort = true;

};
