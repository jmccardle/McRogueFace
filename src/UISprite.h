#pragma once
#include "Common.h"
#include "Python.h"
#include "McRFPy_Doc.h"
#include "structmember.h"
#include "Resources.h"
#include <list>

#include "PyCallable.h"
#include "PyTexture.h"
#include "PyDrawable.h"
#include "PyColor.h"
#include "PyVector.h"
#include "PyFont.h"
#include "UIDrawable.h"
#include "UIBase.h"

class UISprite: public UIDrawable
{
private:
    int sprite_index;
    mcrf::render::Sprite sprite;   // #755: placement, rect and colour; the draw names the texture
protected:
    std::shared_ptr<PyTexture> ptex;
public:
    UISprite();
    UISprite(std::shared_ptr<PyTexture>, int, mcrf::Vector2f, float);
    
    // Copy constructor and assignment operator
    UISprite(const UISprite& other);
    UISprite& operator=(const UISprite& other);
    
    // Move constructor and assignment operator  
    UISprite(UISprite&& other) noexcept;
    UISprite& operator=(UISprite&& other) noexcept;
    void update();
    void render(mcrf::Vector2f, mcrf::render::RenderContext&) override final;
    // #454: draw with `inherited` when this sprite has no texture of its own (an
    // entity inheriting its grid's). The sprite keeps no reference to it.
    void render(mcrf::Vector2f, mcrf::render::RenderContext&, const std::shared_ptr<PyTexture>& inherited);
private:
    // #755: the draw itself, of `sprite` with `tex` (the overloads above pass this sprite's
    // own texture, or the inherited one).
    void render(mcrf::Vector2f offset, mcrf::render::RenderContext& ctx, const PyTexture& tex);
public:
    

    void setPosition(mcrf::Vector2f);
    mcrf::Vector2f getPosition();
    void setScale(mcrf::Vector2f);
    mcrf::Vector2f getScale() const;
    void setSpriteIndex(int);
    int getSpriteIndex() const;

    void setTexture(std::shared_ptr<PyTexture> _ptex, int _sprite_index=-1);
    std::shared_ptr<PyTexture> getTexture();

    PyObjectsEnum derived_type() override final;
    
    // Geometry (#692): local (0, 0) is the top-left; local units are texture pixels
    mcrf::FloatRect localBounds() const override;   // texture pixels (#692: local is unscaled)
    mcrf::Vector2f localScale() const override { return sprite.getScale(); }
    mcrf::FloatRect layoutBounds() const override;
    void move(float dx, float dy) override;
    void resize(float w, float h) override;
    void onPositionChanged() override;
    
    // Property system for animations
    bool setProperty(const std::string& name, float value) override;
    bool setProperty(const std::string& name, int value) override;
    bool setProperty(const std::string& name, const mcrf::Vector2f& value) override;
    bool getProperty(const std::string& name, float& value) const override;
    bool getProperty(const std::string& name, int& value) const override;
    bool getProperty(const std::string& name, mcrf::Vector2f& value) const override;

    bool hasProperty(const std::string& name) const override;

    static PyObject* get_float_member(PyUISpriteObject* self, void* closure);
    static int set_float_member(PyUISpriteObject* self, PyObject* value, void* closure);
    static PyObject* get_int_member(PyUISpriteObject* self, void* closure);
    static int set_int_member(PyUISpriteObject* self, PyObject* value, void* closure);
    static PyObject* get_texture(PyUISpriteObject* self, void* closure);
    static int set_texture(PyUISpriteObject* self, PyObject* value, void* closure);
    static PyObject* get_pos(PyUISpriteObject* self, void* closure);
    static PyGetSetDef getsetters[];
    static PyObject* repr(PyUISpriteObject* self);
    static int init(PyUISpriteObject* self, PyObject* args, PyObject* kwds);
    
};

// Forward declaration of methods array
extern PyMethodDef UISprite_methods[];

