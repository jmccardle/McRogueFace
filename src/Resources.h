#pragma once
#include "Common.h"
//#include <list>
//#include "UI.h"

#include <memory>

class GameEngine; // forward declared
namespace mcrf::render::text { class Font; }

class Resources
{
public:
    // The engine font for the profiler overlay (#648: loaded on first use, from next to the
    // engine). Its own Font, with its own glyph pages, as it was its own sf::Font (#755 S7).
    static std::shared_ptr<mcrf::render::text::Font> font;
    static GameEngine* game;
};
