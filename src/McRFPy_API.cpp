#include "Display.h"
#include "McRFPy_API.h"
#include "3d/VoxelGrid.h"  // #619 VoxelUploadStats
#include "PyPositionHelper.h"
#include "PyWrap.h"
#include "EngineRandom.h"
#include <climits>
#include <cstdlib>
#ifndef _WIN32
#include <unistd.h>
#endif
#include <fstream>
#include <cmath>

// Embedded-interpreter version strings, derived from the CPython headers we
// compile against (patchlevel.h) so bumping the interpreter needs no edits here.
#define MCRF_STR2(x) #x
#define MCRF_STR(x) MCRF_STR2(x)
#define MCRF_WSTR2(x) L ## #x
#define MCRF_WSTR(x) MCRF_WSTR2(x)
#define MCRF_PY_VER MCRF_STR(PY_MAJOR_VERSION) "." MCRF_STR(PY_MINOR_VERSION)
#define MCRF_PY_VER_W MCRF_WSTR(PY_MAJOR_VERSION) L"." MCRF_WSTR(PY_MINOR_VERSION)
#define MCRF_PY_HOME_W L"/lib/python" MCRF_PY_VER_W
#ifdef Py_GIL_DISABLED
#define MCRF_PY_STDLIB_DIRNAME "python" MCRF_PY_VER "t"   // venv layout: lib/python3.Xt/
#else
#define MCRF_PY_STDLIB_DIRNAME "python" MCRF_PY_VER
#endif
// Extension modules (relative to the exe): CPython's own layout per platform.
// Windows .pyd files come from python.org's embeddable package (__lib_windows).
#ifdef _WIN32
#define MCRF_PY_EXT_DIR_W L"/lib/Python/DLLs"
#else
// lib.linux-<machine>-3.X: CPython's sysconfig platform, as tools/build_python.sh stages it.
#if defined(__x86_64__)
#define MCRF_PY_MACHINE_W L"x86_64"
#elif defined(__aarch64__)
#define MCRF_PY_MACHINE_W L"aarch64"
#elif !defined(__EMSCRIPTEN__)
#error "unsupported Linux architecture: add its CPython machine name (uname -m) here"
#endif
#ifdef MCRF_PY_MACHINE_W
#define MCRF_PY_EXT_DIR_W L"/lib/Python/lib.linux-" MCRF_PY_MACHINE_W L"-" MCRF_PY_VER_W
#endif
#endif

#include "UIDrawable.h"
#include "McRFPy_Automation.h"
#include "PyClipboard.h"  // #592
#include "Theme.h"  // #730
#include "devtools/PyExec.h"  // #730: the console never ends the run
// Note: McRFPy_Libtcod.h removed in #215 - functionality moved to mcrfpy.bresenham()
#include "McRFPy_Doc.h"
#include "platform.h"
#include "PyAnimation.h"
#include "PyAnimationSequence.h"  // #797
#include "PyDrawable.h"
#include "PyTimer.h"
#include "PyWindow.h"
#include "PyCapabilities.h"   // #732 S1
#include "PyTray.h"     // #732 S4a
#include "PySceneObject.h"
#include "PyFOV.h"
#include "PyTransition.h"
#include "PyEasing.h"
#include "PyAlignment.h"
#include "PyKey.h"
#include "PyMouseButton.h"
#include "PyInputState.h"
#include "PyPerspective.h"
#include "PyHeuristic.h"
#include "PyBehavior.h"
#include "PyTrigger.h"
#include "PyTextBaseline.h"  // #478
#include "UIGridView.h"
#include "PySound.h"
#include "PySoundBuffer.h"
#include "PyMusic.h"
#include "Audio.h"
#include "PyKeyboard.h"
#include "PyEngineConfig.h"
#include "PyMouse.h"
#include "UIGridPathfinding.h"  // AStarPath and DijkstraMap types
#include "PyHeightMap.h"  // Procedural generation heightmap (#193)
#include "PyDiscreteMap.h"  // Procedural generation discrete map (#193)
#include "PyBSP.h"  // Procedural generation BSP (#202-206)
#include "PyNoiseSource.h"  // Procedural generation noise (#207-208)
#include "PyLock.h"  // Thread synchronization (#219)
#include "PyVector.h"  // For bresenham Vector support (#215)
#include "PyShader.h"  // Shader support (#106)
#include "PyUniformBinding.h"  // Shader uniform bindings (#106)
#include "PyUniformCollection.h"  // Shader uniform collection (#106)
#include "3d/Viewport3D.h"  // 3D rendering viewport
#include "3d/Entity3D.h"    // 3D game entities
#include "3d/EntityCollection3D.h"  // Entity3D collection
#include "3d/Model3D.h"     // 3D model resource
#include "3d/Billboard.h"   // Billboard sprites
#include "3d/PyVoxelGrid.h" // Voxel grid for 3D structures (Milestone 9)
#include "3d/PyMeshLayer.h" // MeshLayer + MeshInstance (#645, #620)
#include "tiled/PyTileSetFile.h"  // Tiled tileset loading
#include "tiled/PyTileMapFile.h"  // Tiled tilemap loading
#include "tiled/PyWangSet.h"      // Wang auto-tile sets
#include "ldtk/PyLdtkProject.h"   // LDtk project loading
#include "ldtk/PyAutoRuleSet.h"   // LDtk auto-rule sets
#include "PyVisibilityMask.h"     // GridData.observe() result mask (fog-of-war/AI perception)
#include "McRogueFaceVersion.h"
#include "GameEngine.h"
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif
#include <sys/stat.h>  // mkdir
#include <unordered_set>  // #359 - dedupe shared GridData during find/findAll walk
#include "BenchmarkLogger.h"
#include "UI.h"
#include "UICollection.h"  // #430: UICollection::pyobject_for (Scene.children)
#include "UILine.h"
#include "UICircle.h"
#include "UIParticleEmitter.h"
#include "UIArc.h"
#include "widgets/UITextArea.h"
#include "widgets/UIButton.h"
#include "widgets/UIPanel.h"
#include "widgets/UITreeView.h"
#include "widgets/UIScrollView.h"
#include "widgets/TreeNode.h"
#include "testhooks/TestHooks.h"
#include "TerminalLayer.h"
#include "GridLayers.h"
#include "Resources.h"
#include "PyScene.h"
#include "PythonObjectCache.h"
#include <filesystem>
#include <fstream>
#include <cstring>
#include <libtcod.h>

std::shared_ptr<PyFont> McRFPy_API::default_font;
std::shared_ptr<PyTexture> McRFPy_API::default_texture;
PyObject* McRFPy_API::mcrf_module;
PyObject* McRFPy_API::texture_warning = nullptr;
PyObject* McRFPy_API::render_warning = nullptr;

// Exception handling state
std::atomic<bool> McRFPy_API::exception_occurred{false};
std::atomic<int> McRFPy_API::exit_code{0};

// ============================================================================
// #184: Metaclass for UI types - tracks callback generation for cache invalidation
// ============================================================================

// tp_setattro for the metaclass - intercepts class attribute assignments.
// #730: assigning or deleting a handler name (UIDrawable::isHandlerName), or __bases__, on ANY
// drawable class redoes every drawable's cached class lookup (UIDrawable::pythonHandlers), so a
// base class gaining a handler reaches the instances of its subclasses.
static int McRFPyMetaclass_setattro(PyObject* type, PyObject* name, PyObject* value) {
    // First, do the normal attribute set on the class
    int result = PyType_Type.tp_setattro(type, name, value);
    if (result < 0) return result;

    const char* attr_name = PyUnicode_Check(name) ? PyUnicode_AsUTF8(name) : nullptr;
    if (!attr_name) {
        PyErr_Clear();
        UIDrawable::handlerClassesChanged();   // not a plain name: assume the worst
    } else if (UIDrawable::isHandlerName(attr_name) || std::strcmp(attr_name, "__bases__") == 0) {
        UIDrawable::handlerClassesChanged();
    }
    return 0;
}

// The metaclass type object - initialized in api_init() because
// designated initializers in C++ require declaration order
static PyTypeObject McRFPyMetaclassType = {PyVarObject_HEAD_INIT(&PyType_Type, 0)};
static bool McRFPyMetaclass_initialized = false;

// ============================================================================

#ifdef __EMSCRIPTEN__
extern "C" void sync_storage();
#endif

// Flush persistent storage (IDBFS on WASM, no-op on desktop)
static PyObject* mcrfpy_sync_storage(PyObject* self, PyObject* args)
{
#ifdef __EMSCRIPTEN__
    sync_storage();
#endif
    // On desktop, writes go directly to disk -- nothing to sync
    Py_RETURN_NONE;
}

// #151/#356: the module's dynamic attributes, as real descriptors on the module type.
//
// These were originally a PEP-562 `__getattr__` plus a string-matching `tp_setattro`.
// That worked for getattr/setattr but left them invisible to `dir(mcrfpy)`, and every
// doc/stub/manifest generator discovers module symbols via dir() -- so the single most
// common idiom in the engine (`mcrfpy.current_scene = ...`) appeared in no generated
// documentation at all. Descriptors are introspectable and carry their own docstrings.

// #731 B6: mcrfpy.current_scene is mcrfpy.window.scene, through the same getter and setter.
static PyObject* mcrfpy_get_current_scene(PyObject* self, void* closure)
{
    mcrf::PyRef window(PyWindow::instance());
    if (!window) return NULL;
    return PyWindow::get_scene((PyWindowObject*)window.get(), nullptr);
}

static int mcrfpy_set_current_scene(PyObject* self, PyObject* value, void* closure)
{
    if (!value) {
        PyErr_SetString(PyExc_AttributeError, "cannot delete 'current_scene'");
        return -1;
    }
    mcrf::PyRef window(PyWindow::instance());
    if (!window) return -1;
    return PyWindow::set_scene((PyWindowObject*)window.get(), value, nullptr);
}

static PyObject* mcrfpy_get_scenes(PyObject* self, void* closure)
{
    return McRFPy_API::api_get_scenes();
}

static PyObject* mcrfpy_get_timers(PyObject* self, void* closure)
{
    return McRFPy_API::api_get_timers();
}

static PyObject* mcrfpy_get_animations(PyObject* self, void* closure)
{
    return McRFPy_API::api_get_animations();
}

static PyObject* mcrfpy_get_animation_sequences(PyObject* self, void* closure)
{
    return PyAnimationSequence::running_sequences();   // #797
}

static PyObject* mcrfpy_get_default_fov(PyObject* self, void* closure)
{
    return PyFOV::to_python(PyFOV::default_fov);
}

static int mcrfpy_set_default_fov(PyObject* self, PyObject* value, void* closure)
{
    if (!value) {
        PyErr_SetString(PyExc_AttributeError, "cannot delete 'default_fov'");
        return -1;
    }
    if (value == Py_None) {
        PyErr_SetString(PyExc_TypeError, "default_fov must be an mcrfpy.FOV member, not None");
        return -1;
    }
    TCOD_fov_algorithm_t algo;
    if (!PyFOV::from_arg(value, &algo, nullptr)) {
        return -1;
    }
    PyFOV::default_fov = algo;
    return 0;
}

static PyObject* mcrfpy_get_default_transition(PyObject* self, void* closure)
{
    return PyTransition::to_python(PyTransition::default_transition);
}

static int mcrfpy_set_default_transition(PyObject* self, PyObject* value, void* closure)
{
    if (!value) {
        PyErr_SetString(PyExc_AttributeError, "cannot delete 'default_transition'");
        return -1;
    }
    TransitionType trans;
    if (!PyTransition::from_arg(value, &trans, nullptr)) {
        return -1;
    }
    PyTransition::default_transition = trans;
    return 0;
}

static PyObject* mcrfpy_get_default_transition_duration(PyObject* self, void* closure)
{
    return PyFloat_FromDouble(PyTransition::default_duration);
}

static int mcrfpy_set_default_transition_duration(PyObject* self, PyObject* value, void* closure)
{
    if (!value) {
        PyErr_SetString(PyExc_AttributeError, "cannot delete 'default_transition_duration'");
        return -1;
    }
    float duration_f;
    if (!mcrf::to_float(value, duration_f, "default_transition_duration")) return -1;  // nan/inf: ValueError (#540)
    const double duration = duration_f;
    if (duration < 0.0) {
        PyErr_SetString(PyExc_ValueError, "default_transition_duration must be non-negative");
        return -1;
    }
    PyTransition::default_duration = static_cast<float>(duration);
    return 0;
}

// #478: what a Caption made without baseline= copies at construction.
static PyObject* mcrfpy_get_default_text_baseline(PyObject* self, void* closure)
{
    return PyTextBaseline::to_python(PyTextBaseline::default_baseline);
}

static int mcrfpy_set_default_text_baseline(PyObject* self, PyObject* value, void* closure)
{
    if (!value) {
        PyErr_SetString(PyExc_AttributeError, "cannot delete 'default_text_baseline'");
        return -1;
    }
    TextBaseline baseline;
    if (!PyTextBaseline::from_arg(value, &baseline)) return -1;
    PyTextBaseline::default_baseline = baseline;
    return 0;
}

static PyObject* mcrfpy_get_save_dir(PyObject* self, void* closure)
{
#ifdef __EMSCRIPTEN__
    return PyUnicode_FromString("/save");
#else
    return PyUnicode_FromString("save");
#endif
}

// #451: the default texture is a GL resource, so it is created by its first use, not at
// import: a process that never draws a sprite never needs a display for it.
static PyObject* mcrfpy_get_default_font(PyObject* self, void* closure)
{
    auto font = McRFPy_API::defaultFontOrRaise();
    return font ? font->pyObject() : nullptr;
}

static int mcrfpy_set_default_font(PyObject* self, PyObject* value, void* closure)
{
    if (!value || !PyObject_TypeCheck(value, &mcrfpydef::PyFontType)) {
        PyErr_SetString(PyExc_TypeError, "default_font must be a Font");
        return -1;
    }
    McRFPy_API::default_font = ((PyFontObject*)value)->data;
    return 0;
}

static PyObject* mcrfpy_get_default_texture(PyObject* self, void* closure)
{
    auto texture = McRFPy_API::defaultTexture();
    if (!texture) return NULL;
    return texture->pyObject();
}

static int mcrfpy_set_default_texture(PyObject* self, PyObject* value, void* closure)
{
    if (!value || !PyObject_TypeCheck(value, &mcrfpydef::PyTextureType)) {
        PyErr_SetString(PyExc_TypeError, "default_texture must be a Texture");
        return -1;
    }
    McRFPy_API::default_texture = ((PyTextureObject*)value)->data;
    return 0;
}

static PyObject* mcrfpy_get_trays(PyObject*, void*) { return PyTray::open_trays(); }   // #732 S4a

static PyGetSetDef mcrfpy_module_getset[] = {
    {"current_scene", mcrfpy_get_current_scene, mcrfpy_set_current_scene,
     MCRF_PROPERTY(current_scene,
         "The active scene (Scene | None): exactly mcrfpy.window.scene, the main window's. "
         "Assign a Scene object, or a scene name as a string, to switch scenes."
     ), NULL},
    {"scenes", mcrfpy_get_scenes, NULL,
     MCRF_PROPERTY(scenes,
         "Tuple of all registered Scene objects (tuple, read-only)."
     ), NULL},
    {"trays", mcrfpy_get_trays, NULL,
     MCRF_PROPERTY(trays,
         "Tuple of the open Tray objects, oldest first (tuple, read-only)."
     ), NULL},
    {"timers", mcrfpy_get_timers, NULL,
     MCRF_PROPERTY(timers,
         "Tuple of all active Timer objects (tuple, read-only)."
     ), NULL},
    {"animations", mcrfpy_get_animations, NULL,
     MCRF_PROPERTY(animations,
         "Tuple of all currently running Animation objects (tuple, read-only)."
     ), NULL},
    {"animation_sequences", mcrfpy_get_animation_sequences, NULL,
     MCRF_PROPERTY(animation_sequences,
         "Tuple of the running AnimationChain and AnimationGroup objects, outermost ones only, "
         "oldest first (tuple, read-only)."
     ), NULL},
    {"default_fov", mcrfpy_get_default_fov, mcrfpy_set_default_fov,
     MCRF_PROPERTY(default_fov,
         "FOV algorithm (FOV) a new Grid or GridData starts with. Built-in default "
         "FOV.BASIC. A grid copies it at construction, so changing it does not affect "
         "existing grids; set grid.fov to change one."
     ), NULL},
    {"default_transition", mcrfpy_get_default_transition, mcrfpy_set_default_transition,
     MCRF_PROPERTY(default_transition,
         "Default transition (Transition) applied when switching scenes without an "
         "explicit transition."
     ), NULL},
    {"default_transition_duration", mcrfpy_get_default_transition_duration,
     mcrfpy_set_default_transition_duration,
     MCRF_PROPERTY(default_transition_duration,
         "Default scene-transition duration in seconds (float). Must be non-negative."
     ), NULL},
    {"default_font", mcrfpy_get_default_font, mcrfpy_set_default_font,
     MCRF_PROPERTY(default_font,
         "Font used by Caption and TerminalLayer when none is given (Font). By default the "
         "engine font, McRogueFace Mono, loaded on first use from assets/McRogueFaceMono-Regular.ttf "
         "next to the engine; OSError naming that path if it can't be loaded. Assign a Font to replace it."
     ), NULL},
    {"default_texture", mcrfpy_get_default_texture, mcrfpy_set_default_texture,
     MCRF_PROPERTY(default_texture,
         "Texture used by Sprite, Entity and Grid when none is given (Texture). Loaded "
         "from assets/kenney_tinydungeon.png on first use; assign a Texture to replace it."
     ), NULL},
    {"default_text_baseline", mcrfpy_get_default_text_baseline, mcrfpy_set_default_text_baseline,
     MCRF_PROPERTY(default_text_baseline,
         "TextBaseline a Caption gets when created without baseline= (TextBaseline). "
         "Built-in default TOP. A Caption copies it at construction, so changing it "
         "does not move existing captions. Set TextBaseline.EM_TOP for the pre-0.3.3 placement."
     ), NULL},
    {"theme", PyTheme::get_global, NULL,
     MCRF_PROPERTY(theme,
         "The global widget theme (Theme, read-only: change its fields, or update() it from another "
         "Theme). Every widget without a theme of its own, and the engine's console, read it live."
     ), NULL},
    {"save_dir", mcrfpy_get_save_dir, NULL,
     MCRF_PROPERTY(save_dir,
         "Directory used for persistent save data (str, read-only). '/save' under Emscripten."
     ), NULL},
    {NULL}  // Sentinel
};

