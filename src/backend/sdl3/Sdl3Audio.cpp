// Sdl3Audio.cpp -- audio::platform_backend() for the SDL3 backend: SDL_mixer 3 (#731, plan
// section 8).
//
// The only engine file that names SDL_mixer. Decoders are SDL_mixer's built-in ones (WAV,
// Ogg Vorbis through stb_vorbis, FLAC through dr_flac, MP3 through dr_mp3; #731 Q8).
//
//   * File functions (probe, decode) and Buffers (MIX_Audio) need MIX_Init() only, which
//     opens no device and starts no thread (#406): a MIX_Audio is loaded with no mixer.
//   * The device is one MIX_Mixer (MIX_CreateMixerDevice), opened by the first Voice or
//     Stream and counted: when the last one is destroyed the mixer is destroyed, which
//     closes the device and quits SDL's audio subsystem. Voices and Streams are held only by
//     mcrf::audio::Source implementations, which shutdown() empties before exit() (#400,
//     #468), so the device is closed by then. Nothing here is a static that owns a device.
//   * No playback device (a server, a container, SDL_AUDIO_DRIVER naming nothing usable): a
//     capability absent. It warns once and every Voice and Stream is a silent one, as with
//     --audio-off. Playback devices are enumerated first: opening the default device on a
//     machine with none can succeed and play into nothing.
//
// Times: SDL_mixer counts sample frames of the audio's own rate; this file converts to
// seconds. A duration is never a guess: when a decoder cannot say how long a file is, the
// file is decoded once to count its frames; a file of infinite length is refused.

#include "audio/AudioBackend.h"
#include "Capability.h"

#include <SDL3/SDL.h>
#include <SDL3_mixer/SDL_mixer.h>

#include <cstdio>
#include <mutex>

namespace mcrf::audio {

namespace {

// -- Library ---------------------------------------------------------------------------

void report(const char* what, const std::string& path)
{
    std::fprintf(stderr, "[McRogueFace] SDL_mixer: %s '%s': %s\n", what, path.c_str(), SDL_GetError());
}

// MIX_Init() once per process. It allocates a lock and the decoder table: no device, no
// thread. It is never undone: MIX_Quit() would destroy objects Sources still hold.
bool initialized()
{
    static bool ok = [] {
        if (MIX_Init()) return true;
        std::fprintf(stderr, "[McRogueFace] SDL_mixer: MIX_Init failed: %s\n", SDL_GetError());
        return false;
    }();
    return ok;
}

// SFML never honoured loop tags in a file (OGG LOOPSTART and friends): neither do we.
struct LoadProps {
    SDL_PropertiesID id = 0;
    LoadProps() : id(SDL_CreateProperties())
    {
        if (id) SDL_SetBooleanProperty(id, MIX_PROP_AUDIO_LOAD_IGNORE_LOOPS_BOOLEAN, true);
    }
    ~LoadProps()
    {
        if (id) SDL_DestroyProperties(id);
    }
};

// The file is opened here, not by MIX_CreateAudioDecoder(path): SDL_mixer 3.2.6 does not
// close the stream it opened when the file is not audio it can decode (a leaked FILE and
// descriptor per failed probe, found by LSan), so the decoder never owns it. Tracked as #771.
struct Decoder {
    SDL_IOStream* io = nullptr;
    MIX_AudioDecoder* d = nullptr;
    explicit Decoder(const std::string& path)
    {
        io = SDL_IOFromFile(path.c_str(), "rb");
        LoadProps props;
        if (io && props.id) d = MIX_CreateAudioDecoder_IO(io, false, props.id);
    }
    Decoder(const Decoder&) = delete;
    Decoder& operator=(const Decoder&) = delete;
    ~Decoder()
    {
        if (d) MIX_DestroyAudioDecoder(d);
        if (io) SDL_CloseIO(io);
    }
};

// Decode the rest of `dec` as signed 16-bit in its own rate and channels. `out` may be
// null (count only). Returns frames decoded, or -1.
long long decodeAll(MIX_AudioDecoder* dec, const SDL_AudioSpec& file, std::vector<int16_t>* out)
{
    const SDL_AudioSpec s16{SDL_AUDIO_S16, file.channels, file.freq};
    const int frame_bytes = SDL_AUDIO_FRAMESIZE(s16);
    std::vector<int16_t> chunk(static_cast<std::size_t>(4096 * file.channels));
    long long bytes = 0;
    for (;;) {
        int got = MIX_DecodeAudio(dec, chunk.data(), static_cast<int>(chunk.size() * sizeof(int16_t)), &s16);
        if (got < 0) return -1;
        if (got == 0) break;
        if (out) out->insert(out->end(), chunk.begin(), chunk.begin() + got / sizeof(int16_t));
        bytes += got;
    }
    return bytes / frame_bytes;
}

// The length of `path` in frames, from its decoder's metadata or else by decoding it.
// -1 when it cannot be read or never ends.
long long fileFrames(const std::string& path, SDL_AudioSpec& spec)
{
    Decoder dec(path);
    if (!dec.d || !MIX_GetAudioDecoderFormat(dec.d, &spec)) {
        report("cannot read", path);
        return -1;
    }
    SDL_PropertiesID props = MIX_GetAudioDecoderProperties(dec.d);
    if (SDL_GetBooleanProperty(props, MIX_PROP_METADATA_DURATION_INFINITE_BOOLEAN, false)) {
        SDL_SetError("the file never ends (a loop tag SDL_mixer does not let us ignore)");
        report("cannot use", path);
        return -1;
    }
    Sint64 frames = SDL_GetNumberProperty(props, MIX_PROP_METADATA_DURATION_FRAMES_NUMBER, -1);
    if (frames >= 0) return frames;
    frames = decodeAll(dec.d, spec, nullptr);
    if (frames < 0) report("cannot decode", path);
    return frames;
}

float seconds(long long frames, int rate)
{
    return rate > 0 ? static_cast<float>(static_cast<double>(frames) / rate) : 0.0f;
}

// A MIX_Audio, owned. Loaded with no mixer: it is not tied to a device.
struct Audio {
    MIX_Audio* a = nullptr;
    SDL_AudioSpec spec{};
    long long frames = 0;

