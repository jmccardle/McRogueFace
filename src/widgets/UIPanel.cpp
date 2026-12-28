#include "widgets/UIPanel.h"
#include "EngineOverlay.h"
#include "GameEngine.h"
#include "McRFPy_API.h"
#include "McRFPy_Doc.h"
#include "PyFont.h"
#include "PyGridData.h"
#include "PySceneObject.h"
#include "PyWrap.h"
#include "Scene.h"
#include "Theme.h"
#include "UICollection.h"
#include "UIFrame.h"
#include "UIGridView.h"
#include "render/text/Font.h"
#include "widgets/Icons.h"
#include "widgets/UIButton.h"
#include <algorithm>
#include <climits>
#include <cmath>
#include <sstream>
#include <stdexcept>

using mcrf::InputKind;
using mcrf::InputResult;
using mcrf::PyRef;
namespace W = mcrf::widgets;

UIPanel::UIPanel() : parts_(std::make_shared<std::vector<std::shared_ptr<UIDrawable>>>()) {}

UIPanel::~UIPanel()
{
    UIDrawable::releaseChildPins(parts_);   // #373: the parts' wrappers (panel.content) are pinned
}

std::shared_ptr<UIPanel> UIPanel::create(mcrf::Vector2f size, const std::string& title)
{
    auto p = std::make_shared<UIPanel>();
    p->expanded_ = size;
    p->title = title;
    p->build(p);
    return p;
}

void UIPanel::build(const std::shared_ptr<UIPanel>& self)
{
    if (!self_.expired() || !parts_->empty() || !parked_.empty()) throw std::logic_error("Panel: already built");
    if (self.get() != this) throw std::logic_error("Panel::build: `self` is another panel");
    self_ = self;
    auto content = std::make_shared<UIFrame>();
    content->box.setFillColor(mcrf::Color::Transparent);   // the panel's own background shows
    content->box.setOutlineThickness(0.f);
    content->clip_children = true;
    auto min_btn = std::make_shared<UIButton>();
    min_btn->icon = W::encode(std::u32string(1, mcrf::icons::minimize));
    min_btn->toggled_icon = W::encode(std::u32string(1, mcrf::icons::restore));
    min_btn->toggle = true;
    auto close_btn = std::make_shared<UIButton>();
    close_btn->icon = W::encode(std::u32string(1, mcrf::icons::close));
    std::weak_ptr<UIPanel> weak = self;
    min_btn->toggle_hook = [weak](bool on) {
        if (auto p = weak.lock()) p->setMinimized(on);
    };
    close_btn->press_hook = [weak]() {
        if (auto p = weak.lock()) p->close();
    };
    content_ = content;
    min_btn_ = min_btn;
    close_btn_ = close_btn;
    // The owners until rebuildParts() hands them to parts_ / parked_ below.
    parked_ = {min_btn, close_btn};
    parts_->push_back(content);
    for (const std::shared_ptr<UIDrawable>& part :
         {std::static_pointer_cast<UIDrawable>(content), std::static_pointer_cast<UIDrawable>(min_btn),
          std::static_pointer_cast<UIDrawable>(close_btn)}) {
        // A fresh part cannot be an ancestor of the panel; checked as every parent link is (#442).
        if (!UIDrawable::canAdopt(self, part.get())) {
            PyErr_Clear();
            throw std::logic_error("Panel: a part cannot be its own ancestor");
        }
        part->setParent(self);
    }
    rebuildParts();
    layout();
}

const mcrf::Theme& UIPanel::theme() const
{
    return mcrf::themeOf(own_theme);
}

// ---- geometry ---------------------------------------------------------------------------------

float UIPanel::titleHeight()
{
    const mcrf::Theme& t = theme();
    auto font = W::effectiveFont(font_choice, t);
    const unsigned size = W::effectiveFontSize(font_choice, t);
    const float line = font ? font->font->lineSpacing(size) : static_cast<float>(size);
    return std::ceil(line + 2.f * t.padding);
}

mcrf::FloatRect UIPanel::localBounds() const
{
    return {0.f, 0.f, expanded_.x, minimized_ ? std::min(title_h_, expanded_.y) : expanded_.y};
}

mcrf::FloatRect UIPanel::layoutBounds() const
{
    const mcrf::FloatRect l = localBounds();
    return {position.x, position.y, l.width, l.height};
}

void UIPanel::resize(float w, float h)
{
    const mcrf::Vector2f old = expanded_;
    expanded_ = {std::max(0.f, w), std::max(0.f, h)};
    layout();
    if (expanded_ != old && !quiet_resize_ && !McRFPy_API::exitPending()) sizeChanged();
}

void UIPanel::sizeChanged()
{
    // A Python subclass's on_resize method counts, and an instance's attribute wins over it
    // (the input rule, docs/input.md): read through the wrapper. Otherwise the property.
    PyRef cb;
    PyRef self{is_python_subclass && mcrf::python_alive() ? mcrf::live_wrapper(serial_number) : nullptr};
    if (self) {
        cb = PyRef(PyObject_GetAttrString(self.get(), "on_resize"));
        if (!cb) {
            mcrf::print_callback_error("Panel on_resize");
            return;
        }
    } else if (on_resize && !on_resize->isNone()) {
        cb = PyRef(Py_NewRef(on_resize->borrow()));
    }
    if (cb && cb.get() != Py_None) {
        PyRef size(PyObject_CallFunction((PyObject*)&mcrfpydef::PyVectorType, "ff", expanded_.x, expanded_.y));
        if (!size) {
            mcrf::print_callback_error("Panel on_resize");
            return;
        }
        W::callIgnoringResult(cb.get(), {size.get()}, "Panel on_resize");
    } else if (resize_hook) {
        resize_hook(expanded_);
    }
}

// ---- re-fit (#749) -----------------------------------------------------------------------------

bool UIPanel::onOverlay() const
{
    auto* game = McRFPy_API::game;
    if (!game) return false;
    auto* w = game->windowWithOverlayContent(*this);
    return w && getParent() == w->overlay.root();
}

bool UIPanel::containerSize(mcrf::Vector2f& out) const
{
    // The box alignment uses (UIDrawable::applyAlignment): the parent's layout box, in its own
    // unrotated local space, or the game resolution for a scene's own child.
    if (auto p = getParent()) {
        const mcrf::FloatRect b = p->layoutBounds();
        out = {b.width, b.height};
        return true;
    }
    if (!parent_scene.expired()) {
        auto* game = McRFPy_API::game;
        if (!game) return false;
        const mcrf::Vector2u r = game->getGameResolution();
        out = {static_cast<float>(r.x), static_cast<float>(r.y)};
        return true;
    }
    return false;
}

