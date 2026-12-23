#include "rotary.hpp"

#include <algorithm>
#include <cmath>

namespace kerfkite {
namespace desktop {
namespace surfaces {

Json rotary_setup(const Json &saved) {
    const Json first{{"diameter", 50},     {"wrap_axis", "Y"},           {"angle_offset", 0}, {"direction", 1}, {"postprocessor", "linuxcnc"},
                     {"output_axis", "A"}, {"feed_reference", "surface"}};
    Json out = first;
    for (const auto &item : first.items())
        if (const Json *value = member(saved, item.key().c_str()); value && value->type() != Json::Type::null && value->is_number() == item.value().is_number())
            out[item.key()] = *value;
    if (const Json *fixture = member(saved, "fixture"); fixture && fixture->is_object())
        out["fixture"] = Json{{"axial_min", number(*fixture, "axial_min", 0)},
                              {"axial_max", number(*fixture, "axial_max", 300)},
                              {"min_radius", number(*fixture, "min_radius", 0)}};
    return out;
}

void check_rotary(const Json &setup) {
    const Json *fixture = member(setup, "fixture");
    if (fixture && number(*fixture, "axial_min") >= number(*fixture, "axial_max")) refuse("Fixture axial maximum must exceed its minimum.");
}

double circumference(const Json &setup) { return kPi * number(setup, "diameter"); }

Change add_border(const Drawing &drawing, const Json &setup, double cycles) {
    if (!(cycles >= 1 && cycles <= 60) || cycles != std::floor(cycles)) refuse("Use 1–60 whole cycles.");
    const bool wrap_x = words(setup, "wrap_axis") == "X";
    const double turn = circumference(setup), span = number(drawing.settings, wrap_x ? "height" : "width");
    const int count = static_cast<int>(cycles) * 64;
    Path path;
    for (int i = 0; i <= count; ++i) {
        const double t = static_cast<double>(i) / count, axial = span / 2 + std::min(10.0, span / 4) * std::sin(2 * kPi * cycles * t);
        path.push_back(wrap_x ? Point{turn * t, axial} : Point{axial, turn * t});
    }
    Change out{drawing.objects, -1, "Added one turn with matching position and tangent at the seam.", "", Json::object()};
    out.settings[wrap_x ? "width" : "height"] = turn;
    Json object = Json::object();
    object["designLayerId"] = drawing.layer;
    object["name"] = "Periodic rotary border · " + plain(cycles) + " cycles";
    object["paths"] = json_of(Paths{path});
    out.objects.push_back(std::move(object));
    out.selected = static_cast<int>(out.objects.size()) - 1;
    return out;
}

std::string check_seam(const Json &project, const Json &setup) {
    const size_t axis = words(setup, "wrap_axis") == "X" ? 0 : 1;
    const double turn = circumference(setup);
    using End = std::array<double, 3>;  // axial position, depth, power
    std::array<std::vector<End>, 2> edges;
    const Json *operations = member(project, "operations");
    for (const Json &own : operations ? *operations : Json::array({project})) {
        const auto value = [&](const char *name) -> const Json * {
            const Json *found = member(own, name);
            return found ? found : member(project, name);
        };
        const auto at_vertex = [&](const char *per_point, const char *whole, double sign, size_t j, size_t i) {
            const Json *rows = value(per_point), *flat = value(whole);
            if (rows && rows->is_array() && j < rows->size() && rows->at(j).is_array() && i < rows->at(j).size() && rows->at(j).at(i).is_number())
                return rows->at(j).at(i).get<double>();
            return flat && flat->is_number() ? sign * flat->get<double>() : 0;
        };
        const Json *mode = value("mode"), *paths = value("paths");
        if (!paths) continue;
        for (size_t j = 0; j < paths->size(); ++j) {
            const Json &path = paths->at(j);
            for (const size_t i : {size_t{0}, path.size() - 1})
                for (const size_t side : {size_t{0}, size_t{1}})
                    if (std::fabs(path.at(i).at(axis).get<double>() - static_cast<double>(side) * turn) <= .01)
                        edges[side].push_back({path.at(i).at(1 - axis).get<double>(), *mode == Json("router") ? at_vertex("path_depths", "depth", -1, j, i) : 0,
                                               *mode == Json("laser") ? at_vertex("path_powers", "power", 1, j, i) : 0});
        }
    }
    for (auto &side : edges) std::sort(side.begin(), side.end());
    bool matching = !edges[0].empty() && edges[0].size() == edges[1].size();
    for (size_t i = 0; matching && i < edges[0].size(); ++i)
        for (size_t k = 0; k < 3; ++k) matching = matching && std::fabs(edges[0][i][k] - edges[1][i][k]) <= (k == 2 ? .5 : .01);
    if (!matching) refuse("Seam endpoints differ in count, axial position, depth or laser power.");
    return std::to_string(edges[0].size()) + " seam endpoint pair(s) match in position and " + (words(project, "mode") == "laser" ? "power" : "depth") +
           ". Inspect tangent continuity in the preview.";
}

std::string describe_rotary(const Json &job, const Json &setup) {
    const Json &angles = job.at("rotary").at("angle_bounds");
    return words(setup, "postprocessor") + " · " + words(job, "mode") + " · " + words(setup, "output_axis") + " " + fixed(angles.at(0).get<double>(), 3) +
           " to " + fixed(angles.at(1).get<double>(), 3) + "° · " + std::to_string(job.at("lines").size()) + " posted lines · " +
           std::to_string(job.at("segments").size()) + " cutting segments";
}

namespace {

bool streamed(const std::string &post) { return post == "grblhal" || post == "xpro-v5"; }

bool has_axis(const Json &status, const std::string &axis) {
    const Json *axes = member(status, "rotary_axes");
    if (!axes || !axes->is_array()) return false;
    return std::any_of(axes->begin(), axes->end(), [&axis](const Json &each) { return each == Json(axis); });
}

}  // namespace

std::string rotary_blocked(const Json &previewed, const Json &status, const std::string &protocol) {
    if (previewed.is_null()) return "Generate a current wrapped preview.";
    const std::string post = words(previewed, "postprocessor");
    if (!streamed(post) || protocol != post) return "Select the matching grblHAL or xPRO V5 independent-A protocol and rotary postprocessor.";
    if (!yes(status, "connected") || words(status, "protocol") != post) return "Connect the matching simulator or commissioned rotary controller.";
    if (!has_axis(status, words(previewed, "output_axis"))) return "The connected controller has not reported the configured rotary axis.";
    if (words(status, "state") != "Idle" || yes(status, "active")) return "Wait for the connected controller to be idle.";
    return std::string();
}

Json rotary_run(const Json &previewed, const Json &status, const std::string &protocol, bool confirmed) {
    if (previewed.is_null()) refuse("Rotary setup or design changed. Generate a new wrapped preview.");
    const std::string post = words(previewed, "postprocessor");
    if (!streamed(post) || protocol != post) refuse("Match the machine protocol to the grblHAL or xPRO V5 rotary postprocessor.");
    if (!yes(status, "connected") || words(status, "protocol") != post || !has_axis(status, words(previewed, "output_axis")))
        refuse("The connected controller must report the confirmed independent rotary axis.");
    if (!confirmed) refuse("Confirm the independent rotary drive, degree calibration, work zero and fixture in Rotary.");
    return Json{{"rotary", previewed}, {"rotary_confirmed", true}};
}

void add_rotary_functions(Functions &made) {
    made["rotary.setup"] = [](const Json &with) { return rotary_setup(with.at(0)); };
    made["rotary.border"] = [](const Json &with) { return json_of(add_border(drawing_of(with.at(0)), with.at(1), number(with.at(2), "rotaryCycles", NAN))); };
    made["rotary.seam"] = [](const Json &with) { return Json(check_seam(with.at(0), with.at(1))); };
    made["rotary.describe"] = [](const Json &with) { return Json(describe_rotary(with.at(0), with.at(1))); };
    made["rotary.blocked"] = [](const Json &with) { return Json(rotary_blocked(with.at(0), with.at(1), with.at(2).get<std::string>())); };
    made["rotary.run"] = [](const Json &with) { return rotary_run(with.at(0), with.at(1), with.at(2).get<std::string>(), with.at(3).get<bool>()); };
}

}  // namespace surfaces
}  // namespace desktop
}  // namespace kerfkite
