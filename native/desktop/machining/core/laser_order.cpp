#include "laser_order.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <set>

#include "values.hpp"

namespace kerfkite {
namespace desktop {
namespace machining {

namespace {

using Point = std::array<double, 2>;
using Path = std::vector<Point>;
struct Contour {
    Path path;
    const Json *source;  // as the drawing holds it
};

constexpr size_t kContours = 200, kVertices = 15000;
constexpr int kComparisons = 500000;

double distance(const Point &a, const Point &b) { return hypotenuse(a[0] - b[0], a[1] - b[1]); }
bool closed(const Path &path) { return path.size() >= 4 && path.front() == path.back(); }
double side(const Point &a, const Point &b, const Point &c) { return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]); }

bool intersect(const Point &a, const Point &b, const Point &c, const Point &d) {
    for (int k = 0; k < 2; ++k)
        if (std::max(a[k], b[k]) < std::min(c[k], d[k]) || std::max(c[k], d[k]) < std::min(a[k], b[k])) return false;
    return side(a, b, c) * side(a, b, d) <= 0 && side(c, d, a) * side(c, d, b) <= 0;
}

bool contains(const Path &ring, const Point &p) {
    bool inside = false;
    for (size_t i = 1; i < ring.size(); ++i) {
        const Point &a = ring[i - 1], &b = ring[i];
        if ((a[1] > p[1]) != (b[1] > p[1]) && p[0] < (b[0] - a[0]) * (p[1] - a[1]) / (b[1] - a[1]) + a[0]) inside = !inside;
    }
    return inside;
}

Box bounds(const Path &path) {
    const double far = std::numeric_limits<double>::infinity();
    Box box{far, far, -far, -far};
    for (const Point &p : path) box = {std::min(box[0], p[0]), std::min(box[1], p[1]), std::max(box[2], p[0]), std::max(box[3], p[1])};
    return box;
}

// The least of a loop's turns, in linear time.
Path least_turn(const Path &loop) {
    const size_t n = loop.size();
    size_t a = 0, b = 1, k = 0;
    while (a < n && b < n && k < n) {
        const Point &x = loop[(a + k) % n], &y = loop[(b + k) % n];
        if (x == y) {
            ++k;
            continue;
        }
        size_t &later = x > y ? a : b;
        later += k + 1;
        if (a == b) ++later;
        k = 0;
    }
    const auto start = loop.begin() + static_cast<std::ptrdiff_t>(std::min(a, b));
    Path out(start, loop.end());
    out.insert(out.end(), loop.begin(), start);
    return out;
}

// The same for every start and direction of a closed path, and for both directions of an open one.
std::pair<bool, Path> canonical(Path path) {
    const bool loop = closed(path);
    if (loop) path.pop_back();
    Path back(path.rbegin(), path.rend());
    if (loop) {
        path = least_turn(path);
        back = least_turn(back);
    }
    return {loop, std::min(path, back)};
}

double travel(const std::vector<const Contour *> &contours, Point at) {
    double length = 0;
    for (const Contour *contour : contours) {
        length += distance(at, contour->path.front());
        at = contour->path.back();
    }
    return length;
}

struct Item {
    const Contour *contour;
    const Path *path;
    Box box;
    std::vector<size_t> first;  // what is cut before it
};

// False when the group is too much to plan.
bool sequence(const std::vector<const Contour *> &contours, const Point &start, const OrderOptions &options, std::vector<const Contour *> &out, int &removed) {
    std::vector<Item> items;
    std::set<std::pair<bool, Path>> seen;
    for (const Contour *contour : contours) {
        if (options.dedupe && !seen.insert(canonical(contour->path)).second) {
            ++removed;
            continue;
        }
        items.push_back({contour, &contour->path, bounds(contour->path), {}});
    }
    int comparisons = 0;
    if (options.inside)
        for (Item &outer : items) {
            if (!closed(*outer.path)) continue;
            for (size_t n = 0; n < items.size(); ++n) {
                const Item &inner = items[n];
                if (&outer == &inner || inner.box[0] < outer.box[0] || inner.box[1] < outer.box[1] || inner.box[2] > outer.box[2] ||
                    inner.box[3] > outer.box[3] || !contains(*outer.path, inner.path->front()))
                    continue;
                bool touches = false;
                for (size_t i = 1; i < outer.path->size() && !touches; ++i)
                    for (size_t j = 1; j < inner.path->size() && !touches; ++j) {
                        if (++comparisons > kComparisons) return false;
                        touches = intersect((*outer.path)[i - 1], (*outer.path)[i], (*inner.path)[j - 1], (*inner.path)[j]);
                    }
                if (!touches) outer.first.push_back(n);
            }
        }
    std::vector<bool> done(items.size());
    std::vector<const Contour *> ordered, original;
    Point at = start;
    while (ordered.size() < items.size()) {
        size_t best = items.size();
        double least = std::numeric_limits<double>::infinity();
        for (size_t i = 0; i < items.size(); ++i) {
            if (done[i] || std::any_of(items[i].first.begin(), items[i].first.end(), [&](size_t n) { return !done[n]; })) continue;
            const double gap = distance(at, items[i].path->front());
            if (best == items.size() || (options.nearest && gap < least)) {
                best = i;
                least = gap;
            }
            if (!options.nearest) break;
        }
        if (best == items.size()) return false;
        ordered.push_back(items[best].contour);
        done[best] = true;
        at = items[best].path->back();
    }
    bool sound = true;
    for (size_t i = 0; i < items.size(); ++i) {
        original.push_back(items[i].contour);
        for (const size_t n : items[i].first) sound = sound && n < i;
    }
    // Always taking the nearest can lengthen the travel; the better sound order is kept.
    out = sound && travel(original, start) <= travel(ordered, start) ? original : ordered;
    return true;
}

// The paths of an operation; false when there are none or one of them is no path.
bool read(const Json *paths, std::vector<Contour> &out) {
    if (!paths || !paths->is_array() || paths->empty()) return false;
    for (const Json &path : *paths) {
        if (!path.is_array() || path.size() < 2) return false;
        Path points;
        points.reserve(path.size());
        for (const Json &p : path) {
            if (!p.is_array() || p.size() != 2 || !p.at(0).is_number() || !p.at(1).is_number()) return false;
            points.push_back({p.at(0).get<double>(), p.at(1).get<double>()});
            if (!std::isfinite(points.back()[0]) || !std::isfinite(points.back()[1])) return false;
        }
        out.push_back({std::move(points), &path});
    }
    return true;
}

bool eligible(const Json &operation) {
    const Json *passes = member(operation, "passes"), *kind = member(operation, "operation"), *pattern = member(operation, "laser_pattern");
    if (!is_text(member(operation, "mode"), "laser") || (truthy(kind) && !is_text(kind, "line"))) return false;
    if (passes && !passes->is_null() && *passes != Json(1)) return false;
    for (const char *name : {"lead_in", "lead_out", "ramp_in", "ramp_out", "path_powers", "path_depths", "tabs"})
        if (truthy(member(operation, name))) return false;
    return !truthy(pattern) || is_text(pattern, "continuous");
}

bool alike(Json a, Json b) {
    a.erase("paths");
    b.erase("paths");
    return a == b;
}

std::vector<const Contour *> pointers(const std::vector<Contour> &contours) {
    std::vector<const Contour *> out;
    for (const Contour &contour : contours) out.push_back(&contour);
    return out;
}

Json written(const std::vector<const Contour *> &contours) {
    Json out = Json::array();
    for (const Contour *contour : contours) out.push_back(*contour->source);
    return out;
}

}  // namespace

Json plan_order(const Json &job, const std::vector<std::string> &layers, const OrderOptions &options, OrderReport &report) {
    report = OrderReport();
    const Json *original = member(job, "operations");
    if (!is_text(member(job, "mode"), "laser") || !original || !original->is_array() || layers.size() != original->size()) return job;
    Json operations = Json::array();
    Point head{0, 0}, old_head{0, 0};
    for (size_t i = 0; i < original->size();) {
        const Json &first = original->at(i);
        std::vector<Contour> contours;
        const bool sound = read(member(first, "paths"), contours);
        size_t end = i + 1;
        if (!sound || !eligible(first)) {
            operations.push_back(first);
            ++report.skipped;
            if (sound) {
                report.before += travel(pointers(contours), old_head);
                report.after += travel(pointers(contours), head);
                old_head = head = contours.back().path.back();
            }
            i = end;
            continue;
        }
        for (; end < original->size() && layers[end] == layers[i] && eligible(original->at(end)) && alike(original->at(end), first); ++end) {
            std::vector<Contour> more;
            if (!read(member(original->at(end), "paths"), more)) break;
            contours.insert(contours.end(), std::make_move_iterator(more.begin()), std::make_move_iterator(more.end()));
        }
        size_t vertices = 0;
        for (const Contour &contour : contours) vertices += contour.path.size();
        const std::vector<const Contour *> given = pointers(contours);
        std::vector<const Contour *> planned;
        int removed = 0;
        if (contours.size() <= kContours && vertices <= kVertices && sequence(given, head, options, planned, removed)) {
            report.removed += removed;
            Json joined = first;
            joined["paths"] = written(planned);
            operations.push_back(std::move(joined));
        } else {
            planned = given;
            for (size_t k = i; k < end; ++k) operations.push_back(original->at(k));
            ++report.oversize;
        }
        report.before += travel(given, old_head);
        old_head = given.back()->path.back();
        report.after += travel(planned, head);
        head = planned.back()->path.back();
        i = end;
    }
    Json out = job, paths = Json::array();
    for (const Json &operation : operations)
        for (const Json &path : operation.at("paths")) paths.push_back(path);
    out["operations"] = std::move(operations);
    out["paths"] = std::move(paths);
    return out;
}

OrderOptions order_options(const Document &document) {
    const Json given = document.extra("laserOrder");
    OrderOptions out;
    for (const auto &[name, value] : {std::pair{"enabled", &out.enabled}, {"nearest", &out.nearest}, {"inside", &out.inside}, {"dedupe", &out.dedupe}})
        if (const Json *found = member(given, name)) *value = truthy(found);
    return out;
}

Json order_extra(const OrderOptions &options) {
    Json out = Json::object();
    out["enabled"] = options.enabled;
    out["nearest"] = options.nearest;
    out["inside"] = options.inside;
    out["dedupe"] = options.dedupe;
    return out;
}

std::string plan_request(const Document &document, Json &request) {
    const OrderOptions options = order_options(document);
    if (!options.enabled) return "Original contour order.";
    if (!is_text(member(request, "mode"), "laser")) return "Select the laser head to plan cut order.";
    const Json rows = document.layers(), &objects = document.objects();
    std::set<std::string> ids;
    for (const Json &row : rows) ids.insert(row.at("id").get<std::string>());
    std::vector<std::string> layers;
    for (const Json &row : rows) {
        const std::string id = row.at("id").get<std::string>();
        if (!row.at("output").get<bool>()) continue;
        for (const Json &object : objects) {
            const std::string named = words(object, "designLayerId");
            const Json *output = member(object, "output");
            if ((ids.count(named) ? named : "default") == id && !(output && *output == Json(false))) layers.push_back(id);
        }
    }
    OrderReport report;
    request = plan_order(request, layers, options, report);
    std::string out = "Nominal travel from XY zero: " + fixed(report.before, 1) + " to " + fixed(report.after, 1) + " mm. Removed " +
                      std::to_string(report.removed) + " duplicate(s). " + std::to_string(report.skipped) + " protected operation(s).";
    if (report.oversize) out += " " + std::to_string(report.oversize) + " group(s) exceeded the planning limit and kept their original order.";
    return out;
}

}  // namespace machining
}  // namespace desktop
}  // namespace kerfkite
