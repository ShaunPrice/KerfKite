#include "raster.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {
namespace artwork {

namespace {

double number(const Json &options, const char *name) {
    return options.is_object() && options.contains(name) && options.at(name).is_number() ? options.at(name).get<double>() : std::numeric_limits<double>::quiet_NaN();
}
double number(const Json &options, const char *name, const char *label, double low, double high, bool whole = false) {
    return limited(number(options, name), label, low, high, whole);
}
std::string word(const Json &options, const char *name) {
    return options.contains(name) && options.at(name).is_string() ? options.at(name).get<std::string>() : std::string();
}
double clamped(double value) { return std::max(0.0, std::min(1.0, value)); }

// One axis of a picture drawn at another size: for each new pixel, the old ones and their shares. A triangle as wide as
// the larger of the two pixels.
struct Share {
    int from;
    std::vector<double> parts;
};
std::vector<Share> shares(int size, double start, double length, int count) {
    std::vector<Share> out;
    const double step = length / count, reach = std::max(1.0, step);
    for (int i = 0; i < count; ++i) {
        const double centre = start + (i + .5) * step;
        // Only what lies within the part itself, so that a crop leaves no trace of what it cuts off.
        const int low = std::max(0, static_cast<int>(std::floor(start))), high = std::min(size, static_cast<int>(std::ceil(start + length)));
        const int from = std::max(low, static_cast<int>(std::floor(centre - reach))), to = std::min(high, static_cast<int>(std::ceil(centre + reach)));
        Share share{from, {}};
        double sum = 0;
        for (int k = from; k < to; ++k) {
            share.parts.push_back(std::max(0.0, 1 - std::fabs(k + .5 - centre) / reach));
            sum += share.parts.back();
        }
        if (!(sum > 0)) share = {std::max(low, std::min(high - 1, static_cast<int>(std::floor(centre)))), {1}}, sum = 1;
        for (double &part : share.parts) part /= sum;
        out.push_back(std::move(share));
    }
    return out;
}

double contour_points(const Json &contours) {
    if (!contours.is_array() || contours.empty()) throw ValueError("Select a closed artwork outline for the mask.");
    size_t count = 0;
    for (const Outline &path : outlines_of(contours)) {
        if (path.size() < 4 || std::hypot(path.front()[0] - path.back()[0], path.front()[1] - path.back()[1]) > 1e-6) throw ValueError("Close every contour in the selected mask.");
        count += path.size();
    }
    return static_cast<double>(count);
}

const char kLaser[] = R"({"mode":"laser","operation":"line","laser_pattern":"continuous","lead_shape":"straight","passes":1,"lead_in":0,"lead_out":0,
    "ramp_in":0,"ramp_out":0,"start_power":100,"end_power":100})";

}  // namespace

Pixels resampled(const Pixels &image, const std::array<double, 4> &part, int width, int height) {
    if (image.width == width && image.height == height && part == std::array<double, 4>{0, 0, static_cast<double>(width), static_cast<double>(height)}) return image;
    const std::vector<Share> across = shares(image.width, part[0], part[2], width), down = shares(image.height, part[1], part[3], height);
    Pixels out{width, height, std::vector<uint8_t>(static_cast<size_t>(width) * static_cast<size_t>(height) * 4)};
    // Colours count by their alpha. Row by row across, then down.
    const size_t span = static_cast<size_t>(width) * 4;
    const int first = down.front().from, last = down.back().from + static_cast<int>(down.back().parts.size());
    std::vector<double> rows(static_cast<size_t>(last - first) * span);
    for (int y = first; y < last; ++y)
        for (int x = 0; x < width; ++x) {
            const Share &share = across[static_cast<size_t>(x)];
            double *to = &rows[static_cast<size_t>(y - first) * span + static_cast<size_t>(x) * 4];
            for (size_t k = 0; k < share.parts.size(); ++k) {
                const uint8_t *from = &image.rgba[(static_cast<size_t>(y) * static_cast<size_t>(image.width) + static_cast<size_t>(share.from) + k) * 4];
                const double weight = share.parts[k] * from[3];
                for (size_t c = 0; c < 3; ++c) to[c] += weight * from[c];
                to[3] += weight;
            }
        }
    for (int y = 0; y < height; ++y) {
        const Share &share = down[static_cast<size_t>(y)];
        for (int x = 0; x < width; ++x) {
            double sum[4] = {0, 0, 0, 0};
            for (size_t k = 0; k < share.parts.size(); ++k)
                for (size_t c = 0; c < 4; ++c) sum[c] += share.parts[k] * rows[(static_cast<size_t>(share.from - first) + k) * span + static_cast<size_t>(x) * 4 + c];
            uint8_t *to = &out.rgba[static_cast<size_t>(y) * span + static_cast<size_t>(x) * 4];
            for (size_t c = 0; c < 3; ++c) to[c] = static_cast<uint8_t>(sum[3] > 0 ? std::min(255.0, std::floor(sum[c] / sum[3] + .5)) : 0);
            to[3] = static_cast<uint8_t>(std::min(255.0, std::floor(sum[3] + .5)));
        }
    }
    return out;
}

