#pragma once
#include "Common.h"
#include "Python.h"

class PyTexture;
#include "PyTextureFont.h"  // #547: FontAtlasData

// #430: the struct is tp_alloc'd (zero-filled, not constructed). `data` is
// placement-new'd by whoever fills it and destroyed in PyTexture::dealloc.
typedef struct {
    PyObject_HEAD
    std::shared_ptr<PyTexture> data;
    PyObject* weakreflist;  // the wrapper cache holds weak references (#430)
} PyTextureObject;

class PyTexture : public std::enable_shared_from_this<PyTexture>
{
private:
    sf::Texture texture;
    std::string source;
    int sheet_width, sheet_height;

    // #515: CPU mirror of `texture`'s pixels, RGBA8, top-to-bottom. Filled when the texture
    // is made from CPU data (a file, from_image and every factory built on it), so reading
    // pixels and deriving textures never reads back from the GPU. A texture made on the GPU
    // (from_rendered) has none until pixelImage() reads it back once. An in-place write
    // (#516) updates this image and re-uploads it to `texture`; the two never diverge.
    sf::Image image;
    bool has_image = false;

    // Private default constructor for factory methods
    PyTexture() : source("<uninitialized>"), sprite_width(0), sprite_height(0), sheet_width(0), sheet_height(0),
                  display_width(-1), display_height(-1), display_offset_x(0), display_offset_y(0) {}

public:
    const std::string& getSource() const { return source; }  // #454: names a texture in warnings
    // #430: PythonObjectCache key for this texture's one Python wrapper (0 = none yet).
    // Unregistered in ~PyTexture.
    uint64_t serial_number = 0;

    // #547: set only on a texture built by Texture.from_font (null otherwise).
    std::unique_ptr<FontAtlasData> font_atlas;

    int sprite_width, sprite_height; // just use them read only, OK?
    // #235: Display bounds for non-uniform sprite content within cells
    int display_width, display_height;     // -1 = same as sprite_width/height
    int display_offset_x, display_offset_y; // offset within cell to content area
    // #690: on a bad sprite size (see sprite_size_fits) the sheet stays 0x0; init() raises.
    PyTexture(std::string filename, int sprite_w, int sprite_h);
    ~PyTexture();

    // #690: THE sprite-size rule, for every way of making a texture from one: at least
    // 1x1 and no larger than the image. Never divide by a sprite size it has not passed.
    static bool sprite_size_fits(int sprite_w, int sprite_h, sf::Vector2u image_size);
    // The same rule; on failure sets ValueError naming both sizes and returns false.
    static bool check_sprite_size(int sprite_w, int sprite_h, sf::Vector2u image_size);
    PyTexture(const PyTexture&) = delete;
    PyTexture& operator=(const PyTexture&) = delete;

    // #144: Factory method to create texture from rendered content (snapshot)
    static std::shared_ptr<PyTexture> from_rendered(sf::RenderTexture& render_tex);

    // Factory method to create texture from an sf::Image (for LDtk flip-baked atlases).
    // #514: on failure (bad sprite size, upload refused) sets a Python exception and returns nullptr.
    // #515: a copy of the image becomes the texture's CPU mirror.
    static std::shared_ptr<PyTexture> from_image(
        const sf::Image& img, int sprite_w, int sprite_h,
        const std::string& name = "<generated>");

    // #515: this texture's pixels (the CPU mirror), read back from the GPU once for a
    // texture made there (from_rendered). Never empty for a texture that loaded.
    const sf::Image& pixelImage();
    sf::Sprite sprite(int index, sf::Vector2f pos = sf::Vector2f(0, 0), sf::Vector2f s = sf::Vector2f(1.0, 1.0));
    int getSpriteCount() const { return sheet_width * sheet_height; }
    int getSheetWidth() const { return sheet_width; }
    // The backing texture, for drawing vertex arrays (#539). Texture coordinates are pixels.
    const sf::Texture& sfTexture() const { return texture; }

    // Get the underlying sf::Texture for 3D rendering
    const sf::Texture* getSFMLTexture() const { return &texture; }

    // #430: the one cache-aware conversion. Returns the live wrapper for `tex` if one
    // exists (so `x.texture is x.texture`, and a Texture the user built comes back as
    // itself), else allocates and registers a new one. nullptr -> None.
    static PyObject* pyobject_for(const std::shared_ptr<PyTexture>& tex);
    // Same as pyobject_for(shared_from_this()); RuntimeError if not make_shared-owned.
    PyObject* pyObject();
    static PyObject* repr(PyObject*);
    static void dealloc(PyTextureObject* self);
    static Py_hash_t hash(PyObject*);
    static int init(PyTextureObject*, PyObject*, PyObject*);
    static PyObject* pynew(PyTypeObject* type, PyObject* args=NULL, PyObject* kwds=NULL);
    
    // Effective display dimensions (resolves -1 defaults)
    int getDisplayWidth() const { return display_width >= 0 ? display_width : sprite_width; }
    int getDisplayHeight() const { return display_height >= 0 ? display_height : sprite_height; }

    // #480: the scale that stretches one of this texture's sprites to a cell_w x cell_h
    // cell. Measured against the sprite size, not the display bounds (#235): a cropped
    // sprite keeps its proportion of the cell and stays at the cell's top-left.
    sf::Vector2f cellFit(float cell_w, float cell_h) const {
        if (sprite_width <= 0 || sprite_height <= 0) return sf::Vector2f(1.0f, 1.0f);
        return sf::Vector2f(cell_w / sprite_width, cell_h / sprite_height);
    }