    Audio() = default;
    Audio(const Audio&) = delete;
    Audio& operator=(const Audio&) = delete;
    ~Audio()
    {
        if (a) MIX_DestroyAudio(a);
    }

    // `predecode`: decode the whole file now (a Buffer); otherwise keep the file's bytes and
    // decode as it plays (a Stream).
    bool load(const std::string& path, bool predecode)
    {
        SDL_IOStream* io = SDL_IOFromFile(path.c_str(), "rb");
        if (!io) {
            report("cannot open", path);
            return false;
        }
        LoadProps props;
        if (!props.id) {
            SDL_CloseIO(io);
            return false;
        }
        SDL_SetPointerProperty(props.id, MIX_PROP_AUDIO_LOAD_IOSTREAM_POINTER, io);
        SDL_SetBooleanProperty(props.id, MIX_PROP_AUDIO_LOAD_CLOSEIO_BOOLEAN, true);
        SDL_SetBooleanProperty(props.id, MIX_PROP_AUDIO_LOAD_PREDECODE_BOOLEAN, predecode);
        a = MIX_LoadAudioWithProperties(props.id);   // closes io, success or not
        if (!a || !MIX_GetAudioFormat(a, &spec)) {
            report("cannot read", path);
            return false;
        }
        return measure(path);
    }

