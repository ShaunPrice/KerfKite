#include "lightburn.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <optional>
#include <utility>
#include <vector>

#include "kerfkite/errors.hpp"
#include "kerfkite/number_text.hpp"
#include "script_text.hpp"
#include "xml.hpp"

namespace kerfkite {
namespace desktop {
namespace files {

namespace {

constexpr double kPi = 3.14159265358979323846;
using Point = std::array<double, 2>;
using Matrix = std::array<double, 6>;
using Path = std::vector<Point>;
using Values = std::vector<std::pair<std::string, Json>>;  // in the order of the source

[[noreturn]] void refuse(const std::string &what) { throw ValueError(what); }

std::string string_text(const Json &value) {  // String(value)
    if (value.is_string()) return value.get<std::string>();
    if (value.is_number()) return number_text(value.get<double>());
    if (value.is_boolean()) return value.get<bool>() ? "true" : "false";
    return value.is_null() ? "null" : "[object Object]";
}

double number(const Json *value, const std::string &label) {
    double out = std::nan("");
    if (value && value->is_number()) out = value->get<double>();
    else if (value && value->is_boolean()) out = value->get<bool>() ? 1 : 0;
    else if (value && value->is_string() && !trimmed(value->get<std::string>()).empty()) out = number_of_text(value->get<std::string>());
    if (!std::isfinite(out)) refuse("Invalid " + label);
    return out;
}

bool yes(const Json *value) {
    const std::string text = value ? lower(string_text(*value)) : std::string();
    return text == "1" || text == "true";
}

const Json *find(const Values &values, const char *name) {
    for (const auto &each : values)
        if (each.first == name) return each.second.is_null() ? nullptr : &each.second;
    return nullptr;
}

bool truthy(const Json *value) {
    return value && !value->is_null() && !(value->is_string() && value->get<std::string>().empty()) && !(value->is_boolean() && !value->get<bool>()) &&
           !(value->is_number() && value->get<double>() == 0);
}

Json text_or_null(const std::string *value) { return value ? Json(*value) : Json(); }

double coordinate(const XmlNode &node, const char *name) {
    const Json value = text_or_null(node.attribute(name));
    return number(&value, name);
}

Point apply(const Matrix &m, const Point &p) { return {m[0] * p[0] + m[2] * p[1] + m[4], m[1] * p[0] + m[3] * p[1] + m[5]}; }

std::vector<std::string> words(const std::string &text) {
    std::vector<std::string> out(1);
    for (const char c : trimmed(text)) {
        if (c != ' ' && (c < '\t' || c > '\r')) out.back() += c;
        else if (!out.back().empty()) out.emplace_back();
    }
    return out;
}

Matrix placed(const Matrix &parent, const XmlNode &node) {
    const auto found = node.named("XForm");
    if (found.empty()) return parent;
    std::vector<double> m;
    for (const std::string &word : words(found.front()->text)) {
        const Json value(word);
        m.push_back(number(&value, "transform"));
    }
    if (m.size() != 6) refuse("Invalid LightBurn transform");
    const Point at = apply(parent, {m[4], m[5]});
    return {parent[0] * m[0] + parent[2] * m[1], parent[1] * m[0] + parent[3] * m[1], parent[0] * m[2] + parent[2] * m[3], parent[1] * m[2] + parent[3] * m[3], at[0], at[1]};
}

Values values_of(const XmlNode &node) {
    Values out;
    for (const XmlNode *child : node.children) {
        const std::string *value = child->attribute("Value");
        if (!value) continue;
        const auto same = std::find_if(out.begin(), out.end(), [&](const auto &each) { return each.first == child->name; });
        if (same != out.end()) same->second = *value;
        else out.emplace_back(child->name, *value);
    }
    return out;
}

Values values_of(const Json &row) {
    Values out;
    if (row.is_object())
        for (const auto &item : row.items()) out.emplace_back(item.key(), item.value());
    return out;
}

// A plain decimal number at `at`, as the packed vertices are written.
bool take_number(const std::string &text, size_t &at, double &value) {
    size_t i = at;
    const auto digits = [&] {
        const size_t from = i;
        while (i < text.size() && text[i] >= '0' && text[i] <= '9') ++i;
        return i > from;
    };
    if (i < text.size() && (text[i] == '+' || text[i] == '-')) ++i;
    const bool whole = digits();
    if (i < text.size() && text[i] == '.') {
        ++i;
        if (!digits() && !whole) return false;
    } else if (!whole) {
        return false;
    }
    if (i < text.size() && (text[i] == 'e' || text[i] == 'E')) {
        const size_t mantissa = i++;
        if (i < text.size() && (text[i] == '+' || text[i] == '-')) ++i;
        if (!digits()) i = mantissa;
    }
    if (!text::parse_double(text.data() + at, text.data() + i, value)) return false;
    at = i;
    return true;
}

struct Vertex {
    Point at{};
    std::optional<double> handle[4];  // c0x, c0y, c1x, c1y
};
const char *const kHandles[] = {"c0x", "c0y", "c1x", "c1y"};

std::vector<Vertex> packed_vertices(const std::string &given) {
    const std::string text = trimmed(given);
    if (!text.empty() && text[0] != 'V') refuse("Invalid vertex list");
    std::vector<Vertex> out;
    for (size_t at = 0; at < text.size();) {
        const size_t end = std::min(text.size(), text.find('V', at + 1));
        const std::string chunk = trimmed(text.substr(at + 1, end - at - 1));
        at = end;
        Vertex one;
        size_t i = 0;
        bool good = take_number(chunk, i, one.at[0]);
        const size_t gap = i;
        while (i < chunk.size() && (chunk[i] == ' ' || (chunk[i] >= '\t' && chunk[i] <= '\r'))) ++i;
        good = good && i > gap && take_number(chunk, i, one.at[1]);
        while (good && i < chunk.size() && chunk[i] == 'c') {
            size_t which = 4;
            for (size_t k = 0; k < 4; ++k)
                if (chunk.compare(i, 3, kHandles[k]) == 0) which = k;
            double value = 0;
            i += 3;
            good = which < 4 && take_number(chunk, i, value);
            if (good) one.handle[which] = value;
        }
        if (good && i < chunk.size() && chunk[i] == 'S') ++i;
        if (!good || i != chunk.size()) refuse("Unsupported packed vertex");
        out.push_back(one);
    }
    return out;
}

class Reader {
public:
    explicit Reader(double power) : power_(power) {
        if (!std::isfinite(power)) refuse("Invalid maximum S value");
        if (power <= 0 || power > 100000) refuse("Set the target controller\xE2\x80\x99s maximum laser S value (1\xE2\x80\x93" "100000)");
    }

