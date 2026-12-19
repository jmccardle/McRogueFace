// #730: mcrf::clipboard -- see Clipboard.h. The backends moved here from PyClipboard.cpp (#592).
#include "Clipboard.h"
#include "McRFPy_API.h"
#include "GameEngine.h"
#include "Utf8.h"  // #477
#include <cstring>

#if defined(MCRF_HEADLESS)
// No window system: the in-process store is the only clipboard.
#elif defined(MCRF_SDL2)
#ifdef __EMSCRIPTEN__
#include <SDL.h>
#else
#include <SDL2/SDL.h>
#endif
#else
#include <SFML/Window/Clipboard.hpp>
#endif

namespace mcrf {
namespace clipboard {

namespace {

// The headless clipboard (#592): what set() stored, for get() to return.
std::string& headless_store()
{
    static std::string store;
    return store;
}

// -1: no engine; 0: the in-process store; 1: the system clipboard.
int use_system_clipboard()
{
    GameEngine* game = McRFPy_API::game;
    if (!game) return -1;
#if defined(MCRF_HEADLESS)
    return 0;
#else
    return game->isHeadless() ? 0 : 1;
#endif
}

}  // namespace

Status get(std::string& out, std::string* error)
{
    const int sys = use_system_clipboard();
    if (sys < 0) return Status::NoEngine;
    if (sys == 0) {
        out = headless_store();
        return Status::Ok;
    }
#if defined(MCRF_HEADLESS)
    return Status::NoEngine;   // unreachable: a headless build always uses the store
#elif defined(MCRF_SDL2)
    SDL_ClearError();
    char* text = SDL_GetClipboardText();   // never NULL: "" on failure, with the error set
    if (!text) {
        if (error) *error = "out of memory";
        return Status::BackendError;
    }
    if (!*text && *SDL_GetError()) {
        if (error) *error = SDL_GetError();
        SDL_free(text);
        return Status::BackendError;
    }
    out.assign(text);
    SDL_free(text);
    return Status::Ok;
#else
    out = mcrf::to_utf8(sf::Clipboard::getString());
    return Status::Ok;
#endif
}

Status set(const std::string& text, std::string* error)
{
    // No system clipboard carries a NUL (SDL takes a C string); refused on every backend,
    // headless included, so a test cannot pass on text the real clipboard would cut short.
    if (std::memchr(text.data(), '\0', text.size())) return Status::ContainsNul;
    const int sys = use_system_clipboard();
    if (sys < 0) return Status::NoEngine;
    if (sys == 0) {
        headless_store() = text;
        return Status::Ok;
    }
#if defined(MCRF_HEADLESS)
    return Status::NoEngine;   // unreachable
#elif defined(MCRF_SDL2)
    if (SDL_SetClipboardText(text.c_str()) < 0) {
        if (error) *error = SDL_GetError();
        return Status::BackendError;
    }
    return Status::Ok;
#else
    sf::Clipboard::setString(mcrf::from_utf8(text));
    return Status::Ok;
#endif
}

}  // namespace clipboard
}  // namespace mcrf
