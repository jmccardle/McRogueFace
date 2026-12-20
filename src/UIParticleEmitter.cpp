#include "UIParticleEmitter.h"
#include "EngineRandom.h"
#include "PyWrap.h"
#include "GameEngine.h"
#include "McRFPy_API.h"
#include "PythonObjectCache.h"
#include "PyAlignment.h"
#include "UIFrame.h"
#include "UICaption.h"
#include "PyGridData.h"
#include "PySceneObject.h"
#include <climits>
#include <algorithm>
#include <cstring>
#include <sstream>

// =============================================================================
// Registry: every live emitter, ticked on the simulation clock (#107, #448)
// =============================================================================

static std::vector<UIParticleEmitter*>& emitterRegistry() {
    static std::vector<UIParticleEmitter*> reg;
    return reg;
}

UIParticleEmitter::UIParticleEmitter() {
    // Default seed: derived from the engine master seed (#394) and creation order, so an
    // unseeded emitter is still reproducible in a seeded run, and readable back.
    static uint32_t created = 0;
    reseed(mcrf::EngineRandom::seed() ^ (++created * 2654435761u));
    emitterRegistry().push_back(this);
}

UIParticleEmitter::~UIParticleEmitter() {
    auto& reg = emitterRegistry();
    reg.erase(std::remove(reg.begin(), reg.end(), this), reg.end());
}

void UIParticleEmitter::tickAll(float dt) {
    // tick() runs no Python and never changes the registry.
    for (UIParticleEmitter* e : emitterRegistry()) e->tick(dt);
}

// =============================================================================
// RNG: PCG32 (O'Neill), integer-only, identical on every platform
// =============================================================================

void UIParticleEmitter::reseed(uint32_t s) {
    seed = s;
    rng_state = 0;
    nextU32();
    rng_state += s;
    nextU32();
}

uint32_t UIParticleEmitter::nextU32() {
    uint64_t old = rng_state;
    rng_state = old * 6364136223846793005ULL + 1442695040888963407ULL;
    uint32_t xorshifted = static_cast<uint32_t>(((old >> 18u) ^ old) >> 27u);
    uint32_t rot = static_cast<uint32_t>(old >> 59u);
    return (xorshifted >> rot) | (xorshifted << ((32u - rot) & 31u));
}

float UIParticleEmitter::nextUnit() {
    return static_cast<float>(nextU32() >> 8) * (1.0f / 16777216.0f);  // 24 bits: exact in a float
}

// =============================================================================
// Simulation
// =============================================================================

void UIParticleEmitter::spawn(float pre_age) {
    // Draw order is fixed (life, vx, vy): it is part of the seeded sequence.
    float l = range(life_min, life_max);
    float svx = range(vel_min.x, vel_max.x);
    float svy = range(vel_min.y, vel_max.y);
    if (pre_age >= l) return;  // born and expired inside one step
    // Advance by the part of the step it has already lived (semi-implicit Euler, as tick()).
    svx += accel.x * pre_age;
    svy += accel.y * pre_age;
    px.push_back(position.x + svx * pre_age);
    py.push_back(position.y + svy * pre_age);
    vx.push_back(svx);
    vy.push_back(svy);
    age.push_back(pre_age);
    life.push_back(l);
}

void UIParticleEmitter::tick(float dt) {
    if (dt <= 0.0f) return;
    const size_t before = px.size();

    // 1. age, integrate, expire (swap-remove keeps the arrays dense)
    for (size_t i = 0; i < px.size();) {
        age[i] += dt;
        if (age[i] >= life[i]) {
            const size_t last = px.size() - 1;
            px[i] = px[last]; py[i] = py[last]; vx[i] = vx[last]; vy[i] = vy[last];
            age[i] = age[last]; life[i] = life[last];
            px.pop_back(); py.pop_back(); vx.pop_back(); vy.pop_back();
            age.pop_back(); life.pop_back();
            continue;
        }
        vx[i] += accel.x * dt;
        vy[i] += accel.y * dt;
        px[i] += vx[i] * dt;
        py[i] += vy[i] * dt;
        ++i;
    }

    // 2. emit: the n particles owed by this step are spread evenly across it
    if (emitting && rate > 0.0) {
        emit_accum += rate * static_cast<double>(dt);
        const long long owed = static_cast<long long>(emit_accum);
        emit_accum -= static_cast<double>(owed);
        const long long room = static_cast<long long>(max_particles) - static_cast<long long>(px.size());
        // At the cap, emission is dropped (documented), and the RNG is not consumed for it.
        const long long n = std::min(owed, std::max(room, 0LL));
        for (long long k = 0; k < n; ++k) {
            spawn(dt * (1.0f - static_cast<float>(k + 1) / static_cast<float>(owed)));
        }
    }

    if (before != 0 || !px.empty()) markDirty();  // particles moved, died or appeared
}

