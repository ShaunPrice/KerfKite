#include "shapes.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {

namespace {

double numeric(double value, const char *name, double low, double high, bool whole = false) {
    if (!std::isfinite(value) || value < low || value > high || (whole && value != std::trunc(value)))
        throw ValueError(std::string(name) + " must be " + (whole ? "a whole number " : "") + "between " + number_words(low) + " and " + number_words(high));
    return value;
}

double option(const Json &options, const char *name, double fallback) { return member(options, name) ? as_number(options, name) : fallback; }

Path hole(double cx, double cy, double bore) {
    const int n = static_cast<int>(std::max(64.0, std::ceil(kPi * bore / .1)));
    Path out;
    for (int i = 0; i < n; ++i) {
        const double angle = -2 * kPi * i / n;
        out.push_back({cx + bore / 2 * std::cos(angle), cy + bore / 2 * std::sin(angle)});
    }
    return closed(std::move(out));
}

struct Gear {
    double teeth, module, pressure_angle, backlash, bore, pitch, outside, root, base;
};

Gear dimensions(const Json &options) {
    Gear g{};
    g.teeth = numeric(as_number(options, "teeth"), "Teeth", 6, 200, true);
    g.module = numeric(as_number(options, "module"), "Module", .1, 50);
    g.pressure_angle = numeric(option(options, "pressureAngle", 20), "Pressure angle", 14.5, 25);
    g.backlash = numeric(option(options, "backlash", 0), "Tooth thinning at pitch circle", 0, 10);
    g.bore = numeric(option(options, "bore", 0), "Bore diameter", 0, 2000);
    const double alpha = g.pressure_angle * kPi / 180, sine = std::sin(alpha), least = std::ceil(2 / (sine * sine));
    if (g.teeth < least)
        throw ValueError("Use at least " + number_words(least) + " teeth at " + number_words(g.pressure_angle) +
                         "\xc2\xb0; smaller pinions require profile-shift/undercut design");
    g.pitch = g.module * g.teeth;
    g.outside = g.module * (g.teeth + 2);
    g.root = g.module * (g.teeth - 2.5);
    g.base = g.pitch * std::cos(alpha);
    if (g.outside > 2000) throw ValueError("Gear outside diameter exceeds 2000 mm");
    if (g.bore >= g.root) throw ValueError("Bore must be smaller than the root diameter");
    if (g.backlash >= kPi * g.module / 2) throw ValueError("Tooth thinning would remove the teeth");
    return g;
}

const char *const kVertices = "Shape vertices were edited; add a new parametric shape to change these settings.";
const char *const kContours = "Shape contours were edited; add a new parametric shape.";

// The transform that carried one outline to the other, checked at every vertex.
std::function<Point(const Point &)> frame_between(const Path &source, const Path &target) {
    if (source.size() != target.size() || source.size() < 4) throw ValueError(kVertices);
    const size_t n = source.size() - 1, second = n / 3, third = 2 * n / 3;
    const Point p0 = source[0], p1 = source[second], p2 = source[third], q0 = target[0], q1 = target[second], q2 = target[third];
    const double ux = p1[0] - p0[0], uy = p1[1] - p0[1], vx = p2[0] - p0[0], vy = p2[1] - p0[1], det = ux * vy - uy * vx;
    if (std::fabs(det) < 1e-10) throw ValueError("Shape is too narrow to edit parametrically.");
    const auto forward = [=](const Point &p) -> Point {
        const double a = ((p[0] - p0[0]) * vy - (p[1] - p0[1]) * vx) / det, b = (ux * (p[1] - p0[1]) - uy * (p[0] - p0[0])) / det;
        return {q0[0] + a * (q1[0] - q0[0]) + b * (q2[0] - q0[0]), q0[1] + a * (q1[1] - q0[1]) + b * (q2[1] - q0[1])};
    };
    for (size_t i = 0; i < source.size(); ++i) {
        const Point v = forward(source[i]);
        if (std::hypot(v[0] - target[i][0], v[1] - target[i][1]) > 1e-5) throw ValueError(kVertices);
    }
    return forward;
}

// The number in front of `after` when the whole text is `before`, digits, `after`; -1 otherwise.
double number_between(const std::string &text, const std::string &before, const std::string &after) {
    if (text.size() <= before.size() + after.size() || text.compare(0, before.size(), before) != 0 ||
        text.compare(text.size() - after.size(), after.size(), after) != 0)
        return -1;
    double out = 0;
    for (size_t i = before.size(); i < text.size() - after.size(); ++i) {
        if (text[i] < '0' || text[i] > '9') return -1;
        out = out * 10 + (text[i] - '0');
    }
    return out;
}

const std::string kGearName = "Involute gear \xc2\xb7 ", kTeeth = " teeth", kPolygonName = "-sided polygon";

std::string name_of(const Json &object) {
    const Json *name = member(object, "name");
    return name && name->is_string() ? name->get<std::string>() : std::string();
}

Paths shape_paths(const std::string &kind, const Json &options) { return kind == "gear" ? gear_paths(options) : polygon_paths(options); }

}  // namespace

