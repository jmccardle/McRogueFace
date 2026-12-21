#pragma once
// Audio.h -- the engine's ownership of audio playback (#440, #406, #400).
//
// Three jobs, all of which used to be nobody's:
//
//   * Fire-and-forget playback. `mcrfpy.Sound("hit.wav").play()` drops its only
//     wrapper at once. A playing Sound or Music is retained here until it stops, so
//     the C++ object (and its device resources) outlives the wrapper exactly as long
//     as it is audible. Released by sweep(), once per simulation frame.
//   * Audio off (--audio-off, --headless). No device resource is ever created: Sound,
//     Music and SoundBuffer load and report metadata, and play() is a no-op. backend()
//     is then the null device (audio/AudioBackend.h), so the objects hold silent
//     voices and never ask whether audio is on.
//   * Closing the device. Every object holding device resources is tracked, and
//     shutdown() (part of McRFPy_API::release_python_references(), so it runs on
//     sys.exit() too) destroys them all before the interpreter and the process end, so
//     no device is left open for an atexit cleanup to race on.

#include "audio/AudioBackend.h"
#include <memory>
#include <string>

namespace mcrf::audio {

// An object that may hold device resources (a backend Buffer, Voice or Stream).
class Source {
public:
    Source();
    virtual ~Source();
    Source(const Source&) = delete;
    Source& operator=(const Source&) = delete;

    // True while any of its voices is audible. Paused does not count: a paused,
    // otherwise unreferenced object could never be resumed, so it is not retained.
    virtual bool active() const = 0;
    // Destroy every device resource (stops playback), keeping null-device stand-ins
    // so the object stays usable. Called by shutdown().
    virtual void releaseDevice() = 0;
};

// Set from McRogueFaceConfig::audio_enabled before any Python runs.
void configure(bool enabled);

// May a Source create device resources? False when audio is off, and after shutdown().
bool enabled();

// Where a Source gets its objects: platform_backend() while enabled(), else
// null_backend(). Its file functions (probe, decode) never open the device.
Backend& backend();

// Keep `src` alive until it stops playing. Idempotent. Call after starting playback.
void retain(std::shared_ptr<Source> src);

// Release retained sources that have stopped. Runs where Python may run (the GIL is
// held): dropping the last reference can free a SoundBuffer, whose destructor
// touches the wrapper cache.
void sweep();

// get_metrics(): Sound/Music objects alive, and those of them retained by playback.
std::size_t live_count();
std::size_t retained_count();

// Destroy every Source's device resources, refuse new ones, and release the retained
// sources. Runs while the interpreter is alive, before Py_Finalize (#468): releasing a
// retained Sound frees its SoundBuffer, which touches the wrapper cache.
void shutdown();

} // namespace mcrf::audio
