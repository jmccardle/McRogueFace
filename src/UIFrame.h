#pragma once
#include "ChildZ.h"
#include "Common.h"
#include "Python.h"
#include "McRFPy_Doc.h"
#include "structmember.h"
#include "Resources.h"
#include <list>

#include "PyCallable.h"
#include "PyColor.h"
#include "PyDrawable.h"
#include "PyVector.h"
#include "UIDrawable.h"
#include "UIBase.h"
#include "render/Geometry.h"   // #755 S3

//class UIFrame;
//
//typedef struct {
//    PyObject_HEAD
//    std::shared_ptr<UIFrame> data;
//} PyUIFrameObject;

class UIFrame: public UIDrawable
{
public:
    UIFrame(float, float, float, float);
    UIFrame();
    ~UIFrame();
    mcrf::render::RectShape box;   // #755 S3: engine tessellation (render/Geometry.h)
    float outline;
    std::shared_ptr<std::vector<std::shared_ptr<UIDrawable>>> children;
    ChildZ children_z;   // #552: highest z_index in children
    bool children_need_sort = true;  // Dirty flag for z_index sorting optimization
    bool clip_children = false;  // Whether to clip children to frame bounds
    bool cache_subtree = false;  // #144: Whether to cache subtree rendering to texture
    // #563: an uncached frame with opacity < 1 and children paints itself and its subtree into
    // a group texture (the target's size and view, so nothing is clipped or moved), then
    // composites once at its opacity -- the same group opacity the cached path applies.
    // #755 S5: the group is a transient target (RenderContext::transient).
    bool opacity_group_warned = false;

    void render(mcrf::Vector2f, mcrf::render::RenderContext&) override;   // #730: a ScrollView adds its scrollbars
    // #828: draw the frame and its children in its own local space, (0, 0) to (w, h) unrotated,
    // into the current pass: render() with pos, origin and rotation (placement in the parent)
    // taken as zero for the call, so every path (plain, texture, opacity group, a subclass's
    // render) draws as it would at (0, 0). Sprite(snapshot=) draws with it.
    void renderLocal(mcrf::render::RenderContext& ctx);
    // #563: the uncached path for opacity < 1 with children; false if the group texture could not be made
    bool renderOpacityGroup(mcrf::Vector2f offset, mcrf::render::RenderContext& ctx,
                            std::uint8_t fill_alpha, std::uint8_t outline_alpha);
    void move(mcrf::Vector2f);
    PyObjectsEnum derived_type() override;
    // #730: where the children's space starts in local space (a ScrollView: minus its scroll).
    virtual mcrf::Vector2f childrenOffset() const { return {0.f, 0.f}; }
    std::shared_ptr<std::vector<std::shared_ptr<UIDrawable>>> inputChildren() override;  // #730
    // #730: C++ owners (the native widgets, the overlay's content) add a child as
    // frame.children.append() does: `d` leaves its old parent (#442), gets the next free z_index
    // if it has none (#552), goes last. Throws std::logic_error if `d` is `frame` or an
    // ancestor of it.
    static void addChild(const std::shared_ptr<UIFrame>& frame, const std::shared_ptr<UIDrawable>& d);
    
    // Geometry (#692): local (0, 0) is the top-left of the box
    mcrf::FloatRect localBounds() const override;            // the box (outline not counted)
    bool containsLocal(mcrf::Vector2f local) const override; // the box
    mcrf::FloatRect layoutBounds() const override;            // (pos, size)
    // #812: children live in the frame's local space and turn with it on every path. The
    // texture path (clip_children with children, cache_subtree, a shader) draws them into a
    // box-sized texture, so they are clipped to the box; the plain path does not clip.
    bool rendersToTexture() const;
    mcrf::Vector2f localToChildren(mcrf::Vector2f local) const override;
    mcrf::Vector2f childrenToLocal(mcrf::Vector2f c) const override;
    bool clipsChildren() const override { return rendersToTexture(); }
    void move(float dx, float dy) override;
    void resize(float w, float h) override;
    void onPositionChanged() override;
    int traverseOwned(visitproc visit, void* arg) override;  // #441
    void clearOwned() override;

    static PyObject* get_children(PyUIFrameObject* self, void* closure);

    static PyObject* get_float_member(PyUIFrameObject* self, void* closure);
    static int set_float_member(PyUIFrameObject* self, PyObject* value, void* closure);
    static PyObject* get_color_member(PyUIFrameObject* self, void* closure);
    static int set_color_member(PyUIFrameObject* self, PyObject* value, void* closure);
    static PyObject* get_pos(PyUIFrameObject* self, void* closure);
    static PyObject* get_clip_children(PyUIFrameObject* self, void* closure);
    static int set_clip_children(PyUIFrameObject* self, PyObject* value, void* closure);
    static PyObject* get_cache_subtree(PyUIFrameObject* self, void* closure);
    static int set_cache_subtree(PyUIFrameObject* self, PyObject* value, void* closure);
    static PyGetSetDef getsetters[];
    static PyObject* repr(PyUIFrameObject* self);
    static int init(PyUIFrameObject* self, PyObject* args, PyObject* kwds);
    
    // Animation property system
    bool setProperty(const std::string& name, float value) override;
    bool setProperty(const std::string& name, const mcrf::Color& value) override;
    bool setProperty(const std::string& name, const mcrf::Vector2f& value) override;
    