void UIPanel::containerResized()
{
    if (keep_inside_ || onOverlay()) refit();
}

void UIPanel::setKeepInside(bool on)
{
    keep_inside_ = on;
    if (on) refit();
}

void UIPanel::refit()
{
    mcrf::Vector2f c;
    if (!containerSize(c)) return;
    // The size it will have: shrunk to the container if larger, never below the minimum and
    // never grown (a panel already smaller than its minimum keeps its size).
    const mcrf::Vector2f lo = minimumSize();
    mcrf::Vector2f size = expanded_;
    if (size.x > c.x) size.x = std::min(size.x, std::max(c.x, lo.x));
    if (size.y > c.y) size.y = std::min(size.y, std::max(c.y, lo.y));
    // Move first: the drawn box (the title bar while minimized) at that size, placed by
    // `position` and the origin (anchorShift), goes inside; the top-left wins when it cannot.
    const mcrf::Vector2f drawn{size.x, minimized_ ? std::min(title_h_, size.y) : size.y};
    const mcrf::Vector2f shift = anchorShift();
    const mcrf::Vector2f left = position + shift;
    const mcrf::Vector2f to{std::max(0.f, std::min(left.x, c.x - drawn.x)),
                            std::max(0.f, std::min(left.y, c.y - drawn.y))};
    if (to != left) assignPosition(to - shift);
    if (size != expanded_) resize(size.x, size.y);   // virtual: a subclass lays out; on_resize
}

std::vector<std::shared_ptr<UIButton>> UIPanel::buttons() const
{
    std::vector<std::shared_ptr<UIButton>> out;
    out.reserve(buttons_.size());
    for (const auto& w : buttons_)
        if (auto b = w.lock()) out.push_back(std::move(b));
    return out;
}

void UIPanel::rebuildParts()
{
    // Strong for the rebuild, then each part has one owner again: parts_ or parked_.
    const auto content = content_.lock();
    const auto buttons = this->buttons();
    const auto min_btn = min_btn_.lock(), close_btn = close_btn_.lock();
    parts_->clear();
    parked_.clear();
    if (content) parts_->push_back(content);
    for (const auto& b : buttons) parts_->push_back(b);
    if (min_btn) {
        if (minimizable_) parts_->push_back(min_btn);
        else parked_.push_back(min_btn);
    }
    if (close_btn) {
        if (closable_) parts_->push_back(close_btn);
        else parked_.push_back(close_btn);
    }
    if (grip_ && resizable_) parts_->push_back(grip_);   // last: above the content
}

void UIPanel::layout()
{
    const mcrf::Theme& t = theme();
    title_h_ = titleHeight();
    laid_gen_ = t.generation;
    // Title-bar buttons from the right: close, minimize, then the caller's (last first). Each
    // keeps its fitted size (the theme's font, as the title), centred on the bar.
    float x = expanded_.x;
    auto place = [&](UIButton& b) {
        b.own_theme = own_theme;
        b.font_choice = font_choice;
        b.fitSize();
        const mcrf::FloatRect r = b.layoutBounds();
        x -= r.width;
        b.assignPosition({x, std::round((title_h_ - r.height) / 2.f)});
    };
    if (auto b = close_btn_.lock(); b && closable_) place(*b);
    if (auto b = min_btn_.lock(); b && minimizable_) place(*b);
    const auto buttons = this->buttons();
    for (auto it = buttons.rbegin(); it != buttons.rend(); ++it) {
        const mcrf::FloatRect r = (*it)->layoutBounds();
        x -= r.width;
        (*it)->assignPosition({x, std::round((title_h_ - r.height) / 2.f)});
    }
    if (auto content = content_.lock()) {
        content->assignPosition({0.f, title_h_});
        content->resize(expanded_.x, std::max(0.f, expanded_.y - title_h_));
    }
    if (grip_) {
        grip_->side = std::max(8.f, std::round(title_h_ * 0.6f));
        grip_->assignPosition({expanded_.x - grip_->side, expanded_.y - grip_->side});
        grip_->assignVisible(resizable_ && !minimized_);
    }
    markDirty();
    if (auto* game = McRFPy_API::game) {
        auto& overlay = game->overlay();
        if (overlay.contains(*this)) overlay.markHoverDirty();
    }
}

bool UIPanel::inTitleBar(mcrf::Vector2f local)
{
    return local.x >= 0.f && local.x < expanded_.x && local.y >= 0.f && local.y < title_h_;
}

bool UIPanel::focusWithin() const
{
    return W::focusWithin(*this);
}

// ---- drawing ----------------------------------------------------------------------------------

namespace {

// The title, shortened with an ellipsis to fit `width` pixels.
void fitTitle(mcrf::render::text::TextLayout& t, const std::string& utf8, float width)
{
    std::u32string s = W::decode(utf8);
    t.setString(utf8);   // #477: UTF-8
    if (t.localBounds().width <= width || s.empty()) return;
    while (!s.empty()) {
        s.pop_back();
        std::u32string shown = s + U"\u2026";
        t.setString(W::encode(shown));
        if (t.localBounds().width <= width) return;
    }
    t.setString("");
}

}  // namespace

void UIPanel::render(mcrf::Vector2f offset, mcrf::render::RenderContext& ctx)
{
    if (!visible) return;
    const mcrf::Theme& t = theme();
    if (t.generation != laid_gen_) layout();
    const bool focused = focusWithin();
    const mcrf::FloatRect drawn = localBounds();
    const mcrf::Vector2f at = offset + position;
    // Body, then the title bar over it.
    box_.setOutlineThickness(0.f);
    box_.setPosition(at);
    box_.setSize({drawn.width, drawn.height});
    box_.setFillColor(W::faded(t.panel_bg, opacity));
    box_.draw(ctx);
    box_.setSize({drawn.width, std::min(title_h_, drawn.height)});
    box_.setFillColor(W::faded(focused ? t.title_bg_focused : t.title_bg, opacity));
    box_.draw(ctx);
    // The title, left of the buttons.
    if (!title.empty()) {
        if (auto font = W::effectiveFont(font_choice, t)) {
            title_text_.setFont(font->font);
            title_text_.setCharacterSize(W::effectiveFontSize(font_choice, t));
            title_text_.setFillColor(W::faded(focused ? t.title_text_focused : t.title_text, opacity));
            float right = expanded_.x;
            const auto content = content_.lock();
            for (const auto& part : *parts_)
                if (part != content && part->visible) right = std::min(right, part->position.x);
            fitTitle(title_text_, title, std::max(0.f, right - 2.f * t.padding));
            const float line = font->font->lineSpacing(title_text_.characterSize());
            title_text_.draw(ctx, mcrf::render::geom::placement(
                {std::round(at.x + t.padding), std::round(at.y + (title_h_ - line) / 2.f)}));
        }
    }
    const auto parts = *parts_;   // a part's render may not change the list; nothing depends on it
    for (const auto& part : parts)
        if (part && part->visible) part->render(at, ctx);
    // The outline, inside the box (bounds stay the size).
    box_.setSize({drawn.width, drawn.height});
    box_.setFillColor(mcrf::Color::Transparent);
    box_.setOutlineColor(W::faded(focused ? t.panel_outline_focused : t.panel_outline, opacity));
    box_.setOutlineThickness(-t.outline_thickness);
    box_.draw(ctx);
}

