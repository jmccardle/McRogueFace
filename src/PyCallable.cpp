#include "PyCallable.h"
#include "PyWrap.h"
#include "McRFPy_API.h"
#include "GameEngine.h"
#include "PyVector.h"
#include "PyMouseButton.h"
#include "PyInputState.h"
#include "PyKey.h"
#include "InputRouter.h"

PyCallable::PyCallable(PyObject* _target)
{
    target = Py_XNewRef(_target);
}

PyCallable::PyCallable(const PyCallable& other)
{
    target = Py_XNewRef(other.target);
}

PyCallable& PyCallable::operator=(const PyCallable& other)
{
    if (this != &other) {
        PyObject* old_target = target;
        target = Py_XNewRef(other.target);
        Py_XDECREF(old_target);
    }
    return *this;
}

PyCallable::~PyCallable()
{
    // #468: an owner destroyed after Py_Finalize (none should hold a callback by then)
    // must not touch the freed interpreter.
    if (target && mcrf::python_alive())
        Py_DECREF(target);
}

PyObject* PyCallable::call(PyObject* args, PyObject* kwargs)
{
    return PyObject_Call(target, args, kwargs);
}

bool PyCallable::isNone() const
{
    return (target == Py_None || target == NULL);
}


PyClickCallable::PyClickCallable(PyObject* _target)
: PyCallable(_target)
{}

PyClickCallable::PyClickCallable()
: PyCallable(Py_None)
{}

PyObject* PyClickCallable::borrow()
{
    return target;
}

PyKeyCallable::PyKeyCallable(PyObject* _target)
: PyCallable(_target)
{}

PyKeyCallable::PyKeyCallable()
: PyCallable(Py_None)
{}

mcrf::InputResult PyKeyCallable::call(const mcrf::InputEvent& ev)
{
    if (target == Py_None || target == NULL) return mcrf::InputResult::Pass;
    mcrf::PyRef args{mcrf::key_args(ev)};   // #734: released here
    if (!args) return mcrf::InputResult::Pass;   // reported: an engine error, not the handler's
    return mcrf::input_result(PyCallable::call(args.get(), NULL), "Key");   // #734: the result too
}

// #495 - PyTextCallable: scene.on_text(text: str)
PyTextCallable::PyTextCallable(PyObject* _target)
: PyCallable(_target)
{}

PyTextCallable::PyTextCallable()
: PyCallable(Py_None)
{}

mcrf::InputResult PyTextCallable::call(const std::string& utf8)
{
    if (target == Py_None || target == NULL) return mcrf::InputResult::Pass;

    mcrf::PyRef text(PyUnicode_DecodeUTF8(utf8.data(), utf8.size(), "strict"));
    mcrf::PyRef args(text ? PyTuple_Pack(1, text.get()) : NULL);
    if (!args) {
        mcrf::print_callback_error("Text");
        return mcrf::InputResult::Failed;
    }
    return mcrf::input_result(PyCallable::call(args.get(), NULL), "Text");
}

// #230 - PyHoverCallable implementation (position-only for on_enter/on_exit/on_move)
PyHoverCallable::PyHoverCallable(PyObject* _target)
: PyCallable(_target)
{}

PyHoverCallable::PyHoverCallable()
: PyCallable(Py_None)
{}

void PyHoverCallable::call(mcrf::Vector2f mousepos)
{
    if (target == Py_None || target == NULL) return;

    // Create a Vector object for the position
    PyObject* pos = PyObject_CallFunction((PyObject*)&mcrfpydef::PyVectorType, "ff", mousepos.x, mousepos.y);
    if (!pos) {
        std::cerr << "Failed to create Vector object for hover callback" << std::endl;
        PyErr_Print();
        PyErr_Clear();
        return;
    }

    // #230 - Hover callbacks take only (pos), not (pos, button, action)
    PyObject* args = Py_BuildValue("(O)", pos);
    Py_DECREF(pos);

    PyObject* retval = PyCallable::call(args, NULL);
    Py_DECREF(args);
    if (!retval)
        mcrf::print_callback_error("Hover");
    else
        Py_DECREF(retval);   // #730: hover returns are not read
}

PyObject* PyHoverCallable::borrow()
{
    return target;
}

// #230 - PyCellHoverCallable implementation (cell position-only for on_cell_enter/on_cell_exit)
PyCellHoverCallable::PyCellHoverCallable(PyObject* _target)
: PyCallable(_target)
{}

PyCellHoverCallable::PyCellHoverCallable()
: PyCallable(Py_None)
{}

void PyCellHoverCallable::call(mcrf::Vector2i cellpos)
{
    if (target == Py_None || target == NULL) return;

    // Create a Vector object for the cell position
    PyObject* pos = PyObject_CallFunction((PyObject*)&mcrfpydef::PyVectorType, "ii", cellpos.x, cellpos.y);
    if (!pos) {
        std::cerr << "Failed to create Vector object for cell hover callback" << std::endl;
        PyErr_Print();
        PyErr_Clear();
        return;
    }

    // #230 - Cell hover callbacks take only (cell_pos), not (cell_pos, button, action)
    PyObject* args = Py_BuildValue("(O)", pos);
    Py_DECREF(pos);

    PyObject* retval = PyCallable::call(args, NULL);
    Py_DECREF(args);
    if (!retval)
        mcrf::print_callback_error("Cell hover");
    else
        Py_DECREF(retval);   // #730: hover returns are not read
}

PyObject* PyCellHoverCallable::borrow()
{
    return target;
}
