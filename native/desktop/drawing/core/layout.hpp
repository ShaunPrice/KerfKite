// Moving objects about the bed together: aligning, equal gaps, layout groups and what a dragged point snaps to.
#ifndef KERFKITE_DESKTOP_DRAWING_LAYOUT_HPP
#define KERFKITE_DESKTOP_DRAWING_LAYOUT_HPP

#include <cstdint>
#include <unordered_map>

#include "geometry.hpp"

namespace kerfkite {
namespace desktop {

struct Shift {
    size_t index;
    double dx, dy;
};

Box extent(const Json &object);  // throws for what cannot be arranged
// mode: left, right, top, bottom, centre-x, centre-y, centre, distribute-x or distribute-y; reference: selection or bed.
std::vector<Shift> arranged(const Json &objects, const std::vector<size_t> &indexes, const std::string &mode, double width, double height,
                            const std::string &reference);
// Moves outlines, and with them the place a gear or a relief keeps for itself.
void shift_objects(Json &objects, const std::vector<Shift> &shifts);

// The objects of one layout group with this one, itself among them.
std::vector<size_t> group_members(const Json &objects, size_t index);
std::vector<size_t> with_groups(const Json &objects, const std::vector<size_t> &indexes);
Box extent(const Json &objects, const std::vector<size_t> &indexes);

struct SnapSettings {
    bool grid = false, vertices = false;
    double pitch = 1;
};
SnapSettings snap_settings(const Json &saved);  // the project's placementSnap

// The nearest of the points within `reach`, or the point itself.
Point nearest_point(const Point &point, const Path &points, double reach);

// Vertices by the square they lie in, so that a drag among 100,000 of them asks only a few.
class SnapPoints {
public:
    SnapPoints() = default;
    explicit SnapPoints(double reach) : reach_(reach) {}
    void add(const Json &paths);
    Point nearest(const Point &point, bool &any) const;

private:
    static uint64_t key(double x, double y) { return (static_cast<uint64_t>(static_cast<int64_t>(x)) << 32) | static_cast<uint32_t>(static_cast<int64_t>(y)); }
    double reach_ = 1;
    std::unordered_map<uint64_t, Path> squares_;
};
// True when the point went to a vertex or the grid.
bool snapped(Point &point, const SnapPoints &points, const SnapSettings &settings);

}  // namespace desktop
}  // namespace kerfkite

#endif
