# pragma once

// =============================================================================
// Platform Selection
// =============================================================================
// Define MCRF_HEADLESS to build without SFML graphics/audio dependencies.
// This enables headless operation for servers, CI, and Emscripten builds.
//
// Build with: cmake -DMCRF_HEADLESS=ON ..
// =============================================================================

#ifdef MCRF_HEADLESS
    // Use headless type stubs instead of SFML (no graphics, for CI/testing)
    #include "platform/HeadlessTypes.h"
    #define MCRF_GRAPHICS_BACKEND "headless"
#elif defined(MCRF_SDL2)
    // Use SDL2 + OpenGL ES 2 backend (for Emscripten/WebGL, Android, cross-platform)
    #include "platform/SDL2Types.h"
    #define MCRF_GRAPHICS_BACKEND "sdl2"
#else
    // Use SFML for graphics (default desktop build); audio is in backend/sfml/SfmlAudio.cpp
    #include <SFML/Graphics.hpp>
    #define MCRF_GRAPHICS_BACKEND "sfml"
#endif

// #754: mcrf::Vector2f, mcrf::Color, mcrf::Key, ... (engine names for the backend's types)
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
