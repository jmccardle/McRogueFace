#pragma once
// #730 (plan-730-native-console §1.3-§1.6, §2.2-§2.4): the developer console, a Panel subclass
// on the engine overlay. Parts: a log TextArea (the scrollback), the prompt (">>> " / "... ",
// drawn by the panel), a TextInput (the input line, 1000 entries of history) and the title-bar
// buttons. Python typed at the input runs through mcrf::PyExec in __main__; its output comes
// back through a ConsoleChannel drained into the log (at the end of each run, and on the
// DevTools clock for output other threads write later).
//
// A keyboard sink (D3): every key and text event that reaches the panel unconsumed is consumed
// here, so nothing typed into the console moves the game. Handled on the way: Esc releases the
// overlay's focus; PageUp/PageDown scroll the log; Tab in the input line inserts four spaces;
// primary+C with nothing selected clears the line and any open block; text typed while the log
// has the focus goes to the input line, which takes the focus.
//
// Native only: nothing here creates a Python object for a part (the overlay's rule).
#include "widgets/UIPanel.h"
#include <memory>
#include <string>
#include <vector>

class UITextArea;
class UIButton;

namespace mcrf {

class DevTools;
class ConsoleChannel;

class ConsolePanel : public UIPanel {
public:
    explicit ConsolePanel(DevTools& tools);
    ~ConsolePanel() override;
    // Built with its parts. Throws std::runtime_error (mcrf::NoDisplayError included) when the
    // widgets cannot be built.
    static std::shared_ptr<ConsolePanel> create(DevTools& tools, mcrf::Vector2f size);

    // ---- UIPanel / UIDrawable ----------------------------------------------------------------
    void resize(float w, float h) override;
    void render(mcrf::Vector2f offset, mcrf::render::RenderContext& ctx) override;
    unsigned inputInterest() const override;
    mcrf::InputResult onInput(const mcrf::InputEvent& ev) override;

    // ---- the console -------------------------------------------------------------------------
    // The input line's submit: echo, run (a block until it is complete), show the output. False
    // (the text stays) when a run is in progress: the line came from code the console is
    // running (automation typing into the console), which is refused.
    bool submitLine(const std::string& line);
    // Run `src` from the code editor: echoed line by line, run as eval-else-exec, the output in
    // the log, the log at the bottom. Not added to the input history.
    bool runSource(const std::string& src, const char* filename);
    // Pending output (this run's, other threads') into the log.
    void drain();
    // A line from another tool, in the echo colour, the log at the bottom.
    void note(const std::string& line);
    // Append to the log; a fault of the log goes to stderr (N3).
    void writeLog(const std::string& bytes);
    void clearLog();
    // Copy the log's selection, else all of its text, to the clipboard.
    void copyLog();
    void setColour(bool on);
    // The ✎ button's state, set by DevTools when the editor opens or closes.
    void setEditorToggled(bool open);
    bool colour() const { return colour_; }
    // Font size changed (DevTools::setFontSize; 0: the theme's): every widget and the layout follow.
    void applyFont(unsigned px);

    const std::shared_ptr<UITextArea>& log() const { return log_; }
    const std::shared_ptr<UITextArea>& input() const { return input_; }
    const std::vector<std::string>& block() const { return block_; }
    const std::string& prompt() const { return prompt_; }
    const std::shared_ptr<ConsoleChannel>& channel() const { return channel_; }
    // The bytes the last line (or editor run) wrote to the log, SGR included, up to 64 KiB:
    // what the log's cells were drawn from (tests read it through _mcrf_testhooks).
    const std::string& lastRunBytes() const { return last_run_; }
    // Every part, for tests (live-wrapper counts) and the font change.
    std::vector<std::shared_ptr<UIDrawable>> widgets() const;

private:
    void buildParts();
    void layoutContent();
    void updateTitle();
    void echo(const std::string& prompt, const std::string& line);

    DevTools& tools_;
    std::weak_ptr<ConsolePanel> self_console_;
    std::shared_ptr<UITextArea> log_, input_;
    std::shared_ptr<UIButton> smaller_, larger_, colour_btn_, copy_btn_, clear_btn_, editor_btn_, send_btn_, explorer_btn_;
    std::shared_ptr<ConsoleChannel> channel_;
    std::vector<std::string> block_;   // the lines of an incomplete statement
    std::string prompt_ = ">>> ";
    std::string last_run_;
    bool colour_ = true;
    uint64_t laid_theme_gen_ = 0;
    mcrf::render::text::TextLayout prompt_text_;   // #755 S7
};

}  // namespace mcrf
