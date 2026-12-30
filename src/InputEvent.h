#pragma once
// #730: the input event and the per-window input state.
//
// One tagged struct, built on the stack once per raw event by GameEngine::processEvent (the
// translation step behind GameEngine::routeEvent, the single front door for window events and
// every automation injector). `local`, `over` and `target` belong to a delivery and are
// rewritten per receiver by the router (src/InputRouter.h).

#include "Common.h"
#include <bitset>
#include <cstdint>
#include <memory>
#include <vector>

class UIDrawable;

namespace mcrf {

using WindowId = uint32_t;   // 0 = the main window (the only one until #731)

enum class InputKind : uint8_t { MouseButton, MouseMove, MouseEnter, MouseExit, Scroll,
                                 Key, Text, FocusIn, FocusOut };
// A set of kinds, one bit per InputKind (UIDrawable::inputInterest / inputTracks).
constexpr unsigned inputBit(InputKind k) { return 1u << static_cast<unsigned>(k); }
constexpr unsigned kHoverKinds = inputBit(InputKind::MouseEnter) | inputBit(InputKind::MouseExit) |
                                 inputBit(InputKind::MouseMove);
enum class KeyState : uint8_t { Pressed, Released, Repeated };
// What one delivery of an event did (UIDrawable::onInput). The one return rule (#730): a
// handler consumes an event only by returning something truthy. Pass: no handler ran, or it
// returned None/False; the router offers the event to the next ancestor. Consumed: a handler
// returned truthy; bubbling stops, and a consumed press takes the mouse capture. Failed: a
// handler raised (or its result's truth value did); bubbling stops so no ancestor handles an
// event its descendant failed on, and no capture is taken.
enum class InputResult : uint8_t { Pass, Consumed, Failed };
struct Modifiers { bool shift = false, ctrl = false, alt = false, system = false; };

struct InputEvent {
    InputKind kind = InputKind::Key;
    WindowId  window = 0;
    uint64_t  serial = 0;        // per-window event counter: every routed event gets the next one
    uint64_t  keystroke = 0;     // #564: a Key and the Text it typed share it; 0 for other kinds
    Modifiers mods;              // as of this event (#497/#511)
    bool      injected = false;  // automation
    // pointer kinds
    mcrf::Vector2f pos;            // game coordinates (what Python receives)
    mcrf::Vector2f pixel;          // #730: the same point in window pixels (the engine overlay's space)
    mcrf::Vector2f local;          // pos in the receiver's local space; rewritten per delivery
    bool      located = true;    // #730: false when the receiver could not be located under a root
                                 // (removed, or its chain detached): `local` is then just `pos`
    bool      over = true;       // receiver is on the current hit path (false: capture, elsewhere)
    unsigned  buttons_down = 0;  // bit per mcrf::MouseButton held, this event's own change included
    mcrf::MouseButton button = mcrf::MouseButton::Left;   // MouseButton
    KeyState  state = KeyState::Pressed;          // MouseButton, Key
    mcrf::Vector2f scroll;         // Scroll: notches, +y = wheel up, +x = right; one axis per event
    mcrf::Key key = mcrf::Key::Unknown;  // Key
    uint32_t  codepoint = 0;     // Text (as the backend reported it; GameEngine::dispatchText filters)
    UIDrawable* target = nullptr;  // deepest node of the path (valid for the dispatch only)
};

// Everything one window's input stream decides. Owned by GameEngine, looked up by WindowId.
// PODs and weak_ptrs only: it holds no Python reference (nothing to release at exit, #468).
struct WindowInput {
    WindowId id = 0;
    uint64_t event_serial = 0;       // the last InputEvent::serial handed out
    uint64_t keystroke = 0;          // #564: serial of the last key event; its text shares it
    // #730 (plan 5): the keystroke whose PRESS (or REPEAT) scene.on_key consumed: its text still
    // goes to scene.on_text, but not to the focus chain (a scene hotkey types nothing).
    uint64_t scene_took_keystroke = 0;
    // #730 (decision D2): the keystroke whose PRESS (or REPEAT) the engine overlay consumed: its
    // text goes to the overlay only.
    uint64_t overlay_took_keystroke = 0;

