#include "text.hpp"

#include <algorithm>
#include <cmath>

#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {
namespace artwork {

const char *const kSingleLine = "Workshop Mono \xc2\xb7 single line";

namespace {

// Workshop Mono, "!" to "~": strokes parted by spaces, each two digits a point on the drafting grid. Baseline 2, cap
// height 8 (stroke-font.js).
const char *const kStrokes[] = {
    "2824 2223", "0816 3846", "1802 4832 0747 0444", "471808070615354443321203 2921", "0248 0718170607 3344433233", "52462517071827362614040312324354",
    "2826", "3827181715142332", "1827383735342312", "0644 0446 2822", "0545 2723", "2311", "0545", "2223", "0248", "123243473818070312 0347", "062822 0242",
    "07183847460242", "07183847463525 354443321203", "42480454", "480805354443321203", "473818070312324344351504", "084812", "251607183847362514031232433425",
    "031232434738180706153546", "2625 2322", "2625 2311", "470543", "0646 0444", "074503", "0718384746352524 2223",
    "4243444647371716060303124253 4643342423253646", "022852 1444", "02083847463505 3554534202", "5748180703124253", "02083857533202", "48080242 0535",
    "020848 0535", "57481807031242535535", "0208 5258 0555", "0848 2822 0242", "185853421203", "0208 0348 2552", "080252", "0208355852", "02085258",
    "124253574818070312", "02083847463505", "124253574818070312 3451", "02083847463505 2552", "574818070615455453421203", "0858 2822", "080312425358",
    "082258", "0812354258", "0852 0258", "082558 2522", "08580252", "38181232", "0842", "18383212", "062846", "0141", "1827", "4536160503123243 4642",
    "0802 0312324345361605", "4536160503123243", "4842 4536160503123243", "04444536160503123243", "12172838 0535", "4641301001 4536160503123243",
    "0802 0516364542", "2522 2728", "35312010 3738", "0802 0336 1442", "18132232", "0206 05162522 25364542", "0206 0516364542", "123243453616050312",
    "0006 0516364543321203", "4640 4536160503123243", "0206 05163645", "45361605143443321203", "27233242 0545", "0603123243 4642", "062246", "0612243246",
    "0642 0246", "062246 221100", "06460242", "38272625150415242232", "2821", "18273635254425343222", "0516263546"};

constexpr size_t kMostPoints = 100000;

double setting(const Json &settings, const char *name) {
    static const Json defaults = text_defaults();
    return number_in(settings.contains(name) ? settings.at(name) : defaults.at(name));
}

std::string choice(const Json &settings, const char *name) {
    static const Json defaults = text_defaults();
    const Json &value = settings.contains(name) ? settings.at(name) : defaults.at(name);
    return value.is_string() ? value.get<std::string>() : std::string();
}

double option(const Json &options, const char *name, double fallback, const char *label, double low = -2000, double high = 2000) {
    const double value = options.contains(name) ? number_in(options.at(name)) : fallback;
    if (!std::isfinite(value) || value < low || value > high)
        throw ValueError(std::string(label) + " must be finite and between " + number_text(low) + " and " + number_text(high));
    return value;
}

// Curves in chords of about 0.15 mm, at least four.
Outlines flattened(const Strokes &strokes, double scale, double shift) {
    Outlines out;
    Outline path;
    const auto end = [&] {
        if (path.size() > 1) out.push_back(std::move(path));
        path.clear();
    };
    const auto place = [&](const Point &p) { return Point{shift + p[0] * scale, p[1] * scale}; };
    Point start{};
    for (const Stroke &stroke : strokes) {
        const Point to = place(stroke.to);
        if (stroke.kind == Stroke::Move) end();
        if (stroke.kind == Stroke::Move || stroke.kind == Stroke::Line) {
            path.push_back(to);
        } else {
            const bool cubic = stroke.kind == Stroke::Cubic;
            const Point a = place(stroke.first), b = place(stroke.second);
            const double length = std::hypot(a[0] - start[0], a[1] - start[1]) + std::hypot(to[0] - a[0], to[1] - a[1]) + (cubic ? std::hypot(b[0] - a[0], b[1] - a[1]) : 0);
            const int steps = std::max(4, static_cast<int>(std::ceil(length / .15)));
            for (int i = 1; i <= steps; ++i) {
                const double t = static_cast<double>(i) / steps, u = 1 - t;
                Point p{};
                for (size_t k = 0; k < 2; ++k)
                    p[k] = cubic ? u * u * u * start[k] + 3 * u * u * t * a[k] + 3 * u * t * t * b[k] + t * t * t * to[k] : u * u * start[k] + 2 * u * t * a[k] + t * t * to[k];
                path.push_back(p);
            }
        }
        start = to;
    }
    end();
    return out;
}

void add_roots(double a, double b, double c, std::vector<double> &out) {
    const auto add = [&](double t) {
        if (t > 0 && t < 1) out.push_back(t);
    };
    if (std::fabs(a) < 1e-12) {
        if (std::fabs(b) >= 1e-12) add(-c / b);
        return;
    }
    const double inside = b * b - 4 * a * c;
    if (inside < 0) return;
    add((-b - std::sqrt(inside)) / (2 * a));
    add((-b + std::sqrt(inside)) / (2 * a));
}

// The ends of a curve and where it turns in X or in Y.
std::vector<double> turns(const Baseline &line) {
    std::vector<double> out{0, 1};
    for (size_t k = 0; k < 2; ++k) {
        const double a = line.points[0][k], b = line.points[1][k], c = line.points[2][k], d = line.points[3][k];
        add_roots(-a + 3 * b - 3 * c + d, 2 * (a - 2 * b + c), b - a, out);
    }
    return out;
}

bool complex_script(const std::string &text) {
    for (const char32_t c : characters(text))
        if (c >= 0x590 && c <= 0x8ff) return true;
    return false;
}

}  // namespace

Json text_defaults() {
    return Json::parse(R"({"textValue":"Workshop","textFont":"Lora","textSize":"15","textSpacing":"0","textRotation":"0","textTilt":"0","textDepth":"1",
        "textCurve":"10","textLayout":"straight","textBezierMode":"symmetric","textBezierC1X":"33.333333333333336","textBezierC1Y":"10",
        "textBezierC2X":"66.66666666666667","textBezierC2Y":"10"})");
}

