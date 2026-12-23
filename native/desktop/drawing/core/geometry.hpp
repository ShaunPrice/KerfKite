// Points, boxes and transforms of the drawing in millimetres, for every part. Booleans and offsets of closed contours
// are /api/geometry's: combine_geometry in ui/drawing.hpp asks it, polygon.hpp has them for work on another thread.
#ifndef KERFKITE_DESKTOP_DRAWING_GEOMETRY_HPP
#define KERFKITE_DESKTOP_DRAWING_GEOMETRY_HPP

#include <array>
#include <string>
#include <vector>

#include "../../document.hpp"

namespace kerfkite {
namespace desktop {

using Point = std::array<double, 2>;
using Path = std::vector<Point>;
using Paths = std::vector<Path>;

constexpr double kPi = 3.141592653589793;

// x' = a x + c y + e, y' = b x + d y + f
struct Affine {
    double a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;
    Point operator()(const Point &p) const { return {a * p[0] + c * p[1] + e, b * p[0] + d * p[1] + f}; }
};
// The box `from` laid on `to`; a side without length keeps its scale.
Affine fitting(const Box &from, const Box &to);

Paths read_paths(const Json &paths);  // throws ValueError for what is no list of paths of points
Json write_paths(const Paths &paths);
Json write_point(const Point &point);
Box bounds(const Paths &paths);
Box bounds(const Json &paths);
Box joined(const Box &a, const Box &b);
void transform(Json &paths, const Affine &by);  // in place; the depths and powers beside them still fit

// A member as JavaScript's Number() reads it: older projects hold "20" where newer ones hold 20. NaN when there is none.
double as_number(const Json &object, const char *name);
double as_number(const Json &value);
Json number_json(double value);                            // whole when it is whole
std::string number_words(double value);                    // the shortest that reads back, without ".0"
const Json *member(const Json &object, const char *name);  // null when it is missing or `object` is none

}  // namespace desktop
}  // namespace kerfkite

#endif
