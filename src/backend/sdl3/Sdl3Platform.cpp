// Sdl3Platform.cpp -- platform/Platform.h over SDL3 (#731 B3, plan-731 section 7).
//
// The window (SDL_Window, made with SDL_WINDOW_OPENGL for the device), its events translated to
// RawEvent, the clipboard, the desktop size and the real-time input queries. The event contract
// is platform/Platform.h's; the key and text behaviour below is the engine's on every platform.
//
//   * Keys are the letter on the key (decision Q4): the SDL key code, through the table in
//     Sdl3Keys.h. Auto-repeats arrive as KeyPressed, and GameEngine reports them as REPEATED
//     (#549).
//   * Text: SDL3 sends none until asked (SDL_StartTextInput, at create()). One TextEntered per
//     code point, in order. SFML on X11 also reported Backspace, Tab, Enter and Escape as text
//     (8, 9, 13, 27); SDL3 does not, and nothing in the engine reads them (GameEngine's
//     dispatchText drops every control character, #495): tests/LEDGER-731.md, B3.
//   * Wheel: SDL3's y is positive up and x positive right, which is RawEvent's convention; a
//     diagonal scroll is two events, vertical first.
//   * Re-creating an open window (#757) reconfigures it in place: the GL context, vsync, the
//     frame limit, the title and the cursor settings survive.
//   * Vsync and the frame limit belong to the window. Vsync takes effect at present(), which is
//     the device's (Sdl3Window.h: applyVsync(), setSwapInterval()); the frame limit is slept out once per frame by
//     the engine, after every window presented (waitForFrameLimit(), #732 S5a).
//   * Linux video driver (decision Q3): X11 first (it also runs on Wayland desktops, through
//     XWayland), native Wayland only where there is no X server, with a warning that the window
//     cannot be positioned there. SDL_VIDEO_DRIVER in the environment overrides this.

#include "platform/Platform.h"
#include "backend/sdl3/Sdl3Window.h"
#include "backend/sdl3/Sdl3Keys.h"
#include "backend/sdl3/Sdl3Context.h"   // applyPixelFormatAttributes
#include "Capability.h"   // warnOnce
#include "Display.h"      // NoDisplayError
#include "Utf8.h"         // next_codepoint
#include "render/Texture.h"   // render::onDeviceThread

#include <SDL3/SDL.h>
// The engine keeps its own main() (plan-731 section 2.3): SDL_MAIN_HANDLED stops SDL_main.h
// from renaming it, and initVideo() calls SDL_SetMainReady() instead.
#define SDL_MAIN_HANDLED
#include <SDL3/SDL_main.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <deque>
#include <stdexcept>
#include <string>
#include <vector>

namespace mcrf::platform {

namespace sdl3 {

void initVideo()
{
    static const bool main_ready = [] {
        SDL_SetMainReady();
#if defined(__linux__) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
        // Q3: X11 before Wayland. A hint, so SDL_VIDEO_DRIVER in the environment still wins.
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "x11,wayland");
#endif
#if defined(__EMSCRIPTEN__)
        // The web (#731 B7, plan section 10). The window is the page's #canvas (the shells'
        // element, which GameEngine sizes from). Keys are read from the canvas, not from the
        // whole page (SDL's default, "#window"): the playground's code editor and REPL
        // (shell.html) then get their own keystrokes, and SDL never calls preventDefault() on
        // them. The canvas takes the keyboard when it has the focus, which a click on it gives
        // (tabindex, and the shells focus it on mousedown).
        SDL_SetHint(SDL_HINT_EMSCRIPTEN_CANVAS_SELECTOR, "#canvas");
        SDL_SetHint(SDL_HINT_EMSCRIPTEN_KEYBOARD_ELEMENT, "#canvas");
#endif
        return true;
    }();
    (void)main_ready;
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO))
        throw mcrf::NoDisplayError(std::string("SDL could not start its video subsystem: ") +
                                   SDL_GetError());
}

