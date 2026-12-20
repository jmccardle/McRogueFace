// Sdl3Platform.cpp -- platform/Platform.h over SDL3 (#731).
//
// B0 SKELETON. What is here: a window that opens (SDL_CreateWindow) and reports being closed
// (SDL_EVENT_WINDOW_CLOSE_REQUESTED, SDL_EVENT_QUIT -> RawEvent::Closed), its plain setters, the
// clipboard and the desktop size. What is not, until step B3 (plan-731 section 7): every other
// event (keys, text, mouse, focus, resize are read and dropped), the key table and so the
// real-time key query (which throws), and the in-place re-create of an open window (#757: a
// second create() throws). The frame limit and vsync are kept, not applied: both take effect
// at present(), which the B0 device refuses (Sdl3Device.cpp), and vsync needs the GL context
// the device will own (B4).

#include "platform/Platform.h"
#include "backend/sdl3/Sdl3Window.h"
#include "Display.h"   // NoDisplayError

#include <SDL3/SDL.h>
// The engine keeps its own main() (plan-731 section 2.3): SDL_MAIN_HANDLED stops SDL_main.h
// from renaming it, and initVideo() calls SDL_SetMainReady() instead.
#define SDL_MAIN_HANDLED
#include <SDL3/SDL_main.h>

#include <stdexcept>
#include <string>

namespace mcrf::platform {

namespace sdl3 {

void initVideo()
{
    static const bool main_ready = [] { SDL_SetMainReady(); return true; }();
    (void)main_ready;
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO))
        throw mcrf::NoDisplayError(std::string("SDL could not start its video subsystem: ") +
                                   SDL_GetError());
}

void quitVideo() { SDL_QuitSubSystem(SDL_INIT_VIDEO); }

} // namespace sdl3

namespace {

[[noreturn]] void notYet(const char* what)
{
    throw std::runtime_error(std::string(what) +
                             " is not implemented in the SDL3 backend yet (#731 step B3)");
}

class Sdl3Window final : public Window {
public:
    ~Sdl3Window() override { close(); }

    void create(const WindowDesc& desc) override
    {
        if (window_) notYet("re-creating an open window (mcrfpy.Window.resolution/fullscreen)");
        sdl3::initVideo();
        SDL_WindowFlags flags = SDL_WINDOW_OPENGL;
        switch (desc.style) {
            case WindowStyle::Fullscreen: flags |= SDL_WINDOW_FULLSCREEN; break;
            case WindowStyle::Resizable:  flags |= SDL_WINDOW_RESIZABLE; break;
            case WindowStyle::Fixed:      break;
        }
        window_ = SDL_CreateWindow(desc.title.c_str(), int(desc.size.x), int(desc.size.y), flags);
        if (!window_) {
            const std::string err = SDL_GetError();
            sdl3::quitVideo();
            throw mcrf::NoDisplayError("SDL_CreateWindow failed: " + err);
        }
    }

    void close() override
    {
        if (!window_) return;
        SDL_DestroyWindow(window_);
        window_ = nullptr;
        sdl3::quitVideo();
    }

    bool isOpen() const override { return window_ != nullptr; }
    bool hasFocus() const override
    {
        return window_ && (SDL_GetWindowFlags(window_) & SDL_WINDOW_INPUT_FOCUS);
    }

    mcrf::Vector2u size() const override
    {
        int w = 0, h = 0;
        if (window_) SDL_GetWindowSizeInPixels(window_, &w, &h);
        return {unsigned(w), unsigned(h)};
    }

    void setSize(mcrf::Vector2u s) override
    {
        SDL_SetWindowSize(open("setSize"), int(s.x), int(s.y));
        SDL_SyncWindow(window_);
    }
    void setPosition(mcrf::Vector2i p) override
    {
        SDL_SetWindowPosition(open("setPosition"), p.x, p.y);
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
    void setVsync(bool enabled) override { vsync_ = enabled; }              // see the header
    void setFramerateLimit(unsigned limit) override { frame_limit_ = limit; }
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

    bool pollEvent(RawEvent& event) override
    {
        SDL_Event e;
        while (window_ && SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_QUIT ||
                (e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED &&
                 e.window.windowID == SDL_GetWindowID(window_))) {
                event = RawEvent{};
                event.type = RawEvent::Type::Closed;
                return true;
            }
            // B3 translates the rest (plan-731 section 7.2).
        }
        return false;
    }

    SDL_Window* sdl() const { return window_; }

private:
    SDL_Window* open(const char* what) const
    {
        if (!window_) throw std::logic_error(std::string("Window::") + what + ": not open");
        return window_;
    }

    SDL_Window* window_ = nullptr;
    bool vsync_ = false;
    unsigned frame_limit_ = 0;
};

class Sdl3Clipboard final : public Clipboard {
public:
    bool get(std::string& out, std::string* error) override
    {
        if (!ready(error)) return false;
        char* text = SDL_GetClipboardText();   // never null: "" when empty or on failure
        if (!text) {
            if (error) *error = SDL_GetError();
            return false;
        }
        out = text;
        SDL_free(text);
        return true;
    }
    bool set(const std::string& text, std::string* error) override
    {
        if (!ready(error)) return false;
        if (SDL_SetClipboardText(text.c_str())) return true;
        if (error) *error = SDL_GetError();
        return false;
    }

private:
    // The clipboard belongs to the video subsystem; it stays started once asked for.
    static bool ready(std::string* error)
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
};

} // namespace

SDL_Window* sdl3::sdlWindowOf(Window& window)
{
    auto* w = dynamic_cast<Sdl3Window*>(&window);
    if (!w) throw std::logic_error("sdlWindowOf: not a window of the SDL3 backend");
    return w->sdl();
}

std::unique_ptr<Window> createWindow() { return std::make_unique<Sdl3Window>(); }

Clipboard& clipboard()
{
    static Sdl3Clipboard instance;
    return instance;
}

mcrf::Vector2u desktopSize()
{
    sdl3::initVideo();
    const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetPrimaryDisplay());
    const mcrf::Vector2u size = mode ? mcrf::Vector2u(unsigned(mode->w), unsigned(mode->h))
                                     : mcrf::Vector2u(0, 0);
    const std::string err = mode ? std::string() : SDL_GetError();
    sdl3::quitVideo();
    if (!mode) throw mcrf::NoDisplayError("SDL could not read the desktop's display mode: " + err);
    return size;
}

bool isKeyPressed(mcrf::Key) { notYet("platform::isKeyPressed (the SDL key table)"); }

bool isButtonPressed(mcrf::MouseButton) { notYet("platform::isButtonPressed"); }

} // namespace mcrf::platform