int UIParticleEmitter::burst(int n) {
    const long long room = static_cast<long long>(max_particles) - static_cast<long long>(px.size());
    const int k = static_cast<int>(std::min<long long>(n, std::max(room, 0LL)));
    for (int i = 0; i < k; ++i) spawn(0.0f);
    if (k > 0) markDirty();
    return k;
}

void UIParticleEmitter::clearParticles() {
    if (!px.empty()) markDirty();
    px.clear(); py.clear(); vx.clear(); vy.clear(); age.clear(); life.clear();
    emit_accum = 0.0;
}

void UIParticleEmitter::setMaxParticles(int n) {
    max_particles = n;
    if (px.size() > static_cast<size_t>(n)) {
        px.resize(n); py.resize(n); vx.resize(n); vy.resize(n); age.resize(n); life.resize(n);
        markDirty();
    }
}

// =============================================================================
// Rendering: one vertex array, one draw call
// =============================================================================

void UIParticleEmitter::render(mcrf::Vector2f offset, mcrf::render::RenderContext& ctx) {
    sf::RenderTarget& target = ctx.legacyTarget();   // #755: migration hatch
    if (!visible || px.empty()) return;

    mcrf::FloatRect tr(0, 0, 0, 0);
    const sf::Texture* tex = nullptr;
    if (ptex) {
        sf::Sprite s = ptex->sprite(sprite_index);
        mcrf::IntRect ir = s.getTextureRect();
        tr = mcrf::FloatRect(static_cast<float>(ir.left), static_cast<float>(ir.top),
                           static_cast<float>(ir.width), static_cast<float>(ir.height));
        tex = &ptex->sfTexture();
    }

    const size_t n = px.size();
    verts.resize(n * 6);
    const float cs[4] = {(float)color_start.r, (float)color_start.g, (float)color_start.b, (float)color_start.a};
    const float ce[4] = {(float)color_end.r, (float)color_end.g, (float)color_end.b, (float)color_end.a};
    for (size_t i = 0; i < n; ++i) {
        const float t = age[i] / life[i];  // [0, 1): expired particles are already gone
        const float half = (size_start + (size_end - size_start) * t) * 0.5f;
        const mcrf::Color c(
            static_cast<std::uint8_t>(cs[0] + (ce[0] - cs[0]) * t),
            static_cast<std::uint8_t>(cs[1] + (ce[1] - cs[1]) * t),
            static_cast<std::uint8_t>(cs[2] + (ce[2] - cs[2]) * t),
            static_cast<std::uint8_t>((cs[3] + (ce[3] - cs[3]) * t) * opacity));
        const float x = px[i] + offset.x, y = py[i] + offset.y;
        const mcrf::Vector2f p0(x - half, y - half), p1(x + half, y - half);
        const mcrf::Vector2f p2(x + half, y + half), p3(x - half, y + half);
        const mcrf::Vector2f t0(tr.left, tr.top), t1(tr.left + tr.width, tr.top);
        const mcrf::Vector2f t2(tr.left + tr.width, tr.top + tr.height), t3(tr.left, tr.top + tr.height);
        sf::Vertex* v = &verts[i * 6];
        v[0] = sf::Vertex(p0, c, t0); v[1] = sf::Vertex(p1, c, t1); v[2] = sf::Vertex(p2, c, t2);
        v[3] = sf::Vertex(p0, c, t0); v[4] = sf::Vertex(p2, c, t2); v[5] = sf::Vertex(p3, c, t3);
    }

    // RenderStates(const Texture*) is the one textured form all three backends share (#539).
    sf::RenderStates states = tex ? sf::RenderStates(tex) : sf::RenderStates();
    states.blendMode = (blend == Blend::ADD) ? sf::BlendAdd : sf::BlendAlpha;
    target.draw(verts.data(), verts.size(), sf::Triangles, states);
}

