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
//     the device's (Sdl3Window.h: applyVsync(), setSwapInterval()); the frame limit is slept out
//     once per frame by the engine, after every window presented (waitForFrameLimit(), #732 S5a).
//   * Window styles (#732 S1): borderless, always on top, focusable and position are SDL setters.
//     Skip taskbar (SDL_WINDOW_UTILITY) is creation-only in SDL, and so is transparent except
//     under X11's ARGB visual (Sdl3X11.h), where every window already has the visual and
//     transparent is a switch (the opaque region and the compositor bypass hint): both re-create the
//     native window in place (recreate()), the device's surface and GL context following it
//     (NativeWindowListener, Sdl3Window.h). Every window is created hidden and mapped at its
//     first present (Q3), so a re-create before the first frame is never seen.
//   * Linux video driver (decision Q3): X11 first (it also runs on Wayland desktops, through
//     XWayland), native Wayland only where there is no X server, with a warning that the window
//     cannot be positioned there. SDL_VIDEO_DRIVER in the environment overrides this.

#include "platform/Platform.h"
#include "backend/sdl3/Sdl3Window.h"
#include "backend/sdl3/Sdl3Keys.h"
#include "backend/sdl3/Sdl3Context.h"   // applyPixelFormatAttributes
#include "backend/sdl3/Sdl3X11.h"       // #732 S1: the ARGB visual, opaque region, probes
#include "Capability.h"   // warnOnce
#include "Display.h"      // NoDisplayError
#include "Utf8.h"         // next_codepoint
#include "render/Texture.h"   // render::onDeviceThread

#include <SDL3/SDL.h>
// The engine keeps its own main() (plan-731 section 2.3): SDL_MAIN_HANDLED stops SDL_main.h
// from renaming it, and initVideo() calls SDL_SetMainReady() instead.
#define SDL_MAIN_HANDLED
#include <SDL3/SDL_main.h>
#if defined(__EMSCRIPTEN__)
#include <emscripten/em_asm.h>
#include <emscripten/em_js.h>
#include <emscripten/em_macros.h>
#include <emscripten/html5.h>
#include <cstdlib>
#endif

#include <algorithm>
#include <cmath>
#include <cstring>
#include <deque>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#if defined(__EMSCRIPTEN__)
// #680: the browser's clipboard. SDL 3.4's Emscripten driver has none, so SDL keeps clipboard text
// in a string inside the page. The engine keeps that store (get() reads it, synchronously) and
// joins it to the browser's clipboard in both directions:
//   * set() also hands the text to navigator.clipboard.writeText(). The engine runs a key or a
//     click in the next frame, not inside the DOM handler, which is still within the page's
//     transient user activation, so the browser allows it. The promise settles later, so a
//     refusal cannot be set()'s result: it is reported on stderr, every time. A page with no
//     navigator.clipboard (not a secure context) is a capability absent: warned once.
//   * a paste (Ctrl+V, Cmd+V, Shift+Insert) with the canvas focused fires the DOM `paste` event,
//     whose clipboardData is readable synchronously; its text is put into the store. It fires
//     right after the keydown, before the frame that delivers that keydown to Python, so the
//     game's Ctrl+V handler reads the pasted text with clipboard.get().
// navigator.clipboard.readText() is never used: it is async and asks for permission.
EM_JS_DEPS(mcrf_web_clipboard, "$UTF8ToString,$stringToNewUTF8");

extern "C" void mcrf_web_clipboard_paste(char* text);   // below; called from the page

// 1: the write was started (a refusal is reported when the promise rejects); 0: the page has no
// navigator.clipboard.writeText.
EM_JS(int, mcrf_web_clipboard_write, (const char* text), {
    var clip = (typeof navigator !== 'undefined') ? navigator.clipboard : undefined;
    if (!clip || typeof clip.writeText !== 'function') return 0;
    clip.writeText(UTF8ToString(text)).catch(function(e) {
        err('mcrfpy.clipboard: the browser refused to copy the text to its clipboard (' + e +
            '); the text is only in the clipboard inside the page');
    });
    return 1;
});

