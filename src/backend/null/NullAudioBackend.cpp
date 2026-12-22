// NullAudioBackend.cpp -- audio::platform_backend() for the null backend (#755 S12): no audio
// device and no decoder (no SDL_mixer).
//
// By the fallback principle (Capability.h): playing is a no-op by nature without a device, so
// sounds made from samples (SoundBuffer from PCM, the sfxr synthesiser) play silently, as with
// --audio-off (audio/NullAudio.cpp's silent objects). Reading an audio file is an explicit
// request this build cannot meet: the file functions fail, so Sound(path), Music(path) and
// SoundBuffer(path) raise, and the first failure warns once that the build has no decoder.

#include "audio/AudioBackend.h"
#include "Capability.h"

namespace mcrf::audio {

namespace {

bool noDecoder(const std::string& path)
{
    warnOnce("audio decoder", "audio files cannot be read in the null backend (MCRF_BACKEND=null); "
                              "'" + path + "' was the first");
    return false;
}

class NullPlatformBackend final : public Backend {
public:
    std::string playbackDevice() override
    {
        return "this build has no audio device (the null backend, MCRF_BACKEND=null)";
    }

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
    static NullPlatformBackend b;
    return b;
}

} // namespace mcrf::audio
