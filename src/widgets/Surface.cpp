#include <cstdio>
#include "widgets/Surface.h"
#include "GridData.h"
#include "PyTexture.h"
#include "TerminalLayer.h"
#include "Theme.h"
#include "UIDrawable.h"
#include "UIGridView.h"
#include <stdexcept>

namespace mcrf::widgets {

void Surface::build(const std::shared_ptr<UIDrawable>& owner)
{
    if (view_) throw std::logic_error("Surface: already built");
    view_ = std::make_shared<UIGridView>();
    view_->fill_color = mcrf::Color::Transparent;   // the widget's own background shows through
    // A fresh view cannot be an ancestor of the widget; checked as every parent link is (#442).
    if (!UIDrawable::canAdopt(owner, view_.get())) {
        PyErr_Clear();
        throw std::logic_error("Surface: its view cannot be its own ancestor");
    }
    view_->setParent(owner);   // render invalidation walks up through the widget (#427/#446)
}

int Surface::columns() const { return grid_ ? grid_->grid_w : 0; }
int Surface::rows() const { return grid_ ? grid_->grid_h : 0; }

mcrf::Vector2i Surface::cellSize() const
{
    return atlas_ ? mcrf::Vector2i(atlas_->sprite_width, atlas_->sprite_height) : mcrf::Vector2i(1, 1);
}

bool Surface::fitCells(mcrf::Vector2f size, mcrf::Vector2i cell, float pad, int& cols, int& rows)
{
    constexpr double kMax = 65535.0;   // TerminalLayer's limit
    const double c = std::max(1.0, std::floor((double(size.x) - 2.0 * pad) / std::max(1, cell.x)));
    const double r = std::max(1.0, std::floor((double(size.y) - 2.0 * pad) / std::max(1, cell.y)));
    if (!(c <= kMax) || !(r <= kMax)) return false;   // NaN fails too
    cols = static_cast<int>(c);
    rows = static_cast<int>(r);
    return true;
}

bool Surface::checkFits(mcrf::Vector2f size, mcrf::Vector2i cell, float pad, const char* what)
{
    int c = 0, r = 0;
    if (fitCells(size, cell, pad, c, r)) return true;
    char buf[200];
    std::snprintf(buf, sizeof buf, "%s: size (%g, %g) needs more than 65535 columns or rows of %dx%d cells", what,
                  double(size.x), double(size.y), cell.x, cell.y);
    PyErr_SetString(PyExc_ValueError, buf);
    return false;
}

bool Surface::layout(const std::shared_ptr<PyTexture>& atlas, int cols, int rws, const Options& opts)
{
    if (!view_) throw std::logic_error("Surface: not built");
    atlas_ = atlas;
    if (!term_) {
        term_ = std::make_shared<TerminalLayer>(0, cols, rws, atlas_, opts.scrollback);
        term_->scroll_on_input = false;
        term_->show_cursor = opts.show_cursor;
    } else {
        if (grid_ && grid_->grid_w == cols && grid_->grid_h == rws && term_->texture == atlas_) return false;
        if (grid_) grid_->removeLayer(term_);   // an attached layer is never resized
        if (term_->texture != atlas_) {
            term_->texture = atlas_;
            term_->textureChanged();
        }
        if (term_->grid_x != cols || term_->grid_y != rws) term_->resizeTerminal(cols, rws);
        term_->pending_output.clear();   // a size report has no program to go to
    }
    invalidate();
    grid_ = std::make_shared<GridData>(cols, rws, atlas_);
    grid_->native_owner = true;   // audit A6: the default-texture path must never run here
    grid_->attachLayer(term_);
    UIGridView::bind(view_, grid_);
    view_->sizeToMap();
    view_->setDefaultCamera();
    view_->ensureRenderTextureSize();
    return true;
}

void Surface::applyColours(const Theme& t, const std::vector<std::pair<int, mcrf::Color>>& slots)
{
    term_->setForeground(t.text);
    term_->setBackground(nullptr);   // default-background cells are not drawn
    term_->setSelectionBackground(&t.selection_bg);
    term_->setPalette({});           // the built-in palette, then the theme's colours over it
    std::vector<mcrf::Color> pal = term_->palette();
    for (size_t i = 0; i < 16; ++i) pal[i] = t.ansi[i];
    for (const auto& [slot, colour] : slots) pal.at(static_cast<size_t>(slot)) = colour;
    term_->setPalette(pal);
}

void Surface::setPaintedModes(const Theme& t)
{
    term_->setCursorColour(&t.caret);
    term_->setBlinkInterval(t.caret_blink);
    // Autowrap off (a row never spills), the caret a bar (blinking unless caret_blink is 0).
    term_->feed(std::string("\x1b[?7l") + (t.caret_blink > 0 ? "\x1b[5 q" : "\x1b[6 q"));
    term_->pending_output.clear();
    invalidate();
}

void Surface::invalidate()
{
    painted_.clear();
    painted_cursor_.clear();
}

void Surface::beginPaint()
{
    const size_t h = static_cast<size_t>(rows());
    if (painted_.size() != h) {
        painted_.assign(h, std::string("\x01"));   // never equal to a real row
        painted_cursor_.clear();
    }
    out_.clear();
}

void Surface::paintRow(int row, std::string bytes)
{
    auto& last = painted_.at(static_cast<size_t>(row));
    if (bytes == last) return;
    out_ += bytes;
    last = std::move(bytes);
}

bool Surface::endPaint(const std::string& cursor)
{
    if (out_.empty() && cursor == painted_cursor_) return false;
    out_ += "\x1b[0m";
    out_ += cursor;
    painted_cursor_ = cursor;
    term_->feed(out_);
    term_->pending_output.clear();
    out_.clear();
    return true;
}

void Surface::draw(mcrf::Vector2f origin, float opacity, mcrf::Vector2f owner_offset, mcrf::render::RenderContext& ctx)
{
    view_->position = origin;
    view_->box.setPosition(view_->position);
    view_->opacity = opacity;
    view_->render(owner_offset, ctx);
}

}  // namespace mcrf::widgets
