#include "UICaption.h"
#include "InputDocs.h"
#include <algorithm>
#include <cmath>
#include "PyWrap.h"
#include "GameEngine.h"
#include "PyColor.h"
#include "PyVector.h"
#include "PyFont.h"
#include "PythonObjectCache.h"
#include "PyAlignment.h"
#include "PyShader.h"  // #106: Shader support
#include "PyUniformCollection.h"  // #106: Uniform collection support
#include "UIFrame.h"          // parent= kwarg: Frame parent type
#include "PyGridData.h"           // parent= kwarg: Grid/GridView parent type
#include "PySceneObject.h"    // parent= kwarg: Scene parent type
// UIDrawable methods now in UIBase.h
#include "McRFPy_Doc.h"
#include "render/Geometry.h"
#include "render/text/Font.h"

UICaption::UICaption()
: baseline(PyTextBaseline::default_baseline)  // #478: copied, so a later default change won't move it
{
    // Initialize text with safe defaults
    text.setString("");
    position = mcrf::Vector2f(0.0f, 0.0f);  // Set base class position
    text.setCharacterSize(12);
    text.setFillColor(mcrf::Color::White);
    text.setOutlineColor(mcrf::Color::Black);
    text.setOutlineThickness(0.0f);
}

void UICaption::setFont(std::shared_ptr<PyFont> font)
{
    font_data = std::move(font);
    if (font_data) text.setFont(font_data->font);
    layoutChanged();  // #820: the line box is the font's
}

bool UICaption::baselineShift(float& dy) const
{
    if (!text.font()) { dy = 0.0f; return true; }  // no font, no glyphs to place
    const float size = static_cast<float>(text.characterSize());
    // The text layout puts the first baseline at y = character size: EM_TOP needs no metrics.
    if (baseline == TextBaseline::EM_TOP) { dy = 0.0f; return true; }
    float ascent;
    if (!font_data || !font_data->ascent(text.characterSize(), ascent)) return false;
    float want = 0.0f;
    switch (baseline) {
        case TextBaseline::TOP:      want = ascent; break;
        case TextBaseline::BASELINE: want = 0.0f;   break;
        case TextBaseline::EM_TOP:   want = size;   break;
    }
    dy = want - size;
    return true;
}

bool UICaption::syncTextLayout()
{
    float dy;
    if (!baselineShift(dy)) return false;
    // Moving the glyphs by dy is the old sf::Text's origin -dy (textPlacement). #692: origin
    // and rotation are applied at draw time (drawAffine).
    text_dy = dy;
    return true;
}

mcrf::render::Affine2D UICaption::textPlacement() const
{
    return mcrf::render::geom::placement(position, mcrf::Vector2f(0.0f, -text_dy));
}

bool UICaption::syncTextLayoutOrRaise()
{
    if (syncTextLayout()) return true;
    PyErr_Format(PyExc_ValueError,
        "Caption: the font has no ascent at font_size %u, so its text can't be placed "
        "(baseline needs the font's metrics)", text.characterSize());
    return false;
}

