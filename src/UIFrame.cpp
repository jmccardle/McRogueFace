#include "UIFrame.h"
#include "InputDocs.h"
#include "PyWrap.h"
#include "UICollection.h"
#include "GameEngine.h"
#include "PyVector.h"
#include "UICaption.h"
#include "UISprite.h"
#include "PyGridData.h"
#include "PySceneObject.h"  // parent= kwarg: Scene parent type
#include "McRFPy_API.h"
#include "PythonObjectCache.h"
#include "PyAlignment.h"
#include "PyShader.h"  // #106: Shader support
#include "PyUniformCollection.h"  // #106: Uniform collection
#include <iostream>  // #106: for shader error output
#include "McRFPy_Doc.h"
// UIDrawable methods now in UIBase.h

// #730: the hit-test descends into the children in the order they are drawn
std::shared_ptr<std::vector<std::shared_ptr<UIDrawable>>> UIFrame::inputChildren()
{
    sortByZIndex(*children, children_need_sort);
    return children;
}

void UIFrame::addChild(const std::shared_ptr<UIFrame>& frame, const std::shared_ptr<UIDrawable>& d)
{
    if (!frame || !d) throw std::logic_error("Frame::addChild: null drawable");
    if (!UIDrawable::canAdopt(frame, d.get())) {
        PyErr_Clear();
        throw std::logic_error("Frame::addChild: a frame cannot contain itself or an ancestor");
    }
    d->removeFromParent();
    auto& kids = *frame->children;
    const bool was_empty = kids.empty();
    if (!d->z_index_explicit) d->z_index = frame->children_z.next_auto(kids);   // #552
    kids.push_back(d);
    d->setParent(frame);
    frame->children_z.added(d->z_index, was_empty);
    frame->children_need_sort = true;
    frame->markContentDirty();
}

UIFrame::UIFrame()
: outline(0)
{
    children = std::make_shared<std::vector<std::shared_ptr<UIDrawable>>>();
    position = mcrf::Vector2f(0, 0);  // Set base class position
    box.setPosition(position);      // Sync box position
    box.setSize(mcrf::Vector2f(0, 0));
}

UIFrame::UIFrame(float _x, float _y, float _w, float _h)
: outline(0)
{
    position = mcrf::Vector2f(_x, _y);  // Set base class position
    box.setPosition(position);        // Sync box position
    box.setSize(mcrf::Vector2f(_w, _h));
    children = std::make_shared<std::vector<std::shared_ptr<UIDrawable>>>();
}

UIFrame::~UIFrame()
{
    UIDrawable::releaseChildPins(children);  // #373
    children.reset();
}

PyObjectsEnum UIFrame::derived_type()
{
    return PyObjectsEnum::UIFRAME;
}

mcrf::FloatRect UIFrame::layoutBounds() const
{
    auto size = box.getSize();
    return mcrf::FloatRect(position.x, position.y, size.x, size.y);
}

mcrf::FloatRect UIFrame::localBounds() const
{
    // The box. Its outline, drawn outside it, is not counted: `bounds` of a Frame has always
    // been its box, and layouts read it (#692 keeps that; a box-sized texture drops it anyway).
    const auto size = box.getSize();
    return mcrf::FloatRect(0.f, 0.f, size.x, size.y);
}

bool UIFrame::containsLocal(mcrf::Vector2f local) const
{
    const auto size = box.getSize();
    return local.x >= 0 && local.y >= 0 && local.x < size.x && local.y < size.y;
}

// #144/#106: clipping (with children), caching or a shader draw the frame and its subtree into
// a box-sized texture that is then placed like the box. One predicate for render and hit-test;
// a texture that cannot be created at run time falls back to the plain draw for that frame only.
bool UIFrame::rendersToTexture() const
{
    return (clip_children && !children->empty()) || cache_subtree || (shader && shader->program);
}

// #812: children live in the frame's local space on every path (plain, texture, opacity
// group): they turn with its rotation about its origin. Only the scroll offset lies between.
mcrf::Vector2f UIFrame::localToChildren(mcrf::Vector2f local) const
{
    return local - childrenOffset();
}

mcrf::Vector2f UIFrame::childrenToLocal(mcrf::Vector2f c) const
{
    return c + childrenOffset();
}

void UIFrame::move(float dx, float dy)
{
    position.x += dx;
    position.y += dy;
    box.setPosition(position);  // Keep box in sync
}

void UIFrame::resize(float w, float h)
{
    box.setSize(mcrf::Vector2f(w, h));
    // The cached/clipping texture must match the new size (this ran only for animated
    // w/h before #426, so assigning frame.w left a clipping frame at its old size).
    if (use_render_texture && w > 0 && h > 0) {
        enableRenderTexture(static_cast<unsigned int>(w), static_cast<unsigned int>(h));
    }

    // Notify aligned children to recalculate their positions
    if (children) {
        const auto kids = *children;   // #749: a re-fit's on_resize may change the list
        for (auto& child : kids) {
            if (child->getAlignment() != AlignmentType::NONE) {
                child->applyAlignment();
            }
            child->containerResized();   // #749: a Panel with keep_inside re-fits
        }
    }
}

