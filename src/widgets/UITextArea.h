#pragma once
// #730 (plan-730 §1.3, §3): the text widgets. One C++ class, UITextArea, behind two Python types:
//   mcrfpy.TextArea(log=True)   stream mode: the scrollback. Bytes go into the terminal, which
//                               does ANSI colour, wrap, reflow, scrollback and selection.
//   mcrfpy.TextArea(log=False)  document mode: the editor (later commit).
//   mcrfpy.TextInput            input mode: one line (later commit).
// The mode is fixed at construction (decision N1).
//
// The text is drawn by a private GridData + UIGridView + TerminalLayer composed here (decision
// D1): the view's parent is the widget (so render invalidation walks up through it), but it is
// in no children collection, is never hit-tested (the widget handles input and translates
// positions to cells) and is never handed to Python (decision N2). Nothing in this class
// creates a Python object, so the engine overlay can own instances (C++ callers use create()).
//
// The theme is read live (plan-730 §2): render() compares the theme's generation with the one
// it last styled from and restyles only when it moved. Theme colours go to the terminal by
// reference: palette 0-15 is theme.ansi, the default foreground is theme.text, the default
// background stays unset (so the translucent input_bg behind shows through), selected cells
// use theme.selection_bg.
#include "UIDrawable.h"
#include "UIBase.h"
#include "PyDrawable.h"
#include "widgets/WidgetCommon.h"
#include <functional>
#include <memory>
#include <string>

class GridData;
class UIGridView;
class TerminalLayer;
class PyTexture;
namespace mcrf { struct Theme; }

class UITextArea;
typedef struct {
    PyObject_HEAD
    std::shared_ptr<UITextArea> data;
    PyObject* weakreflist;
} PyUITextAreaObject;

class UITextArea : public UIDrawable
{
public:
    enum class Mode : uint8_t { Log, Document, Input };

    explicit UITextArea(Mode mode = Mode::Log);
    ~UITextArea() override;

    // C++ construction: a widget of `mode` and `size` with its parts built. Throws
    // std::runtime_error (mcrf::NoDisplayError included: the font atlas needs a display, #451)
    // when the theme's font cannot be rasterised.
    static std::shared_ptr<UITextArea> create(Mode mode, sf::Vector2f size, size_t scrollback = 10000);
    // Build the parts. `self` is this widget's own shared_ptr (the parts' parent link). Once.
    void build(const std::shared_ptr<UITextArea>& self);
    bool built() const { return term_ != nullptr; }
    Mode mode() const { return mode_; }

    // ---- UIDrawable --------------------------------------------------------------------
    void render(sf::Vector2f offset, sf::RenderTarget& target) override;
    PyObjectsEnum derived_type() override;
    sf::FloatRect localBounds() const override { return {0.f, 0.f, size_.x, size_.y}; }
    sf::FloatRect layoutBounds() const override { return {position.x, position.y, size_.x, size_.y}; }
    void move(float dx, float dy) override { position += {dx, dy}; }
    void resize(float w, float h) override;
    unsigned sharedProperties() const override {
        return SHARED_POSITION | SHARED_SIZE | SHARED_OPACITY | SHARED_Z_INDEX;
    }
    unsigned inputInterest() const override;
    mcrf::InputResult onInput(const mcrf::InputEvent& ev) override;
    int traverseOwned(visitproc visit, void* arg) override;
    void clearOwned() override;

    // ---- theme ---------------------------------------------------------------------------
    std::shared_ptr<mcrf::Theme> own_theme;   // null: the global mcrfpy.theme
    const mcrf::Theme& theme() const;
    mcrf::widgets::FontChoice font_choice;    // font / font_size overrides
    void fontChanged();                       // after changing font_choice
    // Restyle now if the theme moved since the last styling (render() calls it; so does
    // anything that needs the cell size up to date). Throws as create() does.
    void restyle();

    // ---- what is shown -----------------------------------------------------------------
    bool focused() const { return focused_; }
    // False draws every cell in the default colours; the cells keep their own (the toggle).
    bool color() const { return color_; }
    void setColor(bool on);
    int columns() const;
    int rows() const;
    sf::Vector2i cellSize() const;

    // ---- log mode (TextArea(log=True)) ---------------------------------------------------
    // Append output. A lone "\n" is sent as "\r\n" (a terminal's line feed does not return the
    // carriage); a lone "\r" keeps its meaning. Everything else is the emulator's (SGR colour,
    // cursor motion, clears). Throws std::runtime_error when the emulator fails.
    void write(const std::string& bytes);
    size_t scrollback() const { return scrollback_; }
    // Output while scrolled back leaves the view where it is (libghostty-vt keeps it on the same
    // lines); at the bottom, true follows the new output and false keeps the view where it was.
    bool follow_tail = true;
    long long scrollOffset() const;           // rows scrolled back from the newest (0: at the bottom)
    void setScrollOffset(long long rows);     // clamped by the terminal
    std::string logText();                    // screen and history, plain
    bool selectedText(std::string& out);      // false: no selection
    bool selectAll();
    void clearLog();                          // screen and history

    // ---- clipboard ----------------------------------------------------------------------
    // Copy the selection to mcrf::clipboard. False when there is nothing selected; throws
    // std::runtime_error when the clipboard refuses.
    bool copy();

    // Engine-internal failures of the terminal (decision N3). Empty: today's policy (reported as
    // a failing engine callback, #569). The overlay's widgets install their own.
    void setErrorSink(std::function<void(const std::string&)> sink);

