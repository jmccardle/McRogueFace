#include "PyShader.h"
#include "Display.h"
#include "McRFPy_API.h"
#include "McRFPy_Doc.h"
#include "GameEngine.h"
#include "Resources.h"
#include <sstream>

// Static clock for time uniform
static sf::Clock shader_engine_clock;
static sf::Clock shader_frame_clock;

// Python method and getset definitions
PyGetSetDef PyShader::getsetters[] = {
    {"dynamic", (getter)PyShader::get_dynamic, (setter)PyShader::set_dynamic,
     MCRF_PROPERTY(dynamic,
         "Whether this shader uses time-varying effects (bool). "
         "Dynamic shaders invalidate parent caches each frame."), NULL},
    {"source", (getter)PyShader::get_source, NULL,
     MCRF_PROPERTY(source,
         "The GLSL fragment shader source code (str, read-only)."), NULL},
    {"is_valid", (getter)PyShader::get_is_valid, NULL,
     MCRF_PROPERTY(is_valid,
         "True if the shader compiled successfully (bool, read-only)."), NULL},
    {NULL}
};

PyMethodDef PyShader::methods[] = {
    {"set_uniform", (PyCFunction)PyShader::set_uniform, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Shader, set_uniform,
         MCRF_SIG("(name: str, value: float|tuple)", "None"),
         MCRF_DESC("Set a custom uniform value on this shader."),
         MCRF_ARGS_START
         MCRF_ARG("name", "Uniform variable name in the shader")
         MCRF_ARG("value", "Float, vec2 (2-tuple), vec3 (3-tuple), or vec4 (4-tuple)")
         MCRF_RAISES("ValueError", "If uniform type cannot be determined")
         MCRF_NOTE("Engine uniforms (time, resolution, etc.) are set automatically")
     )},
    {NULL}
};

// Constructor
PyObject* PyShader::pynew(PyTypeObject* type, PyObject* args, PyObject* kwds)
{
    PyShaderObject* self = (PyShaderObject*)type->tp_alloc(type, 0);
    if (self) {
        self->shader = nullptr;
        self->dynamic = false;
        self->weakreflist = NULL;
        new (&self->fragment_source) std::string();
    }
    return (PyObject*)self;
}

// Destructor
void PyShader::dealloc(PyShaderObject* self)
{
    // Clear weak references
    if (self->weakreflist) {
        PyObject_ClearWeakRefs((PyObject*)self);
    }

    // Destroy C++ objects
    self->shader.reset();
    self->fragment_source.~basic_string();

    // Free Python object
    Py_TYPE(self)->tp_free((PyObject*)self);
}

// Initializer
int PyShader::init(PyShaderObject* self, PyObject* args, PyObject* kwds)
{
    static const char* keywords[] = {"fragment_source", "dynamic", nullptr};
    const char* source = nullptr;
    int dynamic = 0;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "s|p", const_cast<char**>(keywords),
                                     &source, &dynamic)) {
        return -1;
    }
    if (!mcrf::require_display_py("Shader()")) return -1;  // #451: compiled on the GPU

    // Check if shaders are available
    if (!sf::Shader::isAvailable()) {
        PyErr_SetString(PyExc_RuntimeError,
            "Shaders are not available on this system (no GPU support or OpenGL too old)");
        return -1;
    }

    // Store source and dynamic flag
    self->fragment_source = source;
    self->dynamic = (bool)dynamic;

    // Create and compile the shader
    self->shader = std::make_shared<sf::Shader>();

    // Capture sf::err() output during shader compilation
    std::streambuf* oldBuf = sf::err().rdbuf();
    std::ostringstream errStream;
    sf::err().rdbuf(errStream.rdbuf());

    bool success = self->shader->loadFromMemory(source, sf::Shader::Fragment);

    // Restore sf::err() and check for errors
    sf::err().rdbuf(oldBuf);

    if (!success) {
        std::string error_msg = errStream.str();
        if (error_msg.empty()) {
            error_msg = "Shader compilation failed (unknown error)";
        }
        PyErr_Format(PyExc_ValueError, "Shader compilation failed: %s", error_msg.c_str());
        self->shader.reset();
        return -1;
    }

    return 0;
}

