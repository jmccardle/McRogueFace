#pragma once
// #730 (plan-730 §1.3, §3): the text widgets. One C++ class, UITextArea, behind two Python types:
//   mcrfpy.TextArea(log=True)   stream mode: the scrollback. Bytes go into the terminal, which
//                               does ANSI colour, wrap, reflow, scrollback and selection.
//   mcrfpy.TextArea(log=False)  document mode: the editor. A C++ document (mcrf::text::Editor)
//                               is the source of truth and is painted onto the terminal.
//   mcrfpy.TextInput            input mode: one line of document mode, with history.
// The mode is fixed at construction (decision N1).
//
// Surface painting (document and input modes, plan-730 §3.3): the widget lays the document out
// in visual rows (soft wrap at word boundaries, or a horizontal offset), and repaints only the
// screen rows whose content changed, as placed writes (CUP, SGR + text, EL) through
// mcrf::TerminalWriter. Autowrap is off and there is no scrollback. The caret is the terminal's
// cursor (a bar, blinking at theme.caret_blink, hidden when unfocused or read-only); the
// selection is a background colour (palette slot kSelectionSlot = theme.selection_bg).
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
#include "render/Geometry.h"   // #755 S3
#include "PyDrawable.h"
#include "widgets/PythonLexer.h"
#include "widgets/Surface.h"
#include "widgets/TextDocument.h"
#include "widgets/WidgetCommon.h"
#include <functional>
#include <memory>
#include <string>
#include <vector>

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

    // Palette slots of the surface terminals (no program runs there, so the xterm cube entries
    // they override are free): 16-25 the syntax tags (later commit), these two, from the theme.
    static constexpr int kSyntaxSlot = 16;      // 16-25: theme.syntax_*, in mcrf::text::Tag order
    static constexpr int kSelectionSlot = 26;   // theme.selection_bg
    static constexpr int kMutedSlot = 27;       // theme.text_muted (TextInput's placeholder)

    explicit UITextArea(Mode mode = Mode::Log);
    ~UITextArea() override;

    // C++ construction: a widget of `mode` and `size` with its parts built. Throws
    // std::runtime_error (mcrf::NoDisplayError included: the font atlas needs a display, #451)
    // when the theme's font cannot be rasterised.
    static std::shared_ptr<UITextArea> create(Mode mode, mcrf::Vector2f size, size_t scrollback = 10000);
    // Build the parts. `self` is this widget's own shared_ptr (the parts' parent link). Once.
    void build(const std::shared_ptr<UITextArea>& self);
    bool built() const { return surface_.built(); }
    const mcrf::widgets::Surface& surface() const { return surface_; }   // the cells (tests read them)
    Mode mode() const { return mode_; }

    // ---- UIDrawable --------------------------------------------------------------------
    void render(mcrf::Vector2f offset, mcrf::render::RenderContext& ctx) override;
    PyObjectsEnum derived_type() override;
    mcrf::FloatRect localBounds() const override { return {0.f, 0.f, size_.x, size_.y}; }
    mcrf::FloatRect layoutBounds() const override { return {position.x, position.y, size_.x, size_.y}; }
    void move(float dx, float dy) override { position += {dx, dy}; }
    void resize(float w, float h) override;
    // A size the terminal cannot have (more than 65535 columns or rows) raises ValueError.
    bool checkSize(mcrf::Vector2f s) const override;
    bool checkFloatTarget(const std::string& name, float final_value) const override;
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
    mcrf::Vector2i cellSize() const;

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

    // ---- document and input modes --------------------------------------------------------
    mcrf::text::Editor editor;                // the document, the caret, the selection, undo
    bool editable = true;                     // false: a read-only document (no caret, no edits)
    bool wrap() const { return wrap_; }
    void setWrap(bool on);
    // Syntax colours: "" (plain text) or "python" (std::invalid_argument otherwise). Drawn through
    // palette 16-25 = theme.syntax_*; keyword, keyword_constant, soft_keyword and definition bold.
    const std::string& syntax() const { return syntax_; }
    void setSyntax(const std::string& name);
    // The spans of one line (lexed on demand, from the first line whose start state moved).
    const std::vector<mcrf::text::Span>& syntaxSpans(int line);
    std::string placeholder;                  // TextInput: drawn muted while empty (UTF-8)
    size_t history_limit = 0;                 // TextInput: entries kept for Up/Down
    std::vector<std::string> history;         // TextInput: oldest first
    // Replace the whole text (the undo history is cleared, the caret goes to the end). The text
    // must hold no control characters but \t, \n, \r (std::invalid_argument).
    void setText(const std::string& utf8);
    std::string text() const;                 // the document (UTF-8, lines joined by \n)
    // Insert at the caret, replacing the selection (as typing would, without coalescing).
    void insert(const std::string& utf8);
    // Something changed the document or the caret from outside an input event: keep the caret in
    // view and repaint.
    void documentChanged(bool text_changed);
    int scrollRow() const { return top_row_; }        // first visible visual row
    void setScrollRow(int row);
    void scrollToLine(int line);
    int visualRowCount();
    bool undo();
    bool redo();
    bool cut();                               // copy, then delete the selection (editable only)
    bool paste();                             // insert the clipboard's text (editable only)

    // Results, for the owner. Python's on_submit / on_change (properties) take precedence over
    // the native hooks, as TerminalLayer's sinks do. on_submit(text): truthy accepts (a TextInput
    // then records the text in its history and clears); falsy refuses. on_change(): after every
    // change of the text.
    std::function<bool(const std::string&)> submit_hook;
    std::function<void()> change_hook;
    std::unique_ptr<PyCallable> on_submit;
    std::unique_ptr<PyCallable> on_change;

    // ---- clipboard ----------------------------------------------------------------------
    // Copy the selection to mcrf::clipboard. False when there is nothing selected; throws
    // std::runtime_error when the clipboard refuses.
    bool copy();

    // Engine-internal failures of the terminal (decision N3). Empty: today's policy (reported as
    // a failing engine callback, #569). The overlay's widgets install their own. Only once built
    // (the sink lives on the terminal): before, it throws std::logic_error.
    void setErrorSink(std::function<void(const std::string&)> sink);

    // ---- Python API ----------------------------------------------------------------------
    static int init(PyUITextAreaObject* self, PyObject* args, PyObject* kwds);
    static int initInput(PyUITextAreaObject* self, PyObject* args, PyObject* kwds);
    static PyObject* repr(PyUITextAreaObject* self);
    static PyGetSetDef getsetters[];
    static PyMethodDef methods[];
    static PyGetSetDef inputGetsetters[];
    static PyMethodDef inputMethods[];

