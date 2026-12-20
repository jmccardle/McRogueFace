#include "SceneTransition.h"
#include <stdexcept>
#include <string>

// A render target the transition draws a scene into. Throws if it cannot be created (#755:
// an unchecked create() used to run the transition on a target that did not exist).
static void ensureTarget(std::unique_ptr<sf::RenderTexture>& rt, unsigned int w, unsigned int h,
                         const char* which) {
    if (rt) return;
    auto made = std::make_unique<sf::RenderTexture>();
    if (!made->create(w, h)) {
        throw std::runtime_error("scene transition: could not create the " + std::string(which) +
                                 " scene's " + std::to_string(w) + "x" + std::to_string(h) +
                                 " render target");
    }
    rt = std::move(made);
}

void SceneTransition::start(TransitionType t, const std::string& from, const std::string& to, float dur) {
    // The targets first: a failure leaves no transition started.
    ensureTarget(oldSceneTexture, width, height, "outgoing");
    ensureTarget(newSceneTexture, width, height, "incoming");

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
    sf::RenderTarget& target = ctx.legacyTarget();   // #755: migration hatch
    if (type == TransitionType::None) return;

    float progress = getProgress();
    float easedProgress = easeInOut(progress);

    float w = static_cast<float>(width);
    float h = static_cast<float>(height);

    // Update sprites with current textures
    oldSprite.setTexture(oldSceneTexture->getTexture());
    newSprite.setTexture(newSceneTexture->getTexture());

    switch (type) {
        case TransitionType::Fade:
            // Fade out old scene, fade in new scene
            oldSprite.setColor(mcrf::Color(255, 255, 255, 255 * (1.0f - easedProgress)));
            newSprite.setColor(mcrf::Color(255, 255, 255, 255 * easedProgress));
            target.draw(oldSprite);
            target.draw(newSprite);
            break;

        case TransitionType::SlideLeft:
            // Old scene slides out to left, new scene slides in from right
            oldSprite.setPosition(-w * easedProgress, 0);
            newSprite.setPosition(w * (1.0f - easedProgress), 0);
            target.draw(oldSprite);
            target.draw(newSprite);
            break;

        case TransitionType::SlideRight:
            // Old scene slides out to right, new scene slides in from left
            oldSprite.setPosition(w * easedProgress, 0);
            newSprite.setPosition(-w * (1.0f - easedProgress), 0);
            target.draw(oldSprite);
            target.draw(newSprite);
            break;

        case TransitionType::SlideUp:
            // Old scene slides up, new scene slides in from bottom
            oldSprite.setPosition(0, -h * easedProgress);
            newSprite.setPosition(0, h * (1.0f - easedProgress));
            target.draw(oldSprite);
            target.draw(newSprite);
            break;

        case TransitionType::SlideDown:
            // Old scene slides down, new scene slides in from top
            oldSprite.setPosition(0, h * easedProgress);
            newSprite.setPosition(0, -h * (1.0f - easedProgress));
            target.draw(oldSprite);
            target.draw(newSprite);
            break;

        default:
            break;
    }
}

float SceneTransition::easeInOut(float t) {
    // Smooth ease-in-out curve
    return t < 0.5f ? 2 * t * t : -1 + (4 - 2 * t) * t;
}