    bool raw(const int16_t* samples, std::size_t count, unsigned channels, unsigned rate)
    {
        spec = SDL_AudioSpec{SDL_AUDIO_S16, static_cast<int>(channels), static_cast<int>(rate)};
        a = MIX_LoadRawAudio(nullptr, samples, count * sizeof(int16_t), &spec);
        if (!a) {
            std::fprintf(stderr, "[McRogueFace] SDL_mixer: cannot make a buffer: %s\n", SDL_GetError());
            return false;
        }
        frames = static_cast<long long>(count / channels);
        return true;
    }

private:
    bool measure(const std::string& path)
    {
        Sint64 d = MIX_GetAudioDuration(a);
        if (d >= 0) {
            frames = d;
            return true;
        }
        if (d == MIX_DURATION_INFINITE) {
            SDL_SetError("the file never ends (a loop tag SDL_mixer does not let us ignore)");
            report("cannot use", path);
            return false;
        }
        SDL_AudioSpec file{};
        frames = fileFrames(path, file);   // MIX_DURATION_UNKNOWN: count by decoding
        return frames >= 0;
    }
};

// -- The device ------------------------------------------------------------------------

// One mixer, opened by the first Voice or Stream and destroyed with the last.
class Device {
    std::mutex m_;
    MIX_Mixer* mixer_ = nullptr;
    int users_ = 0;
    bool absent_ = false;   // no playback device: never asked again
    std::string absent_why_;
    bool probed_ = false;    // available() asked once (#732 S1)
    std::string probe_why_;

    bool open()
    {
        if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
            absentBecause(std::string("SDL audio did not start: ") + SDL_GetError());
            return false;
        }
        int count = 0;
        SDL_AudioDeviceID* ids = SDL_GetAudioPlaybackDevices(&count);
        if (ids) SDL_free(ids);
        if (count <= 0) {
            const char* driver = SDL_GetCurrentAudioDriver();
            SDL_QuitSubSystem(SDL_INIT_AUDIO);
            absentBecause(std::string("no playback device (audio driver '") + (driver ? driver : "none")
                          + "')");
            return false;
        }
        mixer_ = MIX_CreateMixerDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, nullptr);
        // The mixer took its own reference on the audio subsystem; ours was for the probe.
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        if (!mixer_) {
            absentBecause(std::string("the playback device did not open: ") + SDL_GetError());
            return false;
        }
        return true;
    }

    void absentBecause(const std::string& why)
    {
        absent_ = true;
        absent_why_ = why;
        warnOnce("audio device", why + "; sounds play silently");
    }

public:
    // #732 S1 (mcrfpy.capabilities.audio_device): "" when sound is heard, else why not. Asked once
    // (the audio subsystem is not started and stopped on every read): a playback device there
    // to open, on a driver that has a speaker. SDL's 'dummy' and 'disk' drivers have none: the
    // mixer opens on them and plays, but nothing is heard (the suite runs on 'dummy').
    std::string available()
    {
        std::lock_guard<std::mutex> lock(m_);
        if (absent_) return absent_why_;
        if (probed_) return probe_why_;
        probed_ = true;
        if (!SDL_InitSubSystem(SDL_INIT_AUDIO))
            return probe_why_ = std::string("SDL audio did not start: ") + SDL_GetError();
        int count = 0;
        SDL_AudioDeviceID* ids = SDL_GetAudioPlaybackDevices(&count);
        if (ids) SDL_free(ids);
        const char* d = SDL_GetCurrentAudioDriver();
        const std::string driver = d ? d : "none";
        if (driver == "dummy" || driver == "disk")
            probe_why_ = "SDL's '" + driver + "' audio driver plays to no speaker (SDL_AUDIO_DRIVER)";
        else if (count <= 0)
            probe_why_ = "no playback device (audio driver '" + driver + "')";
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        return probe_why_;
    }

    // The mixer, counting one more user; null when there is no device (the caller makes a
    // silent object instead and does not call release()).
    MIX_Mixer* acquire()
    {
        std::lock_guard<std::mutex> lock(m_);
        if (absent_) return nullptr;
        if (!mixer_ && !open()) return nullptr;
        ++users_;
        return mixer_;
    }

    void release()
    {
        std::lock_guard<std::mutex> lock(m_);
        if (--users_ > 0) return;
        MIX_DestroyMixer(mixer_);   // closes the device, quits the audio subsystem
        mixer_ = nullptr;
    }
};

