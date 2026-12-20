// #550: TerminalLayer -- see TerminalLayer.h. EXPERIMENTAL (not part of the 1.0 freeze).
#include "TerminalLayer.h"

#include <ghostty/vt.h>

#include <algorithm>
#include <climits>
#include <cstdio>
#include <optional>
#include <cmath>
#include <sstream>
#include <stdexcept>
#include <regex>
#include <unordered_set>
#include <utility>

#include "EastAsianWide.h"
#include "FontAtlas.h"
#include "TerminalWriter.h"
#include "GameEngine.h"
#include "GridData.h"
#include "McRFPy_API.h"
#include "McRFPy_Doc.h"
#include "PyColor.h"
#include "PyInputState.h"
#include "PyKey.h"
#include "PyMouseButton.h"
#include "PyPositionHelper.h"
#include "PyFont.h"
#include "PyTexture.h"
#include "PyWrap.h"
#include "Resources.h"
#include "UIGridView.h"

static_assert(TerminalLayer::CF_SELECTED < (1u << 16), "cell flags fit 16 bits");

// =============================================================================
// Helpers
// =============================================================================

namespace {

// Every library result goes through here: anything but success throws, naming the call.
void ck(GhosttyResult r, const char* call) {
    if (r != GHOSTTY_SUCCESS)
        throw std::runtime_error(std::string("libghostty-vt: ") + call + " failed with GhosttyResult " +
                                 std::to_string(static_cast<int>(r)));
}

mcrf::Color rgb(const GhosttyColorRgb& c) { return mcrf::Color(c.r, c.g, c.b, 255); }

// The engine clock the timers run on (headless: the simulation clock step() advances).
int engineNowMs() {
    GameEngine* g = Resources::game;
    if (!g) return 0;
    return g->isHeadless() ? g->getSimulationTime() : g->runtime.elapsedMilliseconds();
}

constexpr int kHoldTimeoutMs = 1000;   // a synchronized-output hold longer than this is ended

void appendUtf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) out += static_cast<char>(cp);
    else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

// Never destroyed: a layer released during interpreter teardown, after static destructors
// have started, must still find it.
std::unordered_set<TerminalLayer*>& blinkRegistry() {
    static auto* layers = new std::unordered_set<TerminalLayer*>();
    return *layers;
}

// The tile a cell shows for codepoint `cp` in the requested style. Sets CF_FAKE_* when the
// atlas has no glyph in that face (the painter fakes the style instead).
int resolveTile(const FontAtlasData& fa, uint32_t cp, bool bold, bool italic, uint16_t& flags) {
    if (bold && fa.has_bold) {
        auto it = fa.index.find(FontAtlasData::key(FontAtlasData::BOLD, cp));
        if (it != fa.index.end()) {
            if (italic) flags |= TerminalLayer::CF_FAKE_ITALIC;
            return it->second;
        }
    }
    if (italic && fa.has_italic) {
        auto it = fa.index.find(FontAtlasData::key(FontAtlasData::ITALIC, cp));
        if (it != fa.index.end()) {
            if (bold) flags |= TerminalLayer::CF_FAKE_BOLD;
            return it->second;
        }
    }
    auto it = fa.index.find(FontAtlasData::key(FontAtlasData::REGULAR, cp));
    if (it == fa.index.end()) return fa.box_tile;   // a codepoint the atlas lacks: the box
    if (bold) flags |= TerminalLayer::CF_FAKE_BOLD;
    if (italic) flags |= TerminalLayer::CF_FAKE_ITALIC;
    return it->second;
}

}  // namespace

// =============================================================================
// libghostty callbacks: plain C, run synchronously inside library calls. Nothing may
// unwind through the library, so failures are recorded and reported by the caller.
// =============================================================================

struct TerminalLayer::Callbacks {
    static void writePty(GhosttyTerminal, void* userdata, const uint8_t* data, size_t len) {
        auto* self = static_cast<TerminalLayer*>(userdata);
        try {
            self->pending_output.append(reinterpret_cast<const char*>(data), len);
        } catch (...) {
            self->callback_failed_ = true;
        }
    }
    // Answers CSI 14t / 16t / 18t / 19t and mode 2048: grid size in cells, and the texture's
    // sprite size as the cell size in pixels. No texture means no pixel size to give, so the
    // query is left unanswered (false) rather than reported as 0.
    static bool size(GhosttyTerminal, void* userdata, GhosttySizeReportSize* out) {
        auto* self = static_cast<TerminalLayer*>(userdata);
        if (!self->texture) return false;
        out->rows = static_cast<uint16_t>(self->grid_y);   // already the new size when a resize reports
        out->columns = static_cast<uint16_t>(self->grid_x);
        out->cell_width = static_cast<uint32_t>(self->texture->sprite_width);
        out->cell_height = static_cast<uint32_t>(self->texture->sprite_height);
        return true;
    }
    static void renderHold(GhosttyTerminal, void* userdata, bool held) {
        auto* self = static_cast<TerminalLayer*>(userdata);
        if (held) {
            // Capture the frame the program wants left on screen while it draws the next one.
            if (ghostty_render_state_update(self->rs_, self->term_) != GHOSTTY_SUCCESS) {
                self->callback_failed_ = true;
                return;
            }
            self->hold_start_ms_ = engineNowMs();
        }
        self->held_ = held;
        self->needs_sync_ = true;
    }
    static void reset(GhosttyTerminal, void* userdata) {
        // A full reset (RIS) starts the program's mouse state over: no swallowed press survives it (#573).
        static_cast<TerminalLayer*>(userdata)->swallowed_buttons_ = 0;
    }
};

// =============================================================================
// Lifecycle
// =============================================================================

TerminalLayer::TerminalLayer(int z_index, int cols, int rows, std::shared_ptr<PyTexture> tex, size_t scrollback)
    : TileLayer(z_index, cols, rows, nullptr, std::move(tex)), scrollback_(scrollback)
{
    fg_.assign(static_cast<size_t>(cols) * rows, mcrf::Color::White);
    ul_.assign(static_cast<size_t>(cols) * rows, mcrf::Color::White);
    bg_.assign(static_cast<size_t>(cols) * rows, mcrf::Color::Black);
    flags_.assign(static_cast<size_t>(cols) * rows, CF_DEFAULT_BG);
    chunk_blink_.assign(chunk_dirty.size(), 0);
    if (cols > 0 && rows > 0) createTerminal(cols, rows);
}

TerminalLayer::~TerminalLayer() {
    if (registered_) blinkRegistry().erase(this);
    freeAll();
    if (on_output && mcrf::python_alive()) Py_CLEAR(on_output);
    if (on_select && mcrf::python_alive()) Py_CLEAR(on_select);
}

void TerminalLayer::freeAll() noexcept {
    // Each handle is freed once and nulled; every free accepts NULL. The gesture releases its
    // tracked references through the terminal, so it goes first.
    ghostty_selection_gesture_event_free(gesture_release_);
    ghostty_selection_gesture_event_free(gesture_drag_);
    ghostty_selection_gesture_event_free(gesture_press_);
    ghostty_selection_gesture_free(gesture_, term_);
    ghostty_tracked_grid_ref_free(selection_end_);   // valid before or after the terminal's free
    selection_end_ = nullptr;
    gesture_release_ = nullptr; gesture_drag_ = nullptr; gesture_press_ = nullptr; gesture_ = nullptr;
    selecting_ = false;
    ghostty_mouse_event_free(reinterpret_cast<GhosttyMouseEvent>(mouse_ev_));
    ghostty_mouse_encoder_free(reinterpret_cast<GhosttyMouseEncoder>(mouse_enc_));
    ghostty_key_event_free(key_ev_);
    ghostty_key_encoder_free(key_enc_);
    ghostty_render_state_row_cells_free(cells_);
    ghostty_render_state_row_iterator_free(row_it_);
    ghostty_render_state_free(rs_);
    ghostty_terminal_free(term_);
    mouse_ev_ = nullptr; mouse_enc_ = nullptr; key_ev_ = nullptr; key_enc_ = nullptr;
    cells_ = nullptr; row_it_ = nullptr; rs_ = nullptr; term_ = nullptr;
}

void TerminalLayer::createTerminal(int cols, int rows) {
    if (cols > UINT16_MAX || rows > UINT16_MAX)
        throw std::invalid_argument("TerminalLayer: columns and rows must be at most 65535");
    try {
        ck(ghostty_terminal_new(nullptr, &term_, static_cast<uint16_t>(cols), static_cast<uint16_t>(rows)),
           "ghostty_terminal_new");
        ck(ghostty_terminal_set(term_, GHOSTTY_TERMINAL_OPT_USERDATA, this), "ghostty_terminal_set(USERDATA)");
        // Callback options take the function pointer itself as the value.
        ck(ghostty_terminal_set(term_, GHOSTTY_TERMINAL_OPT_WRITE_PTY,
                                reinterpret_cast<const void*>(&Callbacks::writePty)),
           "ghostty_terminal_set(WRITE_PTY)");
        ck(ghostty_terminal_set(term_, GHOSTTY_TERMINAL_OPT_SIZE, reinterpret_cast<const void*>(&Callbacks::size)),
           "ghostty_terminal_set(SIZE)");
        ck(ghostty_terminal_set(term_, GHOSTTY_TERMINAL_OPT_RENDER_HOLD,
                                reinterpret_cast<const void*>(&Callbacks::renderHold)),
           "ghostty_terminal_set(RENDER_HOLD)");
        ck(ghostty_terminal_set(term_, GHOSTTY_TERMINAL_OPT_RESET,
                                reinterpret_cast<const void*>(&Callbacks::reset)),
           "ghostty_terminal_set(RESET)");
        // Two limits apply, whichever is reached first; lift the byte limit when lines are asked for.
        size_t max_bytes = scrollback_ == 0 ? 0 : SIZE_MAX;
        ck(ghostty_terminal_set(term_, GHOSTTY_TERMINAL_OPT_SCROLLBACK_MAX_BYTES, &max_bytes),
           "ghostty_terminal_set(SCROLLBACK_MAX_BYTES)");
        if (scrollback_ != 0) {
            size_t lines = scrollback_;
            ck(ghostty_terminal_set(term_, GHOSTTY_TERMINAL_OPT_SCROLLBACK_MAX_LINES, &lines),
               "ghostty_terminal_set(SCROLLBACK_MAX_LINES)");
        }
        // No images are drawn, so the Kitty graphics protocol is switched off (its query
        // then gets no reply instead of a false OK).
        uint64_t limit = 0;
        GhosttyResult r = ghostty_terminal_set(term_, GHOSTTY_TERMINAL_OPT_KITTY_IMAGE_STORAGE_LIMIT, &limit);
        if (r != GHOSTTY_UNSUPPORTED) ck(r, "ghostty_terminal_set(KITTY_IMAGE_STORAGE_LIMIT)");
        if (texture) {
            ck(ghostty_terminal_resize(term_, static_cast<uint16_t>(cols), static_cast<uint16_t>(rows),
                                       static_cast<uint32_t>(texture->sprite_width),
                                       static_cast<uint32_t>(texture->sprite_height)),
               "ghostty_terminal_resize");
        }
        ck(ghostty_render_state_new(nullptr, &rs_), "ghostty_render_state_new");
        // The colours the library draws by default, made explicit: a program asking for the
        // default foreground, background or cursor colour (OSC 10/11/12 ?) gets an answer
        // only for colours that are set.
        ck(ghostty_render_state_update(rs_, term_), "ghostty_render_state_update");
        GhosttyRenderStateColors colors = GHOSTTY_INIT_SIZED(GhosttyRenderStateColors);
        ck(ghostty_render_state_get(rs_, GHOSTTY_RENDER_STATE_DATA_COLORS, &colors), "ghostty_render_state_get(COLORS)");
        nominal_fg_ = Rgb{colors.foreground.r, colors.foreground.g, colors.foreground.b};
        nominal_bg_ = Rgb{colors.background.r, colors.background.g, colors.background.b};
        applyDefaultColours();
        ck(ghostty_render_state_row_iterator_new(nullptr, &row_it_), "ghostty_render_state_row_iterator_new");
        ck(ghostty_render_state_row_cells_new(nullptr, &cells_), "ghostty_render_state_row_cells_new");
        ck(ghostty_key_encoder_new(nullptr, &key_enc_), "ghostty_key_encoder_new");
        ck(ghostty_key_event_new(nullptr, &key_ev_), "ghostty_key_event_new");
        GhosttyMouseEncoder menc = nullptr;
        ck(ghostty_mouse_encoder_new(nullptr, &menc), "ghostty_mouse_encoder_new");
        mouse_enc_ = reinterpret_cast<GhosttyMouseEncoderImpl*>(menc);
        GhosttyMouseEvent mev = nullptr;
        ck(ghostty_mouse_event_new(nullptr, &mev), "ghostty_mouse_event_new");
        mouse_ev_ = reinterpret_cast<GhosttyMouseEventImpl*>(mev);
        ck(ghostty_selection_gesture_new(nullptr, &gesture_), "ghostty_selection_gesture_new");
        ck(ghostty_selection_gesture_event_new(nullptr, &gesture_press_, GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_PRESS),
           "ghostty_selection_gesture_event_new(PRESS)");
        ck(ghostty_selection_gesture_event_new(nullptr, &gesture_drag_, GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_DRAG),
           "ghostty_selection_gesture_event_new(DRAG)");
        ck(ghostty_selection_gesture_event_new(nullptr, &gesture_release_, GHOSTTY_SELECTION_GESTURE_EVENT_TYPE_RELEASE),
           "ghostty_selection_gesture_event_new(RELEASE)");
    } catch (...) {
        freeAll();
        throw;
    }
    term_cols_ = cols;
    term_rows_ = rows;
    needs_sync_ = true;
    force_full_ = true;
}

void TerminalLayer::resize(int new_grid_x, int new_grid_y) {
    try {
        resizeTerminal(new_grid_x, new_grid_y);
    } catch (const std::exception& e) {
        // resize() is reached from grid setters that cannot fail, so this is reported like a
        // failing engine callback (error_sink); the layer then reports the size mismatch when drawn.
        reportError(e);
    }
    // A resize can produce output (an in-band size report, mode 2048). No Python caller
    // gets it from here, so it is delivered the way an engine callback is (last: the
    // callback may drop the last reference to this layer).
    if (!pending_output.empty()) TerminalLayerAPI::flush_from_engine(shared_from_this());
}

void TerminalLayer::resizeTerminal(int new_grid_x, int new_grid_y) {
    TileLayer::resize(new_grid_x, new_grid_y);
    // Reflow moves content, so nothing is kept: the next sync repaints every cell.
    std::fill(tiles.begin(), tiles.end(), -1);
    const size_t n = static_cast<size_t>(new_grid_x) * new_grid_y;
    fg_.assign(n, default_fg_);
    ul_.assign(n, default_fg_);
    bg_.assign(n, default_bg_);
    flags_.assign(n, CF_DEFAULT_BG);
    chunk_blink_.assign(chunk_dirty.size(), 0);
    blink_cells_ = 0;
    force_full_ = true;
    needs_sync_ = true;
    try {
    if (new_grid_x > 0 && new_grid_y > 0) {
        if (!term_) {
            createTerminal(new_grid_x, new_grid_y);
        } else {
            if (new_grid_x > UINT16_MAX || new_grid_y > UINT16_MAX)
                throw std::invalid_argument("TerminalLayer: columns and rows must be at most 65535");
            ck(ghostty_terminal_resize(term_, static_cast<uint16_t>(new_grid_x), static_cast<uint16_t>(new_grid_y),
                                       texture ? static_cast<uint32_t>(texture->sprite_width) : 0,
                                       texture ? static_cast<uint32_t>(texture->sprite_height) : 0),
               "ghostty_terminal_resize");
            term_cols_ = new_grid_x;
            term_rows_ = new_grid_y;
        }
    }
    } catch (...) {
        updateBlinkRegistration();
        notifyGrid();
        throw;
    }
    // A size of 0 keeps the emulator (and its contents) at its last size; nothing is shown
    // and write() raises until the layer has a size again.
    updateBlinkRegistration();
    notifyGrid();
}

void TerminalLayer::textureChanged() {
    force_full_ = true;
    needs_sync_ = true;
    if (term_ && texture && grid_x > 0 && grid_y > 0) {
        // Same cells, new pixel size (reported to programs that ask, and used for mouse pixels).
        ck(ghostty_terminal_resize(term_, static_cast<uint16_t>(grid_x), static_cast<uint16_t>(grid_y),
                                   static_cast<uint32_t>(texture->sprite_width),
                                   static_cast<uint32_t>(texture->sprite_height)),
           "ghostty_terminal_resize");
    }
    markDirty();
}

// =============================================================================
// Emulator I/O
// =============================================================================

void TerminalLayer::feed(const uint8_t* data, size_t len) {
    if (!term_) throw std::logic_error("TerminalLayer has no size yet");
    size_t off = 0;
    // Queued layer input goes in at the first point the program's stream reaches ground.
    while (!queued_.empty() && off < len) {
        GhosttyTerminalWriteStop stop = GHOSTTY_INIT_SIZED(GhosttyTerminalWriteStop);
        const GhosttyResult r = ghostty_terminal_vt_write_until(term_, data + off, len - off,
                                                                GHOSTTY_TERMINAL_BOUNDARY_GROUND, &stop);
        if (r == GHOSTTY_NO_VALUE) { off = len; break; }   // all consumed, still inside a sequence
        ck(r, "ghostty_terminal_vt_write_until");
        off += stop.consumed;
        applyQueued();
    }
    if (off < len) writeRaw(data + off, len - off);
    else {
        needs_sync_ = true;
        notifyGrid();
    }
}

bool TerminalLayer::atGround() const {
    bool ground = true;
    ck(ghostty_terminal_get(term_, GHOSTTY_TERMINAL_DATA_VT_GROUND, &ground), "ghostty_terminal_get(VT_GROUND)");
    return ground;
}

void TerminalLayer::submit(const std::string& body, bool placed) {
    if (!term_) throw std::logic_error("TerminalLayer has no size yet");
    if (!queued_.empty() || !atGround()) {
        queued_.push_back({body, placed});
        return;
    }
    if (placed) writePlaced(body); else writeRaw(body);
}

void TerminalLayer::applyQueued() {
    std::vector<Queued> q;
    q.swap(queued_);
    for (const auto& e : q) {
        if (e.placed) writePlaced(e.body); else writeRaw(e.body);
    }
}

// Write layer input so that it lands at absolute cells in plain ASCII, never writes outside
// the cells it targets and leaves the program's state as it was (#567). The cursor, its pen,
// protection, pending wrap, origin mode, the character sets, the open OSC 8 hyperlink, the
// character REP repeats and the program's own saved cursor (the DECSC/DECRC slot) are saved and
// restored out of band (ghostty_terminal_cursor_state_*), so no sequence the program uses is
// involved. Insert mode, autowrap (DECAWM) and the left/right margins (DECLRMM), which that
// state does not hold, are switched off and restored exactly; DECSCA is off and no hyperlink is
// open for the placed cells. Called at ground only.
void TerminalLayer::writePlaced(const std::string& body) {
    const bool origin = modeEnabled(6, false);
    const bool insert = modeEnabled(4, true);
    const bool autowrap = modeEnabled(7, false);
    const bool lr_margins = modeEnabled(69, false);
    std::string margins;   // "l;r", restored exactly
    if (lr_margins) {
        // DECRQSS: the reply is the layer's, not the program's. Only exactly
        // ESC P 1 $ r <digits> ; <digits> s ESC \ is taken out of the output; anything else
        // stays where it is and nothing has been changed.
        const size_t before = pending_output.size();
        writeRaw(std::string("\x1bP$qs\x1b\\"));
        const std::string reply = pending_output.substr(before);
        static const std::regex shape("^\x1bP1\\$r([0-9]+;[0-9]+)s\x1b\\\\$");
        std::smatch m;
        if (!std::regex_match(reply, m, shape))
            throw std::runtime_error("TerminalLayer: the terminal did not report its left/right margins");
        margins = m[1].str();
        pending_output.resize(before);
    }
    std::string pre;
    if (origin) pre += "\x1b[?6l";
    if (insert) pre += "\x1b[4l";
    if (autowrap) pre += "\x1b[?7l";
    if (lr_margins) pre += "\x1b[?69l";
    pre += "\x1b[0\"q";
    pre += "\x1b(B\x0f";
    pre += "\x1b]8;;\x1b\\";   // close an open hyperlink: placed cells are not part of it
    std::string post;
    if (lr_margins) post += "\x1b[?69h\x1b[" + margins + "s";   // DECSLRM homes; the restore moves back
    if (insert) post += "\x1b[4h";
    if (autowrap) post += "\x1b[?7h";

    GhosttyTerminalCursorState saved = nullptr;
    ck(ghostty_terminal_cursor_state_save(term_, &saved), "ghostty_terminal_cursor_state_save");
    struct Release {
        GhosttyTerminalCursorState s;
        ~Release() { ghostty_terminal_cursor_state_free(s); }
    } release{saved};
    try {
        writeRaw(pre + body + post);
    } catch (...) {
        ghostty_terminal_cursor_state_restore(term_, saved);   // the write's error is the one reported
        throw;
    }
    // Origin mode is restored here, after the post sequences (setting DECOM would home the cursor).
    ck(ghostty_terminal_cursor_state_restore(term_, saved), "ghostty_terminal_cursor_state_restore");
}

void TerminalLayer::writeRaw(const uint8_t* data, size_t len) {
    if (len == 0) return;
    ghostty_terminal_vt_write(term_, data, len);   // never fails: malformed input is absorbed
    needs_sync_ = true;
    updateBlinkRegistration();   // a synchronized-output hold may have begun or ended
    if (callback_failed_) {
        callback_failed_ = false;
        throw std::runtime_error("libghostty-vt: a terminal callback failed (out of memory?)");
    }
    notifyGrid();
}

bool TerminalLayer::modeEnabled(uint16_t mode, bool ansi) const {
    if (!term_) return false;
    GhosttyTerminalModeConfig cfg{ghostty_mode_new(mode, ansi), false};
    ck(ghostty_terminal_get(term_, GHOSTTY_TERMINAL_DATA_MODE, &cfg), "ghostty_terminal_get(MODE)");
    return cfg.value;
}

bool TerminalLayer::altScreen() const {
    if (!term_) return false;
    GhosttyTerminalScreen screen = GHOSTTY_TERMINAL_SCREEN_PRIMARY;
    ck(ghostty_terminal_get(term_, GHOSTTY_TERMINAL_DATA_ACTIVE_SCREEN, &screen), "ghostty_terminal_get(ACTIVE_SCREEN)");
    return screen == GHOSTTY_TERMINAL_SCREEN_ALTERNATE;
}

unsigned TerminalLayer::kittyKeyboardFlags() const {
    if (!term_) return 0;
    uint8_t flags = 0;
    ck(ghostty_terminal_get(term_, GHOSTTY_TERMINAL_DATA_KITTY_KEYBOARD_FLAGS, &flags),
       "ghostty_terminal_get(KITTY_KEYBOARD_FLAGS)");
    return flags;
}

void TerminalLayer::endHold() {
    if (!held_) return;
    // Setting the mode ourselves does not invoke the hold callback, so clear the flag here.
    GhosttyTerminalModeConfig mode{GHOSTTY_MODE_SYNCHRONIZED_OUTPUT, false};
    ck(ghostty_terminal_set(term_, GHOSTTY_TERMINAL_OPT_MODE, &mode), "ghostty_terminal_set(MODE 2026)");
    held_ = false;
}

