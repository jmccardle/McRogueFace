#pragma once
// Platform.h -- the engine's window, event, clipboard and input-query interface (#755).
//
// Engine code (GameEngine's event loop, the automation injectors, mcrfpy.Window,
// mcrfpy.Mouse, mcrf::clipboard) talks to the window system only through this header.
// A backend implements it; engine code never names the backend's own window, event or
// clipboard types.
//
//   * backend/sdl3/Sdl3Platform.cpp -- SDL3 (#731), desktop and web.
//   * backend/null/NullPlatform.cpp -- no window system: a window cannot be opened (the
//     null build runs --headless only), no clipboard, nothing is ever pressed.
//
// Conventions: text is UTF-8 (#477; the backend converts), sizes and positions are pixels,
// keys and buttons are the engine's names (src/EngineTypes.h, #754).

#include "Common.h"
#include "InputEvent.h"   // mcrf::Modifiers
#include "render/Image.h"  // mcrf::Image (tray icons)
#include <cstdint>
#include <memory>
#include <stdexcept>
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
    // KeyReleased (#821): the window is losing the focus, and this is the release the platform
    // made for a key held then (it precedes the FocusLost that follows it). GameEngine reports
    // the window unfocused from this event on. A key-up the window really received is false.
    bool from_focus_loss = false;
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
    // #731 B6: the window it happened in, as Window::id(); 0 when the backend does not say
    // (the application is asked to quit; a key or pointer event SDL gives no window). GameEngine
    // maps it to its window (0: the main window) and drops an event of a window it does not have.
    // Injected events leave it 0.
    std::uint32_t window = 0;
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
    // #732 S1: the window-system styles (mcrfpy.Window's). The engine asks whether the platform
    // honours a style (unsupported()) before it asks for one; a request it cannot carry out
    // anyway throws from create() or the setter.
    bool borderless = false;
    bool transparent = false;
    bool always_on_top = false;
    bool skip_taskbar = false;     // a utility window: no taskbar entry, no alt-tab
    bool focusable = true;
    // Shown at the window's first present (Q3), else hidden until setVisible(true). Every window
    // is created hidden, so the startup script's changes never flash.
    bool shown = true;
};

// What the window system did with a window's styles (Window::applied()): read back, not what
// was asked.
struct WindowStyleState {
    bool borderless = false;
    bool transparent = false;
    bool always_on_top = false;
    bool skip_taskbar = false;
    bool focusable = true;
};

// #732 S1: the window features a platform may lack. unsupported() answers for this platform
// now (live: a window manager or a compositor can come and go).
enum class Feature : uint8_t {
    Transparent, Borderless, AlwaysOnTop, SkipTaskbar, Unfocusable, Position,
    DesktopPointer,   // the pointer in desktop coordinates (mcrfpy.mouse.desktop_pos)
};

// A window is also the backbuffer its frames are drawn into: the render device makes a surface
// for the window this build's createWindow() made (RenderDevice::createSurface, #731 B6), and
// the backend reaches its own window type from it (backend/sdl3/Sdl3Window.h). Engine code
// draws through the device, never the window.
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
    // #732 S1 (Q3): a window is created hidden and mapped at its first present. setVisible(true)
    // maps it now; false unmaps it, and it stays unmapped through its first present.
    virtual void setVisible(bool visible) = 0;
    // Mapped, or to be mapped at the first present.
    virtual bool visible() const = 0;

    // #732 S1: window-system styles. The engine checks unsupported() first; a backend that is
    // still refused throws std::runtime_error with the window system's message. A style SDL
    // can set only at creation (skip taskbar everywhere; transparent except under X11's ARGB
    // visual, where it is a switch) re-creates the native window in place: size, position,
    // title, fullscreen, vsync, frame limit and cursor grab are kept (#757), and so is the
    // render device's surface (its GL context moves off the old window first).
    virtual void setBorderless(bool borderless) = 0;
    virtual void setTransparent(bool transparent) = 0;
    virtual void setAlwaysOnTop(bool on_top) = 0;
    virtual void setSkipTaskbar(bool skip) = 0;
    virtual void setFocusable(bool focusable) = 0;
    virtual WindowStyleState applied() const = 0;
    // Desktop coordinates of the window's top-left corner (SDL window coordinates: points, not
    // pixels, on a high-density display).
    virtual mcrf::Vector2i position() const = 0;
    // The usable area (without panels and docks) of the display the window is on: x, y, w, h.
    virtual mcrf::IntRect workArea() const = 0;

    virtual void setVsync(bool enabled) = 0;
    virtual void setFramerateLimit(unsigned limit) = 0;    // 0: unlimited
    // What the window does now (#757): kept across create(). vsync() is false when the
    // system refused it.
    virtual bool vsync() const = 0;
    virtual unsigned framerateLimit() const = 0;
    // #732 S5a: the frame loop's pacing, once per frame after every window has presented (the
    // engine calls it on the main window): sleeps out what is left of 1/framerateLimit() since
    // the previous call, as SFML's display() did after its swap. No-op at limit 0, and on the
    // web, where the browser runs the frames.
    virtual void waitForFrameLimit() = 0;

    virtual void setCursorVisible(bool visible) = 0;
    virtual void setCursorGrabbed(bool grabbed) = 0;

    // #731 B6: what this window's events carry in RawEvent::window. Not 0 while it is open, and
    // no other open window has it; 0 while it is closed.
    virtual std::uint32_t id() const = 0;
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

