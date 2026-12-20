#pragma once
// #754: the engine's own names for value, math and input-enum types.
//
// Engine code outside src/platform/ says mcrf::Vector2f, mcrf::Color, mcrf::Key, ... and
// never sf::Vector2f, sf::Color, sf::Keyboard::Key: `make lint-bindings` (rule
// backend-type, tools/lint_bindings.py BACKEND_TYPES) fails on the sf:: spelling. Today
// these are aliases of the backend's types (SFML, platform/SDL2Types.h or
// platform/HeadlessTypes.h all define them in namespace sf), so nothing changes at runtime;
// once rendering sits behind a backend interface (#755) they become engine-owned structs and
// only the backend converts.
//
// Included by Common.h after the backend selection; include Common.h, not this file.
//
// Still sf:: on purpose until their #755 step: rendering objects (RenderTarget, Texture,
// Sprite, Text, Font, Shader, View, ...). The window, its events, the clipboard and the
// real-time input queries are src/platform/Platform.h (#755 S9); clocks are mcrf::Clock
// (src/EngineClock.h).
// Fixed-width integers are std:: (<cstdint>), not sf::Uint8 and friends.

#include <cstdint>

namespace mcrf {

using Vector2f  = sf::Vector2f;
using Vector2i  = sf::Vector2i;
using Vector2u  = sf::Vector2u;
using FloatRect = sf::FloatRect;
using IntRect   = sf::IntRect;
using Color     = sf::Color;

// Input enums (the enums, not the classes: mcrf::Key::A, mcrf::MouseButton::Left).
using Key         = sf::Keyboard::Key;
using MouseButton = sf::Mouse::Button;
using MouseWheel  = sf::Mouse::Wheel;

} // namespace mcrf