mcrf::FloatRect UIParticleEmitter::layoutBounds() const {
    if (px.empty()) return mcrf::FloatRect(position.x, position.y, 0, 0);
    const float half = std::max(size_start, size_end) * 0.5f;
    float x0 = px[0], x1 = px[0], y0 = py[0], y1 = py[0];
    for (size_t i = 1; i < px.size(); ++i) {
        x0 = std::min(x0, px[i]); x1 = std::max(x1, px[i]);
        y0 = std::min(y0, py[i]); y1 = std::max(y1, py[i]);
    }
    return mcrf::FloatRect(x0 - half, y0 - half, (x1 - x0) + 2 * half, (y1 - y0) + 2 * half);
}

mcrf::FloatRect UIParticleEmitter::localBounds() const {
    mcrf::FloatRect b = layoutBounds();
    b.left -= position.x;
    b.top -= position.y;
    return b;
}

// Animatable scalars beyond the shared ones (x, y, pos, opacity, z_index).
bool UIParticleEmitter::setProperty(const std::string& name, float value) {
    if (name == "rate") { if (value < 0) return false; rate = value; return true; }
    if (name == "size_start") { if (value < 0) return false; size_start = value; markDirty(); return true; }
    if (name == "size_end") { if (value < 0) return false; size_end = value; markDirty(); return true; }
    return UIDrawable::setProperty(name, value);
}

bool UIParticleEmitter::getProperty(const std::string& name, float& value) const {
    if (name == "rate") { value = static_cast<float>(rate); return true; }
    if (name == "size_start") { value = size_start; return true; }
    if (name == "size_end") { value = size_end; return true; }
    return UIDrawable::getProperty(name, value);
}

bool UIParticleEmitter::hasProperty(const std::string& name) const {
    if (name == "rate" || name == "size_start" || name == "size_end") return true;
    return UIDrawable::hasProperty(name);
}

// =============================================================================
// Python API
// =============================================================================

namespace {
enum FloatField : intptr_t { F_RATE, F_SIZE_START, F_SIZE_END };
enum VecField : intptr_t { V_VEL_MIN, V_VEL_MAX, V_ACCEL };
enum ColorField : intptr_t { C_START, C_END };
const char* FLOAT_NAMES[] = {"rate", "size_start", "size_end"};
const char* VEC_NAMES[] = {"velocity_min", "velocity_max", "acceleration"};

// A non-negative finite float, or ValueError naming the property.
bool to_non_negative(PyObject* value, float& out, const char* what) {
    if (!mcrf::to_float(value, out, what)) return false;
    if (out < 0.0f) {
        std::string msg = std::string(what) + " must be >= 0";
        mcrf::raise_got(PyExc_ValueError, msg.c_str(), out);
        return false;
    }
    return true;
}

// lifetime: a positive number, or (min, max) with 0 < min <= max.
bool parse_lifetime(PyObject* value, float& lo, float& hi) {
    if (PyTuple_Check(value) || PyList_Check(value)) {
        if (PySequence_Size(value) != 2) {
            PyErr_SetString(PyExc_ValueError, "lifetime must be a number or a (min, max) pair");
            return false;
        }
        mcrf::PyRef a(PySequence_GetItem(value, 0)), b(PySequence_GetItem(value, 1));
        if (!a || !b) return false;
        if (!mcrf::to_float(a.get(), lo, "lifetime min") || !mcrf::to_float(b.get(), hi, "lifetime max")) return false;
    } else {
        if (!mcrf::to_float(value, lo, "lifetime")) return false;
        hi = lo;
    }
    if (lo <= 0.0f) {
        mcrf::raise_got(PyExc_ValueError, "lifetime must be > 0", lo);
        return false;
    }
    if (hi < lo) {
        PyErr_SetString(PyExc_ValueError, "lifetime max must be >= lifetime min");
        return false;
    }
    return true;
}

bool parse_blend(PyObject* value, UIParticleEmitter::Blend& out) {
    if (!PyUnicode_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "blend must be a str: 'alpha' or 'add'");
        return false;
    }
    const char* s = PyUnicode_AsUTF8(value);
    if (!s) return false;
    if (strcmp(s, "alpha") == 0) { out = UIParticleEmitter::Blend::ALPHA; return true; }
    if (strcmp(s, "add") == 0) { out = UIParticleEmitter::Blend::ADD; return true; }
    PyErr_Format(PyExc_ValueError, "blend must be 'alpha' or 'add' (got '%s')", s);
    return false;
}

bool parse_max_particles(PyObject* value, int& out) {
    if (PyBool_Check(value) || !PyLong_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "max_particles must be an int");
        return false;
    }
    long long v = PyLong_AsLongLong(value);
    if (v == -1 && PyErr_Occurred()) return false;
    if (v < 1 || v > 1000000) {
        PyErr_Format(PyExc_ValueError, "max_particles must be in 1..1000000 (got %lld)", v);
        return false;
    }
    out = static_cast<int>(v);
    return true;
}