void UICaption::render(mcrf::Vector2f offset, mcrf::render::RenderContext& ctx)
{
    // Check visibility
    if (!visible) return;

    // Apply opacity (multiply with fill_color alpha)
    auto color = text.fillColor();
    std::uint8_t original_alpha = color.a;
    color.a = static_cast<std::uint8_t>(original_alpha * opacity);
    text.setFillColor(color);

    // The baseline (#478; origin and rotation come from drawAffine). Text that can't be placed is not
    // drawn at a guessed position; say so once.
    if (!syncTextLayout()) {
        if (!layout_warned) {
            layout_warned = true;
            std::cerr << "Caption: font has no ascent at font_size " << text.characterSize()
                      << "; its text is not drawn (#478)" << std::endl;
        }
        color.a = original_alpha;
        text.setFillColor(color);
        return;
    }

    // #106: Shader rendering path
    if (shader && shader->program) {
        // Get the text bounds for rendering
        auto bounds = text.globalBounds(textPlacement());

        // #755 S5: this draw's own intermediate (a transient target the game resolution's size,
        // as the shared intermediate was): a later shader draw in the frame gets another.
        mcrf::render::Target* intermediate = nullptr;
        try {
            intermediate = &ctx.transient(Resources::game->getGameResolution());
        } catch (const mcrf::render::DeviceError& e) {
            PyErr_Format(PyExc_RuntimeError, "Caption: could not create its shader's render target: %s", e.what());
            mcrf::print_callback_exception();
            color.a = original_alpha;
            text.setFillColor(color);
            return;
        }

        // #692 (Review S8): the intermediate holds the text in its local space, moved by a
        // whole-pixel `shift` so that ink above or left of pos (a BASELINE caption's glyphs)
        // is not cut off, and is placed with the same transform as the plain path.
        // #563: the content goes in at its own alpha (premultiplied by the plain blend); opacity is
        // applied once, as the shader's gl_Color = (o, o, o, o).
        const mcrf::FloatRect ink = localBounds();
        const mcrf::Vector2f shift(std::max(0.0f, -std::floor(ink.left)),
                                 std::max(0.0f, -std::floor(ink.top)));
        // #755 S7: the same layout at the shift (no copy of the text per frame).
        text.setFillColor(mcrf::Color(color.r, color.g, color.b, original_alpha));
        {
            auto pass = ctx.beginPass(*intermediate, mcrf::Color::Transparent,
                                      mcrf::render::View::pixels(intermediate->size()));
            text.draw(ctx, mcrf::render::geom::placement(shift, mcrf::Vector2f(0.0f, -text_dy)));
        }

        // Create result sprite from intermediate texture (the whole of it)
        mcrf::render::Sprite result_sprite;
        result_sprite.setTextureRect(mcrf::IntRect(0, 0, static_cast<int>(intermediate->size().x),
                                                   static_cast<int>(intermediate->size().y)));
        result_sprite.setPosition(-shift);
        const auto o = static_cast<std::uint8_t>(255 * opacity);
        result_sprite.setColor(mcrf::Color(o, o, o, o));

        // #755 S6: this draw's uniforms (the shader's, the engine's, then this caption's)
        mcrf::Vector2f resolution(bounds.width, bounds.height);
        const auto values = PyShader::drawUniforms(ctx, *shader, resolution, uniforms.get());

        // Draw with shader: premultiplied out, composited once (#563)
        mcrf::render::Pipeline p;
        p.shader = shader->program.handle();
        p.blend = mcrf::render::Blend::Premultiplied;
        result_sprite.draw(ctx, intermediate->handle(),
                           mcrf::render::Affine2D{} * mcrf::render::Affine2D::translate(offset) * localToParent(),
                           p, values);
    } else {
        // Standard rendering path (no shader): drawAffine first, then the text's placement,
        // combined in that order as the old sf::Text draw combined them.
        auto placed = ctx.push(drawAffine(offset));
        text.draw(ctx, textPlacement());
    }

    // Restore original alpha
    color.a = original_alpha;
    text.setFillColor(color);
}

PyObjectsEnum UICaption::derived_type()
{
    return PyObjectsEnum::UICAPTION;
}

mcrf::FloatRect UICaption::localBounds() const
{
    float dy;
    if (!baselineShift(dy)) return mcrf::FloatRect(0.f, 0.f, 0.f, 0.f);  // not drawn
    mcrf::FloatRect ink = text.localBounds();
    ink.top += dy;
    return ink;
}

mcrf::FloatRect UICaption::layoutBounds() const
{
    mcrf::FloatRect ink = localBounds();
    ink.left += position.x;
    ink.top += position.y;
    return ink;
}

bool UICaption::lineBox(mcrf::FloatRect& out) const
{
    float dy;
    if (!baselineShift(dy) || !font_data) return false;
    PyFont::Metrics m;
    if (!font_data->metrics(text.characterSize(), m)) return false;
    const std::string& s = text.string();
    const auto breaks = static_cast<float>(std::count(s.begin(), s.end(), '\n'));
    // The layout's first baseline is at y = character size in text space; the baseline shift
    // moves it to caption-local space (textPlacement, without pos).
    const float first_baseline = static_cast<float>(text.characterSize()) + dy;
    out = mcrf::FloatRect(0.f, first_baseline - m.ascent, text.advance(),
                          m.ascent + m.descent + breaks * text.lineAdvance());
    return true;
}

mcrf::FloatRect UICaption::alignmentBounds() const
{
    mcrf::FloatRect box;
    // A caption whose font has no metrics at its size is not drawn (render warns): place it as
    // an empty box at pos.
    if (!lineBox(box)) return mcrf::FloatRect(position.x, position.y, 0.f, 0.f);
    box.left += position.x;
    box.top += position.y;
    return box;
}

void UICaption::move(float dx, float dy)
{
    position.x += dx;
    position.y += dy;
}

void UICaption::resize(float w, float h)
{
    // Implement multiline text support by setting bounds
    // Width constraint enables automatic word wrapping
    if (w > 0) {
        // Store the requested width for word wrapping
        // Note: text layout has no direct width constraint, but we can
        // implement basic word wrapping by inserting newlines
        
        // For now, we'll store the constraint for future use
        // A full implementation would need to:
        // 1. Split text into words
        // 2. Measure each word's width
        // 3. Insert newlines where needed
        // This is a placeholder that at least acknowledges the resize request
        
        // TODO: Implement proper word wrapping algorithm
        // For now, just mark that resize was called
        markDirty();
    }
}

