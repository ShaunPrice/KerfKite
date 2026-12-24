#include "pcb_board.hpp"

#include <algorithm>
#include <cmath>
#include <set>

#include "interchange.hpp"
#include "kerfkite/errors.hpp"
#include "script_text.hpp"

namespace kerfkite {
namespace desktop {
namespace files {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr size_t kLargest = 4 * 1024 * 1024;

std::string text(double value) { return number_text(round6(value)); }

const Json *given(const Json &object, const char *name) {  // null for a null too
    const Json *found = member(object, name);
    return found && !found->is_null() ? found : nullptr;
}

std::string word(const Json &object, const char *name) {
    const Json *found = given(object, name);
    return found && found->is_string() ? found->get<std::string>() : std::string();
}

double number(const Json &object, const char *name, double otherwise = 0) {
    const Json *found = given(object, name);
    return found && found->is_number() ? found->get<double>() : otherwise;
}

std::string counted(size_t count, const char *one, const char *more) { return std::to_string(count) + (count == 1 ? one : more); }

}  // namespace

double v_bit_width(const Json &tip, const Json &angle, const Json &depth) {
    const double t = finite_number(&tip, "Tip width", 0, 10), a = finite_number(&angle, "V-bit angle", 1, 179), d = finite_number(&depth, "Engraving depth", 0.000001, 10);
    return round6(t + 2 * d * std::tan(a * kPi / 360));
}

Json hole_circle(double x, double y, double diameter) {
    Json out = Json::array();
    for (int i = 0; i < 32; ++i) out.push_back(Json::array({Json(x + diameter / 2 * std::cos(i * kPi / 16)), Json(y + diameter / 2 * std::sin(i * kPi / 16))}));
    out.push_back(Json(out.at(0)));
    return out;
}

Json board_request(const Json &files, const Json &v) {
    Json body = Json::object();
    size_t size = 0;
    for (const char *key : {"copper", "outline", "drill"}) {
        const Json *value = given(files, key);
        if (!value || *value == Json("")) continue;
        if (!value->is_string()) throw ValueError("A board file could not be read as text");
        const size_t length = value->get_ref<const std::string &>().size();
        if (length > kLargest) throw ValueError("Board files up to 4 MiB can be imported");
        size += length;
        body[key] = *value;
    }
    if (body.empty()) throw ValueError("Choose a copper layer, a board outline or a drill file");
    if (size > 7 * 1024 * 1024) throw ValueError("The board files together are larger than 7 MiB");  // the route takes 8 MiB
    const auto within = [&v](const char *name, const char *words, double low, double high) { return finite_number(member(v, name), words, low, high); };
    const std::string side = word(v, "side");
    if (side != "top" && side != "bottom") throw ValueError("Choose the top or the underside");
    body["side"] = side;
    body["width"] = within("width", "Work width", 1, 2000);
    body["height"] = within("height", "Work height", 1, 2000);
    if (const Json *board = given(v, "registered")) {
        // A second import registers with the first: the same offset, and the mirror line through the middle of the
        // same outline.
        body["offset"] = board->at("offset");
        const Json *bounds = given(*board, "outline_bounds");
        if (side == "bottom" && !body.contains("outline") && bounds) body["mirror_x"] = round6((bounds->at(0).get<double>() + bounds->at(2).get<double>()) / 2);
    } else {
        const double x = within("cornerX", "Board corner X", 0, 1000), y = within("cornerY", "Board corner Y", 0, 1000);
        body["margin"] = Json::array({Json(x), Json(y)});
    }
    if (body.contains("copper")) {
        const double depth = within("depth", "Engraving depth", 0.01, 10);
        const std::string kind = word(v, "kind");
        if (kind == "v") {
            Json bit = Json::object();
            bit["tip_width"] = within("tip", "Tip width", 0, 10);
            bit["angle"] = within("angle", "V-bit angle", 10, 170);
            bit["depth"] = depth;
            body["v_bit"] = std::move(bit);
        } else if (kind == "width") {
            body["tool_width"] = within("toolWidth", "Width of cut", 0.01, 10);
        } else {
            throw ValueError("Choose a V-bit or state the width of cut");
        }
        const double passes = within("passes", "Passes", 1, 50);
        if (passes != std::floor(passes)) throw ValueError("Passes must be a whole number");
        body["passes"] = number_json(passes);
        body["overlap"] = round6(within("overlapPercent", "Overlap", 0, 90) / 100);
        body["arc_tolerance"] = within("arcTolerance", "Arc tolerance", 0.0005, 0.1);
        if (word(v, "direction") == "conventional") body["direction"] = "conventional";
        if (given(v, "clip") && v.at("clip") == Json(true)) {
            if (!body.contains("outline")) throw ValueError("Cutting the isolation off at the outline needs the board outline");
            body["clip"] = true;
        }
    }
    Json format = Json::object();
    if (!word(v, "units").empty()) format["units"] = word(v, "units");
    if (!word(v, "zeros").empty()) format["omitted_zeros"] = word(v, "zeros");
    if (given(v, "integer") || given(v, "decimal")) {
        if (!given(v, "integer") || !given(v, "decimal")) throw ValueError("Give both the integer and the decimal digits of the drill file, or neither");
        format["integer"] = number_json(within("integer", "Integer digits", 1, 6));
        format["decimal"] = number_json(within("decimal", "Decimal digits", 0, 6));
    }
    if (body.contains("drill") && !format.empty()) body["drill_format"] = std::move(format);
    return body;
}

std::string format_words(const Json &i) {
    const auto from = [&i](const char *name) {
        const std::string source = word(i, name);
        return source == "decimal points" ? "not needed: every number has a decimal point" : source == "unused" ? "not used" : "from the " + source;
    };
    const std::string units = std::string(word(i, "units") == "inch" ? "inches" : "millimetres") + " (" + from("units_from") + ")", digits = word(i, "digits_from");
    if (digits == "decimal points" || digits == "unused") return units + "; digits and zeros " + from("digits_from");
    return units + "; " + number_text(number(i, "integer")) + "." + number_text(number(i, "decimal")) + " digits (" + from("digits_from") + "); " + word(i, "omitted_zeros") +
           " zeros omitted (" + from("zeros_from") + ")";
}

bool format_guessed(const Json &i) { return word(i, "digits_from") == "default" || word(i, "zeros_from") == "default"; }

std::vector<std::string> board_summary(const Json &answer) {
    std::vector<std::string> lines;
    const auto at = [](const Json &list, size_t i) { return list.at(i).get<double>(); };
    if (const Json *copper = given(answer, "copper")) {
        const Json &layer = copper->at("layer"), &counts = layer.at("counts");
        const std::string made_for = word(layer, "file_function");
        const auto n = [&counts](const char *name) { return number_text(number(counts, name)); };
        lines.push_back("Copper" + (made_for.empty() ? "" : " (" + made_for + ")") + ": " + n("flash") + " flashes, " + n("line") + " lines, " + n("arc") + " arcs, " + n("region") +
                        " regions in " + (word(layer, "units") == "inch" ? "inches" : "millimetres") + "; " + number_text(number(*copper, "islands")) +
                        " separate pieces of copper; " + number_text(number(*copper, "path_count")) + " contours for a tool cutting " + text(number(*copper, "tool_width")) + " mm wide");
    }
    if (const Json *outline = given(answer, "outline")) {
        const Json &b = outline->at("bounds");
        lines.push_back("Outline: " + counted(outline->at("paths").size(), " closed loop, ", " closed loops, ") + text(at(b, 2) - at(b, 0)) + " \xC3\x97 " +
                        text(at(b, 3) - at(b, 1)) + " mm");
    }
    if (const Json *drill = given(answer, "drill")) {
        std::string holes;
        for (const Json &group : drill->at("groups"))
            holes += (holes.empty() ? "" : ", ") + number_text(number(group, "holes")) + " \xC3\x97 " + text(number(group, "tool_diameter")) + " mm";
        const size_t slots = drill->at("slots").size();
        lines.push_back("Drill file: " + format_words(drill->at("interpretation")) + ". Holes: " + holes + (slots ? "; " + counted(slots, " slot", " slots") : ""));
    }
    const Json *mirror = given(answer, "mirror_x"), *bounds = given(answer, "bounds");
    const Json &offset = answer.at("offset");
    lines.push_back("Placed " + (mirror ? "mirrored about X" + text(mirror->get<double>()) + ", " : std::string()) + "with offset X" + text(at(offset, 0)) + " Y" + text(at(offset, 1)) +
                    (bounds ? "; it spans X" + text(at(*bounds, 0)) + " to X" + text(at(*bounds, 2)) + " and Y" + text(at(*bounds, 1)) + " to Y" + text(at(*bounds, 3)) : ""));
    return lines;
}

std::vector<std::string> board_warnings(const Json &answer) {
    std::vector<std::string> out;
    const auto take = [&out](const Json &from, const std::string &label) {
        const Json *warnings = given(from, "warnings");
        if (warnings)
            for (const Json &each : *warnings) out.push_back(label + each.get<std::string>());
    };
    const std::pair<const char *, const char *> kinds[] = {{"copper", "Copper: "}, {"outline", "Outline: "}, {"drill", "Drill file: "}};
    for (const auto &kind : kinds)
        if (const Json *part = given(answer, kind.first)) take(*part, kind.second);
    take(answer, std::string());
    return out;
}

Json board_plan(const Json &answer, const Json &s) {
    const std::string prefix = std::string("PCB ") + (word(answer, "side") == "bottom" ? "underside" : "top") + " \xC2\xB7 ";
    Json layers = Json::array(), objects = Json::array();
    const long long first = static_cast<long long>(number(s, "firstTool", 1));
    long long tool = first;
    const auto stage = [&](const std::string &key, const std::string &name, const char *color) {
        Json layer = Json::object();
        layer["key"] = key;
        layer["name"] = prefix + name;
        layer["color"] = color;
        layers.push_back(std::move(layer));
    };
    const auto cutter = [&](const char *operation, const char *shape, double diameter, double depth, const std::string &name) {
        Json settings = Json::object();
        settings["mode"] = "router";
        settings["router_entry"] = "plunge";
        settings["operation"] = operation;
        settings["tool_shape"] = shape;
        settings["tool_diameter"] = number_json(diameter);
        settings["depth"] = number_json(depth);
        settings["tool_id"] = tool++;
        settings["tool_name"] = name;
        return settings;
    };
    const auto add = [&](const std::string &name, Json paths, const std::string &key, const Json &settings) {
        Json object = Json::object();
        object["name"] = name;
        object["paths"] = std::move(paths);
        object["sourceLayer"] = key;
        object["operationSettings"] = settings;
        objects.push_back(std::move(object));
    };
    const auto within = [&s](const char *name, const char *words, double low, double high) { return finite_number(member(s, name), words, low, high); };
    if (const Json *copper = given(answer, "copper")) {
        const bool v = word(s, "kind") == "v";
        const double depth = within("depth", "Engraving depth", 0.01, 10), width = number(*copper, "tool_width");
        Json settings = cutter("line", v ? "v" : "flat", width, depth, v ? "V-bit " + text(number(s, "angle")) + "\xC2\xB0 cutting " + text(width) + " mm" : "Engraver " + text(width) + " mm");
        settings["step"] = settings.at("depth");
        if (v) settings["v_angle"] = s.at("angle");
        stage("isolation", "isolation", "#b0562a");
        const Json &operations = copper->at("operations");
        for (size_t i = 0; i < operations.size(); ++i)
            add("Isolation contours" + (operations.size() > 1 ? " " + std::to_string(i + 1) : ""), operations.at(i).at("paths"), "isolation", settings);
    }
    if (const Json *drill = given(answer, "drill")) {
        const double depth = within("drillDepth", "Drill depth", 0.01, 50);
        for (const Json &group : drill->at("groups")) {
            const double d = number(group, "tool_diameter");
            const std::string size = text(d), key = "drill-" + size;
            Json holes = Json::array();
            for (const Json &operation : drill->at("operations"))
                if (operation.at("tool_diameter").get<double>() == d)
                    for (const Json &path : operation.at("paths")) holes.push_back(hole_circle(path.at(0).at(0).get<double>(), path.at(0).at(1).get<double>(), d));
            stage(key, "drill " + size + " mm", "#1f7a4d");
            const size_t count = holes.size();
            Json settings = cutter("drill", "drill", d, depth, "Drill " + size + " mm");
            settings["drill_peck"] = number_json(number(s, "peck"));
            const double point = number(s, "pointAngle");
            settings["drill_point_angle"] = number_json(point != 0 ? point : 118);
            add("Drill " + size + " mm \xC2\xB7 " + counted(count, " hole", " holes"), std::move(holes), key, settings);
        }
        // A slot is cut along its centre line with a cutter of its own width.
        std::set<double> widths;
        for (const Json &slot : drill->at("slots")) widths.insert(slot.at("diameter").get<double>());
        for (const double d : widths) {
            const std::string size = text(d), key = "slots-" + size;
            Json paths = Json::array();
            for (const Json &slot : drill->at("slots"))
                if (slot.at("diameter").get<double>() == d) paths.push_back(slot.at("points"));
            stage(key, "slots " + size + " mm", "#6a4fa3");
            const double step = number(s, "cutStep");
            Json settings = cutter("line", "flat", d, depth, "Slot cutter " + size + " mm");
            settings["step"] = number_json(std::min(step != 0 ? step : depth, depth));
            const std::string count = std::to_string(paths.size());
            add("Slots " + size + " mm \xC2\xB7 " + count, std::move(paths), key, settings);
        }
    }
    if (const Json *outline = given(answer, "outline")) {
        const double d = within("cutter", "Cut-out cutter", 0.01, 100), depth = within("cutDepth", "Cut-out depth", 0.01, 50), step = within("cutStep", "Cut-out step down", 0.01, 10);
        stage("cut-out", "cut-out", "#34495e");
        // Outside the line, so that the board keeps its size; a loop inside the board is cut on its inner side.
        Json settings = cutter("outside", "flat", d, depth, "End mill " + text(d) + " mm");
        settings["step"] = number_json(std::min(step, depth));
        add("Board outline", outline->at("paths"), "cut-out", settings);
    }
    size_t paths = 0, points = 0;
    for (const Json &object : objects) {
        paths += object.at("paths").size();
        for (const Json &path : object.at("paths")) points += path.size();
    }
    Json out = Json::object();
    out["layers"] = std::move(layers);
    out["objects"] = std::move(objects);
    out["tools"] = tool - first;
    out["paths"] = paths;
    out["points"] = points;
    return out;
}

Json board_record(const Json &answer, const Json &layer_ids) {
    const Json *copper = given(answer, "copper"), *outline = given(answer, "outline"), *mirror = given(answer, "mirror_x");
    Json out = Json::object();
    out["side"] = answer.at("side");
    out["offset"] = answer.at("offset");
    out["mirror_x"] = mirror ? *mirror : Json();
    out["outline_bounds"] = outline ? outline->at("bounds") : Json();
    out["tool_width"] = copper ? copper->at("tool_width") : Json();
    out["layers"] = layer_ids;
    out["unreachable"] = Json::array();
    if (copper)
        for (const Json &place : copper->at("unreachable")) {
            if (out["unreachable"].size() >= 200) break;
            Json one = Json::object();
            one["at"] = place.at("at");
            one["gap"] = place.contains("gap") ? place.at("gap") : Json();
            out["unreachable"].push_back(std::move(one));
        }
    return out;
}

void add_board(Json &objects, Json &settings, Json &extras, const Json &answer, const Json &plan, const std::vector<std::string> &ids) {
    if (!is_text(member(settings, "mode"), "router")) {
        if (!objects.empty())
            throw ValueError("This design is set up for another head; a circuit board is cut with the router. Start a new project or change the head first.");
        settings["mode"] = "router";
    }
    Json rows = layer_rows(extras);
    const Json &layers = plan.at("layers");
    if (rows.size() + layers.size() > 64) throw ValueError("Adding these layers would exceed the 64-layer limit. Open a new project first.");
    Json used = Json::array();
    for (size_t i = 0; i < layers.size(); ++i) {
        rows.push_back(new_layer(ids.at(i), word(layers.at(i), "name"), word(layers.at(i), "color"), true, Json::object()));
        used.push_back(ids.at(i));
    }
    for (const Json &object : plan.at("objects")) {
        Json made = object;
        for (size_t i = 0; i < layers.size(); ++i)
            if (layers.at(i).at("key") == object.at("sourceLayer")) made["designLayerId"] = ids.at(i);
        made.erase("sourceLayer");
        objects.push_back(std::move(made));
    }
    size_t paths = 0, points = 0;
    for (const Json &object : objects) {
        paths += object.at("paths").size();
        for (const Json &path : object.at("paths")) points += path.size();
    }
    if (objects.size() > 1000 || paths > 3000 || points > 100000)
        throw ValueError("The board has " + number_text(number(plan, "paths")) + " paths and " + number_text(number(plan, "points")) +
                         " points, more than a Studio project holds (3000 paths, 100000 points). Use fewer passes or a larger arc tolerance.");
    check_size(objects, "The board lies outside the range of a Studio project");
    const Json *kept = member(extras, "pcbBoards");
    Json boards = kept && kept->is_array() ? *kept : Json::array();
    boards.push_back(board_record(answer, used));
    if (boards.size() > 8) throw ValueError("A project keeps up to eight board imports");
    extras["designLayers"] = std::move(rows);
    extras["pcbBoards"] = std::move(boards);
}

}  // namespace files
}  // namespace desktop
}  // namespace kerfkite
