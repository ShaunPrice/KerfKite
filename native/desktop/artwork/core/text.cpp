#include "text.hpp"

#include <algorithm>
#include <cmath>
#include <map>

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

// A point on a grid of a millionth of a millimetre, where the outlines of letters that overlap are joined.
using Spot = std::array<double, 2>;
constexpr double kGrid = 1e6, kNear = 1.5;

struct Edge {
    Spot from, to;
    int count = 1;           // how often it is walked from `from` to `to`
    std::vector<Spot> cuts;  // where others meet it
};

double cross(const Edge &e, const Spot &p) { return (e.to[0] - e.from[0]) * (p[1] - e.from[1]) - (e.to[1] - e.from[1]) * (p[0] - e.from[0]); }
double along(const Edge &e, const Spot &p) { return (e.to[0] - e.from[0]) * (p[0] - e.from[0]) + (e.to[1] - e.from[1]) * (p[1] - e.from[1]); }

// p lies on e, between its ends: e is to be cut there.
bool touches(Edge &e, const Spot &p) {
    if (e.from == p || e.to == p) return false;
    const double at = along(e, p), length = along(e, e.to);
    if (at <= 0 || at >= length || std::fabs(cross(e, p)) > kNear * std::sqrt(length)) return false;
    e.cuts.push_back(p);
    return true;
}

// How often lettering goes round the places right and left of an edge, from the edges a ray from its middle meets.
std::pair<int, int> sides(const Edge &edge, const std::vector<Edge> &edges) {
    const bool steep = std::fabs(edge.to[1] - edge.from[1]) >= std::fabs(edge.to[0] - edge.from[0]);
    const size_t u = steep ? 0 : 1, v = 1 - u;
    const int turn = steep ? 1 : -1;
    const double x = (edge.from[u] + edge.to[u]) / 2, y = (edge.from[v] + edge.to[v]) / 2;
    int beyond = 0;
    for (const Edge &other : edges) {
        const Spot &from = other.from, &to = other.to;
        if (&other == &edge || (from[v] > y) == (to[v] > y)) continue;
        if (from[u] + (y - from[v]) / (to[v] - from[v]) * (to[u] - from[u]) > x) beyond += (to[v] > from[v] ? turn : -turn) * other.count;
    }
    const bool forward = edge.to[v] > edge.from[v];
    const int before = beyond + (forward ? turn : -turn) * edge.count;
    return forward == steep ? std::make_pair(beyond, before) : std::make_pair(before, beyond);
}

