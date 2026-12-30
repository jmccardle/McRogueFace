#pragma once
// Audio.h -- the engine's ownership of audio playback (#440, #406, #400).
//
// Four jobs, all of which used to be nobody's:
//
//   * Fire-and-forget playback. `mcrfpy.Sound("hit.wav").play()` drops its only
//     wrapper at once. A playing Sound or Music is retained here until it stops, so
//     the C++ object (and its device resources) outlives the wrapper exactly as long
//     as it is audible. Released by sweep(), once per simulation frame.
//   * Finding what plays (#725, #626). playing() lists the retained sources and stop_all()
//     stops them: mcrfpy.audio (PyAudio.cpp), the way to a sound no Python reference holds.
//   * Audio off (--audio-off, --headless). No device resource is ever created: Sound,
//     Music and SoundBuffer load and report metadata, and play() is a no-op. backend()
//     is then the null device (audio/AudioBackend.h), so the objects hold silent
//     voices and never ask whether audio is on.
//   * Closing the device. Every object holding device resources is tracked, and
//     shutdown() (part of McRFPy_API::release_python_references(), so it runs on
//     sys.exit() too) destroys them all before the interpreter and the process end, so
//     no device is left open for an atexit cleanup to race on.

#include "Common.h"
#include "Python.h"
#include "audio/AudioBackend.h"
#include <memory>
#include <string>
#include <vector>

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
    // True when no voice is playing or paused: stop() would do nothing.
    virtual bool idle() const = 0;
    // Stop every voice, and rewind.
    virtual void stop() = 0;
    // THE Python wrapper of this object (mcrf::cached_wrapper): new reference, or nullptr with an error set.
    virtual PyObject* wrapper() = 0;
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

// Keep `src` alive until it stops playing, as the most recently started one. Call after
// starting playback.
void retain(std::shared_ptr<Source> src);

// Release retained sources that have stopped. Runs where Python may run (the GIL is
// held): dropping the last reference can free a SoundBuffer, whose destructor
// touches the wrapper cache.
void sweep();

// The sources playing now, the least recently started first. (A source that ended since the
// last sweep() is retained but not listed.)
std::vector<std::shared_ptr<Source>> playing();

// Stop every source that is playing or paused, retained or not, and release the retained
// ones at once (sweep()). Returns how many it stopped. The GIL is held, as for sweep().
std::size_t stop_all();

// get_metrics(): Sound/Music objects alive, and those of them retained by playback.
std::size_t live_count();
std::size_t retained_count();

// Destroy every Source's device resources, refuse new ones, and release the retained
// sources. Runs while the interpreter is alive, before Py_Finalize (#468): releasing a
// retained Sound frees its SoundBuffer, which touches the wrapper cache.
void shutdown();

} // namespace mcrf::audio
