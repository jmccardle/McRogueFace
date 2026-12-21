#pragma once
// #730 (plan §8): clipboard text for C++ callers (the native widgets), with no Python.
// mcrfpy.clipboard (PyClipboard.cpp) is the Python binding over these two functions.
//
// Where the text goes depends on how the engine runs:
//   - windowed: the system clipboard, mcrf::platform::clipboard() (platform/Platform.h, #755).
//     The SDL3 backend uses SDL_GetClipboardText / SDL_SetClipboardText
//     (docs/web-parity-matrix.md for the web);
//   - headless (--headless, or a headless build): a store inside this process, so tests never
//     touch a desktop clipboard. It starts empty.
// Text is UTF-8 everywhere (#477).
#include <string>

namespace mcrf {
namespace clipboard {

enum class Status {
    Ok,
    NoEngine,       // no GameEngine yet: nothing knows whether this run has a window system
    ContainsNul,    // set(): no clipboard carries a NUL; refused on every backend
    BackendError,   // the system clipboard refused; `error` says why
};

// The clipboard's text into `out` ("" when there is none). On a failure `out` is unchanged and
// `error` (if given) gets the backend's message.
Status get(std::string& out, std::string* error = nullptr);
// Replace the clipboard's text. A refused set() leaves the clipboard unchanged.
Status set(const std::string& text, std::string* error = nullptr);

}  // namespace clipboard
}  // namespace mcrf
