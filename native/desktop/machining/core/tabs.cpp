#include "tabs.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>

#include "kerfkite/errors.hpp"
#include "values.hpp"

namespace kerfkite {
namespace desktop {
namespace machining {

Stations stations(const Json &path) {
    if (!path.is_array() || path.size() < 4) throw ValueError("Choose a closed contour.");
    const auto at = [&](size_t i, size_t axis) { return path.at(i).at(axis).get<double>(); };
    const size_t last = path.size() - 1;
    if (hypotenuse(at(last, 0) - at(0, 0), at(last, 1) - at(0, 1)) > 1e-6) throw ValueError("The cutter path must be closed.");
    Stations out;
    for (size_t i = 1; i <= last; ++i) {
        const double x = at(i - 1, 0), y = at(i - 1, 1), dx = at(i, 0) - x, dy = at(i, 1) - y, span = hypotenuse(dx, dy);
        if (!(span > 0)) continue;
        out.edges.push_back({x, y, dx, dy, span, out.length});
        out.length += span;
    }
    if (!(out.length > 0)) throw ValueError("Contour has no length.");
    return out;
}

Station nearest_station(const Stations &contour, double x, double y) {
    double best = std::numeric_limits<double>::infinity();
    Station out;
    for (const Stations::Edge &e : contour.edges) {
        const double t = std::max(0.0, std::min(1.0, ((x - e.x) * e.dx + (y - e.y) * e.dy) / (e.span * e.span)));
        const double off_x = x - e.x - t * e.dx, off_y = y - e.y - t * e.dy, gap = off_x * off_x + off_y * off_y;
        if (gap >= best) continue;
        best = gap;
        out.fraction = (e.at + t * e.span) / contour.length;
    }
    out.fraction = std::fmod(out.fraction, 1);
    out.distance = std::sqrt(best);
    return out;
}

std::array<double, 2> at_station(const Stations &contour, double fraction) {
    const double station = fraction * contour.length;
    const auto found = std::find_if(contour.edges.begin(), contour.edges.end(), [&](const Stations::Edge &e) { return e.at + e.span >= station; });
    const Stations::Edge &e = found == contour.edges.end() ? contour.edges.back() : *found;
    const double t = (station - e.at) / e.span;
    return {e.x + t * e.dx, e.y + t * e.dy};
}

std::vector<double> read_positions(const std::string &text) {
    if (trimmed(text).empty()) throw ValueError("Enter contour positions as percentages");
    std::vector<double> out;
    for (size_t from = 0; from <= text.size();) {
        const size_t comma = std::min(text.find(',', from), text.size());
        const std::string part = trimmed(text.substr(from, comma - from));
        if (part.empty()) throw ValueError("Empty tab position");
        out.push_back(number_from(part) / 100);
        from = comma + 1;
    }
    if (out.size() > 100 || std::any_of(out.begin(), out.end(), [](double v) { return !std::isfinite(v) || v < 0 || v >= 1; }))
        throw ValueError("Use 1 to 100 contour positions from 0% to less than 100%");
    return out;
}

std::vector<double> even_positions(double count) {
    if (!(count >= 1 && count <= 100) || count != std::floor(count)) throw ValueError("Use 1 to 100 tabs per contour");
    std::vector<double> out;
    for (double i = 0; i < count; ++i) out.push_back((i + 0.5) / count);
    return out;
}

std::string write_positions(std::vector<double> fractions) {
    for (double &value : fractions) value = std::min(99.99999, to_places(value * 100, 5));
    std::sort(fractions.begin(), fractions.end());
    std::string out;
    for (const double value : fractions) out += (out.empty() ? "" : ", ") + number_text(value);
    return out;
}

}  // namespace machining
}  // namespace desktop
}  // namespace kerfkite
