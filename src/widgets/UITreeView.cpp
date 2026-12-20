#include "widgets/UITreeView.h"
#include "FontAtlas.h"
#include "McRFPy_API.h"
#include "McRFPy_Doc.h"
#include "PyFont.h"
#include "PyGridData.h"
#include "PySceneObject.h"
#include "Scene.h"
#include "UIFrame.h"
#include "UIGridView.h"
#include "PyTexture.h"
#include "PyVector.h"
#include "PyWrap.h"
#include "TerminalLayer.h"
#include "TerminalWriter.h"
#include "Theme.h"
#include "widgets/Icons.h"
#include "widgets/TreeNode.h"
#include <algorithm>
#include <cmath>
#include <sstream>
#include <stdexcept>

using mcrf::InputKind;
using mcrf::InputResult;
using mcrf::PyRef;
using mcrf::TreeKey;
namespace W = mcrf::widgets;

UITreeView::UITreeView() = default;
UITreeView::~UITreeView() = default;

std::shared_ptr<UITreeView> UITreeView::create(mcrf::Vector2f size, std::shared_ptr<mcrf::TreeModel> model)
{
    auto v = std::make_shared<UITreeView>();
    v->size_ = size;
    v->build(v);
    v->setModel(std::move(model));
    return v;
}

void UITreeView::build(const std::shared_ptr<UITreeView>& self)
{
    if (surface_.built()) throw std::logic_error("TreeView: already built");
    if (self.get() != this) throw std::logic_error("TreeView::build: `self` is another widget");
    self_ = self;
    surface_.build(self);
    restyle();
    setModel(std::make_shared<mcrf::NodeTreeModel>());   // Python's; C++ callers may replace it
}

const mcrf::Theme& UITreeView::theme() const { return mcrf::themeOf(own_theme); }

mcrf::Vector2f UITreeView::contentOrigin() const
{
    const float pad = theme().padding;
    return {pad, pad};
}

// ---- styling ----------------------------------------------------------------------------------

void UITreeView::restyle()
{
    const mcrf::Theme& t = theme();
    auto font = W::effectiveFont(font_choice, t);
    const unsigned size = W::effectiveFontSize(font_choice, t);
    if (!font) throw std::runtime_error("no font: mcrfpy.default_font could not be loaded");
    const bool font_moved = font != styled_font_ || size != styled_size_ || !atlas_;
    if (!font_moved && t.generation == styled_gen_ && surface_.term()) return;
    if (font_moved) {
        atlas_ = mcrf::sharedFontAtlas(font, size, mcrf::AtlasCharset::Widget);
        styled_font_ = font;
        styled_size_ = size;
    }
    const mcrf::Vector2i cell(atlas_->sprite_width, atlas_->sprite_height);
    const float pad = t.padding;
    int cols = 1, rws = 1;
    if (!mcrf::widgets::Surface::fitCells(size_, cell, pad, cols, rws))
        throw std::invalid_argument("the size needs more than 65535 columns or rows");
    surface_.layout(atlas_, cols, rws, mcrf::widgets::Surface::Options{0, false});
    surface_.applyColours(t, {{kSelectedSlot, focused_ ? t.tree_row_selected_bg : t.tree_row_selected_bg_unfocused},
                              {kHoverSlot, t.tree_row_hover_bg},
                              {kExpanderSlot, t.tree_expander},
                              {kGuideSlot, t.tree_guide},
                              {kMarkerSlot, t.tree_python_marker},
                              {kMutedSlot, t.text_muted}});
    surface_.setPaintedModes(t);
    styled_gen_ = t.generation;
    markPaint();
}

void UITreeView::fontChanged()
{
    styled_size_ = 0;
    if (surface_.term()) restyle();
}

bool UITreeView::checkSize(mcrf::Vector2f s) const
{
    return mcrf::widgets::Surface::checkFits(s, cellSize(), theme().padding, "TreeView");
}

bool UITreeView::checkFloatTarget(const std::string& name, float v) const
{
    if (name == "w") return checkSize({v, size_.y});
    if (name == "h") return checkSize({size_.x, v});
    return true;
}

void UITreeView::resize(float w, float h)
{
    size_ = {std::max(0.f, w), std::max(0.f, h)};
    styled_gen_ = 0;   // relayout at the next restyle
    try {
        restyle();
    } catch (const std::exception& e) {
        reportFailure(e);
    }
    keepInView(rowIndex(selected()));
    markDirty();
}

void UITreeView::reportFailure(const std::exception& e)
{
    if (auto* term = surface_.term()) {
        term->reportError(e);
        return;
    }
    PyErr_Format(PyExc_RuntimeError, "TreeView: %s", e.what());
    mcrf::print_callback_exception();
}

void UITreeView::markPaint()
{
    paint_dirty_ = true;
    markDirty();
}

// ---- model and rows ---------------------------------------------------------------------------

void UITreeView::setModel(std::shared_ptr<mcrf::TreeModel> model)
{
    model_ = std::move(model);
    node_model_ = dynamic_cast<mcrf::NodeTreeModel*>(model_.get());
    expanded_.clear();
    selection_.clear();
    hovered_ = anchor_ = right_pressed_ = 0;
    top_ = hscroll_ = 0;
    rows_dirty_ = true;
    markPaint();
}

void UITreeView::flatten(TreeKey key, int depth, uint64_t last_bits)
{
    std::vector<TreeKey> kids;
    model_->children(key, kids);
    for (size_t i = 0; i < kids.size(); ++i) {
        const TreeKey k = kids[i];
        const bool last = i + 1 == kids.size();
        const uint64_t bits = last_bits | (last && depth < 64 ? (uint64_t(1) << depth) : 0);
        const bool has = model_->hasChildren(k);
        index_[k] = static_cast<int>(rows_.size());
        rows_.push_back({k, depth, has || model_->lazy(k), bits});
        if (has && expanded_.count(k)) flatten(k, depth + 1, bits);
    }
}

void UITreeView::rebuild()
{
    rows_.clear();
    index_.clear();
    if (model_) {
        for (auto it = expanded_.begin(); it != expanded_.end();) {
            if (model_->valid(*it)) ++it;
            else it = expanded_.erase(it);
        }
        // A selected key that went away drops out; nothing replaces it (and no on_select).
        for (auto it = selection_.begin(); it != selection_.end();) {
            if (model_->valid(*it)) ++it;
            else it = selection_.erase(it);
        }
        if (hovered_ && !model_->valid(hovered_)) hovered_ = 0;
        flatten(0, 0, 0);
        built_gen_ = model_->generation();
    }
    rows_dirty_ = false;
    const int n = static_cast<int>(rows_.size());
    auto a = index_.find(anchor_);
    if (a != index_.end()) top_ = a->second;   // the same item stays at the top
    top_ = std::clamp(top_, 0, std::max(0, n - pageRows()));
    anchor_ = n ? rows_[static_cast<size_t>(std::min(top_, n - 1))].key : 0;
    paint_dirty_ = true;
}

