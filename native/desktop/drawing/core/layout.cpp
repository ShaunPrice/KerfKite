#include "layout.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {

namespace {

constexpr double kFar = std::numeric_limits<double>::infinity();

bool one_of(const std::string &value, std::initializer_list<const char *> all) { return std::find(all.begin(), all.end(), value) != all.end(); }

const std::string *group_of(const Json &object) {
    const Json *id = member(object, "layoutGroup");
    return id && id->is_string() && !id->get_ref<const std::string &>().empty() ? &id->get_ref<const std::string &>() : nullptr;
}

}  // namespace

Box extent(const Json &object) {
    const Json *paths = member(object, "paths");
    if (!paths || !paths->is_array()) throw ValueError("Invalid object paths");
    Box box{kFar, kFar, -kFar, -kFar};
    size_t count = 0;
    for (const Json &path : *paths) {
        if (!path.is_array() || path.size() < 2) throw ValueError("Each path needs at least two points");
        for (const Json &p : path) {
            if (!p.is_array() || p.size() != 2 || !p.at(0).is_number() || !p.at(1).is_number() || !std::isfinite(p.at(0).get<double>()) ||
                !std::isfinite(p.at(1).get<double>()))
                throw ValueError("Object has invalid coordinates");
            const double x = p.at(0).get<double>(), y = p.at(1).get<double>();
            box = {std::min(box[0], x), std::min(box[1], y), std::max(box[2], x), std::max(box[3], y)};
            if (++count > 100000) throw ValueError("Simplify artwork before arranging it");
        }
    }
    if (!count) throw ValueError("Empty objects cannot be arranged");
    return box;
}

Box extent(const Json &objects, const std::vector<size_t> &indexes) {
    Box box{kFar, kFar, -kFar, -kFar};
    for (const size_t index : indexes) box = joined(box, extent(objects.at(index)));
    return box;
}

std::vector<Shift> arranged(const Json &objects, const std::vector<size_t> &indexes, const std::string &mode, double width, double height,
                            const std::string &reference) {
    if (!one_of(mode, {"left", "right", "top", "bottom", "centre-x", "centre-y", "centre", "distribute-x", "distribute-y"}) ||
        !one_of(reference, {"selection", "bed"}))
        throw ValueError("Unknown layout operation");
    std::vector<size_t> sorted = indexes;
    std::sort(sorted.begin(), sorted.end());
    if (!objects.is_array() || indexes.empty() || std::adjacent_find(sorted.begin(), sorted.end()) != sorted.end() || sorted.back() >= objects.size())
        throw ValueError("Choose valid, distinct objects");
    if (!(width > 0 && width <= 2000 && height > 0 && height <= 2000)) throw ValueError("Set a valid work area first");
    struct Row {
        Shift shift;
        Box box;
    };
    std::vector<Row> rows;
    for (const size_t index : indexes) rows.push_back({{index, 0, 0}, extent(objects.at(index))});
    const bool bed = reference == "bed";
    if (!bed && rows.size() < 2) throw ValueError("Choose at least two objects, or align one to the work area");
    Box box = bed ? Box{0, 0, width, height} : rows[0].box;
    if (!bed)
        for (const Row &row : rows) box = joined(box, row.box);
    if (one_of(mode, {"distribute-x", "distribute-y"})) {
        if (rows.size() < 3) throw ValueError("Distribution needs at least three objects");
        const size_t axis = mode == "distribute-x" ? 0 : 1;
        std::sort(rows.begin(), rows.end(),
                  [axis](const Row &a, const Row &b) { return a.box[axis] != b.box[axis] ? a.box[axis] < b.box[axis] : a.shift.index < b.shift.index; });
        double total = 0;
        for (const Row &row : rows) total += row.box[axis + 2] - row.box[axis];
        const double gap = (box[axis + 2] - box[axis] - total) / static_cast<double>(rows.size() - 1);
        if (gap < -1e-9) throw ValueError("There is not enough space for equal non-overlapping gaps; spread the objects or use the work area");
        double cursor = box[axis];
        for (Row &row : rows) {
            (axis ? row.shift.dy : row.shift.dx) = cursor - row.box[axis];
            cursor += row.box[axis + 2] - row.box[axis] + std::max(0.0, gap);
        }
    } else {
        for (Row &row : rows) {
            const Box &b = row.box;
            if (mode == "left") row.shift.dx = box[0] - b[0];
            if (mode == "right") row.shift.dx = box[2] - b[2];
            if (mode == "bottom") row.shift.dy = box[1] - b[1];
            if (mode == "top") row.shift.dy = box[3] - b[3];
            if (one_of(mode, {"centre-x", "centre"})) row.shift.dx = (box[0] + box[2] - b[0] - b[2]) / 2;
            if (one_of(mode, {"centre-y", "centre"})) row.shift.dy = (box[1] + box[3] - b[1] - b[3]) / 2;
        }
    }
    std::vector<Shift> out;
    for (const Row &row : rows) {
        const Box &b = row.box;
        const Shift &s = row.shift;
        if (b[0] + s.dx < -1e-9 || b[1] + s.dy < -1e-9 || b[2] + s.dx > width + 1e-9 || b[3] + s.dy > height + 1e-9)
            throw ValueError("Layout would place artwork outside the work area");
        out.push_back(s);
    }
    return out;
}

