#include "../../functions.hpp"

#include "corner.hpp"
#include "layers.hpp"
#include "layout.hpp"
#include "ornaments.hpp"
#include "rotation.hpp"
#include "shapes.hpp"

namespace kerfkite {
namespace desktop {

namespace {

const Json kNone;
const Json &arg(const Json &a, size_t index) { return index < a.size() ? a.at(index) : kNone; }
double number(const Json &a, size_t index) { return as_number(arg(a, index)); }
std::string words(const Json &a, size_t index) { return a.at(index).get<std::string>(); }
Point point(const Json &a, size_t index) { return {a.at(index).at(0).get<double>(), a.at(index).at(1).get<double>()}; }
Path path(const Json &a, size_t index) { return read_paths(Json::array({a.at(index)}))[0]; }
std::vector<double> numbers(const Json &row) {
    std::vector<double> out;
    for (const Json &v : row) out.push_back(v.get<double>());
    return out;
}
std::vector<size_t> indexes(const Json &row) {
    std::vector<size_t> out;
    for (const Json &v : row) out.push_back(v.get<size_t>());
    return out;
}

Json json(const std::optional<OnPath> &at) {
    if (!at) return Json();
    Json out = Json::object();
    out["edge"] = at->edge;
    out["t"] = at->t;
    out["gap"] = at->gap;
    out["point"] = write_point(at->point);
    return out;
}
OnPath on_path(const Json &given) { return {given.at("edge").get<size_t>(), given.at("t").get<double>(), 0, point(Json::array({given.at("point")}), 0)}; }
Json json(const CutSide &side) {
    Json out = Json::object();
    out["indices"] = Json(side.kept);
    out["edge"] = side.edge;
    out["t"] = side.t;
    return out;
}
Json json(const CornerJoin &join) {
    Json out = Json::object();
    out["first"] = json(join.first);
    out["second"] = json(join.second);
    out["point"] = write_point(join.point);
    out["path"] = write_paths({join.path}).at(0);
    return out;
}
CutSide cut_side(const Json &given) { return {indexes(given.at("indices")), given.at("edge").get<size_t>(), given.at("t").get<double>()}; }
CornerPick corner_pick(const Json &given) { return {given.at("object").get<size_t>(), given.at("pathIndex").get<size_t>(), on_path(given)}; }
Json paths_json(const Path &one) { return write_paths({one}); }

}  // namespace

void add_drawing_functions(Functions &f) {
    f["app.insertPrimitive"] = [](const Json &a) {
        const std::string kind = words(a, 0);
        const double x = number(a, 1), y = number(a, 2), w = number(a, 3), h = number(a, 4);
        return paths_json(kind == "rectangle" ? rectangle_path(x, y, w, h) : kind == "ellipse" ? ellipse_path(x, y, w, h) : Path{{x, y}, {x + w, y + h}});
    };
    f["shapes.polygon"] = [](const Json &a) { return write_paths(polygon_paths(a.at(0))); };
    f["shapes.gear"] = [](const Json &a) { return write_paths(gear_paths(a.at(0))); };
    f["shapes.gearDimensions"] = [](const Json &a) { return gear_dimensions(a.at(0)); };
    f["shape-editing.definition"] = [](const Json &a) { return shape_definition(a.at(0)); };
    f["shape-editing.regenerate"] = [](const Json &a) { return regenerated(a.at(0), a.at(1), number(a, 2), number(a, 3)); };
    f["drill-editor.pattern"] = [](const Json &a) { return drill_pattern(a.at(0)); };
    f["advanced-editor.bezier"] = [](const Json &a) { return paths_json(bezier_path(number(a, 0), number(a, 1), number(a, 2), number(a, 3))); };
    f["advanced-editor.mirror"] = [](const Json &a) { return mirrored(a.at(0)); };
    f["advanced-editor.array"] = [](const Json &a) { return Json(array_copies(a.at(0), number(a, 1), number(a, 2), number(a, 3))); };

    f["ornaments.designs"] = [](const Json &) {
        Json out = Json::array();
        for (const Ornament &each : ornaments()) {
            Json row = Json::object();
            row["id"] = each.id;
            row["name"] = each.name;
            row["category"] = each.category;
            row["paths"] = write_paths(each.paths);
            out.push_back(std::move(row));
        }
        return out;
    };
    f["ornaments.clip"] = [](const Json &a) { return write_paths(clipped(read_paths(a.at(0)), path(a, 1))); };
    f["ornaments.inside"] = [](const Json &a) { return Json(inside(point(a, 0), path(a, 1))); };

    f["layout-tools.extent"] = [](const Json &a) { return Json(extent(a.at(0))); };
    f["layout-tools.plan"] = [](const Json &a) {
        Json out = Json::array();
        for (const Shift &s : arranged(a.at(0), indexes(a.at(1)), words(a, 2), number(a, 3), number(a, 4), a.size() > 5 ? words(a, 5) : "selection")) {
            Json row = Json::object();
            row["index"] = s.index;
            row["dx"] = s.dx;
            row["dy"] = s.dy;
            out.push_back(std::move(row));
        }
        return out;
    };
    f["layout-tools.apply"] = [](const Json &a) {
        std::vector<Shift> shifts;
        for (const Json &s : a.at(1)) shifts.push_back({s.at("index").get<size_t>(), as_number(s, "dx"), as_number(s, "dy")});
        Json objects = a.at(0);
        shift_objects(objects, shifts);
        return objects;
    };
    f["placement.members"] = [](const Json &a) { return Json(group_members(a.at(0), a.at(1).get<size_t>())); };
    f["placement.nearest"] = [](const Json &a) { return write_point(nearest_point(point(a, 0), path(a, 1), number(a, 2))); };
    // The point, the objects' paths, the reach, and the project's placementSnap.
    f["placement.snap"] = [](const Json &a) {
        SnapPoints points(number(a, 2));
        points.add(a.at(1));
        Point at = point(a, 0);
        snapped(at, points, snap_settings(a.at(3)));
        return write_point(at);
    };

    f["rotation-handles.pivot"] = [](const Json &a) { return write_point(rotation_pivot(a.at(0))); };
    f["rotation-handles.relative"] = [](const Json &a) { return relative_pivot(a.at(0), point(a, 1)); };
    f["rotation-handles.rotate"] = [](const Json &a) { return rotated(a.at(0), number(a, 1), number(a, 2), number(a, 3)); };
    f["rotation-handles.delta"] = [](const Json &a) {
        return Json(turn_between(point(a, 0), point(a, 1), point(a, 2), a.size() > 3 && a.at(3) == Json(true)));
    };

    f["corner-geometry.intersection"] = [](const Json &a) {
        const auto hit = crossing(point(a, 0), point(a, 1), point(a, 2), point(a, 3));
        if (!hit) return Json();
        Json out = Json::object();
        out["point"] = write_point(hit->point);
        out["t"] = hit->t;
        out["u"] = hit->u;
        return out;
    };
    f["corner-geometry.nearest"] = [](const Json &a) { return json(nearest_on(path(a, 0), point(a, 1))); };
    f["corner-geometry.joinPaths"] = [](const Json &a) { return json(join_paths(path(a, 0), on_path(a.at(1)), path(a, 2), on_path(a.at(3)))); };
    f["corner-geometry.channel"] = [](const Json &a) {
        const Json &join = a.at(2);
        return Json(join_channel(numbers(a.at(0)), numbers(a.at(1)), {cut_side(join.at("first")), cut_side(join.at("second")), {}, {}}));
    };
    // The objects after joining the two picks, {object, pathIndex, edge, t, point}, and the place of the joined one.
    f["corner-join.apply"] = [](const Json &a) {
        Json objects = a.at(0);
        const CornerPick one = corner_pick(a.at(1)), two = corner_pick(a.at(2));
        check_corner_path(objects.at(one.object), one.path);
        check_corner_path(objects.at(two.object), two.path);
        const size_t joined = apply_corner(objects, one, two);
        Json out = Json::object();
        out["objects"] = std::move(objects);
        out["selected"] = joined;
        return out;
    };

    f["design-layers.catalog"] = [](const Json &a) { return checked_layers(a.at(0)); };
    f["design-layers.layerFor"] = [](const Json &a) { return layer_of(a.at(0), a.at(1)); };
    f["design-layers.capture"] = [](const Json &a) { return captured_settings(a.at(0)); };
}

}  // namespace desktop
}  // namespace kerfkite