    // Getters for properties
    static PyObject* get_sprite_width(PyTextureObject* self, void* closure);
    static PyObject* get_sprite_height(PyTextureObject* self, void* closure);
    static PyObject* get_sheet_width(PyTextureObject* self, void* closure);
    static PyObject* get_sheet_height(PyTextureObject* self, void* closure);
    static PyObject* get_sprite_count(PyTextureObject* self, void* closure);
    static PyObject* get_source(PyTextureObject* self, void* closure);
    static PyObject* get_display_width(PyTextureObject* self, void* closure);
    static PyObject* get_display_height(PyTextureObject* self, void* closure);
    static PyObject* get_display_offset_x(PyTextureObject* self, void* closure);
    static PyObject* get_display_offset_y(PyTextureObject* self, void* closure);
    
    static PyGetSetDef getsetters[];

    // Methods (classmethods and instance methods)
    static PyObject* from_bytes(PyObject* cls, PyObject* args, PyObject* kwds);
    static PyObject* composite(PyObject* cls, PyObject* args, PyObject* kwds);
    // #547 (PyTextureFont.cpp): a static glyph atlas rasterised from a Font.
    static PyObject* from_font(PyObject* cls, PyObject* args, PyObject* kwds);
    static PyObject* py_index(PyTextureObject* self, PyObject* args, PyObject* kwds);
    static PyObject* py_glyph(PyTextureObject* self, PyObject* args, PyObject* kwds);
    static PyObject* py_is_wide(PyTextureObject* self, PyObject* args, PyObject* kwds);
    static PyObject* get_missing(PyTextureObject* self, void* closure);
    static PyObject* get_clipped(PyTextureObject* self, void* closure);
    static PyObject* get_variant_missing(PyTextureObject* self, void* closure);
    static PyObject* get_variant_clipped(PyTextureObject* self, void* closure);
    static PyObject* get_variants(PyTextureObject* self, void* closure);
    static PyObject* get_white_tile(PyTextureObject* self, void* closure);
    static PyObject* get_box_tile(PyTextureObject* self, void* closure);
    static PyObject* get_ascent(PyTextureObject* self, void* closure);
    static PyObject* get_underline_position(PyTextureObject* self, void* closure);
    static PyObject* get_underline_thickness(PyTextureObject* self, void* closure);
    static PyObject* get_strikethrough_position(PyTextureObject* self, void* closure);
    static PyObject* get_strikethrough_thickness(PyTextureObject* self, void* closure);
    // Wraps an atlas image + data into a Texture (nullptr and a Python error on failure).
    static std::shared_ptr<PyTexture> from_font_atlas(const sf::Image& img, std::unique_ptr<FontAtlasData> data,
                                                      const std::string& name);
    static PyObject* hsl_shift(PyTextureObject* self, PyObject* args, PyObject* kwds);
    // #515: pixel access and derived textures
    static PyObject* py_pixels(PyTextureObject* self, PyObject* Py_UNUSED(args));
    static PyObject* py_copy(PyTextureObject* self, PyObject* Py_UNUSED(args));
    static PyObject* py_tinted(PyTextureObject* self, PyObject* args, PyObject* kwds);
    // #515: a new texture from `img` with this texture's geometry (sprite size, display
    // bounds, font-atlas tables): for derivations that keep every pixel where it was.
    std::shared_ptr<PyTexture> derive(const sf::Image& img, const std::string& name) const;
    static PyMethodDef methods[];
};

namespace mcrfpydef {
    inline PyTypeObject PyTextureType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.Texture",
        .tp_basicsize = sizeof(PyTextureObject),
        .tp_itemsize = 0,
        .tp_dealloc = (destructor)PyTexture::dealloc,
        .tp_repr = PyTexture::repr,
        .tp_hash = PyTexture::hash,
        .tp_flags = Py_TPFLAGS_DEFAULT,
        .tp_doc = PyDoc_STR(
            "Texture(filename: str, sprite_width: int, sprite_height: int, "
            "display_size: tuple = None, display_origin: tuple = None)\n\n"
            "A texture atlas for sprites and tiles.\n\n"
            "Args:\n"
            "    filename: Path to an image file (PNG, BMP, etc.).\n"
            "    sprite_width: Width of each sprite cell in pixels (1 to the image width).\n"
            "    sprite_height: Height of each sprite cell in pixels (1 to the image height).\n"
            "    display_size: Optional (w, h) actual content size within each cell.\n"
            "    display_origin: Optional (x, y) content offset within each cell.\n\n"
            "Properties:\n"
            "    sprite_width, sprite_height (int, read-only): Cell dimensions.\n"
            "    sheet_width, sheet_height (int, read-only): Grid dimensions in cells.\n"
            "    sprite_count (int, read-only): Total number of sprite cells.\n"
            "    source (str, read-only): File path used to load this texture.\n"
            "    display_width, display_height (int, read-only): Content size within cells.\n"
            "    display_offset_x, display_offset_y (int, read-only): Content offset within cells.\n\n"
            "Font atlases (EXPERIMENTAL, not part of the 1.0 freeze; Texture.from_font, index, glyph, is_wide):\n"
            "    missing, clipped, variant_missing, variant_clipped, variants, white_tile, box_tile, ascent,\n"
            "    underline_position/_thickness, strikethrough_position/_thickness: None on any other texture.\n"
        ),
        .tp_weaklistoffset = offsetof(PyTextureObject, weakreflist),
        .tp_getset = PyTexture::getsetters,
        //.tp_base = &PyBaseObject_Type,
        .tp_init = (initproc)PyTexture::init,
        .tp_new = PyType_GenericNew, //PyTexture::pynew,
    };
}