void quitVideo() { SDL_QuitSubSystem(SDL_INIT_VIDEO); }

} // namespace sdl3

namespace {

// A reference on the video subsystem for as long as the process runs, taken by the first
// thing that needs one without a window (the clipboard, the mouse query). false, with the
// reason in `error`, when it cannot start.
bool videoForQueries(std::string* error)
{
    static bool started = false;
    if (started) return true;
    try {
        sdl3::initVideo();
    } catch (const mcrf::NoDisplayError& e) {
        if (error) *error = e.what();
        return false;
    }
    started = true;
    return true;
}

mcrf::Modifiers modsFrom(SDL_Keymod mod)
{
    mcrf::Modifiers m;
    m.shift = (mod & SDL_KMOD_SHIFT) != 0;
    m.ctrl = (mod & SDL_KMOD_CTRL) != 0;
    m.alt = (mod & SDL_KMOD_ALT) != 0;
    m.system = (mod & SDL_KMOD_GUI) != 0;
    return m;
}

bool buttonFrom(Uint8 sdl_button, mcrf::MouseButton& out)
{
    switch (sdl_button) {
        case SDL_BUTTON_LEFT:   out = mcrf::MouseButton::Left; return true;
        case SDL_BUTTON_RIGHT:  out = mcrf::MouseButton::Right; return true;
        case SDL_BUTTON_MIDDLE: out = mcrf::MouseButton::Middle; return true;
        case SDL_BUTTON_X1:     out = mcrf::MouseButton::XButton1; return true;
        case SDL_BUTTON_X2:     out = mcrf::MouseButton::XButton2; return true;
        default:                return false;   // an unknown button is dropped
    }
}

class Sdl3Window;
// #731 B6: SDL has one event queue for every window. The free pollEvent() reads it and finds the
// window an event names among these (device thread only, as windows are); what one SDL event
// becomes beyond the first RawEvent (the rest of a multi-code-point text, the second axis of a
// diagonal scroll) waits in pendingEvents().
std::vector<Sdl3Window*>& liveWindows()
{
    static std::vector<Sdl3Window*> windows;
    return windows;
}
std::deque<RawEvent>& pendingEvents()
{
    static std::deque<RawEvent> pending;
    return pending;
}

class Sdl3Window final : public Window {
public:
    Sdl3Window() { liveWindows().push_back(this); }
    ~Sdl3Window() override
    {
        close();
        auto& all = liveWindows();
        all.erase(std::remove(all.begin(), all.end(), this), all.end());
    }

    void create(const WindowDesc& desc) override
    {
        if (window_) {   // #757: in place
            apply(desc);
            return;
        }
        sdl3::initVideo();
        SDL_WindowFlags flags = SDL_WINDOW_OPENGL;
        if (desc.style == WindowStyle::Resizable) flags |= SDL_WINDOW_RESIZABLE;
        // The device's pixel format, so its GL context can be made current here and moved to its
        // hidden window when this one goes (Sdl3Context.h).
        sdl3::applyPixelFormatAttributes();
        window_ = SDL_CreateWindow(desc.title.c_str(), int(desc.size.x), int(desc.size.y), flags);
        if (!window_) {
            const std::string err = SDL_GetError();
            sdl3::quitVideo();
            throw mcrf::NoDisplayError("SDL_CreateWindow failed: " + err);
        }
        id_ = SDL_GetWindowID(window_);
        swap_interval_ = -1;     // a new drawable: nothing set on it yet
        vsync_pending_ = true;   // the device applies vsync once its context is current here
        size_ = pixelSize();
        style_ = desc.style == WindowStyle::Fullscreen ? WindowStyle::Fixed : desc.style;
        if (desc.style == WindowStyle::Fullscreen) apply(desc);
        if (!SDL_StartTextInput(window_)) {
            const std::string err = SDL_GetError();
            close();
            throw std::runtime_error("SDL_StartTextInput failed: " + err);
        }
        if (std::strcmp(SDL_GetCurrentVideoDriver(), "wayland") == 0)
            mcrf::warnOnce("window positioning",
                           "SDL is using native Wayland (no X server was found), where a "
                           "window cannot be placed on the desktop: Window.center() and "
                           "positions are ignored");
    }

