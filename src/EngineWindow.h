#pragma once
// EngineWindow.h -- what the engine keeps per window (#731 B6, plan-731 9.1).
//
// GameEngine holds a list of these (GameEngine::windows); there is one today, window 0, the
// main window, and opening a second is Milestone C (#732: mcrfpy.Window() raises until then).
// Headless, window 0 has no platform window: its surface is the device's offscreen one.
//
// One render device draws on every window (Q9): each window has its own surface on it (its
// backbuffer) and its own RenderContext, so textures, shaders and glyph pages are shared while
// recording, recorded uses and passes are per window (render/RenderContext.h).
//
// Its Python wrapper is an mcrfpy.Window, an identity type under PyWrap.h: `serial` keys it,
// and the identity pin keeps it alive while the engine has the window (mcrfpy.window is
// window 0's), so a window's wrapper is one object for as long as the window exists.

#include "Common.h"
#include "InputEvent.h"         // mcrf::WindowInput, WindowId
#include "EngineOverlay.h"
#include "devtools/DevTools.h"
#include "platform/Platform.h"
#include "render/RenderContext.h"
#include "render/Texture.h"     // render::Target
#include "PyWrap.h"             // mcrf::PyIdentityPin
#include "SceneTransition.h"

#include <cstdint>
#include <memory>
#include <string>

namespace mcrf {

// How the game resolution sits in the window (mcrfpy.Window.scaling_mode).
enum class ViewportMode {
    Center,     // 1:1 pixels, viewport centered in window
    Stretch,    // viewport size = window size, doesn't respect aspect ratio
    Fit         // maintains original aspect ratio, leaves black bars
};

struct EngineWindow {
    explicit EngineWindow(WindowId window_id) : id(window_id), overlay(window_id), devtools(overlay)
    {
        input.id = window_id;
    }
    EngineWindow(const EngineWindow&) = delete;
    EngineWindow& operator=(const EngineWindow&) = delete;

    const WindowId id;

    // The window system's window; null headless. The device's surface for it (or, headless,
    // the offscreen surface of offscreen_size, which the device creates on the first draw,
    // #451) is destroyed before the window closes (GameEngine::cleanup).
    std::unique_ptr<platform::Window> platform;
    Vector2u offscreen_size{1024, 768};
    render::SurfaceId surface;
    std::unique_ptr<render::RenderContext> context;   // every render() of this window draws here
    // #568: windowed captures draw here, never into the window (whose back buffer is undefined
    // after a swap, #554). Sized to the window; recreated when that changes.
    render::Target capture_target;

    WindowInput input;            // #730
    EngineOverlay overlay;        // #730
    DevTools devtools;            // #730: on the overlay (after it)

    std::string scene;            // the current scene's name (mcrfpy.Window.scene)
    // #732 S5a: the window's scene transition in progress (type None when there is none):
    // started by GameEngine::changeScene(window, ...), advanced by the frame, drawn into this
    // window. Its snapshots are device targets, destroyed with the window, before the device.
    SceneTransition transition;

    // View settings: the fixed game resolution and how it is letterboxed in the window.
    Vector2u game_resolution{1024, 768};
    ViewportMode viewport_mode = ViewportMode::Fit;

    // What the engine asked of the window (kept headless too, where there is no window).
    std::string title = "McRogueFace Engine";
    bool vsync = false;
    unsigned framerate_limit = 60;
    // #757: what leaving fullscreen goes back to: the style and size the window had when it
    // entered it. The engine's own window opens Resizable at 1024x768.
    platform::WindowStyle windowed_style = platform::WindowStyle::Resizable;
    Vector2u windowed_size{1024, 768};

    // #732 S1: the window-system styles (mcrfpy.Window's). Windowed, the getters read the
    // platform window (what the window system did); headless (Q10) these are only kept, and read
    // back from here. The setters keep them in step in both.
    bool borderless = false;
    bool transparent = false;
    bool always_on_top = false;
    bool skip_taskbar = false;
    bool focusable = true;
    bool visible = true;             // shown at its first frame (Q3)
    Vector2i position{0, 0};

    // #732 S2: what every frame of this window starts from (the frame pass, a capture, a
    // transition's snapshots): opaque black, or, for a transparent window, nothing at all
    // (0, 0, 0, 0). The letterbox bars are this clear. Every blend keeps the frame
    // premultiplied over it (Sdl3Device.cpp's blendFactors), so a transparent window's
    // backbuffer is premultiplied RGBA, which is what compositors expect.
    mcrf::Color clearColor() const { return transparent ? mcrf::Color::Transparent : mcrf::Color::Black; }

    // Python (PyWindow.cpp). Strong references, released by releasePython() when the engine
    // releases what it holds (#468); the Window is not GC-tracked, so a cycle through a focus
    // callback is broken there, as every other engine-held reference is.
    std::uint64_t serial = 0;         // the mcrfpy.Window wrapper's identity (PyWrap.h)
    PyObject* on_focus = nullptr;     // #591, or nullptr for None
    PyObject* on_unfocus = nullptr;

    // #732 S5a: the window's view, written once here and used by every frame pass, capture and
    // coordinate mapping of this window (ViewMapping.h).
    //
    // The size of what the window draws into: its platform window's (in pixels), or, with
    // none (headless), the offscreen size; whether or not the target exists yet (#451).
    mcrf::Vector2u renderSize() const;
    // Where the game view sits in a target of `target` size, as fractions (the viewport mode's
    // letterboxing, computed as sf::View::setViewport was given them; gameViewFor() rounds it
    // to pixels as SFML did).
    mcrf::FloatRect viewportFraction(mcrf::Vector2u target) const;
    // The game view (the game resolution, letterboxed by the viewport mode) for a target of
    // `target` size; gameView() is the one for the render size.
    render::View gameViewFor(mcrf::Vector2u target) const;
    render::View gameView() const { return gameViewFor(renderSize()); }
    // #730: one written-out mapping on every backend (ViewMapping.h): window pixels to game
    // coordinates (SFML 2.6's mapPixelToCoords for the unrotated game view) and its exact
    // inverse (unrounded), from the render size.
    mcrf::Vector2f windowToGameCoords(const mcrf::Vector2f& windowPos) const;
    mcrf::Vector2f gameToWindowCoords(const mcrf::Vector2f& gamePos) const;
    // The window's size or its view settings changed. The views are computed per pass
    // (gameViewFor); only the engine overlay keeps a size (it spans the window, in pixels).
    void updateViewport();

    ~EngineWindow();
    // The identity pin's one choke point (#436): keep the live mcrfpy.Window wrapper alive
    // while the engine has this window (PyWindow::pyobject_for calls it with true).
    void syncIdentityPin(bool pinned);
    // #468: drop the focus callbacks and the pin.
    void releasePython();

private:
    PyIdentityPin identity_pin;
};

} // namespace mcrf
