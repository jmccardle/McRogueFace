#include "widgets/UIScrollView.h"
#include "McRFPy_API.h"
#include "McRFPy_Doc.h"
#include "PyVector.h"
#include "PyWrap.h"
#include "Theme.h"
#include "UICollection.h"
#include "widgets/WidgetCommon.h"
#include <algorithm>
#include <cmath>
#include <sstream>

using mcrf::InputKind;
using mcrf::InputResult;
using mcrf::PyRef;
namespace W = mcrf::widgets;

UIScrollView::UIScrollView()
{
    clip_children = true;
}

float UIScrollView::barThickness() const
{
    return std::max(6.f, 2.f * mcrf::theme()->padding);
}

mcrf::Vector2f UIScrollView::contentSize() const
{
    mcrf::Vector2f ext{0.f, 0.f};
    for (const auto& c : *children) {
        if (!c || !c->visible) continue;
        // What is drawn (#812): a turned child, or one with an origin, extends where it is drawn,
        // which is also where scrollTo() looks for it.
        const mcrf::FloatRect b = c->drawnBounds();
        ext.x = std::max(ext.x, b.left + b.width);
        ext.y = std::max(ext.y, b.top + b.height);
    }
    return ext;
}

UIScrollView::Layout UIScrollView::layoutNow() const
{
    Layout l;
    l.content = contentSize();
    const mcrf::Vector2f box_size = box.getSize();
    const float t = barThickness();
    if (bars == Bars::Always) {
        l.v = l.h = true;
    } else if (bars == Bars::Auto) {
        l.v = l.content.y > box_size.y;
        l.h = l.content.x > box_size.x - (l.v ? t : 0.f);
        if (l.h && !l.v) l.v = l.content.y > box_size.y - t;
    }
    l.viewport = {std::max(0.f, box_size.x - (l.v ? t : 0.f)), std::max(0.f, box_size.y - (l.h ? t : 0.f))};
    l.max = {std::max(0.f, l.content.x - l.viewport.x), std::max(0.f, l.content.y - l.viewport.y)};
    return l;
}

mcrf::Vector2f UIScrollView::maxScroll() const { return layoutNow().max; }
mcrf::Vector2f UIScrollView::viewportSize() const { return layoutNow().viewport; }

mcrf::Vector2f UIScrollView::scroll() const
{
    const mcrf::Vector2f m = maxScroll();
    return {std::clamp(scroll_.x, 0.f, m.x), std::clamp(scroll_.y, 0.f, m.y)};
}

void UIScrollView::setScroll(mcrf::Vector2f s)
{
    const mcrf::Vector2f m = maxScroll();
    s = {std::clamp(std::round(s.x), 0.f, m.x), std::clamp(std::round(s.y), 0.f, m.y)};
    if (s == scroll_) return;
    scroll_ = s;
    markContentDirty();   // the children are drawn into the clip texture at the new offset
}

bool UIScrollView::scrollTo(const UIDrawable& d)
{
    if (&d == this || !W::isWithin(d, *this)) return false;
    // d's drawn box in this view's children space (its content, unscrolled), through every
    // placement between them (#812): an ancestor's rotation and origin, a nested ScrollView's
    // scroll, a Grid's camera, and d's own turn. The view's own placement is outside that space.
    const mcrf::FloatRect r = d.boundsUnder(d.localToAncestorAffine(this));
    const Layout l = layoutNow();
    mcrf::Vector2f s = scroll();
    auto axis = [](float lo, float size, float view, float cur) {
        if (size >= view || lo < cur) return lo;            // too big: its start; above: up to it
        if (lo + size > cur + view) return lo + size - view;
        return cur;
    };
    s.x = axis(r.left, r.width, l.viewport.x, s.x);
    s.y = axis(r.top, r.height, l.viewport.y, s.y);
    setScroll(s);
    return true;
}

bool UIScrollView::barRects(const Layout& l, int axis, mcrf::FloatRect& track, mcrf::FloatRect& thumb) const
{
    const mcrf::Vector2f box_size = box.getSize();
    const float t = barThickness();
    if (axis == 1) {
        if (!l.v) return false;
        track = {box_size.x - t, 0.f, t, box_size.y - (l.h ? t : 0.f)};
    } else {
        if (!l.h) return false;
        track = {0.f, box_size.y - t, box_size.x - (l.v ? t : 0.f), t};
    }
    const float len = axis == 1 ? track.height : track.width;
    const float content = axis == 1 ? l.content.y : l.content.x;
    const float view = axis == 1 ? l.viewport.y : l.viewport.x;
    const float max = axis == 1 ? l.max.y : l.max.x;
    const float cur = std::clamp(axis == 1 ? scroll_.y : scroll_.x, 0.f, max);
    float thumb_len = content > view && content > 0.f ? std::max(2.f * t, len * view / content) : len;
    thumb_len = std::min(thumb_len, len);
    const float at = max > 0.f ? (len - thumb_len) * cur / max : 0.f;
    thumb = axis == 1 ? mcrf::FloatRect{track.left, track.top + at, t, thumb_len}
                      : mcrf::FloatRect{track.left + at, track.top, thumb_len, t};
    return true;
}

