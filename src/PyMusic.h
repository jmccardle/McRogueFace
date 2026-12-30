#pragma once
#include "Common.h"
#include "Python.h"
#include "Audio.h"

class PyMusic;

typedef struct {
    PyObject_HEAD
    std::shared_ptr<PyMusic> data;
    PyObject* weakreflist;  // #725: required by the wrapper cache
} PyMusicObject;

// #440/#406: see PySound. `music` comes from mcrf::audio::backend() (the null device
// while audio is off, which remembers the position a game seeks to); the settings
// below are the object's own.
class PyMusic : public mcrf::audio::Source, public std::enable_shared_from_this<PyMusic>
{
private:
    std::unique_ptr<mcrf::audio::Stream> music;  // never empty
    std::string source;
    bool loaded = false;
    float duration = 0.0f;
    float volume = 100.0f;
    bool loop = false;

public:
    PyMusic(const std::string& filename);
    ~PyMusic() override;  // drops serial_number from the wrapper cache

    // mcrf::audio::Source
    bool active() const override;
    bool idle() const override;
    PyObject* wrapper() override { return pyobject_for(shared_from_this()); }
    void releaseDevice() override;

    // Playback control
    void play();
    void pause();
    void stop() override;

    // Properties
    float getVolume() const;
    void setVolume(float vol);
    bool getLoop() const;
    void setLoop(bool loop);
    bool isPlaying() const;
    float getDuration() const;
    float getPosition() const;
    void setPosition(float pos);

    // #725: the wrapper cache's key. A playing Music outlives its wrapper, and
    // mcrfpy.audio.playing gives it back.
    uint64_t serial_number = 0;
    static PyObject* pyobject_for(const std::shared_ptr<PyMusic>& data);  // new reference

    // Python interface
    static PyObject* repr(PyObject* obj);
    static Py_hash_t hash(PyObject* obj);
    static int init(PyMusicObject* self, PyObject* args, PyObject* kwds);
    static PyObject* pynew(PyTypeObject* type, PyObject* args, PyObject* kwds);
    static void dealloc(PyMusicObject* self);

    // Python methods
    static PyObject* py_play(PyMusicObject* self, PyObject* args);
    static PyObject* py_pause(PyMusicObject* self, PyObject* args);
    static PyObject* py_stop(PyMusicObject* self, PyObject* args);

    // Python getters/setters
    static PyObject* get_volume(PyMusicObject* self, void* closure);
    static int set_volume(PyMusicObject* self, PyObject* value, void* closure);
    static PyObject* get_loop(PyMusicObject* self, void* closure);
    static int set_loop(PyMusicObject* self, PyObject* value, void* closure);
    static PyObject* get_playing(PyMusicObject* self, void* closure);
    static PyObject* get_duration(PyMusicObject* self, void* closure);
    static PyObject* get_position(PyMusicObject* self, void* closure);
    static int set_position(PyMusicObject* self, PyObject* value, void* closure);
    static PyObject* get_source(PyMusicObject* self, void* closure);

    static PyMethodDef methods[];
    static PyGetSetDef getsetters[];
};

namespace mcrfpydef {
    inline PyTypeObject PyMusicType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.Music",
        .tp_basicsize = sizeof(PyMusicObject),
        .tp_itemsize = 0,
        .tp_dealloc = (destructor)PyMusic::dealloc,
        .tp_repr = PyMusic::repr,
        .tp_hash = PyMusic::hash,
        .tp_flags = Py_TPFLAGS_DEFAULT,
        .tp_doc = PyDoc_STR(
            "Music(filename: str)\n\n"
            "Streaming music for longer audio tracks: the file is read as it plays, not\n"
            "decoded into memory first (use Sound for short effects).\n\n"
            "Args:\n"
            "    filename: Path of the audio file (WAV, OGG Vorbis, FLAC or MP3).\n\n"
            "Raises:\n"
            "    RuntimeError: The file cannot be opened or decoded.\n\n"
            "Properties:\n"
            "    volume (float): Volume 0-100.\n"
            "    loop (bool): Whether to loop.\n"
            "    playing (bool, read-only): True if playing.\n"
            "    duration (float, read-only): Duration in seconds.\n"
            "    position (float): Playback position in seconds; set it to seek.\n"
            "    source (str, read-only): Source filename.\n"
            "\nA playing Music plays on when it is dropped and when the scene changes: "
            "mcrfpy.audio.playing lists all that is playing, mcrfpy.audio.stop_all() stops it.\n"
        ),
        .tp_weaklistoffset = offsetof(PyMusicObject, weakreflist),
        .tp_methods = PyMusic::methods,
        .tp_getset = PyMusic::getsetters,
        .tp_init = (initproc)PyMusic::init,
        .tp_new = PyMusic::pynew,
    };
}
