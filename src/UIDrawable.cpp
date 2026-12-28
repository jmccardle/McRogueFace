#include "UIDrawable.h"
#include "PyAnimate.h"
#include "PyWrap.h"
#include <iostream>
#include <algorithm>
#include "UIFrame.h"
#include "UICaption.h"
#include "UISprite.h"
#include "PyGridData.h"
#include "UIGridView.h"
#include "UILine.h"
#include "UICircle.h"
#include "UIParticleEmitter.h"
#include "UIArc.h"
#include "widgets/UITextArea.h"
#include "widgets/UIButton.h"
#include "widgets/UIPanel.h"
#include "widgets/UIScrollView.h"
#include "widgets/UITreeView.h"
#include "3d/Viewport3D.h"
#include "GameEngine.h"
#include "McRFPy_API.h"
#include "PythonObjectCache.h"
#include "Animation.h"
#include "PyAnimation.h"
#include "PyEasing.h"
#include "PySceneObject.h"  // #183: For scene parent lookup
#include "PyScene.h"        // #464: PySceneObject::scene is a Scene
#include "PyShader.h"  // #106: Shader support
#include "PyUniformCollection.h"  // #106: Uniform collection support
#include "PyMouseButton.h"
#include "PyInputState.h"
#include "InputRouter.h"
#include "ActionCode.h"
#include "PyKey.h"

// THE one list of drawable kinds that have a Python wrapper (every UIDrawable subclass in
// PyObjectsEnum). Every shared getter/setter resolves `self` through here (#633): never
// hand-copy this switch. Returns nullptr and sets TypeError on an unknown kind.
static std::shared_ptr<UIDrawable> extractDrawableShared(PyObject* self, PyObjectsEnum objtype) {
    switch (objtype) {
        case PyObjectsEnum::UIFRAME:
        case PyObjectsEnum::UISCROLLVIEW:   // #730: a Frame subtype, same object layout
            return ((PyUIFrameObject*)self)->data;
        case PyObjectsEnum::UICAPTION:
            return ((PyUICaptionObject*)self)->data;
        case PyObjectsEnum::UISPRITE:
            return ((PyUISpriteObject*)self)->data;
        case PyObjectsEnum::UILINE:
            return ((PyUILineObject*)self)->data;
        case PyObjectsEnum::UICIRCLE:
            return ((PyUICircleObject*)self)->data;
        case PyObjectsEnum::UIARC:
            return ((PyUIArcObject*)self)->data;
        case PyObjectsEnum::UIPARTICLEEMITTER:
            return ((PyUIParticleEmitterObject*)self)->data;
        case PyObjectsEnum::UIVIEWPORT3D:
            return ((PyViewport3DObject*)self)->data;
        case PyObjectsEnum::UIGRIDVIEW:
            return ((PyUIGridViewObject*)self)->data;
        case PyObjectsEnum::UITEXTAREA:
        case PyObjectsEnum::UITEXTINPUT:
            return ((PyUITextAreaObject*)self)->data;
        case PyObjectsEnum::UIBUTTON:
            return ((PyUIButtonObject*)self)->data;
        case PyObjectsEnum::UIPANEL:
            return ((PyUIPanelObject*)self)->data;
        case PyObjectsEnum::UITREEVIEW:
            return ((PyUITreeViewObject*)self)->data;
        default:
            PyErr_SetString(PyExc_TypeError, "Invalid UIDrawable derived instance");
            return nullptr;
    }
}

// Raw pointer for the common case; `self` keeps the object alive for the call.
static UIDrawable* extractDrawable(PyObject* self, PyObjectsEnum objtype) {
    return extractDrawableShared(self, objtype).get();
}

UIDrawable::UIDrawable() : position(0.0f, 0.0f) {}

// #730: deep copy, as UIDrawable's copy semantics always were for its callables.
UIDrawable::InputHooks::InputHooks(const InputHooks& other)
{
    if (other.click) click = std::make_unique<PyClickCallable>(*other.click);
    if (other.enter) enter = std::make_unique<PyHoverCallable>(*other.enter);
    if (other.exit) exit = std::make_unique<PyHoverCallable>(*other.exit);
    if (other.move) move = std::make_unique<PyHoverCallable>(*other.move);
    if (other.scroll) scroll = std::make_unique<PyCallable>(*other.scroll);
    if (other.key) key = std::make_unique<PyCallable>(*other.key);
    if (other.text) text = std::make_unique<PyCallable>(*other.text);
    if (other.focus) focus = std::make_unique<PyCallable>(*other.focus);
    if (other.unfocus) unfocus = std::make_unique<PyCallable>(*other.unfocus);
}

UIDrawable::InputHooks& UIDrawable::hooks()
{
    if (!input_hooks) input_hooks = std::make_unique<InputHooks>();
    return *input_hooks;
}

UIDrawable::UIDrawable(const UIDrawable& other)
    : z_index(other.z_index),
      z_index_explicit(other.z_index_explicit),
      name(other.name),
      position(other.position),
      rotation(other.rotation),
      origin(other.origin),
      rotate_with_camera(other.rotate_with_camera),
      visible(other.visible),
      opacity(other.opacity),
      hovered(false),  // Don't copy hover state
      serial_number(0),  // Don't copy serial number
      draggable_(other.draggable_),  // #730: the property, never a drag in progress
      use_render_texture(other.use_render_texture),
      render_dirty(true)  // Force redraw after copy
{
    // Deep copy the input callables (#730: one block)
    if (other.input_hooks) input_hooks = std::make_unique<InputHooks>(*other.input_hooks);

    // Deep copy render texture if needed
    if (other.use_render_texture) {
        enableRenderTexture(other.render_texture_size.x, other.render_texture_size.y);
    }
}

UIDrawable& UIDrawable::operator=(const UIDrawable& other) {
    if (this != &other) {
        // Copy basic members
        { const int old_z = z_index; z_index = other.z_index; noteZChanged(old_z); }
        z_index_explicit = other.z_index_explicit;
        name = other.name;
        position = other.position;
        rotation = other.rotation;
        origin = other.origin;
        rotate_with_camera = other.rotate_with_camera;
        visible = other.visible;
        opacity = other.opacity;
        hovered = false;  // Don't copy hover state
        draggable_ = other.draggable_;  // #730: the property, never a drag in progress
        dragging_ = false;
        use_render_texture = other.use_render_texture;
        render_dirty = true;  // Force redraw after copy

        // Deep copy the input callables (#730: one block)
        if (other.input_hooks) {
            input_hooks = std::make_unique<InputHooks>(*other.input_hooks);
        } else {
            input_hooks.reset();
        }

        // Deep copy render texture if needed
        if (other.use_render_texture) {
            enableRenderTexture(other.render_texture_size.x, other.render_texture_size.y);
        } else {
            render_texture.reset();
            use_render_texture = false;
        }
    }
    return *this;
}

UIDrawable::UIDrawable(UIDrawable&& other) noexcept
    : z_index(other.z_index),
      z_index_explicit(other.z_index_explicit),
      name(std::move(other.name)),
      position(other.position),
      rotation(other.rotation),
      origin(other.origin),
      rotate_with_camera(other.rotate_with_camera),
      visible(other.visible),
      opacity(other.opacity),
      hovered(other.hovered),
      serial_number(other.serial_number),
      input_hooks(std::move(other.input_hooks)),  // #730
      draggable_(other.draggable_),
      render_texture(std::move(other.render_texture)),
      render_sprite(std::move(other.render_sprite)),
      use_render_texture(other.use_render_texture),
      render_dirty(other.render_dirty)
{
    // Clear the moved-from object's serial number to avoid cache issues
    other.serial_number = 0;
    other.hovered = false;  // #140
}

UIDrawable& UIDrawable::operator=(UIDrawable&& other) noexcept {
    if (this != &other) {
        // Clear our own cache entry if we have one
        if (serial_number != 0) {
            mcrf::unregister_wrapper(serial_number);
        }

        // Move basic members
        { const int old_z = z_index; z_index = other.z_index; noteZChanged(old_z); }
        z_index_explicit = other.z_index_explicit;
        name = std::move(other.name);
        position = other.position;
        rotation = other.rotation;
        origin = other.origin;
        rotate_with_camera = other.rotate_with_camera;
        visible = other.visible;
        opacity = other.opacity;
        hovered = other.hovered;  // #140
        serial_number = other.serial_number;
        use_render_texture = other.use_render_texture;
        render_dirty = other.render_dirty;

        // Move unique_ptr members
        input_hooks = std::move(other.input_hooks);  // #730
        draggable_ = other.draggable_;
        dragging_ = false;
        render_texture = std::move(other.render_texture);
        render_sprite = std::move(other.render_sprite);

        // Clear the moved-from object's serial number
        other.serial_number = 0;
        other.hovered = false;  // #140
    }
    return *this;
}

UIDrawable::~UIDrawable() {
    if (serial_number != 0) mcrf::unregister_wrapper(serial_number);
    if (children_serial != 0) mcrf::unregister_wrapper(children_serial);
}

void UIDrawable::click_unregister()
{
    if (input_hooks) input_hooks->click.reset();
}

PyObject* UIDrawable::get_click(PyObject* self, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure)); // trust me bro, it's an Enum
    PyObject* ptr = nullptr;

    {
        UIDrawable* d = extractDrawable(self, objtype);
        if (!d) return NULL;
        if (auto* c = d->clickCallable()) ptr = c->borrow();
    }
    if (ptr && ptr != Py_None) {
        Py_INCREF(ptr);  // Return new reference, not borrowed
        return ptr;
    }
    Py_RETURN_NONE;
}

int UIDrawable::set_click(PyObject* self, PyObject* value, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure)); // trust me bro, it's an Enum
    UIDrawable* target;
    target = extractDrawable(self, objtype);
    if (!target) return -1;

    if (value == Py_None)
    {
        target->click_unregister();
    } else {
        target->click_register(value);
    }
    return 0;
}

void UIDrawable::click_register(PyObject* callable)
{
    hooks().click = std::make_unique<PyClickCallable>(callable);
}

// #140, #230 - Mouse enter/exit callback registration (now PyHoverCallable)
void UIDrawable::on_enter_register(PyObject* callable)
{
    hooks().enter = std::make_unique<PyHoverCallable>(callable);
}

void UIDrawable::on_enter_unregister()
{
    if (input_hooks) input_hooks->enter.reset();
}

void UIDrawable::on_exit_register(PyObject* callable)
{
    hooks().exit = std::make_unique<PyHoverCallable>(callable);
}

void UIDrawable::on_exit_unregister()
{
    if (input_hooks) input_hooks->exit.reset();
}

// #141, #230 - Mouse move callback registration (now PyHoverCallable)
void UIDrawable::on_move_register(PyObject* callable)
{
    hooks().move = std::make_unique<PyHoverCallable>(callable);
}

void UIDrawable::on_move_unregister()
{
    if (input_hooks) input_hooks->move.reset();
}

// #730 - the wheel's callback
void UIDrawable::on_scroll_register(PyObject* callable)
{
    hooks().scroll = std::make_unique<PyCallable>(callable);
}

void UIDrawable::on_scroll_unregister()
{
    if (input_hooks) input_hooks->scroll.reset();
}

void UIDrawable::focus_hooks_unregister()
{
    if (!input_hooks) return;
    input_hooks->key.reset();
    input_hooks->text.reset();
    input_hooks->focus.reset();
    input_hooks->unfocus.reset();
}

PyObject* UIDrawable::get_int(PyObject* self, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return NULL;

    return PyLong_FromLong(drawable->z_index);
}

int UIDrawable::set_int(PyObject* self, PyObject* value, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return -1;

    if (!PyLong_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "z_index must be an integer");
        return -1;
    }
    
    long z = PyLong_AsLong(value);
    if (z == -1 && PyErr_Occurred()) {
        return -1;
    }
    
    // Clamp to int range
    if (z < INT_MIN) z = INT_MIN;
    if (z > INT_MAX) z = INT_MAX;
    
    drawable->assignZIndex(static_cast<int>(z));  // #426: shared with animation
    return 0;
}

void UIDrawable::initZIndex(int z, PyObject* args, PyObject* kwds, const char* const* kwlist) {
    // A constructor's z_index counts as chosen only when the caller passed it (#552): a default of 0
    // is "none", which a collection append replaces with the next free slot.
    const int old_z = z_index;
    z_index = z;
    noteZChanged(old_z);
    bool given = kwds && PyDict_GetItemString(kwds, "z_index") != nullptr;
    for (Py_ssize_t i = 0; !given && kwlist[i]; i++) {
        if (strcmp(kwlist[i], "z_index") == 0) given = i < PyTuple_GET_SIZE(args);
    }
    z_index_explicit = given;
}

