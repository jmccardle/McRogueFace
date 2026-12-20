#pragma once
#include "Common.h"
#include "Python.h"
#include "InputEvent.h"

class PyCallable
{
protected:
    PyObject* target;
    
public:
    PyCallable(PyObject*);
    PyCallable(const PyCallable& other);
    PyCallable& operator=(const PyCallable& other);
    ~PyCallable();
    PyObject* call(PyObject*, PyObject*);
    bool isNone() const;
    PyObject* borrow() const { return target; }
};

class PyClickCallable: public PyCallable
{
public:
    // #730: called by UIDrawable::pythonInput / UIGridView::fireCellClick, which build the
    // arguments and read the return value (mcrf::input_result).
    PyObject* borrow();
    PyClickCallable(PyObject*);
    PyClickCallable();
    PyClickCallable(const PyClickCallable& other) : PyCallable(other) {}
    PyClickCallable& operator=(const PyClickCallable& other) { 
        PyCallable::operator=(other); 
        return *this; 
    }
};

class PyKeyCallable: public PyCallable
{
public:
    // #730: scene.on_key(key, action) for a key event; truthy consumes (mcrf::input_result).
    mcrf::InputResult call(const mcrf::InputEvent& ev);
    //PyObject* borrow(); // not yet implemented
    PyKeyCallable(PyObject*);
    PyKeyCallable();
};

// #495 - Text-entry callback: receives one str (UTF-8 decoded) per typed code point
class PyTextCallable: public PyCallable
{
public:
    // #730: scene.on_text(text); truthy consumes (mcrf::input_result).
    mcrf::InputResult call(const std::string& utf8);
    PyTextCallable(PyObject*);
    PyTextCallable();
};

// #230 - Hover callbacks (on_enter, on_exit, on_move) take only position
class PyHoverCallable: public PyCallable
{
public:
    void call(mcrf::Vector2f mousepos);
    PyObject* borrow();
    PyHoverCallable(PyObject*);
    PyHoverCallable();
    PyHoverCallable(const PyHoverCallable& other) : PyCallable(other) {}
    PyHoverCallable& operator=(const PyHoverCallable& other) {
        PyCallable::operator=(other);
        return *this;
    }
};

// #230 - Cell hover callbacks (on_cell_enter, on_cell_exit) take only cell position
class PyCellHoverCallable: public PyCallable
{
public:
    void call(mcrf::Vector2i cellpos);
    PyObject* borrow();
    PyCellHoverCallable(PyObject*);
    PyCellHoverCallable();
    PyCellHoverCallable(const PyCellHoverCallable& other) : PyCallable(other) {}
    PyCellHoverCallable& operator=(const PyCellHoverCallable& other) {
        PyCallable::operator=(other);
        return *this;
    }
};
