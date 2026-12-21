// Sdl3Tray.cpp -- platform/Platform.h's tray icon over SDL3's tray API (#732 S4a).
//
// SDL_tray.h on every desktop: Windows (the notification area), macOS (the menu bar) and Linux
// (AppIndicator over D-Bus, with a GTK 3 menu). On Linux SDL loads libayatana-appindicator3 (or
// libappindicator3) and GTK 3 with dlopen when the first tray is made, so neither is a DT_NEEDED
// of ours: they are optional host packages (README.md), and without them a tray cannot be made
// (mcrfpy.Tray() raises; trayAvailable() says why). The web has no tray.
//
//   * SDL calls an entry's callback from inside its event pump (SDL_UpdateTrays, from
//     SDL_PumpEvents), so the callback here only queues the entry's id; the engine reads the queue
//     after its own event poll (pollTrayClick) and runs Python from there.
//   * GTK's initialisation (inside the first SDL_CreateTray on Linux) calls setlocale(LC_ALL, ""),
//     which would change the C locale of the whole process under the game (LC_NUMERIC: the
//     decimal point of every printf and strtod) while other threads may be running. trayAvailable()
//     loads GTK before any tray is made and calls gtk_disable_setlocale() first, so the process
//     locale is never touched.
//   * GDK's X11 initialisation (the same first SDL_CreateTray) installs its X error handler for the
//     whole process. SDL3 keeps none of its own (it sets one around a few calls and restores what
//     it found), so until then an X error nothing traps is Xlib's default: printed, exit 1. GDK's
//     handler ignores every error on a display GDK did not open, SDL's included, so after a tray
//     the engine's X errors would pass silently. XErrorChain puts a handler in front: an error on
//     a GDK display goes to GDK (its error traps need it), any other to the handler that was there
//     before the tray.
//   * AppIndicator has no tooltip; SDL_SetTrayTooltip is a no-op there (tooltipShown()).

#include "platform/Platform.h"

#include <SDL3/SDL.h>

#include <cstdint>
#include <deque>
#include <stdexcept>
#include <string>
#include <unordered_map>

namespace mcrf::platform {

namespace {

#if defined(__linux__) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
[[maybe_unused]] constexpr bool kLinux = true;
#else
[[maybe_unused]] constexpr bool kLinux = false;
#endif

// What a Linux host installs for a tray (Debian 13 / Ubuntu 24.04 names; README.md lists them).
// Named only by trayAvailable(), when one of them is missing.
[[maybe_unused]] constexpr const char* kLinuxTrayPackages =
    "libayatana-appindicator3-1 and libgtk-3-0t64 (Debian 13 / Ubuntu 24.04; other distributions: "
    "their ayatana-appindicator and GTK 3 packages)";

std::deque<TrayEntryId>& clickQueue()
{
    static std::deque<TrayEntryId> queue;
    return queue;
}

#if !defined(__EMSCRIPTEN__)
TrayEntryId nextEntryId()
{
    static TrayEntryId next = 0;
    return ++next;
}

void SDLCALL onEntryClicked(void* userdata, SDL_TrayEntry*)
{
    clickQueue().push_back(TrayEntryId(reinterpret_cast<std::uintptr_t>(userdata)));
}

// An RGBA8 image as an SDL surface over its pixels (no copy: the surface lives only as long as
// the call that takes it).
struct SurfaceOver {
    SDL_Surface* surface = nullptr;
    explicit SurfaceOver(const mcrf::Image& image)
    {
        if (!image.pixels()) throw TrayError("a tray icon cannot be an empty image");
        surface = SDL_CreateSurfaceFrom(int(image.size().x), int(image.size().y),
                                        SDL_PIXELFORMAT_RGBA32,
                                        const_cast<std::uint8_t*>(image.pixels()),
                                        int(image.size().x) * 4);
        if (!surface)
            throw TrayError(std::string("SDL could not make a surface for the tray icon: ") +
                            SDL_GetError());
    }
    ~SurfaceOver() { SDL_DestroySurface(surface); }
    SurfaceOver(const SurfaceOver&) = delete;
    SurfaceOver& operator=(const SurfaceOver&) = delete;
};

#if defined(__linux__) && !defined(__ANDROID__)
// See the header comment. Xlib's types by hand: SDL loads libX11 with dlopen, and so does this.
class XErrorChain {
public:
    using Handler = int (*)(void* display, void* event);