Outlines single_line(const std::string &text, double size, double spacing) {
    if (!std::isfinite(size) || size <= 0 || !std::isfinite(spacing)) throw ValueError("Enter a valid lettering size and spacing.");
    Outlines out;
    double offset = 0;
    for (const char32_t letter : characters(text)) {
        if (letter != ' ') {
            if (letter <= ' ' || letter > '~') throw ValueError("Workshop Mono has no glyph for " + utf8(letter));
            Outline line;
            const auto end = [&] {
                if (line.size() > 1) out.push_back(std::move(line));
                line.clear();
            };
            for (const char *at = kStrokes[letter - '!']; *at; at += 2) {
                if (*at == ' ') {
                    end();
                    ++at;
                }
                const Point p{offset + (at[0] - '0') * size / 6, (at[1] - '0' - 2) * size / 6};
                if (line.empty() || p != line.back()) line.push_back(p);
            }
            end();
        }
        offset += size * 7 / 6 + spacing;
    }
    return out;
}

Outlines letters(const std::string &text, const Face *face, double size, double spacing) {
    if (!face) return single_line(text, size, spacing);
    const std::vector<char32_t> all = characters(text);
    for (const char32_t c : all)
        if (!blank(c) && !face->glyph(c)) throw ValueError("This font has no glyph for " + utf8(c));
    Outlines out;
    double x = 0;
    int last = -1;
    const double scale = 1 / face->units() * size;
    for (const char32_t c : all) {
        const int glyph = face->glyph(c);
        if (last >= 0) x += face->kerning(last, glyph) * size / face->units();
        for (Outline &path : flattened(face->outline(glyph), scale, x)) out.push_back(std::move(path));
        x += face->advance(glyph) * size / face->units() + spacing;
        last = glyph;
    }
    return out;
}