    void close() override
    {
        if (!window_) return;
        SDL_StopTextInput(window_);
        SDL_DestroyWindow(window_);
        window_ = nullptr;
        auto& pending = pendingEvents();
        pending.erase(std::remove_if(pending.begin(), pending.end(),
                                     [this](const RawEvent& e) { return e.window == id_; }),
                      pending.end());
        id_ = 0;
        sdl3::quitVideo();
    }

    bool isOpen() const override { return window_ != nullptr; }
    bool hasFocus() const override
    {
        return window_ && (SDL_GetWindowFlags(window_) & SDL_WINDOW_INPUT_FOCUS);
    }

    WindowStyle style() const override { return style_; }

    // The size as of the last Resized this window reported (or the last size it was given), as
    // SFML's getSize(): SDL updates its own as soon as it reads the window system's events, so
    // pointer events read in the same batch, before the Resized, would otherwise be mapped with
    // a size they did not happen in.
    mcrf::Vector2u size() const override { return window_ ? size_ : mcrf::Vector2u(0, 0); }

    void setSize(mcrf::Vector2u s) override
    {
        SDL_SetWindowSize(open("setSize"), int(s.x), int(s.y));
        SDL_SyncWindow(window_);
        size_ = pixelSize();
    }
    void setPosition(mcrf::Vector2i p) override
    {
        SDL_SetWindowPosition(open("setPosition"), p.x, p.y);   // Wayland: warned at create()
        SDL_SyncWindow(window_);
    }
    void setTitleUtf8(const std::string& title) override
    {
        SDL_SetWindowTitle(open("setTitle"), title.c_str());   // UTF-8 natively
    }
    void setVisible(bool visible) override
    {
        if (visible) SDL_ShowWindow(open("setVisible"));
        else SDL_HideWindow(open("setVisible"));
    }

    void setVsync(bool enabled) override
    {
        vsync_requested_ = enabled;
        vsync_ = enabled;
        // #732 S5a: applied now only if the context is current on THIS window's drawable (the
        // interval is per drawable on some stacks); else the device applies it when it next
        // makes the context current here (Sdl3Window.h: vsyncPending()).
        if (window_ && SDL_GL_GetCurrentContext() && SDL_GL_GetCurrentWindow() == window_) applyVsync();
        else vsync_pending_ = true;
    }
    void setFramerateLimit(unsigned limit) override { frame_limit_ = limit; }
    bool vsync() const override { return vsync_; }
    unsigned framerateLimit() const override { return frame_limit_; }

    void setCursorVisible(bool visible) override
    {
        open("setCursorVisible");
        if (visible) SDL_ShowCursor();
        else SDL_HideCursor();
    }
    void setCursorGrabbed(bool grabbed) override
    {
        SDL_SetWindowMouseGrab(open("setCursorGrabbed"), grabbed);
    }

    std::uint32_t id() const override { return window_ ? std::uint32_t(id_) : 0; }

    // -- for pollEvent() --

    bool isOurs(SDL_WindowID id) const { return window_ && id == id_; }
    // The size a Resized reports (size()).
    void noteSize(mcrf::Vector2u s) { size_ = s; }

    // Window coordinates to pixels (Platform.h: positions are pixels). 1 unless the window has
    // a pixel density above 1, which B never asks for (plan-731 section 7.1).
    mcrf::Vector2i pixels(float x, float y) const
    {
        const float d = SDL_GetWindowPixelDensity(window_);
        const float k = d > 0.f ? d : 1.f;
        return mcrf::Vector2i(int(x * k), int(y * k));   // truncated, as SFML's integers are
    }

    // -- for the device (Sdl3Window.h) --

    SDL_Window* sdl() const { return window_; }

