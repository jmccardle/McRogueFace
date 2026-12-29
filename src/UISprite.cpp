#include "UISprite.h"
#include "InputDocs.h"
#include "Display.h"
#include "PyWrap.h"
#include "GameEngine.h"
#include "PyVector.h"
#include "PythonObjectCache.h"
#include "UIFrame.h"  // #144: For snapshot= parameter
#include "UICaption.h"        // parent= kwarg: needed for ATTACH macro instantiation
#include "PyGridData.h"           // parent= kwarg: Grid/GridView parent type
#include "PySceneObject.h"    // parent= kwarg: Scene parent type
#include "PyAlignment.h"
#include "PyShader.h"  // #106: Shader support
#include "PyUniformCollection.h"  // #106: Uniform collection support
#include "McRFPy_Doc.h"
// UIDrawable methods now in UIBase.h

UISprite::UISprite() 
: sprite_index(0), ptex(nullptr)
{
    // Initialize sprite to safe defaults
    position = mcrf::Vector2f(0.0f, 0.0f);  // Set base class position
    sprite.setPosition(position);         // Sync sprite position
    sprite.setScale(1.0f, 1.0f);
}

UISprite::UISprite(std::shared_ptr<PyTexture> _ptex, int _sprite_index, mcrf::Vector2f _pos, float _scale)
: ptex(_ptex), sprite_index(_sprite_index)
{
    position = _pos;  // Set base class position
    sprite = ptex->sprite(sprite_index, position, mcrf::Vector2f(_scale, _scale));
}

UISprite::UISprite(const UISprite& other) 
    : UIDrawable(other),
      sprite_index(other.sprite_index),
      sprite(other.sprite),
      ptex(other.ptex)
{
}

UISprite& UISprite::operator=(const UISprite& other) {
    if (this != &other) {
        UIDrawable::operator=(other);
        sprite_index = other.sprite_index;
        sprite = other.sprite;
        ptex = other.ptex;
    }
    return *this;
}

UISprite::UISprite(UISprite&& other) noexcept
    : UIDrawable(std::move(other)),
      sprite_index(other.sprite_index),
      sprite(std::move(other.sprite)),
      ptex(std::move(other.ptex))
{
}

UISprite& UISprite::operator=(UISprite&& other) noexcept {
    if (this != &other) {
        UIDrawable::operator=(std::move(other));
        sprite_index = other.sprite_index;
        sprite = std::move(other.sprite);
        ptex = std::move(other.ptex);
    }
    return *this;
}

void UISprite::render(mcrf::Vector2f offset, mcrf::render::RenderContext& ctx)
{
    if (ptex) render(offset, ctx, *ptex);
}

