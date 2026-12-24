// A relief from an image or an STL, and the roughing ahead of it: studio/static/advanced-editor.js and
// relief-roughing.js. The cutter's contact is the core's (/api/relief, /api/relief-roughing); here are the requests
// for it and what becomes of its answers.
#ifndef KERFKITE_DESKTOP_SURFACES_RELIEF_HPP
#define KERFKITE_DESKTOP_SURFACES_RELIEF_HPP

#include "common.hpp"

namespace kerfkite {
namespace desktop {
namespace surfaces {

constexpr size_t kReliefFile = 8000000;  // bytes
constexpr int kImageMap = 1024, kStlMap = 128;

struct ReliefRequest {
    double x = 20, y = 20, width = 60, height = 30;  // of the shape box
    double depth = 3, allowance = 0;
    std::string shape = "ball";  // or "flat"
    int resolution = 64;
};
// Throws when the numbers cannot make a map of this kind.
void check_relief(const ReliefRequest &ask, bool stl);
// bytes: the STL file, or the image scaled to resolution x resolution as RGB, the top row first.
Json relief_request(const ReliefRequest &ask, const Json &settings, bool stl, const std::string &bytes);
// solid_link: what ties the relief to the part it was made from; null when it was made from a file.
Change add_relief(const Drawing &drawing, const std::string &file, const Json &answer, const Json &solid_link = Json());

struct RoughingRequest {
    bool adaptive = false;
    double tool = 6.35, step = 2, allowance = .5, stepover = 2.5;
};
Json roughing_request(Json relief, const RoughingRequest &ask);
Change add_roughing(const Drawing &drawing, const std::string &file, const Json &answer, const RoughingRequest &ask);

}  // namespace surfaces
}  // namespace desktop
}  // namespace kerfkite

#endif