void UIFrame::onPositionChanged()
{
    // Sync box position with base class position
    box.setPosition(position);
}

void UIFrame::render(mcrf::Vector2f offset, mcrf::render::RenderContext& ctx)
{
    // Check visibility
    if (!visible) return;

    // Apply opacity (multiply with fill/outline color alpha)
    auto fill_color = box.getFillColor();
    auto outline_color = box.getOutlineColor();
    std::uint8_t original_fill_alpha = fill_color.a;
    std::uint8_t original_outline_alpha = outline_color.a;
    fill_color.a = static_cast<std::uint8_t>(original_fill_alpha * opacity);
    outline_color.a = static_cast<std::uint8_t>(original_outline_alpha * opacity);
    box.setFillColor(fill_color);
    box.setOutlineColor(outline_color);

    // #144: Use RenderTexture for clipping OR texture caching OR shaders (#106)
    // clip_children: requires texture for clipping effect (only when has children)
    // cache_subtree: uses texture for performance (always, even without children)
    // shader: requires texture for shader post-processing
    bool use_texture = rendersToTexture();

    if (use_texture) {
        // Enable RenderTexture if not already enabled
        if (!use_render_texture) {
            auto size = box.getSize();
            if (size.x > 0 && size.y > 0) {
                enableRenderTexture(static_cast<unsigned int>(size.x),
                                  static_cast<unsigned int>(size.y));
            }
        }

        // Fall back to standard rendering if texture not available (e.g., zero size)
        if (!realizeRenderTexture()) {
            use_texture = false;  // Force standard path for this render call
        }
    }

    // #812: the texture is box-sized and a positive outline lies outside the box, so it cannot
    // show. Warn once per process, at the first such draw (the latch is set first: a hook that
    // raises is reported once, not on every frame).
    if (use_texture && box.getOutlineThickness() > 0) {
        static bool warned = false;
        if (!warned) {
            warned = true;
            if (PyErr_WarnEx(McRFPy_API::render_warning,
                    "a Frame's outline is not drawn when clip_children (with children), "
                    "cache_subtree or a shader renders the frame to a box-sized texture: the "
                    "outline lies outside the box. Draw the outline on a sibling or parent "
                    "Frame, or set outline to 0 (a negative outline draws inside the box). "
                    "Warned once per run; filter mcrfpy.RenderWarning to silence.", 1) < 0) {
                mcrf::print_callback_exception();
            }
        }
    }

    // #562/#563: the cached/clipped/shader texture is premultiplied, on every path. A shader samples
    // premultiplied colour, receives gl_Color = (o, o, o, o) and returns premultiplied colour.
    const bool shader_path = shader && shader->program;

    if (use_texture) {
        // Update RenderTexture if dirty
        if (use_render_texture && render_dirty) {
            // Cleared BEFORE the children draw: a child that marks itself dirty while drawing
            // (a Viewport3D does, every draw) re-arms this cache for the next frame instead of
            // having the mark wiped below.
            render_dirty = false;

            {   // #755 S5: the box and children draw into the cache, cleared transparent
                auto pass = ctx.beginPass(render_texture, mcrf::Color::Transparent,
                                          mcrf::render::View::pixels(render_texture.size()));

                // Draw the frame box to RenderTexture (without rotation - that's applied to the final sprite)
                box.setPosition(0, 0);  // Render at origin in texture
                box.setOrigin(0, 0);    // No origin offset in texture
                box.setRotation(0);     // No rotation in texture
                // #562: opacity is applied once, to the whole cached subtree, when the texture is
                // blitted below -- not also to the box's own colours inside the texture.
                fill_color.a = original_fill_alpha;
                outline_color.a = original_outline_alpha;
                box.setFillColor(fill_color);
                box.setOutlineColor(outline_color);
                box.draw(ctx);

                // Sort children by z_index if needed
                if (children_need_sort && !children->empty()) {
                    std::stable_sort(children->begin(), children->end(),
                        [](const std::shared_ptr<UIDrawable>& a, const std::shared_ptr<UIDrawable>& b) {
                            return a->z_index < b->z_index;
                        });
                    children_need_sort = false;
                }

                // Render children to RenderTexture at local coordinates
                for (auto drawable : *children) {
                    drawable->render(childrenOffset(), ctx);
                }
            }

            box.setPosition(position);  // canonical again (#692: box holds the layout position)
        }

        // Draw the RenderTexture sprite (single blit!)
        if (use_render_texture) {
            // #692: the texture is the frame's local space; place it like the box.
            const mcrf::render::Affine2D placed =
                mcrf::render::Affine2D{} * mcrf::render::Affine2D::translate(offset) * localToParent();
            render_sprite.setPosition(0, 0);
            render_sprite.setOrigin(0, 0);
            render_sprite.setRotation(0);

            // #562: the texture is premultiplied, so opacity scales colour and alpha alike. On the
            // shader path this is the shader's gl_Color (#563).
            const auto o = static_cast<std::uint8_t>(255 * opacity);
            render_sprite.setColor(mcrf::Color(o, o, o, o));

            // #106: Apply shader if set
            if (shader_path) {
                // #755 S6: this draw's uniforms (the shader's, the engine's, then this
                // frame's), snapshotted; the texture is the sampler
                mcrf::Vector2f resolution(render_sprite.getLocalBounds().width,
                                        render_sprite.getLocalBounds().height);
                const auto values = PyShader::drawUniforms(ctx, *shader, resolution, uniforms.get());

                // #563: premultiplied out, composited once
                mcrf::render::Pipeline p;
                p.shader = shader->program.handle();
                p.blend = mcrf::render::Blend::Premultiplied;
                render_sprite.draw(ctx, render_texture.handle(), placed, p, values);
            } else {
                mcrf::render::Pipeline p;
                p.blend = mcrf::render::Blend::Premultiplied;
                render_sprite.draw(ctx, render_texture.handle(), placed, p);
            }
        }
    } else if (opacity < 1.0f && !children->empty() && renderOpacityGroup(offset, ctx, original_fill_alpha, original_outline_alpha)) {
        // #563: drawn as a group, see renderOpacityGroup
    } else {
        // Standard rendering without caching.
        // #692: box holds the layout position; origin and rotation come from drawAffine
        box.setPosition(position);
        box.setOrigin(0, 0);
        box.setRotation(0);
        box.draw(ctx, drawAffine(offset));

        // Sort children by z_index if needed
        if (children_need_sort && !children->empty()) {
            std::stable_sort(children->begin(), children->end(),
                [](const std::shared_ptr<UIDrawable>& a, const std::shared_ptr<UIDrawable>& b) {
                    return a->z_index < b->z_index;
                });
            children_need_sort = false;
        }

        // #812: children are drawn in the frame's local space, turned with it, exactly where
        // the texture path puts them.
        const auto space = enterChildSpace(offset, ctx, childrenOffset());
        for (auto drawable : *children) {
            drawable->render(space.offset, ctx);
        }
    }

    // Restore original colors
    fill_color.a = original_fill_alpha;
    outline_color.a = original_outline_alpha;
    box.setFillColor(fill_color);
    box.setOutlineColor(outline_color);
}