bool parse_seed(PyObject* value, uint32_t& out) {
    if (PyBool_Check(value) || !PyLong_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "seed must be an int");
        return false;
    }
    long long v = PyLong_AsLongLong(value);
    if (v == -1 && PyErr_Occurred()) return false;
    if (v < 0 || v > 0xFFFFFFFFLL) {
        PyErr_Format(PyExc_ValueError, "seed must be in 0..4294967295 (got %lld)", v);
        return false;
    }
    out = static_cast<uint32_t>(v);
    return true;
}

bool parse_texture(PyObject* value, std::shared_ptr<PyTexture>& out) {
    if (value == Py_None) { out.reset(); return true; }
    if (!PyObject_TypeCheck(value, &mcrfpydef::PyTextureType)) {
        PyErr_SetString(PyExc_TypeError, "texture must be a mcrfpy.Texture instance or None");
        return false;
    }
    auto data = ((PyTextureObject*)value)->data;
    if (!data) {
        PyErr_SetString(PyExc_ValueError, "Invalid texture object");
        return false;
    }
    out = data;
    return true;
}

// sprite_index against the emitter's texture (any index >= 0 is accepted with no texture).
bool check_sprite_index(long long v, const std::shared_ptr<PyTexture>& tex) {
    if (v < 0) {
        PyErr_Format(PyExc_ValueError, "sprite_index must be >= 0 (got %lld)", v);
        return false;
    }
    if (tex && v >= tex->getSpriteCount()) {
        PyErr_Format(PyExc_ValueError, "sprite_index %lld out of range for a texture with %d sprites",
                     v, tex->getSpriteCount());
        return false;
    }
    if (v > INT_MAX) {
        PyErr_SetString(PyExc_OverflowError, "sprite_index too large");
        return false;
    }
    return true;
}
}  // namespace

PyObject* UIParticleEmitter::get_float(PyUIParticleEmitterObject* self, void* closure) {
    switch ((intptr_t)closure) {
        case F_RATE: return PyFloat_FromDouble(self->data->rate);
        case F_SIZE_START: return PyFloat_FromDouble(self->data->size_start);
        default: return PyFloat_FromDouble(self->data->size_end);
    }
}

int UIParticleEmitter::set_float(PyUIParticleEmitterObject* self, PyObject* value, void* closure) {
    if (!value) { PyErr_SetString(PyExc_TypeError, "cannot delete attribute"); return -1; }
    float v;
    if (!to_non_negative(value, v, FLOAT_NAMES[(intptr_t)closure])) return -1;
    switch ((intptr_t)closure) {
        case F_RATE: self->data->rate = v; break;
        case F_SIZE_START: self->data->size_start = v; self->data->markDirty(); break;
        default: self->data->size_end = v; self->data->markDirty(); break;
    }
    return 0;
}

PyObject* UIParticleEmitter::get_vec(PyUIParticleEmitterObject* self, void* closure) {
    mcrf::Vector2f v = (intptr_t)closure == V_VEL_MIN ? self->data->vel_min
                   : (intptr_t)closure == V_VEL_MAX ? self->data->vel_max : self->data->accel;
    return PyObject_CallFunction((PyObject*)&mcrfpydef::PyVectorType, "ff", v.x, v.y);
}

int UIParticleEmitter::set_vec(PyUIParticleEmitterObject* self, PyObject* value, void* closure) {
    if (!value) { PyErr_SetString(PyExc_TypeError, "cannot delete attribute"); return -1; }
    mcrf::Vector2f v;
    if (!mcrf::to_vector2f(value, v, VEC_NAMES[(intptr_t)closure])) return -1;
    switch ((intptr_t)closure) {
        case V_VEL_MIN: self->data->vel_min = v; break;
        case V_VEL_MAX: self->data->vel_max = v; break;
        default: self->data->accel = v; break;
    }
    return 0;
}

PyObject* UIParticleEmitter::get_color(PyUIParticleEmitterObject* self, void* closure) {
    mcrf::Color c = (intptr_t)closure == C_START ? self->data->color_start : self->data->color_end;
    return PyObject_CallFunction((PyObject*)&mcrfpydef::PyColorType, "iiii", c.r, c.g, c.b, c.a);
}

