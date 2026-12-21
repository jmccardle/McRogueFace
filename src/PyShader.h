#pragma once
#include "Common.h"
#include "Python.h"
#include "render/Texture.h"   // render::Shader
#include "McRFPy_Doc.h"
#include <vector>

// Forward declarations
class UIDrawable;
class UniformCollection;
namespace mcrf::render { class RenderContext; }

// Python object structure for Shader. #755 S6: the program is a device shader (render::Shader,
// an RAII handle); the values set with set_uniform are kept here and go into every draw's
// uniform snapshot (drawUniforms), never into the program object between draws.
// tp_alloc'd (zero-filled): the C++ members are placement-new'd in pynew, destroyed in dealloc.
typedef struct PyShaderObjectStruct {
    PyObject_HEAD
    mcrf::render::Shader program;        // null until __init__ compiled it
    std::vector<mcrf::render::Uniform> own_uniforms;   // set_uniform values, one per name
    bool dynamic;                        // Time-varying shader (affects caching)
    std::string fragment_source;         // Source code for recompilation
    PyObject* weakreflist;               // Support weak references
} PyShaderObject;

class PyShader
{
public:
    // Python type methods
    static PyObject* repr(PyObject* self);
    static int init(PyShaderObject* self, PyObject* args, PyObject* kwds);
    static PyObject* pynew(PyTypeObject* type, PyObject* args, PyObject* kwds);
    static void dealloc(PyShaderObject* self);

    // Property getters/setters
    static PyObject* get_dynamic(PyShaderObject* self, void* closure);
    static int set_dynamic(PyShaderObject* self, PyObject* value, void* closure);
    static PyObject* get_source(PyShaderObject* self, void* closure);
    static PyObject* get_is_valid(PyShaderObject* self, void* closure);

    // Methods
    static PyObject* set_uniform(PyShaderObject* self, PyObject* args, PyObject* kwds);

    // #755 S6: the uniforms of one draw with `shader`, snapshotted into ctx's frame arena: the
    // shader's own (set_uniform), then the engine's (time, delta_time, resolution, mouse), then
    // the drawable's `uniforms` (may be null; bindings are evaluated here, which may run
    // Python); the device applies them in order, so a later value of a name wins. The draw's
    // texture is the dialect's sampler, bound by the device. Needs a pass open on ctx.
    static mcrf::render::UniformSpan drawUniforms(mcrf::render::RenderContext& ctx,
                                                  const PyShaderObject& shader,
                                                  mcrf::Vector2f resolution,
                                                  const UniformCollection* uniforms);

    // Arrays for Python type definition
    static PyGetSetDef getsetters[];
    static PyMethodDef methods[];
};

namespace mcrfpydef {
    // Using inline to ensure single definition across translation units (C++17)
    inline PyTypeObject PyShaderType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.Shader",
        .tp_basicsize = sizeof(PyShaderObject),
        .tp_itemsize = 0,
        .tp_dealloc = (destructor)PyShader::dealloc,
        .tp_repr = PyShader::repr,
        .tp_flags = Py_TPFLAGS_DEFAULT,
        .tp_doc = PyDoc_STR(
            "Shader(fragment_source: str, dynamic: bool = False)\n"
            "\n"
            "A GPU fragment shader for visual effects. Assign to drawable.shader to apply.\n"
            "\n"
            "Args:\n"
            "    fragment_source: fragment shader source in the engine dialect (below)\n"
            "    dynamic: If True, shader uses time-varying effects and will\n"
            "             invalidate parent caches each frame\n"
            "\n"
            "The engine dialect is the same on every platform: write main() and assign\n"
            "the pixel's colour to mcrf_out. The engine declares, ahead of your source:\n"
            "    - sampler2D mcrf_texture: the drawable as drawn, read with texture()\n"
            "    - vec2 mcrf_uv: where to sample it, 0..1; y is 1 at the TOP of the\n"
            "      drawable (the same way up as gl_FragCoord)\n"
            "    - vec4 mcrf_color: (o, o, o, o) for the drawable's opacity o\n"
            "    - vec4 mcrf_out: the result\n"
            "Names starting mcrf_ are reserved. Stay within the common subset of GLSL\n"
            "3.30 and GLSL ES 3.00, with no #version line. Error line numbers are yours.\n"
            "\n"
            "Engine-provided uniforms (declare the ones you use):\n"
            "    - float time: Seconds since engine start\n"
            "    - float delta_time: Seconds since last frame\n"
            "    - vec2 resolution: Texture size in pixels\n"
            "    - vec2 mouse: pointer position in game coordinates (origin top-left, y down; = mcrfpy.Mouse.pos)\n"
            "\n"
            "Alpha contract (#563): mcrf_texture holds PREMULTIPLIED colour (rgb already\n"
            "multiplied by alpha), mcrf_color is (o, o, o, o) for the drawable's opacity o,\n"
            "and the shader returns premultiplied colour, which is composited once.\n"
            "Multiply by mcrf_color to apply opacity; a shader that ignores it draws at\n"
            "full opacity. To fade, scale all four channels (c *= k), not c.a alone:\n"
            "lowering only alpha makes the colour additive.\n"
            "\n"
            "Example:\n"
            "    shader = mcrfpy.Shader('''\n"
            "        uniform float time;\n"
            "        void main() {\n"
            "            vec4 color = texture(mcrf_texture, mcrf_uv);\n"
            "            color.rgb *= 0.5 + 0.5 * sin(time);\n"
            "            mcrf_out = color * mcrf_color;\n"
            "        }\n"
            "    ''', dynamic=True)\n"
            "    frame.shader = shader\n"
            MCRF_RAISES("ValueError", "The source does not compile (the message carries the driver's "
                        "log), or uses a construct of the old dialect (gl_FragColor, gl_TexCoord, "
                        "gl_Color, texture2D, a sampler named texture, #version); the message names "
                        "the first one and its replacement.")
            MCRF_RAISES("RuntimeError", "There is no display or render device, or it has no shaders.")
            MCRF_LINK("docs/shaders.md", "the shader dialect and the migration table")
        ),
        .tp_weaklistoffset = offsetof(PyShaderObject, weakreflist),
        .tp_methods = nullptr,  // Set in McRFPy_API.cpp before PyType_Ready
        .tp_getset = nullptr,   // Set in McRFPy_API.cpp before PyType_Ready
        .tp_init = (initproc)PyShader::init,
        .tp_new = PyShader::pynew,
    };
}
