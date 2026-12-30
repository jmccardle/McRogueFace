#pragma once
#include "Common.h"
#include "Python.h"
#include "McRFPy_Doc.h"
#include "UIDrawable.h"
#include "PyDrawable.h"
#include "PyTextBaseline.h"
#include "render/text/TextLayout.h"

class PyFont;

class UICaption: public UIDrawable
{
public:
    // #755 S7: the text, laid out on the CPU from font_data's engine font (render/text/).
    // Its string is the UTF-8 the caption was given (#477). Placed by textPlacement().
    mcrf::render::text::TextLayout text;
    UICaption(); // Default constructor with safe initialization

    // #478: the font the text is drawn with, and where its metrics come from. Set
    // both through setFont(); never text.setFont() directly.
    std::shared_ptr<PyFont> font_data;
    void setFont(std::shared_ptr<PyFont> font);

    // #478: which line of the first text line sits at pos.y. Copied from
    // PyTextBaseline::default_baseline at construction.
    TextBaseline baseline;
    // Vertical offset (px, in text-local space) from where the backend's text puts the
    // first baseline to where `baseline` wants it. False when that needs the font's
    // ascent and the font has none at this size.
    bool baselineShift(float& dy) const;
    // Records the baseline shift (text_dy) that textPlacement() applies (#692: never the
    // drawable's origin or rotation, which drawAffine() applies at draw time). False, leaving
    // it unchanged, when baselineShift() fails.
    bool syncTextLayout();
    // Where the text's own space goes in the caption's parent: the first baseline of the text
    // space (y = font size) moved by the baseline shift, at pos. sf::Transformable's placement
    // of the old sf::Text (position pos, origin (0, -text_dy)), so bounds and pixels are its.
    mcrf::render::Affine2D textPlacement() const;
    float text_dy = 0.0f;
    // syncTextLayout() for the Python-facing paths: ValueError when it fails.
    bool syncTextLayoutOrRaise();
    void render(mcrf::Vector2f, mcrf::render::RenderContext&) override final;
    PyObjectsEnum derived_type() override final;
    
    // Geometry (#692): local (0, 0) is pos; the local shape is the ink box of the text,
    // baseline shift included. Empty when the text cannot be placed (it is not drawn).
    mcrf::FloatRect localBounds() const override;
    mcrf::FloatRect layoutBounds() const override;
    // #820: the font's line box, in caption-local space: from pos.x the text's advance width
    // (TextLayout::advance), and from the first line's top (ascent above its baseline) to the
    // last line's bottom (descent below its baseline), with the font's metrics at font_size (the
    // ones #478 exposes as ascent / descent) and the layout's line advance between lines. It
    // depends on the glyphs' advances and the font, never on their ink, so captions of one font
    // and size aligned to one edge share a baseline. False when the font has no metrics at this
    // size (the text is not drawn then).
    bool lineBox(mcrf::FloatRect& out) const;
    // What alignment places (#820): lineBox() at pos. Not `bounds`, which is the ink (#692).
    mcrf::FloatRect alignmentBounds() const override;
    void move(float dx, float dy) override;
    void resize(float w, float h) override;
    
    // Property system for animations
    bool setProperty(const std::string& name, float value) override;
    bool setProperty(const std::string& name, const mcrf::Color& value) override;
    bool setProperty(const std::string& name, const mcrf::Vector2f& value) override;
    bool setProperty(const std::string& name, const std::string& value) override;

    bool getProperty(const std::string& name, float& value) const override;
    bool getProperty(const std::string& name, mcrf::Color& value) const override;
    bool getProperty(const std::string& name, mcrf::Vector2f& value) const override;
    bool getProperty(const std::string& name, std::string& value) const override;

    bool hasProperty(const std::string& name) const override;
    bool checkFloatTarget(const std::string& name, float final_value) const override;

