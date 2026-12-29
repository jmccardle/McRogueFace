#pragma once
// EngineClock.h -- wall-clock time for the engine (#755: was sf::Clock).
//
// A monotonic stopwatch (std::chrono::steady_clock, as sf::Clock is). The readings round as
// sf::Time's did: milliseconds truncate from whole microseconds, seconds are a float.
// The simulation clock is not this: it is GameEngine's integer simulation_time, moved by
// step()/advance() headless and by each frame's dt windowed (#824).

#include <chrono>
#include <cstdint>

namespace mcrf {

class Clock {
    using steady = std::chrono::steady_clock;
    steady::time_point start_ = steady::now();

    static float toSeconds(int64_t us) { return static_cast<float>(static_cast<double>(us) / 1000000.0); }

public:
    int64_t elapsedMicroseconds() const
    {
        return std::chrono::duration_cast<std::chrono::microseconds>(steady::now() - start_).count();
    }
    int32_t elapsedMilliseconds() const { return static_cast<int32_t>(elapsedMicroseconds() / 1000); }
    float elapsedSeconds() const { return toSeconds(elapsedMicroseconds()); }

    // Starts again from zero; returns the seconds elapsed before.
    float restart()
    {
        const steady::time_point now = steady::now();
        const int64_t us = std::chrono::duration_cast<std::chrono::microseconds>(now - start_).count();
        start_ = now;
        return toSeconds(us);
    }
};

} // namespace mcrf