void TerminalLayer::sync(bool notify) {
    if (!term_ || grid_x <= 0 || grid_y <= 0) return;
    if (!needs_sync_ && !force_full_) return;
    if (held_ && engineNowMs() - hold_start_ms_ >= kHoldTimeoutMs) endHold();
    // Output pruned the selected rows from the scrollback: the selection is gone (#577). Not
    // installSelection(): this may run inside the render pass, which must not notify the grid.
    if (selectionPruned()) {
        ghostty_tracked_grid_ref_free(selection_end_);
        selection_end_ = nullptr;
        ck(ghostty_terminal_set(term_, GHOSTTY_TERMINAL_OPT_SELECTION, nullptr), "ghostty_terminal_set(SELECTION)");
        force_full_ = true;
    }
    if (!held_) ck(ghostty_render_state_update(rs_, term_), "ghostty_render_state_update");

    const bool reverse = modeEnabled(5, false);   // DECSCNM: the whole screen in reverse video
    if (reverse != screen_reverse_) { screen_reverse_ = reverse; force_full_ = true; }

    uint16_t cols = 0, rows = 0;
    ck(ghostty_render_state_get(rs_, GHOSTTY_RENDER_STATE_DATA_COLS, &cols), "ghostty_render_state_get(COLS)");
    ck(ghostty_render_state_get(rs_, GHOSTTY_RENDER_STATE_DATA_ROWS, &rows), "ghostty_render_state_get(ROWS)");
    if (cols != grid_x || rows != grid_y)
        throw std::runtime_error("TerminalLayer: render state is " + std::to_string(cols) + "x" +
                                 std::to_string(rows) + ", layer is " + std::to_string(grid_x) + "x" +
                                 std::to_string(grid_y));

    GhosttyRenderStateDirty dirty = GHOSTTY_RENDER_STATE_DIRTY_FALSE;
    ck(ghostty_render_state_get(rs_, GHOSTTY_RENDER_STATE_DATA_DIRTY, &dirty), "ghostty_render_state_get(DIRTY)");
    GhosttyRenderStateColors colors = GHOSTTY_INIT_SIZED(GhosttyRenderStateColors);
    ck(ghostty_render_state_get(rs_, GHOSTTY_RENDER_STATE_DATA_COLORS, &colors), "ghostty_render_state_get(COLORS)");
    const mcrf::Color dfg = rgb(colors.foreground), dbg = rgb(colors.background);
    if (dfg != default_fg_ || dbg != default_bg_) { default_fg_ = dfg; default_bg_ = dbg; force_full_ = true; }
    cursor_colour_ = colors.cursor_has_value ? rgb(colors.cursor) : default_fg_;

    const bool full = force_full_ || dirty == GHOSTTY_RENDER_STATE_DIRTY_FULL;
    bool cells_changed = false;

    if (full || dirty != GHOSTTY_RENDER_STATE_DIRTY_FALSE) {
        ck(ghostty_render_state_get(rs_, GHOSTTY_RENDER_STATE_DATA_ROW_ITERATOR, &row_it_),
           "ghostty_render_state_get(ROW_ITERATOR)");
        const FontAtlasData* fa = texture ? texture->font_atlas.get() : nullptr;
        if (!fa) throw std::runtime_error("TerminalLayer: its texture is not a font atlas");
        const int atlas_tiles = static_cast<int>(fa->tiles.size());

        static const GhosttyRenderStateRowCellsData cell_keys[3] = {
            GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_RAW,
            GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_STYLE,
            GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_GRAPHEMES_BUF,
        };
        static const GhosttyCellData raw_keys[2] = {GHOSTTY_CELL_DATA_WIDE, GHOSTTY_CELL_DATA_CONTENT_TAG};

        int rows_seen = 0;
        for (;;) {
            int y;
            if (full) {
                if (!ghostty_render_state_row_iterator_next(row_it_)) break;
                int32_t vy = 0;
                ck(ghostty_render_state_row_get(row_it_, GHOSTTY_RENDER_STATE_ROW_DATA_VIEWPORT_Y, &vy),
                   "ghostty_render_state_row_get(VIEWPORT_Y)");
                y = vy;
            } else {
                uint16_t dy = 0;
                if (!ghostty_render_state_row_iterator_next_dirty(row_it_, &dy)) break;
                y = dy;
            }
            if (y < 0 || y >= grid_y)
                throw std::runtime_error("TerminalLayer: render state row " + std::to_string(y) + " is outside the layer");
            ++rows_seen;
            ck(ghostty_render_state_row_get(row_it_, GHOSTTY_RENDER_STATE_ROW_DATA_CELLS, &cells_),
               "ghostty_render_state_row_get(CELLS)");
            // The selected columns of this row (#577), inclusive; none: sel0 > sel1.
            int sel0 = 1, sel1 = 0;
            {
                GhosttyRenderStateRowSelection rsel = GHOSTTY_INIT_SIZED(GhosttyRenderStateRowSelection);
                const GhosttyResult r = ghostty_render_state_row_get(row_it_, GHOSTTY_RENDER_STATE_ROW_DATA_SELECTION, &rsel);
                if (r == GHOSTTY_SUCCESS) { sel0 = rsel.start_x; sel1 = rsel.end_x; }
                else if (r != GHOSTTY_NO_VALUE) ck(r, "ghostty_render_state_row_get(SELECTION)");
            }

            int x = 0, span0 = INT_MAX, span1 = -1;
            int prev_tile = -1;
            bool prev_wide = false;
            while (ghostty_render_state_row_cells_next(cells_)) {
                if (x >= grid_x)
                    throw std::runtime_error("TerminalLayer: render state row has more cells than columns");
                GhosttyCell raw = 0;
                GhosttyStyle style;
                uint32_t cp_buf[1] = {0};
                GhosttyCodepointBuffer graphemes{cp_buf, 1, 0};
                void* vals[3] = {&raw, &style, &graphemes};
                GhosttyResult r = ghostty_render_state_row_cells_get_multi(cells_, 3, cell_keys, vals, nullptr);
                // OUT_OF_SPACE: a combining sequence; the base codepoint is there.
                if (r != GHOSTTY_OUT_OF_SPACE) ck(r, "ghostty_render_state_row_cells_get_multi");
                GhosttyCellWide wide = GHOSTTY_CELL_WIDE_NARROW;
                GhosttyCellContentTag tag = GHOSTTY_CELL_CONTENT_CODEPOINT;
                void* raw_vals[2] = {&wide, &tag};
                ck(ghostty_cell_get_multi(raw, 2, raw_keys, raw_vals, nullptr), "ghostty_cell_get_multi");

                const uint16_t sflags = style.flags;
                uint16_t fl = 0;
                const bool bold = sflags & GHOSTTY_STYLE_FLAG_BOLD;
                const bool italic = sflags & GHOSTTY_STYLE_FLAG_ITALIC;
                if (sflags & GHOSTTY_STYLE_FLAG_INVISIBLE) fl |= CF_INVISIBLE;
                if (sflags & GHOSTTY_STYLE_FLAG_BLINK) fl |= CF_BLINK;
                if (sflags & GHOSTTY_STYLE_FLAG_STRIKETHROUGH) fl |= CF_STRIKE;
                if (sflags & GHOSTTY_STYLE_FLAG_OVERLINE) fl |= CF_OVERLINE;
                const int ul = GHOSTTY_STYLE_UNDERLINE(style);
                if (ul != GHOSTTY_SGR_UNDERLINE_NONE) fl |= CF_UNDERLINE;
                if (ul == GHOSTTY_SGR_UNDERLINE_DOUBLE) fl |= CF_UNDERLINE2;
                else if (ul == GHOSTTY_SGR_UNDERLINE_CURLY) fl |= CF_UL_CURLY;
                else if (ul == GHOSTTY_SGR_UNDERLINE_DOTTED) fl |= CF_UL_DOTTED;
                else if (ul == GHOSTTY_SGR_UNDERLINE_DASHED) fl |= CF_UL_DASHED;

                // Tile: the glyph in the face the style asks for.
                int tile = -1;
                bool this_wide = false;
                if (wide == GHOSTTY_CELL_WIDE_SPACER_TAIL) {
                    // The right half of the wide glyph to the left, if the atlas has one.
                    if (prev_wide && prev_tile >= 0 && prev_tile + 1 < atlas_tiles &&
                        fa->tiles[prev_tile + 1].kind == FontAtlasData::Tile::GLYPH_RIGHT)
                        tile = prev_tile + 1;
                } else if (wide != GHOSTTY_CELL_WIDE_SPACER_HEAD && graphemes.len > 0) {
                    tile = resolveTile(*fa, cp_buf[0], bold, italic, fl);
                    this_wide = (wide == GHOSTTY_CELL_WIDE_WIDE);
                }
                prev_tile = tile;
                prev_wide = this_wide;

                // Colours: the style's, else a background stored in the cell, else the defaults.
                mcrf::Color fg = default_fg_, bg = default_bg_;
                bool default_bg = false;
                auto style_colour = [&](const GhosttyStyleColor& c, mcrf::Color& out) -> bool {
                    switch (c.tag) {
                        case GHOSTTY_STYLE_COLOR_NONE: return false;
                        case GHOSTTY_STYLE_COLOR_PALETTE: out = rgb(colors.palette[c.value.palette]); return true;
                        case GHOSTTY_STYLE_COLOR_RGB: out = rgb(c.value.rgb); return true;
                    }
                    throw std::runtime_error("TerminalLayer: unknown GhosttyStyleColor tag " + std::to_string(c.tag));
                };
                style_colour(style.fg_color, fg);
                if (!style_colour(style.bg_color, bg)) {
                    if (tag == GHOSTTY_CELL_CONTENT_BG_COLOR_PALETTE) {
                        GhosttyColorPaletteIndex idx = 0;
                        ck(ghostty_cell_get(raw, GHOSTTY_CELL_DATA_COLOR_PALETTE, &idx), "ghostty_cell_get(COLOR_PALETTE)");
                        bg = rgb(colors.palette[idx]);
                    } else if (tag == GHOSTTY_CELL_CONTENT_BG_COLOR_RGB) {
                        GhosttyColorRgb c{};
                        ck(ghostty_cell_get(raw, GHOSTTY_CELL_DATA_COLOR_RGB, &c), "ghostty_cell_get(COLOR_RGB)");
                        bg = rgb(c);
                    } else {
                        default_bg = true;
                    }
                }
                // #730 (A8): ignore_colors draws every cell in the default colours; the cell keeps
                // its own (the emulator's), so turning it off restores them. Attributes (inverse,
                // faint, the selection below) still apply, to the defaults.
                if (ignore_colors_) {
                    fg = default_fg_;
                    bg = default_bg_;
                    default_bg = true;
                }
                // Inverse: swap at fill time. The swapped-in background is a real colour, so it
                // is always drawn. DECSCNM (the whole screen reversed) the library applies to the
                // default colours it reports; the default background is then the foreground
                // colour, so it is drawn too.
                if (sflags & GHOSTTY_STYLE_FLAG_INVERSE) {
                    std::swap(fg, bg);
                    default_bg = false;
                }
                if (screen_reverse_) default_bg = false;
                // The selection is drawn inverted, as SGR 7 is (so a selected inverse cell shows
                // its normal colours). Applied after inverse, before faint.
                if (x >= sel0 && x <= sel1) {
                    if (has_selection_bg_) bg = selection_bg_;   // #730: the widgets' theme colour
                    else std::swap(fg, bg);
                    default_bg = false;
                    fl |= CF_SELECTED;
                }
                if (default_bg) fl |= CF_DEFAULT_BG;
                if (sflags & GHOSTTY_STYLE_FLAG_FAINT) {
                    fg.r = static_cast<std::uint8_t>(fg.r / 2);
                    fg.g = static_cast<std::uint8_t>(fg.g / 2);
                    fg.b = static_cast<std::uint8_t>(fg.b / 2);
                }
                // #565: SGR 58 colours the underline; without it the line is the text's colour.
                mcrf::Color ulc = fg;
                if (!ignore_colors_) style_colour(style.underline_color, ulc);

                const size_t i = static_cast<size_t>(y) * grid_x + x;
                if (tiles[i] != tile || fg_[i] != fg || bg_[i] != bg || flags_[i] != fl || ul_[i] != ulc) {
                    const bool was_blink = flags_[i] & CF_BLINK, is_blink = fl & CF_BLINK;
                    if (was_blink != is_blink) {
                        const int c = getChunkIndex(x, y);
                        chunk_blink_[c] += is_blink ? 1 : -1;
                        blink_cells_ += is_blink ? 1 : -1;
                    }
                    tiles[i] = tile; fg_[i] = fg; bg_[i] = bg; flags_[i] = fl; ul_[i] = ulc;
                    span0 = std::min(span0, x);
                    span1 = std::max(span1, x);
                }
                ++x;
            }
            if (x != grid_x)
                throw std::runtime_error("TerminalLayer: render state row has fewer cells than columns");
            if (span1 >= 0) {
                cells_changed = true;
                for (int cx = span0 / CHUNK_SIZE; cx <= span1 / CHUNK_SIZE; ++cx)
                    chunk_dirty[(y / CHUNK_SIZE) * chunks_x + cx] = true;
            }
        }
        if (full && rows_seen != grid_y)
            throw std::runtime_error("TerminalLayer: render state iterated " + std::to_string(rows_seen) +
                                     " rows, expected " + std::to_string(grid_y));
    }

    // The cursor lives outside the cells: a change here repaints no chunk.
    GhosttyRenderStateCursor cur = GHOSTTY_INIT_SIZED(GhosttyRenderStateCursor);
    ck(ghostty_render_state_get(rs_, GHOSTTY_RENDER_STATE_DATA_CURSOR, &cur), "ghostty_render_state_get(CURSOR)");
    const bool in_view = cur.viewport_has_value;
    const int cx = in_view ? cur.viewport_x : 0, cy = in_view ? cur.viewport_y : 0;
    const bool cursor_changed = in_view != cursor_in_view_ || cx != cursor_x_ || cy != cursor_y_ ||
                                cur.visible != cursor_visible_ || cur.blinking != cursor_blinking_ ||
                                static_cast<int>(cur.visual_style) != cursor_style_ || cur.wide_tail != cursor_wide_;
    cursor_in_view_ = in_view;
    cursor_x_ = cx;
    cursor_y_ = cy;
    cursor_visible_ = cur.visible;
    cursor_blinking_ = cur.blinking;
    cursor_style_ = static_cast<int>(cur.visual_style);
    cursor_wide_ = cur.wide_tail;

    if (!held_) ck(ghostty_render_state_clean(rs_), "ghostty_render_state_clean");
    needs_sync_ = held_;   // a held frame is re-checked (the hold may time out)
    force_full_ = false;
    updateBlinkRegistration();
    if (notify && (cells_changed || cursor_changed)) notifyGrid();
}

// Reached from read paths that cannot fail (GridPoint attributes, edit() views); the
// TerminalLayer's own Python methods call sync() and raise instead.
void TerminalLayer::prepareRead() {
    try {
        sync(true);
    } catch (const std::exception& e) {
        reportError(e);
    }
}

// =============================================================================
// Blink clock
// =============================================================================

void TerminalLayer::updateBlinkRegistration() {
    // Ticked while something depends on the clock: blinking cells, a blinking cursor, or a
    // synchronized-output hold that must end after kHoldTimeoutMs even if nothing is written.
    const bool want = held_ || (blink_interval_ms_ > 0 && (blink_cells_ > 0 || (cursor_blinking_ && show_cursor)));
    if (want == registered_) return;
    registered_ = want;
    if (want) {
        blinkRegistry().insert(this);
    } else {
        blinkRegistry().erase(this);
        if (!blink_on_) {
            // Leaving the clock in the off phase: show the blinking cells again.
            blink_on_ = true;
            for (size_t c = 0; c < chunk_blink_.size(); ++c)
                if (chunk_blink_[c] > 0) chunk_dirty[c] = true;
            notifyGrid();
        }
    }
}

void TerminalLayer::tick(int now_ms) {
    // Must not change the registry (tickAll is iterating it): registration follows at the next sync.
    if (held_ && now_ms - hold_start_ms_ >= kHoldTimeoutMs) {
        try {
            endHold();
        } catch (const std::exception& e) {
            reportError(e);
        }
        needs_sync_ = true;
        notifyGrid();
    }
    if (blink_interval_ms_ <= 0) return;
    const bool on = ((now_ms / blink_interval_ms_) % 2) == 0;
    if (on == blink_on_) return;
    blink_on_ = on;
    for (size_t c = 0; c < chunk_blink_.size(); ++c)
        if (chunk_blink_[c] > 0) chunk_dirty[c] = true;
    notifyGrid();   // the cursor (if it blinks) is redrawn with the view; no chunk needed for it
}

void TerminalLayer::tickAll(int now_ms) {
    auto& reg = blinkRegistry();
    if (reg.empty()) return;
    // tick() never changes the registry, so iterating it directly is safe.
    for (TerminalLayer* layer : reg) layer->tick(now_ms);
}

void TerminalLayer::setBlinkInterval(double seconds) {
    blink_interval_ms_ = seconds > 0 ? std::max(1, static_cast<int>(std::lround(seconds * 1000.0))) : 0;
    if (blink_interval_ms_ == 0 && !blink_on_) {
        blink_on_ = true;
        for (size_t c = 0; c < chunk_blink_.size(); ++c)
            if (chunk_blink_[c] > 0) chunk_dirty[c] = true;
        notifyGrid();
    }
    updateBlinkRegistration();
}

// =============================================================================
// Colours, title, text, scrolling
// =============================================================================

// Foreground, background and cursor defaults, always set. With no `background` the
// background reported is the library's nominal one (black), though nothing is drawn there.
void TerminalLayer::applyDefaultColours() {
    GhosttyColorRgb fg{nominal_fg_.r, nominal_fg_.g, nominal_fg_.b};
    GhosttyColorRgb bg = has_background_ ? GhosttyColorRgb{background_.r, background_.g, background_.b}
                                         : GhosttyColorRgb{nominal_bg_.r, nominal_bg_.g, nominal_bg_.b};
    ck(ghostty_terminal_set(term_, GHOSTTY_TERMINAL_OPT_COLOR_FOREGROUND, &fg), "ghostty_terminal_set(COLOR_FOREGROUND)");
    ck(ghostty_terminal_set(term_, GHOSTTY_TERMINAL_OPT_COLOR_BACKGROUND, &bg), "ghostty_terminal_set(COLOR_BACKGROUND)");
    GhosttyColorRgb cur = has_cursor_colour_ ? GhosttyColorRgb{cursor_nominal_.r, cursor_nominal_.g, cursor_nominal_.b} : fg;
    ck(ghostty_terminal_set(term_, GHOSTTY_TERMINAL_OPT_COLOR_CURSOR, &cur), "ghostty_terminal_set(COLOR_CURSOR)");
}

void TerminalLayer::setCursorColour(const mcrf::Color* colour) {
    has_cursor_colour_ = colour != nullptr;
    if (colour) cursor_nominal_ = Rgb{colour->r, colour->g, colour->b};
    if (term_) applyDefaultColours();
    needs_sync_ = true;
    markDirty();
}

void TerminalLayer::setForeground(const mcrf::Color& colour) {
    nominal_fg_ = Rgb{colour.r, colour.g, colour.b};
    if (term_) applyDefaultColours();
    force_full_ = true;
    needs_sync_ = true;
    markDirty();
}

void TerminalLayer::setSelectionBackground(const mcrf::Color* colour) {
    has_selection_bg_ = colour != nullptr;
    selection_bg_ = colour ? *colour : mcrf::Color::Transparent;
    force_full_ = true;
    needs_sync_ = true;
    markDirty();
}

void TerminalLayer::setBackground(const mcrf::Color* colour) {
    has_background_ = colour != nullptr;
    background_ = colour ? *colour : mcrf::Color::Transparent;
    if (term_) applyDefaultColours();
    force_full_ = true;
    needs_sync_ = true;
    markDirty();
}

std::vector<mcrf::Color> TerminalLayer::palette() const {
    GhosttyColorRgb pal[256];
    ck(ghostty_terminal_get(term_, GHOSTTY_TERMINAL_DATA_COLOR_PALETTE, pal), "ghostty_terminal_get(COLOR_PALETTE)");
    std::vector<mcrf::Color> out;
    out.reserve(256);
    for (const auto& c : pal) out.push_back(rgb(c));
    return out;
}

void TerminalLayer::setPalette(const std::vector<mcrf::Color>& colours) {
    if (colours.empty()) {
        ck(ghostty_terminal_set(term_, GHOSTTY_TERMINAL_OPT_COLOR_PALETTE, nullptr),
           "ghostty_terminal_set(COLOR_PALETTE)");
    } else {
        if (colours.size() != 256) throw std::invalid_argument("palette needs exactly 256 colours");
        GhosttyColorRgb pal[256];
        for (size_t i = 0; i < 256; ++i) pal[i] = GhosttyColorRgb{colours[i].r, colours[i].g, colours[i].b};
        ck(ghostty_terminal_set(term_, GHOSTTY_TERMINAL_OPT_COLOR_PALETTE, pal),
           "ghostty_terminal_set(COLOR_PALETTE)");
    }
    force_full_ = true;
    needs_sync_ = true;
    notifyGrid();
}

std::string TerminalLayer::title() const {
    if (!term_) return std::string();
    GhosttyString s{nullptr, 0};
    ck(ghostty_terminal_get(term_, GHOSTTY_TERMINAL_DATA_TITLE, &s), "ghostty_terminal_get(TITLE)");
    return s.len ? std::string(reinterpret_cast<const char*>(s.ptr), s.len) : std::string();
}

std::string TerminalLayer::screenText() {
    if (!term_ || grid_x <= 0 || grid_y <= 0) return std::string();
    sync(true);   // the render state now holds what is shown
    ck(ghostty_render_state_get(rs_, GHOSTTY_RENDER_STATE_DATA_ROW_ITERATOR, &row_it_),
       "ghostty_render_state_get(ROW_ITERATOR)");
    std::string out;
    std::vector<uint8_t> buf(32);
    bool first = true;
    while (ghostty_render_state_row_iterator_next(row_it_)) {
        ck(ghostty_render_state_row_get(row_it_, GHOSTTY_RENDER_STATE_ROW_DATA_CELLS, &cells_),
           "ghostty_render_state_row_get(CELLS)");
        std::string line;
        while (ghostty_render_state_row_cells_next(cells_)) {
            GhosttyCell raw = 0;
            ck(ghostty_render_state_row_cells_get(cells_, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_RAW, &raw),
               "ghostty_render_state_row_cells_get(RAW)");
            GhosttyCellWide wide = GHOSTTY_CELL_WIDE_NARROW;
            ck(ghostty_cell_get(raw, GHOSTTY_CELL_DATA_WIDE, &wide), "ghostty_cell_get(WIDE)");
            if (wide == GHOSTTY_CELL_WIDE_SPACER_TAIL) continue;
            GhosttyBuffer gb{buf.data(), buf.size(), 0};
            GhosttyResult r = ghostty_render_state_row_cells_get(cells_, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_GRAPHEMES_UTF8, &gb);
            if (r == GHOSTTY_OUT_OF_SPACE) {
                buf.resize(gb.len);
                gb = GhosttyBuffer{buf.data(), buf.size(), 0};
                r = ghostty_render_state_row_cells_get(cells_, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_GRAPHEMES_UTF8, &gb);
            }
            ck(r, "ghostty_render_state_row_cells_get(GRAPHEMES_UTF8)");
            if (gb.len == 0) line.push_back(' ');
            else line.append(reinterpret_cast<const char*>(buf.data()), gb.len);
        }
        while (!line.empty() && line.back() == ' ') line.pop_back();
        if (!first) out.push_back('\n');
        out += line;
        first = false;
    }
    return out;
}

size_t TerminalLayer::scrollbackRows() const {
    if (!term_) return 0;
    size_t n = 0;
    ck(ghostty_terminal_get(term_, GHOSTTY_TERMINAL_DATA_SCROLLBACK_ROWS, &n), "ghostty_terminal_get(SCROLLBACK_ROWS)");
    return n;
}

long long TerminalLayer::scrollOffset() const {
    if (!term_) return 0;
    GhosttyTerminalScrollbar sb{};
    ck(ghostty_terminal_get(term_, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &sb), "ghostty_terminal_get(SCROLLBAR)");
    const uint64_t live = sb.total > sb.len ? sb.total - sb.len : 0;
    return sb.offset >= live ? 0 : static_cast<long long>(live - sb.offset);
}

void TerminalLayer::scrollBy(long long rows_back) {
    if (!term_) throw std::logic_error("TerminalLayer has no size yet");
    // Clamped before it is negated (-LLONG_MIN overflows): no scrollback is anywhere near 2^30 rows.
    constexpr long long kMax = 1LL << 30;
    rows_back = std::clamp(rows_back, -kMax, kMax);
    GhosttyTerminalScrollViewport sv{};
    sv.tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_DELTA;
    sv.value.delta = -static_cast<intptr_t>(rows_back);   // the library's up is negative
    ck(ghostty_terminal_scroll_viewport(term_, sv), "ghostty_terminal_scroll_viewport");
    needs_sync_ = true;
    notifyGrid();
}

void TerminalLayer::setScrollOffset(long long rows_back) {
    if (!term_) throw std::logic_error("TerminalLayer has no size yet");
    GhosttyTerminalScrollViewport sv{};
    if (rows_back <= 0) {
        sv.tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_BOTTOM;
    } else {
        GhosttyTerminalScrollbar sb{};
        ck(ghostty_terminal_get(term_, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &sb), "ghostty_terminal_get(SCROLLBAR)");
        const uint64_t live = sb.total > sb.len ? sb.total - sb.len : 0;
        sv.tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_ROW;
        sv.value.row = static_cast<uint64_t>(rows_back) >= live ? 0 : static_cast<size_t>(live - rows_back);
    }
    ck(ghostty_terminal_scroll_viewport(term_, sv), "ghostty_terminal_scroll_viewport");
    needs_sync_ = true;
    notifyGrid();
}

bool TerminalLayer::mouseReportingOn() const {
    return modeEnabled(9, false) || modeEnabled(1000, false) || modeEnabled(1002, false) || modeEnabled(1003, false);
}

// #573: a button press made while scrolled back, with mouse reporting on, is swallowed: it
// would reach the program at a row the user is not looking at, and it does not snap either.
// Policy, each a single condition below:
//  - Q1: only while scroll_on_input is set (off: reported as always);
//  - Q2: the release and any motion that follow a swallowed press are swallowed too, until
//    that button is released, even if the view has returned to live in between. While any
//    button is swallowed, ALL motion is swallowed, including motion for another button that
//    was pressed (and reported) before the scroll-back; that rare drag resumes after the release.
//  - Q3: a release can be lost (the pointer left the window). A new press of a swallowed
//    button ends its swallow, and the press is then decided afresh; all swallow state is
//    dropped when mouse reporting is off and when the program fully resets the terminal (RIS).
// A swallowed button is never added to mouse_buttons_down_. A wheel step is not a press.
bool TerminalLayer::swallowMouseEvent(int button, int action, bool wheel) {
    const bool has_button = !wheel && button > 0 && button < 32;
    const unsigned bit = has_button ? 1u << button : 0u;
    const bool reporting = mouseReportingOn();
    if (!reporting) swallowed_buttons_ = 0;                                       // Q3
    if (has_button && action == GHOSTTY_MOUSE_ACTION_PRESS) swallowed_buttons_ &= ~bit;   // Q3
    // Q2: the tail of an already swallowed press.
    if (swallowed_buttons_ != 0) {
        if (action == GHOSTTY_MOUSE_ACTION_MOTION) return true;
        if (has_button && (swallowed_buttons_ & bit)) {
            if (action == GHOSTTY_MOUSE_ACTION_RELEASE) swallowed_buttons_ &= ~bit;
            return true;
        }
    }
    // Q1 + the press itself.
    if (has_button && action == GHOSTTY_MOUSE_ACTION_PRESS && scroll_on_input && reporting &&
        scrollOffset() > 0) {
        swallowed_buttons_ |= bit;
        return true;
    }
    return false;
}

// =============================================================================
// Selection (#577)
// =============================================================================

void TerminalLayer::installSelection(const void* selection) {
    ghostty_tracked_grid_ref_free(selection_end_);
    selection_end_ = nullptr;
    if (selection) {
        // Track the selection's last cell (in text order) beside the emulator's own copy: when
        // it is pruned from the scrollback, the selection has nothing left in it (selectionPruned).
        GhosttySelection ordered{};
        ck(ghostty_terminal_selection_ordered(term_, static_cast<const GhosttySelection*>(selection),
                                              GHOSTTY_SELECTION_ORDER_FORWARD, &ordered),
           "ghostty_terminal_selection_ordered");
        GhosttyPoint pt{};
        pt.tag = GHOSTTY_POINT_TAG_SCREEN;
        ck(ghostty_terminal_point_from_grid_ref(term_, &ordered.end, GHOSTTY_POINT_TAG_SCREEN, &pt.value.coordinate),
           "ghostty_terminal_point_from_grid_ref");
        ck(ghostty_terminal_grid_ref_track(term_, pt, &selection_end_), "ghostty_terminal_grid_ref_track");
    }
    ck(ghostty_terminal_set(term_, GHOSTTY_TERMINAL_OPT_SELECTION, selection), "ghostty_terminal_set(SELECTION)");
    // The render state's per-row dirt does not cover a selection change: every row is re-read
    // (only cells whose drawing changed repaint their chunk).
    force_full_ = true;
    needs_sync_ = true;
    notifyGrid();
}