// #356: PyModule_Type.__dir__ returns only the module __dict__ keys, so descriptors
// living on the module *type* would still be invisible to dir(). Override it to union
// the two -- this is what actually makes the generators (and tab-completion) see them.
static PyObject* mcrfpy_module_dir(PyObject* self, PyObject* Py_UNUSED(ignored))
{
    PyObject* dict = PyModule_GetDict(self);  // borrowed
    if (!dict) return NULL;

    PyObject* names = PyDict_Keys(dict);
    if (!names) return NULL;

    for (PyGetSetDef* gs = mcrfpy_module_getset; gs->name != NULL; gs++) {
        PyObject* name = PyUnicode_FromString(gs->name);
        if (!name || PyList_Append(names, name) < 0) {
            Py_XDECREF(name);
            Py_DECREF(names);
            return NULL;
        }
        Py_DECREF(name);
    }

    if (PyList_Sort(names) < 0) {
        Py_DECREF(names);
        return NULL;
    }
    return names;
}

static PyMethodDef mcrfpy_module_type_methods[] = {
    {"__dir__", mcrfpy_module_dir, METH_NOARGS,
     MCRF_METHOD(mcrfpy, __dir__,
         MCRF_SIG("()", "list"),
         MCRF_DESC("Names of the module's attributes, including the dynamic properties "
                   "(current_scene, scenes, timers, ...) that live as descriptors on the "
                   "module type rather than in the module dict."),
         MCRF_RETURNS("list: sorted attribute names")
     )},
    {NULL}  // Sentinel
};

// Custom module type: carries the dynamic properties as descriptors (#151, #356)
static PyTypeObject McRFPyModuleType = {
    .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
    .tp_name = "mcrfpy.module",
    .tp_basicsize = 0,  // Inherited from base
    .tp_itemsize = 0,
    .tp_dealloc = NULL,
    .tp_vectorcall_offset = 0,
    .tp_getattr = NULL,
    .tp_setattr = NULL,
    .tp_as_async = NULL,
    .tp_repr = NULL,
    .tp_as_number = NULL,
    .tp_as_sequence = NULL,
    .tp_as_mapping = NULL,
    .tp_hash = NULL,
    .tp_call = NULL,
    .tp_str = NULL,
    // tp_getattro/tp_setattro inherited from PyModule_Type: generic attribute access
    // finds the tp_getset data descriptors below before touching the module dict.
    .tp_getattro = NULL,
    .tp_setattro = NULL,
    .tp_as_buffer = NULL,
    .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE,
    .tp_doc = "McRogueFace module with property support",
    .tp_methods = mcrfpy_module_type_methods,
    .tp_getset = mcrfpy_module_getset,
};

static PyMethodDef mcrfpyMethods[] = {

    // Note: setTimer and delTimer removed in #173 - use Timer objects instead
    {"step", McRFPy_API::_step, METH_VARARGS,
     MCRF_METHOD(mcrfpy, step,
         MCRF_SIG("(dt: float = None)", "float"),
         MCRF_DESC("Run one full simulation frame (headless mode only). Advances the scene "
                   "update, timers, Python Scene.update() callbacks, animations, and scene "
                   "transitions (including their completion), records frame-time metrics, and "
                   "increments the frame counter -- everything a windowed frame does except "
                   "render and input.")
         MCRF_ARGS_START
         MCRF_ARG("dt", "Time to advance in seconds, finite and >= 0. If None, advances to the next scheduled event (timer/animation).")
         MCRF_RETURNS("float: Actual time advanced in seconds. Returns 0.0 in windowed mode (when called outside a frame).")
         MCRF_NOTE("Rendering is deliberately excluded: it is orthogonal to the clock and costs "
                   "zero simulation time, so a screenshot draws arbitrary state without time "
                   "passing. In windowed mode this is a no-op returning 0.0. Timers run on "
                   "simulation time -- explicit, deterministic time is the point of driving a "
                   "headless test with step().")
         MCRF_NOTE("A headless --exec script must end by calling sys.exit(), because step() is "
                   "the only headless clock: without it the engine cannot advance itself. "
                   "--run-forever keeps a headless process alive, but its loop does not move "
                   "the simulation clock, so timers and animations advance only through "
                   "step()/advance() (#448).")
         MCRF_NOTE("A wide step catches timers up: step(10.0) fires a 1000ms repeating timer "
                   "ten times within the one frame, each call receiving its own deadline as "
                   "runtime, and the timer keeps its phase. Animations receive the whole dt. "
                   "advance() differs only in running a separate frame per deadline.")
         MCRF_RAISES("ValueError", "dt is negative, NaN or infinite")
         MCRF_RAISES("OverflowError", "dt would carry the clock past its int-millisecond range")
         MCRF_RAISES("RuntimeError", "Called from a background thread that currently holds "
                   "mcrfpy.lock(). Advancing a frame from inside the lock re-enters the frame "
                   "the lock synchronises with, which cannot complete until the caller releases. "
                   "Inside the lock, mutate only. (lock() is a no-op on the thread that drives "
                   "the clock, so this cannot fire on it.)")
         MCRF_RAISES("RuntimeError", "Called from inside a running frame -- a timer, animation, "
                   "input, scene or behaviour callback, headless or windowed (the message says a "
                   "frame is already in progress). A frame cannot be re-entered (#551). In windowed "
                   "mode this used to return 0.0.")
         MCRF_RAISES("RuntimeError", "Called from a thread that does not drive the simulation "
                   "clock. The first thread to run a frame owns the clock until it exits (#411).")
         MCRF_NOTE("sys.exit() raised in a callback during the frame does not finalize the "
                   "interpreter mid-frame: the frame stops dispatching and unwinds, and step() "
                   "re-raises the SystemExit to its caller (#557). If a background thread drives "
                   "the clock, that caller is the thread, and, as for any SystemExit outside the "
                   "main thread, it only ends that thread. A sys.exit() raised in a callback "
                   "dispatched for another thread (one holding mcrfpy.lock() that called "
                   "automation.*) is not raised there: it is deferred to the clock owner, which "
                   "exits the process when its frame unwinds. Under -i, as for a top-level "
                   "sys.exit() in this engine, a callback's sys.exit() is printed and the game "
                   "carries on.")
         MCRF_RAISES("Exception", "Whatever a callback in the frame raised and did not catch, "
                   "the original exception with its traceback and a note naming the callback kind "
                   "(#569). The frame stops at it. Not in continue mode "
                   "(mcrfpy.config.exit_on_exception False), where it is printed and the frame goes on.")
         MCRF_LINK("docs/frame-lock.md", "The frame barrier: rules, budget, and failure modes")
     )},
    {"advance", McRFPy_API::_advance, METH_VARARGS,
     MCRF_METHOD(mcrfpy, advance,
         MCRF_SIG("(ms: int)", "int"),
         MCRF_DESC("Advance the simulation clock by exactly ms milliseconds (headless mode only), "
                   "running one simulation frame per timer deadline crossed so that every "
                   "repeating timer fires once per elapsed interval.")
         MCRF_ARGS_START
         MCRF_ARG("ms", "Milliseconds of simulated time to advance. Must be an int >= 0.")
         MCRF_RETURNS("int: Milliseconds actually advanced. Returns 0 in windowed mode, and 0 for advance(0).")
         MCRF_RAISES("TypeError", "ms is not an int (step() is the one that takes float seconds)")
         MCRF_RAISES("ValueError", "ms is negative -- the simulation clock does not run backwards")
         MCRF_NOTE("advance(10000) fires a 1000ms repeating timer exactly 10 times, as step(10.0) "
                   "does, but runs a separate frame at each deadline, so animations and "
                   "Scene.update() see the time between firings. Partial intervals are carried: "
                   "advance(10500) fires it 10 times and leaves it 500ms from its next deadline.")
         MCRF_NOTE("Each boundary is a full simulation frame, so current_frame advances once per "
                   "timer deadline crossed plus once for any residual. advance(0) does nothing at "
                   "all -- use step(0.0) to run a frame without moving the clock.")
         MCRF_NOTE("Read the resulting clock with get_metrics()['simulation_time_ms'] (milliseconds). "
                   "The 'runtime' key is wall clock and is unrelated to simulated time.")
         MCRF_RAISES("OverflowError", "ms would carry the clock past its int-millisecond range")
         MCRF_RAISES("RuntimeError", "Called from a background thread that currently holds "
                   "mcrfpy.lock(), from a thread that does not drive the clock, or from inside a "
                   "running frame (any callback, headless or windowed); see step(). A callback's "
                   "sys.exit() ends advance() with the SystemExit, and a callback's uncaught "
                   "exception with that exception (no later frame runs), as for step().")
         MCRF_LINK("docs/frame-lock.md", "The frame barrier: rules, budget, and failure modes")
     )},
    {"exit", McRFPy_API::_exit, METH_NOARGS,
     MCRF_METHOD(mcrfpy, exit,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Cleanly shut down the game engine and exit the application."),
         MCRF_RETURNS("None")
         MCRF_NOTE("This immediately closes the window and terminates the program.")
     )},
    {"set_scale", McRFPy_API::_setScale, METH_VARARGS,
     MCRF_METHOD(mcrfpy, set_scale,
         MCRF_SIG("(multiplier: float)", "None"),
         MCRF_DESC("Deprecated: use Window.resolution instead. Scale the game window size."),
         MCRF_ARGS_START
         MCRF_ARG("multiplier", "Scale factor (e.g., 2.0 for double size)")
         MCRF_RETURNS("None")
         MCRF_NOTE("The internal resolution remains 1024x768, but the window is scaled. This is deprecated - use Window.resolution instead.")
     )},

    {"find", McRFPy_API::_find, METH_VARARGS,
     MCRF_METHOD(mcrfpy, find,
         MCRF_SIG("(name: str, scene: str = None)", "UIDrawable | None"),
         MCRF_DESC("Find the first UI element with the specified name."),
         MCRF_ARGS_START
         MCRF_ARG("name", "Exact name to search for")
         MCRF_ARG("scene", "Scene to search in (default: current scene)")
         MCRF_RETURNS("Frame, Caption, Sprite, Grid, or Entity if found; None otherwise")
         MCRF_NOTE("Searches scene UI elements and entities within grids.")
     )},
    {"find_all", McRFPy_API::_findAll, METH_VARARGS,
     MCRF_METHOD(mcrfpy, find_all,
         MCRF_SIG("(pattern: str, scene: str = None)", "list"),
         MCRF_DESC("Find all UI elements matching a name pattern."),
         MCRF_ARGS_START
         MCRF_ARG("pattern", "Name pattern with optional wildcards (* matches any characters)")
         MCRF_ARG("scene", "Scene to search in (default: current scene)")
         MCRF_RETURNS("list: All matching UI elements and entities")
         MCRF_NOTE("Example: find_all('enemy*') finds all elements starting with 'enemy', find_all('*_button') finds all elements ending with '_button'")
     )},

    {"get_metrics", McRFPy_API::_getMetrics, METH_NOARGS,
     MCRF_METHOD(mcrfpy, get_metrics,
         MCRF_SIG("()", "dict"),
         MCRF_DESC("Get current performance metrics."),
         MCRF_RETURNS("dict: Performance data with keys: frame_time (last frame duration in MILLISECONDS), avg_frame_time (rolling mean frame time over the last 60 frames, in milliseconds), fps (frames per second, derived from avg_frame_time -- a rolling average, not an instantaneous rate), draw_calls (number of draw calls), ui_elements (total UI element count), visible_elements (visible element count), current_frame (frame counter), runtime (WALL-CLOCK seconds since engine start), simulation_time_ms (SIMULATED milliseconds, the deterministic counter advanced only by step()/advance() and the clock headless timers run on), grid_render_time (grid rendering time in ms), entity_render_time (entity rendering time in ms), fov_overlay_time (FOV overlay rendering time in ms), python_time (Python script execution time in ms), animation_time (animation processing time in ms), grid_cells_rendered (grid cell draws this frame, counted per layer), grid_chunks_repainted (layer chunk textures repainted this frame, counted per layer), mesh_terrain_draws / mesh_chunks_total / mesh_chunks_visible / mesh_chunks_culled (3D heightmap terrain draw calls and chunks considered, drawn and frustum-culled this frame, summed over every Viewport3D; Viewport3D.terrain_stats has one viewport's), entities_rendered (number of entities drawn this frame), total_entities (total entity count across all rendered grids), audio_sources (Sound and Music objects alive), audio_playing (those the engine is keeping alive because they are playing), voxel_uploads (voxel layer vertex uploads to the GPU since start: one per VoxelGrid per mesh change, none for an unchanged grid), voxel_upload_bytes (vertex bytes those uploads carried), voxel_buffer_reallocations (those uploads that had to allocate larger buffer storage; the rest overwrote the existing buffer), voxel_grids_drawn (voxel grid draw calls since start), lock_waiting (threads blocked in mcrfpy.lock() right now), lock_windows (safe windows opened since start: one per frame that had a waiter), lock_admissions (mcrfpy.lock() holders admitted since start; nested acquires excluded). The lock_* values are live, and are counts, so contention can be checked without a clock")
         MCRF_NOTE("All per-frame counters and timing breakdowns describe the last COMPLETED frame. "
                   "Python callbacks run before the frame is rendered, so the in-progress frame's "
                   "values are not available yet; frame_time, fps, runtime, simulation_time_ms and "
                   "current_frame are live.")
         MCRF_NOTE("'runtime' and 'simulation_time_ms' are DIFFERENT clocks: runtime is wall time in "
                   "seconds and advances on its own; simulation_time_ms is simulated MILLISECONDS and "
                   "moves only when step()/advance() is called, which is headless-only -- in "
                   "windowed mode it stays 0 and timers run on runtime instead. Rendering costs "
                   "zero simulation_time_ms, so a screenshot never moves it.")
     )},

    {"set_random_seed", McRFPy_API::_setRandomSeed, METH_VARARGS,
     MCRF_METHOD(mcrfpy, set_random_seed,
         MCRF_SIG("(seed: int)", "None"),
         MCRF_DESC("Seed the engine's internal random streams and reset them to their start. "
                   "Call this before anything consumes randomness to make a run reproducible."),
         MCRF_ARGS_START
         MCRF_ARG("seed", "Unsigned 32-bit integer, 0 to 4294967295 inclusive")
         MCRF_RETURNS("None")
         MCRF_RAISES("TypeError", "seed is not an integer")
         MCRF_RAISES("ValueError", "seed is negative or larger than 4294967295")
         MCRF_NOTE("Covers the randomness the engine generates on its own behalf: entity "
                   "behaviour selection (Behavior.NOISE4 / NOISE8) and Sound.play_varied(). "
                   "Objects that take their own seed -- NoiseSource, BSP.split_recursive, "
                   "SoundBuffer.sfxr -- are unaffected; seed those individually.")
         MCRF_NOTE("Each subsystem gets an independent stream derived from this one seed, so "
                   "playing sounds does not shift entity behaviour. Reordering or removing a "
                   "stream would change every sequence at a given seed.")
     )},

    {"get_random_seed", McRFPy_API::_getRandomSeed, METH_NOARGS,
     MCRF_METHOD(mcrfpy, get_random_seed,
         MCRF_SIG("()", "int"),
         MCRF_DESC("The seed the engine's internal random streams are using."),
         MCRF_RETURNS("int: the seed set by set_random_seed(), or -- if none was ever set -- "
                      "a seed generated from the system entropy source, recorded, and used "
                      "from then on. This never fails to answer, so a run that was not seeded "
                      "explicitly can still be replayed afterwards by passing this value to "
                      "set_random_seed().")
         MCRF_NOTE("Calling this before any randomness is consumed fixes the seed for the rest "
                   "of the process -- it materialises the value rather than reporting a "
                   "placeholder. Record it in a run log if reproducibility matters.")
     )},

    {"set_dev_console", McRFPy_API::_setDevConsole, METH_VARARGS,
     MCRF_METHOD(mcrfpy, set_dev_console,
         MCRF_SIG("(enabled: bool)", "None"),
         MCRF_DESC("Enable or disable the developer tools (the console, its code editor and the scene explorer), "
                   "drawn over the game on every platform with a window, desktop and web."),
         MCRF_ARGS_START
         MCRF_ARG("enabled", "True: Window.console_key / Window.explorer_key open the tools. False: every tool is "
                             "closed, the keyboard focus a tool held is dropped, and those keys reach the game.")
         MCRF_RETURNS("None")
         MCRF_NOTE("Never called, the tools are enabled with a window and disabled under --headless (a headless "
                   "test calls set_dev_console(True) to drive them). Enabling opens nothing; the hotkey does. "
                   "A focused tool takes every key and text event; Esc or a click outside the tools gives the "
                   "keyboard back to the game. Call set_dev_console(False) to ship a game without them.")
     )},

    {"start_benchmark", McRFPy_API::_startBenchmark, METH_NOARGS,
     MCRF_METHOD(mcrfpy, start_benchmark,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Start capturing benchmark data to a file."),
         MCRF_RETURNS("None")
         MCRF_RAISES("RuntimeError", "If a benchmark is already running")
         MCRF_NOTE("Benchmark filename is auto-generated from PID and timestamp. Use end_benchmark() to stop and get filename.")
     )},

    {"end_benchmark", McRFPy_API::_endBenchmark, METH_NOARGS,
     MCRF_METHOD(mcrfpy, end_benchmark,
         MCRF_SIG("()", "str"),
         MCRF_DESC("Stop benchmark capture and write data to JSON file."),
         MCRF_RETURNS("str: The filename of the written benchmark data")
         MCRF_RAISES("RuntimeError", "If no benchmark is currently running")
         MCRF_NOTE("Returns the auto-generated filename (e.g., 'benchmark_12345_20250528_143022.json')")
     )},

    {"log_benchmark", McRFPy_API::_logBenchmark, METH_VARARGS,
     MCRF_METHOD(mcrfpy, log_benchmark,
         MCRF_SIG("(message: str)", "None"),
         MCRF_DESC("Add a log message to the current benchmark frame."),
         MCRF_ARGS_START
         MCRF_ARG("message", "Text to associate with the current frame")
         MCRF_RETURNS("None")
         MCRF_RAISES("RuntimeError", "If no benchmark is currently running")
         MCRF_NOTE("Messages appear in the 'logs' array of each frame in the output JSON.")
     )},

    // #356: the module's dynamic attributes (current_scene, scenes, timers, ...) are
    // real descriptors on McRFPyModuleType now, not a PEP-562 __getattr__ shim.

    // #219: Thread synchronization
    {"delay", PyAnimationSequence::delay, METH_O,
     MCRF_METHOD(mcrfpy, delay,
         MCRF_SIG("(seconds: float)", "Delay"),
         MCRF_DESC("A step of an AnimationChain or AnimationGroup that waits.")
         MCRF_ARGS_START
         MCRF_ARG("seconds", "How long to wait: finite and >= 0")
         MCRF_RETURNS("Delay: the step")
         MCRF_RAISES("ValueError", "seconds is negative or not finite")
     )},
    {"lock", PyLock::lock, METH_NOARGS,
     MCRF_METHOD(mcrfpy, lock,
         MCRF_SIG("()", "_LockContext"),
         MCRF_DESC("Get a context manager for thread-safe access to mcrfpy objects from background threads."),
         MCRF_RETURNS("_LockContext: A context manager that blocks until safe to touch engine objects")
         MCRF_NOTE("Any access to mcrfpy objects from a non-main thread must happen inside "
                   "`with mcrfpy.lock():`; behavior outside the lock is undefined. On a worker "
                   "thread the context manager blocks (GIL released) until the render loop opens a "
                   "safe window between frames. On the thread that drives the clock (the main thread, "
                   "unless a background thread runs frames with step()/advance()) it is a no-op.")
         MCRF_NOTE("EVERY non-nested lock() waits for the NEXT safe window, even if one is open "
                   "right now: up to one frame, or until the next step()/advance() when headless. "
                   "A window serves each waiting thread once, so a thread that releases and "
                   "re-acquires gets one acquire per frame. A holder that waits, inside its block, "
                   "for another thread's lock() deadlocks (that thread cannot enter until the "
                   "holder leaves).")
         MCRF_NOTE("INSIDE THE LOCK, MUTATE ONLY. The main thread parks until every holder "
                   "releases, so hold time is added to frame time roughly 1:1 -- a 10 ms hold "
                   "costs the frame 10 ms, and presents as engine stutter rather than as a "
                   "misbehaving handler. Do I/O, waiting, and computation OUTSIDE the block and "
                   "apply the result inside it. Calling mcrfpy.step() or mcrfpy.advance() while "
                   "holding the lock raises RuntimeError rather than deadlocking.")
         MCRF_NOTE("Once the engine is shutting down, lock() on a thread that would have to wait "
                   "raises RuntimeError('engine is shutting down'), including in a thread that "
                   "was already waiting, and never grants the lock. This starts when the exiting "
                   "main thread begins joining threads -- or, if another thread drives the clock, "
                   "when that thread ends (at once if that thread is a daemon). The clock owner's "
                   "lock stays a no-op throughout. "
                   "A SystemExit raised on a background thread that drives the clock (from "
                   "step() re-raising a callback's sys.exit()) ends only that thread.")
         MCRF_LINK("docs/frame-lock.md", "The frame barrier: rules, budget, and failure modes")
     )},

    // #215: Bresenham line algorithm (replaces mcrfpy.libtcod.line)
    {"bresenham", (PyCFunction)McRFPy_API::_bresenham, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(mcrfpy, bresenham,
         MCRF_SIG("(start, end, include_start=True, include_end=True)", "list[tuple[int, int]]"),
         MCRF_DESC("Compute grid cells along a line using Bresenham's algorithm."),
         MCRF_ARGS_START
         MCRF_ARG("start", "(x, y) tuple or Vector - starting point")
         MCRF_ARG("end", "(x, y) tuple or Vector - ending point")
         MCRF_ARG("include_start", "Include the starting point in results (default: True)")
         MCRF_ARG("include_end", "Include the ending point in results (default: True)")
         MCRF_RETURNS("list[tuple[int, int]]: List of (x, y) grid coordinates along the line")
         MCRF_NOTE("Useful for line-of-sight checks, projectile paths, and drawing lines on grids. "
                   "The algorithm ensures minimal grid traversal between two points.")
     )},

    {"_sync_storage", mcrfpy_sync_storage, METH_NOARGS,
     MCRF_METHOD(mcrfpy, _sync_storage,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Flush save directory to persistent storage."),
         MCRF_RETURNS("None")
         MCRF_NOTE("On WebAssembly, flushes the /save/ directory to IndexedDB via IDBFS. "
                   "On desktop, this is a no-op since writes go directly to disk. "
                   "Call this after writing files to mcrfpy.save_dir to ensure persistence.")
     )},

    {NULL, NULL, 0, NULL}
};

