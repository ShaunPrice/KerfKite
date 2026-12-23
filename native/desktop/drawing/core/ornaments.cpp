#include "ornaments.hpp"

#include <algorithm>
#include <cmath>

#include "shapes.hpp"

namespace kerfkite {
namespace desktop {

namespace {

constexpr double kTurn = 2 * kPi;

Path bez(const Point &a, const Point &b, const Point &c, const Point &d, int n = 60) {
    Path out;
    for (int i = 0; i <= n; ++i) {
        const double t = static_cast<double>(i) / n, u = 1 - t;
        Point p{};
        for (size_t k = 0; k < 2; ++k) p[k] = u * u * u * a[k] + 3 * u * u * t * b[k] + 3 * u * t * t * c[k] + t * t * t * d[k];
        out.push_back(p);
    }
    return out;
}

Path mapped(const Path &path, double x, double y, double angle = 0, double scale = 1) {
    const double cosine = std::cos(angle), sine = std::sin(angle);
    Path out;
    for (const Point &p : path) out.push_back({x + scale * (p[0] * cosine - p[1] * sine), y + scale * (p[0] * sine + p[1] * cosine)});
    return out;
}

Paths mapped(const Paths &paths, double x, double y, double angle = 0, double scale = 1) {
    Paths out;
    for (const Path &path : paths) out.push_back(mapped(path, x, y, angle, scale));
    return out;
}

void add(Paths &to, Paths more) { std::move(more.begin(), more.end(), std::back_inserter(to)); }

Paths layered(const Paths &paths, const Motif &motif, double x, double y, double angle = 0) {
    Paths out = clipped(paths, mapped(motif.mask, x, y, angle));
    add(out, mapped(motif.paths, x, y, angle));
    return out;
}

Path scroll(double x, double y, double r, double angle = 0, double turn = 1.25) {
    Path out;
    for (int i = 0; i < 100; ++i) {
        const double t = i / 99.0, a = angle + t * kTurn * turn, radius = r * (1 - t) * .95 + .2;
        out.push_back({x + radius * std::cos(a), y + radius * std::sin(a)});
    }
    return out;
}

Paths grapes() {
    Paths paths{bez({0, 25}, {3, 20}, {0, 15}, {0, 11})};
    for (int row = 0; row < 5; ++row) {
        const int n = 5 - row;
        for (int column = 0; column < n; ++column) {
            const double x = (column - (n - 1) / 2.0) * 5.5 + (row % 2) * .7, y = 10 - row * 5;
            Path ring;
            for (int i = 0; i < 36; ++i) ring.push_back({x + 3.4 * std::cos(i * kTurn / 36), y + 3.4 * std::sin(i * kTurn / 36)});
            ring = closed(std::move(ring));
            paths = layered(paths, {ring, {ring, bez({x - 1.9, y + .8}, {x - 2, y + 2}, {x - .5, y + 2.4}, {x + .4, y + 2.2}, 10)}}, 0, 0);
        }
    }
    return paths;
}

Paths grape_vine() {
    Paths out = sprig(1);
    for (const double x : {28.0, 67.0}) add(out, mapped(grapes(), x, -18, 0, .7));
    return out;
}

Path ribbon(const Path &path, double width) {
    Path left, right;
    for (size_t i = 0; i < path.size(); ++i) {
        const Point a = path[i ? i - 1 : 0], b = path[std::min(path.size() - 1, i + 1)];
        const double dx = b[0] - a[0], dy = b[1] - a[1], between = std::hypot(dx, dy), length = between > 0 ? between : 1;
        const double t = static_cast<double>(i) / static_cast<double>(path.size() - 1), w = width * (.12 + .88 * std::sin(kPi * std::pow(t, .7)));
        left.push_back({path[i][0] - dy / length * w, path[i][1] + dx / length * w});
        right.push_back({path[i][0] + dy / length * w, path[i][1] - dx / length * w});
    }
    left.insert(left.end(), right.rbegin(), right.rend());
    return closed(std::move(left));
}

Motif silhouette(double length, double width) {
    Motif out = leaf(length, width);
    out.paths = {out.mask};
    return out;
}

Paths flourish(int style = 0) {
    const Path curl = scroll(30, 5, 9, 0, 1.15);
    Path stem = bez({-45, -3}, {-13, -25}, {9, 26}, curl[0], 80);
    stem.insert(stem.end(), curl.begin() + 1, curl.end());
    Paths p{ribbon(stem, 1.4)};
    if (style != 1) {
        Path turned;
        for (const Point &q : p[0]) turned.push_back({-q[0], -q[1]});
        p.push_back(std::move(turned));
    }
    for (const int side : {-1, 1})
        for (int i = 0; i < 3; ++i)
            p = layered(p, silhouette(12 - i * 1.5, 3.1), side * (i * 6 - 2), i * 1.5 + 3, side > 0 ? .75 + i * .2 : kPi - .75 - i * .2);
    if (style == 2) p = layered(p, silhouette(18, 4), 0, 0, kPi / 2);
    return p;
}

Paths wreath(int style = 0) {
    Paths p;
    for (const int side : {-1, 1}) {
        Path stem;
        for (int i = 0; i <= 100; ++i) {
            const double a = -kPi * .44 + i / 100.0 * kPi * .86;
            stem.push_back({side * (12 + 28 * std::cos(a)), 36 * std::sin(a)});
        }
        p.push_back(stem);
        for (int i = 0; i < 11; ++i) {
            const Point at = stem[static_cast<size_t>(8 + i * 8)];
            const double a = -kPi * .44 + (8 + i * 8) / 100.0 * kPi * .86;
            for (const int sign : {-1, 1})
                p = layered(p, leaf(11, style ? 3.4 : 2.8), at[0], at[1], side > 0 ? a + kPi / 2 + sign * .6 : kPi - (a + kPi / 2 + sign * .6));
        }
    }
    return p;
}

Paths corner(int style = 0) {
    const Paths base = sprig(style);
    Paths out = mapped(base, 0, 0, 0, .7);
    add(out, mapped(base, 0, 0, kPi / 2, .7));
    add(out, mapped(flourish(style), 12, 12, kPi / 4, .36));
    return out;
}

Paths frame(int style = 0) {
    const Paths c = corner(style);
    Paths out = mapped(c, 0, 0, 0, .45);
    add(out, mapped(c, 100, 0, kPi / 2, .45));
    add(out, mapped(c, 100, 70, kPi, .45));
    add(out, mapped(c, 0, 70, -kPi / 2, .45));
    add(out, {{{35, 0}, {65, 0}}, {{100, 32}, {100, 38}}, {{35, 70}, {65, 70}}, {{0, 32}, {0, 38}}});
    return out;
}

}  // namespace

bool inside(const Point &p, const Path &polygon) {
    bool yes = false;
    for (size_t i = 0, j = polygon.size() - 1; i < polygon.size(); j = i++) {
        const Point &a = polygon[i], &b = polygon[j];
        if ((a[1] > p[1]) != (b[1] > p[1]) && p[0] < (b[0] - a[0]) * (p[1] - a[1]) / (b[1] - a[1]) + a[0]) yes = !yes;
    }
    return yes;
}

Paths clipped(const Paths &paths, const Path &mask) {
    Paths out;
    for (const Path &path : paths) {
        Path run;
        const auto flush = [&] {
            if (run.size() > 1) out.push_back(run);
            run.clear();
        };
        for (size_t i = 1; i < path.size(); ++i) {
            const Point a = path[i - 1], b = path[i];
            const double dx = b[0] - a[0], dy = b[1] - a[1];
            std::vector<double> cuts{0, 1};
            for (size_t j = 1; j < mask.size(); ++j) {
                const Point &c = mask[j - 1], &d = mask[j];
                const double ex = d[0] - c[0], ey = d[1] - c[1], crossing = dx * ey - dy * ex;
                if (std::fabs(crossing) < 1e-10) continue;
                const double t = ((c[0] - a[0]) * ey - (c[1] - a[1]) * ex) / crossing, u = ((c[0] - a[0]) * dy - (c[1] - a[1]) * dx) / crossing;
                if (t > 1e-9 && t < 1 - 1e-9 && u >= 0 && u <= 1) cuts.push_back(t);
            }
            std::sort(cuts.begin(), cuts.end());
            for (size_t j = 1; j < cuts.size(); ++j) {
                const double low = cuts[j - 1], high = cuts[j], middle = (low + high) / 2;
                if (inside({a[0] + dx * middle, a[1] + dy * middle}, mask)) {
                    flush();
                    continue;
                }
                if (run.empty()) run.push_back({a[0] + dx * low, a[1] + dy * low});
                run.push_back({a[0] + dx * high, a[1] + dy * high});
            }
        }
        flush();
    }
    return out;
}

Motif leaf(double length, double width, bool lobed) {
    Path outline = bez({0, 0}, {length * .25, width}, {length * .65, width}, {length, 0}, 30);
    const Path back = bez({length, 0}, {length * .6, -width * .8}, {length * .18, -width * .9}, {0, 0}, 30);
    outline.insert(outline.end(), back.begin() + 1, back.end());
    outline = closed(std::move(outline));
    if (lobed)
        for (size_t i = 0; i < outline.size(); ++i) outline[i][1] *= 1 + .25 * std::sin(static_cast<double>(i) * kTurn * 5 / 60);
    Motif out{outline, {outline, bez({0, 0}, {length * .3, .8}, {length * .7, .8}, {length * .92, 0}, 20)}};
    for (const double t : {.28, .48, .68})
        for (const int sign : {-1, 1})
            out.paths.push_back(bez({length * t, .3}, {length * (t + .05), sign * width * .2}, {length * (t + .15), sign * width * .5},
                                    {length * (t + .19), sign * width * .48}, 12));
    return out;
}

Paths sprig(int style) {
    const Path stem = bez({0, 0}, {26, 16}, {59, -12}, {100, 8}, 120);
    Paths paths{stem};
    for (int i = 0; i < 8; ++i) {
        const double t = (i + 1) / 10.0;
        const Point p = stem[static_cast<size_t>(std::lround(t * 120))];
        const int side = i % 2 ? 1 : -1;
        const double x = p[0], y = p[1];
        paths.push_back(bez({x, y}, {x + 2, y + side * 4}, {x + 5, y + side * 7}, {x + 7, y + side * 9}, 24));
        paths = layered(paths, leaf(14 + (i % 3) * 2, style == 1 ? 6 : 4, style == 1), x + 5, y + side * 7, side * .55);
        if (style == 2 && i % 2 == 0) paths.push_back(scroll(x + 3, y - side * 9, 6, side * kPi / 2));
    }
    return paths;
}

std::vector<Ornament> ornaments() {
    std::vector<Ornament> out;
    const auto add = [&](const std::string &id, const std::string &name, const char *category, Paths paths) {
        out.push_back({"artisan-" + id, name, category, std::move(paths)});
    };
    const char *const plants[] = {"Olive", "Oak", "Tendril"}, *const swirls[] = {"Palmette", "Double scroll", "Acanthus"};
    for (int style = 0; style < 3; ++style) {
        const std::string number = std::to_string(style), name = plants[style];
        add("vine-" + number, name + " botanical branch", "Botanical vines", sprig(style));
        add("corner-" + number, name + " engraved corner", "Botanical corners", corner(style));
        add("frame-" + number, name + " botanical frame", "Botanical frames", frame(style));
        add("swirl-" + number, std::string(swirls[style]) + " ornament", "Ornamental swirls", flourish(style));
    }
    add("grape-vine", "Vintner grapevine with clusters", "Botanical vines", grape_vine());
    add("grapes", "Grape cluster \xc2\xb7 engraved highlights", "Botanical vines", grapes());
    add("laurel", "Classical laurel wreath", "Wreaths", wreath());
    add("olive-wreath", "Olive wreath", "Wreaths", wreath(1));
    return out;
}

}  // namespace desktop
}  // namespace kerfkite