bool TerminalLayer::selectionPruned() const {
    if (!selection_end_ || ghostty_tracked_grid_ref_has_value(selection_end_)) return false;
    GhosttySelection sel{};
    const GhosttyResult r = ghostty_terminal_get(term_, GHOSTTY_TERMINAL_DATA_SELECTION, &sel);
    if (r == GHOSTTY_NO_VALUE) return false;
    ck(r, "ghostty_terminal_get(SELECTION)");
    return true;
}

void TerminalLayer::clearSelection() {
    if (!term_) return;
    GhosttySelection sel{};
    const GhosttyResult r = ghostty_terminal_get(term_, GHOSTTY_TERMINAL_DATA_SELECTION, &sel);
    if (r == GHOSTTY_NO_VALUE) return;
    ck(r, "ghostty_terminal_get(SELECTION)");
    installSelection(nullptr);
}

namespace {
bool appendToString(void* userdata, const uint8_t* data, size_t len) {
    try {
        static_cast<std::string*>(userdata)->append(reinterpret_cast<const char*>(data), len);
        return true;
    } catch (...) {
        return false;   // reported by the formatter as GHOSTTY_IO_ERROR
    }
}
}  // namespace

bool TerminalLayer::selectedText(std::string& out) {
    out.clear();
    if (!term_) return false;
    if (selectionPruned()) installSelection(nullptr);
    GhosttySelection sel{};
    const GhosttyResult r = ghostty_terminal_get(term_, GHOSTTY_TERMINAL_DATA_SELECTION, &sel);
    if (r == GHOSTTY_NO_VALUE) return false;
    ck(r, "ghostty_terminal_get(SELECTION)");
    formatSelection(&sel, out);
    return true;
}

bool TerminalLayer::selectAll() {
    if (!term_) return false;
    GhosttySelection sel{};
    const GhosttyResult r = ghostty_terminal_select_all(term_, &sel);
    if (r == GHOSTTY_NO_VALUE) { clearSelection(); return false; }
    ck(r, "ghostty_terminal_select_all");
    installSelection(&sel);
    return true;
}

std::string TerminalLayer::allText() {
    std::string out;
    if (!term_) return out;
    GhosttySelection sel{};
    const GhosttyResult r = ghostty_terminal_select_all(term_, &sel);
    if (r == GHOSTTY_NO_VALUE) return out;
    ck(r, "ghostty_terminal_select_all");
    formatSelection(&sel, out);
    return out;
}

void TerminalLayer::formatSelection(const void* selection, std::string& out) {
    const GhosttySelection& sel = *static_cast<const GhosttySelection*>(selection);
    GhosttyFormatter f = nullptr;
    ck(ghostty_formatter_terminal_new(nullptr, &f, term_), "ghostty_formatter_terminal_new");
    struct Free { GhosttyFormatter f; ~Free() { ghostty_formatter_free(f); } } guard{f};
    // What ghostty copies to the clipboard: plain text, soft wraps joined, trailing blanks trimmed.
    const GhosttyFormatterFormat emit = GHOSTTY_FORMATTER_FORMAT_PLAIN;
    const bool unwrap = true, trim = true;
    ck(ghostty_formatter_set(f, GHOSTTY_FORMATTER_OPT_EMIT, &emit), "ghostty_formatter_set(EMIT)");
    ck(ghostty_formatter_set(f, GHOSTTY_FORMATTER_OPT_UNWRAP, &unwrap), "ghostty_formatter_set(UNWRAP)");
    ck(ghostty_formatter_set(f, GHOSTTY_FORMATTER_OPT_TRIM, &trim), "ghostty_formatter_set(TRIM)");
    ck(ghostty_formatter_set(f, GHOSTTY_FORMATTER_OPT_SELECTION, &sel), "ghostty_formatter_set(SELECTION)");
    ck(ghostty_formatter_format(f, GhosttyWriter{&appendToString, &out}), "ghostty_formatter_format");
}

// Ghostty's rules (Surface.zig mouseButtonCallback), through its selection gesture:
//  - with mouse reporting off a left drag selects; with it on, Shift+left drag does
//    (mouse-shift-capture=false) and the program is sent none of it, its motion included;
//  - a press of any button clears the selection (a left one that selects starts a new one);
//    the wheel does not;
//  - only cell-granular dragging: mouse() has no event time, so there are no double/triple
//    clicks, and a drag past the edge is clamped to the layer (no autoscroll).
// The drag works in the viewport, so scrolled-back rows are selectable; the selection is the
// emulator's, so it then tracks its cells. Returns true when the event was the gesture's.
bool TerminalLayer::selectionMouse(float px, float py, uint32_t cw, uint32_t ch, int button, int action,
                                   unsigned mods, bool reporting) {
    const bool wheel = button >= GHOSTTY_MOUSE_BUTTON_FOUR && button <= GHOSTTY_MOUSE_BUTTON_SEVEN;
    const bool left = button == GHOSTTY_MOUSE_BUTTON_LEFT;
    auto ref_at = [&](GhosttyGridRef& ref, float x, float y) {
        GhosttyPoint pt{};
        pt.tag = GHOSTTY_POINT_TAG_VIEWPORT;
        pt.value.coordinate.x = static_cast<uint16_t>(std::clamp(static_cast<int>(x / cw), 0, grid_x - 1));
        pt.value.coordinate.y = static_cast<uint32_t>(std::clamp(static_cast<int>(y / ch), 0, grid_y - 1));
        ck(ghostty_terminal_grid_ref(term_, pt, &ref), "ghostty_terminal_grid_ref");
    };
    const GhosttySurfacePosition pos{px, py};
    // Ends the drag as a left release at (x, y) does; on_select's text is read now, before a
    // press that follows can clear it.
    auto end_drag = [&](float x, float y) {
        if (!drag_abandoned_) {
            GhosttyGridRef ref{};
            ref_at(ref, x, y);
            ck(ghostty_selection_gesture_event_set(gesture_release_, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_REF, &ref),
               "ghostty_selection_gesture_event_set(REF)");
            const GhosttyResult r = ghostty_selection_gesture_event(gesture_, term_, gesture_release_, nullptr);
            if (r != GHOSTTY_NO_VALUE) ck(r, "ghostty_selection_gesture_event(RELEASE)");
        }
        GhosttySelection sel{};
        const GhosttyResult r = ghostty_terminal_get(term_, GHOSTTY_TERMINAL_DATA_SELECTION, &sel);
        if (r != GHOSTTY_NO_VALUE) ck(r, "ghostty_terminal_get(SELECTION)");
        const bool done = !drag_abandoned_ && gesture_selected_ && r == GHOSTTY_SUCCESS;
        selecting_ = false;
        gesture_selected_ = false;
        drag_abandoned_ = false;
        select_completed = done && selectedText(select_completed_text);
    };

    // #730: a Shift+left press with a selection present moved its end; motion keeps moving it,
    // the left release completes it. A press of any button proves that release was lost: it
    // completes the extension first, then is handled as usual (as is focus loss, endExtension()).
    if (extending_) {
        auto move_end = [&](float x, float y) {
            GhosttySelection sel{};
            const GhosttyResult r = ghostty_terminal_get(term_, GHOSTTY_TERMINAL_DATA_SELECTION, &sel);
            if (r == GHOSTTY_NO_VALUE) return;
            ck(r, "ghostty_terminal_get(SELECTION)");
            ref_at(sel.end, x, y);
            installSelection(&sel);
        };
        if (action == GHOSTTY_MOUSE_ACTION_MOTION) {
            drag_px_ = px;
            drag_py_ = py;
            move_end(px, py);
            return true;
        }
        if (left && action == GHOSTTY_MOUSE_ACTION_RELEASE) {
            move_end(px, py);
            endExtension();
            return true;
        }
        if (action == GHOSTTY_MOUSE_ACTION_PRESS && !wheel) endExtension();
    }

    if (selecting_) {
        // The program switched screens mid-drag: the gesture's anchor is on the other screen, so
        // the rest of the drag is ignored (the switch itself clears the selection).
        if (!drag_abandoned_ && altScreen() != selecting_alt_) {
            ghostty_selection_gesture_reset(gesture_, term_);
            drag_abandoned_ = true;
            gesture_selected_ = false;
        }
        // A new left press proves the drag's release never reached mouse() (#590: the engine's
        // mouse capture delivers it to a Grid wired to this layer, wherever it is made, so only a
        // caller that drops releases gets here). The drag ends where the layer last saw it, as a
        // release there would have; the press is then handled as it would be with no drag.
        if (left && action == GHOSTTY_MOUSE_ACTION_PRESS) {
            end_drag(drag_px_, drag_py_);
        } else if (action == GHOSTTY_MOUSE_ACTION_MOTION) {
            drag_px_ = px;
            drag_py_ = py;
            if (drag_abandoned_) return true;
            GhosttyGridRef ref{};
            ref_at(ref, px, py);
            GhosttySelectionGestureGeometry geom{static_cast<uint32_t>(grid_x), cw, 0, ch * static_cast<uint32_t>(grid_y)};
            ck(ghostty_selection_gesture_event_set(gesture_drag_, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_REF, &ref),
               "ghostty_selection_gesture_event_set(REF)");
            ck(ghostty_selection_gesture_event_set(gesture_drag_, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_POSITION, &pos),
               "ghostty_selection_gesture_event_set(POSITION)");
            ck(ghostty_selection_gesture_event_set(gesture_drag_, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_GEOMETRY, &geom),
               "ghostty_selection_gesture_event_set(GEOMETRY)");
            GhosttySelection sel{};
            const GhosttyResult r = ghostty_selection_gesture_event(gesture_, term_, gesture_drag_, &sel);
            if (r == GHOSTTY_SUCCESS) {
                installSelection(&sel);
                gesture_selected_ = true;
            } else if (r == GHOSTTY_NO_VALUE) {
                if (gesture_selected_) installSelection(nullptr);   // back over the press point
                gesture_selected_ = false;
            } else {
                ck(r, "ghostty_selection_gesture_event(DRAG)");
            }
            return true;
        } else if (left && action == GHOSTTY_MOUSE_ACTION_RELEASE) {
            end_drag(px, py);
            return true;
        }
        // Other buttons go their usual way (and a press of one clears the selection, below).
    }

    if (wheel || button <= 0 || action != GHOSTTY_MOUSE_ACTION_PRESS) return false;
    if (left && (mods & GHOSTTY_MODS_SHIFT)) {
        // #730: Shift+press extends the selection there is (the non-timed alternative to the
        // word/line clicks the widgets do not have); with none it starts one, as a press does.
        GhosttySelection sel{};
        const GhosttyResult r = ghostty_terminal_get(term_, GHOSTTY_TERMINAL_DATA_SELECTION, &sel);
        if (r == GHOSTTY_SUCCESS) {
            swallowed_buttons_ &= ~(1u << button);
            mouse_buttons_down_ &= ~(1u << button);
            ref_at(sel.end, px, py);
            installSelection(&sel);
            extending_ = true;
            drag_px_ = px;
            drag_py_ = py;
            return true;
        }
        if (r != GHOSTTY_NO_VALUE) ck(r, "ghostty_terminal_get(SELECTION)");
    }
    clearSelection();
    if (!left || (reporting && !(mods & GHOSTTY_MODS_SHIFT))) return false;

    // A new press of the button ends any swallow of it (#573 Q3); the program is not told of it.
    swallowed_buttons_ &= ~(1u << button);
    mouse_buttons_down_ &= ~(1u << button);
    GhosttyGridRef ref{};
    ref_at(ref, px, py);
    ck(ghostty_selection_gesture_event_set(gesture_press_, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_REF, &ref),
       "ghostty_selection_gesture_event_set(REF)");
    ck(ghostty_selection_gesture_event_set(gesture_press_, GHOSTTY_SELECTION_GESTURE_EVENT_OPT_POSITION, &pos),
       "ghostty_selection_gesture_event_set(POSITION)");
    GhosttySelection sel{};
    const GhosttyResult r = ghostty_selection_gesture_event(gesture_, term_, gesture_press_, &sel);
    gesture_selected_ = false;
    if (r == GHOSTTY_SUCCESS) {   // not for a single cell-granular click, but the gesture may say otherwise
        installSelection(&sel);
        gesture_selected_ = true;
    } else if (r != GHOSTTY_NO_VALUE) {
        ck(r, "ghostty_selection_gesture_event(PRESS)");
    }
    selecting_ = true;
    selecting_alt_ = altScreen();
    drag_abandoned_ = false;
    drag_px_ = px;
    drag_py_ = py;
    return true;
}

// The keys ghostty's Key.modifier() names (src/input/key.zig): it snaps for none of them.
bool TerminalLayer::isModifierKey(int ghostty_key) {
    switch (ghostty_key) {
    case GHOSTTY_KEY_SHIFT_LEFT: case GHOSTTY_KEY_SHIFT_RIGHT:
    case GHOSTTY_KEY_CONTROL_LEFT: case GHOSTTY_KEY_CONTROL_RIGHT:
    case GHOSTTY_KEY_ALT_LEFT: case GHOSTTY_KEY_ALT_RIGHT:
    case GHOSTTY_KEY_META_LEFT: case GHOSTTY_KEY_META_RIGHT:
        return true;
    default:
        return false;
    }
}

void TerminalLayer::snapToLive() {
    if (scroll_on_input && term_ && scrollOffset() > 0) setScrollOffset(0);
}

// =============================================================================
// Input encoders
// =============================================================================

void TerminalLayer::encodeKey(int ghostty_key, int action, unsigned mods, const std::string& utf8, uint32_t unshifted) {
    if (!term_) throw std::logic_error("TerminalLayer has no size yet");
    const size_t before = pending_output.size();
    ck(ghostty_key_encoder_set_from_terminal(key_enc_, term_), "ghostty_key_encoder_set_from_terminal");
    ck(ghostty_key_event_set_action(key_ev_, static_cast<GhosttyKeyAction>(action)), "ghostty_key_event_set_action");
    ck(ghostty_key_event_set_key(key_ev_, static_cast<GhosttyKey>(ghostty_key)), "ghostty_key_event_set_key");
    ck(ghostty_key_event_set_mods(key_ev_, static_cast<GhosttyMods>(mods)), "ghostty_key_event_set_mods");
    ck(ghostty_key_event_set_unshifted_codepoint(key_ev_, unshifted), "ghostty_key_event_set_unshifted_codepoint");
    // The event borrows the text: cleared again below, before `utf8` can go away.
    GhosttyString s{reinterpret_cast<const uint8_t*>(utf8.data()), utf8.size()};
    ck(ghostty_key_event_set_utf8(key_ev_, s), "ghostty_key_event_set_utf8");
    uint8_t buf[128];
    size_t n = 0;
    GhosttyResult r = ghostty_key_encoder_encode(key_enc_, key_ev_, buf, sizeof buf, &n);
    GhosttyResult cleared = ghostty_key_event_set_utf8(key_ev_, GhosttyString{nullptr, 0});
    ck(r, "ghostty_key_encoder_encode");
    ck(cleared, "ghostty_key_event_set_utf8(clear)");
    pending_output.append(reinterpret_cast<const char*>(buf), n);
    // A press or repeat that sent bytes snaps to live (#573). A modifier alone never does: under
    // the kitty protocol's "report all keys" it does send bytes (Shift+PageUp must not snap).
    // Typing also clears the selection (#577; ghostty's selection-clear-on-typing).
    if (action != GHOSTTY_KEY_ACTION_RELEASE && pending_output.size() > before && !isModifierKey(ghostty_key)) {
        snapToLive();
        clearSelection();
    }
}

// ---- keystroke de-duplication (#564) -------------------------------------------------

namespace {
std::vector<std::weak_ptr<TerminalLayer>>& pendingKeyRegistry() {
    static std::vector<std::weak_ptr<TerminalLayer>> layers;
    return layers;
}
}  // namespace

static void registerPendingKey(const std::shared_ptr<TerminalLayer>& L) { pendingKeyRegistry().push_back(L); }

namespace {
// The text a key types itself: its character, or (a letter) the capital Shift makes.
bool is_own_text(uint32_t cp, uint32_t own) {
    return cp == own || (own >= 'a' && own <= 'z' && cp == own - 'a' + 'A');
}
}  // namespace

void TerminalLayer::resolvePendingKey() {
    if (!has_pending_key_) return;
    has_pending_key_ = false;
    std::string t;
    appendUtf8(t, pending_key_.own);
    encodeKey(pending_key_.gkey, pending_key_.action, pending_key_.mods, t, pending_key_.own);
    encoded_keystroke_ = pending_key_.serial;
}

bool TerminalLayer::takeKeystrokeText(uint32_t cp, uint64_t serial) {
    // #564/#730: `serial` is the keystroke of the Text event being dispatched (0: none)
    if (has_pending_key_) {
        if (serial != 0 && pending_key_.serial == serial) {
            has_pending_key_ = false;
            const PendingKey k = pending_key_;
            // Ctrl+Alt typing something other than the key's own character is AltGr (or
            // a layout's Ctrl+Alt level): that text is what was typed, and it goes as text.
            if ((k.mods & GHOSTTY_MODS_CTRL) && (k.mods & GHOSTTY_MODS_ALT) && !is_own_text(cp, k.own))
                return false;
            // Otherwise the key is encoded with the text it typed (Alt+Shift+1 is ESC !).
            std::string t;
            appendUtf8(t, cp);
            encodeKey(k.gkey, k.action, k.mods, t, k.own);
            encoded_keystroke_ = serial;
            return true;
        }
        resolvePendingKey();   // another keystroke's text: its press goes out first
    }
    return serial != 0 && encoded_keystroke_ == serial;
}

void TerminalLayer::flushPendingKeys() {
    auto& reg = pendingKeyRegistry();
    if (reg.empty()) return;
    std::vector<std::weak_ptr<TerminalLayer>> layers;
    layers.swap(reg);   // on_output may hold back a new press: it registers again
    for (auto& w : layers) {
        auto L = w.lock();
        if (!L || !L->has_pending_key_) continue;
        try {
            L->resolvePendingKey();
        } catch (const std::exception& e) {
            // reportError() is the whole report (#569): print_callback_exception() decides
            // whether the run fails. A latch here would fail it even for an exception the script
            // caught from step().
            L->reportError(e);
        }
        if (!L->pending_output.empty()) TerminalLayerAPI::flush_from_engine(L);
        if (McRFPy_API::exitPending()) {
            // The rest stay held; the next flush (or their next key event) sends them.
            for (auto& rest : layers) if (!rest.expired()) reg.push_back(rest);
            return;
        }
    }
}

// ---- input as C++ methods (#730, audit A2) --------------------------------------------

namespace {
// mcrf::Key -> libghostty key, and the character the key types unshifted (0 for keys
// that type nothing).
struct KeyEntry { int sf_key; int gkey; uint32_t text; };

bool lookup_key_entry(mcrf::Key k, KeyEntry* out) {
    static const KeyEntry table[] = {
        {mcrf::Key::Escape, GHOSTTY_KEY_ESCAPE, 0},
        {mcrf::Key::LControl, GHOSTTY_KEY_CONTROL_LEFT, 0}, {mcrf::Key::RControl, GHOSTTY_KEY_CONTROL_RIGHT, 0},
        {mcrf::Key::LShift, GHOSTTY_KEY_SHIFT_LEFT, 0}, {mcrf::Key::RShift, GHOSTTY_KEY_SHIFT_RIGHT, 0},
        {mcrf::Key::LAlt, GHOSTTY_KEY_ALT_LEFT, 0}, {mcrf::Key::RAlt, GHOSTTY_KEY_ALT_RIGHT, 0},
        {mcrf::Key::LSystem, GHOSTTY_KEY_META_LEFT, 0}, {mcrf::Key::RSystem, GHOSTTY_KEY_META_RIGHT, 0},
        {mcrf::Key::Menu, GHOSTTY_KEY_CONTEXT_MENU, 0},
        {mcrf::Key::LBracket, GHOSTTY_KEY_BRACKET_LEFT, '['}, {mcrf::Key::RBracket, GHOSTTY_KEY_BRACKET_RIGHT, ']'},
        {mcrf::Key::Semicolon, GHOSTTY_KEY_SEMICOLON, ';'}, {mcrf::Key::Comma, GHOSTTY_KEY_COMMA, ','},
        {mcrf::Key::Period, GHOSTTY_KEY_PERIOD, '.'}, {mcrf::Key::Apostrophe, GHOSTTY_KEY_QUOTE, '\''},
        {mcrf::Key::Slash, GHOSTTY_KEY_SLASH, '/'}, {mcrf::Key::Backslash, GHOSTTY_KEY_BACKSLASH, '\\'},
        {mcrf::Key::Grave, GHOSTTY_KEY_BACKQUOTE, '`'}, {mcrf::Key::Equal, GHOSTTY_KEY_EQUAL, '='},
        {mcrf::Key::Hyphen, GHOSTTY_KEY_MINUS, '-'}, {mcrf::Key::Space, GHOSTTY_KEY_SPACE, ' '},
        {mcrf::Key::Enter, GHOSTTY_KEY_ENTER, 0}, {mcrf::Key::Backspace, GHOSTTY_KEY_BACKSPACE, 0},
        {mcrf::Key::Tab, GHOSTTY_KEY_TAB, 0},
        {mcrf::Key::PageUp, GHOSTTY_KEY_PAGE_UP, 0}, {mcrf::Key::PageDown, GHOSTTY_KEY_PAGE_DOWN, 0},
        {mcrf::Key::End, GHOSTTY_KEY_END, 0}, {mcrf::Key::Home, GHOSTTY_KEY_HOME, 0},
        {mcrf::Key::Insert, GHOSTTY_KEY_INSERT, 0}, {mcrf::Key::Delete, GHOSTTY_KEY_DELETE, 0},
        {mcrf::Key::Add, GHOSTTY_KEY_NUMPAD_ADD, '+'}, {mcrf::Key::Subtract, GHOSTTY_KEY_NUMPAD_SUBTRACT, '-'},
        {mcrf::Key::Multiply, GHOSTTY_KEY_NUMPAD_MULTIPLY, '*'}, {mcrf::Key::Divide, GHOSTTY_KEY_NUMPAD_DIVIDE, '/'},
        {mcrf::Key::Left, GHOSTTY_KEY_ARROW_LEFT, 0}, {mcrf::Key::Right, GHOSTTY_KEY_ARROW_RIGHT, 0},
        {mcrf::Key::Up, GHOSTTY_KEY_ARROW_UP, 0}, {mcrf::Key::Down, GHOSTTY_KEY_ARROW_DOWN, 0},
        {mcrf::Key::Pause, GHOSTTY_KEY_PAUSE, 0},
    };
    const int kv = static_cast<int>(k);
    if (kv >= mcrf::Key::A && kv <= mcrf::Key::Z) {
        *out = {kv, GHOSTTY_KEY_A + (kv - mcrf::Key::A), static_cast<uint32_t>('a' + (kv - mcrf::Key::A))};
        return true;
    }
    if (kv >= mcrf::Key::Num0 && kv <= mcrf::Key::Num9) {
        *out = {kv, GHOSTTY_KEY_DIGIT_0 + (kv - mcrf::Key::Num0), static_cast<uint32_t>('0' + (kv - mcrf::Key::Num0))};
        return true;
    }
    if (kv >= mcrf::Key::Numpad0 && kv <= mcrf::Key::Numpad9) {
        *out = {kv, GHOSTTY_KEY_NUMPAD_0 + (kv - mcrf::Key::Numpad0), static_cast<uint32_t>('0' + (kv - mcrf::Key::Numpad0))};
        return true;
    }
    if (kv >= mcrf::Key::F1 && kv <= mcrf::Key::F15) {
        *out = {kv, GHOSTTY_KEY_F1 + (kv - mcrf::Key::F1), 0};
        return true;
    }
    for (const auto& e : table) {
        if (e.sf_key == kv) { *out = e; return true; }
    }
    return false;
}


unsigned ghostty_mods(const mcrf::Modifiers& m) {
    unsigned out = 0;
    if (m.shift) out |= GHOSTTY_MODS_SHIFT;
    if (m.ctrl) out |= GHOSTTY_MODS_CTRL;
    if (m.alt) out |= GHOSTTY_MODS_ALT;
    if (m.system) out |= GHOSTTY_MODS_SUPER;
    return out;
}
}  // namespace

bool TerminalLayer::hasKey(mcrf::Key key) {
    KeyEntry e;
    return key == mcrf::Key::Unknown || lookup_key_entry(key, &e);
}

bool TerminalLayer::keyInput(mcrf::Key key, mcrf::KeyState state, const mcrf::Modifiers& m,
                             uint64_t keystroke) {
    if (!term_) throw std::logic_error("TerminalLayer has no size yet");
    unsigned mods = ghostty_mods(m);
    KeyEntry e{};
    // Key.UNKNOWN (a dead key, a key the backend cannot name) has no terminal identity; any
    // text it types arrives through textInput().
    const bool unknown = key == mcrf::Key::Unknown;
    // #598: the table covers every Key (0 to KeyCount - 1, on every backend): a miss is an engine bug.
    if (!unknown && !lookup_key_entry(key, &e))
        throw std::logic_error("TerminalLayer: Key " + std::to_string(static_cast<int>(key)) +
                               " is missing from the terminal key table (engine bug)");
    const int action = state == mcrf::KeyState::Released ? GHOSTTY_KEY_ACTION_RELEASE
                     : state == mcrf::KeyState::Repeated ? GHOSTTY_KEY_ACTION_REPEAT
                                                         : GHOSTTY_KEY_ACTION_PRESS;
    // #564: a press or repeat of the live keystroke can be paired with its text.
    const bool live = keystroke != 0 && action != GHOSTTY_KEY_ACTION_RELEASE;
    const uint64_t serial = live ? keystroke : 0;
    resolvePendingKey();   // a press still waiting for its text: none came
    if (unknown) {
        // nothing to encode
    } else if (e.text) {
        const unsigned flags = kittyKeyboardFlags();
        const bool report_all = flags & GHOSTTY_KITTY_KEY_REPORT_ALL;
        // A key that types a character sends it through textInput() (on_text); here it is
        // encoded only as a combination (Ctrl, Alt, Super), or for every event when the
        // program asked the kitty protocol to report all keys as escape codes.
        const bool combo = mods & (GHOSTTY_MODS_CTRL | GHOSTTY_MODS_ALT | GHOSTTY_MODS_SUPER);
        if (combo || report_all) {
            if ((mods & GHOSTTY_MODS_SHIFT) && flags == 0) mods &= ~GHOSTTY_MODS_SHIFT;
            if (live && ((mods & GHOSTTY_MODS_ALT) || report_all)) {
                // Its bytes depend on the text this keystroke types: wait for it.
                holdKey(PendingKey{e.gkey, action, mods, e.text, serial});
                registerPendingKey(shared_from_this());
            } else {
                std::string t;
                appendUtf8(t, e.text);
                encodeKey(e.gkey, action, mods, t, e.text);
                if (live) markKeystrokeEncoded(serial);
            }
        }
    } else {
        encodeKey(e.gkey, action, mods, std::string(), 0);
        if (live) markKeystrokeEncoded(serial);
    }
    return flushOutput();
}

