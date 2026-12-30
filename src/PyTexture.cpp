#include "PyTexture.h"
#include "Display.h"
#include "McRFPy_API.h"
#include "McRFPy_Doc.h"
#include "PyWrap.h"
#include "PyColor.h"
#include <cmath>
#include <algorithm>
#include <vector>
#include <stdexcept>
#include <string>

namespace {
using mcrf::render::DeviceError;

// #755: may `size` become a device texture? Checked when the texture is made, on any thread
// (caps() is callable from any), so a texture made off the device thread fails where it is
// made, as one made on it does. Empty string: yes; else why not.
std::string deviceRefuses(mcrf::Vector2u size) {
    auto* device = mcrf::render::currentDevice();
    if (!device) return "there is no render device";
    const unsigned max = device->caps().max_texture_size;
    if (size.x > max || size.y > max)
        return std::to_string(size.x) + "x" + std::to_string(size.y) +
               " exceeds the maximum texture size " + std::to_string(max) + " on this device";
    return "";
}
} // namespace

PyTexture::PyTexture(std::string filename, int sprite_w, int sprite_h)
: source(filename), sprite_width(sprite_w), sprite_height(sprite_h), sheet_width(0), sheet_height(0),
  display_width(-1), display_height(-1), display_offset_x(0), display_offset_y(0)
{
    // Failed to load: leave the image empty and the sheet 0x0; init() raises with load_error.
    // #515: decode into the CPU mirror; #755: the device texture is made from it.
    mcrf::Image decoded;
    if (!decoded.loadFromFile(source, &load_error)) return;
    load_error = deviceRefuses(decoded.size());
    if (!load_error.empty()) return;
    image = std::move(decoded);
    if (mcrf::render::onDeviceThread()) {
        try {
            handle();
        } catch (const DeviceError& e) {
            load_error = e.what();
            image = mcrf::Image();
            return;
        }
    }
    auto size = image.size();
    if (!sprite_size_fits(sprite_width, sprite_height, size)) return;  // #690: init() raises
    sheet_width = (size.x / sprite_width);
    sheet_height = (size.y / sprite_height);
    if (size.x % sprite_width != 0 || size.y % sprite_height != 0)
    {
        std::cout << "Warning: Texture `" << source << "` is not an even number of sprite widths or heights across." << std::endl
            << "Sprite size given was " << sprite_w << "x" << sprite_h << "px but the file has a resolution of " << sheet_width << "x" << sheet_height << "px." << std::endl;
    }
}

bool PyTexture::sprite_size_fits(int sprite_w, int sprite_h, mcrf::Vector2u image_size)
{
    return sprite_w >= 1 && sprite_h >= 1
        && (unsigned)sprite_w <= image_size.x && (unsigned)sprite_h <= image_size.y;
}

bool PyTexture::check_sprite_size(int sprite_w, int sprite_h, mcrf::Vector2u image_size)
{
    if (sprite_size_fits(sprite_w, sprite_h, image_size)) return true;
    PyErr_Format(PyExc_ValueError,
        "sprite size %dx%d must be at least 1x1 and no larger than the %ux%u image",
        sprite_w, sprite_h, image_size.x, image_size.y);
    return false;
}

// #144: a texture of rendered content (snapshot)
std::shared_ptr<PyTexture> PyTexture::from_rendered(mcrf::Image pixels)
{
    // #856: a render target holds premultiplied colour; a texture's pixels are straight alpha.
    pixels.unpremultiply();
    // Treat the entire image as a single sprite
    const auto size = pixels.size();
    return fromImageOrThrow(std::move(pixels), int(size.x), int(size.y), "<snapshot>");
}

std::shared_ptr<PyTexture> PyTexture::fromImageOrThrow(
    mcrf::Image img, int sprite_w, int sprite_h,
    const std::string& name)
{
    // Use a custom shared_ptr construction to access private default constructor
    struct MakeSharedEnabler : public PyTexture {
        MakeSharedEnabler() : PyTexture() {}
    };
    auto ptex = std::make_shared<MakeSharedEnabler>();

    auto isz = img.size();
    if (!sprite_size_fits(sprite_w, sprite_h, isz)) {
        throw std::invalid_argument(
            "sprite size " + std::to_string(sprite_w) + "x" + std::to_string(sprite_h) +
            " must be at least 1x1 and no larger than the " + std::to_string(isz.x) + "x" +
            std::to_string(isz.y) + " image");
    }
    const std::string refused = deviceRefuses(isz);
    if (!refused.empty()) throw std::invalid_argument(refused);
    ptex->image = std::move(img);  // #515: the CPU mirror
    ptex->source = name;
    if (mcrf::render::onDeviceThread()) {
        try {
            ptex->handle();
        } catch (const DeviceError& e) {
            throw std::invalid_argument(std::to_string(isz.x) + "x" + std::to_string(isz.y) +
                                        " texture could not be created: " + e.what());
        }
    }

    ptex->sprite_width = sprite_w;
    ptex->sprite_height = sprite_h;
    ptex->sheet_width = isz.x / sprite_w;    // #690: sprite_size_fits passed above
    ptex->sheet_height = isz.y / sprite_h;

    return ptex;
}

std::shared_ptr<PyTexture> PyTexture::from_image(
    mcrf::Image img, int sprite_w, int sprite_h,
    const std::string& name)
{
    try {
        return fromImageOrThrow(std::move(img), sprite_w, sprite_h, name);
    } catch (const std::invalid_argument& e) {
        PyErr_SetString(PyExc_ValueError, e.what());
        return nullptr;
    }
}

mcrf::render::TextureHandle PyTexture::handle() const
{
    if (!gpu) {
        if (image.empty())
            throw DeviceError("texture '" + source + "' has no pixels (it failed to load)");
        const auto size = image.size();
        auto t = mcrf::render::Texture::create({size});   // Filter::Nearest: pixel art
        t.device().upload(t.handle(), mcrf::IntRect(0, 0, int(size.x), int(size.y)),
                          image.pixels(), std::size_t(size.x) * 4);
        gpu = std::move(t);
    }
    return gpu.handle();
}