static PyObject* mcrfpy_module_create(PyObject* spec, PyModuleDef* def);

// Multi-phase init, used only to declare the module's threading/interpreter
// contract; the real setup still happens once, in mcrfpy_module_create().
static PyModuleDef_Slot mcrfpySlots[] = {
    {Py_mod_create, (void*)mcrfpy_module_create},
    // The engine (GameEngine, static PyTypeObjects, PythonObjectCache) is
    // process-global. Refuse every subinterpreter -- including 'legacy' ones,
    // which would otherwise get a copy of the main interpreter's module dict.
    {Py_mod_multiple_interpreters, Py_MOD_MULTIPLE_INTERPRETERS_NOT_SUPPORTED},
    // Explicit: mcrfpy relies on the GIL (FrameLock/#219, borrowed refs). On a
    // free-threaded build this keeps the GIL enabled until that is audited.
    {Py_mod_gil, Py_MOD_GIL_USED},
    {0, NULL}
};

static PyModuleDef mcrfpyModule = {
    PyModuleDef_HEAD_INIT, /* m_base - Always initialize this member to PyModuleDef_HEAD_INIT. */
    "mcrfpy",              /* m_name */
    PyDoc_STR("McRogueFace Python API\n\n"
              "Core game engine interface for creating roguelike games with Python.\n\n"
              "This module provides:\n"
              "- Scene management via Scene objects (mcrfpy.Scene, mcrfpy.current_scene)\n"
              "- UI components (Frame, Caption, Sprite, Grid)\n"
              "- Entity system for game objects\n"
              "- Audio playback (sound effects and music)\n"
              "- Timer system for scheduled events\n"
              "- Input handling\n"
              "- Performance metrics\n\n"
              "Example:\n"
              "    import mcrfpy\n"
              "    \n"
              "    # Create and activate a scene\n"
              "    scene = mcrfpy.Scene('game')\n"
              "    scene.activate()\n"
              "    \n"
              "    # Add UI elements\n"
              "    frame = mcrfpy.Frame(10, 10, 200, 100)\n"
              "    caption = mcrfpy.Caption('Hello World', 50, 50)\n"
              "    scene.children.extend([frame, caption])\n"
              "    \n"
              "    # Set keyboard handler\n"
              "    scene.on_key = lambda key, action: print(f'{key} {action}')\n"),
    0,                     /* m_size - no per-module state; engine state is process-global (see mcrfpySlots) */
    mcrfpyMethods,         /* m_methods - added by CPython after Py_mod_create */
    mcrfpySlots,           /* m_slots */
    NULL,                  /* traverseproc m_traverse - A traversal function to call during GC traversal of the module object */
    NULL,                  /* inquiry m_clear - A clear function to call during GC clearing of the module object */
    NULL                   /* freefunc m_free - A function to call during deallocation of the module object */
};

// Module initializer fn, passed to PyImport_AppendInittab
PyObject* PyInit_mcrfpy()
{
    return PyModuleDef_Init(&mcrfpyModule);
}

// The module, created once per process (Py_mod_create below). Released by
// release_python_references(); after that the engine refuses to build it again.
static PyObject* mcrfpy_module_instance = nullptr;
static bool python_references_released = false;
// #557/#569 - the exception a callback raised inside a frame, waiting for the frame to
// unwind: a SystemExit, or (with exit_on_exception) any other. Only the exception instance
// is kept. A SystemExit's __traceback__ is detached (it would pin the frames of the
// callback that raised it, which must be free before the exit); any other keeps its
// traceback, which is what the script that receives it from step() gets to see.
// Released in release_python_references() (#468).
static PyObject* pending_callback_exc = nullptr;
static bool pending_for_console = false;   // #730: kept for the PyExec run in progress

static PyObject* mcrfpy_atexit_release(PyObject*, PyObject*)
{
    McRFPy_API::release_python_references();
    Py_RETURN_NONE;
}

static PyMethodDef mcrfpy_atexit_def = {
    "_release_engine_references", mcrfpy_atexit_release, METH_NOARGS,
    "Release the engine's Python references before finalization (#468)."};

// Register release_python_references() with atexit. atexit runs LIFO, and this is
// registered while mcrfpy is first imported, so it runs after any handler a game
// registers (which may still use the engine), and before finalization starts
// clearing anything (Py_IsInitialized() is still true there).
// #556: closes the frame lock (now, or when the clock's owner thread ends if it is not the
// exiting main thread; see GameEngine::closeFrameLockForShutdown). Registered with threading._register_atexit, which runs at
// the start of threading._shutdown(), BEFORE it joins non-daemon threads -- an atexit
// handler runs after the join, too late for a thread blocked in mcrfpy.lock().
static PyObject* mcrfpy_close_frame_lock(PyObject*, PyObject*)
{
    if (McRFPy_API::game) McRFPy_API::game->closeFrameLockForShutdown();
    Py_RETURN_NONE;
}

static PyMethodDef mcrfpy_close_frame_lock_def = {
    "_close_frame_lock", mcrfpy_close_frame_lock, METH_NOARGS,
    "Stop granting mcrfpy.lock(): the engine is shutting down (#556)."};

// threading._threading_atexits (a list, run in REVERSE by threading._shutdown()) and our
// entry in it. concurrent.futures.thread registers a hook that joins its workers, and
// registered after ours it would run BEFORE ours: an executor worker blocked in lock()
// then hangs the exit. So our entry is kept LAST, i.e. first to run (keepShutdownHookFirst).
// Both are private CPython names; their absence or a different shape fails the import.
static PyObject* threading_atexits = nullptr;
static PyObject* close_hook_entry = nullptr;

static int register_close_hook()
{
#ifdef __EMSCRIPTEN__
    // The web build is single-threaded and its curated stdlib (wasm_stdlib/) has no
    // threading module: no other thread can wait in mcrfpy.lock(), so there is no lock
    // to close at exit and nothing to register.
    return 0;
#endif
    mcrf::PyRef threading_mod(PyImport_ImportModule("threading"));
    if (!threading_mod) return -1;
    mcrf::PyRef lst(PyObject_GetAttrString(threading_mod.get(), "_threading_atexits"));
    if (!lst || !PyList_Check(lst.get())) {
        PyErr_Clear();
        PyErr_SetString(PyExc_RuntimeError,
            "mcrfpy: threading._threading_atexits is not a list in this Python. The engine "
            "closes the frame lock from a threading atexit hook that must run before any "
            "other (#556) and depends on that list; see tests/regression/issue_556_*");
        return -1;
    }
    mcrf::PyRef fn(PyCFunction_New(&mcrfpy_close_frame_lock_def, nullptr));
    if (!fn) return -1;
    const Py_ssize_t before = PyList_GET_SIZE(lst.get());
    mcrf::PyRef r(PyObject_CallMethod(threading_mod.get(), "_register_atexit", "O", fn.get()));
    if (!r) return -1;
    if (PyList_GET_SIZE(lst.get()) != before + 1) {
        PyErr_SetString(PyExc_RuntimeError,
            "mcrfpy: threading._register_atexit no longer appends to "
            "threading._threading_atexits (#556)");
        return -1;
    }
    close_hook_entry = Py_NewRef(PyList_GET_ITEM(lst.get(), before));
    threading_atexits = lst.release();
    return 0;
}

int McRFPy_API::keepShutdownHookFirst()
{
#ifdef __EMSCRIPTEN__
    return 0;   // no close hook in the single-threaded web build (see register_close_hook)
#endif
    if (!threading_atexits || !close_hook_entry) {
        PyErr_SetString(PyExc_RuntimeError, "mcrfpy: the shutdown hook is not registered");
        return -1;
    }
    const Py_ssize_t n = PyList_GET_SIZE(threading_atexits);
    if (n > 0 && PyList_GET_ITEM(threading_atexits, n - 1) == close_hook_entry) return 0;
    mcrf::PyRef r(PyObject_CallMethod(threading_atexits, "remove", "O", close_hook_entry));
    if (!r) return -1;   // not in the list any more: someone cleared it; say so
    return PyList_Append(threading_atexits, close_hook_entry);
}

static int register_atexit_release()
{
    if (register_close_hook() < 0) return -1;
    mcrf::PyRef atexit_mod(PyImport_ImportModule("atexit"));
    if (!atexit_mod) return -1;
    mcrf::PyRef fn(PyCFunction_New(&mcrfpy_atexit_def, nullptr));
    if (!fn) return -1;
    mcrf::PyRef r(PyObject_CallMethod(atexit_mod.get(), "register", "O", fn.get()));
    return r ? 0 : -1;
}

void McRFPy_API::release_python_references()
{
    if (python_references_released) return;
    python_references_released = true;

    if (game) game->getFrameLock().shutdown();  // #556: also when atexit alone reaches us

    // Owners of game objects first, so what they release can still reach the statics.
    if (game) game->releasePythonReferences();
    // Running animations, chains and groups (#797: their callables and callbacks), with or
    // without an engine.
    AnimationManager::getInstance().clear();
    PyTray::closeAll();   // #732 S4a: open trays, their callbacks and icons
    PySceneClass::release_registry();
    // A children view (scene.children held in a global) shares its owner's vector, so
    // no one may report the children to the GC (#441) and a cycle through them -- a
    // child's callback reaching that global -- is never collected. Take the vectors back.
    for (auto& w : mcrf::live_wrappers()) {
        if (Py_IS_TYPE(w.get(), &mcrfpydef::PyUICollectionType)) {
            UICollection::release_view((PyUICollectionObject*)w.get());
        }
        // The 3D twin: viewport.entities and entity.children views (#653)
        if (Py_IS_TYPE(w.get(), &mcrfpydef::PyEntityCollection3DType)) {
            EntityCollection3D::release_view((PyEntityCollection3DObject*)w.get());
        }
    }
    Py_CLEAR(pending_callback_exc);
    pending_for_console = false;
    Py_CLEAR(close_hook_entry);
    Py_CLEAR(threading_atexits);
    mcrf::audio::shutdown();
    default_font.reset();
    default_texture.reset();
    mcrf::releaseThemeReferences();   // #730: the global theme's font

    // Statics.
    PyKey::release_statics();
    PyInputState::release_statics();
    PyMouseButton::release_statics();
    for (PyObject** cls : {&PyTransition::transition_enum_class, &PyEasing::easing_enum_class,
                           &PyFOV::fov_enum_class,
                           &PyHeuristic::heuristic_enum_class, &PyAlignment::alignment_enum_class,
                           &PyBehavior::behavior_enum_class, &PyTrigger::trigger_enum_class,
                           &PyPerspective::perspective_enum_class,
                           &PyTextBaseline::text_baseline_enum_class}) {
        Py_CLEAR(*cls);
    }
    PyTraversal::cleanup();  // borrowed: the module owns Traversal
    Py_CLEAR(texture_warning);
    Py_CLEAR(render_warning);
    Py_CLEAR(mcrf_module);
    Py_CLEAR(mcrfpy_module_instance);
}