    // #463: font_size and outline set the glyph bitmap's size, which the glyph cache allocates
    // as (size + 2 * outline)^2; 30000 asked for 3.8 GB. 2048 px is taller than a 4K
    // screen. False with ValueError set when `value` is outside [0, MAX_GLYPH_PX].
    static constexpr float MAX_GLYPH_PX = 2048.0f;
    static bool checkGlyphSize(const char* what, float value);

    static PyObject* get_float_member(PyUICaptionObject* self, void* closure);
    static int set_float_member(PyUICaptionObject* self, PyObject* value, void* closure);
    static PyObject* get_color_member(PyUICaptionObject* self, void* closure);
    static int set_color_member(PyUICaptionObject* self, PyObject* value, void* closure);
    static PyObject* get_advance(PyUICaptionObject* self, void* closure);
    static PyObject* get_baseline(PyUICaptionObject* self, void* closure);
    static PyObject* get_metric(PyUICaptionObject* self, void* closure);
    static PyObject* get_baseline_y(PyUICaptionObject* self, void* closure);
    static int set_baseline(PyUICaptionObject* self, PyObject* value, void* closure);
    static PyObject* get_text(PyUICaptionObject* self, void* closure);
    static int set_text(PyUICaptionObject* self, PyObject* value, void* closure);
    static PyObject* get_font(PyUICaptionObject* self, void* closure);
    static PyObject* get_size(PyUICaptionObject* self, void* closure);
    static PyObject* get_w(PyUICaptionObject* self, void* closure);
    static PyObject* get_h(PyUICaptionObject* self, void* closure);
    static PyGetSetDef getsetters[];
    static PyObject* repr(PyUICaptionObject* self);
    static int init(PyUICaptionObject* self, PyObject* args, PyObject* kwds);

private:
    bool layout_warned = false;  // #478: render's one warning per caption
};

extern PyMethodDef UICaption_methods[];