Path closed(Path points) {
    const Point first = points.front();
    points.push_back(first);
    return points;
}

Path rectangle_path(double x, double y, double w, double h) { return {{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}, {x, y}}; }

Path ellipse_path(double x, double y, double w, double h) {
    Path out;
    for (int i = 0; i < 129; ++i) out.push_back({x + w / 2 + std::cos(i * kPi / 64) * w / 2, y + h / 2 + std::sin(i * kPi / 64) * h / 2});
    return out;
}

Path bezier_path(double x, double y, double w, double h) {
    Path out;
    for (int i = 0; i <= 80; ++i) {
        const double t = i / 80.0, u = 1 - t;
        out.push_back({x + w * (3 * u * t * t + t * t * t), y + 3 * h * t * u});
    }
    return out;
}

Paths polygon_paths(const Json &o) {
    const double x = numeric(as_number(o, "x"), "X", 0, 2000), y = numeric(as_number(o, "y"), "Y", 0, 2000);
    const double width = numeric(as_number(o, "width"), "Width", .1, 2000), height = numeric(as_number(o, "height"), "Height", .1, 2000);
    const int sides = static_cast<int>(numeric(as_number(o, "sides"), "Sides", 3, 128, true));
    const double rotation = numeric(option(o, "rotation", 0), "Rotation", -360, 360), bore = numeric(option(o, "bore", 0), "Centre hole diameter", 0, 2000);
    const double turn = rotation * kPi / 180, cx = x + width / 2, cy = y + height / 2;
    Path p;
    for (int i = 0; i < sides; ++i) {
        const double a = turn + 2 * kPi * i / sides;
        p.push_back({cx + width / 2 * std::cos(a), cy + height / 2 * std::sin(a)});
    }
    p = closed(std::move(p));
    double clearance = std::numeric_limits<double>::infinity();
    for (size_t i = 0; i + 1 < p.size(); ++i) {
        const double dx = p[i + 1][0] - p[i][0], dy = p[i + 1][1] - p[i][1];
        clearance = std::min(clearance, std::fabs(dx * (cy - p[i][1]) - dy * (cx - p[i][0])) / std::hypot(dx, dy));
    }
    if (bore > 0 && bore / 2 >= clearance) throw ValueError("Centre hole must fit inside the polygon");
    return bore > 0 ? Paths{hole(cx, cy, bore), p} : Paths{p};
}

Json gear_dimensions(const Json &options) {
    const Gear g = dimensions(options);
    Json out = Json::object();
    const std::pair<const char *, double> all[] = {{"teeth", g.teeth},       {"module", g.module}, {"pressureAngle", g.pressure_angle},
                                                   {"backlash", g.backlash}, {"bore", g.bore},     {"pitch", g.pitch},
                                                   {"outside", g.outside},   {"root", g.root},     {"base", g.base}};
    for (const auto &each : all) out[each.first] = each.second;
    return out;
}