Device& device()
{
    // Never destroyed: it owns nothing once the last Voice/Stream is gone (shutdown()).
    static Device* d = new Device();
    return *d;
}

// -- Device objects --------------------------------------------------------------------

class Sdl3Buffer final : public Buffer {
public:
    Audio audio;
    float duration() const override { return seconds(audio.frames, audio.spec.freq); }
};

// A track on the mixer playing one MIX_Audio, with SFML's Sound/Music semantics: play()
// restarts a playing track and resumes a paused one; stop() rewinds; loop and gain apply
// live.
class Track {
    MIX_Track* track_ = nullptr;
    bool loop_ = false;
    long long start_ = 0;   // where play() from stopped starts (a seek while stopped)

public:
    Track(MIX_Mixer* mixer, MIX_Audio* audio)
    {
        track_ = MIX_CreateTrack(mixer);
        if (track_ && !MIX_SetTrackAudio(track_, audio)) {
            MIX_DestroyTrack(track_);
            track_ = nullptr;
        }
        if (!track_) std::fprintf(stderr, "[McRogueFace] SDL_mixer: cannot make a track: %s\n", SDL_GetError());
    }
    Track(const Track&) = delete;
    Track& operator=(const Track&) = delete;
    ~Track()
    {
        if (track_) MIX_DestroyTrack(track_);
    }
    bool valid() const { return track_ != nullptr; }

    State state() const
    {
        if (MIX_TrackPlaying(track_)) return State::Playing;
        if (MIX_TrackPaused(track_)) return State::Paused;
        return State::Stopped;
    }

    void play()
    {
        if (state() == State::Paused) {
            MIX_ResumeTrack(track_);
            return;
        }
        SDL_PropertiesID options = SDL_CreateProperties();
        SDL_SetNumberProperty(options, MIX_PROP_PLAY_LOOPS_NUMBER, loop_ ? -1 : 0);
        SDL_SetNumberProperty(options, MIX_PROP_PLAY_START_FRAME_NUMBER, start_);
        if (!MIX_PlayTrack(track_, options))
            std::fprintf(stderr, "[McRogueFace] SDL_mixer: cannot play: %s\n", SDL_GetError());
        SDL_DestroyProperties(options);
        start_ = 0;
    }
    void pause() { MIX_PauseTrack(track_); }
    void stop()
    {
        MIX_StopTrack(track_, 0);
        start_ = 0;
    }
    void setVolume(float v) { MIX_SetTrackGain(track_, v / 100.0f); }
    void setLoop(bool l)
    {
        loop_ = l;
        // A playing or paused track takes the new count now; a stopped one at play().
        if (state() != State::Stopped) MIX_SetTrackLoops(track_, l ? -1 : 0);
    }
    // The engine refuses pitches outside SDL_mixer's 0.01..100 (PySound::setPitch).
    void setPitch(float p) { MIX_SetTrackFrequencyRatio(track_, p); }

    long long position() const
    {
        if (state() == State::Stopped) return start_;
        Sint64 at = MIX_GetTrackPlaybackPosition(track_);
        return at < 0 ? 0 : at;
    }
    void seek(long long frames)
    {
        if (frames < 0) frames = 0;
        if (state() == State::Stopped) {
            start_ = frames;
            return;
        }
        if (!MIX_SetTrackPlaybackPosition(track_, frames))
            std::fprintf(stderr, "[McRogueFace] SDL_mixer: cannot seek: %s\n", SDL_GetError());
    }
};

// One user of the device, released when its owner is destroyed. Declared first in its
// owner, so the track (declared after it) is destroyed before the mixer can go.
class DeviceUse {
public:
    DeviceUse() = default;
    DeviceUse(const DeviceUse&) = delete;
    DeviceUse& operator=(const DeviceUse&) = delete;
    ~DeviceUse() { device().release(); }
};

