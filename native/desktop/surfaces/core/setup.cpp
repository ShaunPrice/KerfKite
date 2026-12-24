#include "setup.hpp"

#include <algorithm>
#include <cmath>

namespace kerfkite {
namespace desktop {
namespace surfaces {

namespace {

int place(const Json &tile, const char *name) { return static_cast<int>(number(tile, name)) + 1; }
std::string number_at(const Json &list, size_t i) { return plain(list.at(i).get<double>()); }

}  // namespace

std::string tile_file(const Json &tile) { return "tile-column" + std::to_string(place(tile, "column")) + "-row" + std::to_string(place(tile, "row")) + ".nc"; }

std::string tile_label(const Json &tile) {
    const double holes = number(tile, "holes");
    return "Column " + std::to_string(place(tile, "column")) + ", row " + std::to_string(place(tile, "row")) + " · from X" + number_at(tile.at("origin"), 0) +
           " Y" + number_at(tile.at("origin"), 1) + " · " + fixed(number(tile, "cut_length"), 0) + " mm of cutting" +
           (holes != 0 ? " and " + plain(holes) + " hole" + (holes == 1 ? "" : "s") : "");
}

std::string tiles_state(const Json &plan) {
    if (plan.is_null()) return "No tiles yet";
    const auto edge = [&plan](size_t i) { return fixed(plan.at("bounds").at(i).get<double>(), 1); };
    return std::to_string(plan.at("tiles").size()) + " tiles with cutting in a grid of " + plain(number(plan, "columns")) + " × " +
           plain(number(plan, "rows")) + ", each " + plain(number(plan, "tile_width")) + " × " + plain(number(plan, "tile_height")) + " mm. The job spans X" +
           edge(0) + " to X" + edge(2) + " and Y" + edge(1) + " to Y" + edge(3) + ".";
}

std::string clearance(const Json &report) {
    const std::string moves = plain(number(report, "moves_checked")) + " posted moves";
    if (yes(report, "collision")) return plain(number(report, "contact_count")) + " contacts across " + moves + ". Touching counts as contact.";
    return "Clear of " + plain(number(report, "fixtures_checked")) + " modelled fixture(s) over " + moves + ".";
}

std::vector<std::string> contacts(const Json &report) {
    std::vector<std::string> out;
    for (const Json &event : report.at("events")) {
        const Json &at = event.at("position");
        out.push_back("Line " + plain(number(event, "line")) + " · " + words(event, "motion") + " · " + words(event, "component") + " touches " +
                      words(event, "fixture") + " · tip XYZ (" + number_at(at, 0) + ", " + number_at(at, 1) + ", " + number_at(at, 2) + ") mm");
    }
    if (!out.empty() && number(report, "contact_count") > static_cast<double>(out.size())) out.push_back("First 100 contacts shown.");
    return out;
}

Json lesson_job() {
    return Json::parse(R"({"mode":"router","width":100,"height":80,"feed":500,"plunge":100,"power":8000,"depth":1,"step":1,"safe":4,
        "paths":[[[5,20],[10,20]],[[50,20],[55,20]]]})");
}

Json lesson_check(const Json &lines, double clamp_y) {
    Json out = Json::parse(R"({"start":[0,0,4],"tool":{"diameter":2,"stickout":4,"holder_diameter":12,"holder_length":15}})");
    out["lines"] = lines;
    out["fixtures"] = Json::array({Json{{"name", "Bridge clamp"}, {"min", Json::array({30, clamp_y, 7})}, {"max", Json::array({32, clamp_y + 2, 10})}}});
    return out;
}

Json stock_request(const Json &preview, const Json &project, const std::string &relief_tool) {
    if (preview.is_null()) refuse("Generate a preview first");
    if (words(project, "mode") != "router") refuse("Stock removal preview is for router jobs");
    // Every operation of a job has the one tool, which an object or a layer may bring: the CAM settings can stand at another.
    Json cut = project;
    if (const Json *operations = member(project, "operations"); operations && !operations->empty())
        for (const auto &item : operations->at(0).items()) cut[item.key()] = item.value();
    const std::string shape = words(cut, "operation") == "vcarve" ? std::string("v") : words(cut, "tool_shape", relief_tool);
    const Json *tool = member(preview, "simulation_tool");
    const double given = tool ? number(*tool, "diameter") : 0, diameter = tool && given != 0 ? given : number(cut, "tool_diameter"), radius = diameter / 2;
    const Json &box = preview.at("bounds");
    const double x = std::max(0.0, box.at(0).get<double>() - radius), y = std::max(0.0, box.at(1).get<double>() - radius);
    Json out = Json::object();
    out["segments"] = preview.at("segments");
    out["x"] = x;
    out["y"] = y;
    out["width"] = box.at(2).get<double>() + radius - x;
    out["height"] = box.at(3).get<double>() + radius - y;
    out["tool_diameter"] = diameter;
    out["tool_shape"] = tool && member(*tool, "shape") ? words(*tool, "shape") : shape;
    out["v_angle"] = tool && member(*tool, "angle") ? number(*tool, "angle") : number(cut, shape == "drill" ? "drill_point_angle" : "v_angle");
    out["stock_thickness"] = number(project, "stock_thickness");
    out["resolution"] = 48;
    return out;
}

void add_setup_functions(Functions &made) {
    made["tiles.file"] = [](const Json &with) { return Json(tile_file(with.at(0))); };
    made["tiles.label"] = [](const Json &with) { return Json(tile_label(with.at(0))); };
    made["tiles.state"] = [](const Json &with) { return Json(tiles_state(with.at(0))); };
    made["fixtures.clearance"] = [](const Json &with) { return Json(clearance(with.at(0))); };
    made["fixtures.contacts"] = [](const Json &with) { return Json(contacts(with.at(0))); };
    made["fixtures.lesson"] = [](const Json &with) { return lesson_check(with.at(0), with.at(1).get<double>()); };
    made["fixtures.lessonJob"] = [](const Json &) { return lesson_job(); };
    made["stock.request"] = [](const Json &with) { return stock_request(with.at(0), with.at(1), with.at(2).get<std::string>()); };
}

}  // namespace surfaces
}  // namespace desktop
}  // namespace kerfkite
