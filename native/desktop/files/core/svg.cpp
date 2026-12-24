#include "svg.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <vector>

#include "kerfkite/errors.hpp"
#include "kerfkite/number_text.hpp"
#include "script_text.hpp"
#include "xml.hpp"

namespace kerfkite {
namespace desktop {
namespace files {

namespace {

constexpr double kPi = 3.14159265358979323846, kPerPixel = 25.4 / 96, kFar = std::numeric_limits<double>::infinity();
const char *kSvg = "http://www.w3.org/2000/svg", *kXlink = "http://www.w3.org/1999/xlink";
using Point = std::array<double, 2>;

[[noreturn]] void fail(const std::string &message) { throw ValueError("SVG: " + message); }

template <size_t N> bool one_of(const std::string &value, const char *const (&list)[N]) {
    return std::any_of(std::begin(list), std::end(list), [&](const char *each) { return value == each; });
}
const char *const kShapes[] = {"path", "rect", "line", "circle", "ellipse", "polygon", "polyline"};
const char *const kIgnored[] = {"title", "desc", "metadata", "defs", "symbol"};
const char *const kActive[] = {"script", "foreignObject", "style", "image", "iframe", "set", "animate", "animateMotion", "animateTransform"};
const char *const kStyles[] = {"display", "visibility", "opacity", "fill", "stroke", "fill-opacity", "stroke-opacity", "stroke-dasharray", "stroke-dashoffset",
                               "clip-path", "mask", "filter", "marker-start", "marker-mid", "marker-end", "stroke-width", "stroke-linejoin", "stroke-linecap",
                               "stroke-miterlimit", "fill-rule", "color", "vector-effect"};
const char *const kEffects[] = {"clip-path", "mask", "filter", "marker-start", "marker-mid", "marker-end", "stroke-dasharray"};

bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool digit(char c) { return c >= '0' && c <= '9'; }

double finite(double value) {
    if (!std::isfinite(value) || std::fabs(value) > 1e12) fail("invalid or excessive coordinate.");
    return value;
}

// The end of the number that begins at `at`, or `at` when none does.
size_t number_end(const std::string &text, size_t at) {
    size_t i = at;
    const auto digits = [&] {
        const size_t from = i;
        while (i < text.size() && digit(text[i])) ++i;
        return i > from;
    };
    if (i < text.size() && (text[i] == '+' || text[i] == '-')) ++i;
    const bool whole = digits();
    if (i < text.size() && text[i] == '.') {
        ++i;
        if (!digits() && !whole) return at;
    } else if (!whole) {
        return at;
    }
    if (i < text.size() && (text[i] == 'e' || text[i] == 'E')) {
        const size_t mantissa = i++;
        if (i < text.size() && (text[i] == '+' || text[i] == '-')) ++i;
        if (!digits()) i = mantissa;
    }
    return i;
}

double read(const std::string &text, size_t from, size_t to) {
    double value = 0;
    if (!text::parse_double(text.data() + from, text.data() + to, value)) fail("missing or invalid path coordinate.");
    return finite(value);
}

double length(const std::string &given) {  // in CSS pixels
    const std::string text = trimmed(given);
    const size_t end = number_end(text, 0);
    static const std::map<std::string, double> units = {{"", 1},   {"px", 1},       {"mm", 1 / kPerPixel}, {"cm", 10 / kPerPixel}, {"in", 96},
                                                        {"pt", 96.0 / 72}, {"pc", 16}, {"q", .25 / kPerPixel}};
    const auto unit = units.find(lower(text.substr(end)));
    if (!end || unit == units.end()) fail("use numeric, px, mm, cm, Q, in, pt or pc lengths.");
    return finite(read(text, 0, end) * unit->second);
}

double length(const XmlNode &node, const char *name, double fallback = 0) {
    const std::string *value = node.attribute(name);
    return value ? length(*value) : fallback;
}

class Cursor {
public:
    explicit Cursor(const std::string &text) : text_(text) {}
    bool more() {
        while (at_ < text_.size() && (text_[at_] == ',' || text_[at_] == ' ' || (text_[at_] >= '\t' && text_[at_] <= '\r'))) ++at_;
        return at_ < text_.size();
    }
    char peek() const { return text_[at_]; }
    char take() { return text_[at_++]; }
    double number() {
        more();
        const size_t end = number_end(text_, at_);
        if (end == at_) fail("missing or invalid path coordinate.");
        const double value = read(text_, at_, end);
        at_ = end;
        return value;
    }
    bool flag() {
        const char c = more() ? take() : ' ';
        if (c != '0' && c != '1') fail("arc flags must be 0 or 1.");
        return c == '1';
    }

private:
    const std::string &text_;
    size_t at_ = 0;
};

std::vector<double> numbers(const std::string &text) {
    Cursor cursor(text);
    std::vector<double> out;
    while (cursor.more()) {
        if (out.size() >= 200000) fail("too many coordinates.");
        out.push_back(cursor.number());
    }
    return out;
}

struct Affine {
    double a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;
    Affine() = default;
    Affine(double a_, double b_, double c_, double d_, double e_, double f_) : a(finite(a_)), b(finite(b_)), c(finite(c_)), d(finite(d_)), e(finite(e_)), f(finite(f_)) {}
    Affine operator*(const Affine &m) const {
        return {a * m.a + c * m.b, b * m.a + d * m.b, a * m.c + c * m.d, b * m.c + d * m.d, a * m.e + c * m.f + e, b * m.e + d * m.f + f};
    }
    Affine translate(double x, double y) const { return *this * Affine(1, 0, 0, 1, x, y); }
    Affine scale(double x, double y) const { return *this * Affine(x, 0, 0, y, 0, 0); }
    Affine rotate(double degrees) const {
        const double turn = degrees * kPi / 180, cosine = std::cos(turn), sine = std::sin(turn);
        return *this * Affine(cosine, sine, -sine, cosine, 0, 0);
    }
    Point at(const Point &p) const { return {finite(a * p[0] + c * p[1] + e), finite(b * p[0] + d * p[1] + f)}; }
};

Affine transform(const std::string &given) {
    Affine matrix;
    const std::string text = given.substr(0, given.find_last_not_of(" \t\n\v\f\r") + 1);
    size_t at = 0;
    const auto skip = [&] {
        while (at < text.size() && std::strchr(" \t\n\v\f\r", text[at])) ++at;
    };
    while (at < text.size()) {
        skip();
        if (at < text.size() && text[at] == ',') ++at;
        skip();
        const size_t from = at;
        while (at < text.size() && letter(text[at])) ++at;
        const std::string kind = text.substr(from, at - from);
        skip();
        const size_t close = text.find_first_of("()", at + 1);
        if (kind.empty() || at >= text.size() || text[at] != '(' || close == std::string::npos || text[close] != ')') fail("invalid transform.");
        const std::vector<double> v = numbers(text.substr(at + 1, close - at - 1));
        at = close + 1;
        Affine local;
        if (kind == "matrix") {
            if (v.size() != 6) fail("invalid matrix.");
            local = Affine(v[0], v[1], v[2], v[3], v[4], v[5]);
        } else if (kind == "translate") {
            if (v.empty() || v.size() > 2) fail("invalid translation.");
            local = local.translate(v[0], v.size() > 1 ? v[1] : 0);
        } else if (kind == "scale") {
            if (v.empty() || v.size() > 2) fail("invalid scale.");
            local = local.scale(v[0], v.size() > 1 ? v[1] : v[0]);
        } else if (kind == "rotate") {
            if (v.size() != 1 && v.size() != 3) fail("invalid rotation.");
            const double x = v.size() > 1 ? v[1] : 0, y = v.size() > 1 ? v[2] : 0;
            local = local.translate(x, y).rotate(v[0]).translate(-x, -y);
        } else if (kind == "skewX" || kind == "skewY") {
            if (v.size() != 1) fail("invalid skew.");
            const double slope = std::tan(v[0] * kPi / 180);
            local = kind == "skewX" ? Affine(1, 0, slope, 1, 0, 0) : Affine(1, slope, 0, 1, 0, 0);
        } else {
            fail("unsupported transform " + kind + ".");
        }
        matrix = matrix * local;
    }
    return matrix;
}

struct Page {
    double width, height;
    Affine matrix;
    bool slice = false;
};

Page page_of(const XmlNode &root, bool physical) {
    const std::string *box = root.attribute("viewBox");
    const std::vector<double> view = box ? numbers(*box) : std::vector<double>();
    if (box && (view.size() != 4 || view[2] <= 0 || view[3] <= 0)) fail("invalid viewBox.");
    const double none = -kFar;
    const auto dimension = [&](const char *name) {
        const std::string *value = root.attribute(name);
        if (!value) return none;
        const std::string text = trimmed(*value);
        if (text.empty() || text.back() != '%') return length(text);
        if (physical) fail("original page scale needs absolute page lengths or a viewBox without percentage sizing.");
        return none;
    };
    double w = dimension("width"), h = dimension("height");
    if (box && w == none && h != none) w = h * view[2] / view[3];
    if (box && h == none && w != none) h = w * view[3] / view[2];
    w = (w != none ? w : box ? view[2] : 300) * kPerPixel;
    h = (h != none ? h : box ? view[3] : 150) * kPerPixel;
    if (!(w > 0 && h > 0)) fail("the page must have a positive width and height.");
    Page page{w, h, Affine().scale(kPerPixel, kPerPixel)};
    const std::string *stated = root.attribute("preserveAspectRatio");
    page.slice = stated && stated->find("slice") != std::string::npos;
    if (!box) return page;
    double sx = w / view[2], sy = h / view[3], tx = 0, ty = 0;
    std::vector<std::string> aspect(1);
    for (const char c : trimmed(stated && !stated->empty() ? *stated : "xMidYMid meet")) {
        if (!std::strchr(" \t\n\v\f\r", c)) aspect.back() += c;
        else if (!aspect.back().empty()) aspect.emplace_back();
    }
    const auto align = [](const std::string &name) { return name == "Min" ? 0 : name == "Mid" ? .5 : name == "Max" ? 1 : -1; };
    const std::string &where = aspect[0];
    const double ax = where.size() == 8 ? align(where.substr(1, 3)) : -1, ay = where.size() == 8 ? align(where.substr(5, 3)) : -1;
    if (aspect.size() > 2 || (where != "none" && (ax < 0 || ay < 0 || where[0] != 'x' || where[4] != 'Y')) || (aspect.size() == 2 && aspect[1] != "meet" && aspect[1] != "slice"))
        fail("invalid preserveAspectRatio.");
    if (where != "none") {
        sx = sy = aspect.size() == 2 && aspect[1] == "slice" ? std::max(sx, sy) : std::min(sx, sy);
        tx = (w - view[2] * sx) * ax;
        ty = (h - view[3] * sy) * ay;
    }
    page.matrix = Affine().translate(tx, ty).scale(sx, sy).translate(-view[0], -view[1]);
    return page;
}

// A curve by its parameter from 0 to 1: a cubic or quadratic Bézier, or an elliptical arc.
struct Curve {
    char kind = 0;  // 'C', 'Q' or 'A'; 0: a straight line
    std::array<Point, 4> p{};            // C and Q
    Point centre{}, along{}, across{};   // A: centre + along cos + across sin
    double from = 0, sweep = 0;