PyObject* UICaption::get_float_member(PyUICaptionObject* self, void* closure)
{
    auto member_ptr = reinterpret_cast<intptr_t>(closure);
    if (member_ptr == 0)
        return PyFloat_FromDouble(self->data->position.x);
    else if (member_ptr == 1)
        return PyFloat_FromDouble(self->data->position.y);
    else if (member_ptr == 4)
        return PyFloat_FromDouble(self->data->text.outlineThickness());
    else if (member_ptr == 5)
        return PyLong_FromLong(self->data->text.characterSize());
    else
    {
        PyErr_SetString(PyExc_AttributeError, "Invalid attribute");
        return nullptr;
    }
}

int UICaption::set_float_member(PyUICaptionObject* self, PyObject* value, void* closure)
{
    float val;
    auto member_ptr = reinterpret_cast<intptr_t>(closure);
    // outline / font_size keep checkGlyphSize's own range message for nan, inf and out of range
    {
        static const char* const member_names[] = {"x", "y", "?", "?", "outline", "font_size"};
        const bool glyph = member_ptr == 4 || member_ptr == 5;
        if (!mcrf::to_float(value, val, (member_ptr >= 0 && member_ptr < 6) ? member_names[member_ptr] : "value",
                            !glyph)) return -1;
    }
    if (member_ptr == 0) { //x
        self->data->position.x = val;
        self->data->markCompositeDirty(); // #289: position change invalidates parent cache
    }
    else if (member_ptr == 1) { //y
        self->data->position.y = val;
        self->data->markCompositeDirty(); // #289: position change invalidates parent cache
    }
    else if (member_ptr == 4) { //outline
        if (!checkGlyphSize("outline", val)) return -1;  // #463
        self->data->text.setOutlineThickness(val);
        self->data->layoutChanged();  // #820
        self->data->markDirty(); // #289: content change invalidates own + parent cache
    }
    else if (member_ptr == 5) { // character size
        if (!checkGlyphSize("font_size", val)) return -1;  // #463 (was a silent clamp, #309)
        const unsigned int old_size = self->data->text.characterSize();
        self->data->text.setCharacterSize(static_cast<unsigned int>(val));
        if (!self->data->syncTextLayoutOrRaise()) {  // #478
            self->data->text.setCharacterSize(old_size);
            return -1;
        }
        self->data->layoutChanged();  // #820: the line box scales with the size
        self->data->markDirty(); // #289: content change invalidates own + parent cache
    }
    return 0;
}

PyObject* UICaption::get_color_member(PyUICaptionObject* self, void* closure)
{
    // TODO: migrate this code to a switch statement - validate closure & return values in one tighter, more extensible structure

    // validate closure (should be impossible to be wrong, but it's thorough)
    auto member_ptr = reinterpret_cast<intptr_t>(closure);
    if (member_ptr != 0 && member_ptr != 1)
    {
        PyErr_SetString(PyExc_AttributeError, "Invalid attribute");
        return nullptr;
    }

    // TODO: manually calling tp_alloc to create a PyColorObject seems like an antipattern
    // fetch correct member data
    mcrf::Color color;

    if (member_ptr == 0)
    {
        color = self->data->text.fillColor();
    }
    else if (member_ptr == 1)
    {
        color = self->data->text.outlineColor();
    }

    return PyColor(color).pyObject();
}

int UICaption::set_color_member(PyUICaptionObject* self, PyObject* value, void* closure)
{
    auto member_ptr = reinterpret_cast<intptr_t>(closure);
    mcrf::Color color;
    if (!PyColor::to_color(value, color)) return -1;  // #450

    if (member_ptr == 0)
    {
        self->data->text.setFillColor(color);
        self->data->markDirty(); // #289: color change invalidates own + parent cache
    }
    else if (member_ptr == 1)
    {
        self->data->text.setOutlineColor(color);
        self->data->markDirty(); // #289: color change invalidates own + parent cache
    }
    else
    {
        PyErr_SetString(PyExc_AttributeError, "Invalid attribute");
        return -1;
    }

    return 0;
}


// Define the PyObjectType alias for the macros
typedef PyUICaptionObject PyObjectType;

// Method definitions
PyMethodDef UICaption_methods[] = {
    UIDRAWABLE_METHODS,
    {NULL}  // Sentinel
};

PyObject* UICaption::get_text(PyUICaptionObject* self, void* closure)
{
    const std::string& text = self->data->text.string();  // #477: the UTF-8 it was given
    return PyUnicode_FromStringAndSize(text.data(), text.size());
}