Pixels on_white(Pixels image) {
    for (size_t i = 0; i + 3 < image.rgba.size(); i += 4) {
        const double alpha = image.rgba[i + 3] / 255.0;
        for (size_t c = 0; c < 3; ++c) image.rgba[i + c] = static_cast<uint8_t>(std::floor(image.rgba[i + c] * alpha + 255 * (1 - alpha) + .5));
        image.rgba[i + 3] = 255;
    }
    return image;
}

std::array<double, 4> source_part(double width, double height, const Json &crop) {
    const double left = number(crop, "left", "Crop left", 0, 99.99) / 100, top = number(crop, "top", "Crop top", 0, 99.99) / 100,
                 right = number(crop, "right", "Crop right", 0, 99.99) / 100, bottom = number(crop, "bottom", "Crop bottom", 0, 99.99) / 100;
    if (left + right >= 1 || top + bottom >= 1) throw ValueError("Leave a positive image width and height after cropping.");
    return {left * width, top * height, (1 - left - right) * width, (1 - top - bottom) * height};
}

std::array<int, 2> scan_size(const Json &options) {
    const double width = number(options, "width", "Width", .001, 2000), height = number(options, "height", "Height", .001, 2000),
                 interval = number(options, "interval", "Interval", .05, 10);
    number(options, "overscan", "Overscan", 0, 50);
    const double columns = std::ceil(width / interval), rows = std::ceil(height / interval);
    if (columns * rows > 60000 || rows > 2500) throw ValueError("Increase the interval or reduce the size to stay within 60,000 pixels and 2,500 scanlines.");
    return {static_cast<int>(columns), static_cast<int>(rows)};
}

PowerMap power_map(const std::vector<uint8_t> &rgba, const Json &options) {
    const std::array<int, 2> grid = scan_size(options);
    const int columns = grid[0], rows = grid[1];
    const double width = number(options, "width"), height = number(options, "height"), x = number(options, "x"), y = number(options, "y");
    const size_t count = static_cast<size_t>(columns) * static_cast<size_t>(rows);
    if (rgba.size() != count * 4) throw ValueError("Image samples do not match the scan resolution.");
    const double brightness = number(options, "brightness", "Brightness", -100, 100), contrast = number(options, "contrast", "Contrast", -100, 100),
                 gamma = number(options, "gamma", "Gamma", .1, 5), threshold = number(options, "threshold", "Threshold", 0, 100);
    const std::string style = word(options, "style"), mask = word(options, "mask");
    const bool invert = options.contains("invert") && options.at("invert") == Json(true);
    const auto one_of = [](const std::string &value, std::initializer_list<const char *> all) { return std::find(all.begin(), all.end(), value) != all.end(); };
    if (!one_of(style, {"gray", "threshold", "dither", "sliced"}) || !one_of(mask, {"none", "ellipse", "selection"})) throw ValueError("Unknown raster mode or mask.");
    Outlines contours;
    if (mask == "selection") {
        const Json &given = options.contains("contours") ? options.at("contours") : Json();
        if (contour_points(given) * rows > 3000000) throw ValueError("Reduce mask complexity or scan resolution.");
        contours = outlines_of(given);
    }
    PowerMap out{columns, rows, std::vector<double>(count, 0)};
    std::vector<bool> allowed(count, false);
    const double gain = contrast == 100 ? 1e6 : (100 + contrast) / (100 - contrast);
    for (int j = 0; j < rows; ++j) {
        const double v = (j + .5) / rows, level = y + height * (1 - v);
        std::vector<double> crossings;
        for (const Outline &path : contours)
            for (size_t i = 1; i < path.size(); ++i) {
                const Point &a = path[i - 1], &b = path[i];
                if ((a[1] > level) != (b[1] > level)) crossings.push_back(a[0] + (level - a[1]) * (b[0] - a[0]) / (b[1] - a[1]));
            }
        std::sort(crossings.begin(), crossings.end());
        size_t crossed = 0;
        for (int i = 0; i < columns; ++i) {
            const size_t index = static_cast<size_t>(j) * static_cast<size_t>(columns) + static_cast<size_t>(i);
            const uint8_t *pixel = &rgba[index * 4];
            const double u = (i + .5) / columns;
            while (crossed < crossings.size() && crossings[crossed] <= x + width * u) ++crossed;
            if (!pixel[3] || (mask == "ellipse" && (2 * u - 1) * (2 * u - 1) + (2 * v - 1) * (2 * v - 1) > 1) || (mask == "selection" && crossed % 2 == 0)) continue;
            allowed[index] = true;
            const double luminance = (.2126 * pixel[0] + .7152 * pixel[1] + .0722 * pixel[2]) / 255;
            const double light = std::pow(clamped((luminance - .5) * gain + .5 + brightness / 100), 1 / gamma);
            out.values[index] = (invert ? light : 1 - light) * pixel[3] / 255;
        }
    }
    if (style != "threshold" && style != "dither") return out;
    const auto pass_on = [&](int i, int j, double error) {
        const size_t k = static_cast<size_t>(j) * static_cast<size_t>(columns) + static_cast<size_t>(i);
        if (i >= 0 && i < columns && j < rows && allowed[k]) out.values[k] += error;
    };
    for (int j = 0; j < rows; ++j)
        for (int i = 0; i < columns; ++i) {
            const size_t k = static_cast<size_t>(j) * static_cast<size_t>(columns) + static_cast<size_t>(i);
            if (!allowed[k]) continue;
            const double before = out.values[k];
            out.values[k] = before > 1 - threshold / 100 ? 1 : 0;  // what equals the threshold is white
            if (style == "threshold") continue;
            const double error = before - out.values[k];
            pass_on(i + 1, j, error * 7 / 16);
            pass_on(i - 1, j + 1, error * 3 / 16);
            pass_on(i, j + 1, error * 5 / 16);
            pass_on(i + 1, j + 1, error / 16);
        }
    return out;
}