void UIDrawable::notifyZIndexChanged() {
    // Mark the current scene as needing sort
    // This works for elements in the scene's ui_elements collection
    McRFPy_API::markSceneNeedsSort();
    markParentChildrenNeedSort();
}

ChildZ* UIDrawable::ownerZ() const {
    if (auto scene = parent_scene.lock()) return &scene->ui_elements_z;
    auto p = parent.lock();
    if (!p) return nullptr;
    if (isFrameKind(p->derived_type())) return &std::static_pointer_cast<UIFrame>(p)->children_z;
    if (p->derived_type() == PyObjectsEnum::UIGRIDVIEW) return &std::static_pointer_cast<UIGridView>(p)->children_z;
    return nullptr;
}

void UIDrawable::noteZChanged(int old_z) {
    if (z_index == old_z) return;
    if (ChildZ* oz = ownerZ()) oz->changed(old_z, z_index);
}

void UIDrawable::markParentChildrenNeedSort() {
    // #552: a child of a Frame or Grid is drawn from that parent's children vector, which only
    // re-sorts when told.
    // The owning scene, current or not (#552): a scene that is not current sorts when it is next drawn.
    if (auto scene = parent_scene.lock()) {
        if (auto* pyscene = dynamic_cast<PyScene*>(scene.get())) pyscene->ui_elements_need_sort = true;
        return;
    }
    auto p = parent.lock();
    if (!p) return;
    if (isFrameKind(p->derived_type())) {
        std::static_pointer_cast<UIFrame>(p)->children_need_sort = true;
    } else if (p->derived_type() == PyObjectsEnum::UIGRIDVIEW) {
        std::static_pointer_cast<UIGridView>(p)->children_need_sort = true;
    }
}

PyObject* UIDrawable::get_name(PyObject* self, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return NULL;

    return PyUnicode_FromString(drawable->name.c_str());
}

int UIDrawable::set_name(PyObject* self, PyObject* value, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return -1;

    if (value == NULL || value == Py_None) {
        drawable->name = "";
        return 0;
    }
    
    if (!PyUnicode_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "name must be a string");
        return -1;
    }
    
    const char* name_str = PyUnicode_AsUTF8(value);
    if (!name_str) {
        return -1;
    }
    
    drawable->name = name_str;
    return 0;
}

void UIDrawable::enableRenderTexture(unsigned int width, unsigned int height) {
    // A different size discards the texture; the next draw creates it (#451).
    if (render_texture_size != mcrf::Vector2u(width, height)) render_texture.reset();
    render_texture_size = mcrf::Vector2u(width, height);
    use_render_texture = true;
    render_dirty = true;
}

bool UIDrawable::realizeRenderTexture() {
    if (!use_render_texture) return false;
    if (render_texture) return true;
    try {
        render_texture = mcrf::render::Target::create(render_texture_size);
    } catch (const mcrf::render::DeviceError& e) {
        // Degrade (plan-755 §2.10): drawn uncached from now on.
        std::cerr << "[McRogueFace] Warning: Failed to create RenderTexture ("
                  << render_texture_size.x << "x" << render_texture_size.y << "): " << e.what() << std::endl;
        use_render_texture = false;
        return false;
    }
    // The whole texture (what sf::Sprite::setTexture(texture, true) set for a new size).
    render_sprite.setTextureRect(mcrf::IntRect(0, 0, static_cast<int>(render_texture_size.x),
                                               static_cast<int>(render_texture_size.y)));
    render_dirty = true;
    return true;
}

void UIDrawable::disableRenderTexture() {
    if (!use_render_texture) return;

    render_texture.reset();
    render_sprite = mcrf::render::Sprite();
    use_render_texture = false;
    render_dirty = true;
}

// #426: shared property setters. The Python setters and the animation system both
// call these, so assigning and animating a shared property have the same effect.
void UIDrawable::assignPosition(mcrf::Vector2f p) {
    position = p;
    onPositionChanged();
    markCompositeDirty();  // #290: position change invalidates parent cache
}

void UIDrawable::assignSize(mcrf::Vector2f s) {
    resize(s.x, s.y);
    markDirty();  // #290: size change invalidates own + parent cache
}

void UIDrawable::assignRotation(float degrees) {
    rotation = degrees;
    markDirty();
}

void UIDrawable::assignOrigin(mcrf::Vector2f o) {
    origin = o;
    markDirty();
}

void UIDrawable::assignOpacity(float o) {
    opacity = std::clamp(o, 0.0f, 1.0f);
    markDirty();
}

// #739: every write of `visible` comes here, so a cache_subtree / clip_children ancestor
// re-renders without (or with) this drawable instead of re-blitting its stale image.
void UIDrawable::assignVisible(bool v) {
    if (v == visible) return;   // a same-value write (every frame, in some scripts) keeps caches
    visible = v;
    markDirty();
}

void UIDrawable::assignZIndex(int z) {
    z_index_explicit = true;   // #552, even when z equals the current value
    if (z == z_index) return;
    const int old_z = z_index;
    z_index = z;
    noteZChanged(old_z);
    notifyZIndexChanged();
    markDirty();
}

bool UIDrawable::setProperty(const std::string& name, float value) {
    const unsigned shared = sharedProperties();
    if (shared & SHARED_POSITION) {
        if (name == "x") { assignPosition({value, position.y}); return true; }
        if (name == "y") { assignPosition({position.x, value}); return true; }
    }
    if (shared & SHARED_SIZE) {
        if (name == "w") { assignSize({value, layoutBounds().height}); return true; }
        if (name == "h") { assignSize({layoutBounds().width, value}); return true; }
    }
    if ((shared & SHARED_ROTATION) && name == "rotation") { assignRotation(value); return true; }
    if ((shared & SHARED_OPACITY) && name == "opacity") { assignOpacity(value); return true; }
    return false;
}

bool UIDrawable::setProperty(const std::string& name, int value) {
    if ((sharedProperties() & SHARED_Z_INDEX) && name == "z_index") { assignZIndex(value); return true; }
    return false;
}

bool UIDrawable::setProperty(const std::string& name, const mcrf::Vector2f& value) {
    const unsigned shared = sharedProperties();
    if ((shared & SHARED_POSITION) && name == "pos") { assignPosition(value); return true; }
    if ((shared & SHARED_SIZE) && name == "size") { assignSize(value); return true; }
    if ((shared & SHARED_ROTATION) && name == "origin") { assignOrigin(value); return true; }
    return false;
}

bool UIDrawable::getProperty(const std::string& name, float& value) const {
    const unsigned shared = sharedProperties();
    if (shared & SHARED_POSITION) {
        if (name == "x") { value = position.x; return true; }
        if (name == "y") { value = position.y; return true; }
    }
    if (shared & SHARED_SIZE) {
        if (name == "w") { value = layoutBounds().width; return true; }
        if (name == "h") { value = layoutBounds().height; return true; }
    }
    if ((shared & SHARED_ROTATION) && name == "rotation") { value = rotation; return true; }
    if ((shared & SHARED_OPACITY) && name == "opacity") { value = opacity; return true; }
    return false;
}

bool UIDrawable::getProperty(const std::string& name, int& value) const {
    if ((sharedProperties() & SHARED_Z_INDEX) && name == "z_index") { value = z_index; return true; }
    return false;
}

bool UIDrawable::getProperty(const std::string& name, mcrf::Vector2f& value) const {
    const unsigned shared = sharedProperties();
    if ((shared & SHARED_POSITION) && name == "pos") { value = position; return true; }
    if ((shared & SHARED_SIZE) && name == "size") {
        auto b = layoutBounds();
        value = {b.width, b.height};
        return true;
    }
    if ((shared & SHARED_ROTATION) && name == "origin") { value = origin; return true; }
    return false;
}

bool UIDrawable::hasProperty(const std::string& name) const {
    const unsigned shared = sharedProperties();
    return ((shared & SHARED_POSITION) && (name == "x" || name == "y" || name == "pos"))
        || ((shared & SHARED_SIZE) && (name == "w" || name == "h" || name == "size"))
        || ((shared & SHARED_ROTATION) && (name == "rotation" || name == "origin"))
        || ((shared & SHARED_OPACITY) && name == "opacity")
        || ((shared & SHARED_Z_INDEX) && name == "z_index");
}

PyObject* UIDrawable::get_float_member(PyObject* self, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure) >> 8);
    int member = reinterpret_cast<intptr_t>(closure) & 0xFF;
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return NULL;

    switch (member) {
        case 0: // x
            return PyFloat_FromDouble(drawable->position.x);
        case 1: // y
            return PyFloat_FromDouble(drawable->position.y);
        case 2: // w (width) - delegate to get_bounds
            return PyFloat_FromDouble(drawable->layoutBounds().width);
        case 3: // h (height) - delegate to get_bounds
            return PyFloat_FromDouble(drawable->layoutBounds().height);
        default:
            PyErr_SetString(PyExc_AttributeError, "Invalid float member");
            return NULL;
    }
}

int UIDrawable::set_float_member(PyObject* self, PyObject* value, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure) >> 8);
    int member = reinterpret_cast<intptr_t>(closure) & 0xFF;
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return -1;

    float val = 0.0f;
    static const char* const member_names[] = {"x", "y", "w", "h"};
    if (!mcrf::to_float(value, val, member >= 0 && member < 4 ? member_names[member] : "value")) return -1;
    
    // #426: the same setters the animation system uses
    const mcrf::Vector2f p = drawable->position;
    const mcrf::FloatRect b = drawable->layoutBounds();
    switch (member) {
        case 0: drawable->assignPosition({val, p.y}); break;        // x
        case 1: drawable->assignPosition({p.x, val}); break;        // y
        case 2:
            if (!drawable->checkSize({val, b.height})) return -1;   // a Grid's camera invariant (#558)
            drawable->assignSize({val, b.height}); break;           // w
        case 3:
            if (!drawable->checkSize({b.width, val})) return -1;
            drawable->assignSize({b.width, val}); break;            // h
        default:
            PyErr_SetString(PyExc_AttributeError, "Invalid float member");
            return -1;
    }
    return 0;
}

PyObject* UIDrawable::get_pos(PyObject* self, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return NULL;

    // #331: direct allocation fast path — no module import or type call per read
    return PyVector(drawable->position).pyObject();
}

int UIDrawable::set_pos(PyObject* self, PyObject* value, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return -1;

    mcrf::Vector2f v;
    if (!mcrf::to_vector2f(value, v, "pos")) return -1;
    drawable->assignPosition(v);
    return 0;
}

// #426: size as a Vector, for types whose w/h are writable (Frame, Viewport3D)
PyObject* UIDrawable::get_size_vec(PyObject* self, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return NULL;
    auto b = drawable->layoutBounds();
    return PyVector(mcrf::Vector2f(b.width, b.height)).pyObject();
}

int UIDrawable::set_size_vec(PyObject* self, PyObject* value, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return -1;
    mcrf::Vector2f size;
    if (!mcrf::to_vector2f(value, size, "size")) return -1;
    if (!drawable->checkSize(size)) return -1;  // a Grid's camera invariant (#558)
    drawable->assignSize(size);
    return 0;
}

// Rotation property getter/setter
PyObject* UIDrawable::get_rotation(PyObject* self, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return NULL;

    return PyFloat_FromDouble(drawable->rotation);
}

int UIDrawable::set_rotation(PyObject* self, PyObject* value, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return -1;

    float val = 0.0f;
    if (!mcrf::to_float(value, val, "rotation")) return -1;

    drawable->assignRotation(val);
    return 0;
}

// Origin property getter/setter
PyObject* UIDrawable::get_origin(PyObject* self, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return NULL;

    // #331: direct allocation fast path — no module import or type call per read
    return PyVector(drawable->origin).pyObject();
}

int UIDrawable::set_origin(PyObject* self, PyObject* value, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return -1;

    mcrf::Vector2f v;
    if (!mcrf::to_vector2f(value, v, "origin")) return -1;
    drawable->assignOrigin(v);
    return 0;
}

// rotate_with_camera property getter/setter
PyObject* UIDrawable::get_rotate_with_camera(PyObject* self, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return NULL;

    return PyBool_FromLong(drawable->rotate_with_camera);
}

int UIDrawable::set_rotate_with_camera(PyObject* self, PyObject* value, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return -1;

    if (!PyBool_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "rotate_with_camera must be a boolean");
        return -1;
    }

    const int truth_ = PyObject_IsTrue(value);
    if (truth_ < 0) return -1;
    drawable->rotate_with_camera = truth_ != 0;
    drawable->markDirty();
    return 0;
}