void UITreeView::sync()
{
    if (rows_dirty_ || (model_ && model_->generation() != built_gen_)) rebuild();
}

int UITreeView::visibleRowCount()
{
    sync();
    return static_cast<int>(rows_.size());
}

int UITreeView::pageRows() const { return std::max(1, surface_.rows()); }

int UITreeView::rowIndex(TreeKey key) const
{
    if (!key) return -1;
    auto it = index_.find(key);
    return it == index_.end() ? -1 : it->second;
}

void UITreeView::setTopRow(int row)
{
    sync();
    const int n = static_cast<int>(rows_.size());
    const int t = std::clamp(row, 0, std::max(0, n - pageRows()));
    if (t == top_ && (n == 0 || anchor_ == rows_[static_cast<size_t>(t)].key)) return;
    top_ = t;
    anchor_ = n ? rows_[static_cast<size_t>(t)].key : 0;
    markPaint();
}

void UITreeView::keepInView(int row)
{
    if (row < 0) return;
    if (row < top_) setTopRow(row);
    else if (row >= top_ + pageRows()) setTopRow(row - pageRows() + 1);
}

void UITreeView::setIndent(int cells)
{
    indent_ = std::max(1, cells);
    markPaint();
}

void UITreeView::setGuides(bool on)
{
    guides_ = on;
    markPaint();
}

void UITreeView::select(TreeKey key)
{
    if (key && (!model_ || !model_->valid(key))) key = 0;
    selection_.clear();
    if (key) selection_.insert(key);
    sync();
    keepInView(rowIndex(key));
    markPaint();
}

void UITreeView::reveal(TreeKey key)
{
    if (!model_ || !key || !model_->valid(key)) return;
    std::vector<TreeKey> up;
    for (TreeKey k = model_->parent(key); k; k = model_->parent(k)) up.push_back(k);
    for (auto it = up.rbegin(); it != up.rend(); ++it) {
        if (expanded_.count(*it)) continue;
        if (!expand(*it)) return;   // cancelled
        if (McRFPy_API::exitPending()) return;
    }
    scrollTo(key);
}

void UITreeView::scrollTo(TreeKey key)
{
    sync();
    keepInView(rowIndex(key));
}

bool UITreeView::expand(TreeKey key, bool all)
{
    if (!model_ || !key || !model_->valid(key)) return false;
    if (!expanded_.count(key)) {
        if (!model_->hasChildren(key) && !model_->lazy(key)) return false;
        if (!callExpand(key) || McRFPy_API::exitPending()) return false;
        if (!model_->valid(key)) return false;   // the hook removed it
        model_->loaded(key);
        expanded_.insert(key);
        rows_dirty_ = true;
        markPaint();
    }
    if (all) {
        std::vector<TreeKey> kids;
        model_->children(key, kids);
        for (TreeKey k : kids) {
            if (McRFPy_API::exitPending()) break;
            if (model_->hasChildren(k) || model_->lazy(k)) expand(k, true);
        }
    }
    return true;
}

void UITreeView::collapse(TreeKey key, bool all)
{
    if (!model_ || !key) return;
    if (all) {
        std::vector<TreeKey> kids;
        model_->children(key, kids);
        for (TreeKey k : kids) collapse(k, true);
    }
    if (!expanded_.erase(key)) return;
    rows_dirty_ = true;
    markPaint();
    // A selection inside the collapsed subtree stays selected, hidden.
    callCollapse(key);
}

TreeKey UITreeView::keyAt(mcrf::Vector2f local)
{
    sync();
    const mcrf::Vector2f o = contentOrigin();
    const mcrf::Vector2i c = surface_.cellSize();
    const float cy = (local.y - o.y) / static_cast<float>(c.y);
    if (cy < 0.f || local.x < o.x || local.x >= o.x + static_cast<float>(surface_.columns() * c.x)) return 0;
    const int r = static_cast<int>(cy);
    if (r >= surface_.rows()) return 0;
    const int idx = top_ + r;
    return idx < static_cast<int>(rows_.size()) ? rows_[static_cast<size_t>(idx)].key : 0;
}

UITreeView::RowCols UITreeView::columnsOf(const VisRow& r, const mcrf::TreeRow& row) const
{
    RowCols c;
    c.expander = r.depth * indent_;
    int x = c.expander + 2;
    c.check = row.checked ? x : -1;
    if (row.checked) x += W::cellWidth(*row.checked ? mcrf::icons::checked : mcrf::icons::unchecked) + 1;
    c.label = x;
    return c;
}

// ---- painting ---------------------------------------------------------------------------------

