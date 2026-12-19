#pragma once
// #730: mcrfpy._native_probe (tests only): see NativeProbe.cpp.
#include "Python.h"

namespace mcrf {
namespace widgets {
PyObject* native_probe(PyObject* self, PyObject* args);
}
}
