// #730 (plan-730-native-console §2.6): see ExplorerPanel.h.
#include "Python.h"   // first: it sets the feature macros
#include "devtools/ExplorerPanel.h"
#include "devtools/DevTools.h"
#include "GameEngine.h"
#include "McRFPy_API.h"
#include "PyWrap.h"
#include "Theme.h"
#include "UIEntity.h"
#include "UIFrame.h"
#include "widgets/Icons.h"
#include "widgets/SceneTreeModel.h"
#include "widgets/UIButton.h"
#include "widgets/UITextArea.h"
#include "widgets/UITreeView.h"
#include "widgets/WidgetCommon.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace W = mcrf::widgets;
using mcrf::InputKind;
using mcrf::InputResult;

namespace mcrf {

namespace {

constexpr int kAutoRefreshMs = 500;   // D6: 2 Hz

std::shared_ptr<UIButton> makeButton(char32_t cp, const std::string& tip)
{
    auto b = std::make_shared<UIButton>();
    b->icon = W::encode(std::u32string(1, cp));
    b->tooltip = tip;
    return b;
}

// A repr's control characters as visible escapes (\x1b), since a document holds none but \t
// and \n: the text is shown as written, never with a substitute glyph.
std::string escapeControls(const std::string& s)
{
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        const bool c1 = c == 0xC2 && i + 1 < s.size() && static_cast<unsigned char>(s[i + 1]) >= 0x80 &&
                        static_cast<unsigned char>(s[i + 1]) <= 0x9F;
        if ((c < 0x20 && c != '\t' && c != '\n') || c == 0x7F || c1) {
            const unsigned v = c1 ? static_cast<unsigned char>(s[++i]) : c;
            char buf[8];
            std::snprintf(buf, sizeof buf, "\\x%02x", v);
            out += buf;
        } else {
            out += static_cast<char>(c);
        }
    }
    return out;
}

}  // namespace

ExplorerPanel::ExplorerPanel(DevTools& tools) : tools_(tools), model_(std::make_shared<SceneTreeModel>()) {}

ExplorerPanel::~ExplorerPanel() = default;

std::shared_ptr<ExplorerPanel> ExplorerPanel::create(DevTools& tools, sf::Vector2f size)
{
    auto p = std::make_shared<ExplorerPanel>(tools);
    p->title = "Explorer";
    p->build(p);
    p->self_explorer_ = p;
    p->buildParts();
    p->setResizable(true);
    p->applyFont(tools.fontSize());
    p->resize(size.x, size.y);
    return p;
}

void ExplorerPanel::buildParts()
{
    std::weak_ptr<ExplorerPanel> weak = self_explorer_;
    tree_ = UITreeView::create({200.f, 200.f}, model_);
    tree_->select_hook = [weak](TreeKey key) {
        if (auto p = weak.lock()) p->showDetail(key);
    };
    tree_->activate_hook = [weak](TreeKey key) {
        auto p = weak.lock();
        return p ? p->activate(key) : false;
    };
    tree_->check_hook = [weak](TreeKey key, bool checked) {
        if (auto p = weak.lock()) p->model_->setChecked(key, checked);
    };
    detail_ = UITextArea::create(UITextArea::Mode::Document, {200.f, 100.f});
    detail_->editable = false;
    detail_->setErrorSink([](const std::string& msg) { DevTools::report("explorer detail: " + msg); });
    UIFrame::addChild(content(), tree_);
    UIFrame::addChild(content(), detail_);
    setFocusTarget(tree_);

    refresh_btn_ = makeButton(icons::refresh, "Refresh the tree and the detail");
    auto_btn_ = makeButton(icons::checked, "Refresh automatically (2 per second)");
    auto_btn_->toggle = true;   // toggled: off
    auto_btn_->toggled_icon = W::encode(std::u32string(1, icons::unchecked));
    refresh_btn_->press_hook = [weak]() {
        if (auto p = weak.lock()) p->refresh(true);
    };
    auto_btn_->toggle_hook = [weak](bool off) {
        if (auto p = weak.lock()) p->setAutoRefresh(!off);
    };
    setButtons({refresh_btn_, auto_btn_});
    DevTools* tools = &tools_;
    minimize_hook = [tools, this](bool on) {
        if (on) tools->releaseFocusIn(this);   // a collapsed title bar does not keep the keyboard
    };
    close_hook = [tools]() {
        tools->hideExplorer();
        return true;
    };
}

std::vector<std::shared_ptr<UIDrawable>> ExplorerPanel::widgets() const
{
    return {tree_, detail_, refresh_btn_, auto_btn_};
}