// ---- state ------------------------------------------------------------------------------------

void UIPanel::setClosable(bool on)
{
    if (on == closable_) return;
    closable_ = on;
    rebuildParts();
    layout();
}

void UIPanel::setMinimizable(bool on)
{
    if (on == minimizable_) return;
    minimizable_ = on;
    rebuildParts();
    layout();
}

void UIPanel::setResizable(bool on)
{
    if (on == resizable_) return;
    auto self = self_.lock();
    if (!self) throw std::logic_error("Panel: not built");
    if (on && !grip_) {
        auto grip = std::make_shared<mcrf::PanelGrip>(self);
        if (!UIDrawable::canAdopt(self, grip.get())) {   // a fresh part (#442)
            PyErr_Clear();
            throw std::logic_error("Panel: the grip cannot be its own ancestor");
        }
        grip->setParent(self);
        grip_ = grip;
    }
    resizable_ = on;
    rebuildParts();
    layout();
}

mcrf::Vector2f UIPanel::minimumSize()
{
    const float th = titleHeight();
    float buttons_w = 0.f;   // the title-bar buttons stay on the bar
    const auto content = content_.lock();
    for (const auto& part : *parts_)
        if (part && part != content && part != grip_ && part->visible) buttons_w += part->layoutBounds().width;
    return {std::max(3.f * th, buttons_w + th), 2.f * th};   // the title bar and one row
}

void UIPanel::userResize(mcrf::Vector2f size)
{
    const mcrf::Vector2f lo = minimumSize();
    mcrf::Vector2f c;
    if ((keep_inside_ || onOverlay()) && containerSize(c)) {   // not past the container's edge
        const mcrf::Vector2f left = position + anchorShift();
        size.x = std::min(size.x, c.x - left.x);
        size.y = std::min(size.y, c.y - left.y);
    }
    size.x = std::round(std::max(size.x, lo.x));
    size.y = std::round(std::max(size.y, lo.y));
    if (size == expanded_) return;
    resize(size.x, size.y);   // virtual: a subclass lays out its content
}

void UIPanel::setMinimized(bool on, bool notify)
{
    if (on == minimized_) return;
    minimized_ = on;
    if (auto b = min_btn_.lock()) b->toggled = on;
    const auto content = content_.lock();
    const auto buttons = this->buttons();
    if (on) {
        if (content) {
            content_was_visible_ = content->visible;
            content->assignVisible(false);
        }
        buttons_were_visible_.clear();
        for (const auto& b : buttons) {
            buttons_were_visible_.push_back(b->visible);
            b->assignVisible(false);
        }
    } else {
        if (content) content->assignVisible(content_was_visible_);
        for (size_t i = 0; i < buttons.size() && i < buttons_were_visible_.size(); ++i)
            buttons[i]->assignVisible(buttons_were_visible_[i]);
        buttons_were_visible_.clear();
    }
    layout();
    auto self = self_.lock();
    if (self) {
        auto focus = W::rootFocus(*this);
        if (on && focus && focus != self && W::isWithin(*focus, *this)) {
            // A hidden descendant cannot keep the focus: the panel takes it.
            W::requestFocus(self);
        } else if (!on && focus == self) {
            auto target = focusTarget();
            if (target && target != self && W::isWithin(*target, *this)) W::requestFocus(target);
        }
    }
    if (!notify || McRFPy_API::exitPending()) return;
    minimizeChanged();
}

void UIPanel::minimizeChanged()
{
    if (on_minimize && !on_minimize->isNone()) {
        W::callIgnoringResult(on_minimize->borrow(), {minimized_ ? Py_True : Py_False},
                              "Panel on_minimize");
    } else if (minimize_hook) {
        minimize_hook(minimized_);
    }
}

void UIPanel::close()
{
    bool handled = false;
    if (on_close && !on_close->isNone()) {
        PyRef cb(Py_NewRef(on_close->borrow()));   // the callback may replace itself
        PyRef r(PyObject_CallNoArgs(cb.get()));
        if (!r) {
            mcrf::print_callback_error("Panel on_close");
            handled = true;   // a raise counts as handled: the panel stays (the one return rule)
        } else {
            const int truth = PyObject_IsTrue(r.get());
            if (truth < 0) {
                mcrf::print_callback_error("Panel on_close");
                handled = true;
            } else {
                handled = truth == 1;
            }
        }
    } else if (close_hook) {
        handled = close_hook();
    }
    if (handled || McRFPy_API::exitPending()) return;
    assignVisible(false);
    if (auto* game = McRFPy_API::game) {
        auto& overlay = game->overlay();
        if (overlay.contains(*this)) overlay.markHoverDirty();
    }
}

void UIPanel::raise()
{
    std::shared_ptr<std::vector<std::shared_ptr<UIDrawable>>> sibs;
    if (auto sc = parent_scene.lock()) sibs = sc->ui_elements;
    else if (auto p = getParent()) sibs = p->inputChildren();
    if (!sibs) return;
    int top = INT_MIN;
    bool any = false;
    for (const auto& s : *sibs) {
        if (!s || s.get() == this) continue;
        top = std::max(top, s->z_index);
        any = true;
    }
    if (!any || top < z_index || top == INT_MAX) return;
    assignZIndex(top + 1);
}

