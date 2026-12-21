// SfmlPlatform.cpp -- the window, events, clipboard and input queries (platform/Platform.h)
// over SFML Window (#755 S9).
//
// The only engine file that names sf::RenderWindow's window side, sf::Event, sf::VideoMode,
// sf::Style, sf::Clipboard and the real-time sf::Keyboard / sf::Mouse queries. The web
// build compiles it against the SDL2 shim (platform/SDL2Types.h, which implements the same
// sf:: names).
#include "platform/Platform.h"
#include "backend/sfml/Convert.h"   // SFML (or the web shim), and toSf()/fromSf()
#include "backend/sfml/SfmlWindow.h"
#include "backend/sfml/SfmlUtf8.h"   // #477: text crosses into SFML only as UTF-8

#include <algorithm>
#include <vector>

#if defined(MCRF_SDL2)
// The shim has no sf::Clipboard: SDL's own, which reports errors.
#ifdef __EMSCRIPTEN__
#include <SDL.h>
#else
#include <SDL2/SDL.h>
#endif
#else
#include <SFML/Window/Clipboard.hpp>
#endif

namespace mcrf::platform {

namespace {

uint32_t sfStyle(WindowStyle style)
{
    switch (style) {
        case WindowStyle::Fullscreen: return sf::Style::Fullscreen;
        case WindowStyle::Fixed:      return sf::Style::Titlebar | sf::Style::Close;
        case WindowStyle::Resizable:  break;
    }
    return sf::Style::Titlebar | sf::Style::Close | sf::Style::Resize;
}

// sf::Event -> RawEvent. false for the events the engine has no use for (the deprecated
// MouseWheelMoved, which SFML 2 sends beside MouseWheelScrolled; joystick, touch, sensor).
bool translate(const sf::Event& in, RawEvent& out)
{
    out = RawEvent{};
    using T = RawEvent::Type;
    switch (in.type) {
        case sf::Event::Closed:      out.type = T::Closed; return true;
        case sf::Event::LostFocus:   out.type = T::FocusLost; return true;
        case sf::Event::GainedFocus: out.type = T::FocusGained; return true;
        case sf::Event::MouseEntered: out.type = T::MouseEntered; return true;
        case sf::Event::MouseLeft:   out.type = T::MouseLeft; return true;
        case sf::Event::Resized:
            out.type = T::Resized;
            out.size = mcrf::Vector2u(in.size.width, in.size.height);
            return true;
        case sf::Event::TextEntered:
            out.type = T::TextEntered;
            out.codepoint = in.text.unicode;
            return true;
        case sf::Event::KeyPressed:
        case sf::Event::KeyReleased:
            out.type = in.type == sf::Event::KeyPressed ? T::KeyPressed : T::KeyReleased;
            out.key = fromSf(in.key.code);
            out.mods.shift = in.key.shift;
            out.mods.ctrl = in.key.control;
            out.mods.alt = in.key.alt;
            out.mods.system = in.key.system;
            return true;
        case sf::Event::MouseButtonPressed:
        case sf::Event::MouseButtonReleased:
            out.type = in.type == sf::Event::MouseButtonPressed ? T::MouseButtonPressed
                                                                : T::MouseButtonReleased;
            out.button = fromSf(in.mouseButton.button);
            out.pos = mcrf::Vector2i(in.mouseButton.x, in.mouseButton.y);
            return true;
        case sf::Event::MouseMoved:
            out.type = T::MouseMoved;
            out.pos = mcrf::Vector2i(in.mouseMove.x, in.mouseMove.y);
            return true;
        case sf::Event::MouseWheelScrolled:
            out.type = T::MouseWheelScrolled;
            out.pos = mcrf::Vector2i(in.mouseWheelScroll.x, in.mouseWheelScroll.y);
            out.horizontal = fromSf(in.mouseWheelScroll.wheel) == mcrf::MouseWheel::HorizontalWheel;
            // SFML's (and the SDL2 shim's) horizontal delta is positive to the left (#548);
            // RawEvent's is positive to the right.
            out.delta = out.horizontal ? -in.mouseWheelScroll.delta : in.mouseWheelScroll.delta;
            return true;
        default:
            return false;
    }
}

class SfmlWindow;
// #731 B6: every SfmlWindow that exists, for the free pollEvent() (SFML has a queue per window).
// Device thread only, as windows are.
std::vector<SfmlWindow*>& liveWindows()
{
    static std::vector<SfmlWindow*> windows;
    return windows;
}
std::uint32_t g_next_window_id = 1;

class SfmlWindow final : public Window {
    sf::RenderWindow window_;
    std::uint32_t id_ = 0;   // #731 B6: Window::id(), given when it opens
    // #757: SFML re-creates its window on every create(), which resets these; they are the
    // window's, so they are kept here and applied again.
    WindowStyle style_ = WindowStyle::Resizable;
    bool vsync_ = false;
    unsigned frame_limit_ = 0;
    bool cursor_visible_ = true;
    bool cursor_grabbed_ = false;

public:
    SfmlWindow() { liveWindows().push_back(this); }
    ~SfmlWindow() override
    {
        auto& all = liveWindows();
        all.erase(std::remove(all.begin(), all.end(), this), all.end());
    }