void UISprite::render(mcrf::Vector2f offset, mcrf::render::RenderContext& ctx, const PyTexture& tex)
{
    // Check visibility
    if (!visible) return;
    // #755: `sprite` names no texture (it may be set up on any thread); the draw names the
    // device's, here on the render thread.
    if (tex.getSheetWidth() == 0) return;   // a texture with no sheet: nothing to draw
    const mcrf::render::TextureHandle handle = tex.handle();

    // Apply opacity (multiply with sprite color alpha)
    auto color = sprite.getColor();
    std::uint8_t original_alpha = color.a;
    color.a = static_cast<std::uint8_t>(original_alpha * opacity);
    sprite.setColor(color);

    // #692: `sprite` holds the layout placement (position and scale, never origin or
    // rotation); drawAffine() moves it by -scale * origin and turns it about position.
    sprite.setOrigin(0, 0);
    sprite.setRotation(0);

    // #106: Shader rendering path
    if (shader && shader->program) {
        // Get the sprite bounds for rendering
        auto bounds = sprite.getGlobalBounds();

        // #755 S5: this draw's own intermediate (a transient target the game resolution's size,
        // as the shared intermediate was): a later shader draw in the frame gets another.
        mcrf::render::Target* intermediate = nullptr;
        try {
            intermediate = &ctx.transient(Resources::game->getGameResolution());
        } catch (const mcrf::render::DeviceError& e) {
            PyErr_Format(PyExc_RuntimeError, "Sprite: could not create its shader's render target: %s", e.what());
            mcrf::print_callback_exception();
            color.a = original_alpha;
            sprite.setColor(color);
            return;
        }

        // Render sprite at origin in intermediate texture
        // #563: the content goes in at its own alpha (premultiplied by the plain blend); opacity is
        // applied once, as the shader's gl_Color = (o, o, o, o).
        // #692 (Review S8): the intermediate holds the sprite in its local space (top-left at
        // (0, 0)) and is placed with the same transform as the plain path.
        mcrf::render::Sprite temp_sprite = sprite;
        temp_sprite.setColor(mcrf::Color(color.r, color.g, color.b, original_alpha));
        temp_sprite.setPosition(0, 0);  // Render at origin of intermediate texture
        {
            auto pass = ctx.beginPass(*intermediate, mcrf::Color::Transparent,
                                      mcrf::render::View::pixels(intermediate->size()));
            temp_sprite.draw(ctx, handle);
        }

        // Create result sprite from intermediate texture (the whole of it)
        mcrf::render::Sprite result_sprite;
        result_sprite.setTextureRect(mcrf::IntRect(0, 0, static_cast<int>(intermediate->size().x),
                                                   static_cast<int>(intermediate->size().y)));
        const auto o = static_cast<std::uint8_t>(255 * opacity);
        result_sprite.setColor(mcrf::Color(o, o, o, o));

        // #755 S6: this draw's uniforms (the shader's, the engine's, then this sprite's)
        mcrf::Vector2f resolution(bounds.width, bounds.height);
        const auto values = PyShader::drawUniforms(ctx, *shader, resolution, uniforms.get());

        // Draw with shader: premultiplied out, composited once (#563)
        mcrf::render::Pipeline p;
        p.shader = shader->program.handle();
        p.blend = mcrf::render::Blend::Premultiplied;
        // The intermediate holds drawn (scaled) pixels, so it is placed without the scale:
        // translate(offset + position) * R * translate(-scale * origin).
        mcrf::render::Affine2D placed = mcrf::render::Affine2D{} * mcrf::render::Affine2D::translate(offset)
                                        * mcrf::render::Affine2D::translate(position);
        if (rotation != 0.0f) placed = placed * mcrf::render::Affine2D::rotate(rotation);
        const mcrf::Vector2f shift = anchorShift();
        if (shift.x != 0.0f || shift.y != 0.0f) placed = placed * mcrf::render::Affine2D::translate(shift);
        result_sprite.draw(ctx, intermediate->handle(), placed, p, values);
    } else {
        // Standard rendering path (no shader)
        sprite.draw(ctx, handle, drawAffine(offset));
    }

    // Restore original alpha
    color.a = original_alpha;
    sprite.setColor(color);
}

void UISprite::render(mcrf::Vector2f offset, mcrf::render::RenderContext& ctx,
                      const std::shared_ptr<PyTexture>& inherited)
{
    if (ptex || !inherited) {
        if (ptex) render(offset, ctx);
        return;   // no texture anywhere: nothing to draw
    }
    // Drawn as if `inherited` were this sprite's own texture (its rect for sprite_index), for
    // this one draw.
    mcrf::render::Sprite own = sprite;
    sprite = inherited->sprite(sprite_index, own.getPosition(), own.getScale());
    sprite.setColor(own.getColor());
    render(offset, ctx, *inherited);
    sprite = own;   // this sprite's own (empty) rect again
}

void UISprite::setPosition(mcrf::Vector2f pos)
{
    position = pos;  // Update base class position
    sprite.setPosition(position);  // Sync sprite position
}

void UISprite::setScale(mcrf::Vector2f s)
{
    sprite.setScale(s);
    layoutChanged();  // #820
}

void UISprite::setTexture(std::shared_ptr<PyTexture> _ptex, int _sprite_index)
{
    ptex = _ptex;
    if (_sprite_index != -1) // if you are changing textures, there's a good chance you need a new index too
        sprite_index = _sprite_index;
    if (ptex) {
        sprite = ptex->sprite(sprite_index, position, sprite.getScale());  // Use base class position
    } else {
        // #454: no texture of its own (an entity inheriting its grid's)
        mcrf::render::Sprite empty;
        empty.setPosition(sprite.getPosition());
        empty.setScale(sprite.getScale());
        empty.setColor(sprite.getColor());
        sprite = empty;
    }
    layoutChanged();  // #820: a texture's sprite size is the drawn size
}