namespace mcrfpydef {
    inline PyTypeObject PyUISpriteType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.Sprite",
        .tp_basicsize = sizeof(PyUISpriteObject),
        .tp_itemsize = 0,
        .tp_dealloc = (destructor)[](PyObject* self)
        {
            PyUISpriteObject* obj = (PyUISpriteObject*)self;
            // Untrack from GC before destroying
            PyObject_GC_UnTrack(self);
            // Clear weak references
            if (obj->weakreflist != NULL) {
                PyObject_ClearWeakRefs(self);
            }
            // Only unregister callbacks if we're the last owner (#251)
            if (obj->data && obj->data.use_count() <= 1) {
                obj->data->click_unregister();
                obj->data->on_enter_unregister();
                obj->data->on_exit_unregister();
                obj->data->on_move_unregister();
                obj->data->on_scroll_unregister();
                obj->data->focus_hooks_unregister();
            }
            obj->data.reset();
            Py_TYPE(self)->tp_free(self);
        },
        .tp_repr = (reprfunc)UISprite::repr,
        //.tp_hash = NULL,
        //.tp_iter
        //.tp_iternext
        .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE | Py_TPFLAGS_HAVE_GC,
        .tp_doc = PyDoc_STR("Sprite(pos=None, texture=None, sprite_index=0, **kwargs)\n\n"
                            "A sprite UI element that displays a texture or portion of a texture atlas.\n\n"
                            "Sprite(snapshot=frame) draws frame and its children once, now, into a new\n"
                            "Texture and shows that: a picture built from drawables, made one time and\n"
                            "then shown as cheaply as any sprite. The result is an ordinary Texture\n"
                            "(sprite.texture): tinted(), hsl_shift(), Texture.composite() and pixels()\n"
                            "work on it, and it can be given to other Sprites. Guide: docs/procedural-images.md\n\n"
                            "Args:\n"
                            "    pos (tuple, optional): Position as (x, y) tuple. Default: (0, 0)\n"
                            "    texture (Texture, optional): Texture object to display. Default: default texture\n"
                            "    sprite_index (int, optional): Index into texture atlas. Default: 0\n\n"
                            "Keyword Args:\n"
                            "    snapshot (Frame): Draw this Frame (with its children) into a new Texture,\n"
                            "        used instead of texture (sprite_index is then 0). The texture is the\n"
                            "        Frame's own box, (0, 0) to (w, h) in its local coordinates, wherever\n"
                            "        it is: its pos, origin and rotation and its parent's placement do not\n"
                            "        change it; children past the box are cut at its edge.\n"
                            "        Drawn once, at construction: later changes to the Frame do not show.\n"
                            "        The Frame need not be in a scene. Needs a rasterizer and a display\n"
                            "        (RuntimeError otherwise); TypeError for anything but a Frame;\n"
                            "        ValueError for a Frame of zero size. Default: None\n"
                            "    scale (float): Uniform scale factor. Default: 1.0\n"
                            "    scale_x (float): Horizontal scale factor. Default: 1.0\n"
                            "    scale_y (float): Vertical scale factor. Default: 1.0\n"
                            "    on_click (callable): Click handler, on_click(pos, button, action). Default: None\n"
                            "    visible (bool): Visibility state. Default: True\n"
                            "    opacity (float): Opacity (0.0-1.0). Default: 1.0\n"
                            "    z_index (int): Rendering order. Default: 0\n"
                            "    name (str): Element name for finding. Default: None\n"
                            "    x (float): X position override. Default: 0\n"
                            "    y (float): Y position override. Default: 0\n"
                            "    align (Alignment): Alignment relative to parent. Default: None\n"
                            "    margin (float): Margin from parent edge when aligned. Default: 0\n"
                            "    horiz_margin (float): Horizontal margin override. Default: 0 (use margin)\n"
                            "    vert_margin (float): Vertical margin override. Default: 0 (use margin)\n"
                            MCRF_KWARG_PARENT "\n"
                            "Attributes:\n"
                            "    x, y (float): Position in pixels\n"
                            "    pos (Vector): Position as a Vector object\n"
                            "    texture (Texture): The texture being displayed\n"
                            "    sprite_index (int): Current sprite index in texture atlas\n"
                            "    scale (float): Uniform scale factor\n"
                            "    scale_x, scale_y (float): Individual scale factors\n"
                            "    on_click (callable): Click handler\n"
                            "    visible (bool): Visibility state\n"
                            "    opacity (float): Opacity value\n"
                            "    z_index (int): Rendering order\n"
                            "    name (str): Element name\n"
                            "    align (Alignment): Alignment relative to parent (or None)\n"
                            "    margin (float): General margin for alignment\n"
                            "    horiz_margin (float): Horizontal margin override\n"
                            "    vert_margin (float): Vertical margin override"),
        // #441: only what this wrapper exclusively owns (UIDrawable::traverseWrapper).
        .tp_traverse = [](PyObject* self, visitproc visit, void* arg) -> int {
            return UIDrawable::traverseWrapper(self, ((PyUISpriteObject*)self)->data, visit, arg);
        },
        .tp_clear = [](PyObject* self) -> int {
            return UIDrawable::clearWrapper(self, ((PyUISpriteObject*)self)->data);
        },
        .tp_methods = UISprite_methods,
        //.tp_members = PyUIFrame_members,
        .tp_getset = UISprite::getsetters,
        .tp_base = &mcrfpydef::PyDrawableType,
        .tp_init = (initproc)UISprite::init,
        .tp_new = [](PyTypeObject* type, PyObject* args, PyObject* kwds) -> PyObject*
        {
            PyUISpriteObject* self = (PyUISpriteObject*)type->tp_alloc(type, 0);
            if (self) {
                self->data = std::make_shared<UISprite>();
                self->weakreflist = nullptr;
            }
            return (PyObject*)self;
        }
    }; 
}
