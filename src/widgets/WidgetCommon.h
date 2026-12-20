#pragma once
// #730 (plan-730): pieces every native widget shares. The widgets (TextArea, TextInput, Button)
// are UIDrawables that own their parts privately; nothing here creates a Python object, so the
// same classes serve the engine overlay (CLAUDE.md "Engine overlay (#730)").
#include "Common.h"
#include "Python.h"
#include "InputEvent.h"
#include "PyCallable.h"
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <string>
#include <string_view>

class PyFont;
class UIDrawable;
namespace mcrf { struct Theme; }

namespace mcrf {
namespace widgets {

// The primary shortcut modifier: Cmd on macOS, Ctrl elsewhere (plan-730 §3.3).
inline bool primary(const Modifiers& m)
{
#if defined(__APPLE__)
    return m.system;
#else
    return m.ctrl;
#endif
}

// UTF-8 <-> UTF-32 for widget text. decode() expects valid UTF-8 (a Python str's bytes): a
// malformed byte decodes to U+FFFD.
std::u32string decode(std::string_view utf8);
std::string encode(std::u32string_view text);
void appendUtf8(std::string& out, uint32_t cp);

// The cells a code point takes in a widget's terminal: 0 (combining), 1 or 2 (wide), from
// libghostty-vt's own width tables, so layout and display agree.
int cellWidth(uint32_t cp);

// How a widget draws a control character it was handed as text (a name, a label, a placeholder):
// a widget paints its cells as terminal bytes, so a raw control would run as one (an ESC starts an
// escape sequence). A C0 control or DEL draws as its U+2400 control picture (ESC: U+241B), a C1
// control (U+0080-U+009F) as its 7-bit form, the ESC picture followed by the final character
// (U+009B CSI: U+241B '['). Returns how many code points it put in `out` (1 or 2), or 0 when `cp`
// is not a control and draws as itself. Only the drawing changes: the stored text keeps it.
int controlPicture(char32_t cp, char32_t (&out)[2]);

// A Python str or bytes as UTF-8 bytes (bytes are taken as they are). False with a Python
// error set otherwise.
bool textOrBytes(PyObject* value, std::string& out, const char* what);
// A Python str as UTF-8. False with TypeError set otherwise.
bool pyString(PyObject* value, std::string& out, const char* what);

// `font` / `font_size` overrides: the font a widget draws with is its own if set, else the
// theme's (theme.effectiveFont()); the size likewise (0: the theme's).
struct FontChoice {
    std::shared_ptr<PyFont> font;
    unsigned size = 0;
};
std::shared_ptr<PyFont> effectiveFont(const FontChoice& own, const Theme& theme);
unsigned effectiveFontSize(const FontChoice& own, const Theme& theme);

// The Python `theme` property of a widget: None (the global mcrfpy.theme) or a Theme.
PyObject* themeToPython(const std::shared_ptr<Theme>& own);
bool themeFromPython(PyObject* value, std::shared_ptr<Theme>& out);
// The `font` property: None or a Font; `font_size`: None or an int 1..2048.
PyObject* fontToPython(const FontChoice& own);
bool fontFromPython(PyObject* value, FontChoice& own);
PyObject* fontSizeToPython(const FontChoice& own);
bool fontSizeFromPython(PyObject* value, FontChoice& own);

// mcrf::Color with its alpha scaled by an opacity.
inline mcrf::Color faded(mcrf::Color c, float opacity)
{
    c.a = static_cast<std::uint8_t>(c.a * opacity);
    return c;
}

// Call a Python callback whose return value is not read (on_change, on_toggle, on_press). A
// raise is reported as a callback error (#569). The arguments are borrowed references, none null,
// passed by vectorcall: no argument tuple is built, so there is nothing that can fail to pack.
void callIgnoringResult(PyObject* callable, std::initializer_list<PyObject*> args, const char* what);

// Small Python property helpers shared by the widgets (each false/-1 with a Python error set).
bool refuseDelete(PyObject* value, const char* name);          // true (and AttributeError) on del
bool pyBool(PyObject* value, bool& out, const char* name);    // exactly a bool
PyObject* pyStr(const std::string& utf8);                      // new reference
// A one-line label: a str with no control characters.
bool pyLabel(PyObject* value, std::string& out, const char* name);
// A callable property: None clears it.
bool setCallable(std::unique_ptr<PyCallable>& c, PyObject* value, const char* name);
PyObject* getCallable(const std::unique_ptr<PyCallable>& c);   // new reference (None if unset)

// Focus helpers (plan-730 §6.3). The focus of the root `d` is under: the engine overlay's when
// it is overlay content, else its scene's. Read without validating (no Python runs): what a
// widget draws with.
std::shared_ptr<UIDrawable> rootFocus(const UIDrawable& d);
// Whether the root's focus is `d` or a descendant of it.
bool focusWithin(const UIDrawable& d);
// Move the focus of the root `d` is under to `d` (the overlay's setFocus, else the scene's).
// False (and nothing happens) when `d` is under no root or is hidden. Runs focus callbacks.
bool requestFocus(const std::shared_ptr<UIDrawable>& d);
// Whether `d` is `ancestor` or below it (parent links only).
bool isWithin(const UIDrawable& d, const UIDrawable& ancestor);

}  // namespace widgets
}  // namespace mcrf