    void create(const WindowDesc& desc) override
    {
        const bool reopen = window_.isOpen();
        window_.create(sf::VideoMode(desc.size.x, desc.size.y), mcrf::from_utf8(desc.title),
                       sfStyle(desc.style));
        style_ = desc.style;
        if (!reopen) id_ = g_next_window_id++;   // the same window re-created keeps its id
        if (!reopen) return;
        window_.setVerticalSyncEnabled(vsync_);
        window_.setFramerateLimit(frame_limit_);
        window_.setMouseCursorVisible(cursor_visible_);
        window_.setMouseCursorGrabbed(cursor_grabbed_);
    }
    void close() override { window_.close(); id_ = 0; }
    bool isOpen() const override { return window_.isOpen(); }
    bool hasFocus() const override { return window_.hasFocus(); }

    WindowStyle style() const override { return style_; }
    mcrf::Vector2u size() const override { return fromSf(window_.getSize()); }
    void setSize(mcrf::Vector2u size) override { window_.setSize(toSf(size)); }
    void setPosition(mcrf::Vector2i position) override { window_.setPosition(toSf(position)); }
    void setTitleUtf8(const std::string& title) override { window_.setTitle(mcrf::from_utf8(title)); }
    void setVisible(bool visible) override { window_.setVisible(visible); }

    void setVsync(bool enabled) override
    {
        window_.setVerticalSyncEnabled(enabled);
        vsync_ = enabled;
    }
    void setFramerateLimit(unsigned limit) override
    {
        window_.setFramerateLimit(limit);
        frame_limit_ = limit;
    }
    // SFML does not report a refused swap interval: vsync() is what was asked.
    bool vsync() const override { return vsync_; }
    unsigned framerateLimit() const override { return frame_limit_; }

    void setCursorVisible(bool visible) override
    {
        window_.setMouseCursorVisible(visible);
        cursor_visible_ = visible;
    }
    void setCursorGrabbed(bool grabbed) override
    {
        window_.setMouseCursorGrabbed(grabbed);
        cursor_grabbed_ = grabbed;
    }

    std::uint32_t id() const override { return window_.isOpen() ? id_ : 0; }

    bool pollEvent(RawEvent& event)
    {
        sf::Event e;
        while (window_.pollEvent(e)) {
            if (translate(e, event)) {
                event.window = id_;
                return true;
            }
        }
        return false;
    }

    sf::RenderWindow& renderWindow() { return window_; }   // for the device (SfmlWindow.h)
};

class SfmlClipboard final : public Clipboard {
public:
    bool get(std::string& out, std::string* error) override
    {
#if defined(MCRF_SDL2)
        SDL_ClearError();
        char* text = SDL_GetClipboardText();   // never NULL: "" on failure, with the error set
        if (!text) {
            if (error) *error = "out of memory";
            return false;
        }
        if (!*text && *SDL_GetError()) {
            if (error) *error = SDL_GetError();
            SDL_free(text);
            return false;
        }
        out.assign(text);
        SDL_free(text);
        return true;
#else
        (void)error;
        out = mcrf::to_utf8(sf::Clipboard::getString());
        return true;
#endif
    }

    bool set(const std::string& text, std::string* error) override
    {
#if defined(MCRF_SDL2)
        if (SDL_SetClipboardText(text.c_str()) < 0) {
            if (error) *error = SDL_GetError();
            return false;
        }
        return true;
#else
        (void)error;
        sf::Clipboard::setString(mcrf::from_utf8(text));
        return true;
#endif
    }
};

} // namespace

sf::RenderWindow& sfml::renderWindowOf(Window& window)
{
    auto* own = dynamic_cast<SfmlWindow*>(&window);
    if (!own) throw std::logic_error("the SFML device was given a window another backend made");
    return own->renderWindow();
}

std::unique_ptr<Window> createWindow()
{
    return std::make_unique<SfmlWindow>();
}

bool pollEvent(RawEvent& event)
{
    for (SfmlWindow* w : liveWindows())
        if (w->isOpen() && w->pollEvent(event)) return true;
    return false;
}

Clipboard& clipboard()
{
    static SfmlClipboard instance;
    return instance;
}

mcrf::Vector2u desktopSize()
{
    const auto mode = sf::VideoMode::getDesktopMode();
    return mcrf::Vector2u(mode.width, mode.height);
}

bool isKeyPressed(mcrf::Key key)
{
    return sf::Keyboard::isKeyPressed(toSf(key));
}

bool isButtonPressed(mcrf::MouseButton button)
{
    return sf::Mouse::isButtonPressed(toSf(button));
}

} // namespace mcrf::platform
