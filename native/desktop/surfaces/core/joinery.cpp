#include "joinery.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>

#include "kerfkite/polygon_command.hpp"

namespace kerfkite {
namespace desktop {
namespace surfaces {

namespace {

constexpr double kEps = 1e-9;

double length(const Point &a, const Point &b) { return std::hypot(a[0] - b[0], a[1] - b[1]); }
bool finite(const Point &p) { return std::isfinite(p[0]) && std::isfinite(p[1]); }
bool closed(const Path &path) {
    return path.size() > 3 && std::fabs(path.front()[0] - path.back()[0]) < 1e-6 && std::fabs(path.front()[1] - path.back()[1]) < 1e-6;
}

bool within(const Point &p, const Path &path) {
    bool in = false;
    for (size_t k = 0; k + 1 < path.size(); ++k) {
        const Point &a = path[k], &b = path[k + 1];
        if ((a[1] > p[1]) != (b[1] > p[1]) && p[0] < a[0] + (p[1] - a[1]) * (b[0] - a[0]) / (b[1] - a[1])) in = !in;
    }
    return in;
}

// The corners of a closed outline: without the closing point, and without repeated points, which have no direction.
Path ring(const Path &path) {
    if (path.size() < 4) refuse("A closed outline needs at least three corners");
    for (const Point &p : path)
        if (!finite(p)) refuse("The outline has invalid coordinates");
    if (std::fabs(path.front()[0] - path.back()[0]) > 1e-6 || std::fabs(path.front()[1] - path.back()[1]) > 1e-6) refuse("Dog-bones need closed outlines");
    Path out;
    for (size_t i = 0; i + 1 < path.size(); ++i)
        if (out.empty() || length(path[i], out.back()) > 1e-7) out.push_back(path[i]);
    if (out.size() > 1 && length(out.front(), out.back()) <= 1e-7) out.pop_back();
    if (out.size() < 3) refuse("A closed outline needs at least three corners");
    return out;
}

double area_of(const Path &points) {
    double sum = 0;
    for (size_t i = 0; i < points.size(); ++i) {
        const Point &p = points[i], &q = points[(i + 1) % points.size()];
        sum += p[0] * q[1] - q[0] * p[1];
    }
    return sum / 2;
}

void check_sheet(double width, double height, double gap) {
    for (const double v : {width, height})
        if (!(v > 0 && v <= 10000)) refuse("Set a valid sheet size first");
    if (!(gap >= 0 && gap <= 100)) refuse("The gap between parts must be between 0 and 100 mm");
}

// The cells a part takes when it is turned, as rows of bits, with half the gap all round.
struct Mask {
    std::vector<std::vector<uint32_t>> rows;
    int w = 0, h = 0;
    double bw = 0, bh = 0, x = 0, y = 0, c = 1, s = 0, angle = 0;
    long long cells = 0;
};

class Sheet {
public:
    Sheet(double width, double height, double gap, double cell)
        : width_(width), height_(height), cell_(cell), grow_(static_cast<int>(std::ceil(gap / 2 / cell - 1e-9))) {
        const int w = static_cast<int>(std::ceil(width / cell - 1e-9)) + 2 * grow_, h = static_cast<int>(std::ceil(height / cell - 1e-9)) + 2 * grow_;
        rows_.assign(static_cast<size_t>(h), std::vector<uint32_t>(static_cast<size_t>((w >> 5) + 2), 0));
    }
    std::unique_ptr<Mask> mask(const Paths &paths, double angle) const;
    bool clear(const Mask &m, int ix, int iy) const {
        const int shift = ix & 31;
        const size_t base = static_cast<size_t>(ix >> 5);
        for (int j = 0; j < m.h; ++j) {
            const auto &row = m.rows[static_cast<size_t>(j)], &line = rows_[static_cast<size_t>(iy + j)];
            for (size_t k = 0; k < row.size(); ++k) {
                const uint32_t bits = row[k];
                if (!bits) continue;
                if (line[base + k] & (bits << shift)) return false;
                if (shift && (line[base + k + 1] & (bits >> (32 - shift)))) return false;
            }
        }
        return true;
    }
    void take(const Mask &m, int ix, int iy) {
        const int shift = ix & 31;
        const size_t base = static_cast<size_t>(ix >> 5);
        for (int j = 0; j < m.h; ++j) {
            const auto &row = m.rows[static_cast<size_t>(j)];
            auto &line = rows_[static_cast<size_t>(iy + j)];
            for (size_t k = 0; k < row.size(); ++k) {
                if (!row[k]) continue;
                line[base + k] |= row[k] << shift;
                if (shift) line[base + k + 1] |= row[k] >> (32 - shift);
            }
        }
    }

private:
    double width_, height_, cell_;
    int grow_;
    std::vector<std::vector<uint32_t>> rows_;
};

std::unique_ptr<Mask> Sheet::mask(const Paths &paths, double angle) const {
    auto m = std::make_unique<Mask>();
    m->angle = angle;
    if (std::fmod(angle, 90) == 0) {
        static const double c[] = {1, 0, -1, 0}, s[] = {0, 1, 0, -1};
        const size_t quarter = static_cast<size_t>(angle / 90);
        m->c = c[quarter];
        m->s = s[quarter];
    } else {
        m->c = std::cos(angle * kPi / 180);
        m->s = std::sin(angle * kPi / 180);
    }
    Paths turned = paths;
    for (Path &path : turned)
        for (Point &p : path) p = {m->c * p[0] - m->s * p[1], m->s * p[0] + m->c * p[1]};
    const Extent box = bounds(turned);
    m->x = box[0];
    m->y = box[1];
    m->bw = box[2] - box[0];
    m->bh = box[3] - box[1];
    if (m->bw > width_ + kEps || m->bh > height_ + kEps) return nullptr;
    const int w = m->w = std::max(1, static_cast<int>(std::ceil(m->bw / cell_ - 1e-9))) + 2 * grow_;
    const int h = m->h = std::max(1, static_cast<int>(std::ceil(m->bh / cell_ - 1e-9))) + 2 * grow_;
    std::vector<uint8_t> raw(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
    const auto at = [w](int i, int j) { return static_cast<size_t>(j) * static_cast<size_t>(w) + static_cast<size_t>(i); };
    const auto mark = [&](int i, int j) {
        i = std::min(w - grow_ - 1, std::max(grow_, i + grow_));
        j = std::min(h - grow_ - 1, std::max(grow_, j + grow_));
        raw[at(i, j)] = 1;
    };
    const auto cell = [](double v) { return static_cast<int>(std::floor(v)); };
    for (Path &q : turned) {
        for (Point &p : q) p = {(p[0] - m->x) / cell_, (p[1] - m->y) / cell_};
        // Every cell an edge passes through.
        for (size_t k = 0; k + 1 < q.size(); ++k) {
            Point a = q[k], b = q[k + 1];
            if (a[0] > b[0]) std::swap(a, b);
            for (int i = cell(a[0]); i <= cell(b[0]); ++i) {
                double from = 0, to = 1;
                if (b[0] - a[0] > 1e-12) {
                    from = (std::max(a[0], double(i)) - a[0]) / (b[0] - a[0]);
                    to = (std::min(b[0], double(i + 1)) - a[0]) / (b[0] - a[0]);
                }
                const double ya = a[1] + (b[1] - a[1]) * from, yb = a[1] + (b[1] - a[1]) * to;
                for (int j = cell(std::min(ya, yb)); j <= cell(std::max(ya, yb)); ++j) mark(i, j);
            }
        }
        // The inside of a closed outline, by the rows through the cells' centres.
        const size_t n = q.size() - 1;
        if (n < 3 || std::fabs(q[0][0] - q[n][0]) > 1e-6 / cell_ || std::fabs(q[0][1] - q[n][1]) > 1e-6 / cell_) continue;
        std::vector<double> cuts;
        for (int j = 0; j < h - 2 * grow_; ++j) {
            const double y = j + 0.5;
            cuts.clear();
            for (size_t k = 0; k < n; ++k) {
                const Point &a = q[k], &b = q[k + 1];
                if ((a[1] > y) != (b[1] > y)) cuts.push_back(a[0] + (y - a[1]) * (b[0] - a[0]) / (b[1] - a[1]));
            }
            std::sort(cuts.begin(), cuts.end());
            for (size_t k = 0; k + 1 < cuts.size(); k += 2)
                for (int i = cell(cuts[k]); i <= cell(cuts[k + 1]); ++i) mark(i, j);
        }
    }
    if (grow_) {  // half the gap all round: along the rows, then along the columns
        std::vector<uint8_t> wide(raw.size(), 0);
        for (int j = 0; j < h; ++j)
            for (int i = 0; i < w; ++i)
                if (raw[at(i, j)])
                    for (int d = -grow_; d <= grow_; ++d) wide[at(i + d, j)] = 1;
        std::fill(raw.begin(), raw.end(), uint8_t{0});
        for (int j = 0; j < h; ++j)
            for (int i = 0; i < w; ++i)
                if (wide[at(i, j)])
                    for (int d = -grow_; d <= grow_; ++d) raw[at(i, j + d)] = 1;
    }
    for (int j = 0; j < h; ++j) {
        std::vector<uint32_t> row(static_cast<size_t>((w >> 5) + 1), 0);
        for (int i = 0; i < w; ++i)
            if (raw[at(i, j)]) {
                row[static_cast<size_t>(i >> 5)] |= uint32_t{1} << (i & 31);
                ++m->cells;
            }
        m->rows.push_back(std::move(row));
    }
    return m;
}

}  // namespace

double signed_area(const Path &path) { return area_of(ring(path)); }

// A dog-bone at each corner a round cutter cannot reach: a circle whose edge passes through the corner, centred on
// its bisector, so that a square-cornered mating part seats fully. Inside an outline those are its convex corners;
// round a part they are the ones that turn into it.
Dogbones dogbone(const Path &path, double radius, const DogboneOptions &options) {
    if (options.side != "inside" && options.side != "outside") refuse("Choose whether the cutter is inside or outside the outline");
    if (!(radius >= 0.05 && radius <= 50)) refuse("Dog-bone radius must be between 0.05 and 50 mm");
    const Path points = ring(path);
    const size_t n = points.size();
    const bool ccw = area_of(points) > 0;
    Dogbones out;
    for (size_t i = 0; i < n; ++i) {
        const Point &p = points[i], &a = points[(i + n - 1) % n], &b = points[(i + 1) % n];
        const double la = length(a, p), lb = length(b, p);
        const Point u1{(a[0] - p[0]) / la, (a[1] - p[1]) / la}, u2{(b[0] - p[0]) / lb, (b[1] - p[1]) / lb};
        const double turn = (p[0] - a[0]) * (b[1] - p[1]) - (p[1] - a[1]) * (b[0] - p[0]);  // above zero: a left turn
        const bool convex = ccw ? turn > kEps : turn < -kEps;
        const bool wanted = options.side == "inside" ? convex : (!convex && std::fabs(turn) > kEps);
        const double wedge = std::acos(std::max(-1.0, std::min(1.0, u1[0] * u2[0] + u1[1] * u2[1]))) * 180 / kPi;  // the angle the cutter sits in
        if (!wanted || wedge < options.min_angle || wedge > options.max_angle) {
            out.path.push_back(p);
            continue;
        }
        const double reach = 2 * radius * std::cos(wedge * kPi / 360);
        // The relief may take at most half of each edge, so that reliefs at both ends of an edge cannot meet.
        if (reach > la / 2 + kEps || reach > lb / 2 + kEps) {
            out.path.push_back(p);
            ++out.skipped;
            continue;
        }
        const Point bisector{u1[0] + u2[0], u1[1] + u2[1]};
        const double bl = std::hypot(bisector[0], bisector[1]);
        const Point c{p[0] + bisector[0] / bl * radius, p[1] + bisector[1] / bl * radius};
        const Point start{p[0] + u1[0] * reach, p[1] + u1[1] * reach}, end{p[0] + u2[0] * reach, p[1] + u2[1] * reach};
        const auto angle = [&c](const Point &q) { return std::atan2(q[1] - c[1], q[0] - c[0]); };
        const auto arc = [&](const Point &from, const Point &to) {
            const double first = angle(from);
            double delta = angle(to) - first;
            while (delta > kPi) delta -= 2 * kPi;
            while (delta < -kPi) delta += 2 * kPi;
            const int count = std::max(2, static_cast<int>(std::ceil(std::fabs(delta) / (kPi / 2) * options.steps - 1e-9)));
            for (int k = 1; k < count; ++k)
                out.path.push_back({c[0] + radius * std::cos(first + delta * k / count), c[1] + radius * std::sin(first + delta * k / count)});
        };
        out.path.push_back(start);
        arc(start, p);
        out.path.push_back(p);
        arc(p, end);
        out.path.push_back(end);
        ++out.corners;
    }
    out.path.push_back(Point(out.path.front()));
    return out;
}

Nested nest(const std::vector<Point> &sizes, double width, double height, double gap, bool rotate) {
    if (sizes.empty() || sizes.size() > 500) refuse("Choose 1 to 500 parts to nest");
    check_sheet(width, height, gap);
    std::vector<Place> items;
    for (size_t i = 0; i < sizes.size(); ++i) {
        const Point &size = sizes[i];
        if (!finite(size) || size[0] < 0 || size[1] < 0) refuse("A part has no size");
        Place item;
        item.index = i;
        item.w = size[0];
        item.h = size[1];
        // Lie parts down, which packs rows tighter.
        if (rotate && ((item.w > width && item.h <= width) || (item.h > item.w && item.h <= width && item.w <= height))) {
            std::swap(item.w, item.h);
            item.turned = true;
        }
        if (item.w > width + kEps || item.h > height + kEps)
            refuse("Part " + std::to_string(i + 1) + " (" + fixed(size[0], 1) + " × " + fixed(size[1], 1) + " mm) is larger than the sheet");
        items.push_back(item);
    }
    std::stable_sort(items.begin(), items.end(), [](const Place &a, const Place &b) { return a.h != b.h ? a.h > b.h : a.w > b.w; });
    Nested out;
    double x = 0, y = 0, row = 0;
    for (Place &item : items) {
        if (x > 0 && x + item.w > width + kEps) {
            x = 0;
            y += row + gap;
            row = 0;
        }
        if (y + item.h > height + kEps) refuse("The parts do not fit the sheet with this gap; use a larger sheet or nest fewer parts");
        item.x = x;
        item.y = y;
        x += item.w + gap;
        row = std::max(row, item.h);
        out.used = {std::max(out.used[0], item.x + item.w), std::max(out.used[1], item.y + item.h)};
    }
    std::sort(items.begin(), items.end(), [](const Place &a, const Place &b) { return a.index < b.index; });
    out.places = std::move(items);
    return out;
}

// Each part is drawn onto a grid of small cells, every cell it touches being taken, so that two parts whose cells do
// not overlap are at least the gap apart. Largest first, each at the lowest then leftmost place where it fits, in the
// turn that ends lowest on the sheet. A closed outline is solid: nothing is placed in a part's holes.
Nested nest_shapes(const std::vector<Part> &parts, double width, double height, double gap, double step, double cell) {
    if (parts.empty() || parts.size() > 200) refuse("Choose 1 to 200 parts to nest");
    check_sheet(width, height, gap);
    if (step != 0 && !(step >= 5 && step <= 180 && std::fabs(360 / step - std::round(360 / step)) < 1e-9))
        refuse("Turn parts by quarter turns, or by a step from 5 to 180 degrees that divides a full turn");
    if (cell == 0) cell = std::max(0.25, std::max(width, height) / 400);
    if (!(cell >= 0.05 && cell <= 50)) refuse("The nesting grid must be between 0.05 and 50 mm");
    std::vector<double> angles;
    const int turns = step == 0 ? 1 : static_cast<int>(std::lround(360 / step));
    for (int k = 0; k < turns; ++k) angles.push_back(k * step);
    size_t count = 0;
    for (size_t i = 0; i < parts.size(); ++i) {
        const std::string part = "Part " + std::to_string(i + 1);
        if (parts[i].paths.empty()) refuse(part + " has no outline");
        for (const Path &path : parts[i].paths) {
            if (path.size() < 2) refuse(part + " has a path with fewer than two points");
            if (!std::all_of(path.begin(), path.end(), finite)) refuse(part + " has invalid coordinates");
            if ((count += path.size()) > 200000) refuse("Simplify the artwork before nesting it");
        }
    }
    Sheet sheet(width, height, gap, cell);
    struct Turn {
        size_t index;
        double size;
    };
    std::vector<Turn> order;
    for (size_t i = 0; i < parts.size(); ++i) {
        std::unique_ptr<Mask> first;
        for (size_t k = 0; !first && k < (parts[i].fixed ? 1 : angles.size()); ++k) first = sheet.mask(parts[i].paths, angles[k]);
        order.push_back({i, first ? static_cast<double>(first->cells) : HUGE_VAL});
    }
    std::stable_sort(order.begin(), order.end(), [](const Turn &a, const Turn &b) { return a.size > b.size; });
    Nested out;
    out.cell = cell;
    for (const Turn &turn : order) {
        const Part &part = parts[turn.index];
        std::unique_ptr<Mask> best;
        int at_x = 0, at_y = 0;
        double top = 0, right = 0;
        bool fits = false;
        for (const double angle : part.fixed ? std::vector<double>{0} : angles) {
            std::unique_ptr<Mask> m = sheet.mask(part.paths, angle);
            if (!m) continue;
            fits = true;
            // The part's own outline has to lie on the sheet; its halo may hang over the edge.
            const int last_x = static_cast<int>(std::floor((width - m->bw) / cell + 1e-9)),
                      last_y = static_cast<int>(std::floor((height - m->bh) / cell + 1e-9));
            bool found = false;
            for (int iy = 0; iy <= last_y && !found; ++iy) {
                const double here = iy * cell + m->bh;
                if (best && here > top + 1e-9) break;
                for (int ix = 0; ix <= last_x && !found; ++ix) {
                    if (!sheet.clear(*m, ix, iy)) continue;
                    found = true;
                    const double side = ix * cell + m->bw;
                    if (best && !(here < top - 1e-9 || (std::fabs(here - top) <= 1e-9 && side < right - 1e-9))) continue;
                    best = std::move(m);
                    at_x = ix;
                    at_y = iy;
                    top = here;
                    right = side;
                    break;
                }
            }
        }
        if (!fits) refuse("Part " + std::to_string(turn.index + 1) + " is larger than the sheet");
        if (!best) refuse("The parts do not fit the sheet with this gap; use a larger sheet, a smaller gap or nest fewer parts");
        sheet.take(*best, at_x, at_y);
        Place place;
        place.index = turn.index;
        place.angle = best->angle;
        place.x = at_x * cell;
        place.y = at_y * cell;
        place.w = best->bw;
        place.h = best->bh;
        place.transform = {best->c, best->s, place.x - best->x, place.y - best->y};
        out.used = {std::max(out.used[0], place.x + place.w), std::max(out.used[1], place.y + place.h)};
        out.places.push_back(place);
    }
    std::sort(out.places.begin(), out.places.end(), [](const Place &a, const Place &b) { return a.index < b.index; });
    return out;
}

// The pocket is carved to its depth from the stock top. The plug's outline is carved `start` below the top of its own
// stock, which is how far the plug goes in, and `above` deeper than that, which is left standing out of the work.
// V-carving stays one sampling step short of the wall it carves towards, so the pocket's wall stands that much proud;
// the plug's outline is carved that much deeper to let it down to where it was meant to sit.
VInlay v_inlay(double angle, double v_diameter, double depth, double start, double above, double resolution) {
    const auto check = [](double v, double low, double high, const char *what) {
        if (!(v >= low && v <= high)) refuse(std::string(what) + " must be between " + plain(low) + " and " + plain(high));
    };
    check(angle, 10, 170, "V-bit angle");
    check(v_diameter, 1, 100, "V-bit diameter");
    check(depth, .5, 25, "Pocket depth");
    check(start, .2, 25, "The depth the plug goes in by");
    check(above, .2, 25, "The height left above the surface");
    check(resolution, .1, 1, "V detail sampling");
    if (start > depth - .1 + 1e-9) refuse("The plug must go in at least 0.1 mm less than the pocket depth, to leave a gap for glue");
    VInlay out;
    out.slope = std::tan(angle * kPi / 360);
    out.resolution = resolution;
    out.plug_start = rounded(start + resolution / out.slope, 3);
    out.plug_depth = rounded(out.plug_start + above, 3);
    // The bit is as wide as its depth allows: at the stock top it must not be wider than itself.
    const double deepest = std::max(depth, out.plug_depth), need = 2 * deepest * out.slope;
    if (need > v_diameter + 1e-9)
        refuse("A " + plain(angle) + "° V-bit cutting " + fixed(deepest, 2) + " mm deep is " + fixed(need, 2) +
               " mm wide at the top: use a wider bit, a smaller angle or shallower depths");
    if (out.plug_depth > 50) refuse("The plug would be carved more than 50 mm deep");
    out.glue = depth - start;
    // The flat clearing keeps a sampling step clear of where the sloping walls end, as the carves do.
    out.pocket_inset = depth * out.slope + resolution;
    out.plug_outset = above * out.slope + resolution;
    return out;
}

Paths offset(const Paths &paths, double distance) {
    // /api/geometry's offset, by the same kernel.
    Json request = Json::object();
    request["op"] = "compose";
    request["paths"] = json_of(paths);
    const Json region = polygon_call("polygon", request);
    Json rings = Json::array();
    for (const Json &polygon : region.at("polygons")) {
        rings.push_back(polygon.at("shell"));
        for (const Json &hole : polygon.at("holes")) rings.push_back(hole);
    }
    request = Json::object();
    request["op"] = "offset";
    request["rings"] = std::move(rings);
    request["distance"] = distance;
    request["segments"] = 32;
    request["outlines"] = true;
    Paths out = paths_of(polygon_call("polygon", request).at("outlines"));
    if (out.empty()) refuse("Operation produced empty geometry");
    return out;
}

double tool_radius(const Json &settings) {
    const double diameter = number(settings, "tool_diameter");
    return diameter != 0 ? diameter / 2 : 1.5875;
}

double relief_radius(const Json &settings) { return std::ceil((tool_radius(settings) + .05) * 100 - 1e-9) / 100; }

Change add_dogbones(const Drawing &drawing, const std::string &side, double radius) {
    const Json &object = chosen(drawing);
    if (radius < tool_radius(drawing.settings) - 1e-9)
        refuse("The relief radius must be at least the cutter's radius, " + fixed(tool_radius(drawing.settings), 3) + " mm");
    int corners = 0, skipped = 0;
    if (side != "inside" && side != "outside") refuse("Choose whether the cutter is inside or outside the outline");
    const Paths drawn = paths_of(object.at("paths"));
    Paths paths = drawn;
    for (size_t i = 0; i < paths.size(); ++i) {
        Path &path = paths[i];
        if (!closed(path)) continue;
        // The cutter that goes round a part runs inside its holes, and the one that clears a pocket goes round its islands.
        bool hole = false;
        for (size_t k = 0; k < drawn.size(); ++k)
            if (k != i && closed(drawn[k]) && within(path[0], drawn[k])) hole = !hole;
        DogboneOptions options;
        options.side = (side == "inside") != hole ? "inside" : "outside";
        Dogbones made = dogbone(path, radius, options);
        corners += made.corners;
        skipped += made.skipped;
        path = std::move(made.path);
    }
    if (!corners)
        refuse(skipped ? "The edges at the corners are too short for a relief of this radius"
                       : "No corner of this outline needs a dog-bone for a cutter on that side");
    Change out{drawing.objects, drawing.selected, "", "", Json::object()};
    Json &next = out.objects.at(static_cast<size_t>(drawing.selected));
    // The outline is now drawn geometry: parameters that would regenerate the plain shape are dropped.
    next.erase("shape");
    next.erase("gear");
    const std::string suffix = " · dog-bones";
    std::string name = words(object, "name");
    if (name.size() >= suffix.size() && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0) name.resize(name.size() - suffix.size());
    next["name"] = name + suffix;
    next["paths"] = json_of(paths);
    out.message = std::to_string(corners) + " dog-bone corners added" +
                  (skipped ? "; " + std::to_string(skipped) + " corners have edges too short for one" : "") + ". Generate a new preview.";
    return out;
}

namespace {

Json own_object(const Drawing &drawing, const std::string &name, const Paths &paths, const char *operation) {
    Json out = Json::object();
    out["designLayerId"] = drawing.layer;
    out["name"] = name;
    out["paths"] = json_of(paths);
    Json own = own_settings(drawing.settings);
    own["mode"] = "router";
    own["operation"] = operation;
    out["operationSettings"] = std::move(own);
    return out;
}

Change add_v_inlay(const Drawing &drawing, const InlayRequest &ask, const std::string &name, const Paths &paths) {
    const double tool = ask.tool, detail = number(drawing.settings, "v_resolution");
    // Fine sampling for both carves: the walls have to meet.
    const double resolution = std::max(.1, std::min(detail != 0 ? detail : .2, .2));
    const VInlay size = v_inlay(ask.angle, ask.v_diameter, ask.depth, ask.start, ask.above, resolution);
    // Only a floor too narrow for the cutter is no floor.
    const auto left = [](const Paths &from, double distance) {
        try {
            return offset(from, distance);
        } catch (const ValueError &e) {
            if (std::string(e.what()).find("empty geometry") == std::string::npos) throw;
            return Paths();
        }
    };
    // The plug is the shape seen from the back: mirrored left to right, beside the shape, inside a border that
    // bounds the stock cut away round it.
    const Extent b = bounds(paths);
    const double margin = size.plug_outset + tool * 1.5 + 1, shift = b[2] - b[0] + 2 * margin + 4;
    Paths mirrored = paths;
    for (Path &path : mirrored) {
        for (Point &p : path) p[0] = b[0] + b[2] - p[0] + shift;
        std::reverse(path.begin(), path.end());
    }
    const Path border{{b[0] + shift - margin, b[1] - margin},
                      {b[2] + shift + margin, b[1] - margin},
                      {b[2] + shift + margin, b[3] + margin},
                      {b[0] + shift - margin, b[3] + margin},
                      {b[0] + shift - margin, b[1] - margin}};
    if (border[1][0] > number(drawing.settings, "width") || border[2][1] > number(drawing.settings, "height") || border[0][1] < 0)
        refuse("There is no room beside the shape for the plug and its border; move the shape or enlarge the work area");
    // What is left flat: the pocket's floor inside the sloping walls, and the plug's surround outside them.
    const Paths floor = left(paths, -size.pocket_inset);
    const bool floor_fits = !floor.empty() && !left(floor, -tool / 2).empty();
    Paths surround = offset(mirrored, size.plug_outset);  // without it the plug itself is cleared away
    ToolNumbers numbers(drawing.objects);
    const int v_number = numbers.next(), flat_number = numbers.next();
    const double given = number(drawing.settings, "step"), step = std::min(given != 0 ? given : 1, 10.0);
    const auto carve = [&](const char *what, const Paths &outlines, double total) {
        Json made = own_object(drawing, what + name, outlines, "vcarve");
        Json &own = made["operationSettings"];
        own["depth"] = total;
        own["step"] = std::min(step, total);
        own["tool_diameter"] = ask.v_diameter;
        own["v_angle"] = ask.angle;
        own["v_resolution"] = resolution;
        own["tool_id"] = v_number;
        own["tool_name"] = "V-bit · " + plain(ask.angle) + "° " + plain(ask.v_diameter) + " mm";
        own["tool_shape"] = "v";
        return made;
    };
    const auto clear = [&](const char *what, const Paths &outlines, double total) {
        Json made = own_object(drawing, what + name, outlines, "pocket");
        Json &own = made["operationSettings"];
        own["depth"] = total;
        own["step"] = std::min(step, total);
        own["tool_diameter"] = tool;
        own["stepover"] = std::min(tool / 2, std::max(.1, rounded(tool * .4, 3)));
        own["tool_id"] = flat_number;
        own["tool_name"] = "Clearing · " + plain(tool) + " mm flat";
        own["tool_shape"] = "flat";
        return made;
    };
    Change out{drawing.objects, -1, "", "", Json::object()};
    if (floor_fits) out.objects.push_back(clear("V inlay pocket · clear · ", floor, ask.depth));
    out.objects.push_back(carve("V inlay pocket · carve · ", paths, ask.depth));
    surround.insert(surround.begin(), border);
    out.objects.push_back(clear("V inlay plug · clear · ", surround, size.plug_depth));
    mirrored.insert(mirrored.begin(), border);
    Json plug = carve("V inlay plug · carve · ", mirrored, size.plug_depth);
    plug["operationSettings"]["v_start_depth"] = size.plug_start;
    out.objects.push_back(std::move(plug));
    out.selected = static_cast<int>(out.objects.size()) - 1;
    out.message =
        "V inlay added: a pocket " + plain(ask.depth) + " mm deep and a mirrored plug that goes in " + plain(ask.start) + " mm, leaving " +
        fixed(size.glue, 2) + " mm for glue under it and " + plain(ask.above) + " mm standing out to cut away." +
        (floor_fits ? "" : " The pocket is too narrow for the clearing cutter, so the V-bit cuts all of it.") +
        " The clearing and carving use different cutters: use Manual tool changes for a file for each. The original shape is unchanged: turn its output off if "
        "it should not be cut.";
    return out;
}

}  // namespace

Change add_inlay(const Drawing &drawing, const InlayRequest &ask) {
    const Json &object = chosen(drawing);
    const double tool = ask.tool;
    if (!(tool >= .1 && tool <= 50)) refuse("Cutter diameter must be between 0.1 and 50 mm");
    const Paths paths = paths_of(object.at("paths"));
    if (!std::all_of(paths.begin(), paths.end(), closed)) refuse("An inlay needs closed outlines");
    const std::string name = words(object, "name");
    if (ask.v) return add_v_inlay(drawing, ask, name, paths);
    if (!(ask.clearance >= 0 && ask.clearance <= 2)) refuse("Clearance must be between 0 and 2 mm");
    // The cutter that goes round the plug leaves a radius where the shape turns in, and cannot part two walls nearer than
    // itself: the pocket has to give way there, or the plug does not go in.
    const auto area = [](const Paths &rings) {
        double sum = 0;
        for (const Path &path : rings) sum += area_of(path);
        return std::fabs(sum);
    };
    const Paths filled = offset(offset(paths, tool / 2), -tool / 2);
    const bool gives = area(filled) - area(offset(paths, 0)) > .002 * tool * tool / 4;
    const Paths &shape = gives ? filled : paths;
    // What the cutter can reach inside the shape, then smaller by the clearance: the plug that fits the pocket.
    const Paths reach = offset(shape, -tool / 2);
    const double grown = tool / 2 - ask.clearance;
    Paths plug = grown > 1e-9 ? offset(reach, grown) : reach;
    const Extent b = bounds(paths);
    const double shift = b[2] - b[0] + tool * 2 + 4;
    for (Path &path : plug)
        for (Point &p : path) p[0] += shift;
    if (bounds(plug)[2] > number(drawing.settings, "width"))
        refuse("There is no room beside the shape for the plug; move the shape left or widen the work area");
    Change out{drawing.objects, -1, "", "", Json::object()};
    Json pocket = own_object(drawing, "Inlay pocket · " + name, shape, "pocket"), other = own_object(drawing, "Inlay plug · " + name, plug, "outside");
    pocket["operationSettings"]["tool_diameter"] = tool;
    other["operationSettings"]["tool_diameter"] = tool;
    out.objects.push_back(std::move(pocket));
    out.objects.push_back(std::move(other));
    out.selected = static_cast<int>(out.objects.size()) - 1;
    out.message =
        "Pocket and plug added with their own operations. Set the pocket depth and a plug depth a little greater, then preview. The original shape is "
        "unchanged: turn its "
        "output off if it should not be cut." +
        std::string(gives ? " Where the shape turns in, the pocket is rounded to the cutter as the plug will be." : "");
    return out;
}

Change nest_objects(const Drawing &drawing, double gap, double margin, double step) {
    if (!(margin >= 0 && margin <= 100)) refuse("The margin must be between 0 and 100 mm");
    std::vector<size_t> indexes;
    std::vector<Part> parts;
    double cutter = 0;  // the widest that goes round the outside of a part
    for (size_t i = 0; i < drawing.objects.size(); ++i) {
        const Json &object = drawing.objects.at(i);
        const Json *output = member(object, "output");
        if (output && output->is_boolean() && !output->get<bool>()) continue;
        indexes.push_back(i);
        const Json *own = member(object, "operationSettings");
        const Json &settings = own && own->is_object() ? *own : drawing.settings;
        if (words(settings, "mode") == "router" && words(settings, "operation") == "outside") cutter = std::max(cutter, 2 * tool_radius(settings));
        // A relief or a path with its own depths keeps its direction: its rows are tied to the surface they follow.
        const auto has = [&object](const char *name) {
            const Json *found = member(object, name);
            return found && !found->is_null();
        };
        parts.push_back({paths_of(object.at("paths")), has("surface") || has("depths") || has("powers")});
    }
    if (indexes.empty()) refuse("There are no objects with output on to nest");
    const Nested nested = nest_shapes(parts, number(drawing.settings, "width") - 2 * margin, number(drawing.settings, "height") - 2 * margin, gap, step);
    Change out{drawing.objects, drawing.selected, "", "", Json::object()};
    int turned = 0;
    for (const Place &place : nested.places) {
        Json &object = out.objects.at(indexes[place.index]);
        const auto &[c, s, tx, ty] = place.transform;
        if (place.angle == 0) {
            object = moved(std::move(object), tx + margin, ty + margin);
            continue;
        }
        // A turned part is drawn geometry: the parameters that would regenerate it upright are dropped.
        for (const char *key : {"shape", "gear", "rotationPivot"}) object.erase(key);
        Paths paths = parts[place.index].paths;
        for (Path &path : paths)
            for (Point &p : path) p = {c * p[0] - s * p[1] + tx + margin, s * p[0] + c * p[1] + ty + margin};
        object["paths"] = json_of(paths);
        ++turned;
    }
    out.message = std::to_string(indexes.size()) + " parts nested in " + fixed(nested.used[0] + 2 * margin, 1) + " × " + fixed(nested.used[1] + 2 * margin, 1) +
                  " mm of the sheet" + (turned ? ", " + std::to_string(turned) + " of them turned" : "") + ". Generate a new preview." +
                  (indexes.size() > 1 && gap < cutter - 1e-9
                       ? " The cutter of " + plain(cutter) + " mm that goes round one part cuts into the next: nest again with a gap of at least " +
                             plain(cutter) + " mm."
                       : "");
    return out;
}

// ---- by name --------------------------------------------------------------------------------------------------

namespace {

Path path_of(const Json &path) { return paths_of(Json::array({path})).front(); }
Json none() { return Json::object(); }

double step_of(const Json &options) {
    const Json *turns = member(options, "turns");
    if (!turns || *turns == Json("quarter")) return 90;
    if (*turns == Json("none")) return 0;
    if (!turns->is_number() || turns->get<double>() == 0) refuse("Turn parts by quarter turns, or by a step from 5 to 180 degrees that divides a full turn");
    return turns->get<double>();
}

}  // namespace

void add_joinery_functions(Functions &made) {
    made["joinery.dogbone"] = [](const Json &with) {
        const Json given = with.size() > 2 ? with.at(2) : none();
        DogboneOptions options;
        options.side = words(given, "side", "inside");
        options.min_angle = number(given, "minAngle", 10);
        options.max_angle = number(given, "maxAngle", 170);
        options.steps = static_cast<int>(number(given, "steps", 12));
        if (!with.at(1).is_number()) refuse("Dog-bone radius must be between 0.05 and 50 mm");
        const Dogbones out = dogbone(path_of(with.at(0)), with.at(1).get<double>(), options);
        Json answer = Json::object();
        answer["path"] = json_of(out.path);
        answer["corners"] = out.corners;
        answer["skipped"] = out.skipped;
        return answer;
    };
    made["joinery.nest"] = [](const Json &with) {
        std::vector<Point> sizes;
        for (const Json &size : with.at(0)) sizes.push_back({number(size, "w", -1), number(size, "h", -1)});
        const Nested out = nest(sizes, with.at(1).get<double>(), with.at(2).get<double>(), with.size() > 3 ? with.at(3).get<double>() : 2,
                                with.size() > 4 && yes(with.at(4), "rotate"));
        Json answer = Json::object(), places = Json::array();
        for (const Place &p : out.places) places.push_back(Json{{"index", p.index}, {"x", p.x}, {"y", p.y}, {"w", p.w}, {"h", p.h}, {"turned", p.turned}});
        answer["placements"] = std::move(places);
        answer["used"] = Json(out.used);
        return answer;
    };
    made["joinery.nestShapes"] = [](const Json &with) {
        std::vector<Part> parts;
        for (const Json &part : with.at(0)) parts.push_back({member(part, "paths") ? paths_of(part.at("paths")) : Paths(), yes(part, "fixed")});
        const Json given = with.size() > 4 ? with.at(4) : none();
        const Nested out = nest_shapes(parts, with.at(1).get<double>(), with.at(2).get<double>(), with.size() > 3 ? with.at(3).get<double>() : 2,
                                       step_of(given), number(given, "cell"));
        Json answer = Json::object(), places = Json::array();
        for (const Place &p : out.places)
            places.push_back(Json{{"index", p.index}, {"angle", p.angle}, {"x", p.x}, {"y", p.y}, {"w", p.w}, {"h", p.h}, {"transform", Json(p.transform)}});
        answer["placements"] = std::move(places);
        answer["used"] = Json(out.used);
        answer["cell"] = out.cell;
        return answer;
    };
    made["joinery.vInlay"] = [](const Json &with) {
        const auto at = [&with](size_t i) { return with.at(i).get<double>(); };
        const VInlay v = v_inlay(at(0), at(1), at(2), at(3), at(4), with.size() > 5 ? at(5) : .2);
        return Json{{"slope", v.slope}, {"resolution", v.resolution},    {"plugStart", v.plug_start},  {"plugDepth", v.plug_depth},
                    {"glue", v.glue},   {"pocketInset", v.pocket_inset}, {"plugOutset", v.plug_outset}};
    };
    made["joinery.area"] = [](const Json &with) { return Json(signed_area(path_of(with.at(0)))); };
    // The panel's buttons: [drawing, the panel's fields by their names].
    made["joinery.dogboneApply"] = [](const Json &with) {
        return json_of(add_dogbones(drawing_of(with.at(0)), words(with.at(1), "dogboneSide"), number(with.at(1), "dogboneRadius")));
    };
    made["joinery.inlayMake"] = [](const Json &with) {
        const Json &f = with.at(1);
        InlayRequest ask;
        ask.v = words(f, "inlayKind") == "v";
        ask.tool = number(f, "inlayTool");
        ask.clearance = number(f, "inlayClearance");
        ask.angle = number(f, "inlayAngle");
        ask.v_diameter = number(f, "inlayVDiameter");
        ask.depth = number(f, "inlayDepth");
        ask.start = number(f, "inlayStart");
        ask.above = number(f, "inlayAbove");
        return json_of(add_inlay(drawing_of(with.at(0)), ask));
    };
    made["joinery.nestApply"] = [](const Json &with) {
        const Json &f = with.at(1);
        const std::string turns = words(f, "nestTurns");
        const double step = turns == "none" ? 0 : turns == "quarter" ? 90 : turns == "45" ? 45 : 15;
        return json_of(nest_objects(drawing_of(with.at(0)), number(f, "nestGap"), number(f, "nestMargin"), step));
    };
    made["joinery.reliefRadius"] = [](const Json &with) { return Json(relief_radius(with.at(0))); };
}

}  // namespace surfaces
}  // namespace desktop
}  // namespace kerfkite