// Repr
PyObject* PyShader::repr(PyObject* obj)
{
    PyShaderObject* self = (PyShaderObject*)obj;
    std::ostringstream ss;
    ss << "<Shader";
    if (self->shader) {
        ss << " valid";
    } else {
        ss << " invalid";
    }
    if (self->dynamic) {
        ss << " dynamic";
    }
    ss << ">";
    return PyUnicode_FromString(ss.str().c_str());
}

// Property: dynamic
PyObject* PyShader::get_dynamic(PyShaderObject* self, void* closure)
{
    return PyBool_FromLong(self->dynamic);
}

int PyShader::set_dynamic(PyShaderObject* self, PyObject* value, void* closure)
{
    if (!PyBool_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "dynamic must be a boolean");
        return -1;
    }
    const int truth_ = PyObject_IsTrue(value);
    if (truth_ < 0) return -1;
    self->dynamic = truth_ != 0;
    return 0;
}

// Property: source (read-only)
PyObject* PyShader::get_source(PyShaderObject* self, void* closure)
{
    return PyUnicode_FromString(self->fragment_source.c_str());
}

// Property: is_valid (read-only)
PyObject* PyShader::get_is_valid(PyShaderObject* self, void* closure)
{
    return PyBool_FromLong(self->shader != nullptr);
}

// Method: set_uniform
PyObject* PyShader::set_uniform(PyShaderObject* self, PyObject* args, PyObject* kwds)
{
    static const char* keywords[] = {"name", "value", nullptr};
    const char* name = nullptr;
    PyObject* value = nullptr;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "sO", const_cast<char**>(keywords),
                                     &name, &value)) {
        return NULL;
    }

    // #558: convert the value into locals FIRST (PyFloat_AsDouble runs __float__ on an int subclass
    // or a tuple item -- user code that can re-run __init__ and release the shader), THEN check the
    // shader and set the uniform.
    float v[4] = {0, 0, 0, 0};
    int count = 0;
    if (PyFloat_Check(value) || PyLong_Check(value)) {
        v[0] = (float)PyFloat_AsDouble(value);
        if (PyErr_Occurred()) return NULL;
        count = 1;
    }
    else if (PyTuple_Check(value)) {
        Py_ssize_t size = PyTuple_Size(value);
        if (size < 2 || size > 4) {
            PyErr_Format(PyExc_ValueError,
                "Tuple must have 2, 3, or 4 elements for vec2/vec3/vec4, got %zd", size);
            return NULL;
        }
        for (Py_ssize_t i = 0; i < size; i++) {
            v[i] = (float)PyFloat_AsDouble(PyTuple_GetItem(value, i));
        }
        if (PyErr_Occurred()) return NULL;
        count = (int)size;
    }
    else {
        PyErr_SetString(PyExc_TypeError,
            "Uniform value must be a float or tuple of 2-4 floats");
        return NULL;
    }

    if (!self->shader) {
        PyErr_SetString(PyExc_RuntimeError, "Shader is not valid");
        return NULL;
    }
    switch (count) {
        case 1: self->shader->setUniform(name, v[0]); break;
        case 2: self->shader->setUniform(name, sf::Glsl::Vec2(v[0], v[1])); break;
        case 3: self->shader->setUniform(name, sf::Glsl::Vec3(v[0], v[1], v[2])); break;
        default: self->shader->setUniform(name, sf::Glsl::Vec4(v[0], v[1], v[2], v[3])); break;
    }

    Py_RETURN_NONE;
}

// Static helper: apply engine-provided uniforms
void PyShader::applyEngineUniforms(sf::Shader& shader, mcrf::Vector2f resolution)
{
    // Time uniforms
    shader.setUniform("time", shader_engine_clock.getElapsedTime().asSeconds());
    shader.setUniform("delta_time", shader_frame_clock.restart().asSeconds());

    // Resolution
    shader.setUniform("resolution", resolution);

    // Mouse: the engine's pointer (#601), in game coordinates (origin top-left, y down) --
    // what mcrfpy.Mouse.pos and click handlers report, real or injected, headless included.
    // Never polled from the hardware: that was window pixels, wrong under letterboxing or
    // resolution scaling, and (0, 0) headless.
    mcrf::Vector2f mouse(0.f, 0.f);
    if (Resources::game) mouse = Resources::game->pointerPosition();
    shader.setUniform("mouse", mouse);

    // CurrentTexture is handled by SFML automatically when drawing
    shader.setUniform("texture", sf::Shader::CurrentTexture);
}

// Static helper: check availability
bool PyShader::isAvailable()
{
    return sf::Shader::isAvailable();
}
