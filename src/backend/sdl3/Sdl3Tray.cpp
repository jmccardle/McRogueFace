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
//     decimal point of every printf and strtod). The locale is saved and restored around it.
//   * AppIndicator has no tooltip; SDL_SetTrayTooltip is a no-op there (tooltipShown()).

#include "platform/Platform.h"

#include <SDL3/SDL.h>

#include <clocale>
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
        if (!image.pixels()) throw TrayError("a tray icon cannot be an empty image", "");
        surface = SDL_CreateSurfaceFrom(int(image.size().x), int(image.size().y),
                                        SDL_PIXELFORMAT_RGBA32,
                                        const_cast<std::uint8_t*>(image.pixels()),
                                        int(image.size().x) * 4);
        if (!surface)
            throw TrayError(std::string("SDL could not make a surface for the tray icon: ") +
                            SDL_GetError(), "");
    }
    ~SurfaceOver() { SDL_DestroySurface(surface); }
    SurfaceOver(const SurfaceOver&) = delete;
    SurfaceOver& operator=(const SurfaceOver&) = delete;
};

// Restores the C locale it found (see the header comment).
struct LocaleGuard {
    std::string saved;
    LocaleGuard()
    {
        const char* now = std::setlocale(LC_ALL, nullptr);
        saved = now ? now : "C";
    }
    ~LocaleGuard() { std::setlocale(LC_ALL, saved.c_str()); }
};

class Sdl3Tray final : public Tray {
public:
    Sdl3Tray(const mcrf::Image& icon, const std::string& tooltip) : tooltip_(tooltip)
    {
        SurfaceOver surface(icon);
        SDL_ClearError();
        {
            LocaleGuard locale;
            tray_ = SDL_CreateTray(surface.surface, tooltip.c_str());
        }
        if (!tray_) {
            const std::string why = SDL_GetError();
            throw TrayError("SDL could not make a tray icon: " + (why.empty() ? std::string("no reason given") : why),
                            kLinux ? kLinuxTrayPackages : "");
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
            throw TrayError(std::string("SDL could not add a tray menu entry: ") + SDL_GetError(), "");
        const TrayEntryId id = nextEntryId();
        entries_[id] = entry;
        if (kind == TrayEntryKind::Submenu) {
            SDL_TrayMenu* sub = SDL_CreateTraySubmenu(entry);
            if (!sub) {
                const std::string why = SDL_GetError();
                SDL_RemoveTrayEntry(entry);
                entries_.erase(id);
                throw TrayError("SDL could not make a tray submenu: " + why, "");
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
                    throw TrayError(std::string("SDL could not make the tray's menu: ") + SDL_GetError(), "");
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

bool trayAvailable(std::string* why)
{
    auto no = [&](const char* reason) {
        if (why) *why = reason;
        return false;
    };
#if defined(__EMSCRIPTEN__)
    return no("the web has no system tray");
#else
    if (kLinux) {
        // What SDL's unix tray loads (SDL:src/tray/unix/SDL_tray.c, src/core/unix/SDL_gtk.c), in
        // its order. Loaded once and kept: GTK does not unload.
        static const std::string missing = [] () -> std::string {
            void* indicator = SDL_LoadObject("libayatana-appindicator3.so.1");
            if (!indicator) indicator = SDL_LoadObject("libappindicator3.so.1");
            if (!indicator)
                return std::string("the AppIndicator library is not installed (install ") +
                       kLinuxTrayPackages + ")";
            if (!SDL_LoadObject("libgtk-3.so.0"))
                return std::string("GTK 3 is not installed (install ") + kLinuxTrayPackages + ")";
            return "";
        }();
        if (!missing.empty()) {
            if (why) *why = missing;
            return false;
        }
    }
    if (why) why->clear();
    return true;
#endif
}

std::unique_ptr<Tray> createTray(const mcrf::Image& icon, const std::string& tooltip)
{
    std::string why;
    // The reason already names the packages.
    if (!trayAvailable(&why)) throw TrayError(why, "");
#if defined(__EMSCRIPTEN__)
    (void)icon; (void)tooltip;
    throw TrayError(why, "");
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
