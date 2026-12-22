// NullAudio.cpp -- the null audio device (#755, #406).
//
// While audio is off (--audio-off, --headless) and after shutdown(), a Sound or Music
// holds these objects instead of device ones: they play nothing and never report
// playing, so nothing is retained, and they keep the settings a game gives them.
// Files are still read, through the device backend's file functions (which open no
// device), so a file that does not decode fails the same way with audio on or off.

#include "audio/AudioBackend.h"

namespace mcrf::audio {

namespace {

class NullBuffer final : public Buffer {
    float seconds_;
public:
    explicit NullBuffer(float seconds) : seconds_(seconds) {}
    float duration() const override { return seconds_; }
};

class NullVoice final : public Voice {
public:
    void play() override {}
    void pause() override {}
    void stop() override {}
    State state() const override { return State::Stopped; }
    void setVolume(float) override {}
    void setPitch(float) override {}
    void setLoop(bool) override {}
};

// Remembers the offset a game seeks to, as a device stream would; stop() rewinds.
class NullStream final : public Stream {
    float seconds_;
    float offset_ = 0.0f;
public:
    explicit NullStream(float seconds) : seconds_(seconds) {}
    void play() override {}
    void pause() override {}
    void stop() override { offset_ = 0.0f; }
    State state() const override { return State::Stopped; }
    void setVolume(float) override {}
    void setLoop(bool) override {}
    float duration() const override { return seconds_; }
    float offset() const override { return offset_; }
    void seek(float seconds) override { offset_ = seconds; }
};

class NullBackend final : public Backend {
public:
    std::string playbackDevice() override
    {
        return "audio is off (--audio-off, or --headless without --audio-on)";
    }

    bool probe(const std::string& path, float& seconds) override
    {
        return platform_backend().probe(path, seconds);
    }
    bool decode(const std::string& path, Samples& out) override
    {
        return platform_backend().decode(path, out);
    }
    std::unique_ptr<Buffer> load(const std::string& path) override
    {
        float seconds = 0.0f;
        if (!probe(path, seconds)) return nullptr;
        return silent_buffer(seconds);
    }
    std::unique_ptr<Buffer> buffer(const int16_t*, std::size_t count, unsigned channels,
                                   unsigned rate) override
    {
        if (channels == 0 || rate == 0) return silent_buffer(0.0f);
        return silent_buffer(static_cast<float>(count) / static_cast<float>(channels)
                             / static_cast<float>(rate));
    }
    std::unique_ptr<Voice> voice(const Buffer&) override { return silent_voice(); }
    std::unique_ptr<Stream> stream(const std::string& path) override
    {
        float seconds = 0.0f;
        if (!probe(path, seconds)) return nullptr;
        return silent_stream(seconds);
    }
};

} // namespace

Backend& null_backend()
{
    static NullBackend b;
    return b;
}

std::unique_ptr<Buffer> silent_buffer(float seconds) { return std::make_unique<NullBuffer>(seconds); }
std::unique_ptr<Voice> silent_voice() { return std::make_unique<NullVoice>(); }
std::unique_ptr<Stream> silent_stream(float seconds) { return std::make_unique<NullStream>(seconds); }

} // namespace mcrf::audio