void UIFrame::renderLocal(mcrf::render::RenderContext& ctx)
{
    // The members are set for the call and put back, also when render() throws; nothing is
    // notified (the frame does not move as far as anything else can tell: no dirty marks, no
    // alignment). The device thread runs this; a lock holder's snapshot waits for it (#755).
    struct Placement {
        UIFrame& f;
        const mcrf::Vector2f position, origin;
        const float rotation;
        explicit Placement(UIFrame& fr)
            : f(fr), position(fr.position), origin(fr.origin), rotation(fr.rotation) {
            f.position = mcrf::Vector2f(0.f, 0.f);
            f.origin = mcrf::Vector2f(0.f, 0.f);
            f.rotation = 0.f;
            f.box.setPosition(f.position);
        }
        ~Placement() {
            f.position = position;
            f.origin = origin;
            f.rotation = rotation;
            f.box.setPosition(f.position);
        }
    } placement(*this);
    render(mcrf::Vector2f(0.f, 0.f), ctx);
}

// #563: opacity is a property of the frame AND its subtree, as on the cached path. Without a
// cache the children were drawn at full opacity, so a frame looked different with and without
// cache_subtree. The frame and its subtree are painted, exactly as the plain path places them
// (same target size and view: nothing is clipped; children turn with the frame, #812),
// into a transparent texture -- plain alpha blending keeps it premultiplied (#562) -- which is
// then composited once with (o, o, o, o). Overlapping children therefore fade as one image.
bool UIFrame::renderOpacityGroup(mcrf::Vector2f offset, mcrf::render::RenderContext& ctx,
                                 std::uint8_t fill_alpha, std::uint8_t outline_alpha)
{
    // #755 S5: the group is a transient target of the current target's size: the frame's own
    // for the rest of the frame (two fading frames never share one), pooled across frames.
    const mcrf::Vector2u size = ctx.targetSize();
    if (size.x == 0 || size.y == 0) return false;
    mcrf::render::Target* group = nullptr;
    try {
        group = &ctx.transient(size);
    } catch (const mcrf::render::DeviceError& e) {
        if (!opacity_group_warned) {   // once: render() retries every frame
            opacity_group_warned = true;
            std::cerr << "[McRogueFace] Warning: Failed to create the opacity texture ("
                      << size.x << "x" << size.y << "): " << e.what()
                      << "; this frame's children are drawn at full opacity" << std::endl;
        }
        return false;
    }

    // The box at its own colours (render() faded them; it restores them afterwards): opacity is
    // applied once, below.
    mcrf::Color fill_color = box.getFillColor(), outline_color = box.getOutlineColor();
    fill_color.a = fill_alpha;
    outline_color.a = outline_alpha;
    box.setFillColor(fill_color);
    box.setOutlineColor(outline_color);
    box.setPosition(position);
    box.setOrigin(0, 0);
    box.setRotation(0);

    if (children_need_sort) {
        std::stable_sort(children->begin(), children->end(),
            [](const std::shared_ptr<UIDrawable>& a, const std::shared_ptr<UIDrawable>& b) {
                return a->z_index < b->z_index;
            });
        children_need_sort = false;
    }
    {   // the box and children draw into the group, in the target's own view
        // #812: the group is drawn in the PARENT's space, but a pass starts its transform stack
        // at identity: carry the transform the frame was rendered under (an ancestor that
        // turned) into the pass, then enter the children's space as the plain path does.
        const mcrf::render::Affine2D outer = ctx.transform();
        auto pass = ctx.beginPass(*group, mcrf::Color::Transparent, ctx.view());
        auto carried = ctx.push(outer);
        box.draw(ctx, drawAffine(offset));
        const auto space = enterChildSpace(offset, ctx, childrenOffset());
        for (auto drawable : *children) {
            drawable->render(space.offset, ctx);
        }
    }

    // Composited once, pixel for pixel over the whole target (its default view).
    mcrf::render::Sprite composite;
    composite.setTextureRect(mcrf::IntRect(0, 0, static_cast<int>(size.x), static_cast<int>(size.y)));
    const auto o = static_cast<std::uint8_t>(255 * opacity);
    composite.setColor(mcrf::Color(o, o, o, o));
    auto pixels = ctx.pushView(mcrf::render::View::pixels(size));
    mcrf::render::Pipeline p;
    p.blend = mcrf::render::Blend::Premultiplied;
    composite.draw(ctx, group->handle(), p);
    return true;
}

