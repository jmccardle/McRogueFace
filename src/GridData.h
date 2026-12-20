#pragma once
// GridData.h - Pure data layer for grid state (#252)
//
// GridData holds all non-rendering grid state: cells, entities, TCOD map,
// spatial hash, layers, FOV, pathfinding caches. UIGrid inherits from this
// and adds rendering. GridView can also reference GridData for multi-view.

#include "Common.h"
#include "Python.h"
#include <list>
#include <libtcod.h>
#include "PyFOV.h"
#include <mutex>
#include <optional>
#include <map>
#include <memory>
#include <tuple>
#include <vector>

#include "PyCallable.h"
#include "UIGridPoint.h"
#include "SpatialHash.h"
#include "GridLayers.h"
#include "NavSource.h"

// Forward declarations
class DijkstraMap;
class UIEntity;
class UIDrawable;
class UIGridView;
class PyTexture;

// GridData is a MAP, not a widget (#361). It has no position, no size, no
// camera, and no render(). Only UIGridView -- which holds a camera and points
// at a GridData -- is a UIDrawable. `mcrfpy.Grid` is a GridView that creates
// its own GridData; N views may share one GridData (split-screen, minimap).
class GridData : public NavSource {
public:
    GridData();
    GridData(int gx, int gy, std::shared_ptr<PyTexture> texture);
    virtual ~GridData();

    // =========================================================================
    // Grid dimensions and cell storage
    // =========================================================================
    int grid_w = 0, grid_h = 0;

    // #453 - The tile atlas, or none. A GridData needs no texture (or display) to
    // calculate with; layers and entities that have no texture of their own draw
    // with this one, looked up when they're drawn (#454), so assigning it restyles
    // them. Change it with setTexture(), which also sets a following cell size (#579).
    std::shared_ptr<PyTexture> ptex;
    std::shared_ptr<PyTexture> getTexture() const { return ptex; }
    void setTexture(std::shared_ptr<PyTexture> texture);
    // A view is about to draw this data: with no texture, assign
    // mcrfpy.default_texture and warn (TextureWarning). Returns false, with a Python
    // exception set, if the default can't be loaded or the warning was made an error.
    // On a native_owner map it throws std::logic_error instead (#730, audit A6).
    bool ensureTextureForDrawing();
    // #730 (audit A6): owned by engine code (a native widget's private grid), which always
    // gives it its texture at construction. The default-texture path (a TextureWarning through
    // the user's warnings hooks) must never run for it: reaching it is an engine bug, so
    // ensureTextureForDrawing() fails early with std::logic_error instead of warning.
    bool native_owner = false;
    // #454: while a view draws this data, the texture inheriting layers draw with there
    // (its view_texture, else ptex). Set and cleared by UIGridView::render (one view draws
    // at a time, on the main thread); null otherwise, when the data's own texture applies.
    std::shared_ptr<PyTexture> drawing_texture;

    // #361 - PythonObjectCache identity. GridData used to inherit this from
    // UIDrawable; now that it is not a drawable it carries its own, so that
    // `entity.grid`, `view.grid_data` and the GridPoint/layer back-references
    // all resolve to ONE Python wrapper instead of a fresh one per access.
    uint64_t serial_number = 0;
    // #430 - cache key for this grid's EntityCollection wrapper (grid.entities,
    // also reached as view.entities). The collection has no C++ object of its
    // own, so its identity lives here; unregistered in ~GridData.
    uint64_t entities_serial = 0;

    // #441: report to / drop for the cycle collector what this map's entities own --
    // a pinned entity through its pin, an unwrapped one's step callback directly.
    // Only for a caller that owns this GridData exclusively (mcrf::owns_exclusively).
    int traverseOwned(visitproc visit, void* arg);
    void clearOwned();
    // How many of this map's views cache `wrapper` as their GridData wrapper (#348):
    // the owners of this GridData that also keep that wrapper alive.
    long wrapperKeepers(const PyObject* wrapper) const;