Point Baseline::at(double t) const {
    const double u = 1 - t;
    Point out{};
    for (size_t k = 0; k < 2; ++k) out[k] = u * u * u * points[0][k] + 3 * u * u * t * points[1][k] + 3 * u * t * t * points[2][k] + t * t * t * points[3][k];
    return out;
}

Point Baseline::direction(double t) const {
    const double u = 1 - t;
    Point out{};
    for (size_t k = 0; k < 2; ++k)
        out[k] = 3 * (u * u * (points[1][k] - points[0][k]) + 2 * u * t * (points[2][k] - points[1][k]) + t * t * (points[3][k] - points[2][k]));
    return out;
}

Box Baseline::box() const {
    Outline all;
    for (const double t : turns(*this)) all.push_back(at(t));
    return extent({all});
}

Baseline baseline(double width, const Json &options) {
    if (!options.is_object()) throw ValueError("Bezier options must be an object");
    if (!std::isfinite(width) || width < .000001 || width > 2000) throw ValueError("Text baseline width must be finite and between 0.000001 and 2000");
    const std::string mode = options.contains("mode") ? (options.at("mode").is_string() ? options.at("mode").get<std::string>() : std::string()) : "symmetric";
    if (mode != "symmetric" && mode != "custom") throw ValueError("Choose symmetric or custom Bezier controls");
    const double rise = option(options, "rise", 0, "Curve rise");
    Baseline out{{Point{0, 0}, Point{width / 3, rise}, Point{2 * width / 3, rise}, Point{width, 0}}};
    if (mode == "custom") {
        const double c1x = option(options, "c1x", 100.0 / 3, "Control 1 X percent", -100, 200), c1y = option(options, "c1y", rise, "Control 1 Y"),
                     c2x = option(options, "c2x", 200.0 / 3, "Control 2 X percent", -100, 200), c2y = option(options, "c2y", rise, "Control 2 Y");
        out.points[1] = {width * c1x / 100, c1y};
        out.points[2] = {width * c2x / 100, c2y};
    }
    // Where the curve stands still it has no normal to set the letters along.
    for (const double t : turns(out)) {
        const Point d = out.direction(t);
        if (std::hypot(d[0], d[1]) < 1e-8) throw ValueError("Bezier baseline has a stationary tangent; move its control points away from the cusp");
    }
    return out;
}

Outlines warped(const Outlines &paths, const Json &options) {
    if (paths.empty()) throw ValueError("Text contains no outlines");
    size_t count = 0;
    for (const Outline &path : paths) {
        if (path.size() < 2) throw ValueError("Each text outline needs at least two points");
        count += path.size();
        for (const Point &p : path)
            if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || std::fabs(p[0]) > 10000 || std::fabs(p[1]) > 10000) throw ValueError("Text outlines need finite XY coordinates");
    }
    if (count > kMostPoints) throw ValueError("Text has too many vertices");
    const Box box = extent(paths);
    const double left = box[0], width = box[2] - box[0];
    if (width < .000001) throw ValueError("Text baseline has zero width");
    const Baseline line = baseline(width, options);
    const bool symmetric = !options.contains("mode") || options.at("mode") == Json("symmetric");
    const double rise = option(options, "rise", 0, "Curve rise");
    Outlines out = paths;
    for (Outline &path : out)
        for (Point &p : path) {
            const double x = p[0], y = p[1], t = (x - left) / width;
            if (symmetric) {  // as the first layouts were made, so that old projects keep their shapes
                const double by = 3 * rise * t * (1 - t), slope = 3 * rise * (1 - 2 * t) / width, n = std::hypot(1, slope);
                p = {x - y * slope / n, by + y / n};
                continue;
            }
            const Point b = line.at(t), d = line.direction(t);
            const double n = std::hypot(d[0], d[1]);
            if (n < 1e-8) throw ValueError("Bezier tangent is too short");
            p = {left + b[0] - y * d[1] / n, b[1] + y * d[0] / n};
        }
    return out;
}