PyObject* UIFrame::get_children(PyUIFrameObject* self, void* closure)
{
    return UICollection::pyobject_for(self->data->children_serial, self->data->children,
                                      self->data, {});
}


PyObject* UIFrame::get_float_member(PyUIFrameObject* self, void* closure)
{
    auto member_ptr = reinterpret_cast<intptr_t>(closure);
    if (member_ptr == 0)
        return PyFloat_FromDouble(self->data->box.getPosition().x);
    else if (member_ptr == 1)
        return PyFloat_FromDouble(self->data->box.getPosition().y);
    else if (member_ptr == 2)
        return PyFloat_FromDouble(self->data->box.getSize().x);
    else if (member_ptr == 3)
        return PyFloat_FromDouble(self->data->box.getSize().y);
    else if (member_ptr == 4)
        return PyFloat_FromDouble(self->data->box.getOutlineThickness());
    else
    {
        PyErr_SetString(PyExc_AttributeError, "Invalid attribute");
        return nullptr;
    }
}

int UIFrame::set_float_member(PyUIFrameObject* self, PyObject* value, void* closure)
{
    float val;
    auto member_ptr = reinterpret_cast<intptr_t>(closure);
    static const char* const member_names[] = {"x", "y", "w", "h", "outline"};
    if (!mcrf::to_float(value, val, (member_ptr >= 0 && member_ptr < 5) ? member_names[member_ptr] : "value")) return -1;
    if (member_ptr == 0) { //x
        self->data->box.setPosition(val, self->data->box.getPosition().y);
        self->data->markDirty();
    }
    else if (member_ptr == 1) { //y
        self->data->box.setPosition(self->data->box.getPosition().x, val);
        self->data->markDirty();
    }
    else if (member_ptr == 2) { //w
        self->data->box.setSize(mcrf::Vector2f(val, self->data->box.getSize().y));
        if (self->data->use_render_texture) {
            // Need to recreate RenderTexture with new size
            self->data->enableRenderTexture(static_cast<unsigned int>(self->data->box.getSize().x), 
                                           static_cast<unsigned int>(self->data->box.getSize().y));
        }
        self->data->markDirty();
    }
    else if (member_ptr == 3) { //h
        self->data->box.setSize(mcrf::Vector2f(self->data->box.getSize().x, val));
        if (self->data->use_render_texture) {
            // Need to recreate RenderTexture with new size
            self->data->enableRenderTexture(static_cast<unsigned int>(self->data->box.getSize().x), 
                                           static_cast<unsigned int>(self->data->box.getSize().y));
        }
        self->data->markDirty();
    }
    else if (member_ptr == 4) { //outline
        self->data->box.setOutlineThickness(val);
        self->data->markDirty();
    }
    return 0;
}

PyObject* UIFrame::get_color_member(PyUIFrameObject* self, void* closure)
{
    // validate closure (should be impossible to be wrong, but it's thorough)
    auto member_ptr = reinterpret_cast<intptr_t>(closure);
    if (member_ptr != 0 && member_ptr != 1)
    {
        PyErr_SetString(PyExc_AttributeError, "Invalid attribute");
        return nullptr;
    }
    auto colorType = &mcrfpydef::PyColorType;

    // fetch correct member data
    mcrf::Color color;
    if (member_ptr == 0)
    {
        color = self->data->box.getFillColor();
        //return Py_BuildValue("(iii)", color.r, color.g, color.b);
    }
    else if (member_ptr == 1)
    {
        color = self->data->box.getOutlineColor();
        //return Py_BuildValue("(iii)", color.r, color.g, color.b);
    }
    
    return PyColor(color).pyObject();
}

int UIFrame::set_color_member(PyUIFrameObject* self, PyObject* value, void* closure)
{
    auto member_ptr = reinterpret_cast<intptr_t>(closure);
    mcrf::Color color;
    if (!PyColor::to_color(value, color)) return -1;  // #450

    if (member_ptr == 0)
    {
        self->data->box.setFillColor(color);
        self->data->markDirty();
    }
    else if (member_ptr == 1)
    {
        self->data->box.setOutlineColor(color);
        self->data->markDirty();
    }
    else
    {
        PyErr_SetString(PyExc_AttributeError, "Invalid attribute");
        return -1;
    }

    return 0;
}