unsigned PyTexture::nativeTexture() const
{
    const auto h = handle();
    return gpu.device().nativeTexture(h);
}

mcrf::IntRect PyTexture::spriteRect(int index) const
{
    if (sheet_width == 0 || sheet_height == 0) return mcrf::IntRect();
    int tx = index % sheet_width, ty = index / sheet_width;
    // #235: Apply display bounds within the cell
    return mcrf::IntRect(tx * sprite_width + display_offset_x,
                         ty * sprite_height + display_offset_y,
                         getDisplayWidth(), getDisplayHeight());
}

mcrf::render::Sprite PyTexture::sprite(int index, mcrf::Vector2f pos,  mcrf::Vector2f s) const
{
    // Protect against division by zero if texture failed to load
    if (sheet_width == 0 || sheet_height == 0) {
        // Return an empty sprite
        return mcrf::render::Sprite();
    }
    mcrf::render::Sprite sprite;
    sprite.setTextureRect(spriteRect(index));
    sprite.setPosition(pos);
    sprite.setScale(s);
    return sprite;
}

PyTexture::~PyTexture()
{
    // #430: drop this texture's wrapper-cache entry (a no-op once Python is gone).
    if (serial_number != 0) mcrf::unregister_wrapper(serial_number);
}

PyObject* PyTexture::pyobject_for(const std::shared_ptr<PyTexture>& tex)
{
    if (!tex) Py_RETURN_NONE;
    return mcrf::cached_wrapper<PyTextureObject>(tex->serial_number, &mcrfpydef::PyTextureType,
        [&](PyTextureObject* o) {
            new (&o->data) std::shared_ptr<PyTexture>(tex);
            o->weakreflist = NULL;
        });
}

PyObject* PyTexture::pyObject()
{
    auto self = weak_from_this().lock();
    if (!self) {
        PyErr_SetString(PyExc_RuntimeError, "PyTexture was not created with std::make_shared");
        return NULL;
    }
    return pyobject_for(self);
}

void PyTexture::dealloc(PyTextureObject* self)
{
    if (self->weakreflist != NULL) PyObject_ClearWeakRefs((PyObject*)self);
    // Releasing the last owner runs ~PyTexture, which unregisters the serial.
    self->data.~shared_ptr<PyTexture>();
    Py_TYPE(self)->tp_free((PyObject*)self);
}

PyObject* PyTexture::repr(PyObject* obj)
{
    PyTextureObject* self = (PyTextureObject*)obj;
    std::ostringstream ss;
    if (!self->data)
    {
        ss << "<Texture [invalid internal object]>";
        std::string repr_str = ss.str();
        return PyUnicode_DecodeUTF8(repr_str.c_str(), repr_str.size(), "replace");
    }
    auto& ptex = *(self->data);
    ss << "<Texture " << ptex.sheet_height << " rows, " << ptex.sheet_width << " columns; " << ptex.sprite_width << "x" << ptex.sprite_height << "px sprites. source='" << ptex.source << "'>";
    std::string repr_str = ss.str();
    return PyUnicode_DecodeUTF8(repr_str.c_str(), repr_str.size(), "replace");
}

Py_hash_t PyTexture::hash(PyObject* obj)
{
    auto self = (PyTextureObject*)obj;
    return reinterpret_cast<Py_hash_t>(self->data.get());
}

int PyTexture::init(PyTextureObject* self, PyObject* args, PyObject* kwds)
{
    if (!mcrf::require_display_py("Texture()")) return -1;  // #451: a GL texture
    static const char* keywords[] = { "filename", "sprite_width", "sprite_height",
                                       "display_size", "display_origin", nullptr };
    char* filename;
    int sprite_width, sprite_height;
    PyObject* display_size_obj = nullptr;
    PyObject* display_origin_obj = nullptr;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "sii|OO", const_cast<char**>(keywords),
            &filename, &sprite_width, &sprite_height, &display_size_obj, &display_origin_obj))
        return -1;

    // #430: re-running __init__ swaps in a new PyTexture. The old one may still be
    // held by a grid or layer, and must not keep handing back this (now different)
    // wrapper; its next lookup allocates a fresh one.
    if (self->data && self->data->serial_number != 0) {
        mcrf::unregister_wrapper(self->data->serial_number);
    }

    // Create the texture object. (Assigning into the zero-filled shared_ptr is the
    // existing idiom here; dealloc destroys it.)
    self->data = std::make_shared<PyTexture>(filename, sprite_width, sprite_height);

    // A texture that failed to load has no size; one that loaded but whose sprite size
    // does not fit has no sheet (#690).
    auto image_size = self->data->size();
    if (image_size.x == 0 || image_size.y == 0) {
        PyErr_Format(PyExc_IOError, "Failed to load texture from file: %s (%s)", filename,
                     self->data->load_error.c_str());
        return -1;
    }
    if (!PyTexture::check_sprite_size(sprite_width, sprite_height, image_size)) return -1;

    // #235: Parse optional display bounds
    if (display_size_obj && display_size_obj != Py_None) {
        int dw, dh;
        if (!PyArg_ParseTuple(display_size_obj, "ii", &dw, &dh)) {
            PyErr_SetString(PyExc_TypeError, "display_size must be a (width, height) tuple");
            return -1;
        }
        self->data->display_width = dw;
        self->data->display_height = dh;
    }
    if (display_origin_obj && display_origin_obj != Py_None) {
        int ox, oy;
        if (!PyArg_ParseTuple(display_origin_obj, "ii", &ox, &oy)) {
            PyErr_SetString(PyExc_TypeError, "display_origin must be an (x, y) tuple");
            return -1;
        }
        self->data->display_offset_x = ox;
        self->data->display_offset_y = oy;
    }

    // #430: a Texture the user built is THE wrapper for its PyTexture, so
    // grid.texture / layer.texture hand back this very object.
    if (mcrf::register_wrapper(self->data->serial_number, (PyObject*)self) < 0) return -1;

    return 0;
}

PyObject* PyTexture::pynew(PyTypeObject* type, PyObject* args, PyObject* kwds)
{
    return (PyObject*)type->tp_alloc(type, 0);
}