int UICaption::set_text(PyUICaptionObject* self, PyObject* value, void* closure)
{
    mcrf::PyRef s(PyObject_Str(value));
    if (!s) return -1;
    Py_ssize_t len = 0;
    const char* utf8 = PyUnicode_AsUTF8AndSize(s.get(), &len);  // fails on lone surrogates
    if (!utf8) return -1;
    self->data->text.setString(std::string(utf8, len));  // #477: UTF-8
    self->data->layoutChanged();  // #820: the advance and the line count follow the text
    self->data->markDirty(); // #289: text change invalidates own + parent cache
    return 0;
}

PyObject* UICaption::get_font(PyUICaptionObject* self, void* closure)
{
    // #320: read-only Font getter. self->font is populated at construction with
    // either the supplied Font or a wrapper around the engine default font.
    if (self->font) {
        Py_INCREF(self->font);
        return self->font;
    }
    Py_RETURN_NONE;
}

PyObject* UICaption::get_size(PyUICaptionObject* self, void* closure)
{
    auto bounds = self->data->text.globalBounds(self->data->textPlacement());
    return PyVector(mcrf::Vector2f(bounds.width, bounds.height)).pyObject();
}

PyObject* UICaption::get_w(PyUICaptionObject* self, void* closure)
{
    auto bounds = self->data->text.globalBounds(self->data->textPlacement());
    return PyFloat_FromDouble(bounds.width);
}

PyObject* UICaption::get_h(PyUICaptionObject* self, void* closure)
{
    auto bounds = self->data->text.globalBounds(self->data->textPlacement());
    return PyFloat_FromDouble(bounds.height);
}

// #479: pen advance of the widest line (glyph advances + kerning), not ink extent.
// Outline does not change it; trailing spaces count. TextLayout::advance is that, in text space.
PyObject* UICaption::get_advance(PyUICaptionObject* self, void* closure)
{
    return PyFloat_FromDouble(self->data->text.advance());
}

// #478: the caption's font metrics at its font_size; raises like the setters do.
static bool caption_metrics(PyUICaptionObject* self, PyFont::Metrics& m)
{
    if (!self->data->font_data) {
        PyErr_SetString(PyExc_ValueError, "Caption has no font");
        return false;
    }
    return self->data->font_data->metricsOrRaise(self->data->text.characterSize(), m);
}

PyObject* UICaption::get_metric(PyUICaptionObject* self, void* closure)
{
    PyFont::Metrics m;
    if (!caption_metrics(self, m)) return NULL;
    switch (reinterpret_cast<intptr_t>(closure)) {
        case 0: return PyFloat_FromDouble(m.ascent);
        case 1: return PyFloat_FromDouble(m.descent);
        default: return PyFloat_FromDouble(m.line_height);
    }
}

PyObject* UICaption::get_baseline_y(PyUICaptionObject* self, void* closure)
{
    PyFont::Metrics m;
    if (!caption_metrics(self, m)) return NULL;
    if (!self->data->syncTextLayoutOrRaise()) return NULL;
    // Where the text layout puts its first baseline, in text space (y = font size); the
    // text's placement (position, baseline shift) takes it to the caption's parent space.
    const float local = static_cast<float>(self->data->text.characterSize());
    // #692: text space -> caption-local (the baseline shift) -> parent (origin, rotation)
    const mcrf::Vector2f in_caption = self->data->textPlacement().apply(mcrf::Vector2f(0.0f, local))
                                    - self->data->position;
    return PyFloat_FromDouble(self->data->localToParentPoint(in_caption).y);
}

PyObject* UICaption::get_baseline(PyUICaptionObject* self, void* closure)
{
    return PyTextBaseline::to_python(self->data->baseline);
}

int UICaption::set_baseline(PyUICaptionObject* self, PyObject* value, void* closure)
{
    if (!value) {
        PyErr_SetString(PyExc_AttributeError, "cannot delete 'baseline'");
        return -1;
    }
    TextBaseline b;
    if (!PyTextBaseline::from_arg(value, &b)) return -1;
    const TextBaseline old = self->data->baseline;
    self->data->baseline = b;
    if (!self->data->syncTextLayoutOrRaise()) {
        self->data->baseline = old;
        return -1;
    }
    self->data->layoutChanged();  // #820: an aligned caption's line box stays where it was put
    self->data->markCompositeDirty();  // the text moved, as a position change does
    return 0;
}

