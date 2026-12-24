// Drawings to and from SVG: studio/static/svg-import.js and the SVG of transfer.js. Planar geometry only, sampled at
// 0.25 mm or finer on the work.
#ifndef KERFKITE_DESKTOP_FILES_SVG_HPP
#define KERFKITE_DESKTOP_FILES_SVG_HPP

#include <array>
#include <string>

#include "kerfkite/json.hpp"

namespace kerfkite {
namespace desktop {
namespace files {

struct SvgPlace {
    std::array<double, 4> box{};  // X, Y, width, height the artwork is fitted to
    bool physical = false;        // the page at its own size instead, its lower left corner at X and Y
    std::array<double, 2> bed{};  // the work area
};

// The paths of the visible outlines, in work millimetres. Throws ValueError in the web editor's words.
Json parse_svg(const std::string &text, const SvgPlace &place);
// Every object's outline on a page of the work area's size.
std::string svg_text(const Json &objects, double width, double height);

}  // namespace files
}  // namespace desktop
}  // namespace kerfkite

#endif