bool TerminalLayer::textInput(const std::u32string& text, uint64_t keystroke) {
    if (!term_) throw std::logic_error("TerminalLayer has no size yet");
    for (char32_t cp : text) {
        if (cp < 0x20 || (cp >= 0x7F && cp <= 0x9F)) {
            char buf[16];
            std::snprintf(buf, sizeof buf, "U+%04X", static_cast<unsigned>(cp));
            throw std::invalid_argument(std::string("text() takes printable text; ") + buf + " is a key (use key())");
        }
        if ((cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF)
            throw std::invalid_argument("text() cannot send a lone surrogate");
    }
    for (char32_t cp : text) {
        // #564: the text of a keystroke keyInput() already sent is not sent again.
        if (takeKeystrokeText(static_cast<uint32_t>(cp), keystroke)) continue;
        std::string t;
        appendUtf8(t, static_cast<uint32_t>(cp));
        // No key identity: text from an input method or a layout we know nothing about.
        encodeKey(GHOSTTY_KEY_UNIDENTIFIED, GHOSTTY_KEY_ACTION_PRESS, 0, t, static_cast<uint32_t>(cp));
    }
    return flushOutput();
}

bool TerminalLayer::mouseInput(float cell_x, float cell_y, std::optional<mcrf::MouseButton> button,
                               MouseAction maction, const mcrf::Modifiers& m) {
    if (!term_) throw std::logic_error("TerminalLayer has no size yet");
    int gbutton = 0;
    if (button) {
        switch (*button) {
            case mcrf::MouseButton::Left: gbutton = GHOSTTY_MOUSE_BUTTON_LEFT; break;
            case mcrf::MouseButton::Right: gbutton = GHOSTTY_MOUSE_BUTTON_RIGHT; break;
            case mcrf::MouseButton::Middle: gbutton = GHOSTTY_MOUSE_BUTTON_MIDDLE; break;
            case mcrf::MouseButton::XButton1: gbutton = GHOSTTY_MOUSE_BUTTON_EIGHT; break;
            case mcrf::MouseButton::XButton2: gbutton = GHOSTTY_MOUSE_BUTTON_NINE; break;
            default: throw std::invalid_argument("unknown MouseButton");
        }
    }
    // #596: a press or release is of a button; with no button it is motion only.
    if (!button && maction != MouseAction::Motion)
        throw std::invalid_argument("a mouse press or release needs a button (button=None with state=None is motion)");
    const int action = maction == MouseAction::Press ? GHOSTTY_MOUSE_ACTION_PRESS
                     : maction == MouseAction::Release ? GHOSTTY_MOUSE_ACTION_RELEASE
                                                       : GHOSTTY_MOUSE_ACTION_MOTION;
    encodeMouse(cell_x, cell_y, gbutton, action, ghostty_mods(m));
    // The completed selection is taken even if delivering the output fails. Its text was read
    // when the drag completed: a press that ended a drag whose release was lost (#590) has
    // cleared the selection since.
    if (!flushOutput()) {
        select_completed = false;
        select_completed_text.clear();
        return false;
    }
    // A completed selection (#577) is delivered after the event was handled.
    return deliverCompletedSelection();
}

void TerminalLayer::encodeMouse(float cell_x, float cell_y, int button, int action, unsigned mods) {
    if (!term_) throw std::logic_error("TerminalLayer has no size yet");
    auto menc = reinterpret_cast<GhosttyMouseEncoder>(mouse_enc_);
    auto mev = reinterpret_cast<GhosttyMouseEvent>(mouse_ev_);
    const uint32_t cw = texture ? static_cast<uint32_t>(std::max(1, texture->sprite_width)) : 1;
    const uint32_t ch = texture ? static_cast<uint32_t>(std::max(1, texture->sprite_height)) : 1;
    // Clamped to the layer: a drag that leaves it reports the edge cell, as terminals do.
    const float px = std::clamp(cell_x * static_cast<float>(cw), 0.0f, static_cast<float>(cw * grid_x) - 1.0f);
    const float py = std::clamp(cell_y * static_cast<float>(ch), 0.0f, static_cast<float>(ch * grid_y) - 1.0f);
    // A selection gesture (#577) is never reported, and comes before #573's swallowing.
    if (selectionMouse(px, py, cw, ch, button, action, mods, mouseReportingOn())) return;
    // Wheel "buttons" (4-7) are not held; the others are tracked for motion reports.
    const bool wheel = button >= GHOSTTY_MOUSE_BUTTON_FOUR && button <= GHOSTTY_MOUSE_BUTTON_SEVEN;
    if (swallowMouseEvent(button, action, wheel)) return;
    if (!wheel && button > 0 && button < 32) {
        if (action == GHOSTTY_MOUSE_ACTION_PRESS) mouse_buttons_down_ |= 1u << button;
        else if (action == GHOSTTY_MOUSE_ACTION_RELEASE) mouse_buttons_down_ &= ~(1u << button);
    }
    // #595: motion with no button names the held one (the lowest, as ghostty's cursorPosCallback
    // picks it), so a drag reaches a program in mode 1002 and mode 1003 reports the button.
    // An explicit button wins. A swallowed press or a selecting press is never held (above).
    if (action == GHOSTTY_MOUSE_ACTION_MOTION && button <= 0 && mouse_buttons_down_ != 0) {
        for (int b = 1; b < 32; ++b) {
            if (mouse_buttons_down_ & (1u << b)) { button = b; break; }
        }
    }
    ck(ghostty_mouse_encoder_set_from_terminal(menc, term_), "ghostty_mouse_encoder_set_from_terminal");
    GhosttyMouseEncoderSize size = GHOSTTY_INIT_SIZED(GhosttyMouseEncoderSize);
    size.screen_width = cw * static_cast<uint32_t>(grid_x);
    size.screen_height = ch * static_cast<uint32_t>(grid_y);
    size.cell_width = cw;
    size.cell_height = ch;
    ck(ghostty_mouse_encoder_set(menc, GHOSTTY_MOUSE_ENCODER_OPT_SIZE, &size), "ghostty_mouse_encoder_set(SIZE)");
    bool any = mouse_buttons_down_ != 0;
    ck(ghostty_mouse_encoder_set(menc, GHOSTTY_MOUSE_ENCODER_OPT_ANY_BUTTON_PRESSED, &any),
       "ghostty_mouse_encoder_set(ANY_BUTTON_PRESSED)");
    ck(ghostty_mouse_event_set_action(mev, static_cast<GhosttyMouseAction>(action)), "ghostty_mouse_event_set_action");
    if (button > 0) ck(ghostty_mouse_event_set_button(mev, static_cast<GhosttyMouseButton>(button)), "ghostty_mouse_event_set_button");
    else ck(ghostty_mouse_event_clear_button(mev), "ghostty_mouse_event_clear_button");
    ck(ghostty_mouse_event_set_mods(mev, static_cast<GhosttyMods>(mods)), "ghostty_mouse_event_set_mods");
    ck(ghostty_mouse_event_set_position(mev, GhosttyMousePosition{px, py}),
       "ghostty_mouse_event_set_position");
    uint8_t buf[128];
    size_t n = 0;
    ck(ghostty_mouse_encoder_encode(menc, mev, buf, sizeof buf, &n), "ghostty_mouse_encoder_encode");
    pending_output.append(reinterpret_cast<const char*>(buf), n);
    // Mouse events never snap (#573): a press that would send bytes while scrolled back was
    // swallowed above, so one that gets here is made at live or with reporting off.
}

void TerminalLayer::encodeWheel(float cell_x, float cell_y, double dx, double dy, unsigned mods) {
    // Whole notches are sent, toward zero; what is left waits for the next turn on that axis.
    wheel_rem_x_ += dx;
    wheel_rem_y_ += dy;
    const long long nx = static_cast<long long>(std::trunc(wheel_rem_x_));
    const long long ny = static_cast<long long>(std::trunc(wheel_rem_y_));
    wheel_rem_x_ -= static_cast<double>(nx);
    wheel_rem_y_ -= static_cast<double>(ny);
    const int vbutton = ny > 0 ? GHOSTTY_MOUSE_BUTTON_FOUR : GHOSTTY_MOUSE_BUTTON_FIVE;   // up / down
    const int hbutton = nx > 0 ? GHOSTTY_MOUSE_BUTTON_SEVEN : GHOSTTY_MOUSE_BUTTON_SIX;   // right / left
    for (long long i = 0; i < std::llabs(ny); ++i)
        encodeMouse(cell_x, cell_y, vbutton, GHOSTTY_MOUSE_ACTION_PRESS, mods);
    for (long long i = 0; i < std::llabs(nx); ++i)
        encodeMouse(cell_x, cell_y, hbutton, GHOSTTY_MOUSE_ACTION_PRESS, mods);
}

void TerminalLayer::endExtension() {
    if (!extending_) return;
    extending_ = false;
    select_completed = selectedText(select_completed_text);
}

void TerminalLayer::encodeFocus(bool gained) {
    if (!term_) throw std::logic_error("TerminalLayer has no size yet");
    if (!gained) endExtension();   // #730: a release lost with the focus
    if (!modeEnabled(1004, false)) return;   // focus reporting off: nothing to send
    uint8_t buf[16];
    size_t n = 0;
    ck(ghostty_focus_encode(gained ? GHOSTTY_FOCUS_GAINED : GHOSTTY_FOCUS_LOST, buf, sizeof buf, &n),
       "ghostty_focus_encode");
    pending_output.append(reinterpret_cast<const char*>(buf), n);
}

namespace {
struct PasteSource {
    const std::string* text;
    static bool read(void* userdata, GhosttyString, GhosttyWriter writer) {
        auto* self = static_cast<PasteSource*>(userdata);
        if (self->text->empty()) return true;
        return writer.write(writer.userdata, reinterpret_cast<const uint8_t*>(self->text->data()), self->text->size());
    }
};
}  // namespace

int TerminalLayer::paste(const std::string& utf8, bool allow_unsafe) {
    if (!term_) throw std::logic_error("TerminalLayer has no size yet");
    static const char kMime[] = "text/plain;charset=utf-8";
    GhosttyString mime{reinterpret_cast<const uint8_t*>(kMime), sizeof(kMime) - 1};
    PasteSource src{&utf8};
    GhosttyPaste p = GHOSTTY_INIT_SIZED(GhosttyPaste);
    p.location = GHOSTTY_CLIPBOARD_LOCATION_STANDARD;
    p.source = GHOSTTY_PASTE_SOURCE_CLIPBOARD;
    p.mimes = &mime;
    p.mimes_len = 1;
    p.reader = GhosttyMimeReader{&PasteSource::read, &src};
    p.allow_unsafe = allow_unsafe;
    bool pasted = false;
    GhosttyResult r = ghostty_terminal_paste(term_, &p, &pasted);
    if (callback_failed_) {
        callback_failed_ = false;
        throw std::runtime_error("libghostty-vt: a terminal callback failed (out of memory?)");
    }
    if (r == GHOSTTY_REJECTED) return r;
    ck(r, "ghostty_terminal_paste");
    snapToLive();   // accepted pasted text is typed input (#573)
    clearSelection();   // (#577)
    return r;
}

// =============================================================================
// Sinks (#730, audit A1/A4)
// =============================================================================

void TerminalLayer::setIgnoreColors(bool on) {
    if (on == ignore_colors_) return;
    ignore_colors_ = on;
    force_full_ = true;   // every cell is re-resolved at the next sync
    needs_sync_ = true;
    notifyGrid();
}

void TerminalLayer::reportError(const std::exception& e) {
    if (error_sink) {
        try {
            error_sink(std::string("TerminalLayer '") + name + "': " + e.what());
        } catch (...) {
            // An error sink that fails has nowhere left to report to; it must not unwind
            // through the frame loop.
        }
        return;
    }
    PyErr_Format(PyExc_RuntimeError, "TerminalLayer '%s': %s", name.c_str(), e.what());
    mcrf::print_callback_exception();
}

bool TerminalLayer::flushOutput() {
    if (flushing) return true;
    flushing = true;
    bool ok = true;
    while (!pending_output.empty()) {
        std::string chunk;
        chunk.swap(pending_output);
        if (PyObject* cb = on_output) {
            Py_INCREF(cb);   // the callback may replace on_output
            PyObject* data = PyBytes_FromStringAndSize(chunk.data(), static_cast<Py_ssize_t>(chunk.size()));
            PyObject* r = data ? PyObject_CallOneArg(cb, data) : nullptr;
            Py_XDECREF(data);
            Py_DECREF(cb);
            if (!r) { ok = false; break; }
            Py_DECREF(r);
        } else if (output_sink) {
            try {
                output_sink(chunk);
            } catch (const std::exception& e) {
                reportError(e);
            }
        }
        // no destination: replies to write() are dropped (documented); input raises first (#572)
    }
    flushing = false;
    return ok;
}

bool TerminalLayer::deliverCompletedSelection() {
    if (!select_completed) return true;
    select_completed = false;
    const std::string text = std::exchange(select_completed_text, std::string());
    if (on_select) {
        mcrf::PyRef cb(Py_NewRef(on_select));   // the callback may replace on_select
        mcrf::PyRef arg(PyUnicode_DecodeUTF8(text.data(), static_cast<Py_ssize_t>(text.size()), "replace"));
        if (!arg) return false;
        mcrf::PyRef r(PyObject_CallOneArg(cb.get(), arg.get()));
        return static_cast<bool>(r);
    }
    if (select_sink) {
        try {
            select_sink(text);
        } catch (const std::exception& e) {
            reportError(e);
        }
    }
    return true;
}

// =============================================================================
// Drawing
// =============================================================================

void TerminalLayer::fillChunkVertices(int chunk_x, int chunk_y, float cw, float ch,
                                      float ox, float oy, float s, std::vector<mcrf::render::Vertex>& verts) const {
    const PyTexture& tex = *texture;
    const FontAtlasData& fa = *tex.font_atlas;
    const int sheet_w = tex.getSheetWidth();
    const int sprite_count = tex.getSpriteCount();
    const float sw = static_cast<float>(tex.sprite_width), sh = static_cast<float>(tex.sprite_height);
    const float fit_x = cw / sw, fit_y = ch / sh;
    // The middle of the white tile: no neighbouring texel is sampled at any filtering.
    const float wu = (fa.white_tile % sheet_w) * sw + sw * 0.5f;
    const float wv = (fa.white_tile / sheet_w) * sh + sh * 0.5f;

    int start_x, start_y, end_x, end_y;
    getChunkBounds(chunk_x, chunk_y, start_x, start_y, end_x, end_y);

    auto solid = [&](float x0, float y0, float x1, float y1, mcrf::Color c) {
        const mcrf::Vector2f uv(wu, wv);
        const mcrf::Vector2f a(ox + x0 * s, oy + y0 * s), b(ox + x1 * s, oy + y0 * s);
        const mcrf::Vector2f d(ox + x0 * s, oy + y1 * s), e(ox + x1 * s, oy + y1 * s);
        verts.emplace_back(a, c, uv); verts.emplace_back(d, c, uv); verts.emplace_back(b, c, uv);
        verts.emplace_back(b, c, uv); verts.emplace_back(d, c, uv); verts.emplace_back(e, c, uv);
    };
    auto glyph = [&](int tile, float x0, float y0, float shear_top, float shear_bottom, mcrf::Color c) {
        const float u = static_cast<float>((tile % sheet_w) * tex.sprite_width);
        const float v = static_cast<float>((tile / sheet_w) * tex.sprite_height);
        const mcrf::Vector2f a(ox + (x0 + shear_top) * s, oy + y0 * s), b(ox + (x0 + cw + shear_top) * s, oy + y0 * s);
        const mcrf::Vector2f d(ox + (x0 + shear_bottom) * s, oy + (y0 + ch) * s);
        const mcrf::Vector2f e(ox + (x0 + cw + shear_bottom) * s, oy + (y0 + ch) * s);
        verts.emplace_back(a, c, mcrf::Vector2f(u, v)); verts.emplace_back(d, c, mcrf::Vector2f(u, v + sh));
        verts.emplace_back(b, c, mcrf::Vector2f(u + sw, v));
        verts.emplace_back(b, c, mcrf::Vector2f(u + sw, v)); verts.emplace_back(d, c, mcrf::Vector2f(u, v + sh));
        verts.emplace_back(e, c, mcrf::Vector2f(u + sw, v + sh));
    };

    const bool hide_blink = blink_interval_ms_ > 0 && !blink_on_;
    // Pass 1: backgrounds. Default-background cells only when `background` is set.
    for (int y = start_y; y < end_y; ++y) {
        const float py = (y - start_y) * ch;
        for (int x = start_x; x < end_x; ++x) {
            const size_t i = static_cast<size_t>(y) * grid_x + x;
            const float px = (x - start_x) * cw;
            if (!(flags_[i] & CF_DEFAULT_BG)) solid(px, py, px + cw, py + ch, bg_[i]);
            else if (has_background_ && background_.a > 0) solid(px, py, px + cw, py + ch, background_);
        }
    }
    // Pass 2: glyphs (bold faked by a second quad 1 atlas pixel right, italic by shearing).
    const float ascent = fa.ascent * fit_y;
    const float bold_dx = fit_x;
    for (int y = start_y; y < end_y; ++y) {
        const float py = (y - start_y) * ch;
        for (int x = start_x; x < end_x; ++x) {
            const size_t i = static_cast<size_t>(y) * grid_x + x;
            const int tile = tiles[i];
            const uint16_t fl = flags_[i];
            if (tile < 0 || tile >= sprite_count) continue;
            if (fl & CF_INVISIBLE) continue;
            if ((fl & CF_BLINK) && hide_blink) continue;
            const float px = (x - start_x) * cw;
            float st = 0.f, sb = 0.f;
            if (fl & CF_FAKE_ITALIC) { st = ascent * 0.2f; sb = -(ch - ascent) * 0.2f; }
            glyph(tile, px, py, st, sb, fg_[i]);
            if (fl & CF_FAKE_BOLD) glyph(tile, px + bold_dx, py, st, sb, fg_[i]);
        }
    }
    // Pass 3: lines at the font's metrics: underlines in the underline colour (SGR 58, else
    // the text's), strike and overline in the text's.
    const float ul_h = std::max(1.0f, std::round(fa.underline_thickness * fit_y));
    const float ul_y = std::min(fa.underline_position * fit_y, ch - ul_h);
    // Double underline: a second stripe one stripe-gap below, or above when the cell has no room.
    const float ul2_y = (ul_y + 3 * ul_h <= ch) ? ul_y + 2 * ul_h : std::max(0.0f, ul_y - 2 * ul_h);
    const float st_h = std::max(1.0f, std::round(fa.strikethrough_thickness * fit_y));
    const float st_y = std::min(fa.strikethrough_position * fit_y, ch - st_h);
    for (int y = start_y; y < end_y; ++y) {
        const float py = (y - start_y) * ch;
        for (int x = start_x; x < end_x; ++x) {
            const size_t i = static_cast<size_t>(y) * grid_x + x;
            const uint16_t fl = flags_[i];
            if (!(fl & (CF_UNDERLINE | CF_STRIKE | CF_OVERLINE))) continue;
            if (fl & CF_INVISIBLE) continue;
            if ((fl & CF_BLINK) && hide_blink) continue;
            const float px = (x - start_x) * cw;
            const mcrf::Color c = fg_[i];
            if (fl & CF_UNDERLINE) {
                const mcrf::Color u = ul_[i];
                if (fl & CF_UL_CURLY) {
                    // One wave per cell, a stripe deep: the cell's columns step down to the
                    // middle and back up, so adjacent cells join.
                    const float amp = ul_h;
                    const float top = std::max(0.0f, std::min(ul_y, ch - ul_h - amp));
                    const int cols = std::max(1, static_cast<int>(std::lround(cw)));
                    for (int k = 0; k < cols; ++k) {
                        const float phase = (k + 0.5f) / cols;   // 0..1 across the cell
                        const float dy = std::round(amp * 0.5f * (1.0f - std::cos(6.28318531f * phase)));
                        const float x0 = px + cw * k / cols, x1 = px + cw * (k + 1) / cols;
                        solid(x0, py + top + dy, x1, py + top + dy + ul_h, u);
                    }
                } else if (fl & CF_UL_DOTTED) {
                    // Square dots a stripe wide, a stripe apart.
                    for (float x0 = 0; x0 < cw; x0 += 2 * ul_h)
                        solid(px + x0, py + ul_y, px + std::min(cw, x0 + ul_h), py + ul_y + ul_h, u);
                } else if (fl & CF_UL_DASHED) {
                    // Two dashes per cell, each three quarters of its half.
                    const float half = cw * 0.5f, dash = std::max(1.0f, std::round(half * 0.75f));
                    solid(px, py + ul_y, px + dash, py + ul_y + ul_h, u);
                    solid(px + half, py + ul_y, px + std::min(cw, half + dash), py + ul_y + ul_h, u);
                } else {
                    solid(px, py + ul_y, px + cw, py + ul_y + ul_h, u);
                    if (fl & CF_UNDERLINE2) solid(px, py + ul2_y, px + cw, py + ul2_y + ul_h, u);
                }
            }
            if (fl & CF_STRIKE) solid(px, py + st_y, px + cw, py + st_y + st_h, c);
            if (fl & CF_OVERLINE) solid(px, py, px + cw, py + ul_h, c);
        }
    }
}

// One buffer for every terminal layer: a chunk is built and drawn before the next one starts.
static std::vector<mcrf::render::Vertex>& terminalVertexScratch() {
    static std::vector<mcrf::render::Vertex> verts;
    return verts;
}

void TerminalLayer::renderChunkToTexture(mcrf::render::RenderContext& ctx, int chunk_x, int chunk_y,
                                         int cell_width, int cell_height) {
    if (!texture || !texture->font_atlas) return;
    const int chunk_idx = chunk_y * chunks_x + chunk_x;
    if (chunk_idx < 0 || chunk_idx >= static_cast<int>(chunk_textures.size())) return;
    ensureChunkTexture(chunk_idx, cell_width, cell_height);
    if (!chunk_texture_initialized[chunk_idx]) return;

    auto& rt = *chunk_textures[chunk_idx];
    rt.clear(mcrf::Color::Transparent);
    auto& verts = terminalVertexScratch();
    verts.clear();
    fillChunkVertices(chunk_x, chunk_y, static_cast<float>(cell_width), static_cast<float>(cell_height),
                      0.f, 0.f, 1.f, verts);
    if (!verts.empty()) {
        const mcrf::render::TextureHandle tex = texture->handle();
        auto pass = ctx.legacyPass(rt);   // #755 (S5: a chunk target)
        mcrf::render::Pipeline paint;
        paint.blend = mcrf::render::Blend::CachePaint;
        ctx.draw(verts, tex, paint);
    }
    rt.display();
    chunk_dirty[chunk_idx] = false;
    ++chunk_repaints;
    if (Resources::game) ++Resources::game->metrics.gridChunksRepainted;
}

void TerminalLayer::drawCursor(mcrf::render::RenderContext& ctx, float left_spritepixels, float top_spritepixels,
                               float zoom, int cell_width, int cell_height) {
    if (!show_cursor || !cursor_in_view_ || !cursor_visible_) return;
    if (cursor_blinking_ && blink_interval_ms_ > 0 && !blink_on_) return;
    if (cursor_x_ >= grid_x || cursor_y_ >= grid_y) return;
    const PyTexture& tex = *texture;
    const FontAtlasData& fa = *tex.font_atlas;
    const int sheet_w = tex.getSheetWidth();
    const float sw = static_cast<float>(tex.sprite_width), sh = static_cast<float>(tex.sprite_height);
    const float cw = static_cast<float>(cell_width), ch = static_cast<float>(cell_height);
    const float fit_x = cw / sw, fit_y = ch / sh;
    const float wu = (fa.white_tile % sheet_w) * sw + sw * 0.5f, wv = (fa.white_tile / sheet_w) * sh + sh * 0.5f;

    // On the right half of a wide glyph the cursor covers the glyph (both cells).
    int x0 = cursor_x_;
    if (cursor_wide_ && x0 > 0) --x0;
    const size_t i0 = static_cast<size_t>(cursor_y_) * grid_x + x0;
    int span = 1;
    // Every stored index is checked against the atlas before it is used to look anything up.
    const int atlas_tiles = static_cast<int>(fa.tiles.size());
    if (x0 + 1 < grid_x && tiles[i0] >= 0 && tiles[i0] + 1 < atlas_tiles && tiles[i0 + 1] == tiles[i0] + 1 &&
        fa.tiles[tiles[i0] + 1].kind == FontAtlasData::Tile::GLYPH_RIGHT)
        span = 2;
    const float ox = (x0 * cw - left_spritepixels) * zoom, oy = (cursor_y_ * ch - top_spritepixels) * zoom;
    const float w = cw * span;

    // A member scratch (#755 plan §3: no vector allocated per draw).
    std::vector<mcrf::render::Vertex>& v = cursor_verts_;
    v.clear();
    auto solid = [&](float a, float b, float c, float d, mcrf::Color col) {
        const mcrf::Vector2f uv(wu, wv);
        const mcrf::Vector2f p0(ox + a * zoom, oy + b * zoom), p1(ox + c * zoom, oy + b * zoom);
        const mcrf::Vector2f p2(ox + a * zoom, oy + d * zoom), p3(ox + c * zoom, oy + d * zoom);
        v.emplace_back(p0, col, uv); v.emplace_back(p2, col, uv); v.emplace_back(p1, col, uv);
        v.emplace_back(p1, col, uv); v.emplace_back(p2, col, uv); v.emplace_back(p3, col, uv);
    };
    const float thin_x = std::max(1.0f, std::round(fit_x));
    const float thin_y = std::max(1.0f, std::round(fa.underline_thickness * fit_y));
    switch (cursor_style_) {
        case GHOSTTY_CURSOR_STYLE_BAR:
            solid(0, 0, std::max(thin_x, std::round(cw / 8)), ch, cursor_colour_);
            break;
        case GHOSTTY_CURSOR_STYLE_UNDERLINE:
            solid(0, ch - thin_y, w, ch, cursor_colour_);
            break;
        case GHOSTTY_CURSOR_STYLE_BLOCK_HOLLOW:
            solid(0, 0, w, thin_y, cursor_colour_);
            solid(0, ch - thin_y, w, ch, cursor_colour_);
            solid(0, 0, thin_x, ch, cursor_colour_);
            solid(w - thin_x, 0, w, ch, cursor_colour_);
            break;
        default: {   // block: the cell in the cursor colour, its glyph redrawn in the background colour
            solid(0, 0, w, ch, cursor_colour_);
            for (int k = 0; k < span; ++k) {
                const size_t i = i0 + k;
                const int tile = tiles[i];
                if (tile < 0 || tile >= tex.getSpriteCount() || (flags_[i] & CF_INVISIBLE)) continue;
                const mcrf::Color under = (flags_[i] & CF_DEFAULT_BG) ? default_bg_ : bg_[i];
                const float u = static_cast<float>((tile % sheet_w) * tex.sprite_width);
                const float tv = static_cast<float>((tile / sheet_w) * tex.sprite_height);
                const float gx = ox + k * cw * zoom;
                const mcrf::Vector2f p0(gx, oy), p1(gx + cw * zoom, oy), p2(gx, oy + ch * zoom), p3(gx + cw * zoom, oy + ch * zoom);
                v.emplace_back(p0, under, mcrf::Vector2f(u, tv)); v.emplace_back(p2, under, mcrf::Vector2f(u, tv + sh));
                v.emplace_back(p1, under, mcrf::Vector2f(u + sw, tv));
                v.emplace_back(p1, under, mcrf::Vector2f(u + sw, tv)); v.emplace_back(p2, under, mcrf::Vector2f(u, tv + sh));
                v.emplace_back(p3, under, mcrf::Vector2f(u + sw, tv + sh));
            }
            break;
        }
    }
    if (!v.empty()) ctx.draw(v, tex.handle());
}

void TerminalLayer::render(mcrf::render::RenderContext& ctx,
                           float left_spritepixels, float top_spritepixels,
                           int left_edge, int top_edge, int x_limit, int y_limit,
                           float zoom, int cell_width, int cell_height) {
    try {
        sync(false);
    } catch (const std::exception& e) {
        // Inside the render pass there is no Python caller to raise to: error_sink.
        reportError(e);
        return;
    }
    if (!visible || !texture || !texture->font_atlas) return;
    syncDrawnCellSize(cell_width, cell_height);  // #454: views of one GridData may draw other cell sizes
    if (drawn_with.lock() != texture) {
        std::fill(chunk_dirty.begin(), chunk_dirty.end(), true);
        drawn_with = texture;
    }
    if (x_limit <= 0 || y_limit <= 0) return;
    const int chunk_left = std::max(0, left_edge / CHUNK_SIZE);
    const int chunk_top = std::max(0, top_edge / CHUNK_SIZE);
    const int chunk_right = std::min(chunks_x - 1, (x_limit - 1) / CHUNK_SIZE);
    const int chunk_bottom = std::min(chunks_y - 1, (y_limit - 1) / CHUNK_SIZE);

    for (int cy = chunk_top; cy <= chunk_bottom; ++cy) {
        for (int cx = chunk_left; cx <= chunk_right; ++cx) {
            const int chunk_idx = cy * chunks_x + cx;
            if (chunk_dirty[chunk_idx] || !chunk_texture_initialized[chunk_idx])
                renderChunkToTexture(ctx, cx, cy, cell_width, cell_height);
            int start_x, start_y, end_x, end_y;
            getChunkBounds(cx, cy, start_x, start_y, end_x, end_y);
            const float dest_x = (start_x * cell_width - left_spritepixels) * zoom;
            const float dest_y = (start_y * cell_height - top_spritepixels) * zoom;
            if (!chunk_texture_initialized[chunk_idx]) {
                // No chunk texture (#470): the same vertices, straight onto the target.
                auto& verts = terminalVertexScratch();
                verts.clear();
                fillChunkVertices(cx, cy, static_cast<float>(cell_width), static_cast<float>(cell_height),
                                  dest_x, dest_y, zoom, verts);
                if (!verts.empty()) ctx.draw(verts, texture->handle());
                continue;
            }
            sf::Sprite chunk_sprite(chunk_textures[chunk_idx]->getTexture());   // #755: S5 makes it a target
            chunk_sprite.setPosition(mcrf::Vector2f(dest_x, dest_y));
            chunk_sprite.setScale(mcrf::Vector2f(zoom, zoom));
            ctx.drawLegacy(chunk_sprite, {}, mcrf::render::Blend::Premultiplied);
        }
    }
    // The cursor is drawn over the cached chunks, never into them.
    drawCursor(ctx, left_spritepixels, top_spritepixels, zoom, cell_width, cell_height);
}

// =============================================================================
// Python API
// =============================================================================

namespace {

// The TerminalLayer behind a wrapper; RuntimeError when there is none (or when
// TileLayer.__init__ was run on the wrapper and replaced it with a plain TileLayer).
std::shared_ptr<TerminalLayer> layer_of(PyObject* self) {
    auto* o = reinterpret_cast<PyTileLayerObject*>(self);
    auto L = std::dynamic_pointer_cast<TerminalLayer>(o->data);
    if (!L) PyErr_SetString(PyExc_RuntimeError, "TerminalLayer is not initialized");
    return L;
}

// A C++ exception from the emulator layer as the matching Python exception.
void raise_from(const std::exception& e) {
    if (dynamic_cast<const std::invalid_argument*>(&e)) PyErr_SetString(PyExc_ValueError, e.what());
    else PyErr_SetString(PyExc_RuntimeError, e.what());
}

bool require_size(const std::shared_ptr<TerminalLayer>& L) {
    if (L->hasTerminal() && L->grid_x > 0 && L->grid_y > 0) return true;
    PyErr_SetString(PyExc_RuntimeError,
                    "TerminalLayer has no size yet: give grid_size= or attach it to a Grid");
    return false;
}

// Input (key/text/mouse/paste/focus) is emit-only: it goes out through on_output, so with none
// it would vanish. Checked before encoding, so the error does not depend on the event (#572).
bool require_output(const std::shared_ptr<TerminalLayer>& L) {
    if (L->hasOutputDestination()) return true;
    PyErr_SetString(PyExc_RuntimeError, "on_output is None: TerminalLayer input has nowhere to go");
    return false;
}

// Deliver pending output (TerminalLayer::flushOutput). False with on_output's exception set.
bool flush(const std::shared_ptr<TerminalLayer>& L) { return L->flushOutput(); }

// Layer input (see TerminalLayer::submit), then deliver whatever the terminal answered.
bool submit_and_flush(const std::shared_ptr<TerminalLayer>& L, const std::string& body, bool placed) {
    if (!require_size(L)) return false;
    try {
        L->submit(body, placed);
    } catch (const std::exception& e) {
        raise_from(e);
        return false;
    }
    return flush(L);
}

// Feed terminal input, then deliver whatever the terminal answered.
bool feed_and_flush(const std::shared_ptr<TerminalLayer>& L, const std::string& bytes) {
    if (!require_size(L)) return false;
    try {
        L->feed(bytes);
    } catch (const std::exception& e) {
        raise_from(e);
        return false;
    }
    return flush(L);
}

void utf8_append(std::string& out, uint32_t cp) { appendUtf8(out, cp); }

// The terminal's width for a codepoint (the table Texture.from_font shares, generated from
// libghostty-vt's rule: see tools/generate_east_asian_wide.py).
bool terminal_wide(uint32_t cp) {
    const auto* first = EAST_ASIAN_WIDE_RANGES;
    const auto* last = first + sizeof(EAST_ASIAN_WIDE_RANGES) / sizeof(EAST_ASIAN_WIDE_RANGES[0]);
    const auto* it = std::lower_bound(first, last, cp,
        [](const EastAsianWideRange& r, uint32_t c) { return r.hi < c; });
    return it != last && cp >= it->lo;
}

// Zero width in a terminal cell (same generator and rule): a combining mark, ZWJ, variation
// selector, ... attaches to the cell before it and cannot occupy a cell by itself.
bool terminal_zero_width(uint32_t cp) {
    const auto* first = ZERO_WIDTH_RANGES;
    const auto* last = first + sizeof(ZERO_WIDTH_RANGES) / sizeof(ZERO_WIDTH_RANGES[0]);
    const auto* it = std::lower_bound(first, last, cp,
        [](const EastAsianWideRange& r, uint32_t c) { return r.hi < c; });
    return it != last && cp >= it->lo;
}

// A codepoint the layer may print as text: not a C0 control, DEL or a C1 control.
bool printable_cp(uint32_t cp) {
    return !(cp < 0x20 || (cp >= 0x7F && cp <= 0x9F));
}

// The codepoint and face of a tile index on a font texture. ValueError for an index that
// has none: -1, out of range, the box (#597: it stands for no particular character, so the
// caller is told to pass the character), the white tile, a right half, padding.
bool glyph_of(const std::shared_ptr<TerminalLayer>& L, long long index, uint32_t* cp, int* face, bool* wide) {
    const FontAtlasData* fa = L->texture ? L->texture->font_atlas.get() : nullptr;
    if (!fa) {
        PyErr_SetString(PyExc_RuntimeError, "TerminalLayer's texture is not a font atlas");
        return false;
    }
    const long long n = static_cast<long long>(fa->tiles.size());
    if (index >= 0 && index < n && fa->tiles[index].kind == FontAtlasData::Tile::BOX) {
        PyErr_Format(PyExc_ValueError,
                     "tile %lld is the box tile and stands for no particular character; pass the "
                     "character itself, e.g. set(pos, ch)", index);
        return false;
    }
    if (index < 0 || index >= n || fa->tiles[index].kind != FontAtlasData::Tile::GLYPH) {
        const char* what = "outside the texture's tiles";
        if (index >= 0 && index < n) {
            switch (fa->tiles[index].kind) {
                case FontAtlasData::Tile::WHITE: what = "the white tile"; break;
                case FontAtlasData::Tile::GLYPH_RIGHT: what = "the right half of a wide glyph"; break;
                default: what = "a padding tile"; break;
            }
        }
        PyErr_Format(PyExc_ValueError,
                     "tile index %lld has no codepoint (%s); a TerminalLayer cell can only show a glyph "
                     "of its texture", index, what);
        return false;
    }
    *cp = fa->tiles[index].codepoint;
    *face = fa->tiles[index].face;
    if (!printable_cp(*cp)) {
        PyErr_Format(PyExc_ValueError,
                     "tile index %lld is the control character U+%04X, which a terminal does not print "
                     "(send control sequences with write())", index, static_cast<unsigned>(*cp));
        return false;
    }
    if (terminal_zero_width(*cp)) {
        PyErr_Format(PyExc_ValueError,
                     "tile index %lld is U+%04X, which has zero width: it combines with the character "
                     "before it and cannot occupy a cell by itself", index, static_cast<unsigned>(*cp));
        return false;
    }
    *wide = index + 1 < n && fa->tiles[index + 1].kind == FontAtlasData::Tile::GLYPH_RIGHT;
    return true;
}

// Wrap terminal input written by the layer (not by the program) so that it lands at


// The placed-write pieces the helpers use, built by mcrf::TerminalWriter (#730, audit A7).
std::string cup(int x, int y) {
    return mcrf::TerminalWriter().at(x, y).take();
}

mcrf::TermStyle face_style(int face) {
    mcrf::TermStyle st;
    st.bold = face == FontAtlasData::BOLD;
    st.italic = face == FontAtlasData::ITALIC;
    return st;
}


// #597: what set / fill / fill_rect / layer[x, y] = write into a cell: a tile index of the
// layer's texture (its glyph's character and face), or a one-character str, written as that
// character exactly as print(ch, pos=...) writes it (regular face; it draws the box tile when
// the atlas lacks it, and screen_text() returns it). Parsed before the layer is looked at
// (an int's __index__ may run user code); resolved against the atlas by glyph_of_value().
struct CellValue {
    bool is_char = false;
    long long index = 0;
    uint32_t cp = 0;
};

bool parse_cell_value(PyObject* v, const char* fn, CellValue* out) {
    if (PyUnicode_Check(v)) {
        const Py_ssize_t len = PyUnicode_GET_LENGTH(v);
        if (len != 1) {
            PyErr_Format(PyExc_ValueError,
                         "%s() takes one character, got a str of length %zd (use print(text, pos=...) for text)",
                         fn, len);
            return false;
        }
        const Py_UCS4 cp = PyUnicode_READ_CHAR(v, 0);
        // print()'s rules for one character in a cell: no controls (tab and newline included:
        // they are layout, not a cell), no surrogates, nothing zero-width (it has no cell).
        if (!printable_cp(cp) || (cp >= 0xD800 && cp <= 0xDFFF)) {
            PyErr_Format(PyExc_ValueError,
                         "%s(): U+%04X is a control character, which a terminal does not print "
                         "(send control sequences with write())", fn, static_cast<unsigned>(cp));
            return false;
        }
        if (terminal_zero_width(cp)) {
            PyErr_Format(PyExc_ValueError,
                         "%s(): U+%04X has zero width: it combines with the character before it and "
                         "cannot occupy a cell by itself (print it after its base character)",
                         fn, static_cast<unsigned>(cp));
            return false;
        }
        out->is_char = true;
        out->cp = cp;
        return true;
    }
    if (PyBool_Check(v) || !PyIndex_Check(v)) {
        PyErr_Format(PyExc_TypeError, "%s() takes a tile index (int) or a one-character str, not %.200s",
                     fn, Py_TYPE(v)->tp_name);
        return false;
    }
    mcrf::PyRef i(PyNumber_Index(v));
    if (!i) return false;
    out->is_char = false;
    out->index = PyLong_AsLongLong(i.get());
    return !(out->index == -1 && PyErr_Occurred());
}

bool glyph_of_value(const std::shared_ptr<TerminalLayer>& L, const CellValue& v, uint32_t* cp, int* face, bool* wide) {
    if (!v.is_char) return glyph_of(L, v.index, cp, face, wide);
    if (!L->texture || !L->texture->font_atlas) {
        PyErr_SetString(PyExc_RuntimeError, "TerminalLayer's texture is not a font atlas");
        return false;
    }
    *cp = v.cp;
    *face = FontAtlasData::REGULAR;
    *wide = terminal_wide(v.cp);   // the terminal's width, as print() places it
    return true;
}

// Print the glyph of `value` over the rectangle [x1, x2) x [y1, y2) (already clipped),
// one CUP + glyph + REP per row.
bool fill_through_terminal(const std::shared_ptr<TerminalLayer>& L, int x1, int y1, int x2, int y2, const CellValue& value) {
    uint32_t cp; int face; bool wide;
    if (!glyph_of_value(L, value, &cp, &face, &wide)) return false;
    if (x2 <= x1 || y2 <= y1) return true;
    const int w = x2 - x1;
    // A wide glyph fills the rectangle in pairs of cells; an odd last column is blanked.
    const bool odd_tail = wide && (w % 2) != 0;
    const int count = wide ? w / 2 : w;
    mcrf::TerminalWriter tw;
    tw.style(face_style(face));
    for (int y = y1; y < y2; ++y) {
        tw.at(x1, y);
        if (count > 0) tw.codepoint(cp).repeat(count - 1);
        if (odd_tail) tw.at(x2 - 1, y).reset().codepoint(' ').style(face_style(face));
    }
    return submit_and_flush(L, tw.str(), true);
}

bool check_cell(const std::shared_ptr<TerminalLayer>& L, int x, int y) {
    if (x < 0 || x >= L->grid_x || y < 0 || y >= L->grid_y) {
        PyErr_Format(PyExc_IndexError, "Position (%d, %d) out of bounds for TerminalLayer of size (%d, %d)",
                     x, y, L->grid_x, L->grid_y);
        return false;
    }
    return true;
}

// set(): one cell (two for a wide glyph, which must fit).
bool set_through_terminal(const std::shared_ptr<TerminalLayer>& L, int x, int y, const CellValue& value) {
    if (!check_cell(L, x, y)) return false;
    uint32_t cp; int face; bool wide;
    if (!glyph_of_value(L, value, &cp, &face, &wide)) return false;
    if (wide && x + 1 >= L->grid_x) {
        if (value.is_char) {
            PyErr_Format(PyExc_ValueError, "U+%04X is a wide character and does not fit at the last column",
                         static_cast<unsigned>(cp));
        } else {
            PyErr_Format(PyExc_ValueError, "tile index %lld is a wide glyph and does not fit at the last column",
                         value.index);
        }
        return false;
    }
    return fill_through_terminal(L, x, y, x + (wide ? 2 : 1), y + 1, value);
}

// mods: None (the modifiers of the key event being handled), a str like "ctrl+shift", or an
// iterable of names. Result in GHOSTTY_MODS_* bits.
bool parse_mods(PyObject* obj, unsigned* out) {
    *out = 0;
    if (!obj || obj == Py_None) {
        if (McRFPy_API::game) {
            const auto& m = McRFPy_API::game->keyModifiers();
            if (m.shift) *out |= GHOSTTY_MODS_SHIFT;
            if (m.ctrl) *out |= GHOSTTY_MODS_CTRL;
            if (m.alt) *out |= GHOSTTY_MODS_ALT;
            if (m.system) *out |= GHOSTTY_MODS_SUPER;
        }
        return true;
    }
    auto add = [&](const std::string& name) -> bool {
        if (name == "shift") *out |= GHOSTTY_MODS_SHIFT;
        else if (name == "ctrl") *out |= GHOSTTY_MODS_CTRL;
        else if (name == "alt") *out |= GHOSTTY_MODS_ALT;
        else if (name == "super" || name == "system") *out |= GHOSTTY_MODS_SUPER;
        else {
            PyErr_Format(PyExc_ValueError, "unknown modifier '%s' (use shift, ctrl, alt, super)", name.c_str());
            return false;
        }
        return true;
    };
    if (PyUnicode_Check(obj)) {
        const char* s = PyUnicode_AsUTF8(obj);
        if (!s) return false;
        std::string all(s), part;
        std::stringstream ss(all);
        while (std::getline(ss, part, '+')) {
            if (part.empty()) continue;
            if (!add(part)) return false;
        }
        return true;
    }
    PyObject* it = PyObject_GetIter(obj);
    if (!it) {
        PyErr_SetString(PyExc_TypeError, "mods must be None, a str such as 'ctrl+shift', or an iterable of str");
        return false;
    }
    PyObject* item;
    while ((item = PyIter_Next(it))) {
        if (!PyUnicode_Check(item)) {
            Py_DECREF(item); Py_DECREF(it);
            PyErr_SetString(PyExc_TypeError, "mods must contain only str");
            return false;
        }
        const char* s = PyUnicode_AsUTF8(item);
        bool ok = s && add(s);
        Py_DECREF(item);
        if (!ok) { Py_DECREF(it); return false; }
    }
    Py_DECREF(it);
    return !PyErr_Occurred();
}

// InputState member (or its int value): 0 PRESSED, 1 RELEASED, 2 REPEATED.
bool parse_state(PyObject* obj, int* out) {
    PyObject* v = nullptr;
    if (PyInputState::input_state_enum_class && PyObject_TypeCheck(obj, (PyTypeObject*)PyInputState::input_state_enum_class)) {
        v = PyObject_GetAttrString(obj, "value");
        if (!v) return false;
    } else if (PyLong_Check(obj) && !PyBool_Check(obj)) {
        v = Py_NewRef(obj);
    } else {
        PyErr_SetString(PyExc_TypeError, "state must be an InputState");
        return false;
    }
    long s = PyLong_AsLong(v);
    Py_DECREF(v);
    if (s == -1 && PyErr_Occurred()) return false;
    if (s < 0 || s > 2) {
        PyErr_Format(PyExc_ValueError, "invalid InputState value %ld", s);
        return false;
    }
    *out = static_cast<int>(s);
    return true;
}

// print()'s fg=/bg=: an int 0-255 is a palette index, anything a Color accepts is truecolor.
// Terminal colours are opaque.
bool parse_term_colour(PyObject* value, mcrf::TermColor& out) {
    if (PyLong_Check(value) && !PyBool_Check(value)) {
        long n = PyLong_AsLong(value);
        if (n == -1 && PyErr_Occurred()) return false;
        if (n < 0 || n > 255) {
            PyErr_Format(PyExc_ValueError, "palette index must be 0-255 (got %ld)", n);
            return false;
        }
        out = mcrf::TermColor::palette(static_cast<uint8_t>(n));
        return true;
    }
    mcrf::Color c;
    if (!PyColor::to_color(value, c)) return false;
    if (c.a != 255) {
        PyErr_Format(PyExc_ValueError, "terminal colours are opaque (got alpha %d)", c.a);
        return false;
    }
    out = mcrf::TermColor::fromRgb(c);
    return true;
}

}  // namespace

namespace TerminalLayerAPI {

bool set_cell(const std::shared_ptr<TerminalLayer>& layer, int x, int y, PyObject* value) {
    CellValue cell;
    if (!parse_cell_value(value, "__setattr__", &cell)) return false;
    if (!require_size(layer)) return false;
    return set_through_terminal(layer, x, y, cell);
}

void flush_from_engine(const std::shared_ptr<TerminalLayer>& layer) {
    if (!layer->on_output) {
        layer->flushOutput();   // native sink (or nowhere): no Python involved
        return;
    }
    // Keep any exception the caller has pending: this delivery is not part of it.
    PyObject *t, *v, *tb;
    PyErr_Fetch(&t, &v, &tb);
    if (!flush(layer)) {
        mcrf::print_callback_exception();
    }
    PyErr_Restore(t, v, tb);
}

}  // namespace TerminalLayerAPI

// ---- methods -------------------------------------------------------------------------

static PyObject* TL_write(PyObject* self, PyObject* arg) {
    auto L = layer_of(self);
    if (!L) return nullptr;
    std::string bytes;
    if (PyUnicode_Check(arg)) {
        Py_ssize_t n = 0;
        const char* s = PyUnicode_AsUTF8AndSize(arg, &n);
        if (!s) return nullptr;
        bytes.assign(s, static_cast<size_t>(n));
    } else {
        Py_buffer view;
        if (PyObject_GetBuffer(arg, &view, PyBUF_SIMPLE) < 0) {
            PyErr_Clear();
            PyErr_Format(PyExc_TypeError, "write() takes bytes, a bytes-like object or str, not %s",
                         Py_TYPE(arg)->tp_name);
            return nullptr;
        }
        bytes.assign(static_cast<const char*>(view.buf), static_cast<size_t>(view.len));
        PyBuffer_Release(&view);
    }
    if (!feed_and_flush(L, bytes)) return nullptr;
    Py_RETURN_NONE;
}

static mcrf::Modifiers modifiers_of(unsigned gmods) {
    mcrf::Modifiers m;
    m.shift = gmods & GHOSTTY_MODS_SHIFT;
    m.ctrl = gmods & GHOSTTY_MODS_CTRL;
    m.alt = gmods & GHOSTTY_MODS_ALT;
    m.system = gmods & GHOSTTY_MODS_SUPER;
    return m;
}

static PyObject* TL_key(PyObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"key", "state", "mods", NULL};
    PyObject *key_obj, *state_obj = nullptr, *mods_obj = nullptr;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "O|OO", const_cast<char**>(kwlist), &key_obj, &state_obj, &mods_obj))
        return nullptr;
    mcrf::Key key;
    if (!PyKey::from_arg(key_obj, &key)) return nullptr;
    int state = 0;
    if (state_obj && state_obj != Py_None && !parse_state(state_obj, &state)) return nullptr;
    unsigned mods = 0;
    if (!parse_mods(mods_obj, &mods)) return nullptr;
    auto L = layer_of(self);
    if (!L || !require_size(L) || !require_output(L)) return nullptr;
    // #598: the table covers every Key, so a miss is an engine bug, not a user error: SystemError,
    // and nothing is documented for it.
    if (!TerminalLayer::hasKey(key)) {
        PyErr_Format(PyExc_SystemError, "TerminalLayer: Key %d is missing from the terminal key table (engine bug)",
                     static_cast<int>(key));
        return nullptr;
    }
    const mcrf::KeyState ks = state == 1 ? mcrf::KeyState::Released : state == 2 ? mcrf::KeyState::Repeated
                                                                                : mcrf::KeyState::Pressed;
    // #564: the keystroke this call is for, when it is on_key's own event (mods from the event).
    const mcrf::InputEvent* ev = McRFPy_API::game ? McRFPy_API::game->currentEvent() : nullptr;
    const bool live = (!mods_obj || mods_obj == Py_None) && ev &&
                      ev->kind == mcrf::InputKind::Key && ev->state != mcrf::KeyState::Released;
    bool ok = false;
    try {
        ok = L->keyInput(key, ks, modifiers_of(mods), live ? ev->keystroke : 0);
    } catch (const std::exception& ex) {
        raise_from(ex);
        return nullptr;
    }
    if (!ok) return nullptr;
    Py_RETURN_NONE;
}