    // ---- Python API ----------------------------------------------------------------------
    static int init(PyUITextAreaObject* self, PyObject* args, PyObject* kwds);
    static PyObject* repr(PyUITextAreaObject* self);
    static PyGetSetDef getsetters[];
    static PyMethodDef methods[];

private:
    void rebuildGrid();
    void applyTheme(const mcrf::Theme& t);
    void reportFailure(const std::exception& e);
    sf::Vector2f contentOrigin() const;        // where the cells start, in local space
    sf::Vector2f cellAt(sf::Vector2f local) const;   // fractional cell under a local point
    mcrf::InputResult logInput(const mcrf::InputEvent& ev);

    Mode mode_;
    sf::Vector2f size_{320.f, 200.f};
    size_t scrollback_ = 10000;
    std::weak_ptr<UITextArea> self_;
    std::shared_ptr<GridData> grid_;
    std::shared_ptr<UIGridView> view_;
    std::shared_ptr<TerminalLayer> term_;
    std::shared_ptr<PyTexture> atlas_;
    std::shared_ptr<PyFont> styled_font_;
    unsigned styled_size_ = 0;
    uint64_t styled_gen_ = 0;
    const mcrf::Theme* styled_theme_ = nullptr;
    sf::RectangleShape box_;
    bool focused_ = false;
    bool color_ = true;
    bool last_was_cr_ = false;                 // the last byte written was '\r'
    double wheel_rem_ = 0.0;                   // fraction of a wheel row not yet scrolled
};

namespace mcrfpydef {
    inline PyTypeObject PyUITextAreaType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.TextArea",
        .tp_basicsize = sizeof(PyUITextAreaObject),
        .tp_itemsize = 0,
        .tp_dealloc = (destructor)[](PyObject* self) {
            PyUITextAreaObject* obj = (PyUITextAreaObject*)self;
            PyObject_GC_UnTrack(self);
            if (obj->weakreflist != NULL) PyObject_ClearWeakRefs(self);
            if (obj->data && obj->data.use_count() <= 1) {   // #251
                obj->data->click_unregister();
                obj->data->on_enter_unregister();
                obj->data->on_exit_unregister();
                obj->data->on_move_unregister();
                obj->data->on_scroll_unregister();
                obj->data->focus_hooks_unregister();
            }
            obj->data.reset();
            Py_TYPE(self)->tp_free(self);
        },
        .tp_repr = (reprfunc)UITextArea::repr,
        .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE | Py_TPFLAGS_HAVE_GC,
        .tp_doc = PyDoc_STR(
            "TextArea(pos=None, size=None, log=False, text='', scrollback=10000, follow_tail=True, "
            "color=True, theme=None, font=None, font_size=None, **kwargs)\n\n"
            "A block of text drawn on a terminal (EXPERIMENTAL, #730).\n\n"
            "log=True makes a scrollback: write() appends output, ANSI colours and cursor motion are\n"
            "interpreted, long lines wrap (and re-wrap when the width changes), old lines scroll into a\n"
            "history of `scrollback` lines. Drag with the left button to select; Shift+click extends the\n"
            "selection; Ctrl+A selects everything; Ctrl+C (Cmd+C on macOS) copies; the wheel and\n"
            "PageUp/PageDown scroll the history. The mode is fixed at construction.\n\n"
            "Colours come from the theme (mcrfpy.theme unless theme= is given), read live: palette\n"
            "colours 0-15 are theme.ansi and plain text is theme.text, so a theme change recolours text\n"
            "already shown. 24-bit colours (ESC[38;2;r;g;bm) stay as written.\n\n"
            "Args:\n"
            "    pos (Vector): Top-left corner. Default (0, 0).\n"
            "    size (Vector): Size in pixels. Default (320, 200).\n"
            "    log (bool): A scrollback (True). Required: document mode is not available yet.\n"
            "    text (str): Initial output (log mode: written as by write()).\n"
            "    scrollback (int): Lines of history kept (approximate). Default 10000.\n"
            "    follow_tail (bool): At the bottom, follow new output. Default True.\n"
            "    color (bool): Draw colours. False draws every cell in theme.text, keeping the colours.\n"
            "    theme (Theme | None): Own theme; None uses mcrfpy.theme.\n"
            "    font (Font | None), font_size (int | None): Override the theme's.\n\n"
            "Keyword Args:\n"
            "    on_click, visible, opacity, z_index, name, align, margin, horiz_margin, vert_margin,\n"
            "    parent: as for every drawable.\n"
        ),
        .tp_traverse = [](PyObject* self, visitproc visit, void* arg) -> int {
            return UIDrawable::traverseWrapper(self, ((PyUITextAreaObject*)self)->data, visit, arg);
        },
        .tp_clear = [](PyObject* self) -> int {
            return UIDrawable::clearWrapper(self, ((PyUITextAreaObject*)self)->data);
        },
        .tp_weaklistoffset = offsetof(PyUITextAreaObject, weakreflist),
        .tp_methods = UITextArea::methods,
        .tp_getset = UITextArea::getsetters,
        .tp_base = &mcrfpydef::PyDrawableType,
        .tp_init = (initproc)UITextArea::init,
        .tp_new = [](PyTypeObject* type, PyObject* args, PyObject* kwds) -> PyObject* {
            PyUITextAreaObject* self = (PyUITextAreaObject*)type->tp_alloc(type, 0);
            if (self) {
                self->data = std::make_shared<UITextArea>(UITextArea::Mode::Log);
                self->weakreflist = nullptr;
            }
            return (PyObject*)self;
        }
    };
}
