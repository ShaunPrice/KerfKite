// Turning an object about its pivot. The pivot is kept as a share of the object's box, so that it follows a move or a
// change of size and is saved with the project.
#ifndef KERFKITE_DESKTOP_DRAWING_ROTATION_HPP
#define KERFKITE_DESKTOP_DRAWING_ROTATION_HPP

#include "geometry.hpp"

namespace kerfkite {
namespace desktop {

Point rotation_pivot(const Json &object);                              // its centre when it has none of its own
Json relative_pivot(const Json &paths, const Point &pivot);            // {u, v} as an object keeps it in rotationPivot
Json rotated(Json object, double angle, double width, double height);  // radians; throws when it would leave the bed
Affine turn_about(const Point &pivot, double angle);
// The turn from one point to another about the pivot, by the short way round; with `steps` in whole 15 degrees.
double turn_between(const Point &start, const Point &end, const Point &pivot, bool steps);

}  // namespace desktop
}  // namespace kerfkite

#endif