// Py_mod_create: builds the module once per process. Multi-phase modules are
// re-created if removed from sys.modules and imported again; returning the
// existing module keeps the static types and enum caches from being rebuilt.
static PyObject* mcrfpy_module_create(PyObject* spec, PyModuleDef* def)
{
    // Py_MOD_MULTIPLE_INTERPRETERS_NOT_SUPPORTED is only enforced for
    // interpreters with check_multi_interp_extensions set; 'legacy'
    // subinterpreters on a GIL build skip it. Unlike single-phase init,
    // Py_mod_create runs on every import in every interpreter, so check here.
    if (PyInterpreterState_Get() != PyInterpreterState_Main()) {
        PyErr_SetString(PyExc_ImportError,
            "mcrfpy does not support loading in subinterpreters: "
            "the game engine is process-global and lives in the main interpreter");
        return NULL;
    }

    if (mcrfpy_module_instance) {
        return Py_NewRef(mcrfpy_module_instance);
    }
    if (python_references_released) {
        // Only reachable from code run during finalization (a __del__ importing it).
        PyErr_SetString(PyExc_ImportError, "mcrfpy cannot be imported again: the engine has shut down");
        return NULL;
    }

    PyObject* name = PyObject_GetAttrString(spec, "name");
    if (!name) {
        return NULL;
    }
    // #672: every failure below returns NULL with the error set, so `import mcrfpy`
    // (and engine startup) fails with the real reason; `module` releases the module.
    mcrf::PyRef module(PyModule_NewObject(name));
    Py_DECREF(name);
    if (!module) {
        return NULL;
    }
    PyObject* m = module.get();

    // #151: Set up custom module type for current_scene/scenes property support
    // The custom type inherits from PyModule_Type and adds __setattr__ handling
    McRFPyModuleType.tp_base = &PyModule_Type;
    if (PyType_Ready(&McRFPyModuleType) < 0) {
        std::cout << "ERROR: PyType_Ready failed for McRFPyModuleType" << std::endl;
        return NULL;
    }
    // Change the module's type to our custom type
    Py_SET_TYPE(m, &McRFPyModuleType);

    // #184: Set up the UI metaclass for callback generation tracking
    if (!McRFPyMetaclass_initialized) {
        McRFPyMetaclassType.tp_name = "mcrfpy._UIMetaclass";
        McRFPyMetaclassType.tp_basicsize = sizeof(PyHeapTypeObject);
        McRFPyMetaclassType.tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE;
        McRFPyMetaclassType.tp_doc = PyDoc_STR("Metaclass for UI types that tracks callback method changes");
        McRFPyMetaclassType.tp_setattro = McRFPyMetaclass_setattro;
        McRFPyMetaclassType.tp_base = &PyType_Type;
        McRFPyMetaclass_initialized = true;
    }
    if (PyType_Ready(&McRFPyMetaclassType) < 0) {
        std::cout << "ERROR: PyType_Ready failed for McRFPyMetaclassType" << std::endl;
        return NULL;
    }

    using namespace mcrfpydef;

    // #184: Set the metaclass for UI types that support callback methods
    // This must be done BEFORE PyType_Ready is called on these types
    PyTypeObject* ui_types_with_callbacks[] = {
        &PyUIFrameType, &PyUICaptionType, &PyUISpriteType, &PyGridDataType,
        &PyUILineType, &PyUICircleType, &PyUIArcType, &PyViewport3DType,
        &PyUIParticleEmitterType,  // #107
        &mcrfpydef::PyUIGridViewType,
        &mcrfpydef::PyUITextAreaType,  // #730
        &mcrfpydef::PyUITextInputType,
        &mcrfpydef::PyUIButtonType,
        &mcrfpydef::PyUIPanelType,
        &mcrfpydef::PyUIScrollViewType,
        &mcrfpydef::PyUITreeViewType,
        nullptr
    };
    for (int i = 0; ui_types_with_callbacks[i] != nullptr; i++) {
        Py_SET_TYPE(ui_types_with_callbacks[i], &McRFPyMetaclassType);
    }

    // Types that are exported to Python (visible in module namespace)
    PyTypeObject* exported_types[] = {
        /*value and resource types*/
        &PyColorType, /*&PyLinkedColorType,*/ &PyFontType, &PyTextureType, &PyVectorType,

        /*Base classes*/
        &PyDrawableType,

        /*UI widgets*/
        &PyUICaptionType, &PyUISpriteType, &PyUIFrameType, &PyUIEntityType,
        &PyUILineType, &PyUICircleType, &PyUIArcType, &PyViewport3DType,
        &PyUIParticleEmitterType,  // #107
        &mcrfpydef::PyUIGridViewType,  // #252/#361: the widget. "Grid" is an alias.
        &PyGridDataType,               // #361: the map. Public, and NOT a drawable.
        &mcrfpydef::PyUITextAreaType,  // #730: widgets
        &mcrfpydef::PyUITextInputType,
        &mcrfpydef::PyUIButtonType,
        &mcrfpydef::PyUIPanelType,
        &mcrfpydef::PyUIScrollViewType,  // a Frame subtype: after Frame
        &mcrfpydef::PyTreeNodeType,      // #730: not a drawable
        &mcrfpydef::PyUITreeViewType,

        /*3D entities*/
        &mcrfpydef::PyEntity3DType, &mcrfpydef::PyEntityCollection3DType,
        &mcrfpydef::PyEntityCollection3DIterType, &mcrfpydef::PyModel3DType,
        &mcrfpydef::PyBillboardType, &mcrfpydef::PyVoxelGridType,
        &mcrfpydef::PyVoxelRegionType,
        &mcrfpydef::PyMeshLayerType, &mcrfpydef::PyMeshInstanceType,  // #645, #620

        /*grid layers (#147)*/
        &PyColorLayerType, &PyTileLayerType,
        &mcrfpydef::PyTerminalLayerType,  // #550 (EXPERIMENTAL): a TileLayer driven by libghostty-vt

        /*widgets (#730, EXPERIMENTAL)*/
        &mcrfpydef::PyThemeType,

        /*timer*/
        &PyTimerType,

        /*engine-native animation sequencing (#797)*/
        &mcrfpydef::PyAnimationChainType, &mcrfpydef::PyAnimationGroupType,

        /*window singleton type (#184 - type exported for isinstance checks)*/
        &PyWindowType,

        /*what this build can do on this host (#732): the type of mcrfpy.capabilities*/
        &mcrfpydef::PyCapabilitiesType,
        /*tray icon (#732 S4a); TrayEntry/TrayMenu exported for isinstance, not constructible*/
        &mcrfpydef::PyTrayType, &mcrfpydef::PyTrayEntryType, &mcrfpydef::PyTrayMenuType,

        /*scene class*/
        &PySceneType,

        /*audio (#66)*/
        &PySoundType,
        &PySoundBufferType,
        &PyMusicType,

        /*keyboard state (#160)*/
        &PyKeyboardType,

        /*mouse state (#186)*/
        &PyMouseType,

        /*engine run configuration (#501)*/
        &mcrfpydef::PyEngineConfigType,

        /*pathfinding result types*/
        &mcrfpydef::PyAStarPathType,
        &mcrfpydef::PyDijkstraMapType,

        /*procedural generation (#192)*/
        &mcrfpydef::PyHeightMapType,
        &mcrfpydef::PyDiscreteMapType,
        &mcrfpydef::PyBSPType,
        &mcrfpydef::PyNoiseSourceType,

        /*shaders (#106)*/
        &mcrfpydef::PyShaderType,
        &mcrfpydef::PyPropertyBindingType,
        &mcrfpydef::PyCallableBindingType,

        /*tiled map/tileset loading*/
        &mcrfpydef::PyTileSetFileType,
        &mcrfpydef::PyTileMapFileType,
        &mcrfpydef::PyWangSetType,

        /*LDtk project loading*/
        &mcrfpydef::PyLdtkProjectType,
        &mcrfpydef::PyAutoRuleSetType,

        /*masked observation - result of GridData.observe() (fog-of-war/AI perception)*/
        &mcrfpydef::PyVisibilityMaskType,

        nullptr};

    // Types that are used internally but NOT exported to module namespace (#189)
    // These still need PyType_Ready() but are not added to module
    PyTypeObject* internal_types[] = {
        /*game map data - returned by Grid.at() but not directly instantiable*/
        &PyUIGridPointType,

        /*#335: layer.edit() context manager - returned by ColorLayer/TileLayer.edit(), not instantiable*/
        &mcrfpydef::PyLayerEditType,

        /*3D navigation grid - returned by Viewport3D.at() but not directly instantiable*/
        &mcrfpydef::PyVoxelPointType,

        /*collections & iterators - returned by .children/.entities but not directly instantiable*/
        &PyUICollectionType, &PyUICollectionIterType,
        &mcrfpydef::PyTreeNodeChildrenType,  // #730: node.children
        &PyUIEntityCollectionType, &PyUIEntityCollectionIterType,

        /*pathfinding iterator - returned by AStarPath.__iter__() but not directly instantiable*/
        &mcrfpydef::PyAStarPathIterType,

        /*BSP internal types - returned by BSP methods but not directly instantiable*/
        &mcrfpydef::PyBSPNodeType,
        &mcrfpydef::PyBSPIterType,
        &mcrfpydef::PyBSPAdjacencyType,      // #210: BSP.adjacency wrapper
        &mcrfpydef::PyBSPAdjacentTilesType,  // #210: BSPNode.adjacent_tiles wrapper

        /*shader uniform collection - returned by drawable.uniforms but not directly instantiable (#106)*/
        &mcrfpydef::PyUniformCollectionType,

        /*animation - constructed internally by drawable.animate() and returned by mcrfpy.animations,
          but not directly instantiable from Python (pre-1.0 API freeze)*/
        &PyAnimationType,

        /*#797: a delay step, made by mcrfpy.delay(seconds)*/
        &mcrfpydef::PyDelayType,

        nullptr};
    
    // #730: Theme
    mcrfpydef::PyThemeType.tp_methods = PyTheme::methods;
    mcrfpydef::PyThemeType.tp_getset = PyTheme::getsetters;

    // Set up PyWindowType methods and getsetters before PyType_Ready
    PyWindowType.tp_methods = PyWindow::methods;
    PyWindowType.tp_getset = PyWindow::getsetters;
    
    // #732 S4a: tray
    mcrfpydef::PyTrayType.tp_methods = PyTray::methods;
    mcrfpydef::PyTrayType.tp_getset = PyTray::getsetters;
    mcrfpydef::PyTrayEntryType.tp_getset = PyTrayEntry::getsetters;
    mcrfpydef::PyTrayMenuType.tp_methods = PyTrayMenu::methods;
    mcrfpydef::PyTrayMenuType.tp_getset = PyTrayMenu::getsetters;

    // Set up PySceneType methods and getsetters
    PySceneType.tp_methods = PySceneClass::methods;
    PySceneType.tp_getset = PySceneClass::getsetters;

    // Set up PyHeightMapType methods and getsetters (#193)
    mcrfpydef::PyHeightMapType.tp_methods = PyHeightMap::methods;
    mcrfpydef::PyHeightMapType.tp_getset = PyHeightMap::getsetters;

    // Set up PyDiscreteMapType methods and getsetters (#193)
    mcrfpydef::PyDiscreteMapType.tp_methods = PyDiscreteMap::methods;
    mcrfpydef::PyDiscreteMapType.tp_getset = PyDiscreteMap::getsetters;

    // Set up PyBSPType and BSPNode methods and getsetters (#202-206)
    mcrfpydef::PyBSPType.tp_methods = PyBSP::methods;
    mcrfpydef::PyBSPType.tp_getset = PyBSP::getsetters;
    mcrfpydef::PyBSPNodeType.tp_methods = PyBSPNode::methods;
    mcrfpydef::PyBSPNodeType.tp_getset = PyBSPNode::getsetters;

    // Set up PyNoiseSourceType methods and getsetters (#207-208)
    mcrfpydef::PyNoiseSourceType.tp_methods = PyNoiseSource::methods;
    mcrfpydef::PyNoiseSourceType.tp_getset = PyNoiseSource::getsetters;

    // Set up PyVoxelGridType methods and getsetters (Milestone 9)
    mcrfpydef::PyVoxelGridType.tp_methods = PyVoxelGrid::methods;
    mcrfpydef::PyVoxelGridType.tp_getset = PyVoxelGrid::getsetters;

    // MeshLayer (#645) and its MeshInstance handles (#620)
    mcrfpydef::PyMeshLayerType.tp_init = (initproc)PyMeshLayer::init;
    mcrfpydef::PyMeshLayerType.tp_methods = PyMeshLayer::methods;
    mcrfpydef::PyMeshLayerType.tp_getset = PyMeshLayer::getsetters;
    mcrfpydef::PyMeshInstanceType.tp_methods = PyMeshInstance::methods;
    mcrfpydef::PyMeshInstanceType.tp_getset = PyMeshInstance::getsetters;

    // Set up PyVoxelRegionType getsetters (Milestone 11)
    mcrfpydef::PyVoxelRegionType.tp_getset = PyVoxelRegion::getsetters;

    // Set up PyShaderType methods and getsetters (#106)
    mcrfpydef::PyShaderType.tp_methods = PyShader::methods;
    mcrfpydef::PyShaderType.tp_getset = PyShader::getsetters;

    // Set up PyPropertyBindingType and PyCallableBindingType getsetters (#106)
    mcrfpydef::PyPropertyBindingType.tp_getset = PyPropertyBindingType::getsetters;
    mcrfpydef::PyCallableBindingType.tp_getset = PyCallableBindingType::getsetters;

    // Set up PyUniformCollectionType methods (#106)
    mcrfpydef::PyUniformCollectionType.tp_methods = ::PyUniformCollectionType::methods;

    // Set up Tiled types methods and getsetters
    mcrfpydef::PyTileSetFileType.tp_methods = PyTileSetFile::methods;
    mcrfpydef::PyTileSetFileType.tp_getset = PyTileSetFile::getsetters;
    mcrfpydef::PyTileMapFileType.tp_methods = PyTileMapFile::methods;
    mcrfpydef::PyTileMapFileType.tp_getset = PyTileMapFile::getsetters;
    mcrfpydef::PyWangSetType.tp_methods = PyWangSet::methods;
    mcrfpydef::PyWangSetType.tp_getset = PyWangSet::getsetters;

    // Texture methods (from_bytes, composite, hsl_shift)
    mcrfpydef::PyTextureType.tp_methods = PyTexture::methods;

    // LDtk types
    mcrfpydef::PyLdtkProjectType.tp_methods = PyLdtkProject::methods;
    mcrfpydef::PyLdtkProjectType.tp_getset = PyLdtkProject::getsetters;
    mcrfpydef::PyAutoRuleSetType.tp_methods = PyAutoRuleSet::methods;
    mcrfpydef::PyAutoRuleSetType.tp_getset = PyAutoRuleSet::getsetters;

    // Set up weakref support for all types that need it
    PyTimerType.tp_weaklistoffset = offsetof(PyTimerObject, weakreflist);
    PyUIFrameType.tp_weaklistoffset = offsetof(PyUIFrameObject, weakreflist);
    PyUICaptionType.tp_weaklistoffset = offsetof(PyUICaptionObject, weakreflist);
    PyUISpriteType.tp_weaklistoffset = offsetof(PyUISpriteObject, weakreflist);
    PyGridDataType.tp_weaklistoffset = offsetof(PyGridDataObject, weakreflist);
    mcrfpydef::PyUIGridViewType.tp_weaklistoffset = offsetof(PyUIGridViewObject, weakreflist);
    PyUIEntityType.tp_weaklistoffset = offsetof(PyUIEntityObject, weakreflist);
    PyUILineType.tp_weaklistoffset = offsetof(PyUILineObject, weakreflist);
    PyUICircleType.tp_weaklistoffset = offsetof(PyUICircleObject, weakreflist);
    PyUIArcType.tp_weaklistoffset = offsetof(PyUIArcObject, weakreflist);
    PyUIParticleEmitterType.tp_weaklistoffset = offsetof(PyUIParticleEmitterObject, weakreflist);
    PyViewport3DType.tp_weaklistoffset = offsetof(PyViewport3DObject, weakreflist);
    mcrfpydef::PyEntity3DType.tp_weaklistoffset = offsetof(PyEntity3DObject, weakreflist);
    mcrfpydef::PyModel3DType.tp_weaklistoffset = offsetof(PyModel3DObject, weakreflist);
    mcrfpydef::PyBillboardType.tp_weaklistoffset = offsetof(PyBillboardObject, weakreflist);
    mcrfpydef::PyMeshLayerType.tp_weaklistoffset = offsetof(PyMeshLayerObject, weakreflist);

    // #219 - Initialize PyLock context manager type
    if (PyLock::init() < 0) {
        std::cout << "ERROR: PyLock::init() failed" << std::endl;
        return NULL;
    }

    // Process exported types - PyType_Ready AND add to module
    int i = 0;
    auto t = exported_types[i];
    while (t != nullptr)
    {
        if (PyType_Ready(t) < 0) {
            std::cout << "ERROR: PyType_Ready failed for " << t->tp_name << std::endl;
            return NULL;
        }
        if (PyModule_AddType(m, t) < 0) {
            return NULL;
        }
        i++;
        t = exported_types[i];
    }

    // Process internal types - PyType_Ready only, NOT added to module (#189)
    i = 0;
    t = internal_types[i];
    while (t != nullptr)
    {
        if (PyType_Ready(t) < 0) {
            std::cout << "ERROR: PyType_Ready failed for " << t->tp_name << std::endl;
            return NULL;
        }
        // Note: NOT calling PyModule_AddType - these are internal-only types
        i++;
        t = internal_types[i];
    }

    // #361: "Grid" is an alias for GridView -- the SAME type object, not a subclass,
    // so isinstance() works in both directions and there is no MRO to explain.
    // It is NOT deprecated: now that GridData is a separate public type,
    // Grid(grid_size=...) is simply "a GridView that creates its own GridData" --
    // a constructor overload, not legacy behavior.
    if (PyModule_AddObjectRef(m, "Grid", (PyObject*)&mcrfpydef::PyUIGridViewType) < 0) {
        return NULL;
    }

    // #453: mcrfpy.TextureWarning
    McRFPy_API::texture_warning = PyErr_NewExceptionWithDoc("mcrfpy.TextureWarning",
        "Warns about the texture a grid draws with: drawn with no texture, so "
        "mcrfpy.default_texture was assigned; or a TileLayer was written a tile index "
        "above its texture's highest sprite index (it will not be rendered). Silence with "
        "warnings.simplefilter('ignore', mcrfpy.TextureWarning).",
        PyExc_UserWarning, NULL);
    if (!McRFPy_API::texture_warning) return NULL;
    if (PyModule_AddObjectRef(m, "TextureWarning", McRFPy_API::texture_warning) < 0) {
        return NULL;
    }

    // #812: mcrfpy.RenderWarning
    McRFPy_API::render_warning = PyErr_NewExceptionWithDoc("mcrfpy.RenderWarning",
        "Warns that something set on a drawable will not show in the frame: a Frame with a "
        "positive outline drawn on the render-to-texture path (clip_children with children, "
        "cache_subtree or a shader), whose texture is box-sized. Issued once per run. Silence "
        "with warnings.simplefilter('ignore', mcrfpy.RenderWarning).",
        PyExc_UserWarning, NULL);
    if (!McRFPy_API::render_warning) return NULL;
    if (PyModule_AddObjectRef(m, "RenderWarning", McRFPy_API::render_warning) < 0) {
        return NULL;
    }

    // Add default_font and default_texture to module
    // default_font and default_texture are module properties, loaded on first use (#451).

    // Add keyboard singleton (#160)
    mcrf::PyRef keyboard_instance(PyObject_CallNoArgs((PyObject*)&PyKeyboardType));
    if (!keyboard_instance || PyModule_AddObjectRef(m, "keyboard", keyboard_instance.get()) < 0) {
        return NULL;
    }

    // Add mouse singleton (#186)
    mcrf::PyRef mouse_instance(PyObject_CallNoArgs((PyObject*)&PyMouseType));
    if (!mouse_instance || PyModule_AddObjectRef(m, "mouse", mouse_instance.get()) < 0) {
        return NULL;
    }

    // Add the run-configuration singleton (#501)
    mcrf::PyRef config_instance(PyObject_CallNoArgs((PyObject*)&mcrfpydef::PyEngineConfigType));
    if (!config_instance || PyModule_AddObjectRef(m, "config", config_instance.get()) < 0) {
        return NULL;
    }

    // Add window singleton (#184). The same object Window.get() returns (#430).
    mcrf::PyRef window_instance(PyWindow::instance());
    if (!window_instance || PyModule_AddObjectRef(m, "window", window_instance.get()) < 0) {
        return NULL;
    }

    // #732 S1: what this build can do on this host
    mcrf::PyRef capabilities_instance(PyCapabilities::create());
    if (!capabilities_instance ||
        PyModule_AddObjectRef(m, "capabilities", capabilities_instance.get()) < 0) {
        return NULL;
    }

    // Add version string (#164)
    if (PyModule_AddStringConstant(m, "__version__", MCRFPY_VERSION) < 0) {
        return NULL;
    }

    // Add FOV enum class (uses Python's IntEnum) (#114). A failure here is fatal:
    // default_fov, Grid.fov and every fov= argument need the enum (#493).
    // mcrfpy.default_fov is a module property backed by PyFOV::default_fov.
    if (!PyFOV::create_enum_class(m)) {
        return NULL;
    }

    // The other enum classes. Each is required (#672): a failure fails the import.
    // Each create_enum_class adds its class to the module and returns it borrowed.
    // default_transition and default_transition_duration are module properties backed
    // by PyTransition::default_transition/default_duration.
    if (!PyTransition::create_enum_class(m)) return NULL;
    if (!PyEasing::create_enum_class(m)) return NULL;
    if (!PyTraversal::create_enum_class(m)) return NULL;      // BSP traversal order
    if (!PyKey::create_enum_class(m)) return NULL;            // keyboard input
    if (!PyMouseButton::create_enum_class(m)) return NULL;    // mouse input
    if (!PyInputState::create_enum_class(m)) return NULL;     // pressed/repeated/released
    if (!PyPerspective::create_enum_class(m)) return NULL;    // perspective_map values (#294)
    if (!PyHeuristic::create_enum_class(m)) return NULL;      // A* heuristics (#315)
    if (!PyAlignment::create_enum_class(m)) return NULL;      // child positioning
    if (!PyTextBaseline::create_enum_class(m)) return NULL;   // Caption anchoring (#478)
    if (!PyBehavior::create_enum_class(m)) return NULL;       // entity behaviors (#297)
    if (!PyTrigger::create_enum_class(m)) return NULL;        // step triggers (#298)

    // Add automation submodule, also in sys.modules so `import mcrfpy.automation` works
    mcrf::PyRef automation_module(McRFPy_Automation::init_automation_module());
    if (!automation_module) return NULL;
    if (PyModule_AddObjectRef(m, "automation", automation_module.get()) < 0) return NULL;
    if (PyDict_SetItemString(PyImport_GetModuleDict(), "mcrfpy.automation",
                             automation_module.get()) < 0) {
        return NULL;
    }

    // #592: mcrfpy.clipboard submodule, also in sys.modules so `import mcrfpy.clipboard` works
    mcrf::PyRef clipboard_module(PyClipboard::init_module());
    if (!clipboard_module) return NULL;
    if (PyModule_AddObjectRef(m, "clipboard", clipboard_module.get()) < 0) return NULL;
    if (PyDict_SetItemString(PyImport_GetModuleDict(), "mcrfpy.clipboard",
                             clipboard_module.get()) < 0) {
        return NULL;
    }

    // Note: mcrfpy.libtcod submodule removed in #215
    // - line() functionality replaced by mcrfpy.bresenham()
    // - compute_fov() redundant with Grid.compute_fov()

#ifdef __EMSCRIPTEN__
    // WASM: Monkeypatch builtins.open() so that writes to /save/ auto-sync IDBFS.
    // This makes `with open(path, 'w') as f: ...` persist transparently on web.
    if (PyRun_SimpleString(R"(
import builtins as _builtins
_mcrf_original_open = _builtins.open

class _McRF_SyncingFile:
    __slots__ = ('_file',)
    def __init__(self, f):
        object.__setattr__(self, '_file', f)
    def __getattr__(self, name):
        return getattr(self._file, name)
    def __enter__(self):
        self._file.__enter__()
        return self
    def __exit__(self, *args):
        result = self._file.__exit__(*args)
        import mcrfpy
        mcrfpy._sync_storage()
        return result
    def close(self):
        self._file.close()
        import mcrfpy
        mcrfpy._sync_storage()
    def __iter__(self):
        return iter(self._file)
    def __next__(self):
        return next(self._file)
    def writable(self):
        return self._file.writable()
    def readable(self):
        return self._file.readable()
    def seekable(self):
        return self._file.seekable()

def _mcrf_syncing_open(path, mode='r', *args, **kwargs):
    f = _mcrf_original_open(path, mode, *args, **kwargs)
    if any(c in mode for c in 'wxa+') and str(path).startswith('/save'):
        return _McRF_SyncingFile(f)
    return f

_builtins.open = _mcrf_syncing_open
del _builtins
)") != 0) {
        // PyRun_SimpleString prints the exception and clears it; say what failed.
        PyErr_SetString(PyExc_RuntimeError,
            "mcrfpy: installing the /save auto-sync open() patch failed (see the traceback above)");
        return NULL;
    }
#endif

    // #468: from here the engine may hold Python references, and must release them.
    mcrf::mark_python_alive();
    if (register_atexit_release() < 0) {
        return NULL;
    }
    mcrfpy_module_instance = Py_NewRef(m);
    return module.release();
}

