#pragma once
#include "Common.h"
#include "Python.h"
#include <map>

class PyFont;

// #430: the struct is tp_alloc'd (zero-filled, not constructed). `data` is
// placement-new'd by whoever fills it and destroyed in PyFont::dealloc.
typedef struct {
    PyObject_HEAD
    std::shared_ptr<PyFont> data;
    PyObject* weakreflist;  // the wrapper cache holds weak references (#430)
} PyFontObject;

namespace mcrf::render::text { class Font; }

class PyFont : public std::enable_shared_from_this<PyFont>
{
private:
    std::string source;
    std::string load_error;   // why the file did not load (empty when it did)
public:
    // #478: vertical metrics in px at a character size (FreeType size metrics).
    struct Metrics {
        float ascent = 0.0f;       // above the baseline
        float descent = 0.0f;      // below the baseline, positive
        float line_height = 0.0f;  // baseline to baseline for multi-line text
    };
private:
    std::map<unsigned int, Metrics> metrics_cache;
public:
    PyFont(std::string filename);
    ~PyFont();
    PyFont(const PyFont&) = delete;
    PyFont& operator=(const PyFont&) = delete;
    // #755 S7: the engine font (render/text/Font.h): the one FreeType face this font has.
    // Text is laid out from it (TextLayout), and the metrics below and Texture.from_font (#547)
    // read it. Null when the file did not load.
    std::shared_ptr<mcrf::render::text::Font> font;
    // #478: the font's ascent in px at `characterSize` (FreeType's
    // face->size->metrics.ascender after FT_Set_Pixel_Sizes(face, 0, characterSize), the
    // call the text layout makes). False when the font has no face.
    bool ascent(unsigned int characterSize, float& out);
    // All three metrics; false when the font has none at that size.
    bool metrics(unsigned int characterSize, Metrics& out);
    // metrics() for Python-facing paths: ValueError.
    bool metricsOrRaise(unsigned int characterSize, Metrics& out);
    static PyObject* py_metrics(PyFontObject* self, PyObject* args, PyObject* kwds);
    // #547: the FT_Face (typeless) this font rasterises from: font->face(). Callers set the
    // pixel size themselves; the face is shared and its size is not stable.
    void* ftFace();
    const std::string& sourcePath() const { return source; }
    static PyMethodDef methods[];
    // #478: whether the file loaded; loadError() says why not.
    bool loaded() const { return font != nullptr; }
    const std::string& loadError() const { return load_error; }
    // #430: PythonObjectCache key for this font's one Python wrapper (0 = none yet).
    uint64_t serial_number = 0;
    // #430: the one cache-aware conversion (see PyTexture::pyobject_for). nullptr -> None.
    static PyObject* pyobject_for(const std::shared_ptr<PyFont>& font);
    // Same as pyobject_for(shared_from_this()); RuntimeError if not make_shared-owned.
    PyObject* pyObject();
    static PyObject* repr(PyObject*);
    static void dealloc(PyFontObject* self);
    static Py_hash_t hash(PyObject*);
    static int init(PyFontObject*, PyObject*, PyObject*);
    static PyObject* pynew(PyTypeObject* type, PyObject* args=NULL, PyObject* kwds=NULL);
    
    // Getters for properties
    static PyObject* get_family(PyFontObject* self, void* closure);
    static PyObject* get_source(PyFontObject* self, void* closure);
    
    static PyGetSetDef getsetters[];
};

namespace mcrfpydef {
    inline PyTypeObject PyFontType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.Font",
        .tp_basicsize = sizeof(PyFontObject),
        .tp_itemsize = 0,
        .tp_dealloc = (destructor)PyFont::dealloc,
        .tp_repr = PyFont::repr,
        //.tp_hash = PyFont::hash,
        .tp_flags = Py_TPFLAGS_DEFAULT,
        .tp_doc = PyDoc_STR(
            "Font(filename: str)\n\n"
            "A font resource for rendering text in Caption elements.\n\n"
            "Args:\n"
            "    filename: Path to a TrueType (.ttf) or OpenType (.otf) font file.\n\n"
            "Properties:\n"
            "    family (str, read-only): Font family name from metadata.\n"
            "    source (str, read-only): File path used to load this font.\n\n"
            "Methods:\n"
            "    metrics(size): (ascent, descent, line_height) in px at that size.\n"
        ),
        .tp_weaklistoffset = offsetof(PyFontObject, weakreflist),
        .tp_methods = PyFont::methods,
        .tp_getset = PyFont::getsetters,
        //.tp_base = &PyBaseObject_Type,
        .tp_init = (initproc)PyFont::init,
        .tp_new = PyType_GenericNew, //PyFont::pynew,
    };
}
