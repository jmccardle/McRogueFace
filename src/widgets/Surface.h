#pragma once
// #730 (plan-730 §3.3): a terminal cell surface that a widget paints, factored out of
// UITextArea so every text-drawing widget (TextArea, TextInput, TreeView) composes it the same
// way (decision D1): a private GridData + UIGridView + TerminalLayer, the view parented to the
// widget (render invalidation walks up through it) but in no children collection, never
// hit-tested and never handed to Python (decision N2). Nothing here creates a Python object.
//
// Two uses:
//   - a stream (TextArea(log=True)): the widget feeds bytes to term() itself;
//   - a painted surface: the widget builds each screen row as placed writes (CUP, SGR + text,
//     EL, through mcrf::TerminalWriter) and hands them to paintRow(); only rows whose bytes
//     differ from the last paint are fed (endPaint), with the cursor state. Autowrap is off
//     (setPaintedModes), so a row never spills.
#include "Common.h"
#include "render/RenderContext.h"   // #755: what render() draws through
#include <memory>
#include <string>
#include <utility>
#include <vector>

class GridData;
class UIDrawable;
class UIGridView;
class TerminalLayer;
class PyTexture;
namespace mcrf { struct Theme; }

namespace mcrf::widgets {

class Surface {
public:
    struct Options {
        size_t scrollback = 0;     // history lines (a stream); 0 for a painted surface
        bool show_cursor = true;
    };

    // Make the view and parent it to `owner`. Throws std::logic_error if already built.
    void build(const std::shared_ptr<UIDrawable>& owner);
    bool built() const { return term_ != nullptr; }

    // A cols x rows grid of `atlas` cells (the terminal is made on the first call, with `opts`;
    // later calls keep its options). False when nothing changed; true when the grid was
    // (re)made, which also forgets what was painted.
    bool layout(const std::shared_ptr<PyTexture>& atlas, int cols, int rows, const Options& opts);

    // The cells a widget `size` pixels big gets inside `pad` on each side, at least 1 x 1. False
    // (cols/rows untouched) when a terminal cannot have that many: at most 65535 each.
    static bool fitCells(mcrf::Vector2f size, mcrf::Vector2i cell, float pad, int& cols, int& rows);
    // checkSize() for a widget on a surface: fitCells(), else ValueError naming `what`.
    static bool checkFits(mcrf::Vector2f size, mcrf::Vector2i cell, float pad, const char* what);

    int columns() const;
    int rows() const;
    mcrf::Vector2i cellSize() const;              // (1, 1) before the first layout
    const std::shared_ptr<PyTexture>& atlas() const { return atlas_; }
    TerminalLayer* term() const { return term_.get(); }

    // The theme's colours: default foreground theme.text, no default background (the widget's
    // own background shows through), selection theme.selection_bg, palette 0-15 theme.ansi, then
    // `slots` (palette index, colour) over the rest.
    void applyColours(const Theme& t, const std::vector<std::pair<int, mcrf::Color>>& slots);
    // A painted surface: autowrap off, the cursor a bar in theme.caret blinking at
    // theme.caret_blink (steady at 0). Forgets what was painted.
    void setPaintedModes(const Theme& t);

    // ---- painting ----
    void invalidate();                          // every row repaints next time
    void beginPaint();                          // before the rows of one paint
    void paintRow(int row, std::string bytes);  // queued only if it differs from the last paint
    // Feed the queued rows and `cursor` (the cursor's escape sequences) if anything changed.
    // Returns true if anything was fed.
    bool endPaint(const std::string& cursor);

    // Draw at `origin` (the cells' top-left, in the owner's local space).
    void draw(mcrf::Vector2f origin, float opacity, mcrf::Vector2f owner_offset, mcrf::render::RenderContext& ctx);

private:
    std::shared_ptr<GridData> grid_;
    std::shared_ptr<UIGridView> view_;
    std::shared_ptr<TerminalLayer> term_;
    std::shared_ptr<PyTexture> atlas_;
    std::vector<std::string> painted_;          // per screen row, the bytes last fed
    std::string painted_cursor_;
    std::string out_;                           // this paint's queued bytes
};

}  // namespace mcrf::widgets