// The getters/setters every widget has (position, size, name, z_index, on_click and the shared
// drawable groups), for a type whose PyObjectsEnum is ENUM. Needs `typedef ... PyObjectType`.
#define MCRF_WIDGET_GETSETTERS(ENUM, TYPENAME) \
    {"x", (getter)UIDrawable::get_float_member, (setter)UIDrawable::set_float_member, \
     MCRF_PROPERTY(x, "X coordinate of the top-left corner (float)."), (void*)((intptr_t)PyObjectsEnum::ENUM << 8 | 0)}, \
    {"y", (getter)UIDrawable::get_float_member, (setter)UIDrawable::set_float_member, \
     MCRF_PROPERTY(y, "Y coordinate of the top-left corner (float)."), (void*)((intptr_t)PyObjectsEnum::ENUM << 8 | 1)}, \
    {"w", (getter)UIDrawable::get_float_member, (setter)UIDrawable::set_float_member, \
     MCRF_PROPERTY(w, "Width in pixels (float)."), (void*)((intptr_t)PyObjectsEnum::ENUM << 8 | 2)}, \
    {"h", (getter)UIDrawable::get_float_member, (setter)UIDrawable::set_float_member, \
     MCRF_PROPERTY(h, "Height in pixels (float)."), (void*)((intptr_t)PyObjectsEnum::ENUM << 8 | 3)}, \
    {"size", (getter)UIDrawable::get_size_vec, (setter)UIDrawable::set_size_vec, \
     MCRF_PROPERTY(size, "Size in pixels (Vector): (width, height)."), (void*)PyObjectsEnum::ENUM}, \
    {"pos", (getter)UIDrawable::get_pos, (setter)UIDrawable::set_pos, \
     MCRF_PROPERTY(pos, "Position of the top-left corner (Vector)."), (void*)PyObjectsEnum::ENUM}, \
    {"on_click", (getter)UIDrawable::get_click, (setter)UIDrawable::set_click, \
     MCRF_PROPERTY(on_click, MCRF_DOC_ON_CLICK_BODY " It runs before the " TYPENAME "'s own handling: a truthy return means the " TYPENAME " does nothing with that event." MCRF_INPUT_GUIDE), (void*)PyObjectsEnum::ENUM}, \
    {"z_index", (getter)UIDrawable::get_int, (setter)UIDrawable::set_int, \
     MCRF_PROPERTY(z_index, "Z-order for rendering (int, lower values rendered first)."), (void*)PyObjectsEnum::ENUM}, \
    {"name", (getter)UIDrawable::get_name, (setter)UIDrawable::set_name, \
     MCRF_PROPERTY(name, "Name for finding this element (str)."), (void*)PyObjectsEnum::ENUM}, \
    UIDRAWABLE_GETSETTERS, \
    UIDRAWABLE_PARENT_GETSETTERS(PyObjectsEnum::ENUM), \
    UIDRAWABLE_ALIGNMENT_GETSETTERS(PyObjectsEnum::ENUM)
