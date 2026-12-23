#include "sketch.hpp"

#include <algorithm>
#include <cmath>
#include <set>

#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {
namespace solid {

namespace {

constexpr double kPi = 3.14159265358979323846;

std::string text_at(const Json &object, const char *name) {
    const Json *found = member(object, name);
    return found && found->is_string() ? found->get<std::string>() : std::string();
}

std::vector<size_t> references(const Json &relation) {
    std::vector<size_t> out;
    if (relation.at("kind") == Json("fixed")) return {relation.at("point").get<size_t>()};
    for (const Json &one : relation.at(relation.contains("points") ? "points" : "edges")) out.push_back(one.get<size_t>());
    return out;
}

// Where two lines cross within both (corner-geometry.js intersection): false when they do not.
bool meet(const P2 &a, const P2 &b, const P2 &c, const P2 &d, P2 &at, double &t, double &u) {
    constexpr double kNear = 1e-8;
    const double rx = b[0] - a[0], ry = b[1] - a[1], sx = d[0] - c[0], sy = d[1] - c[1];
    const double r = std::hypot(rx, ry), s = std::hypot(sx, sy), det = rx * sy - ry * sx;
    if (r < kNear || s < kNear || std::fabs(det) <= r * s * 1e-12) return false;
    const double x = c[0] - a[0], y = c[1] - a[1];
    t = (x * sy - y * sx) / det;
    u = (x * ry - y * rx) / det;
    if (t < -kNear / r || t > 1 + kNear / r || u < -kNear / s || u > 1 + kNear / s) return false;
    t = std::max(0.0, std::min(1.0, t));
    u = std::max(0.0, std::min(1.0, u));
    at = {a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t};
    return true;
}

Json list_of(const std::vector<int> &order, const Json &from) {
    Json out = Json::array();
    for (const int i : order) out.push_back(from.at(static_cast<size_t>(i)));
    return out;
}

void insert_at(Json &list, size_t place, Json value) {
    Json out = Json::array();
    for (size_t i = 0; i <= list.size(); ++i) {
        if (i == place) out.push_back(std::move(value));
        if (i < list.size()) out.push_back(list.at(i));
    }
    list = std::move(out);
}

}  // namespace

Json remap_relations(const Json &relations, size_t count, const std::vector<int> &indices) {
    std::vector<int> positions(count, -1);
    for (size_t i = 0; i < indices.size(); ++i)
        if (indices[i] != kNew) positions.at(static_cast<size_t>(indices[i])) = static_cast<int>(i);
    Json out = Json::array();
    for (size_t k = 0; k < relations.size(); ++k) {
        const std::string which = "Remove or edit constraint " + std::to_string(k + 1) + " before ";
        const auto vertex = [&](size_t old) {
            if (old >= count || positions[old] < 0) throw ValueError(which + "changing its vertex.");
            return positions[old];
        };
        const auto edge = [&](size_t old) {
            const int first = vertex(old), last = vertex((old + 1) % count);
            if ((first + 1) % static_cast<int>(indices.size()) != last) throw ValueError(which + "splitting its edge.");
            return first;
        };
        Json next = relations.at(k);
        const std::string kind = text_at(next, "kind");
        if (kind == "fixed") {
            next["point"] = vertex(next.at("point").get<size_t>());
        } else {
            const bool ends = kind == "distance";
            for (Json &one : next.at(ends ? "points" : "edges")) one = ends ? vertex(one.get<size_t>()) : edge(one.get<size_t>());
        }
        out.push_back(std::move(next));
    }
    return out;
}

Json remap_curves(const Json &curves, const std::vector<int> &indices, bool trim) {
    const int count = static_cast<int>(curves.size());
    std::set<int> held;
    Json out = Json::array();
    for (size_t k = 0; k < indices.size(); ++k) {
        const int old = indices[k];
        const bool same = old != kNew && old < count && indices[(k + 1) % indices.size()] == (old + 1) % count;
        if (same) held.insert(old);
        out.push_back(same ? curves.at(static_cast<size_t>(old)) : Json());
    }
    if (!trim)
        for (int i = 0; i < count; ++i)
            if (!curves.at(static_cast<size_t>(i)).is_null() && !held.count(i))
                throw ValueError("Make the affected cubic edge straight before removing a control vertex or inserting one on that edge.");
    return out;
}

Sketch::Sketch(const Json &feature, const Json &given)
    : points(feature.at("points")), parameters(given), revolved_(text_at(feature, "kind") == "revolve"), kind_(text_at(feature, "kind")) {
    const auto list = [&](const char *name, const Json &blank) {
        if (const Json *found = member(feature, name)) return *found;
        Json out = Json::array();
        for (size_t i = 0; i < points.size(); ++i) out.push_back(blank);
        return out;
    };
    fillets = list("fillets", 0);
    curves = list("curves", Json());
    const Json *relations = member(feature, "constraints");
    constraints = relations ? *relations : Json::array();
}

Json Sketch::request(bool validate, const Json &relations, const Json &edges, const Json &radii) const {
    Json out = Json::object();
    out["points"] = points;
    out["parameters"] = parameters;
    out["fillets"] = radii;
    out["curves"] = edges;
    out["constraints"] = relations;
    out["kind"] = kind_;
    out["validate"] = validate;
    return out;
}

Trial Sketch::solve(bool validate) const {
    Trial out;
    out.request = request(validate, constraints, curves, fillets);
    out.active = active;
    return out;
}

void Sketch::read(const Json &report) {
    coords.clear();
    for (const Json &p : report.at("points")) coords.push_back(point(p));
    const Json *found = member(report, "handles");
    handles = found ? *found : Json();
}

std::string Sketch::begin(const Json &report) {
    read(report);
    const Json *found = member(report, "outline"), *diagnosis = member(report, "diagnostics");
    outline = found ? *found : Json();
    resolved_ = report.at("parameters");
    diagnosis_ = diagnosis ? *diagnosis : Json();
    conflict_ = text_at(report, "constraint_error");
    active = static_cast<int>(coords.size()) - 1;
    return conflict_;
}

P2 snapped(P2 at, double step, bool snap) {
    if (snap && !(step >= 0.001 && step <= 100000)) throw ValueError("Choose a grid step from 0.001 to 100000 mm.");
    for (double &v : at) {
        if (snap) {
            const double units = v / step, low = std::floor(units);
            v = (units - low >= 0.5 ? low + 1 : low) * step;
        }
        v = fixed(v, 5);
    }
    return at;
}

std::string Sketch::take(const Trial &trial, const Json &report) {
    const std::string conflict = text_at(report, "constraint_error"), issue = text_at(report, "issue"), trouble = conflict.empty() ? issue : conflict;
    if (trial.kind == Trial::Kind::Relations && !conflict.empty() && trial.action != "remove") throw ValueError(conflict);
    const Json *line = member(report, "outline"), *found = member(report, "diagnostics");
    outline = line ? *line : Json();
    if (trial.kind != Trial::Kind::Fillet) waiting = false;  // that answer tells of the outline only
    const auto diagnose = [&] {
        diagnosis_ = found ? *found : Json();
        conflict_ = conflict;
    };
    switch (trial.kind) {
        case Trial::Kind::Look:
            read(report);
            if (!conflict.empty()) outline = Json();
            diagnose();
            return trouble;
        case Trial::Kind::Fillet:
            ++revision;
            fillets = trial.fillets;
            return "Corner fillet updated.";
        case Trial::Kind::Curve: {
            ++revision;
            curves = trial.curves;
            const Json *given = member(report, "handles");
            handles = given ? *given : Json();
            diagnose();
            return "Cubic edge updated.";
        }
        case Trial::Kind::Relations: break;
    }
    ++revision;
    constraints = trial.constraints;
    read(report);
    diagnose();
    // Later edits start at the accepted solution, and every named driver stays.
    if (conflict.empty())
        for (size_t i = 0; i < points.size(); ++i)
            for (size_t k = 0; k < 2; ++k)
                if (!driven(points.at(i).at(k))) points.at(i).at(k) = number(coords[i][k]);
    return trouble.empty() ? "Sketch constraints updated." : trouble;
}

Json Sketch::result() const {
    Json out = Json::object();
    out["points"] = points;
    out["fillets"] = fillets;
    out["curves"] = curves;
    out["parameters"] = parameters;
    out["constraints"] = constraints;
    return out;
}

std::vector<int> Sketch::order() const {
    std::vector<int> out;
    for (size_t i = 0; i < points.size(); ++i) out.push_back(static_cast<int>(i));
    return out;
}

bool Sketch::has_fillet(size_t index) const {
    if (index >= fillets.size()) return false;
    const Json &radius = fillets.at(index);
    return !(radius.is_number() && radius.get<double>() == 0);
}

void Sketch::changed() {
    ++revision;
    outline = Json();
    waiting = !constraints.empty();
    for (size_t i = 0; i < points.size(); ++i) waiting = waiting || has_fillet(i) || has_curve(i);
    diagnosis_ = Json();
    conflict_.clear();
    if (waiting) return;
    int free = 0;
    for (const Json &p : points)
        for (const Json &v : p) free += driven(v) ? 0 : 1;
    diagnosis_ = Json::object();
    diagnosis_["dof"] = free;
    diagnosis_["redundant"] = 0;
}

std::string Sketch::insert(P2 at) {
    if (coords.size() >= 256) throw ValueError("A sketch supports up to 256 vertices.");
    std::vector<int> next = order();
    const size_t place = static_cast<size_t>(active + 1);
    next.insert(next.begin() + static_cast<std::ptrdiff_t>(place), kNew);
    Json edges = remap_curves(curves, next, false), relations = remap_relations(constraints, points.size(), next);
    handles = remap_curves(handles.is_null() ? Json::array() : handles, next, true);
    curves = std::move(edges);
    constraints = std::move(relations);
    insert_at(points, place, point(at));
    insert_at(fillets, place, 0);
    coords.insert(coords.begin() + static_cast<std::ptrdiff_t>(place), at);
    ++active;
    changed();
    return {};
}

std::string Sketch::remove() {
    if (active < 0) return {};
    std::vector<int> kept;
    for (const int i : order())
        if (i != active) kept.push_back(i);
    Json edges = remap_curves(curves, kept, false), relations = remap_relations(constraints, points.size(), kept);
    handles = remap_curves(handles.is_null() ? Json::array() : handles, kept, true);
    curves = std::move(edges);
    constraints = std::move(relations);
    points = list_of(kept, points);
    fillets = list_of(kept, fillets);
    coords.erase(coords.begin() + active);
    active = std::min(active, static_cast<int>(points.size()) - 1);
    changed();
    return {};
}

std::string Sketch::drag_point(P2 to) {
    for (const Json &relation : constraints)
        if (relation.at("kind") == Json("fixed") && relation.at("point") == Json(active))
            throw ValueError("Release the fixed-point constraint to drag this vertex.");
    const size_t i = static_cast<size_t>(active);
    for (size_t k = 0; k < 2; ++k)
        if (!driven(points.at(i).at(k))) {
            coords[i][k] = to[k];
            points.at(i).at(k) = number(to[k]);
        }
    changed();
    return {};
}

std::string Sketch::drag_handle(size_t side, P2 to) {
    const size_t i = static_cast<size_t>(active);
    Json &control = curves.at(i).at("controls").at(side);
    for (size_t k = 0; k < 2; ++k)
        if (!driven(control.at(k))) {
            control.at(k) = number(to[k]);
            if (!handles.is_null() && !handles.at(i).is_null()) handles.at(i).at(side).at(k) = number(to[k]);
        }
    changed();
    return {};
}

std::string Sketch::link(int axis, const std::string &parameter) {
    if (active < 0 || !parameters.contains(parameter)) return {};
    const size_t i = static_cast<size_t>(active), k = static_cast<size_t>(axis);
    points.at(i).at(k) = parameter;
    coords[i][k] = resolved_.at(parameter).get<double>();
    changed();
    return {};
}

std::string Sketch::release(int axis) {
    const size_t i = static_cast<size_t>(active), k = static_cast<size_t>(axis);
    points.at(i).at(k) = number(coords[i][k]);
    changed();
    return {};
}

std::string Sketch::align(int axis) {
    if (coords.size() < 2 || active < 0) return {};
    const size_t i = static_cast<size_t>(active), next = (i + 1) % coords.size(), k = static_cast<size_t>(axis);
    Json value = points.at(i).at(k);
    if (!driven(value)) {
        const std::string stem = std::string("edge_") + (axis ? "y" : "x") + "_";
        int n = 1;
        while (parameters.contains(stem + std::to_string(n))) ++n;
        if (parameters.size() >= 64) throw ValueError("The model already has 64 parameters. Link the source coordinate to an existing parameter first.");
        value = stem + std::to_string(n);
        parameters[value.get<std::string>()] = number(coords[i][k]);
        resolved_[value.get<std::string>()] = number(coords[i][k]);
        points.at(i).at(k) = value;
    }
    points.at(next).at(k) = value;
    coords[next][k] = coords[i][k];
    changed();
    return "Points " + std::to_string(i + 1) + " and " + std::to_string(next + 1) + " now share " + this->axis(axis) + " = " + value.get<std::string>() + ".";
}

Trial Sketch::fillet(const std::string &radius) const {
    if (trimmed(radius).empty()) throw ValueError("Enter a positive radius or a named dimension.");
    Trial out = solve(true);
    out.kind = Trial::Kind::Fillet;
    out.fillets = fillets;
    out.fillets.at(static_cast<size_t>(active)) = typed(radius);
    out.request["fillets"] = out.fillets;
    return out;
}

std::string Sketch::sharpen() {
    fillets.at(static_cast<size_t>(active)) = 0;
    changed();
    return "Corner fillet removed.";
}

Trial Sketch::curve(const std::array<std::array<std::string, 2>, 2> &controls, bool tangent_start, bool tangent_end) const {
    Trial out = solve(true);
    out.kind = Trial::Kind::Curve;
    Json edge = Json::object();
    edge["controls"] = Json::array();
    for (const auto &row : controls) edge["controls"].push_back(Json::array({typed(row[0]), typed(row[1])}));
    edge["tangentStart"] = tangent_start;
    edge["tangentEnd"] = tangent_end;
    out.curves = curves;
    out.curves.at(static_cast<size_t>(active)) = std::move(edge);
    out.request["curves"] = out.curves;
    return out;
}

std::string Sketch::straighten() {
    curves.at(static_cast<size_t>(active)) = Json();
    if (!handles.is_null()) handles.at(static_cast<size_t>(active)) = Json();
    changed();
    return "Straight edge restored.";
}

Crossing Sketch::crossing(size_t i, size_t j, bool around) const {
    if (i > j) std::swap(i, j);
    const size_t n = coords.size();
    Crossing out;
    if (j >= n || j - i < 2 || (i == 0 && j == n - 1)) return out;
    out.edges = {i, (i + 1) % n, j, (j + 1) % n};
    if (has_curve(i) || has_curve(j)) return out;
    for (const size_t k : out.edges)
        if (has_fillet(k)) return out;
    double t = 0, u = 0;
    if (!meet(coords[out.edges[0]], coords[out.edges[1]], coords[out.edges[2]], coords[out.edges[3]], out.at, t, u) || std::min({t, u, 1 - t, 1 - u}) <= 1e-10)
        return out;
    out.found = true;
    if (around)
        for (size_t k = 0; k < n - (j - i); ++k) out.kept.push_back(static_cast<int>((j + k + 1) % n));
    else
        for (size_t k = i + 1; k <= j; ++k) out.kept.push_back(static_cast<int>(k));
    return out;
}

std::string Sketch::trim(size_t first, size_t second, bool around) {
    const Crossing hit = crossing(first, second, around);
    if (!hit.found) return {};
    std::set<size_t> used;
    for (const Json &relation : constraints) {
        const std::string kind = text_at(relation, "kind");
        for (const size_t k : references(relation)) {
            used.insert(k);
            if (kind != "fixed" && kind != "distance") used.insert((k + 1) % coords.size());
        }
    }
    std::string arguments;
    bool moves = false;
    for (const size_t k : hit.edges) {
        if (used.count(k)) throw ValueError("Release geometric constraints on the four crossing-edge endpoints before trimming.");
        for (const Json &v : points.at(k)) {
            moves = moves || driven(v);
            arguments += (arguments.empty() ? "" : ",") + value_text(v);
        }
    }
    // The uncut ends keep their expressions, and a driven join is worked out from its two lines each time.
    Json join = point(hit.at);
    if (moves) {
        join = Json::array({"cross_x(" + arguments + ")", "cross_y(" + arguments + ")"});
        if (join.at(0).get<std::string>().size() > 160)
            throw ValueError("The join expression is too long. Name the endpoint expressions as model parameters first.");
    }
    std::vector<int> next{kNew};
    next.insert(next.end(), hit.kept.begin(), hit.kept.end());
    constraints = remap_relations(constraints, points.size(), next);
    curves = remap_curves(curves, next, true);
    handles = remap_curves(handles.is_null() ? Json::array() : handles, next, true);
    points = list_of(hit.kept, points);
    insert_at(points, 0, std::move(join));
    fillets = list_of(hit.kept, fillets);
    insert_at(fillets, 0, 0);
    std::vector<P2> at{hit.at};
    for (const int k : hit.kept) at.push_back(coords[static_cast<size_t>(k)]);
    coords = std::move(at);
    active = 0;
    changed();
    return "Trimmed loop ready. Apply sketch to validate and keep it.";
}

Trial Sketch::relation(const std::string &action, size_t at, const std::string &kind, size_t a, size_t b, const std::string &value,
                       const std::string &fixed_y) const {
    Json rows = Json::array(), next = Json::object();
    next["kind"] = kind;
    if (kind == "fixed") {
        next["point"] = number(static_cast<double>(a));
        next["value"] = Json::array({typed(value), typed(fixed_y)});
    } else {
        next[kind == "distance" ? "points" : "edges"] = Json::array({number(static_cast<double>(a)), number(static_cast<double>(b))});
        if (kind == "distance" || kind == "angle") next["value"] = typed(value);
    }
    for (size_t i = 0; i < constraints.size(); ++i) {
        if (i != at || action == "add") rows.push_back(constraints.at(i));
        else if (action == "replace") rows.push_back(next);
    }
    if (action == "add") rows.push_back(next);
    Trial out = solve(false);
    out.kind = Trial::Kind::Relations;
    out.action = action;
    out.at = action == "add" ? rows.size() - 1 : at;
    out.constraints = rows;
    out.request["constraints"] = rows;
    return out;
}

std::array<std::string, 2> Sketch::relation_defaults(const std::string &kind, size_t a, size_t b) const {
    const size_t n = coords.size();
    if (a >= n || b >= n) return {};
    if (kind == "fixed") return {number_text(coords[a][0]), number_text(coords[a][1])};
    if (kind == "distance") return {number_text(fixed(std::hypot(coords[b][0] - coords[a][0], coords[b][1] - coords[a][1]), 6)), ""};
    if (kind != "angle") return {};
    const auto heading = [&](size_t i) {
        const P2 &p = coords[i], &q = coords[(i + 1) % n];
        return std::atan2(q[1] - p[1], q[0] - p[0]);
    };
    return {number_text(fixed((heading(b) - heading(a)) * 180 / kPi, 6)), ""};
}

std::array<std::array<std::string, 2>, 2> Sketch::curve_defaults() const {
    std::array<std::array<std::string, 2>, 2> out;
    if (active < 0) return out;
    const size_t i = static_cast<size_t>(active);
    const P2 &a = coords[i], &b = coords[(i + 1) % coords.size()];
    for (size_t side = 0; side < 2; ++side)
        for (size_t k = 0; k < 2; ++k)
            out[side][k] = has_curve(i) ? value_text(curves.at(i).at("controls").at(side).at(k))
                                        : number_text(fixed(a[k] + (b[k] - a[k]) * static_cast<double>(side + 1) / 3, 6));
    return out;
}

std::string Sketch::relation_label(size_t index) const {
    static const std::pair<const char *, const char *> names[] = {{"fixed", "Fix point"},   {"distance", "Distance"},   {"parallel", "Parallel"},
                                                                  {"perpendicular", "Perpendicular"}, {"equal", "Equal lengths"}, {"angle", "Angle"}};
    const Json &relation = constraints.at(index);
    const std::string kind = text_at(relation, "kind");
    std::string out = std::to_string(index + 1) + ". ";
    for (const auto &each : names)
        if (kind == each.first) out += each.second;
    const char *between = " ";
    for (const size_t k : references(relation)) {
        out += between + std::to_string(k + 1);
        between = " / ";
    }
    if (const Json *value = member(relation, "value")) {
        if (value->is_array()) out += " = " + value_text(value->at(0)) + "," + value_text(value->at(1));
        else out += " = " + value_text(*value);
    }
    return out;
}

std::string Sketch::freedom() const {
    if (waiting) return "Recalculating sketch\xe2\x80\xa6";
    if (diagnosis_.is_null()) return conflict_;
    const int dof = diagnosis_.at("dof").get<int>(), extra = diagnosis_.at("redundant").get<int>();
    std::string out = dof == 0 ? "Fully constrained" : std::to_string(dof) + " remaining degree" + (dof == 1 ? "" : "s") + " of freedom";
    if (extra) out += " \xc2\xb7 " + std::to_string(extra) + " redundant constraint component" + (extra == 1 ? "" : "s");
    for (size_t i = 0; i < curves.size(); ++i)
        if (has_curve(i)) return out + " \xc2\xb7 construction vertices";
    return out;
}

std::string Sketch::position() const {
    if (active < 0) return {};
    std::string out;
    const size_t i = static_cast<size_t>(active);
    for (int k = 0; k < 2; ++k) {
        const Json &given = points.at(i).at(static_cast<size_t>(k));
        const double at = coords[i][static_cast<size_t>(k)];
        out += std::string(k ? "  \xc2\xb7  " : "") + axis(k) + " " + value_text(given);
        if (driven(given) || std::fabs(plain(given) - at) > 1e-8) out += " = " + number_text(fixed(at, 8));
    }
    return out;
}

}  // namespace solid
}  // namespace desktop
}  // namespace kerfkite