    bool applyVsync()
    {
#if defined(__EMSCRIPTEN__)
        // The browser presents the canvas with the page, in step with the display, whatever
        // the swap interval: there is no tearing to prevent. SDL's Emscripten driver turns a
        // swap interval into emscripten_set_main_loop_timing() (0: setTimeout(0), as fast as
        // the page allows), which would replace the frame pacing GameEngine sets from
        // framerate_limit. So nothing is asked of SDL; the setting is kept and read back.
        vsync_pending_ = false;
        vsync_ = vsync_requested_;
        return true;
#else
        vsync_pending_ = false;
        if (setSwapInterval(vsync_requested_ ? 1 : 0)) {
            vsync_ = vsync_requested_;
            return true;
        }
        if (vsync_requested_)
            mcrf::warnOnce("vsync", std::string("the GL driver refused a swap interval of 1 (") +
                                        SDL_GetError() + "); frames are not synchronised");
        vsync_ = false;
        // What the driver kept is taken to be 0 (no vsync), so present() does not ask again
        // every frame.
        swap_interval_ = 0;
        context_swap_interval = 0;
        return false;
#endif
    }

    void waitForFrameLimit() override
    {
#if defined(__EMSCRIPTEN__)
        // The browser runs the frames (GameEngine's emscripten_set_main_loop_timing is the
        // limit, plan 7.1). Sleeping here would block the page's only thread.
#else
        // As SFML's Window::display(): sleep out what is left of 1/limit since the last
        // present, then start counting the next frame.
        if (frame_limit_ > 0) {
            const Uint64 period = 1000000000ull / frame_limit_;
            const Uint64 now = SDL_GetTicksNS();
            if (last_present_ns_ && now - last_present_ns_ < period)
                SDL_DelayPrecise(period - (now - last_present_ns_));
        }
        last_present_ns_ = SDL_GetTicksNS();
#endif
    }

private:
    SDL_Window* open(const char* what) const
    {
        if (!window_) throw std::logic_error(std::string("Window::") + what + ": not open");
        return window_;
    }

    // New settings on the open window: style, then size, then title; SDL_SyncWindow waits
    // for the window system to carry them out (they are requests in SDL3).
    void apply(const WindowDesc& desc)
    {
        if (desc.style == WindowStyle::Fullscreen) {
            // The desktop's mode is SDL's borderless fullscreen; any other size is a video mode
            // change to the closest mode the display has (SFML also switched modes).
            const SDL_DisplayID display = SDL_GetDisplayForWindow(window_);
            const SDL_DisplayMode* desktop = SDL_GetDesktopDisplayMode(display);
            if (!desktop)
                throw std::runtime_error(std::string("SDL could not read the display mode: ") +
                                         SDL_GetError());
            bool ok;
            if (int(desc.size.x) == desktop->w && int(desc.size.y) == desktop->h) {
                ok = SDL_SetWindowFullscreenMode(window_, nullptr);
            } else {
                SDL_DisplayMode mode;
                if (!SDL_GetClosestFullscreenDisplayMode(display, int(desc.size.x),
                                                         int(desc.size.y), 0.f, false, &mode))
                    throw std::runtime_error("the display has no fullscreen mode near " +
                                             std::to_string(desc.size.x) + "x" +
                                             std::to_string(desc.size.y) + ": " + SDL_GetError());
                ok = SDL_SetWindowFullscreenMode(window_, &mode);
            }
            if (!ok || !SDL_SetWindowFullscreen(window_, true))
                throw std::runtime_error(std::string("SDL could not make the window fullscreen: ") +
                                         SDL_GetError());
        } else {
            if (style_ == WindowStyle::Fullscreen && !SDL_SetWindowFullscreen(window_, false))
                throw std::runtime_error(std::string("SDL could not leave fullscreen: ") +
                                         SDL_GetError());
            SDL_SetWindowResizable(window_, desc.style == WindowStyle::Resizable);
            SDL_SetWindowSize(window_, int(desc.size.x), int(desc.size.y));
        }
        SDL_SetWindowTitle(window_, desc.title.c_str());
        SDL_SyncWindow(window_);
        // SDL3 makes an X11 window fullscreen by asking the window manager; with none, nothing
        // happens. Say so rather than report a fullscreen window that is not.
        const bool is_fullscreen = (SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN) != 0;
        if (is_fullscreen != (desc.style == WindowStyle::Fullscreen)) {
            size_ = pixelSize();
            if (is_fullscreen) style_ = WindowStyle::Fullscreen;   // else: as it was
            throw std::runtime_error(std::string("the window system did not ") +
                                     (is_fullscreen ? "leave fullscreen" : "make the window fullscreen") +
                                     " (on X11 that takes a window manager)");
        }
        style_ = desc.style;
        size_ = pixelSize();
    }