    // The handler now (before the first tray: Xlib's default, or whatever the program set).
    static Handler current()
    {
        if (!setter()) return nullptr;
        Handler h = setter()(&ignore);
        setter()(h);
        return h;
    }
    // After the first tray: if GDK replaced `before`, put the chain in front of it. Once.
    static void install(Handler before)
    {
        static bool done = false;
        if (done || !setter() || !before) return;
        Handler now = current();
        if (now == before) return;   // GDK did not open X (a Wayland session): nothing replaced
        auto lookup = reinterpret_cast<void* (*)(void*)>(gdkLookup());
        if (!lookup) return;          // not GDK's handler: leave it alone
        done = true;
        previous_ = before;
        gdk_ = now;
        lookup_ = lookup;
        setter()(&chained);
    }

private:
    static int ignore(void*, void*) { return 0; }
    static int chained(void* display, void* event)
    {
        return lookup_(display) ? gdk_(display, event) : previous_(display, event);
    }
    static Handler (*setter())(Handler)
    {
        static auto set = [] {
            SDL_SharedObject* x11 = SDL_LoadObject("libX11.so.6");
            return x11 ? reinterpret_cast<Handler (*)(Handler)>(SDL_LoadFunction(x11, "XSetErrorHandler"))
                       : nullptr;
        }();
        return set;
    }
    static SDL_FunctionPointer gdkLookup()
    {
        SDL_SharedObject* gdk = SDL_LoadObject("libgdk-3.so.0");
        return gdk ? SDL_LoadFunction(gdk, "gdk_x11_lookup_xdisplay") : nullptr;
    }
    static inline Handler previous_ = nullptr;
    static inline Handler gdk_ = nullptr;
    static inline void* (*lookup_)(void*) = nullptr;
};
#endif

class Sdl3Tray final : public Tray {
public:
    Sdl3Tray(const mcrf::Image& icon, const std::string& tooltip) : tooltip_(tooltip)
    {
        SurfaceOver surface(icon);
        SDL_ClearError();
#if defined(__linux__) && !defined(__ANDROID__)
        const XErrorChain::Handler before = XErrorChain::current();
        tray_ = SDL_CreateTray(surface.surface, tooltip.c_str());
        if (tray_) XErrorChain::install(before);
#else
        tray_ = SDL_CreateTray(surface.surface, tooltip.c_str());
#endif
        if (!tray_) {
            // The libraries are there (trayAvailable() said so): what failed is not a package.
            const std::string why = SDL_GetError();
            throw TrayError("SDL could not make a tray icon: " +
                            (why.empty() ? std::string("no reason given") : why));
        }
    }
    ~Sdl3Tray() override { close(); }

    void setIcon(const mcrf::Image& icon) override
    {
        SurfaceOver surface(icon);
        SDL_SetTrayIcon(live(), surface.surface);
    }
    void setTooltip(const std::string& tooltip) override
    {
        tooltip_ = tooltip;
        SDL_SetTrayTooltip(live(), tooltip.c_str());
    }
    bool tooltipShown() const override { return !kLinux; }

    TrayEntryId add(TrayEntryId menu_id, TrayEntryKind kind, const std::string& label,
                    bool checked) override
    {
        SDL_TrayMenu* menu = menuFor(menu_id);
        SDL_TrayEntryFlags flags = 0;
        switch (kind) {
            case TrayEntryKind::Button:    flags = SDL_TRAYENTRY_BUTTON; break;
            case TrayEntryKind::Checkbox:  flags = SDL_TRAYENTRY_CHECKBOX | (checked ? SDL_TRAYENTRY_CHECKED : 0); break;
            case TrayEntryKind::Submenu:   flags = SDL_TRAYENTRY_SUBMENU; break;
            case TrayEntryKind::Separator: flags = SDL_TRAYENTRY_BUTTON; break;
        }
        SDL_ClearError();
        SDL_TrayEntry* entry = SDL_InsertTrayEntryAt(
            menu, -1, kind == TrayEntryKind::Separator ? nullptr : label.c_str(), flags);
        if (!entry)
            throw TrayError(std::string("SDL could not add a tray menu entry: ") + SDL_GetError());
        const TrayEntryId id = nextEntryId();
        entries_[id] = entry;
        if (kind == TrayEntryKind::Submenu) {
            SDL_TrayMenu* sub = SDL_CreateTraySubmenu(entry);
            if (!sub) {
                const std::string why = SDL_GetError();
                SDL_RemoveTrayEntry(entry);
                entries_.erase(id);
                throw TrayError("SDL could not make a tray submenu: " + why);
            }
            submenus_[id] = sub;
        } else if (kind != TrayEntryKind::Separator) {
            SDL_SetTrayEntryCallback(entry, onEntryClicked,
                                     reinterpret_cast<void*>(std::uintptr_t(id)));
        }
        return id;
    }