    // #453/#579 - The calculation cell size: every tile<->pixel conversion (entity
    // x/y/pos, a view's camera and hit testing) uses it. It either FOLLOWS the texture
    // (cell_size_explicit false): every texture set, at construction or later, sets it
    // to that texture's sprite size, and removing the texture keeps the last one (or
    // 1x1 if there never was one, nullopt) -- or it was set EXPLICITLY (setCellSize
    // with a size), and texture changes leave it alone. setCellSize(nullopt) goes back
    // to following. Change it only with setCellSize(), which moves the views' cameras
    // so they keep looking at the same cells.
    std::optional<mcrf::Vector2i> cell_size;
    bool cell_size_explicit = false;
    mcrf::Vector2i cellSize() const;
    int cell_width() const { return cellSize().x; }
    int cell_height() const { return cellSize().y; }
    void setCellSize(std::optional<mcrf::Vector2i> size);

    // #332 - Logic cell storage as two dense row-major uint8 planes (SoA).
    // Replaces the 24-byte-per-cell array-of-UIGridPoint (walkable/transparent
    // were only 2 bytes of payload; grid_x/grid_y/parent_grid were derivable or
    // back-reference bookkeeping). 12x smaller, cache-friendly, and contiguous
    // at ANY size -- chunking is dropped for logic data (render caches still
    // chunk independently in GridLayers). Indexed y*grid_w + x. The Python
    // GridPoint wrapper holds (grid, x, y) and reads/writes via these accessors.
    std::vector<uint8_t> walkable_plane;
    std::vector<uint8_t> transparent_plane;

    bool isWalkable(int x, int y) const { return walkable_plane[(size_t)y * grid_w + x] != 0; }
    bool isTransparent(int x, int y) const { return transparent_plane[(size_t)y * grid_w + x] != 0; }
    void setWalkable(int x, int y, bool v) { walkable_plane[(size_t)y * grid_w + x] = v ? 1 : 0; }
    void setTransparent(int x, int y, bool v) { transparent_plane[(size_t)y * grid_w + x] = v ? 1 : 0; }

    // #659: the shared pathfinding code (UIGridPathfinding) reads the map through
    // NavSource. A 2D cell costs 1 to enter when walkable, else 0.
    int navWidth() const override { return grid_w; }
    int navHeight() const override { return grid_h; }
    bool navWalkable(int x, int y) const override { return isWalkable(x, y); }
    bool navUniformCost() const override { return true; }
    float navCost(int x, int y) const override { return isWalkable(x, y) ? 1.0f : 0.0f; }
    void navCostWindow(int x0, int y0, int w, int h, std::vector<float>& out) const override;

    // =========================================================================
    // Entity management
    // =========================================================================
    // #329 - std::vector (was std::list) so grid.entities[i] is O(1). Entity
    // addresses stay stable via shared_ptr; only node-iterator assumptions
    // changed (audited: none remain -- all call sites use begin/end/erase/
    // push_back/find_if, and grid.step() snapshots into a local vector).
    std::shared_ptr<std::vector<std::shared_ptr<UIEntity>>> entities;
    SpatialHash spatial_hash;  // O(1) entity queries (#115)

    // =========================================================================
    // TCOD integration (FOV and pathfinding base)
    // =========================================================================
    TCODMap* tcod_map = nullptr;
    mutable std::mutex fov_mutex;

    void syncTCODMap();
    void syncTCODMapCell(int x, int y);
    void computeFOV(int x, int y, int radius, bool light_walls = true,
                    TCOD_fov_algorithm_t algo = FOV_BASIC);
    bool isInFOV(int x, int y) const;
    TCODMap* getTCODMap() const { return tcod_map; }

    // #402 - Side-effect-free FOV.
    //
    // computeFOV()/isInFOV() are a two-call API over ONE shared per-grid TCOD map:
    // the compute writes the map's fov bits and the read consumes them. Anything
    // that computes between another caller's compute and its reads silently
    // answers that caller's question from the wrong vantage point. GridData.observe()
    // used to be exactly that "anything" -- a background observer projecting from an
    // NPC's position clobbered whatever the player or the renderer had just computed.
    //
    // computeFOVInto() answers the same question without touching any shared state.
    // The scratch TCODMap is a local of the call, so isolation is structural rather
    // than disciplinary: there is no shared buffer left to clobber, and no ordering
    // rule for a caller to get wrong. It also does not participate in the #292
    // dedup memo -- a scratch computation must never be able to answer a later
    // shared computeFOV() from cache.
    //
    // `out` is resized to grid_w * grid_h and filled row-major with 0/1.
    // radius <= 0 means unlimited, matching libtcod's own convention.
    // Returns false (leaving `out` zero-filled) if there is no map or the origin
    // is out of bounds -- the same guard conditions computeFOV() has.
    bool computeFOVInto(int x, int y, int radius, bool light_walls,
                        TCOD_fov_algorithm_t algo, std::vector<uint8_t>& out) const;

