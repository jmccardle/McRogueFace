#pragma once
// #730 (plan-730 §1.5): mcrfpy.ScrollView, a Frame whose children are scrolled and clipped.
//
// A UIFrame subclass (Python: a Frame subtype with the same object layout): it reuses the
// children, z-order, clipping (always on) and the hit-test, and adds a scroll offset
// (childrenOffset() = -scroll, so drawing and the hit-test agree), scrollbars and the wheel.
//   - scroll: writable, clamped to [0, max_scroll]; max_scroll is the content's extent (the
//     visible children's bounds, from the origin) minus the viewport (the box less any shown
//     scrollbar);
//   - the wheel scrolls (theme.font_size * 3 px a notch) when it can, and passes otherwise, so
//     nested views chain; a horizontal wheel scrolls horizontally;
//   - scrollbars "auto" (where the content overflows), "always" or "never": a thumb on a track
//     (theme.scrollbar / scrollbar_thumb), drawn over the content's edge. A left press on a bar
//     captures: on the thumb it drags it, elsewhere on the track it first centres the thumb
//     there. The bars' region keeps the press from the children under it (childrenHitAt).
// No rotation support (as the other widgets).
#include "UIFrame.h"
#include "UIBase.h"
#include "render/Geometry.h"   // #755 S3

class UIScrollView : public UIFrame
{
public:
    enum class Bars : uint8_t { Auto, Always, Never };

    UIScrollView();

    // ---- UIFrame / UIDrawable ---------------------------------------------------------------
    void render(mcrf::Vector2f offset, mcrf::render::RenderContext& ctx) override;
    void resize(float w, float h) override;     // clamps the scroll to the new viewport
    PyObjectsEnum derived_type() override { return PyObjectsEnum::UISCROLLVIEW; }
    mcrf::Vector2f childrenOffset() const override { return -scroll_; }
    bool childrenHitAt(mcrf::Vector2f local) const override;
    unsigned inputInterest() const override;
    mcrf::InputResult onInput(const mcrf::InputEvent& ev) override;

    // ---- scrolling ----------------------------------------------------------------------------
    mcrf::Vector2f scroll() const;                // clamped to the current content
    void setScroll(mcrf::Vector2f s);             // clamped
    mcrf::Vector2f contentSize() const;           // the visible children's extent
    mcrf::Vector2f maxScroll() const;
    mcrf::Vector2f viewportSize() const;          // the box less the shown scrollbars
    // Scroll the least that shows `d` (a descendant), whole if it fits. False when `d` is not
    // inside this view.
    bool scrollTo(const UIDrawable& d);
    Bars bars = Bars::Auto;
    float barThickness() const;                 // max(6, 2 * theme.padding)

    // ---- Python API ---------------------------------------------------------------------------
    static int init(PyUIFrameObject* self, PyObject* args, PyObject* kwds);
    static PyObject* repr(PyUIFrameObject* self);
    static PyGetSetDef getsetters[];
    static PyMethodDef methods[];

private:
    struct Layout {
        bool v = false, h = false;              // which bars are shown
        mcrf::Vector2f content, viewport, max;
    };
    Layout layoutNow() const;
    // The thumb of one axis (0: horizontal, 1: vertical), in local space, and its track.
    bool barRects(const Layout& l, int axis, mcrf::FloatRect& track, mcrf::FloatRect& thumb) const;
    void dragThumbTo(const Layout& l, mcrf::Vector2f local);

    mcrf::Vector2f scroll_{0.f, 0.f};
    int drag_axis_ = -1;                        // -1: no thumb drag
    float drag_grab_ = 0.f;                     // the grabbed point's offset into the thumb
    mcrf::render::RectShape bar_;
};

namespace mcrfpydef {
    // A Frame subtype: tp_dealloc, tp_traverse, tp_clear and the Frame members are inherited.
    inline PyTypeObject PyUIScrollViewType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.ScrollView",
        .tp_basicsize = sizeof(PyUIFrameObject),
        .tp_itemsize = 0,
        .tp_repr = (reprfunc)UIScrollView::repr,
        .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE,   // GC, traverse, clear: inherited
        .tp_doc = PyDoc_STR(
            "ScrollView(pos=None, size=None, scroll=(0, 0), scrollbars='auto', **kwargs)\n\n"
            "A Frame whose children are scrolled and clipped (EXPERIMENTAL, #730; guide: docs/widgets.md). Add children as to a\n"
            "Frame; the wheel scrolls them (and passes when it cannot, so nested views chain), and the\n"
            "scrollbars' thumbs can be dragged. Colours of the bars come from mcrfpy.theme (scrollbar,\n"
            "scrollbar_thumb).\n\n"
            "Args:\n"
            "    pos (Vector): Top-left corner. Default (0, 0).\n"
            "    size (Vector): Size in pixels.\n"
            "    scroll (Vector): Initial scroll offset (applied after children=).\n"
            "    scrollbars (str): 'auto' (where the content overflows), 'always' or 'never'.\n\n"
            "Keyword Args:\n"
            "    Every Frame keyword (fill_color, outline_color, outline, children, on_click, ...);\n"
            "    clip_children is always True.\n"
        ),
        .tp_weaklistoffset = offsetof(PyUIFrameObject, weakreflist),
        .tp_methods = UIScrollView::methods,
        .tp_getset = UIScrollView::getsetters,
        .tp_base = &mcrfpydef::PyUIFrameType,
        .tp_init = (initproc)UIScrollView::init,
        .tp_new = [](PyTypeObject* type, PyObject* args, PyObject* kwds) -> PyObject* {
            PyUIFrameObject* self = (PyUIFrameObject*)type->tp_alloc(type, 0);
            if (self) {
                self->data = std::make_shared<UIScrollView>();
                self->weakreflist = nullptr;
            }
            return (PyObject*)self;
        }
    };
}