void UISprite::setSpriteIndex(int _sprite_index)
{
    sprite_index = _sprite_index;
    if (ptex) sprite = ptex->sprite(sprite_index, position, sprite.getScale());  // Use base class position
    layoutChanged();  // #820
}

mcrf::Vector2f UISprite::getScale() const
{
    return sprite.getScale();
}

mcrf::Vector2f UISprite::getPosition()
{
    return position;  // Return base class position
}

std::shared_ptr<PyTexture> UISprite::getTexture()
{
    return ptex;
}

int UISprite::getSpriteIndex() const
{
    return sprite_index;
}

PyObjectsEnum UISprite::derived_type()
{
    return PyObjectsEnum::UISPRITE;
}

// #692: a Sprite's local space is its texture pixels; localScale() (its scale) takes them to
// drawn pixels, about the origin.
mcrf::FloatRect UISprite::localBounds() const
{
    const mcrf::FloatRect lb = sprite.getLocalBounds();
    return mcrf::FloatRect(0.f, 0.f, lb.width, lb.height);
}

// The drawn size at pos. Computed, not read from `sprite`, so it never depends on a draw.
mcrf::FloatRect UISprite::layoutBounds() const
{
    const mcrf::FloatRect lb = sprite.getLocalBounds();
    const mcrf::Vector2f s = sprite.getScale();
    return mcrf::FloatRect(position.x, position.y, lb.width * s.x, lb.height * s.y);
}

void UISprite::move(float dx, float dy)
{
    position.x += dx;
    position.y += dy;
    sprite.setPosition(position);  // Keep sprite in sync
}

void UISprite::resize(float w, float h)
{
    // Calculate scale factors to achieve target size while preserving aspect ratio
    auto bounds = sprite.getLocalBounds();
    if (bounds.width > 0 && bounds.height > 0) {
        float scaleX = w / bounds.width;
        float scaleY = h / bounds.height;
        
        // Use the smaller scale factor to maintain aspect ratio
        // This ensures the sprite fits within the given bounds
        float scale = std::min(scaleX, scaleY);
        
        // Apply uniform scaling to preserve aspect ratio
        sprite.setScale(scale, scale);
    }
}

void UISprite::onPositionChanged()
{
    // Sync sprite position with base class position
    sprite.setPosition(position);
}

PyObject* UISprite::get_float_member(PyUISpriteObject* self, void* closure)
{
    auto member_ptr = reinterpret_cast<intptr_t>(closure);
    if (member_ptr == 0)
        return PyFloat_FromDouble(self->data->getPosition().x);
    else if (member_ptr == 1)
        return PyFloat_FromDouble(self->data->getPosition().y);
    else if (member_ptr == 2)
        return PyFloat_FromDouble(self->data->getScale().x); // scale X and Y are identical, presently
    else if (member_ptr == 3)
        return PyFloat_FromDouble(self->data->getScale().x); // scale_x
    else if (member_ptr == 4)
        return PyFloat_FromDouble(self->data->getScale().y); // scale_y
    else
    {
        PyErr_SetString(PyExc_AttributeError, "Invalid attribute");
        return nullptr;
    }
}

int UISprite::set_float_member(PyUISpriteObject* self, PyObject* value, void* closure)
{
    float val;
    auto member_ptr = reinterpret_cast<intptr_t>(closure);
    static const char* const member_names[] = {"x", "y", "scale", "scale_x", "scale_y"};
    if (!mcrf::to_float(value, val, (member_ptr >= 0 && member_ptr < 5) ? member_names[member_ptr] : "value")) return -1;
    if (member_ptr == 0) { //x
        self->data->setPosition(mcrf::Vector2f(val, self->data->getPosition().y));
        self->data->markCompositeDirty(); // #291: position change
    }
    else if (member_ptr == 1) { //y
        self->data->setPosition(mcrf::Vector2f(self->data->getPosition().x, val));
        self->data->markCompositeDirty(); // #291: position change
    }
    else if (member_ptr == 2) { // scale (uniform)
        self->data->setScale(mcrf::Vector2f(val, val));
        self->data->markDirty(); // #291: visual change
    }
    else if (member_ptr == 3) { // scale_x
        self->data->setScale(mcrf::Vector2f(val, self->data->getScale().y));
        self->data->markDirty(); // #291: visual change
    }
    else if (member_ptr == 4) { // scale_y
        self->data->setScale(mcrf::Vector2f(self->data->getScale().x, val));
        self->data->markDirty(); // #291: visual change
    }
    return 0;
}