PyObject* PyTexture::get_sprite_width(PyTextureObject* self, void* closure)
{
    return PyLong_FromLong(self->data->sprite_width);
}

PyObject* PyTexture::get_sprite_height(PyTextureObject* self, void* closure)
{
    return PyLong_FromLong(self->data->sprite_height);
}

PyObject* PyTexture::get_sheet_width(PyTextureObject* self, void* closure)
{
    return PyLong_FromLong(self->data->sheet_width);
}

PyObject* PyTexture::get_sheet_height(PyTextureObject* self, void* closure)
{
    return PyLong_FromLong(self->data->sheet_height);
}

PyObject* PyTexture::get_sprite_count(PyTextureObject* self, void* closure)
{
    return PyLong_FromLong(self->data->getSpriteCount());
}

PyObject* PyTexture::get_source(PyTextureObject* self, void* closure)
{
    return PyUnicode_FromString(self->data->source.c_str());
}

PyObject* PyTexture::get_display_width(PyTextureObject* self, void* closure)
{
    return PyLong_FromLong(self->data->getDisplayWidth());
}

PyObject* PyTexture::get_display_height(PyTextureObject* self, void* closure)
{
    return PyLong_FromLong(self->data->getDisplayHeight());
}

PyObject* PyTexture::get_display_offset_x(PyTextureObject* self, void* closure)
{
    return PyLong_FromLong(self->data->display_offset_x);
}

PyObject* PyTexture::get_display_offset_y(PyTextureObject* self, void* closure)
{
    return PyLong_FromLong(self->data->display_offset_y);
}

PyGetSetDef PyTexture::getsetters[] = {
    {"sprite_width", (getter)PyTexture::get_sprite_width, NULL,
     MCRF_PROPERTY(sprite_width, "Width of each sprite in pixels (int, read-only). Specified during texture initialization."), NULL},
    {"sprite_height", (getter)PyTexture::get_sprite_height, NULL,
     MCRF_PROPERTY(sprite_height, "Height of each sprite in pixels (int, read-only). Specified during texture initialization."), NULL},
    {"sheet_width", (getter)PyTexture::get_sheet_width, NULL,
     MCRF_PROPERTY(sheet_width, "Number of sprite columns in the texture sheet (int, read-only). Calculated as texture_width / sprite_width."), NULL},
    {"sheet_height", (getter)PyTexture::get_sheet_height, NULL,
     MCRF_PROPERTY(sheet_height, "Number of sprite rows in the texture sheet (int, read-only). Calculated as texture_height / sprite_height."), NULL},
    {"sprite_count", (getter)PyTexture::get_sprite_count, NULL,
     MCRF_PROPERTY(sprite_count, "Total number of sprites in the texture sheet (int, read-only). Equals sheet_width * sheet_height."), NULL},
    {"source", (getter)PyTexture::get_source, NULL,
     MCRF_PROPERTY(source, "Source filename path (str, read-only). The path used to load this texture."), NULL},
    {"display_width", (getter)PyTexture::get_display_width, NULL,
     MCRF_PROPERTY(display_width, "Display width of sprite content within each cell (int, read-only). Defaults to sprite_width."), NULL},
    {"display_height", (getter)PyTexture::get_display_height, NULL,
     MCRF_PROPERTY(display_height, "Display height of sprite content within each cell (int, read-only). Defaults to sprite_height."), NULL},
    {"display_offset_x", (getter)PyTexture::get_display_offset_x, NULL,
     MCRF_PROPERTY(display_offset_x, "X offset of sprite content within each cell (int, read-only). Default 0."), NULL},
    {"display_offset_y", (getter)PyTexture::get_display_offset_y, NULL,
     MCRF_PROPERTY(display_offset_y, "Y offset of sprite content within each cell (int, read-only). Default 0."), NULL},
    {"missing", (getter)PyTexture::get_missing, NULL,
     MCRF_PROPERTY(missing, "Codepoints requested from Texture.from_font that the (regular) font lacks (list[int], read-only, EXPERIMENTAL). They have no tile; index() returns 0 (the box tile). None on a texture not built by from_font."), NULL},
    {"clipped", (getter)PyTexture::get_clipped, NULL,
     MCRF_PROPERTY(clipped, "Codepoints whose regular-face glyph was larger than the cell and was cut off (list[int], read-only, EXPERIMENTAL). None on a texture not built by from_font."), NULL},
    {"variant_missing", (getter)PyTexture::get_variant_missing, NULL,
     MCRF_PROPERTY(variant_missing, "(codepoint, bold, italic) for each codepoint a bold/italic face lacks (list[tuple[int, bool, bool]], read-only, EXPERIMENTAL). None on a texture not built by from_font."), NULL},
    {"variant_clipped", (getter)PyTexture::get_variant_clipped, NULL,
     MCRF_PROPERTY(variant_clipped, "(codepoint, bold, italic) for each bold/italic glyph cut off by the cell (list[tuple[int, bool, bool]], read-only, EXPERIMENTAL). None on a texture not built by from_font."), NULL},
    {"variants", (getter)PyTexture::get_variants, NULL,
     MCRF_PROPERTY(variants, "The faces in this atlas: 'regular', plus 'bold' and/or 'italic' when those fonts were given (tuple[str, ...], read-only, EXPERIMENTAL). None on a texture not built by from_font."), NULL},
    {"white_tile", (getter)PyTexture::get_white_tile, NULL,
     MCRF_PROPERTY(white_tile, "Index of the reserved solid white tile, for drawing backgrounds and lines as tinted quads (int, read-only, EXPERIMENTAL). None on a texture not built by from_font."), NULL},
    {"box_tile", (getter)PyTexture::get_box_tile, NULL,
     MCRF_PROPERTY(box_tile, "Index of the box tile drawn for a codepoint the texture lacks; always 0 (int, read-only, EXPERIMENTAL). None on a texture not built by from_font."), NULL},
    {"ascent", (getter)PyTexture::get_ascent, NULL,
     MCRF_PROPERTY(ascent, "Pixels from the top of a cell to the text baseline (int, read-only, EXPERIMENTAL). None on a texture not built by from_font."), NULL},
    {"underline_position", (getter)PyTexture::get_underline_position, NULL,
     MCRF_PROPERTY(underline_position, "Pixels from the top of a cell to the top of the font's underline stripe (int, read-only, EXPERIMENTAL). None on a texture not built by from_font."), NULL},
    {"underline_thickness", (getter)PyTexture::get_underline_thickness, NULL,
     MCRF_PROPERTY(underline_thickness, "Thickness of the font's underline in pixels, at least 1 (int, read-only, EXPERIMENTAL). None on a texture not built by from_font."), NULL},
    {"strikethrough_position", (getter)PyTexture::get_strikethrough_position, NULL,
     MCRF_PROPERTY(strikethrough_position, "Pixels from the top of a cell to the top of the font's strike-through stripe (int, read-only, EXPERIMENTAL). None on a texture not built by from_font."), NULL},
    {"strikethrough_thickness", (getter)PyTexture::get_strikethrough_thickness, NULL,
     MCRF_PROPERTY(strikethrough_thickness, "Thickness of the font's strike-through in pixels, at least 1 (int, read-only, EXPERIMENTAL). None on a texture not built by from_font."), NULL},
    {NULL}  // Sentinel
};

