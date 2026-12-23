#include "document.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iterator>
#include <cstdlib>
#include <utility>

#include "default_settings.hpp"  // generated from default_settings.json: KERFKITE_EDITOR_DEFAULT_SETTINGS

namespace kerfkite::editor {
namespace {

// design-layers.js: the settings a design layer or an object may carry, in the order assemble() writes them, and
// the machine settings an object's own settings may also change.
const char *const LAYER_SETTINGS[] = {
    "operation", "tool_diameter", "stepover", "kerf", "interval", "hatch_angle", "crosshatch", "v_angle", "v_resolution",
    "v_start_depth", "knife_offset", "pen_lift", "pen_dwell", "pen_up_power", "pen_nib", "pen_nib_angle", "pen_tip",
    "knife_lead", "feed", "power", "depth", "step", "safe", "plunge", "passes", "lead_in", "lead_out", "start_power",
    "end_power", "ramp_in", "ramp_out", "lead_shape", "laser_pattern", "laser_dash", "laser_gap", "laser_bridge_count",
    "drill_peck", "drill_point_angle", "router_entry", "entry_angle", "entry_radius", "tool_id", "tool_name",
    "tool_shape", "tabs"};
const char *const GLOBAL_SETTINGS[] = {"mode", "protocol", "width", "height", "stock_thickness", "dwell_units"};
const char *const DERIVED[] = {"operations", "path_depths", "path_powers", "paths"};
const char *const DOCUMENT_MEMBERS[] = {"format", "settings", "objects", "metadata", "extras"};

[[noreturn]] void refuse(const std::string &message) { throw DocumentError(message); }

const Value &defaults() {
    static const Value value = Value::parse(KERFKITE_EDITOR_DEFAULT_SETTINGS);
    return value;
}

// UTF-16 code units, as JavaScript counts a string's length.
size_t utf16_length(const std::string &s) {
    size_t n = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if ((c & 0xC0) == 0x80) continue;
        n += c >= 0xF0 ? 2 : 1;
    }
    return n;
}

// The first count UTF-16 code units, as String.prototype.slice(0, count) takes them (a pair is not split here:
// a character that would be cut in half is left out).
std::string utf16_slice(const std::string &s, size_t count) {
    size_t units = 0, i = 0;
    while (i < s.size()) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        const size_t length = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        const size_t width = length == 4 ? 2 : 1;
        if (units + width > count) break;
        units += width;
        i += length;
    }
    return s.substr(0, i);
}

// String.prototype.trim for the white space a project name may carry.
std::string js_trim(const std::string &s) {
    static const char *const space[] = {" ", "\t", "\n", "\v", "\f", "\r", "\xC2\xA0", "\xEF\xBB\xBF", "\xE2\x80\xA8",
                                        "\xE2\x80\xA9", "\xE3\x80\x80", "\xE2\x80\xAF", "\xE2\x81\x9F", "\xE1\x9A\x80"};
    size_t start = 0, end = s.size();
    const auto matches = [&](size_t at, bool front, size_t &length) {
        for (const char *w : space) {
            const size_t n = std::char_traits<char>::length(w);
            if (front ? (at + n <= end && s.compare(at, n, w) == 0) : (at >= start + n && s.compare(at - n, n, w) == 0)) {
                length = n;
                return true;
            }
        }
        // U+2000 to U+200A
        if (front ? (at + 3 <= end && s.compare(at, 2, "\xE2\x80") == 0 && static_cast<unsigned char>(s[at + 2]) <= 0x8A)
                  : (at >= start + 3 && s.compare(at - 3, 2, "\xE2\x80") == 0 && static_cast<unsigned char>(s[at - 1]) <= 0x8A)) {
            length = 3;
            return true;
        }
        return false;
    };
    size_t n = 0;
    while (start < end && matches(start, true, n)) start += n;
    while (end > start && matches(end, false, n)) end -= n;
    return s.substr(start, end - start);
}

// JavaScript's truthiness of a value read from JSON; absent is undefined.
bool truthy(const Value *v) {
    if (!v) return false;
    switch (v->type()) {
        case Value::Type::null: return false;
        case Value::Type::boolean: return v->as_bool();
        case Value::Type::number: return v->as_number() != 0 && !std::isnan(v->as_number());
        case Value::Type::string: return !v->as_string().empty();
        default: return true;
    }
}

bool is_false(const Value *v) { return v && v->is_bool() && !v->as_bool(); }