// The engine's builtin modules, registered before either init path initializes Python.
static void register_builtin_modules()
{
    PyImport_AppendInittab("mcrfpy", &PyInit_mcrfpy);
#ifdef MCRF_TEST_HOOKS
    // #730: test-only builds; a module of its own, so mcrfpy is the same with or without it.
    PyImport_AppendInittab(mcrf::testhooks::MODULE_NAME, &mcrf::testhooks::PyInit);
#endif
}

// init_python - configure interpreter details here
#ifdef Py_GIL_DISABLED
// PyConfig.enable_gil for free-threaded builds: 1 (_PyConfig_GIL_ENABLE) unless
// MCRF_UNSAFE_NOGIL=1, which runs with the GIL disabled (0). mcrfpy is NOT
// audited for that -- the switch exists to measure what breaks (thread-safety
// stress tests, TSan), not for games. The isolated config ignores PYTHON_GIL.
static int mcrf_requested_gil_setting()
{
    const char* v = std::getenv("MCRF_UNSAFE_NOGIL");
    if (v && std::string(v) == "1") {
        std::cerr << "mcrogueface: MCRF_UNSAFE_NOGIL=1 -- running with the GIL DISABLED; "
                     "mcrfpy is not thread-safe without it (testing only)" << std::endl;
        return 0;  // _PyConfig_GIL_DISABLE
    }
    return 1;      // _PyConfig_GIL_ENABLE
}
#endif

#ifndef __EMSCRIPTEN__
// #505: the path handed to CPython as PyConfig.executable. getpath looks for pyvenv.cfg
// beside (or one directory above) this path, so it must be the UNRESOLVED launch path:
// ENV/bin/python is a symlink to the engine, and the resolved binary never sits in a venv.
// argv[0] made absolute lexically (like os.path.abspath); with no '/' it is searched on
// PATH as execvp did. Never realpath'd. With no usable argv[0] (empty, or a bare name not
// on PATH, as from exec with a made-up argv[0]) no venv can be found from it, so it is the
// real binary, as in CPython. Windows has no venv support (documented): the real binary.
static std::wstring launch_executable(const McRogueFaceConfig& config)
{
#ifdef _WIN32
    (void)config;
    return executable_filename();
#else
    namespace fs = std::filesystem;
    if (config.launch_argv0.empty()) return executable_filename();
    fs::path p(config.launch_argv0);
    if (config.launch_argv0.find('/') == std::string::npos) {
        const char* path_env = std::getenv("PATH");
        std::string dirs = path_env ? path_env : "";
        fs::path found;
        size_t start = 0;
        while (start <= dirs.size()) {
            size_t end = dirs.find(':', start);
            if (end == std::string::npos) end = dirs.size();
            fs::path dir = dirs.substr(start, end - start);
            if (dir.empty()) dir = ".";
            fs::path cand = dir / p;
            std::error_code ec;
            if (fs::is_regular_file(cand, ec) && access(cand.c_str(), X_OK) == 0) {
                found = cand;
                break;
            }
            start = end + 1;
        }
        if (found.empty()) return executable_filename();
        p = found;
    }
    if (p.is_relative()) p = fs::current_path() / p;
    return p.lexically_normal().wstring();
#endif
}

// #505: the engine's sibling E/venv/ is its equivalent of the base interpreter's
// site-packages, so a PEP 405 venv with include-system-site-packages = false (the default)
// does not see it. getpath only runs inside Py_InitializeFromConfig, so whether we run in a
// venv is known only afterwards: CPython's verdict is prefix != base_prefix, and the pyvenv.cfg
// it used is the one in prefix. Its include-system-site-packages key (which getpath doesn't
// report; site.py reads it the same way) decides whether the sibling row stays on sys.path.
static void isolate_from_sibling_venv(const std::filesystem::path& sibling_site_packages)
{
    mcrf::PyRef prefix(PyConfig_Get("prefix"));
    mcrf::PyRef base_prefix(PyConfig_Get("base_prefix"));
    if (!prefix || !base_prefix) { PyErr_Print(); std::exit(1); }
    int same = PyObject_RichCompareBool(prefix.get(), base_prefix.get(), Py_EQ);
    if (same < 0) { PyErr_Print(); std::exit(1); }
    if (same) return;  // not in a venv: the sibling row stays

    mcrf::PyRef venv_dir(PyOS_FSPath(prefix.get()));
    if (!venv_dir) { PyErr_Print(); std::exit(1); }
    std::ifstream in(std::filesystem::path(PyUnicode_AsUTF8(venv_dir.get())) / "pyvenv.cfg");
    std::string line;
    auto trim = [](std::string t) {
        t.erase(0, t.find_first_not_of(" \t\r"));
        t.erase(t.find_last_not_of(" \t\r") + 1);
        return t;
    };
    while (std::getline(in, line)) {
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = trim(line.substr(0, eq));
        std::string value = trim(line.substr(eq + 1));
        for (auto& c : key) c = (char)std::tolower((unsigned char)c);
        for (auto& c : value) c = (char)std::tolower((unsigned char)c);
        if (key == "include-system-site-packages" && value == "true") return;
    }

    PyObject* path = PySys_GetObject("path");  // borrowed
    if (!path || !PyList_Check(path)) { std::cerr << "mcrogueface: sys.path is not a list" << std::endl; std::exit(1); }
    mcrf::PyRef sibling(PyUnicode_FromString(sibling_site_packages.string().c_str()));
    if (!sibling) { PyErr_Print(); std::exit(1); }
    for (Py_ssize_t i = PyList_GET_SIZE(path) - 1; i >= 0; i--) {
        int eq = PyObject_RichCompareBool(PyList_GET_ITEM(path, i), sibling.get(), Py_EQ);
        if (eq < 0 || (eq && PySequence_DelItem(path, i) < 0)) { PyErr_Print(); std::exit(1); }
    }
}
#endif

// #505: CPython interpreter flags (-I -E -s -S -B -u -q -v -O -W -X) onto the PyConfig
// fields they mean. Both init paths call this, so the flags behave the same for
// -c/-m/--exec/scripts and for the game. The engine starts from an isolated config, so
// -I/-E/-s only restate what is already in force; they are set anyway so the config
// never contradicts the flag the user typed.
static PyStatus append_utf8(PyWideStringList* list, const std::string& value)
{
    wchar_t* wide = Py_DecodeLocale(value.c_str(), nullptr);
    if (!wide) return PyStatus_NoMemory();
    PyStatus status = PyWideStringList_Append(list, wide);
    PyMem_RawFree(wide);
    return status;
}

static PyStatus apply_interpreter_flags(PyConfig& pyconfig, const McRogueFaceConfig& config)
{
    if (config.isolated) pyconfig.isolated = 1;
    if (config.ignore_environment) pyconfig.use_environment = 0;
    if (config.no_user_site) pyconfig.user_site_directory = 0;
    if (config.no_site) pyconfig.site_import = 0;
    if (config.dont_write_bytecode) pyconfig.write_bytecode = 0;
    if (config.unbuffered) pyconfig.buffered_stdio = 0;
    if (config.quiet) pyconfig.quiet = 1;
    if (config.verbose) pyconfig.verbose = config.verbose;
    if (config.optimize) pyconfig.optimization_level = config.optimize;
    for (const auto& w : config.warnoptions) {
        PyStatus st = append_utf8(&pyconfig.warnoptions, w);
        if (PyStatus_Exception(st)) return st;
    }
    for (const auto& x : config.xoptions) {
        PyStatus st = append_utf8(&pyconfig.xoptions, x);
        if (PyStatus_Exception(st)) return st;
    }
    return PyStatus_Ok();
}

PyStatus init_python(const char *program_name, const McRogueFaceConfig& mcrf_config)
{
    PyStatus status;

    // Preconfig to establish locale
    PyPreConfig preconfig;
    PyPreConfig_InitIsolatedConfig(&preconfig);
    preconfig.utf8_mode = 1;

    status = Py_PreInitialize(&preconfig);
    if (PyStatus_Exception(status)) {
        Py_ExitStatusException(status);
    }

    PyConfig config;
    PyConfig_InitIsolatedConfig(&config);
    std::filesystem::path sibling_site_packages;  // #505: the sibling E/venv/ row, if on sys.path
#ifdef Py_GIL_DISABLED
    // mcrfpy declares Py_MOD_GIL_USED and is imported before any user code,
    // so the GIL would be re-enabled anyway; pin it explicitly instead of
    // emitting CPython's "GIL has been enabled" RuntimeWarning at startup.
    config.enable_gil = mcrf_requested_gil_setting();
#endif
    config.dev_mode = 0;

    status = apply_interpreter_flags(config, mcrf_config);
    if (PyStatus_Exception(status)) {
        Py_ExitStatusException(status);
    }

    // Configure UTF-8 for stdio
    PyConfig_SetString(&config, &config.stdio_encoding, L"UTF-8");
    PyConfig_SetString(&config, &config.stdio_errors, L"surrogateescape");
    config.configure_c_stdio = 1;

#ifdef __EMSCRIPTEN__
    // WASM: Use absolute paths in virtual filesystem
    PyConfig_SetString(&config, &config.executable, L"/mcrogueface");
    PyConfig_SetString(&config, &config.home, MCRF_PY_HOME_W);
    status = PyConfig_SetBytesString(&config, &config.program_name, "mcrogueface");

    // Set up module search paths for WASM
    config.module_search_paths_set = 1;
    const wchar_t* wasm_paths[] = {
        L"/scripts",
        MCRF_PY_HOME_W
    };
    for (auto s : wasm_paths) {
        status = PyWideStringList_Append(&config.module_search_paths, s);
        if (PyStatus_Exception(status)) {
            continue;
        }
    }
#else
    // Set sys.executable to the McRogueFace binary path
    // #505: executable is the unresolved launch path (so getpath finds a venv's pyvenv.cfg),
    // base_executable the real binary (so `venv` links to the engine, not to a venv).
    auto exe_filename = executable_filename();
    auto launch_exe = launch_executable(mcrf_config);
    PyConfig_SetString(&config, &config.executable, launch_exe.c_str());
    PyConfig_SetString(&config, &config.base_executable, exe_filename.c_str());

    PyConfig_SetBytesString(&config, &config.home,
        narrow_string(executable_path() + L"/lib/Python").c_str());

    status = PyConfig_SetBytesString(&config, &config.program_name,
                                     program_name);

    // Check for sibling venv/ directory (self-contained deployment)
    auto exe_dir = std::filesystem::path(executable_path());
    auto sibling_venv = exe_dir / "venv";
    if (std::filesystem::exists(sibling_venv)) {
        // Platform-specific site-packages path
#ifdef _WIN32
        auto site_packages = sibling_venv / "Lib" / "site-packages";
#else
        auto site_packages = sibling_venv / "lib" / MCRF_PY_STDLIB_DIRNAME / "site-packages";
#endif
        if (std::filesystem::exists(site_packages)) {
            // Prepend so venv packages take priority over bundled
            PyWideStringList_Insert(&config.module_search_paths, 0,
                                   site_packages.wstring().c_str());
            config.module_search_paths_set = 1;
            sibling_site_packages = site_packages;
        }
    }

    // under Windows, the search paths are correct; under Linux, they need manual insertion
#if __PLATFORM_SET_PYTHON_SEARCH_PATHS == 1
    if (!config.module_search_paths_set) {
        config.module_search_paths_set = 1;
    }

    // search paths for python libs/modules/scripts
    const wchar_t* str_arr[] = {
        L"/scripts",
        MCRF_PY_EXT_DIR_W,
        L"/lib/Python",
        L"/lib/Python/Lib"
        // Note: venv site-packages handled above via sibling_venv detection
    };


    for(auto s : str_arr) {
        status = PyWideStringList_Append(&config.module_search_paths, (executable_path() + s).c_str());
        if (PyStatus_Exception(status)) {
            continue;
        }
    }
#endif
#endif // __EMSCRIPTEN__

    status = Py_InitializeFromConfig(&config);
#ifndef __EMSCRIPTEN__  // no sibling venv on web: sibling_site_packages is never set
    if (!PyStatus_Exception(status) && !sibling_site_packages.empty()) {
        isolate_from_sibling_venv(sibling_site_packages);
    }
#endif

    PyConfig_Clear(&config);

    return status;
}

