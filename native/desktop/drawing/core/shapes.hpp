// The shapes the editor draws: simple ones, polygons, involute gears and drilling patterns, and changing the settings of
// a polygon or a gear that has been moved, turned or stretched since.
#ifndef KERFKITE_DESKTOP_DRAWING_SHAPES_HPP
#define KERFKITE_DESKTOP_DRAWING_SHAPES_HPP

#include "geometry.hpp"

namespace kerfkite {
namespace desktop {

Path rectangle_path(double x, double y, double width, double height);
Path ellipse_path(double x, double y, double width, double height);
Path bezier_path(double x, double y, double width, double height);
Path closed(Path points);

// Options as the project keeps them in an object's `polygon` and `gear`; a hole comes before the outline.
Paths polygon_paths(const Json &options);
Paths gear_paths(const Json &options);
Json gear_dimensions(const Json &options);

// {kind: "gear" or "polygon", options}, or null when the object is neither. Throws when its vertices were edited.
Json shape_definition(const Json &object);
Json regenerated(const Json &object, const Json &changes, double width, double height);

// Circles of the cutter's diameter at each centre, with the drill operation's own settings: {name, paths, operationSettings}.
Json drill_pattern(const Json &fields);

Json mirrored(Json object);
std::vector<Json> array_copies(const Json &object, double columns, double rows, double gap);  // without the one that is there

}  // namespace desktop
}  // namespace kerfkite

#endif
