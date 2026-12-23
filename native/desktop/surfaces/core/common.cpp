#include "common.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "kerfkite/number_text.hpp"

namespace kerfkite {
namespace desktop {
namespace surfaces {

const Json *member(const Json &object, const char *name) {
    if (!object.is_object()) return nullptr;
    const auto found = object.find(name);
    return found == object.end() ? nullptr : &*found;
}

double number(const Json &object, const char *name, double fallback) {
    const Json *found = member(object, name);
    return found && found->is_number() ? found->get<double>() : fallback;
}

std::string words(const Json &object, const char *name, const std::string &fallback) {
    const Json *found = member(object, name);
    return found && found->is_string() ? found->get<std::string>() : fallback;
}

bool yes(const Json &object, const char *name) {
    const Json *found = member(object, name);
    return found && found->is_boolean() && found->get<bool>();
}

std::string plain(double value) {
    std::string out = text::repr(value == 0 ? 0 : value);
    if (out.size() > 2 && out.compare(out.size() - 2, 2, ".0") == 0) out.resize(out.size() - 2);
    return out;
}

std::string fixed(double value, int places) {
    // JavaScript rounds an exact half away from zero, the core's writer to even.
    const double scale = std::pow(10, places), scaled = std::fabs(value) * scale, whole = std::floor(scaled);
    if (scaled - whole == 0.5 && std::fmod(whole, 2) == 0 && std::fma(std::fabs(value), scale, -scaled) == 0)
        value = std::nextafter(value, value < 0 ? -1e300 : 1e300);
    return text::fixed_exact(value == 0 ? 0 : value, places);
}

double rounded(double value, int places) {
    const std::string written = fixed(value, places);
    double out = 0;
    text::parse_double(written.data(), written.data() + written.size(), out);
    return out;
}

Paths paths_of(const Json &paths) {
    if (!paths.is_array()) refuse("Object has no outline");
    Paths out;
    out.reserve(paths.size());
    for (const Json &path : paths) {
        if (!path.is_array()) refuse("The outline has invalid coordinates");
        Path points;
        points.reserve(path.size());
        for (const Json &p : path) {
            if (!p.is_array() || p.size() != 2 || !p[0].is_number() || !p[1].is_number()) refuse("The outline has invalid coordinates");
            points.push_back({p[0].get<double>(), p[1].get<double>()});
        }
        out.push_back(std::move(points));
    }
    return out;
}

Json json_of(const Path &path) {
    Json out = Json::array();
    for (const Point &p : path) out.push_back(Json(p));
    return out;
}

Json json_of(const Paths &paths) {
    Json out = Json::array();
    for (const Path &path : paths) out.push_back(json_of(path));
    return out;
}

Extent bounds(const Paths &paths) {
    const double far = std::numeric_limits<double>::infinity();
    Extent box{far, far, -far, -far};
    for (const Path &path : paths)
        for (const Point &p : path) box = {std::min(box[0], p[0]), std::min(box[1], p[1]), std::max(box[2], p[0]), std::max(box[3], p[1])};
    return box;
}

Json own_settings(const Json &settings) {
    // The fields of app.js, in the web editor's words `fields`.
    static const char *const names[] = {"stock_thickness",
                                        "operation",
                                        "tool_diameter",
                                        "stepover",
                                        "kerf",
                                        "interval",
                                        "hatch_angle",
                                        "crosshatch",
                                        "v_angle",
                                        "v_resolution",
                                        "knife_offset",
                                        "knife_lead",
                                        "dwell_units",
                                        "protocol",
                                        "width",
                                        "height",
                                        "mode",
                                        "feed",
                                        "power",
                                        "depth",
                                        "step",
                                        "safe",
                                        "plunge",
                                        "passes",
                                        "lead_in",
                                        "lead_out",
                                        "start_power",
                                        "end_power",
                                        "ramp_in",
                                        "ramp_out",
                                        "lead_shape",
                                        "laser_pattern",
                                        "laser_dash",
                                        "laser_gap",
                                        "laser_bridge_count",
                                        "drill_peck",
                                        "drill_point_angle",
                                        "router_entry",
                                        "entry_angle",
                                        "entry_radius",
                                        "pen_lift",
                                        "pen_dwell",
                                        "pen_up_power",
                                        "pen_nib",
                                        "pen_nib_angle",
                                        "pen_tip"};
    Json out = Json::object();
    for (const char *name : names)
        if (const Json *value = member(settings, name)) out[name] = *value;
    return out;
}

const Json &chosen(const Drawing &drawing) {
    if (drawing.selected < 0 || drawing.selected >= static_cast<int>(drawing.objects.size())) refuse("Select an object");
    return drawing.objects.at(static_cast<size_t>(drawing.selected));
}

ToolNumbers::ToolNumbers(const Json &objects) {
    for (const Json &object : objects)
        if (const Json *own = member(object, "operationSettings")) {
            const double id = number(*own, "tool_id", 0.5);
            if (id == std::floor(id) && std::fabs(id) < 1e15) taken_.insert(static_cast<long long>(id));
        }
}

int ToolNumbers::next() {
    int id = 1;
    while (taken_.count(id)) ++id;
    taken_.insert(id);
    return id;
}

Json moved(Json object, double dx, double dy) {
    for (Json &path : object.at("paths"))
        for (Json &p : path) p = Json(Point{p.at(0).get<double>() + dx, p.at(1).get<double>() + dy});
    for (const char *key : {"gear", "surface"}) {
        if (!member(object, key) || !object.at(key).is_object()) continue;
        for (const auto &[axis, by] : {std::pair{"x", dx}, {"y", dy}})
            if (const Json *at = member(object.at(key), axis))
                if (at->is_number()) object[key][axis] = at->get<double>() + by;
    }
    return object;
}

Drawing drawing_of(const Json &value) {
    Drawing out;
    out.objects = value.at("objects");
    out.settings = value.at("settings");
    out.layer = words(value, "layer", "default");
    out.selected = static_cast<int>(number(value, "selected", -1));
    return out;
}

Json json_of(const Change &change) {
    Json out = Json::object();
    out["objects"] = change.objects;
    out["selected"] = change.selected;
    out["message"] = change.message;
    if (!change.note.empty()) out["note"] = change.note;
    if (!change.settings.empty()) out["settings"] = change.settings;
    return out;
}

}  // namespace surfaces
}  // namespace desktop
}  // namespace kerfkite
