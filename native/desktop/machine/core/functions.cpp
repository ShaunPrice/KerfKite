#include "../../functions.hpp"

#include <cmath>

#include "camera_register.hpp"
#include "pendant.hpp"
#include "profiles.hpp"
#include "setup_tools.hpp"
#include "words.hpp"

namespace kerfkite {
namespace desktop {

namespace {

namespace camera = machine::camera;

// A number as the web editor's functions take it: a number, or its text.
double number_of(const Json &value) {
    if (value.is_number()) return value.get<double>();
    if (!value.is_string()) return NAN;
    const Json read = Json::parse(value.get<std::string>(), nullptr, false);
    return read.is_number() ? read.get<double>() : NAN;
}

camera::Point point(const Json &value) {
    if (!value.is_array() || value.size() != 2) return {NAN, NAN};
    return {number_of(value.at(0)), number_of(value.at(1))};
}

camera::Calibration calibration(const Json &with) {
    std::vector<camera::Pair> pairs;
    for (const Json &pair : with.at(0)) pairs.push_back({point(pair.at("image")), point(pair.at("work"))});
    const Json options = with.size() > 2 ? with.at(2) : Json::object();
    const auto option = [&](const char *name) { return options.contains(name) ? number_of(options.at(name)) : 1; };
    return camera::calibrate(pairs, point(with.at(1)), options.contains("radial") && options.at("radial") == Json(true), option("aspect"), option("tolerance"));
}

Json calibrate(const Json &with) {
    const machine::Calibration made = machine::calibrate(number_of(with.at(0)), number_of(with.at(1)), number_of(with.at(2)));
    return Json{{"steps", made.steps}, {"change", made.change}};
}

Json surfacing(const Json &with) {
    const machine::Surfacing made = machine::surfacing(number_of(with.at(0)), number_of(with.at(1)), number_of(with.at(2)), number_of(with.at(3)));
    return Json{{"path", Json(made.path)}, {"passes", made.passes}, {"pitch", made.pitch}};
}

// pairs, bed, options, and points of the image and of the work area to map.
Json mapped(const Json &with) {
    const camera::Calibration made = calibration(with);
    Json out = Json::array();
    for (const Json &p : with.at(3)) out.push_back(Json(camera::to_work(made, point(p))));
    for (const Json &p : with.at(4)) out.push_back(Json(camera::to_image(made, point(p))));
    return out;
}

// pairs, bed, options, paths in pixels, the picture's size.
Json place(const Json &with) {
    std::vector<camera::Path> paths;
    for (const Json &path : with.at(3)) {
        paths.emplace_back();
        for (const Json &p : path) paths.back().push_back(point(p));
    }
    Json out = Json::array();
    for (const camera::Path &path : camera::place(paths, point(with.at(4)), calibration(with), point(with.at(1)))) out.push_back(Json(path));
    return out;
}

Json pairing_code(const Json &with) {
    Json out = Json::array();
    for (const std::vector<bool> &row : machine::pairing_code(with.at(0).is_string() ? with.at(0).get<std::string>() : std::string())) {
        Json modules = Json::array();
        for (const bool dark : row) modules.push_back(dark);
        out.push_back(std::move(modules));
    }
    return out;
}

}  // namespace

void add_machine_functions(Functions &all) {
    all["setup-tools.calibrate"] = calibrate;
    all["setup-tools.surfacing"] = surfacing;
    all["setup-tools.settingName"] = [](const Json &with) { return Json(machine::setting_name(with.at(0).get<int>())); };
    all["setup-tools.macroLines"] = [](const Json &with) { return Json(machine::macro_lines(with.at(0).get<std::string>())); };
    all["setup-tools.macroLibrary"] = [](const Json &with) { return machine::macro_library(with.at(0)); };
    all["setup-tools.starterMacros"] = [](const Json &) { return machine::starter_macros(); };
    all["machine-library.validate"] = [](const Json &with) { return machine::profile(with.at(0)); };
    all["pendant.keyboard"] = [](const Json &with) { return machine::jog_of_key(with.at(0).get<std::string>()); };
    all["pendant.command"] = [](const Json &with) { return machine::jog_command(with.at(0), number_of(with.at(1)), number_of(with.at(2))); };
    all["phone-pairing.link"] = [](const Json &with) { return Json(machine::pairing_link(with.at(0), with.at(1).get<std::string>())); };
    all["pairing-qr.modules"] = pairing_code;
    all["camera-register.calibrate"] = [](const Json &with) { return camera::to_json(calibration(with)); };
    all["camera-register.map"] = mapped;
    all["camera-register.place"] = place;
}

}  // namespace desktop
}  // namespace kerfkite