Scan scan_lines(const PowerMap &map, const Json &options) {
    const double x = number(options, "x"), y = number(options, "y"), width = number(options, "width"), height = number(options, "height"), overscan = number(options, "overscan");
    Scan out;
    for (int row = 0; row < map.rows; ++row) {
        const double level = y + height * (1 - (row + .5) / map.rows);
        const bool back = row % 2 == 1;
        const double from = back ? x + width : x, to = back ? x : x + width, direction = back ? -1 : 1;
        Outline line;
        std::vector<double> powers;
        const auto add = [&](double at, double power) {
            line.push_back({at, level});
            powers.push_back(power);
        };
        if (overscan != 0) add(from - direction * overscan, 0);
        add(from, 0);
        for (int i = 0; i < map.columns; ++i)
            add(from + direction * (i + 1) * width / map.columns, map.values[static_cast<size_t>(row) * static_cast<size_t>(map.columns) + static_cast<size_t>(back ? map.columns - 1 - i : i)]);
        if (overscan != 0) add(to + direction * overscan, 0);
        out.paths.push_back(std::move(line));
        out.powers.push_back(std::move(powers));
    }
    return out;
}

Scan sliced_lines(const PowerMap &map, const Json &options) {
    const double x = number(options, "x"), y = number(options, "y"), width = number(options, "width"), height = number(options, "height"), overscan = number(options, "overscan"),
                 slices = number(options, "slices", "Depth slices", 2, 64, true);
    if (static_cast<double>(map.rows) * map.columns * slices > 2000000) throw ValueError("Reduce the image size, resolution or depth slices.");
    std::vector<int> counts;
    for (const double value : map.values) counts.push_back(static_cast<int>(std::floor(clamped(value) * slices + .5)));
    Scan out;
    size_t points = 0;
    // Each slice is one exposure of what still needs it. Neighbours of the same power are one move.
    for (int pass = 1; pass <= static_cast<int>(slices); ++pass)
        for (int row = 0; row < map.rows; ++row) {
            const bool back = row % 2 == 1;
            const double direction = back ? -1 : 1, from = back ? x + width : x, level = y + height * (1 - (row + .5) / map.rows);
            Outline line{{from - direction * overscan, level}};
            std::vector<double> powers{0};
            if (overscan != 0) {
                line.push_back({from, level});
                powers.push_back(0);
            }
            bool active = false;
            for (int column = 0; column < map.columns; ++column) {
                const double power = counts[static_cast<size_t>(row) * static_cast<size_t>(map.columns) + static_cast<size_t>(back ? map.columns - 1 - column : column)] >= pass ? 1 : 0;
                const Point end{from + direction * (column + 1) * width / map.columns, level};
                if (column > 0 && power == powers.back()) {
                    line.back() = end;
                } else {
                    line.push_back(end);
                    powers.push_back(power);
                }
                active = active || power == 1;
            }
            if (!active) continue;
            if (overscan != 0) {
                line.push_back({from + direction * (width + overscan), level});
                powers.push_back(0);
            }
            points += line.size();
            if (points > 60000 || out.paths.size() >= 2500) throw ValueError("Reduce the slice count, size or resolution to fit 60,000 vertices and 2,500 scanlines.");
            out.paths.push_back(std::move(line));
            out.powers.push_back(std::move(powers));
        }
    if (out.paths.empty()) throw ValueError("The depth map gives zero exposure at every pixel.");
    return out;
}