void UITreeView::paint()
{
    paint_dirty_ = false;
    sync();
    const int cols = surface_.columns(), h = surface_.rows();
    const int hs = hscroll_;
    surface_.beginPaint();
    for (int r = 0; r < h; ++r) {
        mcrf::TerminalWriter w;
        w.at(0, r);
        const int idx = top_ + r;
        if (!model_ || idx >= static_cast<int>(rows_.size())) {
            w.reset();
            w.eraseToEndOfLine();
            surface_.paintRow(r, w.take());
            continue;
        }
        const VisRow& vr = rows_[static_cast<size_t>(idx)];
        const mcrf::TreeRow row = model_->row(vr.key);
        mcrf::TermColor bg;
        if (isSelected(vr.key)) bg = mcrf::TermColor::palette(kSelectedSlot);
        else if (vr.key == hovered_) bg = mcrf::TermColor::palette(kHoverSlot);
        const bool filled = bg.kind != mcrf::TermColor::Kind::Default;
        int x = 0;    // logical column (before the horizontal scroll)
        int sx = 0;   // screen column reached
        int cur = -1;
        bool wrote_last = false;
        auto put1 = [&](char32_t cp, const mcrf::TermStyle& st, int key) {
            const int wd = W::cellWidth(cp);
            if (wd <= 0) {   // a combining mark goes with the glyph before it
                if (wrote_last) w.codepoint(cp);
                return;
            }
            wrote_last = false;
            if (x >= hs && x + wd - hs <= cols) {
                if (key != cur) {
                    w.style(st);
                    cur = key;
                }
                w.codepoint(cp);
                sx = x + wd - hs;
                wrote_last = true;
            } else if (x < hs && x + wd > hs) {   // a wide glyph cut on the left: blanks
                if (key != cur) {
                    w.style(st);
                    cur = key;
                }
                for (int k = hs; k < x + wd && k - hs < cols; ++k) w.codepoint(U' ');
                sx = std::min(cols, x + wd - hs);
            }
            x += wd;
        };
        // Model text is any string: a control character draws as its picture, never as itself.
        auto put = [&](char32_t cp, const mcrf::TermStyle& st, int key) {
            char32_t pic[2];
            const int n = W::controlPicture(cp, pic);
            if (n == 0) return put1(cp, st, key);
            for (int i = 0; i < n; ++i) put1(pic[i], st, key);
        };
        mcrf::TermStyle base;
        base.bg = bg;
        mcrf::TermStyle guide = base, expander = base, marker = base, label = base, muted = base;
        guide.fg = mcrf::TermColor::palette(kGuideSlot);
        expander.fg = mcrf::TermColor::palette(kExpanderSlot);
        marker.fg = mcrf::TermColor::palette(kMarkerSlot);
        muted.fg = mcrf::TermColor::palette(kMutedSlot);
        if (row.color) label.fg = mcrf::TermColor::fromRgb(*row.color);
        label.bold = row.emphasized;
        // Guides: at level l < depth, a line where the path's node at depth l + 1 has siblings below.
        for (int l = 0; l < vr.depth; ++l) {
            char32_t g = U' ';
            if (guides_) {
                if (l + 1 < vr.depth) g = (vr.last_bits >> (l + 1)) & 1 ? U' ' : mcrf::icons::guide_vertical;
                else g = (vr.last_bits >> vr.depth) & 1 ? mcrf::icons::guide_last : mcrf::icons::guide_branch;
            }
            put(g, guide, 1);
            for (int k = 1; k < indent_; ++k) put(U' ', base, 0);
        }
        put(vr.expandable ? (expanded_.count(vr.key) && model_->hasChildren(vr.key) ? mcrf::icons::collapse
                                                                                  : mcrf::icons::expand)
                          : U' ',
            expander, 2);
        put(U' ', base, 0);
        if (row.checked) {
            put(*row.checked ? mcrf::icons::checked : mcrf::icons::unchecked, label, 3);
            put(U' ', base, 0);
        }
        if (row.backing == mcrf::Backing::Python) {
            put(mcrf::icons::python_backed, marker, 4);
            put(U' ', base, 0);
        } else if (row.backing == mcrf::Backing::CppOnly) {
            put(U' ', base, 0);
            put(U' ', base, 0);
        }
        if (!row.icon.empty()) {
            for (char32_t cp : W::decode(row.icon)) put(cp, label, 3);
            put(U' ', base, 0);
        }
        for (char32_t cp : W::decode(row.label)) put(cp, label, 3);
        if (!row.detail.empty()) {
            put(U' ', base, 0);
            for (char32_t cp : W::decode(row.detail)) put(cp, muted, 5);
        }
        if (filled) {   // the row's background runs to the right edge
            if (cur != 0) w.style(base);
            for (int k = sx; k < cols; ++k) w.codepoint(U' ');
        } else if (sx < cols) {
            w.reset();
            w.eraseToEndOfLine();
        }
        surface_.paintRow(r, w.take());
    }
    surface_.endPaint("\x1b[?25l");
}

void UITreeView::render(mcrf::Vector2f offset, mcrf::render::RenderContext& ctx)
{
    sf::RenderTarget& target = ctx.legacyTarget();   // #755: migration hatch
    if (!visible || !surface_.built()) return;
    try {
        restyle();
        if (paint_dirty_ || (model_ && model_->generation() != built_gen_)) paint();
    } catch (const std::exception& e) {
        reportFailure(e);
        return;
    }
    const mcrf::Theme& t = theme();
    box_.setPosition(position);
    box_.setSize(size_);
    box_.setFillColor(W::faded(focused_ ? t.input_bg_focused : t.input_bg, opacity));
    box_.setOutlineColor(W::faded(focused_ ? t.input_outline_focused : t.input_outline, opacity));
    box_.setOutlineThickness(-t.outline_thickness);
    target.draw(box_, sf::Transform().translate(offset));
    surface_.draw(contentOrigin(), opacity, offset + position, ctx);
}

// ---- callbacks --------------------------------------------------------------------------------

PyObject* UITreeView::pyNode(TreeKey key)
{
    if (!node_model_ || !key) Py_RETURN_NONE;
    return mcrf::treenode_py::pyobject_for(node_model_->node(key));
}

namespace {
bool hasPy(const std::unique_ptr<PyCallable>& c) { return c && !c->isNone(); }
}  // namespace

void UITreeView::callSelect(TreeKey key)
{
    if (hasPy(on_select)) {
        PyRef node(pyNode(key));
        if (!node) {
            mcrf::print_callback_error("TreeView on_select");
            return;
        }
        W::callIgnoringResult(on_select->borrow(), {node.get()}, "TreeView on_select");
    } else if (select_hook) {
        select_hook(key);
    }
}

void UITreeView::userSelect(TreeKey key)
{
    if (key == selected() && selection_.size() == 1) {
        sync();
        keepInView(rowIndex(key));
        return;
    }
    select(key);
    callSelect(selected());
}

int UITreeView::navigationRow() const
{
    // The selected row; a hidden selection's nearest visible ancestor; -1 with nothing selected.
    for (TreeKey k = selected(); k; k = model_->parent(k)) {
        const int i = rowIndex(k);
        if (i >= 0) return i;
    }
    return -1;
}

bool UITreeView::hasActivateHandler() const { return hasPy(on_activate) || static_cast<bool>(activate_hook); }

bool UITreeView::activate(TreeKey key)
{
    if (!key) return false;
    if (hasPy(on_activate)) {
        PyRef node(pyNode(key));
        if (!node) {
            mcrf::print_callback_error("TreeView on_activate");
            return true;
        }
        PyRef cb(Py_NewRef(on_activate->borrow()));
        PyRef r(PyObject_CallOneArg(cb.get(), node.get()));
        if (!r) {
            mcrf::print_callback_error("TreeView on_activate");
            return true;   // a raise counts as handled (the one return rule)
        }
        const int truth = PyObject_IsTrue(r.get());
        if (truth < 0) {
            mcrf::print_callback_error("TreeView on_activate");
            return true;
        }
        return truth == 1;
    }
    return activate_hook ? activate_hook(key) : false;
}

bool UITreeView::callExpand(TreeKey key)
{
    if (hasPy(on_expand)) {
        PyRef node(pyNode(key));
        if (!node) {
            mcrf::print_callback_error("TreeView on_expand");
            return false;
        }
        PyRef cb(Py_NewRef(on_expand->borrow()));
        PyRef r(PyObject_CallOneArg(cb.get(), node.get()));
        if (!r) {
            mcrf::print_callback_error("TreeView on_expand");
            return false;   // a raise cancels the expansion
        }
        return true;
    }
    return expand_hook ? expand_hook(key) : true;
}

