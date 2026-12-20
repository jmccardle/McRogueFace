#pragma once
// #730 (plan-730 §2): the widgets' theme. mcrf::Theme is the C++ struct every native widget
// reads; mcrfpy.Theme is its Python type (a mutable identity type: one cached wrapper per
// Theme), and mcrfpy.theme the global instance (mcrf::theme()), read live.
//
// Read live: every change bumps `generation` (from one engine-wide counter, so two themes
// never share a value). A widget remembers the generation it last styled itself from and
// compares it when drawn: a change shows on the next frame, at the cost of one integer
// compare per widget per frame, with no Python. The engine overlay reads the struct only.
//
// A Theme holds no Python reference (its font is a C++ PyFont), so there is nothing to
// traverse; the global's font is released with the engine's other references at exit (#468).
#include "Common.h"
#include "Python.h"
#include <array>
#include <cstdint>
#include <memory>

class PyFont;

// X(name, r, g, b, a, description): every colour field, in documentation order. The
// description is the property's docstring after its "(Color)".
#define MCRF_THEME_COLOURS(X) \
    X(text,                    220, 220, 220, 255, "Text, and the widgets' terminals' default foreground.") \
    X(text_muted,              140, 140, 150, 255, "Secondary text: placeholders, tree details.") \
    X(error,                   213,  78,  83, 255, "Error text.") \
    X(accent,                  122, 166, 218, 255, "Highlights: links, the focused tree row's marker.") \
    X(selection_bg,             60,  90, 140, 255, "Background of selected text.") \
    X(caret,                   230, 230, 230, 255, "The text caret.") \
    X(panel_bg,                 24,  24,  32, 220, "Panel background; translucent by default, so the game shows through.") \
    X(panel_outline,            70,  70,  85, 255, "Panel outline while neither it nor a descendant has the focus.") \
    X(panel_outline_focused,   122, 166, 218, 255, "Panel outline while it or a descendant has the focus.") \
    X(title_bg,                 40,  40,  52, 235, "Panel title bar while not focused.") \
    X(title_bg_focused,         52,  72, 110, 235, "Panel title bar while focused.") \
    X(title_text,              170, 170, 180, 255, "Panel title while not focused.") \
    X(title_text_focused,      240, 240, 240, 255, "Panel title while focused.") \
    X(input_bg,                  0,   0,   0, 150, "Text field background; translucent by default.") \
    X(input_bg_focused,          0,   0,   0, 190, "Text field background while focused.") \
    X(input_outline,            70,  70,  85, 255, "Text field outline.") \
    X(input_outline_focused,   122, 166, 218, 255, "Text field outline while focused.") \
    X(button_bg,                50,  50,  64, 220, "Button background.") \
    X(button_bg_hover,          70,  70,  90, 230, "Button background under the pointer.") \
    X(button_bg_pressed,        90, 110, 150, 240, "Button background while pressed.") \
    X(button_bg_toggled,        60,  90, 140, 230, "Background of a toggle button that is on.") \
    X(button_icon,             220, 220, 220, 255, "Button icon.") \
    X(button_icon_toggled,     255, 255, 255, 255, "Icon of a toggle button that is on.") \
    X(tooltip_bg,               16,  16,  20, 235, "Tooltip background.") \
    X(tooltip_text,            230, 230, 230, 255, "Tooltip text.") \
    X(scrollbar,                40,  40,  52, 160, "Scrollbar track.") \
    X(scrollbar_thumb,         110, 110, 130, 220, "Scrollbar thumb.") \
    X(tree_row_selected_bg,     60,  90, 140, 230, "Selected tree row while the tree has the focus.") \
    X(tree_row_selected_bg_unfocused, 60, 60, 75, 200, "Selected tree row while the tree does not have the focus.") \
    X(tree_row_hover_bg,        50,  50,  64, 160, "Tree row under the pointer.") \
    X(tree_expander,           170, 170, 180, 255, "Tree expander arrows.") \
    X(tree_guide,               90,  90, 105, 255, "Tree guide lines.") \
    X(tree_python_marker,      240, 198, 116, 255, "Marker on tree rows backed by a live Python object.") \
    X(syntax_keyword,          129, 162, 190, 255, "Python keywords (the editor's syntax colours follow _colorize.default_theme).") \
    X(syntax_keyword_constant, 129, 162, 190, 255, "True, False, None.") \
    X(syntax_soft_keyword,     129, 162, 190, 255, "Soft keywords (match, case, type, _).") \
    X(syntax_builtin,          138, 190, 183, 255, "Builtin names.") \
    X(syntax_definition,       220, 220, 220, 255, "Names being defined (def, class).") \
    X(syntax_string,           181, 189, 104, 255, "String literals.") \
    X(syntax_number,           240, 198, 116, 255, "Number literals.") \
    X(syntax_comment,          204, 102, 102, 255, "Comments.") \
    X(syntax_op,               220, 220, 220, 255, "Operators.") \
    X(syntax_prompt,           178, 148, 187, 255, "REPL prompts.")