// The HTML rule for a valid floating-point number, which an <input type=number> keeps and otherwise empties.
bool html_number(const std::string &s) {
    size_t i = 0;
    if (i < s.size() && s[i] == '-') ++i;
    size_t digits = 0;
    while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) ++i, ++digits;
    if (i < s.size() && s[i] == '.') {
        ++i;
        size_t fraction = 0;
        while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) ++i, ++fraction;
        if (!fraction) return false;
        digits += fraction;
    }
    if (!digits) return false;
    if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
        ++i;
        if (i < s.size() && (s[i] == '-' || s[i] == '+')) ++i;
        size_t exponent = 0;
        while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) ++i, ++exponent;
        if (!exponent) return false;
    }
    return i == s.size();
}

// ToNumber, for a value used in arithmetic (an object's own laser power may be anything a file holds).
double to_number(const Value *v) {
    if (!v) return std::nan("");
    switch (v->type()) {
        case Value::Type::null: return 0;
        case Value::Type::boolean: return v->as_bool() ? 1 : 0;
        case Value::Type::number: return v->as_number();
        case Value::Type::string: {
            const std::string t = js_trim(v->as_string());
            if (t.empty()) return 0;
            if (t == "Infinity" || t == "+Infinity") return HUGE_VAL;
            if (t == "-Infinity") return -HUGE_VAL;
            if (!html_number(t)) return std::nan("");
            // A valid HTML number is JSON once a bare leading point has its zero.
            if (t[0] == '.') return Value::parse("0" + t).as_number();
            if (t[0] == '-' && t[1] == '.') return Value::parse("-0" + t.substr(1)).as_number();
            return Value::parse(t).as_number();
        }
        default: return std::nan("");
    }
}

// String(value), as a text field of the form shows a value put in it.
std::string to_text(const Value &v) {
    switch (v.type()) {
        case Value::Type::string: return v.as_string();
        case Value::Type::number: return js_number(v.as_number());
        case Value::Type::boolean: return v.as_bool() ? "true" : "false";
        case Value::Type::null: return "null";
        default: return "";
    }
}

// The members of own whose names are in the list, in the list's order.
template <size_t N>
Value::Object pick(const Value &own, const char *const (&names)[N]) {
    Value::Object out;
    if (!own.is_object()) return out;
    for (const char *name : names)
        if (const Value *v = own.find(name)) out.emplace_back(name, *v);
    return out;
}

// {...target, ...members}: a member already there keeps its place and takes the new value.
void spread(Value &target, const Value::Object &members) {
    for (const auto &[name, value] : members) target.set(name, value);
}

bool layer_id(const std::string &id) {
    if (id.empty() || id.size() > 80) return false;
    return std::all_of(id.begin(), id.end(), [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-';
    });
}

bool layer_color(const std::string &c) {
    return c.size() == 7 && c[0] == '#' &&
           std::all_of(c.begin() + 1, c.end(), [](char x) { return std::isxdigit(static_cast<unsigned char>(x)); });
}

// The opening checks on objects (studio/static/app.js loadFile).
void check_objects(const Value &objects) {
    if (!objects.is_array()) refuse("Invalid project file");
    size_t paths = 0, points = 0;
    for (const Value &o : objects.as_array()) {
        const Value *ps = o.find("paths"), *name = o.find("name");
        if (!o.is_object() || !ps || !ps->is_array() || !name || !name->is_string()) refuse("Invalid project file");
    }
    for (const Value &o : objects.as_array()) {
        for (const Value &path : o.find("paths")->as_array()) {
            ++paths;
            if (!path.is_array() || path.as_array().size() < 2) refuse("Invalid project geometry");
            for (const Value &point : path.as_array()) {
                ++points;
                if (!point.is_array() || point.as_array().size() != 2) refuse("Invalid project geometry");
                for (const Value &n : point.as_array())
                    if (!n.is_number() || !std::isfinite(n.as_number()) || std::fabs(n.as_number()) > 2000)
                        refuse("Invalid project geometry");
            }
        }
    }
    if (paths > 3000 || points > 100000) refuse("Invalid project geometry");
    struct Range {
        const char *key;
        double lo, hi;
    };
    for (const Value &o : objects.as_array()) {
        const auto &ps = o.find("paths")->as_array();
        for (const Range &r : {Range{"depths", -50, 0}, Range{"powers", 0, 1}}) {
            const Value *values = o.find(r.key);
            if (!values) continue;
            const std::string message = std::string("Invalid vertex ") + r.key;
            if (!values->is_array() || values->as_array().size() != ps.size()) refuse(message);
            for (size_t i = 0; i < ps.size(); ++i) {
                const Value &row = values->as_array()[i];
                if (!row.is_array() || row.as_array().size() != ps[i].as_array().size()) refuse(message);
                for (const Value &v : row.as_array())
                    if (!v.is_number() || !std::isfinite(v.as_number()) || v.as_number() < r.lo || v.as_number() > r.hi)
                        refuse(message);
            }
        }
    }
}