bool UIScrollView::childrenHitAt(mcrf::Vector2f local) const
{
    const Layout l = layoutNow();
    mcrf::FloatRect track, thumb;
    for (int axis = 0; axis < 2; ++axis)
        if (barRects(l, axis, track, thumb) && track.contains(local)) return false;
    return true;
}

void UIScrollView::dragThumbTo(const Layout& l, mcrf::Vector2f local)
{
    mcrf::FloatRect track, thumb;
    if (drag_axis_ < 0 || !barRects(l, drag_axis_, track, thumb)) return;
    const bool v = drag_axis_ == 1;
    const float len = v ? track.height : track.width;
    const float thumb_len = v ? thumb.height : thumb.width;
    const float start = (v ? local.y - track.top : local.x - track.left) - drag_grab_;
    const float room = len - thumb_len;
    const float frac = room > 0.f ? std::clamp(start / room, 0.f, 1.f) : 0.f;
    mcrf::Vector2f s = scroll();
    (v ? s.y : s.x) = frac * (v ? l.max.y : l.max.x);
    setScroll(s);
}

void UIScrollView::resize(float w, float h)
{
    UIFrame::resize(w, h);
    setScroll(scroll_);   // the viewport changed: clamp (marks dirty if it moved)
}

void UIScrollView::render(mcrf::Vector2f offset, mcrf::render::RenderContext& ctx)
{
    if (!visible) return;
    const Layout l = layoutNow();
    // The scroll is clamped where it or the viewport changes (setScroll, resize, scrollbars). The
    // content can also shrink under it (a child resized, moved or removed): that change already
    // marked this view and its ancestors dirty on its way up, so here the clip texture only has to
    // redraw at the clamped offset: this view's own flag, no walk up the tree during a draw.
    const mcrf::Vector2f clamped{std::clamp(scroll_.x, 0.f, l.max.x), std::clamp(scroll_.y, 0.f, l.max.y)};
    if (clamped != scroll_) {
        scroll_ = clamped;
        render_dirty = true;
    }
    UIFrame::render(offset, ctx);
    const mcrf::Theme& t = *mcrf::theme();
    const mcrf::render::Affine2D xf = drawAffine(offset);
    mcrf::FloatRect track, thumb;
    for (int axis = 0; axis < 2; ++axis) {
        if (!barRects(l, axis, track, thumb)) continue;
        bar_.setPosition(position + mcrf::Vector2f(track.left, track.top));
        bar_.setSize({track.width, track.height});
        bar_.setFillColor(W::faded(t.scrollbar, opacity));
        bar_.draw(ctx, xf);
        bar_.setPosition(position + mcrf::Vector2f(thumb.left, thumb.top));
        bar_.setSize({thumb.width, thumb.height});
        bar_.setFillColor(W::faded(t.scrollbar_thumb, opacity));
        bar_.draw(ctx, xf);
    }
}

unsigned UIScrollView::inputInterest() const
{
    using mcrf::inputBit;
    // The wheel, and the scrollbars' presses and captured drags.
    return UIFrame::inputInterest() | inputBit(InputKind::Scroll) | inputBit(InputKind::MouseButton) |
           inputBit(InputKind::MouseMove);
}

