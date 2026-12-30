#pragma once
#include "Common.h"
#include "Python.h"
#include "Audio.h"
#include <vector>

class PySound;
class SoundBufferData;

typedef struct {
    PyObject_HEAD
    std::shared_ptr<PySound> data;
    PyObject* weakreflist;  // #725: required by the wrapper cache
} PySoundObject;

// #440: playback is owned by mcrf::audio, not by the wrapper, so a sound keeps
// playing after its last wrapper is dropped. #406: the voices come from
// mcrf::audio::backend(), which is the null device while audio is off; the settings
// below are the object's own and are applied to every voice it starts.
class PySound : public mcrf::audio::Source, public std::enable_shared_from_this<PySound>
{
private:
    struct Device {
        mcrf::audio::Backend* backend = nullptr;      // made `buffer`; makes its voices
        std::unique_ptr<mcrf::audio::Buffer> buffer;  // declared first: the voices play it
        std::unique_ptr<mcrf::audio::Voice> voice;    // the voice play()/pause()/stop() control
        std::vector<std::unique_ptr<mcrf::audio::Voice>> varied;  // play_varied() voices (#407)
    };
    Device device;  // never empty: null-device objects when there is no device

    // Replace the device objects with null-device ones (voices first: they play the buffer).
    void useSilence();
    void applySettings(mcrf::audio::Voice& v) const;

    std::string source;
    bool loaded = false;
    float duration = 0.0f;
    float volume = 100.0f;
    float pitch = 1.0f;
    bool loop = false;

    // SoundBuffer support: if created from a SoundBuffer, store reference
    std::shared_ptr<SoundBufferData> bufferData;

public:
    // The pitch range a voice plays (SDL_mixer's MIX_SetTrackFrequencyRatio, #731).
    static constexpr float kMinPitch = 0.01f;
    static constexpr float kMaxPitch = 100.0f;

    PySound(const std::string& filename);
    ~PySound() override;  // drops serial_number from the wrapper cache
    PySound(std::shared_ptr<SoundBufferData> bufData);

    // mcrf::audio::Source
    bool active() const override;
    bool idle() const override;
    PyObject* wrapper() override { return pyobject_for(shared_from_this()); }
    void releaseDevice() override;

    // Playback control. All are silent while audio is off.
    void play();
    void pause();
    void stop() override;
    // Start an extra, overlapping voice at the given pitch/volume. The object's own
    // settings are untouched. Returns false if nothing is playing (audio off).
    bool playVoice(float voicePitch, float voiceVolume);

    // Properties
    float getVolume() const;
    void setVolume(float vol);
    bool getLoop() const;
    void setLoop(bool loop);
    bool isPlaying() const;
    float getDuration() const;

    // Pitch
    float getPitch() const;
    void setPitch(float pitch);

    // Buffer data access
    std::shared_ptr<SoundBufferData> getBufferData() const { return bufferData; }

    // #725: the wrapper cache's key. A playing Sound outlives its wrapper, and
    // mcrfpy.audio.playing gives it back.
    uint64_t serial_number = 0;
    static PyObject* pyobject_for(const std::shared_ptr<PySound>& data);  // new reference

    // Python interface
    static PyObject* repr(PyObject* obj);
    static Py_hash_t hash(PyObject* obj);
    static int init(PySoundObject* self, PyObject* args, PyObject* kwds);
    static PyObject* pynew(PyTypeObject* type, PyObject* args, PyObject* kwds);
    static void dealloc(PySoundObject* self);

    // Python methods
    static PyObject* py_play(PySoundObject* self, PyObject* args);
    static PyObject* py_pause(PySoundObject* self, PyObject* args);
    static PyObject* py_stop(PySoundObject* self, PyObject* args);
    static PyObject* py_play_varied(PySoundObject* self, PyObject* args, PyObject* kwds);

    // Python getters/setters
    static PyObject* get_volume(PySoundObject* self, void* closure);
    static int set_volume(PySoundObject* self, PyObject* value, void* closure);
    static PyObject* get_loop(PySoundObject* self, void* closure);
    static int set_loop(PySoundObject* self, PyObject* value, void* closure);
    static PyObject* get_playing(PySoundObject* self, void* closure);
    static PyObject* get_duration(PySoundObject* self, void* closure);
    static PyObject* get_source(PySoundObject* self, void* closure);
    static PyObject* get_pitch(PySoundObject* self, void* closure);
    static int set_pitch(PySoundObject* self, PyObject* value, void* closure);
    static PyObject* get_buffer(PySoundObject* self, void* closure);

    static PyMethodDef methods[];
    static PyGetSetDef getsetters[];
};

namespace mcrfpydef {
    inline PyTypeObject PySoundType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.Sound",
        .tp_basicsize = sizeof(PySoundObject),
        .tp_itemsize = 0,
        .tp_dealloc = (destructor)PySound::dealloc,
        .tp_repr = PySound::repr,
        .tp_hash = PySound::hash,
        .tp_flags = Py_TPFLAGS_DEFAULT,
        .tp_doc = PyDoc_STR(
            "Sound(source, *, volume: float = 100.0, loop: bool = False, pitch: float = 1.0)\n\n"
            "Sound effect object for short audio clips.\n\n"
            "Args:\n"
            "    source: Filename string or SoundBuffer object.\n\n"
            "Keyword Args:\n"
            "    volume (float): Initial volume 0-100.\n"
            "    loop (bool): Whether to loop.\n"
            "    pitch (float): Playback pitch, 0.01 to 100 (1.0 = normal).\n\n"
            "Each keyword is applied through its property's setter, so a bad value raises as assigning it does.\n\n"
            "Properties:\n"
            "    volume (float): Volume 0-100.\n"
            "    loop (bool): Whether to loop.\n"
            "    playing (bool, read-only): True if playing.\n"
            "    duration (float, read-only): Duration in seconds.\n"
            "    source (str, read-only): Source filename.\n"
            "    pitch (float): Playback pitch (1.0 = normal).\n"
            "    buffer (SoundBuffer, read-only): The SoundBuffer, if created from one.\n"
            "\nA playing Sound plays on when it is dropped and when the scene changes: "
            "mcrfpy.audio.playing lists all that is playing, mcrfpy.audio.stop_all() stops it.\n"
        ),
        .tp_weaklistoffset = offsetof(PySoundObject, weakreflist),
        .tp_methods = PySound::methods,
        .tp_getset = PySound::getsetters,
        .tp_init = (initproc)PySound::init,
        .tp_new = PySound::pynew,
    };
}
