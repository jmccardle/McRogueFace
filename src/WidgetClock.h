#pragma once
// #730 (plan-730 §6.2): the native widgets' clock. A widget that needs time (a hovered button
// counting down to its tooltip) derives from mcrf::ClockClient and calls startTicking() while it
// does; GameEngine calls WidgetClock::tickAll(now_ms) once per frame, beside
// TerminalLayer::tickAll, on the same clock (the timers' clock, simulation_time, so
// mcrfpy.step() drives it deterministically headless; #824). Free while nobody ticks.
//
// Presentation timing only: no input is ever interpreted by time (decision D4). It is the
// overlay's replacement for a Timer (overlay code never creates one): it runs no Python and
// holds no Python reference (nothing to release at exit, #468).
#include <cstddef>
#include <vector>

namespace mcrf {

class ClockClient {
public:
    ClockClient() = default;
    virtual ~ClockClient();                     // stops ticking
    ClockClient(const ClockClient&) = delete;   // a registration is not copied
    ClockClient& operator=(const ClockClient&) = delete;

    // Called by tickAll() while this client ticks. `now_ms` is WidgetClock::now(). May call
    // startTicking()/stopTicking() on any client, this one included.
    virtual void tick(int now_ms) = 0;

    void startTicking();                        // no-op if already ticking
    void stopTicking();                         // no-op if not ticking
    bool ticking() const { return ticking_; }

private:
    bool ticking_ = false;
};

class WidgetClock {
public:
    // Tick every client that is ticking, in registration order; a client stopped during the
    // pass by an earlier one's tick is not ticked; one started during it is ticked next pass.
    static void tickAll(int now_ms);
    // The clock as of the last tickAll() (0 before the first): what a widget records when an
    // input event starts something it will time (the event arrives between ticks).
    static int now();
    static std::size_t count();                 // clients ticking (tests)
};

}  // namespace mcrf
