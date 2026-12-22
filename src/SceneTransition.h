#pragma once
#include "Common.h"
#include "render/RenderContext.h"   // #755: what render() draws through
#include "render/Geometry.h"        // render::Sprite
#include "render/Texture.h"
#include <string>
#include <memory>

enum class TransitionType {
    None,
    Fade,
    SlideLeft,
    SlideRight,
    SlideUp,
    SlideDown
};

class SceneTransition {
public:
    TransitionType type = TransitionType::None;
    float duration = 0.0f;
    float elapsed = 0.0f;
    unsigned int width = 1024;
    unsigned int height = 768;
    std::string fromScene;
    std::string toScene;
    
    // The two scene snapshots: device render targets (#755), the game resolution's size (made
    // again when it changed), drawn into by GameEngine with a pass each and drawn as sprites by
    // render(). Valid after start().
    mcrf::render::Target oldScene;
    mcrf::render::Target newScene;

    mcrf::render::Sprite oldSprite;
    mcrf::render::Sprite newSprite;
    
    SceneTransition() = default;
    
    // Throws std::runtime_error when a render target cannot be created; nothing is started.
    void start(TransitionType t, const std::string& from, const std::string& to, float dur);
    void update(float dt);
    // `premultiplied`: the snapshots hold premultiplied colour (a transparent window's, #732 S2).
    void render(mcrf::render::RenderContext& ctx, bool premultiplied);
    bool isComplete() const { return elapsed >= duration; }
    float getProgress() const { return duration > 0 ? std::min(elapsed / duration, 1.0f) : 1.0f; }
    
    // Easing function for smooth transitions
    static float easeInOut(float t);
};