InputResult UIScrollView::onInput(const mcrf::InputEvent& ev)
{
    if (inDrag(ev)) return UIDrawable::onInput(ev);   // #730: draggable
    const InputResult py = pythonInput(ev);
    if (py != InputResult::Pass || McRFPy_API::exitPending()) {
        if (ev.kind == InputKind::MouseButton && ev.state != mcrf::KeyState::Pressed) drag_axis_ = -1;
        return py;
    }
    switch (ev.kind) {
        case InputKind::Scroll: {
            const float step = static_cast<float>(mcrf::theme()->font_size) * 3.f;
            const mcrf::Vector2f before = scroll();
            setScroll(before + mcrf::Vector2f(ev.scroll.x * step, -ev.scroll.y * step));
            return scroll() != before ? InputResult::Consumed : InputResult::Pass;   // at an end: passes
        }
        case InputKind::MouseButton: {
            if (ev.button != mcrf::MouseButton::Left) return InputResult::Pass;
            if (ev.state != mcrf::KeyState::Pressed) {
                if (drag_axis_ < 0) return InputResult::Pass;
                drag_axis_ = -1;
                return InputResult::Consumed;
            }
            const Layout l = layoutNow();
            mcrf::FloatRect track, thumb;
            for (int axis = 0; axis < 2; ++axis) {
                if (!barRects(l, axis, track, thumb) || !track.contains(ev.local)) continue;
                const bool v = axis == 1;
                drag_axis_ = axis;
                if (thumb.contains(ev.local)) {
                    drag_grab_ = v ? ev.local.y - thumb.top : ev.local.x - thumb.left;
                } else {   // on the track: the thumb's centre jumps there, then drags
                    drag_grab_ = (v ? thumb.height : thumb.width) / 2.f;
                    dragThumbTo(l, ev.local);
                }
                return InputResult::Consumed;   // captures (#590)
            }
            return startDrag(ev);   // off the bars: a draggable view is dragged (else Pass)
        }
        case InputKind::MouseMove:
            if (drag_axis_ >= 0 && ev.located) dragThumbTo(layoutNow(), ev.local);
            return InputResult::Pass;
        default:
            return InputResult::Pass;
    }
}

// =============================================================================================
// Python API
// =============================================================================================

namespace {

UIScrollView* view_of(PyObject* self)
{
    auto* o = reinterpret_cast<PyUIFrameObject*>(self);
    if (!o->data) {
        PyErr_SetString(PyExc_RuntimeError, "ScrollView is not initialized");
        return nullptr;
    }
    return static_cast<UIScrollView*>(o->data.get());
}

PyObject* vec(mcrf::Vector2f v)
{
    return PyObject_CallFunction((PyObject*)&mcrfpydef::PyVectorType, "ff", v.x, v.y);
}

PyObject* sv_get_scroll(PyObject* self, void*)
{
    auto* v = view_of(self);
    return v ? vec(v->scroll()) : nullptr;
}

int sv_set_scroll(PyObject* self, PyObject* value, void*)
{
    auto* v = view_of(self);
    if (!v || W::refuseDelete(value, "scroll")) return -1;
    mcrf::Vector2f s;
    if (!mcrf::to_vector2f(value, s, "scroll")) return -1;
    v->setScroll(s);
    return 0;
}

PyObject* get_max_scroll(PyObject* self, void*)
{
    auto* v = view_of(self);
    return v ? vec(v->maxScroll()) : nullptr;
}

PyObject* get_content_size(PyObject* self, void*)
{
    auto* v = view_of(self);
    return v ? vec(v->contentSize()) : nullptr;
}

PyObject* get_viewport_size(PyObject* self, void*)
{
    auto* v = view_of(self);
    return v ? vec(v->viewportSize()) : nullptr;
}

const char* bars_name(UIScrollView::Bars b)
{
    switch (b) {
        case UIScrollView::Bars::Always: return "always";
        case UIScrollView::Bars::Never: return "never";
        default: return "auto";
    }
}

bool bars_from(PyObject* value, UIScrollView::Bars& out)
{
    std::string s;
    if (!W::pyString(value, s, "scrollbars")) return false;
    if (s == "auto") out = UIScrollView::Bars::Auto;
    else if (s == "always") out = UIScrollView::Bars::Always;
    else if (s == "never") out = UIScrollView::Bars::Never;
    else {
        PyErr_Format(PyExc_ValueError, "scrollbars must be 'auto', 'always' or 'never', not '%s'", s.c_str());
        return false;
    }
    return true;
}

PyObject* get_scrollbars(PyObject* self, void*)
{
    auto* v = view_of(self);
    return v ? PyUnicode_FromString(bars_name(v->bars)) : nullptr;
}

int set_scrollbars(PyObject* self, PyObject* value, void*)
{
    auto* v = view_of(self);
    if (!v || W::refuseDelete(value, "scrollbars") || !bars_from(value, v->bars)) return -1;
    v->setScroll(v->scroll());   // the viewport may have changed
    v->markContentDirty();
    return 0;
}

PyObject* sv_get_clip_children(PyObject* self, void*)
{
    auto* v = view_of(self);
    return v ? PyBool_FromLong(v->clip_children) : nullptr;
}

PyObject* py_scroll_to(PyObject* self, PyObject* arg)
{
    auto* v = view_of(self);
    if (!v) return nullptr;
    auto d = UICollection::drawable_from(arg);
    if (!d) {
        PyErr_Format(PyExc_TypeError, "scroll_to() needs a Drawable, not %.200s", Py_TYPE(arg)->tp_name);
        return nullptr;
    }
    if (!v->scrollTo(*d)) {
        PyErr_SetString(PyExc_ValueError, "scroll_to(): the drawable is not inside this ScrollView");
        return nullptr;
    }
    Py_RETURN_NONE;
}

}  // namespace