// Contours that touch, as outlines with lettering on one side only; false where they are that already.
bool united(const Outlines &contours, Outlines &result) {
    std::vector<Edge> edges;
    std::vector<size_t> firsts;
    for (const Outline &path : contours) {
        std::vector<Spot> line;
        for (const Point &p : path) {
            const Spot q{std::floor(p[0] * kGrid + .5) + 0., std::floor(p[1] * kGrid + .5) + 0.};
            if (line.empty() || q != line.back()) line.push_back(q);
        }
        if (line.size() < 2) continue;
        if (line.front() != line.back()) return false;
        firsts.push_back(edges.size());
        for (size_t i = 1; i < line.size(); ++i) edges.push_back({line[i - 1], line[i], 1, {}});
    }
    std::vector<Edge *> order;
    for (Edge &e : edges) order.push_back(&e);
    const auto low = [](const Edge *e) { return std::min(e->from[0], e->to[0]); };
    std::stable_sort(order.begin(), order.end(), [&](const Edge *e, const Edge *f) { return low(e) < low(f); });
    for (size_t i = 0; i < order.size(); ++i) {
        Edge &e = *order[i];
        const double right = std::max(e.from[0], e.to[0]) + kNear, bottom = std::min(e.from[1], e.to[1]) - kNear, top = std::max(e.from[1], e.to[1]) + kNear;
        for (size_t k = i + 1; k < order.size() && low(order[k]) <= right; ++k) {
            Edge &f = *order[k];
            if ((f.from[1] < bottom && f.to[1] < bottom) || (f.from[1] > top && f.to[1] > top)) continue;
            bool met = touches(e, f.from);
            met = touches(e, f.to) || met;
            met = touches(f, e.from) || met;
            met = touches(f, e.to) || met;
            if (met) continue;
            const double a = cross(e, f.from), b = cross(e, f.to), c = cross(f, e.from), d = cross(f, e.to);
            if (!((a < 0 && b > 0) || (a > 0 && b < 0)) || !((c < 0 && d > 0) || (c > 0 && d < 0))) continue;
            const double t = c / (c - d);
            const Spot p{std::floor(e.from[0] + t * (e.to[0] - e.from[0]) + .5) + 0., std::floor(e.from[1] + t * (e.to[1] - e.from[1]) + .5) + 0.};
            for (Edge *each : {&e, &f})
                if (each->from != p && each->to != p) each->cuts.push_back(p);
        }
    }
    const auto edge_of_lettering = [](const std::pair<int, int> &side) { return !side.first != !side.second; };
    if (std::all_of(edges.begin(), edges.end(), [](const Edge &e) { return e.cuts.empty(); }) &&
        std::all_of(firsts.begin(), firsts.end(), [&](size_t i) { return edge_of_lettering(sides(edges[i], edges)); }))
        return false;
    // The pieces, each once, and how many end at each point.
    std::vector<Edge> all, pieces;
    std::map<std::pair<Spot, Spot>, size_t> same;
    for (Edge &e : edges) {
        std::stable_sort(e.cuts.begin(), e.cuts.end(), [&](const Spot &p, const Spot &q) { return along(e, p) < along(e, q); });
        e.cuts.push_back(e.to);
        Spot from = e.from;
        for (const Spot &to : e.cuts) {
            if (from == to) continue;
            const auto there = same.find({from, to}), back = same.find({to, from});
            if (there != same.end()) {
                ++all[there->second].count;
            } else if (back != same.end()) {
                --all[back->second].count;
            } else {
                same[{from, to}] = all.size();
                all.push_back({from, to, 1, {}});
            }
            from = to;
        }
    }
    std::map<Spot, int> ends;
    for (const Edge &piece : all) {
        if (!piece.count) continue;
        pieces.push_back(piece);
        ++ends[piece.from];
        ++ends[piece.to];
    }
    std::vector<Edge> kept;
    std::map<Spot, std::vector<size_t>> out;
    for (size_t i = 0; i < pieces.size();) {
        // Along a line that nothing meets the sides stay the same: its longest piece is asked.
        size_t end = i + 1, longest = i;
        for (; end < pieces.size() && pieces[end].from == pieces[end - 1].to && ends[pieces[end].from] == 2 && pieces[end].count == pieces[i].count; ++end)
            if (along(pieces[end], pieces[end].to) > along(pieces[longest], pieces[longest].to)) longest = end;
        const std::pair<int, int> side = sides(pieces[longest], pieces);
        for (; i < end; ++i) {
            if (!edge_of_lettering(side)) continue;
            Edge piece = pieces[i];
            if (!side.first) std::swap(piece.from, piece.to);  // with the lettering on its right
            out[piece.from].push_back(kept.size());
            kept.push_back(std::move(piece));
        }
    }
    std::vector<bool> used(kept.size());
    for (size_t first = 0; first < kept.size(); ++first) {
        if (used[first]) continue;
        std::vector<Spot> line;
        std::map<Spot, size_t> places;
        for (size_t at = first;;) {
            used[at] = true;
            places[kept[at].from] = line.size();
            line.push_back(kept[at].from);
            const Spot &to = kept[at].to;
            const auto place = places.find(to);
            if (place != places.end()) {  // round once: what comes back to a point is an outline of its own
                const size_t begin = place->second;
                const Spot o = line[begin];
                double area = 0;
                Outline loop;
                for (size_t k = begin; k < line.size(); ++k) {
                    const Spot &p = line[k], &q = k + 1 < line.size() ? line[k + 1] : o;
                    area += (p[0] - o[0]) * (q[1] - o[1]) - (q[0] - o[0]) * (p[1] - o[1]);
                    loop.push_back({p[0] / kGrid, p[1] / kGrid});
                }
                for (size_t k = begin; k < line.size(); ++k) places.erase(line[k]);
                line.resize(begin);
                loop.push_back(Point(loop.front()));
                if (std::fabs(area) > 2 * kGrid) result.push_back(std::move(loop));
                if (line.empty()) break;
            }
            const std::vector<size_t> &ways = out[to];
            const auto next = std::find_if(ways.begin(), ways.end(), [&](size_t i) { return !used[i]; });
            if (next == ways.end()) return false;
            at = *next;
        }
    }
    return true;
}

// One outline for letters whose contours overlap: some fonts draw a letter as strokes laid over one another, and the
// letters of a script run into each other. Machining takes contours as even-odd, so that an overlap would stay uncut.
// Lettering without overlaps comes back as it is.
Outlines joined(Outlines paths) {
    std::vector<Box> boxes;
    std::vector<size_t> group;
    for (size_t i = 0; i < paths.size(); ++i) {
        boxes.push_back(extent({paths[i]}));
        group.push_back(i);
        const Box &a = boxes[i];
        for (size_t k = 0; k < i; ++k) {
            const Box &b = boxes[k];
            if (group[k] == group[i] || a[0] > b[2] || b[0] > a[2] || a[1] > b[3] || b[1] > a[3]) continue;
            const size_t from = std::max(group[i], group[k]), to = std::min(group[i], group[k]);
            std::replace(group.begin(), group.end(), from, to);
        }
    }
    Outlines out;
    bool changed = false;
    for (size_t i = 0; i < paths.size(); ++i) {
        if (group[i] != i) continue;
        Outlines contours, one;
        for (size_t k = i; k < paths.size(); ++k)
            if (group[k] == i) contours.push_back(paths[k]);
        const bool better = united(contours, one);
        changed = changed || better;
        for (Outline &path : better ? one : contours) out.push_back(std::move(path));
    }
    return changed ? out : paths;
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
    return joined(std::move(out));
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
