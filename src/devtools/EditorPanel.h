#pragma once
// #730 (plan-730-native-console §1.7, §2.5): the code editor, a Panel subclass on the engine
// overlay beside the console. Parts: a document TextArea (Python syntax colours on, no length
// limit, undo) and the title-bar buttons ▶ (run), ¶ (syntax colours on/off) and ⌫ (clear, as
// one undoable edit). ▶ or primary+Enter runs the whole text in __main__ through the console
// (ConsolePanel::runSource: echoed line by line, eval-else-exec, output in the console's log);
// the text stays. It is drawn only while the console is: hiding the console hides it, showing
// the console brings it back if it was open (DevTools).
//
// A keyboard sink (D3) as the console's: every key and text event that reaches the panel
// unconsumed is consumed; Esc releases the overlay's focus. Native only: no part has a wrapper.
#include "widgets/UIPanel.h"
#include <memory>
#include <string>
#include <vector>

class UITextArea;
class UIButton;

namespace mcrf {

class DevTools;

class EditorPanel : public UIPanel {
public:
    explicit EditorPanel(DevTools& tools);
    ~EditorPanel() override;
    // Built with its parts. Throws std::runtime_error (mcrf::NoDisplayError included).
    static std::shared_ptr<EditorPanel> create(DevTools& tools, mcrf::Vector2f size);

    void resize(float w, float h) override;
    unsigned inputInterest() const override;
    mcrf::InputResult onInput(const mcrf::InputEvent& ev) override;

    // ▶ / primary+Enter: the text through the console.
    void run();
    // Replace the whole text as one undoable edit (select all, insert): ⌫ and the console's
    // send-to-editor button.
    void replaceText(const std::string& utf8);
    void setSyntaxOn(bool on);
    bool syntaxOn() const;
    void applyFont(unsigned px);

    const std::shared_ptr<UITextArea>& editor() const { return editor_; }
    std::vector<std::shared_ptr<UIDrawable>> widgets() const;

private:
    void buildParts();

    DevTools& tools_;
    std::weak_ptr<EditorPanel> self_editor_;
    std::shared_ptr<UITextArea> editor_;
    std::shared_ptr<UIButton> run_btn_, syntax_btn_, clear_btn_;
};

}  // namespace mcrf
