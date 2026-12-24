#include "document.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

#include "drawing/core/geometry.hpp"
#include "drawing/core/layers.hpp"
#include "drawing/core/layout.hpp"
#include "drawing/core/shapes.hpp"
#include "kerfkite/errors.hpp"
#include "machining/core/laser_order.hpp"

namespace kerfkite {
namespace desktop {

namespace {

const char *kFormat = "pi-cnc-studio/1";
constexpr size_t kUndo = 100;
constexpr size_t kUndoPoints = 2000000;  // of all the steps together: a large drawing keeps fewer of them

const std::vector<const char *> kShared = {"operation", "tool_diameter", "stepover", "kerf", "interval", "hatch_angle", "crosshatch", "v_angle", "v_resolution",
                         "v_start_depth", "knife_offset", "pen_lift", "pen_dwell", "pen_up_power", "pen_nib", "pen_nib_angle", "pen_tip", "knife_lead",
                         "feed", "power", "depth", "step", "safe", "plunge", "passes", "lead_in", "lead_out", "start_power", "end_power", "ramp_in",
                         "ramp_out", "lead_shape", "laser_pattern", "laser_dash", "laser_gap", "laser_bridge_count", "drill_peck", "drill_point_angle",
                         "router_entry", "entry_angle", "entry_radius", "tool_id", "tool_name", "tool_shape", "tabs"};
const char *kGlobal[] = {"mode", "protocol", "width", "height", "stock_thickness", "dwell_units"};
const char *kJob[] = {"paths", "operations", "path_depths", "path_powers"};

Json defaults() {
    // The web editor's fields and their first values (studio/static/index.html).
    return Json::parse(R"({"stock_thickness":10,"operation":"line","tool_diameter":3.175,"stepover":1,"kerf":0.1,"interval":0.2,
        "hatch_angle":0,"crosshatch":0,"v_angle":60,"v_resolution":0.5,"knife_offset":0.25,"knife_lead":1,"dwell_units":"",
        "protocol":"grbl","width":750,"height":400,"mode":"router","feed":600,"power":1000,"depth":1,"step":0.5,"safe":5,
        "plunge":100,"passes":1,"lead_in":0,"lead_out":0,"start_power":100,"end_power":100,"ramp_in":0,"ramp_out":0,
        "lead_shape":"straight","laser_pattern":"continuous","laser_dash":3,"laser_gap":1,"laser_bridge_count":4,"drill_peck":0,
        "drill_point_angle":118,"router_entry":"plunge","entry_angle":3,"entry_radius":1,"pen_lift":"z","pen_dwell":0.2,
        "pen_up_power":0,"pen_nib":0,"pen_nib_angle":45,"pen_tip":0.4})");
}

bool is(const Json *value, bool wanted) { return value && value->is_boolean() && value->get<bool>() == wanted; }

double rounded(double value) {
    const double out = std::round(value * 1e4) / 1e4;
    return out == 0 ? 0 : out;  // not -0
}

Json point(double x, double y) { return Json::array({Json(rounded(x)), Json(rounded(y))}); }

[[noreturn]] void refuse(const char *what) { throw ValueError(what); }

void check_objects(const Json &objects) {
    if (!objects.is_array() || objects.size() > 1000) refuse("This project's list of objects cannot be read.");
    size_t paths = 0, points = 0;
    for (const Json &object : objects) {
        const Json *name = member(object, "name"), *list = member(object, "paths");
        if (!name || !name->is_string() || !list || !list->is_array()) refuse("An object of this project has no name or no outline.");
        paths += list->size();
        for (const Json &path : *list) {
            if (!path.is_array() || path.size() < 2) refuse("An outline of this project has fewer than two points.");
            points += path.size();
            for (const Json &p : path) {
                if (!p.is_array() || p.size() != 2) refuse("An outline of this project holds something that is no point.");
                for (const Json &v : p)
                    if (!v.is_number() || !std::isfinite(v.get<double>()) || std::fabs(v.get<double>()) > 2000)
                        refuse("A point of this project is outside the 2000 mm Studio works with.");
            }
        }
        const struct {
            const char *key;
            double low, high;
        } per_point[] = {{"depths", -50, 0}, {"powers", 0, 1}};
        for (const auto &kind : per_point) {
            const Json *values = member(object, kind.key);
            if (!values) continue;
            bool sound = values->is_array() && values->size() == list->size();
            for (size_t i = 0; sound && i < values->size(); ++i) {
                const Json &row = values->at(i);
                sound = row.is_array() && row.size() == list->at(i).size();
                for (size_t k = 0; sound && k < row.size(); ++k)
                    sound = row.at(k).is_number() && row.at(k).get<double>() >= kind.low && row.at(k).get<double>() <= kind.high;
            }
            if (!sound) refuse("The depths or powers of an object do not match its outline.");
        }
    }
    if (paths > 3000 || points > 100000) refuse("This project is larger than Studio opens: 3000 outlines and 100000 points.");
}

// Numbers written as text, by a script perhaps, are read as the web editor's fields read them. What is no number at all is
// said now: it would stop every later look at the job, and the project could no more be saved.
void read_numbers(Json &settings) {
    static const Json known = defaults();
    for (const auto &item : known.items()) {
        Json *given = settings.is_object() && settings.contains(item.key()) ? &settings[item.key()] : nullptr;
        // Emptied in the web editor, which asks for it: no number, and not 0, which is a setting of its own.
        if (given && item.value().is_number() && given->is_string() && given->get_ref<const std::string &>().find_first_not_of(" \t\r\n") == std::string::npos) *given = Json();
        if (!given || given->is_null() || !item.value().is_number() || (given->is_number() && std::isfinite(given->get<double>()))) continue;
        const double value = given->is_boolean() && item.key() != "crosshatch" ? std::nan("") : as_number(*given);
        if (!std::isfinite(value)) throw ValueError("This project's setting \"" + item.key() + "\" is not a number.");
        settings[item.key()] = number_json(value);
    }
}

double distance_to(const Json &a, const Json &b, double x, double y) {
    const double ax = a.at(0).get<double>(), ay = a.at(1).get<double>(), dx = b.at(0).get<double>() - ax, dy = b.at(1).get<double>() - ay;
    const double length = dx * dx + dy * dy, t = length > 0 ? std::max(0.0, std::min(1.0, ((x - ax) * dx + (y - ay) * dy) / length)) : 0;
    return std::hypot(x - ax - t * dx, y - ay - t * dy);
}

void set_member(Json &object, const std::string &name, const Json &value) {
    if (value.is_null()) object.erase(name);
    else object[name] = value;
}

}  // namespace

const std::vector<const char *> &layer_settings() { return kShared; }

Document::Document() { clear(); }

void Document::clear() {
    state_ = State{Json::array(), defaults(), Json::object()};
    rest_ = Json::object();
    past_.clear();
    held_ = 0;
    future_.clear();
    ++revision_;
    mark_saved();
    active_layer_ = "default";
}

void Document::load(const std::string &text) {
    if (text.size() > 4000000) refuse("The file is larger than 4 MB.");
    const Json file = Json::parse(text, nullptr, false);
    const Json *format = member(file, "format"), *objects = member(file, "objects"), *settings = member(file, "settings"), *extras = member(file, "extras");
    if (!format || *format != Json(kFormat) || !objects) refuse("This is not a KerfKite project.");
    check_objects(*objects);
    if (settings && !settings->is_object()) refuse("This project's settings cannot be read.");
    if (extras && !extras->is_object()) refuse("This project's settings cannot be read.");
    State next{*objects, defaults(), extras ? *extras : Json::object()};
    if (settings)
        for (const auto &item : settings->items())
            next.settings[item.key()] = item.value();
    read_numbers(next.settings);
    const Json first = defaults();
    for (const auto &item : first.items())
        if (next.settings[item.key()].is_null()) next.settings[item.key()] = item.value();  // none: the first value, as in the web editor
    for (Json &object : next.objects)
        if (member(object, "operationSettings")) read_numbers(object["operationSettings"]);
    if (const Json *rows = member(next.extras, "designLayers"); rows && rows->is_array())
        for (Json &row : next.extras["designLayers"])
            if (member(row, "settings")) read_numbers(row["settings"]);
    for (const char *key : kJob) next.settings.erase(key);  // made from the drawing each time
    std::swap(state_, next);
    try {
        layers();
    } catch (...) {
        std::swap(state_, next);
        throw;
    }
    rest_ = file;
    past_.clear();
    held_ = 0;
    future_.clear();
    ++revision_;
    mark_saved();
    active_layer_ = "default";
}

Json Document::content() const {
    Json file = rest_;
    file["format"] = kFormat;
    file["settings"] = project();
    try {
        machining::plan_request(*this, file["settings"]);  // the job as it is cut, as in the web editor's file
    } catch (const std::exception &) {                     // said when it is previewed
    }
    file["objects"] = state_.objects;
    file["extras"] = state_.extras;
    if (!file.contains("metadata")) file["metadata"] = Json::object();
    return file;
}

Document Document::copy() const {
    Document out;
    out.state_ = state_;
    out.rest_ = rest_;
    return out;
}

std::string Document::name() const {
    const Json *metadata = member(rest_, "metadata"), *name = metadata ? member(*metadata, "name") : nullptr;
    return name && name->is_string() ? name->get<std::string>() : std::string();
}

Json Document::setting(const std::string &name) const {
    const Json *found = member(state_.settings, name.c_str());
    return found ? *found : Json();
}

double Document::number(const std::string &name) const {
    const Json value = setting(name);
    return value.is_number() ? value.get<double>() : 0;
}

size_t Document::weight(const State &state) {
    size_t points = 100;
    for (const Json &object : state.objects)
        for (const Json &path : object.at("paths")) points += path.size();
    return points;
}

void Document::changing(State before) {
    held_ += weight(before);
    past_.push_back(std::move(before));
    while (past_.size() > 1 && (past_.size() > kUndo || held_ > kUndoPoints)) {
        held_ -= weight(past_.front());
        past_.erase(past_.begin());
    }
    future_.clear();
    ++revision_;
}

bool Document::edit(const std::function<void(Parts &)> &change) {
    State next = state_;
    Parts parts{next.objects, next.settings, next.extras};
    change(parts);
    check_objects(next.objects);
    if (!next.settings.is_object() || !next.extras.is_object()) refuse("This project's settings cannot be read.");
    if (next.objects == state_.objects && next.settings == state_.settings && next.extras == state_.extras) return false;
    std::swap(state_, next);
    try {
        layers();
    } catch (...) {
        std::swap(state_, next);
        throw;
    }
    changing(std::move(next));
    return true;
}

Json Document::extra(const std::string &name) const {
    const Json *found = member(state_.extras, name.c_str());
    return found ? *found : Json();
}

void Document::set_extra(const std::string &name, Json value) {
    edit([&](Parts &parts) { set_member(parts.extras, name, value); });
}

void Document::keep_extra(const std::string &name, Json value) {
    if (extra(name) == value) return;
    set_member(state_.extras, name, value);
    for (std::vector<State> *steps : {&past_, &future_})
        for (State &step : *steps) set_member(step.extras, name, value);
    ++notes_;
}

Json Document::metadata() const {
    const Json *found = member(rest_, "metadata");
    return found && found->is_object() ? *found : Json::object();
}

void Document::set_metadata(Json value) {
    if (!value.is_object()) refuse("This project's name and notes cannot be read.");
    if (value == metadata()) return;
    rest_["metadata"] = std::move(value);
    ++notes_;
}

void Document::set(const std::string &name, Json value) {
    if (setting(name) == value) return;
    changing();
    state_.settings[name] = std::move(value);
}

void Document::undo() {
    if (past_.empty()) return;
    held_ -= weight(past_.back());
    future_.push_back(state_);
    state_ = std::move(past_.back());
    past_.pop_back();
    ++revision_;
}

void Document::redo() {
    if (future_.empty()) return;
    held_ += weight(state_);
    past_.push_back(state_);
    state_ = std::move(future_.back());
    future_.pop_back();
    ++revision_;
}

// ---- layers -------------------------------------------------------------------------------------------------

Json Document::layers() const {
    const Json *given = member(state_.extras, "designLayers");
    if (!given) return Json::parse(R"([{"id":"default","name":"Default","color":"#176a9a","visible":true,"output":true,"settings":{}}])");
    if (!given->is_array() || given->empty() || given->size() > 64) refuse("This project's layers cannot be read.");
    std::set<std::string> ids;
    for (const Json &row : *given) {
        const Json *id = member(row, "id"), *color = member(row, "color"), *visible = member(row, "visible"), *output = member(row, "output"),
                   *settings = member(row, "settings");
        if (!id || !id->is_string() || !ids.insert(id->get<std::string>()).second || !color || !color->is_string() || !visible || !visible->is_boolean() ||
            !output || !output->is_boolean() || !settings || !settings->is_object())
            refuse("This project's layers cannot be read.");
    }
    if (!ids.count("default")) refuse("This project's layers cannot be read: the Default layer is missing.");
    return *given;
}

std::string Document::active_layer() const {
    for (const Json &row : layers())
        if (row.at("id") == Json(active_layer_)) return active_layer_;
    return "default";
}

std::string Document::color(size_t index) const {
    const Json rows = layers();
    return layer_of(state_.objects.at(index), rows).at("color").get<std::string>();
}

bool Document::visible(size_t index) const {
    const Json rows = layers();
    return is(member(layer_of(state_.objects.at(index), rows), "visible"), true);
}

bool Document::output(size_t index) const {
    const Json rows = layers();
    const Json &object = state_.objects.at(index);
    return !is(member(object, "output"), false) && is(member(layer_of(object, rows), "output"), true);
}

Json Document::project() const {
    const Json rows = layers();
    const Json &base = state_.settings;
    Json operations = Json::array(), paths = Json::array();
    for (const Json &row : rows) {
        if (is(member(row, "output"), false)) continue;
        for (const Json &object : state_.objects) {
            if (is(member(object, "output"), false) || &layer_of(object, rows) != &row) continue;
            Json operation = base;
            const auto take = [&](const Json *from, const auto &names) {
                if (!from) return;
                for (const char *name : names)
                    if (const Json *value = member(*from, name)) operation[name] = *value;
            };
            const Json *own = member(object, "operationSettings");
            take(member(row, "settings"), kShared);
            take(own, kShared);
            take(own, kGlobal);
            operation["paths"] = object.at("paths");
            const Json *mode = member(operation, "mode"), *depths = member(object, "depths"), *powers = member(object, "powers");
            // Lettering that is not tilted has the one depth everywhere: that of its outline cut as a line. A V-carve, a pocket
            // or a profile of it has the depth on the CAM tab.
            const Json *kind = member(operation, "operation");
            const bool line = !kind || kind->is_null() || *kind == Json("line") || *kind == Json("");
            if (depths && *mode == Json("router") && (line || has_depths_for_its_size(object))) {
                operation["path_depths"] = *depths;
                if (const Json cutter = relief_cutter_of(object); !cutter.is_null()) operation["relief_cutter"] = cutter;  // the core warns of another
            }
            if (powers && *mode == Json("laser")) {
                const double full = as_number(operation, "power");
                Json scaled = Json::array();
                for (const Json &path : *powers) {
                    Json line = Json::array();
                    for (const Json &share : path) line.push_back(share.get<double>() * full);
                    scaled.push_back(std::move(line));
                }
                operation["path_powers"] = std::move(scaled);
            }
            for (const Json &path : object.at("paths")) paths.push_back(path);
            operations.push_back(std::move(operation));
        }
    }
    Json out = base;
    out["paths"] = std::move(paths);
    out["operations"] = std::move(operations);
    return out;
}

// ---- the drawing ---------------------------------------------------------------------------------------------

Box Document::bounds(size_t index) const { return desktop::bounds(state_.objects.at(index).at("paths")); }

int Document::at(double x, double y, double reach) const {
    int best = -1;
    double smallest = std::numeric_limits<double>::infinity();
    const Json rows = layers();
    for (size_t i = 0; i < state_.objects.size(); ++i) {
        if (!is(member(layer_of(state_.objects.at(i), rows), "visible"), true)) continue;
        const Box box = bounds(i);
        if (x < box[0] - reach || x > box[2] + reach || y < box[1] - reach || y > box[3] + reach) continue;
        bool inside = false, near = false;
        for (const Json &path : state_.objects.at(i).at("paths"))
            for (size_t k = 0; k < path.size(); ++k) {
                const Json &a = path.at(k), &b = path.at((k + 1) % path.size());
                if (k + 1 < path.size()) near = near || distance_to(a, b, x, y) <= reach;
                const double ay = a.at(1).get<double>(), by = b.at(1).get<double>();
                if ((ay > y) != (by > y) && x < a.at(0).get<double>() + (y - ay) / (by - ay) * (b.at(0).get<double>() - a.at(0).get<double>()))
                    inside = !inside;
            }
        const double area = (box[2] - box[0]) * (box[3] - box[1]);
        if ((inside || near) && area <= smallest) {
            best = static_cast<int>(i);
            smallest = area;
        }
    }
    return best;
}

size_t Document::add(const char *name, Json path) {
    Json object = Json::object();
    object["name"] = name;
    object["paths"] = Json::array();
    object["paths"].push_back(std::move(path));
    return add_object(std::move(object));
}

size_t Document::add_object(Json object) {
    if (!object.contains("designLayerId")) object["designLayerId"] = active_layer();
    Json next = state_.objects;
    next.push_back(std::move(object));
    check_objects(next);
    changing();
    state_.objects = std::move(next);
    return state_.objects.size() - 1;
}

size_t Document::add_rectangle(double x, double y, double width, double height) {
    if (!(width > 0) || !(height > 0)) refuse("Give a width and a height above zero.");
    Json path = Json::array();
    const double corners[][2] = {{x, y}, {x + width, y}, {x + width, y + height}, {x, y + height}, {x, y}};
    for (const auto &corner : corners) path.push_back(point(corner[0], corner[1]));
    return add("Rectangle", std::move(path));
}

size_t Document::add_ellipse(double x, double y, double width, double height) {
    if (!(width > 0) || !(height > 0)) refuse("Give a width and a height above zero.");
    // Chords within 0.01 mm of the curve: 96 to 720 of them.
    const double radius = std::max(width, height) / 2;
    const int sides = std::max(96, std::min(720, static_cast<int>(std::ceil(3.141592653589793 / std::acos(std::max(0.0, 1 - 0.01 / radius))))));
    Json path = Json::array();
    for (int i = 0; i < sides; ++i) {
        const double angle = 2 * 3.141592653589793 * i / sides;
        path.push_back(point(x + width / 2 + width / 2 * std::cos(angle), y + height / 2 + height / 2 * std::sin(angle)));
    }
    path.push_back(Json(path.at(0)));
    return add("Ellipse", std::move(path));
}

size_t Document::add_polygon(double x, double y, double size, int sides) {
    if (!(size > 0) || sides < 3 || sides > 64) refuse("Give a size above zero and 3 to 64 sides.");
    Json path = Json::array();
    for (int i = 0; i < sides; ++i) {
        const double angle = 3.141592653589793 * (0.5 + 2.0 * i / sides);
        path.push_back(point(x + size / 2 + size / 2 * std::cos(angle), y + size / 2 + size / 2 * std::sin(angle)));
    }
    path.push_back(Json(path.at(0)));
    return add("Polygon", std::move(path));
}

Json &Document::path_object(size_t index) { return state_.objects.at(index); }

void Document::remove(size_t index) {
    state_.objects.at(index);
    changing();
    Json next = Json::array();
    for (size_t i = 0; i < state_.objects.size(); ++i)
        if (i != index) next.push_back(state_.objects.at(i));
    state_.objects = std::move(next);
}

void Document::move(size_t index, double dx, double dy) {
    edit([&](Parts &parts) { shift_objects(parts.objects, {{index, dx, dy}}); });
}

void Document::place(size_t index, const Box &to) {
    const Box from = bounds(index);
    const Affine by = fitting(from, to);
    if (!(by.a > 0) || !(by.d > 0) || !std::isfinite(by.a) || !std::isfinite(by.d)) refuse("Give a width and a height above zero.");
    if (std::fabs(by.a - 1) <= 1e-9 && std::fabs(by.d - 1) <= 1e-9) return move(index, to[0] - from[0], to[1] - from[1]);
    // A gear is drawn from its module: stretched, it would no longer mesh as it says. A relief has its depths for its size.
    if (state_.objects.at(index).contains("gear")) refuse("Change the selected gear module in Properties to resize it.");
    if (state_.objects.at(index).contains("surface")) refuse("Use relief setup for this object.");
    if (has_depths_for_its_size(state_.objects.at(index))) refuse("This object has depths for its size. Make it again at the size you want.");
    edit([&](Parts &parts) { transform(parts.objects.at(index).at("paths"), by); });
}

void Document::set_output(size_t index, bool on) {
    if (!is(member(state_.objects.at(index), "output"), false) == on) return;
    changing();
    if (on) path_object(index).erase("output");
    else path_object(index)["output"] = false;
}

void Document::reorder(size_t index, int by) {
    const long long target = static_cast<long long>(index) + by;
    if (target < 0 || target >= static_cast<long long>(state_.objects.size())) return;
    changing();
    path_object(index).swap(path_object(static_cast<size_t>(target)));
}

}  // namespace desktop
}  // namespace kerfkite