PyGetSetDef UIScrollView::getsetters[] = {
    {"scroll", sv_get_scroll, sv_set_scroll,
     MCRF_PROPERTY(scroll, "How far the content is scrolled, in pixels (Vector). Clamped to [0, max_scroll]."),
     nullptr},
    {"max_scroll", get_max_scroll, nullptr,
     MCRF_PROPERTY(max_scroll, "The largest scroll (Vector, read-only): content_size less the viewport."), nullptr},
    {"content_size", get_content_size, nullptr,
     MCRF_PROPERTY(content_size, "The visible children's extent from the origin (Vector, read-only): the far edges of their bounds, "
                                 "rotation and origin included."), nullptr},
    {"viewport_size", get_viewport_size, nullptr,
     MCRF_PROPERTY(viewport_size, "The size the content is seen through (Vector, read-only): the box less any "
                                  "shown scrollbar."),
     nullptr},
    {"scrollbars", get_scrollbars, set_scrollbars,
     MCRF_PROPERTY(scrollbars, "When the scrollbars show (str): 'auto' (where the content overflows), 'always' or "
                               "'never'."),
     nullptr},
    {"clip_children", sv_get_clip_children, nullptr,
     MCRF_PROPERTY(clip_children, "Always True for a ScrollView (bool, read-only)."), nullptr},
    {NULL}
};

PyMethodDef UIScrollView::methods[] = {
    {"scroll_to", (PyCFunction)py_scroll_to, METH_O,
     MCRF_METHOD(ScrollView, scroll_to,
         MCRF_SIG("(drawable: Drawable)", "None"),
         MCRF_DESC("Scroll the least that shows the drawable (whole, if it fits): its drawn box, through every turned or "
                   "offset ancestor between it and this view (#812)."),
         MCRF_ARGS_START
         MCRF_ARG("drawable", "A drawable inside this ScrollView (a child or deeper)")
         MCRF_RAISES("ValueError", "The drawable is not inside this ScrollView")
     )},
    {NULL}
};

PyObject* UIScrollView::repr(PyUIFrameObject* self)
{
    std::ostringstream ss;
    auto* v = self->data ? static_cast<UIScrollView*>(self->data.get()) : nullptr;
    if (!v) ss << "<ScrollView (invalid internal object)>";
    else {
        const mcrf::Vector2f s = v->scroll(), c = v->contentSize();
        ss << "<ScrollView pos=(" << v->position.x << ", " << v->position.y << ") size=(" << v->box.getSize().x
           << ", " << v->box.getSize().y << ") scroll=(" << s.x << ", " << s.y << ") content=(" << c.x << ", "
           << c.y << ") " << v->children->size() << " child objects>";
    }
    const std::string str = ss.str();
    return PyUnicode_DecodeUTF8(str.data(), static_cast<Py_ssize_t>(str.size()), "replace");
}

int UIScrollView::init(PyUIFrameObject* self, PyObject* args, PyObject* kwds)
{
    // The Frame keywords go to Frame's initializer; scroll and scrollbars are this type's.
    PyRef kw(kwds ? PyDict_Copy(kwds) : PyDict_New());
    if (!kw) return -1;
    PyRef scroll_obj(Py_XNewRef(PyDict_GetItemString(kw.get(), "scroll")));
    PyRef bars_obj(Py_XNewRef(PyDict_GetItemString(kw.get(), "scrollbars")));
    if (scroll_obj && PyDict_DelItemString(kw.get(), "scroll") < 0) return -1;
    if (bars_obj && PyDict_DelItemString(kw.get(), "scrollbars") < 0) return -1;
    UIScrollView::Bars bars = UIScrollView::Bars::Auto;
    if (bars_obj && !bars_from(bars_obj.get(), bars)) return -1;
    mcrf::Vector2f scroll{0.f, 0.f};
    if (scroll_obj && !mcrf::to_vector2f(scroll_obj.get(), scroll, "scroll")) return -1;
    if (UIFrame::init(self, args, kw.get()) < 0) return -1;
    auto* v = static_cast<UIScrollView*>(self->data.get());
    v->clip_children = true;
    v->bars = bars;
    v->setScroll(scroll);
    v->is_python_subclass = (PyObject*)Py_TYPE(self) != (PyObject*)&mcrfpydef::PyUIScrollViewType;
    return 0;
}
