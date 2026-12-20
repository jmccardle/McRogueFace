#pragma once
// #550: TerminalLayer -- a TileLayer whose cells are a terminal screen, driven by
// libghostty-vt. Bytes go in through write(); bytes for the program (query replies,
// encoded input) come out through on_output. The layer does no I/O of its own.
// EXPERIMENTAL (not part of the 1.0 freeze).
//
// The emulator is the single source of truth: every write to the cells (write(), the
// curses-style helpers, and the inherited set/fill/fill_rect/apply_*) is terminal input.
// The inherited `tiles` vector holds the tile each cell shows (face resolved), and the
// layer keeps the per-cell colours and attributes beside it. They are refreshed from
// libghostty's render state lazily: when the layer is drawn, and before any read
// (prepareRead()).
//
// This header does not include the libghostty-vt headers.
#include "GridLayers.h"
#include "InputEvent.h"
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

struct GhosttyTerminalImpl;
struct GhosttyRenderStateImpl;
struct GhosttyRenderStateRowIteratorImpl;
struct GhosttyRenderStateRowCellsImpl;
struct GhosttyKeyEncoderImpl;
struct GhosttyKeyEventImpl;
struct GhosttyMouseEncoderImpl;
struct GhosttyMouseEventImpl;
struct GhosttySelectionGestureImpl;
struct GhosttySelectionGestureEventImpl;
struct GhosttyTrackedGridRefImpl;

class TerminalLayer : public TileLayer, public std::enable_shared_from_this<TerminalLayer> {
public:
    // Per-cell drawing flags (what the chunk painter needs; colours are already resolved).
    enum CellFlag : uint16_t {
        CF_DEFAULT_BG  = 1u << 0,   // background is the terminal's default: drawn only if `background` is set
        CF_FAKE_BOLD   = 1u << 1,   // bold, and the atlas has no bold glyph: draw twice, 1 px apart
        CF_FAKE_ITALIC = 1u << 2,   // italic, and the atlas has no italic glyph: shear the quad
        CF_INVISIBLE   = 1u << 3,   // SGR 8: no glyph, no lines
        CF_BLINK       = 1u << 4,   // SGR 5/6: glyph and lines hidden in the off phase
        CF_UNDERLINE   = 1u << 5,
        CF_UNDERLINE2  = 1u << 6,   // double underline (with CF_UNDERLINE)
        CF_STRIKE      = 1u << 7,
        CF_OVERLINE    = 1u << 8,
        // #565: the other SGR 4:x underline styles (with CF_UNDERLINE; at most one is set).
        CF_UL_CURLY    = 1u << 13,
        CF_UL_DOTTED   = 1u << 14,
        CF_UL_DASHED   = 1u << 15,
        CF_SELECTED    = 1u << 9,   // inside the selection: colours already swapped (#577)
    };

    // Throws std::runtime_error naming the libghostty call that failed.
    TerminalLayer(int z_index, int cols, int rows, std::shared_ptr<PyTexture> texture, size_t scrollback);
    ~TerminalLayer() override;
    TerminalLayer(const TerminalLayer&) = delete;
    TerminalLayer& operator=(const TerminalLayer&) = delete;

    // ---- GridLayer / TileLayer --------------------------------------------------------
    void resize(int new_grid_x, int new_grid_y) override;
    void renderChunkToTexture(mcrf::render::RenderContext& ctx, int chunk_x, int chunk_y,
                              int cell_width, int cell_height) override;
    void render(mcrf::render::RenderContext& ctx,
               float left_spritepixels, float top_spritepixels,
               int left_edge, int top_edge, int x_limit, int y_limit,
               float zoom, int cell_width, int cell_height) override;
    void prepareRead() override;

    // ---- terminal ---------------------------------------------------------------------
    // resize() without its error handling (#576): a libghostty failure throws, and output the
    // resize produced (the mode-2048 size report) stays in pending_output for the caller.
    void resizeTerminal(int cols, int rows);
    bool hasTerminal() const { return term_ != nullptr; }
    size_t scrollback() const { return scrollback_; }
    // Program output in. Requires hasTerminal(). Replies collect in pending_output. Layer
    // input queued by submit() while the program's output stopped mid-sequence is applied the
    // moment its sequence completes inside this stream.
    void feed(const uint8_t* data, size_t len);
    void feed(const std::string& s) { feed(reinterpret_cast<const uint8_t*>(s.data()), s.size()); }

