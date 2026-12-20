#pragma once
// #755 S11: the one place engine values (src/EngineTypes.h) and SFML's meet.
//
// The SFML backend (SfmlDevice, SfmlPlatform, SfmlAudio) includes SFML through this header
// and converts at its edge with toSf() / fromSf(); engine code never sees an sf:: type
// (lint backend-leak). On the web the backend compiles over the SDL2 shim
// (platform/SDL2Types.h), which defines the same sf:: names; this header selects it.
//
// The conversions copy fields; nothing is computed. The layouts are asserted equal so that
// render::Vertex arrays go to SFML as sf::Vertex arrays (SfmlDevice.cpp), and every input
// enum value is asserted equal to the backend's, so a key or button converts by value.

#include "Common.h"

#if defined(MCRF_HEADLESS)
#include "platform/HeadlessTypes.h"
#elif defined(MCRF_SDL2)
#include "platform/SDL2Types.h"
#else
#include <SFML/Graphics.hpp>
#endif

#include <cstddef>

namespace mcrf {

// -- Layouts --
static_assert(sizeof(mcrf::Vector2f) == sizeof(sf::Vector2f) &&
              offsetof(mcrf::Vector2f, x) == offsetof(sf::Vector2f, x) &&
              offsetof(mcrf::Vector2f, y) == offsetof(sf::Vector2f, y),
              "mcrf::Vector2f must be laid out as sf::Vector2f");
static_assert(sizeof(mcrf::Color) == sizeof(sf::Color) &&
              offsetof(mcrf::Color, r) == offsetof(sf::Color, r) &&
              offsetof(mcrf::Color, g) == offsetof(sf::Color, g) &&
              offsetof(mcrf::Color, b) == offsetof(sf::Color, b) &&
              offsetof(mcrf::Color, a) == offsetof(sf::Color, a),
              "mcrf::Color must be laid out as sf::Color");

// -- Input enum values --
#define MCRF_KEY_SAME(name) \
    static_assert(int(mcrf::Key::name) == int(sf::Keyboard::name), "mcrf::Key::" #name " != sf::Keyboard::" #name);
MCRF_KEY_LIST(MCRF_KEY_SAME)
#undef MCRF_KEY_SAME
static_assert(int(mcrf::Key::Unknown) == int(sf::Keyboard::Unknown), "mcrf::Key::Unknown");
static_assert(int(mcrf::Key::KeyCount) == int(sf::Keyboard::KeyCount), "mcrf::Key::KeyCount");
static_assert(int(mcrf::MouseButton::Left) == int(sf::Mouse::Left) &&
              int(mcrf::MouseButton::Right) == int(sf::Mouse::Right) &&
              int(mcrf::MouseButton::Middle) == int(sf::Mouse::Middle) &&
              int(mcrf::MouseButton::XButton1) == int(sf::Mouse::XButton1) &&
              int(mcrf::MouseButton::XButton2) == int(sf::Mouse::XButton2) &&
              int(mcrf::MouseButton::ButtonCount) == int(sf::Mouse::ButtonCount),
              "mcrf::MouseButton must keep sf::Mouse::Button's values");
static_assert(int(mcrf::MouseWheel::VerticalWheel) == int(sf::Mouse::VerticalWheel) &&
              int(mcrf::MouseWheel::HorizontalWheel) == int(sf::Mouse::HorizontalWheel),
              "mcrf::MouseWheel must keep sf::Mouse::Wheel's values");

// -- Engine -> SFML --
template <typename T>
inline sf::Vector2<T> toSf(const mcrf::Vector2<T>& v) { return sf::Vector2<T>(v.x, v.y); }
template <typename T>
inline sf::Rect<T> toSf(const mcrf::Rect<T>& r) { return sf::Rect<T>(r.left, r.top, r.width, r.height); }
inline sf::Color toSf(const mcrf::Color& c) { return sf::Color(c.r, c.g, c.b, c.a); }
inline sf::Keyboard::Key toSf(mcrf::Key k) { return static_cast<sf::Keyboard::Key>(static_cast<int>(k)); }
inline sf::Mouse::Button toSf(mcrf::MouseButton b) { return static_cast<sf::Mouse::Button>(static_cast<int>(b)); }

// -- SFML -> engine --
template <typename T>
inline mcrf::Vector2<T> fromSf(const sf::Vector2<T>& v) { return mcrf::Vector2<T>(v.x, v.y); }
template <typename T>
inline mcrf::Rect<T> fromSf(const sf::Rect<T>& r) { return mcrf::Rect<T>(r.left, r.top, r.width, r.height); }
inline mcrf::Color fromSf(const sf::Color& c) { return mcrf::Color(c.r, c.g, c.b, c.a); }
inline mcrf::Key fromSf(sf::Keyboard::Key k) { return static_cast<mcrf::Key>(static_cast<int>(k)); }
inline mcrf::MouseButton fromSf(sf::Mouse::Button b) { return static_cast<mcrf::MouseButton>(static_cast<int>(b)); }
inline mcrf::MouseWheel fromSf(sf::Mouse::Wheel w) { return static_cast<mcrf::MouseWheel>(static_cast<int>(w)); }

} // namespace mcrf