// ============================================================================
// Texture.from_bytes(data, width, height, sprite_w, sprite_h, name) classmethod
// ============================================================================
PyObject* PyTexture::from_bytes(PyObject* cls, PyObject* args, PyObject* kwds)
{
    if (!mcrf::require_display_py("Texture.from_bytes()")) return NULL;  // #451: a GL texture
    static const char* keywords[] = {"data", "width", "height", "sprite_width", "sprite_height", "name", nullptr};
    Py_buffer buf;
    int width, height, sprite_w, sprite_h;
    const char* name = "<generated>";

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "y*iiii|s",
            const_cast<char**>(keywords),
            &buf, &width, &height, &sprite_w, &sprite_h, &name))
        return NULL;

    Py_ssize_t expected = (Py_ssize_t)width * height * 4;
    if (buf.len != expected) {
        PyBuffer_Release(&buf);
        PyErr_Format(PyExc_ValueError,
            "Expected %zd bytes (width=%d * height=%d * 4), got %zd",
            expected, width, height, buf.len);
        return NULL;
    }

    mcrf::Image img(mcrf::Vector2u(width > 0 ? unsigned(width) : 0u, height > 0 ? unsigned(height) : 0u),
                    (const std::uint8_t*)buf.buf);
    PyBuffer_Release(&buf);

    auto ptex = PyTexture::from_image(std::move(img), sprite_w, sprite_h, name);
    if (!ptex) return NULL;
    return PyTexture::pyobject_for(ptex);
}

// ============================================================================
// Texture.composite(layers, sprite_w, sprite_h, name) classmethod
// ============================================================================
PyObject* PyTexture::composite(PyObject* cls, PyObject* args, PyObject* kwds)
{
    if (!mcrf::require_display_py("Texture.composite()")) return NULL;  // #451: a GL texture
    static const char* keywords[] = {"layers", "sprite_width", "sprite_height", "name", nullptr};
    PyObject* layers_list;
    int sprite_w, sprite_h;
    const char* name = "<composite>";

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "Oii|s",
            const_cast<char**>(keywords),
            &layers_list, &sprite_w, &sprite_h, &name))
        return NULL;

    if (!PyList_Check(layers_list)) {
        PyErr_SetString(PyExc_TypeError, "layers must be a list of Texture objects");
        return NULL;
    }

    Py_ssize_t count = PyList_Size(layers_list);
    if (count == 0) {
        PyErr_SetString(PyExc_ValueError, "layers list must not be empty");
        return NULL;
    }

    // Validate all elements are Texture objects and collect images
    std::vector<const mcrf::Image*> images;  // #515: the layers' CPU mirrors
    unsigned int tex_w = 0, tex_h = 0;

    PyTypeObject* texture_type = &mcrfpydef::PyTextureType;

    for (Py_ssize_t i = 0; i < count; i++) {
        PyObject* item = PyList_GetItem(layers_list, i);
        if (!PyObject_TypeCheck(item, (PyTypeObject*)texture_type)) {
            PyErr_Format(PyExc_TypeError,
                "layers[%zd] is not a Texture object", i);
            return NULL;
        }
        auto& ptex = ((PyTextureObject*)item)->data;
        if (!ptex) {
            PyErr_Format(PyExc_ValueError,
                "layers[%zd] has invalid internal data", i);
            return NULL;
        }

        const mcrf::Image& img = ptex->pixelImage();
        auto size = img.size();

        if (i == 0) {
            tex_w = size.x;
            tex_h = size.y;
        } else if (size.x != tex_w || size.y != tex_h) {
            PyErr_Format(PyExc_ValueError,
                "All layers must have same dimensions. "
                "Layer 0 is %ux%u, layer %zd is %ux%u",
                tex_w, tex_h, i, size.x, size.y);
            return NULL;
        }
        images.push_back(&img);
    }

    // Alpha-composite all layers bottom-to-top
    mcrf::Image result(mcrf::Vector2u(tex_w, tex_h), mcrf::Color::Transparent);

    for (unsigned int y = 0; y < tex_h; y++) {
        for (unsigned int x = 0; x < tex_w; x++) {
            // Start with first layer
            mcrf::Color dst = images[0]->getPixel(x, y);

            // Composite each subsequent layer on top
            for (size_t i = 1; i < images.size(); i++) {
                mcrf::Color src = images[i]->getPixel(x, y);
                if (src.a == 0) continue;
                if (src.a == 255 || dst.a == 0) {
                    dst = src;
                    continue;
                }

                // Standard alpha compositing (Porter-Duff "over")
                float sa = src.a / 255.0f;
                float da = dst.a / 255.0f;
                float out_a = sa + da * (1.0f - sa);

                if (out_a > 0.0f) {
                    dst.r = (std::uint8_t)((src.r * sa + dst.r * da * (1.0f - sa)) / out_a);
                    dst.g = (std::uint8_t)((src.g * sa + dst.g * da * (1.0f - sa)) / out_a);
                    dst.b = (std::uint8_t)((src.b * sa + dst.b * da * (1.0f - sa)) / out_a);
                    dst.a = (std::uint8_t)(out_a * 255.0f);
                }
            }
            result.setPixel(x, y, dst);
        }
    }

    auto ptex = PyTexture::from_image(std::move(result), sprite_w, sprite_h, name);
    if (!ptex) return NULL;
    return PyTexture::pyobject_for(ptex);
}