PyObject* UIFrame::get_pos(PyUIFrameObject* self, void* closure)
{
    auto type = &mcrfpydef::PyVectorType;
    auto obj = (PyVectorObject*)type->tp_alloc(type, 0);
    if (obj) {
        auto pos = self->data->box.getPosition();
        obj->data = mcrf::Vector2f(pos.x, pos.y);
    }
    return (PyObject*)obj;
}

PyObject* UIFrame::get_clip_children(PyUIFrameObject* self, void* closure)
{
    return PyBool_FromLong(self->data->clip_children);
}

int UIFrame::set_clip_children(PyUIFrameObject* self, PyObject* value, void* closure)
{
    if (!PyBool_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "clip_children must be a boolean");
        return -1;
    }

    const int new_clip_truth = PyObject_IsTrue(value);
    if (new_clip_truth < 0) return -1;
    bool new_clip = new_clip_truth != 0;
    if (new_clip != self->data->clip_children) {
        self->data->clip_children = new_clip;

        // Disable texture if no longer needed (and cache_subtree isn't using it)
        if (!new_clip && !self->data->cache_subtree) {
            self->data->disableRenderTexture();
        }

        self->data->markDirty();  // Mark as needing redraw
    }

    return 0;
}

// #144 - cache_subtree property for texture caching
PyObject* UIFrame::get_cache_subtree(PyUIFrameObject* self, void* closure)
{
    return PyBool_FromLong(self->data->cache_subtree);
}

int UIFrame::set_cache_subtree(PyUIFrameObject* self, PyObject* value, void* closure)
{
    if (!PyBool_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "cache_subtree must be a boolean");
        return -1;
    }

    const int new_cache_truth = PyObject_IsTrue(value);
    if (new_cache_truth < 0) return -1;
    bool new_cache = new_cache_truth != 0;
    if (new_cache != self->data->cache_subtree) {
        self->data->cache_subtree = new_cache;

        // Enable or disable the render texture
        if (new_cache) {
            auto size = self->data->box.getSize();
            if (size.x > 0 && size.y > 0) {
                self->data->enableRenderTexture(static_cast<unsigned int>(size.x),
                                                static_cast<unsigned int>(size.y));
            }
        } else if (!self->data->clip_children) {
            // Disable texture if clip_children also doesn't need it
            self->data->disableRenderTexture();
        }

        self->data->markDirty();  // Mark as needing redraw
    }

    return 0;
}

// #106 - Shader POC: shader_enabled property
// Define the PyObjectType alias for the macros
typedef PyUIFrameObject PyObjectType;

// Method definitions
PyMethodDef UIFrame_methods[] = {
    UIDRAWABLE_METHODS,
    {NULL}  // Sentinel
};

