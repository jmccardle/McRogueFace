#pragma once
// #730 (plan-730 §7): the engine's icons are glyphs of the shipped font,
// assets/McRogueFaceMono-Regular.ttf (no icon asset). Every one is in the font and in the widget
// atlas's charset (mcrf::widgetCodepoints); tests/unit/widget_icons_test.py reads this list and
// checks both. One `MCRF_ICON(name, codepoint)` per line: the test parses these lines.
#include <cstdint>

namespace mcrf {
namespace icons {

#define MCRF_ICONS(MCRF_ICON) \
    MCRF_ICON(close,          0x2715) /* ✕ */ \
    MCRF_ICON(minimize,       0x2212) /* − */ \
    MCRF_ICON(restore,        0x2750) /* ❐ */ \
    MCRF_ICON(copy,           0x2398) /* ⎘ */ \
    MCRF_ICON(paste,          0x2397) /* ⎗ */ \
    MCRF_ICON(run,            0x25B6) /* ▶ */ \
    MCRF_ICON(submit,         0x23CE) /* ⏎ */ \
    MCRF_ICON(clear,          0x232B) /* ⌫ */ \
    MCRF_ICON(color_on,       0x25D0) /* ◐ */ \
    MCRF_ICON(color_off,      0x25CB) /* ○ */ \
    MCRF_ICON(syntax,         0x00B6) /* ¶ */ \
    MCRF_ICON(lock,           0x25A3) /* ▣ */ \
    MCRF_ICON(unlock,         0x25A2) /* ▢ */ \
    MCRF_ICON(font_smaller,   0x2296) /* ⊖ */ \
    MCRF_ICON(font_larger,    0x2295) /* ⊕ */ \
    MCRF_ICON(expand,         0x25B8) /* ▸ */ \
    MCRF_ICON(collapse,       0x25BE) /* ▾ */ \
    MCRF_ICON(guide_vertical, 0x2502) /* │ */ \
    MCRF_ICON(guide_branch,   0x251C) /* ├ */ \
    MCRF_ICON(guide_last,     0x2514) /* └ */ \
    MCRF_ICON(checked,        0x2611) /* ☑ */ \
    MCRF_ICON(unchecked,      0x2610) /* ☐ */ \
    MCRF_ICON(python_backed,  0x2022) /* • */ \
    MCRF_ICON(edit,           0x270E) /* ✎ */ \
    MCRF_ICON(explorer,       0x2261) /* ≡ (☰ U+2630 is two cells wide in the terminal) */ \
    MCRF_ICON(refresh,        0x21BB) /* ↻ */ \
    MCRF_ICON(resize_grip,    0x25E2) /* ◢ */

#define MCRF_ICON_CONST(name, cp) constexpr char32_t name = cp;
MCRF_ICONS(MCRF_ICON_CONST)
#undef MCRF_ICON_CONST

}  // namespace icons
}  // namespace mcrf
