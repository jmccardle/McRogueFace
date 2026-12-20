// Sdl3Audio.cpp -- audio::platform_backend() for the SDL3 backend (#731).
//
// B0 SKELETON: no SDL_mixer yet, so this is the null backend's audio
// (backend/null/NullAudioBackend.cpp): sounds made from samples play silently, as with
// --audio-off (audio/NullAudio.cpp's silent objects), and reading an audio file fails, so
// Sound(path), Music(path) and SoundBuffer(path) raise, with one warning saying why. Step B5
// (plan-731 section 8) replaces this file with SDL_mixer 3.

#include "audio/AudioBackend.h"
#include "Capability.h"

namespace mcrf::audio {

namespace {

bool noDecoder(const std::string& path)
{
    warnOnce("audio decoder", "audio files cannot be read in the SDL3 backend yet (#731 step B5); "
                              "'" + path + "' was the first");
    return false;
}

class Sdl3SkeletonBackend final : public Backend {
public:
    bool probe(const std::string& path, float&) override { return noDecoder(path); }
    bool decode(const std::string& path, Samples&) override { return noDecoder(path); }
    std::unique_ptr<Buffer> load(const std::string& path) override
    {
        noDecoder(path);
        return nullptr;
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
        noDecoder(path);
        return nullptr;
    }
};

} // namespace

Backend& platform_backend()
{
    static Sdl3SkeletonBackend b;
    return b;
}

} // namespace mcrf::audio
