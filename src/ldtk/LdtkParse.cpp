#include "LdtkParse.h"
#include "ImportChecks.h"
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <filesystem>

namespace mcrf {
namespace ldtk {

// ============================================================
// Utility helpers (same pattern as TiledParse.cpp)
// ============================================================

// Null-safe string extraction from JSON.
// nlohmann::json::value() throws type_error if the field exists but is null.
static std::string jsonStr(const nlohmann::json& j, const char* key, const std::string& def = "") {
    auto it = j.find(key);
    if (it == j.end() || it->is_null()) return def;
    return it->get<std::string>();
}

// Every int read from the file goes through import::jsonInt: a value that is not a number
// or does not fit an int is an error naming the key, never a wrapped value (#721).
using import::jsonInt;

using import::jsonFloat;

static bool jsonBool(const nlohmann::json& j, const char* key, bool def = false) {
    auto it = j.find(key);
    if (it == j.end() || it->is_null()) return def;
    return it->get<bool>();
}

static std::string readFile(const std::string& path) {
    std::ifstream f(path);
    if (!f.is_open()) {
        throw std::runtime_error("cannot open file");
    }
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

static std::string parentDir(const std::string& path) {
    std::filesystem::path p(path);
    return p.parent_path().string();
}

static std::string resolvePath(const std::string& base_dir, const std::string& relative) {
    std::filesystem::path p = std::filesystem::path(base_dir) / relative;
    return p.lexically_normal().string();
}

// ============================================================
// Parse tileset definitions -> TileSetData
// ============================================================

static std::shared_ptr<tiled::TileSetData> parseTilesetDef(
    const nlohmann::json& def, const std::string& base_dir)
{
    auto ts = std::make_shared<tiled::TileSetData>();
    ts->name = jsonStr(def, "identifier");

    // Resolve image path (relPath can be null for embedded atlases)
    std::string rel_path = jsonStr(def, "relPath");
    if (!rel_path.empty()) {
        ts->image_source = resolvePath(base_dir, rel_path);
    }
    ts->source_path = ts->image_source;

    int grid_size = jsonInt(def, "tileGridSize");
    ts->tile_width = grid_size;
    ts->tile_height = grid_size;
    ts->columns = jsonInt(def, "__cWid");
    int rows = jsonInt(def, "__cHei");
    ts->margin = jsonInt(def, "padding");
    ts->spacing = jsonInt(def, "spacing");
    ts->image_width = jsonInt(def, "pxWid");
    ts->image_height = jsonInt(def, "pxHei");
    const std::string what = "tileset '" + ts->name + "'";
    if (grid_size < 0 || ts->columns < 0 || rows < 0 || ts->margin < 0 || ts->spacing < 0 ||
        ts->image_width < 0 || ts->image_height < 0) {
        import::fail(what, "has a negative tileGridSize, __cWid, __cHei, padding, spacing, pxWid or pxHei");
    }
    const long long tile_count = static_cast<long long>(ts->columns) * rows;
    if (tile_count > std::numeric_limits<int>::max()) {
        import::fail(what, "has too many tiles: __cWid " + std::to_string(ts->columns) +
                     " x __cHei " + std::to_string(rows));
    }
    ts->tile_count = static_cast<int>(tile_count);

    // Per-tile custom data
    if (def.contains("customData") && def["customData"].is_array()) {
        for (const auto& cd : def["customData"]) {
            int tile_id = jsonInt(cd, "tileId", -1);
            std::string data = jsonStr(cd, "data");
            if (tile_id >= 0 && !data.empty()) {
                tiled::TileInfo ti;
                ti.id = tile_id;
                ti.properties["customData"] = tiled::PropertyValue(data);
                ts->tile_info[tile_id] = std::move(ti);
            }
        }
    }

    // Enum tags as properties
    if (def.contains("enumTags") && def["enumTags"].is_array()) {
        for (const auto& et : def["enumTags"]) {
            std::string enum_id = jsonStr(et, "enumValueId");
            if (et.contains("tileIds") && et["tileIds"].is_array()) {
                for (const auto& tid_json : et["tileIds"]) {
                    int tile_id = import::jsonToInt(tid_json, "tileset '" + ts->name + "' enumTags tileIds value");
                    auto& ti = ts->tile_info[tile_id];
                    ti.id = tile_id;
                    ti.properties["enum_tag"] = tiled::PropertyValue(enum_id);
                }
            }
        }
    }

    return ts;
}

// ============================================================
// Convert LDtk tileRectsIds to flat tile index
// LDtk stores tile references as [x, y] pixel rectangles
// ============================================================

// A tile's index in its tileset from the [x, y] pixel position of its rectangle. Computed
// in 64 bits; a result outside 0..INT_MAX is an error (#721).
static int pixelToTileId(int px_x, int px_y, int tile_size, int columns, const std::string& what) {
    long long col = px_x / tile_size;
    long long row = px_y / tile_size;
    long long id = row * columns + col;
    if (px_x < 0 || px_y < 0 || id > std::numeric_limits<int>::max()) {
        import::fail(what, "is not a tile of its tileset: pixel position [" +
                     std::to_string(px_x) + ", " + std::to_string(px_y) + "]");
    }
    return static_cast<int>(id);
}

static int rectToTileId(const nlohmann::json& rect, int tile_size, int columns, const std::string& what) {
    if (!rect.is_array() || rect.size() < 2) return -1;
    int px_x = import::jsonToInt(rect[0], what + " x");
    int px_y = import::jsonToInt(rect[1], what + " y");
    if (tile_size <= 0 || columns <= 0) return -1;
    return pixelToTileId(px_x, px_y, tile_size, columns, what);
}

// ============================================================
// Parse auto-rule definitions from layer definitions
// ============================================================

static AutoRule parseAutoRule(const nlohmann::json& rule_json,
                              int tileset_grid_size, int tileset_columns,
                              const std::string& layer_name)
{
    AutoRule rule;
    rule.uid = jsonInt(rule_json, "uid");
    const std::string what = "auto-rule uid " + std::to_string(rule.uid) + " of layer '" + layer_name + "'";
    try {
        rule.size = jsonInt(rule_json, "size", 3);
    } catch (const std::runtime_error& e) {
        import::fail(what + ":", e.what());
    }
    rule.active = jsonBool(rule_json, "active", true);
    rule.chance = jsonFloat(rule_json, "chance", 1.0f);
    rule.breakOnMatch = jsonBool(rule_json, "breakOnMatch", true);
    rule.outOfBoundsValue = jsonInt(rule_json, "outOfBoundsValue", -1);
    rule.flipX = jsonBool(rule_json, "flipX");
    rule.flipY = jsonBool(rule_json, "flipY");

    // Pivot offset
    rule.pivotX = jsonFloat(rule_json, "pivotX") >= 0.5f ? 1 : 0;
    rule.pivotY = jsonFloat(rule_json, "pivotY") >= 0.5f ? 1 : 0;

    // Pattern: flat array of size*size integers. The resolver indexes pattern[y * size + x]
    // for every x, y < size, so a rule whose size and pattern disagree is refused here
    // (#721: it was a heap overflow in resolve()/apply()).
    if (rule.size < 1 || rule.size % 2 == 0) {
        import::fail(what, "has size " + std::to_string(rule.size) +
                     "; a rule's size must be a positive odd number");
    }
    auto pattern_it = rule_json.find("pattern");
    if (pattern_it == rule_json.end() || !pattern_it->is_array()) {
        import::fail(what, "has no pattern array");
    }
    const unsigned long long cells = static_cast<unsigned long long>(rule.size) * rule.size;
    if (pattern_it->size() != cells) {
        import::fail(what, "has size " + std::to_string(rule.size) + ", which needs a pattern of " +
                     std::to_string(cells) + " values; its pattern has " + std::to_string(pattern_it->size()));
    }
    rule.pattern.reserve(pattern_it->size());
    for (const auto& val : *pattern_it) {
        rule.pattern.push_back(import::jsonToInt(val, what + " pattern value"));
    }

    // Tile IDs from tileRectsIds
    // Format varies by LDtk version:
    //   Newer: [[tile_id], [tile_id], ...]  - each alternative is [flat_tile_id]
    //   Older: [[[px_x, px_y]], [[px_x, px_y]], ...]  - each alternative is [[x,y] rect]
    if (rule_json.contains("tileRectsIds") && rule_json["tileRectsIds"].is_array()) {
        for (const auto& alt : rule_json["tileRectsIds"]) {
            if (!alt.is_array() || alt.empty()) continue;

            // Check the first element to determine format
            const auto& first = alt[0];
            if (first.is_number_integer()) {
                // Flat tile ID format: [tile_id] or [tile_id, ...]
                // Take first element as the tile ID for this alternative
                rule.tile_ids.push_back(import::jsonToInt(first, what + " tile id"));
            } else if (first.is_array()) {
                // Pixel rect format: [[px_x, px_y], ...]
                int tid = rectToTileId(first, tileset_grid_size, tileset_columns, what + " tile rect");
                if (tid >= 0) {
                    rule.tile_ids.push_back(tid);
                }
            }
        }
    }

    // Fallback: legacy tileIds field
    if (rule.tile_ids.empty() && rule_json.contains("tileIds") && rule_json["tileIds"].is_array()) {
        for (const auto& tid : rule_json["tileIds"]) {
            rule.tile_ids.push_back(import::jsonToInt(tid, what + " tile id"));
        }
    }
    for (int tid : rule.tile_ids) {
        if (tid < 0) import::fail(what, "has a negative tile id: " + std::to_string(tid));
    }

    return rule;
}

static AutoRuleSet parseAutoRuleSet(const nlohmann::json& layer_def,
                                     const std::unordered_map<int, std::shared_ptr<tiled::TileSetData>>& tileset_by_uid)
{
    AutoRuleSet rs;
    rs.name = jsonStr(layer_def, "identifier");
    rs.gridSize = jsonInt(layer_def, "gridSize");
    rs.tilesetDefUid = jsonInt(layer_def, "tilesetDefUid", -1);

    // Determine tileset dimensions for tile rect conversion
    int ts_grid = 0;
    int ts_columns = 0;
    auto ts_it = tileset_by_uid.find(rs.tilesetDefUid);
    if (ts_it != tileset_by_uid.end() && ts_it->second) {
        ts_grid = ts_it->second->tile_width;
        ts_columns = ts_it->second->columns;
    }

    // IntGrid values
    if (layer_def.contains("intGridValues") && layer_def["intGridValues"].is_array()) {
        for (const auto& igv : layer_def["intGridValues"]) {
            IntGridValue v;
            v.value = jsonInt(igv, "value");
            v.name = jsonStr(igv, "identifier");
            rs.intgrid_values.push_back(std::move(v));
        }
    }

    // Auto-rule groups
    if (layer_def.contains("autoRuleGroups") && layer_def["autoRuleGroups"].is_array()) {
        for (const auto& group_json : layer_def["autoRuleGroups"]) {
            AutoRuleGroup group;
            group.name = jsonStr(group_json, "name");
            group.active = jsonBool(group_json, "active", true);

            if (group_json.contains("rules") && group_json["rules"].is_array()) {
                for (const auto& rule_json : group_json["rules"]) {
                    group.rules.push_back(parseAutoRule(rule_json, ts_grid, ts_columns, rs.name));
                }
            }

            rs.groups.push_back(std::move(group));
        }
    }

    return rs;
}

// ============================================================
// Parse pre-computed auto-layer tiles
// ============================================================

static std::vector<PrecomputedTile> parseAutoLayerTiles(
    const nlohmann::json& tiles_json, int tile_size, int columns, int grid_size,
    const std::string& layer_name)
{
    std::vector<PrecomputedTile> result;
    if (!tiles_json.is_array()) return result;
    const std::string what = "tile of layer '" + layer_name + "'";

    // A tile's cell is its pixel position divided by the layer's cell size.
    if (!tiles_json.empty() && grid_size <= 0) {
        import::fail("layer '" + layer_name + "'", "has tiles but its __gridSize is " +
                     std::to_string(grid_size) + " (must be positive)");
    }

    for (const auto& t : tiles_json) {
        PrecomputedTile pt;
        if (!t.is_object()) import::fail(what, "is not an object");

        // Tile ID: "t" is the tile's index in its tileset, written by every LDtk version
        // this loader reads. Only without it is the index derived from the "src" pixel
        // rectangle, which needs the tileset's geometry; a tile with neither has no id
        // (it used to become tile 0, #721).
        if (t.contains("t") && !t["t"].is_null()) {
            pt.tile_id = jsonInt(t, "t");
        } else if (t.contains("src") && t["src"].is_array() && t["src"].size() >= 2 &&
                   tile_size > 0 && columns > 0) {
            int px_x = import::jsonToInt(t["src"][0], what + " src x");
            int px_y = import::jsonToInt(t["src"][1], what + " src y");
            pt.tile_id = pixelToTileId(px_x, px_y, tile_size, columns, what + " src");
        } else {
            import::fail(what, "has no tile id: no 't', and no 'src' with a known tileset");
        }
        if (pt.tile_id < 0) import::fail(what, "has a negative tile id: " + std::to_string(pt.tile_id));

        // Grid position from px array [x, y]. Required: without it the tile has no cell
        // (grid_x / grid_y used to be returned uninitialised, #721).
        if (!(t.contains("px") && t["px"].is_array() && t["px"].size() >= 2)) {
            import::fail(what, "has no 'px' [x, y] position");
        }
        pt.grid_x = import::jsonToInt(t["px"][0], what + " px x") / grid_size;
        pt.grid_y = import::jsonToInt(t["px"][1], what + " px y") / grid_size;

        // Flip flags: f field (0=none, 1=flipX, 2=flipY, 3=both)
        pt.flip = jsonInt(t, "f");
        pt.alpha = jsonFloat(t, "a", 1.0f);

        result.push_back(std::move(pt));
    }

    return result;
}

// ============================================================
// Parse grid tiles (manual placement)
// ============================================================

static std::vector<PrecomputedTile> parseGridTiles(
    const nlohmann::json& tiles_json, int tile_size, int columns, int grid_size,
    const std::string& layer_name)
{
    // Same format as auto-layer tiles
    return parseAutoLayerTiles(tiles_json, tile_size, columns, grid_size, layer_name);
}

// ============================================================
// Parse level layer instances
// ============================================================

static LevelLayerData parseLayerInstance(
    const nlohmann::json& layer_json,
    const std::unordered_map<int, std::shared_ptr<tiled::TileSetData>>& tileset_by_uid)
{
    LevelLayerData layer;
    layer.name = jsonStr(layer_json, "__identifier");
    layer.type = jsonStr(layer_json, "__type");
    layer.width = jsonInt(layer_json, "__cWid");
    layer.height = jsonInt(layer_json, "__cHei");
    layer.gridSize = jsonInt(layer_json, "__gridSize");
    layer.tilesetDefUid = jsonInt(layer_json, "__tilesetDefUid", -1);

    // Determine tileset parameters for tile rect conversion
    int ts_grid = 0;
    int ts_columns = 0;
    auto ts_it = tileset_by_uid.find(layer.tilesetDefUid);
    if (ts_it != tileset_by_uid.end() && ts_it->second) {
        ts_grid = ts_it->second->tile_width;
        ts_columns = ts_it->second->columns;
    }

    const std::string what = "layer '" + layer.name + "'";
    const std::uint64_t cells = import::cellCount(layer.width, layer.height, what);

    // IntGrid values (CSV format): one per cell, row by row. A layer with a different count
    // is refused: a consumer indexing intgrid[y * width + x] would read outside it.
    if (layer_json.contains("intGridCsv") && layer_json["intGridCsv"].is_array()) {
        const auto& csv = layer_json["intGridCsv"];
        if (!csv.empty() && csv.size() != cells) {
            import::fail(what, "has " + std::to_string(csv.size()) + " intGridCsv values, expected " +
                         std::to_string(cells) + " (" + std::to_string(layer.width) + "x" +
                         std::to_string(layer.height) + ")");
        }
        layer.intgrid.reserve(csv.size());
        for (const auto& val : csv) {
            layer.intgrid.push_back(import::jsonToInt(val, what + " intGridCsv value"));
        }
    }

    // Auto-layer tiles
    if (layer_json.contains("autoLayerTiles") && layer_json["autoLayerTiles"].is_array()) {
        layer.auto_tiles = parseAutoLayerTiles(
            layer_json["autoLayerTiles"], ts_grid, ts_columns, layer.gridSize, layer.name);
    }

    // Grid tiles (manual placement)
    if (layer_json.contains("gridTiles") && layer_json["gridTiles"].is_array()) {
        layer.grid_tiles = parseGridTiles(
            layer_json["gridTiles"], ts_grid, ts_columns, layer.gridSize, layer.name);
    }

    // Entity instances
    if (layer_json.contains("entityInstances") && layer_json["entityInstances"].is_array()) {
        layer.entities = layer_json["entityInstances"];
    }

    return layer;
}

// ============================================================
// Parse levels
// ============================================================

static LevelData parseLevel(
    const nlohmann::json& level_json,
    const std::unordered_map<int, std::shared_ptr<tiled::TileSetData>>& tileset_by_uid)
{
    LevelData level;
    level.name = jsonStr(level_json, "identifier");
    level.width_px = jsonInt(level_json, "pxWid");
    level.height_px = jsonInt(level_json, "pxHei");
    level.worldX = jsonInt(level_json, "worldX");
    level.worldY = jsonInt(level_json, "worldY");

    // Layer instances
    if (level_json.contains("layerInstances") && level_json["layerInstances"].is_array()) {
        for (const auto& li : level_json["layerInstances"]) {
            level.layers.push_back(parseLayerInstance(li, tileset_by_uid));
        }
    }

    return level;
}

// ============================================================
// Public API: load LDtk project
// ============================================================

static std::shared_ptr<LdtkProjectData> parseLdtkProject(const std::string& abs_path);

std::shared_ptr<LdtkProjectData> loadLdtkProject(const std::string& path) {
    std::string abs_path = std::filesystem::absolute(path).string();
    try {
        return parseLdtkProject(abs_path);
    } catch (const std::bad_alloc&) {
        throw;
    } catch (const std::exception& e) {
        // Every failure names the file (#721).
        throw std::runtime_error(abs_path + ": " + e.what());
    }
}

static std::shared_ptr<LdtkProjectData> parseLdtkProject(const std::string& abs_path) {
    std::string text = readFile(abs_path);
    // Depth-limited: the enum and entity JSON kept below is copied and converted to Python
    // recursively (#721: a deeply nested file overflowed the stack).
    nlohmann::json j = import::parseJson(text);
    if (!j.is_object()) {
        throw std::runtime_error("not an LDtk project: the top-level JSON value is not an object");
    }

    auto proj = std::make_shared<LdtkProjectData>();
    proj->source_path = abs_path;
    proj->json_version = jsonStr(j, "jsonVersion");
    std::string base_dir = parentDir(abs_path);

    // Build uid -> tileset map for cross-referencing
    std::unordered_map<int, std::shared_ptr<tiled::TileSetData>> tileset_by_uid;

    // Parse tileset definitions from defs.tilesets
    if (j.contains("defs") && j["defs"].contains("tilesets") && j["defs"]["tilesets"].is_array()) {
        for (const auto& ts_def : j["defs"]["tilesets"]) {
            int uid = jsonInt(ts_def, "uid", -1);
            auto ts = parseTilesetDef(ts_def, base_dir);
            proj->tileset_uid_to_index[uid] = static_cast<int>(proj->tilesets.size());
            proj->tilesets.push_back(ts);
            tileset_by_uid[uid] = ts;
        }
    }

    // Parse layer definitions for auto-rule sets
    if (j.contains("defs") && j["defs"].contains("layers") && j["defs"]["layers"].is_array()) {
        for (const auto& layer_def : j["defs"]["layers"]) {
            std::string layer_type = jsonStr(layer_def, "type");
            // Only IntGrid and AutoLayer types have auto-rules
            if (layer_type == "IntGrid" || layer_type == "AutoLayer") {
                // Only include if there are actual rules
                bool has_rules = false;
                if (layer_def.contains("autoRuleGroups") && layer_def["autoRuleGroups"].is_array()) {
                    for (const auto& grp : layer_def["autoRuleGroups"]) {
                        if (grp.contains("rules") && grp["rules"].is_array() && !grp["rules"].empty()) {
                            has_rules = true;
                            break;
                        }
                    }
                }
                bool has_intgrid = layer_def.contains("intGridValues") &&
                                   layer_def["intGridValues"].is_array() &&
                                   !layer_def["intGridValues"].empty();

                if (has_rules || has_intgrid) {
                    int layer_uid = jsonInt(layer_def, "uid", -1);
                    AutoRuleSet rs = parseAutoRuleSet(layer_def, tileset_by_uid);
                    proj->ruleset_uid_to_index[layer_uid] = static_cast<int>(proj->rulesets.size());
                    proj->rulesets.push_back(std::move(rs));
                }
            }
        }
    }

    // Parse enum definitions
    if (j.contains("defs") && j["defs"].contains("enums") && j["defs"]["enums"].is_array()) {
        proj->enums = j["defs"]["enums"];
    }

    // Parse levels
    if (j.contains("levels") && j["levels"].is_array()) {
        for (const auto& level_json : j["levels"]) {
            proj->levels.push_back(parseLevel(level_json, tileset_by_uid));
        }
    }

    return proj;
}

} // namespace ldtk
} // namespace mcrf
