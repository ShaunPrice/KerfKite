#include "camera_register.hpp"

#include <algorithm>
#include <functional>

#include "words.hpp"

namespace kerfkite {
namespace desktop {
namespace machine {
namespace camera {

namespace {

const char *kUnstable = "Landmarks produce an unstable calibration.";

double cross(const Point &a, const Point &b, const Point &c) { return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]); }
double between(const Point &a, const Point &b) { return std::hypot(a[0] - b[0], a[1] - b[1]); }
int sign(double value) { return (value > 0) - (value < 0); }

template <class List> Point center(const List &points) {
    Point out{0, 0};
    for (const Point &p : points) out[0] += p[0], out[1] += p[1];
    return {out[0] / static_cast<double>(points.size()), out[1] / static_cast<double>(points.size())};
}

void convex(const std::array<Point, 4> &points) {
    double scale = 0;
    for (const Point &a : points)
        for (const Point &b : points) scale = std::max(scale, between(a, b));
    int first = 0;
    for (size_t i = 0; i < 4; ++i) {
        const double turn = cross(points[i], points[(i + 1) % 4], points[(i + 2) % 4]);
        if (i == 0) first = sign(turn);
        if (scale == 0 || std::fabs(turn) < scale * scale * 1e-6 || sign(turn) != first)
            throw ValueError("Use four well-separated landmarks around a convex region; check the correspondence order.");
    }
}

Homography fit(const std::vector<Point> &from, const std::vector<Point> &to) {
    // Centring keeps h33 nonzero for a valid finite calibration region.
    Homography out{center(from), center(to), 0, 0, {}};
    for (const Point &p : from) out.A = std::max(out.A, between(p, out.a));
    for (const Point &p : to) out.B = std::max(out.B, between(p, out.b));
    std::vector<std::array<double, 9>> rows;
    for (size_t i = 0; i < from.size(); ++i) {
        const double x = (from[i][0] - out.a[0]) / out.A, y = (from[i][1] - out.a[1]) / out.A;
        const double u = (to[i][0] - out.b[0]) / out.B, v = (to[i][1] - out.b[1]) / out.B;
        rows.push_back({x, y, 1, 0, 0, 0, -u * x, -u * y, u});
        rows.push_back({0, 0, 0, x, y, 1, -v * x, -v * y, v});
    }
    if (rows.size() > 8) {
        std::vector<std::array<double, 9>> normal(8, std::array<double, 9>{});
        for (const auto &row : rows)
            for (size_t i = 0; i < 8; ++i)
                for (size_t j = 0; j <= 8; ++j) normal[i][j] += row[i] * row[j];
        rows = normal;
    }
    for (size_t j = 0; j < 8; ++j) {
        size_t pivot = j;
        for (size_t i = j + 1; i < 8; ++i)
            if (std::fabs(rows[i][j]) > std::fabs(rows[pivot][j])) pivot = i;
        if (!(std::fabs(rows[pivot][j]) >= 1e-10)) throw ValueError(kUnstable);
        std::swap(rows[j], rows[pivot]);
        const double d = rows[j][j];
        for (size_t k = j; k <= 8; ++k) rows[j][k] /= d;
        for (size_t i = 0; i < 8; ++i) {
            if (i == j) continue;
            const double f = rows[i][j];
            for (size_t k = j; k <= 8; ++k) rows[i][k] -= f * rows[j][k];
        }
    }
    for (size_t i = 0; i < 8; ++i) out.h[i] = rows[i][8];
    return out;
}

Homography inverted(const Homography &map) {
    const double a = map.h[0], b = map.h[1], c = map.h[2], d = map.h[3], e = map.h[4], f = map.h[5], g = map.h[6], h = map.h[7];
    const double last = a * e - b * d;
    if (std::fabs(last) < 1e-10) throw ValueError("Landmarks produce an unstable inverse mapping.");
    Homography out{map.b, map.a, map.B, map.A, {e - f * h, c * h - b, b * f - c * e, f * g - d, a - c * g, c * d - a * f, d * h - e * g, b * g - a * h}};
    for (double &value : out.h) value /= last;
    return out;
}

struct Fit {
    double k, rms;
    Homography forward;
    std::vector<double> errors;
};

}  // namespace

Point through(const Homography &map, const Point &p) {
    const double x = (p[0] - map.a[0]) / map.A, y = (p[1] - map.a[1]) / map.A, d = 1 + map.h[6] * x + map.h[7] * y;
    if (!std::isfinite(d) || std::fabs(d) < 1e-9) throw ValueError("Point is on the perspective horizon.");
    return {map.b[0] + map.B * (map.h[0] * x + map.h[1] * y + map.h[2]) / d, map.b[1] + map.B * (map.h[3] * x + map.h[4] * y + map.h[5]) / d};
}

bool inside(const Point &p, const std::array<Point, 4> &quad, double tolerance) {
    bool left = true, right = true;
    for (size_t i = 0; i < 4; ++i) {
        const double side = cross(quad[i], quad[(i + 1) % 4], p);
        left = left && side >= -tolerance;
        right = right && side <= tolerance;
    }
    return left || right;
}

Point radial(const Point &p, double k, double aspect, bool inverse) {
    if (k == 0) return p;
    const double x = p[0] - .5, y = p[1] - .5, r2 = 4 * (x * x * aspect * aspect + y * y) / (aspect * aspect + 1);
    double factor = 1 / (1 + k * r2);
    if (inverse) {
        const double root = 1 - 4 * k * r2;
        if (root < 0) throw ValueError("Location is outside the invertible lens field.");
        factor = 2 / (1 + std::sqrt(root));
    }
    return {.5 + factor * x, .5 + factor * y};
}

Point to_work(const Calibration &c, const Point &image) { return through(c.forward, radial(image, c.k, c.aspect)); }
Point to_image(const Calibration &c, const Point &work) { return radial(through(c.inverse, work), c.k, c.aspect, true); }

Calibration calibrate(const std::vector<Pair> &pairs, const Point &bed, bool lens, double aspect, double tolerance) {
    const auto valid = [](const Point &p) { return std::isfinite(p[0]) && std::isfinite(p[1]); };
    for (const double side : bed)
        if (!std::isfinite(side) || side <= 0 || side > 2000) throw ValueError("Set valid machine bed dimensions.");
    const size_t count = lens ? 9 : 4;
    if (pairs.size() != count || !std::all_of(pairs.begin(), pairs.end(), [&](const Pair &p) { return valid(p.image) && valid(p.work); }))
        throw ValueError(std::string("Set image and work XY for ") + (lens ? "all nine" : "four") + " landmarks.");
    for (const Pair &p : pairs)
        for (size_t i = 0; i < 2; ++i)
            if (p.image[i] < 0 || p.image[i] > 1 || p.work[i] < 0 || p.work[i] > bed[i]) throw ValueError("Landmarks must lie inside the image and machine bed.");
    std::vector<Pair> outer(pairs.begin(), pairs.begin() + 4);
    const Point mean = center(std::array<Point, 4>{outer[0].image, outer[1].image, outer[2].image, outer[3].image});
    std::stable_sort(outer.begin(), outer.end(), [&](const Pair &a, const Pair &b) {
        return std::atan2(a.image[1] - mean[1], a.image[0] - mean[0]) < std::atan2(b.image[1] - mean[1], b.image[0] - mean[0]);
    });
    Calibration out;
    for (size_t i = 0; i < 4; ++i) out.image[i] = outer[i].image, out.work[i] = outer[i].work;
    convex(out.image);
    convex(out.work);
    if (!lens) {
        const std::vector<Point> image(out.image.begin(), out.image.end()), work(out.work.begin(), out.work.end());
        out.forward = fit(image, work);
        out.inverse = fit(work, image);
        return out;
    }
    if (!(aspect >= .05 && aspect <= 20) || !(tolerance >= .01 && tolerance <= 20)) throw ValueError("Choose an image and a permitted error from 0.01 to 20 mm.");
    for (size_t i = 0; i < pairs.size(); ++i) {
        if (i >= 4 && !inside(pairs[i].work, out.work)) throw ValueError("Put the additional measured targets inside the four outer work points.");
        for (size_t j = 0; j < i; ++j)
            if (between(pairs[i].image, pairs[j].image) < .005) throw ValueError("Use nine distinct, well-separated targets.");
    }
    for (size_t axis = 0; axis < 2; ++axis) {
        const auto extent = [&](size_t from, size_t to) {
            double low = INFINITY, high = -INFINITY;
            for (size_t i = from; i < to; ++i) low = std::min(low, pairs[i].image[axis]), high = std::max(high, pairs[i].image[axis]);
            return high - low;
        };
        if (extent(4, 9) < extent(0, 4) * .35) throw ValueError("Spread the five extra targets across the interior and near all four sides.");
    }
    std::vector<Point> targets;
    for (const Pair &p : pairs) targets.push_back(p.work);
    const auto score = [&](double k) {
        std::vector<Point> corrected;
        for (const Pair &p : pairs) corrected.push_back(radial(p.image, k, aspect));
        Fit made{k, 0, fit(corrected, targets), {}};
        double sum = 0;
        for (size_t i = 0; i < corrected.size(); ++i) {
            made.errors.push_back(between(through(made.forward, corrected[i]), targets[i]));
            sum += made.errors.back() * made.errors.back();
        }
        made.rms = std::sqrt(sum / static_cast<double>(count));
        return made;
    };
    // Search the invertible, monotonic range, then refine around the best coarse fit.
    const double limit = .65, step = limit / 24;
    Fit best = score(0);
    for (int i = -24; i <= 24; ++i) {
        const Fit trial = score(i * step);
        if (trial.rms < best.rms) best = trial;
    }
    if (std::fabs(best.k) >= limit - 1e-10) throw ValueError("Lens fit reached the supported range. Recheck targets, framing and optical centre.");
    double low = std::max(-limit, best.k - step), high = std::min(limit, best.k + step);
    for (int i = 0; i < 40; ++i) {
        const Fit left = score((2 * low + high) / 3), right = score((low + 2 * high) / 3);
        if (left.rms <= right.rms) {
            high = right.k;
            if (left.rms < best.rms) best = left;
        } else {
            low = left.k;
            if (right.rms < best.rms) best = right;
        }
    }
    const Fit probe = score(best.k + (best.k > 0 ? -.04 : .04));
    const double sensitivity = std::sqrt(std::max(0.0, probe.rms * probe.rms - best.rms * best.rms)) / .04;
    double region = 0;
    for (const Point &p : out.work)
        for (const Point &q : out.work) region = std::max(region, between(p, q));
    if (sensitivity < .002 * region) throw ValueError("Targets do not constrain the lens coefficient. Spread markers across the centre, edges and corners.");
    const auto worst = std::max_element(best.errors.begin(), best.errors.end());
    if (*worst > tolerance)
        throw ValueError("Target " + std::to_string(worst - best.errors.begin() + 1) + " misses by " + fixed(*worst, 3) + " mm (allowed " + words(tolerance) +
                         " mm). Recheck measured pairs.");
    out.lens = true;
    out.k = best.k;
    out.aspect = aspect;
    out.forward = best.forward;
    out.inverse = inverted(best.forward);
    out.rms = best.rms;
    out.worst = *worst;
    out.tolerance = tolerance;
    // The fitted mapping must cover the work quadrilateral without a horizon or a folded lens inverse.
    for (const Point &p : out.work)
        if (1 + out.inverse.h[6] * (p[0] - out.inverse.a[0]) / out.inverse.A + out.inverse.h[7] * (p[1] - out.inverse.a[1]) / out.inverse.A < 1e-8)
            throw ValueError("Landmarks put the work area across a perspective horizon.");
    for (const Point &p : out.work) to_image(out, p);
    return out;
}

std::vector<Path> place(const std::vector<Path> &paths, const Point &pixels, const Calibration &calibration, const Point &bed) {
    size_t count = 0;
    const auto measured = [&](const Point &p) {
        if (!calibration.lens && !inside(p, calibration.image))
            throw ValueError("A traced point lies outside the calibrated region. Use landmarks surrounding the artwork.");
        Point q = to_work(calibration, p);
        if (!inside(q, calibration.work, 1e-6) || q[0] < -.000001 || q[1] < -.000001 || q[0] > bed[0] + .000001 || q[1] > bed[1] + .000001)
            throw ValueError("A traced point lies outside the calibrated work region.");
        for (size_t i = 0; i < 2; ++i) q[i] = std::min(bed[i], std::max(0.0, q[i]));
        return q;
    };
    std::vector<Path> out;
    for (const Path &path : paths) {
        Path uv, made;
        for (const Point &p : path) uv.push_back({p[0] / pixels[0], p[1] / pixels[1]});
        if (!uv.empty()) made.push_back(measured(uv[0]));
        const std::function<void(const Point &, const Point &, const Point &, const Point &, int)> segment = [&](const Point &a, const Point &b, const Point &first,
                                                                                                                 const Point &last, int depth) {
            if (calibration.lens && calibration.k != 0) {
                const auto at = [&](double t) { return Point{a[0] + t * (b[0] - a[0]), a[1] + t * (b[1] - a[1])}; };
                const Point middle = at(.5), q = measured(middle);
                const double dx = last[0] - first[0], dy = last[1] - first[1], length = std::hypot(dx, dy);
                const auto error = [&](const Point &p) {
                    return length != 0 ? std::fabs(dx * (p[1] - first[1]) - dy * (p[0] - first[0])) / length : between(p, first);
                };
                if (std::max({error(q), error(measured(at(.25))), error(measured(at(.75)))}) > .025) {
                    if (depth >= 12) throw ValueError("Simplify this trace or reduce the calibration region.");
                    segment(a, middle, first, q, depth + 1);
                    segment(middle, b, q, last, depth + 1);
                    return;
                }
            }
            if (++count > 100000) throw ValueError("Simplify the registered trace to 100000 points.");
            made.push_back(last);
        };
        for (size_t i = 1; i < uv.size(); ++i) {
            const Point first = made.back(), last = measured(uv[i]);
            segment(uv[i - 1], uv[i], first, last, 0);
        }
        out.push_back(std::move(made));
    }
    return out;
}

Json to_json(const Calibration &c) {
    const auto map = [](const Homography &h) { return Json{{"a", Json(h.a)}, {"b", Json(h.b)}, {"A", h.A}, {"B", h.B}, {"h", Json(h.h)}}; };
    Json out{{"image", Json(c.image)}, {"work", Json(c.work)}, {"forward", map(c.forward)}, {"inverse", map(c.inverse)}, {"k", c.k}};
    if (c.lens) out["aspect"] = c.aspect, out["rms"] = c.rms, out["worst"] = c.worst, out["tolerance"] = c.tolerance;
    return out;
}

}  // namespace camera
}  // namespace machine
}  // namespace desktop
}  // namespace kerfkite