void ExplorerPanel::resize(float w, float h)
{
    UIPanel::resize(w, h);
    auto c = content();
    if (!tree_ || !detail_ || !c) return;
    const sf::FloatRect r = c->localBounds();
    const float tree_h = std::round(r.height * 0.65f);
    tree_->assignPosition({0.f, 0.f});
    tree_->resize(std::max(1.f, r.width), std::max(1.f, tree_h));
    detail_->assignPosition({0.f, tree_h});
    detail_->resize(std::max(1.f, r.width), std::max(1.f, r.height - tree_h));
}

void ExplorerPanel::applyFont(unsigned px)
{
    font_choice.size = px;
    if (tree_) {
        tree_->font_choice.size = px;
        tree_->fontChanged();
    }
    if (detail_) {
        detail_->font_choice.size = px;
        detail_->fontChanged();
    }
    for (const auto& b : {refresh_btn_, auto_btn_}) {
        if (!b) continue;
        b->font_choice.size = px;
        b->fitSize();
    }
    const sf::Vector2f s = expandedSize();
    resize(s.x, s.y);
}

void ExplorerPanel::updateTitle()
{
    const size_t n = last_scene_count_;
    title = "Explorer: " + std::to_string(n) + (n == 1 ? " scene" : " scenes");
    markDirty();
}

void ExplorerPanel::refresh(bool describe)
{
    model_->refresh();
    auto* game = McRFPy_API::game;
    last_scene_ = game ? game->scene : std::string();
    last_scene_count_ = game ? game->getSceneNames().size() : 0;
    if (!scenes_expanded_ && last_scene_count_ > 0) {
        std::vector<TreeKey> scenes;
        model_->children(0, scenes);
        for (TreeKey k : scenes) tree_->expand(k);
        scenes_expanded_ = true;
    }
    tree_->sync();
    updateTitle();
    if (describe) showDetail(tree_->selected());
}

void ExplorerPanel::tick(int now_ms)
{
    auto* game = McRFPy_API::game;
    if (!game) return;
    const bool scenes_moved = game->scene != last_scene_ || game->getSceneNames().size() != last_scene_count_;
    const bool due = auto_refresh_ && (last_refresh_ms_ < 0 || now_ms - last_refresh_ms_ >= kAutoRefreshMs);
    if (scenes_moved || due) {
        refresh(false);
        last_refresh_ms_ = now_ms;
    }
}

void ExplorerPanel::setAutoRefresh(bool on)
{
    auto_refresh_ = on;
    if (auto_btn_) auto_btn_->toggled = !on;
    markDirty();
}

void ExplorerPanel::showDetail(TreeKey key)
{
    if (!detail_) return;
    std::string text = key ? model_->describe(key) : std::string();   // may run a user __repr__
    try {
        detail_->setText(escapeControls(text));
    } catch (const std::exception& e) {
        DevTools::report(std::string("explorer detail: ") + e.what());
    }
}

bool ExplorerPanel::activate(TreeKey key)
{
    const std::string scene = model_->sceneName(key);
    if (!scene.empty()) {
        if (auto* game = McRFPy_API::game) game->changeScene(scene);   // immediate (row 98)
        refresh(false);
        return true;
    }
    // D7: bind the object in __main__ as _x (its wrapper made and pinned on purpose).
    PyRef obj;
    if (auto d = model_->drawableAt(key)) obj = PyRef(mcrf::to_python(d));
    else if (auto e = model_->entityAt(key)) obj = PyRef(mcrf::to_python(e));
    else return false;
    if (!obj) {
        print_console_exception();
        return true;
    }
    PyRef main_mod(PyImport_AddModuleRef("__main__"));
    if (!main_mod || PyObject_SetAttrString(main_mod.get(), "_x", obj.get()) < 0) {
        print_console_exception();
        return true;
    }
    tools_.consoleNote("_x = " + model_->describe(key));
    refresh(false);   // the row is Python-backed now
    return true;
}

unsigned ExplorerPanel::inputInterest() const
{
    return UIPanel::inputInterest() | inputBit(InputKind::Text);
}

InputResult ExplorerPanel::onInput(const mcrf::InputEvent& ev)
{
    const InputResult r = UIPanel::onInput(ev);
    if (r != InputResult::Pass || McRFPy_API::exitPending()) return r;
    if (ev.kind == InputKind::Key) {
        if (ev.key == sf::Keyboard::Escape && ev.state == mcrf::KeyState::Pressed) tools_.releaseFocus();
        return InputResult::Consumed;   // D3: WASD in the explorer does not move the player
    }
    if (ev.kind == InputKind::Text) return InputResult::Consumed;
    return r;
}

}  // namespace mcrf