// Once per page. SDL prevents the default action of every Ctrl+key keydown it reads from the
// canvas (SDL_emscriptenevents.c, Emscripten_HandleKey), and the default action of the paste
// chords is the `paste` event itself: so for those chords alone, on the canvas, this capturing
// listener (which runs before SDL's, registered on the canvas) makes the event's preventDefault()
// do nothing. SDL still reads the key, and Python still sees Ctrl+V. The paste listener takes
// only pastes into the canvas, never the playground's editor or REPL.
EM_JS(void, mcrf_web_clipboard_install, (), {
    if (Module.__mcrfClipboardBridge) return;
    Module.__mcrfClipboardBridge = true;
    var canvasFocused = function() {
        var c = document.querySelector('#canvas');
        return !!c && document.activeElement === c;
    };
    window.addEventListener('keydown', function(e) {
        if (!canvasFocused()) return;
        var k = e.key, c = e.code;
        var paste = ((e.ctrlKey || e.metaKey) && !e.altKey && (k === 'v' || k === 'V' || c === 'KeyV'))
                    || (e.shiftKey && !e.ctrlKey && !e.metaKey && !e.altKey && k === 'Insert');
        if (paste) e.preventDefault = function() {};
    }, true);
    document.addEventListener('paste', function(e) {
        if (!canvasFocused() || !e.clipboardData) return;
        _mcrf_web_clipboard_paste(stringToNewUTF8(e.clipboardData.getData('text/plain')));
    });
});
#endif