    Json read(const std::string &name, const std::string &text) {
        const std::string kind = extension(name);
        if (kind == "lbdev" || kind == "lbprefs") device_file(text);
        else if (kind == "lbset" || kind == "settings") settings(text);
        else document(text);
        if (objects_.empty() && devices_.empty() && presets_.empty()) {
            std::string all;
            for (const std::string &each : warnings_) all += (all.empty() ? "" : ", ") + each;
            refuse("No supported artwork or settings found" + (all.empty() ? "" : " (" + all + ")"));
        }
        Json out = Json::object();
        out["objects"] = std::move(objects_);
        out["layers"] = Json::array();
        for (const auto &row : layers_) out["layers"].push_back(row);
        out["presets"] = std::move(presets_);
        out["devices"] = std::move(devices_);
        out["warnings"] = Json(warnings_);
        out["mode"] = "laser";
        return out;
    }

private:
    void warn(const std::string &what) {
        if (std::find(warnings_.begin(), warnings_.end(), what) == warnings_.end()) warnings_.push_back(what);
    }

    Json cut(const Values &raw, const Json &type) {
        Json out = Json::object();
        const auto map = [&](const char *from, const char *to, double factor) {
            const Json *value = find(raw, from);
            if (value) out[to] = number_json(number(value, from) * factor);
        };
        const bool scan = is_text(&type, "Scan");
        if (is_text(&type, "Cut")) out["operation"] = "line";
        else if (scan) out["operation"] = "fill";
        else warn("Unmapped layer mode: " + first_units(truthy(&type) ? string_text(type) : "unspecified", 50));
        map("speed", "feed", 60);
        map("maxPower", "power", power_ / 100);
        map("numPasses", "passes", 1);
        if (scan) {
            map("interval", "interval", 1);
            map("angle", "hatch_angle", 1);
            if (find(raw, "crossHatch")) out["crosshatch"] = yes(find(raw, "crossHatch")) ? 1 : 0;
        }
        static const char *const known[] = {"type", "index", "name", "speed", "maxPower", "numPasses", "doOutput", "hide", "interval", "angle", "crossHatch"};
        for (const auto &each : raw)
            if (std::none_of(std::begin(known), std::end(known), [&](const char *k) { return each.first == k; })) warn("Unmapped cut setting: " + first_units(each.first, 80));
        return out;
    }

