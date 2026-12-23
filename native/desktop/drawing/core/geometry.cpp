#include "geometry.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "kerfkite/decimal.hpp"
#include "kerfkite/errors.hpp"
#include "kerfkite/number_text.hpp"

namespace kerfkite {
namespace desktop {

namespace {
constexpr double kFar = std::numeric_limits<double>::infinity();
}

Affine fitting(const Box &from, const Box &to) {
    const double width = from[2] - from[0], height = from[3] - from[1];
    const double sx = width > 0 ? (to[2] - to[0]) / width : 1, sy = height > 0 ? (to[3] - to[1]) / height : 1;
    return {sx, 0, 0, sy, to[0] - from[0] * sx, to[1] - from[1] * sy};
}

Paths read_paths(const Json &paths) {
    if (!paths.is_array()) throw ValueError("Invalid geometry");
    Paths out;
    out.reserve(paths.size());
    for (const Json &path : paths) {
        if (!path.is_array()) throw ValueError("Invalid geometry");
        Path line;
        line.reserve(path.size());
        for (const Json &p : path) {
            if (!p.is_array() || p.size() < 2 || !p.at(0).is_number() || !p.at(1).is_number()) throw ValueError("Invalid geometry");
            line.push_back({p.at(0).get<double>(), p.at(1).get<double>()});
        }
        out.push_back(std::move(line));
    }
    return out;
}

Json write_point(const Point &point) { return Json::array({Json(point[0]), Json(point[1])}); }

Json write_paths(const Paths &paths) {
    Json out = Json::array();
    for (const Path &path : paths) {
        Json line = Json::array();
        for (const Point &p : path) line.push_back(write_point(p));
        out.push_back(std::move(line));
    }
    return out;
}

Box bounds(const Paths &paths) {
    Box box{kFar, kFar, -kFar, -kFar};
    for (const Path &path : paths)
        for (const Point &p : path) box = {std::min(box[0], p[0]), std::min(box[1], p[1]), std::max(box[2], p[0]), std::max(box[3], p[1])};
    return box;
}

Box bounds(const Json &paths) {
    Box box{kFar, kFar, -kFar, -kFar};
    for (const Json &path : paths)
        for (const Json &p : path) {
            const double x = p.at(0).get<double>(), y = p.at(1).get<double>();
            box = {std::min(box[0], x), std::min(box[1], y), std::max(box[2], x), std::max(box[3], y)};
        }
    return box;
}

Box joined(const Box &a, const Box &b) { return {std::min(a[0], b[0]), std::min(a[1], b[1]), std::max(a[2], b[2]), std::max(a[3], b[3])}; }

void transform(Json &paths, const Affine &by) {
    for (Json &path : paths)
        for (Json &p : path) {
            const Point to = by({p.at(0).get<double>(), p.at(1).get<double>()});
            p.at(0) = to[0];
            p.at(1) = to[1];
        }
}

const Json *member(const Json &object, const char *name) {
    if (!object.is_object()) return nullptr;
    const auto found = object.find(name);
    return found == object.end() ? nullptr : &*found;
}

double as_number(const Json &value) {
    if (value.is_number()) return value.get<double>();
    if (value.is_null()) return 0;
    if (value.is_boolean()) return value.get<bool>() ? 1 : 0;
    double out = std::numeric_limits<double>::quiet_NaN();
    if (value.is_string()) {
        const std::string &words = value.get_ref<const std::string &>();
        const size_t first = words.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) return 0;
        const size_t last = words.find_last_not_of(" \t\r\n") + 1;
        if (!text::parse_double(words.data() + first, words.data() + last, out)) out = std::numeric_limits<double>::quiet_NaN();
    }
    return out;
}

double as_number(const Json &object, const char *name) {
    const Json *found = member(object, name);
    return found ? as_number(*found) : std::numeric_limits<double>::quiet_NaN();
}

Json number_json(double value) { return std::fabs(value) < 1e15 && value == std::trunc(value) ? Json(static_cast<long long>(value)) : Json(value); }

std::string number_words(double value) {
    std::string out;
    text::append_repr(out, value);
    if (out.size() > 2 && out.compare(out.size() - 2, 2, ".0") == 0) out.resize(out.size() - 2);
    return out;
}

}  // namespace desktop
}  // namespace kerfkite