PyObject* UISprite::get_int_member(PyUISpriteObject* self, void* closure)
{
    auto member_ptr = reinterpret_cast<intptr_t>(closure);
    if (true) {}
    else
    {
        PyErr_SetString(PyExc_AttributeError, "Invalid attribute");
        return nullptr;
    }
    
    return PyLong_FromDouble(self->data->getSpriteIndex());
}

int UISprite::set_int_member(PyUISpriteObject* self, PyObject* value, void* closure)
{
    int val;
    auto member_ptr = reinterpret_cast<intptr_t>(closure);
    if (PyLong_Check(value))
    {
        val = PyLong_AsLong(value);
    }
    else
    {
        PyErr_SetString(PyExc_TypeError, "sprite_index must be an integer");
        return -1;
    }
    
    // Validate sprite index is within texture bounds
    auto texture = self->data->getTexture();
    if (texture) {
        int sprite_count = texture->getSpriteCount();
        
        if (val < 0 || val >= sprite_count) {
            PyErr_Format(PyExc_ValueError, 
                "Sprite index %d out of range. Texture has %d sprites (0-%d)", 
                val, sprite_count, sprite_count - 1);
            return -1;
        }
    }
    
    self->data->setSpriteIndex(val);
    self->data->markDirty(); // #291: sprite content change
    return 0;
}

PyObject* UISprite::get_texture(PyUISpriteObject* self, void* closure)
{
    return self->data->getTexture()->pyObject();
}

int UISprite::set_texture(PyUISpriteObject* self, PyObject* value, void* closure)
{
    // Check if value is a Texture instance
    if (!PyObject_TypeCheck(value, &mcrfpydef::PyTextureType)) {
        PyErr_SetString(PyExc_TypeError, "texture must be a mcrfpy.Texture instance");
        return -1;
    }
    
    // Get the texture from the Python object
    auto pytexture = (PyTextureObject*)value;
    if (!pytexture->data) {
        PyErr_SetString(PyExc_ValueError, "Invalid texture object");
        return -1;
    }
    
    // Update the sprite's texture
    self->data->setTexture(pytexture->data);
    self->data->markDirty(); // #291: texture change

    return 0;
}

PyObject* UISprite::get_pos(PyUISpriteObject* self, void* closure)
{
    auto type = &mcrfpydef::PyVectorType;
    auto obj = (PyVectorObject*)type->tp_alloc(type, 0);
    if (obj) {
        auto pos = self->data->getPosition();
        obj->data = mcrf::Vector2f(pos.x, pos.y);
    }
    return (PyObject*)obj;
}

// Define the PyObjectType alias for the macros
typedef PyUISpriteObject PyObjectType;

// Method definitions
PyMethodDef UISprite_methods[] = {
    UIDRAWABLE_METHODS,
    {NULL}  // Sentinel
};