void UITreeView::callCollapse(TreeKey key)
{
    if (hasPy(on_collapse)) {
        PyRef node(pyNode(key));
        if (!node) {
            mcrf::print_callback_error("TreeView on_collapse");
            return;
        }
        W::callIgnoringResult(on_collapse->borrow(), {node.get()}, "TreeView on_collapse");
    } else if (collapse_hook) {
        collapse_hook(key);
    }
}

void UITreeView::callCheck(TreeKey key, bool checked)
{
    if (hasPy(on_check)) {
        PyRef node(pyNode(key));
        if (!node) {
            mcrf::print_callback_error("TreeView on_check");
            return;
        }
        W::callIgnoringResult(on_check->borrow(),
                              {node.get(), checked ? Py_True : Py_False}, "TreeView on_check");
    } else if (check_hook) {
        check_hook(key, checked);
    }
}

void UITreeView::toggleCheck(TreeKey key)
{
    const mcrf::TreeRow row = model_->row(key);
    if (!row.checked) return;
    const bool now = !*row.checked;
    // The view only reports the toggle: what a check box does is its owner's (check_hook; the
    // explorer wires it to its TreeInspector). A TreeNode's check state is the node's own, so a
    // node tree flips it first and on_check sees the new value.
    if (node_model_ && !node_model_->setNodeChecked(key, now)) return;
    markPaint();
    callCheck(key, now);
}

// ---- input ------------------------------------------------------------------------------------

unsigned UITreeView::inputInterest() const
{
    using mcrf::inputBit;
    return drawableInterest(pythonHandlers()) | inputBit(InputKind::MouseButton) | inputBit(InputKind::Scroll) |
           inputBit(InputKind::Key) | inputBit(InputKind::FocusIn) | inputBit(InputKind::FocusOut) | mcrf::kHoverKinds;
}

InputResult UITreeView::keyInput(const mcrf::InputEvent& ev)
{
    if (ev.state == mcrf::KeyState::Released || !model_) return InputResult::Pass;
    sync();
    const int n = static_cast<int>(rows_.size());
    if (n == 0) return InputResult::Pass;
    // Up/Down/PageUp/PageDown move from navigationRow(): the selected row, or for a selection
    // hidden by a collapse its nearest visible ancestor's row. With nothing selected, they and
    // Home select the first row. Left/Right/Enter/Space/* act on the selected row only when it is
    // visible: with nothing selected or the selection hidden, they pass.
    const int from = navigationRow();
    const int idx = rowIndex(selected());
    auto go = [&](int i) {
        userSelect(rows_[static_cast<size_t>(std::clamp(i, 0, n - 1))].key);
        return InputResult::Consumed;
    };
    switch (ev.key) {
        case mcrf::Key::Down: return go(from < 0 ? 0 : from + 1);
        case mcrf::Key::Up: return go(from < 0 ? 0 : from - 1);
        case mcrf::Key::Home: return go(0);
        case mcrf::Key::End: return go(n - 1);
        case mcrf::Key::PageDown: return go(from < 0 ? 0 : from + std::max(1, pageRows() - 1));
        case mcrf::Key::PageUp: return go(from < 0 ? 0 : from - std::max(1, pageRows() - 1));
        default: break;
    }
    if (idx < 0) return InputResult::Pass;
    const VisRow vr = rows_[static_cast<size_t>(idx)];
    switch (ev.key) {
        case mcrf::Key::Right:
            if (vr.expandable && !expanded_.count(vr.key)) {
                expand(vr.key);
            } else if (expanded_.count(vr.key)) {
                sync();
                const int i = rowIndex(vr.key);
                if (i + 1 < static_cast<int>(rows_.size()) && rows_[static_cast<size_t>(i + 1)].depth > vr.depth)
                    userSelect(rows_[static_cast<size_t>(i + 1)].key);
            }
            return InputResult::Consumed;
        case mcrf::Key::Left:
            if (expanded_.count(vr.key)) {
                collapse(vr.key);
            } else if (TreeKey p = model_->parent(vr.key)) {
                sync();
                if (rowIndex(p) >= 0) userSelect(p);
            }
            return InputResult::Consumed;
        case mcrf::Key::Multiply:
            expand(vr.key, true);
            return InputResult::Consumed;
        case mcrf::Key::Enter:
            if (!activate(vr.key) && !McRFPy_API::exitPending() && vr.expandable) {
                if (expanded_.count(vr.key)) collapse(vr.key);
                else expand(vr.key);
            }
            return InputResult::Consumed;
        case mcrf::Key::Space: {
            if (!model_->row(vr.key).checked) return InputResult::Pass;
            toggleCheck(vr.key);
            return InputResult::Consumed;
        }
        default:
            return InputResult::Pass;
    }
}