    void preset(const std::string &label, const Values &raw, const Json &type) {
        if (!is_text(&type, "Cut") && !is_text(&type, "Scan")) return warn("Skipped preset mode: " + first_units(type.is_null() ? "null" : string_text(type), 50));
        Json one = Json::object();
        one["name"] = first_units(label.empty() ? "Laser preset" : label, 100);
        one["mode"] = "laser";
        one["settings"] = cut(raw, type);
        presets_.push_back(std::move(one));
    }

    void device_file(const std::string &text) {
        const Json file = Json::parse(text, nullptr, false);
        if (!file.is_object()) refuse("This LightBurn settings file cannot be read.");
        const auto list = [](const Json &from, const char *name) {
            const Json *found = member(from, name);
            if (!truthy(found)) return Json::array();
            if (!found->is_array()) refuse("This LightBurn settings file cannot be read.");
            return *found;
        };
        const auto presets = [&](const Json &cuts) {
            for (const Json &row : cuts) {
                if (!row.is_object()) refuse("This LightBurn settings file cannot be read.");
                const Json *name = member(row, "name"), *type = member(row, "type");
                preset(truthy(name) ? string_text(*name) : std::string(), values_of(row), type ? *type : Json("undefined"));
            }
        };
        for (const Json &row : list(file, "DeviceList")) {
            const double width = number(member(row, "Width"), "bed width"), height = number(member(row, "Height"), "bed height");
            if (width <= 0 || height <= 0 || width > 2000 || height > 2000) {
                warn("Skipped unsupported bed size");
                continue;
            }
            const Json *shown = member(row, "DisplayName"), *name = member(row, "Name");
            device(first_units(truthy(shown) ? string_text(*shown) : truthy(name) ? string_text(*name) : "Laser", 80), width, height);
            presets(list(row, "DefaultCutList"));
        }
        presets(list(file, "CutList"));
        warn("Only bed dimensions and supported laser cut presets can be applied. Connection details, macros and application preferences are omitted.");
    }

    void device(const std::string &name, double width, double height) {
        Json one = Json::object();
        one["name"] = name;
        one["width"] = number_json(width);
        one["height"] = number_json(height);
        devices_.push_back(std::move(one));
    }

    void settings(const std::string &text) {
        std::map<std::string, double> found;
        for (size_t at = 0; at <= text.size();) {
            const size_t end = std::min(text.size(), text.find('\n', at));
            const std::string line = trimmed(text.substr(at, end - at));
            at = end + 1;
            const size_t equals = line.find('=');
            if (line.empty() || line[0] != '$' || equals == std::string::npos) continue;
            const std::string key = trimmed(line.substr(1, equals - 1));
            if (line[1] == ' ' || (key != "30" && key != "130" && key != "131" && key != "132")) continue;
            const std::vector<std::string> value = words(line.substr(equals + 1));
            if (value[0].empty() || value[0].find_first_not_of("0123456789.") != std::string::npos) continue;
            const Json given(value[0]);
            found[key] = number(&given, "GRBL setting");
        }
        const auto travel = [&](const char *key) { return found.count(key) && found[key] > 0 && found[key] <= 2000; };
        if (!travel("130") || !travel("131")) refuse("This reader needs a GRBL text settings dump with $130 and $131 travel.");
        device("GRBL travel", found["130"], found["131"]);
        if (found["30"] > 0) warn("Source maximum S value: " + number_text(found["30"]) + ". Choose the receiving controller\xE2\x80\x99s value for percentage conversion.");
        warn("Only XY travel is imported as a workspace preset. Firmware remains under controller setup.");
    }