    Point at(double t) const {
        const double u = 1 - t;
        Point out{};
        for (size_t i = 0; i < 2; ++i) {
            if (kind == 'C') out[i] = u * u * u * p[0][i] + 3 * u * u * t * p[1][i] + 3 * u * t * t * p[2][i] + t * t * t * p[3][i];
            else if (kind == 'Q') out[i] = u * u * p[0][i] + 2 * u * t * p[1][i] + t * t * p[2][i];
            else out[i] = centre[i] + along[i] * std::cos(from + sweep * t) + across[i] * std::sin(from + sweep * t);
        }
        return out;
    }
    double speed(double t) const {
        const double u = 1 - t;
        Point v{};
        for (size_t i = 0; i < 2; ++i) {
            if (kind == 'C') v[i] = 3 * (u * u * (p[1][i] - p[0][i]) + 2 * u * t * (p[2][i] - p[1][i]) + t * t * (p[3][i] - p[2][i]));
            else if (kind == 'Q') v[i] = 2 * (u * (p[1][i] - p[0][i]) + t * (p[2][i] - p[1][i]));
            else v[i] = sweep * (across[i] * std::cos(from + sweep * t) - along[i] * std::sin(from + sweep * t));
        }
        return std::hypot(v[0], v[1]);
    }
    double gauss(double a, double b) const {  // the length between two parameters, by five points
        static const double at[] = {0, 0.5384693101056831, 0.9061798459386640}, weight[] = {0.5688888888888889, 0.4786286704993665, 0.2369268850561891};
        const double middle = (a + b) / 2, half = (b - a) / 2;
        double sum = weight[0] * speed(middle);
        for (int i = 1; i < 3; ++i) sum += weight[i] * (speed(middle - half * at[i]) + speed(middle + half * at[i]));
        return sum * half;
    }
    double span(double a, double b, int depth = 0) const {  // the same, halved until it is exact: a cusp needs that
        const double middle = (a + b) / 2, whole = gauss(a, b), halves = gauss(a, middle) + gauss(middle, b);
        // A length beyond all numbers is as good as it gets: halving it goes on for ever.
        if (std::fabs(halves - whole) <= 1e-10 * halves || depth >= 24 || !std::isfinite(halves)) return halves;
        return span(a, middle, depth + 1) + span(middle, b, depth + 1);
    }
};

// Points of a curve by the length along it.
class Measure {
public:
    explicit Measure(const Curve &curve) : curve_(curve) {
        for (int i = 0; i < kParts; ++i) sums_[i + 1] = sums_[i] + curve.span(double(i) / kParts, double(i + 1) / kParts);
    }
    double length() const { return sums_[kParts]; }
    Point at(double share) const {
        const double wanted = share * length();
        const int part = std::max(0, std::min(kParts - 1, static_cast<int>(std::upper_bound(sums_.begin(), sums_.end(), wanted) - sums_.begin()) - 1));
        const double start = double(part) / kParts, left = wanted - sums_[part];
        double low = start, high = double(part + 1) / kParts, t = low + (high - low) * left / std::max(1e-300, sums_[part + 1] - sums_[part]);
        for (int turn = 0; turn < 40; ++turn) {
            const double over = curve_.span(start, t) - left, speed = curve_.speed(t);
            if (std::fabs(over) <= 1e-10 * length()) break;
            (over > 0 ? high : low) = t;
            const double next = speed > 0 ? t - over / speed : low - 1;
            t = next > low && next < high ? next : (low + high) / 2;
        }
        return curve_.at(t);
    }

private:
    static constexpr int kParts = 8;
    const Curve &curve_;
    std::array<double, kParts + 1> sums_{};
};

// From the ends of an arc to its centre (SVG 1.1, F.6.5).
Curve arc(const Point &from, const Point &to, double rx, double ry, double degrees, bool large, bool sweep) {
    Curve out;
    out.kind = 'A';
    const double turn = degrees * kPi / 180, cosine = std::cos(turn), sine = std::sin(turn);
    const double hx = (from[0] - to[0]) / 2, hy = (from[1] - to[1]) / 2, x = cosine * hx + sine * hy, y = cosine * hy - sine * hx;
    const double needed = std::hypot(x / rx, y / ry);
    if (needed > 1) rx *= needed, ry *= needed;
    const double ux = x / rx, uy = y / ry, square = ux * ux + uy * uy;
    const double root = (large == sweep ? -1 : 1) * (square > 0 ? std::sqrt(std::max(0.0, 1 / square - 1)) : 0);
    const double cx = root * uy, cy = -root * ux;  // on the unit circle
    out.centre = {cosine * rx * cx - sine * ry * cy + (from[0] + to[0]) / 2, sine * rx * cx + cosine * ry * cy + (from[1] + to[1]) / 2};
    out.along = {rx * cosine, rx * sine};
    out.across = {-ry * sine, ry * cosine};
    out.from = std::atan2(uy - cy, ux - cx);
    out.sweep = square > 0 ? std::atan2(-uy - cy, -ux - cx) - out.from : 0;
    if (sweep && out.sweep < 0) out.sweep += 2 * kPi;
    if (!sweep && out.sweep > 0) out.sweep -= 2 * kPi;
    return out;
}

struct Segment {
    Point from, to;
    Curve curve;
    double length = 0;
    Point at(const Measure *measure, double share) const { return share == 0 ? from : share == 1 || !measure ? to : measure->at(share); }
};
using Subpath = std::vector<Segment>;

// One segment for each command, so that a point always lands on each real corner.
std::vector<Subpath> subpaths(const std::string &data, size_t &tokens) {
    Cursor c(data);
    std::vector<Subpath> out;
    double x = 0, y = 0, sx = 0, sy = 0;
    char command = 0, before = 0;
    Point control{};
    const auto point = [&](bool relative) {
        const double a = c.number(), b = c.number();
        return relative ? Point{finite(x + a), finite(y + b)} : Point{a, b};
    };
    while (c.more()) {
        if (++tokens > 110000) fail("simplify the number of segments.");
        if (letter(c.peek())) command = c.take();
        if (!command) fail("a path command is missing.");
        const char kind = command >= 'a' ? static_cast<char>(command - 'a' + 'A') : command;
        const bool relative = command != kind;
        if (kind == 'M') {
            const Point to = point(relative);
            x = sx = to[0], y = sy = to[1];
            out.emplace_back();
            before = 'M';
            command = relative ? 'l' : 'L';
            continue;
        }
        if (out.empty()) fail("start each path with a moveto.");
        if (before == 'Z' && kind != 'Z') out.emplace_back();
        Segment one;
        one.from = {x, y};
        const Point reflected = {2 * x - control[0], 2 * y - control[1]};
        Point next{};
        switch (kind) {
        case 'L': one.to = point(relative); break;
        case 'H': one.to = {finite((relative ? x : 0) + c.number()), y}; break;
        case 'V': one.to = {x, finite((relative ? y : 0) + c.number())}; break;
        case 'Z':
            one.to = {sx, sy};
            command = 0;
            break;
        case 'C':
        case 'S': {
            const Point first = kind == 'C' ? point(relative) : before == 'C' || before == 'S' ? reflected : one.from;
            next = point(relative);
            one.to = point(relative);
            one.curve.kind = 'C';
            one.curve.p = {one.from, first, next, one.to};
            break;
        }
        case 'Q':
        case 'T':
            next = kind == 'Q' ? point(relative) : before == 'Q' || before == 'T' ? reflected : one.from;
            one.to = point(relative);
            one.curve.kind = 'Q';
            one.curve.p = {one.from, next, one.to, one.to};
            break;
        case 'A': {
            const double rx = c.number(), ry = c.number(), turn = c.number();
            const bool large = c.flag(), sweep = c.flag();
            if (rx < 0 || ry < 0) fail("arc radii must be nonnegative.");
            one.to = point(relative);
            if (rx > 0 && ry > 0) one.curve = arc(one.from, one.to, rx, ry, turn, large, sweep);
            break;
        }
        default: fail(std::string("unsupported path command ") + kind + ".");
        }
        if (one.curve.kind || one.from != one.to) out.back().push_back(one);
        x = one.to[0], y = one.to[1];
        control = next;
        before = kind;
    }
    out.erase(std::remove_if(out.begin(), out.end(), [](const Subpath &path) { return path.empty(); }), out.end());
    return out;
}

std::string joined(std::initializer_list<double> values) {
    std::string out;
    for (const double v : values) out += (out.empty() ? "" : " ") + number_text(v);
    return out;
}

// The shape as path data.
std::string geometry(const XmlNode &node) {
    const std::string &kind = node.local;
    const auto l = [&node](const char *name) { return length(node, name); };
    if (kind == "path") return node.attribute("d") ? *node.attribute("d") : std::string();
    if (kind == "line") {
        const double x = l("x1"), y = l("y1"), to_x = l("x2"), to_y = l("y2");
        return "M" + joined({x, y}) + "L" + joined({to_x, to_y});
    }
    if (kind == "polygon" || kind == "polyline") {
        const std::string *points = node.attribute("points");
        const std::vector<double> v = numbers(points ? *points : std::string());
        if (v.empty()) return std::string();
        if (v.size() % 2) fail("incomplete polygon point.");
        std::string out = "M";
        for (const double each : v) out += number_text(each) + " ";
        return out + (kind == "polygon" ? "Z" : "");
    }
    if (kind == "rect") {
        const double x = l("x"), y = l("y"), w = l("width"), h = l("height");
        double rx = length(node, "rx", -kFar), ry = length(node, "ry", -kFar);
        const bool has_x = node.attribute("rx"), has_y = node.attribute("ry");
        if (w < 0 || h < 0 || (has_x && rx < 0) || (has_y && ry < 0)) fail("negative rectangle dimension.");
        if (!(w > 0) || !(h > 0)) return std::string();
        const double given_x = has_x ? rx : has_y ? ry : 0, given_y = has_y ? ry : has_x ? rx : 0;
        rx = std::min(given_x, w / 2), ry = std::min(given_y, h / 2);
        if (!(rx > 0) || !(ry > 0)) return "M" + joined({x, y}) + "h" + joined({w}) + "v" + joined({h}) + "h" + joined({-w}) + "Z";
        const std::string corner = "a" + joined({rx, ry, 0, 0, 1}) + " ";
        return "M" + joined({x + rx, y}) + "h" + joined({w - 2 * rx}) + corner + joined({rx, ry}) + "v" + joined({h - 2 * ry}) + corner + joined({-rx, ry}) + "h" +
               joined({2 * rx - w}) + corner + joined({-rx, -ry}) + "v" + joined({2 * ry - h}) + corner + joined({rx, -ry}) + "Z";
    }
    const bool circle = kind == "circle";
    const double x = l("cx"), y = l("cy"), rx = l(circle ? "r" : "rx"), ry = circle ? rx : l("ry");
    if (rx < 0 || ry < 0) fail("negative radius.");
    if (!(rx > 0) || !(ry > 0)) return std::string();
    const std::string half = "a" + joined({rx, ry, 0, 1, 1}) + " ";
    return "M" + joined({x + rx, y}) + half + joined({-2 * rx, 0}) + half + joined({2 * rx, 0}) + "Z";
}

struct Extent {
    double left = kFar, top = kFar, right = -kFar, bottom = -kFar;
    void add(const Point &p) {
        left = std::min(left, p[0]), top = std::min(top, p[1]);
        right = std::max(right, p[0]), bottom = std::max(bottom, p[1]);
    }
    double width() const { return right > left ? right - left : 1; }
    double height() const { return bottom > top ? bottom - top : 1; }
};

using Style = std::map<std::string, std::string>;

class Drawing {
public:
    explicit Drawing(const Xml &document) : root_(document.nodes.front()) {
        for (const XmlNode &node : document.nodes) {
            if (one_of(node.local, kActive)) fail("remove active content, embedded images and stylesheets before importing.");
            for (const XmlAttribute &a : node.attributes)
                if (lower(a.local.substr(0, 2)) == "on" ||
                    (a.local == "href" && (node.local != "use" || a.value.size() < 2 || a.value[0] != '#' || a.value.find_first_of("# \t\n\v\f\r", 1) != std::string::npos)))
                    fail("only local geometry references are supported.");
            const std::string *id = node.attribute("id");
            if (id && !id->empty() && !ids_.emplace(*id, &node).second) fail("duplicate element ID.");
        }
    }
    void read(const Affine &page) { visit(root_, page, Style(), 0, {}); }

