// Trimming two crossing lines into one corner. A join is one vertex on two finite segments.
#ifndef KERFKITE_DESKTOP_DRAWING_CORNER_HPP
#define KERFKITE_DESKTOP_DRAWING_CORNER_HPP

#include <optional>

#include "geometry.hpp"

namespace kerfkite {
namespace desktop {

struct Crossing {
    Point point;
    double t, u;  // along the first segment and the second, 0 to 1
};
std::optional<Crossing> crossing(const Point &a, const Point &b, const Point &c, const Point &d);

struct OnPath {
    size_t edge;
    double t, gap;
    Point point;
};
std::optional<OnPath> nearest_on(const Path &path, const Point &target, size_t start, size_t end);  // edges start to end - 1
std::optional<OnPath> nearest_on(const Path &path, const Point &target);

struct CutSide {
    std::vector<size_t> kept;  // vertices, from the loose end to the join
    size_t edge;
    double t;
};
struct CornerJoin {
    CutSide first, second;
    Point point;
    Path path;
};
CornerJoin join_paths(const Path &a, const OnPath &pick_a, const Path &b, const OnPath &pick_b);
// Depths or powers along the joined path; throws when the two do not agree at the join.
std::vector<double> join_channel(const std::vector<double> &a, const std::vector<double> &b, const CornerJoin &join);

// A place picked on a path of an object.
struct CornerPick {
    size_t object, path;
    OnPath at;
};
void check_corner_path(const Json &object, size_t path);  // throws when the path is not one to trim
struct CornerPlan {
    CornerJoin join;
    std::vector<std::pair<const char *, std::vector<double>>> channels;  // "depths", "powers"
};
CornerPlan plan_corner(const Json &objects, const CornerPick &a, const CornerPick &b);
size_t apply_corner(Json &objects, const CornerPick &a, const CornerPick &b);  // the joined object's place

}  // namespace desktop
}  // namespace kerfkite

#endif