// #221 - Grid coordinate properties (only valid when the parent is a Grid, i.e. a UIGridView)
PyObject* UIDrawable::get_grid_pos(PyObject* self, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return NULL;

    // Check if parent is a Grid (UIGridView) -- #361: GridData is not a drawable
    // and can never be a parent.
    auto parent_ptr = drawable->getParent();
    if (!parent_ptr) {
        PyErr_SetString(PyExc_RuntimeError, "drawable is not a child of a Grid");
        return NULL;
    }

    UIGridView* grid = dynamic_cast<UIGridView*>(parent_ptr.get());
    if (!grid) {
        PyErr_SetString(PyExc_RuntimeError, "drawable is not a direct child of a Grid");
        return NULL;
    }

    // Calculate grid position from pixel position
    mcrf::Vector2f cell_size = grid->getEffectiveCellSize();
    float grid_x = drawable->position.x / cell_size.x;
    float grid_y = drawable->position.y / cell_size.y;

    // Return as Vector
    PyObject* vector_type = (PyObject*)&mcrfpydef::PyVectorType;

    PyObject* args = Py_BuildValue("(ff)", grid_x, grid_y);
    PyObject* result = PyObject_CallObject(vector_type, args);
    Py_DECREF(args);

    return result;
}

int UIDrawable::set_grid_pos(PyObject* self, PyObject* value, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return -1;

    // Check if parent is a Grid (UIGridView) -- #361: GridData is not a drawable
    // and can never be a parent.
    auto parent_ptr = drawable->getParent();
    if (!parent_ptr) {
        PyErr_SetString(PyExc_RuntimeError, "drawable is not a child of a Grid");
        return -1;
    }

    UIGridView* grid = dynamic_cast<UIGridView*>(parent_ptr.get());
    if (!grid) {
        PyErr_SetString(PyExc_RuntimeError, "drawable is not a direct child of a Grid");
        return -1;
    }

    // Parse the grid position value: the checked converter (#540)
    mcrf::Vector2f grid_pos;
    if (!mcrf::to_vector2f(value, grid_pos, "grid_pos")) return -1;
    const float grid_x = grid_pos.x, grid_y = grid_pos.y;

    // Convert grid position to pixel position
    mcrf::Vector2f cell_size = grid->getEffectiveCellSize();
    if (!mcrf::require_finite((double)grid_x * cell_size.x, "grid_pos") ||
        !mcrf::require_finite((double)grid_y * cell_size.y, "grid_pos")) return -1;
    drawable->position.x = grid_x * cell_size.x;
    drawable->position.y = grid_y * cell_size.y;
    drawable->onPositionChanged();
    drawable->markCompositeDirty(); // #290: position change invalidates parent cache

    return 0;
}

PyObject* UIDrawable::get_grid_size(PyObject* self, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return NULL;

    // Check if parent is a Grid (UIGridView) -- #361: GridData is not a drawable
    // and can never be a parent.
    auto parent_ptr = drawable->getParent();
    if (!parent_ptr) {
        PyErr_SetString(PyExc_RuntimeError, "drawable is not a child of a Grid");
        return NULL;
    }

    UIGridView* grid = dynamic_cast<UIGridView*>(parent_ptr.get());
    if (!grid) {
        PyErr_SetString(PyExc_RuntimeError, "drawable is not a direct child of a Grid");
        return NULL;
    }

    // Calculate grid size from pixel size
    mcrf::FloatRect bounds = drawable->layoutBounds();
    mcrf::Vector2f cell_size = grid->getEffectiveCellSize();
    float grid_w = bounds.width / cell_size.x;
    float grid_h = bounds.height / cell_size.y;

    // Return as Vector
    PyObject* vector_type = (PyObject*)&mcrfpydef::PyVectorType;

    PyObject* args = Py_BuildValue("(ff)", grid_w, grid_h);
    PyObject* result = PyObject_CallObject(vector_type, args);
    Py_DECREF(args);

    return result;
}

int UIDrawable::set_grid_size(PyObject* self, PyObject* value, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return -1;

    // Check if parent is a Grid (UIGridView) -- #361: GridData is not a drawable
    // and can never be a parent.
    auto parent_ptr = drawable->getParent();
    if (!parent_ptr) {
        PyErr_SetString(PyExc_RuntimeError, "drawable is not a child of a Grid");
        return -1;
    }

    UIGridView* grid = dynamic_cast<UIGridView*>(parent_ptr.get());
    if (!grid) {
        PyErr_SetString(PyExc_RuntimeError, "drawable is not a direct child of a Grid");
        return -1;
    }

    // Parse the grid size value: the checked converter (#540)
    mcrf::Vector2f grid_sz;
    if (!mcrf::to_vector2f(value, grid_sz, "grid_size")) return -1;
    const float grid_w = grid_sz.x, grid_h = grid_sz.y;

    // Convert grid size to pixel size and resize
    mcrf::Vector2f cell_size = grid->getEffectiveCellSize();
    if (!mcrf::require_finite((double)grid_w * cell_size.x, "grid_size") ||
        !mcrf::require_finite((double)grid_h * cell_size.y, "grid_size")) return -1;
    drawable->resize(grid_w * cell_size.x, grid_h * cell_size.y);

    return 0;
}

// #122 - Parent-child hierarchy implementation
void UIDrawable::setParent(std::shared_ptr<UIDrawable> new_parent) {
    if (ChildZ* oz = ownerZ()) oz->removed(z_index);   // leaves its current owner (#552)
    parent = new_parent;
    parent_scene.reset();  // #183: Clear scene parent when setting drawable parent

    updatePyIdentityPin();  // #373

    // Apply alignment when parent is set (if alignment is configured)
    if (new_parent && align_type != AlignmentType::NONE) {
        applyAlignment();
    }
}

bool UIDrawable::canAdopt(const std::shared_ptr<UIDrawable>& new_parent, const UIDrawable* child) {
    for (auto p = new_parent; p; p = p->getParent()) {
        if (p.get() == child) {
            PyErr_SetString(PyExc_ValueError,
                p == new_parent
                    ? "cannot add a drawable to its own children"
                    : "cannot add a drawable to one of its descendants (it would become its own ancestor)");
            return false;
        }
    }
    return true;
}

void UIDrawable::setParentScene(const std::weak_ptr<Scene>& scene) {
    if (ChildZ* oz = ownerZ()) oz->removed(z_index);   // #552
    parent.reset();        // #183: Clear drawable parent when setting scene parent
    parent_scene = scene;

    updatePyIdentityPin();  // #373

    // Apply alignment when scene parent is set (if alignment is configured)
    if (!scene.expired() && align_type != AlignmentType::NONE) {
        applyAlignment();
    }
}

// #373: hold a strong ref to the Python wrapper while, and only while, this drawable
// is a member of a children collection. See the comment on py_identity in UIDrawable.h.
void UIDrawable::updatePyIdentityPin() {
    // #443: every live wrapper, not only subclasses (see py_identity in UIDrawable.h).
    const bool in_collection = !parent.expired() || !parent_scene.expired();
    py_identity.sync(in_collection, serial_number);
}

void UIDrawable::releaseChildPins(const std::shared_ptr<std::vector<std::shared_ptr<UIDrawable>>>& children) {
    if (!children) return;
    for (auto& child : *children) {
        if (child) child->releasePyIdentity();
    }
}

void UIDrawable::releasePyIdentity() {
    py_identity.release();
}

// #441: see mcrf::owns_exclusively in PyWrap.h for when these may run.
int UIDrawable::traverseOwned(visitproc visit, void* arg) {
    if (input_hooks) {   // #730
        MCRF_VISIT(mcrf::visit_callable(input_hooks->click, visit, arg));
        MCRF_VISIT(mcrf::visit_callable(input_hooks->enter, visit, arg));
        MCRF_VISIT(mcrf::visit_callable(input_hooks->exit, visit, arg));
        MCRF_VISIT(mcrf::visit_callable(input_hooks->move, visit, arg));
        MCRF_VISIT(mcrf::visit_callable(input_hooks->scroll, visit, arg));
        MCRF_VISIT(mcrf::visit_callable(input_hooks->key, visit, arg));
        MCRF_VISIT(mcrf::visit_callable(input_hooks->text, visit, arg));
        MCRF_VISIT(mcrf::visit_callable(input_hooks->focus, visit, arg));
        MCRF_VISIT(mcrf::visit_callable(input_hooks->unfocus, visit, arg));
    }
    return 0;
}

void UIDrawable::clearOwned() {
    input_hooks.reset();   // #730: every input callable
}

// A child's pin belongs to the collection named by its parent link; a stale or foreign
// pin is never reported, so no pin is counted twice.
static bool memberOf(const UIDrawable& child, const UIDrawable* owner, const Scene* scene) {
    if (owner) return child.getParent().get() == owner;
    return scene && child.parent_scene.lock().get() == scene;
}

int UIDrawable::traverseChildren(const std::shared_ptr<std::vector<std::shared_ptr<UIDrawable>>>& children,
                                 const UIDrawable* owner, const Scene* scene,
                                 visitproc visit, void* arg) {
    // A collection wrapper (frame.children) shares the vector and can keep the children
    // alive after the owner dies, so the owner speaks for them only while it is alone.
    if (!children || children.use_count() != 1) return 0;
    for (const auto& child : *children) {
        if (!child) continue;
        if (child->py_identity.pinned()) {
            if (memberOf(*child, owner, scene)) MCRF_VISIT(child->py_identity.visit(visit, arg));
        } else if (child.use_count() == 1) {
            MCRF_VISIT(child->traverseOwned(visit, arg));
        }
    }
    return 0;
}

void UIDrawable::clearChildren(const std::shared_ptr<std::vector<std::shared_ptr<UIDrawable>>>& children,
                               const UIDrawable* owner, const Scene* scene) {
    if (!children || children.use_count() != 1) return;
    // Decide first, act second: releasing a pin frees a wrapper, and a weakref callback
    // on it could run Python that edits this vector.
    std::vector<std::shared_ptr<UIDrawable>> unpin, descend;
    for (const auto& child : *children) {
        if (!child) continue;
        if (child->py_identity.pinned()) {
            if (memberOf(*child, owner, scene)) unpin.push_back(child);
        } else if (child.use_count() == 1) {
            descend.push_back(child);
        }
    }
    for (auto& child : descend) child->clearOwned();
    for (auto& child : unpin) child->releasePyIdentity();
}

std::shared_ptr<UIDrawable> UIDrawable::getParent() const {
    return parent.lock();
}

// #373: this drops the parent link, so it also drops the Python-identity pin -- which
// may release the last reference to the wrapper, whose dealloc drops the wrapper's
// shared_ptr to this drawable. Callers must therefore hold their own strong ref for the
// duration (every one does: they come through a local shared_ptr from extractDrawable).
// updatePyIdentityPin() is the LAST statement on both paths so that even in that case
// no member of a freed `this` is touched afterwards.
void UIDrawable::removeFromParent() {
    if (ChildZ* oz = ownerZ()) oz->removed(z_index);   // a member leaves a collection (#552)
    // #183: Handle scene parent removal
    // #464: the scene itself, so a scene that lost its name to another still finds us.
    if (auto scene = parent_scene.lock()) {
        if (auto& ui = scene->ui_elements) {
            for (auto it = ui->begin(); it != ui->end(); ++it) {
                if (it->get() == this) {
                    ui->erase(it);
                    break;
                }
            }
        }
        parent_scene.reset();
        updatePyIdentityPin();
        return;
    }
    parent_scene.reset();

    // Handle drawable parent removal
    auto p = parent.lock();
    if (!p) return;

    // Check if parent is a UIFrame or UIGrid (both have children vector)
    if (isFrameKind(p->derived_type())) {
        auto frame = std::static_pointer_cast<UIFrame>(p);
        auto& children = *frame->children;

        // Find and remove this drawable from parent's children
        // We need to find ourselves - but we don't have shared_from_this
        // Instead, compare raw pointers
        for (auto it = children.begin(); it != children.end(); ++it) {
            if (it->get() == this) {
                children.erase(it);
                break;
            }
        }
        frame->children_need_sort = true;
    }
    // #364: a grid child's parent is the UIGridView. The internal UIGrid (_GridData)
    // holds no drawables, so it can never be a parent and needs no arm here.
    else if (p->derived_type() == PyObjectsEnum::UIGRIDVIEW) {
        auto view = std::static_pointer_cast<UIGridView>(p);
        if (view->children) {
            auto& children = *view->children;
            for (auto it = children.begin(); it != children.end(); ++it) {
                if (it->get() == this) {
                    children.erase(it);
                    break;
                }
            }
            view->children_need_sort = true;
        }
    }
    else {
        p->releaseChild(this);   // #730: a widget's own child (a Panel's content or button)
    }

    parent.reset();
    updatePyIdentityPin();
}