    struct Line {
        Affine matrix;
        Subpath path;
    };
    std::vector<Line> lines;
    Extent extent;

private:
    static double opacity(const Style &style, const char *name) {
        const auto found = style.find(name);
        if (found == style.end()) return 1;
        const bool percent = !found->second.empty() && found->second.back() == '%';
        const double n = number_of_text(percent ? found->second.substr(0, found->second.size() - 1) : found->second);
        if (!std::isfinite(n)) fail("unsupported opacity.");
        return n / (percent ? 100 : 1);
    }
    static std::string of(const Style &style, const char *name) {
        const auto found = style.find(name);
        return found == style.end() ? std::string() : found->second;
    }
    static Style styled(const XmlNode &node, Style style) {
        for (const XmlAttribute &a : node.attributes)
            if (one_of(a.local, kStyles)) style[a.local] = trimmed(a.value);
        const std::string *given = node.attribute("style");
        for (size_t at = 0; given && at <= given->size();) {
            const size_t end = std::min(given->size(), given->find(';', at));
            const std::string field = given->substr(at, end - at);
            at = end + 1;
            if (trimmed(field).empty()) continue;
            const size_t colon = field.find(':');
            const std::string key = lower(trimmed(field.substr(0, colon)));
            if (colon == std::string::npos || colon < 1 || !one_of(key, kStyles)) fail("expand unsupported inline style " + key + " to paths.");
            std::string value = trimmed(field.substr(colon + 1));
            const std::string important = "!important";
            if (value.size() >= important.size() && lower(value.substr(value.size() - important.size())) == important) value = trimmed(value.substr(0, value.size() - important.size()));
            style[key] = value;
        }
        return style;
    }