static PyObject* TL_text(PyObject* self, PyObject* arg) {
    if (!PyUnicode_Check(arg)) {
        PyErr_Format(PyExc_TypeError, "text() takes a str, not %s", Py_TYPE(arg)->tp_name);
        return nullptr;
    }
    auto L = layer_of(self);
    if (!L || !require_size(L) || !require_output(L)) return nullptr;
    const Py_ssize_t n = PyUnicode_GET_LENGTH(arg);
    std::u32string text;
    text.reserve(static_cast<size_t>(n));
    for (Py_ssize_t i = 0; i < n; ++i) text.push_back(static_cast<char32_t>(PyUnicode_READ_CHAR(arg, i)));
    // #564/#730: the keystroke of the Text event being dispatched (0: none, or not a Text event)
    const mcrf::InputEvent* ev = McRFPy_API::game ? McRFPy_API::game->currentEvent() : nullptr;
    const uint64_t serial = ev && ev->kind == mcrf::InputKind::Text ? ev->keystroke : 0;
    bool ok = false;
    try {
        ok = L->textInput(text, serial);
    } catch (const std::exception& e) {
        raise_from(e);
        return nullptr;
    }
    if (!ok) return nullptr;
    Py_RETURN_NONE;
}

static PyObject* TL_mouse(PyObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"pos", "button", "state", "mods", NULL};
    PyObject *pos_obj, *button_obj = nullptr, *state_obj = nullptr, *mods_obj = nullptr;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "O|OOO", const_cast<char**>(kwlist),
                                     &pos_obj, &button_obj, &state_obj, &mods_obj))
        return nullptr;
    float x, y;
    if (!PyPosition_FromObject(pos_obj, &x, &y, "pos")) return nullptr;
    std::optional<mcrf::MouseButton> button;
    if (button_obj && button_obj != Py_None) {
        // The MouseButton value as an int (the wheel is scroll(), #730).
        long b = -1;
        if (PyMouseButton::mouse_button_enum_class &&
            PyObject_TypeCheck(button_obj, (PyTypeObject*)PyMouseButton::mouse_button_enum_class)) {
            PyObject* v = PyObject_GetAttrString(button_obj, "value");
            if (!v) return nullptr;
            b = PyLong_AsLong(v);
            Py_DECREF(v);
            if (b == -1 && PyErr_Occurred()) return nullptr;
        } else {
            PyErr_SetString(PyExc_TypeError, "button must be a MouseButton or None");
            return nullptr;
        }
        if (b != mcrf::MouseButton::Left && b != mcrf::MouseButton::Right && b != mcrf::MouseButton::Middle &&
            b != mcrf::MouseButton::XButton1 && b != mcrf::MouseButton::XButton2) {
            PyErr_SetString(PyExc_ValueError, "unknown MouseButton");
            return nullptr;
        }
        button = static_cast<mcrf::MouseButton>(b);
    }
    TerminalLayer::MouseAction action = TerminalLayer::MouseAction::Motion;
    if (state_obj && state_obj != Py_None) {
        int st = 0;
        if (!parse_state(state_obj, &st)) return nullptr;
        if (st == 2) {
            PyErr_SetString(PyExc_ValueError, "a mouse button has no REPEATED state");
            return nullptr;
        }
        action = st == 0 ? TerminalLayer::MouseAction::Press : TerminalLayer::MouseAction::Release;
    }
    // #596: a press or release is of a button; button=None is motion only.
    if (!button && action != TerminalLayer::MouseAction::Motion) {
        PyErr_SetString(PyExc_ValueError,
                        "a mouse press or release needs a button (button=None with state=None is motion)");
        return nullptr;
    }
    unsigned mods = 0;
    if (!parse_mods(mods_obj, &mods)) return nullptr;
    auto L = layer_of(self);
    if (!L || !require_size(L) || !require_output(L)) return nullptr;
    bool ok = false;
    try {
        ok = L->mouseInput(x, y, button, action, modifiers_of(mods));
    } catch (const std::exception& e) {
        raise_from(e);
        return nullptr;
    }
    if (!ok) return nullptr;
    Py_RETURN_NONE;
}