// design-layers.js catalog(): the layers checked, each name trimmed and settings kept to the layer settings.
Value catalog_of(const Value &extras) {
    const Value *value = extras.find("designLayers");
    if (!value) {
        return Value(Value::Array{Value(Value::Object{{"id", "default"},
                                                      {"name", "Default"},
                                                      {"color", "#176a9a"},
                                                      {"visible", true},
                                                      {"output", true},
                                                      {"settings", Value(Value::Object{})}})});
    }
    if (!value->is_array() || value->as_array().empty() || value->as_array().size() > 64)
        refuse("Use 1\xE2\x80\x93" "64 design layers.");
    std::vector<std::string> ids;
    Value::Array rows;
    for (const Value &row : value->as_array()) {
        const Value *id = row.find("id");
        if (!row.is_object() || !id || !id->is_string() || !layer_id(id->as_string()) ||
            std::find(ids.begin(), ids.end(), id->as_string()) != ids.end())
            refuse("Invalid or duplicate layer ID.");
        ids.push_back(id->as_string());
        const Value *name = row.find("name");
        if (!name || !name->is_string() || js_trim(name->as_string()).empty() || utf16_length(name->as_string()) > 80)
            refuse("Layer name must contain 1\xE2\x80\x93" "80 characters.");
        const Value *color = row.find("color");
        if (!color || !color->is_string() || !layer_color(color->as_string())) refuse("Choose a valid layer colour.");
        const Value *visible = row.find("visible"), *output = row.find("output"), *settings = row.find("settings");
        if (!visible || !visible->is_bool() || !output || !output->is_bool() || !settings || !settings->is_object())
            refuse("Invalid layer settings.");
        Value clean = row;
        clean.set("name", js_trim(name->as_string()));
        clean.set("settings", Value(pick(*settings, LAYER_SETTINGS)));
        rows.push_back(std::move(clean));
    }
    if (std::find(ids.begin(), ids.end(), "default") == ids.end()) refuse("The Default layer is required.");
    return Value(std::move(rows));
}

const Value &layer_for(const Value &object, const Value &rows) {
    const Value *id = object.find("designLayerId");
    for (const Value &row : rows.as_array())
        if (id && *row.find("id") == *id) return row;
    for (const Value &row : rows.as_array())
        if (row.find("id")->as_string() == "default") return row;
    refuse("The Default layer is required.");
}

std::string stem(std::string_view file_name) {
    std::string name(file_name);
    const size_t slash = name.find_last_of("/\\");
    if (slash != std::string::npos) name = name.substr(slash + 1);
    static const std::string suffix = ".cncstudio.json";
    if (name.size() >= suffix.size()) {
        std::string tail = name.substr(name.size() - suffix.size());
        std::transform(tail.begin(), tail.end(), tail.begin(), [](unsigned char c) { return std::tolower(c); });
        if (tail == suffix) name.resize(name.size() - suffix.size());
    }
    return name;
}

}  // namespace

Document Document::blank() {
    Document d;
    d.settings_ = defaults();
    d.objects_ = Value(Value::Array{});
    d.metadata_ = Value(Value::Object{{"name", "Untitled project"}});
    d.extras_ = Value(Value::Object{});
    d.name_ = "Untitled project";
    d.root_ = d.derived_root();
    d.text_ = d.root_.dump();
    return d;
}

Document Document::open(std::string_view text, std::string_view file_name) {
    if (text.size() > MAX_BYTES) refuse("File exceeds 4 MB");
    Value root;
    try {
        root = Value::parse(text);
    } catch (const Value::ParseError &e) {
        refuse(std::string("This file is not valid JSON: ") + e.what());
    }
    const Value *format = root.find("format"), *objects = root.find("objects"), *settings = root.find("settings");
    if (!root.is_object() || !format || !format->is_string() || format->as_string() != FORMAT || !objects ||
        !objects->is_array())
        refuse("Invalid project file");
    check_objects(*objects);
    if (!settings || !settings->is_object()) refuse("Invalid project file");
    const Value *metadata = root.find("metadata"), *extras = root.find("extras");
    if (metadata && !metadata->is_object()) refuse("Invalid project metadata");
    if (extras && !extras->is_object()) refuse("Invalid project extras");

    Document d;
    d.root_ = root;
    d.text_ = std::string(text);
    d.settings_ = *settings;
    d.objects_ = *objects;
    d.extras_ = extras ? *extras : Value(Value::Object{});
    catalog_of(d.extras_);

    // projects.js: the metadata as kept after opening.
    Value m = metadata ? *metadata : Value(Value::Object{});
    const Value *name = m.find("name");
    m.set("name", name && name->is_string() ? utf16_slice(name->as_string(), 100) : stem(file_name));
    if (const Value *id = m.find("id"); id && id->is_string() && id->as_string() != "@draft")
        m.set("id", utf16_slice(id->as_string(), 100));
    if (const Value *id = m.find("id"); !id || !id->is_string() || id->as_string() == "@draft") m.erase("id");
    d.name_ = m.find("name")->as_string();
    d.metadata_ = std::move(m);
    return d;
}