    void visit(const XmlNode &node, Affine matrix, const Style &inherited, int depth, std::vector<const XmlNode *> references) {
        if (++visits_ > 30000 || depth > 96) fail("geometry nesting or reference expansion is too large.");
        if (one_of(node.local, kIgnored)) return;
        if (!node.space.empty() && node.space != kSvg) fail("convert non-SVG content to paths.");
        const Style style = styled(node, inherited);
        if (lower(of(style, "display")) == "none" || opacity(style, "opacity") <= 0) return;
        for (const char *effect : kEffects) {
            const std::string value = of(style, effect);
            if (!value.empty() && value != "none") fail(std::string("expand ") + effect + " to paths.");
        }
        if (lower(of(style, "fill") + " " + of(style, "stroke")).find("url(") != std::string::npos) fail("expand paint servers to plain geometry.");
        const std::string *moved = node.attribute("transform");
        if (moved) matrix = matrix * transform(*moved);
        if (node.local == "use") {
            const std::string *href = node.attribute("href");
            for (const XmlAttribute &a : node.attributes)
                if ((!href || href->empty()) && a.local == "href" && a.space == kXlink) href = &a.value;
            const auto found = ids_.find(href && !href->empty() ? href->substr(1) : std::string());
            const XmlNode *target = found == ids_.end() ? nullptr : found->second;
            if (!target || (!one_of(target->local, kShapes) && target->local != "g") || std::find(references.begin(), references.end(), target) != references.end())
                fail("unresolved, cyclic or unsupported local use reference.");
            references.push_back(target);
            return visit(*target, matrix.translate(length(node, "x"), length(node, "y")), style, depth + 1, std::move(references));
        }
        if (&node == &root_ || node.local == "g") {
            for (const XmlNode *child : node.children) visit(*child, matrix, style, depth + 1, references);
            return;
        }
        const std::string visibility = lower(of(style, "visibility"));
        if (visibility == "hidden" || visibility == "collapse") return;
        if (!one_of(node.local, kShapes)) fail("convert " + node.local + " to paths.");
        const auto unseen = [&](const std::string &paint, const char *alpha) { return paint == "none" || paint == "transparent" || opacity(style, alpha) <= 0; };
        const bool filled = !unseen(of(style, "fill"), "fill-opacity"), stroked = !unseen(style.count("stroke") ? style.at("stroke") : "none", "stroke-opacity");
        if (!filled && !stroked) return;
        for (const Subpath &path : subpaths(geometry(node), tokens_)) {
            if (lines.size() >= 3000) fail("limit the file to 3,000 subpaths.");
            Subpath drawn;
            for (Segment one : path) {
                if (one.curve.kind) {
                    const Measure measure(one.curve);
                    one.length = measure.length();
                    if (!std::isfinite(one.length)) fail("curve length could not be measured.");
                    if (!(one.length > 0)) continue;
                    for (int k = 1; k < 8; ++k) extent.add(matrix.at(measure.at(k / 8.0)));
                }
                extent.add(matrix.at(one.from));
                extent.add(matrix.at(one.to));
                drawn.push_back(one);
            }
            // A fill ends at its outline whether or not the path says so: a shape that is only filled is closed.
            if (filled && !stroked && drawn.size() > 1 && drawn.back().to != drawn.front().from) {
                Segment last;
                last.from = drawn.back().to, last.to = drawn.front().from;
                drawn.push_back(last);
            }
            if (!drawn.empty()) lines.push_back({matrix, std::move(drawn)});
        }
    }