InputResult UITreeView::onInput(const mcrf::InputEvent& ev)
{
    if (inDrag(ev)) return UIDrawable::onInput(ev);   // #730: draggable
    if (ev.kind == InputKind::FocusIn || ev.kind == InputKind::FocusOut) {
        focused_ = ev.kind == InputKind::FocusIn;
        styled_gen_ = 0;   // the selected row's colour follows the focus
        try {
            restyle();
        } catch (const std::exception& e) {
            reportFailure(e);
        }
        return pythonInput(ev);
    }
    if (ev.kind == InputKind::MouseMove || ev.kind == InputKind::MouseEnter || ev.kind == InputKind::MouseExit) {
        const InputResult py = pythonInput(ev);
        const TreeKey h = ev.kind == InputKind::MouseExit || !ev.located ? 0 : keyAt(ev.local);
        if (h != hovered_) {
            hovered_ = h;
            markPaint();
        }
        return py;
    }
    const InputResult py = pythonInput(ev);
    if (py != InputResult::Pass || McRFPy_API::exitPending() || !model_) {
        if (ev.kind == InputKind::MouseButton && ev.button == mcrf::MouseButton::Right &&
            ev.state == mcrf::KeyState::Released)
            right_pressed_ = 0;
        return py;
    }
    try {
        switch (ev.kind) {
            case InputKind::MouseButton: {
                const bool press = ev.state == mcrf::KeyState::Pressed;
                if (ev.button == mcrf::MouseButton::Left) {
                    if (!press) return InputResult::Consumed;   // the press was ours (captured)
                    if (!ev.located) return InputResult::Consumed;
                    const TreeKey k = keyAt(ev.local);
                    if (!k) {   // the press focuses the view; a draggable view is dragged from here
                        startDrag(ev);
                        return InputResult::Consumed;
                    }
                    const VisRow vr = rows_[static_cast<size_t>(rowIndex(k))];
                    const mcrf::TreeRow row = model_->row(k);
                    const RowCols c = columnsOf(vr, row);
                    const mcrf::Vector2i cell = surface_.cellSize();
                    const int cx = static_cast<int>(std::floor((ev.local.x - contentOrigin().x) / cell.x)) + hscroll_;
                    if (vr.expandable && cx == c.expander) {
                        if (expanded_.count(k)) collapse(k);
                        else expand(k);
                    } else if (c.check >= 0 && cx == c.check) {
                        toggleCheck(k);
                    } else {
                        userSelect(k);
                    }
                    return InputResult::Consumed;
                }
                if (ev.button == mcrf::MouseButton::Right) {
                    // The press passes (it takes no capture), so the release can pass too when the
                    // activation is not handled: an ancestor then sees the whole right click.
                    if (press) {
                        const TreeKey k = ev.located ? keyAt(ev.local) : 0;
                        right_pressed_ = hasActivateHandler() ? k : 0;
                        if (right_pressed_) userSelect(k);
                        return InputResult::Pass;
                    }
                    const TreeKey k = right_pressed_;
                    right_pressed_ = 0;
                    if (!k || !ev.over || !ev.located || keyAt(ev.local) != k) return InputResult::Pass;
                    return activate(k) ? InputResult::Consumed : InputResult::Pass;
                }
                return InputResult::Pass;
            }
            case InputKind::Scroll: {
                if (ev.scroll.x != 0.f) {
                    const int before = hscroll_;
                    hscroll_ = std::max(0, hscroll_ + static_cast<int>(std::lround(ev.scroll.x * 4.0f)));
                    if (hscroll_ == before) return InputResult::Pass;
                    markPaint();
                    return InputResult::Consumed;
                }
                wheel_rem_ += -ev.scroll.y * 3.0;
                const int rows = static_cast<int>(wheel_rem_);
                wheel_rem_ -= rows;
                const int before = top_;
                setTopRow(top_ + rows);
                if (top_ == before) {
                    wheel_rem_ = 0.0;
                    return InputResult::Pass;
                }
                return InputResult::Consumed;
            }
            case InputKind::Key:
                return keyInput(ev);
            default:
                return InputResult::Pass;
        }
    } catch (const std::exception& e) {
        reportFailure(e);
        return InputResult::Failed;
    }
}

int UITreeView::traverseOwned(visitproc visit, void* arg)
{
    MCRF_VISIT(UIDrawable::traverseOwned(visit, arg));
    MCRF_VISIT(mcrf::visit_callable(on_select, visit, arg));
    MCRF_VISIT(mcrf::visit_callable(on_activate, visit, arg));
    MCRF_VISIT(mcrf::visit_callable(on_expand, visit, arg));
    MCRF_VISIT(mcrf::visit_callable(on_collapse, visit, arg));
    MCRF_VISIT(mcrf::visit_callable(on_check, visit, arg));
    if (node_model_ && model_.use_count() == 1) MCRF_VISIT(node_model_->traverseRoot(visit, arg));
    return 0;
}

void UITreeView::clearOwned()
{
    UIDrawable::clearOwned();
    on_select.reset();
    on_activate.reset();
    on_expand.reset();
    on_collapse.reset();
    on_check.reset();
    if (node_model_ && model_.use_count() == 1) node_model_->clearRoot();
}

// =============================================================================================
// Python API
// =============================================================================================

namespace {

UITreeView* view_of(PyObject* self)
{
    auto* o = reinterpret_cast<PyUITreeViewObject*>(self);
    if (!o->data) {
        PyErr_SetString(PyExc_RuntimeError, "TreeView is not initialized");
        return nullptr;
    }
    return o->data.get();
}

std::shared_ptr<UITreeView> view_shared(PyObject* self)
{
    return view_of(self) ? reinterpret_cast<PyUITreeViewObject*>(self)->data : nullptr;
}

// The view's NodeTreeModel, or nullptr with an error set (a C++ view of another model).
mcrf::NodeTreeModel* nodes_of(UITreeView* v)
{
    if (!v) return nullptr;
    if (!v->nodeModel()) PyErr_SetString(PyExc_TypeError, "this TreeView shows an engine model, not TreeNodes");
    return v->nodeModel();
}

// The key of a TreeNode in this view's tree, or 0 with a ValueError / TypeError set.
TreeKey key_of(UITreeView* v, PyObject* node_obj, const char* what)
{
    auto node = mcrf::treenode_py::from_arg(node_obj, what);
    if (!node) return 0;
    auto* nm = nodes_of(v);
    if (!nm) return 0;
    const TreeKey k = nm->keyOf(node);
    if (!k) PyErr_Format(PyExc_ValueError, "%s: the node is not a row of this TreeView", what);
    return k;
}

PyObject* get_root(PyObject* self, void*)
{
    auto* nm = nodes_of(view_of(self));
    return nm ? mcrf::treenode_py::pyobject_for(nm->root()) : nullptr;
}

bool root_from(PyObject* value, std::shared_ptr<mcrf::TreeNode>& out)
{
    if (value == Py_None) {
        out.reset();
        return true;
    }
    out = mcrf::treenode_py::from_arg(value, "root");
    return static_cast<bool>(out);
}

int set_root(PyObject* self, PyObject* value, void*)
{
    auto* v = view_of(self);
    if (!v || W::refuseDelete(value, "root")) return -1;
    std::shared_ptr<mcrf::TreeNode> n;
    auto* nm = nodes_of(v);
    if (!nm || !root_from(value, n)) return -1;
    nm->setRoot(n);
    v->select(0);
    return 0;
}

PyObject* get_show_root(PyObject* self, void*)
{
    auto* nm = nodes_of(view_of(self));
    return nm ? PyBool_FromLong(nm->showRoot()) : nullptr;
}

int set_show_root(PyObject* self, PyObject* value, void*)
{
    auto* v = view_of(self);
    bool on;
    auto* nm = nodes_of(v);
    if (!nm || W::refuseDelete(value, "show_root") || !W::pyBool(value, on, "show_root")) return -1;
    nm->setShowRoot(on);
    return 0;
}

PyObject* get_indent(PyObject* self, void*)
{
    auto* v = view_of(self);
    return v ? PyLong_FromLong(v->indent()) : nullptr;
}

bool indent_from(PyObject* value, int& out)
{
    if (!PyLong_Check(value) || PyBool_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "indent must be an int");
        return false;
    }
    const long n = PyLong_AsLong(value);
    if (n == -1 && PyErr_Occurred()) return false;
    if (n < 1 || n > 16) {
        PyErr_SetString(PyExc_ValueError, "indent must be 1 to 16 cells");
        return false;
    }
    out = static_cast<int>(n);
    return true;
}