void UIPanel::setButtons(const std::vector<std::shared_ptr<UIButton>>& buttons)
{
    auto self = self_.lock();
    if (!self) throw std::logic_error("Panel: not built");
    // The old ones that are not kept leave (releaseChild drops them from buttons_).
    const auto old = this->buttons();
    for (const auto& o : old)
        if (std::find(buttons.begin(), buttons.end(), o) == buttons.end()) o->removeFromParent();
    const auto kept = this->buttons();
    for (const auto& b : buttons) {
        if (b->getParent().get() == this && std::find(kept.begin(), kept.end(), b) != kept.end()) continue;
        if (!UIDrawable::canAdopt(self, b.get())) {   // #442 (callers check first; a Button has no children)
            PyErr_Clear();
            throw std::logic_error("Panel: a button cannot contain the panel");
        }
        b->removeFromParent();
        b->setParent(self);
    }
    buttons_.assign(buttons.begin(), buttons.end());
    if (minimized_) {
        buttons_were_visible_.clear();
        for (const auto& b : buttons) {
            buttons_were_visible_.push_back(b->visible);
            b->assignVisible(false);
        }
    }
    rebuildParts();
    layout();
}

void UIPanel::releaseChild(UIDrawable* child)
{
    // The caller of removeFromParent() holds `child`, so it outlives the rebuild below.
    if (auto content = content_.lock(); content && child == content.get()) {
        if (minimized_) content->assignVisible(content_was_visible_);
        content_.reset();
    }
    for (size_t i = 0; i < buttons_.size(); ++i) {
        auto b = buttons_[i].lock();
        if (b.get() != child) continue;
        if (minimized_ && i < buttons_were_visible_.size()) {
            b->assignVisible(buttons_were_visible_[i]);
            buttons_were_visible_.erase(buttons_were_visible_.begin() + static_cast<long>(i));
        }
        buttons_.erase(buttons_.begin() + static_cast<long>(i));
        break;
    }
    rebuildParts();
    layout();
}

bool UIPanel::partVisible(const UIDrawable& part) const
{
    if (minimized_) {
        if (content_.lock().get() == &part) return content_was_visible_;
        const auto bs = buttons();
        for (size_t i = 0; i < bs.size() && i < buttons_were_visible_.size(); ++i)
            if (bs[i].get() == &part) return buttons_were_visible_[i];
    }
    return part.visible;
}

void UIPanel::setPartVisible(UIDrawable& part, bool on)
{
    if (minimized_) {
        if (content_.lock().get() == &part) {
            content_was_visible_ = on;
            return;
        }
        const auto bs = buttons();
        for (size_t i = 0; i < bs.size() && i < buttons_were_visible_.size(); ++i)
            if (bs[i].get() == &part) {
                buttons_were_visible_[i] = on;
                return;
            }
    }
    if (part.visible == on) return;
    part.assignVisible(on);
    layout();   // the title's width depends on which buttons are shown
}

void UIPanel::clampToOverlay(mcrf::WindowId window)
{
    auto* game = McRFPy_API::game;
    if (!game) return;
    auto& overlay = game->overlay(window);
    if (getParent() != overlay.root()) return;
    const mcrf::FloatRect r = overlay.root()->localBounds();
    const float keep = std::min(64.f, expanded_.x);   // this much of the bar stays on screen
    mcrf::Vector2f p = position;
    p.x = std::clamp(p.x, keep - expanded_.x, std::max(keep - expanded_.x, r.width - keep));
    p.y = std::clamp(p.y, 0.f, std::max(0.f, r.height - title_h_));
    if (p != position) assignPosition(p);
}

// ---- input ------------------------------------------------------------------------------------

void UIPanel::pressWithin(const mcrf::InputEvent& ev)
{
    // Any left press inside the panel raises it, including one a child consumes (a TextArea in
    // the content, a title-bar button): the child still gets the press.
    if (ev.button == mcrf::MouseButton::Left && raise_on_press) raise();
}

unsigned UIPanel::inputInterest() const
{
    using mcrf::inputBit;
    // Clicks (the title bar, the body), keys (so a press focuses it; keys its target passes
    // bubble here), focus (the redirect), motion (the captured drag).
    return drawableInterest(pythonHandlers()) | inputBit(InputKind::MouseButton) |
           inputBit(InputKind::MouseMove) | inputBit(InputKind::Key) | inputBit(InputKind::FocusIn) |
           inputBit(InputKind::FocusOut);
}

InputResult UIPanel::onInput(const mcrf::InputEvent& ev)
{
    switch (ev.kind) {
        case InputKind::FocusIn: {
            const InputResult py = pythonInput(ev);
            if (McRFPy_API::exitPending() || minimized_) return py;
            auto target = focusTarget();
            if (target && target.get() != this && W::isWithin(*target, *this)) W::requestFocus(target);
            return py;
        }
        case InputKind::MouseButton: {
            const InputResult py = pythonInput(ev);
            const bool press = ev.state == mcrf::KeyState::Pressed;
            if (ev.button == mcrf::MouseButton::Left) {
                if (press) {
                    // (pressWithin() has raised the panel already, whoever takes the press.)
                    if (py != InputResult::Pass || McRFPy_API::exitPending()) return py;   // on_click took it
                    // The title bar always drags; the body too when the panel is draggable.
                    if (ev.located && (inTitleBar(ev.local) || draggable_)) {
                        dragging_ = true;
                        drag_grab_ = ev.local;
                    }
                    return InputResult::Consumed;   // the window takes the press (and captures)
                }
                if (dragging_) {
                    dragging_ = false;
                    return py == InputResult::Pass ? InputResult::Consumed : py;
                }
                return py;
            }
            if (ev.button == mcrf::MouseButton::Right) {
                if (press) {
                    if (py != InputResult::Pass || McRFPy_API::exitPending()) return py;
                    if (!inTitleBar(ev.local)) return InputResult::Pass;   // right clicks on the body pass
                    right_pressed_ = true;
                    return InputResult::Consumed;
                }
                if (!right_pressed_) return py;
                right_pressed_ = false;
                // The toggle happens on the release over the title bar (the conventional click).
                if (ev.over && ev.located && inTitleBar(ev.local) && py == InputResult::Pass &&
                    !McRFPy_API::exitPending())
                    setMinimized(!minimized_);
                return InputResult::Consumed;
            }
            return py;
        }
        case InputKind::MouseMove: {
            const InputResult py = pythonInput(ev);
            if (dragging_ && ev.located && !McRFPy_API::exitPending()) {
                dragInput(ev, py);
                if (keep_inside_) refit();   // #749: a keep_inside panel stays wholly inside
                else clampToOverlay(ev.window);
            }
            return py;
        }
        default:
            return pythonInput(ev);
    }
}

