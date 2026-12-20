# pragma once

// The engine's common header. It includes no backend header (#755 S11): the value types
// (mcrf::Vector2f, mcrf::Color, mcrf::Key, ...) are engine structs, and only the backend
// (src/backend/sfml/, compiled over SFML on the desktop and over the SDL2 shim,
// platform/SDL2Types.h, on the web) names sf::. `make lint-bindings` fails an SFML include
// here (backend-leak, never baselined).
#include "EngineTypes.h"

// Maximum dimension for grids, layers, and heightmaps (8192x8192 = 256MB of float data)
// Prevents integer overflow in size calculations and limits memory allocation
constexpr int GRID_MAX = 8192;

#include <vector>
#include <iostream>
#include <memory>
#include <fstream>
#include <sstream>
#include <algorithm>

// wstring<->string conversion
#include <locale>
#include <codecvt>
#include <filesystem>


// #562: the render-texture-cache-then-composite pattern (layer chunks, Frame clip_children /
// cache_subtree) paints with render::Blend::CachePaint (the stored colour is premultiplied)
// and composites with render::Blend::Premultiplied, so alpha is not applied twice; a sprite
// drawn this way scales its opacity with a colour of (o, o, o, o). The backend defines them
// (#755: backend/sfml/SfmlDevice.cpp).
