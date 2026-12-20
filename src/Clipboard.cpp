// #730: mcrf::clipboard -- see Clipboard.h. The backends moved here from PyClipboard.cpp (#592).
#include "Clipboard.h"
#include "McRFPy_API.h"
#include "GameEngine.h"
#include "platform/Platform.h"  // #755: the system clipboard is the backend's
#include <cstring>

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
    return platform::clipboard().get(out, error) ? Status::Ok : Status::BackendError;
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
    return platform::clipboard().set(text, error) ? Status::Ok : Status::BackendError;
}

}  // namespace clipboard
}  // namespace mcrf
