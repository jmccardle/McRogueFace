#pragma once
#include "Common.h"
#include <vector>
#include <string>
#include <memory>

// Forward declarations
class UIEntity;
class GridData;
class DijkstraMap;
class PathProvider;

// =============================================================================
// BehaviorType - matches Python mcrfpy.Behavior enum values
// =============================================================================
enum class BehaviorType : int {
    IDLE     = 0,
    CUSTOM   = 1,
    NOISE4   = 2,
    NOISE8   = 3,
    PATH     = 4,
    WAYPOINT = 5,
    PATROL   = 6,
    LOOP     = 7,
    SLEEP    = 8,
    SEEK     = 9,
    FLEE     = 10
};

// =============================================================================
// BehaviorResult - outcome of a single behavior step
// =============================================================================
enum class BehaviorResult {
    NO_ACTION,  // No movement attempted (IDLE, CUSTOM, etc.)
    MOVED,      // Entity wants to move to target_cell
    DONE,       // Behavior completed (path exhausted, sleep finished)
    BLOCKED     // Movement blocked (wall or collision)
};

// =============================================================================
// BehaviorOutput - result of executing a behavior
// =============================================================================
struct BehaviorOutput {
    BehaviorResult result = BehaviorResult::NO_ACTION;
    mcrf::Vector2i target_cell{0, 0};  // For MOVED/BLOCKED: the intended destination
};

// =============================================================================
// EntityBehavior - behavior state attached to each entity
// =============================================================================
struct EntityBehavior {
    BehaviorType type = BehaviorType::IDLE;

    // Waypoint/path data
    std::vector<mcrf::Vector2i> waypoints;
    int current_waypoint_index = 0;
    int patrol_direction = 1;  // +1 forward, -1 backward
    std::vector<mcrf::Vector2i> current_path;
    int path_step_index = 0;

    // Sleep data
    int sleep_turns_remaining = 0;

    // SEEK/FLEE pathfinding strategy (#315). Nullptr means NO_ACTION.
    std::unique_ptr<PathProvider> path_provider;

    // Defined in EntityBehavior.cpp to avoid needing the full PathProvider type here.
    void reset();
};

// =============================================================================
// Behavior execution - does NOT modify entity position, just returns intent
// =============================================================================
BehaviorOutput executeBehavior(UIEntity& entity, GridData& grid);
