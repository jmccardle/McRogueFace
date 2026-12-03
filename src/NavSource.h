#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

// =============================================================================
// NavSource (#659) - what the shared pathfinding code reads from a map.
//
// A 2D GridData and a 3D Viewport3D's navigation grid are the same thing to a
// pathfinder: a width x height plane of cells, each walkable or not, each with a
// step cost. Both implement this, so A* (AStarPath) and Dijkstra (DijkstraMap)
// are written once and run on either. A 3D cell (x, z) is a 2D cell (x, y).
//
// Cost convention, libtcod's: navCost(x, y) is the cost of stepping ONTO (x, y);
// a diagonal step costs it times diagonal_cost. A cost <= 0 is impassable.
//
// #636/#670: a settable cost is 0 (impassable) or finite in [NAV_COST_MIN,
// NAV_COST_MAX]. Under 0.01 a step truncates to nothing in libtcod's integer
// hundredths; the cap keeps a step's hundredths far inside unsigned range.
// =============================================================================
constexpr double NAV_COST_MIN = 0.01;
constexpr double NAV_COST_MAX = 1.0e6;
inline bool navCostInRange(double c) {
    return c == 0.0 || (std::isfinite(c) && c >= NAV_COST_MIN && c <= NAV_COST_MAX);
}

class NavSource {
public:
    virtual ~NavSource() = default;

    virtual int navWidth() const = 0;
    virtual int navHeight() const = 0;

    // In bounds only.
    virtual bool navWalkable(int x, int y) const = 0;

    // True when every walkable cell costs exactly 1 (and every other 0): libtcod's
    // plain map algorithms then give the same answer as the cost callback, faster.
    virtual bool navUniformCost() const = 0;

    // In bounds only. Walkable cells: their cost (> 0); every other cell: 0.
    virtual float navCost(int x, int y) const = 0;

    // The costs of the rectangle (x0, y0, w, h), row-major, into out (resized).
    // The rectangle lies inside the map.
    virtual void navCostWindow(int x0, int y0, int w, int h, std::vector<float>& out) const {
        out.resize(static_cast<size_t>(w) * h);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
                out[static_cast<size_t>(y) * w + x] = navCost(x0 + x, y0 + y);
    }

    // The cheapest positive step cost on the whole map, or 1 when nothing is walkable.
    // Distance heuristics assume a step costs at least 1; scaled by min(1, this) they
    // stay lower bounds on maps with cheaper cells (#670).
    virtual float navMinCost() const {
        float m = 0.0f;
        const int w = navWidth(), h = navHeight();
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                const float c = navCost(x, y);
                if (c > 0.0f && (m == 0.0f || c < m)) m = c;
            }
        return m > 0.0f ? m : 1.0f;
    }
    float navHeuristicScale() const { return navUniformCost() ? 1.0f : std::min(1.0f, navMinCost()); }

    // libtcod path/dijkstra callback: user_data is a const NavSource*.
    static float tcodStepCost(int xFrom, int yFrom, int xTo, int yTo, void* user_data) {
        (void)xFrom; (void)yFrom;
        return static_cast<const NavSource*>(user_data)->navCost(xTo, yTo);
    }
};