static PyObject* TL_selected_text(PyObject* self, PyObject* Py_UNUSED(args)) {
    auto L = layer_of(self);
    if (!L) return nullptr;
    std::string s;
    bool has = false;
    try {
        has = L->selectedText(s);
    } catch (const std::exception& e) {
        raise_from(e);
        return nullptr;
    }
    if (!has) Py_RETURN_NONE;
    return PyUnicode_DecodeUTF8(s.data(), static_cast<Py_ssize_t>(s.size()), "replace");
}

static PyObject* TL_clear_selection(PyObject* self, PyObject* Py_UNUSED(args)) {
    auto L = layer_of(self);
    if (!L) return nullptr;
    try {
        L->clearSelection();
    } catch (const std::exception& e) {
        raise_from(e);
        return nullptr;
    }
    Py_RETURN_NONE;
}

static PyObject* TL_paste(PyObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"text", "allow_unsafe", NULL};
    PyObject* text_obj;
    int allow_unsafe = 0;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "U|p", const_cast<char**>(kwlist), &text_obj, &allow_unsafe))
        return nullptr;
    Py_ssize_t n = 0;
    const char* s = PyUnicode_AsUTF8AndSize(text_obj, &n);
    if (!s) return nullptr;
    auto L = layer_of(self);
    if (!L || !require_size(L) || !require_output(L)) return nullptr;
    int r;
    try {
        r = L->paste(std::string(s, static_cast<size_t>(n)), allow_unsafe != 0);
    } catch (const std::exception& e) {
        raise_from(e);
        return nullptr;
    }
    if (r == GHOSTTY_REJECTED) {
        PyErr_SetString(PyExc_ValueError,
                        "paste refused: the text could run commands (a line break outside bracketed paste "
                        "mode, or a bracketed-paste end sequence); pass allow_unsafe=True to send it anyway");
        return nullptr;
    }
    if (!flush(L)) return nullptr;
    Py_RETURN_NONE;
}

static PyObject* TL_focus(PyObject* self, PyObject* arg) {
    int gained = PyObject_IsTrue(arg);
    if (gained < 0) return nullptr;
    auto L = layer_of(self);
    if (!L || !require_size(L) || !require_output(L)) return nullptr;
    try {
        L->encodeFocus(gained != 0);
    } catch (const std::exception& e) {
        raise_from(e);
        return nullptr;
    }
    if (!flush(L)) return nullptr;
    if (!L->deliverCompletedSelection()) return nullptr;   // focus loss completes an extension
    Py_RETURN_NONE;
}

static PyObject* TL_move(PyObject* self, PyObject* args, PyObject* kwds) {
    int x, y;
    if (!PyPosition_ParseInt(args, kwds, &x, &y)) return nullptr;
    auto L = layer_of(self);
    if (!L || !require_size(L) || !check_cell(L, x, y)) return nullptr;
    if (!submit_and_flush(L, cup(x, y), false)) return nullptr;
    Py_RETURN_NONE;
}

static PyObject* TL_print(PyObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"text", "pos", "fg", "bg", "bold", "italic", "underline", "blink",
                                   "inverse", "strike", "faint", NULL};
    PyObject *text_obj, *pos_obj = nullptr, *fg_obj = nullptr, *bg_obj = nullptr;
    int bold = 0, italic = 0, underline = 0, blink = 0, inverse = 0, strike = 0, faint = 0;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "U|OOOppppppp", const_cast<char**>(kwlist),
                                     &text_obj, &pos_obj, &fg_obj, &bg_obj, &bold, &italic, &underline,
                                     &blink, &inverse, &strike, &faint))
        return nullptr;
    // Convert every argument before looking at the layer (user code may run in conversions).
    int px = 0, py = 0;
    const bool has_pos = pos_obj && pos_obj != Py_None;
    if (has_pos && !PyPosition_FromObjectInt(pos_obj, &px, &py, "pos")) return nullptr;
    mcrf::TermStyle style;
    style.bold = bold; style.faint = faint; style.italic = italic; style.underline = underline;
    style.blink = blink; style.inverse = inverse; style.strike = strike;
    if (fg_obj && fg_obj != Py_None && !parse_term_colour(fg_obj, style.fg)) return nullptr;
    if (bg_obj && bg_obj != Py_None && !parse_term_colour(bg_obj, style.bg)) return nullptr;
    const std::string sgr = mcrf::TerminalWriter().style(style).take();
    // Text only: printable characters, "\n" and "\t". Anything else would be a control
    // sequence (a title change, a mode switch, a query whose reply the program would read as
    // input); write() is the path for raw bytes.
    std::vector<std::vector<uint32_t>> lines(1);
    const Py_ssize_t n = PyUnicode_GET_LENGTH(text_obj);
    for (Py_ssize_t i = 0; i < n; ++i) {
        const Py_UCS4 cp = PyUnicode_READ_CHAR(text_obj, i);
        if (cp == '\n') { lines.emplace_back(); continue; }
        if ((cp != '\t' && !printable_cp(cp)) || (cp >= 0xD800 && cp <= 0xDFFF)) {
            PyErr_Format(PyExc_ValueError,
                         "print() takes text: U+%04X at index %zd is a control character "
                         "(use write() for raw terminal sequences)", static_cast<unsigned>(cp), i);
            return nullptr;
        }
        // A zero-width codepoint combines with the character before it; with none (start of
        // the text, of a line, or after a tab) it would attach to whatever is on screen there.
        if (terminal_zero_width(cp) && (lines.back().empty() || lines.back().back() == '\t')) {
            PyErr_Format(PyExc_ValueError,
                         "print() text: U+%04X at index %zd has zero width and nothing before it to "
                         "combine with", static_cast<unsigned>(cp), i);
            return nullptr;
        }
        lines.back().push_back(cp);
    }

    auto L = layer_of(self);
    if (!L || !require_size(L)) return nullptr;
    if (has_pos && !check_cell(L, px, py)) return nullptr;
    std::string seq;
    try {
        if (has_pos) {
            // Placed text stays inside the layer: each line starts at pos's column on the next
            // row, a line is clipped at the right edge, and lines below the bottom row are dropped.
            seq = sgr;
            for (size_t k = 0; k < lines.size() && py + static_cast<int>(k) < L->grid_y; ++k) {
                seq += cup(px, py + static_cast<int>(k));
                // A tab is spaces to the next multiple of 8 columns from the line's start (the
                // program's tab stops do not apply). Zero-width codepoints follow their base
                // character: kept with it, dropped with it, and they take no column.
                int col = px;
                bool clipped = false;
                for (uint32_t cp : lines[k]) {
                    if (cp == '\t') {
                        const int to = col + (8 - (col - px) % 8);
                        while (col < to && col < L->grid_x) { seq += ' '; ++col; }
                        if (col < to) break;
                        continue;
                    }
                    if (terminal_zero_width(cp)) {
                        // With autowrap off, a mark after a glyph in the last column would attach
                        // to the cell before it; such marks are dropped.
                        if (!clipped && col < L->grid_x) utf8_append(seq, cp);
                        continue;
                    }
                    const int adv = terminal_wide(cp) ? 2 : 1;
                    if (col + adv > L->grid_x) { clipped = true; break; }
                    utf8_append(seq, cp);
                    col += adv;
                }
            }
        } else {
            // At the cursor the terminal's own wrapping, scrolling and tab stops apply (a tab is
            // sent as HT); "\n" is CR LF.
            seq = sgr;
            for (size_t k = 0; k < lines.size(); ++k) {
                if (k) seq += "\r\n";
                for (uint32_t cp : lines[k]) utf8_append(seq, cp);
            }
            seq += "\x1b[0m";
        }
    } catch (const std::exception& e) {
        raise_from(e);
        return nullptr;
    }
    if (!submit_and_flush(L, seq, has_pos)) return nullptr;
    Py_RETURN_NONE;
}

static PyObject* TL_clear(PyObject* self, PyObject* Py_UNUSED(args)) {
    auto L = layer_of(self);
    if (!L) return nullptr;
    if (!submit_and_flush(L, "\x1b[0m\x1b[H\x1b[2J", false)) return nullptr;
    Py_RETURN_NONE;
}

static PyObject* TL_clear_line(PyObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"y", NULL};
    PyObject* y_obj = nullptr;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|O", const_cast<char**>(kwlist), &y_obj)) return nullptr;
    long y = -1;
    const bool has_y = y_obj && y_obj != Py_None;
    if (has_y) {
        if (!PyLong_Check(y_obj) || PyBool_Check(y_obj)) {
            PyErr_SetString(PyExc_TypeError, "y must be an int or None");
            return nullptr;
        }
        y = PyLong_AsLong(y_obj);
        if (y == -1 && PyErr_Occurred()) return nullptr;
    }
    auto L = layer_of(self);
    if (!L || !require_size(L)) return nullptr;
    if (has_y && (y < 0 || y >= L->grid_y)) {
        PyErr_Format(PyExc_IndexError, "line %ld is outside 0..%d", y, L->grid_y - 1);
        return nullptr;
    }
    mcrf::TerminalWriter tw;
    if (has_y) tw.at(0, static_cast<int>(y));
    const std::string seq = tw.reset().eraseLine().take();
    if (!submit_and_flush(L, seq, true)) return nullptr;
    Py_RETURN_NONE;
}

static PyObject* TL_screen_text(PyObject* self, PyObject* Py_UNUSED(args)) {
    auto L = layer_of(self);
    if (!L) return nullptr;
    std::string s;
    try {
        s = L->screenText();
    } catch (const std::exception& e) {
        raise_from(e);
        return nullptr;
    }
    return PyUnicode_DecodeUTF8(s.data(), static_cast<Py_ssize_t>(s.size()), "replace");
}

// An int argument, saturated to the long long range (scrolling clamps anyway).
static bool saturated_ll(PyObject* v, long long* out) {
    int overflow = 0;
    *out = PyLong_AsLongLongAndOverflow(v, &overflow);
    if (overflow) *out = overflow > 0 ? LLONG_MAX : LLONG_MIN;
    return !(*out == -1 && PyErr_Occurred());
}

// #730: the wheel, with on_scroll's arguments: scroll(pos, delta, mods=None).
static constexpr double kMaxWheelNotches = 10000.0;   // per axis and call: a wheel turn is a few

static PyObject* TL_scroll(PyObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"pos", "delta", "mods", NULL};
    PyObject *pos_obj, *delta_obj, *mods_obj = nullptr;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "OO|O", const_cast<char**>(kwlist),
                                     &pos_obj, &delta_obj, &mods_obj))
        return nullptr;
    float x, y;
    if (!PyPosition_FromObject(pos_obj, &x, &y, "pos")) return nullptr;
    mcrf::Vector2f delta;
    if (!mcrf::to_vector2f(delta_obj, delta, "delta")) return nullptr;
    if (std::fabs(delta.x) > kMaxWheelNotches || std::fabs(delta.y) > kMaxWheelNotches) {
        PyErr_Format(PyExc_ValueError, "delta is in wheel notches and must be within +/-%d per axis",
                     (int)kMaxWheelNotches);
        return nullptr;
    }
    unsigned mods = 0;
    if (!parse_mods(mods_obj, &mods)) return nullptr;
    auto L = layer_of(self);
    if (!L || !require_size(L) || !require_output(L)) return nullptr;
    try {
        L->encodeWheel(x, y, delta.x, delta.y, mods);
    } catch (const std::exception& e) {
        raise_from(e);
        return nullptr;
    }
    if (!flush(L)) return nullptr;
    Py_RETURN_NONE;
}

static PyObject* TL_scroll_history(PyObject* self, PyObject* arg) {
    if (!PyLong_Check(arg) || PyBool_Check(arg)) {
        PyErr_SetString(PyExc_TypeError, "scroll_history() takes an int");
        return nullptr;
    }
    long long n;
    if (!saturated_ll(arg, &n)) return nullptr;
    auto L = layer_of(self);
    if (!L || !require_size(L)) return nullptr;
    try {
        L->scrollBy(n);
    } catch (const std::exception& e) {
        raise_from(e);
        return nullptr;
    }
    Py_RETURN_NONE;
}

// ---- inherited TileLayer methods, through the terminal ---------------------------------

static PyObject* TL_at(PyObject* self, PyObject* args, PyObject* kwds) {
    auto L = layer_of(self);
    if (!L) return nullptr;
    try { L->sync(true); } catch (const std::exception& e) { raise_from(e); return nullptr; }
    return PyGridLayerAPI::TileLayer_at(reinterpret_cast<PyTileLayerObject*>(self), args, kwds);
}

static PyObject* TL_set(PyObject* self, PyObject* args) {
    PyObject *pos_obj, *value_obj;
    if (!PyArg_ParseTuple(args, "OO", &pos_obj, &value_obj)) return nullptr;
    int x, y;
    if (!PyPosition_FromObjectInt(pos_obj, &x, &y)) return nullptr;
    CellValue value;
    if (!parse_cell_value(value_obj, "set", &value)) return nullptr;
    auto L = layer_of(self);
    if (!L || !require_size(L)) return nullptr;
    if (!set_through_terminal(L, x, y, value)) return nullptr;
    Py_RETURN_NONE;
}

static PyObject* TL_fill(PyObject* self, PyObject* args) {
    PyObject* value_obj;
    if (!PyArg_ParseTuple(args, "O", &value_obj)) return nullptr;
    CellValue value;
    if (!parse_cell_value(value_obj, "fill", &value)) return nullptr;
    auto L = layer_of(self);
    if (!L || !require_size(L)) return nullptr;
    if (!fill_through_terminal(L, 0, 0, L->grid_x, L->grid_y, value)) return nullptr;
    Py_RETURN_NONE;
}

static PyObject* TL_fill_rect(PyObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"pos", "size", "index", NULL};
    PyObject *pos_obj, *size_obj, *value_obj;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "OOO", const_cast<char**>(kwlist), &pos_obj, &size_obj, &value_obj))
        return nullptr;
    int x, y, w, h;
    if (!PyPosition_FromObjectInt(pos_obj, &x, &y, "pos")) return nullptr;
    if (!PyPosition_FromObjectInt(size_obj, &w, &h, "size")) return nullptr;
    CellValue value;
    if (!parse_cell_value(value_obj, "fill_rect", &value)) return nullptr;
    auto L = layer_of(self);
    if (!L || !require_size(L)) return nullptr;
    // Clipped like TileLayer.fill_rect (64-bit far edge, clamped on both sides).
    const int x1 = std::max(0, x), y1 = std::max(0, y);
    const int x2 = static_cast<int>(std::clamp<long long>(static_cast<long long>(x) + w, 0, L->grid_x));
    const int y2 = static_cast<int>(std::clamp<long long>(static_cast<long long>(y) + h, 0, L->grid_y));
    if (!fill_through_terminal(L, x1, y1, x2, y2, value)) return nullptr;
    Py_RETURN_NONE;
}

// apply_threshold / apply_ranges: run TileLayer's own implementation, take the indices it
// wrote, put the shown tiles back, and print the changed cells through the terminal.
template <PyObject* (*Base)(PyTileLayerObject*, PyObject*, PyObject*)>
static PyObject* TL_apply(PyObject* self, PyObject* args, PyObject* kwds) {
    auto L = layer_of(self);
    if (!L || !require_size(L)) return nullptr;
    try { L->sync(true); } catch (const std::exception& e) { raise_from(e); return nullptr; }
    const std::vector<int> shown = L->tiles;
    PyObject* r = Base(reinterpret_cast<PyTileLayerObject*>(self), args, kwds);
    std::vector<int> wanted;
    wanted.swap(L->tiles);
    L->tiles = shown;
    L->markDirty();
    if (!r) return nullptr;
    if (wanted.size() != shown.size()) {
        Py_DECREF(r);
        PyErr_SetString(PyExc_RuntimeError, "TerminalLayer changed size during apply");
        return nullptr;
    }
    // Validate every index before anything is printed.
    std::vector<std::pair<int, int>> cells;
    for (size_t i = 0; i < wanted.size(); ++i) {
        if (wanted[i] == shown[i]) continue;
        uint32_t cp; int face; bool wide;
        if (!glyph_of(L, wanted[i], &cp, &face, &wide)) { Py_DECREF(r); return nullptr; }
        if (wide) {
            Py_DECREF(r);
            PyErr_Format(PyExc_ValueError,
                         "tile index %d is a wide glyph (two cells); apply_threshold/apply_ranges set cells "
                         "one by one and cannot place it (nothing was printed)", wanted[i]);
            return nullptr;
        }
        cells.emplace_back(static_cast<int>(i % L->grid_x), static_cast<int>(i / L->grid_x));
    }
    // One placement for every changed cell, applied in one go: an on_output exception afterwards
    // cannot leave it half done.
    mcrf::TerminalWriter tw;
    for (const auto& c : cells) {
        uint32_t cp; int face; bool wide;
        glyph_of(L, wanted[static_cast<size_t>(c.second) * L->grid_x + c.first], &cp, &face, &wide);
        tw.at(c.first, c.second).style(face_style(face)).codepoint(cp);
    }
    if (!cells.empty() && !submit_and_flush(L, tw.str(), true)) { Py_DECREF(r); return nullptr; }
    return r;
}

// TileLayer.apply_ranges takes no keywords; same shape as apply_threshold for TL_apply.
static PyObject* apply_ranges_kw(PyTileLayerObject* self, PyObject* args, PyObject* kwds) {
    if (kwds && PyDict_GET_SIZE(kwds) > 0) {
        PyErr_SetString(PyExc_TypeError, "apply_ranges() takes no keyword arguments");
        return nullptr;
    }
    return PyGridLayerAPI::TileLayer_apply_ranges_impl(self, args);
}

static PyObject* TL_edit(PyObject* self, PyObject* Py_UNUSED(args)) {
    auto L = layer_of(self);
    if (!L) return nullptr;
    try { L->sync(true); } catch (const std::exception& e) { raise_from(e); return nullptr; }
    return PyGridLayerAPI::TileLayer_edit(reinterpret_cast<PyTileLayerObject*>(self), nullptr);
}

static PyObject* TL_subscript(PyObject* self, PyObject* key) {
    auto L = layer_of(self);
    if (!L) return nullptr;
    try { L->sync(true); } catch (const std::exception& e) { raise_from(e); return nullptr; }
    return PyGridLayerAPI::TileLayer_subscript(reinterpret_cast<PyTileLayerObject*>(self), key);
}

static int TL_ass_subscript(PyObject* self, PyObject* key, PyObject* value) {
    if (!value) {
        PyErr_SetString(PyExc_TypeError, "cannot delete TerminalLayer cells");
        return -1;
    }
    int x, y;
    if (!PyPosition_FromObjectInt(key, &x, &y, "Layer index")) return -1;
    CellValue cell;
    if (!parse_cell_value(value, "__setitem__", &cell)) return -1;
    auto L = layer_of(self);
    if (!L || !require_size(L)) return -1;
    return set_through_terminal(L, x, y, cell) ? 0 : -1;
}

static PyMappingMethods TL_mapping = {
    .mp_length = nullptr,
    .mp_subscript = TL_subscript,
    .mp_ass_subscript = TL_ass_subscript,
};

// ---- properties ----------------------------------------------------------------------

static PyObject* TL_get_on_output(PyObject* self, void*) {
    auto L = layer_of(self);
    if (!L) return nullptr;
    return Py_NewRef(L->on_output ? L->on_output : Py_None);
}

static int TL_set_on_output(PyObject* self, PyObject* value, void*) {
    auto L = layer_of(self);
    if (!L) return -1;
    if (!value || value == Py_None) {
        Py_CLEAR(L->on_output);
        return 0;
    }
    if (!PyCallable_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "on_output must be callable or None");
        return -1;
    }
    Py_XSETREF(L->on_output, Py_NewRef(value));
    return 0;
}

static PyObject* TL_get_on_select(PyObject* self, void*) {
    auto L = layer_of(self);
    if (!L) return nullptr;
    return Py_NewRef(L->on_select ? L->on_select : Py_None);
}

static int TL_set_on_select(PyObject* self, PyObject* value, void*) {
    auto L = layer_of(self);
    if (!L) return -1;
    if (!value || value == Py_None) {
        Py_CLEAR(L->on_select);
        return 0;
    }
    if (!PyCallable_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "on_select must be callable or None");
        return -1;
    }
    Py_XSETREF(L->on_select, Py_NewRef(value));
    return 0;
}

static PyObject* TL_get_title(PyObject* self, void*) {
    auto L = layer_of(self);
    if (!L) return nullptr;
    try {
        const std::string t = L->title();
        return PyUnicode_DecodeUTF8(t.data(), static_cast<Py_ssize_t>(t.size()), "replace");
    } catch (const std::exception& e) { raise_from(e); return nullptr; }
}

static PyObject* TL_get_cursor(PyObject* self, void*) {
    auto L = layer_of(self);
    if (!L) return nullptr;
    try { L->sync(true); } catch (const std::exception& e) { raise_from(e); return nullptr; }
    if (!L->hasTerminal() || !L->cursorInViewport()) Py_RETURN_NONE;
    return Py_BuildValue("(ii)", L->cursorX(), L->cursorY());
}

static PyObject* TL_get_cursor_style(PyObject* self, void*) {
    auto L = layer_of(self);
    if (!L) return nullptr;
    try { L->sync(true); } catch (const std::exception& e) { raise_from(e); return nullptr; }
    switch (L->cursorStyle()) {
        case GHOSTTY_CURSOR_STYLE_BAR: return PyUnicode_FromString("bar");
        case GHOSTTY_CURSOR_STYLE_UNDERLINE: return PyUnicode_FromString("underline");
        case GHOSTTY_CURSOR_STYLE_BLOCK_HOLLOW: return PyUnicode_FromString("block_hollow");
        default: return PyUnicode_FromString("block");
    }
}

static PyObject* TL_get_cursor_visible(PyObject* self, void*) {
    auto L = layer_of(self);
    if (!L) return nullptr;
    try { L->sync(true); } catch (const std::exception& e) { raise_from(e); return nullptr; }
    return PyBool_FromLong(L->cursorVisible());
}

static PyObject* TL_get_alt_screen(PyObject* self, void*) {
    auto L = layer_of(self);
    if (!L) return nullptr;
    try { return PyBool_FromLong(L->altScreen()); } catch (const std::exception& e) { raise_from(e); return nullptr; }
}

static PyObject* TL_get_mouse_tracking(PyObject* self, void*) {
    auto L = layer_of(self);
    if (!L) return nullptr;
    try {
        return PyBool_FromLong(L->modeEnabled(1000, false) || L->modeEnabled(1002, false) || L->modeEnabled(1003, false));
    } catch (const std::exception& e) { raise_from(e); return nullptr; }
}

