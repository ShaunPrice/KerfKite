#include "commands.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "../../../core/src/python_text.hpp"
#include "kerfkite/errors.hpp"
#include "kerfkite/number_text.hpp"

namespace kerfkite {
namespace desktop {
namespace workbench {

namespace {

constexpr double kPi = 3.14159265358979323846;

[[noreturn]] void refuse(const std::string &what) { throw ValueError(what); }

bool digit(char c) { return c >= '0' && c <= '9'; }

// A decimal number as it is typed: +5, .5, 5. and 1e-3, and nothing else.
bool read_number(const std::string &text, double &value) {
    size_t at = 0;
    std::string json;
    if (at < text.size() && (text[at] == '+' || text[at] == '-')) {
        if (text[at] == '-') json = "-";
        ++at;
    }
    std::string whole, part, power;
    while (at < text.size() && digit(text[at])) whole += text[at++];
    if (at < text.size() && text[at] == '.') {
        ++at;
        while (at < text.size() && digit(text[at])) part += text[at++];
    }
    if (whole.empty() && part.empty()) return false;
    if (at < text.size() && (text[at] == 'e' || text[at] == 'E')) {
        power = "e";
        ++at;
        if (at < text.size() && (text[at] == '+' || text[at] == '-')) power += text[at++];
        const size_t from = at;
        while (at < text.size() && digit(text[at])) power += text[at++];
        if (at == from) return false;
    }
    if (at != text.size()) return false;
    whole.erase(0, std::min(whole.find_first_not_of('0'), whole.size()));
    json += (whole.empty() ? "0" : whole) + "." + (part.empty() ? "0" : part) + power;
    const Json read = Json::parse(json, nullptr, false);
    if (!read.is_number()) return false;
    value = read.get<double>();
    return std::isfinite(value);
}

bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
bool identifier(const std::string &name) {
    return !name.empty() && letter(name[0]) && std::all_of(name.begin(), name.end(), [](char c) { return letter(c) || digit(c); });
}

Json point(double x, double y) { return Json::array({Json(x), Json(y)}); }
double x_of(const Json &p) { return p.at(0).get<double>(); }
double y_of(const Json &p) { return p.at(1).get<double>(); }

std::vector<Json> flat(const Json &paths) {
    std::vector<Json> out;
    for (const Json &path : paths)
        for (const Json &p : path) out.push_back(p);
    return out;
}

}  // namespace

const Example kExamples[3] = {
    {"drawing", "Slotted tag · 2D", "width = 60;\nheight = 24;\n\ndifference() {\n  square([width, height]);\n  translate([8, height/2]) circle(d=5);\n}\n"},
    {"plate", "Mounting plate · 3D",
     "width = 60;\nlength = 32;\nthickness = 5;\n\nmodule bolt_hole(x, y) {\n  translate([x, y, -1])\n    cylinder(h=thickness + 2, d=4, $fn=48);\n}\n\n"
     "difference() {\n  cube([width, length, thickness]);\n  for (x = [6, width-6])\n    for (y = [6, length-6]) bolt_hole(x, y);\n}\n"},
    {"knob", "Fluted knob · 3D",
     "$fn = 64;\nflutes = 12;\n\ndifference() {\n  cylinder(h=14, r=16);\n  translate([0,0,-1]) cylinder(h=16, d=6);\n  for (i = [0:flutes-1])\n"
     "    rotate([0,0,i*360/flutes])\n      translate([16,0,-1]) cylinder(h=16, r=2);\n}\n"}};

Words words_of(const std::string &line) { return kerfkite::detail::python_split(line); }
std::string lower(const std::string &text) { return kerfkite::detail::python_casefold(text); }

std::string plain(double value, int decimals) {
    // Half a unit rounds away from zero, as toFixed() rounds it.
    const double unit = std::pow(10.0, decimals), scaled = std::fabs(value) * unit;
    if (scaled < 1e15 && scaled - std::floor(scaled) == 0.5 && std::fma(std::fabs(value), unit, -scaled) == 0) value = std::copysign((std::floor(scaled) + 1) / unit, value);
    std::string out = text::fixed_exact(value, decimals);
    if (out.find('.') != std::string::npos) {
        while (out.back() == '0') out.pop_back();
        if (out.back() == '.') out.pop_back();
    }
    return out == "-0" ? "0" : out;
}

std::vector<double> numeric(const Words &tokens) {
    std::vector<double> out;
    for (const std::string &token : tokens) {
        double value = 0;
        if (!read_number(token, value)) refuse("Enter finite numeric coordinates in millimetres.");
        out.push_back(value);
    }
    return out;
}

bool is_shape(const std::string &action) { return action == "rect" || action == "rectangle" || action == "circle" || action == "line"; }

Box bounds_of(const Json &paths) {
    const double far = std::numeric_limits<double>::infinity();
    Box box{far, far, -far, -far};
    for (const Json &path : paths)
        for (const Json &p : path) box = {std::min(box[0], x_of(p)), std::min(box[1], y_of(p)), std::max(box[2], x_of(p)), std::max(box[3], y_of(p))};
    return box;
}

Json drawing_instruction(const std::string &action, const Words &tokens, double width, double height) {
    const std::vector<double> n = numeric(tokens);
    Json path = Json::array(), out = Json::object();
    if (action == "line") {
        if (n.size() != 4 || (n[0] == n[2] && n[1] == n[3])) refuse("Use line x1 y1 x2 y2 with distinct endpoints.");
        out["name"] = "Line";
        path.push_back(point(n[0], n[1]));
        path.push_back(point(n[2], n[3]));
    } else if (action == "circle") {
        if ((n.size() != 1 && n.size() != 3) || n[0] <= 0) refuse("Use circle radius [centreX centreY] with a positive radius.");
        const double r = n[0], x = n.size() == 3 ? n[1] : r, y = n.size() == 3 ? n[2] : r;
        out["name"] = "Circle";
        for (int i = 0; i <= 128; ++i) path.push_back(point(x + r * std::cos(i * kPi / 64), y + r * std::sin(i * kPi / 64)));
    } else {
        if ((n.size() != 2 && n.size() != 4) || n[0] <= 0 || n[1] <= 0) refuse("Use rect width height [x y] with positive dimensions.");
        const double w = n[0], h = n[1], x = n.size() == 4 ? n[2] : 0, y = n.size() == 4 ? n[3] : 0;
        out["name"] = "Rectangle";
        for (const auto &corner : {point(x, y), point(x + w, y), point(x + w, y + h), point(x, y + h), point(x, y)}) path.push_back(corner);
    }
    out["paths"] = Json::array();
    out["paths"].push_back(std::move(path));
    const Box box = bounds_of(out.at("paths"));
    const double slack = 1e-9;
    if (box[0] < -slack || box[1] < -slack || box[2] > width + slack || box[3] > height + slack)
        refuse("Shape exceeds the work area. Change its dimensions or position.");
    return out;
}

Json view_instruction(const std::string &action, const Words &args) {
    Words words = args;
    if (action != "view") words.insert(words.begin(), action);
    std::string name = words.empty() ? std::string() : lower(words[0]);
    if (!words.empty()) words.erase(words.begin());
    if (name == "isometric") name = "iso";
    if (name == "fit" && !words.empty() && (lower(words[0]) == "bed" || lower(words[0]) == "drawing")) {
        name = "fit-" + lower(words[0]);
        words.erase(words.begin());
    }
    static const char *const known[] = {"iso", "top", "bottom", "front", "back", "right", "left", "fit", "fit-bed", "fit-drawing", "zoom", "orbit", "pan"};
    if (std::none_of(std::begin(known), std::end(known), [&](const char *each) { return name == each; }))
        refuse("Unknown command. Type help to see shapes and view commands.");
    const size_t wanted = name == "pan" || name == "orbit" ? 2 : name == "zoom" ? 1 : 0;
    if (words.size() != wanted) refuse(name + " expects " + plain(static_cast<double>(wanted), 0) + " numeric arguments.");
    Json out = Json::object();
    out["name"] = name;
    out["args"] = Json::array();
    for (const double n : numeric(words)) {
        if (std::fabs(n) > 1e6) refuse("View arguments must be within ±1000000.");
        out["args"].push_back(n);
    }
    if (name == "zoom" && out["args"].at(0).get<double>() <= 0) refuse("Zoom factor must be positive.");
    return out;
}

Json macro_commands(const std::string &text, const Json &parameters, double width, double height) {
    Json plan = Json::array();
    size_t at = 0;
    for (int number = 1; at <= text.size(); ++number) {
        const size_t end = std::min(text.find('\n', at), text.size());
        std::string line = text.substr(at, end - at);
        at = end + 1;
        line = line.substr(0, std::min(line.find('#'), line.find("//")));
        Words tokens = words_of(line);
        if (tokens.empty()) continue;
        try {
            if (plan.size() >= 256) refuse("Use at most 256 instructions.");
            const std::string action = lower(tokens[0]);
            tokens.erase(tokens.begin());
            for (std::string &token : tokens) {
                std::string key;
                if (token.size() > 1 && token[0] == '$') key = token.substr(1);
                else if (token.size() > 2 && token.front() == '{' && token.back() == '}') key = token.substr(1, token.size() - 2);
                if (!identifier(key)) continue;
                if (!parameters.is_object() || !parameters.contains(key)) refuse("Unknown parameter " + key + ".");
                token = parameters.at(key).dump();
            }
            Json step = Json::object();
            if (is_shape(action)) step["shape"] = drawing_instruction(action, tokens, width, height);
            else step["view"] = view_instruction(action, tokens);
            step["line"] = number;
            plan.push_back(std::move(step));
        } catch (const ValueError &e) {
            refuse("Line " + plain(number, 0) + ": " + e.what());
        }
    }
    if (plan.empty()) refuse("Enter at least one drawing or view command.");
    return plan;
}

Json macro_call(Words args) {
    Json parameters = Json::object();
    while (!args.empty() && args.back().find('=') != std::string::npos) {
        const std::string word = args.back();
        args.pop_back();
        const size_t equals = word.find('=');
        const std::string name = word.substr(0, equals), value = word.substr(equals + 1);
        if (!identifier(name) || value.empty() || parameters.contains(name)) refuse("Use a single name=value per macro parameter.");
        parameters[name] = numeric({value})[0];
    }
    Json out = Json::object();
    std::string name;
    for (const std::string &word : args) name += (name.empty() ? "" : " ") + word;
    out["name"] = name;
    out["parameters"] = std::move(parameters);
    return out;
}

Json map_drawing(const Json &old, const Json &placed, const Json &profiles) {
    bool alike = old.size() == placed.size();
    for (size_t i = 0; alike && i < old.size(); ++i) alike = old.at(i).size() == placed.at(i).size();
    const std::vector<Json> from = flat(old), to = flat(placed);
    if (!alike || from.empty()) refuse("Drawing contours were edited. Use New to create a separate scripted drawing.");
    // Three corresponding points, as far apart as they come, give the placement.
    const double px = x_of(from[0]), py = y_of(from[0]);
    size_t j = 0, k = 0;
    const auto far = [&](const Json &p) { return (x_of(p) - px) * (x_of(p) - px) + (y_of(p) - py) * (y_of(p) - py); };
    for (size_t i = 1; i < from.size(); ++i)
        if (far(from[i]) > far(from[j])) j = i;
    const double u = x_of(from[j]) - px, v = y_of(from[j]) - py;
    const auto cross = [&](double x, double y) { return u * (y - py) - v * (x - px); };
    for (size_t i = 1; i < from.size(); ++i)
        if (std::fabs(cross(x_of(from[i]), y_of(from[i]))) > std::fabs(cross(x_of(from[k]), y_of(from[k])))) k = i;
    const double kx = x_of(from[k]), ky = y_of(from[k]), det = cross(kx, ky);
    if (!std::isfinite(det) || std::fabs(det) < 1e-12) refuse("The drawing is too narrow to restore its placement.");
    const auto map = [&](double x, double y) {
        const double a = ((x - px) * (ky - py) - (y - py) * (kx - px)) / det, b = cross(x, y) / det;
        const auto along = [&](double q, double qj, double qk) { return q + a * (qj - q) + b * (qk - q); };
        return std::array<double, 2>{along(x_of(to[0]), x_of(to[j]), x_of(to[k])), along(y_of(to[0]), y_of(to[j]), y_of(to[k]))};
    };
    // This editor keeps moved points to a ten-thousandth of a millimetre, so that they lie off by a little more than
    // the web editor's 0.00001 mm.
    for (size_t i = 0; i < from.size(); ++i) {
        const auto at = map(x_of(from[i]), y_of(from[i]));
        if (std::hypot(at[0] - x_of(to[i]), at[1] - y_of(to[i])) > 5e-4) refuse("Individual nodes have changed. Use New to keep the existing artwork.");
    }
    Json out = Json::array();
    for (const Json &ring : profiles) {
        Json path = Json::array();
        for (const Json &p : ring) {
            const auto at = map(x_of(p), y_of(p));
            path.push_back(point(at[0], at[1]));
        }
        out.push_back(std::move(path));
    }
    return out;
}

Json place_on_bed(const Json &profiles, double width, double height) {
    const Box box = bounds_of(profiles);
    const double dx = std::max(-box[0], std::min(0.0, width - box[2])), dy = std::max(-box[1], std::min(0.0, height - box[3]));
    Json out = Json::object();
    out["dx"] = dx == 0 ? 0 : dx;
    out["dy"] = dy == 0 ? 0 : dy;
    Json paths = profiles;
    if (dx != 0 || dy != 0)
        for (Json &path : paths)
            for (Json &p : path) p = point(x_of(p) + dx, y_of(p) + dy);
    out["paths"] = std::move(paths);
    return out;
}

std::string sizes(const Json &result) {
    const size_t n = result.at("dimension").get<size_t>();
    const Json &bounds = result.at("bounds");
    std::string out;
    for (size_t i = 0; i < n; ++i) out += (i ? " × " : "") + plain(bounds.at(i + n).get<double>() - bounds.at(i).get<double>(), 3);
    return out + " mm";
}

std::vector<Box> frame(const std::vector<Box> &boxes) {
    if (boxes.empty()) return {};
    Box all = boxes.front();
    for (const Box &box : boxes) all = {std::min(all[0], box[0]), std::min(all[1], box[1]), std::max(all[2], box[2]), std::max(all[3], box[3])};
    const double w = std::max(1.0, all[2] - all[0]) * 1.15, h = std::max(1.0, all[3] - all[1]) * 1.15;
    const double x = (all[0] + all[2] - w) / 2, y = (all[1] + all[3] - h) / 2;
    return {{x, y, x + w, y + h}};
}

}  // namespace workbench
}  // namespace desktop
}  // namespace kerfkite