PyStatus McRFPy_API::init_python_with_config(const McRogueFaceConfig& config)
{
    // If Python is already initialized, just return success
    if (Py_IsInitialized()) {
        return PyStatus_Ok();
    }

    PyStatus status;

    // #378: pre-initialize in UTF-8 mode. Without this, the filesystem encoding falls
    // back to ASCII -- so open() with no explicit encoding= cannot read a UTF-8 file,
    // even though sys.getdefaultencoding() and the locale both say UTF-8. This is the
    // init path main.cpp uses; init_python() above has always done this correctly.
    PyPreConfig preconfig;
    PyPreConfig_InitIsolatedConfig(&preconfig);
    preconfig.utf8_mode = 1;

    status = Py_PreInitialize(&preconfig);
    if (PyStatus_Exception(status)) {
        return status;
    }

    PyConfig pyconfig;
    PyConfig_InitIsolatedConfig(&pyconfig);
    std::filesystem::path sibling_site_packages;  // #505: the sibling E/venv/ row, if on sys.path
#ifdef Py_GIL_DISABLED
    // mcrfpy declares Py_MOD_GIL_USED and is imported before any user code,
    // so the GIL would be re-enabled anyway; pin it explicitly instead of
    // emitting CPython's "GIL has been enabled" RuntimeWarning at startup.
    pyconfig.enable_gil = mcrf_requested_gil_setting();
#endif

    status = apply_interpreter_flags(pyconfig, config);
    if (PyStatus_Exception(status)) {
        return status;
    }

    // Configure UTF-8 for stdio
    PyConfig_SetString(&pyconfig, &pyconfig.stdio_encoding, L"UTF-8");
    PyConfig_SetString(&pyconfig, &pyconfig.stdio_errors, L"surrogateescape");
    pyconfig.configure_c_stdio = 1;

    // Set sys.executable to the McRogueFace binary path
    // #505: see init_python.
    auto exe_path = executable_filename();
#ifdef __EMSCRIPTEN__
    // Web has no launch path and no venv: executable is the engine, as before #505.
    PyConfig_SetString(&pyconfig, &pyconfig.executable, exe_path.c_str());
#else
    auto launch_exe = launch_executable(config);
    PyConfig_SetString(&pyconfig, &pyconfig.executable, launch_exe.c_str());
#endif
    PyConfig_SetString(&pyconfig, &pyconfig.base_executable, exe_path.c_str());

    // Set interactive mode (replaces deprecated Py_InspectFlag)
    if (config.interactive_mode) {
        pyconfig.inspect = 1;
    }

    // Don't modify sys.path based on script location (replaces PySys_SetArgvEx updatepath=0)
    pyconfig.safe_path = 1;

    // Construct Python argv from config (replaces deprecated PySys_SetArgvEx)
    // Python convention:
    //   - Script mode: argv[0] = script_path, argv[1:] = script_args
    //   - -c mode: argv[0] = "-c", argv[1:] = script_args
    //   - -m mode: argv[0] = module_name, argv[1:] = script_args
    //   - Interactive only: argv[0] = ""
    // #603: the arguments are the bytes the process was given. CPython decodes them
    // (PyConfig_SetBytesArgv -> Py_DecodeLocale; UTF-8 mode is in force from the
    // preconfig above, undecodable bytes become lone surrogates by surrogateescape),
    // exactly as python3 does. Widening them byte by byte here made every non-ASCII
    // byte an invalid wchar_t, and Py_InitializeFromConfig failed half way through.
    std::vector<std::string> argv_storage;

    if (!config.script_path.empty()) {
        argv_storage.push_back(config.script_path.string());
    } else if (!config.python_command.empty()) {
        argv_storage.push_back("-c");
    } else if (!config.python_module.empty()) {
        argv_storage.push_back(config.python_module);
    } else if (!config.exec_scripts.empty()) {
        // --exec mode: argv[0] = last exec script path so sys.argv[0] matches the running
        // script, mirroring normal Python script-mode behavior. Any script_args populated
        // via the `--` passthrough marker (see CommandLineParser) become argv[1:] so
        // fuzzers/libFuzzer can receive their flags through atheris.Setup(sys.argv, ...).
        argv_storage.push_back(config.exec_scripts.back().string());
    } else {
        // Interactive mode or no script: argv[0] = ""
        argv_storage.push_back("");
    }
    argv_storage.insert(argv_storage.end(), config.script_args.begin(), config.script_args.end());

    std::vector<char*> argv_ptrs;
    for (auto& s : argv_storage) {
        argv_ptrs.push_back(const_cast<char*>(s.c_str()));
    }

    status = PyConfig_SetBytesArgv(&pyconfig, (Py_ssize_t)argv_ptrs.size(), argv_ptrs.data());
    if (PyStatus_Exception(status)) {
        PyConfig_Clear(&pyconfig);
        return status;
    }

    // Set Python home to our bundled Python
#ifndef __EMSCRIPTEN__
    // Check if we're in a virtual environment (symlinked into a venv)
    // Skip for WASM builds - no filesystem access like this
    auto exe_wpath = executable_filename();
    auto exe_path_fs = std::filesystem::path(exe_wpath);
    auto exe_dir = exe_path_fs.parent_path();
    // #505: a PEP 405 venv is found by getpath from the launch path; site.py adds its
    // site-packages. Nothing to do here.

    // Check for sibling venv/ directory (self-contained deployment)
    auto sibling_venv = exe_dir / "venv";
    if (std::filesystem::exists(sibling_venv)) {
        // Platform-specific site-packages path
#ifdef _WIN32
        auto site_packages = sibling_venv / "Lib" / "site-packages";
#else
        auto site_packages = sibling_venv / "lib" / MCRF_PY_STDLIB_DIRNAME / "site-packages";
#endif
        if (std::filesystem::exists(site_packages)) {
            // Prepend so venv packages take priority over bundled
            PyWideStringList_Insert(&pyconfig.module_search_paths, 0,
                                   site_packages.wstring().c_str());
            pyconfig.module_search_paths_set = 1;
            sibling_site_packages = site_packages;
        }
    }
#endif // !__EMSCRIPTEN__
#ifdef __EMSCRIPTEN__
    // WASM: Use absolute paths in virtual filesystem
    PyConfig_SetString(&pyconfig, &pyconfig.home, MCRF_PY_HOME_W);

    // Set up module search paths for WASM
    pyconfig.module_search_paths_set = 1;
    const wchar_t* wasm_paths[] = {
        L"/scripts",
        MCRF_PY_HOME_W
    };
    for (auto s : wasm_paths) {
        status = PyWideStringList_Append(&pyconfig.module_search_paths, s);
        if (PyStatus_Exception(status)) {
            continue;
        }
    }
#else
    auto python_home = executable_path() + L"/lib/Python";
    PyConfig_SetString(&pyconfig, &pyconfig.home, python_home.c_str());

    // Set up module search paths
#if __PLATFORM_SET_PYTHON_SEARCH_PATHS == 1
    if (!pyconfig.module_search_paths_set) {
        pyconfig.module_search_paths_set = 1;
    }

    // search paths for python libs/modules/scripts
    const wchar_t* str_arr[] = {
        L"/scripts",
        MCRF_PY_EXT_DIR_W,
        L"/lib/Python",
        L"/lib/Python/Lib"
        // Note: venv site-packages handled above via sibling_venv detection
    };

    for(auto s : str_arr) {
        status = PyWideStringList_Append(&pyconfig.module_search_paths, (executable_path() + s).c_str());
        if (PyStatus_Exception(status)) {
            continue;
        }
    }
#endif
#endif // __EMSCRIPTEN__

    // Register mcrfpy module before initialization
    register_builtin_modules();

    status = Py_InitializeFromConfig(&pyconfig);
#ifndef __EMSCRIPTEN__  // no sibling venv on web: sibling_site_packages is never set
    if (!PyStatus_Exception(status) && !sibling_site_packages.empty()) {
        isolate_from_sibling_venv(sibling_site_packages);
    }
#endif
    PyConfig_Clear(&pyconfig);

    return status;
}

/*
void McRFPy_API::setSpriteTexture(int ti)
{
    int tx = ti % texture_width, ty = ti / texture_width;
    sprite.setTextureRect(mcrf::IntRect(
                tx * texture_size,
                ty * texture_size,
                texture_size, texture_size));
}
*/

// functionality
//void McRFPy_API::

void McRFPy_API::api_init_game(const McRogueFaceConfig& config) {

    // build API exposure before python initialization
    if (!Py_IsInitialized()) {
        register_builtin_modules();
        // use full path version of argv[0] from OS to init python
        PyStatus status = init_python(narrow_string(executable_filename()).c_str(), config);
        if (PyStatus_Exception(status)) {
            Py_ExitStatusException(status);  // #603: never run on a half-initialised interpreter
        }
    }

    //texture.loadFromFile("./assets/kenney_tinydungeon.png");
    //texture_size = 16, texture_width = 12, texture_height= 11;
    //texture_sprite_count = texture_width * texture_height;
    //texture.setSmooth(false);

    // Add default_font and default_texture to module
    McRFPy_API::mcrf_module = PyImport_ImportModule("mcrfpy");

    //sprite.setTexture(texture);
    //sprite.setScale(mcrf::Vector2f(4.0f, 4.0f));
    //setSpriteTexture(0);
}

void McRFPy_API::api_init(const McRogueFaceConfig& config) {
    // Initialize Python with proper argv constructed from config
    PyStatus status = init_python_with_config(config);
    if (PyStatus_Exception(status)) {
        Py_ExitStatusException(status);
    }
    
    McRFPy_API::mcrf_module = PyImport_ImportModule("mcrfpy");
    
    // For -m module execution, let Python handle it
    if (!config.python_module.empty() && config.python_module != "venv") {
        // Py_RunMain() will handle -m execution
        return;
    }
    
    // Execute based on mode - this is handled in main.cpp now
    // The actual execution logic is in run_python_interpreter()
    
}

std::filesystem::path McRFPy_API::executableDirectory()
{
    return std::filesystem::path(executable_path());
}

bool McRFPy_API::executeScript(std::string filename, bool main_script)
{
    std::string script_path_str;

#ifdef __EMSCRIPTEN__
    // WASM: Scripts are at /scripts/ in virtual filesystem
    if (filename.find('/') == std::string::npos) {
        // Simple filename - look in /scripts/
        script_path_str = "/scripts/" + filename;
    } else {
        script_path_str = filename;
    }
#else
    std::filesystem::path script_path(filename);

    // If the path is relative and the file doesn't exist, try resolving it relative to the executable
    if (script_path.is_relative() && !std::filesystem::exists(script_path)) {
        // Get the directory where the executable is located using platform-specific function
        std::wstring exe_dir_w = executable_path();
        std::filesystem::path exe_dir(exe_dir_w);

        // Try the script path relative to the executable directory
        std::filesystem::path resolved_path = exe_dir / script_path;
        if (std::filesystem::exists(resolved_path)) {
            script_path = resolved_path;
        }
    }
    script_path_str = script_path.string();
#endif

    std::string script_content;
    bool from_directory = false;
    if (!loadScriptFile(script_path_str, script_content, from_directory)) return false;

    // Like `python3 <path>`, the script's directory (a directory: the directory itself,
    // #580) is sys.path[0] while it runs, so it imports its siblings (#452, #709).
    int status = 0;
    if (setScriptDir(script_path_str, main_script) < 0) {
        PyErr_Print();
        status = -1;
    } else {
        status = runScriptSource(script_content, script_path_str);
    }
    if (status == 0) return true;
    // #581: the script raised (its traceback is printed; SystemExit never gets here, it
    // left through PyErr_Print). That fails the run exactly as an uncaught callback
    // exception does (#569): status 1, unless the user asked to continue or is at -i.
    signalCallbackException();
    return !shouldExit();
}

bool McRFPy_API::loadScriptFile(std::string& path, std::string& source, bool& from_directory)
{
    from_directory = false;
    std::error_code ec;
    const std::filesystem::path given(path);
    if (std::filesystem::is_directory(given, ec)) {
        const std::filesystem::path main_py = given / "__main__.py";
        if (!std::filesystem::is_regular_file(main_py, ec)) {
            std::cerr << "mcrogueface: can't find '__main__' module in '" << path << "'"
                      << std::endl;
            return false;
        }
        path = main_py.string();
        from_directory = true;
    }

    // Read into memory rather than PyRun_SimpleFile: a FILE* can't cross the MinGW/MSVC
    // CRT boundary. libstdc++ throws std::ios_failure from a failed read (EISDIR, EIO)
    // whatever the stream's exception mask, which is what aborted the engine in #580.
    errno = 0;
    std::ifstream file(path, std::ios::binary);
    if (!file.is_open()) {
        const int err = errno ? errno : ENOENT;
        std::cerr << "mcrogueface: can't open file '" << path << "': [Errno " << err << "] "
                  << strerror(err) << std::endl;
        return false;
    }
    try {
        source.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    } catch (const std::ios_base::failure&) {
        const int err = errno ? errno : EIO;
        std::cerr << "mcrogueface: can't read file '" << path << "': [Errno " << err << "] "
                  << strerror(err) << std::endl;
        return false;
    }
    return true;
}

int McRFPy_API::setScriptDir(const std::string& script_path, bool main_script)
{
#ifdef __EMSCRIPTEN__
    // The virtual filesystem has one scripts directory, /scripts, already on sys.path.
    (void)script_path;
    (void)main_script;
    return 0;
#else
    // executable_path() is the canonical binary location (through any symlink), so this
    // entry is the engine's own scripts/, which is only right when the script is there.
    const std::filesystem::path dir =
        std::filesystem::absolute(std::filesystem::path(script_path)).lexically_normal().parent_path();
    const std::filesystem::path exe_scripts = std::filesystem::path(executable_path()) / "scripts";

    PyObject* sys_path = PySys_GetObject("path");  // borrowed
    if (!sys_path || !PyList_Check(sys_path)) {
        PyErr_SetString(PyExc_RuntimeError, "sys.path is not a list");
        return -1;
    }
    mcrf::PyRef dir_str(PyUnicode_DecodeFSDefault(dir.string().c_str()));
    mcrf::PyRef exe_scripts_str(PyUnicode_DecodeFSDefault(exe_scripts.string().c_str()));
    if (!dir_str || !exe_scripts_str) return -1;

    if (!main_script) {
        // #709: --exec. In front, removing nothing; not twice in a row for two scripts
        // from one directory.
        if (PyList_GET_SIZE(sys_path) > 0) {
            const int same = PyObject_RichCompareBool(PyList_GET_ITEM(sys_path, 0),
                                                      dir_str.get(), Py_EQ);
            if (same < 0) return -1;
            if (same) return 0;
        }
        return PyList_Insert(sys_path, 0, dir_str.get());
    }

    const Py_ssize_t at = PySequence_Index(sys_path, exe_scripts_str.get());
    if (at < 0) {
        PyErr_Clear();
        return PyList_Insert(sys_path, 0, dir_str.get());
    }
    if (PyList_SetItem(sys_path, at, dir_str.get()) < 0) return -1;  // steals
    dir_str.release();
    if (at == 0) return 0;
    // Keep it first, as Python does.
    mcrf::PyRef entry(PySequence_GetItem(sys_path, at));
    if (!entry || PySequence_DelItem(sys_path, at) < 0) return -1;
    return PyList_Insert(sys_path, 0, entry.get());
#endif
}

int McRFPy_API::runScriptSource(const std::string& source, const std::string& path)
{
    PyObject* main_module = PyImport_AddModule("__main__");
    if (!main_module) {
        PyErr_Print();
        return -1;
    }
    PyObject* main_dict = PyModule_GetDict(main_module);
    if (mcrf::dict_steal(main_dict, "__file__", PyUnicode_DecodeFSDefault(path.c_str())) < 0) {
        PyErr_Print();
        return -1;
    }
    // Compiling under the real path is what puts it in tracebacks (PyRun_SimpleString
    // compiles as "<string>").
    mcrf::PyRef code(Py_CompileString(source.c_str(), path.c_str(), Py_file_input));
    if (!code) {
        PyErr_Print();
        return -1;
    }
    mcrf::PyRef result(PyEval_EvalCode(code.get(), main_dict, main_dict));
    if (!result) {
        PyErr_Print();   // exits the process on SystemExit, as PyRun_SimpleString does
        return -1;
    }
    return 0;
}

std::filesystem::path McRFPy_API::engineFontPath()
{
    return executableDirectory() / ENGINE_FONT;
}

std::shared_ptr<PyFont> McRFPy_API::defaultFont()
{
    if (!default_font) {
        auto font = std::make_shared<PyFont>(engineFontPath().string());
        if (!font->loaded()) return nullptr;  // not cached: a later use tries again (#648)
        default_font = font;
    }
    return default_font;
}

std::shared_ptr<PyFont> McRFPy_API::defaultFontOrRaise()
{
    auto font = defaultFont();
    if (!font) {
        PyErr_Format(PyExc_OSError,
                     "the engine font %s could not be loaded; reinstall McRogueFace, "
                     "or assign a Font to mcrfpy.default_font",
                     engineFontPath().string().c_str());
    }
    return font;
}

std::shared_ptr<PyTexture> McRFPy_API::defaultTexture()
{
    if (!default_texture) {
        if (!mcrf::require_display_py("the default texture (mcrfpy.default_texture)")) return nullptr;
        default_texture = std::make_shared<PyTexture>("assets/kenney_tinydungeon.png", 16, 16);
    }
    return default_texture;
}

void McRFPy_API::api_shutdown()
{
    // The engine's references (and the audio device, #400) are released by the atexit
    // callback release_python_references() (#468): Py_Finalize runs it after joining
    // non-daemon threads (which may still be using the engine) and before it clears
    // anything. sys.exit() reaches the same callback without coming through here.
    Py_Finalize();
}

void McRFPy_API::executePyString(std::string pycode)
{
    PyRun_SimpleString(pycode.c_str());
}

void McRFPy_API::REPL()
{
    PyRun_InteractiveLoop(stdin, "<stdin>");
}

void McRFPy_API::REPL_device(FILE * fp, const char *filename)
{
    PyRun_InteractiveLoop(fp, filename);
}

// python connection


/*
PyObject* McRFPy_API::_refreshFov(PyObject* self, PyObject* args) {
	for (auto e : McRFPy_API::entities.getEntities("player")) {
		e->cGrid->grid->refreshTCODsight(e->cGrid->x, e->cGrid->y);
	}
	Py_INCREF(Py_None);
    return Py_None;
}
*/

// Removed deprecated audio functions - use mcrfpy.Sound and mcrfpy.Music classes instead (#66)
// Removed deprecated player_input, computerTurn, playerTurn functions
// These were part of the old turn-based system that is no longer used

/*
PyObject* McRFPy_API::_camFollow(PyObject* self, PyObject* args) {
	PyObject* set_camfollow = NULL;
	//std::cout << "camFollow Parse Args" << std::endl;
	if (!PyArg_ParseTuple(args, "|O", &set_camfollow)) return NULL;
	//std::cout << "Parsed" << std::endl;
	if (set_camfollow == NULL) {
		// return value
		//std::cout << "null; Returning value " << McRFPy_API::do_camfollow << std::endl;
		Py_INCREF(McRFPy_API::do_camfollow ? Py_True : Py_False);
		return McRFPy_API::do_camfollow ? Py_True : Py_False;
	}
	//std::cout << "non-null; setting value" << std::endl;
	
	const int camfollow_truth = PyObject_IsTrue(set_camfollow);
	if (camfollow_truth < 0) return NULL;
	McRFPy_API::do_camfollow = camfollow_truth != 0;
	Py_INCREF(Py_None);
    return Py_None;
}
*/

// Internal use - called by PySceneClass_get_children()
PyObject* McRFPy_API::_sceneUI(PyObject* self, PyObject* args) {
    using namespace mcrfpydef;
	const char *scene_cstr;
	if (!PyArg_ParseTuple(args, "s", &scene_cstr)) return NULL;

    std::shared_ptr<Scene> scene = Resources::game->getSceneShared(scene_cstr);
    if (!scene || !scene->ui_elements)
    {
        PyErr_SetString(PyExc_RuntimeError, "No scene found by that name");
        return NULL;
    }
    // #430: one wrapper per scene, keyed on Scene::children_serial.
    // #183: scene_name tracks scene ownership (no owning drawable).
    return UICollection::pyobject_for(scene->children_serial, scene->ui_elements,
                                      nullptr, scene);
}