Paths gear_paths(const Json &options) {
    const Gear g = dimensions(options);
    const double x = numeric(as_number(options, "x"), "X", 0, 2000), y = numeric(as_number(options, "y"), "Y", 0, 2000);
    const double rotation = numeric(option(options, "rotation", 0), "Rotation", -360, 360) * kPi / 180;
    const double rp = g.pitch / 2, rb = g.base / 2, ra = g.outside / 2, rf = g.root / 2, cx = x + ra, cy = y + ra, alpha = g.pressure_angle * kPi / 180;
    const double half = kPi / (2 * g.teeth) - g.backlash / (2 * rp), base_half = half + std::tan(alpha) - alpha;
    const auto flank = [&](double r) {  // half the tooth's angle at this radius
        const double t = std::sqrt(std::max(0.0, (r / rb) * (r / rb) - 1));
        return base_half - (t - std::atan(t));
    };
    const double start = std::max(rf, rb), tip_half = flank(ra), root_half = flank(start), step = 2 * kPi / g.teeth;
    if (tip_half <= 0 || root_half >= step / 2) throw ValueError("Parameters produce pointed or overlapping teeth");
    Path p;
    const auto point = [&](double r, double a) { p.push_back({cx + r * std::cos(a + rotation), cy + r * std::sin(a + rotation)}); };
    const auto arc = [&](double r, double a, double b) {
        const int n = static_cast<int>(std::max(2.0, std::ceil((b - a) * r / .1)));
        for (int i = 1; i <= n; ++i) point(r, a + (b - a) * i / n);
    };
    // Involute flanks sampled by radius, with the pitch circle among them for the exact tooth thickness.
    std::vector<double> radii{start, rp, ra};
    for (int i = 1; i < 40; ++i) radii.push_back(start + (ra - start) * i / 40);
    std::sort(radii.begin(), radii.end());
    for (int t = 0; t < static_cast<int>(g.teeth); ++t) {
        const double a = t * step;
        point(rf, a - root_half);
        if (start > rf) point(start, a - root_half);
        for (const double r : radii) point(r, a - flank(r));
        arc(ra, a - tip_half, a + tip_half);
        for (auto r = radii.rbegin(); r != radii.rend(); ++r) point(*r, a + flank(*r));
        if (start > rf) point(rf, a + root_half);
        arc(rf, a + root_half, a + step - root_half);
    }
    p = closed(std::move(p));
    return g.bore > 0 ? Paths{hole(cx, cy, g.bore), p} : Paths{p};
}

Json shape_definition(const Json &o) {
    Json out = Json::object();
    for (const char *kind : {"gear", "polygon"})
        if (const Json *options = member(o, kind); options && options->is_object()) {
            out["kind"] = kind;
            out["options"] = *options;
            return out;
        }
    // Older projects kept only a name and the outlines of a polygon: find the frame it was drawn in.
    const double sides = number_between(name_of(o), "", kPolygonName);
    if (sides < 0) return Json();
    const Paths paths = read_paths(o.at("paths"));
    if (paths.empty() || static_cast<double>(paths.back().size()) != sides + 1) return Json();
    Json options = Json::object();
    for (const char *zero : {"x", "y", "rotation", "bore"}) options[zero] = 0;
    options["width"] = 100;
    options["height"] = 100;
    options["sides"] = number_json(sides);
    const auto map = frame_between(polygon_paths(options)[0], paths.back());
    const Point origin = map({0, 0}), x = map({100, 0}), y = map({0, 100});
    options["width"] = std::hypot(x[0] - origin[0], x[1] - origin[1]);
    options["height"] = std::hypot(y[0] - origin[0], y[1] - origin[1]);
    if (paths.size() == 2) {
        const Point centre = map({50, 50});
        options["bore"] = 2 * std::hypot(paths[0].at(0)[0] - centre[0], paths[0].at(0)[1] - centre[1]);
    }
    if (paths.size() > 2) return Json();
    out["kind"] = "polygon";
    out["options"] = std::move(options);
    return out;
}

Json regenerated(const Json &o, const Json &changes, double width, double height) {
    const Json d = shape_definition(o);
    if (d.is_null()) throw ValueError("Select a gear or polygon first.");
    if (o.contains("depths") || o.contains("powers") || o.contains("surface"))
        throw ValueError("This shape has depth or power data; edit a fresh parametric shape to preserve machining data.");
    const std::string kind = d.at("kind").get<std::string>();
    const Paths old = shape_paths(kind, d.at("options")), now = read_paths(o.at("paths"));
    if (now.empty()) throw ValueError(kContours);
    const auto map = frame_between(old.back(), now.back());
    if (old.size() != now.size()) throw ValueError(kContours);
    for (size_t i = 0; i + 1 < old.size(); ++i) {
        if (old[i].size() != now[i].size()) throw ValueError(kContours);
        for (size_t j = 0; j < old[i].size(); ++j) {
            const Point p = map(old[i][j]);
            if (std::hypot(p[0] - now[i][j][0], p[1] - now[i][j][1]) > 1e-5) throw ValueError(kContours);
        }
    }
    Json options = d.at("options");
    for (const auto &change : changes.items()) options[change.key()] = change.value();
    double x = as_number(options, "x"), y = as_number(options, "y");
    if (kind == "gear") {  // about its centre
        const double grown = (dimensions(d.at("options")).outside - dimensions(options).outside) / 2;
        x = as_number(d.at("options"), "x") + grown;
        y = as_number(d.at("options"), "y") + grown;
        options["x"] = x;
        options["y"] = y;
    }
    // The shape is worked out at coordinates above zero, and laid back where it was.
    const double shift_x = std::max(0.0, -x), shift_y = std::max(0.0, -y);
    if (shift_x > 0 || shift_y > 0) {
        options["x"] = x + shift_x;
        options["y"] = y + shift_y;
    }
    Paths paths = shape_paths(kind, options);
    for (Path &path : paths)
        for (Point &p : path) {
            p = map({p[0] - shift_x, p[1] - shift_y});
            if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || p[0] < 0 || p[1] < 0 || p[0] > width || p[1] > height)
                throw ValueError("Updated shape exceeds the work area; reduce its size or move it inward.");
        }
    Json out = o;
    out["paths"] = write_paths(paths);
    const std::string name = name_of(o);
    if (number_between(name, kGearName, kTeeth) >= 0 || number_between(name, "", kPolygonName) >= 0)
        out["name"] =
            kind == "gear" ? kGearName + number_words(as_number(options, "teeth")) + kTeeth : number_words(as_number(options, "sides")) + kPolygonName;
    out[kind] = std::move(options);
    return out;
}

