#pragma once
// Platform.h -- the engine's window, event, clipboard and input-query interface (#755).
//
// Engine code (GameEngine's event loop, the automation injectors, mcrfpy.Window,
// mcrfpy.Mouse, mcrf::clipboard) talks to the window system only through this header.
// A backend implements it; engine code never names the backend's own window, event or
// clipboard types.
//
//   * backend/sfml/SfmlPlatform.cpp -- SFML Window on the desktop; compiled against the web
//     shim (platform/SDL2Types.h) it is SDL2.
//   * backend/sdl3/Sdl3Platform.cpp -- SDL3 (#731).
//   * backend/null/NullPlatform.cpp -- no window system: a window cannot be opened (the
//     null build runs --headless only), no clipboard, nothing is ever pressed.
//
// Conventions: text is UTF-8 (#477; the backend converts), sizes and positions are pixels,
// keys and buttons are the engine's names (src/EngineTypes.h, #754).

#include "Common.h"
#include "InputEvent.h"   // mcrf::Modifiers
#include <cstdint>
#include <memory>
#include <string>

namespace mcrf::platform {

// One window event, in the engine's terms. Field-for-field what GameEngine::routeEvent
// reads; the automation injectors build the same struct (#730: one front door).
struct RawEvent {
    enum class Type : uint8_t {
        None,
        Closed, Resized, FocusLost, FocusGained,
        TextEntered, KeyPressed, KeyReleased,
        MouseWheelScrolled, MouseButtonPressed, MouseButtonReleased, MouseMoved,
        MouseEntered, MouseLeft,
    };
    Type type = Type::None;
    // KeyPressed / KeyReleased. mods: as the backend reported them for this event (X11
    // reports the state from before a modifier key's own event; GameEngine corrects that
    // from the held keys, #511).
    mcrf::Key key = mcrf::Key::Unknown;
    mcrf::Modifiers mods;
    // TextEntered: one code point, as the backend reported it (GameEngine filters).
    uint32_t codepoint = 0;
    // Mouse events: the pointer, in window pixels (game coordinates for an injected event).
    mcrf::MouseButton button = mcrf::MouseButton::Left;
    mcrf::Vector2i pos;
    // MouseWheelScrolled: notches on one axis; positive is up, or right when horizontal.
    float delta = 0.f;
    bool horizontal = false;
    // Resized: the new size of the window.
    mcrf::Vector2u size;
};

enum class WindowStyle : uint8_t {
    Resizable,   // title bar, close button, resizable border
    Fixed,       // title bar and close button
    Fullscreen,
};

struct WindowDesc {
    mcrf::Vector2u size{1024, 768};
    std::string title;             // UTF-8
    WindowStyle style = WindowStyle::Resizable;
};

// A window is also the backbuffer its frames are drawn into: render::createDevice() is given
// the window this build's createWindow() made, and the backend reaches its own window type
// from it (backend/sfml/SfmlWindow.h). Engine code draws through the device, never the window.
class Window {
public:
    virtual ~Window() = default;

    // Opens the window; on an open window, applies new settings (mcrfpy.Window.resolution and
    // .fullscreen). The object stays the same, and so do the window's vsync, frame limit,
    // title and cursor settings (#757): a backend that has to re-create its native window
    // re-applies them.
    virtual void create(const WindowDesc& desc) = 0;
    virtual void close() = 0;
    virtual bool isOpen() const = 0;
    virtual bool hasFocus() const = 0;

    // The style it was last created with (#757: fullscreen is this, never a size comparison).
    virtual WindowStyle style() const = 0;
    virtual mcrf::Vector2u size() const = 0;
    virtual void setSize(mcrf::Vector2u size) = 0;
    virtual void setPosition(mcrf::Vector2i position) = 0;   // of the window on the desktop
    virtual void setTitleUtf8(const std::string& title) = 0;
    virtual void setVisible(bool visible) = 0;

    virtual void setVsync(bool enabled) = 0;
    virtual void setFramerateLimit(unsigned limit) = 0;    // 0: unlimited
    // What the window does now (#757): kept across create(). vsync() is false when the
    // system refused it.
    virtual bool vsync() const = 0;
    virtual unsigned framerateLimit() const = 0;

    virtual void setCursorVisible(bool visible) = 0;
    virtual void setCursorGrabbed(bool grabbed) = 0;

    // The next pending event; false when there is none.
    virtual bool pollEvent(RawEvent& event) = 0;
};

// The system clipboard. mcrf::clipboard (src/Clipboard.h) decides whether a run uses it
// (headless runs keep an in-process store instead) and refuses text containing NUL.
class Clipboard {
public:
    virtual ~Clipboard() = default;
    // false on failure, with the backend's message in `error` (if given); `out` unchanged.
    virtual bool get(std::string& out, std::string* error) = 0;
    virtual bool set(const std::string& text, std::string* error) = 0;
};

// -- What the backend this build links provides (backend/<name>/). --

// A window that is not open yet: create() opens it.
std::unique_ptr<Window> createWindow();
Clipboard& clipboard();
// The desktop's video mode size (what fullscreen uses).
mcrf::Vector2u desktopSize();
// Real-time device state, not the event stream (mcrfpy.keyboard and the engine's held keys
// follow the events, #497). Need no window.
bool isKeyPressed(mcrf::Key key);
bool isButtonPressed(mcrf::MouseButton button);

} // namespace mcrf::platform