    void document(const std::string &text) {
        const std::string plain = lower(text);
        if (plain.find("<!doctype") != std::string::npos || plain.find("<!entity") != std::string::npos) refuse("Unsupported XML declaration");
        Xml file;
        try {
            file = parse_xml(text, 60000);
        } catch (const ValueError &e) {
            refuse(std::string("Invalid or oversized LightBurn XML: ") + e.what() + ".");
        }
        const XmlNode &root = file.nodes.front();
        if (root.name == "LightBurnLibrary") {
            for (const XmlNode *material : root.named("Material"))
                for (const XmlNode *entry : material->named("Entry"))
                    for (const XmlNode *one : entry->named("CutSetting")) {
                        std::string label;
                        for (const std::string *part : {material->attribute("name"), entry->attribute("Thickness"), entry->attribute("Desc")})
                            if (part && !part->empty()) label += (label.empty() ? "" : " \xC2\xB7 ") + *part;
                        preset(label, values_of(*one), text_or_null(one->attribute("type")));
                    }
            return;
        }
        if (root.name != "LightBurnProject") refuse("Unrecognised LightBurn XML document");
        for (const XmlNode *one : root.named("CutSetting")) {
            const Values values = values_of(*one);
            const Json *index = find(values, "index");
            layer(index ? string_text(*index) : std::to_string(layers_.size()), values, text_or_null(one->attribute("type")));
        }
        for (const XmlNode *shape : root.named("Shape")) visit(*shape, {1, 0, 0, 1, 0, 0}, 0);
        const Json x = text_or_null(root.attribute("MirrorX")), y = text_or_null(root.attribute("MirrorY"));
        if (yes(&x) || yes(&y)) warn("Source uses a mirrored device origin. Coordinates retain the source frame. Check orientation.");
        if (std::any_of(file.nodes.begin() + 1, file.nodes.end(), [](const XmlNode &node) { return node.local == "SubLayer"; })) warn("Sublayers require manual CAM setup.");
    }

    void layer(const std::string &key, const Values &raw, const Json &type) {
        for (const Json &row : layers_)
            if (is_text(member(row, "key"), key.c_str())) return;
        static const char *const palette[] = {"#202020", "#0000ff", "#ff0000", "#009000", "#cdad00", "#ff6600", "#00aaaa", "#ff00ff",
                                              "#888888", "#526da4", "#ff6666", "#49a849", "#b39550", "#9d629c", "#e4a5b4", "#9f822c"};
        const double place = std::fmod(number_of_text(key), 16);
        const Json *name = find(raw, "name"), *output = find(raw, "doOutput");
        Json row = Json::object();
        row["key"] = key;
        row["name"] = first_units(truthy(name) ? string_text(*name) : "C" + std::string(key.size() < 2 ? 2 - key.size() : 0, '0') + key, 80);
        row["color"] = place >= 0 && place == std::floor(place) ? palette[static_cast<size_t>(place)] : "#525c65";
        row["output"] = (!output || yes(output)) && (is_text(&type, "Cut") || is_text(&type, "Scan"));
        row["visible"] = !yes(find(raw, "hide"));
        row["settings"] = cut(raw, type);
        layers_.push_back(std::move(row));
    }

    void add(Path &path, const Point &p) {
        if (++points_ > 100000 || !std::isfinite(p[0]) || !std::isfinite(p[1])) refuse("Invalid or oversized geometry");
        path.push_back(p);
    }