// #692: the one origin convention (UIDrawable.h): position + R * S * (local - origin).
// #755: combined step for step as sf::Transform's translate/rotate/scale combine; with
// origin (0, 0) and scale 1 the matrix is bit-identical to the sf::Transform this used to return.
mcrf::render::Affine2D UIDrawable::localToParent() const {
    using mcrf::render::Affine2D;
    Affine2D t = Affine2D{} * Affine2D::translate(position);
    if (rotation != 0.0f) t = t * Affine2D::rotate(rotation);
    const mcrf::Vector2f s = localScale();
    if (s.x != 1.0f || s.y != 1.0f) t = t * Affine2D::scale(s);
    if (origin.x != 0.0f || origin.y != 0.0f) t = t * Affine2D::translate(-origin);
    return t;
}

// The point versions do their own arithmetic: hit-testing and bounds need nothing from a
// renderer (they work in the null backend, which has none).
mcrf::Vector2f UIDrawable::localToParentPoint(mcrf::Vector2f l) const {
    const mcrf::Vector2f s = localScale();
    const mcrf::Vector2f d((l.x - origin.x) * s.x, (l.y - origin.y) * s.y);
    if (rotation == 0.0f) return position + d;
    const double rad = rotation * 3.14159265358979323846 / 180.0;
    const float c = static_cast<float>(std::cos(rad)), sn = static_cast<float>(std::sin(rad));
    return position + mcrf::Vector2f(c * d.x - sn * d.y, sn * d.x + c * d.y);
}

// The inverse. A zero scale has none: the drawable covers no area, and every point maps to
// a non-finite local point, which no hit shape contains.
mcrf::Vector2f UIDrawable::parentToLocal(mcrf::Vector2f p) const {
    mcrf::Vector2f d = p - position;
    if (rotation != 0.0f) {
        const double rad = rotation * 3.14159265358979323846 / 180.0;
        const float c = static_cast<float>(std::cos(rad)), sn = static_cast<float>(std::sin(rad));
        d = mcrf::Vector2f(c * d.x + sn * d.y, -sn * d.x + c * d.y);   // R^-1 = R(-rotation)
    }
    const mcrf::Vector2f s = localScale();
    if (s.x != 1.0f || s.y != 1.0f) d = mcrf::Vector2f(d.x / s.x, d.y / s.y);
    return origin + d;
}

mcrf::FloatRect UIDrawable::boundsOfLocalPoints(const mcrf::Vector2f* pts, size_t n) const {
    if (n == 0) return mcrf::FloatRect(position.x, position.y, 0.f, 0.f);
    mcrf::Vector2f lo = localToParentPoint(pts[0]), hi = lo;
    for (size_t i = 1; i < n; ++i) {
        const mcrf::Vector2f p = localToParentPoint(pts[i]);
        lo.x = std::min(lo.x, p.x); lo.y = std::min(lo.y, p.y);
        hi.x = std::max(hi.x, p.x); hi.y = std::max(hi.y, p.y);
    }
    return mcrf::FloatRect(lo.x, lo.y, hi.x - lo.x, hi.y - lo.y);
}

mcrf::FloatRect UIDrawable::drawnBounds() const {
    const mcrf::FloatRect b = localBounds();
    const mcrf::Vector2f corners[4] = {{b.left, b.top}, {b.left + b.width, b.top},
                                     {b.left, b.top + b.height}, {b.left + b.width, b.top + b.height}};
    return boundsOfLocalPoints(corners, 4);
}

mcrf::render::Affine2D UIDrawable::drawAffine(mcrf::Vector2f offset) const {
    using mcrf::render::Affine2D;
    Affine2D t = Affine2D{} * Affine2D::translate(offset);
    if (rotation != 0.0f) {
        t = t * Affine2D::translate(position);
        t = t * Affine2D::rotate(rotation);
        t = t * Affine2D::translate(-position);
    }
    const mcrf::Vector2f shift = anchorShift();
    if (shift.x != 0.0f || shift.y != 0.0f) t = t * Affine2D::translate(shift);
    return t;
}

UIDrawable::ChildSpace UIDrawable::enterChildSpace(mcrf::Vector2f offset, mcrf::render::RenderContext& ctx,
                                                   mcrf::Vector2f children_offset) const {
    using mcrf::render::Affine2D;
    ChildSpace space;
    const mcrf::Vector2f s = localScale();
    if (rotation == 0.0f && s.x == 1.0f && s.y == 1.0f) {
        // A translation: the pre-#812 expression, unchanged, so the pixels are too.
        space.offset = offset + position + anchorShift() + children_offset;
        return space;
    }
    space.pushed.emplace(ctx.push(Affine2D{} * Affine2D::translate(offset) * localToParent()));
    space.offset = children_offset;
    return space;
}

// #730: the coordinate chain (see the header). Each level is the transform the hit test applies
// on its way down (parentToLocal, then localToChildren into the children's space), or its inverse.
mcrf::Vector2f UIDrawable::rootToLocal(mcrf::Vector2f p) const {
    auto par = parent.lock();
    return parentToLocal(par ? par->localToChildren(par->rootToLocal(p)) : p);
}

mcrf::Vector2f UIDrawable::localToRoot(mcrf::Vector2f local) const {
    const mcrf::Vector2f p = localToParentPoint(local);
    auto par = parent.lock();
    return par ? par->localToRoot(par->childrenToLocal(p)) : p;
}

mcrf::Vector2f UIDrawable::sceneOffset() const {
    const UIDrawable* top = this;
    std::shared_ptr<UIDrawable> hold;
    for (auto p = parent.lock(); p; p = p->parent.lock()) hold = p;
    if (hold) top = hold.get();
    auto scene = top->parent_scene.lock();
    return scene ? scene->position : mcrf::Vector2f(0.f, 0.f);
}

mcrf::Vector2f UIDrawable::parentSpaceToGlobal(mcrf::Vector2f p) const {
    auto par = parent.lock();
    return par ? par->localToGlobal(par->childrenToLocal(p)) : p + sceneOffset();
}

// #102 - Global position: where `pos` is in game coordinates (#730: the parents' full transform,
// a ScrollView's scroll and the scene's pos included; it used to add the parents' positions).
mcrf::Vector2f UIDrawable::get_global_position() const {
    return parentSpaceToGlobal(position);
}

// #138 - Global bounds (bounds in screen coordinates)
// #668: drawnBounds() is in the PARENT's coordinates, and its origin is not always `position`
// (a Circle's pos is its centre, a Line's its midpoint, a Caption's ink starts past its pos).
// So global bounds are never re-anchored at global_position: unparented, global_bounds == bounds
// for every type.
// #812: when the chain above is a translation the result is bounds moved by it, its size exact
// (decided from the chain's structure, not by comparing float corners, which rounding made
// unreliable for a turned leaf). Otherwise it is the box of the local shape through the whole
// chain (boundsUnder), as tight as `bounds` is.
mcrf::FloatRect UIDrawable::get_global_bounds() const {
    if (parentChainIsTranslation()) {
        const mcrf::FloatRect b = drawnBounds();
        const mcrf::Vector2f g = parentSpaceToGlobal({b.left, b.top});
        return mcrf::FloatRect(g.x, g.y, b.width, b.height);
    }
    return boundsUnder(localToGlobalAffine());
}

bool UIDrawable::parentChainIsTranslation() const {
    for (auto p = parent.lock(); p; p = p->parent.lock()) {
        const mcrf::Vector2f s = p->localScale();
        if (p->rotation != 0.0f || s.x != 1.0f || s.y != 1.0f || !p->childrenSpaceIsTranslation()) return false;
    }
    return true;
}

mcrf::render::Affine2D UIDrawable::localToGlobalAffine() const {
    // Three points fix an affine map. They are taken at the local box's corner, one box size
    // apart, so the matrix is exact where the shape is (unit steps far from the origin would
    // turn float rounding of the global points into a scaled error over the shape).
    const mcrf::FloatRect lb = localBounds();
    const float s = std::max({1.0f, lb.width, lb.height});
    const mcrf::Vector2f p0(lb.left, lb.top);
    const mcrf::Vector2f g0 = localToGlobal(p0);
    const mcrf::Vector2f gx = localToGlobal(p0 + mcrf::Vector2f(s, 0.f)) - g0;
    const mcrf::Vector2f gy = localToGlobal(p0 + mcrf::Vector2f(0.f, s)) - g0;
    mcrf::render::Affine2D m;
    m.a = gx.x / s; m.b = gy.x / s;
    m.c = gx.y / s; m.d = gy.y / s;
    m.tx = g0.x - (m.a * p0.x + m.b * p0.y);
    m.ty = g0.y - (m.c * p0.x + m.d * p0.y);
    return m;
}

mcrf::FloatRect UIDrawable::boxOfPoints(const mcrf::render::Affine2D& m, const mcrf::Vector2f* pts, size_t n) {
    mcrf::Vector2f lo = m.apply(pts[0]), hi = lo;
    for (size_t i = 1; i < n; ++i) {
        const mcrf::Vector2f p = m.apply(pts[i]);
        lo.x = std::min(lo.x, p.x); lo.y = std::min(lo.y, p.y);
        hi.x = std::max(hi.x, p.x); hi.y = std::max(hi.y, p.y);
    }
    return mcrf::FloatRect(lo.x, lo.y, hi.x - lo.x, hi.y - lo.y);
}

mcrf::FloatRect UIDrawable::boundsUnder(const mcrf::render::Affine2D& m) const {
    const mcrf::FloatRect b = localBounds();
    const mcrf::Vector2f corners[4] = {{b.left, b.top}, {b.left + b.width, b.top},
                                     {b.left, b.top + b.height}, {b.left + b.width, b.top + b.height}};
    return boxOfPoints(m, corners, 4);
}

// #138 - Hit testing
bool UIDrawable::contains_point(float x, float y) const {
    mcrf::FloatRect global_bounds = get_global_bounds();
    return global_bounds.contains(x, y);
}

// #144: Content dirty - texture needs rebuild
//
// #368 - The walk up the parent chain is UNCONDITIONAL. It used to be gated on
// `(!was_dirty || !p->render_dirty)`, which is sound only if render_dirty is reliably
// cleared once a drawable has been drawn. It is not: clearDirty() is called by the two
// classes that actually *cache* a raster (UIFrame's render-texture path, UIGridView),
// and by nobody else. For every ordinary Frame/Caption/Sprite/Line/Circle/Arc,
// render_dirty is a write-once latch -- true from the first mutation until death.
//
// With the flag stuck true, `was_dirty` was always true and the parent's render_dirty
// was always true, so the guard was always false and content invalidation propagated
// NOWHERE. A caching ancestor (Frame(cache_subtree=True), or a GridView) went on
// re-blitting a stale composite: text never updated, colors never changed. Only
// position changes survived, because markCompositeDirty (below) already walked
// unconditionally.
//
// Restoring the guard would mean making every drawable clear the flag honestly, and
// then trusting that every future drawable remembers to. The invariant here is worth
// more than the walk it saves: parent chains are shallow, and this is exactly the cost
// markCompositeDirty has always paid on every move without anyone noticing.
void UIDrawable::markContentDirty() {
    render_dirty = true;
    composite_dirty = true;  // If content changed, composite also needs update

    // Propagate to parent - parent's composite is dirty (child content changed)
    auto p = parent.lock();
    if (p) {
        p->markContentDirty();  // Parent also needs to rebuild to include our changes
    }
}

// #144: Composite dirty - position changed, texture still valid
void UIDrawable::markCompositeDirty() {
    // Don't set render_dirty - our cached texture is still valid
    // Only mark composite_dirty so parent knows to re-blit us

    // Propagate to parent - parent needs to re-composite
    auto p = parent.lock();
    if (p) {
        p->composite_dirty = true;
        p->render_dirty = true;  // Parent needs to re-render (re-composite children)
        p->markCompositeDirty();  // Continue propagating up
    }
}

// Legacy method - calls markContentDirty for backwards compatibility
void UIDrawable::markDirty() {
    markContentDirty();
}

// #106 - Shader support
void UIDrawable::markShaderDynamic() {
    shader_dynamic = true;

    // Propagate to parent to invalidate caches
    auto p = parent.lock();
    if (p) {
        p->markShaderDynamic();
    }
}

