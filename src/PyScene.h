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

    // #730 (plan 4.4): a pointer motion. The hover hit path (HitClass::Hover) and its passive
    // set are diffed against the window's hover state; the new state and every `hovered` bit are
    // committed first, then the drawables that left get MouseExit (deepest first), those that
    // came get MouseEnter (outermost first), and every hovered drawable gets MouseMove. A
    // drawable gets a kind only if it handles or tracks it. The mouse capture's holder (#590)
    // gets its MouseMove once, wherever the pointer is.
    void routeHover(const mcrf::InputEvent& ev);
    // #730: the pointer is over nothing of this scene: the window lost it (#363) or its focus
    // (#367), or this scene stops being current (review S9). The same diff, against nothing;
    // exits report `pos`.
    void clearHover(mcrf::WindowId window, sf::Vector2f pos);

    // #730: a mouse button event: to the mouse capture's holder (#590), else hit-tested
    // (HitClass::Click) and bubbled from the target up to the root until a handler consumes it;
    // a consumed button press captures the mouse for its consumer.
    void routeButton(const mcrf::InputEvent& ev);
    // #730 (plan 6): a wheel event: hit-tested at the pointer (HitClass::Scroll: only drawables
    // that handle the wheel are targets) and bubbled from the target up to the root until a
    // handler consumes it. Never captured, never moves hover or focus.
    void routeScroll(const mcrf::InputEvent& ev);
    // #590, #730: a button event for the capture's holder, wherever the pointer is: delivered
    // with the holder as target, `over` when a click here would reach the holder itself.
    void deliverCaptured(UIDrawable& holder, const mcrf::InputEvent& ev);
    // The scene's drawables as the router's root, sorted by z_index as render() draws them.
    mcrf::InputRoot inputRoot();

    // Dirty flag for z_index sorting optimization
    bool ui_elements_need_sort = true;

private:
    // The hover diff of routeHover / clearHover. `over`: hit-test at ev.pos (false: nothing).
    void hoverTo(const mcrf::InputEvent& ev, bool over);
};