static PyObject* TL_get_alternate_scroll(PyObject* self, void*) {
    auto L = layer_of(self);
    if (!L) return nullptr;
    try { return PyBool_FromLong(L->modeEnabled(1007, false)); } catch (const std::exception& e) { raise_from(e); return nullptr; }
}

static PyObject* TL_get_show_cursor(PyObject* self, void*) {
    auto L = layer_of(self);
    if (!L) return nullptr;
    return PyBool_FromLong(L->show_cursor);
}

static int TL_set_show_cursor(PyObject* self, PyObject* value, void*) {
    auto L = layer_of(self);
    if (!L) return -1;
    if (!value) { PyErr_SetString(PyExc_TypeError, "cannot delete show_cursor"); return -1; }
    int v = PyObject_IsTrue(value);
    if (v < 0) return -1;
    if (static_cast<bool>(v) != L->show_cursor) {
        L->show_cursor = v;
        L->notifyGrid();   // the cursor is drawn over the chunks: no chunk repaints
    }
    return 0;
}

static PyObject* TL_get_ignore_colors(PyObject* self, void*) {
    auto L = layer_of(self);
    if (!L) return nullptr;
    return PyBool_FromLong(L->ignoreColors());
}

static int TL_set_ignore_colors(PyObject* self, PyObject* value, void*) {
    auto L = layer_of(self);
    if (!L) return -1;
    if (!value) { PyErr_SetString(PyExc_TypeError, "cannot delete ignore_colors"); return -1; }
    int v = PyObject_IsTrue(value);
    if (v < 0) return -1;
    L->setIgnoreColors(v != 0);
    return 0;
}

static PyObject* TL_get_scroll_on_input(PyObject* self, void*) {
    auto L = layer_of(self);
    if (!L) return nullptr;
    return PyBool_FromLong(L->scroll_on_input);
}

static int TL_set_scroll_on_input(PyObject* self, PyObject* value, void*) {
    auto L = layer_of(self);
    if (!L) return -1;
    if (!value) { PyErr_SetString(PyExc_TypeError, "cannot delete scroll_on_input"); return -1; }
    int v = PyObject_IsTrue(value);
    if (v < 0) return -1;
    L->scroll_on_input = v != 0;
    return 0;
}

static PyObject* TL_get_palette(PyObject* self, void*) {
    auto L = layer_of(self);
    if (!L || !require_size(L)) return nullptr;
    std::vector<mcrf::Color> pal;
    try { pal = L->palette(); } catch (const std::exception& e) { raise_from(e); return nullptr; }
    PyObject* list = PyList_New(static_cast<Py_ssize_t>(pal.size()));
    if (!list) return nullptr;
    for (size_t i = 0; i < pal.size(); ++i) {
        PyObject* c = PyColor(pal[i]).pyObject();
        if (!c) { Py_DECREF(list); return nullptr; }
        PyList_SET_ITEM(list, static_cast<Py_ssize_t>(i), c);
    }
    return list;
}

static int TL_set_palette(PyObject* self, PyObject* value, void*) {
    std::vector<mcrf::Color> pal;
    if (value && value != Py_None) {
        PyObject* seq = PySequence_Fast(value, "palette must be a sequence of 256 colours or None");
        if (!seq) return -1;
        const Py_ssize_t n = PySequence_Fast_GET_SIZE(seq);
        if (n != 256) {
            Py_DECREF(seq);
            PyErr_Format(PyExc_ValueError, "palette needs exactly 256 colours (got %zd)", n);
            return -1;
        }
        pal.resize(256);
        for (Py_ssize_t i = 0; i < n; ++i) {
            if (!PyColor::to_color(PySequence_Fast_GET_ITEM(seq, i), pal[static_cast<size_t>(i)])) {
                Py_DECREF(seq);
                return -1;
            }
        }
        Py_DECREF(seq);
    }
    auto L = layer_of(self);
    if (!L || !require_size(L)) return -1;
    try { L->setPalette(pal); } catch (const std::exception& e) { raise_from(e); return -1; }
    return 0;
}

static PyObject* TL_get_background(PyObject* self, void*) {
    auto L = layer_of(self);
    if (!L) return nullptr;
    if (!L->hasBackground()) Py_RETURN_NONE;
    return PyColor(L->background()).pyObject();
}

static int TL_set_background(PyObject* self, PyObject* value, void*) {
    mcrf::Color c;
    const bool set = value && value != Py_None;
    if (set && !PyColor::to_color(value, c)) return -1;
    auto L = layer_of(self);
    if (!L) return -1;
    try { L->setBackground(set ? &c : nullptr); } catch (const std::exception& e) { raise_from(e); return -1; }
    return 0;
}

static PyObject* TL_get_blink_interval(PyObject* self, void*) {
    auto L = layer_of(self);
    if (!L) return nullptr;
    if (L->blinkInterval() <= 0) Py_RETURN_NONE;
    return PyFloat_FromDouble(L->blinkInterval());
}

static int TL_set_blink_interval(PyObject* self, PyObject* value, void*) {
    double seconds = 0;
    if (value && value != Py_None) {
        if (!PyNumber_Check(value) || PyBool_Check(value)) {
            PyErr_SetString(PyExc_TypeError, "blink_interval must be a number of seconds or None");
            return -1;
        }
        seconds = PyFloat_AsDouble(value);
        if (seconds == -1.0 && PyErr_Occurred()) return -1;
        if (!(seconds > 0) || !std::isfinite(seconds) || seconds > 3600) {
            PyErr_Format(PyExc_ValueError, "blink_interval must be a positive number of seconds up to 3600, or None");
            return -1;
        }
    }
    auto L = layer_of(self);
    if (!L) return -1;
    L->setBlinkInterval(seconds);
    return 0;
}

static PyObject* TL_get_scroll_offset(PyObject* self, void*) {
    auto L = layer_of(self);
    if (!L) return nullptr;
    try { return PyLong_FromLongLong(L->scrollOffset()); } catch (const std::exception& e) { raise_from(e); return nullptr; }
}

static int TL_set_scroll_offset(PyObject* self, PyObject* value, void*) {
    if (!value || !PyLong_Check(value) || PyBool_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "scroll_offset must be an int");
        return -1;
    }
    long long n;
    if (!saturated_ll(value, &n)) return -1;
    if (n < 0) {
        PyErr_SetString(PyExc_ValueError, "scroll_offset counts rows back from the live screen and cannot be negative");
        return -1;
    }
    auto L = layer_of(self);
    if (!L || !require_size(L)) return -1;
    try { L->setScrollOffset(n); } catch (const std::exception& e) { raise_from(e); return -1; }
    return 0;
}

static PyObject* TL_get_scrollback(PyObject* self, void*) {
    auto L = layer_of(self);
    if (!L) return nullptr;
    return PyLong_FromSize_t(L->scrollback());
}

static PyObject* TL_get_scrollback_rows(PyObject* self, void*) {
    auto L = layer_of(self);
    if (!L) return nullptr;
    try { return PyLong_FromSize_t(L->scrollbackRows()); } catch (const std::exception& e) { raise_from(e); return nullptr; }
}

static PyObject* TL_get_chunk_repaints(PyObject* self, void*) {
    auto L = layer_of(self);
    if (!L) return nullptr;
    return PyLong_FromUnsignedLongLong(L->chunk_repaints);
}

static PyObject* TL_get_texture(PyObject* self, void*) {
    auto L = layer_of(self);
    if (!L) return nullptr;
    return PyTexture::pyobject_for(L->texture);
}

// RuntimeError(msg) with the pending exception as its cause.
static void raise_with_cause(const char* msg) {
    PyObject* cause = PyErr_GetRaisedException();
    PyErr_SetString(PyExc_RuntimeError, msg);
    PyObject* err = PyErr_GetRaisedException();
    if (cause) {
        PyException_SetContext(err, Py_NewRef(cause));
        PyException_SetCause(err, cause);
    }
    PyErr_SetRaisedException(err);
}

// The atlas a TerminalLayer gets when it is given none: mcrfpy.default_font at 16 px with
// Texture.from_font's default codepoints. Shared by every layer that uses it while one is
// alive (mcrf::sharedFontAtlas holds it weakly, so nothing outlives the layers); a new
// default_font gets a new atlas. Built in C++ (#730, audit A3): no Python object is made.
static bool default_atlas(std::shared_ptr<PyTexture>* out) {
    std::shared_ptr<PyFont> font = McRFPy_API::defaultFontOrRaise();
    if (!font) {
        raise_with_cause("TerminalLayer: no texture= given, and the engine's default font "
                         "(mcrfpy.default_font) is not available; pass a Texture.from_font atlas");
        return false;
    }
    try {
        *out = mcrf::sharedFontAtlas(font, 16, mcrf::AtlasCharset::FromFontDefault);
    } catch (const std::exception& e) {
        raise_from(e);
        raise_with_cause("TerminalLayer: no texture= given, and the default atlas could not be built "
                         "from mcrfpy.default_font; pass a Texture.from_font atlas");
        return false;
    }
    return true;
}

// A font texture (Texture.from_font): anything else has no codepoint <-> tile tables.
// None (or no texture at all) is the shared default atlas.
static bool font_texture(PyObject* value, std::shared_ptr<PyTexture>* out) {
    if (!value || value == Py_None) return default_atlas(out);
    if (!PyObject_TypeCheck(value, &mcrfpydef::PyTextureType)) {
        PyErr_SetString(PyExc_TypeError, "texture must be a Texture built by Texture.from_font");
        return false;
    }
    auto tex = reinterpret_cast<PyTextureObject*>(value)->data;
    if (!tex || !tex->font_atlas) {
        PyErr_SetString(PyExc_ValueError,
                        "a TerminalLayer needs a texture built by Texture.from_font (this one has no glyph tables)");
        return false;
    }
    *out = tex;
    return true;
}

static int TL_set_texture(PyObject* self, PyObject* value, void*) {
    std::shared_ptr<PyTexture> tex;
    if (!font_texture(value, &tex)) return -1;
    auto L = layer_of(self);
    if (!L) return -1;
    L->texture = tex;
    try { L->textureChanged(); } catch (const std::exception& e) { raise_from(e); return -1; }
    // Invariant: every libghostty call reachable from Python is followed by a flush. The new
    // pixel size makes the emulator answer an in-band size report (mode 2048); a Python caller
    // is here, so it gets on_output's exception (flush, not flush_from_engine).
    if (!flush(L)) return -1;
    return 0;
}

// #576: resize a detached layer. An attached layer always matches its grid, so it is refused.
static PyObject* TL_resize(PyObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"cols", "rows", NULL};
    int cols = 0, rows = 0;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "ii", const_cast<char**>(kwlist), &cols, &rows)) return nullptr;
    auto L = layer_of(self);
    if (!L) return nullptr;
    if (L->parent_grid) {
        PyErr_SetString(PyExc_RuntimeError,
                        "resize() needs a detached layer (it is attached to a Grid): detach it, resize, "
                        "then attach it to a Grid of the new size");
        return nullptr;
    }
    if (cols < 1 || rows < 1) {
        PyErr_Format(PyExc_ValueError, "resize() takes positive cols and rows (got %d, %d)", cols, rows);
        return nullptr;
    }
    if (cols > GRID_MAX || rows > GRID_MAX) {
        PyErr_Format(PyExc_ValueError, "TerminalLayer dimensions cannot exceed %d (got %dx%d)", GRID_MAX, cols, rows);
        return nullptr;
    }
    try { L->resizeTerminal(cols, rows); } catch (const std::exception& e) { raise_from(e); return nullptr; }
    // The mode-2048 size report goes to on_output now, and its exception to this caller.
    if (!flush(L)) return nullptr;
    Py_RETURN_NONE;
}

// ---- type ----------------------------------------------------------------------------

static int TL_init(PyObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"name", "z_index", "texture", "grid_size", "grid", "scrollback",
                                   "on_output", NULL};
    const char* name_str = nullptr;
    int z_index = -1;
    PyObject *texture_obj = nullptr, *grid_size_obj = nullptr, *grid_obj = nullptr, *on_output = nullptr;
    long long scrollback = 1000;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|ziOOOLO", const_cast<char**>(kwlist), &name_str, &z_index,
                                     &texture_obj, &grid_size_obj, &grid_obj, &scrollback, &on_output))
        return -1;
    if (grid_obj && grid_obj != Py_None && !PyObject_TypeCheck(grid_obj, &mcrfpydef::PyGridDataType) &&
        !PyObject_TypeCheck(grid_obj, &mcrfpydef::PyUIGridViewType)) {
        PyErr_SetString(PyExc_TypeError, "grid must be a mcrfpy.Grid instance");
        return -1;
    }
    std::shared_ptr<PyTexture> tex;
    if (!font_texture(texture_obj, &tex)) return -1;
    int cols = 0, rows = 0;
    if (grid_size_obj && grid_size_obj != Py_None) {
        if (!PyPosition_FromObjectInt(grid_size_obj, &cols, &rows, "grid_size")) return -1;
        if (cols < 0 || rows < 0) {
            PyErr_SetString(PyExc_ValueError, "TerminalLayer dimensions cannot be negative (0 means size from the grid)");
            return -1;
        }
        if (cols > GRID_MAX || rows > GRID_MAX) {
            PyErr_Format(PyExc_ValueError, "TerminalLayer dimensions cannot exceed %d (got %dx%d)", GRID_MAX, cols, rows);
            return -1;
        }
    }
    if (scrollback < 0) {
        PyErr_SetString(PyExc_ValueError, "scrollback must be 0 or more lines");
        return -1;
    }
    if (on_output && on_output != Py_None && !PyCallable_Check(on_output)) {
        PyErr_SetString(PyExc_TypeError, "on_output must be callable or None");
        return -1;
    }

    auto* o = reinterpret_cast<PyTileLayerObject*>(self);
    std::shared_ptr<TerminalLayer> layer;
    try {
        layer = std::make_shared<TerminalLayer>(z_index, cols, rows, tex, static_cast<size_t>(scrollback));
    } catch (const std::exception& e) {
        raise_from(e);
        return -1;
    }
    if (name_str) layer->name = name_str;
    if (on_output && on_output != Py_None) layer->on_output = Py_NewRef(on_output);
    // #430: a re-run __init__ replaces the layer; the old one must no longer resolve here.
    if (o->data && o->data->serial_number != 0) mcrf::unregister_wrapper(o->data->serial_number);
    if (o->data) o->data->syncIdentityPin(false);   // #651: nor be pinned to it
    o->data = layer;
    o->grid.reset();
    if (mcrf::register_wrapper(o->data->serial_number, self) < 0) return -1;
    if (grid_obj && grid_obj != Py_None) {
        PyObject* r = PyObject_CallMethod(grid_obj, "add_layer", "O", self);
        if (!r) return -1;
        Py_DECREF(r);
    }
    return 0;
}

static PyObject* TL_repr(PyObject* self) {
    auto* o = reinterpret_cast<PyTileLayerObject*>(self);
    auto L = std::dynamic_pointer_cast<TerminalLayer>(o->data);
    std::ostringstream ss;
    if (!L) {
        ss << "<TerminalLayer (invalid)>";
    } else {
        ss << "<TerminalLayer";
        if (!L->name.empty()) ss << " '" << L->name << "'";
        ss << " z_index=" << L->z_index << " size=(" << L->grid_x << "x" << L->grid_y << ")"
           << " visible=" << (L->visible ? "True" : "False") << ">";
    }
    return PyUnicode_FromString(ss.str().c_str());
}

static void TL_dealloc(PyObject* self) {
    PyObject_GC_UnTrack(self);
    auto* o = reinterpret_cast<PyTileLayerObject*>(self);
    if (o->weakreflist) PyObject_ClearWeakRefs(self);
    using LayerPtr = std::shared_ptr<TileLayer>;
    using GridPtr = std::weak_ptr<GridData>;
    o->data.~LayerPtr();
    o->grid.~GridPtr();
    Py_TYPE(self)->tp_free(self);
}

// The layer owns on_output and on_select. They are reported only while every owner of the
// layer keeps this wrapper alive (#441): the wrapper itself, and the grid that holds the layer,
// which pins the wrapper (#651, GridLayer::identity_pin; GridData::traverseOwned reports the
// pin). Anything else holding the layer (an edit() view, a transient copy) makes the wrapper
// report nothing: a grid that keeps calling the callback after the wrapper dies must find it.
static long TL_keepers(PyObject* self, const PyTileLayerObject* o) {
    return o->data->identity_pin.holds(self) ? 1 : 0;
}

static int TL_traverse(PyObject* self, visitproc visit, void* arg) {
    auto* o = reinterpret_cast<PyTileLayerObject*>(self);
    if (!o->data || !mcrf::owns_exclusively(o->data.use_count(), TL_keepers(self, o))) return 0;
    auto* L = dynamic_cast<TerminalLayer*>(o->data.get());
    if (L) {
        Py_VISIT(L->on_output);
        Py_VISIT(L->on_select);
    }
    return 0;
}

static int TL_clear_refs(PyObject* self) {
    auto* o = reinterpret_cast<PyTileLayerObject*>(self);
    if (!o->data || !mcrf::owns_exclusively(o->data.use_count(), TL_keepers(self, o))) return 0;
    auto* L = dynamic_cast<TerminalLayer*>(o->data.get());
    if (L) {
        Py_CLEAR(L->on_output);
        Py_CLEAR(L->on_select);
    }
    return 0;
}

static PyObject* TL_new(PyTypeObject* type, PyObject*, PyObject*) {
    auto* self = reinterpret_cast<PyTileLayerObject*>(type->tp_alloc(type, 0));
    if (!self) return nullptr;
    new (&self->data) std::shared_ptr<TileLayer>();
    new (&self->grid) std::weak_ptr<GridData>();
    return reinterpret_cast<PyObject*>(self);
}