// #106: Shader uniform property helpers for animation support
bool UIDrawable::setShaderProperty(const std::string& name, float value) {
    // Check if name starts with "shader."
    if (name.compare(0, 7, "shader.") != 0) {
        return false;
    }

    // Extract the uniform name after "shader."
    std::string uniform_name = name.substr(7);
    if (uniform_name.empty()) {
        return false;
    }

    // Initialize uniforms collection if needed
    if (!uniforms) {
        uniforms = std::make_unique<UniformCollection>();
    }

    // Set the uniform value
    uniforms->setFloat(uniform_name, value);
    markDirty();
    return true;
}

bool UIDrawable::getShaderProperty(const std::string& name, float& value) const {
    // Check if name starts with "shader."
    if (name.compare(0, 7, "shader.") != 0) {
        return false;
    }

    // Extract the uniform name after "shader."
    std::string uniform_name = name.substr(7);
    if (uniform_name.empty() || !uniforms) {
        return false;
    }

    // Try to get the value from uniforms
    const auto* entry = uniforms->getEntry(uniform_name);
    if (!entry) {
        return false;
    }

    // UniformEntry is variant<UniformValue, shared_ptr<PropertyBinding>, shared_ptr<CallableBinding>>;
    // a UniformValue is a float when its count is 1 (vec2/vec3/vec4 otherwise)
    if (const auto* uval = std::get_if<UniformValue>(entry)) {
        if (uval->count == 1) {
            value = uval->v[0];
            return true;
        }
        // vec2/vec3/vec4 - not a float, return false
        return false;
    }

    // For bindings, evaluate and return
    if (const auto* prop_binding = std::get_if<std::shared_ptr<PropertyBinding>>(entry)) {
        auto opt_val = (*prop_binding)->evaluate();
        if (opt_val) {
            value = *opt_val;
            return true;
        }
    } else if (const auto* call_binding = std::get_if<std::shared_ptr<CallableBinding>>(entry)) {
        auto opt_val = (*call_binding)->evaluate();
        if (opt_val) {
            value = *opt_val;
            return true;
        }
    }

    return false;
}

bool UIDrawable::hasShaderProperty(const std::string& name) const {
    // Check if name starts with "shader."
    if (name.compare(0, 7, "shader.") != 0) {
        return false;
    }

    // Shader uniforms are always valid property names (they'll be created on set)
    return true;
}

// Python API for shader property
PyObject* UIDrawable::get_shader(PyObject* self, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return NULL;

    if (!drawable->shader) {
        Py_RETURN_NONE;
    }

    // Return the shader object (increment reference)
    Py_INCREF(drawable->shader.get());
    return (PyObject*)drawable->shader.get();
}

int UIDrawable::set_shader(PyObject* self, PyObject* value, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return -1;

    if (value == Py_None) {
        // Clear shader
        drawable->shader.reset();
        drawable->shader_dynamic = false;
        drawable->markDirty();
        return 0;
    }

    // Check if it's a Shader object
    if (!PyObject_TypeCheck(value, &mcrfpydef::PyShaderType)) {
        PyErr_SetString(PyExc_TypeError, "shader must be a Shader object or None");
        return -1;
    }

    PyShaderObject* shader_obj = (PyShaderObject*)value;
    if (!shader_obj->program) {
        PyErr_SetString(PyExc_ValueError, "Shader is not valid (compilation failed?)");
        return -1;
    }

    drawable->shader = mcrf::py_shared(shader_obj);

    // Create uniforms collection if needed
    if (!drawable->uniforms) {
        drawable->uniforms = std::make_unique<UniformCollection>();
    }

    // Set dynamic flag if shader is dynamic
    if (shader_obj->dynamic) {
        drawable->markShaderDynamic();
    }

    // Enable RenderTexture for shader rendering (if not already enabled)
    auto bounds = drawable->layoutBounds();
    if (bounds.width > 0 && bounds.height > 0) {
        drawable->enableRenderTexture(
            static_cast<unsigned int>(bounds.width),
            static_cast<unsigned int>(bounds.height)
        );
    }

    drawable->markDirty();
    return 0;
}

PyObject* UIDrawable::get_uniforms(PyObject* self, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return NULL;

    // Create uniforms collection if needed
    if (!drawable->uniforms) {
        drawable->uniforms = std::make_unique<UniformCollection>();
    }

    return PyUniformCollectionType::wrap(drawable->uniforms.get(),
                                         extractDrawableShared(self, objtype));
}

// #369: single cache-aware conversion from a C++ drawable to its Python wrapper.
// Every path that hands a drawable back to Python must go through here (via
// mcrf::to_python), or object identity breaks (`x.parent is x.parent` -> False) and
// Python subclasses are lost. A miss registers the fresh wrapper (#430).
PyObject* UIDrawable::pyobject_for(std::shared_ptr<UIDrawable> drawable) {
    if (!drawable) {
        Py_RETURN_NONE;
    }

    // Each wrapper type stores a shared_ptr to its own concrete class.
    PyObject* obj = nullptr;
    #define MCRF_WRAP(ENUM, OBJ, TYPE, CLS, EXTRA)                                   \
        case PyObjectsEnum::ENUM:                                                    \
            obj = mcrf::cached_wrapper<OBJ>(drawable->serial_number,                 \
                &mcrfpydef::TYPE, [&](OBJ* o) {                                      \
                    o->data = std::static_pointer_cast<CLS>(drawable);               \
                    o->weakreflist = NULL;                                           \
                    EXTRA                                                            \
                });                                                                  \
            break;
    // The EXTRA of UIPARTICLEEMITTER repeats the macro's own assignment on purpose: with one more
    // empty-EXTRA entry, tools/lint_bindings.py's tree-sitter parse loses this function's end and
    // reports set_parent() below as adopt-unchecked (#107). A parser artifact, not a binding rule.
    switch (drawable->derived_type()) {
        MCRF_WRAP(UIFRAME, PyUIFrameObject, PyUIFrameType, UIFrame, )
        MCRF_WRAP(UICAPTION, PyUICaptionObject, PyUICaptionType, UICaption, o->font = nullptr;)
        MCRF_WRAP(UISPRITE, PyUISpriteObject, PyUISpriteType, UISprite, )
        MCRF_WRAP(UIGRIDVIEW, PyUIGridViewObject, PyUIGridViewType, UIGridView, )
        MCRF_WRAP(UILINE, PyUILineObject, PyUILineType, UILine, )
        MCRF_WRAP(UICIRCLE, PyUICircleObject, PyUICircleType, UICircle, )
        MCRF_WRAP(UIARC, PyUIArcObject, PyUIArcType, UIArc, )
        MCRF_WRAP(UIPARTICLEEMITTER, PyUIParticleEmitterObject, PyUIParticleEmitterType, UIParticleEmitter, o->weakreflist = NULL;)
        MCRF_WRAP(UIVIEWPORT3D, PyViewport3DObject, PyViewport3DType, mcrf::Viewport3D, )
        MCRF_WRAP(UITEXTAREA, PyUITextAreaObject, PyUITextAreaType, UITextArea, o->weakreflist = NULL;)
        MCRF_WRAP(UITEXTINPUT, PyUITextAreaObject, PyUITextInputType, UITextArea, o->weakreflist = NULL;)
        MCRF_WRAP(UIBUTTON, PyUIButtonObject, PyUIButtonType, UIButton, o->weakreflist = NULL;)
        MCRF_WRAP(UIPANEL, PyUIPanelObject, PyUIPanelType, UIPanel, o->weakreflist = NULL;)
        MCRF_WRAP(UITREEVIEW, PyUITreeViewObject, PyUITreeViewType, UITreeView, o->weakreflist = NULL;)
        MCRF_WRAP(UISCROLLVIEW, PyUIFrameObject, PyUIScrollViewType, UIFrame, o->weakreflist = NULL;)
        default:
            PyErr_SetString(PyExc_TypeError, "Unknown UIDrawable derived type");
            return nullptr;
    }
    #undef MCRF_WRAP
    // #443: a wrapper made for an object that is already contained is pinned now.
    if (obj) drawable->updatePyIdentityPin();
    return obj;
}

// Python API - get parent drawable
PyObject* UIDrawable::get_parent(PyObject* self, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return NULL;

    // #183: Check for scene parent first
    // #464: the scene's own Python object, registered under its name or not.
    if (auto scene = drawable->parent_scene.lock()) {
        if (PyObject* wrapper = PySceneClass::wrapper_for(scene.get())) return wrapper;
        Py_RETURN_NONE;  // a scene made in C++ with no Python object
    }

    return UIDrawable::pyobject_for(drawable->getParent());
}

// Python API - set parent drawable (or None to remove from parent)
int UIDrawable::set_parent(PyObject* self, PyObject* value, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    std::shared_ptr<UIDrawable> drawable = nullptr;

    // Get the shared_ptr for self
    drawable = extractDrawableShared(self, objtype);
    if (!drawable) return -1;

    // Handle None - remove from parent
    if (value == Py_None) {
        drawable->removeFromParent();
        return 0;
    }

    // Value must be a Frame, Grid, or Scene (things with children collections).
    // #364: the internal _GridData (PyGridDataType) is NOT among them -- it holds
    // entities and cells, never drawables -- so it falls through to the TypeError.
    bool is_frame = PyObject_TypeCheck(value, &mcrfpydef::PyUIFrameType);
    bool is_gridview = PyObject_TypeCheck(value, &mcrfpydef::PyUIGridViewType);
    bool is_scene = PyObject_TypeCheck(value, &mcrfpydef::PySceneType);

    if (!is_frame && !is_gridview && !is_scene) {
        PyErr_SetString(PyExc_TypeError, "parent must be a Frame, Grid, Scene, or None");
        return -1;
    }

    // Handle Scene parent specially - add to scene's children
    if (is_scene) {
        PySceneObject* scene_obj = (PySceneObject*)value;
        std::shared_ptr<Scene> scene = scene_obj->scene;  // #464: this scene, not its name

        // Remove from old parent first
        drawable->removeFromParent();

        // Get the scene's UI elements and add
        auto ui = scene ? scene->ui_elements : nullptr;
        if (ui) {
            // Check if already in this scene (prevent duplicates)
            bool already_present = false;
            for (const auto& child : *ui) {
                if (child.get() == drawable.get()) {
                    already_present = true;
                    break;
                }
            }

            if (!already_present) {
                ui->push_back(drawable);
                drawable->setParentScene(scene);
            }
        }
        return 0;
    }

    // Get the new parent's children collection and append
    std::shared_ptr<std::vector<std::shared_ptr<UIDrawable>>>* children_ptr = nullptr;
    std::shared_ptr<UIDrawable> new_parent = nullptr;

    if (is_frame) {
        auto frame = ((PyUIFrameObject*)value)->data;
        children_ptr = &frame->children;
        new_parent = frame;
    } else if (is_gridview) {
        // #364: overlay children belong to the view itself, not to the grid data.
        auto view = ((PyUIGridViewObject*)value)->data;
        children_ptr = &view->children;
        new_parent = view;
    }

    if (!UIDrawable::canAdopt(new_parent, drawable.get())) return -1;  // #442

    // Remove from old parent first
    drawable->removeFromParent();

    if (children_ptr && *children_ptr) {
        // Check if already in this parent's collection (prevent duplicates)
        bool already_present = false;
        for (const auto& child : **children_ptr) {
            if (child.get() == drawable.get()) {
                already_present = true;
                break;
            }
        }

        if (!already_present) {
            // Add to new parent's children
            (*children_ptr)->push_back(drawable);
            drawable->setParent(new_parent);
        }
    }

    return 0;
}

// Python API - get global position (read-only)
PyObject* UIDrawable::get_global_pos(PyObject* self, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return NULL;

    // #331: direct allocation fast path — no module import or type call per read
    return PyVector(drawable->get_global_position()).pyObject();
}

// #138, #188 - Python API for bounds property - returns (pos, size) as pair of Vectors
PyObject* UIDrawable::get_bounds_py(PyObject* self, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return NULL;

    mcrf::FloatRect bounds = drawable->drawnBounds();

    // Get Vector type
    PyObject* vector_type = (PyObject*)&mcrfpydef::PyVectorType;

    // Create pos vector
    PyObject* pos_args = Py_BuildValue("(ff)", bounds.left, bounds.top);
    PyObject* pos = PyObject_CallObject(vector_type, pos_args);
    Py_DECREF(pos_args);
    if (!pos) {
        return NULL;
    }

    // Create size vector
    PyObject* size_args = Py_BuildValue("(ff)", bounds.width, bounds.height);
    PyObject* size = PyObject_CallObject(vector_type, size_args);
    Py_DECREF(size_args);
    if (!size) {
        Py_DECREF(pos);
        return NULL;
    }

    // Return tuple of two vectors (N steals reference)
    return Py_BuildValue("(NN)", pos, size);
}

