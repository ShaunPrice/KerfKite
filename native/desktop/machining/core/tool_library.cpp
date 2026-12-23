#include "tool_library.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>

#include "kerfkite/errors.hpp"
#include "values.hpp"

namespace kerfkite {
namespace desktop {
namespace machining {

namespace {

const char *kFormat = "kerfkite-tools/1";

// For each material: chip load per tooth as a fraction of the cutter diameter, the cutting speed at the edge (m/min)
// that sets the spindle speed, the depth of cut as a fraction of the diameter and the plunge as a fraction of the
// feed. Conservative starting values for a rigid machine, no manufacturer's figures.
const struct Stock {
    const char *id;
    double chip, speed, depth, plunge;
} kStock[] = {
    {"softwood", .016, 400, .5, .35}, {"hardwood", .0125, 400, .4, .3}, {"plywood", .014, 400, .5, .3}, {"mdf", .016, 400, .5, .35},
    {"acrylic", .015, 250, .4, .3},   {"hdpe", .019, 250, .5, .35},     {"foam", .025, 400, 1, .5},     {"aluminium", .004, 200, .1, .2},
    {"brass", .003, 150, .08, .2},    {"pcb", .006, 150, .2, .25},
};

bool known(const std::vector<Named> &names, const Json *id) {
    return id && id->is_string() && std::any_of(names.begin(), names.end(), [&](const Named &each) { return id->get_ref<const std::string &>() == each.id; });
}

double rigidity_factor(const std::string &id) { return id == "light" ? .5 : id == "medium" ? .75 : 1; }

Json number(const Json *value, const char *label, double low, double high, bool whole = false) {
    const bool typed = value && value->is_string() && !trimmed(value->get_ref<const std::string &>()).empty();
    const double n = typed || (value && value->is_number()) ? number_from(value) : std::nan("");
    if (!std::isfinite(n) || n < low || n > high || (whole && n != std::floor(n)))
        throw ValueError(std::string(label) + " must be " + (whole ? "a whole number " : "") + "between " + number_text(low) + " and " + number_text(high));
    return typed ? Json(n) : *value;
}

double step_round(double value, double step) { return round_half_up(value / step) * step; }

Json or_default(const Json &raw, const char *name, Json fallback) {
    const Json *found = member(raw, name);
    return found && !found->is_null() ? *found : fallback;
}

}  // namespace

const std::vector<Named> TOOL_SHAPES = {
    {"flat", "Flat end mill"}, {"ball", "Ball end mill"}, {"v", "V bit"}, {"drill", "Drill bit"}, {"surfacing", "Surfacing bit"}};
const std::vector<Named> RIGIDITIES = {{"light", "Light \xc2\xb7 belt or small rail machine"},
                                       {"medium", "Medium \xc2\xb7 hobby gantry router"},
                                       {"rigid", "Rigid \xc2\xb7 steel or cast machine"}};
const std::vector<Named> CUTS = {{"profile", "Profile or slot"}, {"pocket", "Pocket clearing"}, {"finish", "Finishing pass"}};
const std::vector<Named> STOCKS = {{"softwood", "Softwood"},    {"hardwood", "Hardwood"},           {"plywood", "Plywood"}, {"mdf", "MDF"},
                                   {"acrylic", "Cast acrylic"}, {"hdpe", "HDPE and soft plastics"}, {"foam", "Rigid foam"}, {"aluminium", "Aluminium"},
                                   {"brass", "Brass"},          {"pcb", "Copper-clad board (FR-4)"}};

Json library_tool(const Json &raw) {
    if (!raw.is_object()) throw ValueError("A tool must be an object");
    const std::string name = trimmed(words(raw, "name")), notes = trimmed(words(raw, "notes"));
    if (name.empty() || length_of(name) > 80 || has_control(name)) throw ValueError("Give the tool a name of 1 to 80 characters");
    const Json *shape = member(raw, "shape");
    if (!known(TOOL_SHAPES, shape)) throw ValueError("Choose a flat, ball, V, drill or surfacing tool");
    const Json flutes = or_default(raw, "flutes", 2);
    Json out = Json::object();
    out["name"] = name;
    out["shape"] = *shape;
    out["diameter"] = number(member(raw, "diameter"), "Cutter diameter", .05, 100);
    out["flutes"] = number(&flutes, "Flutes", 1, 8, true);
    if (is_text(shape, "v") || is_text(shape, "drill")) {
        const Json angle = or_default(raw, "angle", is_text(shape, "v") ? 60 : 118);
        out["angle"] = number(&angle, "Included angle", 10, 170);
    }
    const Json *place = member(raw, "number");
    if (place && !place->is_null() && !is_text(place, "")) out["number"] = number(place, "Tool number", 1, 999, true);
    if (!notes.empty()) {
        std::string kept;
        for (size_t i = 0; i < notes.size(); ++i) {  // whole characters only
            if ((static_cast<unsigned char>(notes[i]) & 0xc0) != 0x80 && length_of(kept) >= 200) break;
            kept.push_back(notes[i]);
        }
        out["notes"] = kept;
    }
    return out;
}

Json library_machine(const Json &raw) {
    const Json rigidity = raw.is_object() && raw.contains("rigidity") ? raw.at("rigidity") : Json("medium");
    if (!known(RIGIDITIES, &rigidity)) throw ValueError("Choose a light, medium or rigid machine");
    const auto field = [&raw](const char *name, int fallback) { return raw.is_object() && raw.contains(name) ? raw.at(name) : Json(fallback); };
    const Json low = field("minRpm", 10000), high = field("maxRpm", 24000), feed = field("maxFeed", 2000);
    Json out = Json::object();
    out["rigidity"] = rigidity;
    out["minRpm"] = number(&low, "Lowest spindle speed", 100, 100000);
    out["maxRpm"] = number(&high, "Highest spindle speed", 100, 100000);
    out["maxFeed"] = number(&feed, "Highest cutting feed", 10, 50000);
    if (out.at("minRpm").get<double>() > out.at("maxRpm").get<double>()) throw ValueError("The lowest spindle speed is above the highest");
    return out;
}

Json tool_library(const Json &raw) {
    const Json *tools = member(raw, "tools");
    if (!is_text(member(raw, "format"), kFormat) || !tools || !tools->is_array()) throw ValueError("This is not a KerfKite tool library");
    if (tools->size() > 200) throw ValueError("A tool library holds at most 200 tools");
    Json kept = Json::array();
    std::set<std::string> names;
    for (const Json &each : *tools) {
        kept.push_back(library_tool(each));
        std::string name = words(kept.at(kept.size() - 1), "name");
        for (char &c : name)
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (!names.insert(name).second) throw ValueError("Two tools in the library have the same name");
    }
    const Json *machine = member(raw, "machine");
    Json out = Json::object();
    out["format"] = kFormat;
    out["tools"] = std::move(kept);
    out["machine"] = library_machine(machine ? *machine : Json());
    return out;
}

Json starter_library() {
    return tool_library(Json::parse(R"({"format":"kerfkite-tools/1","tools":[
        {"name":"3.175 mm (1/8 in) two-flute end mill","shape":"flat","diameter":3.175,"flutes":2},
        {"name":"6.35 mm (1/4 in) two-flute end mill","shape":"flat","diameter":6.35,"flutes":2},
        {"name":"6 mm single-flute end mill","shape":"flat","diameter":6,"flutes":1},
        {"name":"2 mm two-flute end mill","shape":"flat","diameter":2,"flutes":2},
        {"name":"3.175 mm (1/8 in) ball end mill","shape":"ball","diameter":3.175,"flutes":2},
        {"name":"6.35 mm (1/4 in) ball end mill","shape":"ball","diameter":6.35,"flutes":2},
        {"name":"60\u00b0 V bit, 12.7 mm","shape":"v","diameter":12.7,"flutes":2,"angle":60},
        {"name":"90\u00b0 V bit, 12.7 mm","shape":"v","diameter":12.7,"flutes":2,"angle":90},
        {"name":"30\u00b0 engraving bit, 3.175 mm shank","shape":"v","diameter":3.175,"flutes":1,"angle":30},
        {"name":"25.4 mm (1 in) surfacing bit","shape":"surfacing","diameter":25.4,"flutes":2},
        {"name":"3 mm twist drill","shape":"drill","diameter":3,"flutes":2,"angle":118},
        {"name":"0.8 mm circuit-board drill","shape":"drill","diameter":0.8,"flutes":2,"angle":130}]})"));
}

Json recommend(const Json &raw_tool, const std::string &material_id, const Json &raw_machine, const std::string &cut, const Json &job_depth) {
    const Json tool = library_tool(raw_tool), machine = library_machine(raw_machine);
    const Stock *material = nullptr;
    for (const Stock &each : kStock)
        if (material_id == each.id) material = &each;
    if (!material) throw ValueError("Choose a material from the list");
    const Json cut_id(cut);
    if (!known(CUTS, &cut_id)) throw ValueError("Choose a profile, pocket or finishing cut");
    const std::string shape = words(tool, "shape");
    const double diameter = tool.at("diameter").get<double>(), flutes = tool.at("flutes").get<double>(), low = machine.at("minRpm").get<double>(),
                 high = machine.at("maxRpm").get<double>(), most_feed = machine.at("maxFeed").get<double>(),
                 rigidity = rigidity_factor(words(machine, "rigidity"));
    const bool finish = cut == "finish", v = shape == "v", drill = shape == "drill", surfacing = shape == "surfacing";
    Json warnings = Json::array();
    // A V bit cuts on the part of its cone that is in the stock; a drill and the others on their full diameter.
    double working = diameter;
    if (v) {
        const double depth = number(&job_depth, "Cut depth", .01, 50).get<double>();
        working = std::min(diameter, std::max(.5, 2 * depth * std::tan(tool.at("angle").get<double>() * PI / 360)));
    }
    const double wanted_speed = material->speed * 1000 / (PI * (v ? std::max(working, 1.0) : diameter));
    double rpm = std::min(high, std::max(low, wanted_speed));
    double chip = material->chip * working * rigidity * (finish ? .6 : 1);
    if (surfacing) chip = std::min(chip, .08);                    // wide cutters are limited by the spindle, not the edge
    if (drill) chip = material->chip * diameter * rigidity * .5;  // advance per lip for each revolution
    double feed = rpm * flutes * chip;
    if (feed > most_feed) {
        // The spindle slows so that each tooth keeps its chip, down to its lowest speed.
        feed = most_feed;
        const double wanted = feed / (flutes * chip);
        rpm = std::max(low, wanted);
        if (wanted < low * .7)
            warnings.push_back(
                "The machine cannot feed fast enough for this cutter at its lowest spindle speed: the chip is thinner than intended and the cutter may rub. "
                "Use a cutter with fewer flutes or a smaller one.");
    }
    rpm = step_round(rpm, 100);
    feed = std::max(1.0, step_round(feed, 5));
    double depth, stepover, plunge = std::max(1.0, step_round(feed * material->plunge, 5));
    if (drill) {  // it only plunges, and pecks by its own diameter
        plunge = feed;
        depth = stepover = to_places(diameter, 3);
    } else if (v) {
        depth = to_places(std::max(.05, std::min(working * .5, 3.0) * rigidity), 3);
        stepover = to_places(std::max(.05, working * .2), 3);
    } else if (surfacing) {
        depth = to_places(std::min(1.0, .5 * rigidity + .25), 3);
        stepover = to_places(diameter * .6, 3);
    } else {
        depth = to_places(std::max(.05, diameter * material->depth * rigidity * (finish ? .5 : 1)), 3);
        stepover = to_places(diameter * (finish ? .1 : shape == "ball" ? .3 : .4), 3);
    }
    if (diameter < 1.2 && !v) warnings.push_back("A cutter this small breaks easily: check its runout and start below these values.");
    if (material_id == "aluminium" || material_id == "brass")
        warnings.push_back("Metal needs a rigid machine, a firm clamp and chips cleared from the cut; lubricate aluminium.");
    if (high < wanted_speed * .5 && !drill)
        warnings.push_back("The spindle is slower than this cutter would like in this material; the feed has been lowered to match.");
    Json out = Json::object();
    out["tool"] = tool;
    out["material"] = material_id;
    out["cut"] = cut;
    out["rpm"] = rpm;
    out["feed"] = feed;
    out["plunge"] = plunge;
    out["depth_per_pass"] = depth;
    out["stepover"] = stepover;
    out["chip_load"] = to_places(feed / (rpm * flutes), 4);
    out["working_diameter"] = to_places(working, 3);
    out["warnings"] = std::move(warnings);
    return out;
}

Json recommended_fields(const Json &result) {
    const Json &tool = result.at("tool");
    Json out = Json::object();
    out["tool_diameter"] = tool.at("diameter");
    out["feed"] = result.at("feed");
    out["plunge"] = result.at("plunge");
    out["power"] = result.at("rpm");
    out["step"] = result.at("depth_per_pass");
    out["stepover"] = result.at("stepover");
    if (words(tool, "shape") == "v") out["v_angle"] = tool.at("angle");
    if (words(tool, "shape") == "drill") {
        out["drill_point_angle"] = tool.at("angle");
        out["drill_peck"] = result.at("depth_per_pass");
    }
    return out;
}

std::string recommendation_text(const Json &r) {
    const auto figure = [&r](const char *name) { return number_text(r.at(name).get<double>()); };
    std::string rpm = figure("rpm");
    for (int at = static_cast<int>(rpm.size()) - 3; at > 0; at -= 3) rpm.insert(static_cast<size_t>(at), ",");
    const bool drill = words(r.at("tool"), "shape") == "drill";
    const std::string dot = " \xc2\xb7 ";
    std::string out = rpm + " rev/min" + dot + "feed " + figure("feed") + " mm/min" + dot + "plunge " + figure("plunge") + " mm/min" + dot +
                      (drill ? "peck " : "depth per pass ") + figure("depth_per_pass") + " mm" + (drill ? "" : dot + "stepover " + figure("stepover") + " mm") +
                      dot + "chip " + figure("chip_load") + " mm per tooth.";
    for (const Json &warning : r.at("warnings")) out += " " + warning.get<std::string>();
    return out;
}

}  // namespace machining
}  // namespace desktop
}  // namespace kerfkite