Json baseline_options(const Json &settings) {
    Json out = Json::object();
    out["mode"] = choice(settings, "textBezierMode");
    out["rise"] = setting(settings, "textCurve");
    out["c1x"] = setting(settings, "textBezierC1X");
    out["c1y"] = setting(settings, "textBezierC1Y");
    out["c2x"] = setting(settings, "textBezierC2X");
    out["c2y"] = setting(settings, "textBezierC2Y");
    return out;
}

Json text_paths(const Json &settings, const Face *face, double x0, double y0) {
    const std::string value = choice(settings, "textValue"), layout = choice(settings, "textLayout");
    if (trimmed(value).empty() || characters(value).size() > 120) throw ValueError("Enter 1\xe2\x80\x93" "120 characters");
    const double size = setting(settings, "textSize"), spacing = setting(settings, "textSpacing"), rotation = setting(settings, "textRotation") * kPi / 180,
                 tilt = setting(settings, "textTilt") * kPi / 180, depth = setting(settings, "textDepth"), rise = setting(settings, "textCurve");
    for (const double number : {size, spacing, rotation, tilt, depth, rise, x0, y0})
        if (!std::isfinite(number)) throw ValueError("Check text size, spacing, depth and rotation");
    if (size < 1 || size > 200 || depth < .01 || depth > 50 || std::fabs(tilt) > kPi * 80 / 180 || std::fabs(spacing) > 50)
        throw ValueError("Check text size, spacing, depth and rotation");
    if (complex_script(value)) throw ValueError("Complex-script shaping is not supported yet; import correctly shaped SVG outlines");
    Outlines paths;
    if (layout == "vertical") {
        int line = 0;
        for (const char32_t c : characters(value)) {
            for (Outline &path : letters(utf8(c), face, size, 0)) {
                for (Point &p : path) p[1] -= line * (size * 1.2 + spacing);
                paths.push_back(std::move(path));
            }
            ++line;
        }
    } else {
        paths = letters(value, face, size, spacing);
    }
    if (paths.empty()) throw ValueError("Text contains no outlines");
    if (layout == "bezier") paths = warped(paths, baseline_options(settings));
    const Box box = extent(paths);
    const double sine = std::sin(tilt), cosine = std::cos(tilt);
    std::vector<std::vector<double>> depths;
    size_t count = 0;
    for (Outline &path : paths) {
        std::vector<double> line;
        for (Point &p : path) {
            const double x = p[0], px = (x - box[0]) * cosine, py = p[1] - box[1];
            p = {px * std::cos(rotation) - py * std::sin(rotation), px * std::sin(rotation) + py * std::cos(rotation)};
            line.push_back(-depth - (sine >= 0 ? x - box[0] : box[2] - x) * std::fabs(sine));
            if (line.back() < -50) throw ValueError("Y rotation exceeds 50 mm depth; reduce angle or text width");
        }
        count += line.size();
        depths.push_back(std::move(line));
    }
    if (count > kMostPoints) throw ValueError("Text has too many vertices");
    const Box turned = extent(paths);
    for (Outline &path : paths)
        for (Point &p : path) p = {p[0] - turned[0] + x0, p[1] - turned[1] + y0};
    Json out = Json::object();
    out["paths"] = to_json(paths);
    out["depths"] = Json(depths);
    return out;
}

Json text_object(const Json &settings, const Face *face, double x, double y, double bed_width, double bed_height) {
    Json out = text_paths(settings, face, x, y);
    const Box box = extent(outlines_of(out.at("paths")));
    if (box[0] < 0 || box[1] < 0 || box[2] > bed_width || box[3] > bed_height) throw ValueError("Text extends outside the work area.");
    Json options = text_defaults();
    for (const auto &item : settings.items()) options[item.key()] = item.value();
    out["name"] = "Text \xc2\xb7 " + options.at("textValue").get<std::string>();
    out["textOptions"] = std::move(options);
    return out;
}

}  // namespace artwork
}  // namespace desktop
}  // namespace kerfkite
