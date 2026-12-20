// SfmlAudio.cpp -- the SFML audio backend (#755).
//
// The only engine file that names SFML's audio types. It owns the OpenAL device's
// lifetime in the sense that matters: every sf::SoundBuffer, sf::Sound and sf::Music
// (each an AlResource, which opens the device when constructed and lets it close
// when the last one is destroyed) lives inside an object made here, and those objects
// are held only by mcrf::audio::Source implementations, which shutdown() empties
// before exit() (#400, #468). sf::InputSoundFile is not an AlResource, so probe() and
// decode() never open the device (#406).
//
// The web build (MCRF_SDL2) and the headless build (MCRF_HEADLESS) compile this same
// file against their sf:: stand-ins (platform/SDL2Types.h: SDL_mixer; HeadlessTypes.h:
// silent stubs). Neither has InputSoundFile, and their SoundBuffer opens no device.

#include "backend/sfml/Convert.h"   // the SFML graphics headers, or the web/headless sf:: stand-ins
#if !defined(MCRF_HEADLESS) && !defined(MCRF_SDL2)
#include <SFML/Audio.hpp>
#define MCRF_SFML_INPUT_SOUND_FILE 1
#endif

#include "audio/AudioBackend.h"

namespace mcrf::audio {

namespace {

template <typename Status>
State to_state(Status s)
{
    switch (s) {
        case Status::Playing: return State::Playing;
        case Status::Paused: return State::Paused;
        default: return State::Stopped;
    }
}

class SfmlBuffer final : public Buffer {
public:
    sf::SoundBuffer buffer;
    float duration() const override { return buffer.getDuration().asSeconds(); }
};

class SfmlVoice final : public Voice {
    sf::Sound sound_;
public:
    explicit SfmlVoice(const sf::SoundBuffer& buffer) : sound_(buffer) {}
    void play() override { sound_.play(); }
    void pause() override { sound_.pause(); }
    void stop() override { sound_.stop(); }
    State state() const override { return to_state(sound_.getStatus()); }
    void setVolume(float v) override { sound_.setVolume(v); }
    void setPitch(float p) override { sound_.setPitch(p); }
    void setLoop(bool l) override { sound_.setLoop(l); }
};

class SfmlStream final : public Stream {
public:
    sf::Music music;
    void play() override { music.play(); }
    void pause() override { music.pause(); }
    void stop() override { music.stop(); }
    State state() const override { return to_state(music.getStatus()); }
    void setVolume(float v) override { music.setVolume(v); }
    void setLoop(bool l) override { music.setLoop(l); }
    float duration() const override { return music.getDuration().asSeconds(); }
    float offset() const override { return music.getPlayingOffset().asSeconds(); }
    void seek(float s) override { music.setPlayingOffset(sf::seconds(s)); }
};

class SfmlBackend final : public Backend {
public:
    bool probe(const std::string& path, float& seconds) override
    {
#ifdef MCRF_SFML_INPUT_SOUND_FILE
        sf::InputSoundFile file;
        if (!file.openFromFile(path)) return false;
        seconds = file.getDuration().asSeconds();
#else
        sf::SoundBuffer buffer;
        if (!buffer.loadFromFile(path)) return false;
        seconds = buffer.getDuration().asSeconds();
#endif
        return true;
    }

    bool decode(const std::string& path, Samples& out) override
    {
#ifdef MCRF_SFML_INPUT_SOUND_FILE
        sf::InputSoundFile file;
        if (!file.openFromFile(path)) return false;
        out.rate = file.getSampleRate();
        out.channels = file.getChannelCount();
        out.data.resize(static_cast<std::size_t>(file.getSampleCount()));
        out.data.resize(static_cast<std::size_t>(file.read(out.data.data(), out.data.size())));
#else
        // The stand-ins cannot hand back decoded samples: the result is silence of the
        // file's length, as it was before #755.
        sf::SoundBuffer buffer;
        if (!buffer.loadFromFile(path)) return false;
        out.rate = buffer.getSampleRate();
        out.channels = buffer.getChannelCount();
        float seconds = buffer.getDuration().asSeconds();
        out.data.assign(static_cast<std::size_t>(seconds * out.rate * out.channels), 0);
#endif
        return true;
    }

    std::unique_ptr<Buffer> load(const std::string& path) override
    {
        auto b = std::make_unique<SfmlBuffer>();
        if (!b->buffer.loadFromFile(path)) return nullptr;
        return b;
    }

    std::unique_ptr<Buffer> buffer(const int16_t* samples, std::size_t count, unsigned channels,
                                   unsigned rate) override
    {
        auto b = std::make_unique<SfmlBuffer>();
        if (!b->buffer.loadFromSamples(samples, count, channels, rate)) return nullptr;
        return b;
    }

    std::unique_ptr<Voice> voice(const Buffer& buffer) override
    {
        return std::make_unique<SfmlVoice>(static_cast<const SfmlBuffer&>(buffer).buffer);
    }

    std::unique_ptr<Stream> stream(const std::string& path) override
    {
        auto s = std::make_unique<SfmlStream>();
        if (!s->music.openFromFile(path)) return nullptr;
        return s;
    }
};

} // namespace

Backend& platform_backend()
{
    static SfmlBackend b;
    return b;
}

} // namespace mcrf::audio