PyGetSetDef UICaption::getsetters[] = {
    {"x", (getter)UIDrawable::get_float_member, (setter)UIDrawable::set_float_member,
     MCRF_PROPERTY(x, "X coordinate of top-left corner (float)."),
     (void*)((intptr_t)PyObjectsEnum::UICAPTION << 8 | 0)},
    {"y", (getter)UIDrawable::get_float_member, (setter)UIDrawable::set_float_member,
     MCRF_PROPERTY(y, "Y coordinate of top-left corner (float)."),
     (void*)((intptr_t)PyObjectsEnum::UICAPTION << 8 | 1)},
    {"pos", (getter)UIDrawable::get_pos, (setter)UIDrawable::set_pos,
     MCRF_PROPERTY(pos, "Position as (x, y) Vector."),
     (void*)PyObjectsEnum::UICAPTION},
    {"grid_pos", (getter)UIDrawable::get_grid_pos, (setter)UIDrawable::set_grid_pos,
     MCRF_PROPERTY(grid_pos, "Position in grid tile coordinates (Vector). Only valid when parent is a Grid."),
     (void*)PyObjectsEnum::UICAPTION},
    {"grid_size", (getter)UIDrawable::get_grid_size, (setter)UIDrawable::set_grid_size,
     MCRF_PROPERTY(grid_size, "Size in grid tile coordinates (Vector). Only valid when parent is a Grid."),
     (void*)PyObjectsEnum::UICAPTION},
    {"size", (getter)UICaption::get_size, NULL,
     MCRF_PROPERTY(size, "Text dimensions as Vector (read-only)."),
     NULL},
    {"w", (getter)UICaption::get_w, NULL,
     MCRF_PROPERTY(w, "Text width in pixels (float, read-only)."),
     NULL},
    {"h", (getter)UICaption::get_h, NULL,
     MCRF_PROPERTY(h, "Text height in pixels (float, read-only)."),
     NULL},
    {"advance", (getter)UICaption::get_advance, NULL,
     MCRF_PROPERTY(advance,
         "Pen advance of the text in pixels (float, read-only): sum of glyph advances plus kerning "
         "for the widest line. Unlike w, it includes trailing spaces and side bearings, so it is where "
         "the next span starts. Unaffected by outline."
     ), NULL},
    {"ascent", (getter)UICaption::get_metric, NULL,
     MCRF_PROPERTY(ascent,
         "Font ascent at this caption's font_size, in px above the baseline (float, read-only). "
         "Raises ValueError if the font has no metrics at that size."
     ), (void*)0},
    {"descent", (getter)UICaption::get_metric, NULL,
     MCRF_PROPERTY(descent,
         "Font descent at this caption's font_size, in px below the baseline, positive "
         "(float, read-only). Raises like ascent."
     ), (void*)1},
    {"line_height", (getter)UICaption::get_metric, NULL,
     MCRF_PROPERTY(line_height,
         "Baseline-to-baseline distance between lines of multi-line text at this font_size, "
         "in px (float, read-only). Raises like ascent."
     ), (void*)2},
    {"baseline_y", (getter)UICaption::get_baseline_y, NULL,
     MCRF_PROPERTY(baseline_y,
         "Y of the first line's baseline where the text starts, in parent coordinates "
         "(float, read-only): y + ascent for TOP, y for BASELINE, y + font_size for EM_TOP, with "
         "origin (0, 0); origin and rotation move it with the text (pos places origin). Raises like ascent."
     ), NULL},
    {"baseline", (getter)UICaption::get_baseline, (setter)UICaption::set_baseline,
     MCRF_PROPERTY(baseline,
         "Which line of the first text line sits at pos.y (TextBaseline). TOP: the line "
         "top, baseline at pos.y + font ascent, so a caption at a grid cell's top-left draws "
         "over that cell. BASELINE: pos.y is the baseline. EM_TOP: baseline at pos.y + "
         "font_size (the pre-0.3.3 placement). Defaults to mcrfpy.default_text_baseline as it "
         "was when the caption was made. Bounds, w, h and advance follow the drawn text."
     ), NULL},
    {"outline", (getter)UICaption::get_float_member, (setter)UICaption::set_float_member,
     MCRF_PROPERTY(outline, "Thickness of the text outline border in pixels (float), 0 to 2048. Raises ValueError outside that range."),
     (void*)4},
    {"fill_color", (getter)UICaption::get_color_member, (setter)UICaption::set_color_member,
     MCRF_PROPERTY(fill_color,
         "Fill color of the text (Color). Returns a copy; modifying components requires reassignment. "
         "For animation, use 'fill_color.r', 'fill_color.g', etc."
     ), (void*)0},
    {"outline_color", (getter)UICaption::get_color_member, (setter)UICaption::set_color_member,
     MCRF_PROPERTY(outline_color,
         "Outline color of the text (Color). Returns a copy; modifying components requires reassignment. "
         "For animation, use 'outline_color.r', 'outline_color.g', etc."
     ), (void*)1},
    //{"children", (getter)PyUIFrame_get_children, NULL, "UICollection of objects on top of this one", NULL},
    {"text", (getter)UICaption::get_text, (setter)UICaption::set_text,
     MCRF_PROPERTY(text, "The text string displayed by this Caption (str)."),
     NULL},
    {"font", (getter)UICaption::get_font, NULL,
     MCRF_PROPERTY(font,
         "Font used for text rendering (Font, read-only). Reflects the engine "
         "default font when none was provided at construction."
     ), NULL},
    {"font_size", (getter)UICaption::get_float_member, (setter)UICaption::set_float_member,
     MCRF_PROPERTY(font_size, "Font size in pixels (int), 0 to 2048. Raises ValueError outside that range."),
     (void*)5},
    {"on_click", (getter)UIDrawable::get_click, (setter)UIDrawable::set_click,
     MCRF_PROPERTY(on_click, MCRF_DOC_ON_CLICK), (void*)PyObjectsEnum::UICAPTION},
    {"z_index", (getter)UIDrawable::get_int, (setter)UIDrawable::set_int,
     MCRF_PROPERTY(z_index,
         "Z-order for rendering (lower values rendered first). "
         "Automatically triggers scene resort when changed."
     ), (void*)PyObjectsEnum::UICAPTION},
    {"name", (getter)UIDrawable::get_name, (setter)UIDrawable::set_name,
     MCRF_PROPERTY(name, "Name for finding elements (str)."),
     (void*)PyObjectsEnum::UICAPTION},
    UIDRAWABLE_GETSETTERS,
    UIDRAWABLE_PARENT_GETSETTERS(PyObjectsEnum::UICAPTION),
    UIDRAWABLE_ALIGNMENT_GETSETTERS(PyObjectsEnum::UICAPTION),
    UIDRAWABLE_SHADER_GETSETTERS(PyObjectsEnum::UICAPTION),
    UIDRAWABLE_ROTATION_GETSETTERS(PyObjectsEnum::UICAPTION),
    {NULL}
};