Json drill_pattern(const Json &fields) {
    const Json *mode = member(fields, "mode");
    if (!mode || *mode != Json("router")) throw ValueError("Choose router mode to drill holes.");
    const auto value = [&](const char *name) {
        const Json *found = member(fields, name);
        return found && found->is_number() ? found->get<double>() : std::numeric_limits<double>::quiet_NaN();
    };
    const double x = value("drillX"), y = value("drillY"), columns = value("drillCols"), rows = value("drillRows"), dx = value("drillDX"),
                 dy = value("drillDY"), diameter = value("tool_diameter"), r = diameter / 2;
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(diameter) || diameter < .01 || diameter > 100)
        throw ValueError(
            "Enter a first hole centre and cutter diameter (0.01\xe2\x80\x93"
            "100 mm).");
    for (const double n : {columns, rows})
        if (!(n >= 1 && n <= 30) || n != std::trunc(n))
            throw ValueError(
                "Enter 1\xe2\x80\x93"
                "30 rows and columns.");
    if ((columns > 1 && !(std::isfinite(dx) && dx >= diameter)) || (rows > 1 && !(std::isfinite(dy) && dy >= diameter)))
        throw ValueError("For multiple holes, set the pitch to at least the cutter diameter.");
    Paths paths;
    for (int row = 0; row < rows; ++row)
        for (int column = 0; column < columns; ++column) {
            const double cx = x + (column ? column * dx : 0), cy = y + (row ? row * dy : 0);
            Path circle;
            for (int i = 0; i < 32; ++i) circle.push_back({cx + r * std::cos(i * kPi / 16), cy + r * std::sin(i * kPi / 16)});
            paths.push_back(closed(std::move(circle)));
        }
    Json settings = Json::object();
    settings["mode"] = "router";
    settings["operation"] = "drill";
    settings["router_entry"] = "plunge";
    settings["tool_shape"] = "drill";
    for (const char *key : {"tool_diameter", "depth", "safe", "plunge", "power", "drill_peck", "drill_point_angle"}) {
        const double given = value(key);
        if (!std::isfinite(given)) throw ValueError("Enter the drill settings before adding holes.");
        settings[key] = number_json(given);
    }
    Json out = Json::object();
    out["name"] = "Drilling \xc2\xb7 " + number_words(columns) + " \xc3\x97 " + number_words(rows);
    out["paths"] = write_paths(paths);
    out["operationSettings"] = std::move(settings);
    return out;
}

Json mirrored(Json object) {
    const Box box = bounds(object.at("paths"));
    transform(object.at("paths"), {-1, 0, 0, 1, box[0] + box[2], 0});
    return object;
}

std::vector<Json> array_copies(const Json &object, double columns, double rows, double gap) {
    const auto within = [](double value, double low, double high) {
        if (!(value >= low && value <= high)) throw ValueError("Enter a number between " + number_words(low) + " and " + number_words(high));
    };
    within(columns, 1, 30);
    within(rows, 1, 30);
    within(gap, 0, 100);
    if (columns != std::trunc(columns) || rows != std::trunc(rows) || columns * rows > 200) throw ValueError("Use whole counts, maximum 200 copies");
    const Box box = bounds(object.at("paths"));
    std::vector<Json> out;
    for (int row = 0; row < rows; ++row)
        for (int column = 0; column < columns; ++column) {
            if (!row && !column) continue;
            Json copy = object;
            transform(copy.at("paths"), {1, 0, 0, 1, column * (box[2] - box[0] + gap), row * (box[3] - box[1] + gap)});
            out.push_back(std::move(copy));
        }
    return out;
}

}  // namespace desktop
}  // namespace kerfkite
