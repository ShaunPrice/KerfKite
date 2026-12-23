// Dog-bone corners, inlays and nesting: studio/static/joinery.js.
#ifndef KERFKITE_DESKTOP_SURFACES_JOINERY_HPP
#define KERFKITE_DESKTOP_SURFACES_JOINERY_HPP

#include "common.hpp"

namespace kerfkite {
namespace desktop {
namespace surfaces {

struct Dogbones {
    Path path;
    int corners = 0, skipped = 0;
};
struct DogboneOptions {
    std::string side = "inside";  // where the cutter runs: "inside" or "outside" the outline
    double min_angle = 10, max_angle = 170;
    int steps = 12;
};
Dogbones dogbone(const Path &path, double radius, const DogboneOptions &options = DogboneOptions());

struct Place {
    size_t index = 0;
    double x = 0, y = 0, w = 0, h = 0;
    bool turned = false;
    double angle = 0;
    std::array<double, 4> transform{{1, 0, 0, 0}};  // cos, sin, tx, ty
};
struct Nested {
    std::vector<Place> places;  // in the parts' own order
    Point used{{0, 0}};
    double cell = 0;
};
// Rows from the bottom-left corner, tallest first, by the parts' sizes {width, height}.
Nested nest(const std::vector<Point> &sizes, double width, double height, double gap, bool rotate = false);
struct Part {
    Paths paths;
    bool fixed = false;
};
// By the parts' own outlines. step: the turn allowed in degrees; 0 for none, 90 for quarter turns.
Nested nest_shapes(const std::vector<Part> &parts, double width, double height, double gap, double step = 90, double cell = 0);

struct VInlay {
    double slope, resolution, plug_start, plug_depth, glue, pocket_inset, plug_outset;
};
VInlay v_inlay(double angle, double v_diameter, double depth, double start, double above, double resolution = 0.2);

// The area of a closed outline, below zero when it runs clockwise.
double signed_area(const Path &path);
// Closed outlines grown (or shrunk) by a distance; throws when nothing is left.
Paths offset(const Paths &paths, double distance);

double tool_radius(const Json &settings);
double relief_radius(const Json &settings);  // the dog-bone radius offered for the job's cutter

Change add_dogbones(const Drawing &drawing, const std::string &side, double radius);
struct InlayRequest {
    bool v = false;
    double tool = 3.175, clearance = 0.1;
    double angle = 60, v_diameter = 12.7, depth = 4, start = 3, above = 1.5;
};
Change add_inlay(const Drawing &drawing, const InlayRequest &request);
Change nest_objects(const Drawing &drawing, double gap, double margin, double step);

}  // namespace surfaces
}  // namespace desktop
}  // namespace kerfkite

#endif