static PyMethodDef TL_methods[] = {
    {"write", (PyCFunction)TL_write, METH_O,
     MCRF_METHOD(TerminalLayer, write,
         MCRF_SIG("(data: bytes | str)", "None"),
         MCRF_DESC("Feed program output to the terminal: bytes (or any bytes-like object), or a str sent as UTF-8. "
                   "Replies to queries in it (cursor position, device attributes, size queries CSI 14t/16t/18t/19t and mode 2048, ...) go to on_output before this returns. "
                   "Size queries report the grid size in cells and the texture's sprite size as the cell size in pixels; a layer with no texture does not answer them."),
         MCRF_ARGS_START
         MCRF_ARG("data", "Bytes from the program")
         MCRF_RAISES("RuntimeError", "The layer has no size yet (no grid_size= and not attached to a Grid)")
         MCRF_NOTE("An exception raised by on_output propagates out of write(). Delivery is at most once: the bytes handed to a callback that raises are not delivered again. on_output may call write() itself: its replies are delivered after the callback returns, in order.")
         MCRF_LINK("docs/terminal.md", "TerminalLayer guide")
     )},
    {"key", (PyCFunction)TL_key, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(TerminalLayer, key,
         MCRF_SIG("(key: Key, state: InputState = InputState.PRESSED, mods=None)", "None"),
         MCRF_DESC("Encode a key event for the modes the program has set (application cursor keys, the Kitty keyboard protocol, ...) and send it through on_output. "
                   "Keys that type a character (letters, digits, punctuation, space) are sent only as Ctrl/Alt/Super combinations, or for every event when the program asked the Kitty protocol to report all keys; otherwise their text comes through text(), from on_text. "
                   "scene.on_key = term.key with scene.on_text = term.text is the complete wiring: the text of a keystroke key() sent is not sent again, and Ctrl+Alt typing another character (AltGr) is sent as that text. "
                   "So is grid.on_key = term.key with grid.on_text = term.text and grid.focus(), through the keyboard focus. Use one wiring, not both: key() returns None, so as scene.on_key it consumes nothing and the focused grid would send every key again."),
         MCRF_ARGS_START
         MCRF_ARG("key", "A Key, as on_key receives it. Key.UNKNOWN (a dead key, a key the backend cannot name) sends nothing")
         MCRF_ARG("state", "PRESSED, REPEATED or RELEASED (a release sends nothing unless the program asked for release events)")
         MCRF_ARG("mods", "None for the modifiers of the key event being handled (mcrfpy.keyboard), a str like 'ctrl+shift', or an iterable of 'shift', 'ctrl', 'alt', 'super'")
         MCRF_RAISES("RuntimeError", "on_output is None (checked first, whatever the event)")
         MCRF_RAISES("ValueError", "A modifier name is unknown")
         MCRF_NOTE("The encoded bytes go to on_output. Called from on_key with mods=None, a character key with Alt held (or with the Kitty protocol reporting all keys) is sent once its text arrives, so it can carry that text (Alt+Shift+1 is ESC !): at the keystroke's text, its next key event, or the end of the frame's input.")
         MCRF_LINK("docs/terminal.md", "TerminalLayer guide")
     )},
    {"text", (PyCFunction)TL_text, METH_O,
     MCRF_METHOD(TerminalLayer, text,
         MCRF_SIG("(text: str)", "None"),
         MCRF_DESC("Send typed text (what on_text receives) to the program through on_output, encoded for its keyboard mode. Called from on_text (the scene's or a focused drawable's), the text of a keystroke key() has already sent is dropped; text from any other source is always sent. Returns None, so it never consumes the text."),
         MCRF_ARGS_START
         MCRF_ARG("text", "Printable text")
         MCRF_RAISES("RuntimeError", "on_output is None (checked first, whatever the event)")
         MCRF_RAISES("ValueError", "text contains a control character (send keys with key())")
     )},
    {"mouse", (PyCFunction)TL_mouse, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(TerminalLayer, mouse,
         MCRF_SIG("(pos, button: MouseButton = None, state: InputState = None, mods=None)", "None"),
         MCRF_DESC("Report a mouse event to the program, if it turned mouse reporting on, in the format it chose (X10, UTF-8 1005, SGR 1006, URxvt 1015, SGR-pixels 1016). Sent through on_output; nothing is sent while reporting is off, and a button press is swallowed (not sent, no snap) while the view is scrolled back and scroll_on_input is True. A position outside the layer reports the nearest edge cell. "
                   "A left-button drag selects text instead (never sent, never swallowed, no snap) when reporting is off, or with Shift held when it is on; see 'Selection' in the class docstring."),
         MCRF_ARGS_START
         MCRF_ARG("pos", "Cell position (x, y); fractions address pixels within the cell; clamped to the layer")
         MCRF_ARG("button", "The button, or None. With state None: the button held during the motion (a drag), or None for plain motion, which reports the button the layer last saw pressed and not yet released, if any. The wheel is scroll()")
         MCRF_ARG("state", "PRESSED or RELEASED for a press or release, which needs a button; None for motion")
         MCRF_ARG("mods", "As for key()")
         MCRF_RAISES("RuntimeError", "on_output is None (checked after the arguments, whatever the event)")
         MCRF_RAISES("ValueError", "pos is not finite (NaN or infinite), state is REPEATED, or state is PRESSED or RELEASED with button None")
         MCRF_NOTE("Motion is reported only in the modes that report it: 1002 while a button is held, 1003 always; 1000 and X10 (9) report presses and releases only. A release outside the layer is seen when the caller delivers it: wired to a Grid's on_click and on_move, the mouse capture (#590, mcrfpy.mouse.capture) delivers the release and the motion wherever they are made, and a position outside the layer reports the nearest edge cell. A selection drag whose release never reaches mouse() ends at the drag's last position at the next left press; any other button stays held.")
         MCRF_LINK("docs/terminal.md", "TerminalLayer guide")
     )},
    {"paste", (PyCFunction)TL_paste, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(TerminalLayer, paste,
         MCRF_SIG("(text: str, allow_unsafe: bool = False)", "None"),
         MCRF_DESC("Paste text into the program through on_output: bracketed if the program turned bracketed paste on, with line breaks sent as Enter otherwise."),
         MCRF_ARGS_START
         MCRF_ARG("text", "The text to paste")
         MCRF_ARG("allow_unsafe", "Send text that could run commands (see Raises)")
         MCRF_RAISES("RuntimeError", "on_output is None (checked first, whatever the event)")
         MCRF_RAISES("ValueError", "The text could run commands (a line break while bracketed paste is off, or a bracketed-paste end sequence) and allow_unsafe is False; nothing is sent")
         MCRF_NOTE("To paste the clipboard (#592): term.paste(mcrfpy.clipboard.get()), for example from a Ctrl+Shift+V handler in on_key.")
     )},
    {"focus", (PyCFunction)TL_focus, METH_O,
     MCRF_METHOD(TerminalLayer, focus,
         MCRF_SIG("(gained: bool)", "None"),
         MCRF_DESC("Report focus gained or lost to the program through on_output, if it turned focus reporting on (mode 1004); otherwise nothing is sent."),
         MCRF_ARGS_START
         MCRF_ARG("gained", "True when the terminal gained focus")
         MCRF_RAISES("RuntimeError", "on_output is None (checked first, whatever the event)")
         MCRF_NOTE("To follow the window's focus (#591): window.on_focus = lambda: term.focus(True) and window.on_unfocus = lambda: term.focus(False).")
     )},
    {"move", (PyCFunction)TL_move, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(TerminalLayer, move,
         MCRF_SIG("(pos)", "None"),
         MCRF_DESC("Move the cursor to a cell, as a terminal control sequence (CUP) written to the terminal."),
         MCRF_ARGS_START
         MCRF_ARG("pos", "Cell (x, y) as a tuple or Vector, or move(x, y)")
         MCRF_RAISES("IndexError", "The cell is outside the layer")
     )},
    {"print", (PyCFunction)TL_print, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(TerminalLayer, print,
         MCRF_SIG("(text: str, pos=None, fg=None, bg=None, bold=False, italic=False, underline=False, blink=False, inverse=False, strike=False, faint=False)", "None"),
         MCRF_DESC("Draw text from game code, as terminal control sequences written to the terminal: at the cursor (which moves past it; the terminal wraps and scrolls as usual), or at pos with the cursor saved and restored around it. Attributes apply to this text only."),
         MCRF_ARGS_START
         MCRF_ARG("text", "Printable text, newlines and tabs. Zero-width codepoints (combining marks, ZWJ, ...) combine with the character before them and take no column; one with nothing before it raises. At the cursor a newline continues at column 0 of the next line")
         MCRF_ARG("pos", "Cell (x, y) to print at, leaving the cursor where it was; None prints at the cursor. Placed text never wraps or scrolls: each line is clipped at the right edge, a newline continues at pos's column on the next row, lines below the bottom row are dropped, a combining mark after a glyph in the last column is dropped, and a tab is spaces to the next multiple of 8 columns counted from pos's column (at the cursor a tab is HT, so the program's tab stops apply)")
         MCRF_ARG("fg", "Foreground: a Color, (r, g, b) tuple or colour name (truecolor), or a palette index 0-255; None for the default")
         MCRF_ARG("bg", "Background, as fg")
         MCRF_ARG("bold", "Bold (the atlas's bold face, else drawn twice)")
         MCRF_ARG("italic", "Italic (the atlas's italic face, else sheared)")
         MCRF_ARG("underline", "Underlined")
         MCRF_ARG("blink", "Blinking (see blink_interval)")
         MCRF_ARG("inverse", "Foreground and background swapped")
         MCRF_ARG("strike", "Struck through")
         MCRF_ARG("faint", "Foreground at half brightness")
         MCRF_RAISES("ValueError", "text holds a control character other than newline and tab (send raw sequences with write()), a colour has alpha below 255, or a palette index is outside 0-255")
         MCRF_RAISES("IndexError", "pos is outside the layer")
     )},
    {"clear", (PyCFunction)TL_clear, METH_NOARGS,
     MCRF_METHOD(TerminalLayer, clear,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Reset attributes, erase the screen to the default background and move the cursor home, as terminal control sequences.")
     )},
    {"clear_line", (PyCFunction)TL_clear_line, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(TerminalLayer, clear_line,
         MCRF_SIG("(y: int = None)", "None"),
         MCRF_DESC("Erase a whole line to the default background, as terminal control sequences; the cursor and attributes are left as they were."),
         MCRF_ARGS_START
         MCRF_ARG("y", "The line to erase; None for the cursor's line")
         MCRF_RAISES("IndexError", "y is outside the layer")
     )},
    {"screen_text", (PyCFunction)TL_screen_text, METH_NOARGS,
     MCRF_METHOD(TerminalLayer, screen_text,
         MCRF_SIG("()", "str"),
         MCRF_DESC("The text on screen (the viewport, so scrolled-back history when scroll_offset > 0): one line per row joined by newlines, trailing blanks removed, a wide character once."),
         MCRF_RETURNS("str")
     )},
    {"selected_text", (PyCFunction)TL_selected_text, METH_NOARGS,
     MCRF_METHOD(TerminalLayer, selected_text,
         MCRF_SIG("()", "str | None"),
         MCRF_DESC("The text of the mouse selection, as ghostty copies it: a soft-wrapped line comes out as one line, rows end in newlines, trailing blanks of each row and blank rows at the end are removed, a wide character comes out once. Read from the cells now: if the program has rewritten selected cells, this is what they hold."),
         MCRF_RETURNS("The text; '' for a selection of blank cells; None when nothing is selected")
         MCRF_NOTE("What selects, and what clears a selection: see 'Selection' in the TerminalLayer class docstring.")
     )},
    {"clear_selection", (PyCFunction)TL_clear_selection, METH_NOARGS,
     MCRF_METHOD(TerminalLayer, clear_selection,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Remove the mouse selection and its highlight (for example after copying it). Nothing happens when there is none.")
     )},
    {"scroll", (PyCFunction)TL_scroll, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(TerminalLayer, scroll,
         MCRF_SIG("(pos, delta, mods=None)", "None"),
         MCRF_DESC("Report a mouse wheel turn to the program, if it turned mouse reporting on: one wheel press (buttons 4-7: up, down, left, right) per whole notch of delta, sent through on_output. Fractions of a notch are kept per axis and added to the next turn. The arguments are on_scroll's, with pos in cells: a Grid's on_scroll converts its pixel position and forwards. Nothing is sent while reporting is off; the wheel is never swallowed (#573) and never selects. To scroll the history instead, use scroll_history()."),
         MCRF_ARGS_START
         MCRF_ARG("pos", "Cell position (x, y), as for mouse(); clamped to the layer")
         MCRF_ARG("delta", "The turn in notches, a Vector or (x, y): +y up, +x right, as on_scroll receives it")
         MCRF_ARG("mods", "As for key()")
         MCRF_RAISES("RuntimeError", "on_output is None")
         MCRF_RAISES("ValueError", "pos or delta is not finite, or delta is beyond +/-10000 notches on an axis")
         MCRF_LINK("docs/terminal.md", "TerminalLayer guide")
     )},
    {"scroll_history", (PyCFunction)TL_scroll_history, METH_O,
     MCRF_METHOD(TerminalLayer, scroll_history,
         MCRF_SIG("(rows: int)", "None"),
         MCRF_DESC("Scroll the viewport through the scrollback: positive rows go back into history, negative toward the live screen. Clamped at both ends."),
         MCRF_ARGS_START
         MCRF_ARG("rows", "Rows to scroll")
         MCRF_NOTE("While scrolled back, new output leaves the viewport where it is; scroll_offset = 0 returns to the live screen.")
         MCRF_NOTE("On the alternate screen (alt_screen) there is no history and this does nothing; it does not raise.")
     )},
    {"resize", (PyCFunction)TL_resize, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(TerminalLayer, resize,
         MCRF_SIG("(cols: int, rows: int)", "None"),
         MCRF_DESC("Resize a detached layer. The terminal reflows: the screen and the scrollback are kept (lines rewrap to the new width). A scrolled-back viewport keeps the line at its top, and scroll_offset changes to match. A layer with no size yet gets one, as with grid_size=."),
         MCRF_ARGS_START
         MCRF_ARG("cols", "Columns, 1 to 8192")
         MCRF_ARG("rows", "Rows, 1 to 8192")
         MCRF_RAISES("RuntimeError", "The layer is attached to a Grid: detach it, resize, then attach it to a Grid of the new size")
         MCRF_RAISES("ValueError", "cols or rows is not positive, or above 8192")
         MCRF_NOTE("A program that enabled the in-band size report (mode 2048) is sent the new size through on_output before this returns; an exception from on_output propagates.")
         MCRF_LINK("docs/terminal.md", "TerminalLayer guide")
     )},
    {"at", (PyCFunction)TL_at, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(TerminalLayer, at,
         MCRF_SIG("(pos)", "int"),
         MCRF_DESC("The tile index a cell shows (the glyph's tile in its face; the right half of a wide glyph is index + 1; -1 for a cell with no text)."),
         MCRF_ARGS_START
         MCRF_ARG("pos", "Cell as (x, y) tuple, list, or Vector; or pass x and y separately")
         MCRF_RETURNS("Tile index, or -1")
         MCRF_RAISES("IndexError", "If coordinates are out of bounds")
     )},
    {"set", (PyCFunction)TL_set, METH_VARARGS,
     MCRF_METHOD(TerminalLayer, set,
         MCRF_SIG("(pos, index: int | str)", "None"),
         MCRF_DESC("Write one character at a cell, through the terminal (cursor and attributes are left as they were), so it stays until the program overwrites it. A one-character str writes that character exactly as print(ch, pos=pos) does: screen_text() returns it, and it draws the box tile while the atlas lacks it. A tile index writes its glyph's character, in its face (a bold or italic tile prints in that style)."),
         MCRF_ARGS_START
         MCRF_ARG("pos", "Cell as (x, y) tuple, list, or Vector")
         MCRF_ARG("index", "A one-character str, or a glyph tile of the layer's texture")
         MCRF_RAISES("TypeError", "index is neither an int nor a str")
         MCRF_RAISES("ValueError", "A str is not one character (use print() for text); the index has no character (-1, the box tile 0, the white tile 1, a right half, past the atlas); the character has zero width (a combining mark cannot occupy a cell) or is a control; or it is wide and pos is the last column")
         MCRF_RAISES("IndexError", "If coordinates are out of bounds")
     )},
    {"fill", (PyCFunction)TL_fill, METH_VARARGS,
     MCRF_METHOD(TerminalLayer, fill,
         MCRF_SIG("(index: int | str)", "None"),
         MCRF_DESC("Write one character in every cell, through the terminal, as fill_rect over the whole layer."),
         MCRF_ARGS_START
         MCRF_ARG("index", "A one-character str, or a glyph tile of the layer's texture (as for set())")
         MCRF_RAISES("ValueError", "As for set()")
     )},
    {"fill_rect", (PyCFunction)TL_fill_rect, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(TerminalLayer, fill_rect,
         MCRF_SIG("(pos: tuple, size: tuple, index: int | str)", "None"),
         MCRF_DESC("Write one character over a rectangle (clipped to the layer), through the terminal: one cursor move and a repeated character (REP) per row, with cursor, attributes and autowrap saved and restored. A wide character fills the rectangle in pairs of cells; an odd last column is left blank."),
         MCRF_ARGS_START
         MCRF_ARG("pos", "Top-left corner: (x, y) tuple, list or Vector")
         MCRF_ARG("size", "Dimensions: (width, height) tuple, list or Vector")
         MCRF_ARG("index", "A one-character str, or a glyph tile of the layer's texture (as for set())")
         MCRF_RAISES("ValueError", "As for set()")
     )},
    {"apply_threshold", (PyCFunction)TL_apply<PyGridLayerAPI::TileLayer_apply_threshold_impl>, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(TerminalLayer, apply_threshold,
         MCRF_SIG("(source: HeightMap, range: tuple, tile: int)", "TerminalLayer"),
         MCRF_DESC("As TileLayer.apply_threshold, with every changed cell printed through the terminal."),
         MCRF_ARGS_START
         MCRF_ARG("source", "Source heightmap (must match layer dimensions)")
         MCRF_ARG("range", "Value range as (min, max) inclusive")
         MCRF_ARG("tile", "A glyph tile of the layer's texture")
         MCRF_RETURNS("self for method chaining")
         MCRF_RAISES("ValueError", "The tile has no codepoint, has zero width, or is a wide glyph (cells are set one by one); nothing is printed")
     )},
    {"apply_ranges", (PyCFunction)TL_apply<apply_ranges_kw>, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(TerminalLayer, apply_ranges,
         MCRF_SIG("(source: HeightMap, ranges: list)", "TerminalLayer"),
         MCRF_DESC("As TileLayer.apply_ranges, with every changed cell printed through the terminal."),
         MCRF_ARGS_START
         MCRF_ARG("source", "Source heightmap (must match layer dimensions)")
         MCRF_ARG("ranges", "List of ((min, max), tile_index) tuples")
         MCRF_RETURNS("self for method chaining")
         MCRF_RAISES("ValueError", "A tile has no codepoint, has zero width, or is a wide glyph; nothing is printed")
     )},
    {"edit", (PyCFunction)TL_edit, METH_NOARGS,
     MCRF_METHOD(TerminalLayer, edit,
         MCRF_SIG("()", "context manager"),
         MCRF_DESC("Context manager yielding a READ-ONLY (height, width) int32 view of the tile indices on screen. The terminal owns the cells: write through write(), print() or set()."),
         MCRF_NOTE("Writing through the view fails: TypeError from a memoryview (cannot modify read-only memory), BufferError from a consumer that asks for a writable buffer (e.g. numpy with write access).")
     )},
    {NULL}
};

static PyGetSetDef TL_getsetters[] = {
    {"on_output", TL_get_on_output, TL_set_on_output,
     MCRF_PROPERTY(on_output, "Where the terminal's bytes for the program go (Callable | None): called with one bytes argument for the replies to queries during write, and for the input encoded by key, text, mouse, paste and focus. With None, replies to write() are dropped (a write-only display is fine) and key, text, mouse, paste and focus raise RuntimeError."), NULL},
    {"on_select", TL_get_on_select, TL_set_on_select,
     MCRF_PROPERTY(on_select, "What to call when a mouse selection completes (Callable | None): called with the selected text, a str (as selected_text() returns it), on the left-button release that ends a drag which selected something (or, when that release never reached mouse(), #590, on the left press that ends the drag in its place). Default None. A click without a drag selects nothing and calls nothing. It runs inside the mouse() call that delivered the release, and an exception from it propagates out of that call (the selection stays). To copy each selection to the clipboard, set on_select = mcrfpy.clipboard.set (#592). Selecting goes through mouse(), which raises while on_output is None."), NULL},
    {"texture", TL_get_texture, TL_set_texture,
     MCRF_PROPERTY(texture, "The font atlas the cells are drawn from (Texture). Must be built by Texture.from_font; a new one re-maps every cell. None assigns the shared default atlas (mcrfpy.default_font at 16 px); if the engine font cannot be loaded, that raises RuntimeError with the OSError naming the font path as its cause."), NULL},
    {"title", TL_get_title, NULL,
     MCRF_PROPERTY(title, "The window title the program set with OSC 0/2 (str, read-only). The emulator keeps at most 1024 bytes of it; an OSC sequence of about 4 KB or more, or a title that is not valid UTF-8, is ignored and the previous title stays."), NULL},
    {"cursor", TL_get_cursor, NULL,
     MCRF_PROPERTY(cursor, "The cursor's cell (x, y), or None while the cursor is scrolled out of view (tuple | None, read-only). Still a position while the program hides the cursor (cursor_visible False)."), NULL},
    {"cursor_style", TL_get_cursor_style, NULL,
     MCRF_PROPERTY(cursor_style, "The cursor shape the program asked for: 'block', 'bar', 'underline' or 'block_hollow' (str, read-only)."), NULL},
    {"cursor_visible", TL_get_cursor_visible, NULL,
     MCRF_PROPERTY(cursor_visible, "Whether the program shows the cursor, set with DECTCEM (bool, read-only)."), NULL},
    {"alt_screen", TL_get_alt_screen, NULL,
     MCRF_PROPERTY(alt_screen, "Whether the program is on the alternate screen (modes 47/1047/1049) (bool, read-only). The alternate screen has no history: scroll_history() does nothing there."), NULL},
    {"mouse_tracking", TL_get_mouse_tracking, NULL,
     MCRF_PROPERTY(mouse_tracking, "Whether the program asked for mouse events with mode 1000, 1002 or 1003 (bool, read-only). If so, forward the wheel with mouse(). X10 (mode 9) is deliberately excluded, because ghostty does not report the wheel in X10."), NULL},
    {"alternate_scroll", TL_get_alternate_scroll, NULL,
     MCRF_PROPERTY(alternate_scroll, "Whether alternate scroll, mode 1007, is on (bool, read-only). It is True by default (ghostty's default) until the program turns it off: on the alternate screen the wheel should then send Up/Down keys."), NULL},
    {"ignore_colors", TL_get_ignore_colors, TL_set_ignore_colors,
     MCRF_PROPERTY(ignore_colors, "Draw every cell in the default colours (bool). Default False. The cells keep their own colours (SGR, palette and truecolour), so setting it back to False restores them, output written meanwhile included. Attributes still apply: inverse and the selection swap the default colours, faint dims the default foreground."), NULL},
    {"show_cursor", TL_get_show_cursor, TL_set_show_cursor,
     MCRF_PROPERTY(show_cursor, "Whether the layer draws the cursor at all (bool). Default True."), NULL},
    {"palette", TL_get_palette, TL_set_palette,
     MCRF_PROPERTY(palette, "The 256-colour palette in use, OSC 4 changes included (list, of 256 Color). Setting a sequence of 256 colours replaces the default palette; None restores the built-in one."), NULL},
    {"background", TL_get_background, TL_set_background,
     MCRF_PROPERTY(background, "The terminal's default background (Color | None). None (default): cells with the default background draw nothing, so what is under the layer shows; a background query (OSC 11) is then answered with the emulator's nominal black. A Color is drawn for them and is what OSC 11 reports. Explicit SGR backgrounds always draw. OSC 10 and 12 report the default foreground."), NULL},
    {"blink_interval", TL_get_blink_interval, TL_set_blink_interval,
     MCRF_PROPERTY(blink_interval, "Seconds per blink phase on the engine clock (float | None). None draws blinking cells and a blinking cursor steady. Default 0.5. Costs nothing while nothing blinks."), NULL},
    {"scroll_offset", TL_get_scroll_offset, TL_set_scroll_offset,
     MCRF_PROPERTY(scroll_offset, "Rows the viewport is scrolled back into history (int); 0 is the live screen. An attached layer is never resized (its size is its Grid's); resize() on a detached layer keeps the line at the top of a scrolled-back view and adjusts this to match."), NULL},
    {"scroll_on_input", TL_get_scroll_on_input, TL_set_scroll_on_input,
     MCRF_PROPERTY(scroll_on_input, "Whether input returns a scrolled-back viewport to the live screen (bool). Default True. Only input that sends bytes to the program snaps (sets scroll_offset to 0): a key press or repeat that encodes bytes (a modifier alone sends none), text(), and an accepted paste(). A mouse button press while the program has mouse reporting on and the view is scrolled back is swallowed: nothing is sent and the view does not snap (its release and motion are swallowed with it). Releases, motion, focus(), wheel steps and the layer's own writes (print(), move(), clear(), set(), fill(), ...) do not snap, nor do scroll_history() and the scroll_offset setter. With scroll_on_input False nothing snaps and nothing is swallowed."), NULL},
    {"scrollback", TL_get_scrollback, NULL,
     MCRF_PROPERTY(scrollback, "Lines of history asked for at construction (int, read-only). Approximate: history is trimmed a memory page at a time, and a page is about 570 rows at 80 columns (more when narrower). The layer holds at most scrollback rows or one page, whichever is larger, and up to one page fewer just after a trim: the default 1000 holds between about 430 and 1000 rows at 80 columns. Ask for more than you need; 0 keeps none. Very large values are bounded only by memory."), NULL},
    {"scrollback_rows", TL_get_scrollback_rows, NULL,
     MCRF_PROPERTY(scrollback_rows, "Rows of history currently held (int, read-only)."), NULL},
    {"chunk_repaints", TL_get_chunk_repaints, NULL,
     MCRF_PROPERTY(chunk_repaints, "Chunk textures this layer has repainted since it was made (int, read-only); for checking that output repaints only what changed."), NULL},
    {NULL}
};

namespace TerminalLayerAPI {
PyObject* py_set(PyObject* self, PyObject* args) { return TL_set(self, args); }
PyObject* py_fill(PyObject* self, PyObject* args) { return TL_fill(self, args); }
PyObject* py_fill_rect(PyObject* self, PyObject* args, PyObject* kwds) { return TL_fill_rect(self, args, kwds); }
int py_ass_subscript(PyObject* self, PyObject* key, PyObject* value) { return TL_ass_subscript(self, key, value); }
PyObject* py_apply_threshold(PyObject* self, PyObject* args, PyObject* kwds) {
    return TL_apply<PyGridLayerAPI::TileLayer_apply_threshold_impl>(self, args, kwds);
}
PyObject* py_apply_ranges(PyObject* self, PyObject* args) { return TL_apply<apply_ranges_kw>(self, args, nullptr); }
int py_set_texture(PyObject* self, PyObject* value) { return TL_set_texture(self, value, nullptr); }
}  // namespace TerminalLayerAPI

PyTypeObject mcrfpydef::PyTerminalLayerType = {
    .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
    .tp_name = "mcrfpy.TerminalLayer",
    .tp_basicsize = sizeof(PyTileLayerObject),
    .tp_itemsize = 0,
    .tp_dealloc = TL_dealloc,
    .tp_repr = TL_repr,
    .tp_as_mapping = &TL_mapping,
    .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_HAVE_GC,
    .tp_doc = PyDoc_STR(
        "TerminalLayer(name=None, z_index=-1, texture=None, grid_size=None, grid=None, scrollback=1000, on_output=None)\n\n"
        "EXPERIMENTAL (not part of the 1.0 freeze). A TileLayer whose cells are a terminal screen,\n"
        "emulated by libghostty-vt: bytes in through write(), cells out, bytes for the program\n"
        "through on_output. The layer does no I/O: run a program by connecting a PTY (in Python)\n"
        "to write() and on_output.\n\n"
        "Every change to the cells is terminal input. The curses-style helpers (move, print,\n"
        "clear, clear_line) write control sequences; the inherited set, fill, fill_rect, layer[x, y] = i\n"
        "and apply_* print the tile's glyph through the terminal; edit() is read-only.\n\n"
        "Size: set by grid_size= at construction, or by the first Grid a 0x0 layer is attached to.\n"
        "An attached layer is never resized: its size is its Grid's, and attaching it to a Grid of\n"
        "another size raises ValueError. To change it, detach the layer, resize(cols, rows), attach.\n\n"
        "Args:\n"
        "    name (str): Layer name for Grid.layer(name) lookup. Default: None\n"
        "    z_index (int): Render order relative to entities. Default: -1\n"
        "    texture (Texture): A font atlas from Texture.from_font; its cell is the terminal's. Default: None,\n"
        "        a shared atlas of mcrfpy.default_font at 16 px with from_font's default codepoints.\n"
        "    grid_size (tuple): (columns, rows). None or (0, 0): the size of the Grid it is attached to.\n"
        "    grid (Grid): Attach to this Grid at construction. Default: None\n"
        "    scrollback (int): Lines of history to keep (approximate, see scrollback). Default: 1000\n"
        "    on_output (callable): Receives the bytes for the program. Default: None (replies dropped; input methods raise RuntimeError)\n\n"
        "Drawing: one vertex array per chunk from the one atlas (backgrounds, glyphs, lines). Inverse swaps\n"
        "colours, faint halves the foreground, bold/italic use the atlas's faces or are faked (drawn twice /\n"
        "sheared), underline (single, double, curly, dotted, dashed; in the SGR 58 colour if set) / strike /\n"
        "overline are quads at the font's metrics, blink\n"
        "follows blink_interval on the engine clock. The cursor is drawn over the cached chunks.\n"
        "Glyph coverage: code page 437 is the baseline, meaning the engine rasterises those characters\n"
        "correctly when the font has them; glyphs beyond it are extras. The engine font\n"
        "(mcrfpy.default_font) has all of code page 437, none clipped: pass codepoints=Texture.cp437()\n"
        "to from_font for an atlas of it. With another font, test the characters your program uses\n"
        "(Texture.missing / clipped) and ship a prebuilt texture if it does not convert cleanly;\n"
        "a codepoint the atlas lacks draws the box tile.\n"
        "Default-background cells are transparent unless background is set. Reverse video (DECSCNM) swaps\n"
        "the default colours only; cells with explicit colours keep them (as Ghostty draws it).\n\n"
        "Placed drawing (set, fill, fill_rect, apply_*, print(pos=), clear_line) saves and restores the\n"
        "cursor, pen, protection, charsets, origin, insert, autowrap, left/right margins, the open OSC 8\n"
        "hyperlink (placed cells are not linked), the character REP repeats and the program's own saved\n"
        "cursor (ESC 7 / CSI s), without any sequence the program uses, and never wraps or scrolls.\n"
        "While a synchronized-\n"
        "output hold (mode 2026) lasts, reads (at, screen_text, cursor, edit, GridPoint) show the held\n"
        "frame, what is on screen, until it ends (by the program, or after 1 s of engine time).\n"
        "The layer's own input (helpers, set, fill, ...) never splits a program sequence: if the\n"
        "program's last write() stopped inside one, it waits and is applied the moment that sequence\n"
        "completes in a later write(); reads show it only from then.\n\n"
        "Selection (mouse(), as ghostty): a left drag selects when the program has mouse reporting off;\n"
        "while it is on, Shift+left drag does and the program is sent none of it (a plain press while\n"
        "scrolled back is still swallowed, see scroll_on_input). The drag works on what is shown, so\n"
        "scrolled-back history is selectable. A cell joins the selection once the pointer passes its middle;\n"
        "a drag past the edge stops at the edge (no autoscroll); no double/triple-click word or line\n"
        "selection. Selected cells are drawn with foreground and background swapped. selected_text() reads\n"
        "it (None when there is none), on_select is called with it when the drag ends, clear_selection()\n"
        "removes it. A drag released outside the Grid ends there: the Grid holds the mouse capture from the\n"
        "press (#590), so the release reaches on_click, and mouse() stops the drag at the edge. A release\n"
        "that never reaches mouse() ends the drag where the layer last saw it at the next left press. It belongs to the cells, not the text: output elsewhere, scroll_history() and resize() keep\n"
        "it (it moves into history with its rows and reflows with them; it is gone once its rows are\n"
        "pruned from the scrollback, though with scrollback=0 the emulator leaves it on whatever scrolls\n"
        "into their place), and output that rewrites selected cells leaves them selected with the new text.\n"
        "Cleared by: a press of any mouse button (the wheel excepted), input typed to the program (a key\n"
        "press or repeat that sends bytes, text(), paste()), clear_selection(), a full reset (RIS) and a\n"
        "screen switch (alternate screen on or off; a drag in progress then selects nothing). To copy\n"
        "each selection to the clipboard: term.on_select = mcrfpy.clipboard.set (#592).\n\n"
        "Mouse wheel: nothing is bound to it; the program decides what it means, and mouse_tracking,\n"
        "alt_screen and alternate_scroll tell a handler which. In a Grid's on_scroll(pos, delta), with cell\n"
        "the pointer's cell and up = delta.y > 0:\n"
        "    if term.mouse_tracking: term.scroll(cell, delta)\n"
        "    elif term.alt_screen and term.alternate_scroll: term.key(mcrfpy.Key.UP if up else mcrfpy.Key.DOWN)\n"
        "    else: term.scroll_history(3 if up else -3)   # a no-op on the alternate screen\n\n"
        "Example:\n"
        "    term = mcrfpy.TerminalLayer(grid_size=(80, 24))\n"
        "    grid = mcrfpy.Grid(grid_size=(80, 24), texture=term.texture, layers=[term])\n"
        "    term.print('HP 12/20', pos=(0, 23), fg='green')\n"
        "    term.write(b'\\x1b[1mbold\\x1b[0m')\n"
        MCRF_LINK("docs/terminal.md", "TerminalLayer guide")),
    .tp_traverse = TL_traverse,
    .tp_clear = TL_clear_refs,
    .tp_weaklistoffset = offsetof(PyTileLayerObject, weakreflist),
    .tp_methods = TL_methods,
    .tp_getset = TL_getsetters,
    .tp_base = &mcrfpydef::PyTileLayerType,
    .tp_init = TL_init,
    .tp_new = TL_new,
    .tp_free = PyObject_GC_Del,
};