void shift_objects(Json &objects, const std::vector<Shift> &shifts) {
    for (const Shift &s : shifts) {
        if (!std::isfinite(s.dx) || !std::isfinite(s.dy)) throw ValueError("Invalid translation");
        Json &object = objects.at(s.index);
        transform(object.at("paths"), {1, 0, 0, 1, s.dx, s.dy});
        for (const char *key : {"gear", "surface"}) {
            const Json *kept = member(object, key);
            if (!kept || !kept->is_object()) continue;
            for (const auto &[axis, by] : {std::pair{"x", s.dx}, {"y", s.dy}}) {
                const Json *at = member(*kept, axis);
                if (at && !at->is_null() && std::isfinite(as_number(*at))) object.at(key)[axis] = as_number(*at) + by;
            }
        }
    }
}

std::vector<size_t> group_members(const Json &objects, size_t index) {
    if (index >= objects.size()) return {};
    const std::string *id = group_of(objects.at(index));
    if (!id) return {index};
    std::vector<size_t> out;
    for (size_t i = 0; i < objects.size(); ++i) {
        const std::string *other = group_of(objects.at(i));
        if (other && *other == *id) out.push_back(i);
    }
    return out;
}

std::vector<size_t> with_groups(const Json &objects, const std::vector<size_t> &indexes) {
    std::vector<size_t> out;
    for (const size_t index : indexes)
        for (const size_t each : group_members(objects, index)) out.push_back(each);
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

SnapSettings snap_settings(const Json &saved) {
    SnapSettings out;
    const auto on = [&](const char *name) {
        const Json *found = member(saved, name);
        return found && found->is_boolean() && found->get<bool>();
    };
    out.grid = on("grid");
    out.vertices = on("vertices");
    const Json *pitch = member(saved, "pitch");
    if (pitch && pitch->is_number() && pitch->get<double>() >= .01 && pitch->get<double>() <= 100) out.pitch = pitch->get<double>();
    return out;
}

namespace {
// Of points equally near, the last.
bool find_nearest(const Point &point, const Path &points, double reach, Point &best) {
    double least = reach * reach;
    bool any = false;
    for (const Point &p : points) {
        const double dx = point[0] - p[0], dy = point[1] - p[1], d = dx * dx + dy * dy;
        if (d > least) continue;
        best = p;
        least = d;
        any = true;
    }
    return any;
}
}  // namespace

Point nearest_point(const Point &point, const Path &points, double reach) {
    Point best = point;
    find_nearest(point, points, reach, best);
    return best;
}

void SnapPoints::add(const Json &paths) {
    for (const Json &path : paths)
        for (const Json &p : path) {
            const Point at{p.at(0).get<double>(), p.at(1).get<double>()};
            squares_[key(std::floor(at[0] / reach_), std::floor(at[1] / reach_))].push_back(at);
        }
}

Point SnapPoints::nearest(const Point &point, bool &any) const {
    const double ix = std::floor(point[0] / reach_), iy = std::floor(point[1] / reach_);
    Path nearby;
    for (int x = -1; x <= 1; ++x)
        for (int y = -1; y <= 1; ++y) {
            const auto square = squares_.find(key(ix + x, iy + y));
            if (square != squares_.end()) nearby.insert(nearby.end(), square->second.begin(), square->second.end());
        }
    Point best = point;
    any = find_nearest(point, nearby, reach_, best);
    return best;
}

bool snapped(Point &point, const SnapPoints &points, const SnapSettings &settings) {
    bool any = false;
    if (settings.vertices) point = points.nearest(point, any);
    if (any || !settings.grid) return any;
    for (double &v : point) v = std::floor(v / settings.pitch + .5) * settings.pitch;
    return true;
}

}  // namespace desktop
}  // namespace kerfkite
