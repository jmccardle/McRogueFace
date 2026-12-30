// PyAudio.cpp -- PyAudio.h (#725, #626).

#include "PyAudio.h"
#include "Audio.h"
#include "McRFPy_Doc.h"
#include "PyWrap.h"

PyObject* PyAudio::create()
{
    return PyType_GenericAlloc(&mcrfpydef::PyAudioType, 0);
}

PyObject* PyAudio::repr(PyObject*)
{
    return PyUnicode_FromFormat("<Audio: %zu playing>", mcrf::audio::playing().size());
}

PyObject* PyAudio::get_playing(PyObject*, void*)
{
    // Held here: making a wrapper may run the GC, and so Python code that stops one of them.
    const auto sources = mcrf::audio::playing();
    mcrf::PyRef out(PyTuple_New(static_cast<Py_ssize_t>(sources.size())));
    if (!out) return nullptr;
    for (std::size_t i = 0; i < sources.size(); ++i) {
        PyObject* wrapper = sources[i]->wrapper();
        if (!wrapper) return nullptr;
        PyTuple_SET_ITEM(out.get(), static_cast<Py_ssize_t>(i), wrapper);
    }
    return out.release();
}

PyObject* PyAudio::stop_all(PyObject*, PyObject*)
{
    return PyLong_FromSize_t(mcrf::audio::stop_all());
}

PyMethodDef PyAudio::methods[] = {
    {"stop_all", (PyCFunction)PyAudio::stop_all, METH_NOARGS,
     MCRF_METHOD(Audio, stop_all,
         MCRF_SIG("()", "int"),
         MCRF_DESC("Stop every Sound and Music that is playing or paused, and rewind it, whether or "
                   "not the game kept a reference to it."),
         MCRF_RETURNS("int: how many it stopped, paused ones included (0 when audio is off: nothing plays then)")
         MCRF_NOTE("The engine never calls this: audio plays on across a scene change. Call it "
                   "from the scene's on_exit to silence a scene that is left.")
     )},
    {NULL}
};

PyGetSetDef PyAudio::getsetters[] = {
    {"playing", (getter)PyAudio::get_playing, NULL,
     MCRF_PROPERTY(playing,
         "(tuple[Sound | Music, ...], read-only) The Sound and Music objects playing now, the most "
         "recently started last. They are the game's own objects (`music in mcrfpy.audio.playing`), "
         "and include ones it kept no reference to and a Sound whose play_varied() voices are "
         "sounding. A paused one is not listed: keep a reference to resume it. Empty when audio is off."
     ), NULL},
    {NULL}
};