namespace mcrf::platform {

namespace sdl3 {

void initVideo()
{
    static const bool main_ready = [] {
        SDL_SetMainReady();
        // #732 S4a: the engine ends the run on a window's close request, never on SDL's quit
        // for the last window. With a tray icon open SDL would hold that quit back until the
        // tray goes, and destroying the last tray while every window is hidden would send one:
        // a tray must never change when the run ends.
        SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0");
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

#if defined(__EMSCRIPTEN__)
// #815: on the web the keys are read from #canvas (initVideo), but SDL takes the focus from the
// page's window. A click on another element of the page blurs the canvas only: the window keeps
// the focus, SDL sends no FOCUS_LOST and the releases of the keys held then go to that element,
// so SDL and the engine would hold them forever. So the canvas's focus is the window's focus:
//   * the canvas's blur releases every key SDL holds (SDL_ResetKeyboard: a KEY_UP each, which the
//     engine routes as real releases, so SDL never sends a stale one later), then queues a
//     FOCUS_LOST, behind those KEY_UPs;
//   * the canvas's focus queues a FOCUS_GAINED;
//   * SDL's own FOCUS_GAINED, for the page's window, counts only while the canvas has the focus
//     (translate()); its FOCUS_LOST always counts (the engine ignores a repeated one). A window
//     blur blurs the focused element too, so the two sources agree.
namespace {

std::uint32_t& canvasWindowId()
{
    static std::uint32_t id = 0;
    return id;
}

bool canvasHasFocus()
{
    return EM_ASM_INT({
        var c = document.querySelector('#canvas');
        return (c && document.activeElement === c && document.hasFocus()) ? 1 : 0;
    }) != 0;
}

void pushFocusEvent(bool gained)
{
    SDL_Event e;
    SDL_zero(e);
    e.type = gained ? SDL_EVENT_WINDOW_FOCUS_GAINED : SDL_EVENT_WINDOW_FOCUS_LOST;
    e.window.windowID = canvasWindowId();
    if (!SDL_PushEvent(&e))
        mcrf::warnOnce("canvas focus", std::string("SDL could not queue a focus event: ") + SDL_GetError());
}

EM_BOOL onCanvasFocus(int type, const EmscriptenFocusEvent*, void*)
{
    if (!canvasWindowId()) return EM_FALSE;
    if (type == EMSCRIPTEN_EVENT_BLUR) SDL_ResetKeyboard();
    pushFocusEvent(type == EMSCRIPTEN_EVENT_FOCUS);
    return EM_FALSE;   // never preventDefault: the page moves its focus as usual
}

void watchCanvasFocus(std::uint32_t id)
{
    canvasWindowId() = id;
    const EM_BOOL on = id != 0;
    emscripten_set_focus_callback("#canvas", nullptr, EM_FALSE, on ? onCanvasFocus : nullptr);
    emscripten_set_blur_callback("#canvas", nullptr, EM_FALSE, on ? onCanvasFocus : nullptr);
}

} // namespace
#endif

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

// #732 S1: the render device's listener for re-created native windows (Sdl3Window.h).
sdl3::NativeWindowListener*& nativeListener()
{
    static sdl3::NativeWindowListener* listener = nullptr;
    return listener;
}

bool isDriver(const char* name)
{
    const char* d = SDL_GetCurrentVideoDriver();
    return d && std::strcmp(d, name) == 0;
}

// X11 with every window on the ARGB visual (Sdl3X11.h): `transparent` is a switch there.
bool argbSwitch()
{
#if defined(MCRF_SDL3_X11)
    return isDriver("x11") && sdl3::x11::argbVisual();
#else
    return false;
#endif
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
        visible_wanted_ = desc.shown;
        presented_ = false;
        openNative(desc);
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
#if defined(__EMSCRIPTEN__)
        if (canvasWindowId() == id_) watchCanvasFocus(0);   // #815
#endif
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
#if defined(__EMSCRIPTEN__)
        return window_ && canvasHasFocus();   // #815: the canvas has the keys, or nothing has
#else
        return window_ && (SDL_GetWindowFlags(window_) & SDL_WINDOW_INPUT_FOCUS);
#endif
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
        noteSize(pixelSize());
    }
    void setPosition(mcrf::Vector2i p) override
    {
        if (!SDL_SetWindowPosition(open("setPosition"), p.x, p.y))
            throw std::runtime_error(std::string("SDL could not move the window: ") + SDL_GetError());
        SDL_SyncWindow(window_);
        position_set_ = true;
    }
    void setTitleUtf8(const std::string& title) override
    {
        SDL_SetWindowTitle(open("setTitle"), title.c_str());   // UTF-8 natively
    }
    void setVisible(bool visible) override
    {
        visible_wanted_ = visible;
        if (visible) showNative();
        else SDL_HideWindow(open("setVisible"));
    }
    bool visible() const override
    {
        if (!window_) return false;
        if (SDL_GetWindowFlags(window_) & SDL_WINDOW_HIDDEN) return !presented_ && visible_wanted_;
        return true;
    }

    // -- #732 S1: styles --

    void setBorderless(bool borderless) override
    {
        if (!SDL_SetWindowBordered(open("setBorderless"), !borderless))
            throw std::runtime_error(std::string("SDL could not change the window's border: ") +
                                     SDL_GetError());
        SDL_SyncWindow(window_);
    }
    void setAlwaysOnTop(bool on_top) override
    {
        if (!SDL_SetWindowAlwaysOnTop(open("setAlwaysOnTop"), on_top))
            throw std::runtime_error(std::string("SDL could not change always-on-top: ") +
                                     SDL_GetError());
        SDL_SyncWindow(window_);
    }
    void setFocusable(bool focusable) override
    {
        if (!SDL_SetWindowFocusable(open("setFocusable"), focusable))
            throw std::runtime_error(std::string("SDL could not change whether the window takes "
                                                 "focus: ") + SDL_GetError());
        SDL_SyncWindow(window_);
    }
    void setSkipTaskbar(bool skip) override
    {
        open("setSkipTaskbar");
        if (skip == applied().skip_taskbar) return;
        recreate(transparent_, skip);
    }
    void setTransparent(bool transparent) override
    {
        open("setTransparent");
        if (transparent == transparent_) return;
        if (argbSwitch()) {
            // The window already has the ARGB visual: only what the compositor is told changes.
            transparent_ = transparent;
#if defined(MCRF_SDL3_X11)
            sdl3::x11::setOpaque(window_, !transparent_);
#endif
            return;
        }
#if defined(__EMSCRIPTEN__)
        throw std::runtime_error("the web's canvas cannot be re-created as a transparent window");
#else
        recreate(transparent, applied().skip_taskbar);
#endif
    }
    WindowStyleState applied() const override
    {
        WindowStyleState st;
        if (!window_) return st;
        const SDL_WindowFlags f = SDL_GetWindowFlags(window_);
        st.borderless = (f & SDL_WINDOW_BORDERLESS) != 0;
        st.transparent = transparent_;
        st.always_on_top = (f & SDL_WINDOW_ALWAYS_ON_TOP) != 0;
        st.skip_taskbar = (f & SDL_WINDOW_UTILITY) != 0;
        st.focusable = (f & SDL_WINDOW_NOT_FOCUSABLE) == 0;
        return st;
    }
    mcrf::Vector2i position() const override
    {
        int x = 0, y = 0;
        if (!SDL_GetWindowPosition(open("position"), &x, &y))
            throw std::runtime_error(std::string("SDL could not read the window's position: ") +
                                     SDL_GetError());
        return {x, y};
    }
    mcrf::IntRect workArea() const override
    {
        const SDL_DisplayID display = SDL_GetDisplayForWindow(open("workArea"));
        SDL_Rect r{};
        if (!display || !SDL_GetDisplayUsableBounds(display, &r))
            throw std::runtime_error(std::string("SDL could not read the display's usable area: ") +
                                     SDL_GetError());
        return mcrf::IntRect(r.x, r.y, r.w, r.h);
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
    // The size a Resized reports (size()). An opaque window's opaque region follows it.
    void noteSize(mcrf::Vector2u s)
    {
        size_ = s;
#if defined(MCRF_SDL3_X11)
        if (window_ && !transparent_ && isDriver("x11")) sdl3::x11::setOpaque(window_, true);
#endif
    }

    // -- for the device (Sdl3Window.h) --

    void presenting()
    {
        if (presented_ || !window_) return;
        presented_ = true;
        if (visible_wanted_ && (SDL_GetWindowFlags(window_) & SDL_WINDOW_HIDDEN)) showNative();
    }

    // Window coordinates to pixels (Platform.h: positions are pixels). 1 unless the window has
    // a pixel density above 1, which B never asks for (plan-731 section 7.1).
    mcrf::Vector2i pixels(float x, float y) const
    {
        const float d = SDL_GetWindowPixelDensity(window_);
        const float k = d > 0.f ? d : 1.f;
        return mcrf::Vector2i(int(x * k), int(y * k));   // truncated, as SFML's integers are
    }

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
        // #732 S1: a window that has never been mapped (Q3: before its first frame) cannot be
        // made fullscreen: SDL keeps the request pending and reports it as done, whether or not
        // the window system will carry it out. So it is kept and carried out when the window is
        // first shown (showNative), where the check below runs; until then style() is the request.
        if (!mapped_once_) {
            if (desc.style == WindowStyle::Fullscreen) {
                if (!deferred_fullscreen_) style_before_fullscreen_ = style_;
                deferred_fullscreen_ = desc;
                style_ = WindowStyle::Fullscreen;
                SDL_SetWindowTitle(window_, desc.title.c_str());
                return;
            }
            if (deferred_fullscreen_) {
                deferred_fullscreen_.reset();
                style_ = style_before_fullscreen_;
            }
        }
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
        noteSize(pixelSize());
    }

    // #732 S1: map the native window. The first time, a fullscreen asked for before it was ever
    // shown is carried out now (apply()); a window system that does not do it (X11 with no window
    // manager) leaves the window windowed, with one warning: there is no caller left to raise to.
    void showNative()
    {
        SDL_ShowWindow(window_);
        if (mapped_once_) return;
        mapped_once_ = true;
        if (!deferred_fullscreen_) return;
        const WindowDesc d = *deferred_fullscreen_;
        deferred_fullscreen_.reset();
        style_ = style_before_fullscreen_;
        try {
            apply(d);
        } catch (const std::exception& e) {
            // warnOnce reads "this build has no fullscreen window: <why>"
            mcrf::warnOnce("fullscreen window", std::string(e.what()) + "; it is shown windowed");
        }
    }

    // Creates the native window: hidden (Q3), on the shared visual, with desc's styles.
    // Throws (the window is then closed, and the video reference released).
    void openNative(const WindowDesc& desc)
    {
        SDL_WindowFlags flags = SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN | sdl3::visualWindowFlags();
        if (desc.style == WindowStyle::Resizable) flags |= SDL_WINDOW_RESIZABLE;
        if (desc.borderless) flags |= SDL_WINDOW_BORDERLESS;
        if (desc.transparent) flags |= SDL_WINDOW_TRANSPARENT;
        if (desc.always_on_top) flags |= SDL_WINDOW_ALWAYS_ON_TOP;
        if (desc.skip_taskbar) flags |= SDL_WINDOW_UTILITY;
        if (!desc.focusable) flags |= SDL_WINDOW_NOT_FOCUSABLE;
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
#if defined(__EMSCRIPTEN__)
        watchCanvasFocus(id_);   // #815
        mcrf_web_clipboard_install();   // #680
#endif
        swap_interval_ = -1;     // #732 S5a: a new drawable: nothing set on it yet
        vsync_pending_ = true;   // the device applies vsync once its context is current here
        mapped_once_ = false;
        deferred_fullscreen_.reset();
        transparent_ = desc.transparent;
#if defined(MCRF_SDL3_X11)
        if (isDriver("x11")) sdl3::x11::setOpaque(window_, !transparent_);
#endif
        size_ = pixelSize();
        style_ = desc.style == WindowStyle::Fullscreen ? WindowStyle::Fixed : desc.style;
        if (desc.style == WindowStyle::Fullscreen) apply(desc);
        if (!SDL_StartTextInput(window_)) {
            const std::string err = SDL_GetError();
            close();
            throw std::runtime_error("SDL_StartTextInput failed: " + err);
        }
    }

    // A style SDL sets only at creation: the native window is replaced, everything else kept
    // (Platform.h). The new native window is made BEFORE the old one goes, so a failure to make
    // it changes nothing (the old window, its surface and the GL context stay as they were) and
    // raises. Only then is the device told: it moves its context off the old window and its
    // surface onto the new one (NativeWindowListener). A minimized window stays minimized.
    void recreate(bool transparent, bool skip_taskbar)
    {
        // The window system's latest word on this window (minimized, moved, ...) into SDL's
        // flags first; the events stay queued for pollEvent().
        SDL_PumpEvents();
        const SDL_WindowFlags f = SDL_GetWindowFlags(window_);
        WindowDesc d;
        int ww = 0, wh = 0;
        SDL_GetWindowSize(window_, &ww, &wh);
        d.size = style_ == WindowStyle::Fullscreen ? size_ : mcrf::Vector2u(unsigned(ww), unsigned(wh));
        d.title = SDL_GetWindowTitle(window_);
        d.style = style_;
        d.borderless = (f & SDL_WINDOW_BORDERLESS) != 0;
        d.transparent = transparent;
        d.always_on_top = (f & SDL_WINDOW_ALWAYS_ON_TOP) != 0;
        d.skip_taskbar = skip_taskbar;
        d.focusable = (f & SDL_WINDOW_NOT_FOCUSABLE) == 0;
        const bool mapped = (f & SDL_WINDOW_HIDDEN) == 0;
        const bool minimized = (f & SDL_WINDOW_MINIMIZED) != 0;
        const bool keep_position = mapped || position_set_;
        int x = 0, y = 0;
        SDL_GetWindowPosition(window_, &x, &y);
        const bool grabbed = SDL_GetWindowMouseGrab(window_);

        // What openNative() overwrites, put back if it fails.
        SDL_Window* const old_window = window_;
        const SDL_WindowID old_id = id_;
        const bool old_transparent = transparent_, old_mapped_once = mapped_once_;
        const int old_swap_interval = swap_interval_;
        const bool old_vsync_pending = vsync_pending_;
        const std::optional<WindowDesc> old_deferred = deferred_fullscreen_;
        const WindowStyle old_style = style_;
        const mcrf::Vector2u old_size = size_;
        auto restore = [&] {
            window_ = old_window;
            id_ = old_id;
            transparent_ = old_transparent;
            mapped_once_ = old_mapped_once;
            swap_interval_ = old_swap_interval;
            vsync_pending_ = old_vsync_pending;
            deferred_fullscreen_ = old_deferred;
            style_ = old_style;
            size_ = old_size;
        };
        // openNative() releases one video reference when it fails (create()'s); this is ours.
        sdl3::initVideo();
        try {
            openNative(d);
        } catch (...) {
            restore();
            throw;
        }
        SDL_Window* const new_window = window_;
        const SDL_WindowID new_id = id_;
        if (keep_position) SDL_SetWindowPosition(new_window, x, y);
        if (grabbed) SDL_SetWindowMouseGrab(new_window, true);

        if (nativeListener()) {
            try {
                nativeListener()->nativeWindowGoing(old_id);
            } catch (...) {
                SDL_StopTextInput(new_window);
                SDL_DestroyWindow(new_window);
                dropPendingEvents(new_id);
                restore();
                sdl3::quitVideo();
                throw;
            }
        }
        SDL_StopTextInput(old_window);
        SDL_DestroyWindow(old_window);
        dropPendingEvents(old_id);
        sdl3::quitVideo();   // the old window's reference; the new one holds ours
        // The old window is gone: from here the surface must name the new one whatever happens.
        if (nativeListener()) nativeListener()->nativeWindowReplaced(old_id, new_id);
        if (mapped) {
            showNative();
            if (minimized) SDL_MinimizeWindow(new_window);
        }
        SDL_SyncWindow(new_window);
        noteSize(pixelSize());
    }

    static void dropPendingEvents(SDL_WindowID id)
    {
        auto& pending = pendingEvents();
        pending.erase(std::remove_if(pending.begin(), pending.end(),
                                     [id](const RawEvent& e) { return e.window == id; }),
                      pending.end());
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
    // #732 S1
    bool transparent_ = false;     // the style as applied (X11 ARGB: the switch)
    bool visible_wanted_ = true;   // shown at the first present, or by setVisible(true)
    bool presented_ = false;       // the first present has happened
    bool position_set_ = false;    // the engine placed it (a re-create keeps the place)
    bool mapped_once_ = false;     // this native window has been shown (apply() can check)
    std::optional<WindowDesc> deferred_fullscreen_;   // asked for before that (showNative)
    WindowStyle style_before_fullscreen_ = WindowStyle::Resizable;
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

// #821: SDL_ResetKeyboard sends a KEY_UP for every key SDL holds (SDL_keyboard.c), with no
// device (which == SDL_GLOBAL_KEYBOARD_ID, 0) and no raw code. A real key-up has one or the other:
// X11's carries the X keycode, the web's the default keyboard (SDL_DEFAULT_KEYBOARD_ID).
bool resetShaped(const SDL_KeyboardEvent& k)
{
    return !k.down && !k.repeat && k.which == 0 && k.raw == 0;
}

// #821: is this KEY_UP the release of a key held when its window lost the focus? A window that
// loses the focus (X11 FocusOut, the page window's blur: SDL_SetKeyboardFocus(NULL); the canvas's
// blur: onCanvasFocus) has SDL reset the keyboard and only then queue the FOCUS_LOST, in one go,
// so those key-ups precede it in the queue with nothing between. Recognised by that structure,
// never by timing: reset-shaped, and followed in SDL's queue, past reset-shaped key-ups of the
// same window only, by that window's FOCUS_LOST. The queue is only peeked; nothing is reordered.
bool releasedByFocusLoss(const SDL_Event& in)
{
    if (in.type != SDL_EVENT_KEY_UP || !resetShaped(in.key)) return false;
    // At most one key-up per scancode, then the FOCUS_LOST.
    static SDL_Event queued[SDL_SCANCODE_COUNT + 1];
    const int n = SDL_PeepEvents(queued, SDL_arraysize(queued), SDL_PEEKEVENT, SDL_EVENT_FIRST,
                                 SDL_EVENT_LAST);
    for (int i = 0; i < n; ++i) {
        const SDL_Event& e = queued[i];
        if (e.type == SDL_EVENT_KEY_UP && resetShaped(e.key) && e.key.windowID == in.key.windowID)
            continue;
        // A reset with no window focused names none (0); the canvas's FOCUS_LOST names its window.
        return e.type == SDL_EVENT_WINDOW_FOCUS_LOST &&
               (in.key.windowID == 0 || e.window.windowID == in.key.windowID);
    }
    return false;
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
#if defined(__EMSCRIPTEN__)
            // #815: the page's window has the focus, but the keys go to the canvas; without it
            // the game has no keyboard (watchCanvasFocus).
            if (in.type == SDL_EVENT_WINDOW_FOCUS_GAINED && !canvasHasFocus()) return false;
#endif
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
            out.from_focus_loss = releasedByFocusLoss(in);   // #821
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
#if defined(__EMSCRIPTEN__)
        // #680: and the browser's clipboard (see mcrf_web_clipboard_write).
        if (!mcrf_web_clipboard_write(text.c_str()))
            mcrf::warnOnce("browser clipboard",
                           "the page has no navigator.clipboard (it is not a secure context): "
                           "clipboard text stays inside the page");
        return true;
#else
        // On X11, SDL asks for the selection without sending the request: until SDL next talks
        // to the server (the next frame's events), another program asking for the clipboard is
        // told there is no owner. Reading the events sends it, so the text is the system's when
        // set() returns. (The device thread only, where SDL's
        // events may be read; they stay queued for pollEvent().)
        if (mcrf::render::onDeviceThread()) SDL_PumpEvents();
        return true;
#endif
    }
};

} // namespace

#if defined(__EMSCRIPTEN__)
// #680: a paste into the canvas (mcrf_web_clipboard_install): its text becomes the clipboard's,
// as if set() had stored it. Owns `text` (stringToNewUTF8). A refusal is reported, not raised:
// nothing in Python is waiting for it.
extern "C" EMSCRIPTEN_KEEPALIVE void mcrf_web_clipboard_paste(char* text)
{
    std::string error;
    if (!text) {
        std::cerr << "mcrfpy.clipboard: a paste could not be read (out of memory)" << std::endl;
        return;
    }
    if (!videoForQueries(&error) || !SDL_SetClipboardText(text)) {
        if (error.empty()) error = SDL_GetError();
        std::cerr << "mcrfpy.clipboard: a paste could not be stored: " << error << std::endl;
    }
    std::free(text);
}
#endif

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

void sdl3::setNativeWindowListener(NativeWindowListener* listener) { nativeListener() = listener; }

std::uint64_t sdl3::visualWindowFlags() { return argbSwitch() ? SDL_WINDOW_TRANSPARENT : 0; }

void sdl3::presenting(Window& window) { own(window).presenting(); }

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

std::string unsupported(Feature feature)
{
#if defined(__EMSCRIPTEN__)
    (void)feature;
    return "the web build draws into the page's canvas, which is not a window of its own";
#else
    std::string why;
    if (!videoForQueries(&why)) return "no window system could be started (" + why + ")";
    const std::string driver = SDL_GetCurrentVideoDriver();
    if (driver == "x11") {
#if defined(MCRF_SDL3_X11)
        switch (feature) {
            case Feature::Transparent: {
                if (!sdl3::x11::argbVisual())
                    return "MCRF_X11_VISUAL=default keeps every window on SDL's 24-bit visual";
                if (!sdl3::x11::available(&why)) return why;
                why = sdl3::x11::argbVisualAvailable();
                if (!why.empty()) return why;
                // Every SDL window, the GL context's hidden carrier included: with no game window
                // (--capabilities, headless on a display) the carrier is the visual the GL driver
                // chose. No window at all: nothing to check yet.
                int count = 0;
                SDL_Window** all = SDL_GetWindows(&count);
                bool deep = true;
                for (int i = 0; i < count && all; ++i)
                    if (sdl3::x11::depth(all[i]) != 32) deep = false;
                SDL_free(all);
                if (!deep) return "the GL driver gave the windows a 24-bit visual (no ARGB GLX visual)";
                return sdl3::x11::compositor();
            }
            case Feature::AlwaysOnTop:
                if (!sdl3::x11::available(&why)) return why;
                return sdl3::x11::wmSupports("_NET_WM_STATE_ABOVE");
            case Feature::SkipTaskbar:
                if (!sdl3::x11::available(&why)) return why;
                return sdl3::x11::wmSupports("_NET_WM_STATE_SKIP_TASKBAR");
            case Feature::Borderless:
            case Feature::Unfocusable:
            case Feature::Position:
            case Feature::DesktopPointer:
                return "";
        }
#endif
        return "";
    }
    if (driver == "wayland") {
        switch (feature) {
            case Feature::AlwaysOnTop:
                return "native Wayland has no protocol for keeping a window above others";
            case Feature::Position:
                return "a native Wayland window cannot be placed on the desktop";
            case Feature::Unfocusable:
                return "a native Wayland toplevel window cannot refuse the keyboard focus";
            case Feature::DesktopPointer:
                return "native Wayland reports the pointer only over the focused window, not on "
                       "the desktop";
            default:
                return "";
        }
    }
    if (driver == "windows") return "";
    if (driver == "cocoa") {
        if (feature == Feature::SkipTaskbar)
            return "on macOS the Dock entry belongs to the application (LSUIElement in its "
                   "Info.plist), not to a window";
        return "";
    }
    return "McRogueFace does not know what SDL's '" + driver + "' video driver can do";
#endif
}

bool displayAvailable()
{
#if defined(__EMSCRIPTEN__)
    return true;   // the page's canvas
#else
    return videoForQueries(nullptr);   // starts SDL's video (kept): what a window or GL context needs
#endif
}

std::string videoDriver()
{
    if (!SDL_WasInit(SDL_INIT_VIDEO)) return "";
    const char* d = SDL_GetCurrentVideoDriver();
    return d ? d : "";
}

mcrf::Vector2i desktopPointer()
{
    std::string why;
    if (!videoForQueries(&why)) throw mcrf::NoDisplayError(why);
    if (mcrf::render::onDeviceThread()) SDL_PumpEvents();
    float x = 0.f, y = 0.f;
    SDL_GetGlobalMouseState(&x, &y);
    return mcrf::Vector2i(int(std::floor(x)), int(std::floor(y)));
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