// Internal use - called by PySceneObject::activate()
PyObject* McRFPy_API::_setScene(PyObject* self, PyObject* args) {
	if (propagatePendingExit()) return NULL;  // #557
	const char* newscene;
	const char* transition_str = nullptr;
	float duration = 0.0f;
	
	// Parse arguments: scene name, optional transition type, optional duration
	if (!PyArg_ParseTuple(args, "s|sf", &newscene, &transition_str, &duration)) return NULL;
	
	// Map transition string to enum
	TransitionType transition_type = TransitionType::None;
	if (transition_str) {
		std::string trans(transition_str);
		if (trans == "fade") transition_type = TransitionType::Fade;
		else if (trans == "slide_left") transition_type = TransitionType::SlideLeft;
		else if (trans == "slide_right") transition_type = TransitionType::SlideRight;
		else if (trans == "slide_up") transition_type = TransitionType::SlideUp;
		else if (trans == "slide_down") transition_type = TransitionType::SlideDown;
	}
	
	try {
		game->changeScene(newscene, transition_type, duration);
	} catch (const std::runtime_error& e) {  // #451 no display; #755 a transition's targets
		PyErr_SetString(PyExc_RuntimeError, e.what());
		return NULL;
	}
    if (propagatePendingExit()) return NULL;  // #557
    Py_INCREF(Py_None);
    return Py_None;		
}

// #173: Get all timers as a tuple of Python Timer objects
PyObject* McRFPy_API::api_get_timers()
{
    if (!game) {
        return PyTuple_New(0);
    }

    std::vector<PyObject*> timer_objs;
    for (auto& pair : game->timers) {
        auto& timer = pair.second;
        if (!timer) continue;

        // The live wrapper, or (#180, orphaned timer) a new registered one
        PyObject* timer_obj = PyTimer::pyobject_for(timer);
        if (!timer_obj) {
            for (PyObject* o : timer_objs) Py_DECREF(o);
            return NULL;
        }
        timer_objs.push_back(timer_obj);
    }

    PyObject* tuple = PyTuple_New(timer_objs.size());
    if (!tuple) {
        for (PyObject* o : timer_objs) Py_DECREF(o);
        return NULL;
    }

    for (Py_ssize_t i = 0; i < static_cast<Py_ssize_t>(timer_objs.size()); i++) {
        // timer_objs already holds a new reference from PyTimer::pyobject_for()
        // PyTuple_SET_ITEM steals that reference, so no additional INCREF needed
        PyTuple_SET_ITEM(tuple, i, timer_objs[i]);
    }

    return tuple;
}

// Module-level animation collection accessor
PyObject* McRFPy_API::api_get_animations()
{
    auto& manager = AnimationManager::getInstance();
    const auto& animations = manager.getActiveAnimations();

    PyObject* tuple = PyTuple_New(animations.size());
    if (!tuple) return NULL;

    Py_ssize_t i = 0;
    for (const auto& anim : animations) {
        // Create a PyAnimation wrapper for each animation
        PyAnimationObject* pyAnim = (PyAnimationObject*)mcrfpydef::PyAnimationType.tp_alloc(&mcrfpydef::PyAnimationType, 0);
        if (pyAnim) {
            pyAnim->data = anim;
            PyTuple_SET_ITEM(tuple, i, (PyObject*)pyAnim);
        } else {
            // Failed to allocate - fill with None
            Py_INCREF(Py_None);
            PyTuple_SET_ITEM(tuple, i, Py_None);
        }
        i++;
    }

    return tuple;
}

// B7 (#395) - Driving a frame from inside mcrfpy.lock() is refused, loudly.
//
// A background thread holding the frame lock that calls step()/advance() re-enters
// runSimFrame(). If any other thread is waiting, the re-entered frame's closeWindow()
// waits for `active` to reach 0 -- and the caller's own hold is part of `active`, so
// it never can. The main thread is already parked in the outer frame's closeWindow()
// waiting on the same count. Nothing times out: FrameLock's condition variable has no
// deadline (that was #398). The process hangs with no error, no log line, and no
// stack to look at, and it presents as "the engine froze".
//
// Even in the one case that does NOT hang -- no other thread waiting, so hasWaiting()
// short-circuits the safe window -- the call still runs a whole simulation frame from
// a non-main thread while the main thread is parked mid-frame: timers, Scene.update(),
// animations, transitions, and currentFrame++ all execute off the clock's owner. That
// is the mutate-only rule (never drive a frame from inside the lock) violated in the
// exact way rule 1 exists to forbid, and its "success" is worse than the hang because
// it produces a plausible-looking trace with two frame bodies interleaved.
//
// So: raise. The two alternatives were both considered and both rejected.
//   * A silent no-op returns 0.0 to a caller that asked for time to pass. The world
//     does not advance, the trace merely looks sparse, and nothing says why -- the
//     same failure shape SimClock.advance() is explicitly contracted against.
//   * A re-entrancy guard that runs the frame but skips the safe window makes the
//     deadlock go away while leaving the off-thread frame body in place, i.e. it
//     hides the symptom of the thing that is actually wrong.
// A RuntimeError names the rule at the call site, in the offending thread, at the
// instant of the mistake. Fail Early.
//
// Note this cannot fire on the clock's owner (#411): mcrfpy.lock() is a no-op there, so
// the owner never becomes a holder and `with mcrfpy.lock(): mcrfpy.step()` in a SCRIPT
// (outside any frame) keeps working. Inside a timer or other callback step() is refused
// by the third check below (#551), lock or no lock.
//
// #411 - The second check: only the clock's owner may run a frame. Without it a thread
// that holds nothing could call step() while another thread (or the engine's own loop)
// was also running frames, and two frame bodies would run concurrently over one scene
// graph, timer map and animation manager -- a plausible return value and intermittent
// corruption. The lock check comes first so a holder is told about the lock, the rule it
// is actually breaking.
static bool frameAdvanceAllowed(const char* fname)
{
    if (python_references_released) {
        // #468: the scenes and timers are gone; only finalization code (a __del__) can
        // get here.
        PyErr_Format(PyExc_RuntimeError,
            "mcrfpy.%s() cannot run during interpreter shutdown: the engine has released "
            "its scenes and timers", fname);
        return false;
    }
    if (Resources::game->getFrameLock().heldByCurrentThread()) {
        PyErr_Format(PyExc_RuntimeError,
            "mcrfpy.%s() cannot be called while this thread holds mcrfpy.lock(): it would "
            "re-enter the frame the lock is synchronising with, and the frame cannot complete "
            "until this thread releases. Inside the lock, mutate only -- no frame advance, no "
            "I/O, no blocking wait. Compute outside the lock and apply inside it.",
            fname);
        return false;
    }
    if (!Resources::game->claimClock()) {
        if (PyErr_Occurred()) return false;   // could not even identify this thread
        PyErr_Format(PyExc_RuntimeError,
            "mcrfpy.%s() was called from a thread that does not drive the simulation clock. "
            "Exactly one thread runs frames: the first to call step()/advance() (or the main "
            "thread, once the engine's own loop is running), until that thread exits. Run "
            "frames from that thread, and hand work to it -- from other threads, apply changes "
            "inside `with mcrfpy.lock():` instead.",
            fname);
        return false;
    }
    // #551 - A frame is already running on this thread (a Timer, animation, input, scene or
    // trigger callback called us). It cannot be re-entered: the nested frame's timer pass
    // erased entries out from under the outer pass's iterator (segfault), or recursed
    // without end. One guard, here, on the frame entry point -- not one per callback.
    if (Resources::game->inFrame()) {
        PyErr_Format(PyExc_RuntimeError,
            "mcrfpy.%s() cannot be called from inside a running frame (a timer, animation, "
            "input, or scene callback): a frame is already in progress. Call it from outside "
            "the callbacks, or let the callback return and step again.",
            fname);
        return false;
    }
    return true;
}

// #153 - Headless simulation control
PyObject* McRFPy_API::_step(PyObject* self, PyObject* args) {
    if (propagatePendingExit()) return NULL;  // #557
    PyObject* dt_obj = Py_None;
    if (!PyArg_ParseTuple(args, "|O", &dt_obj)) return NULL;

    float dt;
    if (!game) {
        PyErr_SetString(PyExc_RuntimeError, "Game engine not initialized");
        return NULL;
    }
    if (dt_obj == Py_None) {
        // None means "advance to next event"
        dt = -1.0f;
    } else if (PyFloat_Check(dt_obj) || (PyLong_Check(dt_obj) && !PyBool_Check(dt_obj))) {
        double d = PyFloat_AsDouble(dt_obj);
        if (d == -1.0 && PyErr_Occurred()) return NULL;
        // Before this check a negative dt silently meant "next event" (the internal
        // sentinel), and NaN / inf / huge values hit an unchecked float->int cast that
        // wrapped the clock negative.
        if (!std::isfinite(d) || d < 0.0) {
            PyErr_SetString(PyExc_ValueError,
                "step() dt must be a finite number of seconds >= 0 (or None for the next event)");
            return NULL;
        }
        if (d * 1000.0 > static_cast<double>(INT_MAX - game->getSimulationTime())) {
            PyErr_SetString(PyExc_OverflowError,
                "step() dt would overflow the simulation clock (int milliseconds)");
            return NULL;
        }
        dt = static_cast<float>(d);
    } else {
        PyErr_SetString(PyExc_TypeError, "step() argument must be a float, int, or None");
        return NULL;
    }
    if (!frameAdvanceAllowed("step")) return NULL;

    float actual_dt = game->step(dt);
    if (exitPending()) {   // #557/#569: a callback raised; this frame has unwound
        raisePendingExit();
        return NULL;
    }
    return PyFloat_FromDouble(actual_dt);
}

// #396 - Bounded simulation advance with per-interval timer semantics
PyObject* McRFPy_API::_advance(PyObject* self, PyObject* args) {
    if (propagatePendingExit()) return NULL;  // #557
    PyObject* ms_obj = nullptr;
    if (!PyArg_ParseTuple(args, "O", &ms_obj)) return NULL;

    // Milliseconds, integer only. Deliberately NOT accepting a float: step() takes float
    // seconds, and silently reinterpreting advance(1.0) as one millisecond would be a
    // trap. The simulation clock is integer milliseconds; keep the argument in its units.
    if (!PyLong_Check(ms_obj) || PyBool_Check(ms_obj)) {
        PyErr_SetString(PyExc_TypeError,
            "advance() argument must be an int number of MILLISECONDS "
            "(step() is the one that takes float seconds)");
        return NULL;
    }

    long ms = PyLong_AsLong(ms_obj);
    if (ms == -1 && PyErr_Occurred()) return NULL;

    if (ms < 0) {
        PyErr_SetString(PyExc_ValueError, "advance() milliseconds must be >= 0; the simulation clock does not run backwards");
        return NULL;
    }
    if (!game) {
        PyErr_SetString(PyExc_RuntimeError, "Game engine not initialized");
        return NULL;
    }
    if (ms > INT_MAX - game->getSimulationTime()) {
        PyErr_SetString(PyExc_OverflowError, "advance() milliseconds would overflow the simulation clock (int milliseconds)");
        return NULL;
    }
    if (!frameAdvanceAllowed("advance")) return NULL;

    long advanced = game->advance(static_cast<int>(ms));
    if (exitPending()) {   // #557
        raisePendingExit();
        return NULL;
    }
    return PyLong_FromLong(advanced);
}

PyObject* McRFPy_API::_exit(PyObject* self, PyObject* args) {
    game->quit();
    Py_INCREF(Py_None);
    return Py_None;
}

PyObject* McRFPy_API::_setScale(PyObject* self, PyObject* args) {
	float multiplier;
	if (!PyArg_ParseTuple(args, "f", &multiplier)) return NULL;
    if (multiplier < 0.2 || multiplier > 4)
    {
        PyErr_SetString(PyExc_ValueError, "Window scale must be between 0.2 and 4");
        return NULL;
    }
    game->setWindowScale(multiplier);
    Py_INCREF(Py_None);
    return Py_None;
}

void McRFPy_API::markSceneNeedsSort() {
    // Mark every shown scene (#732 S5a: each window's) as needing a z_index sort
    for (size_t i = 0; i < game->windowCount(); ++i) {
        auto* pyscene = dynamic_cast<PyScene*>(game->currentScene(game->windowAt(i)));
        if (pyscene && pyscene->ui_elements) pyscene->ui_elements_need_sort = true;
    }
}

// Helper function to check if a name matches a pattern with wildcards
static bool name_matches_pattern(const std::string& name, const std::string& pattern) {
    if (pattern.find('*') == std::string::npos) {
        // No wildcards, exact match
        return name == pattern;
    }
    
    // Simple wildcard matching - * matches any sequence
    size_t name_pos = 0;
    size_t pattern_pos = 0;
    
    while (pattern_pos < pattern.length() && name_pos < name.length()) {
        if (pattern[pattern_pos] == '*') {
            // Skip consecutive stars
            while (pattern_pos < pattern.length() && pattern[pattern_pos] == '*') {
                pattern_pos++;
            }
            if (pattern_pos == pattern.length()) {
                // Pattern ends with *, matches rest of name
                return true;
            }
            
            // Find next non-star character in pattern
            char next_char = pattern[pattern_pos];
            while (name_pos < name.length() && name[name_pos] != next_char) {
                name_pos++;
            }
        } else if (pattern[pattern_pos] == name[name_pos]) {
            pattern_pos++;
            name_pos++;
        } else {
            return false;
        }
    }
    
    // Skip trailing stars in pattern
    while (pattern_pos < pattern.length() && pattern[pattern_pos] == '*') {
        pattern_pos++;
    }
    
    return pattern_pos == pattern.length() && name_pos == name.length();
}

// Also search Grid entities (forward-declared: find_in_collection recurses
// into grid children via GridData, and the two helpers are mutually called).
static void find_in_grid_entities(GridData* grid, const std::string& pattern,
                                bool find_all, PyObject* results);

// Helper to recursively search a collection for named elements.
// visited_grids: #359 - N views can share ONE GridData (split-screen/minimap).
// asGridData() returns the same GridData* from each of them, so without this set
// the shared grid's entities and overlay children are walked (and appended) once
// per view -- findAll() would return N duplicate wrappers for the same object.
static void find_in_collection(std::vector<std::shared_ptr<UIDrawable>>* collection, const std::string& pattern,
                             bool find_all, PyObject* results,
                             std::unordered_set<GridData*>& visited_grids) {
    if (!collection) return;

    for (auto& drawable : *collection) {
        if (PyErr_Occurred()) return;  // a nested search failed
        if (!drawable) continue;
        
        // Check this element's name
        if (name_matches_pattern(drawable->name, pattern)) {
            // #369: go through the cache-aware converter so find() returns the caller's
            // existing wrapper (and Python subclass), not a fresh identity-less one.
            PyObject* py_obj = UIDrawable::pyobject_for(drawable);
            if (py_obj == Py_None) {
                Py_DECREF(py_obj);
                py_obj = nullptr;
            } else if (!py_obj) {
                return;  // conversion failed: leave the error set for the caller (#430)
            }

            if (py_obj) {
                if (find_all) {
                    PyList_Append(results, py_obj);
                    Py_DECREF(py_obj);
                } else {
                    // For find (not findAll), we store in results and return early
                    PyList_Append(results, py_obj);
                    Py_DECREF(py_obj);
                    return;
                }
            }
        }
        
        // Recursively search in Frame children
        if (isFrameKind(drawable->derived_type())) {
            auto frame = std::static_pointer_cast<UIFrame>(drawable);
            find_in_collection(frame->children.get(), pattern, find_all, results, visited_grids);
            if (!find_all && PyList_Size(results) > 0) {
                return;  // Found one, stop searching
            }
        }

        // #364 - A grid's overlay children belong to the VIEW, so they are searched
        // per view and NOT deduplicated: two views over one GridData hold different
        // children, and each must be visited.
        if (drawable->derived_type() == PyObjectsEnum::UIGRIDVIEW) {
            auto view = std::static_pointer_cast<UIGridView>(drawable);
            find_in_collection(view->children.get(), pattern, find_all, results, visited_grids);
            if (!find_all && PyList_Size(results) > 0) {
                return;
            }
        }

        // #357 - Recursively search a grid's entities. Dispatch via asGridData()
        // (#355), not derived_type(): a real mcrfpy.Grid() is a UIGridView
        // (PyObjectsEnum::UIGRIDVIEW), so gating on UIGRID here would be
        // structurally unreachable again.
        // #359 - entities are shared world content, so visit each GridData exactly
        // once per search: several views may point at the same data.
        if (GridData* gd = drawable->asGridData()) {
            if (visited_grids.insert(gd).second) {
                find_in_grid_entities(gd, pattern, find_all, results);
                if (!find_all && PyList_Size(results) > 0) {
                    return;
                }
            }
        }
    }
}

static void find_in_grid_entities(GridData* grid, const std::string& pattern,
                                bool find_all, PyObject* results) {
    if (!grid || !grid->entities) return;

    for (auto& entity : *grid->entities) {
        if (!entity) continue;

        // Entities delegate name to their sprite
        if (name_matches_pattern(entity->sprite.name, pattern)) {
            // #266/#430: the cache-aware converter returns the caller's existing
            // wrapper (and Python subclass), never a fresh identity-less one.
            mcrf::PyRef py_obj(mcrf::to_python(entity));
            if (!py_obj || PyList_Append(results, py_obj.get()) < 0) return;  // error set
            if (!find_all) return;
        }
    }
}

PyObject* McRFPy_API::_find(PyObject* self, PyObject* args) {
    const char* name;
    const char* scene_name = nullptr;
    
    if (!PyArg_ParseTuple(args, "s|s", &name, &scene_name)) {
        return NULL;
    }
    
    PyObject* results = PyList_New(0);
    
    // Get the UI elements to search
    std::shared_ptr<std::vector<std::shared_ptr<UIDrawable>>> ui_elements;
    if (scene_name) {
        // Search specific scene
        ui_elements = game->scene_ui(scene_name);
        if (!ui_elements) {
            PyErr_Format(PyExc_ValueError, "Scene '%s' not found", scene_name);
            Py_DECREF(results);
            return NULL;
        }
    } else {
        // Search current scene
        Scene* current = game->currentScene();
        if (!current) {
            PyErr_SetString(PyExc_RuntimeError, "No current scene");
            Py_DECREF(results);
            return NULL;
        }
        ui_elements = current->ui_elements;
    }
    
    // Search the scene's UI elements. find_in_collection recurses into a
    // grid's entities and overlay children via asGridData() (#355/#357).
    std::unordered_set<GridData*> visited_grids;  // #359 - shared GridData visited once
    find_in_collection(ui_elements.get(), name, false, results, visited_grids);
    if (PyErr_Occurred()) {
        Py_DECREF(results);
        return NULL;
    }

    // Return the first result or None
    if (PyList_Size(results) > 0) {
        PyObject* result = PyList_GetItem(results, 0);
        Py_INCREF(result);
        Py_DECREF(results);
        return result;
    }
    
    Py_DECREF(results);
    Py_RETURN_NONE;
}