PyGetSetDef UISprite::getsetters[] = {
    {"x", (getter)UIDrawable::get_float_member, (setter)UIDrawable::set_float_member,
     MCRF_PROPERTY(x, "X coordinate of top-left corner (float)."),
     (void*)((intptr_t)PyObjectsEnum::UISPRITE << 8 | 0)},
    {"y", (getter)UIDrawable::get_float_member, (setter)UIDrawable::set_float_member,
     MCRF_PROPERTY(y, "Y coordinate of top-left corner (float)."),
     (void*)((intptr_t)PyObjectsEnum::UISPRITE << 8 | 1)},
    {"scale", (getter)UISprite::get_float_member, (setter)UISprite::set_float_member,
     MCRF_PROPERTY(scale, "Uniform size factor (float). Sets both horizontal and vertical scale to the same value."),
     (void*)2},
    {"scale_x", (getter)UISprite::get_float_member, (setter)UISprite::set_float_member,
     MCRF_PROPERTY(scale_x, "Horizontal scale factor (float)."),
     (void*)3},
    {"scale_y", (getter)UISprite::get_float_member, (setter)UISprite::set_float_member,
     MCRF_PROPERTY(scale_y, "Vertical scale factor (float)."),
     (void*)4},
    {"sprite_index", (getter)UISprite::get_int_member, (setter)UISprite::set_int_member,
     MCRF_PROPERTY(sprite_index, "Which sprite on the texture is shown (int). Index into the texture atlas; must be in range [0, sprite_count)."),
     NULL},
    {"texture", (getter)UISprite::get_texture, (setter)UISprite::set_texture,
     MCRF_PROPERTY(texture, "Texture object (Texture). The texture atlas from which sprites are drawn."),
     NULL},
    {"on_click", (getter)UIDrawable::get_click, (setter)UIDrawable::set_click,
     MCRF_PROPERTY(on_click, MCRF_DOC_ON_CLICK), (void*)PyObjectsEnum::UISPRITE},
    {"z_index", (getter)UIDrawable::get_int, (setter)UIDrawable::set_int,
     MCRF_PROPERTY(z_index,
         "Z-order for rendering (lower values rendered first). "
         "Automatically triggers scene resort when changed."
     ), (void*)PyObjectsEnum::UISPRITE},
    {"name", (getter)UIDrawable::get_name, (setter)UIDrawable::set_name,
     MCRF_PROPERTY(name, "Name for finding elements (str)."),
     (void*)PyObjectsEnum::UISPRITE},
    {"pos", (getter)UIDrawable::get_pos, (setter)UIDrawable::set_pos,
     MCRF_PROPERTY(pos, "Position as a Vector (Vector)."),
     (void*)PyObjectsEnum::UISPRITE},
    {"grid_pos", (getter)UIDrawable::get_grid_pos, (setter)UIDrawable::set_grid_pos,
     MCRF_PROPERTY(grid_pos, "Position in grid tile coordinates (Vector, only when parent is Grid)."),
     (void*)PyObjectsEnum::UISPRITE},
    {"grid_size", (getter)UIDrawable::get_grid_size, (setter)UIDrawable::set_grid_size,
     MCRF_PROPERTY(grid_size, "Size in grid tile coordinates (Vector, only when parent is Grid)."),
     (void*)PyObjectsEnum::UISPRITE},
    UIDRAWABLE_GETSETTERS,
    UIDRAWABLE_PARENT_GETSETTERS(PyObjectsEnum::UISPRITE),
    UIDRAWABLE_ALIGNMENT_GETSETTERS(PyObjectsEnum::UISPRITE),
    UIDRAWABLE_SHADER_GETSETTERS(PyObjectsEnum::UISPRITE),
    UIDRAWABLE_ROTATION_GETSETTERS(PyObjectsEnum::UISPRITE),
    {NULL}
};

PyObject* UISprite::repr(PyUISpriteObject* self)
{
    std::ostringstream ss;
    if (!self->data) ss << "<Sprite (invalid internal object)>";
    else {
        //auto sprite = self->data->sprite;
        ss << "<Sprite (x=" << self->data->getPosition().x << ", y=" << self->data->getPosition().y << ", " <<
            "scale=" << self->data->getScale().x << ", " <<
            "sprite_index=" << self->data->getSpriteIndex() << ")>";
    }
    std::string repr_str = ss.str();
    return PyUnicode_DecodeUTF8(repr_str.c_str(), repr_str.size(), "replace");
}