// X(name, default, description): every float field (seconds or pixels, finite, >= 0).
#define MCRF_THEME_FLOATS(X) \
    X(caret_blink,       0.5f, "Seconds per caret blink phase (float); 0 is a steady caret.") \
    X(outline_thickness, 1.0f, "Outline thickness of panels and text fields in pixels (float).") \
    X(padding,           4.0f, "Space inside panels, buttons and text fields in pixels (float).") \
    X(tooltip_delay,     0.5f, "Seconds of hover before a button's tooltip shows (float); 0 shows it at once.")

namespace mcrf {

struct Theme {
#define MCRF_THEME_DECL_COLOUR(name, r, g, b, a, doc) mcrf::Color name = mcrf::Color(r, g, b, a);
    MCRF_THEME_COLOURS(MCRF_THEME_DECL_COLOUR)
#undef MCRF_THEME_DECL_COLOUR
#define MCRF_THEME_DECL_FLOAT(name, dflt, doc) float name = dflt;
    MCRF_THEME_FLOATS(MCRF_THEME_DECL_FLOAT)
#undef MCRF_THEME_DECL_FLOAT
    std::shared_ptr<PyFont> font;      // null: mcrfpy.default_font
    unsigned font_size = 16;           // 1..2048 px
    std::array<mcrf::Color, 16> ansi = defaultAnsi();   // the widgets' terminals' palette 0-15

    // Bumped (from one engine-wide counter) by every change; never 0.
    uint64_t generation = nextGeneration();
    // #430: PythonObjectCache key for this theme's one Python wrapper (0 = none yet).
    uint64_t serial_number = 0;

    Theme() = default;
    ~Theme();
    Theme(const Theme&) = delete;
    Theme& operator=(const Theme&) = delete;

    // Every field back to its default / to `other`'s; both count as a change.
    void reset();
    void assign(const Theme& other);
    // Call after changing any field directly.
    void touch() { generation = nextGeneration(); }
    // The font to draw with: `font`, else mcrfpy.default_font (null if that cannot load).
    std::shared_ptr<PyFont> effectiveFont() const;

    // The default ANSI palette: the widgets' terminals' built-in colours 0-15.
    static std::array<mcrf::Color, 16> defaultAnsi();
    static uint64_t nextGeneration();
};

// The global theme (mcrfpy.theme). Widgets with no theme of their own read it.
const std::shared_ptr<Theme>& theme();
// `own` if set, else the global.
inline const Theme& themeOf(const std::shared_ptr<Theme>& own) { return own ? *own : *theme(); }
// #468: drop the global theme's font (called by McRFPy_API::release_python_references()).
void releaseThemeReferences();

}  // namespace mcrf

typedef struct {
    PyObject_HEAD
    std::shared_ptr<mcrf::Theme> data;
    PyObject* weakreflist;
} PyThemeObject;

namespace PyTheme {
    // The live wrapper for `theme`, or a new registered one. New reference; None for nullptr.
    PyObject* pyobject_for(const std::shared_ptr<mcrf::Theme>& theme);
    // mcrfpy.theme (module attribute getter).
    PyObject* get_global(PyObject*, void*);
    extern PyGetSetDef getsetters[];
    extern PyMethodDef methods[];
    void dealloc(PyThemeObject* self);
    PyObject* pynew(PyTypeObject* type, PyObject* args, PyObject* kwds);
    int init(PyThemeObject* self, PyObject* args, PyObject* kwds);
    PyObject* repr(PyObject* self);
}

namespace mcrfpydef {
    inline PyTypeObject PyThemeType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.Theme",
        .tp_basicsize = sizeof(PyThemeObject),
        .tp_itemsize = 0,
        .tp_dealloc = (destructor)PyTheme::dealloc,
        .tp_repr = PyTheme::repr,
        .tp_flags = Py_TPFLAGS_DEFAULT,
        .tp_doc = PyDoc_STR(
            "Theme(**fields)\n\n"
            "Colours, metrics and the font of the native widgets (EXPERIMENTAL, #730; guide: docs/widgets.md).\n\n"
            "mcrfpy.theme is the global theme: every widget without a theme= of its own reads it,\n"
            "and so does the engine's console. It is read live: a change shows on the next frame.\n"
            "A Theme() starts with the defaults; keyword arguments set fields by name.\n\n"
            "Fields (all writable): font (Font | None: mcrfpy.default_font), font_size (int, px),\n"
            "ansi (tuple of 16 Colors: the terminals' palette 0-15), the floats caret_blink,\n"
            "outline_thickness, padding, tooltip_delay, and Colors for text, frames, title bars,\n"
            "text fields, buttons, tooltips, scrollbars, trees and Python syntax.\n\n"
            "Methods:\n"
            "    copy(): a new Theme with the same fields.\n"
            "    update(other): set every field from another Theme.\n"
            "    reset(): every field back to its default.\n\n"
            "Example:\n"
            "    mcrfpy.theme.panel_bg = (10, 10, 30, 200)\n"
            "    saved = mcrfpy.theme.copy(); ...; mcrfpy.theme.update(saved)\n"
        ),
        .tp_weaklistoffset = offsetof(PyThemeObject, weakreflist),
        .tp_init = (initproc)PyTheme::init,
        .tp_new = PyTheme::pynew,
    };
}