PyGetSetDef UIFrame::getsetters[] = {
    {"x", (getter)UIDrawable::get_float_member, (setter)UIDrawable::set_float_member,
     MCRF_PROPERTY(x, "X coordinate of the top-left corner (float)."),
     (void*)((intptr_t)PyObjectsEnum::UIFRAME << 8 | 0)},
    {"y", (getter)UIDrawable::get_float_member, (setter)UIDrawable::set_float_member,
     MCRF_PROPERTY(y, "Y coordinate of the top-left corner (float)."),
     (void*)((intptr_t)PyObjectsEnum::UIFRAME << 8 | 1)},
    {"w", (getter)UIDrawable::get_float_member, (setter)UIDrawable::set_float_member,
     MCRF_PROPERTY(w, "Width of the rectangle (float)."),
     (void*)((intptr_t)PyObjectsEnum::UIFRAME << 8 | 2)},
    {"h", (getter)UIDrawable::get_float_member, (setter)UIDrawable::set_float_member,
     MCRF_PROPERTY(h, "Height of the rectangle (float)."),
     (void*)((intptr_t)PyObjectsEnum::UIFRAME << 8 | 3)},
    {"size", (getter)UIDrawable::get_size_vec, (setter)UIDrawable::set_size_vec,
     MCRF_PROPERTY(size, "Size of the rectangle as a Vector (w, h)."),
     (void*)PyObjectsEnum::UIFRAME},
    {"outline", (getter)UIFrame::get_float_member, (setter)UIFrame::set_float_member,
     MCRF_PROPERTY(outline, "Thickness of the border in pixels (float). The border is drawn outside the box, so a positive outline does not show when clip_children (with children), cache_subtree or a shader renders the frame to a box-sized texture; the first such draw warns once per run (mcrfpy.RenderWarning)."),
     (void*)4},
    {"fill_color", (getter)UIFrame::get_color_member, (setter)UIFrame::set_color_member,
     MCRF_PROPERTY(fill_color,
         "Fill color of the rectangle (Color). "
         "Returns a copy; modifying components requires reassignment. "
         "For animation, use 'fill_color.r', 'fill_color.g', etc."
     ), (void*)0},
    {"outline_color", (getter)UIFrame::get_color_member, (setter)UIFrame::set_color_member,
     MCRF_PROPERTY(outline_color,
         "Outline color of the rectangle (Color). "
         "Returns a copy; modifying components requires reassignment. "
         "For animation, use 'outline_color.r', 'outline_color.g', etc."
     ), (void*)1},
    {"children", (getter)UIFrame::get_children, NULL,
     MCRF_PROPERTY(children,
         "UICollection of child drawable objects rendered on top of this frame (UICollection, "
         "read-only)."
         MCRF_NOTE(
             "Child positions are in this frame's local space: (0, 0) is its top-left, and "
             "children turn with its rotation about its origin, on every draw path, clicks "
             "included (#812). To keep a drawable upright while the frame turns, make it a "
             "sibling and place it with to_global(). A Frame has no camera, so it cannot pan "
             "its content. Contrast with Grid.children, which are positioned in the grid's "
             "pixel-world coordinates and pan/zoom with the grid camera."
         )
     ),
     NULL},
    {"on_click", (getter)UIDrawable::get_click, (setter)UIDrawable::set_click,
     MCRF_PROPERTY(on_click, MCRF_DOC_ON_CLICK), (void*)PyObjectsEnum::UIFRAME},
    {"z_index", (getter)UIDrawable::get_int, (setter)UIDrawable::set_int,
     MCRF_PROPERTY(z_index,
         "Z-order for rendering (lower values rendered first). "
         "Automatically triggers scene resort when changed."
     ), (void*)PyObjectsEnum::UIFRAME},
    {"name", (getter)UIDrawable::get_name, (setter)UIDrawable::set_name,
     MCRF_PROPERTY(name, "Name for finding elements (str)."),
     (void*)PyObjectsEnum::UIFRAME},
    {"pos", (getter)UIDrawable::get_pos, (setter)UIDrawable::set_pos,
     MCRF_PROPERTY(pos, "Position as a Vector (Vector)."),
     (void*)PyObjectsEnum::UIFRAME},
    {"grid_pos", (getter)UIDrawable::get_grid_pos, (setter)UIDrawable::set_grid_pos,
     MCRF_PROPERTY(grid_pos, "Position in grid tile coordinates (Vector). Only meaningful when this element's parent is a Grid."),
     (void*)PyObjectsEnum::UIFRAME},
    {"grid_size", (getter)UIDrawable::get_grid_size, (setter)UIDrawable::set_grid_size,
     MCRF_PROPERTY(grid_size, "Size in grid tile coordinates (Vector). Only meaningful when this element's parent is a Grid."),
     (void*)PyObjectsEnum::UIFRAME},
    {"clip_children", (getter)UIFrame::get_clip_children, (setter)UIFrame::set_clip_children,
     MCRF_PROPERTY(clip_children, "Whether to clip child elements to the frame's box (bool). With a child, the frame is drawn "
                   "through a box-sized render texture: children outside the box are neither drawn nor hit, and a positive "
                   "outline (drawn outside the box) cannot show, so drawing one issues a RenderWarning once per run. "
                   "Children are placed and turned exactly as without it (#812)."),
     NULL},
    {"cache_subtree", (getter)UIFrame::get_cache_subtree, (setter)UIFrame::set_cache_subtree,
     MCRF_PROPERTY(cache_subtree, "Cache the frame and all children to a box-sized render texture for performance (bool). "
                   "Useful for complex static subtrees. Children are placed and turned exactly as without it (#812), but "
                   "like clip_children it clips them to the box and cannot show a positive outline (a RenderWarning, "
                   "once per run). A shader on the frame draws the same way."),
     NULL},
    UIDRAWABLE_GETSETTERS,
    UIDRAWABLE_PARENT_GETSETTERS(PyObjectsEnum::UIFRAME),
    UIDRAWABLE_ALIGNMENT_GETSETTERS(PyObjectsEnum::UIFRAME),
    UIDRAWABLE_SHADER_GETSETTERS(PyObjectsEnum::UIFRAME),
    UIDRAWABLE_ROTATION_GETSETTERS(PyObjectsEnum::UIFRAME),
    {NULL}
};

PyObject* UIFrame::repr(PyUIFrameObject* self)
{
    std::ostringstream ss;
    if (!self->data) ss << "<Frame (invalid internal object)>";
    else {
        auto box = self->data->box;
        auto fc = box.getFillColor();
        auto oc = box.getOutlineColor();
        ss << "<Frame (x=" << box.getPosition().x << ", y=" << box.getPosition().y << ", w=" << 
            box.getSize().x << ", h=" << box.getSize().y << ", " <<
            "outline=" << box.getOutlineThickness() << ", " << 
            "fill_color=(" << (int)fc.r << ", " << (int)fc.g << ", " << (int)fc.b << ", " << (int)fc.a <<"), " <<
            "outline_color=(" << (int)oc.r << ", " << (int)oc.g << ", " << (int)oc.b << ", " << (int)oc.a <<"), " <<
            self->data->children->size() << " child objects" <<
            ")>";
    }
    std::string repr_str = ss.str();
    return PyUnicode_DecodeUTF8(repr_str.c_str(), repr_str.size(), "replace");
}