// -- The tray icon (#732 S4a). --
//
// A tray icon with a menu: entries (plain or checkbox), separators and submenus. On the device
// thread only (SDL: the main thread). Entries are named by a TrayEntryId, unique in the process
// and never reused, so a click read after its tray closed names nothing the engine still has.
// A click is not delivered to anyone directly: the backend queues it (SDL calls a tray entry's
// callback from inside its event pump) and the engine reads the queue with pollTrayClick() after
// its own event poll, and runs the Python callbacks from there.
using TrayEntryId = std::uint64_t;   // 0: none (and, as a menu, a tray's top menu)

enum class TrayEntryKind : uint8_t { Button, Checkbox, Submenu, Separator };

// The backend's failure, as one sentence. mcrfpy.Tray() raises RuntimeError with it. Only
// trayAvailable()'s reason names host packages (when they are what is missing).
struct TrayError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

class Tray {
public:
    virtual ~Tray() = default;   // removes the icon (close())

    // `icon` is RGBA8, top-left first; never empty. TrayError on failure.
    virtual void setIcon(const mcrf::Image& icon) = 0;
    // Stored; the backend may not be able to show it (AppIndicator has no tooltips:
    // tooltipShown() is then false).
    virtual void setTooltip(const std::string& tooltip) = 0;
    virtual bool tooltipShown() const = 0;

    // Appends an entry to `menu` (0: the top menu; else a Submenu entry of this tray) and returns
    // its id. `label` is ignored for a Separator. TrayError on failure.
    virtual TrayEntryId add(TrayEntryId menu, TrayEntryKind kind, const std::string& label,
                            bool checked) = 0;
    // What the system menu holds now (a checkbox the user clicked is checked here before the
    // click is read). An id this tray does not have is a std::logic_error.
    virtual std::string label(TrayEntryId entry) const = 0;
    virtual void setLabel(TrayEntryId entry, const std::string& label) = 0;
    virtual bool enabled(TrayEntryId entry) const = 0;
    virtual void setEnabled(TrayEntryId entry, bool enabled) = 0;
    virtual bool checked(TrayEntryId entry) const = 0;   // false for a non-checkbox
    virtual void setChecked(TrayEntryId entry, bool checked) = 0;
    // As a user's click: a checkbox toggles, and the click is queued (tests: _mcrf_testhooks).
    virtual void click(TrayEntryId entry) = 0;

    // Removes the icon and its menu. Idempotent; nothing of it is valid afterwards.
    virtual void close() = 0;
    virtual bool isOpen() const = 0;
};

// Whether this BUILD has a tray (the null backend and the web do not): false with the reason in
// `why` (one sentence), true with `why` cleared. Loads nothing; any thread.
bool trayInBuild(std::string* why);
// Whether this build, on this system, can make a tray: trayInBuild(), then on Linux whether the
// AppIndicator and GTK 3 libraries are installed, which it finds out by loading them (once; they
// stay loaded), so call it only when a tray is about to be made or asked for: never for a run
// that cannot have one (--headless; check that first). The reason names the packages to install.
// It cannot tell whether the desktop shows tray icons (GNOME needs an extension). Any thread.
bool trayAvailable(std::string* why);
// A new tray icon. TrayError when the system cannot make one (trayAvailable()'s reason, or what
// SDL said). On the device thread, with the video subsystem started (a window open).
std::unique_ptr<Tray> createTray(const mcrf::Image& icon, const std::string& tooltip);
// The next queued click (the entry's id), oldest first; false when there is none.
bool pollTrayClick(TrayEntryId& entry);

// -- What the backend this build links provides (backend/<name>/). --

// A window that is not open yet: create() opens it.
std::unique_ptr<Window> createWindow();
// #731 B6: the next pending event of any open window (SDL has one queue for all of them),
// RawEvent::window saying whose; false when there is none. On the device thread.
bool pollEvent(RawEvent& event);
Clipboard& clipboard();
// The desktop's video mode size (what fullscreen uses).
mcrf::Vector2u desktopSize();
// #451, #732: whether this process can make the GL resources it draws with: for the sdl3 backend,
// whether SDL's video starts with the driver order the windows use (X11, then native Wayland
// where there is no X server; SDL_VIDEO_DRIVER overrides), so a Wayland-only host has a display.
// The web always has its canvas. The null backend's textures need nothing (true). Asked through
// mcrf::display_available() (Display.h), which caches the first answer: the render device's first
// surface asks it at startup, on the main thread, where SDL's video may be started.
bool displayAvailable();
// #732 S1: "" when this platform honours `feature` for a window now, else why not: one clause
// in plain words, without the capability's name (mcrf::capabilities adds it).
std::string unsupported(Feature feature);
// The video driver in use ("x11", "wayland", "windows", "cocoa", "emscripten"), or "" when no
// window system has been started (headless with no display, the null backend).
std::string videoDriver();
// The pointer in desktop coordinates, which do not move with a window. Throws
// mcrf::NoDisplayError when there is no window system.
mcrf::Vector2i desktopPointer();
// Real-time device state, not the event stream (mcrfpy.keyboard and the engine's held keys
// follow the events, #497). Need no window.
bool isKeyPressed(mcrf::Key key);
bool isButtonPressed(mcrf::MouseButton button);

} // namespace mcrf::platform
