#pragma once
#include "Common.h"
#include "Python.h"
#include "structmember.h"
#include "UIDrawable.h"
#include "UIBase.h"
#include "PyDrawable.h"
#include "PyColor.h"
#include "PyVector.h"
#include "PyTexture.h"
#include "McRFPy_Doc.h"
#include <cstdint>
#include <vector>

// =============================================================================
// UIParticleEmitter -- mcrfpy.ParticleEmitter (#107), 2D first slice
//
//   * Particles are structure-of-arrays, dense, swap-removed on expiry. No heap
//     object and no Python object per particle.
//   * The simulation runs on the SIMULATION clock (tickAll, called from the engine's
//     frame bodies next to the animations), never from render(). With a seed, the
//     same sequence of step(dt) calls produces bit-identical state: the RNG is a
//     per-emitter PCG32 and only + - * / on floats are used (no libm), so desktop
//     and WebAssembly agree.
//   * render() builds one vertex array (6 vertices per particle) and issues ONE draw.
//   * Particles live in the PARENT's coordinate space, not the emitter's: moving
//     the emitter leaves a trail.
// =============================================================================

class UIParticleEmitter;

typedef struct {
    PyObject_HEAD
    std::shared_ptr<UIParticleEmitter> data;
    PyObject* weakreflist;
} PyUIParticleEmitterObject;

class UIParticleEmitter : public UIDrawable
{
public:
    enum class Blend { ALPHA, ADD };

    UIParticleEmitter();
    ~UIParticleEmitter() override;
    UIParticleEmitter(const UIParticleEmitter&) = delete;
    UIParticleEmitter& operator=(const UIParticleEmitter&) = delete;

    // Advance every live emitter by dt seconds of simulation time.
    static void tickAll(float dt);
    // Advance this emitter by dt seconds: age/integrate/expire, then emit.
    void tick(float dt);

    // Spawn up to `count` particles now; returns how many fit under max_particles.
    int burst(int count);
    void clearParticles();
    size_t count() const { return px.size(); }
    void reseed(uint32_t s);
    void setMaxParticles(int n);

    // UIDrawable interface
    void render(mcrf::Vector2f offset, mcrf::render::RenderContext& ctx) override;
    PyObjectsEnum derived_type() override { return PyObjectsEnum::UIPARTICLEEMITTER; }
    // Geometry (#692): particles live in parent coordinates; the emitter is never hit
    mcrf::FloatRect localBounds() const override;
    bool containsLocal(mcrf::Vector2f) const override { return false; }
    mcrf::FloatRect layoutBounds() const override;
    void move(float dx, float dy) override { position.x += dx; position.y += dy; }
    void resize(float w, float h) override {}

    bool setProperty(const std::string& name, float value) override;
    bool getProperty(const std::string& name, float& value) const override;
    bool hasProperty(const std::string& name) const override;

    // Configuration (validated by the Python setters; see UIParticleEmitter.cpp)
    double rate = 10.0;                 // particles per second
    float life_min = 1.0f, life_max = 1.0f;
    mcrf::Vector2f vel_min{0, 0}, vel_max{0, 0};
    mcrf::Vector2f accel{0, 0};
    mcrf::Color color_start = mcrf::Color::White;
    mcrf::Color color_end = mcrf::Color(255, 255, 255, 0);
    float size_start = 4.0f, size_end = 4.0f;
    int max_particles = 1000;
    uint32_t seed = 0;
    Blend blend = Blend::ALPHA;
    bool emitting = true;
    std::shared_ptr<PyTexture> ptex;
    int sprite_index = 0;

