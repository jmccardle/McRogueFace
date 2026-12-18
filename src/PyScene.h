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
    void render() override final;

    void do_mouse_hover(sf::Vector2f mousepos);  // #140 - Mouse enter/exit tracking (game coords)
    void do_mouse_leave();              // #363 - cursor left the window

    // #730: a mouse button or (legacy, until step 6) wheel event: to the mouse capture's holder
    // (#590), else hit-tested (HitClass::Click) and bubbled from the target up to the root until
    // a handler consumes it; a consumed button press captures the mouse for its consumer.
    void routeButton(const mcrf::InputEvent& ev);
    // #590, #730: a button event for the capture's holder, wherever the pointer is: delivered
    // with the holder as target, `over` when a click here would reach the holder itself.
    void deliverCaptured(UIDrawable& holder, const mcrf::InputEvent& ev);
    // The scene's drawables as the router's root, sorted by z_index as render() draws them.
    mcrf::InputRoot inputRoot();

    // Dirty flag for z_index sorting optimization
    bool ui_elements_need_sort = true;

private:
    // #363 - Shared hover walk. in_window=false makes it an exit-only sweep (no
    // drawable may become hovered), which is what a window-leave means.
    // #590: `captured` (the mouse capture's holder, or null) gets no on_move from the walk; its
    // caller delivers that one wherever the pointer is.
    void dispatch_hover(sf::Vector2f mousepos, bool in_window, const UIDrawable* captured = nullptr);
};
