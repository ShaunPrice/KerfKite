// Pictures traced to outlines or stroke centrelines, in pixels with Y down until placed() (camera-trace.js).
#ifndef KERFKITE_DESKTOP_ARTWORK_TRACE_HPP
#define KERFKITE_DESKTOP_ARTWORK_TRACE_HPP

#include <cstdint>

#include "outline.hpp"

namespace kerfkite {
namespace desktop {
namespace artwork {

constexpr int kTraceSide = 384;  // a picture is reduced to this before it is traced
using Mask = std::vector<uint8_t>;  // 1 where something is, row by row from the top

Mask threshold_mask(const std::vector<uint8_t> &rgba, int width, int height, double level, bool invert);
Outlines contours(const Mask &mask, int width, int height, double least_area);
Mask skeleton(const Mask &mask, int width, int height);
Outlines centrelines(const Mask &mask, int width, int height, double least_length);
Outlines placed(const Outlines &paths, double pixel_width, double pixel_height, double width, double height, double x, double y);

}  // namespace artwork
}  // namespace desktop
}  // namespace kerfkite

#endif