int UIParticleEmitter::set_color(PyUIParticleEmitterObject* self, PyObject* value, void* closure) {
    if (!value) { PyErr_SetString(PyExc_TypeError, "cannot delete attribute"); return -1; }
    mcrf::Color c;
    if (!PyColor::to_color(value, c)) return -1;
    ((intptr_t)closure == C_START ? self->data->color_start : self->data->color_end) = c;
    self->data->markDirty();
    return 0;
}

PyObject* UIParticleEmitter::get_lifetime(PyUIParticleEmitterObject* self, void*) {
    return Py_BuildValue("(dd)", (double)self->data->life_min, (double)self->data->life_max);
}

int UIParticleEmitter::set_lifetime(PyUIParticleEmitterObject* self, PyObject* value, void*) {
    if (!value) { PyErr_SetString(PyExc_TypeError, "cannot delete attribute"); return -1; }
    float lo, hi;
    if (!parse_lifetime(value, lo, hi)) return -1;
    self->data->life_min = lo;
    self->data->life_max = hi;
    return 0;
}

PyObject* UIParticleEmitter::get_max_particles(PyUIParticleEmitterObject* self, void*) {
    return PyLong_FromLong(self->data->max_particles);
}

int UIParticleEmitter::set_max_particles(PyUIParticleEmitterObject* self, PyObject* value, void*) {
    if (!value) { PyErr_SetString(PyExc_TypeError, "cannot delete attribute"); return -1; }
    int n;
    if (!parse_max_particles(value, n)) return -1;
    self->data->setMaxParticles(n);
    return 0;
}

PyObject* UIParticleEmitter::get_seed(PyUIParticleEmitterObject* self, void*) {
    return PyLong_FromUnsignedLong(self->data->seed);
}

int UIParticleEmitter::set_seed(PyUIParticleEmitterObject* self, PyObject* value, void*) {
    if (!value) { PyErr_SetString(PyExc_TypeError, "cannot delete attribute"); return -1; }
    uint32_t s;
    if (!parse_seed(value, s)) return -1;
    self->data->reseed(s);
    return 0;
}

PyObject* UIParticleEmitter::get_blend(PyUIParticleEmitterObject* self, void*) {
    return PyUnicode_FromString(self->data->blend == Blend::ADD ? "add" : "alpha");
}

int UIParticleEmitter::set_blend(PyUIParticleEmitterObject* self, PyObject* value, void*) {
    if (!value) { PyErr_SetString(PyExc_TypeError, "cannot delete attribute"); return -1; }
    Blend b;
    if (!parse_blend(value, b)) return -1;
    self->data->blend = b;
    self->data->markDirty();
    return 0;
}

PyObject* UIParticleEmitter::get_texture(PyUIParticleEmitterObject* self, void*) {
    if (!self->data->ptex) Py_RETURN_NONE;
    return self->data->ptex->pyObject();
}

int UIParticleEmitter::set_texture(PyUIParticleEmitterObject* self, PyObject* value, void*) {
    if (!value) { PyErr_SetString(PyExc_TypeError, "cannot delete attribute"); return -1; }
    std::shared_ptr<PyTexture> tex;
    if (!parse_texture(value, tex)) return -1;
    if (!check_sprite_index(self->data->sprite_index, tex)) return -1;
    self->data->ptex = tex;
    self->data->markDirty();
    return 0;
}

PyObject* UIParticleEmitter::get_sprite_index(PyUIParticleEmitterObject* self, void*) {
    return PyLong_FromLong(self->data->sprite_index);
}

int UIParticleEmitter::set_sprite_index(PyUIParticleEmitterObject* self, PyObject* value, void*) {
    if (!value) { PyErr_SetString(PyExc_TypeError, "cannot delete attribute"); return -1; }
    if (PyBool_Check(value) || !PyLong_Check(value)) {
        PyErr_SetString(PyExc_TypeError, "sprite_index must be an int");
        return -1;
    }
    long long v = PyLong_AsLongLong(value);
    if (v == -1 && PyErr_Occurred()) return -1;
    if (!check_sprite_index(v, self->data->ptex)) return -1;
    self->data->sprite_index = static_cast<int>(v);
    self->data->markDirty();
    return 0;
}

PyObject* UIParticleEmitter::get_emitting(PyUIParticleEmitterObject* self, void*) {
    return PyBool_FromLong(self->data->emitting);
}

PyObject* UIParticleEmitter::get_particle_count(PyUIParticleEmitterObject* self, void*) {
    return PyLong_FromSize_t(self->data->count());
}