// ============================================================================
// HSL conversion helpers (internal)
// ============================================================================
namespace {

struct HSL {
    float h, s, l;
};

HSL rgb_to_hsl(std::uint8_t r, std::uint8_t g, std::uint8_t b)
{
    float rf = r / 255.0f, gf = g / 255.0f, bf = b / 255.0f;
    float mx = std::max({rf, gf, bf});
    float mn = std::min({rf, gf, bf});
    float l = (mx + mn) / 2.0f;

    if (mx == mn) return {0.0f, 0.0f, l};

    float d = mx - mn;
    float s = (l > 0.5f) ? d / (2.0f - mx - mn) : d / (mx + mn);
    float h;
    if (mx == rf) {
        h = (gf - bf) / d + (gf < bf ? 6.0f : 0.0f);
    } else if (mx == gf) {
        h = (bf - rf) / d + 2.0f;
    } else {
        h = (rf - gf) / d + 4.0f;
    }
    h *= 60.0f;
    return {h, s, l};
}

static float hue_to_rgb(float p, float q, float t)
{
    if (t < 0.0f) t += 1.0f;
    if (t > 1.0f) t -= 1.0f;
    if (t < 1.0f/6.0f) return p + (q - p) * 6.0f * t;
    if (t < 1.0f/2.0f) return q;
    if (t < 2.0f/3.0f) return p + (q - p) * (2.0f/3.0f - t) * 6.0f;
    return p;
}

mcrf::Color hsl_to_rgb(float h, float s, float l, std::uint8_t a)
{
    if (s <= 0.0f) {
        std::uint8_t v = (std::uint8_t)(l * 255.0f);
        return mcrf::Color(v, v, v, a);
    }

    float hn = h / 360.0f;
    float q = (l < 0.5f) ? l * (1.0f + s) : l + s - l * s;
    float p = 2.0f * l - q;

    float r = hue_to_rgb(p, q, hn + 1.0f/3.0f);
    float g = hue_to_rgb(p, q, hn);
    float b = hue_to_rgb(p, q, hn - 1.0f/3.0f);

    return mcrf::Color(
        (std::uint8_t)(r * 255.0f),
        (std::uint8_t)(g * 255.0f),
        (std::uint8_t)(b * 255.0f),
        a);
}

} // anonymous namespace

// ============================================================================
// texture.hsl_shift(hue_shift, sat_shift, lit_shift) instance method
// ============================================================================
PyObject* PyTexture::hsl_shift(PyTextureObject* self, PyObject* args, PyObject* kwds)
{
    static const char* keywords[] = {"hue_shift", "sat_shift", "lit_shift", nullptr};
    float hue_shift, sat_shift = 0.0f, lit_shift = 0.0f;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "f|ff",
            const_cast<char**>(keywords),
            &hue_shift, &sat_shift, &lit_shift))
        return NULL;

    // NaN/inf shifts propagate to NaN h/s/l and make the float->Uint8 pixel
    // casts in hsl_to_rgb undefined behavior; reject them up front. #324
    if (!std::isfinite(hue_shift) || !std::isfinite(sat_shift) || !std::isfinite(lit_shift)) {
        PyErr_SetString(PyExc_ValueError, "hsl_shift arguments must be finite");
        return NULL;
    }

    if (!self->data) {
        PyErr_SetString(PyExc_RuntimeError, "Texture has invalid internal data");
        return NULL;
    }

    mcrf::Image img = self->data->pixelImage();  // #515: a copy of the CPU mirror
    auto size = img.size();

    for (unsigned int y = 0; y < size.y; y++) {
        for (unsigned int x = 0; x < size.x; x++) {
            mcrf::Color px = img.getPixel(x, y);
            if (px.a == 0) continue; // skip transparent

            HSL hsl = rgb_to_hsl(px.r, px.g, px.b);

            // Apply shifts
            hsl.h = std::fmod(hsl.h + hue_shift, 360.0f);
            if (hsl.h < 0.0f) hsl.h += 360.0f;

            hsl.s = std::clamp(hsl.s + sat_shift, 0.0f, 1.0f);
            hsl.l = std::clamp(hsl.l + lit_shift, 0.0f, 1.0f);

            img.setPixel(x, y, hsl_to_rgb(hsl.h, hsl.s, hsl.l, px.a));
        }
    }

    auto ptex = PyTexture::from_image(std::move(img),
        self->data->sprite_width, self->data->sprite_height,
        self->data->source + "+hsl");
    if (!ptex) return NULL;
    return PyTexture::pyobject_for(ptex);
}

// ============================================================================
// #515: pixel access -- pixels(), copy(), tinted(color)
// ============================================================================
std::shared_ptr<PyTexture> PyTexture::derive(mcrf::Image img, const std::string& name) const
{
    auto out = PyTexture::from_image(std::move(img), sprite_width, sprite_height, name);
    if (!out) return nullptr;
    out->display_width = display_width;
    out->display_height = display_height;
    out->display_offset_x = display_offset_x;
    out->display_offset_y = display_offset_y;
    // Every tile is where it was, so a font atlas's tables still describe the result.
    if (font_atlas) out->font_atlas = std::make_unique<FontAtlasData>(*font_atlas);
    return out;
}

static bool texture_valid_or_raise(PyTextureObject* self)
{
    if (self->data) return true;
    PyErr_SetString(PyExc_RuntimeError, "Texture has invalid internal data (was __init__ called?)");
    return false;
}

PyObject* PyTexture::py_pixels(PyTextureObject* self, PyObject* Py_UNUSED(args))
{
    if (!texture_valid_or_raise(self)) return NULL;
    // No display check: the mirror is CPU memory, and a texture exists only if one was
    // available when it was made.
    const mcrf::Image& img = self->data->pixelImage();
    Py_ssize_t len = (Py_ssize_t)img.byteSize();
    return PyBytes_FromStringAndSize(len ? (const char*)img.pixels() : "", len);
}

