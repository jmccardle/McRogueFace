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
    // `premultiplied`: the snapshots are drawn over a transparent clear (a transparent window's,
    // #732 S2) and so hold premultiplied colour; recorded here, since the window's `transparent`
    // may change while the transition runs and the snapshots keep the clear they were drawn with.
    void start(TransitionType t, const std::string& from, const std::string& to, float dur,
               bool premultiplied);
    void update(float dt);
    // Composites the snapshots as start() recorded them: premultiplied with Blend::Premultiplied
    // (over an opaque clear that is the snapshot itself), else with the straight-alpha draw.
    void render(mcrf::render::RenderContext& ctx);
    bool premultiplied = false;   // what start() recorded
    bool isComplete() const { return elapsed >= duration; }
    float getProgress() const { return duration > 0 ? std::min(elapsed / duration, 1.0f) : 1.0f; }
    
    // Easing function for smooth transitions
    static float easeInOut(float t);
};