PyObject* UICaption::repr(PyUICaptionObject* self)
{
    std::ostringstream ss;
    if (!self->data) ss << "<Caption (invalid internal object)>";
    else {
        const auto& text = self->data->text;
        auto fc = text.fillColor();
        auto oc = text.outlineColor();
        ss << "<Caption (x=" << self->data->position.x << ", y=" << self->data->position.y << ", " <<
            "text='" << text.string() << "', " <<
            "outline=" << text.outlineThickness() << ", " <<
            "fill_color=(" << (int)fc.r << ", " << (int)fc.g << ", " << (int)fc.b << ", " << (int)fc.a <<"), " <<
            "outline_color=(" << (int)oc.r << ", " << (int)oc.g << ", " << (int)oc.b << ", " << (int)oc.a <<"), " <<
            ")>";
    }
    std::string repr_str = ss.str();
    return PyUnicode_DecodeUTF8(repr_str.c_str(), repr_str.size(), "replace");
}

int UICaption::init(PyUICaptionObject* self, PyObject* args, PyObject* kwds)
{
    using namespace mcrfpydef;
    
    // Define all parameters with defaults
    PyObject* pos_obj = nullptr;
    PyObject* font = nullptr;
    const char* text = "";
    PyObject* fill_color = nullptr;
    PyObject* outline_color = nullptr;
    double outline = 0.0f;
    double font_size = 16.0f;
    PyObject* click_handler = nullptr;
    int visible = 1;
    double opacity = 1.0f;
    int z_index = 0;
    const char* name = nullptr;
    double x = 0.0f, y = 0.0f;
    PyObject* align_obj = nullptr;  // Alignment enum or None
    double margin = 0.0f;
    double horiz_margin = -1.0f;
    double vert_margin = -1.0f;
    PyObject* parent_obj = nullptr;  // Auto-attach parent (Frame, Scene, or Grid)
    PyObject* baseline_obj = nullptr;  // #478: TextBaseline; default_text_baseline if omitted

    // Keywords list: pos, font, and text are positional-or-keyword (matching the
    // documented Caption(pos, font, text, ...) signature and the Sprite/Entity
    // convention). Everything after the '$' separator is keyword-only. (#320)
    static const char* kwlist[] = {
        "pos", "font", "text",
        // Keyword-only args follow:
        "fill_color", "outline_color", "outline", "font_size", "on_click",
        "visible", "opacity", "z_index", "name", "x", "y",
        "align", "margin", "horiz_margin", "vert_margin",
        "parent", "baseline",
        nullptr
    };

    // '$' marker makes all following args keyword-only (Python 3.3+ format extension).
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|OOz$OOddOidizddOdddOO", const_cast<char**>(kwlist),
                                     &pos_obj, &font, &text,  // pos+font+text are positional-or-keyword
                                     &fill_color, &outline_color, &outline, &font_size, &click_handler,
                                     &visible, &opacity, &z_index, &name, &x, &y,
                                     &align_obj, &margin, &horiz_margin, &vert_margin,
                                     &parent_obj, &baseline_obj)) {
        return -1;
    }
    
    // pos: the checked converter (#540 item 12); without it the x / y keywords are used.
    if (pos_obj) {
        mcrf::Vector2f v;
        if (!mcrf::to_vector2f(pos_obj, v, "pos")) return -1;
        x = v.x;
        y = v.y;
    }
    if (!mcrf::require_finite(x, "x") || !mcrf::require_finite(y, "y") ||
        !mcrf::require_finite(opacity, "opacity") || !mcrf::require_finite(margin, "margin") ||
        !mcrf::require_finite(horiz_margin, "horiz_margin") || !mcrf::require_finite(vert_margin, "vert_margin")) {
        return -1;
    }

    // Handle font argument
    std::shared_ptr<PyFont> pyfont = nullptr;
    if (font && font != Py_None) {
        if (!PyObject_TypeCheck(font, &mcrfpydef::PyFontType)) {
            PyErr_SetString(PyExc_TypeError, "font must be a mcrfpy.Font instance");
            return -1;
        }
        auto obj = (PyFontObject*)font;
        pyfont = obj->data;
    }
    
    // Create the caption
    self->data = std::make_shared<UICaption>();
    self->data->position = mcrf::Vector2f(x, y);
        if (!checkGlyphSize("outline", outline)) return -1;  // #463
    self->data->text.setOutlineThickness(outline);

    // Set the font, and remember the Python Font object for the read-only
    // `font` getter (#320). When no font was provided, expose the engine default
    // font rather than None so the getter reflects what is actually rendered.
    if (pyfont) {
        self->data->setFont(pyfont);
        Py_INCREF(font);
        Py_XSETREF(self->font, font);
    } else {
        // Use default font when None or not provided
        auto default_font = McRFPy_API::defaultFontOrRaise();
        if (!default_font) return -1;  // #648: OSError naming the engine font's path
        self->data->setFont(default_font);
        Py_XSETREF(self->font, default_font->pyObject());
    }

    if (!checkGlyphSize("font_size", font_size)) return -1;  // #463
    self->data->text.setCharacterSize(static_cast<unsigned int>(font_size));

    // #478: an explicit baseline= beats the default the constructor copied.
    if (baseline_obj && !PyTextBaseline::from_arg(baseline_obj, &self->data->baseline)) return -1;
    if (!self->data->syncTextLayoutOrRaise()) return -1;
    
    // Set text
    if (text && strlen(text) > 0) {
        self->data->text.setString(text);  // #477: UTF-8
    }
    
    // Handle fill_color
    if (fill_color && fill_color != Py_None) {
        mcrf::Color color;
        if (!PyColor::to_color(fill_color, color)) return -1;  // #450
        self->data->text.setFillColor(color);
    } else {
        self->data->text.setFillColor(mcrf::Color(255, 255, 255, 255));  // Default: white
    }
    
    // Handle outline_color
    if (outline_color && outline_color != Py_None) {
        mcrf::Color color;
        if (!PyColor::to_color(outline_color, color)) return -1;  // #450
        self->data->text.setOutlineColor(color);
    } else {
        self->data->text.setOutlineColor(mcrf::Color(0, 0, 0, 255));  // Default: black
    }
    
    // Set other properties
    self->data->assignVisible(visible != 0);
    self->data->assignOpacity(opacity);  // the setter's clamp, not a raw store (#540)
    self->data->initZIndex(z_index, args, kwds, kwlist);  // #552
    if (name) {
        self->data->name = std::string(name);
    }

    // Process alignment arguments
    UIDRAWABLE_PROCESS_ALIGNMENT(self->data, align_obj, margin, horiz_margin, vert_margin);

    // Handle click handler
    if (click_handler && click_handler != Py_None) {
        if (!PyCallable_Check(click_handler)) {
            PyErr_SetString(PyExc_TypeError, "click must be callable");
            return -1;
        }
        self->data->click_register(click_handler);
    }

    // Never reset weakreflist here: tp_new zero-fills it, and a re-run __init__ would
    // orphan the wrapper cache's weak reference (a use-after-free, #468).
    
    // Register in Python object cache
    if (mcrf::register_wrapper(self->data->serial_number, (PyObject*)self) < 0) return -1;

    // #184: Check if this is a Python subclass (for callback method support)
    self->data->is_python_subclass = (PyObject*)Py_TYPE(self) != (PyObject*)&mcrfpydef::PyUICaptionType;

    // Auto-attach to parent's children collection if parent= was supplied
    UIDRAWABLE_ATTACH_TO_PARENT(parent_obj, self);

    return 0;
}