    std::string label(TrayEntryId id) const override
    {
        const char* text = SDL_GetTrayEntryLabel(entry(id));
        return text ? text : "";
    }
    void setLabel(TrayEntryId id, const std::string& label) override
    {
        SDL_SetTrayEntryLabel(entry(id), label.c_str());
    }
    bool enabled(TrayEntryId id) const override { return SDL_GetTrayEntryEnabled(entry(id)); }
    void setEnabled(TrayEntryId id, bool enabled) override { SDL_SetTrayEntryEnabled(entry(id), enabled); }
    bool checked(TrayEntryId id) const override { return SDL_GetTrayEntryChecked(entry(id)); }
    void setChecked(TrayEntryId id, bool checked) override { SDL_SetTrayEntryChecked(entry(id), checked); }
    void click(TrayEntryId id) override { SDL_ClickTrayEntry(entry(id)); }

    void close() override
    {
        if (!tray_) return;
        SDL_DestroyTray(tray_);
        tray_ = nullptr;
        top_ = nullptr;
        entries_.clear();
        submenus_.clear();
    }
    bool isOpen() const override { return tray_ != nullptr; }

private:
    SDL_Tray* live() const
    {
        if (!tray_) throw std::logic_error("tray: used after close()");
        return tray_;
    }
    SDL_TrayEntry* entry(TrayEntryId id) const
    {
        live();
        auto it = entries_.find(id);
        if (it == entries_.end()) throw std::logic_error("tray: an entry this tray does not have");
        return it->second;
    }
    SDL_TrayMenu* menuFor(TrayEntryId id)
    {
        live();
        if (id == 0) {
            if (!top_) {
                SDL_ClearError();
                top_ = SDL_CreateTrayMenu(tray_);
                if (!top_)
                    throw TrayError(std::string("SDL could not make the tray's menu: ") + SDL_GetError());
            }
            return top_;
        }
        auto it = submenus_.find(id);
        if (it == submenus_.end()) throw std::logic_error("tray: a submenu this tray does not have");
        return it->second;
    }

    SDL_Tray* tray_ = nullptr;
    SDL_TrayMenu* top_ = nullptr;
    std::unordered_map<TrayEntryId, SDL_TrayEntry*> entries_;
    std::unordered_map<TrayEntryId, SDL_TrayMenu*> submenus_;
    std::string tooltip_;
};
#endif

} // namespace

bool trayInBuild(std::string* why)
{
#if defined(__EMSCRIPTEN__)
    if (why) *why = "the web has no system tray";
    return false;
#else
    if (why) why->clear();
    return true;
#endif
}

bool trayAvailable(std::string* why)
{
    if (!trayInBuild(why)) return false;
#if !defined(__EMSCRIPTEN__)
    if (kLinux) {
        // What SDL's unix tray loads (SDL:src/tray/unix/SDL_tray.c, src/core/unix/SDL_gtk.c), in
        // its order. Loaded once and kept: GTK does not unload. GTK is told here, before anything
        // can initialise it, to leave the process locale alone (see the header comment).
        static const std::string missing = [] () -> std::string {
            void* indicator = SDL_LoadObject("libayatana-appindicator3.so.1");
            if (!indicator) indicator = SDL_LoadObject("libappindicator3.so.1");
            if (!indicator)
                return std::string("the AppIndicator library is not installed (install ") +
                       kLinuxTrayPackages + ")";
            SDL_SharedObject* gtk = SDL_LoadObject("libgtk-3.so.0");
            if (!gtk)
                return std::string("GTK 3 is not installed (install ") + kLinuxTrayPackages + ")";
            auto disable_setlocale =
                reinterpret_cast<void (*)(void)>(SDL_LoadFunction(gtk, "gtk_disable_setlocale"));
            if (!disable_setlocale)
                return "the GTK 3 library has no gtk_disable_setlocale (not GTK 3?)";
            disable_setlocale();
            return "";
        }();
        if (!missing.empty()) {
            if (why) *why = missing;
            return false;
        }
    }
#endif
    if (why) why->clear();
    return true;
}

std::unique_ptr<Tray> createTray(const mcrf::Image& icon, const std::string& tooltip)
{
    std::string why;
    if (!trayAvailable(&why)) throw TrayError(why);   // the reason names any missing packages
#if defined(__EMSCRIPTEN__)
    (void)icon; (void)tooltip;
    throw TrayError(why);
#else
    return std::make_unique<Sdl3Tray>(icon, tooltip);
#endif
}

bool pollTrayClick(TrayEntryId& entry)
{
    auto& queue = clickQueue();
    if (queue.empty()) return false;
    entry = queue.front();
    queue.pop_front();
    return true;
}

} // namespace mcrf::platform