    // Terminal input written by the layer itself (the helpers, set/fill/...). Applied now if the
    // program's stream is at ground, otherwise queued until it is (a write() that ends inside a
    // sequence must not have the layer's bytes spliced into it). `placed`: wrap it so it lands
    // at absolute cells and leaves the program's state as it was (see writePlaced).
    void submit(const std::string& body, bool placed);
    bool hasQueuedInput() const { return !queued_.empty(); }

    // Refresh the cells from the emulator if anything changed since the last sync.
    // `notify`: report changed chunks to the grid (false inside the render pass).
    void sync(bool notify);

    // Input encoders. Each appends the bytes for the program to pending_output and
    // returns them nowhere else. mods are GHOSTTY_MODS_* bits.
    void encodeKey(int ghostty_key, int action, unsigned mods, const std::string& utf8, uint32_t unshifted);
    // `action`: 0 press, 1 release, 2 motion. `button`: GhosttyMouseButton, 0 = none.
    void encodeMouse(float cell_x, float cell_y, int button, int action, unsigned mods);
    // #730: a wheel turn of `dx`, `dy` notches (+y up, +x right): one wheel press (buttons 4-7)
    // per whole notch, each axis's fraction kept for the next turn.
    void encodeWheel(float cell_x, float cell_y, double dx, double dy, unsigned mods);
    void encodeFocus(bool gained);   // losing it also ends a selection extension (endExtension)
    // #730: complete a Shift+press selection extension still in progress (its left release was
    // lost): select_completed is set for deliverCompletedSelection(). Nothing if none is.
    void endExtension();

    // #564: key() and text() wired straight to on_key / on_text, without sending a keystroke
    // twice. A key() press that encodes a text key records its keystroke (the engine's
    // Keystroke serial), and the text of that keystroke is then dropped. A press whose bytes
    // depend on the text it types (Alt held: AltGr arrives as Ctrl+Alt, Alt+Shift+1 is ESC !;
    // kitty "report all keys") is held back until that text arrives, the next key event, or
    // the end of the frame's input (flushPendingKeys).
    struct PendingKey { int gkey; int action; unsigned mods; uint32_t own; uint64_t serial; };
    void holdKey(const PendingKey& k) { pending_key_ = k; has_pending_key_ = true; }
    void markKeystrokeEncoded(uint64_t serial) { encoded_keystroke_ = serial; }
    // Encode a held-back press as its key alone (no text came). No-op with none held.
    void resolvePendingKey();
    // The keystroke text `cp` (one code point, from on_text) of keystroke `serial` (the Text
    // event's; 0: none): true when it belongs to a keystroke key() has sent (dropped, or folded
    // into the held-back press); false when it is to be sent as text. A held press of another
    // keystroke is sent first.
    bool takeKeystrokeText(uint32_t cp, uint64_t serial);
    bool hasPendingKey() const { return has_pending_key_; }
    // Called by the engine once its input for a frame is dispatched (and before a frame).
    static void flushPendingKeys();
    // ---- input as C++ methods (#730, audit A2) ------------------------------------------
    // What the key()/text()/mouse() bindings do, for C++ callers with engine types. Each
    // encodes for the program's modes and delivers the bytes (flushOutput). Throws
    // std::invalid_argument / std::logic_error / std::runtime_error (the bindings raise
    // ValueError / RuntimeError) when the input is invalid, the layer has no size, or the
    // emulator fails; returns false only when the Python on_output (or on_select) raised.
    // `keystroke`: the engine's Keystroke serial (InputEvent::keystroke) of the key or text
    // event being handled, so a keystroke is not sent twice (#564); 0 when the input is not the
    // live event (no pairing, no hold-back).
    static bool hasKey(mcrf::Key key);   // in the key table (#598: every Key is)
    bool keyInput(mcrf::Key key, mcrf::KeyState state, const mcrf::Modifiers& mods, uint64_t keystroke);
    // Printable text only (no C0/C1 controls, no surrogates; checked before anything is sent).
    bool textInput(const std::u32string& text, uint64_t keystroke);
    // A mouse event at a cell position (fractional; outside the layer reports the nearest edge
    // cell). No button: motion only (Press/Release need a button). Reports to the program if it
    // turned mouse reporting on, else drives the selection; a completed selection is delivered
    // (on_select / select_sink) after the output.
    enum class MouseAction : uint8_t { Press, Release, Motion };
    bool mouseInput(float cell_x, float cell_y, std::optional<mcrf::MouseButton> button, MouseAction action,
                    const mcrf::Modifiers& mods);
    // Returns the GhosttyResult (GHOSTTY_REJECTED for an unsafe paste refused).
    int paste(const std::string& utf8, bool allow_unsafe);
    bool modeEnabled(uint16_t mode, bool ansi) const;
    unsigned kittyKeyboardFlags() const;
    bool altScreen() const;