// Property system implementation for animations. The shared names (x, y, pos,
// rotation, origin, opacity, z_index) are handled by UIDrawable (#426); Caption's
// w/h/size are read-only text bounds, so they are not animatable.
bool UICaption::checkGlyphSize(const char* what, float value) {
    if (std::isfinite(value) && value >= 0.0f && value <= MAX_GLYPH_PX) return true;
    PyErr_Format(PyExc_ValueError, "%s must be between 0 and %d pixels, got %R",
                 what, static_cast<int>(MAX_GLYPH_PX),
                 mcrf::PyRef(PyFloat_FromDouble(value)).get());
    return false;
}

bool UICaption::checkFloatTarget(const std::string& name, float final_value) const {
    if (name == "font_size" || name == "outline") return checkGlyphSize(name.c_str(), final_value);
    return true;
}

bool UICaption::setProperty(const std::string& name, float value) {
    // The ends are checked by checkFloatTarget; an easing that overshoots (back,
    // elastic) passes through values outside the range, so clamp those (#463).
    if (name == "font_size") {
        text.setCharacterSize(static_cast<unsigned int>(std::clamp(value, 0.0f, MAX_GLYPH_PX)));
        syncTextLayout();  // #478; a size the font can't place is reported by render()
        layoutChanged();  // #820
        markDirty();  // #144 - Content change
        return true;
    }
    if (name == "outline") {
        text.setOutlineThickness(std::clamp(value, 0.0f, MAX_GLYPH_PX));
        layoutChanged();  // #820
        markDirty();  // #144 - Content change
        return true;
    }
    int channel;
    if (colorChannelName(name, "fill_color", channel)) {
        auto color = text.fillColor();
        colorChannel(color, channel) = static_cast<std::uint8_t>(std::clamp(value, 0.0f, 255.0f));
        text.setFillColor(color);
        markDirty();  // #144 - Content change
        return true;
    }
    if (colorChannelName(name, "outline_color", channel)) {
        auto color = text.outlineColor();
        colorChannel(color, channel) = static_cast<std::uint8_t>(std::clamp(value, 0.0f, 255.0f));
        text.setOutlineColor(color);
        markDirty();  // #144 - Content change
        return true;
    }
    // #106: Check for shader uniform properties
    if (setShaderProperty(name, value)) {
        return true;
    }
    return UIDrawable::setProperty(name, value);
}

