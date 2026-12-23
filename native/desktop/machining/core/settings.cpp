#include "settings.hpp"

#include <cmath>

#include "kerfkite/errors.hpp"
#include "tabs.hpp"
#include "values.hpp"

namespace kerfkite {
namespace desktop {
namespace machining {

const std::vector<Field> FIELDS = {
    {"stock_thickness", false},
    {"operation", true},
    {"tool_diameter", false},
    {"stepover", false},
    {"kerf", false},
    {"interval", false},
    {"hatch_angle", false},
    {"crosshatch", false},
    {"v_angle", false},
    {"v_resolution", false},
    {"knife_offset", false},
    {"knife_lead", false},
    {"dwell_units", true},
    {"protocol", true},
    {"width", false},
    {"height", false},
    {"mode", true},
    {"feed", false},
    {"power", false},
    {"depth", false},
    {"step", false},
    {"safe", false},
    {"plunge", false},
    {"passes", false},
    {"lead_in", false},
    {"lead_out", false},
    {"start_power", false},
    {"end_power", false},
    {"ramp_in", false},
    {"ramp_out", false},
    {"lead_shape", true},
    {"laser_pattern", true},
    {"laser_dash", false},
    {"laser_gap", false},
    {"laser_bridge_count", false},
    {"drill_peck", false},
    {"drill_point_angle", false},
    {"router_entry", true},
    {"entry_angle", false},
    {"entry_radius", false},
    {"pen_lift", true},
    {"pen_dwell", false},
    {"pen_up_power", false},
    {"pen_nib", false},
    {"pen_nib_angle", false},
    {"pen_tip", false},
};

namespace {

[[noreturn]] void refuse(const char *what) { throw ValueError(what); }

double value(const Json &settings, const char *name) { return number_from(member(settings, name)); }

// Settings of the object's own over what it has.
void give(Json &object, const Json &more) {
    const Json *own = member(object, "operationSettings");
    Json next = own && own->is_object() ? *own : Json::object();
    for (const auto &item : more.items()) next[item.key()] = item.value();
    object["operationSettings"] = std::move(next);
}

const Json *own(const Json &object, const char *name) {
    const Json *settings = member(object, "operationSettings");
    return settings ? member(*settings, name) : nullptr;
}

bool contour_operation(const Json &settings) {
    const std::string operation = words(settings, "operation");
    return words(settings, "mode") == "router" && (operation == "line" || operation == "inside" || operation == "outside");
}

}  // namespace

Json captured(const Json &settings) {
    Json out = Json::object();
    for (const Field &field : FIELDS) {
        const Json *found = member(settings, field.name);
        if (field.text)
            out[field.name] = found && found->is_string() ? *found : Json("");
        else if (found && found->is_number())
            out[field.name] = *found;
        else {
            const double number = found ? number_from(found) : 0;
            out[field.name] = std::isfinite(number) ? number : 0;
        }
    }
    return out;
}

void assign_operation(Json &object, const Json &settings) { give(object, captured(settings)); }

void clear_operation(Json &object) {
    const Json *tabs = own(object, "tabs");
    if (tabs && !tabs->is_null() && *tabs != Json(false))
        refuse("Remove holding tabs explicitly with Remove tabs from selected object before clearing assigned operation settings.");
    object.erase("operationSettings");
}

Json tab_configuration(const Json &draft, double depth) {
    const double width = value(draft, "width"), height = value(draft, "height"), thickness = value(draft, "thickness");
    if (!std::isfinite(thickness) || !std::isfinite(depth) || !(width >= 0.01 && width <= 100) || !(height >= 0.01) || height >= thickness || thickness > 50 ||
        depth < thickness)
        refuse("Enter positive tab width and height; height must be below stock thickness, and cut depth must reach the stock bottom (maximum 50 mm).");
    Json out = Json::object();
    out["width"] = *member(draft, "width");
    out["height"] = *member(draft, "height");
    if (words(draft, "placement") == "positions") {
        out["positions"] = Json(read_positions(words(draft, "positions")));
    } else {
        even_positions(value(draft, "count"));
        out["count"] = static_cast<int>(value(draft, "count"));
    }
    return out;
}

void assign_tabs(Json &object, Json &settings, const Json &draft) {
    if (!contour_operation(settings)) refuse("Holding tabs require router line, inside or outside contours");
    const Json *shape = own(object, "tool_shape");
    if (truthy(member(object, "depths")) || (truthy(shape) && !is_text(shape, "flat")))
        refuse("Holding tabs cannot combine with relief/depth paths or non-flat tools");
    for (const Json &path : object.at("paths")) {
        const Json &first = path.at(0), &last = path.at(path.size() - 1);
        if (path.size() < 4 || hypotenuse(first.at(0).get<double>() - last.at(0).get<double>(), first.at(1).get<double>() - last.at(1).get<double>()) > 1e-6)
            refuse("Every contour in the selected object must be closed");
    }
    const Json tabs = tab_configuration(draft, value(settings, "depth"));
    settings["stock_thickness"] = *member(draft, "thickness");
    Json more = captured(settings);
    more["tabs"] = tabs;
    give(object, more);
}

void remove_tabs(Json &object) {
    if (member(object, "operationSettings")) object["operationSettings"].erase("tabs");
}

Json tab_draft(const Json &object, const Json &settings) {
    const Json *tabs = own(object, "tabs");
    if (!truthy(tabs) || !tabs->is_object()) refuse("Choose an object with assigned holding tabs.");
    const Json *thickness = own(object, "stock_thickness"), *positions = member(*tabs, "positions"), *count = member(*tabs, "count");
    Json out = Json::object();
    out["width"] = value(*tabs, "width");
    out["height"] = value(*tabs, "height");
    out["thickness"] = thickness && !thickness->is_null() ? *thickness : *member(settings, "stock_thickness");
    out["placement"] = truthy(positions) ? "positions" : "count";
    if (truthy(positions)) {
        std::vector<double> fractions;
        for (const Json &each : *positions) fractions.push_back(each.get<double>());
        out["positions"] = write_positions(fractions);
    } else if (count) {
        out["count"] = *count;
    }
    return out;
}

Json tab_outline_request(const Json &object, const Json &settings) {
    if (!contour_operation(settings) || truthy(member(object, "depths"))) refuse("Select a closed router line, inside profile or outside profile.");
    Json out = captured(settings);
    out["paths"] = object.at("paths");
    out["depth"] = 0.1;
    out["step"] = 0.1;
    out["passes"] = 1;
    out["tabs"] = false;
    out["router_entry"] = "plunge";
    return out;
}

void assign_tool(Json &object, const Json &settings, double number, const std::string &given, const std::string &shape) {
    if (words(settings, "mode") != "router") refuse("Manual tool changes require router mode");
    const std::string name = trimmed(given);
    if (!(number >= 1 && number <= 999) || number != std::floor(number) || name.empty() || length_of(name) > 80 || has_control(name))
        refuse("Enter tool number 1 to 999 and a name of 1 to 80 characters");
    Json more = captured(settings);
    more["tool_id"] = static_cast<int>(number);
    more["tool_name"] = name;
    more["tool_shape"] = shape;
    give(object, more);
}

Json drilling_pattern(const Json &settings, const Json &pattern) {
    if (words(settings, "mode") != "router") refuse("Choose router mode to drill holes.");
    const double x = value(pattern, "x"), y = value(pattern, "y"), columns = value(pattern, "columns"), rows = value(pattern, "rows"),
                 dx = value(pattern, "dx"), dy = value(pattern, "dy"), diameter = value(settings, "tool_diameter"), radius = diameter / 2;
    if (!std::isfinite(x) || !std::isfinite(y) || !(diameter >= 0.01 && diameter <= 100))
        refuse("Enter a first hole centre and cutter diameter (0.01 to 100 mm).");
    for (const double n : {columns, rows})
        if (!(n >= 1 && n <= 30) || n != std::floor(n)) refuse("Enter 1 to 30 rows and columns.");
    if ((columns > 1 && !(std::isfinite(dx) && dx >= diameter)) || (rows > 1 && !(std::isfinite(dy) && dy >= diameter)))
        refuse("For multiple holes, set the pitch to at least the cutter diameter.");
    const double width = value(settings, "width"), height = value(settings, "height");
    Json paths = Json::array();
    for (int row = 0; row < rows; ++row)
        for (int column = 0; column < columns; ++column) {
            const double cx = x + (column ? column * dx : 0), cy = y + (row ? row * dy : 0);
            Json circle = Json::array();
            for (int i = 0; i < 32; ++i) {
                const double px = cx + radius * std::cos(i * PI / 16), py = cy + radius * std::sin(i * PI / 16);
                if (px < 0 || py < 0 || px > width || py > height) refuse("Shape exceeds the work area; reduce its size or change X/Y");
                circle.push_back(Json::array({Json(px), Json(py)}));
            }
            circle.push_back(Json(circle.at(0)));
            paths.push_back(std::move(circle));
        }
    Json own = Json::object();
    own["mode"] = "router";
    own["operation"] = "drill";
    own["router_entry"] = "plunge";
    own["tool_shape"] = "drill";
    for (const char *name : {"tool_diameter", "depth", "safe", "plunge", "power", "drill_peck", "drill_point_angle"}) {
        if (!std::isfinite(value(settings, name))) refuse("Enter the drill settings before adding holes.");
        own[name] = *member(settings, name);
    }
    Json out = Json::object();
    out["name"] = "Drilling \xc2\xb7 " + number_text(columns) + " \xc3\x97 " + number_text(rows);
    out["paths"] = std::move(paths);
    out["operationSettings"] = std::move(own);
    return out;
}

Json preset_of(const Json &settings) { return captured(settings); }

void take_preset(Json &settings, const Json &preset) {
    static const Json laser = Json::parse(R"({"lead_shape":"straight","laser_pattern":"continuous","laser_dash":3,"laser_gap":1,"laser_bridge_count":4})");
    for (const Field &field : FIELDS) {
        const Json *found = member(preset, field.name);
        if (!found) found = member(laser, field.name);
        if (!found) continue;
        if (field.text ? found->is_string() : found->is_number())
            settings[field.name] = *found;
        else if (!field.text && std::isfinite(number_from(found)))
            settings[field.name] = number_from(found);
    }
}

void take_pen_defaults(Json &settings) {
    static const Json typical = Json::parse(R"({"operation":"line","depth":1,"safe":3,"plunge":600,"feed":2000,"passes":1})");
    for (const auto &item : typical.items()) settings[item.key()] = item.value();
}

Panel panel_of(const Json &settings) {
    const std::string mode = words(settings, "mode"), operation = words(settings, "operation"), entry = words(settings, "router_entry"),
                      pattern = words(settings, "laser_pattern");
    const bool router = mode == "router", laser = mode == "laser", knife = mode == "knife", pen = mode == "pen",
               servo = pen && words(settings, "pen_lift") == "servo";
    Panel out;
    const auto show = [&out](std::initializer_list<const char *> names) { out.fields.insert(names.begin(), names.end()); };
    show({"protocol", "mode", "operation", "width", "height", "stock_thickness", "feed", "power"});
    const std::string protocol = words(settings, "protocol");
    if (protocol == "mach3" || protocol == "uccnc") show({"dwell_units"});
    if (router) {
        show({"tool_diameter", "router_entry"});
        // The 3D relief takes its stepover from here too.
        if (operation == "pocket" || operation == "line") show({"stepover"});
        if (operation == "vcarve") show({"v_angle", "v_resolution"});
        if (operation == "drill") show({"drill_peck", "drill_point_angle"});
        if (entry != "plunge") show({"entry_angle"});
        if (entry == "helix") show({"entry_radius"});
    }
    if (knife) show({"knife_offset", "knife_lead"});
    if ((laser || pen) && operation == "fill") show({"interval", "hatch_angle", "crosshatch"});
    if (laser) {
        if (operation != "line") show({"kerf"});
        show({"passes", "laser_pattern", "lead_shape", "lead_in", "lead_out", "start_power", "end_power", "ramp_in", "ramp_out"});
        if (pattern == "perforate") show({"laser_dash"});
        if (pattern == "bridges") show({"laser_bridge_count"});
        if (pattern != "continuous") show({"laser_gap"});
    } else if (!servo) {
        show({"depth", "safe", "plunge"});
        if (!pen) show({"step"});  // a pen goes to the one height
    }
    if (pen) show({"passes", "pen_lift", "pen_nib", "pen_nib_angle", "pen_tip"});
    if (servo) show({"pen_dwell", "pen_up_power"});

    out.power = laser ? "Laser S value" : servo ? "Pen-down S value" : pen ? "Spindle RPM \xc2\xb7 not used" : "Spindle RPM";
    out.depth = pen ? "Pen pressed below Z zero \xc2\xb7 mm" : "Depth \xc2\xb7 mm";
    out.safe = pen ? "Pen lift \xc2\xb7 mm" : "Clearance Z \xc2\xb7 mm";
    out.passes = pen ? "Times over each line" : "Laser passes";
    out.mode_hint =
        laser ? "Requires laser mode on the controller. S value must match your configured maximum; it is not a percentage."
        : servo
            ? "The pen is lifted from the spindle or laser output and Z is not moved. Check which S values lift and lower the holder before putting a pen in."
        : pen ? "The spindle stays off. Z zero is where the pen touches the paper; the depth is how far the spring is pressed."
              : "Z zero is the stock surface. Paths follow the cutter centre; this is not variable-depth V-carving.";
    if (router && operation == "vcarve") out.mode_hint = "Z zero is the stock surface. The depth follows the width of the artwork, as far as the depth set.";
    if (entry == "helix")
        out.entry_hint =
            "Pocket only. Enter a centreline radius up to half the cutter diameter. Studio checks the spiral and the feed to each contour against pocket "
            "boundaries and "
            "islands.";
    else if (entry != "plunge")
        out.entry_hint = "Use a flat end mill. Ramp over complete laps of each closed contour, then finish one lap at the pass depth.";
    if (pattern == "bridges")
        out.pattern_hint = "Equal beam-off gaps are centred around each closed contour. Check holes and neighbouring paths in the preview.";
    else if (pattern != "continuous")
        out.pattern_hint = "Cut and beam-off lengths repeat from the start of each contour. Leads remain continuous.";
    return out;
}

GuideEntry guide_entry(const Json &settings, const std::string &manual_shape) {
    const std::string mode = words(settings, "mode"), operation = words(settings, "operation");
    GuideEntry out{manual_shape.empty() ? "flat" : manual_shape, ""};
    if (mode == "laser") {
        out.tool = "diode";
        if (operation == "fill") out.operation = "engrave";
    } else if (mode == "knife") {
        out.tool = "knife";
    } else if (operation == "drill" || out.tool == "drill") {
        out.tool = "drill";
        out.operation = value(settings, "drill_peck") > 0 ? "peck" : "drill";
    } else if (operation == "vcarve") {
        out.tool = "v";
        out.operation = "engrave";
    } else if (out.tool == "flat" && operation == "line") {
        out.operation = "engrave";
    } else if (out.tool == "flat" && (operation == "inside" || operation == "outside" || operation == "pocket")) {
        out.operation = operation == "pocket" ? "pocket" : "profile";
    }
    return out;
}

}  // namespace machining
}  // namespace desktop
}  // namespace kerfkite