// #138, #188 - Python API for global_bounds property - returns (pos, size) as pair of Vectors
PyObject* UIDrawable::get_global_bounds_py(PyObject* self, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return NULL;

    mcrf::FloatRect bounds = drawable->get_global_bounds();

    // Get Vector type
    PyObject* vector_type = (PyObject*)&mcrfpydef::PyVectorType;

    // Create pos vector
    PyObject* pos_args = Py_BuildValue("(ff)", bounds.left, bounds.top);
    PyObject* pos = PyObject_CallObject(vector_type, pos_args);
    Py_DECREF(pos_args);
    if (!pos) {
        return NULL;
    }

    // Create size vector
    PyObject* size_args = Py_BuildValue("(ff)", bounds.width, bounds.height);
    PyObject* size = PyObject_CallObject(vector_type, size_args);
    Py_DECREF(size_args);
    if (!size) {
        Py_DECREF(pos);
        return NULL;
    }

    // Return tuple of two vectors (N steals reference)
    return Py_BuildValue("(NN)", pos, size);
}

// #140 - Python API for on_enter property
PyObject* UIDrawable::get_on_enter(PyObject* self, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    PyObject* ptr = nullptr;

    {
        UIDrawable* d = extractDrawable(self, objtype);
        if (!d) return NULL;
        if (auto* c = d->enterCallable()) ptr = c->borrow();
    }
    if (ptr && ptr != Py_None) {
        Py_INCREF(ptr);  // Return new reference, not borrowed
        return ptr;
    }
    Py_RETURN_NONE;
}

int UIDrawable::set_on_enter(PyObject* self, PyObject* value, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* target = nullptr;

    target = extractDrawable(self, objtype);
    if (!target) return -1;

    if (value == Py_None) {
        target->on_enter_unregister();
    } else {
        target->on_enter_register(value);
    }
    return 0;
}

// #140 - Python API for on_exit property
PyObject* UIDrawable::get_on_exit(PyObject* self, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    PyObject* ptr = nullptr;

    {
        UIDrawable* d = extractDrawable(self, objtype);
        if (!d) return NULL;
        if (auto* c = d->exitCallable()) ptr = c->borrow();
    }
    if (ptr && ptr != Py_None) {
        Py_INCREF(ptr);  // Return new reference, not borrowed
        return ptr;
    }
    Py_RETURN_NONE;
}

int UIDrawable::set_on_exit(PyObject* self, PyObject* value, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* target = nullptr;

    target = extractDrawable(self, objtype);
    if (!target) return -1;

    if (value == Py_None) {
        target->on_exit_unregister();
    } else {
        target->on_exit_register(value);
    }
    return 0;
}

// #140 - Python API for hovered property (read-only)
PyObject* UIDrawable::get_hovered(PyObject* self, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return NULL;

    return PyBool_FromLong(drawable->hovered);
}

// #141 - Python API for on_move property
PyObject* UIDrawable::get_on_move(PyObject* self, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    PyObject* ptr = nullptr;

    {
        UIDrawable* d = extractDrawable(self, objtype);
        if (!d) return NULL;
        if (auto* c = d->moveCallable()) ptr = c->borrow();
    }
    if (ptr && ptr != Py_None) {
        Py_INCREF(ptr);  // Return new reference, not borrowed
        return ptr;
    }
    Py_RETURN_NONE;
}

int UIDrawable::set_on_move(PyObject* self, PyObject* value, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* target = nullptr;

    target = extractDrawable(self, objtype);
    if (!target) return -1;

    if (value == Py_None) {
        target->on_move_unregister();
    } else {
        target->on_move_register(value);
    }
    return 0;
}

// #730 - Python API for on_scroll property
PyObject* UIDrawable::get_on_scroll(PyObject* self, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* d = extractDrawable(self, objtype);
    if (!d) return NULL;
    PyObject* ptr = d->scrollCallable() ? d->scrollCallable()->borrow() : nullptr;
    if (ptr && ptr != Py_None) return Py_NewRef(ptr);
    Py_RETURN_NONE;
}

int UIDrawable::set_on_scroll(PyObject* self, PyObject* value, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* target = extractDrawable(self, objtype);
    if (!target) return -1;
    if (!value || value == Py_None) {
        target->on_scroll_unregister();
        return 0;
    }
    if (!PyCallable_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "on_scroll must be callable or None");
        return -1;
    }
    target->on_scroll_register(value);
    return 0;
}

// #730 - keyboard focus handlers: on_key, on_text, on_focus, on_unfocus. One getter and one
// setter shape for the four slots of InputHooks.
namespace {
using HookSlot = std::unique_ptr<PyCallable> UIDrawable::InputHooks::*;

PyObject* get_hook(PyObject* self, void* closure, HookSlot slot) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* d = extractDrawable(self, objtype);
    if (!d) return NULL;
    PyCallable* c = d->input_hooks ? (d->input_hooks.get()->*slot).get() : nullptr;
    PyObject* ptr = c ? c->borrow() : nullptr;
    if (ptr && ptr != Py_None) return Py_NewRef(ptr);
    Py_RETURN_NONE;
}

int set_hook(PyObject* self, PyObject* value, void* closure, HookSlot slot, const char* name) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* d = extractDrawable(self, objtype);
    if (!d) return -1;
    if (!value || value == Py_None) {
        if (d->input_hooks) (d->input_hooks.get()->*slot).reset();
        return 0;
    }
    if (!PyCallable_Check(value)) {
        PyErr_Format(PyExc_TypeError, "%s must be callable or None", name);
        return -1;
    }
    d->hooks().*slot = std::make_unique<PyCallable>(value);
    return 0;
}

// The PyScene a drawable is in, or null.
PyScene* sceneOf(const UIDrawable& d, std::shared_ptr<Scene>& keep) {
    keep = d.owningScene();
    return keep ? dynamic_cast<PyScene*>(keep.get()) : nullptr;
}
}  // namespace

PyObject* UIDrawable::get_on_key(PyObject* self, void* closure) {
    return get_hook(self, closure, &InputHooks::key);
}
int UIDrawable::set_on_key(PyObject* self, PyObject* value, void* closure) {
    return set_hook(self, value, closure, &InputHooks::key, "on_key");
}
PyObject* UIDrawable::get_on_text(PyObject* self, void* closure) {
    return get_hook(self, closure, &InputHooks::text);
}
int UIDrawable::set_on_text(PyObject* self, PyObject* value, void* closure) {
    return set_hook(self, value, closure, &InputHooks::text, "on_text");
}
PyObject* UIDrawable::get_on_focus(PyObject* self, void* closure) {
    return get_hook(self, closure, &InputHooks::focus);
}
int UIDrawable::set_on_focus(PyObject* self, PyObject* value, void* closure) {
    return set_hook(self, value, closure, &InputHooks::focus, "on_focus");
}
PyObject* UIDrawable::get_on_unfocus(PyObject* self, void* closure) {
    return get_hook(self, closure, &InputHooks::unfocus);
}
int UIDrawable::set_on_unfocus(PyObject* self, PyObject* value, void* closure) {
    return set_hook(self, value, closure, &InputHooks::unfocus, "on_unfocus");
}

std::shared_ptr<Scene> UIDrawable::owningScene() const {
    std::shared_ptr<UIDrawable> top;
    for (auto p = getParent(); p; p = p->getParent()) top = p;
    return (top ? top.get() : this)->parent_scene.lock();
}

// #730 (plan 5, S6): `focused` checks the focus first (a removed or hidden focus ends there,
// with its on_unfocus), so it never reports a drawable that is no longer focusable.
PyObject* UIDrawable::get_focused(PyObject* self, void* closure) {
    if (McRFPy_API::propagatePendingExit()) return NULL;   // #557
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    std::shared_ptr<UIDrawable> d = extractDrawableShared(self, objtype);
    if (!d) return NULL;
    std::shared_ptr<Scene> keep;
    PyScene* scene = sceneOf(*d, keep);
    const bool focused = scene && scene->validFocus() == d;
    if (McRFPy_API::propagatePendingExit()) return NULL;
    return PyBool_FromLong(focused);
}

PyObject* UIDrawable::py_focus(const std::shared_ptr<UIDrawable>& self) {
    if (McRFPy_API::propagatePendingExit()) return NULL;   // #557
    std::shared_ptr<Scene> keep;
    PyScene* scene = sceneOf(*self, keep);
    if (!scene || !scene->inScene(*self)) {
        PyErr_SetString(PyExc_RuntimeError, "focus(): the drawable is not in a scene");
        return NULL;
    }
    if (!scene->focusable(*self)) {
        PyErr_SetString(PyExc_RuntimeError,
                        "focus(): the drawable is hidden (it or an ancestor has visible=False)");
        return NULL;
    }
    scene->setFocus(self);
    if (McRFPy_API::propagatePendingExit()) return NULL;
    Py_RETURN_NONE;
}

// #730: drawable.to_local(pos) / to_global(pos).
PyObject* UIDrawable_convert_impl(const std::shared_ptr<UIDrawable>& target, PyObject* pos, bool to_local) {
    if (!target) {
        PyErr_SetString(PyExc_RuntimeError, "drawable is not initialized");
        return nullptr;
    }
    mcrf::Vector2f p;
    if (!mcrf::to_vector2f(pos, p, "pos")) return nullptr;
    return PyVector(to_local ? target->globalToLocal(p) : target->localToGlobal(p)).pyObject();
}

PyObject* UIDrawable_focus_impl(const std::shared_ptr<UIDrawable>& target, bool focus) {
    return focus ? UIDrawable::py_focus(target) : UIDrawable::py_unfocus(target);
}

PyObject* UIDrawable::py_unfocus(const std::shared_ptr<UIDrawable>& self) {
    if (McRFPy_API::propagatePendingExit()) return NULL;   // #557
    std::shared_ptr<Scene> keep;
    PyScene* scene = sceneOf(*self, keep);
    if (scene && scene->focus.lock() == self) scene->setFocus(nullptr);
    if (McRFPy_API::propagatePendingExit()) return NULL;
    Py_RETURN_NONE;
}

// Animation shorthand helper - creates and starts an animation on a UIDrawable
// This is a free function (not a member) to avoid incomplete type issues in UIBase.h template
PyObject* UIDrawable_animate_impl(std::shared_ptr<UIDrawable> self, const char* type_name,
                                  PyObject* args, PyObject* kwds) {
    return mcrf::animate(self, type_name, args, kwds,
        [](Animation& a, const std::shared_ptr<UIDrawable>& t) { a.start(t); });
}

// ============================================================================
// #730: input interest and the Python side of input delivery
// ============================================================================

static const char* const kHandlerNames[UIDrawable::kHandlerCount] = {
    "on_click", "on_enter", "on_exit", "on_move", "on_cell_click", "on_cell_enter", "on_cell_exit",
    "on_scroll", "on_key", "on_text", "on_focus", "on_unfocus",
};

const char* UIDrawable::handlerName(int i) { return kHandlerNames[i]; }

bool UIDrawable::isHandlerName(const char* name) {
    if (!name) return false;
    for (const char* h : kHandlerNames)
        if (std::strcmp(name, h) == 0) return true;
    return false;
}

