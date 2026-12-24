#include "../../functions.hpp"

#include <cmath>

#include "interchange.hpp"
#include "library.hpp"
#include "lightburn.hpp"
#include "pcb_board.hpp"
#include "script_text.hpp"
#include "svg.hpp"

namespace kerfkite {
namespace desktop {

namespace {

using namespace files;

std::vector<std::string> names(const Json &list) { return list.get<std::vector<std::string>>(); }

// What a change of the project makes of {"objects", "settings", "extras"}.
template <class Change> Json changed(const Json &project, const Change &change) {
    Json out = project;
    change(out["objects"], out["settings"], out["extras"]);
    return out;
}

}  // namespace

void add_files_functions(Functions &all) {
    all["svg.parse"] = [](const Json &with) {
        const Json &options = with.at(1), *physical = member(options, "physical");
        SvgPlace place;
        for (size_t i = 0; i < 4; ++i) place.box[i] = options.at("box").at(i).get<double>();
        for (size_t i = 0; i < 2; ++i) place.bed[i] = options.at("bed").at(i).get<double>();
        place.physical = physical && *physical == Json(true);
        return parse_svg(with.at(0).get<std::string>(), place);
    };
    all["svg.write"] = [](const Json &with) { return Json(svg_text(with.at(0), with.at(1).get<double>(), with.at(2).get<double>())); };
    all["lightburn.read"] = [](const Json &with) {
        const Json *power = with.size() > 2 ? member(with.at(2), "maxPower") : nullptr;
        return read_lightburn(with.at(0).get<std::string>(), with.at(1).get<std::string>(), !power ? 1000 : power->is_number() ? power->get<double>() : std::nan(""));
    };
    all["interchange.add"] = [](const Json &with) {
        return changed(with.at(0), [&](Json &objects, Json &settings, Json &extras) { add_draft(objects, settings, extras, with.at(1), names(with.at(2))); });
    };
    all["interchange.apply"] = [](const Json &with) {
        Json settings = with.at(0);
        apply_setup(settings, with.at(1));
        return settings;
    };
    all["interchange.describe"] = [](const Json &with) { return Json(setup_text(with.at(0))); };
    all["pcb.vBitWidth"] = [](const Json &with) { return Json(v_bit_width(with.at(0), with.at(1), with.at(2))); };
    all["pcb.holeCircle"] = [](const Json &with) { return hole_circle(with.at(0).get<double>(), with.at(1).get<double>(), with.at(2).get<double>()); };
    all["pcb.request"] = [](const Json &with) { return board_request(with.at(0), with.at(1)); };
    all["pcb.formatText"] = [](const Json &with) { return Json(format_words(with.at(0))); };
    all["pcb.formatGuessed"] = [](const Json &with) { return Json(format_guessed(with.at(0))); };
    all["pcb.summary"] = [](const Json &with) { return Json(board_summary(with.at(0))); };
    all["pcb.warnings"] = [](const Json &with) { return Json(board_warnings(with.at(0))); };
    all["pcb.plan"] = [](const Json &with) { return board_plan(with.at(0), with.at(1)); };
    all["pcb.record"] = [](const Json &with) { return board_record(with.at(0), with.at(1)); };
    all["pcb.add"] = [](const Json &with) {
        return changed(with.at(0), [&](Json &objects, Json &settings, Json &extras) { add_board(objects, settings, extras, with.at(1), with.at(2), names(with.at(3))); });
    };
    all["projects.name"] = [](const Json &with) { return Json(project_name(with.at(0))); };
    all["projects.save"] = [](const Json &with) { return saved_row(with.at(0), with.at(1), with.at(2).get<std::string>(), with.at(3).get<std::string>(), with.at(4).get<bool>()); };
    all["projects.summary"] = [](const Json &with) { return row_summary(with.at(0)); };
    all["projects.list"] = [](const Json &with) { return listed(with.at(0), with.at(1).get<std::string>()); };
}

}  // namespace desktop
}  // namespace kerfkite