int UIFrame::init(PyUIFrameObject* self, PyObject* args, PyObject* kwds)
{
    // Never reset weakreflist here: tp_new zero-fills it, and a re-run __init__ would
    // orphan the wrapper cache's weak reference (a use-after-free, #468).
    
    // Define all parameters with defaults
    PyObject* pos_obj = nullptr;
    PyObject* size_obj = nullptr;
    PyObject* fill_color = nullptr;
    PyObject* outline_color = nullptr;
    double outline = 0.0f;
    PyObject* children_arg = nullptr;
    PyObject* click_handler = nullptr;
    int visible = 1;
    double opacity = 1.0f;
    int z_index = 0;
    const char* name = nullptr;
    double x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
    int clip_children = 0;
    int cache_subtree = 0;  // #144: texture caching
    PyObject* align_obj = nullptr;  // Alignment enum or None
    double margin = 0.0f;
    double horiz_margin = -1.0f;
    double vert_margin = -1.0f;
    PyObject* parent_obj = nullptr;  // Auto-attach parent (Frame, Scene, or Grid)

    // Keywords list matches the new spec: positional args first, then all keyword args
    static const char* kwlist[] = {
        "pos", "size",  // Positional args (as per spec)
        // Keyword-only args
        "fill_color", "outline_color", "outline", "children", "on_click",
        "visible", "opacity", "z_index", "name", "x", "y", "w", "h", "clip_children", "cache_subtree",
        "align", "margin", "horiz_margin", "vert_margin",
        "parent",
        nullptr
    };

    // Parse arguments with | for optional positional args
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|OOOOdOOidizddddiiOdddO", const_cast<char**>(kwlist),
                                     &pos_obj, &size_obj,  // Positional
                                     &fill_color, &outline_color, &outline, &children_arg, &click_handler,
                                     &visible, &opacity, &z_index, &name, &x, &y, &w, &h, &clip_children, &cache_subtree,
                                     &align_obj, &margin, &horiz_margin, &vert_margin,
                                     &parent_obj)) {
        return -1;
    }

    // pos / size: the checked converter (Vector, (x, y) pair, ...; nan/inf and out-of-range
    // are errors, #540 item 12). Without pos / size, the x / y / w / h keywords are used.
    if (pos_obj) {
        mcrf::Vector2f v;
        if (!mcrf::to_vector2f(pos_obj, v, "pos")) return -1;
        x = v.x;
        y = v.y;
    }
    if (size_obj) {
        mcrf::Vector2f v;
        if (!mcrf::to_vector2f(size_obj, v, "size")) return -1;
        w = v.x;
        h = v.y;
    }
    if (!mcrf::require_finite(x, "x") || !mcrf::require_finite(y, "y") ||
        !mcrf::require_finite(w, "w") || !mcrf::require_finite(h, "h") ||
        !mcrf::require_finite(outline, "outline") || !mcrf::require_finite(opacity, "opacity") ||
        !mcrf::require_finite(margin, "margin") || !mcrf::require_finite(horiz_margin, "horiz_margin") ||
        !mcrf::require_finite(vert_margin, "vert_margin")) {
        return -1;
    }
    // If no size_obj but w/h keywords were provided, they're already in w, h variables

    // Set the position and size
    self->data->position = mcrf::Vector2f(x, y);
    self->data->box.setPosition(self->data->position);
    self->data->box.setSize(mcrf::Vector2f(w, h));
    self->data->box.setOutlineThickness(outline);
    
    // Handle fill_color
    if (fill_color && fill_color != Py_None) {
        mcrf::Color color;
        if (!PyColor::to_color(fill_color, color)) return -1;  // #450
        self->data->box.setFillColor(color);
    } else {
        self->data->box.setFillColor(mcrf::Color(0, 0, 0, 128));  // Default: semi-transparent black
    }
    
    // Handle outline_color
    if (outline_color && outline_color != Py_None) {
        mcrf::Color color;
        if (!PyColor::to_color(outline_color, color)) return -1;  // #450
        self->data->box.setOutlineColor(color);
    } else {
        self->data->box.setOutlineColor(mcrf::Color(255, 255, 255, 255));  // Default: white
    }
    
    // Set other properties
    self->data->assignVisible(visible != 0);
    self->data->assignOpacity(opacity);  // the setter's clamp, not a raw store (#540)
    self->data->initZIndex(z_index, args, kwds, kwlist);  // #552
    self->data->clip_children = clip_children;
    self->data->cache_subtree = cache_subtree;  // #144: texture caching

    // #144: Enable render texture if cache_subtree requested
    if (cache_subtree && w > 0 && h > 0) {
        self->data->enableRenderTexture(static_cast<unsigned int>(w), static_cast<unsigned int>(h));
    }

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
    
    // Process children argument if provided. #442: through children.extend(), the
    // same path as frame.children.extend(): every child is type- and cycle-checked
    // before any is added, and each is detached from its old parent first.
    // Reset the children only AFTER every argument parsed and converted: a failed parse or conversion used
    // to leave the frame with its children already detached (#558). A re-run __init__ replaces the vector, so the cached
    // `children` wrapper (which views the old vector) must stop answering for it (#430).
    if (self->data->children_serial != 0) {
        mcrf::unregister_wrapper(self->data->children_serial);
        self->data->children_serial = 0;
    }
    // #468: detach the old children, as removeFromParent() would. Dropping the vector alone left
    // each pinned child and its wrapper keeping each other alive forever. The NEW vector is in place
    // BEFORE any child is released: setParent(nullptr) drops an identity pin, which can run a
    // subclass's __del__ (user code) that touches frame.children -- it must never see a null vector.
    {
        auto old = std::exchange(self->data->children,
                                 std::make_shared<std::vector<std::shared_ptr<UIDrawable>>>());
        if (old) {
            for (auto& child : *old) {
                if (child) child->setParent(nullptr);
            }
        }
    }

    if (children_arg && children_arg != Py_None) {
        PyObject* children = PyObject_GetAttrString((PyObject*)self, "children");
        if (!children) return -1;
        PyObject* result = PyObject_CallMethod(children, "extend", "O", children_arg);
        Py_DECREF(children);
        if (!result) return -1;
        Py_DECREF(result);
    }
    
    // Process click handler if provided
    if (click_handler && click_handler != Py_None) {
        if (!PyCallable_Check(click_handler)) {
            PyErr_SetString(PyExc_TypeError, "click must be callable");
            return -1;
        }
        self->data->click_register(click_handler);
    }
    
    if (mcrf::register_wrapper(self->data->serial_number, (PyObject*)self) < 0) return -1;

    // #184: Check if this is a Python subclass (for callback method support)
    self->data->is_python_subclass = (PyObject*)Py_TYPE(self) != (PyObject*)&mcrfpydef::PyUIFrameType;

    // Auto-attach to parent's children collection if parent= was supplied
    UIDRAWABLE_ATTACH_TO_PARENT(parent_obj, self);

    return 0;
}