int set_indent(PyObject* self, PyObject* value, void*)
{
    auto* v = view_of(self);
    int n;
    if (!v || W::refuseDelete(value, "indent") || !indent_from(value, n)) return -1;
    v->setIndent(n);
    return 0;
}

PyObject* get_guides(PyObject* self, void*)
{
    auto* v = view_of(self);
    return v ? PyBool_FromLong(v->guides()) : nullptr;
}

int set_guides(PyObject* self, PyObject* value, void*)
{
    auto* v = view_of(self);
    bool on;
    if (!v || W::refuseDelete(value, "guides") || !W::pyBool(value, on, "guides")) return -1;
    v->setGuides(on);
    return 0;
}

PyObject* get_selected(PyObject* self, void*)
{
    auto* v = view_of(self);
    auto* nm = nodes_of(v);
    if (!nm) return nullptr;
    v->sync();
    return mcrf::treenode_py::pyobject_for(nm->node(v->selected()));
}

int set_selected(PyObject* self, PyObject* value, void*)
{
    auto keep = view_shared(self);
    if (!keep || W::refuseDelete(value, "selected")) return -1;
    if (value == Py_None) {
        keep->select(0);
        return 0;
    }
    const TreeKey k = key_of(keep.get(), value, "selected");
    if (!k) return -1;
    keep->reveal(k);
    if (McRFPy_API::propagatePendingExit()) return -1;
    keep->select(k);
    return 0;
}

PyObject* get_cell_size(PyObject* self, void*)
{
    auto* v = view_of(self);
    if (!v) return nullptr;
    const mcrf::Vector2i c = v->cellSize();
    return PyVector(mcrf::Vector2f(static_cast<float>(c.x), static_cast<float>(c.y))).pyObject();
}

PyObject* get_visible_rows(PyObject* self, void*)
{
    auto* v = view_of(self);
    return v ? PyLong_FromLong(v->visibleRowCount()) : nullptr;
}

PyObject* get_scroll_row(PyObject* self, void*)
{
    auto* v = view_of(self);
    if (!v) return nullptr;
    v->sync();
    return PyLong_FromLong(v->topRow());
}

int set_scroll_row(PyObject* self, PyObject* value, void*)
{
    auto* v = view_of(self);
    if (!v || W::refuseDelete(value, "scroll_row")) return -1;
    if (!PyLong_Check(value) || PyBool_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "scroll_row must be an int");
        return -1;
    }
    const long n = PyLong_AsLong(value);
    if (n == -1 && PyErr_Occurred()) return -1;
    v->setTopRow(static_cast<int>(std::clamp<long>(n, 0, 1L << 30)));
    return 0;
}

#define TREE_CALLABLE(NAME)                                                                     \
    PyObject* get_##NAME(PyObject* self, void*)                                                 \
    {                                                                                           \
        auto* v = view_of(self);                                                                \
        return v ? W::getCallable(v->NAME) : nullptr;                                           \
    }                                                                                           \
    int set_##NAME(PyObject* self, PyObject* value, void*)                                      \
    {                                                                                           \
        auto* v = view_of(self);                                                                \
        if (!v || W::refuseDelete(value, #NAME)) return -1;                                     \
        return W::setCallable(v->NAME, value, #NAME) ? 0 : -1;                                  \
    }

TREE_CALLABLE(on_select)
TREE_CALLABLE(on_activate)
TREE_CALLABLE(on_expand)
TREE_CALLABLE(on_collapse)
TREE_CALLABLE(on_check)
#undef TREE_CALLABLE

PyObject* get_theme(PyObject* self, void*)
{
    auto* v = view_of(self);
    return v ? W::themeToPython(v->own_theme) : nullptr;
}

int set_theme(PyObject* self, PyObject* value, void*)
{
    auto* v = view_of(self);
    if (!v || W::refuseDelete(value, "theme") || !W::themeFromPython(value, v->own_theme)) return -1;
    v->fontChanged();
    return 0;
}

PyObject* get_font(PyObject* self, void*)
{
    auto* v = view_of(self);
    return v ? W::fontToPython(v->font_choice) : nullptr;
}

int set_font(PyObject* self, PyObject* value, void*)
{
    auto* v = view_of(self);
    if (!v || W::refuseDelete(value, "font") || !W::fontFromPython(value, v->font_choice)) return -1;
    try {
        v->fontChanged();
    } catch (const std::exception& e) {
        PyErr_Format(PyExc_RuntimeError, "TreeView: %s", e.what());
        return -1;
    }
    return 0;
}

PyObject* get_font_size(PyObject* self, void*)
{
    auto* v = view_of(self);
    return v ? W::fontSizeToPython(v->font_choice) : nullptr;
}

int set_font_size(PyObject* self, PyObject* value, void*)
{
    auto* v = view_of(self);
    if (!v || W::refuseDelete(value, "font_size") || !W::fontSizeFromPython(value, v->font_choice)) return -1;
    try {
        v->fontChanged();
    } catch (const std::exception& e) {
        PyErr_Format(PyExc_RuntimeError, "TreeView: %s", e.what());
        return -1;
    }
    return 0;
}

PyObject* py_expanded(PyObject* self, PyObject* node)
{
    auto* v = view_of(self);
    if (!v) return nullptr;
    const TreeKey k = key_of(v, node, "expanded()");
    if (!k) return nullptr;
    return PyBool_FromLong(v->isExpanded(k));
}

bool node_and_all(PyObject* self, PyObject* args, PyObject* kwds, const char* fn, TreeKey& key, bool& all)
{
    static const char* kwlist[] = {"node", "all", nullptr};
    PyObject* node;
    int a = 0;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "O|p", const_cast<char**>(kwlist), &node, &a)) return false;
    auto* v = view_of(self);
    if (!v) return false;
    key = key_of(v, node, fn);
    all = a != 0;
    return key != 0;
}

PyObject* py_expand(PyObject* self, PyObject* args, PyObject* kwds)
{
    TreeKey k;
    bool all;
    if (McRFPy_API::propagatePendingExit() || !node_and_all(self, args, kwds, "expand()", k, all)) return nullptr;
    auto keep = view_shared(self);
    const bool done = keep->expand(k, all);
    if (McRFPy_API::propagatePendingExit()) return nullptr;
    return PyBool_FromLong(done);
}

PyObject* py_collapse(PyObject* self, PyObject* args, PyObject* kwds)
{
    TreeKey k;
    bool all;
    if (McRFPy_API::propagatePendingExit() || !node_and_all(self, args, kwds, "collapse()", k, all)) return nullptr;
    auto keep = view_shared(self);
    keep->collapse(k, all);
    if (McRFPy_API::propagatePendingExit()) return nullptr;
    Py_RETURN_NONE;
}

PyObject* py_reveal(PyObject* self, PyObject* node)
{
    if (McRFPy_API::propagatePendingExit()) return nullptr;
    auto keep = view_shared(self);
    if (!keep) return nullptr;
    const TreeKey k = key_of(keep.get(), node, "reveal()");
    if (!k) return nullptr;
    keep->reveal(k);
    if (McRFPy_API::propagatePendingExit()) return nullptr;
    Py_RETURN_NONE;
}

PyObject* py_scroll_to(PyObject* self, PyObject* node)
{
    auto* v = view_of(self);
    if (!v) return nullptr;
    const TreeKey k = key_of(v, node, "scroll_to()");
    if (!k) return nullptr;
    v->scrollTo(k);
    Py_RETURN_NONE;
}

PyObject* py_node_at(PyObject* self, PyObject* args)
{
    auto* v = view_of(self);
    if (!v) return nullptr;
    PyObject* pos_obj;
    if (!PyArg_ParseTuple(args, "O", &pos_obj)) return nullptr;
    mcrf::Vector2f p;
    if (!mcrf::to_vector2f(pos_obj, p, "pos")) return nullptr;
    auto* nm = nodes_of(v);
    // Game coordinates, as on_click's pos: the one chain the click test uses (#730).
    return nm ? mcrf::treenode_py::pyobject_for(nm->node(v->keyAt(v->globalToLocal(p)))) : nullptr;
}

}  // namespace