    std::string title() const;
    // Visible rows as UTF-8, trailing blanks removed, joined by '\n'.
    std::string screenText();
    size_t scrollbackRows() const;
    // Rows the viewport is scrolled back from the live screen (0 = live).
    long long scrollOffset() const;
    void scrollBy(long long rows_back);
    void setScrollOffset(long long rows_back);
    // #573: back to the live screen when scroll_on_input is set and the viewport is scrolled back.
    void snapToLive();
    static bool isModifierKey(int ghostty_key);
    bool mouseReportingOn() const;
    bool swallowMouseEvent(int button, int action, bool wheel);

    // ---- selection (#577) -------------------------------------------------------------
    // The selection is the emulator's (it tracks its cells through output, scrolling and
    // reflow). False when there is none; otherwise `out` is the text ghostty copies: plain,
    // soft-wrapped rows joined, trailing blanks trimmed.
    bool selectedText(std::string& out);
    void clearSelection();
    // #730: select everything selectable, screen and history (false: nothing to select).
    bool selectAll();
    // #730: the screen and the history as plain text, as selectedText() formats a selection of
    // all of it ("" when there is nothing).
    std::string allText();
    // #730: a Shift+left press with a selection present extends that selection to the press
    // cell (and a drag from there keeps extending it) instead of starting a new one. With mouse
    // reporting on, Shift+press is already the selection override, so the same press extends.
    // Set by the event that completed a selection drag (its left release or, when that was lost,
    // #590, the next left press), with the text read at that moment; delivered (on_select or
    // the select sink) by deliverCompletedSelection() after the event has been handled.
    bool select_completed = false;
    std::string select_completed_text;
    PyObject* on_select = nullptr;   // strong ref, or nullptr

    // Palette: the current 256 colours (OSC 4 overrides included); setting replaces the
    // default palette (an empty vector restores the built-in one).
    std::vector<mcrf::Color> palette() const;
    void setPalette(const std::vector<mcrf::Color>& colours);

    // #730: the default foreground (also the cursor's default colour); the native widgets set
    // it from theme.text. Cells with no colour of their own follow it.
    void setForeground(const mcrf::Color& colour);
    // #730: selected cells drawn on this background with their own foreground, instead of
    // inverted (nullptr, the default: inverted, as SGR 7). The widgets use theme.selection_bg.
    void setSelectionBackground(const mcrf::Color* colour);
    // #730: the default cursor colour (nullptr: the default foreground, as before). A program's
    // OSC 12 still overrides it.
    void setCursorColour(const mcrf::Color* colour);

    // Default background: unset (nullptr) leaves default-background cells undrawn.
    bool hasBackground() const { return has_background_; }
    mcrf::Color background() const { return background_; }
    void setBackground(const mcrf::Color* colour);

    // Blink: seconds per phase, 0 = steady.
    double blinkInterval() const { return blink_interval_ms_ / 1000.0; }
    void setBlinkInterval(double seconds);
    bool blinkOn() const { return blink_on_; }

    // Cursor state from the last sync.
    bool cursorInViewport() const { return cursor_in_view_; }
    int cursorX() const { return cursor_x_; }
    int cursorY() const { return cursor_y_; }
    bool cursorVisible() const { return cursor_visible_; }   // DECTCEM
    bool cursorBlinking() const { return cursor_blinking_; }
    int cursorStyle() const { return cursor_style_; }         // GhosttyCursorStyle
    bool show_cursor = true;                                  // drawn by the layer at all
    // #730 (A8): draw every cell in the default colours, keeping the cells' own (a toggle).
    bool ignoreColors() const { return ignore_colors_; }
    void setIgnoreColors(bool on);
    bool scroll_on_input = true;                              // input that sends bytes snaps the viewport to live (#573)

    // Cell attributes (stored beside `tiles`), for tests and the painter.
    const std::vector<mcrf::Color>& fgColours() const { return fg_; }
    const std::vector<mcrf::Color>& bgColours() const { return bg_; }
    const std::vector<mcrf::Color>& underlineColours() const { return ul_; }   // #565: SGR 58, else fg
    const std::vector<uint16_t>& cellFlags() const { return flags_; }

    // A texture swap: every cell is mapped to the new atlas at the next sync.
    void textureChanged();

