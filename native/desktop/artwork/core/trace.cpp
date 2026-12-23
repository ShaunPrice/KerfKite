#include "trace.hpp"

#include <algorithm>
#include <cmath>
#include <set>

#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {
namespace artwork {

namespace {

constexpr size_t kMostEdges = 100000, kMostPoints = 20000, kMostPaths = 1000;

void check_mask(const Mask &mask, int width, int height, const char *refusal) {
    if (width < 1 || height < 1 || width > kTraceSide || height > kTraceSide || mask.size() != static_cast<size_t>(width) * static_cast<size_t>(height)) throw ValueError(refusal);
}

class Cells {
public:
    Cells(const Mask &mask, int width, int height) : mask_(mask), width_(width), height_(height) {}
    int operator()(int x, int y) const { return x >= 0 && y >= 0 && x < width_ && y < height_ && mask_[static_cast<size_t>(y) * static_cast<size_t>(width_) + static_cast<size_t>(x)] ? 1 : 0; }

private:
    const Mask &mask_;
    int width_, height_;
};

bool straight(const Point &a, const Point &b, const Point &c) { return (b[0] - a[0]) * (c[1] - b[1]) == (b[1] - a[1]) * (c[0] - b[0]); }

// A closed path without the points on straight lines; nothing else goes, so that narrow gaps stay.
Outline corners(const Outline &path) {
    const size_t count = path.size() - 1;
    Outline out;
    for (size_t i = 0; i < count; ++i)
        if (!straight(path[(i + count - 1) % count], path[i], path[(i + 1) % count])) out.push_back(path[i]);
    if (out.size() < 3) return {};
    out.push_back(Point(out.front()));
    return out;
}

double area(const Outline &path) {
    double sum = 0;
    for (size_t i = 1; i < path.size(); ++i) sum += path[i - 1][0] * path[i][1] - path[i][0] * path[i - 1][1];
    return std::fabs(sum / 2);
}

}  // namespace

Mask threshold_mask(const std::vector<uint8_t> &rgba, int width, int height, double level, bool invert) {
    if (width < 1 || height < 1 || width > kTraceSide || height > kTraceSide || rgba.size() != static_cast<size_t>(width) * static_cast<size_t>(height) * 4)
        throw ValueError("Trace input must be RGBA, at most 384 \xc3\x97 384 pixels");
    if (!std::isfinite(level) || level < 0 || level > 255) throw ValueError("Threshold must be 0\xe2\x80\x93" "255");
    Mask out(rgba.size() / 4);
    for (size_t i = 0; i < out.size(); ++i) {
        const double alpha = rgba[i * 4 + 3] / 255.0, light = (.2126 * rgba[i * 4] + .7152 * rgba[i * 4 + 1] + .0722 * rgba[i * 4 + 2]) * alpha + 255 * (1 - alpha);
        out[i] = (invert ? light > level : light < level) ? 1 : 0;
    }
    return out;
}

Outlines contours(const Mask &mask, int width, int height, double least_area) {
    check_mask(mask, width, height, "Invalid trace mask size");
    if (!std::isfinite(least_area) || least_area < 0 || least_area > 1000) throw ValueError("Minimum feature area must be 0\xe2\x80\x93" "1000 pixels");
    // The sides of the filled pixels where nothing lies beside them, the filled one on the right.
    struct Side {
        int x, y, to_x, to_y, direction;
        bool used;
    };
    std::vector<Side> sides;
    std::vector<std::vector<size_t>> starts(static_cast<size_t>(width + 1) * static_cast<size_t>(height + 1));
    const auto corner = [&](int x, int y) -> std::vector<size_t> & { return starts[static_cast<size_t>(y) * static_cast<size_t>(width + 1) + static_cast<size_t>(x)]; };
    const auto add = [&](int x, int y, int to_x, int to_y, int direction) {
        if (sides.size() >= kMostEdges) throw ValueError("Image is too noisy to trace; adjust threshold or use a cleaner image");
        corner(x, y).push_back(sides.size());
        sides.push_back({x, y, to_x, to_y, direction, false});
    };
    const Cells filled(mask, width, height);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            if (!filled(x, y)) continue;
            if (!filled(x, y - 1)) add(x, y, x + 1, y, 0);
            if (!filled(x + 1, y)) add(x + 1, y, x + 1, y + 1, 1);
            if (!filled(x, y + 1)) add(x + 1, y + 1, x, y + 1, 2);
            if (!filled(x - 1, y)) add(x, y + 1, x, y, 3);
        }
    Outlines out;
    size_t points = 0;
    for (size_t first = 0; first < sides.size(); ++first) {
        if (sides[first].used) continue;
        Outline path{{static_cast<double>(sides[first].x), static_cast<double>(sides[first].y)}};
        for (size_t at = first;;) {
            Side &side = sides[at];
            side.used = true;
            path.push_back({static_cast<double>(side.to_x), static_cast<double>(side.to_y)});
            if (side.to_x == sides[first].x && side.to_y == sides[first].y) break;
            // Where pixels touch at a corner only, a right turn keeps them apart.
            int best = 4;
            size_t next = sides.size();
            for (const size_t i : corner(side.to_x, side.to_y)) {
                static const int rank[] = {1, 0, 3, 2};
                const int turn = rank[(sides[i].direction - side.direction + 4) % 4];
                if (!sides[i].used && turn < best) best = turn, next = i;
            }
            if (next == sides.size()) throw ValueError("Open contour detected");
            at = next;
        }
        Outline reduced = corners(path);
        if (reduced.empty() || area(reduced) < least_area) continue;
        points += reduced.size();
        if (points > kMostPoints || out.size() >= kMostPaths) throw ValueError("Trace exceeds 1,000 contours or 20,000 vertices; remove noise or small features");
        out.push_back(std::move(reduced));
    }
    return out;
}