    // Python API
    static PyObject* get_float(PyUIParticleEmitterObject* self, void* closure);
    static int set_float(PyUIParticleEmitterObject* self, PyObject* value, void* closure);
    static PyObject* get_vec(PyUIParticleEmitterObject* self, void* closure);
    static int set_vec(PyUIParticleEmitterObject* self, PyObject* value, void* closure);
    static PyObject* get_color(PyUIParticleEmitterObject* self, void* closure);
    static int set_color(PyUIParticleEmitterObject* self, PyObject* value, void* closure);
    static PyObject* get_lifetime(PyUIParticleEmitterObject* self, void* closure);
    static int set_lifetime(PyUIParticleEmitterObject* self, PyObject* value, void* closure);
    static PyObject* get_max_particles(PyUIParticleEmitterObject* self, void* closure);
    static int set_max_particles(PyUIParticleEmitterObject* self, PyObject* value, void* closure);
    static PyObject* get_seed(PyUIParticleEmitterObject* self, void* closure);
    static int set_seed(PyUIParticleEmitterObject* self, PyObject* value, void* closure);
    static PyObject* get_blend(PyUIParticleEmitterObject* self, void* closure);
    static int set_blend(PyUIParticleEmitterObject* self, PyObject* value, void* closure);
    static PyObject* get_texture(PyUIParticleEmitterObject* self, void* closure);
    static int set_texture(PyUIParticleEmitterObject* self, PyObject* value, void* closure);
    static PyObject* get_sprite_index(PyUIParticleEmitterObject* self, void* closure);
    static int set_sprite_index(PyUIParticleEmitterObject* self, PyObject* value, void* closure);
    static PyObject* get_emitting(PyUIParticleEmitterObject* self, void* closure);
    static PyObject* get_particle_count(PyUIParticleEmitterObject* self, void* closure);

    static PyObject* py_burst(PyUIParticleEmitterObject* self, PyObject* args, PyObject* kwds);
    static PyObject* py_start(PyUIParticleEmitterObject* self, PyObject*);
    static PyObject* py_stop(PyUIParticleEmitterObject* self, PyObject*);
    static PyObject* py_clear(PyUIParticleEmitterObject* self, PyObject*);
    static PyObject* py_particles(PyUIParticleEmitterObject* self, PyObject*);

    static PyGetSetDef getsetters[];
    static PyObject* repr(PyUIParticleEmitterObject* self);
    static int init(PyUIParticleEmitterObject* self, PyObject* args, PyObject* kwds);

private:
    // SoA particle state, all the same length (= live particle count)
    std::vector<float> px, py, vx, vy, age, life;
    double emit_accum = 0.0;            // fractional particles owed by `rate`
    uint64_t rng_state = 0;             // PCG32
    std::vector<mcrf::render::Vertex> verts;   // render scratch, reused between frames

    uint32_t nextU32();
    float nextUnit();                   // [0, 1)
    float range(float lo, float hi) { return lo + (hi - lo) * nextUnit(); }
    // Spawn one particle that has already lived `pre_age` seconds (sub-step emission).
    void spawn(float pre_age);
};

extern PyMethodDef UIParticleEmitter_methods[];

