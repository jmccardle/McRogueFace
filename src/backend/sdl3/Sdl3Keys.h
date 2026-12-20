#pragma once
// Sdl3Keys.h -- the SDL3 backend's key table: mcrf::Key <-> SDL key code (#731 B3, plan-731
// section 7.2, decision Q4).
//
// Keys are named by the letter on the key (SDL "key codes", which follow the keyboard layout),
// as the SFML build has always reported them on the desktop: on a French layout the key where
// QWERTY has Q is Key.A. mcrf::Key keeps SFML 2.6's values (they are mcrfpy.Key's and
// api/manifest.json's); this table only says which SDL key code each one is.
//
// The specification is SFML 2.6 on X11 (modules/SFML src/SFML/Window/Unix/KeySymToKeyMapping.cpp,
// KeyboardImpl::getKeyFromEvent): every key below is the SDL key code of the X keysym SFML maps
// to that Key, and the aliases are the extra keysyms SFML maps onto a Key it already has
// (KP_Enter is Return, ISO_Level3_Shift is RAlt, KP_Delete is Period). Menu is X11's Menu
// keysym, which SDL calls SDLK_APPLICATION.
//
// Checked at compile time below: kKeys lists every mcrf::Key exactly once, in order, and no SDL
// key code appears twice in kKeys and kKeyAliases together, so the translation is a function
// both ways and every Key is reachable.

#include "EngineTypes.h"

#include <SDL3/SDL_keycode.h>

#include <cstddef>
#include <iterator>   // std::size