    mcrf::Vector2u pixelSize() const
    {
        int w = 0, h = 0;
        SDL_GetWindowSizeInPixels(window_, &w, &h);
        return {unsigned(w), unsigned(h)};
    }

public:
    // #732 S5a: THE place a swap interval is set (vsync and the device's present alike), on the
    // context current on this window. It is per drawable on some GL stacks and per context on
    // others, so it is set when either this drawable's or the context's last differs.
    bool setSwapInterval(int interval)
    {
        if (swap_interval_ == interval && context_swap_interval == interval) return true;
        if (!SDL_GL_SetSwapInterval(interval)) return false;   // the caller reports a refusal
        swap_interval_ = interval;
        context_swap_interval = interval;
        return true;
    }
    bool vsyncPending() const { return vsync_pending_; }
    // The interval last set on the one GL context (-1: none yet). The engine has one context.
    static inline int context_swap_interval = -1;

private:
    SDL_Window* window_ = nullptr;
    SDL_WindowID id_ = 0;
    int swap_interval_ = -1;      // the interval last set on this window's drawable (-1: none)
    bool vsync_pending_ = true;   // vsync asked for, not yet applied on this drawable
    mcrf::Vector2u size_;
    WindowStyle style_ = WindowStyle::Resizable;
    bool vsync_requested_ = false;
    bool vsync_ = false;
    unsigned frame_limit_ = 0;
    Uint64 last_present_ns_ = 0;
};

Sdl3Window& own(Window& window)
{
    auto* w = dynamic_cast<Sdl3Window*>(&window);
    if (!w) throw std::logic_error("not a window of the SDL3 backend");
    return *w;
}

// The open window SDL's id names, or null (0, a closed window, or one that is not the engine's:
// the device's hidden GL carrier).
Sdl3Window* windowFor(SDL_WindowID id)
{
    if (!id) return nullptr;
    for (Sdl3Window* w : liveWindows())
        if (w->isOurs(id)) return w;
    return nullptr;
}

// Window coordinates to pixels for `w` (density 1 when SDL names no window of ours).
mcrf::Vector2i pixelsIn(const Sdl3Window* w, float x, float y)
{
    return w ? w->pixels(x, y) : mcrf::Vector2i(int(x), int(y));
}

// SDL event -> RawEvent(s). false for the events the engine has no use for. Window events of a
// window that is not ours are dropped; a key, text or pointer event keeps RawEvent::window 0
// when SDL names no window of ours (GameEngine gives it to the main window).
bool translate(const SDL_Event& in, RawEvent& out)
{
    out = RawEvent{};
    using T = RawEvent::Type;
    auto& pending = pendingEvents();
    switch (in.type) {
        case SDL_EVENT_QUIT:
            out.type = T::Closed;
            return true;
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        case SDL_EVENT_WINDOW_FOCUS_GAINED:
        case SDL_EVENT_WINDOW_FOCUS_LOST:
        case SDL_EVENT_WINDOW_MOUSE_ENTER:
        case SDL_EVENT_WINDOW_MOUSE_LEAVE: {
            Sdl3Window* w = windowFor(in.window.windowID);
            if (!w) return false;
            out.window = in.window.windowID;
            switch (in.type) {
                case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
                    out.type = T::Closed;
                    break;
                case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
                    out.type = T::Resized;
                    out.size = mcrf::Vector2u(unsigned(in.window.data1), unsigned(in.window.data2));
                    w->noteSize(out.size);
                    break;
                case SDL_EVENT_WINDOW_FOCUS_GAINED:
                case SDL_EVENT_WINDOW_FOCUS_LOST:
                    out.type = in.type == SDL_EVENT_WINDOW_FOCUS_GAINED ? T::FocusGained : T::FocusLost;
                    break;
                default:
                    out.type = in.type == SDL_EVENT_WINDOW_MOUSE_ENTER ? T::MouseEntered : T::MouseLeft;
                    break;
            }
            return true;
        }
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
            out.type = in.type == SDL_EVENT_KEY_DOWN ? T::KeyPressed : T::KeyReleased;
            out.key = sdl3::keyFromSdl(in.key.key);
            out.mods = modsFrom(in.key.mod);
            if (windowFor(in.key.windowID)) out.window = in.key.windowID;
            return true;
        case SDL_EVENT_TEXT_INPUT: {
            const std::string text = in.text.text ? in.text.text : "";
            const std::uint32_t window = windowFor(in.text.windowID) ? in.text.windowID : 0;
            bool first = true;
            for (size_t i = 0; i < text.size();) {
                RawEvent t;
                t.type = T::TextEntered;
                t.codepoint = mcrf::utf8::next_codepoint(text, i);
                t.window = window;
                if (first) out = t;
                else pending.push_back(t);
                first = false;
            }
            return !first;
        }
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            if (!buttonFrom(in.button.button, out.button)) return false;
            const Sdl3Window* w = windowFor(in.button.windowID);
            out.type = in.type == SDL_EVENT_MOUSE_BUTTON_DOWN ? T::MouseButtonPressed
                                                              : T::MouseButtonReleased;
            out.pos = pixelsIn(w, in.button.x, in.button.y);
            if (w) out.window = in.button.windowID;
            return true;
        }
        case SDL_EVENT_MOUSE_MOTION: {
            const Sdl3Window* w = windowFor(in.motion.windowID);
            out.type = T::MouseMoved;
            out.pos = pixelsIn(w, in.motion.x, in.motion.y);
            if (w) out.window = in.motion.windowID;
            return true;
        }
        case SDL_EVENT_MOUSE_WHEEL: {
            const float k = in.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1.f : 1.f;
            const float dy = in.wheel.y * k, dx = in.wheel.x * k;
            if (dy == 0.f && dx == 0.f) return false;
            const Sdl3Window* w = windowFor(in.wheel.windowID);
            RawEvent wheel;
            wheel.type = T::MouseWheelScrolled;
            wheel.pos = pixelsIn(w, in.wheel.mouse_x, in.wheel.mouse_y);
            if (w) wheel.window = in.wheel.windowID;
            if (dy != 0.f) {
                out = wheel;
                out.delta = dy;
            }
            if (dx != 0.f) {
                wheel.horizontal = true;
                wheel.delta = dx;
                if (dy != 0.f) pending.push_back(wheel);
                else out = wheel;
            }
            return true;
        }
        default:
            return false;   // joystick, touch, IME composition, drop, display changes
    }
}

