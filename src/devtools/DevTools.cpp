// #730 (plan-730-native-console §2): see DevTools.h.
#include "Python.h"   // first: it sets the feature macros
#include "devtools/DevTools.h"
#include "devtools/ConsolePanel.h"
#include "devtools/EditorPanel.h"
#include "devtools/ExplorerPanel.h"
#include "devtools/PyExec.h"
#include "EngineOverlay.h"
#include "GameEngine.h"
#include "McRFPy_API.h"
#include "Theme.h"
#include "UIFrame.h"
#include "widgets/UITextArea.h"
#include "widgets/UITreeView.h"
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
    return focusWithin(console_.get()) || focusWithin(editor_.get()) || focusWithin(explorer_.get());
}

void DevTools::releaseFocus()
{
    auto* game = McRFPy_API::game;
    if (!game || !ownsFocus()) return;
    overlay_.setFocus(game->windowInput(overlay_.id()), nullptr);
}

void DevTools::releaseFocusIn(const UIPanel* panel)
{
    auto* game = McRFPy_API::game;
    if (!game || !focusWithin(panel)) return;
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
        const mcrf::FloatRect r = overlay_.root()->localBounds();   // window pixels (overlay D1)
        try {
            console_ = ConsolePanel::create(*this, {r.width, std::round(r.height * 0.4f)});
        } catch (const std::exception& e) {
            report(std::string("cannot open: ") + e.what());
            return false;
        }
        console_->position = {0.f, 0.f};
    }
    if (!consoleVisible()) {
        console_->assignVisible(true);   // (a hidden console is out of the overlay; visible stays true)
        overlay_.add(console_);
        console_->drain();
    }
    if (editor_open_ && !editorVisible() && buildEditor()) overlay_.add(editor_);   // row 60
    if (focus && console_->input()) W::requestFocus(console_->input());
    updateTicking();
    return true;
}

void DevTools::hideConsole()
{
    if (!consoleVisible()) return;
    if (editorVisible()) {   // hidden with the console, still open
        if (focusWithin(editor_.get())) releaseFocus();
        overlay_.remove(editor_);
    }
    if (focusWithin(console_.get())) releaseFocus();
    overlay_.remove(console_);
    updateTicking();
}

// ---- the editor -----------------------------------------------------------------------------------

bool DevTools::buildEditor()
{
    if (editor_) return true;
    const mcrf::FloatRect r = overlay_.root()->localBounds();
    try {
        editor_ = EditorPanel::create(*this, {std::round(r.width * 0.6f), std::round(r.height * 0.4f)});
    } catch (const std::exception& e) {
        report(std::string("cannot open the editor: ") + e.what());
        return false;
    }
    editor_->position = {std::round(r.width * 0.2f), std::round(r.height * 0.45f)};
    return true;
}

bool DevTools::editorVisible() const
{
    return editor_ && overlay_.contains(*editor_);
}

bool DevTools::showEditor(bool focus)
{
    if (!consoleVisible() && !showConsole(false)) return false;
    if (!buildEditor()) return false;
    editor_open_ = true;
    if (!editorVisible()) overlay_.add(editor_);
    if (focus && editor_->editor()) W::requestFocus(editor_->editor());
    syncEditorButton();
    return true;
}

void DevTools::hideEditor()
{
    editor_open_ = false;
    if (editorVisible()) {
        if (focusWithin(editor_.get())) releaseFocus();
        overlay_.remove(editor_);
    }
    syncEditorButton();
}

void DevTools::toggleEditor()
{
    if (editorVisible()) hideEditor();
    else showEditor(true);
}

void DevTools::syncEditorButton()
{
    if (console_) console_->setEditorToggled(editor_open_);
}

void DevTools::sendToEditor(const std::string& text)
{
    if (!showEditor(true)) return;
    editor_->replaceText(text);
}

void DevTools::runInConsole(const std::string& src)
{
    if (!consoleVisible() && !showConsole(false)) return;
    console_->runSource(src, "<editor>");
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
    hideConsole();   // the editor with it (still open: it comes back with the console)
    hideExplorer();
}

// ---- the explorer ---------------------------------------------------------------------------------

bool DevTools::explorerVisible() const
{
    return explorer_ && overlay_.contains(*explorer_);
}

bool DevTools::showExplorer(bool focus)
{
    if (!explorer_) {
        const mcrf::FloatRect r = overlay_.root()->localBounds();
        try {
            explorer_ = ExplorerPanel::create(*this, {350.f, std::round(r.height * 0.6f)});
        } catch (const std::exception& e) {
            report(std::string("cannot open the explorer: ") + e.what());
            return false;
        }
        explorer_->position = {std::max(0.f, r.width - 360.f), 10.f};
    }
    if (!explorerVisible()) {
        overlay_.add(explorer_);
        explorer_->refresh(false);   // on open (D6)
    }
    if (focus && explorer_->tree()) W::requestFocus(std::static_pointer_cast<UIDrawable>(explorer_->tree()));
    updateTicking();
    return true;
}

void DevTools::hideExplorer()
{
    if (!explorerVisible()) return;
    if (focusWithin(explorer_.get())) releaseFocus();
    overlay_.remove(explorer_);
    updateTicking();
}

void DevTools::toggleExplorer()
{
    if (!explorerVisible()) showExplorer(true);
    else if (!focusWithin(explorer_.get())) W::requestFocus(std::static_pointer_cast<UIDrawable>(explorer_->tree()));
    else hideExplorer();
}

void DevTools::consoleNote(const std::string& line)
{
    if (!consoleVisible() && !showConsole(false)) return;
    console_->note(line);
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
    if (editor_) editor_->applyFont(font_size_);
    if (explorer_) explorer_->applyFont(font_size_);
}

// ---- the clock ----------------------------------------------------------------------------------

void DevTools::updateTicking()
{
    if (consoleVisible() || explorerVisible()) startTicking();
    else stopTicking();
}

void DevTools::tick(int now_ms)
{
    // Output written since the last run (a background thread, a stream someone kept).
    if (console_ && !console_->channel()->empty()) console_->drain();
    if (explorerVisible()) explorer_->tick(now_ms);
}

void DevTools::release()
{
    stopTicking();
    if (explorer_) overlay_.remove(explorer_);
    if (editor_) overlay_.remove(editor_);
    if (console_) overlay_.remove(console_);
    explorer_.reset();
    editor_.reset();
    console_.reset();
}

}  // namespace mcrf
