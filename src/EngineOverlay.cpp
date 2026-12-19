#include "EngineOverlay.h"
#include "UIDrawable.h"
#include "UIFrame.h"
#include <stdexcept>

namespace mcrf {

EngineOverlay::EngineOverlay(WindowId window)
    : id_(window), root_(std::make_shared<UIFrame>()),
      members_(std::make_shared<std::vector<std::shared_ptr<UIDrawable>>>(1, root_))
{
    root_->box.setFillColor(sf::Color::Transparent);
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
}

void EngineOverlay::remove(const std::shared_ptr<UIDrawable>& d)
{
    if (!d || d->getParent() != root_) return;
    d->removeFromParent();
}

bool EngineOverlay::contains(const UIDrawable& d) const
{
    for (auto p = d.getParent(); p; p = p->getParent())
        if (p == root_) return true;
    return false;
}

InputRoot EngineOverlay::inputRoot() const
{
    return InputRoot{members_, sf::Vector2f(0.f, 0.f), InputRoot::Space::Window, root_->visible};
}

void EngineOverlay::resize(sf::Vector2u size)
{
    root_->resize(static_cast<float>(size.x), static_cast<float>(size.y));
}

void EngineOverlay::draw(sf::RenderTarget& target)
{
    if (empty()) return;
    const sf::View saved = target.getView();   // the window carries the game view
    const sf::Vector2f size = root_->box.getSize();
    target.setView(sf::View(sf::FloatRect(0.f, 0.f, size.x, size.y)));
    root_->render(sf::Vector2f(0.f, 0.f), target);
    target.setView(saved);
}

void EngineOverlay::release()
{
    // A copy: removeFromParent() erases from the children vector.
    const auto members = *root_->children;
    for (const auto& d : members)
        if (d) d->removeFromParent();
    root_->children->clear();
}

}  // namespace mcrf