class Sdl3Clipboard final : public Clipboard {
public:
    bool get(std::string& out, std::string* error) override
    {
        if (!videoForQueries(error)) return false;
        SDL_ClearError();
        char* text = SDL_GetClipboardText();   // "" when empty or on failure, with the error set
        if (!text) {
            if (error) *error = SDL_GetError();
            return false;
        }
        if (!*text && *SDL_GetError()) {
            if (error) *error = SDL_GetError();
            SDL_free(text);
            return false;
        }
        out = text;
        SDL_free(text);
        return true;
    }
    bool set(const std::string& text, std::string* error) override
    {
        if (!videoForQueries(error)) return false;
        if (!SDL_SetClipboardText(text.c_str())) {
            if (error) *error = SDL_GetError();
            return false;
        }
        // On X11, SDL asks for the selection without sending the request: until SDL next talks
        // to the server (the next frame's events), another program asking for the clipboard is
        // told there is no owner. Reading the events sends it, so the text is the system's when
        // set() returns. (The device thread only, where SDL's
        // events may be read; they stay queued for pollEvent().)
        if (mcrf::render::onDeviceThread()) SDL_PumpEvents();
        return true;
    }
};

} // namespace

SDL_Window* sdl3::sdlWindowOf(Window& window) { return own(window).sdl(); }