Json material_grid(const Json &options) {
    const double rows = number(options, "rows", "Feed steps", 2, 10, true), columns = number(options, "cols", "Power steps", 2, 10, true),
                 size = number(options, "size", "Cell size", 1, 100), gap = number(options, "gap", "Gap", .1, 100),
                 feed_low = number(options, "feedMin", "Minimum feed", 1, 10000), feed_high = number(options, "feedMax", "Maximum feed", feed_low, 10000),
                 power_low = number(options, "powerMin", "Minimum power", .01, 100), power_high = number(options, "powerMax", "Maximum power", power_low, 100),
                 full = number(options, "maxS", "Controller power scale", 1, 100000, true);
    if (feed_low == feed_high || power_low == power_high) throw ValueError("Choose a range for both feed and power.");
    const double bed_width = number(options, "bedWidth"), bed_height = number(options, "bedHeight");
    const double x = number(options, "x", "Grid X", 0, bed_width), y = number(options, "y", "Grid Y", 0, bed_height);
    if (x + columns * size + (columns - 1) * gap > bed_width || y + rows * size + (rows - 1) * gap > bed_height) throw ValueError("Material grid exceeds the work area.");
    const std::string pattern = word(options, "pattern");
    if (pattern != "outline" && pattern != "hatch") throw ValueError("Choose an outline or hatch sample.");
    int lines = 1;
    if (pattern == "hatch") {
        lines = static_cast<int>(std::ceil(size / number(options, "interval", "Hatch interval", .05, 10)));
        if (lines * rows * columns > 2500) throw ValueError("Choose a larger hatch interval or a smaller grid.");
    }
    const auto nearest = [](double value) { return std::floor(value + .5); };
    // One decimal, rounded as JavaScript's toFixed does: by the exact value, a tie upwards.
    const auto tenths = [](double value) {
        double n = std::floor(value * 10 + .5);
        if (std::fma(value, 10, .5 - n) < 0) n -= 1;
        const long long whole = static_cast<long long>(n);
        return std::to_string(whole / 10) + "." + std::to_string(whole % 10);
    };
    Json out = Json::array();
    for (int row = 0; row < static_cast<int>(rows); ++row)
        for (int column = 0; column < static_cast<int>(columns); ++column) {
            const double left = x + column * (size + gap), bottom = y + row * (size + gap);
            const double feed = nearest(10 * (feed_low + (feed_high - feed_low) * row / (rows - 1))) / 10;
            const double percent = power_low + (power_high - power_low) * column / (columns - 1), power = nearest(full * percent / 100);
            if (power < 1) throw ValueError("The lowest power rounds to zero on this controller scale.");
            Outlines paths;
            if (pattern == "outline") paths.push_back({{left, bottom}, {left + size, bottom}, {left + size, bottom + size}, {left, bottom + size}, {left, bottom}});
            else
                for (int i = 0; i < lines; ++i) {
                    const double level = bottom + (i + .5) * size / lines;
                    paths.push_back(i % 2 ? Outline{{left + size, level}, {left, level}} : Outline{{left, level}, {left + size, level}});
                }
            Json cell = Json::object();
            cell["name"] = "Material test \xc2\xb7 " + number_text(feed) + " mm/min \xc2\xb7 " + tenths(percent) + "% (S" + number_text(power) + ")";
            cell["paths"] = to_json(paths);
            cell["operationSettings"] = Json::parse(kLaser);
            cell["operationSettings"]["feed"] = feed;
            cell["operationSettings"]["power"] = power;
            out.push_back(std::move(cell));
        }
    return out;
}

}  // namespace artwork
}  // namespace desktop
}  // namespace kerfkite
