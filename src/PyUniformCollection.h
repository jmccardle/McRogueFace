#pragma once
#include "Common.h"
#include "Python.h"
#include "PyUniformBinding.h"
#include "render/RenderTypes.h"
#include <map>
#include <variant>
#include <vector>

// Forward declarations
class UIDrawable;

/**
 * @brief Entry in UniformCollection - can be static value or binding
 */
using UniformEntry = std::variant<
    UniformValue,                           // Static value (float, vec2, vec3, vec4)
    std::shared_ptr<PropertyBinding>,       // Property binding
    std::shared_ptr<CallableBinding>        // Callable binding
>;

/**
 * @brief Collection of shader uniforms for a UIDrawable
 *
 * Stores both static uniform values and dynamic bindings. Each draw with a shader
 * snapshots them (snapshot()): static values are copied, bindings evaluated then.
 */
class UniformCollection {
public:
    UniformCollection() = default;

    /**
     * @brief Set a static uniform value
     */
    void setFloat(const std::string& name, float value);
    void setVec2(const std::string& name, float x, float y);
    void setVec3(const std::string& name, float x, float y, float z);
    void setVec4(const std::string& name, float x, float y, float z, float w);

    /**
     * @brief Set a property binding
     */
    void setPropertyBinding(const std::string& name, std::shared_ptr<PropertyBinding> binding);

    /**
     * @brief Set a callable binding
     */
    void setCallableBinding(const std::string& name, std::shared_ptr<CallableBinding> binding);

    /**
     * @brief Remove a uniform
     */
    void remove(const std::string& name);

    /**
     * @brief Check if a uniform exists
     */
    bool contains(const std::string& name) const;

    /**
     * @brief Get all uniform names
     */
    std::vector<std::string> getNames() const;

    /**
     * @brief Append this collection's current values to `out`, for one draw's snapshot
     *
     * Bindings are evaluated here (a CallableBinding runs Python). A binding with no value
     * (its target gone, its property unknown, its callable raised or returned a non-number)
     * contributes nothing, as it set nothing on the shader before #755 S6.
     */
    void snapshot(std::vector<mcrf::render::Uniform>& out) const;

    /**
     * @brief Check if any binding is dynamic (callable)
     */
    bool hasDynamicBindings() const;

    /**
     * @brief Get the entry for a uniform (for Python access)
     */
    const UniformEntry* getEntry(const std::string& name) const;

private:
    struct Slot {
        std::uint32_t name = 0;   // interned (render::internUniform), once per set
        UniformEntry entry;
    };
    void set(const std::string& name, UniformEntry entry);
    std::map<std::string, Slot> entries;
};

// Python object structure for UniformCollection
typedef struct {
    PyObject_HEAD
    UniformCollection* collection;  // Owned by UIDrawable/UIEntity, not by this object
    std::weak_ptr<void> owner;  // Type-erased weak ref for validity checking
    PyObject* weakreflist;
} PyUniformCollectionObject;

/**
 * @brief Python type for UniformCollection
 *
 * Supports dict-like access: collection["name"] = value
 */
class PyUniformCollectionType {
public:
    static PyObject* repr(PyObject* self);
    static void dealloc(PyUniformCollectionObject* self);
    // A view of `collection`, valid while `owner` lives. The only way to make one:
    // `owner` is a C++ member of a tp_alloc'd (zero-filled) struct, so it must be
    // constructed here and destroyed in dealloc (#466).
    static PyObject* wrap(UniformCollection* collection, std::weak_ptr<void> owner);

    // Mapping protocol (dict-like access)
    static Py_ssize_t mp_length(PyObject* self);
    static PyObject* mp_subscript(PyObject* self, PyObject* key);
    static int mp_ass_subscript(PyObject* self, PyObject* key, PyObject* value);

    // Sequence protocol for 'in' operator
    static int sq_contains(PyObject* self, PyObject* key);

    // Methods
    static PyObject* keys(PyUniformCollectionObject* self, PyObject* Py_UNUSED(ignored));
    static PyObject* values(PyUniformCollectionObject* self, PyObject* Py_UNUSED(ignored));
    static PyObject* items(PyUniformCollectionObject* self, PyObject* Py_UNUSED(ignored));
    static PyObject* clear(PyUniformCollectionObject* self, PyObject* Py_UNUSED(ignored));

    static PyMethodDef methods[];
    static PyMappingMethods mapping_methods;
    static PySequenceMethods sequence_methods;
};

namespace mcrfpydef {
    // Using inline to ensure single definition across translation units (C++17)
    inline PyTypeObject PyUniformCollectionType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.UniformCollection",
        .tp_basicsize = sizeof(PyUniformCollectionObject),
        .tp_itemsize = 0,
        .tp_dealloc = (destructor)::PyUniformCollectionType::dealloc,
        .tp_repr = ::PyUniformCollectionType::repr,
        .tp_as_sequence = &::PyUniformCollectionType::sequence_methods,
        .tp_as_mapping = &::PyUniformCollectionType::mapping_methods,
        .tp_flags = Py_TPFLAGS_DEFAULT,
        .tp_doc = PyDoc_STR(
            "UniformCollection - dict-like container for shader uniforms.\n"
            "\n"
            "This object is accessed via drawable.uniforms and supports:\n"
            "- Getting: value = uniforms['name']\n"
            "- Setting: uniforms['name'] = value\n"
            "- Deleting: del uniforms['name']\n"
            "- Checking: 'name' in uniforms\n"
            "- Iterating: for name in uniforms.keys()\n"
            "\n"
            "Values can be:\n"
            "- float: Single value uniform\n"
            "- tuple: vec2 (2-tuple), vec3 (3-tuple), or vec4 (4-tuple)\n"
            "- PropertyBinding: Dynamic value from another drawable's property\n"
            "- CallableBinding: Dynamic value from a Python function\n"
            "\n"
            "Example:\n"
            "    frame.uniforms['intensity'] = 0.5\n"
            "    frame.uniforms['color'] = (1.0, 0.5, 0.0, 1.0)\n"
            "    frame.uniforms['offset'] = mcrfpy.PropertyBinding(other, 'x')\n"
            "    del frame.uniforms['intensity']\n"
        ),
        .tp_weaklistoffset = offsetof(PyUniformCollectionObject, weakreflist),
        .tp_methods = nullptr,  // Set in McRFPy_API.cpp
    };
}
