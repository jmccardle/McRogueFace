#pragma once
// #730 (plan-730-native-console §2): the developer tools of one window -- the console, the
// code editor and the scene explorer -- built natively on the
// engine overlay out of the native widgets. Owned by GameEngine beside the window's overlay
// (main_devtools, devTools(id)).
//
//   - Built lazily: nothing exists (no font atlas, no display needed) until a tool is first
//     opened. A failure to build (no display, an unloadable font) prints
//     "developer console: <reason>" to stderr on every attempt; the hotkey is still consumed.
//   - Hidden = removed from the overlay (no draw, no hit-test, no focus) but kept, so the log,
//     the input history and the tree state survive a close.
//   - Keys (decisions D3/D4): a tool that holds the overlay's focus consumes every key and text
//     event (GameEngine::routeOverlayKey hands it every key event while devToolsOwnKeyboard());
//     Esc releases the focus (the tool stays open); a press anywhere outside the tools clears
//     it. The hotkey on a hidden tool shows and focuses it, on a shown but unfocused one
//     focuses it, on a focused one hides it.
//   - Overlay rules: no Timer, no Animation, no Python wrapper for any part; periodic work
//     (draining output written by other threads) ticks on the WidgetClock. release() drops
//     every panel before CPython finalizes (#468); between runs nothing holds Python.
#include "Python.h"   // first, before any system header: it sets the feature macros
#include "WidgetClock.h"
#include <memory>
#include <string>

class UIDrawable;
class UIPanel;

namespace mcrf {

class EngineOverlay;
class ConsolePanel;
class EditorPanel;
class ExplorerPanel;

class DevTools : public ClockClient {
public:
    explicit DevTools(EngineOverlay& overlay);
    ~DevTools() override;
    DevTools(const DevTools&) = delete;
    DevTools& operator=(const DevTools&) = delete;

    // ---- hotkeys (D4) ----------------------------------------------------------------------
    void toggleConsole();
    void toggleExplorer();

    // ---- showing and hiding ------------------------------------------------------------------
    // Show the console (building it on first use) and, with `focus`, focus its input line. False
    // (and the reason on stderr) when it cannot be built.
    bool showConsole(bool focus);
    void hideConsole();
    // set_dev_console(False): every tool hidden, the focus a tool held dropped.
    void hideAll();
    bool consoleVisible() const;

    // The code editor: drawn only while the console is. show/hide/toggle set whether it is
    // open (the console's ✎); showing the console brings an open editor back, hiding the
    // console hides it (still open). showEditor shows the console too, unfocused.
    bool showEditor(bool focus);
    void hideEditor();
    void toggleEditor();
    bool editorVisible() const;
    bool editorOpen() const { return editor_open_; }
    // The console's send-to-editor: `text` replaces the editor's (one undoable edit), the
    // editor opens and takes the focus.
    void sendToEditor(const std::string& text);
    // The editor's ▶: the console shown (its focus unchanged), `src` run there.
    void runInConsole(const std::string& src);
    // A line from another tool (the explorer's `_x = ...`), echoed in the console, shown.
    void consoleNote(const std::string& line);

    // The scene explorer: independent of the console. First geometry 350 x 60% at the right.
    bool showExplorer(bool focus);
    void hideExplorer();
    bool explorerVisible() const;

    // ---- focus ------------------------------------------------------------------------------
    // Whether the overlay's focus is within a tool panel: "the developer tools own the keyboard"
    // (#613: nothing is held for the game then).
    bool ownsFocus() const;
    // Esc: the overlay's focus goes, the tools stay open.
    void releaseFocus();
    // A tool minimized: the overlay's focus goes if it was within `panel` (a collapsed title
    // bar must not keep the keyboard).
    void releaseFocusIn(const UIPanel* panel);
    // Whether the overlay's focus is within `panel` (null: false).
    bool focusWithin(const UIPanel* panel) const;

    // ---- shared state ----------------------------------------------------------------------
    // Every tool widget's font size (0, until ⊖/⊕ is first used: the theme's), clamped 8..32
    // when set.
    unsigned fontSize() const { return font_size_; }
    void setFontSize(unsigned px);
    // The size in effect (the theme's when fontSize() is 0).
    unsigned effectiveFontSize() const;

    ConsolePanel* console() const { return console_.get(); }
    EditorPanel* editor() const { return editor_.get(); }
    ExplorerPanel* explorer() const { return explorer_.get(); }
    EngineOverlay& overlay() const { return overlay_; }

    // ---- ClockClient: output other threads wrote; the explorer's refresh --------------------
    void tick(int now_ms) override;

    // #468: every panel dropped (called by GameEngine::releasePythonReferences).
    void release();

    // A failure of a tool, never fatal (decision N3): stderr.
    static void report(const std::string& what);

private:
    void updateTicking();
    void applyFont();

    EngineOverlay& overlay_;
    bool buildEditor();
    void syncEditorButton();

    std::shared_ptr<ConsolePanel> console_;
    std::shared_ptr<EditorPanel> editor_;
    std::shared_ptr<ExplorerPanel> explorer_;
    bool editor_open_ = false;
    unsigned font_size_ = 0;
};

}  // namespace mcrf