    struct Packed {
        std::vector<Vertex> vertices;
        std::string primitives;
    };
    Packed packed(const XmlNode &node) {
        const auto lists = node.named("VertList"), singles = node.named("V"), primitives = node.named("PrimList"), parts = node.named("P");
        const std::string *vertex_id = node.attribute("VertID"), *primitive_id = node.attribute("PrimID");
        std::optional<std::vector<Vertex>> v;
        std::string p;
        if (!lists.empty()) v = packed_vertices(lists.front()->text);
        else if (!singles.empty()) {
            v.emplace();
            for (const XmlNode *one : singles) {
                Vertex made;
                made.at = {coordinate(*one, "vx"), coordinate(*one, "vy")};
                for (size_t k = 0; k < 4; ++k)
                    if (one->attribute(kHandles[k])) made.handle[k] = coordinate(*one, kHandles[k]);
                v->push_back(made);
            }
        } else if (vertex_id && vertices_.count(*vertex_id)) {
            v = vertices_[*vertex_id];
        }
        if (!primitives.empty()) p = trimmed(primitives.front()->text);
        else if (!parts.empty())
            for (const XmlNode *one : parts)
                p += (one->attribute("T") ? *one->attribute("T") : "null") + number_text(coordinate(*one, "p0")) + " " + number_text(coordinate(*one, "p1"));
        else if (primitive_id && primitives_.count(*primitive_id)) p = primitives_[*primitive_id];
        if (!v || p.empty()) refuse("Missing vertex or primitive data");
        if (vertex_id) vertices_[*vertex_id] = *v;
        if (primitive_id) primitives_[*primitive_id] = p;
        return {std::move(*v), p};
    }

    std::vector<Path> outlines(const XmlNode &node, const Matrix &m) {
        const Packed from = packed(node);
        const std::vector<Vertex> &v = from.vertices;
        const std::string &p = from.primitives;
        std::vector<Path> out;
        if (p == "LineClosed" || p == "LineOpen") {
            Path line;
            for (const Vertex &one : v) add(line, apply(m, one.at));
            if (p == "LineClosed" && !line.empty()) add(line, Point(line.front()));
            return {line};
        }
        size_t at = 0;
        const auto gap = [&] {
            const size_t start = at;
            while (at < p.size() && (p[at] == ' ' || (p[at] >= '\t' && p[at] <= '\r'))) ++at;
            return at > start;
        };
        const auto whole = [&] {
            const size_t start = at;
            double value = 0;
            while (at < p.size() && p[at] >= '0' && p[at] <= '9') value = value * 10 + (p[at++] - '0');
            if (at == start) refuse("Unsupported path primitive");
            if (!(value < static_cast<double>(v.size()))) refuse("Invalid primitive index");
            return static_cast<size_t>(value);
        };
        bool going = false;
        size_t last = 0;
        while (at < p.size()) {
            gap();
            const char kind = at < p.size() ? p[at++] : ' ';
            if (kind != 'L' && kind != 'B') refuse("Unsupported path primitive");
            const size_t i = whole();
            if (!gap()) refuse("Unsupported path primitive");
            const size_t j = whole();
            gap();
            const Point a = apply(m, v[i].at), b = apply(m, v[j].at);
            if (!going || last != i) {
                out.emplace_back();
                add(out.back(), a);
            }
            Path &line = out.back();
            if (kind == 'B') {
                const auto handle = [&](const Vertex &one, size_t k, const Point &otherwise) {
                    return one.handle[k] && one.handle[k + 1] ? apply(m, {*one.handle[k], *one.handle[k + 1]}) : otherwise;
                };
                const Point c = handle(v[i], 0, a), d = handle(v[j], 2, b);
                // The chord error is bounded by the largest second derivative of the cubic.
                const double bend = std::max(std::hypot(a[0] - 2 * c[0] + d[0], a[1] - 2 * c[1] + d[1]), std::hypot(c[0] - 2 * d[0] + b[0], c[1] - 2 * d[1] + b[1]));
                const double steps = std::max(1.0, std::ceil(std::sqrt(6 * bend / (8 * .03))));
                if (!(steps <= 10000)) refuse("Curve exceeds drawing limits");
                for (int k = 1; k < static_cast<int>(steps); ++k) {
                    const double t = k / steps, u = 1 - t;
                    Point next;
                    for (size_t n = 0; n < 2; ++n) next[n] = u * u * u * a[n] + 3 * u * u * t * c[n] + 3 * u * t * t * d[n] + t * t * t * b[n];
                    add(line, next);
                }
            }
            add(line, b);
            last = j;
            going = !(line.size() > 2 && line.front() == b);
        }
        return out;
    }