    // Bytes for the program, waiting to be handed to on_output (TerminalLayer.cpp).
    std::string pending_output;
    bool flushing = false;
    PyObject* on_output = nullptr;   // strong ref, or nullptr

    // ---- sinks (#730, audit A1/A4) ----------------------------------------------------
    // Where the layer's results go when its owner is C++ (the native widgets): program output
    // (query replies, encoded input), the text of a completed selection, and engine-internal
    // errors. The Python properties on_output / on_select are the other implementation of the
    // first two: when one is set it is used and the native sink is not (a layer Python made has
    // no native sinks, and a widget's layer is never handed to Python, so in practice a layer has
    // one or the other). Native sinks must not throw; one that does is reported as an
    // engine-internal error.
    using OutputSink = std::function<void(const std::string& bytes)>;
    using SelectSink = std::function<void(const std::string& text)>;
    using ErrorSink = std::function<void(const std::string& message)>;
    OutputSink output_sink;
    SelectSink select_sink;
    // Engine-internal failures (a libghostty error in a resize, a draw, a read, the blink
    // clock, a held key). Empty: reported as today, as a failing engine callback is
    // (mcrf::print_callback_exception, so it fails the run under exit_on_exception, #569). An
    // owner that must not fail the run (overlay widgets, decision N3) installs its own.
    ErrorSink error_sink;
    bool hasOutputDestination() const { return on_output != nullptr || static_cast<bool>(output_sink); }
    // Hand pending_output to on_output (or the output sink), in order. Re-entrant: output queued
    // while a delivery runs is handed over after it returns. False only when the Python
    // on_output raised (its exception is set; output queued during that call stays queued).
    bool flushOutput();
    // Hand a completed selection (select_completed) to on_select (or the select sink), and clear
    // it. False only when the Python on_select raised (its exception is set).
    bool deliverCompletedSelection();
    // Report an engine-internal failure through error_sink (see above).
    void reportError(const std::exception& e);

    // Debug counter: chunk textures this layer has repainted.
    uint64_t chunk_repaints = 0;

    // Blink clock (#550): called once per simulation frame by the engine with the clock
    // its timers run on. Only layers with blinking cells (or a blinking cursor) are
    // registered, so this costs nothing while none blinks.
    static void tickAll(int now_ms);

private:
    void createTerminal(int cols, int rows);
    void writeRaw(const uint8_t* data, size_t len);
    void writeRaw(const std::string& s) { writeRaw(reinterpret_cast<const uint8_t*>(s.data()), s.size()); }
    bool atGround() const;
    void writePlaced(const std::string& body);
    void applyQueued();
    void applyDefaultColours();
    void freeAll() noexcept;
    void updateBlinkRegistration();
    void tick(int now_ms);
    void endHold();
    void fillChunkVertices(int chunk_x, int chunk_y, float cell_w, float cell_h,
                           float origin_x, float origin_y, float scale,
                           std::vector<mcrf::render::Vertex>& verts) const;
    // A mouse event the selection gesture takes (it is then neither reported nor swallowed).
    bool selectionMouse(float px, float py, uint32_t cw, uint32_t ch, int button, int action, unsigned mods,
                        bool reporting);
    void installSelection(const void* selection);   // const GhosttySelection*, or nullptr to clear
    void formatSelection(const void* selection, std::string& out);   // const GhosttySelection*
    // True when a selection exists and its last cell has been pruned from the scrollback; the
    // emulator then moves its ends to the oldest retained cell, which is not what was selected.
    bool selectionPruned() const;
    std::vector<mcrf::render::Vertex> cursor_verts_;   // drawCursor's scratch, reused (#755)
    void drawCursor(mcrf::render::RenderContext& ctx, float left_spritepixels, float top_spritepixels,
                    float zoom, int cell_width, int cell_height);

    struct Callbacks;

    GhosttyTerminalImpl* term_ = nullptr;
    GhosttyRenderStateImpl* rs_ = nullptr;
    GhosttyRenderStateRowIteratorImpl* row_it_ = nullptr;
    GhosttyRenderStateRowCellsImpl* cells_ = nullptr;
    GhosttyKeyEncoderImpl* key_enc_ = nullptr;
    GhosttyKeyEventImpl* key_ev_ = nullptr;
    GhosttyMouseEncoderImpl* mouse_enc_ = nullptr;
    GhosttyMouseEventImpl* mouse_ev_ = nullptr;
    int term_cols_ = 0, term_rows_ = 0;
    size_t scrollback_;

