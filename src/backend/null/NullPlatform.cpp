// NullPlatform.cpp -- platform/Platform.h for the null backend (#755 S12): no window system.
//
// A window cannot be opened: the null build runs with --headless only, and without it the run
// fails at once with a message saying so (main() reports the NoDisplayError). There is no
// system clipboard (headless runs use mcrf::clipboard's in-process store, so nothing asks),
// no desktop, and no input device, so nothing is ever pressed.

#include "platform/Platform.h"
#include "Display.h"   // NoDisplayError

namespace mcrf::platform {

namespace {

constexpr const char* kNoWindowSystem =
    "this build has no window system (the null backend, MCRF_BACKEND=null): run it with --headless";

class NullWindow final : public Window {
public:
    void create(const WindowDesc&) override { throw mcrf::NoDisplayError(kNoWindowSystem); }
    void close() override {}
    bool isOpen() const override { return false; }
    bool hasFocus() const override { return false; }

    WindowStyle style() const override { return WindowStyle::Resizable; }
    mcrf::Vector2u size() const override { return {0, 0}; }
    void setSize(mcrf::Vector2u) override { closed(); }
    void setPosition(mcrf::Vector2i) override { closed(); }
    void setTitleUtf8(const std::string&) override { closed(); }
    void setVisible(bool) override { closed(); }
    void setVsync(bool) override { closed(); }
    void setFramerateLimit(unsigned) override { closed(); }
    bool vsync() const override { return false; }
    unsigned framerateLimit() const override { return 0; }
    void setCursorVisible(bool) override { closed(); }
    void setCursorGrabbed(bool) override { closed(); }

    std::uint32_t id() const override { return 0; }   // never open

private:
    // Never reached: create() throws, and GameEngine makes no window when headless.
    [[noreturn]] static void closed() { throw mcrf::NoDisplayError(kNoWindowSystem); }
};

class NullClipboard final : public Clipboard {
public:
    bool get(std::string&, std::string* error) override
    {
        if (error) *error = "this build has no system clipboard (the null backend)";
        return false;
    }
    bool set(const std::string&, std::string* error) override
    {
        if (error) *error = "this build has no system clipboard (the null backend)";
        return false;
    }
};

} // namespace

std::unique_ptr<Window> createWindow() { return std::make_unique<NullWindow>(); }

bool pollEvent(RawEvent&) { return false; }   // no window, no events

Clipboard& clipboard()
{
    static NullClipboard instance;
    return instance;
}

mcrf::Vector2u desktopSize() { return {0, 0}; }   // no display, so no desktop

// #732 S4a: no window system, so no tray.
constexpr const char* kNoTray = "the null backend (MCRF_BACKEND=null) has no window system, so no tray";
bool trayInBuild(std::string* why)
{
    if (why) *why = kNoTray;
    return false;
}
bool trayAvailable(std::string* why) { return trayInBuild(why); }
std::unique_ptr<Tray> createTray(const mcrf::Image&, const std::string&) { throw TrayError(kNoTray); }
bool pollTrayClick(TrayEntryId&) { return false; }

bool isKeyPressed(mcrf::Key) { return false; }
bool isButtonPressed(mcrf::MouseButton) { return false; }

} // namespace mcrf::platform