namespace mcrf::platform::sdl3 {

struct KeyEntry {
    mcrf::Key key;
    SDL_Keycode code;
};

// One entry per mcrf::Key, in mcrf::Key order.
inline constexpr KeyEntry kKeys[] = {
    {mcrf::Key::A, SDLK_A}, {mcrf::Key::B, SDLK_B}, {mcrf::Key::C, SDLK_C},
    {mcrf::Key::D, SDLK_D}, {mcrf::Key::E, SDLK_E}, {mcrf::Key::F, SDLK_F},
    {mcrf::Key::G, SDLK_G}, {mcrf::Key::H, SDLK_H}, {mcrf::Key::I, SDLK_I},
    {mcrf::Key::J, SDLK_J}, {mcrf::Key::K, SDLK_K}, {mcrf::Key::L, SDLK_L},
    {mcrf::Key::M, SDLK_M}, {mcrf::Key::N, SDLK_N}, {mcrf::Key::O, SDLK_O},
    {mcrf::Key::P, SDLK_P}, {mcrf::Key::Q, SDLK_Q}, {mcrf::Key::R, SDLK_R},
    {mcrf::Key::S, SDLK_S}, {mcrf::Key::T, SDLK_T}, {mcrf::Key::U, SDLK_U},
    {mcrf::Key::V, SDLK_V}, {mcrf::Key::W, SDLK_W}, {mcrf::Key::X, SDLK_X},
    {mcrf::Key::Y, SDLK_Y}, {mcrf::Key::Z, SDLK_Z},
    {mcrf::Key::Num0, SDLK_0}, {mcrf::Key::Num1, SDLK_1}, {mcrf::Key::Num2, SDLK_2},
    {mcrf::Key::Num3, SDLK_3}, {mcrf::Key::Num4, SDLK_4}, {mcrf::Key::Num5, SDLK_5},
    {mcrf::Key::Num6, SDLK_6}, {mcrf::Key::Num7, SDLK_7}, {mcrf::Key::Num8, SDLK_8},
    {mcrf::Key::Num9, SDLK_9},
    {mcrf::Key::Escape, SDLK_ESCAPE},
    {mcrf::Key::LControl, SDLK_LCTRL}, {mcrf::Key::LShift, SDLK_LSHIFT},
    {mcrf::Key::LAlt, SDLK_LALT}, {mcrf::Key::LSystem, SDLK_LGUI},
    {mcrf::Key::RControl, SDLK_RCTRL}, {mcrf::Key::RShift, SDLK_RSHIFT},
    {mcrf::Key::RAlt, SDLK_RALT}, {mcrf::Key::RSystem, SDLK_RGUI},
    {mcrf::Key::Menu, SDLK_APPLICATION},
    {mcrf::Key::LBracket, SDLK_LEFTBRACKET}, {mcrf::Key::RBracket, SDLK_RIGHTBRACKET},
    {mcrf::Key::Semicolon, SDLK_SEMICOLON}, {mcrf::Key::Comma, SDLK_COMMA},
    {mcrf::Key::Period, SDLK_PERIOD}, {mcrf::Key::Apostrophe, SDLK_APOSTROPHE},
    {mcrf::Key::Slash, SDLK_SLASH}, {mcrf::Key::Backslash, SDLK_BACKSLASH},
    {mcrf::Key::Grave, SDLK_GRAVE}, {mcrf::Key::Equal, SDLK_EQUALS},
    {mcrf::Key::Hyphen, SDLK_MINUS}, {mcrf::Key::Space, SDLK_SPACE},
    {mcrf::Key::Enter, SDLK_RETURN}, {mcrf::Key::Backspace, SDLK_BACKSPACE},
    {mcrf::Key::Tab, SDLK_TAB},
    {mcrf::Key::PageUp, SDLK_PAGEUP}, {mcrf::Key::PageDown, SDLK_PAGEDOWN},
    {mcrf::Key::End, SDLK_END}, {mcrf::Key::Home, SDLK_HOME},
    {mcrf::Key::Insert, SDLK_INSERT}, {mcrf::Key::Delete, SDLK_DELETE},
    {mcrf::Key::Add, SDLK_KP_PLUS}, {mcrf::Key::Subtract, SDLK_KP_MINUS},
    {mcrf::Key::Multiply, SDLK_KP_MULTIPLY}, {mcrf::Key::Divide, SDLK_KP_DIVIDE},
    {mcrf::Key::Left, SDLK_LEFT}, {mcrf::Key::Right, SDLK_RIGHT},
    {mcrf::Key::Up, SDLK_UP}, {mcrf::Key::Down, SDLK_DOWN},
    {mcrf::Key::Numpad0, SDLK_KP_0}, {mcrf::Key::Numpad1, SDLK_KP_1},
    {mcrf::Key::Numpad2, SDLK_KP_2}, {mcrf::Key::Numpad3, SDLK_KP_3},
    {mcrf::Key::Numpad4, SDLK_KP_4}, {mcrf::Key::Numpad5, SDLK_KP_5},
    {mcrf::Key::Numpad6, SDLK_KP_6}, {mcrf::Key::Numpad7, SDLK_KP_7},
    {mcrf::Key::Numpad8, SDLK_KP_8}, {mcrf::Key::Numpad9, SDLK_KP_9},
    {mcrf::Key::F1, SDLK_F1}, {mcrf::Key::F2, SDLK_F2}, {mcrf::Key::F3, SDLK_F3},
    {mcrf::Key::F4, SDLK_F4}, {mcrf::Key::F5, SDLK_F5}, {mcrf::Key::F6, SDLK_F6},
    {mcrf::Key::F7, SDLK_F7}, {mcrf::Key::F8, SDLK_F8}, {mcrf::Key::F9, SDLK_F9},
    {mcrf::Key::F10, SDLK_F10}, {mcrf::Key::F11, SDLK_F11}, {mcrf::Key::F12, SDLK_F12},
    {mcrf::Key::F13, SDLK_F13}, {mcrf::Key::F14, SDLK_F14}, {mcrf::Key::F15, SDLK_F15},
    {mcrf::Key::Pause, SDLK_PAUSE},
};

// Further SDL key codes for a Key already in kKeys (events only; isKeyPressed asks for the
// kKeys one). Each is a second keysym SFML's X11 table maps onto that Key.
inline constexpr KeyEntry kKeyAliases[] = {
    {mcrf::Key::Enter, SDLK_KP_ENTER},    // XK_KP_Enter
    {mcrf::Key::RAlt, SDLK_MODE},         // XK_ISO_Level3_Shift (AltGr)
    {mcrf::Key::Period, SDLK_KP_PERIOD},  // XK_KP_Delete
};

namespace keytable_check {

constexpr bool inKeyOrder()
{
    if (std::size(kKeys) != std::size_t(mcrf::Key::KeyCount)) return false;
    for (std::size_t i = 0; i < std::size(kKeys); ++i)
        if (int(kKeys[i].key) != int(i) || kKeys[i].code == SDLK_UNKNOWN) return false;
    return true;
}

constexpr SDL_Keycode codeAt(std::size_t i)
{
    return i < std::size(kKeys) ? kKeys[i].code : kKeyAliases[i - std::size(kKeys)].code;
}

constexpr bool codesUnique()
{
    const std::size_t n = std::size(kKeys) + std::size(kKeyAliases);
    for (std::size_t i = 0; i < n; ++i)
        for (std::size_t j = i + 1; j < n; ++j)
            if (codeAt(i) == codeAt(j)) return false;
    for (const KeyEntry& a : kKeyAliases)
        if (a.code == SDLK_UNKNOWN || int(a.key) < 0 || a.key >= mcrf::Key::KeyCount) return false;
    return true;
}

static_assert(inKeyOrder(), "kKeys must list every mcrf::Key exactly once, in mcrf::Key order");
static_assert(codesUnique(), "an SDL key code appears twice in kKeys/kKeyAliases");

} // namespace keytable_check

// The Key an SDL key event's key code names; Key::Unknown for any other (SFML's answer for a
// keysym it has no Key for).
constexpr mcrf::Key keyFromSdl(SDL_Keycode code)
{
    if (code == SDLK_UNKNOWN) return mcrf::Key::Unknown;
    for (const KeyEntry& e : kKeys)
        if (e.code == code) return e.key;
    for (const KeyEntry& e : kKeyAliases)
        if (e.code == code) return e.key;
    return mcrf::Key::Unknown;
}

// The SDL key code of `key`; SDLK_UNKNOWN for Key::Unknown or a value out of range.
constexpr SDL_Keycode sdlFromKey(mcrf::Key key)
{
    const int i = int(key);
    return i >= 0 && i < int(std::size(kKeys)) ? kKeys[i].code : SDLK_UNKNOWN;
}

namespace keytable_check {
constexpr bool roundTrips()
{
    for (const KeyEntry& e : kKeys)
        if (keyFromSdl(sdlFromKey(e.key)) != e.key) return false;
    for (const KeyEntry& a : kKeyAliases)
        if (keyFromSdl(a.code) != a.key) return false;
    return keyFromSdl(SDLK_UNKNOWN) == mcrf::Key::Unknown &&
           sdlFromKey(mcrf::Key::Unknown) == SDLK_UNKNOWN;
}
static_assert(roundTrips(), "keyFromSdl and sdlFromKey must be inverse on kKeys");
} // namespace keytable_check

} // namespace mcrf::platform::sdl3