Value Document::base_settings() const {
    // app.js loadFile() puts each saved field into the form, or leaves the form's value; editorSettings() reads
    // the fields back, text fields as text and the rest as numbers.
    Value base = defaults();
    for (auto &[name, value] : base.as_object()) {
        const Value *saved = settings_.find(name);
        if (!saved) continue;
        if (value.is_string()) {
            value = Value(to_text(*saved));
        } else if (saved->is_number()) {
            value = *saved;
        } else {
            const std::string text = saved->is_string() ? saved->as_string() : std::string();
            value = Value(html_number(text) ? to_number(saved) : 0.0);
        }
    }
    return base;
}

Value Document::layer_catalog() const { return catalog_of(extras_); }

Value Document::machining_project() const {
    const Value base = base_settings();
    const Value *order = extras_.find("laserOrder");
    const Value *enabled = order && order->is_object() ? order->find("enabled") : nullptr;
    const Value *mode = base.find("mode");
    if (truthy(enabled) && mode && mode->is_string() && mode->as_string() == "laser") {
        if (!changed_) return settings_;
        refuse("Laser cut-order planning is on for this project, and the native editor does not plan cut order yet. "
               "Turn it off under Layers & cutting order in the web editor, or machine the project from there.");
    }
    // design-layers.js assemble(base, objects, layers)
    Value p = base;
    for (const char *name : DERIVED) p.erase(name);
    const Value rows = layer_catalog();
    Value::Array operations;
    for (const Value &row : rows.as_array()) {
        if (!row.find("output")->as_bool()) continue;
        for (const Value &o : objects_.as_array()) {
            if (is_false(o.find("output")) || layer_for(o, rows).find("id")->as_string() != row.find("id")->as_string())
                continue;
            const Value *own_settings = o.find("operationSettings");
            const Value own = truthy(own_settings) ? *own_settings : Value(Value::Object{});
            Value op = p;
            spread(op, row.find("settings")->as_object());
            spread(op, pick(own, LAYER_SETTINGS));
            spread(op, pick(own, GLOBAL_SETTINGS));
            op.set("paths", *o.find("paths"));
            const Value *op_mode = op.find("mode");
            const std::string m = op_mode && op_mode->is_string() ? op_mode->as_string() : "";
            if (m == "router" && truthy(o.find("depths"))) op.set("path_depths", *o.find("depths"));
            if (m == "laser" && truthy(o.find("powers"))) {
                const double power = to_number(op.find("power"));
                Value::Array scaled;
                for (const Value &path : o.find("powers")->as_array()) {
                    Value::Array row_values;
                    for (const Value &v : path.as_array()) row_values.emplace_back(v.as_number() * power);
                    scaled.emplace_back(std::move(row_values));
                }
                op.set("path_powers", Value(std::move(scaled)));
            }
            operations.push_back(std::move(op));
        }
    }
    Value::Array paths;
    for (const Value &op : operations)
        for (const Value &path : op.find("paths")->as_array()) paths.push_back(path);
    p.set("paths", Value(std::move(paths)));
    p.set("operations", Value(std::move(operations)));
    return p;
}

Value Document::derived_root() const {
    Value metadata = metadata_;
    const std::string name = utf16_slice(js_trim(name_), 100);
    metadata.set("name", name.empty() ? std::string("Untitled project") : name);
    Value root(Value::Object{{"format", FORMAT},
                             {"settings", machining_project()},
                             {"objects", objects_},
                             {"metadata", std::move(metadata)},
                             {"extras", extras_}});
    // Members the web editor would drop are kept, after its own.
    if (root_.is_object())
        for (const auto &[member, value] : root_.as_object())
            if (std::none_of(std::begin(DOCUMENT_MEMBERS), std::end(DOCUMENT_MEMBERS),
                             [&](const char *known) { return member == known; }))
                root.set(member, value);
    return root;
}

