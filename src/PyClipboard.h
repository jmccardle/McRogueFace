#pragma once
#include "Python.h"

// #592: the mcrfpy.clipboard submodule, get() -> str and set(text: str).
//
// Where the text goes depends on how the engine runs:
//   - windowed desktop (SFML): the system clipboard, through sf::Clipboard;
//   - web (SDL2/Emscripten): SDL_GetClipboardText/SDL_SetClipboardText. SDL 2's Emscripten
//     driver has no clipboard, so SDL keeps the text inside the page: it never reaches the
//     browser's clipboard (docs/web-parity-matrix.md);
//   - headless (--headless, or a headless build): a store inside this process, so tests
//     never touch a desktop clipboard. It starts empty.
// Text is UTF-8 everywhere (#477) and crosses into SFML only through mcrf::from_utf8/to_utf8.
namespace PyClipboard {
    // A new module object, or nullptr with an error set.
    PyObject* init_module();
}
