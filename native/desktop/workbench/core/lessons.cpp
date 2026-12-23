#include "lessons.hpp"

#include <algorithm>
#include <cmath>

#include "commands.hpp"

namespace kerfkite {
namespace desktop {
namespace workbench {

namespace {
constexpr double kPi = 3.14159265358979323846;
Json point(double x, double y) { return Json::array({Json(x), Json(y)}); }
}  // namespace

const Lesson kLessons[3] = {
    {"router", "Router · step-down", "Depth per pass", "Cut a 3 mm groove in three depth passes. Set the maximum step-down to 1 mm and compare the Z moves.", "Step-down (mm)", 3,
     0.25, 3, 0.25, 1},
    {"laser", "Laser · entry ramp", "Power at the start of a cut",
     "Ramp from zero power to full job power over the first 5 mm. Inspect the S values at the start of the path.", "Entry ramp length (mm)", 0, 0, 15, 1, 5},
    {"knife", "Drag knife · blade offset", "Corner compensation",
     "Model a blade that trails its pivot by 0.5 mm. Compare the swivel moves with the nominal plate outline.", "Blade offset (mm)", 0.15, 0.05, 1, 0.05, 0.5}};

Json lesson_project(const Lesson &lesson, double setting) {
    const std::string mode = lesson.mode;
    Json project = Json::parse(R"({"protocol":"grbl","paths":[[[15,12],[62,12],[62,38],[15,38],[15,12]]],"width":80,"height":55,"operation":"line",
        "depth":3,"safe":5,"step":1,"passes":1,"feed":400,"plunge":100,"power":750,"knife_offset":0.25,"knife_lead":2,"ramp_in":0,"start_power":0})");
    project["mode"] = mode;
    if (mode == "router") project["step"] = setting;
    if (mode == "laser") project["ramp_in"] = setting;
    if (mode == "knife") {
        project["depth"] = 0.2;
        project["knife_offset"] = setting;
    }
    return project;
}

std::string lesson_feedback(const Lesson &lesson, double setting) {
    return setting == lesson.target ? "Lesson complete. Inspect the moves below or choose another head." : "Preview ready. Compare the result with the lesson target.";
}

std::string lesson_metrics(const Json &result, double percent) {
    const Json &segments = result.at("segments");
    const size_t count = static_cast<size_t>(std::floor(static_cast<double>(segments.size()) * percent / 100 + 0.5));
    std::string out = plain(static_cast<double>(count), 0) + " of " + plain(static_cast<double>(segments.size()), 0) + " cut segments";
    if (count) {
        std::string z = plain(segments.at(count - 1).at(4).get<double>(), 2);
        if (z.find('.') == std::string::npos) z += '.';
        while (z.size() - z.find('.') < 3) z += '0';
        out += " · Z " + z + " mm";
    }
    return out + " · " + plain(result.at("cut_length").get<double>(), 9) + " mm total";
}

Json trim_lesson(const std::string &horizontal, const std::string &vertical) {
    Json out = Json::object();
    if (horizontal.empty() || vertical.empty()) {
        out["feedback"] = "Choose the two sides to keep.";
        return out;
    }
    const bool left = horizontal == "left", upper = vertical == "upper";
    out["path"] = Json::array({point(left ? 5 : 75, 25), point(40, 25), point(40, upper ? 5 : 45)});
    out["feedback"] = std::string(left && upper ? "Inside corner complete." : "Try left and upper for the example corner.") +
                      " The retained path has one shared vertex at X 40, Y 25 mm.";
    return out;
}

Json loft_lesson(double diameter, double offset, double z) {
    Json out = Json::object();
    const auto takes = [](double value, double low, double high) { return value >= low && value <= high && std::floor(value * 2) == value * 2; };
    out["valid"] = takes(diameter, 8, 36) && takes(offset, -12, 12);
    if (!out["valid"].get<bool>()) {
        out["size"] = "";
        out["feedback"] = "Use a diameter from 8 to 36 mm and an offset from −12 to 12 mm, in 0.5 mm steps.";
        return out;
    }
    const double fraction = z / 20, centre = fraction * offset;
    const double width = (1 - fraction) * 40 + fraction * diameter, depth = (1 - fraction) * 24 + fraction * diameter;
    out["size"] = plain(width, 3) + " × " + plain(depth, 3) + " mm · centre X " + plain(centre, 3) + " mm";
    std::string feedback = "Move to Z = 10 mm to inspect the halfway section.";
    if (z == 10) {
        if (width != 31) feedback = "At halfway, each 2 mm change in outlet diameter changes both section dimensions by 1 mm.";
        else if (centre != 2) feedback = "The section size matches. Set the outlet offset to twice the target centre displacement.";
        else feedback = "Target reached. Move the plane toward the outlet to see the rectangle turn into a circle.";
    }
    out["feedback"] = feedback;
    out["radius"] = diameter / 2;
    out["offset"] = offset;
    out["centre"] = centre;
    // Each quarter blends one straight side with its arc of the outlet: an arc of an ellipse, a straight line at the
    // base.
    const double a = (1 - fraction) * 20, b = (1 - fraction) * 12, r = fraction * diameter / 2, root = std::sqrt(2.0);
    Json outline = Json::array();
    for (int side = 0; side < 4; ++side)
        for (int i = 0; i < 24; ++i) {
            const double angle = (-0.25 + i / 48.0) * kPi, along = std::sin(angle), out_by = std::cos(angle), sign = side < 2 ? 1 : -1;
            if (side % 2 == 0) outline.push_back(point(centre + sign * (root * a + r) * along, sign * (b + r * out_by)));
            else outline.push_back(point(centre + sign * (a + r * out_by), -sign * (root * b + r) * along));
        }
    outline.push_back(Json(outline.at(0)));
    out["outline"] = std::move(outline);
    return out;
}

}  // namespace workbench
}  // namespace desktop
}  // namespace kerfkite