PyObject* UIParticleEmitter::py_burst(PyUIParticleEmitterObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {"count", NULL};
    PyObject* count_obj = nullptr;
    if (!PyArg_ParseTupleAndKeywords(args, kwds, "O", (char**)kwlist, &count_obj)) return NULL;
    if (PyBool_Check(count_obj) || !PyLong_Check(count_obj)) {
        PyErr_SetString(PyExc_TypeError, "count must be an int");
        return NULL;
    }
    long long n = PyLong_AsLongLong(count_obj);
    if (n == -1 && PyErr_Occurred()) return NULL;
    if (n < 0) {
        PyErr_Format(PyExc_ValueError, "count must be >= 0 (got %lld)", n);
        return NULL;
    }
    return PyLong_FromLong(self->data->burst(static_cast<int>(std::min<long long>(n, 1000000))));
}

PyObject* UIParticleEmitter::py_start(PyUIParticleEmitterObject* self, PyObject*) {
    self->data->emitting = true;
    Py_RETURN_NONE;
}

PyObject* UIParticleEmitter::py_stop(PyUIParticleEmitterObject* self, PyObject*) {
    self->data->emitting = false;
    self->data->emit_accum = 0.0;
    Py_RETURN_NONE;
}

PyObject* UIParticleEmitter::py_clear(PyUIParticleEmitterObject* self, PyObject*) {
    self->data->clearParticles();
    Py_RETURN_NONE;
}

PyObject* UIParticleEmitter::py_particles(PyUIParticleEmitterObject* self, PyObject*) {
    auto& e = *self->data;
    const size_t n = e.px.size();
    mcrf::PyRef list(PyList_New(n));
    if (!list) return NULL;
    for (size_t i = 0; i < n; ++i) {
        PyObject* t = Py_BuildValue("(dddddd)", (double)e.px[i], (double)e.py[i], (double)e.vx[i],
                                    (double)e.vy[i], (double)e.age[i], (double)e.life[i]);
        if (!t) return NULL;
        PyList_SET_ITEM(list.get(), i, t);
    }
    return list.release();
}

typedef PyUIParticleEmitterObject PyObjectType;

