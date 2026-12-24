// Images as laser scan lines with a power for each step, and the material test grid (laser-workshop.js).
#ifndef KERFKITE_DESKTOP_ARTWORK_RASTER_HPP
#define KERFKITE_DESKTOP_ARTWORK_RASTER_HPP

#include <array>
#include <cstdint>
#include <vector>

#include "outline.hpp"

namespace kerfkite {
namespace desktop {
namespace artwork {

struct Pixels {
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;  // the top row first; not multiplied by alpha
};
// A part of an image drawn at another size; what is smaller is averaged. An image drawn at its own size stays as it is.
Pixels resampled(const Pixels &image, const std::array<double, 4> &part, int width, int height);
// The image laid on white.
Pixels on_white(Pixels image);

// The options are the members of a raster object's rasterRecipe: x, y, width, height, interval, overscan, brightness,
// contrast, gamma, threshold, slices, style (gray, threshold, dither, sliced), mask (none, ellipse, selection), invert,
// crop {left, top, right, bottom}; contours for the selection mask.
std::array<double, 4> source_part(double width, double height, const Json &crop);
std::array<int, 2> scan_size(const Json &options);
struct PowerMap {
    int columns = 0, rows = 0;
    std::vector<double> values;  // 0 to 1, the top row first
};
PowerMap power_map(const std::vector<uint8_t> &rgba, const Json &options);
struct Scan {
    Outlines paths;
    std::vector<std::vector<double>> powers;  // each drives the step that ends there
};
Scan scan_lines(const PowerMap &map, const Json &options);
Scan sliced_lines(const PowerMap &map, const Json &options);

// The objects of a grid of samples: feed grows upwards, power to the right. Options: x, y, rows, cols, size, gap,
// feedMin, feedMax, powerMin, powerMax, maxS, pattern (outline, hatch), interval, bedWidth, bedHeight.
Json material_grid(const Json &options);

}  // namespace artwork
}  // namespace desktop
}  // namespace kerfkite

#endif