PyObject* PyTexture::py_copy(PyTextureObject* self, PyObject* Py_UNUSED(args))
{
    if (!texture_valid_or_raise(self)) return NULL;
    if (!mcrf::require_display_py("Texture.copy()")) return NULL;  // #451: a GL texture
    auto out = self->data->derive(self->data->pixelImage(), self->data->source);
    if (!out) return NULL;
    return PyTexture::pyobject_for(out);
}

PyObject* PyTexture::py_tinted(PyTextureObject* self, PyObject* args, PyObject* kwds)
{
    static const char* keywords[] = {"color", nullptr};
    PyObject* color_obj;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "O", const_cast<char**>(keywords), &color_obj))
        return NULL;
    mcrf::Color c;
    if (!PyColor::to_color(color_obj, c)) return NULL;
    if (!texture_valid_or_raise(self)) return NULL;
    if (!mcrf::require_display_py("Texture.tinted()")) return NULL;  // #451: a GL texture

    // Per-channel multiply, alpha included: out = (src * c + 127) / 255, integer maths,
    // so white x c == c exactly and the result is the same on every backend.
    const mcrf::Image& src = self->data->pixelImage();
    auto size = src.size();
    size_t n = src.byteSize();
    const std::uint8_t* in = src.pixels();
    const unsigned mul[4] = {c.r, c.g, c.b, c.a};
    std::vector<std::uint8_t> buf(n);
    for (size_t i = 0; i < n; i++)
        buf[i] = (std::uint8_t)(((unsigned)in[i] * mul[i & 3] + 127) / 255);
    auto out = self->data->derive(mcrf::Image(size, buf.data()), self->data->source + "+tint");
    if (!out) return NULL;
    return PyTexture::pyobject_for(out);
}

// ============================================================================
// Methods table
// ============================================================================
// #600: code page 437 by byte value, the preset for Texture.from_font. Byte 0x00 (a blank on a
// PC) is U+2007 FIGURE SPACE, so the 256 are distinct; 0x01-0x1F and 0x7F are the PC's glyphs.
// tools/build_font.py checks the engine font has every one (its CP437_GLYPHS is this table).
static PyObject* texture_cp437(PyObject* cls, PyObject* Py_UNUSED(ignored))
{
    static const Py_UCS4 cp437[256] = {
    0x2007, 0x263A, 0x263B, 0x2665, 0x2666, 0x2663, 0x2660, 0x2022,  // 0x00
    0x25D8, 0x25CB, 0x25D9, 0x2642, 0x2640, 0x266A, 0x266B, 0x263C,  // 0x08
    0x25BA, 0x25C4, 0x2195, 0x203C, 0x00B6, 0x00A7, 0x25AC, 0x21A8,  // 0x10
    0x2191, 0x2193, 0x2192, 0x2190, 0x221F, 0x2194, 0x25B2, 0x25BC,  // 0x18
    0x0020, 0x0021, 0x0022, 0x0023, 0x0024, 0x0025, 0x0026, 0x0027,  // 0x20
    0x0028, 0x0029, 0x002A, 0x002B, 0x002C, 0x002D, 0x002E, 0x002F,  // 0x28
    0x0030, 0x0031, 0x0032, 0x0033, 0x0034, 0x0035, 0x0036, 0x0037,  // 0x30
    0x0038, 0x0039, 0x003A, 0x003B, 0x003C, 0x003D, 0x003E, 0x003F,  // 0x38
    0x0040, 0x0041, 0x0042, 0x0043, 0x0044, 0x0045, 0x0046, 0x0047,  // 0x40
    0x0048, 0x0049, 0x004A, 0x004B, 0x004C, 0x004D, 0x004E, 0x004F,  // 0x48
    0x0050, 0x0051, 0x0052, 0x0053, 0x0054, 0x0055, 0x0056, 0x0057,  // 0x50
    0x0058, 0x0059, 0x005A, 0x005B, 0x005C, 0x005D, 0x005E, 0x005F,  // 0x58
    0x0060, 0x0061, 0x0062, 0x0063, 0x0064, 0x0065, 0x0066, 0x0067,  // 0x60
    0x0068, 0x0069, 0x006A, 0x006B, 0x006C, 0x006D, 0x006E, 0x006F,  // 0x68
    0x0070, 0x0071, 0x0072, 0x0073, 0x0074, 0x0075, 0x0076, 0x0077,  // 0x70
    0x0078, 0x0079, 0x007A, 0x007B, 0x007C, 0x007D, 0x007E, 0x2302,  // 0x78
    0x00C7, 0x00FC, 0x00E9, 0x00E2, 0x00E4, 0x00E0, 0x00E5, 0x00E7,  // 0x80
    0x00EA, 0x00EB, 0x00E8, 0x00EF, 0x00EE, 0x00EC, 0x00C4, 0x00C5,  // 0x88
    0x00C9, 0x00E6, 0x00C6, 0x00F4, 0x00F6, 0x00F2, 0x00FB, 0x00F9,  // 0x90
    0x00FF, 0x00D6, 0x00DC, 0x00A2, 0x00A3, 0x00A5, 0x20A7, 0x0192,  // 0x98
    0x00E1, 0x00ED, 0x00F3, 0x00FA, 0x00F1, 0x00D1, 0x00AA, 0x00BA,  // 0xA0
    0x00BF, 0x2310, 0x00AC, 0x00BD, 0x00BC, 0x00A1, 0x00AB, 0x00BB,  // 0xA8
    0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x2561, 0x2562, 0x2556,  // 0xB0
    0x2555, 0x2563, 0x2551, 0x2557, 0x255D, 0x255C, 0x255B, 0x2510,  // 0xB8
    0x2514, 0x2534, 0x252C, 0x251C, 0x2500, 0x253C, 0x255E, 0x255F,  // 0xC0
    0x255A, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256C, 0x2567,  // 0xC8
    0x2568, 0x2564, 0x2565, 0x2559, 0x2558, 0x2552, 0x2553, 0x256B,  // 0xD0
    0x256A, 0x2518, 0x250C, 0x2588, 0x2584, 0x258C, 0x2590, 0x2580,  // 0xD8
    0x03B1, 0x00DF, 0x0393, 0x03C0, 0x03A3, 0x03C3, 0x00B5, 0x03C4,  // 0xE0
    0x03A6, 0x0398, 0x03A9, 0x03B4, 0x221E, 0x03C6, 0x03B5, 0x2229,  // 0xE8
    0x2261, 0x00B1, 0x2265, 0x2264, 0x2320, 0x2321, 0x00F7, 0x2248,  // 0xF0
    0x00B0, 0x2219, 0x00B7, 0x221A, 0x207F, 0x00B2, 0x25A0, 0x00A0,  // 0xF8
    };
    return PyUnicode_FromKindAndData(PyUnicode_4BYTE_KIND, cp437, 256);
}