PyGetSetDef UIParticleEmitter::getsetters[] = {
    {"rate", (getter)UIParticleEmitter::get_float, (setter)UIParticleEmitter::set_float,
     MCRF_PROPERTY(rate, "Particles emitted per second while emitting (float, >= 0)."), (void*)F_RATE},
    {"size_start", (getter)UIParticleEmitter::get_float, (setter)UIParticleEmitter::set_float,
     MCRF_PROPERTY(size_start, "Quad edge length in pixels at birth (float, >= 0)."), (void*)F_SIZE_START},
    {"size_end", (getter)UIParticleEmitter::get_float, (setter)UIParticleEmitter::set_float,
     MCRF_PROPERTY(size_end, "Quad edge length in pixels at death (float, >= 0)."), (void*)F_SIZE_END},
    {"lifetime", (getter)UIParticleEmitter::get_lifetime, (setter)UIParticleEmitter::set_lifetime,
     MCRF_PROPERTY(lifetime, "Particle lifetime range in seconds (tuple[float, float]). "
         "Assign a number or a (min, max) pair with 0 < min <= max; applies to particles emitted afterwards."), NULL},
    {"velocity_min", (getter)UIParticleEmitter::get_vec, (setter)UIParticleEmitter::set_vec,
     MCRF_PROPERTY(velocity_min, "Lower corner of the initial velocity box in pixels/second (Vector)."), (void*)V_VEL_MIN},
    {"velocity_max", (getter)UIParticleEmitter::get_vec, (setter)UIParticleEmitter::set_vec,
     MCRF_PROPERTY(velocity_max, "Upper corner of the initial velocity box in pixels/second (Vector)."), (void*)V_VEL_MAX},
    {"acceleration", (getter)UIParticleEmitter::get_vec, (setter)UIParticleEmitter::set_vec,
     MCRF_PROPERTY(acceleration, "Constant acceleration applied to every live particle, pixels/second^2 (Vector)."), (void*)V_ACCEL},
    {"color_start", (getter)UIParticleEmitter::get_color, (setter)UIParticleEmitter::set_color,
     MCRF_PROPERTY(color_start, "Particle color at birth (Color)."), (void*)C_START},
    {"color_end", (getter)UIParticleEmitter::get_color, (setter)UIParticleEmitter::set_color,
     MCRF_PROPERTY(color_end, "Particle color at death; linearly blended from color_start (Color)."), (void*)C_END},
    {"max_particles", (getter)UIParticleEmitter::get_max_particles, (setter)UIParticleEmitter::set_max_particles,
     MCRF_PROPERTY(max_particles, "Hard cap on live particles (int, 1..1000000). Emission beyond the cap is dropped; "
         "lowering it below particle_count removes the excess."), NULL},
    {"seed", (getter)UIParticleEmitter::get_seed, (setter)UIParticleEmitter::set_seed,
     MCRF_PROPERTY(seed, "RNG seed (int, 0..4294967295). Assigning restarts the random sequence."), NULL},
    {"blend", (getter)UIParticleEmitter::get_blend, (setter)UIParticleEmitter::set_blend,
     MCRF_PROPERTY(blend, "Blend mode (str): 'alpha' or 'add'."), NULL},
    {"texture", (getter)UIParticleEmitter::get_texture, (setter)UIParticleEmitter::set_texture,
     MCRF_PROPERTY(texture, "Sprite sheet for textured particles (Texture | None). None draws solid quads."), NULL},
    {"sprite_index", (getter)UIParticleEmitter::get_sprite_index, (setter)UIParticleEmitter::set_sprite_index,
     MCRF_PROPERTY(sprite_index, "Sprite within texture drawn for every particle (int)."), NULL},
    {"emitting", (getter)UIParticleEmitter::get_emitting, NULL,
     MCRF_PROPERTY(emitting, "Whether rate emission is on (bool, read-only). Use start() / stop()."), NULL},
    {"particle_count", (getter)UIParticleEmitter::get_particle_count, NULL,
     MCRF_PROPERTY(particle_count, "Number of live particles (int, read-only)."), NULL},
    {"z_index", (getter)UIDrawable::get_int, (setter)UIDrawable::set_int,
     MCRF_PROPERTY(z_index, "Z-order for rendering (int). Lower values are rendered first."), (void*)PyObjectsEnum::UIPARTICLEEMITTER},
    {"name", (getter)UIDrawable::get_name, (setter)UIDrawable::set_name,
     MCRF_PROPERTY(name, "Name for finding this element (str)."), (void*)PyObjectsEnum::UIPARTICLEEMITTER},
    {"pos", (getter)UIDrawable::get_pos, (setter)UIDrawable::set_pos,
     MCRF_PROPERTY(pos, "Emission point (Vector). Live particles do not move with it."), (void*)PyObjectsEnum::UIPARTICLEEMITTER},
    {"x", (getter)UIDrawable::get_float_member, (setter)UIDrawable::set_float_member,
     MCRF_PROPERTY(x, "X coordinate of the emission point (float)."),
     (void*)((intptr_t)PyObjectsEnum::UIPARTICLEEMITTER << 8 | 0)},
    {"y", (getter)UIDrawable::get_float_member, (setter)UIDrawable::set_float_member,
     MCRF_PROPERTY(y, "Y coordinate of the emission point (float)."),
     (void*)((intptr_t)PyObjectsEnum::UIPARTICLEEMITTER << 8 | 1)},
    UIDRAWABLE_GETSETTERS,
    UIDRAWABLE_PARENT_GETSETTERS(PyObjectsEnum::UIPARTICLEEMITTER),
    {NULL}
};

PyMethodDef UIParticleEmitter_methods[] = {
    UIDRAWABLE_METHODS,
    {"burst", (PyCFunction)UIParticleEmitter::py_burst, METH_VARARGS | METH_KEYWORDS,
     MCRF_METHOD(ParticleEmitter, burst,
         MCRF_SIG("(count: int)", "int"),
         MCRF_DESC("Emit count particles immediately, whether or not rate emission is on.")
         MCRF_ARGS_START
         MCRF_ARG("count", "Number of particles to emit (>= 0)")
         MCRF_RETURNS("The number actually emitted: fewer than count when max_particles is reached")
         MCRF_RAISES("ValueError", "count is negative")
     )},
    {"start", (PyCFunction)UIParticleEmitter::py_start, METH_NOARGS,
     MCRF_METHOD(ParticleEmitter, start,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Turn rate emission on.")
     )},
    {"stop", (PyCFunction)UIParticleEmitter::py_stop, METH_NOARGS,
     MCRF_METHOD(ParticleEmitter, stop,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Turn rate emission off. Live particles keep simulating until they expire.")
     )},
    {"clear", (PyCFunction)UIParticleEmitter::py_clear, METH_NOARGS,
     MCRF_METHOD(ParticleEmitter, clear,
         MCRF_SIG("()", "None"),
         MCRF_DESC("Remove every live particle. Does not change emitting or the random sequence.")
     )},
    {"particles", (PyCFunction)UIParticleEmitter::py_particles, METH_NOARGS,
     MCRF_METHOD(ParticleEmitter, particles,
         MCRF_SIG("()", "list[tuple[float, float, float, float, float, float]]"),
         MCRF_DESC("Snapshot of the live particles, for tests and debugging.")
         MCRF_RETURNS("A new list of (x, y, vx, vy, age, lifetime) tuples in the parent's coordinate space")
         MCRF_NOTE("This copies every particle; do not call it per frame.")
     )},
    {NULL}
};

