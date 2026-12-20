// #730 (plan-730-native-console §2.5): see EditorPanel.h.
#include "Python.h"   // first: it sets the feature macros
#include "devtools/EditorPanel.h"
#include "devtools/DevTools.h"
#include "McRFPy_API.h"
#include "Theme.h"
#include "UIFrame.h"
#include "widgets/Icons.h"
#include "widgets/UIButton.h"
#include "widgets/UITextArea.h"
#include "widgets/WidgetCommon.h"
#include <algorithm>
#include <stdexcept>

namespace W = mcrf::widgets;
using mcrf::InputKind;
using mcrf::InputResult;

namespace mcrf {

namespace {

std::shared_ptr<UIButton> makeButton(char32_t cp, const std::string& tip)
{
    auto b = std::make_shared<UIButton>();
    b->icon = W::encode(std::u32string(1, cp));
    b->tooltip = tip;
    return b;
}

}  // namespace

EditorPanel::EditorPanel(DevTools& tools) : tools_(tools) {}

EditorPanel::~EditorPanel() = default;

std::shared_ptr<EditorPanel> EditorPanel::create(DevTools& tools, mcrf::Vector2f size)
{
    auto p = std::make_shared<EditorPanel>(tools);
    p->title = "Editor";
    p->build(p);
    p->self_editor_ = p;
    p->buildParts();
    p->setResizable(true);
    p->applyFont(tools.fontSize());
    p->resize(size.x, size.y);
    return p;
}

void EditorPanel::buildParts()
{
    std::weak_ptr<EditorPanel> weak = self_editor_;
    editor_ = UITextArea::create(UITextArea::Mode::Document, {320.f, 200.f});
    editor_->setSyntax("python");
    editor_->submit_hook = [weak](const std::string&) {
        if (auto p = weak.lock()) p->run();
        return false;   // the text stays
    };
    editor_->setErrorSink([](const std::string& msg) { DevTools::report("editor: " + msg); });
    UIFrame::addChild(content(), editor_);
    setFocusTarget(editor_);

    run_btn_ = makeButton(icons::run, "Run (Ctrl+Enter)");
    syntax_btn_ = makeButton(icons::syntax, "Python colours on/off");
    syntax_btn_->toggle = true;   // toggled: plain text
    clear_btn_ = makeButton(icons::clear, "Clear the text (Ctrl+Z undoes)");
    run_btn_->press_hook = [weak]() {
        if (auto p = weak.lock()) p->run();
    };
    syntax_btn_->toggle_hook = [weak](bool plain) {
        if (auto p = weak.lock()) p->setSyntaxOn(!plain);
    };
    clear_btn_->press_hook = [weak]() {
        if (auto p = weak.lock()) p->replaceText("");
    };
    setButtons({run_btn_, syntax_btn_, clear_btn_});
    DevTools* tools = &tools_;
    minimize_hook = [tools, this](bool on) {
        if (on) tools->releaseFocusIn(this);   // a collapsed title bar does not keep the keyboard
    };
    close_hook = [tools]() {
        tools->hideEditor();
        return true;
    };
}

std::vector<std::shared_ptr<UIDrawable>> EditorPanel::widgets() const
{
    return {editor_, run_btn_, syntax_btn_, clear_btn_};
}

void EditorPanel::resize(float w, float h)
{
    UIPanel::resize(w, h);
    auto c = content();
    if (!editor_ || !c) return;
    const mcrf::FloatRect r = c->localBounds();
    editor_->assignPosition({0.f, 0.f});
    editor_->resize(std::max(1.f, r.width), std::max(1.f, r.height));
}

void EditorPanel::applyFont(unsigned px)
{
    font_choice.size = px;
    if (editor_) {
        editor_->font_choice.size = px;
        editor_->fontChanged();
    }
    for (const auto& b : {run_btn_, syntax_btn_, clear_btn_}) {
        if (!b) continue;
        b->font_choice.size = px;
        b->fitSize();
    }
    const mcrf::Vector2f s = expandedSize();
    resize(s.x, s.y);
}

void EditorPanel::run()
{
    if (!editor_) return;
    tools_.runInConsole(editor_->text());
}

void EditorPanel::replaceText(const std::string& utf8)
{
    if (!editor_) return;
    try {
        editor_->selectAll();
        editor_->insert(utf8);   // one edit: primary+Z brings the old text back
    } catch (const std::exception& e) {
        DevTools::report(std::string("editor: ") + e.what());
    }
}

bool EditorPanel::syntaxOn() const
{
    return editor_ && !editor_->syntax().empty();
}

void EditorPanel::setSyntaxOn(bool on)
{
    if (!editor_) return;
    editor_->setSyntax(on ? "python" : "");
    if (syntax_btn_) syntax_btn_->toggled = !on;
    markDirty();
}

unsigned EditorPanel::inputInterest() const
{
    return UIPanel::inputInterest() | inputBit(InputKind::Text);
}

InputResult EditorPanel::onInput(const mcrf::InputEvent& ev)
{
    const InputResult r = UIPanel::onInput(ev);
    if (r != InputResult::Pass || McRFPy_API::exitPending()) return r;
    if (ev.kind == InputKind::Key) {
        if (ev.key == sf::Keyboard::Escape && ev.state == mcrf::KeyState::Pressed) tools_.releaseFocus();
        return InputResult::Consumed;   // D3
    }
    if (ev.kind == InputKind::Text) return InputResult::Consumed;
    return r;
}

}  // namespace mcrf