// Animation property system implementation. The shared names (x, y, pos, w, h, size,
// rotation, origin, opacity, z_index) are handled by UIDrawable (#426).
bool UIFrame::setProperty(const std::string& name, float value) {
    if (name == "outline") {
        box.setOutlineThickness(value);
        markDirty();
        return true;
    }
    int channel;
    if (colorChannelName(name, "fill_color", channel)) {
        auto color = box.getFillColor();
        colorChannel(color, channel) = static_cast<std::uint8_t>(std::clamp(value, 0.0f, 255.0f));
        box.setFillColor(color);
        markDirty();
        return true;
    }
    if (colorChannelName(name, "outline_color", channel)) {
        auto color = box.getOutlineColor();
        colorChannel(color, channel) = static_cast<std::uint8_t>(std::clamp(value, 0.0f, 255.0f));
        box.setOutlineColor(color);
        markDirty();
        return true;
    }
    // #106: Check for shader uniform properties
    if (setShaderProperty(name, value)) {
        return true;
    }
    return UIDrawable::setProperty(name, value);
}

bool UIFrame::setProperty(const std::string& name, const mcrf::Color& value) {
    if (name == "fill_color") {
        box.setFillColor(value);
        markDirty();
        return true;
    } else if (name == "outline_color") {
        box.setOutlineColor(value);
        markDirty();
        return true;
    }
    return UIDrawable::setProperty(name, value);
}

bool UIFrame::setProperty(const std::string& name, const mcrf::Vector2f& value) {
    return UIDrawable::setProperty(name, value);
}

bool UIFrame::getProperty(const std::string& name, float& value) const {
    if (name == "outline") {
        value = box.getOutlineThickness();
        return true;
    }
    int channel;
    if (colorChannelName(name, "fill_color", channel)) {
        auto color = box.getFillColor();
        value = colorChannel(color, channel);
        return true;
    }
    if (colorChannelName(name, "outline_color", channel)) {
        auto color = box.getOutlineColor();
        value = colorChannel(color, channel);
        return true;
    }
    // #106: Check for shader uniform properties
    if (getShaderProperty(name, value)) {
        return true;
    }
    return UIDrawable::getProperty(name, value);
}

bool UIFrame::getProperty(const std::string& name, mcrf::Color& value) const {
    if (name == "fill_color") {
        value = box.getFillColor();
        return true;
    } else if (name == "outline_color") {
        value = box.getOutlineColor();
        return true;
    }
    return UIDrawable::getProperty(name, value);
}

bool UIFrame::getProperty(const std::string& name, mcrf::Vector2f& value) const {
    return UIDrawable::getProperty(name, value);
}

bool UIFrame::hasProperty(const std::string& name) const {
    int channel;
    if (name == "outline" || name == "fill_color" || name == "outline_color" ||
        colorChannelName(name, "fill_color", channel) || colorChannelName(name, "outline_color", channel)) {
        return true;
    }
    // #106: Check for shader uniform properties
    if (hasShaderProperty(name)) {
        return true;
    }
    return UIDrawable::hasProperty(name);
}

// #441: a Frame also speaks for what its children own.
int UIFrame::traverseOwned(visitproc visit, void* arg)
{
    MCRF_VISIT(UIDrawable::traverseOwned(visit, arg));
    return traverseChildren(children, this, nullptr, visit, arg);
}

void UIFrame::clearOwned()
{
    UIDrawable::clearOwned();
    clearChildren(children, this, nullptr);
}