PyObject* UIParticleEmitter::repr(PyUIParticleEmitterObject* self) {
    std::ostringstream oss;
    auto& e = *self->data;
    oss << "<ParticleEmitter pos=(" << e.position.x << ", " << e.position.y << ") rate=" << e.rate
        << " particles=" << e.count() << "/" << e.max_particles
        << (e.emitting ? " emitting" : " stopped") << " seed=" << e.seed << ">";
    return PyUnicode_FromString(oss.str().c_str());
}

int UIParticleEmitter::init(PyUIParticleEmitterObject* self, PyObject* args, PyObject* kwds) {
    static const char* kwlist[] = {
        "pos", "rate", "lifetime", "velocity_min", "velocity_max", "acceleration",
        "color_start", "color_end", "size_start", "size_end", "max_particles", "seed",
        "blend", "texture", "sprite_index", "emitting",
        "visible", "opacity", "z_index", "name", "parent", NULL
    };
    PyObject *pos_obj = NULL, *rate_obj = NULL, *life_obj = NULL, *vmin_obj = NULL, *vmax_obj = NULL;
    PyObject *accel_obj = NULL, *cs_obj = NULL, *ce_obj = NULL, *ss_obj = NULL, *se_obj = NULL;
    PyObject *max_obj = NULL, *seed_obj = NULL, *blend_obj = NULL, *tex_obj = NULL, *si_obj = NULL;
    int emitting_val = 1, visible = 1, z_index = 0;
    double opacity_val = 1.0;
    const char* name = NULL;
    PyObject* parent_obj = NULL;

    if (!PyArg_ParseTupleAndKeywords(args, kwds, "|OOOOOOOOOOOOOOOppdisO", (char**)kwlist,
            &pos_obj, &rate_obj, &life_obj, &vmin_obj, &vmax_obj, &accel_obj,
            &cs_obj, &ce_obj, &ss_obj, &se_obj, &max_obj, &seed_obj,
            &blend_obj, &tex_obj, &si_obj, &emitting_val,
            &visible, &opacity_val, &z_index, &name, &parent_obj)) {
        return -1;
    }
    if (!mcrf::require_finite(opacity_val, "opacity")) return -1;

    // Every value goes through the property setter: one validation rule per property.
    struct { PyObject* v; const char* prop; bool none_is_default; } fields[] = {
        {pos_obj, "pos", true}, {rate_obj, "rate", false}, {life_obj, "lifetime", false},
        {vmin_obj, "velocity_min", false}, {vmax_obj, "velocity_max", false},
        {accel_obj, "acceleration", false}, {cs_obj, "color_start", false}, {ce_obj, "color_end", false},
        {ss_obj, "size_start", false}, {se_obj, "size_end", false}, {max_obj, "max_particles", false},
        {seed_obj, "seed", true}, {blend_obj, "blend", false}, {tex_obj, "texture", false},
        {si_obj, "sprite_index", false},
    };
    for (auto& f : fields) {
        if (!f.v || (f.none_is_default && f.v == Py_None)) continue;
        for (PyGetSetDef* gs = getsetters; gs->name; ++gs) {
            if (strcmp(gs->name, f.prop) == 0) {
                if (gs->set((PyObject*)self, f.v, gs->closure) < 0) return -1;
                break;
            }
        }
    }

    self->data->emitting = (emitting_val != 0);
    self->data->visible = (visible != 0);
    self->data->assignOpacity(opacity_val);
    self->data->initZIndex(z_index, args, kwds, kwlist);
    if (name) self->data->name = name;

    if (mcrf::register_wrapper(self->data->serial_number, (PyObject*)self) < 0) return -1;
    self->data->is_python_subclass = (PyObject*)Py_TYPE(self) != (PyObject*)&mcrfpydef::PyUIParticleEmitterType;

    UIDRAWABLE_ATTACH_TO_PARENT(parent_obj, self);
    return 0;
}
