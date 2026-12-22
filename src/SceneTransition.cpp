#include "SceneTransition.h"
#include <stdexcept>
#include <string>

// A render target the transition draws a scene into, made (or remade, when the game resolution
// changed) on the device. Throws if it cannot be created (#755: an unchecked create() used to
// run the transition on a target that did not exist).
static void ensureTarget(mcrf::render::Target& rt, unsigned int w, unsigned int h, const char* which) {
    if (rt && rt.size() == mcrf::Vector2u(w, h)) return;
    try {
        rt = mcrf::render::Target::create(mcrf::Vector2u(w, h));
    } catch (const mcrf::render::DeviceError& e) {
        throw std::runtime_error("scene transition: could not create the " + std::string(which) +
                                 " scene's " + std::to_string(w) + "x" + std::to_string(h) +
                                 " render target: " + e.what());
    }
}

void SceneTransition::start(TransitionType t, const std::string& from, const std::string& to, float dur,
                            bool premult) {
    // The targets first: a failure leaves no transition started.
    ensureTarget(oldScene, width, height, "outgoing");
    ensureTarget(newScene, width, height, "incoming");

    type = t;
    fromScene = from;
    toScene = to;
    duration = dur;
    elapsed = 0.0f;
    premultiplied = premult;
}

void SceneTransition::update(float dt) {
    if (type == TransitionType::None) return;
    elapsed += dt;
}

void SceneTransition::render(mcrf::render::RenderContext& ctx) {
    if (type == TransitionType::None) return;

    float progress = getProgress();
    float easedProgress = easeInOut(progress);

    float w = static_cast<float>(width);
    float h = static_cast<float>(height);

    // The whole snapshot (what sf::Sprite::setTexture set on first use). #755: the draws below
    // name the device targets.
    oldSprite.setTextureRect(mcrf::IntRect(0, 0, static_cast<int>(width), static_cast<int>(height)));
    newSprite.setTextureRect(mcrf::IntRect(0, 0, static_cast<int>(width), static_cast<int>(height)));
    const mcrf::render::TextureHandle oldTex = oldScene.handle(), newTex = newScene.handle();

    // #732 S2: snapshots drawn for a transparent window hold premultiplied colour (the scene over
    // a (0, 0, 0, 0) clear), so they composite with Blend::Premultiplied and a fade scales colour
    // and alpha alike, as a Frame's cache does (#562), whatever the window is now. An opaque
    // window's snapshots have alpha 1 everywhere, where the two agree; they keep the
    // straight-alpha draw and its exact bytes (and, drawn into a window made transparent since,
    // they stay opaque: docs/windows.md).
    const bool premultiplied = this->premultiplied;
    mcrf::render::Pipeline pipeline;
    if (premultiplied) pipeline.blend = mcrf::render::Blend::Premultiplied;
    auto fade = [premultiplied](float k) {
        const auto a = static_cast<std::uint8_t>(255 * k);
        return premultiplied ? mcrf::Color(a, a, a, a) : mcrf::Color(255, 255, 255, a);
    };
    // Slides draw both snapshots whole.
    oldSprite.setColor(mcrf::Color::White);
    newSprite.setColor(mcrf::Color::White);

    switch (type) {
        case TransitionType::Fade:
            // Fade out old scene, fade in new scene
            oldSprite.setColor(fade(1.0f - easedProgress));
            newSprite.setColor(fade(easedProgress));
            // In place: a slide earlier on the same transition object moved them.
            oldSprite.setPosition(0, 0);
            newSprite.setPosition(0, 0);
            break;

        case TransitionType::SlideLeft:
            // Old scene slides out to left, new scene slides in from right
            oldSprite.setPosition(-w * easedProgress, 0);
            newSprite.setPosition(w * (1.0f - easedProgress), 0);
            break;

        case TransitionType::SlideRight:
            // Old scene slides out to right, new scene slides in from left
            oldSprite.setPosition(w * easedProgress, 0);
            newSprite.setPosition(-w * (1.0f - easedProgress), 0);
            break;

        case TransitionType::SlideUp:
            // Old scene slides up, new scene slides in from bottom
            oldSprite.setPosition(0, -h * easedProgress);
            newSprite.setPosition(0, h * (1.0f - easedProgress));
            break;

        case TransitionType::SlideDown:
            // Old scene slides down, new scene slides in from top
            oldSprite.setPosition(0, h * easedProgress);
            newSprite.setPosition(0, -h * (1.0f - easedProgress));
            break;

        default:
            return;
    }
    oldSprite.draw(ctx, oldTex, pipeline);
    newSprite.draw(ctx, newTex, pipeline);
}

float SceneTransition::easeInOut(float t) {
    // Smooth ease-in-out curve
    return t < 0.5f ? 2 * t * t : -1 + (4 - 2 * t) * t;
}