    void visit(const XmlNode &node, const Matrix &parent, int depth) {
        if (depth > 60 || objects_.size() >= 1000) refuse("Project exceeds nesting or object limits");
        const std::string *type = node.attribute("Type"), *index = node.attribute("CutIndex");
        const std::string kind = type ? *type : "null", key = index && !index->empty() ? *index : "0";
        const Matrix m = placed(parent, node);
        if (kind == "Group") {
            for (const XmlNode *children : node.named("Children"))
                for (const XmlNode *child : children->named("Shape")) visit(*child, m, depth + 1);
            return;
        }
        std::vector<Path> paths;
        const auto backup = node.named("BackupPath");
        if (kind == "Path") {
            paths = outlines(node, m);
        } else if (kind == "Text" && !backup.empty()) {
            paths = outlines(*backup.front(), backup.front()->named("XForm").empty() ? m : placed(parent, *backup.front()));
            warn("Text imported as saved outlines.");
        } else if (kind == "Rect" || kind == "Ellipse") {
            paths.push_back(shape(node, m, kind == "Rect"));
        } else {
            return warn("Skipped shape: " + first_units(kind, 60));
        }
        for (const Path &path : paths)
            if (path.size() < 2) refuse("Incomplete path");
        layer(key, {}, Json());
        std::string name = kind;
        for (const char *from : {"Str", "Name"})
            if (node.attribute(from) && !node.attribute(from)->empty()) name = *node.attribute(from);
        Json object = Json::object();
        object["name"] = first_units(name, 80);
        object["sourceLayer"] = key;
        object["paths"] = Json::array();
        for (const Path &path : paths) {
            Json line = Json::array();
            for (const Point &p : path) line.push_back(Json::array({Json(p[0]), Json(p[1])}));
            object["paths"].push_back(std::move(line));
        }
        objects_.push_back(std::move(object));
    }

    Path shape(const XmlNode &node, const Matrix &m, bool rectangle) {
        const double w = rectangle ? coordinate(node, "W") / 2 : coordinate(node, "Rx"), h = rectangle ? coordinate(node, "H") / 2 : coordinate(node, "Ry");
        if (!(w > 0 && h > 0)) refuse("Invalid shape dimensions");
        const std::string *corner = node.attribute("Cr");
        const Json given(corner && !corner->empty() ? *corner : "0");
        const double r = rectangle ? std::min({w, h, number(&given, "corner radius")}) : 0;
        if (r < 0) refuse("Invalid corner radius");
        Path line;
        if (rectangle && r == 0) {
            for (const Point &p : {Point{-w, -h}, Point{w, -h}, Point{w, h}, Point{-w, h}}) add(line, apply(m, p));
        } else {
            const double x = rectangle ? w - r : 0, y = rectangle ? h - r : 0, rx = r > 0 ? r : w, ry = r > 0 ? r : h;
            const Point centres[] = {{x, y}, {-x, y}, {-x, -y}, {x, -y}};
            const double size = std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2] + m[3] * m[3]) * std::max(rx, ry);
            const double steps = std::max(3.0, std::ceil(kPi / 2 * std::sqrt(size / (8 * .03))));
            if (!(steps <= 25000)) refuse("Shape exceeds drawing limits");
            for (int quarter = 0; quarter < 4; ++quarter)
                for (int i = 0; i <= static_cast<int>(steps); ++i) {
                    const double angle = (quarter + i / steps) * kPi / 2;
                    add(line, apply(m, {centres[quarter][0] + rx * std::cos(angle), centres[quarter][1] + ry * std::sin(angle)}));
                }
        }
        add(line, Point(line.front()));
        return line;
    }

    double power_;
    Json objects_ = Json::array(), presets_ = Json::array(), devices_ = Json::array();
    std::vector<Json> layers_;
    std::vector<std::string> warnings_;
    std::map<std::string, std::vector<Vertex>> vertices_;
    std::map<std::string, std::string> primitives_;
    size_t points_ = 0;
};

}  // namespace

Json read_lightburn(const std::string &name, const std::string &text, double power) { return Reader(power).read(name, valid_utf8(text)); }

}  // namespace files
}  // namespace desktop
}  // namespace kerfkite