Mask skeleton(const Mask &mask, int width, int height) {
    check_mask(mask, width, height, "Invalid skeleton mask size");
    Mask out(mask.size());
    for (size_t i = 0; i < mask.size(); ++i) out[i] = mask[i] ? 1 : 0;
    const Cells at(out, width, height);
    // Zhang and Suen's thinning: ends stay, and what hangs together stays together.
    std::vector<size_t> remove;
    for (int round = 0; round < kTraceSide; ++round) {
        bool changed = false;
        for (int phase = 0; phase < 2; ++phase) {
            remove.clear();
            for (int y = 0; y < height; ++y)
                for (int x = 0; x < width; ++x) {
                    if (!at(x, y)) continue;
                    const int p[] = {at(x, y - 1), at(x + 1, y - 1), at(x + 1, y), at(x + 1, y + 1), at(x, y + 1), at(x - 1, y + 1), at(x - 1, y), at(x - 1, y - 1)};
                    int count = 0, starts = 0;
                    for (int i = 0; i < 8; ++i) {
                        count += p[i];
                        starts += !p[i] && p[(i + 1) % 8];
                    }
                    if (count < 2 || count > 6 || starts != 1) continue;
                    if (phase == 0 ? p[2] && p[4] && (p[0] || p[6]) : p[0] && p[6] && (p[2] || p[4])) continue;
                    remove.push_back(static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x));
                }
            changed = changed || !remove.empty();
            for (const size_t i : remove) out[i] = 0;
        }
        if (!changed) return out;
    }
    throw ValueError("Skeleton iteration limit reached; simplify the source image");
}

Outlines centrelines(const Mask &mask, int width, int height, double least_length) {
    if (!std::isfinite(least_length) || least_length < 0 || least_length > 1000) throw ValueError("Minimum stroke length must be 0\xe2\x80\x93" "1000 pixels");
    const Mask thin = skeleton(mask, width, height);
    const Cells filled(thin, width, height);
    std::vector<std::vector<int>> next(thin.size());
    size_t edges = 0;
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            if (!filled(x, y)) continue;
            std::vector<int> &mine = next[static_cast<size_t>(y * width + x)];
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    if ((!dx && !dy) || !filled(x + dx, y + dy)) continue;
                    if (dx && dy && (filled(x + dx, y) || filled(x, y + dy))) continue;  // there is a way round the corner
                    mine.push_back((y + dy) * width + x + dx);
                }
            edges += mine.size();
            if (edges > kMostEdges * 2) throw ValueError("Skeleton is too noisy; adjust threshold or clean the source");
        }
    std::set<std::pair<int, int>> walked;
    const auto edge = [](int a, int b) { return std::pair<int, int>(std::min(a, b), std::max(a, b)); };
    Outlines out;
    size_t points = 0;
    const auto walk = [&](int first, int then) {
        std::vector<int> cells{first};
        for (int previous = first, here = then;;) {
            if (!walked.insert(edge(previous, here)).second) break;
            cells.push_back(here);
            const std::vector<int> &ways = next[static_cast<size_t>(here)];
            if (here == first || ways.size() != 2) break;
            const int following = ways[0] != previous ? ways[0] : ways[1];
            previous = here;
            here = following;
        }
        Outline path;
        for (const int cell : cells) path.push_back({cell % width + .5, cell / width + .5});
        double length = 0;
        for (size_t i = 1; i < path.size(); ++i) length += std::hypot(path[i][0] - path[i - 1][0], path[i][1] - path[i - 1][1]);
        if (length < least_length || path.size() < 2) return;
        Outline reduced{path.front()};
        for (size_t i = 1; i + 1 < path.size(); ++i)
            if (!straight(path[i - 1], path[i], path[i + 1])) reduced.push_back(path[i]);
        reduced.push_back(path.back());
        points += reduced.size();
        if (points > kMostPoints || out.size() >= kMostPaths) throw ValueError("Skeleton exceeds 1,000 strokes or 20,000 vertices; remove noise");
        out.push_back(std::move(reduced));
    };
    // From the ends and the junctions first; what is left then is loops.
    for (const bool loops : {false, true})
        for (size_t i = 0; i < next.size(); ++i)
            if (loops || next[i].size() != 2)
                for (const int to : next[i])
                    if (!walked.count(edge(static_cast<int>(i), to))) walk(static_cast<int>(i), to);
    return out;
}

Outlines placed(const Outlines &paths, double pixel_width, double pixel_height, double width, double height, double x, double y) {
    for (const double value : {pixel_width, pixel_height, width, height, x, y})
        if (!std::isfinite(value)) pixel_width = 0;
    if (pixel_width <= 0 || pixel_height <= 0 || width <= 0 || height <= 0 || width > 2000 || height > 2000 || x < 0 || y < 0)
        throw ValueError("Enter positive physical dimensions and a nonnegative placement");
    Outlines out = paths;
    for (Outline &path : out)
        for (Point &p : path) p = {x + p[0] / pixel_width * width, y + (pixel_height - p[1]) / pixel_height * height};
    return out;
}

}  // namespace artwork
}  // namespace desktop
}  // namespace kerfkite
