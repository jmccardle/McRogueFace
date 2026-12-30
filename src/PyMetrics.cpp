// PyMetrics.cpp -- PyMetrics.h (#822).
//
// THE table of engine metrics. Each row is a name, a docstring that starts with its type (the
// stub generator reads it) and says its unit and kind, and a getter that reads one counter. The
// mcrfpy.Metrics properties are made from the rows (getsetters, below), and get_metrics() is
// the rows in a dict (as_dict), so a new metric is one row and appears in both.
//
// Kinds, as the docstrings say them:
//   live                -- read now (the clocks, the frame counter, lock waiters, audio counts)
//   last completed frame -- the simulation pass's value from the last frame (or step()) that ended
//   last render         -- what the last render of the main window counted (a windowed frame or
//                          a screenshot; headless step() never renders, so 0 until one does)
//   running total       -- counted since the engine started
// None of them walks the scene: the render counters are published by the render (#341).

#include "PyMetrics.h"
#include "3d/VoxelGrid.h"   // #619 VoxelUploadStats
#include "Audio.h"
#include "GameEngine.h"
#include "McRFPy_API.h"
#include "McRFPy_Doc.h"

#include <cstddef>
#include <iterator>

namespace {

struct MetricRow {
    const char* name;
    const char* doc;
    PyObject* (*get)(GameEngine& g);
};

// get_metrics()'s key order is this order.
const MetricRow ROWS[] = {
    {"frame_time",
     MCRF_PROPERTY(frame_time, "(float, read-only) Duration of the last completed frame, in MILLISECONDS: "
                   "wall time windowed, the step's dt under step()/advance()."),
     [](GameEngine& g) { return PyFloat_FromDouble(g.metrics.frameTime); }},
    {"avg_frame_time",
     MCRF_PROPERTY(avg_frame_time, "(float, read-only) Mean of frame_time over the last 60 completed frames "
                   "(fewer until 60 have run), in milliseconds."),
     [](GameEngine& g) { return PyFloat_FromDouble(g.metrics.avgFrameTime); }},
    {"fps",
     MCRF_PROPERTY(fps, "(int, read-only) Frames per second, 1000 / avg_frame_time: a rolling average, not an "
                   "instantaneous rate. 0 before the first frame."),
     [](GameEngine& g) { return PyLong_FromLong(g.metrics.fps); }},
    {"draw_calls",
     MCRF_PROPERTY(draw_calls, "(int, read-only) Draw calls of the last render of the main window."),
     [](GameEngine& g) { return PyLong_FromLong(g.metrics.published.drawCalls); }},
    {"ui_elements",
     MCRF_PROPERTY(ui_elements, "(int, read-only) UI elements the last render walked."),
     [](GameEngine& g) { return PyLong_FromLong(g.metrics.published.uiElements); }},
    {"visible_elements",
     MCRF_PROPERTY(visible_elements, "(int, read-only) Visible UI elements of the last render."),
     [](GameEngine& g) { return PyLong_FromLong(g.metrics.published.visibleElements); }},
    {"grid_render_time",
     MCRF_PROPERTY(grid_render_time, "(float, read-only) Grid rendering time of the last render, in milliseconds."),
     [](GameEngine& g) { return PyFloat_FromDouble(g.metrics.published.gridRenderTime); }},
    {"entity_render_time",
     MCRF_PROPERTY(entity_render_time, "(float, read-only) Entity rendering time of the last render, in milliseconds."),
     [](GameEngine& g) { return PyFloat_FromDouble(g.metrics.published.entityRenderTime); }},
    {"fov_overlay_time",
     MCRF_PROPERTY(fov_overlay_time, "(float, read-only) FOV overlay rendering time of the last render, in milliseconds."),
     [](GameEngine& g) { return PyFloat_FromDouble(g.metrics.published.fovOverlayTime); }},
    {"python_time",
     MCRF_PROPERTY(python_time, "(float, read-only) Time spent in Scene.update() Python of the last completed "
                   "frame, in milliseconds."),
     [](GameEngine& g) { return PyFloat_FromDouble(g.metrics.published.pythonScriptTime); }},
    {"animation_time",
     MCRF_PROPERTY(animation_time, "(float, read-only) Animation processing time of the last completed frame, in milliseconds."),
     [](GameEngine& g) { return PyFloat_FromDouble(g.metrics.published.animationTime); }},
    {"grid_cells_rendered",
     MCRF_PROPERTY(grid_cells_rendered, "(int, read-only) Grid cell draws of the last render, counted per layer."),
     [](GameEngine& g) { return PyLong_FromLong(g.metrics.published.gridCellsRendered); }},
    {"grid_chunks_repainted",
     MCRF_PROPERTY(grid_chunks_repainted, "(int, read-only) Layer chunk textures repainted (dirty and in view) by "
                   "the last render, counted per layer."),
     [](GameEngine& g) { return PyLong_FromLong(g.metrics.published.gridChunksRepainted); }},
    {"mesh_terrain_draws",
     MCRF_PROPERTY(mesh_terrain_draws, "(int, read-only) 3D heightmap terrain draw calls of the last render, summed "
                   "over every Viewport3D (Viewport3D.terrain_stats has one viewport's)."),
     [](GameEngine& g) { return PyLong_FromLong(g.metrics.published.meshTerrainDraws); }},
    {"mesh_chunks_total",
     MCRF_PROPERTY(mesh_chunks_total, "(int, read-only) Terrain chunks considered by the last render, summed over "
                   "every Viewport3D."),
     [](GameEngine& g) { return PyLong_FromLong(g.metrics.published.meshChunksTotal); }},
    {"mesh_chunks_visible",
     MCRF_PROPERTY(mesh_chunks_visible, "(int, read-only) Terrain chunks drawn by the last render, summed over every Viewport3D."),
     [](GameEngine& g) { return PyLong_FromLong(g.metrics.published.meshChunksVisible); }},
    {"mesh_chunks_culled",
     MCRF_PROPERTY(mesh_chunks_culled, "(int, read-only) Terrain chunks frustum-culled by the last render, summed "
                   "over every Viewport3D."),
     [](GameEngine& g) { return PyLong_FromLong(g.metrics.published.meshChunksCulled); }},
    {"voxel_uploads",
     MCRF_PROPERTY(voxel_uploads, "(int, read-only) Running total: voxel layer vertex uploads to the GPU since "
                   "start, one per VoxelGrid per mesh change (none for an unchanged grid)."),
     [](GameEngine&) { return PyLong_FromUnsignedLongLong(mcrf::VoxelUploadStats::uploads.load()); }},
    {"voxel_upload_bytes",
     MCRF_PROPERTY(voxel_upload_bytes, "(int, read-only) Running total: vertex bytes the voxel uploads carried, since start."),
     [](GameEngine&) { return PyLong_FromUnsignedLongLong(mcrf::VoxelUploadStats::bytes.load()); }},
    {"voxel_buffer_reallocations",
     MCRF_PROPERTY(voxel_buffer_reallocations, "(int, read-only) Running total: voxel uploads that had to allocate "
                   "larger buffer storage (the rest overwrote the existing buffer), since start."),
     [](GameEngine&) { return PyLong_FromUnsignedLongLong(mcrf::VoxelUploadStats::reallocations.load()); }},
    {"voxel_grids_drawn",
     MCRF_PROPERTY(voxel_grids_drawn, "(int, read-only) Running total: voxel grid draw calls since start."),
     [](GameEngine&) { return PyLong_FromUnsignedLongLong(mcrf::VoxelUploadStats::gridsDrawn.load()); }},
    {"entities_rendered",
     MCRF_PROPERTY(entities_rendered, "(int, read-only) Entities drawn by the last render."),
     [](GameEngine& g) { return PyLong_FromLong(g.metrics.published.entitiesRendered); }},
    {"total_entities",
     MCRF_PROPERTY(total_entities, "(int, read-only) Entities in the grids the last render drew, drawn or not."),
     [](GameEngine& g) { return PyLong_FromLong(g.metrics.published.totalEntities); }},
    {"current_frame",
     MCRF_PROPERTY(current_frame, "(int, read-only) Live frame counter: +1 at the end of every frame, windowed or "
                   "step()/advance(); rendering (a screenshot) does not move it. Save it and subtract to count "
                   "frames between two events."),
     [](GameEngine& g) { return PyLong_FromLong(g.getFrame()); }},
    {"lock_waiting",
     MCRF_PROPERTY(lock_waiting, "(int, read-only) Live: threads blocked in mcrfpy.lock() right now."),
     [](GameEngine& g) { return PyLong_FromLong(g.getFrameLock().waitingCount()); }},
    {"lock_windows",
     MCRF_PROPERTY(lock_windows, "(int, read-only) Running total: safe windows opened since start, one per frame "
                   "that had a mcrfpy.lock() waiter."),
     [](GameEngine& g) { return PyLong_FromUnsignedLongLong(g.getFrameLock().windowsOpened()); }},
    {"lock_admissions",
     MCRF_PROPERTY(lock_admissions, "(int, read-only) Running total: mcrfpy.lock() holders admitted since start "
                   "(nested acquires excluded)."),
     [](GameEngine& g) { return PyLong_FromUnsignedLongLong(g.getFrameLock().admissions()); }},
    {"runtime",
     MCRF_PROPERTY(runtime, "(float, read-only) Live WALL-CLOCK SECONDS since the engine started; it advances on "
                   "its own, headless too. Nothing runs on it: timers run on simulation_time_ms."),
     [](GameEngine& g) { return PyFloat_FromDouble(g.runtime.elapsedSeconds()); }},
    {"simulation_time_ms",
     MCRF_PROPERTY(simulation_time_ms, "(int, read-only) Live SIMULATION CLOCK in milliseconds, the one clock timers (and their "
                   "runtime argument) run on in both modes: each windowed frame advances it by the frame's dt "
                   "(the dt Scene.update gets), so in live play it keeps pace with the frames; headless only "
                   "step()/advance() move it. Rendering costs none of it."),
     [](GameEngine& g) { return PyLong_FromLong(g.getSimulationTime()); }},
    {"audio_sources",
     MCRF_PROPERTY(audio_sources, "(int, read-only) Live: Sound and Music objects alive."),
     [](GameEngine&) { return PyLong_FromSize_t(mcrf::audio::live_count()); }},
    {"audio_playing",
     MCRF_PROPERTY(audio_playing, "(int, read-only) Live: of audio_sources, those the engine keeps alive because "
                   "they are playing (mcrfpy.audio.playing lists them)."),
     [](GameEngine&) { return PyLong_FromSize_t(mcrf::audio::retained_count()); }},
};
constexpr std::size_t ROW_COUNT = std::size(ROWS);

GameEngine* engine()
{
    GameEngine* g = McRFPy_API::game;
    if (!g) PyErr_SetString(PyExc_RuntimeError, "No game engine initialized");
    return g;
}

PyObject* get_row(PyObject*, void* closure)
{
    GameEngine* g = engine();
    if (!g) return nullptr;
    return static_cast<const MetricRow*>(closure)->get(*g);
}

} // namespace

// Filled from ROWS before main() (static initialisation of this file), so before PyType_Ready.
PyGetSetDef PyMetrics::getsetters[ROW_COUNT + 1] = {};
namespace {
const bool getsetters_filled = [] {
    for (std::size_t i = 0; i < ROW_COUNT; ++i) {
        PyMetrics::getsetters[i] = {ROWS[i].name, (getter)get_row, NULL, ROWS[i].doc,
                                    const_cast<MetricRow*>(&ROWS[i])};
    }
    return true;
}();
} // namespace

PyObject* PyMetrics::create()
{
    return PyType_GenericAlloc(&mcrfpydef::PyMetricsType, 0);
}

PyObject* PyMetrics::as_dict()
{
    GameEngine* g = engine();
    if (!g) return nullptr;
    mcrf::PyRef dict(PyDict_New());
    if (!dict) return nullptr;
    for (const MetricRow& row : ROWS) {
        if (mcrf::dict_steal(dict.get(), row.name, row.get(*g)) < 0) return nullptr;
    }
    return dict.release();
}

PyObject* PyMetrics::repr(PyObject*)
{
    return PyUnicode_FromString("<Metrics: mcrfpy.get_metrics() lists them>");
}