PyMethodDef PyTexture::methods[] = {
    {"from_bytes", (PyCFunction)PyTexture::from_bytes, METH_VARARGS | METH_KEYWORDS | METH_CLASS,
     MCRF_METHOD(Texture, from_bytes,
         MCRF_SIG("(data: bytes, width: int, height: int, sprite_width: int, sprite_height: int, name: str = '<generated>')", "Texture"),
         MCRF_DESC("Create a Texture from raw RGBA pixel data."),
         MCRF_ARGS_START
         MCRF_ARG("data", "Raw RGBA bytes (length must equal width * height * 4)")
         MCRF_ARG("width", "Image width in pixels")
         MCRF_ARG("height", "Image height in pixels")
         MCRF_ARG("sprite_width", "Width of each sprite cell")
         MCRF_ARG("sprite_height", "Height of each sprite cell")
         MCRF_ARG("name", "Optional name for the texture (default: '<generated>')")
         MCRF_RETURNS("Texture: New texture containing the pixel data")
         MCRF_RAISES("ValueError", "If data length does not match width * height * 4")
         MCRF_NOTE("This is a class method. Useful for procedurally generated textures.")
     )},
    {"composite", (PyCFunction)PyTexture::composite, METH_VARARGS | METH_KEYWORDS | METH_CLASS,
     MCRF_METHOD(Texture, composite,
         MCRF_SIG("(layers: list[Texture], sprite_width: int, sprite_height: int, name: str = '<composite>')", "Texture"),
         MCRF_DESC("Alpha-composite multiple texture layers into a single texture."),
         MCRF_ARGS_START
         MCRF_ARG("layers", "List of Texture objects, composited bottom-to-top")
         MCRF_ARG("sprite_width", "Width of each sprite cell in the result")
         MCRF_ARG("sprite_height", "Height of each sprite cell in the result")
         MCRF_ARG("name", "Optional name for the composite texture")
         MCRF_RETURNS("Texture: New texture with all layers composited")
         MCRF_RAISES("ValueError", "If layers have different dimensions or list is empty")
         MCRF_NOTE("This is a class method. Uses Porter-Duff 'over' alpha compositing.")
     )},
    {"cp437", (PyCFunction)texture_cp437, METH_NOARGS | METH_CLASS,
     MCRF_METHOD(Texture, cp437,
         MCRF_SIG("()", "str"),
         MCRF_DESC("EXPERIMENTAL. Code page 437, the PC character set, as 256 characters in byte order: cp437()[b] is the character for byte b. "
                   "Pass it as from_font's codepoints for an atlas of all of it; the engine font has every one, none clipped."),
         MCRF_RETURNS("str: 0x01-0x1F and 0x7F are the PC's glyphs (smileys, card suits, arrows, house); 0x00 is U+2007 FIGURE SPACE, a blank")
         MCRF_NOTE("This is a class method.")
         MCRF_LINK("docs/terminal.md", "TerminalLayer guide: coverage")
     )},
    {"from_font", (PyCFunction)PyTexture::from_font, METH_VARARGS | METH_KEYWORDS | METH_CLASS,
     MCRF_METHOD(Texture, from_font,
         MCRF_SIG("(font: Font, size: int, codepoints=[(0x20, 0x7E), (0x2500, 0x257F)], cell: tuple[int, int] = None, bold: Font = None, italic: Font = None)", "Texture"),
         MCRF_DESC("EXPERIMENTAL (not part of the 1.0 freeze). Rasterise a font once into a static tile atlas of white-on-transparent glyphs. "
                   "Tile 0 is a box (drawn for codepoints the texture lacks), tile 1 is a solid white tile, then the glyphs in codepoint order, "
                   "then the bold and italic faces' glyphs. A wide (East Asian Wide/Fullwidth) glyph takes two adjacent tiles. The underline and strike-through stripes are kept inside the cell."),
         MCRF_ARGS_START
         MCRF_ARG("font", "The Font to rasterise")
         MCRF_ARG("size", "Pixel size, 1 to 2048 (a Caption's font_size)")
         MCRF_ARG("codepoints", "A str (each character), or an iterable of ints, 1-char strs and inclusive (first, last) pairs")
         MCRF_ARG("cell", "(width, height) of one tile; default is the font's ascent + descent by the ceiling of the widest advance among the codepoints, so no glyph between ascender and descender is clipped; box-drawing and block elements (U+2500-U+259F) are stretched to the cell so they tile")
         MCRF_ARG("bold", "Font for the bold face; its glyphs for the same codepoints go in the same atlas")
         MCRF_ARG("italic", "Font for the italic face")
         MCRF_RETURNS("Texture: sprite_width/height is the cell; use index() to map codepoints to tiles")
         MCRF_RAISES("ValueError", "size, cell or codepoints is invalid, no codepoint is in any of the fonts, a glyph is a colour bitmap, or the atlas would exceed the maximum texture size")
         MCRF_RAISES("TypeError", "font/bold/italic is not a Font, codepoints has the wrong type (a bare (a, b) tuple is rejected as ambiguous; a bool is not a codepoint), or cell is not a pair of ints")
         MCRF_RAISES("RuntimeError", "no display (#451)")
         MCRF_NOTE("Glyphs larger than the cell are clipped and listed in clipped (variant_clipped). Bold-italic is not a face of its own: index(..., bold=True, italic=True) gives the bold tile.")
         MCRF_NOTE("Coverage: code page 437 (Texture.cp437()) is the baseline every font should convert cleanly; the engine font has all of it. Anything beyond it is an extra. Check the glyphs you plan to use (missing, clipped) and ship a prebuilt texture if a font does not convert cleanly.")
         MCRF_LINK("docs/terminal.md", "TerminalLayer guide: building an atlas")
     )},
    {"index", (PyCFunction)PyTexture::py_index, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Texture, index,
         MCRF_SIG("(codepoint: str | int, bold: bool = False, italic: bool = False)", "int"),
         MCRF_DESC("EXPERIMENTAL. Tile index of a codepoint in a texture built by from_font; the left half's index for a wide glyph (the right half is index + 1). "
                   "A requested bold/italic face that the texture lacks, or that lacks this codepoint, falls back to the regular tile "
                   "(glyph(tile) says which face a tile is from, so the caller can fake the style). Returns 0, the box tile, only "
                   "when no usable face has the codepoint."),
         MCRF_ARGS_START
         MCRF_ARG("codepoint", "A one-character str or an int")
         MCRF_ARG("bold", "Look in the bold face, if the texture has one")
         MCRF_ARG("italic", "Look in the italic face, if the texture has one (bold wins when both are given)")
         MCRF_RETURNS("int: tile index")
         MCRF_RAISES("ValueError", "the texture was not built by from_font, or codepoint is not a single character / valid codepoint")
         MCRF_RAISES("TypeError", "codepoint is not a str or int")
     )},
    {"glyph", (PyCFunction)PyTexture::py_glyph, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Texture, glyph,
         MCRF_SIG("(tile: int)", "tuple[int, bool, bool] | None"),
         MCRF_DESC("EXPERIMENTAL. Reverse of index(): (codepoint, bold, italic) of the glyph in a tile, bold/italic naming the face it came from."),
         MCRF_ARGS_START
         MCRF_ARG("tile", "Tile index")
         MCRF_RETURNS("The tuple, or None for the box tile, the white tile, the right half of a wide glyph, or a padding tile")
         MCRF_RAISES("IndexError", "tile is outside the texture's tiles")
         MCRF_RAISES("ValueError", "the texture was not built by from_font")
     )},
    {"is_wide", (PyCFunction)PyTexture::py_is_wide, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Texture, is_wide,
         MCRF_SIG("(codepoint: str | int)", "bool"),
         MCRF_DESC("EXPERIMENTAL. Whether a codepoint takes two terminal cells, so from_font gives it two tiles (index() and index() + 1). The table follows libghostty-vt's width rule (East Asian Wide/Fullwidth, regional indicators, U+2E3A/B; marks are never wide; Unicode 18), so a TerminalLayer draws it across the cells its terminal gives it. Depends on the codepoint only, not on the texture."),
         MCRF_ARGS_START
         MCRF_ARG("codepoint", "A one-character str or an int")
         MCRF_RETURNS("bool")
         MCRF_RAISES("ValueError", "the texture was not built by from_font, or codepoint is invalid")
     )},
    {"hsl_shift", (PyCFunction)PyTexture::hsl_shift, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Texture, hsl_shift,
         MCRF_SIG("(hue_shift: float, sat_shift: float = 0.0, lit_shift: float = 0.0)", "Texture"),
         MCRF_DESC("Create a new texture with HSL color adjustments applied."),
         MCRF_ARGS_START
         MCRF_ARG("hue_shift", "Hue rotation in degrees [0.0, 360.0)")
         MCRF_ARG("sat_shift", "Saturation adjustment [-1.0, 1.0] (default 0.0)")
         MCRF_ARG("lit_shift", "Lightness adjustment [-1.0, 1.0] (default 0.0)")
         MCRF_RETURNS("Texture: New texture with color-shifted pixels")
         MCRF_NOTE("Preserves alpha channel. Skips fully transparent pixels.")
     )},
    {"pixels", (PyCFunction)PyTexture::py_pixels, METH_NOARGS,
     MCRF_METHOD(Texture, pixels,
         MCRF_SIG("()", "bytes"),
         MCRF_DESC("The texture's pixels as RGBA8 bytes, row-major from the top row down: "
                   "pixel (x, y) is at offset (y * width + x) * 4."),
         MCRF_RETURNS("bytes: a copy (never a live view), width * height * 4 long, where width = sheet_width * sprite_width and height = sheet_height * sprite_height for an evenly divided sheet")
         MCRF_NOTE("Read from the texture's CPU copy of its pixels, so it works headless and on the web without reading the GPU back.")
     )},
    {"copy", (PyCFunction)PyTexture::py_copy, METH_NOARGS,
     MCRF_METHOD(Texture, copy,
         MCRF_SIG("()", "Texture"),
         MCRF_DESC("A new, independent texture with the same pixels and geometry "
                   "(sprite size, display bounds, source, and a font atlas's tile tables)."),
         MCRF_RETURNS("Texture: a new texture that shares nothing with this one")
         MCRF_RAISES("RuntimeError", "no display (#451)")
     )},
    {"tinted", (PyCFunction)PyTexture::py_tinted, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(Texture, tinted,
         MCRF_SIG("(color: Color | tuple[int, int, int] | tuple[int, int, int, int] | str)", "Texture"),
         MCRF_DESC("A new texture with every pixel multiplied by color, channel by channel, alpha included: "
                   "out = (src * color + 127) // 255. White becomes exactly color, grey keeps its shade, "
                   "and anti-aliased edges keep their alpha. Colour a white or grey sheet with this; "
                   "hsl_shift cannot, since grey has no hue."),
         MCRF_ARGS_START
         MCRF_ARG("color", "Anything Color() accepts: a Color, an (r, g, b[, a]) tuple of ints 0-255, or a colour name / '#hex' string")
         MCRF_RETURNS("Texture: a new texture with the same geometry; this one is unchanged")
         MCRF_RAISES("TypeError", "color is not a colour value")
         MCRF_RAISES("ValueError", "a component is outside 0-255, or the colour name is unknown")
         MCRF_RAISES("RuntimeError", "no display (#451)")
     )},
    {NULL}  // Sentinel
};