bool UICaption::setProperty(const std::string& name, const mcrf::Color& value) {
    if (name == "fill_color") {
        text.setFillColor(value);
        markDirty();  // #144 - Content change
        return true;
    }
    else if (name == "outline_color") {
        text.setOutlineColor(value);
        markDirty();  // #144 - Content change
        return true;
    }
    return UIDrawable::setProperty(name, value);
}

bool UICaption::setProperty(const std::string& name, const std::string& value) {
    if (name == "text") {
        text.setString(value);  // #477: UTF-8
        layoutChanged();  // #820
        markDirty();  // #144 - Content change
        return true;
    }
    return UIDrawable::setProperty(name, value);
}

bool UICaption::getProperty(const std::string& name, float& value) const {
    if (name == "font_size") {
        value = static_cast<float>(text.characterSize());
        return true;
    }
    if (name == "outline") {
        value = text.outlineThickness();
        return true;
    }
    int channel;
    if (colorChannelName(name, "fill_color", channel)) {
        auto color = text.fillColor();
        value = colorChannel(color, channel);
        return true;
    }
    if (colorChannelName(name, "outline_color", channel)) {
        auto color = text.outlineColor();
        value = colorChannel(color, channel);
        return true;
    }
    // #106: Check for shader uniform properties
    if (getShaderProperty(name, value)) {
        return true;
    }
    return UIDrawable::getProperty(name, value);
}

bool UICaption::setProperty(const std::string& name, const mcrf::Vector2f& value) {
    return UIDrawable::setProperty(name, value);
}

bool UICaption::getProperty(const std::string& name, mcrf::Vector2f& value) const {
    return UIDrawable::getProperty(name, value);
}

bool UICaption::getProperty(const std::string& name, mcrf::Color& value) const {
    if (name == "fill_color") {
        value = text.fillColor();
        return true;
    }
    else if (name == "outline_color") {
        value = text.outlineColor();
        return true;
    }
    return UIDrawable::getProperty(name, value);
}

bool UICaption::getProperty(const std::string& name, std::string& value) const {
    if (name == "text") {
        value = text.string();  // #477
        return true;
    }
    return UIDrawable::getProperty(name, value);
}

bool UICaption::hasProperty(const std::string& name) const {
    int channel;
    if (name == "font_size" || name == "outline" || name == "text" ||
        name == "fill_color" || name == "outline_color" ||
        colorChannelName(name, "fill_color", channel) ||
        colorChannelName(name, "outline_color", channel)) {
        return true;
    }
    // #106: Check for shader uniform properties
    if (hasShaderProperty(name)) {
        return true;
    }
    return UIDrawable::hasProperty(name);
}