namespace mcrfpydef {
    inline PyTypeObject PyUICaptionType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.Caption",
        .tp_basicsize = sizeof(PyUICaptionObject),
        .tp_itemsize = 0,
        // TODO - move tp_dealloc to .cpp file as static function (UICaption::dealloc)
        .tp_dealloc = (destructor)[](PyObject* self)
        {
            PyUICaptionObject* obj = (PyUICaptionObject*)self;
            // Untrack from GC before destroying
            PyObject_GC_UnTrack(self);
            // Clear weak references
            if (obj->weakreflist != NULL) {
                PyObject_ClearWeakRefs(self);
            }
            // Only unregister callbacks if we're the last owner (#251)
            if (obj->data && obj->data.use_count() <= 1) {
                obj->data->click_unregister();
                obj->data->on_enter_unregister();
                obj->data->on_exit_unregister();
                obj->data->on_move_unregister();
                obj->data->on_scroll_unregister();
                obj->data->focus_hooks_unregister();
            }
            // Release reference to font object
            Py_CLEAR(obj->font);
            obj->data.reset();
            Py_TYPE(self)->tp_free(self);
        },
        .tp_repr = (reprfunc)UICaption::repr,
        //.tp_hash = NULL,
        //.tp_iter
        //.tp_iternext
        .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE | Py_TPFLAGS_HAVE_GC,
        .tp_doc = PyDoc_STR("Caption(pos=None, font=None, text='', **kwargs)\n\n"
                            "A text display UI element with customizable font and styling.\n\n"
                            "pos is the top-left of the text's line box: with the default\n"
                            "baseline=TextBaseline.TOP the first baseline sits at pos.y + the\n"
                            "font's ascent, so a Caption at a grid cell's top-left draws over that\n"
                            "cell. See TextBaseline for the other anchors.\n\n"
                            "Args:\n"
                            "    pos (tuple, optional): Position as (x, y) tuple. Default: (0, 0)\n"
                            "    font (Font, optional): Font object for text rendering. Default: engine default font\n"
                            "    text (str, optional): The text content to display. Default: ''\n\n"
                            "Keyword Args:\n"
                            "    fill_color (Color): Text fill color. Default: (255, 255, 255, 255)\n"
                            "    outline_color (Color): Text outline color. Default: (0, 0, 0, 255)\n"
                            "    outline (float): Text outline thickness. Default: 0\n"
                            "    font_size (float): Font size in points. Default: 16\n"
                            "    on_click (callable): Click handler, on_click(pos, button, action). Default: None\n"
                            "    visible (bool): Visibility state. Default: True\n"
                            "    opacity (float): Opacity (0.0-1.0). Default: 1.0\n"
                            "    z_index (int): Rendering order. Default: 0\n"
                            "    name (str): Element name for finding. Default: None\n"
                            "    x (float): X position override. Default: 0\n"
                            "    y (float): Y position override. Default: 0\n"
                            "    align (Alignment): Alignment relative to parent. Default: None\n"
                            "    margin (float): Margin from parent edge when aligned. Default: 0\n"
                            "    horiz_margin (float): Horizontal margin override. Default: 0 (use margin)\n"
                            "    vert_margin (float): Vertical margin override. Default: 0 (use margin)\n"
                            MCRF_KWARG_PARENT
                            "    baseline (TextBaseline): Which line of the text sits at pos.y.\n"
                            "        Default: mcrfpy.default_text_baseline at construction (TOP unless\n"
                            "        changed); changing that default later does not move this caption.\n\n"
                            "Attributes:\n"
                            "    text (str): The displayed text content\n"
                            "    x, y (float): Position in pixels\n"
                            "    pos (Vector): Position as a Vector object\n"
                            "    font (Font): Font used for rendering\n"
                            "    font_size (float): Font size in points\n"
                            "    fill_color, outline_color (Color): Text appearance\n"
                            "    outline (float): Outline thickness\n"
                            "    on_click (callable): Click handler\n"
                            "    visible (bool): Visibility state\n"
                            "    opacity (float): Opacity value\n"
                            "    z_index (int): Rendering order\n"
                            "    name (str): Element name\n"
                            "    w, h (float): Read-only computed size based on text and font\n"
                            "    baseline (TextBaseline): Vertical anchor of the text at pos.y\n"
                            "    ascent, descent, line_height (float): Read-only font metrics at font_size\n"
                            "    baseline_y (float): Read-only y of the first baseline\n"
                            "    align (Alignment): Alignment relative to parent (or None)\n"
                            "    margin (float): General margin for alignment\n"
                            "    horiz_margin (float): Horizontal margin override\n"
                            "    vert_margin (float): Vertical margin override"),
        // #441: only what this wrapper exclusively owns (UIDrawable::traverseWrapper).
        .tp_traverse = [](PyObject* self, visitproc visit, void* arg) -> int {
            return UIDrawable::traverseWrapper(self, ((PyUICaptionObject*)self)->data, visit, arg);
        },
        .tp_clear = [](PyObject* self) -> int {
            return UIDrawable::clearWrapper(self, ((PyUICaptionObject*)self)->data);
        },
        .tp_methods = UICaption_methods,
        //.tp_members = PyUIFrame_members,
        .tp_getset = UICaption::getsetters,
        .tp_base = &mcrfpydef::PyDrawableType,
        .tp_init = (initproc)UICaption::init,
        // TODO - move tp_new to .cpp file as a static function (UICaption::new)
        .tp_new = [](PyTypeObject* type, PyObject* args, PyObject* kwds) -> PyObject*
        {
            // #755 S7: text is laid out on the CPU; no display is needed until it is drawn (#451)
            PyUICaptionObject* self = (PyUICaptionObject*)type->tp_alloc(type, 0);
            if (self) {
                self->data = std::make_shared<UICaption>();
                self->font = nullptr;
                self->weakreflist = nullptr;
            }
            return (PyObject*)self;
        }
    };
}