    std::vector<mcrf::Color> fg_, bg_, ul_;
    std::vector<uint16_t> flags_;
    std::vector<int> chunk_blink_;   // blinking cells per chunk
    int blink_cells_ = 0;

    bool callback_failed_ = false;
    struct Queued { std::string body; bool placed; };
    std::vector<Queued> queued_;   // layer input waiting for the program's stream to reach ground   // a library callback could not do its job (reported by the caller)
    bool needs_sync_ = true;
    bool force_full_ = true;
    bool screen_reverse_ = false;
    bool held_ = false;              // synchronized output (mode 2026) hold
    int hold_start_ms_ = 0;

    bool has_background_ = false;
    bool has_selection_bg_ = false;
    mcrf::Color selection_bg_ = mcrf::Color::Transparent;
    bool extending_ = false;          // #730: a Shift+press is extending the selection (drag continues it)
    bool ignore_colors_ = false;
    struct Rgb { uint8_t r, g, b; };
    Rgb nominal_fg_{255, 255, 255}, nominal_bg_{0, 0, 0};   // the library's default colours
    bool has_cursor_colour_ = false;                          // #730: else the cursor is the fg
    Rgb cursor_nominal_{255, 255, 255};
    mcrf::Color background_ = mcrf::Color::Transparent;
    mcrf::Color default_fg_ = mcrf::Color::White, default_bg_ = mcrf::Color::Black, cursor_colour_ = mcrf::Color::White;

    int blink_interval_ms_ = 500;
    bool blink_on_ = true;
    bool registered_ = false;

    bool cursor_in_view_ = false, cursor_visible_ = true, cursor_blinking_ = false, cursor_wide_ = false;
    int cursor_x_ = 0, cursor_y_ = 0, cursor_style_ = 1;

    unsigned mouse_buttons_down_ = 0;
    double wheel_rem_x_ = 0.0, wheel_rem_y_ = 0.0;   // #730: fractions of a notch not yet sent
    unsigned swallowed_buttons_ = 0;   // buttons whose press was swallowed while scrolled back (#573)

    PendingKey pending_key_{};          // #564
    bool has_pending_key_ = false;
    uint64_t encoded_keystroke_ = 0;    // #564: its text is dropped (0: none; serials start at 1)
    GhosttySelectionGestureImpl* gesture_ = nullptr;
    GhosttySelectionGestureEventImpl* gesture_press_ = nullptr;
    GhosttySelectionGestureEventImpl* gesture_drag_ = nullptr;
    GhosttySelectionGestureEventImpl* gesture_release_ = nullptr;
    bool selecting_ = false;          // a left press started a selection drag; its release ends it
    bool selecting_alt_ = false;      // the screen it started on (a switch abandons the drag)
    bool gesture_selected_ = false;   // the drag has produced a selection
    bool drag_abandoned_ = false;     // the screen switched mid-drag: the rest of it is ignored
    float drag_px_ = 0, drag_py_ = 0; // #590: the drag's last position, where a press that follows a lost release ends it
    GhosttyTrackedGridRefImpl* selection_end_ = nullptr;   // follows the selection's last cell
};

namespace mcrfpydef {
    extern PyTypeObject PyTerminalLayerType;
}

// Python-facing pieces GridLayers.cpp and UIGridPoint.cpp need.
namespace TerminalLayerAPI {
    // Write `value` (a tile index or a one-character str, as TerminalLayer.set takes) at
    // (x, y) through the terminal (a GridPoint write). Returns false with a Python error set.
    bool set_cell(const std::shared_ptr<TerminalLayer>& layer, int x, int y, PyObject* value);
    // Hand pending_output to on_output where no Python caller can receive an error (a
    // resize from the grid): a failure is reported as engine callbacks report theirs.
    void flush_from_engine(const std::shared_ptr<TerminalLayer>& layer);
    // TileLayer's writers dispatch here when called on a TerminalLayer (GridLayers.cpp), so
    // no path writes `tiles` directly: the same behaviour as the TerminalLayer's own methods.
    PyObject* py_set(PyObject* self, PyObject* args);
    PyObject* py_fill(PyObject* self, PyObject* args);
    PyObject* py_fill_rect(PyObject* self, PyObject* args, PyObject* kwds);
    int py_ass_subscript(PyObject* self, PyObject* key, PyObject* value);
    PyObject* py_apply_threshold(PyObject* self, PyObject* args, PyObject* kwds);
    PyObject* py_apply_ranges(PyObject* self, PyObject* args);
    int py_set_texture(PyObject* self, PyObject* value);
}