int UISprite::init(PyUISpriteObject* self, PyObject* args, PyObject* kwds)
{
    // Define all parameters with defaults
    PyObject* pos_obj = nullptr;
    PyObject* texture = nullptr;
    int sprite_index = 0;
    double scale = 1.0f;
    double scale_x = 1.0f;
    double scale_y = 1.0f;
    PyObject* click_handler = nullptr;
    int visible = 1;
    double opacity = 1.0f;
    int z_index = 0;
    const char* name = nullptr;
    double x = 0.0f, y = 0.0f;
    PyObject* snapshot = nullptr;  // #144: snapshot parameter
    PyObject* align_obj = nullptr;  // Alignment enum or None
    double margin = 0.0f;
    double horiz_margin = -1.0f;
    double vert_margin = -1.0f;
    PyObject* parent_obj = nullptr;  // Auto-attach parent (Frame, Scene, or Grid)

    // Keywords list matches the new spec: positional args first, then all keyword args
    static const char* kwlist[] = {
        "pos", "texture", "sprite_index",  // Positional args (as per spec)
        // Keyword-only args
        "scale", "scale_x", "scale_y", "on_click",
        "visible", "opacity", "z_index", "name", "x", "y", "snapshot",
        "align", "margin", "horiz_margin", "vert_margin",
        "parent",
        nullptr
    };

    // Parse arguments with | for optional positional args
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|OOidddOidizddOOdddO", const_cast<char**>(kwlist),
                                     &pos_obj, &texture, &sprite_index,  // Positional
                                     &scale, &scale_x, &scale_y, &click_handler,
                                     &visible, &opacity, &z_index, &name, &x, &y, &snapshot,
                                     &align_obj, &margin, &horiz_margin, &vert_margin,
                                     &parent_obj)) {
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
        !mcrf::require_finite(scale, "scale") || !mcrf::require_finite(scale_x, "scale_x") ||
        !mcrf::require_finite(scale_y, "scale_y") || !mcrf::require_finite(opacity, "opacity") ||
        !mcrf::require_finite(margin, "margin") || !mcrf::require_finite(horiz_margin, "horiz_margin") ||
        !mcrf::require_finite(vert_margin, "vert_margin")) {
        return -1;
    }

    // #144: Handle snapshot parameter - renders a UIDrawable to texture
    std::shared_ptr<PyTexture> texture_ptr = nullptr;
    if (snapshot && snapshot != Py_None) {
        // Check if snapshot is a Frame (most common case)
        if (PyObject_TypeCheck(snapshot, &mcrfpydef::PyUIFrameType)) {
            auto pyframe = (PyUIFrameObject*)snapshot;
            if (!pyframe->data) {
                PyErr_SetString(PyExc_ValueError, "Invalid Frame object for snapshot");
                return -1;
            }

            // Get bounds and create render texture
            auto bounds = pyframe->data->layoutBounds();
            if (bounds.width <= 0 || bounds.height <= 0) {
                PyErr_SetString(PyExc_ValueError, "snapshot Frame must have positive size");
                return -1;
            }

            if (!mcrf::require_display_py("Sprite(snapshot=...)")) return -1;  // #451
            if (!Resources::game) {
                PyErr_SetString(PyExc_RuntimeError, "Sprite(snapshot=...): no engine to render with");
                return -1;
            }
            // #755 S5: rendered into a device target and read back once (the texture keeps the
            // pixels as its CPU mirror and uploads them to its own device texture), on the
            // device thread: a lock holder's snapshot is drawn by the main thread meanwhile.
            const mcrf::Vector2u size(static_cast<unsigned int>(bounds.width),
                                      static_cast<unsigned int>(bounds.height));
            mcrf::Image pixels;
            const bool drawn = Resources::game->runOnDeviceThread("Sprite(snapshot=...)", [&] {
                try {
                    const mcrf::render::Target target = mcrf::render::Target::create(size);
                    auto& ctx = Resources::game->renderContext();
                    {
                        auto pass = ctx.beginPass(target, mcrf::Color::Transparent,
                                                  mcrf::render::View::pixels(size));
                        pyframe->data->renderLocal(ctx);   // #828: its own box, wherever it is
                    }
                    // ctx.read submits first (#755 S8): this render may be nested in another
                    pixels = ctx.read(target.handle(), mcrf::IntRect(0, 0, int(size.x), int(size.y)));
                    return true;
                } catch (const mcrf::render::DeviceError& e) {
                    PyErr_Format(PyExc_RuntimeError, "Sprite(snapshot=...): %s", e.what());
                    return false;
                }
            });
            if (!drawn) return -1;
            try {
                texture_ptr = PyTexture::from_rendered(std::move(pixels));
            } catch (const std::exception& e) {
                PyErr_Format(PyExc_RuntimeError, "Sprite(snapshot=...): %s", e.what());
                return -1;
            }
            sprite_index = 0;  // Snapshot is always sprite index 0
        } else {
            PyErr_SetString(PyExc_TypeError, "snapshot must be a Frame instance");
            return -1;
        }
    }
    // Handle texture - allow None or use default (only if no snapshot)
    else if (texture && texture != Py_None) {
        if (!PyObject_TypeCheck(texture, &mcrfpydef::PyTextureType)) {
            PyErr_SetString(PyExc_TypeError, "texture must be a mcrfpy.Texture instance or None");
            return -1;
        }
        auto pytexture = (PyTextureObject*)texture;
        texture_ptr = pytexture->data;
    } else {
        // Use default texture when None or not provided
        texture_ptr = McRFPy_API::defaultTexture();
        if (!texture_ptr) return -1;
    }
    
    // Create the sprite
    self->data = std::make_shared<UISprite>(texture_ptr, sprite_index, mcrf::Vector2f(x, y), scale);
    
    // Set scale properties
    if (scale_x != 1.0f || scale_y != 1.0f) {
        // If scale_x or scale_y were explicitly set, use them
        self->data->setScale(mcrf::Vector2f(scale_x, scale_y));
    } else if (scale != 1.0f) {
        // Otherwise use uniform scale
        self->data->setScale(mcrf::Vector2f(scale, scale));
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
    self->data->is_python_subclass = (PyObject*)Py_TYPE(self) != (PyObject*)&mcrfpydef::PyUISpriteType;

    // Auto-attach to parent's children collection if parent= was supplied
    UIDRAWABLE_ATTACH_TO_PARENT(parent_obj, self);

    return 0;
}