// ---- the resize grip ----------------------------------------------------------------------------

namespace mcrf {

unsigned PanelGrip::inputInterest() const
{
    return inputBit(InputKind::MouseButton) | inputBit(InputKind::MouseMove);
}

InputResult PanelGrip::onInput(const mcrf::InputEvent& ev)
{
    auto panel = panel_.lock();
    if (!panel) return InputResult::Pass;
    if (ev.kind == InputKind::MouseButton && ev.button == mcrf::MouseButton::Left) {
        if (ev.state == mcrf::KeyState::Pressed) {
            if (!ev.located || panel->minimized()) return InputResult::Pass;
            resizing_ = true;
            grab_ = panel->expandedSize() - (position + ev.local);
            return InputResult::Consumed;   // captured: the drag follows the pointer anywhere
        }
        if (resizing_) {
            resizing_ = false;
            return InputResult::Consumed;
        }
        return InputResult::Pass;
    }
    if (ev.kind == InputKind::MouseMove && resizing_ && ev.located) {
        panel->userResize(position + ev.local + grab_);   // panel-local: the top-left stays put
        return InputResult::Consumed;
    }
    return InputResult::Pass;
}

void PanelGrip::render(mcrf::Vector2f offset, mcrf::render::RenderContext& ctx)
{
    auto panel = panel_.lock();
    if (!visible || !panel) return;
    const Theme& t = panel->theme();
    auto font = W::effectiveFont(panel->font_choice, t);
    if (!font) return;
    glyph_.setFont(font->font);
    glyph_.setCharacterSize(static_cast<unsigned>(std::max(8.f, side)));
    glyph_.setString(W::encode(std::u32string(1, icons::resize_grip)));   // #477: UTF-8
    glyph_.setFillColor(W::faded(resizing_ ? t.title_text_focused : t.text_muted, panel->opacity));
    const mcrf::FloatRect b = glyph_.localBounds();
    const mcrf::Vector2f at = offset + position;
    glyph_.draw(ctx, mcrf::render::geom::placement(
        {std::round(at.x + side - b.left - b.width), std::round(at.y + side - b.top - b.height)}));
}

}  // namespace mcrf

int UIPanel::traverseOwned(visitproc visit, void* arg)
{
    MCRF_VISIT(UIDrawable::traverseOwned(visit, arg));
    MCRF_VISIT(mcrf::visit_callable(on_close, visit, arg));
    MCRF_VISIT(mcrf::visit_callable(on_minimize, visit, arg));
    MCRF_VISIT(mcrf::visit_callable(on_resize, visit, arg));
    return traverseChildren(parts_, this, nullptr, visit, arg);
}

void UIPanel::clearOwned()
{
    UIDrawable::clearOwned();
    on_close.reset();
    on_minimize.reset();
    on_resize.reset();
    clearChildren(parts_, this, nullptr);
}

// =============================================================================================
// Python API
// =============================================================================================