    // #114 - FOV algorithm and radius defaults
    TCOD_fov_algorithm_t fov_algorithm = PyFOV::default_fov;   // #493: mcrfpy.default_fov at construction
    int fov_radius = 10;

    // #292 - FOV deduplication
    bool fov_dirty = true;
    int fov_last_x = -1, fov_last_y = -1;
    int fov_last_radius = -1;
    bool fov_last_light_walls = true;
    TCOD_fov_algorithm_t fov_last_algo = FOV_BASIC;

    // #303 - Transparency generation counter for per-entity FOV caching
    // Bumped whenever any cell's transparent/walkable property changes
    // (syncTCODMap/syncTCODMapCell); #425 validates cached Dijkstra maps on it too.
    uint32_t transparency_generation = 0;

    // =========================================================================
    // Pathfinding caches
    // =========================================================================
    // #425: get_dijkstra_map()'s cache. It manages itself -- there is no call a game
    // must make for correctness or for memory:
    //   * an entry is returned only while it still describes the grid: built at the
    //     current walkability generation, with its collide label blocking the same
    //     cells. Otherwise it is rebuilt.
    //   * entries from an older generation can never be valid again (the counter only
    //     rises), so the first lookup after an edit drops them all.
    //   * the distance fields are capped at `budget` bytes (GridData.
    //     dijkstra_cache_budget), least recently used evicted first; the newest entry
    //     is always kept, so even a grid whose single field is over budget still
    //     shares one map among all its requesters.
    struct DijkstraCache {
        static constexpr size_t DEFAULT_BUDGET_BYTES = size_t(256) << 20;
        size_t budget = DEFAULT_BUDGET_BYTES;
        // (root_x, root_y, collide_label, diagonal_cost, radius, heuristic); "" = no
        // collision filtering. radius and heuristic per #445.
        using Key = std::tuple<int,int,std::string,float,int,int>;
        struct Entry {
            std::shared_ptr<DijkstraMap> map;
            uint32_t generation;                 // transparency_generation when built
            std::vector<mcrf::Vector2i> blocked;   // labelled-entity cells, sorted
            uint64_t last_used;
        };
        std::map<Key, Entry> entries;
        size_t bytes = 0;
        uint64_t clock = 0;
        uint32_t swept_generation = 0;

        // The cached map for key if still current, else nullptr (and the stale entry
        // is dropped). Defined in UIGridPathfinding.cpp, which knows DijkstraMap.
        std::shared_ptr<DijkstraMap> find(const Key& key, uint32_t generation,
                                          const std::vector<mcrf::Vector2i>& blocked);
        void insert(const Key& key, std::shared_ptr<DijkstraMap> map,
                    uint32_t generation, std::vector<mcrf::Vector2i> blocked);
        void erase(std::map<Key, Entry>::iterator it);
        void trim();   // evict LRU entries until within budget (keeps the newest)
        void clear();
    };
    DijkstraCache dijkstra_cache;

    // =========================================================================
    // Layer system (#147, #150)
    // =========================================================================
    std::vector<std::shared_ptr<GridLayer>> layers;
    bool layers_need_sort = true;

    std::shared_ptr<ColorLayer> addColorLayer(int z_index, const std::string& name = "");
    std::shared_ptr<TileLayer> addTileLayer(int z_index, std::shared_ptr<PyTexture> texture = nullptr,
                                             const std::string& name = "");
    // #427: the one way a layer joins `layers`; it notifies the views (markDirty).
    void attachLayer(std::shared_ptr<GridLayer> layer);
    void removeLayer(std::shared_ptr<GridLayer> layer);
    void sortLayers();
    std::shared_ptr<GridLayer> getLayerByName(const std::string& name);
    static bool isProtectedLayerName(const std::string& name);