typedef PyUITreeViewObject PyObjectType;

PyGetSetDef UITreeView::getsetters[] = {
    MCRF_WIDGET_GETSETTERS(UITREEVIEW, "TreeView"),
    {"root", get_root, set_root,
     MCRF_PROPERTY(root, "The tree (TreeNode | None). Assigning moves the node here from its old parent."), nullptr},
    {"show_root", get_show_root, set_show_root,
     MCRF_PROPERTY(show_root, "Show the root as a row (bool); False shows its children at the top level."), nullptr},
    {"indent", get_indent, set_indent, MCRF_PROPERTY(indent, "Cells per level (int, 1 to 16)."), nullptr},
    {"guides", get_guides, set_guides, MCRF_PROPERTY(guides, "Draw guide lines (bool)."), nullptr},
    {"selected", get_selected, set_selected,
     MCRF_PROPERTY(selected, "The selected node (TreeNode | None). Setting it expands its ancestors and scrolls it "
                             "into view, without calling on_select. If the selected node leaves the tree, nothing is "
                             "selected (None; no on_select); collapsing an ancestor keeps it selected, hidden."),
     nullptr},
    {"visible_rows", get_visible_rows, nullptr,
     MCRF_PROPERTY(visible_rows, "How many rows the expanded tree has (int, read-only), on screen or not."), nullptr},
    {"cell_size", get_cell_size, nullptr,
     MCRF_PROPERTY(cell_size, "Size of one character cell in pixels (Vector, read-only); a row is one cell high. "
                              "The cells start theme.padding pixels inside the top-left corner."),
     nullptr},
    {"scroll_row", get_scroll_row, set_scroll_row,
     MCRF_PROPERTY(scroll_row, "The first row shown (int). Clamped; it stays on the same node when rows appear above."),
     nullptr},
    {"on_select", get_on_select, set_on_select,
     MCRF_PROPERTY(on_select, "Called as on_select(node) when the user changes the selection: a click, the arrow keys, "
                              "Home/End, PageUp/PageDown (Callable | None). Never for `selected = x`, a collapse, or the "
                              "selected node's removal."),
     nullptr},
    {"on_activate", get_on_activate, set_on_activate,
     MCRF_PROPERTY(on_activate, "Called as on_activate(node) on a right click on a row or Enter (Callable | None). "
                                "A falsy return lets Enter toggle the expansion and a right click pass on."),
     nullptr},
    {"on_expand", get_on_expand, set_on_expand,
     MCRF_PROPERTY(on_expand, "Called as on_expand(node) before a node expands (Callable | None), from a click, a "
                              "key or expand(); fill a lazy node's children here. A raise cancels the expansion."),
     nullptr},
    {"on_collapse", get_on_collapse, set_on_collapse,
     MCRF_PROPERTY(on_collapse, "Called as on_collapse(node) after a node collapses (Callable | None)."), nullptr},
    {"on_check", get_on_check, set_on_check,
     MCRF_PROPERTY(on_check, "Called as on_check(node, checked) after the user toggles a check box (Callable | None)."),
     nullptr},
    {"theme", get_theme, set_theme,
     MCRF_PROPERTY(theme, "This widget's own theme (Theme | None). None uses the global mcrfpy.theme."), nullptr},
    {"font", get_font, set_font, MCRF_PROPERTY(font, "Font override (Font | None). None uses the theme's."), nullptr},
    {"font_size", get_font_size, set_font_size,
     MCRF_PROPERTY(font_size, "Size override in pixels (int | None). None uses the theme's."), nullptr},
    {NULL}
};

PyMethodDef UITreeView::methods[] = {
    UIDRAWABLE_METHODS,
    {"expanded", (PyCFunction)py_expanded, METH_O,
     MCRF_METHOD(TreeView, expanded,
         MCRF_SIG("(node: TreeNode)", "bool"),
         MCRF_DESC("Whether the node is expanded."),
         MCRF_RAISES("ValueError", "The node is not a row of this TreeView"))},
    {"expand", (PyCFunction)py_expand, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(TreeView, expand,
         MCRF_SIG("(node: TreeNode, all: bool = False)", "bool"),
         MCRF_DESC("Expand the node (all: and everything below it), calling on_expand first."),
         MCRF_RETURNS("False if it has no children or on_expand raised")
         MCRF_RAISES("ValueError", "The node is not a row of this TreeView"))},
    {"collapse", (PyCFunction)py_collapse, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(TreeView, collapse,
         MCRF_SIG("(node: TreeNode, all: bool = False)", "None"),
         MCRF_DESC("Collapse the node (all: and everything below it), calling on_collapse after."),
         MCRF_RAISES("ValueError", "The node is not a row of this TreeView"))},
    {"reveal", (PyCFunction)py_reveal, METH_O,
     MCRF_METHOD(TreeView, reveal,
         MCRF_SIG("(node: TreeNode)", "None"),
         MCRF_DESC("Expand the node's ancestors and scroll it into view."),
         MCRF_RAISES("ValueError", "The node is not in this TreeView's tree"))},
    {"scroll_to", (PyCFunction)py_scroll_to, METH_O,
     MCRF_METHOD(TreeView, scroll_to,
         MCRF_SIG("(node: TreeNode)", "None"),
         MCRF_DESC("Scroll the least that shows the node's row (if it is shown: its ancestors are expanded)."),
         MCRF_RAISES("ValueError", "The node is not in this TreeView's tree"))},
    {"node_at", (PyCFunction)py_node_at, METH_VARARGS,
     MCRF_METHOD(TreeView, node_at,
         MCRF_SIG("(pos: Vector)", "TreeNode | None"),
         MCRF_DESC("The node of the row at pos, in game coordinates as on_click receives it (None: no row there)."),
         MCRF_NOTE("Use view.to_global(local) for a point relative to the view's top-left."))},
    {NULL}
};