unsigned UIDrawable::pythonHandlers() const {
    if (!is_python_subclass) return 0;
    mcrf::PyRef obj{mcrf::live_wrapper(serial_number)};
    if (!obj) return 0;
    PyTypeObject* type = Py_TYPE(obj.get());

    // The type's version tag changes whenever it or any of its bases is modified (CPython's
    // PyType_Modified), which also covers a plain mixin class; 0 when none can be assigned, and
    // then nothing is cached. The epoch (metaclass hook) is the engine's own signal.
    const unsigned tag = PyUnstable_Type_AssignVersionTag(type) ? type->tp_version_tag : 0;
    if (handler_cache.type != type || handler_cache.epoch != handler_epoch ||
        tag == 0 || handler_cache.tag != tag) {
        // Where attribute lookup would find each name: the first class in the MRO that has
        // it. Only a Python class there gives a method; reaching an engine type first means
        // its property (a data descriptor) is what `obj.on_click` is.
        unsigned methods = 0, shadowable = 0;
        PyObject* mro = type->tp_mro;
        const Py_ssize_t n = mro ? PyTuple_GET_SIZE(mro) : 0;
        for (int i = 0; i < kHandlerCount; ++i) {
            for (Py_ssize_t k = 0; k < n; ++k) {
                PyTypeObject* t = (PyTypeObject*)PyTuple_GET_ITEM(mro, k);
                mcrf::PyRef dict{PyType_GetDict(t)};
                if (!dict) { PyErr_Clear(); continue; }
                PyObject* value = nullptr;
                const int found = PyDict_GetItemStringRef(dict.get(), kHandlerNames[i], &value);
                if (found < 0) { PyErr_Clear(); continue; }
                if (found == 0) continue;
                if (t->tp_flags & Py_TPFLAGS_HEAPTYPE) {
                    if (value != Py_None && (PyCallable_Check(value) || Py_TYPE(value)->tp_descr_get))
                        methods |= 1u << i;
                    if (!Py_TYPE(value)->tp_descr_set) shadowable |= 1u << i;
                }
                Py_DECREF(value);
                break;
            }
        }
        handler_cache = HandlerCache{type, handler_epoch, tag, methods, shadowable};
    }

    unsigned bits = handler_cache.methods;
    if (handler_cache.shadowable) {
        // `obj.on_click = f` over a class that defines on_click lands in the instance __dict__
        // and wins (#730 row 25). Read it every time: no Python runs, and nothing can go stale.
        mcrf::PyRef dict{PyObject_GenericGetDict(obj.get(), nullptr)};
        if (!dict) {
            PyErr_Clear();   // a type with no instance __dict__ (__slots__)
        } else {
            for (int i = 0; i < kHandlerCount; ++i) {
                if (!(handler_cache.shadowable & (1u << i))) continue;
                PyObject* value = nullptr;
                const int found = PyDict_GetItemStringRef(dict.get(), kHandlerNames[i], &value);
                if (found < 0) { PyErr_Clear(); continue; }
                if (found == 0) continue;
                if (value != Py_None && PyCallable_Check(value)) bits |= 1u << i;
                else bits &= ~(1u << i);
                Py_DECREF(value);
            }
        }
    }
    return bits;
}

unsigned UIDrawable::drawableInterest(unsigned methods) const {
    using mcrf::InputKind; using mcrf::inputBit;
    unsigned bits = 0;
    if (clickCallable() || (methods & H_ON_CLICK)) bits |= inputBit(InputKind::MouseButton);
    if (enterCallable() || (methods & H_ON_ENTER)) bits |= inputBit(InputKind::MouseEnter);
    if (exitCallable() || (methods & H_ON_EXIT)) bits |= inputBit(InputKind::MouseExit);
    if (moveCallable() || (methods & H_ON_MOVE)) bits |= inputBit(InputKind::MouseMove);
    if (scrollCallable() || (methods & H_ON_SCROLL)) bits |= inputBit(InputKind::Scroll);
    if (keyCallable() || (methods & H_ON_KEY)) bits |= inputBit(InputKind::Key);
    if (textCallable() || (methods & H_ON_TEXT)) bits |= inputBit(InputKind::Text);
    if (focusCallable() || (methods & H_ON_FOCUS)) bits |= inputBit(InputKind::FocusIn);
    if (unfocusCallable() || (methods & H_ON_UNFOCUS)) bits |= inputBit(InputKind::FocusOut);
    if (draggable_) bits |= inputBit(InputKind::MouseButton) | inputBit(InputKind::MouseMove);
    return bits;
}

unsigned UIDrawable::inputInterest() const {
    return drawableInterest(pythonHandlers());
}

// #730: the one return rule. `result` is a handler's return value (a new reference, or null
// when it raised). Truthy consumes; None, False and every other falsy value pass. A handler
// that raised, or whose result's truth value raised, is reported and fails the event.
mcrf::InputResult mcrf::input_result(PyObject* result, const char* what) {
    if (!result) {
        if (what) mcrf::print_callback_error(what);
        else mcrf::print_callback_exception();
        return InputResult::Failed;
    }
    const int truth = PyObject_IsTrue(result);
    Py_DECREF(result);
    if (truth < 0) {
        if (what) mcrf::print_callback_error(what);
        else mcrf::print_callback_exception();
        return InputResult::Failed;
    }
    return truth ? InputResult::Consumed : InputResult::Pass;
}

mcrf::InputResult UIDrawable::callPythonMethod(const char* name, PyObject* args, const char* what) {
    mcrf::PyRef obj{mcrf::live_wrapper(serial_number)};
    if (!obj) return mcrf::InputResult::Pass;
    mcrf::PyRef method{PyObject_GetAttrString(obj.get(), name)};
    if (!method || method.get() == Py_None || !PyCallable_Check(method.get())) {
        PyErr_Clear();
        return mcrf::InputResult::Pass;
    }
    return mcrf::input_result(PyObject_Call(method.get(), args, nullptr), what);
}

mcrf::InputResult UIDrawable::onInput(const mcrf::InputEvent& ev) {
    // Motion of a drag moves first, so on_move sees (and may correct) the new position.
    if (dragging_ && ev.kind == mcrf::InputKind::MouseMove) {
        dragInput(ev, mcrf::InputResult::Pass);
        return pythonInput(ev);
    }
    const mcrf::InputResult r = pythonInput(ev);
    if (!draggable_ && !dragging_) return r;
    return dragInput(ev, r);
}

void UIDrawable::setDraggable(bool on) {
    draggable_ = on;
    if (!on) dragging_ = false;   // the capture, if any, ends with its release as usual
}

mcrf::InputResult UIDrawable::dragInput(const mcrf::InputEvent& ev, mcrf::InputResult python) {
    using mcrf::InputKind; using mcrf::InputResult;
    if (ev.kind == InputKind::MouseButton && ev.button == mcrf::MouseButton::Left) {
        if (ev.state == mcrf::KeyState::Pressed) {
            // Only a press nobody consumed (nor failed on), on a drawable we can locate.
            if (python != InputResult::Pass || !draggable_ || !ev.located || McRFPy_API::exitPending())
                return python;
            dragging_ = true;
            drag_grab_ = ev.local;
            return InputResult::Consumed;   // consumed: the router gives us the capture
        }
        if (ev.state == mcrf::KeyState::Released && dragging_) {
            dragging_ = false;
            return python == InputResult::Pass ? InputResult::Consumed : python;
        }
        return python;
    }
    if (ev.kind == InputKind::MouseMove && dragging_ && ev.located) {
        // The grabbed point goes under the pointer: both in the parent's space, so the parent's
        // own transform (a moved or nested parent) and this drawable's rotation are honoured.
        const mcrf::Vector2f delta = localToParentPoint(ev.local) - localToParentPoint(drag_grab_);
        if (delta.x != 0.f || delta.y != 0.f) {
            assignPosition(position + delta);   // #426: the `pos` setter's path (marks dirty)
            if (auto* game = McRFPy_API::game) {
                auto& overlay = game->overlay(ev.window);
                if (overlay.contains(*this)) overlay.markHoverDirty();
            }
        }
    }
    return python;
}

void UIDrawable::sortByZIndex(std::vector<std::shared_ptr<UIDrawable>>& kids, bool& need_sort) {
    if (!need_sort) return;
    std::stable_sort(kids.begin(), kids.end(),
        [](const std::shared_ptr<UIDrawable>& a, const std::shared_ptr<UIDrawable>& b) {
            return a->z_index < b->z_index;
        });
    need_sort = false;
}

// (pos: Vector, button: MouseButton, action: InputState) for a button event,
// at the event's game position. New reference, or null with the error printed (an engine-side
// failure: user code cannot cause it).
PyObject* mcrf::click_args(const mcrf::InputEvent& ev, mcrf::Vector2f pos) {
    mcrf::PyRef vec{PyObject_CallFunction((PyObject*)&mcrfpydef::PyVectorType, "ff", pos.x, pos.y)};
    mcrf::PyRef button{vec ? PyMouseButton::member_for(ev) : nullptr};
    mcrf::PyRef state{button ? PyInputState::get_enum_member(
        ev.state == KeyState::Released ? 1 : 0) : nullptr};
    PyObject* args = state ? PyTuple_Pack(3, vec.get(), button.get(), state.get()) : nullptr;
    if (!args) PyErr_Print();
    return args;
}

// (key: Key, action: InputState) for a key event. The Key member is the one scene.on_key has
// always received: the event's code through its legacy name (a code without one is
// Key.UNKNOWN). New reference, or null with the error printed (engine-side, like click_args).
PyObject* mcrf::key_args(const mcrf::InputEvent& ev) {
    const mcrf::Key code = PyKey::from_legacy_string(ActionCode::key_str(ev.key).c_str());
    mcrf::PyRef key{PyKey::get_enum_member(static_cast<int>(code))};
    const int state = ev.state == KeyState::Released ? 1 : ev.state == KeyState::Repeated ? 2 : 0;
    mcrf::PyRef action{key ? PyInputState::get_enum_member(state) : nullptr};
    PyObject* args = action ? PyTuple_Pack(2, key.get(), action.get()) : nullptr;
    if (!args) PyErr_Print();
    return args;
}

// (text: str) for a text event: the one code point it carries (GameEngine::dispatchText has
// filtered it to a printable Unicode scalar). New reference, or null with the error printed.
PyObject* mcrf::text_args(const mcrf::InputEvent& ev) {
    mcrf::PyRef text{PyUnicode_FromOrdinal(static_cast<int>(ev.codepoint))};
    PyObject* args = text ? PyTuple_Pack(1, text.get()) : nullptr;
    if (!args) PyErr_Print();
    return args;
}

mcrf::InputResult UIDrawable::pythonInput(const mcrf::InputEvent& ev) {
    using mcrf::InputKind; using mcrf::InputResult;
    switch (ev.kind) {
        case InputKind::Scroll: {
            // #730: on_scroll(pos: Vector, delta: Vector), delta in notches (+y up, +x right)
            PyCallable* c = scrollCallable();
            if (!c && !(pythonHandlers() & H_ON_SCROLL)) return InputResult::Pass;
            mcrf::PyRef pos{PyObject_CallFunction((PyObject*)&mcrfpydef::PyVectorType, "ff",
                                                  ev.pos.x, ev.pos.y)};
            mcrf::PyRef delta{pos ? PyObject_CallFunction((PyObject*)&mcrfpydef::PyVectorType, "ff",
                                                          ev.scroll.x, ev.scroll.y) : nullptr};
            mcrf::PyRef args{delta ? PyTuple_Pack(2, pos.get(), delta.get()) : nullptr};
            if (!args) { PyErr_Print(); return InputResult::Pass; }   // building the arguments: engine error
            if (c) return mcrf::input_result(PyObject_Call(c->borrow(), args.get(), nullptr), "Scroll");
            return callPythonMethod("on_scroll", args.get(), "Scroll method");
        }
        case InputKind::MouseButton: {
            PyClickCallable* c = clickCallable();
            if (!c && !(pythonHandlers() & H_ON_CLICK)) return InputResult::Pass;
            mcrf::PyRef args{mcrf::click_args(ev, ev.pos)};
            if (!args) return InputResult::Pass;   // reported: an engine error, not the handler's
            if (c) return mcrf::input_result(PyObject_Call(c->borrow(), args.get(), nullptr), "Click");
            return callPythonMethod("on_click", args.get());
        }
        case InputKind::MouseEnter:
        case InputKind::MouseExit:
        case InputKind::MouseMove: {
            // Not consumable: the return value is not read (#730 3.2).
            const bool enter = ev.kind == InputKind::MouseEnter, exit = ev.kind == InputKind::MouseExit;
            PyHoverCallable* c = enter ? enterCallable() : exit ? exitCallable() : moveCallable();
            if (c) {
                c->call(ev.pos);
                return InputResult::Pass;
            }
            const Handler h = enter ? H_ON_ENTER : exit ? H_ON_EXIT : H_ON_MOVE;
            if (!(pythonHandlers() & h)) return InputResult::Pass;
            // #230: hover callbacks take only (pos)
            mcrf::PyRef pos{PyObject_CallFunction((PyObject*)&mcrfpydef::PyVectorType, "ff",
                                                  ev.pos.x, ev.pos.y)};
            if (!pos) { PyErr_Print(); return InputResult::Pass; }   // building the argument: engine error
            mcrf::PyRef args{PyTuple_Pack(1, pos.get())};
            if (!args) { PyErr_Print(); return InputResult::Pass; }
            callPythonMethod(enter ? "on_enter" : exit ? "on_exit" : "on_move", args.get());
            return InputResult::Pass;
        }
        case InputKind::Key:
        case InputKind::Text: {
            // #730 (plan 5): the focus chain. on_key(key, action) / on_text(text); truthy consumes.
            const bool key = ev.kind == InputKind::Key;
            PyCallable* c = key ? keyCallable() : textCallable();
            if (!c && !(pythonHandlers() & (key ? H_ON_KEY : H_ON_TEXT))) return InputResult::Pass;
            mcrf::PyRef args{key ? mcrf::key_args(ev) : mcrf::text_args(ev)};
            if (!args) return InputResult::Pass;   // reported: an engine error, not the handler's
            const char* what = key ? "Key" : "Text";
            if (c) return mcrf::input_result(PyObject_Call(c->borrow(), args.get(), nullptr), what);
            return callPythonMethod(key ? "on_key" : "on_text", args.get(), what);
        }
        case InputKind::FocusIn:
        case InputKind::FocusOut: {
            // #730: on_focus() / on_unfocus(). Not consumable: the return value is not read, but
            // a raise is reported (and, inside a frame, ends it: #557/#569).
            const bool in = ev.kind == InputKind::FocusIn;
            PyCallable* c = in ? focusCallable() : unfocusCallable();
            if (!c && !(pythonHandlers() & (in ? H_ON_FOCUS : H_ON_UNFOCUS))) return InputResult::Pass;
            mcrf::PyRef args{PyTuple_New(0)};
            if (!args) { PyErr_Print(); return InputResult::Pass; }
            if (c) mcrf::input_result(PyObject_Call(c->borrow(), args.get(), nullptr), "Focus");
            else callPythonMethod(in ? "on_focus" : "on_unfocus", args.get(), "Focus");
            return InputResult::Pass;
        }
        default:
            return InputResult::Pass;
    }
}