Window* sdl3::windowWithId(std::uint32_t id)
{
    if (!id) return nullptr;
    for (Sdl3Window* w : liveWindows())
        if (w->sdl() && SDL_GetWindowID(w->sdl()) == id) return w;
    return nullptr;
}

bool sdl3::applyVsync(Window& window) { return own(window).applyVsync(); }
bool sdl3::vsyncPending(Window& window) { return own(window).vsyncPending(); }
bool sdl3::setSwapInterval(Window& window, int interval) { return own(window).setSwapInterval(interval); }

std::unique_ptr<Window> createWindow() { return std::make_unique<Sdl3Window>(); }

bool pollEvent(RawEvent& event)
{
    // As when each window polled its own: nothing is read from SDL while no window is open.
    bool any_open = false;
    for (Sdl3Window* w : liveWindows()) any_open = any_open || w->isOpen();
    if (!any_open) return false;
    auto& pending = pendingEvents();
    if (!pending.empty()) {
        event = pending.front();
        pending.pop_front();
        return true;
    }
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        if (translate(e, event)) return true;
    }
    return false;
}

Clipboard& clipboard()
{
    static Sdl3Clipboard instance;
    return instance;
}

mcrf::Vector2u desktopSize()
{
    std::string why;
    if (!videoForQueries(&why)) throw mcrf::NoDisplayError(why);
    const SDL_DisplayMode* mode = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
    if (!mode)
        throw mcrf::NoDisplayError(std::string("SDL could not read the desktop's display mode: ") +
                                   SDL_GetError());
    return mcrf::Vector2u(unsigned(mode->w), unsigned(mode->h));
}

bool isKeyPressed(mcrf::Key key)
{
    // SDL keeps the keyboard's state from the events it has processed (it has no query of the
    // device itself, which SFML made on X11): this is the state as of the last event poll, for
    // a window of ours that had keyboard focus.
    const SDL_Keycode code = sdl3::sdlFromKey(key);
    if (code == SDLK_UNKNOWN) return false;
    const SDL_Scancode sc = SDL_GetScancodeFromKey(code, nullptr);
    if (sc == SDL_SCANCODE_UNKNOWN) return false;   // not on this keyboard layout
    int count = 0;
    const bool* state = SDL_GetKeyboardState(&count);
    return state && int(sc) < count && state[sc];
}

bool isButtonPressed(mcrf::MouseButton button)
{
    // The pointer's buttons now, from the window system (as SFML's query on X11). SDL keeps the
    // answer cached until its events say the pointer changed, so on the device thread (where
    // SDL's events may be read) they are read first; they stay queued, in order, for
    // pollEvent(). Another thread gets the answer as of the last event poll.
    std::string why;
    if (!videoForQueries(&why)) throw mcrf::NoDisplayError(why);
    if (mcrf::render::onDeviceThread()) SDL_PumpEvents();
    const SDL_MouseButtonFlags flags = SDL_GetGlobalMouseState(nullptr, nullptr);
    switch (button) {
        case mcrf::MouseButton::Left:     return flags & SDL_BUTTON_LMASK;
        case mcrf::MouseButton::Right:    return flags & SDL_BUTTON_RMASK;
        case mcrf::MouseButton::Middle:   return flags & SDL_BUTTON_MMASK;
        case mcrf::MouseButton::XButton1: return flags & SDL_BUTTON_X1MASK;
        case mcrf::MouseButton::XButton2: return flags & SDL_BUTTON_X2MASK;
        default:                          return false;
    }
}

} // namespace mcrf::platform
