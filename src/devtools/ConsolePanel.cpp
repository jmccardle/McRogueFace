// #730 (plan-730-native-console): see ConsolePanel.h.
#include "Python.h"   // first: it sets the feature macros
#include "devtools/ConsolePanel.h"
#include "devtools/DevTools.h"
#include "devtools/PyExec.h"
#include "Clipboard.h"
#include "EngineOverlay.h"
#include "GameEngine.h"
#include "McRFPy_API.h"
#include "McRogueFaceVersion.h"
#include "PyFont.h"
#include "PyKey.h"
#include "Theme.h"
#include "UIFrame.h"
#include "Utf8.h"
#include "widgets/Icons.h"
#include "widgets/UIButton.h"
#include "widgets/UITextArea.h"
#include "widgets/WidgetCommon.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>

namespace W = mcrf::widgets;
using mcrf::InputKind;
using mcrf::InputResult;

namespace mcrf {

namespace {

constexpr const char* kEcho = "\x1b[33m";   // the prompt and the echoed line: ANSI yellow
constexpr const char* kError = "\x1b[31m";  // stderr without colours of its own: ANSI red
constexpr const char* kReset = "\x1b[0m";

std::string icon(char32_t cp)
{
    return W::encode(std::u32string(1, cp));
}

std::shared_ptr<UIButton> makeButton(const std::string& glyph, const std::string& tip)
{
    auto b = std::make_shared<UIButton>();
    b->icon = glyph;
    b->tooltip = tip;
    return b;
}

}  // namespace

ConsolePanel::ConsolePanel(DevTools& tools) : tools_(tools), channel_(std::make_shared<ConsoleChannel>())
{
    const char* no_color = std::getenv("NO_COLOR");   // https://no-color.org: the display starts plain
    colour_ = !(no_color && *no_color);
}

ConsolePanel::~ConsolePanel() = default;

std::shared_ptr<ConsolePanel> ConsolePanel::create(DevTools& tools, mcrf::Vector2f size)
{
    auto p = std::make_shared<ConsolePanel>(tools);
    p->title = "Console";
    p->build(p);   // the Panel's own parts (G2: a subclass builds as the base does)
    p->self_console_ = p;
    p->buildParts();
    p->setResizable(true);
    p->applyFont(tools.fontSize());
    p->resize(size.x, size.y);
    return p;
}

void ConsolePanel::buildParts()
{
    std::weak_ptr<ConsolePanel> weak = self_console_;
    log_ = UITextArea::create(UITextArea::Mode::Log, {320.f, 200.f}, 10000);
    log_->follow_tail = true;
    log_->setColor(colour_);
    input_ = UITextArea::create(UITextArea::Mode::Input, {320.f, 24.f});
    input_->history_limit = 1000;
    input_->submit_hook = [weak](const std::string& line) {
        auto p = weak.lock();
        return p ? p->submitLine(line) : false;
    };
    // N3: a fault of a tool's widget is reported (stderr, and the log when it is not the log
    // failing), never a failure of the run.
    log_->setErrorSink([](const std::string& msg) { DevTools::report("console log: " + msg); });
    input_->setErrorSink([weak](const std::string& msg) {
        DevTools::report("console input: " + msg);
        if (auto p = weak.lock()) p->writeLog(std::string(kError) + "developer console: input: " + msg + kReset + "\n");
    });
    UIFrame::addChild(content(), log_);
    UIFrame::addChild(content(), input_);
    setFocusTarget(input_);

    smaller_ = makeButton(icon(icons::font_smaller), "Smaller text");
    larger_ = makeButton(icon(icons::font_larger), "Larger text");
    colour_btn_ = makeButton(icon(icons::color_on), "Colours on/off");
    colour_btn_->toggle = true;
    colour_btn_->toggled_icon = icon(icons::color_off);
    colour_btn_->toggled = !colour_;
    copy_btn_ = makeButton(icon(icons::copy), "Copy the selection, or all output");
    clear_btn_ = makeButton(icon(icons::clear), "Clear the output");
    editor_btn_ = makeButton(icon(icons::edit), "Code editor");
    editor_btn_->toggle = true;
    explorer_btn_ = makeButton(icon(icons::explorer), "Scene explorer");
    send_btn_ = makeButton(icon(icons::edit) + icon(0x2192), "Send the selection, or all output, to the editor");
    DevTools* tools = &tools_;
    smaller_->press_hook = [tools]() {
        tools->setFontSize(static_cast<unsigned>(std::max(8, static_cast<int>(tools->effectiveFontSize()) - 2)));
    };
    larger_->press_hook = [tools]() { tools->setFontSize(std::min(32u, tools->effectiveFontSize() + 2)); };
    colour_btn_->toggle_hook = [weak](bool off) {
        if (auto p = weak.lock()) p->setColour(!off);
    };
    copy_btn_->press_hook = [weak]() {
        if (auto p = weak.lock()) p->copyLog();
    };
    clear_btn_->press_hook = [weak]() {
        if (auto p = weak.lock()) p->clearLog();
    };
    editor_btn_->toggle_hook = [tools](bool open) {
        if (open) tools->showEditor(true);
        else tools->hideEditor();
    };
    send_btn_->press_hook = [weak, tools]() {
        auto p = weak.lock();
        if (!p || !p->log_) return;
        std::string text;
        if (!p->log_->selectedText(text)) text = p->log_->logText();
        tools->sendToEditor(text);
    };
    explorer_btn_->press_hook = [tools]() {
        if (tools->explorerVisible()) tools->hideExplorer();
        else tools->showExplorer(false);
    };
    setButtons({smaller_, larger_, colour_btn_, copy_btn_, clear_btn_, send_btn_, editor_btn_, explorer_btn_});
    minimize_hook = [tools, this](bool on) {
        if (on) tools->releaseFocusIn(this);   // a collapsed title bar does not keep the keyboard
    };
    close_hook = [tools]() {
        tools->hideConsole();
        return true;   // handled: hidden through the tools (kept, with its log and history)
    };

    // The banner: one line.
    const char* key = McRFPy_API::game ? PyKey::name_of(McRFPy_API::game->getConsoleKey()) : nullptr;
    std::string banner = std::string("McRogueFace ") + MCRFPY_VERSION + " | Python " + PY_VERSION;
    banner += key ? std::string(" | ") + key + " opens and closes this console" : std::string();
    writeLog(banner + "\n");
}

std::vector<std::shared_ptr<UIDrawable>> ConsolePanel::widgets() const
{
    return {log_, input_, smaller_, larger_, colour_btn_, copy_btn_, clear_btn_, editor_btn_, send_btn_, explorer_btn_};
}

// ---- layout ---------------------------------------------------------------------------------

void ConsolePanel::resize(float w, float h)
{
    UIPanel::resize(w, h);
    layoutContent();
}

void ConsolePanel::layoutContent()
{
    if (!log_ || !input_) return;   // during build()
    auto c = content();
    if (!c) return;
    const Theme& t = theme();
    laid_theme_gen_ = t.generation;
    input_->restyle();
    const mcrf::Vector2i cell = input_->cellSize();
    const float pad = t.padding;
    const float cw = c->localBounds().width, ch = c->localBounds().height;
    const float input_h = static_cast<float>(cell.y) + 2.f * pad;
    const float prompt_w = 4.f * static_cast<float>(cell.x) + pad;
    log_->assignPosition({0.f, 0.f});
    log_->resize(std::max(1.f, cw), std::max(1.f, ch - input_h));
    input_->assignPosition({prompt_w, std::max(0.f, ch - input_h)});
    input_->resize(std::max(1.f, cw - prompt_w), input_h);
    updateTitle();
}

void ConsolePanel::updateTitle()
{
    title = "Console " + std::to_string(tools_.effectiveFontSize()) + "px";
    markDirty();
}

void ConsolePanel::applyFont(unsigned px)
{
    font_choice.size = px;
    for (const auto& w : {log_, input_}) {
        if (!w) continue;
        w->font_choice.size = px;
        w->fontChanged();
    }
    for (const auto& b : {smaller_, larger_, colour_btn_, copy_btn_, clear_btn_, editor_btn_, send_btn_, explorer_btn_}) {
        if (!b) continue;
        b->font_choice.size = px;
        b->fitSize();
    }
    const mcrf::Vector2f s = expandedSize();
    resize(s.x, s.y);   // the title bar, the buttons and the rows follow
}

void ConsolePanel::render(mcrf::Vector2f offset, mcrf::render::RenderContext& ctx)
{
    sf::RenderTarget& target = ctx.legacyTarget();   // #755: migration hatch
    if (!visible) return;
    const Theme& t = theme();
    if (t.generation != laid_theme_gen_) layoutContent();   // the theme's font or padding moved
    UIPanel::render(offset, ctx);
    if (minimized() || !input_) return;
    auto c = content();
    auto font = W::effectiveFont(input_->font_choice, t);
    if (!c || !font) return;
    // The prompt, on the input line's row, in the echo colour.
    prompt_text_.setFont(font->font);
    prompt_text_.setCharacterSize(W::effectiveFontSize(input_->font_choice, t));
    prompt_text_.setString(mcrf::from_utf8(prompt_));   // #477
    prompt_text_.setFillColor(W::faded(t.ansi[3], opacity));
    const mcrf::Vector2f at = offset + position + c->position + input_->position;
    const float line = font->font.getLineSpacing(prompt_text_.getCharacterSize());
    const float row_h = input_->localBounds().height;
    prompt_text_.setPosition(std::round(offset.x + position.x + c->position.x + t.padding),
                             std::round(at.y + (row_h - line) / 2.f));
    target.draw(prompt_text_);
}

// ---- running Python ------------------------------------------------------------------------

void ConsolePanel::writeLog(const std::string& bytes)
{
    if (!log_) return;
    if (last_run_.size() < 65536) last_run_ += bytes.substr(0, 65536 - last_run_.size());
    try {
        log_->write(bytes);
    } catch (const std::exception& e) {
        DevTools::report(std::string("console log: ") + e.what());
    }
}

void ConsolePanel::echo(const std::string& prompt, const std::string& line)
{
    writeLog(std::string(kEcho) + prompt + line + kReset + "\n");
}

void ConsolePanel::note(const std::string& line)
{
    last_run_.clear();
    writeLog(std::string(kEcho) + line + kReset + "\n");
    if (log_) log_->setScrollOffset(0);
}

void ConsolePanel::drain()
{
    for (auto& c : channel_->take()) {
        if (c.stream == ConsoleChannel::Stream::Err && c.text.find("\x1b[") == std::string::npos)
            writeLog(std::string(kError) + c.text + kReset);
        else
            writeLog(c.text);
    }
}

bool ConsolePanel::submitLine(const std::string& line)
{
    if (PyExec::running()) {   // R1: code the console runs typed into the console
        writeLog(std::string(kError) +
                 "developer console: not run: the line came from the command that is running" + kReset + "\n");
        return false;
    }
    last_run_.clear();
    const bool in_block = !block_.empty();
    if (line.empty() && !in_block) {   // a REPL's empty line: the prompt again, no history
        echo(prompt_, "");
        log_->setScrollOffset(0);
        return true;
    }
    echo(prompt_, line);
    block_.push_back(line);
    std::string src;
    for (size_t i = 0; i < block_.size(); ++i) src += (i ? "\n" : "") + block_[i];
    const PyExec::Result r = PyExec::run(src, PyExec::Mode::Single, "<console>", channel_, /*colour=*/true);
    if (r == PyExec::Result::Incomplete) {
        prompt_ = "... ";
    } else {
        block_.clear();
        prompt_ = ">>> ";
    }
    drain();
    log_->setScrollOffset(0);   // running a command jumps to the bottom
    markDirty();
    return true;
}

bool ConsolePanel::runSource(const std::string& src, const char* filename)
{
    if (PyExec::running()) {
        writeLog(std::string(kError) +
                 "developer console: not run: the editor's code came from the command that is running" + kReset +
                 "\n");
        return false;
    }
    last_run_.clear();
    // Echoed line by line, as typed.
    size_t start = 0;
    bool first = true;
    while (start <= src.size()) {
        const size_t nl = src.find('\n', start);
        const std::string ln = src.substr(start, nl == std::string::npos ? std::string::npos : nl - start);
        if (!(nl == std::string::npos && ln.empty() && !first)) echo(first ? ">>> " : "... ", ln);
        first = false;
        if (nl == std::string::npos) break;
        start = nl + 1;
    }
    PyExec::run(src, PyExec::Mode::EvalOrExec, filename, channel_, /*colour=*/true);
    drain();
    log_->setScrollOffset(0);
    markDirty();
    return true;
}

void ConsolePanel::clearLog()
{
    if (log_) log_->clearLog();
}

void ConsolePanel::copyLog()
{
    if (!log_) return;
    std::string text;
    if (!log_->selectedText(text)) text = log_->logText();
    std::string err;
    if (mcrf::clipboard::set(text, &err) != mcrf::clipboard::Status::Ok)
        DevTools::report("console copy: the clipboard refused" + (err.empty() ? std::string() : ": " + err));
}

void ConsolePanel::setEditorToggled(bool open)
{
    if (editor_btn_) editor_btn_->toggled = open;
    markDirty();
}

void ConsolePanel::setColour(bool on)
{
    colour_ = on;
    if (colour_btn_) colour_btn_->toggled = !on;
    if (log_) log_->setColor(on);
}

// ---- input ----------------------------------------------------------------------------------

unsigned ConsolePanel::inputInterest() const
{
    return UIPanel::inputInterest() | inputBit(InputKind::Text);
}

InputResult ConsolePanel::onInput(const mcrf::InputEvent& ev)
{
    const InputResult r = UIPanel::onInput(ev);
    if (r != InputResult::Pass || McRFPy_API::exitPending()) return r;
    if (ev.kind == InputKind::Key) {
        if (ev.state == mcrf::KeyState::Released) return InputResult::Consumed;
        const bool from_input = input_ && ev.target == input_.get();
        using K = mcrf::Key;
        if (ev.key == K::Escape && ev.state == mcrf::KeyState::Pressed) {
            tools_.releaseFocus();   // D4: the console stays open, the keys go back to the game
        } else if ((ev.key == K::PageUp || ev.key == K::PageDown) && log_) {
            const long long page = std::max(1, log_->rows() - 1);
            log_->setScrollOffset(log_->scrollOffset() + (ev.key == K::PageUp ? page : -page));
        } else if (ev.key == K::Tab && from_input && !ev.mods.shift && !W::primary(ev.mods)) {
            input_->insert("    ");
        } else if (ev.key == K::C && W::primary(ev.mods) && from_input && ev.state == mcrf::KeyState::Pressed) {
            // The REPL's Ctrl+C (the input passed it: nothing selected): the line and the block go.
            echo(prompt_, input_->text() + "^C");
            input_->setText("");
            block_.clear();
            prompt_ = ">>> ";
            markDirty();
        }
        return InputResult::Consumed;   // D3: every key is the console's
    }
    if (ev.kind == InputKind::Text) {
        // Typed while something else in the console has the focus (the log): into the input line.
        if (input_ && ev.target != input_.get() && input_->editable) {
            const uint32_t cp = ev.codepoint;
            if (cp >= 0x20 && cp != 0x7F && !(cp >= 0x80 && cp <= 0x9F)) {
                std::string s;
                W::appendUtf8(s, cp);
                input_->insert(s);
                W::requestFocus(input_);
            }
        }
        return InputResult::Consumed;
    }
    return r;
}

}  // namespace mcrf