    const XmlNode &root_;
    std::map<std::string, const XmlNode *> ids_;
    size_t tokens_ = 0, visits_ = 0;
};

}  // namespace

Json parse_svg(const std::string &given, const SvgPlace &place) {
    const std::string text = valid_utf8(given), plain = lower(text);
    if (plain.find("<!doctype") != std::string::npos || plain.find("<?xml-stylesheet") != std::string::npos)
        fail("document declarations and external stylesheets are unsupported.");
    Xml document;
    try {
        document = parse_xml(text, 200000);
    } catch (const ValueError &e) {
        fail(std::string("invalid SVG document: ") + e.what() + ".");
    }
    if (document.nodes.size() > 20000) fail("simplify the number of elements.");
    const XmlNode &root = document.nodes.front();
    if (root.local != "svg" || (!root.space.empty() && root.space != kSvg)) fail("invalid SVG document.");
    Drawing drawing(document);
    const Page page = page_of(root, place.physical);
    drawing.read(page.matrix);
    if (drawing.lines.empty()) fail("no visible supported geometry.");
    const double x = place.box[0], y = place.box[1], width = place.box[2], height = place.box[3];
    const double fit_x = place.physical ? 1 : width / drawing.extent.width(), fit_y = place.physical ? 1 : height / drawing.extent.height();
    std::vector<std::vector<Point>> paths;
    size_t count = 0;
    for (const auto &line : drawing.lines) {
        const Affine &m = line.matrix;
        std::vector<Point> points{m.at(line.path.front().from)};
        // The matrix norm bounds how a local arc length can grow on the bed.
        const double gain = std::sqrt(m.a * fit_x * m.a * fit_x + m.b * fit_y * m.b * fit_y + m.c * fit_x * m.c * fit_x + m.d * fit_y * m.d * fit_y);
        for (const Segment &one : line.path) {
            const double steps = one.curve.kind ? std::max(1.0, std::ceil(one.length * gain / .25)) : 1;
            if (!(static_cast<double>(count + points.size()) + steps <= 100000)) fail("simplify curves to fewer than 100,000 sampled vertices.");
            std::unique_ptr<Measure> measure;
            if (steps > 1) measure = std::make_unique<Measure>(one.curve);
            const int n = static_cast<int>(steps);
            for (int k = 1; k <= n; ++k) points.push_back(m.at(one.at(measure.get(), k == n ? 1 : static_cast<double>(k) / n)));
        }
        count += points.size();
        paths.push_back(std::move(points));
    }
    // Fitted to the final, sampled extent, so that the size asked for is exact.
    Extent extent;
    for (const auto &path : paths)
        for (const Point &p : path) extent.add(p);
    if ((place.physical || page.slice) && (extent.left < -1e-6 || extent.top < -1e-6 || extent.right > page.width + 1e-6 || extent.bottom > page.height + 1e-6))
        fail("geometry extends beyond the original page. Expand the page or fit the artwork to a box.");
    const double sx = width / extent.width(), sy = height / extent.height();
    Json out = Json::array();
    for (const auto &path : paths) {
        Json line = Json::array();
        for (const Point &p : path) {
            const double px = place.physical ? x + p[0] : x + (p[0] - extent.left) * sx, py = place.physical ? y + page.height - p[1] : y + (extent.bottom - p[1]) * sy;
            if (!(px >= -1e-7 && py >= -1e-7 && px <= place.bed[0] + 1e-7 && py <= place.bed[1] + 1e-7))
                fail("imported artwork exceeds the work area. Change the placement, work area or sizing mode.");
            line.push_back(Json::array({Json(px), Json(py)}));
        }
        out.push_back(std::move(line));
    }
    return out;
}

std::string svg_text(const Json &objects, double width, double height) {
    if (objects.empty()) throw ValueError("Add artwork first");
    const std::string w = number_text(width), h = number_text(height);
    std::string out = "<svg xmlns=\"" + std::string(kSvg) + "\" width=\"" + w + "mm\" height=\"" + h + "mm\" viewBox=\"0 0 " + w + " " + h + "\">";
    for (const Json &object : objects)
        for (const Json &path : object.at("paths")) {
            out += "<polyline fill=\"none\" stroke=\"black\" stroke-width=\"0.1\" points=\"";
            for (size_t i = 0; i < path.size(); ++i)
                out += (i ? " " : "") + number_text(path.at(i).at(0).get<double>()) + "," + number_text(height - path.at(i).at(1).get<double>());
            out += "\"/>";
        }
    return out + "</svg>";
}

}  // namespace files
}  // namespace desktop
}  // namespace kerfkite
