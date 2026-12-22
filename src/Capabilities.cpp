// Capabilities.cpp -- Capabilities.h (#732 S1).

#include "Capabilities.h"
#include "GameEngine.h"
#include "McRFPy_API.h"
#include "McRogueFaceVersion.h"
#include "PyTray.h"   // mcrf::trayCapability (#732 S4a)
#include "Audio.h"
#include "audio/AudioBackend.h"
#include "platform/Platform.h"
#include "render/RenderDevice.h"
#include "render/Texture.h"   // render::currentDevice

#include <algorithm>
#include <stdexcept>

namespace mcrf::capabilities {

namespace {

using platform::Feature;

// A feature of the window system, asked of the platform unless the run is headless.
std::string windowReason(Feature feature)
{
    GameEngine* game = McRFPy_API::game;
    if (game && game->isHeadless())
        return "the run is headless (--headless): it has no window, and window styles are only stored";
    try {
        return platform::unsupported(feature);
    } catch (const std::exception& e) {
        return e.what();
    }
}

std::string deviceReason(const char* what, bool render::Caps::*field)
{
    render::RenderDevice* device = render::currentDevice();
    if (!device) return "no render device has been made";
    try {
        if (device->caps().*field) return "";
    } catch (const std::exception& e) {
        return e.what();
    }
#if defined(MCRF_BACKEND_NULL)
    return std::string("the null backend (MCRF_BACKEND=null) has no ") + what;
#else
    return std::string("the render device has no ") + what;
#endif
}

constexpr const char* kNotBuilt = "not built yet (#732)";

struct Row {
    const char* name;
    std::string (*reason)();
    // A limit of an available capability, for report() only ("yes (<note>)"); why() stays "".
    std::string (*note)() = nullptr;
};

std::string trayReason()
{
    std::string why;
    return mcrf::trayCapability(&why) ? std::string() : why;
}

std::string trayNote()
{
#if defined(__linux__) && !defined(__ANDROID__)
    return "AppIndicator, the Linux tray, shows no tooltip";
#else
    return "";
#endif
}

const std::vector<Row>& rows()
{
    static const std::vector<Row> table = {
        {"window_transparent", [] { return windowReason(Feature::Transparent); }},
        {"window_borderless", [] { return windowReason(Feature::Borderless); }},
        {"window_always_on_top", [] { return windowReason(Feature::AlwaysOnTop); }},
        {"window_skip_taskbar", [] { return windowReason(Feature::SkipTaskbar); }},
        {"window_unfocusable", [] { return windowReason(Feature::Unfocusable); }},
        {"window_position", [] { return windowReason(Feature::Position); }},
        {"desktop_pointer", [] { return windowReason(Feature::DesktopPointer); }},
        {"window_click_through", [] { return std::string(kNotBuilt); }},
        {"multiple_windows", [] { return std::string(kNotBuilt); }},
        {"tray", trayReason, trayNote},
        {"global_hotkey", [] { return std::string(kNotBuilt); }},
        {"global_hotkey_release", [] { return std::string(kNotBuilt); }},
        {"rasterizer", [] { return deviceReason("rasterizer", &render::Caps::rasterizer); }},
        {"shaders", [] { return deviceReason("shaders", &render::Caps::shaders); }},
        {"render_targets", [] { return deviceReason("render targets", &render::Caps::render_targets); }},
        {"audio_device", [] { return mcrf::audio::backend().playbackDevice(); }},
        {"threads",
         [] {
#if defined(__EMSCRIPTEN__)
             return std::string("the web build is single-threaded");
#else
             return std::string();
#endif
         }},
        {"processes",
         [] {
#if defined(__EMSCRIPTEN__)
             return std::string("the web build cannot start processes");
#else
             return std::string();
#endif
         }},
    };
    return table;
}

const Row& row(std::string_view name)
{
    for (const Row& r : rows())
        if (name == r.name) return r;
    throw std::out_of_range("no capability is called '" + std::string(name) + "'");
}

} // namespace

const std::vector<const char*>& names()
{
    static const std::vector<const char*> list = [] {
        std::vector<const char*> out;
        for (const Row& r : rows()) out.push_back(r.name);
        return out;
    }();
    return list;
}

bool known(std::string_view name)
{
    return std::any_of(rows().begin(), rows().end(), [&](const Row& r) { return name == r.name; });
}

std::string why(std::string_view name)
{
    const Row& r = row(name);
    const std::string reason = r.reason();
    if (reason.empty()) return "";
    return std::string(r.name) + " is not available: " + reason;
}

std::string platform()
{
#if defined(__EMSCRIPTEN__)
    return "web";
#elif defined(_WIN32)
    return "windows";
#elif defined(__APPLE__)
    return "macos";
#else
    return "linux";
#endif
}

std::string backend()
{
#if defined(MCRF_BACKEND_NULL)
    return "null";
#else
    return "sdl3";
#endif
}

std::string videoDriver() { return platform::videoDriver(); }

std::string renderer()
{
    render::RenderDevice* device = render::currentDevice();
    if (!device) return "";
    try {
        return device->caps().renderer;
    } catch (const std::exception&) {
        return "";
    }
}

std::string report()
{
    auto value = [](const std::string& v) { return v.empty() ? std::string("None") : v; };
    std::string out = "McRogueFace " MCRFPY_VERSION " capabilities\n";
    auto line = [&](const std::string& name, const std::string& rest) {
        std::string padded = name;
        padded.resize(std::max<std::size_t>(padded.size() + 1, 24), ' ');
        out += "  " + padded + rest + "\n";
    };
    line("platform", platform());
    line("backend", backend());
    line("video_driver", value(videoDriver()));
    line("renderer", value(renderer()));
    for (const Row& r : rows()) {
        const std::string reason = r.reason();
        const std::string note = reason.empty() && r.note ? r.note() : "";
        line(r.name, !reason.empty() ? "no: " + reason : note.empty() ? "yes" : "yes (" + note + ")");
    }
    return out;
}

} // namespace mcrf::capabilities
