#pragma once

#include "Common.h"
#include "Scene.h"
#include "GameEngine.h"

class PyScene: public Scene
{

public:
    PyScene(GameEngine*);
    void update() override final;
    void doAction(std::string, std::string) override final;
    void render() override final;

    void do_mouse_input(std::string, std::string);
    void do_mouse_hover(sf::Vector2f mousepos);  // #140 - Mouse enter/exit tracking (game coords)
    void do_mouse_leave();              // #363 - cursor left the window

    // #590: a button event for the mouse capture's holder, at the pointer position. Over the
    // holder (what a click here would reach) it is dispatched as any click is, its grid cells
    // included; elsewhere it goes to the holder's on_click only.
    void deliver_captured(UIDrawable* holder, const std::string& button, const std::string& type);

    // Dirty flag for z_index sorting optimization
    bool ui_elements_need_sort = true;

private:
    // #363 - Shared hover walk. in_window=false makes it an exit-only sweep (no
    // drawable may become hovered), which is what a window-leave means.
    // #590: `captured` (the mouse capture's holder, or null) gets no on_move from the walk; its
    // caller delivers that one wherever the pointer is.
    void dispatch_hover(sf::Vector2f mousepos, bool in_window, const UIDrawable* captured = nullptr);

    // #363 - Last cursor position seen by do_mouse_hover, reported to the exit
    // callbacks fired by do_mouse_leave (MouseLeft carries no coordinates).
    sf::Vector2f last_mouse_pos{0.f, 0.f};
};