std::string Document::save_text() const { return changed_ ? derived_root().dump() : text_; }
std::string Document::derived_text() const { return derived_root().dump(); }

void Document::mark_saved() {
    root_ = derived_root();
    text_ = root_.dump();
    settings_ = *root_.find("settings");
    changed_ = false;
}

std::string Document::name() const { return name_; }

void Document::set_name(std::string_view name) {
    if (std::string(name) == name_) return;
    name_ = std::string(name);
    changed_ = true;
}

size_t Document::object_count() const { return objects_.as_array().size(); }
const Value &Document::object(size_t index) const { return objects_.as_array().at(index); }
std::string Document::object_name(size_t index) const { return object(index).find("name")->as_string(); }

std::vector<Path> Document::object_paths(size_t index) const {
    std::vector<Path> out;
    for (const Value &path : object(index).find("paths")->as_array()) {
        Path p;
        for (const Value &point : path.as_array()) p.push_back({point.as_array()[0].as_number(), point.as_array()[1].as_number()});
        out.push_back(std::move(p));
    }
    return out;
}

bool Document::object_output(size_t index) const { return !is_false(object(index).find("output")); }

std::vector<Layer> Document::layers() const {
    std::vector<Layer> out;
    const Value rows = layer_catalog();
    for (const Value &row : rows.as_array())
        out.push_back({row.find("id")->as_string(), row.find("name")->as_string(), row.find("color")->as_string(),
                       row.find("visible")->as_bool(), row.find("output")->as_bool()});
    return out;
}

size_t Document::layer_of(size_t index) const {
    const Value rows = layer_catalog();
    const std::string id = layer_for(object(index), rows).find("id")->as_string();
    for (size_t i = 0; i < rows.as_array().size(); ++i)
        if (rows.as_array()[i].find("id")->as_string() == id) return i;
    return 0;
}

std::array<double, 2> Document::work_area() const {
    const Value base = base_settings();
    return {base.find("width")->as_number(), base.find("height")->as_number()};
}

std::string Document::mode() const { return base_settings().find("mode")->as_string(); }

void Document::check() const {
    check_objects(objects_);
    catalog_of(extras_);
}

void Document::commit(Value objects, Value extras) {
    std::swap(objects, objects_);
    std::swap(extras, extras_);
    try {
        check();
    } catch (...) {
        std::swap(objects, objects_);
        std::swap(extras, extras_);
        throw;
    }
    changed_ = true;
}

void Document::rename_object(size_t index, std::string_view name) {
    Value objects = objects_;
    objects.as_array().at(index).set("name", std::string(name));
    commit(std::move(objects), extras_);
}

void Document::delete_object(size_t index) {
    Value objects = objects_;
    auto &items = objects.as_array();
    if (index >= items.size()) refuse("No such object");
    items.erase(items.begin() + static_cast<std::ptrdiff_t>(index));
    commit(std::move(objects), extras_);
}

void Document::move_object(size_t index, double dx, double dy) {
    if (!std::isfinite(dx) || !std::isfinite(dy)) refuse("Enter a finite distance");
    Value objects = objects_;
    for (Value &path : objects.as_array().at(index).find("paths")->as_array())
        for (Value &point : path.as_array()) {
            auto &xy = point.as_array();
            xy[0] = Value(xy[0].as_number() + dx);
            xy[1] = Value(xy[1].as_number() + dy);
        }
    try {
        commit(std::move(objects), extras_);
    } catch (const DocumentError &) {
        refuse("That move would take the object beyond 2000 mm from the origin");
    }
}

void Document::set_layer_visible(std::string_view id, bool visible) {
    Value rows = layer_catalog();
    bool found = false;
    for (Value &row : rows.as_array())
        if (row.find("id")->as_string() == id) row.set("visible", visible), found = true;
    if (!found) refuse("Layer not found");
    Value extras = extras_;
    extras.set("designLayers", std::move(rows));
    commit(objects_, std::move(extras));
}

void Document::set_layer_output(std::string_view id, bool output) {
    Value rows = layer_catalog();
    bool found = false;
    for (Value &row : rows.as_array())
        if (row.find("id")->as_string() == id) row.set("output", output), found = true;
    if (!found) refuse("Layer not found");
    Value extras = extras_;
    extras.set("designLayers", std::move(rows));
    commit(objects_, std::move(extras));
}

}  // namespace kerfkite::editor