private:
    void rebuildGrid();
    void applyTheme(const mcrf::Theme& t);
    void reportFailure(const std::exception& e);
    mcrf::Vector2f contentOrigin() const;        // where the cells start, in local space
    mcrf::Vector2f cellAt(mcrf::Vector2f local) const;   // fractional cell under a local point
    mcrf::InputResult logInput(const mcrf::InputEvent& ev);
    mcrf::InputResult editInput(const mcrf::InputEvent& ev);
    mcrf::InputResult editKey(const mcrf::InputEvent& ev);

    // ---- surface layout and painting ----
    struct VRow { int line; int start; int end; };   // code points [start, end) of a document line
    void relayout();                           // rows_ from the document and the width
    int rowOf(mcrf::text::Pos p) const;        // the visual row holding p
    int xOf(mcrf::text::Pos p) const;          // p's cell column in its visual row (no h-scroll)
    mcrf::text::Pos posAtRow(int vrow, int x) const;   // nearest position to cell column x
    mcrf::text::Pos posAtCell(mcrf::Vector2f cell) const;
    void ensureCaretVisible();
    void paint();                              // repaint the rows that changed
    void invalidatePaint();                    // everything repaints next time
    void changed();                            // after an edit: on_change, relayout, repaint
    bool submit();                             // on_submit; true if accepted
    void historyStep(int dir);
    void moveVertical(int rows, bool extend);
    bool typesText(mcrf::Key key) const;
    std::u32string extraIndentAfter(mcrf::text::Pos caret);   // Enter: indentation to add
    void applySurfaceModes(const mcrf::Theme& t);   // autowrap off, caret style and colour

    bool wrap_ = true;
    std::string syntax_;
    struct LexLine {
        bool valid = false;
        mcrf::text::LexState in, out;
        std::vector<mcrf::text::Span> spans;
    };
    std::vector<LexLine> lex_;
    int lex_valid_ = 0;                        // lines [0, lex_valid_) are lexed from the right state
    void syncEdits();                          // replay the document's line edits on lex_
    bool auto_height_ = false;                 // TextInput sized to one row (size=None)
    std::vector<VRow> rows_;
    uint64_t laid_gen_ = 0;
    int laid_cols_ = -1;
    bool laid_wrap_ = true;
    int top_row_ = 0;
    int hscroll_ = 0;                          // columns scrolled right (no wrap)
    int pref_x_ = -1;                          // Up/Down keep this column (-1: the caret's)
    bool mouse_selecting_ = false;
    bool paint_dirty_ = true;                  // the document, caret or view changed since paint()
    bool in_change_ = false;                   // on_change is running (no nested call)
    int history_pos_ = -1;                     // -1: the draft (not browsing)
    std::u32string history_draft_;

    Mode mode_;
    mcrf::Vector2f size_{320.f, 200.f};   // TextInput: (240, one row) by default
    size_t scrollback_ = 10000;
    std::weak_ptr<UITextArea> self_;
    mcrf::widgets::Surface surface_;           // the cells (grid, view, terminal, atlas)
    std::shared_ptr<PyTexture> atlas_;         // the theme font's atlas (the surface's after layout)
    TerminalLayer* term() const { return surface_.term(); }
    std::shared_ptr<PyFont> styled_font_;
    unsigned styled_size_ = 0;
    uint64_t styled_gen_ = 0;
    const mcrf::Theme* styled_theme_ = nullptr;
    mcrf::render::RectShape box_;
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
            "TextArea(pos=None, size=None, log=False, text='', editable=True, wrap=True, syntax=None, color=True, "
            "scrollback=10000, follow_tail=True, on_submit=None, on_change=None, theme=None, font=None, "
            "font_size=None, **kwargs)\n\n"
            "A block of text drawn on a terminal (EXPERIMENTAL, #730; guide: docs/widgets.md). The mode is fixed at construction.\n\n"
            "log=False (the default) is an editor: click to place the caret, drag or Shift+click to select,\n"
            "type to edit. Arrows (Ctrl: by word), Home (the indent, then column 0) / End (Ctrl: the\n"
            "document), PageUp/PageDown, Backspace/Delete (Ctrl: by word), Ctrl+A/C/X/V, Ctrl+Z, Ctrl+Y or\n"
            "Ctrl+Shift+Z, Enter (keeps the indentation; +4 after a colon with syntax=python), Tab / Shift+Tab (indent / dedent by 4),\n"
            "Ctrl+Enter submits (Cmd instead of Ctrl on macOS). Escape is never the widget's.\n\n"
            "log=True is a scrollback: write() appends output, ANSI colours and cursor motion are\n"
            "interpreted, long lines wrap (and re-wrap when the width changes), old lines scroll into a\n"
            "history of `scrollback` lines. Drag to select, Shift+click extends, Ctrl+A selects all,\n"
            "Ctrl+C copies; the wheel and PageUp/PageDown scroll the history.\n\n"
            "Colours come from the theme (mcrfpy.theme unless theme= is given), read live: palette\n"
            "colours 0-15 are theme.ansi, plain text is theme.text, the selection theme.selection_bg, the\n"
            "caret theme.caret. 24-bit colours (ESC[38;2;r;g;bm) stay as written. on_key / on_text /\n"
            "on_click run before the widget's own handling: a truthy return means it does nothing.\n\n"
            "Args:\n"
            "    pos (Vector): Top-left corner. Default (0, 0).\n"
            "    size (Vector): Size in pixels. Default (320, 200).\n"
            "    log (bool): A scrollback (True) or an editor (False).\n"
            "    text (str): Initial text (log mode: written as by write()).\n"
            "    editable (bool): Editor: whether the user can edit. Default True.\n"
            "    wrap (bool): Editor: wrap long lines (else scroll horizontally). Default True.\n"
            "    syntax (str | None): Editor: 'python' colours the text as Python (theme.syntax_*).\n"
            "    color (bool): Draw colours. False draws every cell in theme.text, keeping the colours.\n"
            "    scrollback (int): Log: lines of history kept (approximate). Default 10000.\n"
            "    follow_tail (bool): Log: at the bottom, follow new output. Default True.\n"
            "    on_submit (callable): Editor: on_submit(text) on Ctrl+Enter; truthy accepts.\n"
            "    on_change (callable): Editor: on_change() after every change of the text.\n"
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

    inline PyTypeObject PyUITextInputType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.TextInput",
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
            "TextInput(pos=None, size=None, text='', placeholder='', history=0, on_submit=None, "
            "on_change=None, editable=True, theme=None, font=None, font_size=None, **kwargs)\n\n"
            "One line of editable text (EXPERIMENTAL, #730; guide: docs/widgets.md). Click to place the caret (and focus), drag or\n"
            "Shift+click to select, type to edit. Left/Right (Ctrl: by word), Home/End, Backspace/Delete\n"
            "(Ctrl: by word), Ctrl+A/C/X/V, Ctrl+Z, Ctrl+Y or Ctrl+Shift+Z (Cmd instead of Ctrl on macOS).\n"
            "Enter calls on_submit(text): a truthy return accepts, records the text in the history and\n"
            "clears; falsy keeps the text. Up/Down recall the history. Tab and Escape are never the\n"
            "widget's. A line longer than the width scrolls horizontally. Colours come from the theme,\n"
            "read live (mcrfpy.theme unless theme= is given).\n\n"
            "Args:\n"
            "    pos (Vector): Top-left corner. Default (0, 0).\n"
            "    size (Vector | None): Size in pixels. None: 240 wide, one row of text high (following the\n"
            "        theme's font and padding).\n"
            "    text (str): Initial text (one line).\n"
            "    placeholder (str): Drawn in theme.text_muted while the input is empty.\n"
            "    history (int): How many submitted lines Up/Down can recall. Default 0.\n"
            "    on_submit (callable): on_submit(text) on Enter; truthy accepts.\n"
            "    on_change (callable): on_change() after every change of the text.\n"
            "    editable (bool): Whether the user can edit. Default True.\n"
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
        .tp_methods = UITextArea::inputMethods,
        .tp_getset = UITextArea::inputGetsetters,
        .tp_base = &mcrfpydef::PyDrawableType,
        .tp_init = (initproc)UITextArea::initInput,
        .tp_new = [](PyTypeObject* type, PyObject* args, PyObject* kwds) -> PyObject* {
            PyUITextAreaObject* self = (PyUITextAreaObject*)type->tp_alloc(type, 0);
            if (self) {
                self->data = std::make_shared<UITextArea>(UITextArea::Mode::Input);
                self->weakreflist = nullptr;
            }
            return (PyObject*)self;
        }
    };
}