namespace {

UIPanel* panel_of(PyObject* self)
{
    auto* o = reinterpret_cast<PyUIPanelObject*>(self);
    if (!o->data) {
        PyErr_SetString(PyExc_RuntimeError, "Panel is not initialized");
        return nullptr;
    }
    return o->data.get();
}

std::shared_ptr<UIPanel> panel_shared(PyObject* self)
{
    return reinterpret_cast<PyUIPanelObject*>(self)->data;
}

PyObject* get_title(PyObject* self, void*)
{
    auto* p = panel_of(self);
    return p ? W::pyStr(p->title) : nullptr;
}

int set_title(PyObject* self, PyObject* value, void*)
{
    auto* p = panel_of(self);
    if (!p || W::refuseDelete(value, "title") || !W::pyLabel(value, p->title, "title")) return -1;
    p->markDirty();
    return 0;
}

#define PANEL_BOOL(NAME, GET, SET)                                                              \
    PyObject* get_##NAME(PyObject* self, void*)                                                 \
    {                                                                                           \
        auto* p = panel_of(self);                                                               \
        return p ? PyBool_FromLong(p->GET) : nullptr;                                           \
    }                                                                                           \
    int set_##NAME(PyObject* self, PyObject* value, void*)                                      \
    {                                                                                           \
        auto* p = panel_of(self);                                                               \
        bool on = false;                                                                        \
        if (!p || W::refuseDelete(value, #NAME) || !W::pyBool(value, on, #NAME)) return -1;     \
        SET;                                                                                    \
        if (McRFPy_API::propagatePendingExit()) return -1;                                      \
        return 0;                                                                               \
    }

PANEL_BOOL(closable, closable(), p->setClosable(on))
PANEL_BOOL(minimizable, minimizable(), p->setMinimizable(on))
PANEL_BOOL(minimized, minimized(), p->setMinimized(on))
PANEL_BOOL(raise_on_press, raise_on_press, p->raise_on_press = on)
PANEL_BOOL(resizable, resizable(), p->setResizable(on))
PANEL_BOOL(keep_inside, keepInside(), p->setKeepInside(on))
#undef PANEL_BOOL

PyObject* get_expanded_size(PyObject* self, void*)
{
    auto* p = panel_of(self);
    if (!p) return nullptr;
    const mcrf::Vector2f s = p->expandedSize();
    return PyObject_CallFunction((PyObject*)&mcrfpydef::PyVectorType, "ff", s.x, s.y);
}

int set_expanded_size(PyObject* self, PyObject* value, void*)
{
    auto* p = panel_of(self);
    if (!p || W::refuseDelete(value, "expanded_size")) return -1;
    mcrf::Vector2f s;
    if (!mcrf::to_vector2f(value, s, "expanded_size")) return -1;
    if (s.x < 0 || s.y < 0) {
        PyErr_SetString(PyExc_ValueError, "expanded_size must not be negative");
        return -1;
    }
    p->resize(s.x, s.y);
    if (McRFPy_API::propagatePendingExit()) return -1;
    return 0;
}

PyObject* get_title_height(PyObject* self, void*)
{
    auto* p = panel_of(self);
    return p ? PyFloat_FromDouble(p->titleHeight()) : nullptr;
}

PyObject* get_content(PyObject* self, void*)
{
    auto* p = panel_of(self);
    if (!p) return nullptr;
    return mcrf::to_python(std::static_pointer_cast<UIDrawable>(p->content()));
}

PyObject* get_focus_within(PyObject* self, void*)
{
    auto* p = panel_of(self);
    return p ? PyBool_FromLong(p->focusWithin()) : nullptr;
}

PyObject* get_focus_target(PyObject* self, void*)
{
    auto* p = panel_of(self);
    if (!p) return nullptr;
    return mcrf::to_python(p->focusTarget());
}

// A drawable in the panel, or one not attached anywhere yet (it may be added later).
bool focus_target_from(UIPanel* p, PyObject* value, std::shared_ptr<UIDrawable>& out)
{
    if (value == Py_None) {
        out.reset();
        return true;
    }
    out = UICollection::drawable_from(value);
    if (!out) {
        PyErr_Format(PyExc_TypeError, "focus_target must be a Drawable or None, not %.200s", Py_TYPE(value)->tp_name);
        return false;
    }
    if (out.get() == p) {
        PyErr_SetString(PyExc_ValueError, "focus_target is a drawable inside the panel, not the panel");
        return false;
    }
    const bool attached = out->getParent() || !out->parent_scene.expired();
    if (attached && !W::isWithin(*out, *p)) {
        PyErr_SetString(PyExc_ValueError, "focus_target must be inside the panel (or not attached yet)");
        return false;
    }
    return true;
}

int set_focus_target(PyObject* self, PyObject* value, void*)
{
    auto* p = panel_of(self);
    if (!p || W::refuseDelete(value, "focus_target")) return -1;
    std::shared_ptr<UIDrawable> d;
    if (!focus_target_from(p, value, d)) return -1;
    p->setFocusTarget(d);
    return 0;
}

PyObject* get_buttons(PyObject* self, void*)
{
    auto* p = panel_of(self);
    if (!p) return nullptr;
    const auto& bs = p->buttons();
    PyRef tup(PyTuple_New(static_cast<Py_ssize_t>(bs.size())));
    if (!tup) return nullptr;
    for (size_t i = 0; i < bs.size(); ++i) {
        PyObject* o = mcrf::to_python(std::static_pointer_cast<UIDrawable>(bs[i]));
        if (!o) return nullptr;
        PyTuple_SET_ITEM(tup.get(), static_cast<Py_ssize_t>(i), o);
    }
    return tup.release();
}

bool buttons_from(PyObject* self, PyObject* value, std::vector<std::shared_ptr<UIButton>>& out)
{
    PyRef seq(PySequence_Fast(value, "buttons must be a sequence of Button"));
    if (!seq) return false;
    const Py_ssize_t n = PySequence_Fast_GET_SIZE(seq.get());
    auto panel = panel_shared(self);
    for (Py_ssize_t i = 0; i < n; ++i) {
        PyObject* item = PySequence_Fast_GET_ITEM(seq.get(), i);
        if (!PyObject_TypeCheck(item, &mcrfpydef::PyUIButtonType)) {
            PyErr_Format(PyExc_TypeError, "buttons must hold Buttons, not %.200s", Py_TYPE(item)->tp_name);
            return false;
        }
        auto b = reinterpret_cast<PyUIButtonObject*>(item)->data;
        if (!b) {
            PyErr_SetString(PyExc_RuntimeError, "Button is not initialized");
            return false;
        }
        if (std::find(out.begin(), out.end(), b) != out.end()) {
            PyErr_SetString(PyExc_ValueError, "buttons names one Button twice");
            return false;
        }
        if (!UIDrawable::canAdopt(panel, b.get())) return false;   // #442, before anything moves
        out.push_back(b);
    }
    return true;
}

int set_buttons(PyObject* self, PyObject* value, void*)
{
    auto* p = panel_of(self);
    if (!p || W::refuseDelete(value, "buttons")) return -1;
    std::vector<std::shared_ptr<UIButton>> bs;
    if (!buttons_from(self, value, bs)) return -1;
    try {
        p->setButtons(bs);
    } catch (const std::exception& e) {
        PyErr_Format(PyExc_RuntimeError, "Panel.buttons: %s", e.what());
        return -1;
    }
    return 0;
}

#define PANEL_CALLABLE(NAME)                                                                    \
    PyObject* get_##NAME(PyObject* self, void*)                                                 \
    {                                                                                           \
        auto* p = panel_of(self);                                                               \
        return p ? W::getCallable(p->NAME) : nullptr;                                           \
    }                                                                                           \
    int set_##NAME(PyObject* self, PyObject* value, void*)                                      \
    {                                                                                           \
        auto* p = panel_of(self);                                                               \
        if (!p || W::refuseDelete(value, #NAME)) return -1;                                     \
        return W::setCallable(p->NAME, value, #NAME) ? 0 : -1;                                  \
    }

PANEL_CALLABLE(on_close)
PANEL_CALLABLE(on_minimize)
PANEL_CALLABLE(on_resize)
#undef PANEL_CALLABLE

PyObject* get_theme(PyObject* self, void*)
{
    auto* p = panel_of(self);
    return p ? W::themeToPython(p->own_theme) : nullptr;
}

int set_theme(PyObject* self, PyObject* value, void*)
{
    auto* p = panel_of(self);
    if (!p || W::refuseDelete(value, "theme") || !W::themeFromPython(value, p->own_theme)) return -1;
    p->resize(p->expandedSize().x, p->expandedSize().y);   // relayout with the new theme
    return 0;
}

PyObject* get_font(PyObject* self, void*)
{
    auto* p = panel_of(self);
    return p ? W::fontToPython(p->font_choice) : nullptr;
}

int set_font(PyObject* self, PyObject* value, void*)
{
    auto* p = panel_of(self);
    if (!p || W::refuseDelete(value, "font") || !W::fontFromPython(value, p->font_choice)) return -1;
    p->resize(p->expandedSize().x, p->expandedSize().y);
    return 0;
}

PyObject* get_font_size(PyObject* self, void*)
{
    auto* p = panel_of(self);
    return p ? W::fontSizeToPython(p->font_choice) : nullptr;
}

int set_font_size(PyObject* self, PyObject* value, void*)
{
    auto* p = panel_of(self);
    if (!p || W::refuseDelete(value, "font_size") || !W::fontSizeFromPython(value, p->font_choice)) return -1;
    p->resize(p->expandedSize().x, p->expandedSize().y);
    return 0;
}

PyObject* py_close(PyObject* self, PyObject*)
{
    if (McRFPy_API::propagatePendingExit()) return nullptr;
    auto keep = panel_shared(self);
    if (!keep) return nullptr;
    keep->close();
    if (McRFPy_API::propagatePendingExit()) return nullptr;
    Py_RETURN_NONE;
}

PyObject* py_bring_to_front(PyObject* self, PyObject*)
{
    auto keep = panel_shared(self);
    if (!keep) return nullptr;
    keep->raise();
    Py_RETURN_NONE;
}

}  // namespace

typedef PyUIPanelObject PyObjectType;

PyGetSetDef UIPanel::getsetters[] = {
    MCRF_WIDGET_GETSETTERS(UIPANEL, "Panel"),
    {"title", get_title, set_title, MCRF_PROPERTY(title, "The title (str, one line)."), nullptr},
    {"content", get_content, nullptr,
     MCRF_PROPERTY(content, "The Frame below the title bar that holds the panel's drawables (Frame, read-only). "
                            "It clips its children and follows the panel's size. None once it was moved elsewhere."),
     nullptr},
    {"closable", get_closable, set_closable, MCRF_PROPERTY(closable, "Show the close button (bool)."), nullptr},
    {"resizable", get_resizable, set_resizable,
     MCRF_PROPERTY(resizable, "Show a corner grip that resizes the panel by a left drag (bool). The top-left corner "
                              "stays; the size stops at the title bar plus one row. Hidden while minimized."),
     nullptr},
    {"keep_inside", get_keep_inside, set_keep_inside,
     MCRF_PROPERTY(keep_inside, "Keep the panel inside its container (bool). When the parent is resized (directly in a "
                                "scene: when the game resolution changes) the panel is moved back inside, then shrunk if "
                                "larger, never below its minimum size; the top-left corner wins when even that does not "
                                "fit. The container is the parent's own unrotated box, the one align uses. Turning it on "
                                "re-fits at once, and drags of the title bar and the grip stop at its edges. Default "
                                "False; panels of the developer tools always re-fit."),
     nullptr},
    {"on_resize", get_on_resize, set_on_resize,
     MCRF_PROPERTY(on_resize, "Called as on_resize(size: Vector) after each change of the panel's size (Callable | None): "
                              "an assignment of size, w, h or expanded_size, a drag of the grip, a re-fit. Once per change, "
                              "never for an equal size, the constructor's, or a minimize (size is the expanded size). A "
                              "Python subclass may define it as a method. Its return is not read."),
     nullptr},
    {"minimizable", get_minimizable, set_minimizable,
     MCRF_PROPERTY(minimizable, "Show the minimize/restore button (bool)."), nullptr},
    {"minimized", get_minimized, set_minimized,
     MCRF_PROPERTY(minimized, "Minimized to its title bar (bool). Setting it calls on_minimize."), nullptr},
    {"expanded_size", get_expanded_size, set_expanded_size,
     MCRF_PROPERTY(expanded_size, "The size shown when not minimized (Vector). While minimized, size and h report "
                                  "the title bar; assigning size sets this."),
     nullptr},
    {"title_height", get_title_height, nullptr,
     MCRF_PROPERTY(title_height, "Height of the title bar in pixels (float, read-only), from the theme's font and padding."),
     nullptr},
    {"focus_target", get_focus_target, set_focus_target,
     MCRF_PROPERTY(focus_target, "A drawable in the panel that a click on the panel sends keys to (Drawable | None)."),
     nullptr},
    {"focus_within", get_focus_within, nullptr,
     MCRF_PROPERTY(focus_within, "Whether the panel or something in it has the keyboard focus (bool, read-only)."),
     nullptr},
    {"buttons", get_buttons, set_buttons,
     MCRF_PROPERTY(buttons, "More title-bar buttons, left of minimize and close (tuple of Button). Assigning moves "
                            "each into the panel."),
     nullptr},
    {"on_close", get_on_close, set_on_close,
     MCRF_PROPERTY(on_close, "Called as on_close() when the close button is pressed (Callable | None). A truthy "
                             "return keeps the panel; otherwise it hides (visible = False)."),
     nullptr},
    {"on_minimize", get_on_minimize, set_on_minimize,
     MCRF_PROPERTY(on_minimize, "Called as on_minimize(minimized) after the panel is minimized or restored "
                                "(Callable | None). Its return is not read."),
     nullptr},
    {"raise_on_press", get_raise_on_press, set_raise_on_press,
     MCRF_PROPERTY(raise_on_press, "Whether any left press in the panel, even one a child takes, raises it above its siblings (bool)."), nullptr},
    {"theme", get_theme, set_theme,
     MCRF_PROPERTY(theme, "This widget's own theme (Theme | None). None uses the global mcrfpy.theme."), nullptr},
    {"font", get_font, set_font, MCRF_PROPERTY(font, "Title font override (Font | None). None uses the theme's."), nullptr},
    {"font_size", get_font_size, set_font_size,
     MCRF_PROPERTY(font_size, "Title size override in pixels (int | None). None uses the theme's."), nullptr},
    {NULL}
};

PyMethodDef UIPanel::methods[] = {
    UIDRAWABLE_METHODS,
    {"close", (PyCFunction)py_close, METH_NOARGS,
     MCRF_METHOD(Panel, close,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Do what the close button does: call on_close(), and hide the panel unless it returned True.")
     )},
    {"bring_to_front", (PyCFunction)py_bring_to_front, METH_NOARGS,
     MCRF_METHOD(Panel, bring_to_front,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Raise the panel above its siblings (its z_index goes above theirs), as a left press does.")
     )},
    {NULL}
};

PyObject* UIPanel::repr(PyUIPanelObject* self)
{
    std::ostringstream ss;
    auto& d = self->data;
    if (!d) ss << "<Panel (invalid internal object)>";
    else ss << "<Panel title='" << d->title << "' pos=(" << d->position.x << ", " << d->position.y << ") size=("
            << d->expandedSize().x << ", " << d->expandedSize().y << ")" << (d->minimized() ? " minimized" : "") << ">";
    const std::string s = ss.str();
    return PyUnicode_DecodeUTF8(s.data(), static_cast<Py_ssize_t>(s.size()), "replace");
}

int UIPanel::init(PyUIPanelObject* self, PyObject* args, PyObject* kwds)
{
    PyObject *pos_obj = nullptr, *size_obj = nullptr, *title_obj = nullptr, *closable_obj = nullptr,
             *minimizable_obj = nullptr, *minimized_obj = nullptr, *target_obj = nullptr, *buttons_obj = nullptr,
             *close_obj = nullptr, *minimize_obj = nullptr, *raise_obj = nullptr, *theme_obj = nullptr,
             *font_obj = nullptr, *font_size_obj = nullptr, *resizable_obj = nullptr, *keep_obj = nullptr,
             *resize_obj = nullptr;
    PyObject* click = nullptr;
    int visible = 1;
    double opacity = 1.0;
    int z_index = 0;
    const char* name = nullptr;
    PyObject* align = nullptr;
    double margin = 0.0, horiz_margin = -1.0, vert_margin = -1.0;
    PyObject* parent = nullptr;
    static const char* kwlist[] = {
        "pos", "size", "title", "closable", "minimizable", "minimized", "focus_target", "buttons", "on_close",
        "on_minimize", "raise_on_press", "theme", "font", "font_size", "on_click", "visible", "opacity",
        "z_index", "name", "align", "margin", "horiz_margin", "vert_margin", "parent", "resizable", "keep_inside",
        "on_resize", nullptr};
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|OOOOOOOOOOOOOOOpdizOdddOOOO", const_cast<char**>(kwlist), &pos_obj,
                                     &size_obj, &title_obj, &closable_obj, &minimizable_obj, &minimized_obj,
                                     &target_obj, &buttons_obj, &close_obj, &minimize_obj, &raise_obj, &theme_obj,
                                     &font_obj, &font_size_obj, &click, &visible, &opacity, &z_index, &name, &align,
                                     &margin, &horiz_margin, &vert_margin, &parent, &resizable_obj, &keep_obj,
                                     &resize_obj))
        return -1;
    if (!mcrf::require_finite(opacity, "opacity") || !mcrf::require_finite(margin, "margin") ||
        !mcrf::require_finite(horiz_margin, "horiz_margin") || !mcrf::require_finite(vert_margin, "vert_margin"))
        return -1;
    auto& d = self->data;
    PyObject* me = reinterpret_cast<PyObject*>(self);
    if (pos_obj && pos_obj != Py_None) {
        mcrf::Vector2f p;
        if (!mcrf::to_vector2f(pos_obj, p, "pos")) return -1;
        d->position = p;
    }
    mcrf::Vector2f size = d->expandedSize();
    if (size_obj && size_obj != Py_None) {
        if (!mcrf::to_vector2f(size_obj, size, "size")) return -1;
        if (size.x < 0 || size.y < 0) {
            PyErr_SetString(PyExc_ValueError, "size must not be negative");
            return -1;
        }
    }
    std::string title;
    if (title_obj && !W::pyLabel(title_obj, title, "title")) return -1;
    bool closable = true, minimizable = true, minimized = false, raise = true, resizable = false, keep = false;
    if (keep_obj && !W::pyBool(keep_obj, keep, "keep_inside")) return -1;
    if (resizable_obj && !W::pyBool(resizable_obj, resizable, "resizable")) return -1;
    if (closable_obj && !W::pyBool(closable_obj, closable, "closable")) return -1;
    if (minimizable_obj && !W::pyBool(minimizable_obj, minimizable, "minimizable")) return -1;
    if (minimized_obj && !W::pyBool(minimized_obj, minimized, "minimized")) return -1;
    if (raise_obj && !W::pyBool(raise_obj, raise, "raise_on_press")) return -1;
    std::shared_ptr<UIDrawable> target;
    if (target_obj && !focus_target_from(d.get(), target_obj, target)) return -1;
    std::vector<std::shared_ptr<UIButton>> buttons;
    if (buttons_obj && !buttons_from(me, buttons_obj, buttons)) return -1;
    std::shared_ptr<mcrf::Theme> theme;
    if (!W::themeFromPython(theme_obj, theme)) return -1;
    W::FontChoice fc;
    if (!W::fontFromPython(font_obj, fc) || !W::fontSizeFromPython(font_size_obj, fc)) return -1;
    if (click && click != Py_None && !PyCallable_Check(click)) {
        PyErr_SetString(PyExc_TypeError, "on_click must be callable");
        return -1;
    }
    if (close_obj && close_obj != Py_None && !PyCallable_Check(close_obj)) {
        PyErr_SetString(PyExc_TypeError, "on_close must be callable or None");
        return -1;
    }
    if (minimize_obj && minimize_obj != Py_None && !PyCallable_Check(minimize_obj)) {
        PyErr_SetString(PyExc_TypeError, "on_minimize must be callable or None");
        return -1;
    }
    if (resize_obj && resize_obj != Py_None && !PyCallable_Check(resize_obj)) {
        PyErr_SetString(PyExc_TypeError, "on_resize must be callable or None");
        return -1;
    }
    // Everything parsed: apply.
    d->title = title;
    d->own_theme = theme;
    d->font_choice = fc;
    d->raise_on_press = raise;
    d->setClosable(closable);
    d->setMinimizable(minimizable);
    d->setResizable(resizable);
    d->quiet_resize_ = true;   // #749: the starting size is not a change
    d->resize(size.x, size.y);
    d->quiet_resize_ = false;
    d->setFocusTarget(target);
    if (buttons_obj) {
        try {
            d->setButtons(buttons);
        } catch (const std::exception& e) {
            PyErr_Format(PyExc_RuntimeError, "Panel: %s", e.what());
            return -1;
        }
    }
    if (close_obj && !W::setCallable(d->on_close, close_obj, "on_close")) return -1;
    if (minimize_obj && !W::setCallable(d->on_minimize, minimize_obj, "on_minimize")) return -1;
    if (resize_obj && !W::setCallable(d->on_resize, resize_obj, "on_resize")) return -1;
    if (click && click != Py_None) d->click_register(click);
    d->assignVisible(visible != 0);
    d->assignOpacity(static_cast<float>(opacity));
    d->initZIndex(z_index, args, kwds, kwlist);
    if (name) d->name = name;
    if (minimized) d->setMinimized(true, false);   // a starting state, not a change
    UIDRAWABLE_PROCESS_ALIGNMENT(d, align, margin, horiz_margin, vert_margin);
    if (mcrf::register_wrapper(d->serial_number, me) < 0) return -1;
    d->is_python_subclass = (PyObject*)Py_TYPE(self) != (PyObject*)&mcrfpydef::PyUIPanelType;
    UIDRAWABLE_ATTACH_TO_PARENT(parent, self);
    if (keep) {   // #749: re-fits in the container it was given (none yet: at its first resize)
        d->setKeepInside(true);
        if (McRFPy_API::propagatePendingExit()) return -1;
    }
    return 0;
}