    mcrf::Vector2f pointer{0.f, 0.f};  // #601: game coordinates, as of the last mouse event
    mcrf::Vector2f pointer_px{0.f, 0.f};  // #730: the same point in window pixels
    mcrf::Vector2f hover_pos{0.f, 0.f};  // #363: position of the last hover event (MouseMoved);
                                       // a window leave reports it to the exit callbacks
    mcrf::Vector2f hover_px{0.f, 0.f};   // #730: the same point in window pixels
    // #730: a pointer event (real or injected) has placed the pointer in the window, and it has
    // not left it or lost the focus since: `pointer` is where it still is.
    bool pointer_in_window = false;

    // #730 (plan 4.4): what the pointer hovers, as of the last hover event: the hover hit path
    // and the passive set (transparent drawables containing the point, reached before the
    // target). Exactly these drawables have `hovered` set. `notified`: the drawable has been
    // given its enter (or is being given it), so it is owed an exit. `serial` is the event that
    // set the state: a dispatch whose state a nested event replaced stops its stale deliveries.
    struct Hovered {
        std::weak_ptr<UIDrawable> node;
        unsigned depth = 0;          // ancestors above it (exits go deepest first, enters outermost first)
        bool notified = false;
        bool window_space = false;   // #730: it was hovered under the engine overlay (window pixels)
    };
    std::vector<Hovered> hover;
    uint64_t hover_serial = 0;
    unsigned buttons_down = 0;       // bit per mcrf::MouseButton; forgotten on focus loss

    Modifiers mods;                  // #497: the modifiers of the last key event
    std::bitset<mcrf::Key::KeyCount> keys_held;       // #549: the raw stream; forgotten on focus loss
    std::bitset<mcrf::Key::KeyCount> game_keys_held;  // #613: what isKeyHeld() reports
    // #730 (D2): keys whose PRESSED the engine overlay consumed. Until its RELEASED such a key is
    // the overlay's alone (its REPEATED and RELEASED go nowhere else) and never held for the
    // game; a key whose PRESSED the overlay passed is the game's for its whole press. Forgotten
    // on focus loss.
    std::bitset<mcrf::Key::KeyCount> overlay_keys;
    // The same for keys reported as mcrf::Key::Unknown (no code, and no scancode on every
    // backend), which cannot be told apart and have no repeat detection: they are one key, owned
    // by whoever its first PRESSED found, until a RELEASED.
    enum class KeyOwner : uint8_t { None, Overlay, Game };
    KeyOwner unknown_key_owner = KeyOwner::None;
    // #815: keys whose RELEASED the engine delivered on focus loss. Their real release, made
    // where the window could not see it, may still arrive (after refocus with the key still
    // down); it is dropped, once. A new press of the key ends this.
    std::bitset<mcrf::Key::KeyCount> focus_released;
    bool unknown_focus_released = false;
    bool key_event_repeat = false;   // #549: the last key event was an auto-repeat
    bool devtools_had_keyboard = false;  // #613: edge detector, see GameEngine::noteGameKey
    bool hotkey_text_pending = false;   // #508: drop the text of the swallowed hotkey keystroke
    bool focused = true;             // #591: as the focus events last reported it
    // #821: the focus loss has begun (focused is already false: the releases it causes are
    // being delivered) and on_unfocus is still owed; the FocusLost that ends it calls it.
    bool unfocus_pending = false;

    // #590, #730: the drawable that consumed a button press (its handler returned truthy) holds
    // the capture until every button it took is released. `buttons` has bit mcrf::MouseButton
    // per button held for it. `serial` is the InputEvent::serial of the press that set it: while
    // that press is still being dispatched, the router moves the capture up the path only if it
    // is still its own (a nested injected event may have ended or replaced it, review S2).
    // `window_space`: the holder took it under the engine overlay (#730), whose handlers get
    // window pixels; such a capture is invisible to Python (mcrfpy.mouse.capture is None).
    struct Capture {
        std::weak_ptr<UIDrawable> holder;
        unsigned buttons = 0;
        uint64_t serial = 0;
        bool window_space = false;
    } capture;
};

}  // namespace mcrf
