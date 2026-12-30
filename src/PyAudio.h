#pragma once
// PyAudio.h -- mcrfpy.audio, mcrfpy.Audio (#725, #626): what is playing, and stopping it. The
// playback itself is Audio.h's; this is its Python face. The type has no constructor:
// mcrfpy.audio is the one instance, made when mcrfpy is.

#include "Common.h"
#include "Python.h"

typedef struct {
    PyObject_HEAD
} PyAudioObject;

class PyAudio
{
public:
    // The singleton (a new one: mcrfpy keeps the module attribute). New reference.
    static PyObject* create();
    static PyObject* repr(PyObject* self);

    static PyObject* get_playing(PyObject* self, void* closure);
    static PyObject* stop_all(PyObject* self, PyObject* args);

    static PyMethodDef methods[];
    static PyGetSetDef getsetters[];
};

namespace mcrfpydef {
    inline PyTypeObject PyAudioType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.Audio",
        .tp_basicsize = sizeof(PyAudioObject),
        .tp_itemsize = 0,
        .tp_repr = PyAudio::repr,
        .tp_flags = Py_TPFLAGS_DEFAULT,
        .tp_doc = PyDoc_STR(
            "Everything that is playing, whether or not the game kept a reference to it. Not "
            "constructed: mcrfpy.audio is the one instance.\n\n"
            "A playing Sound or Music plays on when the game drops it, and when the scene "
            "changes: the engine stops nothing by itself. This is how to find it and stop it.\n\n"
            "Properties:\n"
            "    playing (tuple, read-only): The Sound and Music objects playing now.\n\n"
            "Example:\n"
            "    mcrfpy.audio.stop_all()                 # silence\n"
            "    for s in mcrfpy.audio.playing:          # or only some of it\n"
            "        if isinstance(s, mcrfpy.Sound) and s.loop:\n"
            "            s.stop()\n"),
        .tp_methods = PyAudio::methods,
        .tp_getset = PyAudio::getsetters,
        .tp_new = nullptr,   // the singleton only
    };
}