    // #355 - Cell input (callbacks, hovered/last-clicked cell, subclass-dispatch
    // cache) moved to UIGridView: input is a property of the VIEW (camera), not of
    // the data. Two views over one GridData must track hover independently, and
    // the subclassable Python type (mcrfpy.Grid) IS UIGridView.

    // #364 - UIDrawable children (speech bubbles, markers, range indicators) moved
    // to UIGridView. They are OVERLAYS painted over the map through one camera, not
    // world contents: nothing collides with them, they occupy no cell, and the turn
    // manager cannot see them. Entities are the world contents, and those stay here,
    // shared by every view.
    //
    // Ownership follows from that. A UIDrawable has exactly one `parent`, but a
    // GridData may have N views -- so a child owned by the data could only ever name
    // one of them as parent, arbitrarily, and would dangle if that view died while
    // the others kept rendering it. Owned by the view, a child's parent is a real
    // scene-graph drawable, so its dirty push reaches the view and every caching
    // ancestor above it, and its grid-world position resolves through exactly one
    // camera.

    // =========================================================================
    // #252/#359 - GridView back-references. Multiple GridViews can share one
    // GridData (split-screen, minimap, multiple cameras); a single weak_ptr
    // cannot represent that, so this is a vector. A fresh GridData is only
    // ever produced by UIGridView::init_with_data (the Grid() factory path --
    // UIGridView::init_explicit_view / set_grid can only ATTACH to an
    // EXISTING GridData, never create one), so views.front() is always the
    // view that created this data: that ordering guarantee is what lets
    // primaryView() give UIEntity::get_grid a deterministic (not arbitrary)
    // answer for API identity, even once secondary views are registered.
    // =========================================================================
    std::vector<std::weak_ptr<UIGridView>> views;

    // Append view (idempotent -- a view already present is not duplicated).
    void registerView(const std::shared_ptr<UIGridView>& view);
    // Remove view by identity (prunes expired entries too). Safe to call even
    // if view was never registered.
    void unregisterView(UIGridView* view);
    // The view that created this GridData (views.front()), or the first
    // still-alive view if the creator has since been destroyed while
    // secondary views live on. nullptr if no view is alive.
    std::shared_ptr<UIGridView> primaryView() const;

    // #351 - Monotonic counter bumped whenever grid content drawn into a view's
    // RenderTexture changes (entities added/removed/moved, sprite changes, layer
    // edits, layer add/remove). UIGridView compares it against the generation it
    // last rendered to skip re-rasterizing an unchanged grid. Camera parameters
    // live on the view and are compared there directly, not counted here.
    uint64_t content_generation = 0;

    // #313/#359 - Render invalidation from the data layer. Entities hold
    // shared_ptr<GridData> but still need to invalidate rendering when their
    // visual state changes, so the data notifies every registered view (see
    // `views` above) -- and each view then pushes up its OWN ancestor chain,
    // since a Frame(cache_subtree=True) wrapping ANY of the N views needs its
    // cache invalidated, not just the creator's.
    //
    // #361: these used to ALSO downcast `this` to UIGrid and set the dirty
    // flags on its UIDrawable half, feeding a second, stale render path (a
    // bare _GridData appended to a scene drew the map through a frozen camera).
    // That path is gone: GridData is not a drawable, so there is nothing to
    // notify but the views.
    //
    // Note the #351 render early-out does NOT depend on this push -- it polls
    // content_generation directly in UIGridView::render(). This is only for
    // bottom-up propagation through a view's parent chain, which a top-down
    // render traversal cannot poll for.
    //
    // #427: so these two are the ONLY writers of content_generation. Layer edits
    // used to bump it directly, which the view saw but a caching ancestor didn't.
    void markDirty();
    void markCompositeDirty();

protected:
    // #453: after the effective cell size moved from `old`: rescale every view's
    // camera, redraw every layer at the new size, and repaint.
    void cellSizeChanged(mcrf::Vector2i old);

    // Initialize grid storage (flat or chunked) and TCOD map
    void initStorage(int gx, int gy, GridData* parent_ref);
    void cleanupTCOD();
};
