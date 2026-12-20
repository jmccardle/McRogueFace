#include "SceneTransition.h"
#include <stdexcept>
#include <string>

// A render target the transition draws a scene into, made (or remade, when the game resolution
// changed) on the device. Throws if it cannot be created (#755: an unchecked create() used to
// run the transition on a target that did not exist).
static void ensureTarget(mcrf::render::Texture& rt, unsigned int w, unsigned int h, const char* which) {
    if (rt && rt.device().textureSize(rt.handle()) == mcrf::Vector2u(w, h)) return;
    mcrf::render::TextureDesc desc;
    desc.size = mcrf::Vector2u(w, h);
    desc.render_target = true;
    try {
        rt = mcrf::render::Texture::create(desc);
    } catch (const mcrf::render::DeviceError& e) {
        throw std::runtime_error("scene transition: could not create the " + std::string(which) +
                                 " scene's " + std::to_string(w) + "x" + std::to_string(h) +
                                 " render target: " + e.what());
    }
}

void SceneTransition::start(TransitionType t, const std::string& from, const std::string& to, float dur) {
    // The targets first: a failure leaves no transition started.
    ensureTarget(oldScene, width, height, "outgoing");
    ensureTarget(newScene, width, height, "incoming");

    type = t;
    fromScene = from;
    toScene = to;
    duration = dur;
    elapsed = 0.0f;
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

    switch (type) {
        case TransitionType::Fade:
            // Fade out old scene, fade in new scene
            oldSprite.setColor(mcrf::Color(255, 255, 255, 255 * (1.0f - easedProgress)));
            newSprite.setColor(mcrf::Color(255, 255, 255, 255 * easedProgress));
            // In place: a slide earlier on the same transition object moved them.
            oldSprite.setPosition(0, 0);
            newSprite.setPosition(0, 0);
            oldSprite.draw(ctx, oldTex);
            newSprite.draw(ctx, newTex);
            break;

        case TransitionType::SlideLeft:
            // Old scene slides out to left, new scene slides in from right
            oldSprite.setPosition(-w * easedProgress, 0);
            newSprite.setPosition(w * (1.0f - easedProgress), 0);
            oldSprite.draw(ctx, oldTex);
            newSprite.draw(ctx, newTex);
            break;

        case TransitionType::SlideRight:
            // Old scene slides out to right, new scene slides in from left
            oldSprite.setPosition(w * easedProgress, 0);
            newSprite.setPosition(-w * (1.0f - easedProgress), 0);
            oldSprite.draw(ctx, oldTex);
            newSprite.draw(ctx, newTex);
            break;

        case TransitionType::SlideUp:
            // Old scene slides up, new scene slides in from bottom
            oldSprite.setPosition(0, -h * easedProgress);
            newSprite.setPosition(0, h * (1.0f - easedProgress));
            oldSprite.draw(ctx, oldTex);
            newSprite.draw(ctx, newTex);
            break;

        case TransitionType::SlideDown:
            // Old scene slides down, new scene slides in from top
            oldSprite.setPosition(0, h * easedProgress);
            newSprite.setPosition(0, -h * (1.0f - easedProgress));
            oldSprite.draw(ctx, oldTex);
            newSprite.draw(ctx, newTex);
            break;

        default:
            break;
    }
}

float SceneTransition::easeInOut(float t) {
    // Smooth ease-in-out curve
    return t < 0.5f ? 2 * t * t : -1 + (4 - 2 * t) * t;
}
