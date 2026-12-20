#include "PyShader.h"
#include "Display.h"
#include "McRFPy_API.h"
#include "McRFPy_Doc.h"
#include "GameEngine.h"
#include "Resources.h"
#include "PyUniformCollection.h"
#include "render/RenderContext.h"
#include "render/ShaderDialect.h"
#include <sstream>

// Static clock for time uniform
static mcrf::Clock shader_engine_clock;
static mcrf::Clock shader_frame_clock;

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
        new (&self->program) mcrf::render::Shader();
        new (&self->own_uniforms) std::vector<mcrf::render::Uniform>();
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

    // Destroy C++ objects (the program: at once on the device thread, else queued, #755)
    self->program.~Shader();
    self->own_uniforms.~vector();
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
    // #731: the engine dialect on every device; an old-dialect construct is a source error,
    // reported before anything is compiled (and whatever the device), never translated.
    if (auto old = mcrf::render::oldShaderConstruct(source)) {
        PyErr_Format(PyExc_ValueError, "Shader(): %s", old->c_str());
        return -1;
    }
    if (!mcrf::require_display_py("Shader()")) return -1;  // #451: compiled on the GPU

    mcrf::render::RenderDevice* device = mcrf::render::currentDevice();
    if (!device || !Resources::game) {
        PyErr_SetString(PyExc_RuntimeError, "Shader(): there is no render device to compile it on");
        return -1;
    }
    // Check if shaders are available (caps() may be asked on any thread)
    if (!device->caps().shaders) {
        PyErr_SetString(PyExc_RuntimeError, device->caps().rasterizer
            ? "Shaders are not available on this system (no GPU support or OpenGL too old)"
            : "Shaders are not available: this build has no rasterizer (the null backend)");
        return -1;
    }

    // #755 S6: compiled on the device thread (for a mcrfpy.lock() holder, by the main thread
    // while it waits), so a compile error is still this call's ValueError.
    const std::string src(source);
    mcrf::render::Shader compiled;
    const bool ok = Resources::game->runOnDeviceThread("Shader()", [&] {
        try {
            compiled = mcrf::render::Shader::create(src);
            return true;
        } catch (const mcrf::render::ShaderError& e) {
            PyErr_Format(PyExc_ValueError, "Shader compilation failed: %s", e.what());
        } catch (const mcrf::render::DeviceError& e) {
            PyErr_Format(PyExc_RuntimeError, "Shader(): %s", e.what());
        }
        return false;
    });
    if (!ok) {
        // A re-run __init__ that failed leaves no program, as before #755 S6.
        self->program.reset();
        self->own_uniforms.clear();
        return -1;
    }

    // Store source and dynamic flag; a re-run __init__ starts with no uniforms of its own
    // (a new program had none).
    self->fragment_source = source;
    self->dynamic = (bool)dynamic;
    self->program = std::move(compiled);
    self->own_uniforms.clear();
    return 0;
}

// Repr
PyObject* PyShader::repr(PyObject* obj)
{
    PyShaderObject* self = (PyShaderObject*)obj;
    std::ostringstream ss;
    ss << "<Shader";
    if (self->program) {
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
    return PyBool_FromLong(bool(self->program));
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

    if (!self->program) {
        PyErr_SetString(PyExc_RuntimeError, "Shader is not valid");
        return NULL;
    }
    // #755 S6: kept with the shader and snapshotted into every draw with it (drawUniforms),
    // as the value it set on the shared program used to stay for every later draw.
    mcrf::render::Uniform u;
    u.name = mcrf::render::internUniform(name);
    u.count = static_cast<std::uint8_t>(count);
    for (int i = 0; i < 4; ++i) u.v[i] = v[i];
    for (auto& own : self->own_uniforms) {
        if (own.name == u.name) {
            own = u;
            Py_RETURN_NONE;
        }
    }
    self->own_uniforms.push_back(u);
    Py_RETURN_NONE;
}

// #755 S6: see PyShader.h.
mcrf::render::UniformSpan PyShader::drawUniforms(mcrf::render::RenderContext& ctx,
                                                 const PyShaderObject& shader,
                                                 mcrf::Vector2f resolution,
                                                 const UniformCollection* uniforms)
{
    using mcrf::render::Uniform;
    static const std::uint32_t kTime = mcrf::render::internUniform("time");
    static const std::uint32_t kDeltaTime = mcrf::render::internUniform("delta_time");
    static const std::uint32_t kResolution = mcrf::render::internUniform("resolution");
    static const std::uint32_t kMouse = mcrf::render::internUniform("mouse");
    auto one = [](std::uint32_t name, float x) { Uniform u; u.name = name; u.count = 1; u.v[0] = x; return u; };
    auto two = [](std::uint32_t name, mcrf::Vector2f p) {
        Uniform u; u.name = name; u.count = 2; u.v[0] = p.x; u.v[1] = p.y; return u;
    };

    // Built here first, then copied into the arena in one piece: evaluating a binding runs
    // Python, which may render (a snapshot) and add its own spans to the arena meanwhile.
    std::vector<Uniform> values(shader.own_uniforms);

    // Time uniforms. delta_time is the time since the previous shader draw (of any drawable),
    // as it was before #755 S6.
    values.push_back(one(kTime, shader_engine_clock.elapsedSeconds()));
    values.push_back(one(kDeltaTime, shader_frame_clock.restart()));

    // Resolution
    values.push_back(two(kResolution, resolution));

    // Mouse: the engine's pointer (#601), in game coordinates (origin top-left, y down) --
    // what mcrfpy.Mouse.pos and click handlers report, real or injected, headless included.
    // Never polled from the hardware: that was window pixels, wrong under letterboxing or
    // resolution scaling, and (0, 0) headless.
    mcrf::Vector2f mouse(0.f, 0.f);
    if (Resources::game) mouse = Resources::game->pointerPosition();
    values.push_back(two(kMouse, mouse));

    // The drawable's own uniforms (static values and bindings), last.
    if (uniforms) uniforms->snapshot(values);

    return ctx.uniforms(values);
}