    bool getProperty(const std::string& name, float& value) const override;
    bool getProperty(const std::string& name, mcrf::Color& value) const override;
    bool getProperty(const std::string& name, mcrf::Vector2f& value) const override;

    bool hasProperty(const std::string& name) const override;
    unsigned sharedProperties() const override { return UIDrawable::sharedProperties() | SHARED_SIZE; }
};

// Forward declaration of methods array
extern PyMethodDef UIFrame_methods[];

namespace mcrfpydef {
    inline PyTypeObject PyUIFrameType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.Frame",
        .tp_basicsize = sizeof(PyUIFrameObject),
        .tp_itemsize = 0,
        .tp_dealloc = (destructor)[](PyObject* self)
        {
            PyUIFrameObject* obj = (PyUIFrameObject*)self;
            // Untrack from GC before destroying
            PyObject_GC_UnTrack(self);
            // Clear weak references
            if (obj->weakreflist != NULL) {
                PyObject_ClearWeakRefs(self);
            }
            // Only unregister callbacks if we're the last owner of the
            // C++ object. If other shared_ptr owners exist (e.g. parent's
            // children vector), the callbacks must survive. (#251)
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
        .tp_repr = (reprfunc)UIFrame::repr,
        //.tp_hash = NULL,
        //.tp_iter
        //.tp_iternext
        .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE | Py_TPFLAGS_HAVE_GC,
        .tp_doc = PyDoc_STR("Frame(pos=None, size=None, **kwargs)\n\n"
                            "A rectangular frame UI element that can contain other drawable elements.\n\n"
                            "Args:\n"
                            "    pos (tuple, optional): Position as (x, y) tuple. Default: (0, 0)\n"
                            "    size (tuple, optional): Size as (width, height) tuple. Default: (0, 0)\n\n"
                            "Keyword Args:\n"
                            "    fill_color (Color): Background fill color. Default: (0, 0, 0, 128)\n"
                            "    outline_color (Color): Border outline color. Default: (255, 255, 255, 255)\n"
                            "    outline (float): Border outline thickness. Default: 0\n"
                            "    on_click (callable): Click handler, on_click(pos, button, action). Default: None\n"
                            "    children (list): Initial list of child drawable elements. Default: None\n"
                            "    visible (bool): Visibility state. Default: True\n"
                            "    opacity (float): Opacity (0.0-1.0). Default: 1.0\n"
                            "    z_index (int): Rendering order. Default: 0\n"
                            "    name (str): Element name for finding. Default: None\n"
                            "    x (float): X position override. Default: 0\n"
                            "    y (float): Y position override. Default: 0\n"
                            "    w (float): Width override. Default: 0\n"
                            "    h (float): Height override. Default: 0\n"
                            "    clip_children (bool): Whether to clip children to frame bounds. Default: False\n"
                            "    cache_subtree (bool): Cache rendering to texture for performance. Default: False\n"
                            "    align (Alignment): Alignment relative to parent. Default: None (manual positioning)\n"
                            "    margin (float): Margin from parent edge when aligned. Default: 0\n"
                            "    horiz_margin (float): Horizontal margin override. Default: 0 (use margin)\n"
                            "    vert_margin (float): Vertical margin override. Default: 0 (use margin)\n"
                            MCRF_KWARG_PARENT "\n"
                            "Attributes:\n"
                            "    x, y (float): Position in pixels\n"
                            "    w, h (float): Size in pixels\n"
                            "    pos (Vector): Position as a Vector object\n"
                            "    fill_color, outline_color (Color): Visual appearance\n"
                            "    outline (float): Border thickness\n"
                            "    on_click (callable): Click handler\n"
                            "    children (list): Collection of child drawable elements\n"
                            "    visible (bool): Visibility state\n"
                            "    opacity (float): Opacity value\n"
                            "    z_index (int): Rendering order\n"
                            "    name (str): Element name\n"
                            "    clip_children (bool): Whether to clip children to frame bounds\n"
                            "    cache_subtree (bool): Cache subtree rendering to texture\n"
                            "    align (Alignment): Alignment relative to parent (or None)\n"
                            "    margin (float): General margin for alignment\n"
                            "    horiz_margin (float): Horizontal margin override\n"
                            "    vert_margin (float): Vertical margin override"),
        // #441: only what this wrapper exclusively owns (UIDrawable::traverseWrapper).
        .tp_traverse = [](PyObject* self, visitproc visit, void* arg) -> int {
            return UIDrawable::traverseWrapper(self, ((PyUIFrameObject*)self)->data, visit, arg);
        },
        .tp_clear = [](PyObject* self) -> int {
            return UIDrawable::clearWrapper(self, ((PyUIFrameObject*)self)->data);
        },
        .tp_methods = UIFrame_methods,
        //.tp_members = PyUIFrame_members,
        .tp_getset = UIFrame::getsetters,
        .tp_base = &mcrfpydef::PyDrawableType,
        .tp_init = (initproc)UIFrame::init,
        .tp_new = [](PyTypeObject* type, PyObject* args, PyObject* kwds) -> PyObject*
        {
            PyUIFrameObject* self = (PyUIFrameObject*)type->tp_alloc(type, 0);
            if (self) {
                self->data = std::make_shared<UIFrame>();
                self->weakreflist = nullptr;
                // Note: For GC types, tracking happens automatically via tp_alloc
                // when Py_TPFLAGS_HAVE_GC is set. Do NOT call PyObject_GC_Track here
                // as it would double-track and cause corruption.
            }
            return (PyObject*)self;
        }
    };
}