PyObject* UITreeView::repr(PyUITreeViewObject* self)
{
    std::ostringstream ss;
    auto& d = self->data;
    if (!d) ss << "<TreeView (invalid internal object)>";
    else ss << "<TreeView pos=(" << d->position.x << ", " << d->position.y << ") size=(" << d->size_.x << ", "
            << d->size_.y << ") " << d->visibleRowCount() << " rows>";
    const std::string s = ss.str();
    return PyUnicode_DecodeUTF8(s.data(), static_cast<Py_ssize_t>(s.size()), "replace");
}

int UITreeView::init(PyUITreeViewObject* self, PyObject* args, PyObject* kwds)
{
    PyObject *pos_obj = nullptr, *size_obj = nullptr, *root_obj = nullptr, *show_root_obj = nullptr,
             *indent_obj = nullptr, *guides_obj = nullptr, *sel_obj = nullptr, *act_obj = nullptr, *exp_obj = nullptr,
             *col_obj = nullptr, *chk_obj = nullptr, *theme_obj = nullptr, *font_obj = nullptr, *font_size_obj = nullptr;
    PyObject* click = nullptr;
    int visible = 1;
    double opacity = 1.0;
    int z_index = 0;
    const char* name = nullptr;
    PyObject* align = nullptr;
    double margin = 0.0, horiz_margin = -1.0, vert_margin = -1.0;
    PyObject* parent = nullptr;
    static const char* kwlist[] = {
        "pos", "size", "root", "show_root", "indent", "guides", "on_select", "on_activate", "on_expand", "on_collapse",
        "on_check", "theme", "font", "font_size", "on_click", "visible", "opacity", "z_index", "name", "align",
        "margin", "horiz_margin", "vert_margin", "parent", nullptr};
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|OOOOOOOOOOOOOOOpdizOdddO", const_cast<char**>(kwlist), &pos_obj,
                                     &size_obj, &root_obj, &show_root_obj, &indent_obj, &guides_obj, &sel_obj,
                                     &act_obj, &exp_obj, &col_obj, &chk_obj, &theme_obj, &font_obj, &font_size_obj,
                                     &click, &visible, &opacity, &z_index, &name, &align, &margin, &horiz_margin,
                                     &vert_margin, &parent))
        return -1;
    if (!mcrf::require_finite(opacity, "opacity") || !mcrf::require_finite(margin, "margin") ||
        !mcrf::require_finite(horiz_margin, "horiz_margin") || !mcrf::require_finite(vert_margin, "vert_margin"))
        return -1;
    auto& d = self->data;
    PyObject* me = reinterpret_cast<PyObject*>(self);
    mcrf::Vector2f pos{0.f, 0.f}, size = d->size_;
    if (pos_obj && pos_obj != Py_None && !mcrf::to_vector2f(pos_obj, pos, "pos")) return -1;
    if (size_obj && size_obj != Py_None) {
        if (!mcrf::to_vector2f(size_obj, size, "size")) return -1;
        if (size.x < 0 || size.y < 0) {
            PyErr_SetString(PyExc_ValueError, "size must not be negative");
            return -1;
        }
    }
    std::shared_ptr<mcrf::TreeNode> root;
    if (root_obj && !root_from(root_obj, root)) return -1;
    bool show_root = false, guides = true;
    int indent = 2;
    if (show_root_obj && !W::pyBool(show_root_obj, show_root, "show_root")) return -1;
    if (guides_obj && !W::pyBool(guides_obj, guides, "guides")) return -1;
    if (indent_obj && !indent_from(indent_obj, indent)) return -1;
    std::shared_ptr<mcrf::Theme> theme;
    if (!W::themeFromPython(theme_obj, theme)) return -1;
    W::FontChoice fc;
    if (!W::fontFromPython(font_obj, fc) || !W::fontSizeFromPython(font_size_obj, fc)) return -1;
    struct Cb { PyObject* obj; std::unique_ptr<PyCallable>* slot; const char* name; };
    const Cb cbs[] = {{sel_obj, &d->on_select, "on_select"}, {act_obj, &d->on_activate, "on_activate"},
                      {exp_obj, &d->on_expand, "on_expand"}, {col_obj, &d->on_collapse, "on_collapse"},
                      {chk_obj, &d->on_check, "on_check"}};
    for (const auto& cb : cbs)
        if (cb.obj && cb.obj != Py_None && !PyCallable_Check(cb.obj)) {
            PyErr_Format(PyExc_TypeError, "%s must be callable or None", cb.name);
            return -1;
        }
    if (click && click != Py_None && !PyCallable_Check(click)) {
        PyErr_SetString(PyExc_TypeError, "on_click must be callable");
        return -1;
    }
    // Everything parsed: apply.
    d->position = pos;
    d->own_theme = theme;
    d->font_choice = fc;
    d->setIndent(indent);
    d->setGuides(guides);
    try {
        d->resize(size.x, size.y);
        d->fontChanged();
    } catch (const std::exception& e) {
        PyErr_Format(PyExc_RuntimeError, "TreeView: %s", e.what());
        return -1;
    }
    d->nodeModel()->setShowRoot(show_root);
    d->nodeModel()->setRoot(root);
    for (const auto& cb : cbs)
        if (cb.obj && !W::setCallable(*cb.slot, cb.obj, cb.name)) return -1;
    if (click && click != Py_None) d->click_register(click);
    d->visible = visible != 0;
    d->assignOpacity(static_cast<float>(opacity));
    d->initZIndex(z_index, args, kwds, kwlist);
    if (name) d->name = name;
    UIDRAWABLE_PROCESS_ALIGNMENT(d, align, margin, horiz_margin, vert_margin);
    if (mcrf::register_wrapper(d->serial_number, me) < 0) return -1;
    d->is_python_subclass = (PyObject*)Py_TYPE(self) != (PyObject*)&mcrfpydef::PyUITreeViewType;
    UIDRAWABLE_ATTACH_TO_PARENT(parent, self);
    return 0;
}