class Sdl3Voice final : public Voice {
    DeviceUse use_;
    Track track_;
public:
    Sdl3Voice(MIX_Mixer* mixer, MIX_Audio* audio) : track_(mixer, audio) {}
    bool valid() const { return track_.valid(); }
    void play() override { track_.play(); }
    void pause() override { track_.pause(); }
    void stop() override { track_.stop(); }
    State state() const override { return track_.state(); }
    void setVolume(float v) override { track_.setVolume(v); }
    void setPitch(float p) override { track_.setPitch(p); }
    void setLoop(bool l) override { track_.setLoop(l); }
};

class Sdl3Stream final : public Stream {
    DeviceUse use_;
    std::unique_ptr<Audio> audio_;
    Track track_;
public:
    Sdl3Stream(MIX_Mixer* mixer, std::unique_ptr<Audio> audio)
        : audio_(std::move(audio)), track_(mixer, audio_->a) {}
    bool valid() const { return track_.valid(); }
    void play() override { track_.play(); }
    void pause() override { track_.pause(); }
    void stop() override { track_.stop(); }
    State state() const override { return track_.state(); }
    void setVolume(float v) override { track_.setVolume(v); }
    void setLoop(bool l) override { track_.setLoop(l); }
    float duration() const override { return seconds(audio_->frames, audio_->spec.freq); }
    float offset() const override { return seconds(track_.position(), audio_->spec.freq); }
    void seek(float s) override
    {
        track_.seek(static_cast<long long>(static_cast<double>(s) * audio_->spec.freq + 0.5));
    }
};

class Sdl3Backend final : public Backend {
public:
    std::string playbackDevice() override { return device().available(); }

    bool probe(const std::string& path, float& out) override
    {
        if (!initialized()) return false;
        SDL_AudioSpec spec{};
        long long frames = fileFrames(path, spec);
        if (frames < 0) return false;
        out = seconds(frames, spec.freq);
        return true;
    }

    bool decode(const std::string& path, Samples& out) override
    {
        if (!initialized()) return false;
        Decoder dec(path);
        SDL_AudioSpec spec{};
        if (!dec.d || !MIX_GetAudioDecoderFormat(dec.d, &spec)) {
            report("cannot read", path);
            return false;
        }
        out.data.clear();
        if (decodeAll(dec.d, spec, &out.data) < 0) {
            report("cannot decode", path);
            return false;
        }
        out.channels = static_cast<unsigned>(spec.channels);
        out.rate = static_cast<unsigned>(spec.freq);
        return true;
    }

    std::unique_ptr<Buffer> load(const std::string& path) override
    {
        if (!initialized()) return nullptr;
        auto b = std::make_unique<Sdl3Buffer>();
        if (!b->audio.load(path, true)) return nullptr;
        return b;
    }

    std::unique_ptr<Buffer> buffer(const int16_t* samples, std::size_t count, unsigned channels,
                                   unsigned rate) override
    {
        if (!initialized() || channels == 0 || rate == 0) return nullptr;
        auto b = std::make_unique<Sdl3Buffer>();
        if (!b->audio.raw(samples, count, channels, rate)) return nullptr;
        return b;
    }

    std::unique_ptr<Voice> voice(const Buffer& buffer) override
    {
        MIX_Mixer* mixer = device().acquire();
        if (!mixer) return silent_voice();
        auto v = std::make_unique<Sdl3Voice>(mixer, static_cast<const Sdl3Buffer&>(buffer).audio.a);
        if (!v->valid()) return silent_voice();   // destroying v released the device
        return v;
    }

    std::unique_ptr<Stream> stream(const std::string& path) override
    {
        if (!initialized()) return nullptr;
        auto audio = std::make_unique<Audio>();
        if (!audio->load(path, false)) return nullptr;
        MIX_Mixer* mixer = device().acquire();
        if (!mixer) return silent_stream(seconds(audio->frames, audio->spec.freq));
        float length = seconds(audio->frames, audio->spec.freq);
        auto s = std::make_unique<Sdl3Stream>(mixer, std::move(audio));
        if (!s->valid()) return silent_stream(length);
        return s;
    }
};

} // namespace

Backend& platform_backend()
{
    static Sdl3Backend b;
    return b;
}

} // namespace mcrf::audio
