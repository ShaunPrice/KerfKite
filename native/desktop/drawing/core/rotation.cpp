#include "rotation.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {

namespace {

Box rotation_box(const Json &paths) {
    if (!paths.is_array() || paths.empty()) throw ValueError("Select vector geometry to rotate.");
    size_t count = 0;
    for (const Json &path : paths) {
        if (!path.is_array()) throw ValueError("Invalid geometry");
        for (const Json &p : path)
            if (++count > 100000 || !p.is_array() || p.size() < 2 || !p.at(0).is_number() || !p.at(1).is_number() || !std::isfinite(p.at(0).get<double>()) ||
                !std::isfinite(p.at(1).get<double>()))
                throw ValueError("Invalid or oversized rotation geometry");
    }
    if (!count) throw ValueError("Empty rotation geometry");
    return bounds(paths);
}

double length_or_one(double value) { return value > 0 ? value : 1; }

}  // namespace

Point rotation_pivot(const Json &object) {
    const Json *paths = member(object, "paths");
    const Box box = rotation_box(paths ? *paths : Json());
    const Json *kept = member(object, "rotationPivot"), *u = kept ? member(*kept, "u") : nullptr, *v = kept ? member(*kept, "v") : nullptr;
    if (u && v && u->is_number() && v->is_number())
        return {box[0] + u->get<double>() * length_or_one(box[2] - box[0]), box[1] + v->get<double>() * length_or_one(box[3] - box[1])};
    return {(box[0] + box[2]) / 2, (box[1] + box[3]) / 2};
}

Json relative_pivot(const Json &paths, const Point &pivot) {
    if (!std::isfinite(pivot[0]) || !std::isfinite(pivot[1])) throw ValueError("Invalid pivot");
    const Box box = rotation_box(paths);
    Json out = Json::object();
    out["u"] = (pivot[0] - box[0]) / length_or_one(box[2] - box[0]);
    out["v"] = (pivot[1] - box[1]) / length_or_one(box[3] - box[1]);
    return out;
}

Affine turn_about(const Point &p, double angle) {
    const double c = std::cos(angle), s = std::sin(angle);
    return {c, s, -s, c, p[0] - p[0] * c + p[1] * s, p[1] - p[0] * s - p[1] * c};
}

Json rotated(Json object, double angle, double width, double height) {
    if (object.contains("surface"))
        throw ValueError("Surface relief cannot be rotated here; regenerate its surface and toolpaths in the required orientation.");
    if (!std::isfinite(angle) || !(width > 0) || !(height > 0) || !std::isfinite(width) || !std::isfinite(height) || std::fabs(angle) > kPi * 10000)
        throw ValueError("Invalid rotation or work area");
    const Point pivot = rotation_pivot(object);
    const double c = std::cos(angle), s = std::sin(angle);
    for (Json &path : object.at("paths"))
        for (Json &p : path) {
            const double dx = p.at(0).get<double>() - pivot[0], dy = p.at(1).get<double>() - pivot[1];
            const double x = pivot[0] + dx * c - dy * s, y = pivot[1] + dx * s + dy * c;
            if (!(x >= -1e-8 && y >= -1e-8 && x <= width + 1e-8 && y <= height + 1e-8))
                throw ValueError("Rotation exceeds the work area. Move the object inward or change the pivot.");
            p = write_point({std::max(0.0, std::min(width, x)), std::max(0.0, std::min(height, y))});
        }
    object["rotationPivot"] = relative_pivot(object.at("paths"), pivot);
    return object;
}

double turn_between(const Point &start, const Point &end, const Point &pivot, bool steps) {
    double a = std::atan2(end[1] - pivot[1], end[0] - pivot[0]) - std::atan2(start[1] - pivot[1], start[0] - pivot[0]);
    a = std::atan2(std::sin(a), std::cos(a));
    return steps ? std::floor(a / (kPi / 12) + .5) * kPi / 12 : a;
}

}  // namespace desktop
}  // namespace kerfkite
