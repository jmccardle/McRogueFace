// #730 (plan-730-native-console §2): see DevTools.h.
#include "Python.h"   // first: it sets the feature macros
#include "devtools/DevTools.h"
#include "devtools/ConsolePanel.h"
#include "devtools/PyExec.h"
#include "EngineOverlay.h"
#include "GameEngine.h"
#include "McRFPy_API.h"
#include "Theme.h"
#include "UIFrame.h"
#include "widgets/UITextArea.h"
#include "widgets/WidgetCommon.h"
#include <algorithm>
#include <cmath>
#include <iostream>

namespace W = mcrf::widgets;

namespace mcrf {

DevTools::DevTools(EngineOverlay& overlay) : overlay_(overlay) {}

DevTools::~DevTools() = default;

void DevTools::report(const std::string& what)
{
    std::cerr << "developer console: " << what << std::endl;
}

// ---- focus ------------------------------------------------------------------------------------

bool DevTools::focusWithin(const UIPanel* panel) const
{
    if (!panel) return false;
    auto f = overlay_.focus();
    return f && W::isWithin(*f, *panel);
}

bool DevTools::ownsFocus() const
{
    return focusWithin(console_.get());
}

void DevTools::releaseFocus()
{
    auto* game = McRFPy_API::game;
    if (!game || !ownsFocus()) return;
    overlay_.setFocus(game->windowInput(overlay_.id()), nullptr);
}

// ---- showing and hiding -------------------------------------------------------------------------

bool DevTools::consoleVisible() const
{
    return console_ && overlay_.contains(*console_);
}

bool DevTools::showConsole(bool focus)
{
    if (!console_) {
        const sf::FloatRect r = overlay_.root()->localBounds();   // window pixels (overlay D1)
        try {
            console_ = ConsolePanel::create(*this, {r.width, std::round(r.height * 0.4f)});
        } catch (const std::exception& e) {
            report(std::string("cannot open: ") + e.what());
            return false;
        }
        console_->position = {0.f, 0.f};
    }
    if (!consoleVisible()) {
        console_->visible = true;   // (a hidden console is out of the overlay; visible stays true)
        overlay_.add(console_);
        console_->drain();
    }
    if (focus && console_->input()) W::requestFocus(console_->input());
    updateTicking();
    return true;
}

void DevTools::hideConsole()
{
    if (!consoleVisible()) return;
    if (focusWithin(console_.get())) releaseFocus();
    overlay_.remove(console_);
    updateTicking();
}

void DevTools::toggleConsole()
{
    if (!consoleVisible()) {
        showConsole(true);
    } else if (!focusWithin(console_.get())) {
        if (console_->input()) W::requestFocus(console_->input());   // shown, unfocused: focus it
    } else {
        hideConsole();
    }
}

void DevTools::hideAll()
{
    hideConsole();
}

// ---- font ---------------------------------------------------------------------------------------

unsigned DevTools::effectiveFontSize() const
{
    return font_size_ ? font_size_ : theme()->font_size;
}

void DevTools::setFontSize(unsigned px)
{
    font_size_ = std::clamp(px, 8u, 32u);
    applyFont();
}

void DevTools::applyFont()
{
    if (console_) console_->applyFont(font_size_);
}

// ---- the clock ----------------------------------------------------------------------------------

void DevTools::updateTicking()
{
    if (consoleVisible()) startTicking();
    else stopTicking();
}

void DevTools::tick(int)
{
    // Output written since the last run (a background thread, a stream someone kept).
    if (console_ && !console_->channel()->empty()) console_->drain();
}

void DevTools::release()
{
    stopTicking();
    if (console_) overlay_.remove(console_);
    console_.reset();
}

}  // namespace mcrf