PyObject* McRFPy_API::_findAll(PyObject* self, PyObject* args) {
    const char* pattern;
    const char* scene_name = nullptr;
    
    if (!PyArg_ParseTuple(args, "s|s", &pattern, &scene_name)) {
        return NULL;
    }
    
    PyObject* results = PyList_New(0);
    
    // Get the UI elements to search
    std::shared_ptr<std::vector<std::shared_ptr<UIDrawable>>> ui_elements;
    if (scene_name) {
        // Search specific scene
        ui_elements = game->scene_ui(scene_name);
        if (!ui_elements) {
            PyErr_Format(PyExc_ValueError, "Scene '%s' not found", scene_name);
            Py_DECREF(results);
            return NULL;
        }
    } else {
        // Search current scene
        Scene* current = game->currentScene();
        if (!current) {
            PyErr_SetString(PyExc_RuntimeError, "No current scene");
            Py_DECREF(results);
            return NULL;
        }
        ui_elements = current->ui_elements;
    }
    
    // Search the scene's UI elements. find_in_collection recurses into a
    // grid's entities and overlay children via asGridData() (#355/#357).
    std::unordered_set<GridData*> visited_grids;  // #359 - shared GridData visited once
    find_in_collection(ui_elements.get(), pattern, true, results, visited_grids);
    if (PyErr_Occurred()) {
        Py_DECREF(results);
        return NULL;
    }

    return results;
}

// #394 -- seed the engine's internal random streams from Python.
//
// Deliberately strict about range: std::mt19937 takes a 32-bit seed, so silently
// truncating 2**32 to 0 would make two "different" seeds produce identical runs and
// nothing would report it. An out-of-range seed raises instead.
PyObject* McRFPy_API::_setRandomSeed(PyObject* self, PyObject* args) {
    PyObject* seed_obj = nullptr;
    if (!PyArg_ParseTuple(args, "O", &seed_obj)) {
        return NULL;
    }
    // Reject bool explicitly: PyLong_Check(True) is true, and set_random_seed(True)
    // is far more likely to be a mistake than a request to seed with 1.
    if (PyBool_Check(seed_obj) || !PyLong_Check(seed_obj)) {
        PyErr_Format(PyExc_TypeError, "seed must be an integer, got %s",
                     Py_TYPE(seed_obj)->tp_name);
        return NULL;
    }

    int overflow = 0;
    long long value = PyLong_AsLongLongAndOverflow(seed_obj, &overflow);
    if (value == -1 && PyErr_Occurred()) {
        return NULL;
    }
    if (overflow != 0 || value < 0 || value > 0xFFFFFFFFLL) {
        PyErr_SetString(PyExc_ValueError,
            "seed must be in [0, 4294967295] (an unsigned 32-bit integer)");
        return NULL;
    }

    mcrf::EngineRandom::setSeed(static_cast<uint32_t>(value));
    Py_RETURN_NONE;
}

PyObject* McRFPy_API::_getRandomSeed(PyObject* self, PyObject* args) {
    // seed() materialises and records a seed if none was set, so this always
    // reports the number actually in use -- never a placeholder, never None.
    return PyLong_FromUnsignedLong(mcrf::EngineRandom::seed());
}

PyObject* McRFPy_API::_getMetrics(PyObject* self, PyObject* args) {
    // Create a dictionary with metrics
    PyObject* dict = PyDict_New();
    if (!dict) return NULL;
    bool ok = true;  // #413: dict_steal() owns each value

    // Add frame time metrics
    ok &= mcrf::dict_steal(dict, "frame_time", PyFloat_FromDouble(game->metrics.frameTime)) == 0;
    ok &= mcrf::dict_steal(dict, "avg_frame_time", PyFloat_FromDouble(game->metrics.avgFrameTime)) == 0;
    ok &= mcrf::dict_steal(dict, "fps", PyLong_FromLong(game->metrics.fps)) == 0;

    // #341: report the last COMPLETED frame's per-frame values, not the live
    // accumulators. Python callbacks run before render(), and the accumulators are
    // zeroed at the top of the frame -- so reading them live always returned 0.
    const auto& pub = game->metrics.published;

    // Add draw call metrics
    ok &= mcrf::dict_steal(dict, "draw_calls", PyLong_FromLong(pub.drawCalls)) == 0;
    ok &= mcrf::dict_steal(dict, "ui_elements", PyLong_FromLong(pub.uiElements)) == 0;
    ok &= mcrf::dict_steal(dict, "visible_elements", PyLong_FromLong(pub.visibleElements)) == 0;

    // #144 - Add detailed timing breakdown (in milliseconds)
    ok &= mcrf::dict_steal(dict, "grid_render_time", PyFloat_FromDouble(pub.gridRenderTime)) == 0;
    ok &= mcrf::dict_steal(dict, "entity_render_time", PyFloat_FromDouble(pub.entityRenderTime)) == 0;
    ok &= mcrf::dict_steal(dict, "fov_overlay_time", PyFloat_FromDouble(pub.fovOverlayTime)) == 0;
    ok &= mcrf::dict_steal(dict, "python_time", PyFloat_FromDouble(pub.pythonScriptTime)) == 0;
    ok &= mcrf::dict_steal(dict, "animation_time", PyFloat_FromDouble(pub.animationTime)) == 0;

    // #144 - Add grid-specific metrics
    ok &= mcrf::dict_steal(dict, "grid_cells_rendered", PyLong_FromLong(pub.gridCellsRendered)) == 0;
    // #536: layer chunk textures repainted (dirty and in view), summed over layers.
    ok &= mcrf::dict_steal(dict, "grid_chunks_repainted", PyLong_FromLong(pub.gridChunksRepainted)) == 0;
    // #618: heightmap terrain chunk/cull stats, summed over the Viewport3Ds of the last rendered frame
    ok &= mcrf::dict_steal(dict, "mesh_terrain_draws", PyLong_FromLong(pub.meshTerrainDraws)) == 0;
    ok &= mcrf::dict_steal(dict, "mesh_chunks_total", PyLong_FromLong(pub.meshChunksTotal)) == 0;
    ok &= mcrf::dict_steal(dict, "mesh_chunks_visible", PyLong_FromLong(pub.meshChunksVisible)) == 0;
    ok &= mcrf::dict_steal(dict, "mesh_chunks_culled", PyLong_FromLong(pub.meshChunksCulled)) == 0;
    // #619: voxel layer GPU uploads, cumulative since process start (all viewports).
    ok &= mcrf::dict_steal(dict, "voxel_uploads", PyLong_FromUnsignedLongLong(mcrf::VoxelUploadStats::uploads.load())) == 0;
    ok &= mcrf::dict_steal(dict, "voxel_upload_bytes", PyLong_FromUnsignedLongLong(mcrf::VoxelUploadStats::bytes.load())) == 0;
    ok &= mcrf::dict_steal(dict, "voxel_buffer_reallocations", PyLong_FromUnsignedLongLong(mcrf::VoxelUploadStats::reallocations.load())) == 0;
    ok &= mcrf::dict_steal(dict, "voxel_grids_drawn", PyLong_FromUnsignedLongLong(mcrf::VoxelUploadStats::gridsDrawn.load())) == 0;
    ok &= mcrf::dict_steal(dict, "entities_rendered", PyLong_FromLong(pub.entitiesRendered)) == 0;
    ok &= mcrf::dict_steal(dict, "total_entities", PyLong_FromLong(pub.totalEntities)) == 0;

    // Add general metrics
    ok &= mcrf::dict_steal(dict, "current_frame", PyLong_FromLong(game->getFrame())) == 0;
    // #535 - FrameLock observability: counts, so tests and embedders can reason about
    // contention (admissions per window, waiters per frame) without wall-clock budgets.
    ok &= mcrf::dict_steal(dict, "lock_waiting", PyLong_FromLong(game->getFrameLock().waitingCount())) == 0;
    ok &= mcrf::dict_steal(dict, "lock_windows", PyLong_FromUnsignedLongLong(game->getFrameLock().windowsOpened())) == 0;
    ok &= mcrf::dict_steal(dict, "lock_admissions", PyLong_FromUnsignedLongLong(game->getFrameLock().admissions())) == 0;
    ok &= mcrf::dict_steal(dict, "runtime", PyFloat_FromDouble(game->runtime.elapsedSeconds())) == 0;

    // #396 - The SIMULATION clock, in integer milliseconds. The _ms suffix is deliberate:
    // the sibling "runtime" key is float SECONDS, and mistaking one for the other is the
    // exact confusion this key exists to end. The two are different clocks, not different
    // units of one -- runtime is wall clock and keeps ticking while a headless script
    // thinks about its next move; simulation_time_ms is the
    // deterministic counter that only step()/advance() move, and the one timers run on in
    // headless mode. Exposed here rather than as a parallel API so there is one place to
    // ask the engine what time it is.
    ok &= mcrf::dict_steal(dict, "simulation_time_ms", PyLong_FromLong(game->getSimulationTime())) == 0;
    // #440: Sound/Music objects alive, and how many of them playback is keeping alive.
    ok &= mcrf::dict_steal(dict, "audio_sources", PyLong_FromSize_t(mcrf::audio::live_count())) == 0;
    ok &= mcrf::dict_steal(dict, "audio_playing", PyLong_FromSize_t(mcrf::audio::retained_count())) == 0;

    if (!ok) {
        Py_DECREF(dict);
        return NULL;
    }
    return dict;
}

PyObject* McRFPy_API::_setDevConsole(PyObject* self, PyObject* args) {
    int enabled;
    if (!PyArg_ParseTuple(args, "p", &enabled)) {  // "p" for boolean predicate
        return NULL;
    }

    if (!game) {
        PyErr_SetString(PyExc_RuntimeError, "set_dev_console: no engine");
        return NULL;
    }
    game->setDevToolsEnabled(enabled != 0);
    Py_RETURN_NONE;
}

// #215: Bresenham line algorithm implementation
// Helper to extract (x, y) from tuple, list, or Vector
static bool extract_point(PyObject* obj, int* x, int* y, const char* arg_name) {
    // The integer position helper: a Vector or a 2-sequence of numbers, floats floored, nan/inf
    // ValueError, out of int range OverflowError, anything else a TypeError naming the argument.
    return PyPosition_FromObjectInt(obj, x, y, arg_name);
}

PyObject* McRFPy_API::_bresenham(PyObject* self, PyObject* args, PyObject* kwargs) {
    static const char* kwlist[] = {"start", "end", "include_start", "include_end", NULL};
    PyObject* start_obj = NULL;
    PyObject* end_obj = NULL;
    int include_start = 1;  // Default: True
    int include_end = 1;    // Default: True

    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "OO|pp",
                                     const_cast<char**>(kwlist),
                                     &start_obj, &end_obj,
                                     &include_start, &include_end)) {
        return NULL;
    }

    int x1, y1, x2, y2;
    if (!extract_point(start_obj, &x1, &y1, "start")) return NULL;
    if (!extract_point(end_obj, &x2, &y2, "end")) return NULL;
    // libtcod's line walker computes the deltas in int
    if (std::llabs((long long)x2 - x1) > INT_MAX || std::llabs((long long)y2 - y1) > INT_MAX) {
        PyErr_SetString(PyExc_OverflowError, "start and end are too far apart: their difference must fit in a C int");
        return NULL;
    }

    // Build result list using TCOD's Bresenham implementation
    PyObject* result = PyList_New(0);
    if (!result) return NULL;

    // Add start point if requested
    if (include_start) {
        PyObject* pos = Py_BuildValue("(ii)", x1, y1);
        if (!pos) { Py_DECREF(result); return NULL; }
        PyList_Append(result, pos);
        Py_DECREF(pos);
    }

    // Use TCOD's line algorithm for intermediate points
    TCODLine::init(x1, y1, x2, y2);
    int x, y;

    // Step through the line - TCODLine::step returns false until reaching endpoint
    while (!TCODLine::step(&x, &y)) {
        // Skip start point (already handled above if include_start)
        if (x == x1 && y == y1) continue;
        // Skip end point (handle below based on include_end)
        if (x == x2 && y == y2) continue;

        PyObject* pos = Py_BuildValue("(ii)", x, y);
        if (!pos) { Py_DECREF(result); return NULL; }
        PyList_Append(result, pos);
        Py_DECREF(pos);
    }

    // Add end point if requested (and it's different from start)
    if (include_end && (x1 != x2 || y1 != y2)) {
        PyObject* pos = Py_BuildValue("(ii)", x2, y2);
        if (!pos) { Py_DECREF(result); return NULL; }
        PyList_Append(result, pos);
        Py_DECREF(pos);
    }

    return result;
}

// Benchmark logging implementation (#104)
PyObject* McRFPy_API::_startBenchmark(PyObject* self, PyObject* args) {
    try {
        // Warn if in headless mode - benchmark frames are only recorded by the game loop
        if (game && game->isHeadless()) {
            PyErr_WarnEx(PyExc_UserWarning,
                "Benchmark started in headless mode. Note: step() and screenshot() do not "
                "record benchmark frames. The benchmark API captures per-frame data from the "
                "game loop, which is bypassed when using step()-based simulation control. "
                "For headless performance measurement, use Python's time module instead.", 1);
        }
        g_benchmarkLogger.start();
        Py_RETURN_NONE;
    } catch (const std::runtime_error& e) {
        PyErr_SetString(PyExc_RuntimeError, e.what());
        return NULL;
    }
}

PyObject* McRFPy_API::_endBenchmark(PyObject* self, PyObject* args) {
    try {
        std::string filename = g_benchmarkLogger.end();
        return PyUnicode_FromString(filename.c_str());
    } catch (const std::runtime_error& e) {
        PyErr_SetString(PyExc_RuntimeError, e.what());
        return NULL;
    }
}

PyObject* McRFPy_API::_logBenchmark(PyObject* self, PyObject* args) {
    const char* message;
    if (!PyArg_ParseTuple(args, "s", &message)) {
        return NULL;
    }

    try {
        g_benchmarkLogger.log(message);
        Py_RETURN_NONE;
    } catch (const std::runtime_error& e) {
        PyErr_SetString(PyExc_RuntimeError, e.what());
        return NULL;
    }
}

bool McRFPy_API::deferCallbackError(const char* what) {
    // Outside a frame there is nothing to unwind to: callbacks fired from a script's own
    // top level (scene.activate() ...) keep the old behaviour -- a SystemExit exits right
    // there, any other exception is printed (print_callback_error).
    if (!game || !game->inFrame()) return false;
    const bool is_exit = PyErr_ExceptionMatches(PyExc_SystemExit);
    // #730: the developer console never ends the run. A callback its code caused is kept for
    // the console run (re-raised into its code by a synchronous dispatcher, else reported when
    // the run returns), whatever exit_on_exception says; with one already pending it is printed
    // by the caller, into the console's sys.stderr.
    const bool for_console = !is_exit && mcrf::PyExec::runningOnThisThread();
    if (for_console && pending_callback_exc) return false;
    // Continue mode (#569): read at the time of the exception, so a host that flips
    // mcrfpy.config.exit_on_exception at runtime is respected.
    if (!is_exit && !for_console && !game->getConfig().exit_on_exception) return false;
    PyObject* exc = PyErr_GetRaisedException();
    if (!exc) return false;
    if (is_exit) {
        PyException_SetTraceback(exc, Py_None);
    } else if (what) {
        // PEP 678: say where it came from; the traceback alone shows only the callback.
        // "a Timer", "an AnimationChain step": the article follows the type name (#797).
        const bool vowel = what[0] && std::strchr("AEIOUaeiou", what[0]);
        mcrf::PyRef note(PyUnicode_FromFormat("raised in %s %s callback run by the engine",
                                              vowel ? "an" : "a", what));
        mcrf::PyRef r(note ? PyObject_CallMethod(exc, "add_note", "O", note.get()) : nullptr);
        if (!r) PyErr_FormatUnraisable("Exception ignored while adding a note to a %s callback's exception", what);
    }
    if (pending_callback_exc) {
        Py_DECREF(exc);   // the first one wins: the frame stops dispatching after it
    } else {
        pending_callback_exc = exc;
        pending_for_console = for_console;
    }
    return true;
}

PyObject* McRFPy_API::takeConsoleCallbackError() {
    if (!pending_callback_exc || !pending_for_console) return nullptr;
    PyObject* exc = pending_callback_exc;
    pending_callback_exc = nullptr;
    pending_for_console = false;
    return exc;
}

bool McRFPy_API::exitPending() { return pending_callback_exc != nullptr; }

bool McRFPy_API::pendingIsSystemExit() {
    return pending_callback_exc &&
           PyErr_GivenExceptionMatches(pending_callback_exc, PyExc_SystemExit);
}

bool McRFPy_API::propagatePendingExit() {
    if (!pending_callback_exc) return false;
    // Only the thread that runs the frame acts on it. An exception raised by a callback
    // dispatched for another thread (one holding mcrfpy.lock() that called automation.*)
    // stays pending for the clock owner, which acts on it when its frame unwinds: raising
    // it here would just end that thread (Python's rule for SystemExit off the main thread).
    if (!game || !game->ownsClock()) return false;
    raisePendingExit();
    return true;
}

void McRFPy_API::raisePendingExit() {
    PyObject* exc = pending_callback_exc;
    pending_callback_exc = nullptr;
    pending_for_console = false;
    PyErr_SetRaisedException(exc);   // steals
}

void McRFPy_API::signalCallbackException() {
    // #569: a callback exception that was printed rather than raised (outside a frame)
    // still makes the run fail, unless the user asked to continue or is at a REPL (-i).
    // #581: so does a script that raised at top level (executeScript, main.cpp).
    if (!game) return;
    const auto& config = game->getConfig();
    if (!config.exit_on_exception || config.interactive_mode) return;
    if (mcrf::PyExec::runningOnThisThread()) return;   // #730: the console never ends the run
    signalPythonException();
}

// Exception handling implementation
void McRFPy_API::signalPythonException() {
    // Check if we should exit on exception (consult config via game)
    if (game && !game->isHeadless()) {
        // In windowed mode, respect the config setting
        // Access config through game engine - but we need to check the config
    }

    // For now, always signal - the game loop will check the config
    exception_occurred.store(true);
    exit_code.store(1);
}

bool McRFPy_API::shouldExit() {
    return exception_occurred.load();
}
