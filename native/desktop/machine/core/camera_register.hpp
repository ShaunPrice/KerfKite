// Registers a frozen, planar camera image with measured XY landmarks (studio/static/camera-register.js). Image points
// are shares of the picture's width and height from its top left; work points are millimetres. No Qt here.
#ifndef KERFKITE_DESKTOP_MACHINE_CAMERA_REGISTER_HPP
#define KERFKITE_DESKTOP_MACHINE_CAMERA_REGISTER_HPP

#include <array>
#include <vector>

#include "kerfkite/json.hpp"

namespace kerfkite {
namespace desktop {
namespace machine {
namespace camera {

using Point = std::array<double, 2>;
using Path = std::vector<Point>;
struct Pair {
    Point image, work;
};

struct Homography {
    Point a, b;
    double A, B;
    std::array<double, 8> h;
};

struct Calibration {
    std::array<Point, 4> image, work;  // the outer landmarks, in order round the region
    Homography forward, inverse;
    bool lens = false;
    double k = 0, aspect = 0, rms = 0, worst = 0, tolerance = 0;
};

Point through(const Homography &map, const Point &p);
bool inside(const Point &p, const std::array<Point, 4> &quad, double tolerance = 1e-9);
// One-coefficient division model about the image centre, in square-pixel units.
Point radial(const Point &p, double k, double aspect, bool inverse = false);
Point to_work(const Calibration &calibration, const Point &image);
Point to_image(const Calibration &calibration, const Point &work);
// Four pairs for perspective, nine for perspective and lens. Throws in the operator's words.
Calibration calibrate(const std::vector<Pair> &pairs, const Point &bed, bool lens = false, double aspect = 1, double tolerance = 1);
// Traced paths in pixels of a picture of this size, as paths on the bed.
std::vector<Path> place(const std::vector<Path> &paths, const Point &pixels, const Calibration &calibration, const Point &bed);

Json to_json(const Calibration &calibration);

}  // namespace camera
}  // namespace machine
}  // namespace desktop
}  // namespace kerfkite

#endif