// ============================================================================
// Alignment System Implementation
// ============================================================================

void UIDrawable::applyAlignment() {
    if (align_type == AlignmentType::NONE) return;

    float pw, ph;  // Parent width/height
    auto p = parent.lock();

    if (p) {
        // Parent is another UIDrawable (Frame, Grid, etc.)
        mcrf::FloatRect parent_bounds = p->layoutBounds();
        pw = parent_bounds.width;
        ph = parent_bounds.height;
    } else if (!parent_scene.expired()) {
        // Parent is a Scene - use window's game resolution
        GameEngine* game = McRFPy_API::game;
        if (!game) return;
        mcrf::Vector2u resolution = game->getGameResolution();
        pw = static_cast<float>(resolution.x);
        ph = static_cast<float>(resolution.y);
    } else {
        return;  // No parent at all = can't align
    }

    mcrf::FloatRect self_bounds = layoutBounds();
    float cw = self_bounds.width, ch = self_bounds.height;

    // Use specific margins if set (>= 0), otherwise inherit from general margin
    // -1.0 means "inherit", any value >= 0 is an explicit override
    float mx = (align_horiz_margin >= 0.0f) ? align_horiz_margin : align_margin;
    float my = (align_vert_margin >= 0.0f) ? align_vert_margin : align_margin;

    float x = 0, y = 0;
    switch (align_type) {
        case AlignmentType::TOP_LEFT:
            x = mx;
            y = my;
            break;
        case AlignmentType::TOP_CENTER:
            x = (pw - cw) / 2.0f;
            y = my;
            break;
        case AlignmentType::TOP_RIGHT:
            x = pw - cw - mx;
            y = my;
            break;
        case AlignmentType::CENTER_LEFT:
            x = mx;
            y = (ph - ch) / 2.0f;
            break;
        case AlignmentType::CENTER:
            x = (pw - cw) / 2.0f;
            y = (ph - ch) / 2.0f;
            break;
        case AlignmentType::CENTER_RIGHT:
            x = pw - cw - mx;
            y = (ph - ch) / 2.0f;
            break;
        case AlignmentType::BOTTOM_LEFT:
            x = mx;
            y = ph - ch - my;
            break;
        case AlignmentType::BOTTOM_CENTER:
            x = (pw - cw) / 2.0f;
            y = ph - ch - my;
            break;
        case AlignmentType::BOTTOM_RIGHT:
            x = pw - cw - mx;
            y = ph - ch - my;
            break;
        default:
            return;
    }

    // For most drawables, position IS the bounding box top-left corner
    // But for Circle and Arc, position is the center, and for Line the midpoint
    // (#426), so we need to adjust
    float offset_x = 0.0f;
    float offset_y = 0.0f;

    auto dtype = derived_type();
    if (dtype == PyObjectsEnum::UICIRCLE || dtype == PyObjectsEnum::UIARC ||
        dtype == PyObjectsEnum::UILINE) {
        // offset = position - bounds.topLeft
        offset_x = position.x - self_bounds.left;
        offset_y = position.y - self_bounds.top;
    }

    assignPosition(mcrf::Vector2f(x + offset_x, y + offset_y));
}

void UIDrawable::setAlignment(AlignmentType align) {
    align_type = align;
    if (align != AlignmentType::NONE) {
        applyAlignment();
    }
}

void UIDrawable::realign() {
    // Reapply alignment - useful for responsive layouts
    if (align_type != AlignmentType::NONE) {
        applyAlignment();
    }
}

PyObject* UIDrawable::py_realign(PyObject* self, PyObject* args) {
    PyObjectsEnum objtype = PyObjectsEnum::UIFRAME;  // Default, will be set by type check

    // Determine the type from the Python object
    if (PyObject_TypeCheck(self, &mcrfpydef::PyUIFrameType)) objtype = PyObjectsEnum::UIFRAME;
    else if (PyObject_TypeCheck(self, &mcrfpydef::PyUICaptionType)) objtype = PyObjectsEnum::UICAPTION;
    else if (PyObject_TypeCheck(self, &mcrfpydef::PyUISpriteType)) objtype = PyObjectsEnum::UISPRITE;
    else if (PyObject_TypeCheck(self, &mcrfpydef::PyUIGridViewType)) objtype = PyObjectsEnum::UIGRIDVIEW;
    else if (PyObject_TypeCheck(self, &mcrfpydef::PyUILineType)) objtype = PyObjectsEnum::UILINE;
    else if (PyObject_TypeCheck(self, &mcrfpydef::PyUICircleType)) objtype = PyObjectsEnum::UICIRCLE;
    else if (PyObject_TypeCheck(self, &mcrfpydef::PyUIArcType)) objtype = PyObjectsEnum::UIARC;
    else if (PyObject_TypeCheck(self, &mcrfpydef::PyUIParticleEmitterType)) objtype = PyObjectsEnum::UIPARTICLEEMITTER;
    else if (PyObject_TypeCheck(self, &mcrfpydef::PyUITextAreaType)) objtype = PyObjectsEnum::UITEXTAREA;
    else if (PyObject_TypeCheck(self, &mcrfpydef::PyUITextInputType)) objtype = PyObjectsEnum::UITEXTINPUT;
    else if (PyObject_TypeCheck(self, &mcrfpydef::PyUIButtonType)) objtype = PyObjectsEnum::UIBUTTON;
    else if (PyObject_TypeCheck(self, &mcrfpydef::PyUIPanelType)) objtype = PyObjectsEnum::UIPANEL;
    else if (PyObject_TypeCheck(self, &mcrfpydef::PyUITreeViewType)) objtype = PyObjectsEnum::UITREEVIEW;

    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return NULL;

    drawable->realign();
    Py_RETURN_NONE;
}

bool UIDrawable::validateMargins(AlignmentType align, float margin, float horiz_margin, float vert_margin, bool set_error) {
    // Calculate effective margins (-1 means inherit from general margin)
    float eff_horiz = (horiz_margin >= 0.0f) ? horiz_margin : margin;
    float eff_vert = (vert_margin >= 0.0f) ? vert_margin : margin;

    // CENTER alignment doesn't support any margins
    if (align == AlignmentType::CENTER) {
        if (margin != 0.0f || eff_horiz != 0.0f || eff_vert != 0.0f) {
            if (set_error) {
                PyErr_SetString(PyExc_ValueError,
                    "CENTER alignment does not support margins");
            }
            return false;
        }
    }

    // Horizontally centered alignments don't support horiz_margin override
    // (margin is applied vertically only)
    if (align == AlignmentType::TOP_CENTER || align == AlignmentType::BOTTOM_CENTER) {
        // If horiz_margin is explicitly set (not -1), it must be 0 or error
        if (horiz_margin >= 0.0f && horiz_margin != 0.0f) {
            if (set_error) {
                PyErr_SetString(PyExc_ValueError,
                    "TOP_CENTER and BOTTOM_CENTER alignments do not support horiz_margin");
            }
            return false;
        }
    }

    // Vertically centered alignments don't support vert_margin override
    // (margin is applied horizontally only)
    if (align == AlignmentType::CENTER_LEFT || align == AlignmentType::CENTER_RIGHT) {
        // If vert_margin is explicitly set (not -1), it must be 0 or error
        if (vert_margin >= 0.0f && vert_margin != 0.0f) {
            if (set_error) {
                PyErr_SetString(PyExc_ValueError,
                    "CENTER_LEFT and CENTER_RIGHT alignments do not support vert_margin");
            }
            return false;
        }
    }

    return true;
}

// Python API: get align property
PyObject* UIDrawable::get_align(PyObject* self, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return NULL;

    if (drawable->align_type == AlignmentType::NONE) {
        Py_RETURN_NONE;
    }

    // Return Alignment enum member
    if (!PyAlignment::alignment_enum_class) {
        PyErr_SetString(PyExc_RuntimeError, "Alignment enum not initialized");
        return NULL;
    }

    PyObject* value = PyLong_FromLong(static_cast<int>(drawable->align_type));
    if (!value) return NULL;

    PyObject* result = PyObject_CallFunctionObjArgs(PyAlignment::alignment_enum_class, value, NULL);
    Py_DECREF(value);
    return result;
}

// Python API: set align property
int UIDrawable::set_align(PyObject* self, PyObject* value, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return -1;

    if (value == Py_None) {
        drawable->align_type = AlignmentType::NONE;
        return 0;
    }

    AlignmentType align;
    if (!PyAlignment::from_arg(value, &align)) {
        return -1;
    }

    // Validate margins for new alignment
    if (!validateMargins(align, drawable->align_margin, drawable->align_horiz_margin, drawable->align_vert_margin)) {
        return -1;
    }

    drawable->setAlignment(align);
    return 0;
}

// Python API: get margin property
PyObject* UIDrawable::get_margin(PyObject* self, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return NULL;

    return PyFloat_FromDouble(drawable->align_margin);
}

// Python API: set margin property
int UIDrawable::set_margin(PyObject* self, PyObject* value, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return -1;

    float margin = 0.0f;
    if (!mcrf::to_float(value, margin, "margin")) return -1;

    // Validate margins for current alignment
    if (drawable->align_type != AlignmentType::NONE) {
        if (!validateMargins(drawable->align_type, margin, drawable->align_horiz_margin, drawable->align_vert_margin)) {
            return -1;
        }
    }

    drawable->align_margin = margin;
    if (drawable->align_type != AlignmentType::NONE) {
        drawable->applyAlignment();
    }
    return 0;
}

// Python API: get horiz_margin property
PyObject* UIDrawable::get_horiz_margin(PyObject* self, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return NULL;

    return PyFloat_FromDouble(drawable->align_horiz_margin);
}

// Python API: set horiz_margin property
int UIDrawable::set_horiz_margin(PyObject* self, PyObject* value, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return -1;

    float horiz_margin = 0.0f;
    if (!mcrf::to_float(value, horiz_margin, "horiz_margin")) return -1;

    // Validate margins for current alignment
    if (drawable->align_type != AlignmentType::NONE) {
        if (!validateMargins(drawable->align_type, drawable->align_margin, horiz_margin, drawable->align_vert_margin)) {
            return -1;
        }
    }

    drawable->align_horiz_margin = horiz_margin;
    if (drawable->align_type != AlignmentType::NONE) {
        drawable->applyAlignment();
    }
    return 0;
}

// Python API: get vert_margin property
PyObject* UIDrawable::get_vert_margin(PyObject* self, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return NULL;

    return PyFloat_FromDouble(drawable->align_vert_margin);
}

// Python API: set vert_margin property
int UIDrawable::set_vert_margin(PyObject* self, PyObject* value, void* closure) {
    PyObjectsEnum objtype = static_cast<PyObjectsEnum>(reinterpret_cast<intptr_t>(closure));
    UIDrawable* drawable = extractDrawable(self, objtype);
    if (!drawable) return -1;

    float vert_margin = 0.0f;
    if (!mcrf::to_float(value, vert_margin, "vert_margin")) return -1;

    // Validate margins for current alignment
    if (drawable->align_type != AlignmentType::NONE) {
        if (!validateMargins(drawable->align_type, drawable->align_margin, drawable->align_horiz_margin, vert_margin)) {
            return -1;
        }
    }

    drawable->align_vert_margin = vert_margin;
    if (drawable->align_type != AlignmentType::NONE) {
        drawable->applyAlignment();
    }
    return 0;
}
