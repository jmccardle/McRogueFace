#pragma once
// AudioBackend.h -- the engine's audio interface (#755).
//
// Audio.h owns playback (retain, sweep, shutdown; #440, #406, #400). This header is
// what that ownership drives: decoded PCM, device buffers, voices that play a buffer,
// and streams that play a file. A backend implements it; engine code never names the
// backend's own types.
//
//   * backend/<name>/  -- the device backend (`platform_backend()`).
//     backend/sdl3/Sdl3Audio.cpp is SDL_mixer 3 (#731), desktop and web;
//     backend/null/NullAudioBackend.cpp (the null build) has no device and no decoder.
//   * audio/NullAudio.cpp  -- the null device, used while audio is off and after
//     shutdown(): silent voices and streams that keep their settings, built on the
//     device backend's file functions (probe, decode), which open no device.
//
// mcrf::audio::backend() (Audio.h) picks one of the two; nothing else asks whether
// audio is on.
//
// Conventions: volume is 0..100, pitch is a multiplier (1 = normal), times are seconds.
// Failure to read a file is a return value (false / nullptr); the binding raises.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace mcrf::audio {

// Interleaved signed 16-bit PCM.
struct Samples {
    std::vector<int16_t> data;
    unsigned channels = 0;
    unsigned rate = 0;
};

enum class State { Stopped, Paused, Playing };

// Something that plays: a voice on a buffer, or a stream. Settings apply live.
class Playback {
public:
    virtual ~Playback() = default;
    virtual void play() = 0;   // from the start, or resume if paused
    virtual void pause() = 0;
    virtual void stop() = 0;   // and rewind
    virtual State state() const = 0;
    bool playing() const { return state() == State::Playing; }
    virtual void setVolume(float volume) = 0;
    virtual void setLoop(bool loop) = 0;
};

// Plays a Buffer. Many voices may share one buffer (overlapping play_varied()).
class Voice : public Playback {
public:
    virtual void setPitch(float pitch) = 0;
};

// Audio held in device memory. Must outlive every Voice made from it.
class Buffer {
public:
    virtual ~Buffer() = default;
    virtual float duration() const = 0;
};

// A file played as it is read (music).
class Stream : public Playback {
public:
    virtual float duration() const = 0;
    virtual float offset() const = 0;
    virtual void seek(float seconds) = 0;
};

class Backend {
public:
    virtual ~Backend() = default;

    // -- File functions. These never open the device, in any backend. --
    // Is `path` a readable audio file? Sets its duration.
    virtual bool probe(const std::string& path, float& seconds) = 0;
    // Decode the whole file to PCM.
    virtual bool decode(const std::string& path, Samples& out) = 0;

    // -- Device objects. nullptr when the file cannot be read. --
    virtual std::unique_ptr<Buffer> load(const std::string& path) = 0;
    virtual std::unique_ptr<Buffer> buffer(const int16_t* samples, std::size_t count,
                                           unsigned channels, unsigned rate) = 0;
    virtual std::unique_ptr<Voice> voice(const Buffer& buffer) = 0;
    virtual std::unique_ptr<Stream> stream(const std::string& path) = 0;

    // #732 S1 (mcrfpy.capabilities.audio_device): "" when a playback device is there to open,
    // else why not. Opens no device (it may start and stop the audio subsystem to ask).
    virtual std::string playbackDevice() = 0;
};

// The device backend this build links (defined in backend/<name>/). Constructing it
// opens nothing; its device objects open the device on first use.
Backend& platform_backend();

// The null device (audio/NullAudio.cpp): what a Source holds while audio is off or after
// shutdown(). Its file functions are the device backend's.
Backend& null_backend();
std::unique_ptr<Buffer> silent_buffer(float seconds);
std::unique_ptr<Voice> silent_voice();
std::unique_ptr<Stream> silent_stream(float seconds);

} // namespace mcrf::audio
