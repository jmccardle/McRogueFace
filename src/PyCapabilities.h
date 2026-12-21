#pragma once
// PyCapabilities.h -- mcrfpy.capabilities, mcrfpy.Capabilities (#732 S1): Capabilities.h in
// Python. One object, made when mcrfpy is; the type has no constructor. Every attribute is read
// live (a window manager or compositor can come and go).

#include "Common.h"
#include "Python.h"

typedef struct {
    PyObject_HEAD
} PyCapabilitiesObject;

class PyCapabilities
{
public:
    // The singleton (a new one: mcrfpy keeps the module attribute). New reference.
    static PyObject* create();
    static PyObject* repr(PyObject* self);
    static PyGetSetDef getsetters[];
    static PyMethodDef methods[];
};

namespace mcrfpydef {
    inline PyTypeObject PyCapabilitiesType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.Capabilities",
        .tp_basicsize = sizeof(PyCapabilitiesObject),
        .tp_itemsize = 0,
        .tp_repr = PyCapabilities::repr,
        .tp_flags = Py_TPFLAGS_DEFAULT,
        .tp_doc = PyDoc_STR(
            "Capabilities()\n\n"
            "What this build can do on this host, read live: mcrfpy.capabilities is the one "
            "object (the type has no constructor).\n\n"
            "Each boolean attribute is a capability; why(name) is '' when it is True, else one "
            "sentence saying why not, the same text as the RuntimeError an explicit request for "
            "it raises. report() is the text `mcrogueface --capabilities` prints. Headless, "
            "every window_* capability is False: the window styles are stored, not applied.\n\n"
            "Example:\n"
            "    caps = mcrfpy.capabilities\n"
            "    if caps.window_transparent:\n"
            "        mcrfpy.window.transparent = True\n"
            "    else:\n"
            "        print(caps.why('window_transparent'))\n"),
        .tp_methods = PyCapabilities::methods,
        .tp_getset = PyCapabilities::getsetters,
        .tp_new = nullptr,   // the singleton only
    };
}
