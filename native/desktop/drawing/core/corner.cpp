#include "corner.hpp"

#include <algorithm>
#include <cmath>

#include "kerfkite/errors.hpp"
#include "rotation.hpp"

namespace kerfkite {
namespace desktop {

namespace {

constexpr double kEps = 1e-8;

double distance(const Point &a, const Point &b) { return std::hypot(a[0] - b[0], a[1] - b[1]); }
double clamp(double t) { return std::max(0.0, std::min(1.0, t)); }
double between(double a, double b, double t) { return a + (b - a) * t; }
Point point_at(const Point &a, const Point &b, double t) { return {between(a[0], b[0], t), between(a[1], b[1], t)}; }

// An imported straight line can hold many sampled vertices: from the picked edge on through what lies on the same line,
// as far as the first bend or reversal.
std::pair<size_t, size_t> straight_run(const Path &path, size_t edge) {
    size_t first = edge, last = edge + 1;
    const auto continues = [](const Point &a, const Point &b, const Point &c) {
        const double dx = c[0] - a[0], dy = c[1] - a[1], length = std::hypot(dx, dy);
        if (length < kEps) return false;
        const double along = ((b[0] - a[0]) * dx + (b[1] - a[1]) * dy) / length, off = std::fabs((b[0] - a[0]) * dy - (b[1] - a[1]) * dx) / length;
        return along >= 0 && along <= length && off <= 0.00005;
    };
    while (first > 0 && continues(path[first - 1], path[first], path[last])) --first;
    while (last + 1 < path.size() && continues(path[first], path[last], path[last + 1])) ++last;
    return {first, last};
}

CutSide cut_side(const Path &path, const OnPath &picked, size_t edge, double t, const Point &point) {
    const double at = static_cast<double>(edge) + t;
    // A pick on the crossing says nothing of the side to keep, unless the crossing is an end.
    bool prefix = static_cast<double>(picked.edge) + picked.t < at;
    if (distance(point, picked.point) <= kEps) {
        if (distance(point, path.front()) <= kEps && at < 1)
            prefix = false;
        else if (distance(point, path.back()) <= kEps && at > static_cast<double>(path.size()) - 2)
            prefix = true;
        else
            throw ValueError("Pick farther along the side you want to keep.");
    }
    std::vector<size_t> kept;
    if (prefix)
        for (size_t i = 0; i <= edge; ++i) kept.push_back(i);
    else
        for (size_t i = path.size() - 1; i > edge; --i) kept.push_back(i);
    while (!kept.empty() && distance(path[kept.back()], point) <= kEps) kept.pop_back();
    if (kept.empty()) throw ValueError("The chosen side has no length. Pick the longer side.");
    return {kept, edge, t};
}

std::vector<double> numbers(const Json &row) {
    std::vector<double> out;
    for (const Json &v : row) out.push_back(v.get<double>());
    return out;
}

const char *const kChannels[] = {"depths", "powers"};

}  // namespace

std::optional<Crossing> crossing(const Point &a, const Point &b, const Point &c, const Point &d) {
    for (const Point *p : {&a, &b, &c, &d})
        if (!std::isfinite((*p)[0]) || !std::isfinite((*p)[1])) return std::nullopt;
    const double rx = b[0] - a[0], ry = b[1] - a[1], sx = d[0] - c[0], sy = d[1] - c[1];
    const double r = std::hypot(rx, ry), s = std::hypot(sx, sy), det = rx * sy - ry * sx;
    if (r < kEps || s < kEps || std::fabs(det) <= r * s * 1e-12) return std::nullopt;
    const double x = c[0] - a[0], y = c[1] - a[1], t = (x * sy - y * sx) / det, u = (x * ry - y * rx) / det;
    if (t < -kEps / r || t > 1 + kEps / r || u < -kEps / s || u > 1 + kEps / s) return std::nullopt;
    return Crossing{point_at(a, b, clamp(t)), clamp(t), clamp(u)};
}

std::optional<OnPath> nearest_on(const Path &path, const Point &target, size_t start, size_t end) {
    std::optional<OnPath> best;
    for (size_t i = start; i < end; ++i) {
        const Point &a = path[i], &b = path[i + 1];
        const double dx = b[0] - a[0], dy = b[1] - a[1], length2 = dx * dx + dy * dy;
        if (length2 < kEps * kEps) continue;
        const double t = clamp(((target[0] - a[0]) * dx + (target[1] - a[1]) * dy) / length2);
        const Point point = point_at(a, b, t);
        const double gap = distance(target, point);
        if (!best || gap < best->gap) best = OnPath{i, t, gap, point};
    }
    return best;
}

std::optional<OnPath> nearest_on(const Path &path, const Point &target) { return path.empty() ? std::nullopt : nearest_on(path, target, 0, path.size() - 1); }

CornerJoin join_paths(const Path &a, const OnPath &pick_a, const Path &b, const OnPath &pick_b) {
    for (const Path *path : {&a, &b})
        if (path->size() < 2 || distance(path->front(), path->back()) <= kEps)
            throw ValueError("Choose open lines or open polylines. A closed contour has no loose end to trim.");
    if (pick_a.edge + 1 >= a.size() || pick_b.edge + 1 >= b.size()) throw ValueError("The artwork changed. Pick the paths again.");
    const auto run_a = straight_run(a, pick_a.edge), run_b = straight_run(b, pick_b.edge);
    const auto coarse = crossing(a[run_a.first], a[run_a.second], b[run_b.first], b[run_b.second]);
    if (!coarse) throw ValueError("The chosen segments do not have a single crossing. Pick two intersecting segments.");
    const auto near_a = nearest_on(a, coarse->point, run_a.first, run_a.second), near_b = nearest_on(b, coarse->point, run_b.first, run_b.second);
    if (near_a && near_b) {
        // Again on the edges as they were drawn, so that sampled vertices and their depths meet at the true crossing.
        const auto from = [](size_t low, size_t edge) { return std::max(low, edge ? edge - 1 : 0); };
        for (size_t i = from(run_a.first, near_a->edge); i <= std::min(run_a.second - 1, near_a->edge + 1); ++i)
            for (size_t j = from(run_b.first, near_b->edge); j <= std::min(run_b.second - 1, near_b->edge + 1); ++j) {
                const auto hit = crossing(a[i], a[i + 1], b[j], b[j + 1]);
                if (!hit) continue;
                CornerJoin out{cut_side(a, pick_a, i, hit->t, hit->point), cut_side(b, pick_b, j, hit->u, hit->point), hit->point, {}};
                for (const size_t k : out.first.kept) out.path.push_back(a[k]);
                out.path.push_back(hit->point);
                for (auto k = out.second.kept.rbegin(); k != out.second.kept.rend(); ++k) out.path.push_back(b[*k]);
                return out;
            }
    }
    throw ValueError("The selected edges do not cross. Pick closer to the intended junction.");
}

std::vector<double> join_channel(const std::vector<double> &a, const std::vector<double> &b, const CornerJoin &join) {
    const CutSide &first = join.first, &second = join.second;
    const double x = between(a.at(first.edge), a.at(first.edge + 1), first.t), y = between(b.at(second.edge), b.at(second.edge + 1), second.t);
    if (!std::isfinite(x) || !std::isfinite(y) || std::fabs(x - y) > kEps)
        throw ValueError("Depth or power differs at the crossing. A continuous path needs the same value at the join.");
    std::vector<double> out;
    for (const size_t i : first.kept) out.push_back(a.at(i));
    out.push_back(x);
    for (auto i = second.kept.rbegin(); i != second.kept.rend(); ++i) out.push_back(b.at(*i));
    return out;
}

void check_corner_path(const Json &object, size_t path) {
    if (object.contains("solidLink")) throw ValueError("This geometry follows a CAD source. Detach its CAD link in Properties before trimming.");
    for (const auto &item : object.items()) {
        const std::string &key = item.key();
        bool known = false;
        for (const char *name : {"paths", "name", "designLayerId", "output", "operationSettings", "rotationPivot", "depths", "powers"})
            known = known || key == name;
        if (!known) throw ValueError("This object carries editable source or machining data. Use independent vector geometry for a corner join.");
    }
    const Json &points = object.at("paths").at(path), &first = points.at(0), &last = points.at(points.size() - 1);
    if (std::hypot(first.at(0).get<double>() - last.at(0).get<double>(), first.at(1).get<double>() - last.at(1).get<double>()) < 1e-8)
        throw ValueError("Choose an open path. Closed contours do not have loose ends.");
}

CornerPlan plan_corner(const Json &objects, const CornerPick &a, const CornerPick &b) {
    const Json &one = objects.at(a.object), &two = objects.at(b.object);
    const auto layer = [](const Json &o) {
        const Json *id = member(o, "designLayerId");
        return id && *id != Json("") && !id->is_null() ? *id : Json("default");
    };
    const auto off = [](const Json &o) {
        const Json *output = member(o, "output");
        return output && *output == Json(false);
    };
    const auto settings = [](const Json &o) {
        const Json *own = member(o, "operationSettings");
        return own && !own->is_null() ? *own : Json::object();
    };
    if (layer(one) != layer(two) || off(one) != off(two) || settings(one) != settings(two))
        throw ValueError("Use two paths on the same layer with matching output and object CAM settings.");
    const auto path = [](const Json &o, size_t index) { return read_paths(Json::array({o.at("paths").at(index)}))[0]; };
    CornerPlan out{join_paths(path(one, a.path), a.at, path(two, b.path), b.at), {}};
    for (const char *key : kChannels) {
        if (one.contains(key) != two.contains(key)) throw ValueError("Both paths must use matching vertex depth and power data.");
        if (one.contains(key)) out.channels.emplace_back(key, join_channel(numbers(one.at(key).at(a.path)), numbers(two.at(key).at(b.path)), out.join));
    }
    return out;
}

size_t apply_corner(Json &objects, const CornerPick &a, const CornerPick &b) {
    const CornerPlan plan = plan_corner(objects, a, b);
    Json updated = Json::array();
    size_t joined = 0;
    for (size_t index = 0; index < objects.size(); ++index) {
        const Json &o = objects.at(index);
        if (index != a.object && index != b.object) {
            updated.push_back(o);
            continue;
        }
        Json edited = o;
        const auto keep = [&](const char *key, const Json &whole) {
            Json rows = Json::array();
            for (size_t i = 0; i < o.at(key).size(); ++i) {
                if (index == b.object && i == b.path) continue;
                rows.push_back(index == a.object && i == a.path ? whole : o.at(key).at(i));
            }
            edited[key] = std::move(rows);
        };
        keep("paths", write_paths({plan.join.path}).at(0));
        for (const auto &channel : plan.channels) keep(channel.first, Json(channel.second));
        if (edited.at("paths").empty()) continue;
        if (o.contains("rotationPivot")) edited["rotationPivot"] = relative_pivot(edited.at("paths"), rotation_pivot(o));
        if (index == a.object) joined = updated.size();
        updated.push_back(std::move(edited));
    }
    objects = std::move(updated);
    return joined;
}

}  // namespace desktop
}  // namespace kerfkite