// Property system implementation for animations. The shared names (x, y, pos,
// rotation, origin, opacity, z_index) are handled by UIDrawable (#426).
bool UISprite::setProperty(const std::string& name, float value) {
    if (name == "scale") {
        setScale(mcrf::Vector2f(value, value));
        markDirty();  // #144 - Content change
        return true;
    }
    else if (name == "scale_x") {
        setScale(mcrf::Vector2f(value, sprite.getScale().y));
        markDirty();  // #144 - Content change
        return true;
    }
    else if (name == "scale_y") {
        setScale(mcrf::Vector2f(sprite.getScale().x, value));
        markDirty();  // #144 - Content change
        return true;
    }
    // #106: Check for shader uniform properties
    if (setShaderProperty(name, value)) {
        return true;
    }
    return UIDrawable::setProperty(name, value);
}

bool UISprite::setProperty(const std::string& name, int value) {
    if (name == "sprite_index") {
        setSpriteIndex(value);
        markDirty();  // #144 - Content change
        return true;
    }
    return UIDrawable::setProperty(name, value);
}

bool UISprite::getProperty(const std::string& name, float& value) const {
    if (name == "scale") {
        value = sprite.getScale().x;  // Assuming uniform scale
        return true;
    }
    else if (name == "scale_x") {
        value = sprite.getScale().x;
        return true;
    }
    else if (name == "scale_y") {
        value = sprite.getScale().y;
        return true;
    }
    // #106: Check for shader uniform properties
    if (getShaderProperty(name, value)) {
        return true;
    }
    return UIDrawable::getProperty(name, value);
}

bool UISprite::setProperty(const std::string& name, const mcrf::Vector2f& value) {
    return UIDrawable::setProperty(name, value);
}

bool UISprite::getProperty(const std::string& name, mcrf::Vector2f& value) const {
    return UIDrawable::getProperty(name, value);
}

bool UISprite::getProperty(const std::string& name, int& value) const {
    if (name == "sprite_index") {
        value = sprite_index;
        return true;
    }
    return UIDrawable::getProperty(name, value);
}

bool UISprite::hasProperty(const std::string& name) const {
    if (name == "scale" || name == "scale_x" || name == "scale_y" || name == "sprite_index") {
        return true;
    }
    // #106: Check for shader uniform properties
    if (hasShaderProperty(name)) {
        return true;
    }
    return UIDrawable::hasProperty(name);
}