namespace mcrfpydef {
    inline PyTypeObject PyUIParticleEmitterType = {
        .ob_base = PyVarObject_HEAD_INIT(NULL, 0)
        .tp_name = "mcrfpy.ParticleEmitter",
        .tp_basicsize = sizeof(PyUIParticleEmitterObject),
        .tp_itemsize = 0,
        .tp_dealloc = (destructor)[](PyObject* self) {
            PyUIParticleEmitterObject* obj = (PyUIParticleEmitterObject*)self;
            PyObject_GC_UnTrack(self);
            if (obj->weakreflist != NULL) {
                PyObject_ClearWeakRefs(self);
            }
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
        .tp_repr = (reprfunc)UIParticleEmitter::repr,
        .tp_flags = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE | Py_TPFLAGS_HAVE_GC,
        .tp_doc = PyDoc_STR(
            "ParticleEmitter(pos=None, rate=10.0, lifetime=1.0, velocity_min=(0, 0), velocity_max=(0, 0), "
            "acceleration=(0, 0), color_start=(255, 255, 255, 255), color_end=(255, 255, 255, 0), size_start=4.0, size_end=4.0, "
            "max_particles=1000, seed=None, blend='alpha', texture=None, sprite_index=0, emitting=True, **kwargs)\n\n"
            "A 2D particle emitter: a point source of short-lived quads, drawn in one batched draw call.\n\n"
            "Particles are simulated on the simulation clock (mcrfpy.step() / the realtime frame), not on\n"
            "render, and live in the parent's coordinate space: moving the emitter leaves a trail. With a\n"
            "seed, the same sequence of steps gives identical particles.\n\n"
            "Because they live in the parent's space, particles swing with a parent that turns (#812): a\n"
            "Frame's children turn with it. For particles that stay put in the world while a container\n"
            "turns, make the emitter a sibling of the container and move its pos with to_global().\n\n"
            "Args:\n"
            "    pos (tuple, optional): Emission point as (x, y). Default: (0, 0)\n"
            "    rate (float, optional): Particles emitted per second while emitting. Default: 10\n"
            "    lifetime (float | tuple, optional): Seconds a particle lives, or a (min, max) range. Default: 1.0\n"
            "    velocity_min (tuple, optional): Lower corner of the initial velocity box, pixels/second. Default: (0, 0)\n"
            "    velocity_max (tuple, optional): Upper corner of the initial velocity box, pixels/second. Default: (0, 0)\n"
            "    acceleration (tuple, optional): Constant acceleration (gravity), pixels/second^2. Default: (0, 0)\n"
            "    color_start (Color, optional): Color at birth. Default: opaque white\n"
            "    color_end (Color, optional): Color at death (linear blend). Default: transparent white\n"
            "    size_start (float, optional): Quad edge length in pixels at birth. Default: 4\n"
            "    size_end (float, optional): Quad edge length in pixels at death. Default: 4\n"
            "    max_particles (int, optional): Hard cap on live particles; emission beyond it is dropped. Default: 1000\n"
            "    seed (int, optional): RNG seed (0..2**32-1). Default: None (derived from the engine seed; readable back)\n"
            "    blend (str, optional): 'alpha' or 'add'. Default: 'alpha'\n"
            "    texture (Texture, optional): Sprite sheet for textured particles. Default: None (solid quads)\n"
            "    sprite_index (int, optional): Sprite within texture. Default: 0\n"
            "    emitting (bool, optional): Whether rate emission starts enabled. Default: True\n\n"
            "Keyword Args:\n"
            "    visible (bool): Visibility state. Default: True\n"
            "    opacity (float): Opacity (0.0-1.0), multiplies every particle's alpha. Default: 1.0\n"
            "    z_index (int): Rendering order. Default: 0\n"
            "    name (str): Element name for finding. Default: None\n"
            "    parent (Frame | Scene): Attach to this parent's children. Default: None\n\n"
            "Attributes:\n"
            "    particle_count (int): Live particles (read-only)\n"
            "    emitting (bool): Whether rate emission is on (read-only; use start()/stop())\n"
        ),
        .tp_traverse = [](PyObject* self, visitproc visit, void* arg) -> int {
            return UIDrawable::traverseWrapper(self, ((PyUIParticleEmitterObject*)self)->data, visit, arg);
        },
        .tp_clear = [](PyObject* self) -> int {
            return UIDrawable::clearWrapper(self, ((PyUIParticleEmitterObject*)self)->data);
        },
        .tp_methods = UIParticleEmitter_methods,
        .tp_getset = UIParticleEmitter::getsetters,
        .tp_base = &mcrfpydef::PyDrawableType,
        .tp_init = (initproc)UIParticleEmitter::init,
        .tp_new = [](PyTypeObject* type, PyObject* args, PyObject* kwds) -> PyObject* {
            PyUIParticleEmitterObject* self = (PyUIParticleEmitterObject*)type->tp_alloc(type, 0);
            if (self) {
                self->data = std::make_shared<UIParticleEmitter>();
                self->weakreflist = nullptr;
            }
            return (PyObject*)self;
        }
    };
}
