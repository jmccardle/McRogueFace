#include "EngineOverlay.h"
#include "UIDrawable.h"
#include "UIFrame.h"
#include "McRFPy_API.h"
#include <algorithm>
#include <stdexcept>

namespace mcrf {

EngineOverlay::EngineOverlay(WindowId window)
    : id_(window), root_(std::make_shared<UIFrame>()),
      members_(std::make_shared<std::vector<std::shared_ptr<UIDrawable>>>(1, root_))
{
    root_->box.setFillColor(mcrf::Color::Transparent);
    root_->box.setOutlineThickness(0.f);
}

EngineOverlay::~EngineOverlay() = default;

bool EngineOverlay::empty() const
{
    return root_->children->empty();
}

void EngineOverlay::add(const std::shared_ptr<UIDrawable>& d)
{
    if (!d) throw std::logic_error("EngineOverlay::add: null drawable");
    // The overlay's root is never anyone's descendant, so this fails only for d == root.
    if (!UIDrawable::canAdopt(root_, d.get())) {
        PyErr_Clear();
        throw std::logic_error("EngineOverlay::add: the root cannot be its own child");
    }
    d->removeFromParent();
    auto& kids = *root_->children;
    const bool was_empty = kids.empty();
    if (!d->z_index_explicit) d->z_index = root_->children_z.next_auto(kids);   // #552
    kids.push_back(d);
    d->setParent(root_);
    root_->children_z.added(d->z_index, was_empty);
    root_->children_need_sort = true;
    markHoverDirty();
    // #749: the window may have shrunk while it was away (a hidden developer tool is out of
    // the overlay): a Panel re-fits on arrival as on every resize of the root.
    d->containerResized();
}

void EngineOverlay::remove(const std::shared_ptr<UIDrawable>& d)
{
    if (!d || d->getParent() != root_) return;
    d->removeFromParent();
    markHoverDirty();
}

bool EngineOverlay::contains(const UIDrawable& d) const
{
    for (auto p = d.getParent(); p; p = p->getParent())
        if (p == root_) return true;
    return false;
}

InputRoot EngineOverlay::inputRoot() const
{
    return InputRoot{members_, mcrf::Vector2f(0.f, 0.f), InputRoot::Space::Window, root_->visible};
}

bool EngineOverlay::focusable(const UIDrawable& d) const
{
    if (!d.visible) return false;
    for (auto p = d.getParent(); p; p = p->getParent())
        if (!p->visible) return false;
    return contains(d);
}

void EngineOverlay::setFocus(WindowInput& in, std::shared_ptr<UIDrawable> d)
{
    auto old = focus_.lock();
    if (old == d) {
        if (!d) { focus_.reset(); focus_notified_ = false; }   // an expired focus: owed nothing
        return;
    }
    const bool owed = old && focus_notified_;
    focus_ = d;
    focus_notified_ = false;
    const uint64_t serial = ++focus_serial_;
    if (owed) sendFocus(in, InputRoot::Space::Window, *old, InputKind::FocusOut);
    if (McRFPy_API::exitPending() || focus_serial_ != serial || !d) return;   // #557; overtaken
    focus_notified_ = true;
    sendFocus(in, InputRoot::Space::Window, *d, InputKind::FocusIn);
}

std::shared_ptr<UIDrawable> EngineOverlay::validFocus(WindowInput& in)
{
    auto f = focus_.lock();
    if (f && focusable(*f)) return f;
    setFocus(in, nullptr);
    f = focus_.lock();   // a FocusOut handler may have focused something else
    return f && focusable(*f) ? f : nullptr;
}

InputResult EngineOverlay::routeFocusChain(WindowInput& in, const InputEvent& ev)
{
    auto f = validFocus(in);
    if (!f || McRFPy_API::exitPending()) return InputResult::Pass;
    const InputRoot root = inputRoot();
    const InputEvent e = inRootSpace(root, ev);
    HitPath path;   // root first: the root frame down to the focused drawable
    for (auto n = f; n; n = n->getParent()) path.push_back({n, e.pos});
    std::reverse(path.begin(), path.end());
    return bubble(root, path, e, true);
}

void EngineOverlay::resize(mcrf::Vector2u size)
{
    root_->resize(static_cast<float>(size.x), static_cast<float>(size.y));
}

mcrf::render::View EngineOverlay::view(mcrf::Vector2u target) const
{
    const mcrf::Vector2f size = root_->box.getSize();
    return {mcrf::FloatRect(0.f, 0.f, size.x, size.y),
            mcrf::IntRect(0, 0, static_cast<int>(target.x), static_cast<int>(target.y))};
}

void EngineOverlay::draw(mcrf::render::RenderContext& ctx)
{
    if (empty()) return;
    root_->render(mcrf::Vector2f(0.f, 0.f), ctx);
}

void EngineOverlay::release()
{
    // A copy: removeFromParent() erases from the children vector.
    const auto members = *root_->children;
    for (const auto& d : members)
        if (d) d->removeFromParent();
    root_->children->clear();
    focus_.reset();   // at teardown nothing is owed a FocusOut, as for the scenes
    focus_notified_ = false;
}

}  // namespace mcrf
