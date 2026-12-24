// A small check that needs no Python: number text and one complete program. The full comparison with the
// reference is validation/native_core_parity.py.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <array>
#include <string>
#include <vector>

#include "kerfkite/cam.hpp"
#include "kerfkite/leveling.hpp"
#include "kerfkite/line_check.hpp"
#include "kerfkite/number_text.hpp"
#include "kerfkite/operation_command.hpp"
#include "kerfkite/pcb.hpp"
#include "kerfkite/program_import.hpp"
#include "kerfkite/relief.hpp"
#include "kerfkite/rotary.hpp"
#include "kerfkite/stock.hpp"
#include "kerfkite/tool_changes.hpp"
#include "kerfkite/fixture_collision.hpp"
#include "kerfkite/stl_heightmap.hpp"
#include "kerfkite/solid_cad.hpp"
#include "kerfkite/artwork_relief.hpp"

using json = kerfkite::Json;
using namespace kerfkite;

static int failures = 0;

static void expect(bool condition, const std::string &what) {
    if (!condition) {
        std::printf("FAIL %s\n", what.c_str());
        ++failures;
    }
}

static std::string fixed(double value, int decimals) {
    std::string out;
    text::fixed(out, value, decimals);
    return out;
}

template <typename Thrown> static std::string message(const char *project) {
    try {
        generate(json::parse(project));
    } catch (const Thrown &error) {
        return error.what();
    } catch (const std::exception &) {
        return "(another exception)";
    }
    return "(nothing thrown)";
}

// Whether a line crosses itself (Shapely's is_simple), which a ramp entry and holding tabs ask of every
// contour: known answers, the tree against the test of every pair on generated lines, and the work taken,
// which must not grow with the square of the length of the line. validation/native_core_parity.py compares
// the answers with Shapely's.
static void self_crossing() {
    using Line = std::vector<std::array<double, 2>>;
    const LineMethod methods[3] = {LineMethod::Usual, LineMethod::Tree, LineMethod::EveryPair};
    const auto says = [&](const Line &line, bool simple) {
        for (const LineMethod method : methods) {
            const LineCheck check = check_line(line, method);
            if (check.declined || check.simple != simple) return false;
        }
        return true;
    };
    expect(says({{0, 0}, {10, 0}, {10, 10}, {0, 10}, {0, 0}}, true), "a closed square is simple: its ends may meet");
    expect(says({{0, 0}, {10, 10}, {10, 0}, {0, 10}}, false), "a bow-tie crosses itself");
    expect(says({{0, 0}, {10, 0}, {10, 10}, {5, 0}, {0, 10}}, false), "a vertex on another segment is a touch");
    expect(says({{0, 0}, {10, 0}, {5, 0}, {5, 5}}, false), "a step back along a segment is an overlap");
    expect(says({{0, 0}, {10, 0}, {10, 10}, {0, 0}, {-5, 5}}, false), "a vertex passed twice, away from the ends");
    expect(says({{0, 0}, {5, 0}, {5, 0}, {10, 0}, {10, 10}}, true), "a repeated point and a vertex on a straight run are allowed");
    expect(says({{3, 3}}, true) && says({{3, 3}, {3, 3}}, true) && says({}, true), "a line of one point is simple");

    std::uint64_t state = 77;
    const auto draw = [&](std::uint64_t below) {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        return static_cast<double>((state >> 33) % below);
    };
    // Regular lines of n points, each simple: a zigzag, a comb of long parallel diagonals, a fan of rays, a
    // square spiral and a line of short steps. Every coordinate is a ratio of whole numbers.
    const auto regular = [&](int kind, int n) {
        Line line;
        double x = 0, y = 0;
        for (int i = 0; i < n; ++i) {
            if (kind == 0) {
                line.push_back({i % 2 ? 100.0 : 0.0, i * 0.5});
            } else if (kind == 1) {
                line.push_back({(i % 2 ? 100.0 : 0.0) + i * 0.001, i % 2 ? 100.0 : 0.0});
            } else if (kind == 2) {
                // Ray k runs from (k, n - k) / n to a hundred times that; out along one, back along the next.
                const int k = i / 2;
                const double rx = static_cast<double>(k) / n, ry = static_cast<double>(n - k) / n;
                const bool near = (i % 2 == 0) == (k % 2 == 0);
                line.push_back({near ? rx : 100 * rx, near ? ry : 100 * ry});
            } else if (kind == 3) {
                line.push_back({x, y});
                const double step = 100.0 - (i / 2) * (100.0 / n);
                x += i % 4 == 0 ? step : i % 4 == 2 ? -step : 0;
                y += i % 4 == 1 ? step : i % 4 == 3 ? -step : 0;
            } else {
                line.push_back({x, y});
                x += 0.25 + draw(8) / 8;
                y += draw(9) / 4 - 1;
            }
        }
        return line;
    };
    // The same answer from the tree as from every pair: small lines on a coarse grid, where shared
    // vertices, touches and overlaps are common, and regular lines with one fault somewhere.
    std::size_t compared = 0, simple = 0, mismatched = 0, declined = 0, through_tree = 0;
    const auto compare = [&](const Line &line) {
        const LineCheck every = check_line(line, LineMethod::EveryPair), tree = check_line(line, LineMethod::Tree),
                        usual = check_line(line, LineMethod::Usual);
        if (every.declined || tree.declined || usual.declined) {
            ++declined;
            return;
        }
        ++compared;
        simple += every.simple;
        if (tree.simple != every.simple || usual.simple != every.simple) {
            if (++mismatched <= 3) {
                std::printf("a line answered %d by every pair, %d by the tree, %d as usual:", every.simple, tree.simple, usual.simple);
                for (const std::array<double, 2> &point : line) std::printf(" (%.17g, %.17g)", point[0], point[1]);
                std::printf("\n");
            }
        }
        through_tree += tree.tree;
    };
    for (int round = 0; round < 4000; ++round) {
        const double scale = draw(4) == 0 ? 0.1 : 0.5;
        const int points = 2 + static_cast<int>(draw(11));
        Line line;
        for (int i = 0; i < points; ++i) {
            const double x = scale * draw(5);
            const double y = scale * draw(5);
            line.push_back({x, y});
        }
        compare(line);
    }
    for (int round = 0; round < 1500; ++round) {
        const int kind = static_cast<int>(draw(5));
        const int n = 50 + static_cast<int>(draw(250));
        Line line = regular(kind, n);
        const std::size_t i = static_cast<std::size_t>(draw(line.size() - 1));
        const std::size_t j = static_cast<std::size_t>(draw(line.size() - 1));
        const std::array<double, 2> a = line[j], b = line[j + 1], middle = {(a[0] + b[0]) / 2, (a[1] + b[1]) / 2};
        const std::uint64_t fault = static_cast<std::uint64_t>(draw(7));
        if (fault == 0) {  // a vertex moved onto the middle of another segment
            line[i] = middle;
        } else if (fault == 1) {  // a vertex moved somewhere else
            const double fx = draw(1200) / 10 - 10;
            const double fy = draw(1200) / 10 - 10;
            line[i] = {fx, fy};
        } else if (fault == 2) {  // a vertex visited again later
            line.insert(line.begin() + static_cast<std::ptrdiff_t>(i), a);
        } else if (fault == 3) {  // a step back along a segment
            line.insert(line.begin() + static_cast<std::ptrdiff_t>(j + 1), middle);
            line.insert(line.begin() + static_cast<std::ptrdiff_t>(j + 1), b);
        } else if (fault == 4) {  // a vertex one unit in the last place off the middle of another segment
            line[i] = {middle[0], std::nextafter(middle[1], draw(2) == 0 ? -1e9 : 1e9)};
        } else if (fault == 5) {  // closed
            line.push_back(line[0]);
        }
        compare(line);
    }
    expect(mismatched == 0, "the tree and the test of every pair agree on whether a line crosses itself");
    // A line of fewer than three distinct points is simple without a tree.
    expect(compared > 5000 && simple > 500 && simple < compared - 2000 && declined < 20 && through_tree > compared - 400,
           "enough lines of each kind were compared, nearly all through the tree");

    // The work for long simple lines, where nothing ends the search early. Testing every pair of a comb of
    // n long segments looks at n * n / 2 pairs; the tree's work is within a small multiple of n log n.
    bool bounded = true;
    for (int kind = 0; kind < 5; ++kind) {
        const int n = 20000;
        const LineCheck check = check_line(regular(kind, n));
        const double allowed = 100.0 * n * std::log2(static_cast<double>(n));
        if (check.declined || !check.simple || !check.tree || static_cast<double>(check.work) > allowed) {
            std::printf("a line of kind %d: simple %d, declined %d, work %llu, allowed %.0f\n", kind, check.simple, check.declined,
                        static_cast<unsigned long long>(check.work), allowed);
            bounded = false;
        }
    }
    expect(bounded, "the work for a long simple line grows no faster than n log n");
    const Line comb = regular(1, 3000);
    const LineCheck by_tree = check_line(comb), by_pairs = check_line(comb, LineMethod::EveryPair);
    expect(by_tree.simple && by_pairs.simple && by_pairs.work > 3000ull * 3000 / 2 && by_tree.work * 10 < by_pairs.work,
           "a comb of long segments, which the test of every pair takes the square of its length over");
    // Past the budget a contour is refused, and the work stops there: that is the bound on the worst case. With the
    // reference's rules in force it is declined instead.
    std::string refused;
    try {
        check_line(comb, LineMethod::Usual, 20000);
    } catch (const kerfkite::ValueError &error) {
        refused = error.what();
    }
    expect(refused == "A contour is too complex to test whether it crosses itself; simplify it or split it",
           "a contour whose test would take too long is refused");
    kerfkite::set_reference_rules(true);
    const LineCheck stopped = check_line(comb, LineMethod::Usual, 20000);
    kerfkite::set_reference_rules(false);
    expect(stopped.declined && stopped.reason == "a contour whose self-crossing test needs more comparisons than the core allows" &&
               stopped.work > 20000 && stopped.work < 20000 + 40000,
           "and declined with the reference's rules in force");
    // Points one unit in the last place off a line, where GEOS's arithmetic is not exact: subnormal and huge
    // coordinates included, the core's own answer is the exact one.
    const double tiny = std::ldexp(1.0, -1074), huge = std::ldexp(1.0, 600);
    expect(geos_orientation({22, -0.5}, {22.25, 0.5}, {22.125, tiny}) == 1 &&
               geos_orientation({22, -0.5}, {22.25, 0.5}, {22.125, -tiny}) == -1 &&
               geos_orientation({huge, 1}, {2 * huge, 2}, {1.5 * huge, std::nextafter(1.5, 10.0)}) == 1,
           "orientation is exact for subnormal and huge coordinates");
    expect(line_check_budget() >= 100000000 && line_check_budget() <= 1000000000, "the budget is about a second of work");
    // A crossing ends the search: many long segments that all cross take almost no work.
    Line scribble;
    for (int i = 0; i < 20000; ++i) {
        const double x = draw(100000) / 1000;
        const double y = draw(100000) / 1000;
        scribble.push_back({x, y});
    }
    const LineCheck crossed = check_line(scribble);
    expect(!crossed.declined && !crossed.simple && crossed.work < 100.0 * 20000 * std::log2(20000.0), "a line with many crossings is answered at once");
    std::printf("self-crossing: %zu lines compared by tree and by every pair (%zu simple, %zu declined); comb of 3000: %llu units by tree, %llu by every pair\n",
                compared, simple, declined, static_cast<unsigned long long>(by_tree.work), static_cast<unsigned long long>(by_pairs.work));
}

// FNV-1a of the centres of the helices placed in the generated pockets of helical_entries(), recorded from
// x86-64 GCC. A centre is worked out with + - * / alone, so every platform must give this value.
static const std::uint64_t HELIX_DIGEST = 13467638686905150612ULL;

// The distance from a point to a segment, in plain floating point: the check of helical_entries(), which
// shares no code with the core.
static double away(double px, double py, double ax, double ay, double bx, double by) {
    const double dx = bx - ax, dy = by - ay, length = dx * dx + dy * dy;
    double t = length > 0 ? ((px - ax) * dx + (py - ay) * dy) / length : 0;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return std::hypot(px - (ax + t * dx), py - (ay + t * dy));
}

// The distance from a point to the nearest wall of a pocket given as closed contours.
static double to_walls(const json &contours, double px, double py) {
    double nearest = 1e300;
    for (const json &contour : contours)
        for (std::size_t i = 0; i + 1 < contour.size(); ++i)
            nearest = std::min(nearest, away(px, py, contour[i][0].get<double>(), contour[i][1].get<double>(),
                                             contour[i + 1][0].get<double>(), contour[i + 1][1].get<double>()));
    return nearest;
}

// The passes a depth of cut is taken in: as many as it holds steps, and none twice for a quotient a hair over.
static void depth_passes() {
    for (const auto &given : std::vector<std::array<double, 3>>{{2.1, 0.7, 3}, {9.8, 0.7, 14}, {4.2, 0.3, 14}, {1.2, 0.5, 3}, {1, 0.1, 10}, {0.9, 0.3, 3}, {2.101, 0.7, 4}}) {
        json project = json::parse(R"({"mode":"router","width":100,"height":100,"feed":600,"power":1000,"paths":[[[10,10],[20,10]]]})");
        project["depth"] = given[0], project["step"] = given[1];
        const Job job = generate(project);
        std::string last;
        std::size_t passes = 0;
        bool deeper = true;
        for (const std::string &line : job.lines)
            if (line.rfind("G1 Z", 0) == 0) deeper = deeper && line != last, last = line, ++passes;
        expect(passes == static_cast<std::size_t>(given[2]) && deeper, "the passes of a depth of " + text::repr(given[0]) + " in steps of " + text::repr(given[1]));
        take_own_rules();
    }
}

// A hatch draws each of its rows once: a height that is a whole number of rows does not repeat the last.
static void hatch_rows() {
    for (const auto &given : std::vector<std::array<double, 3>>{{31.9, 9.3, 0}, {49.1, 11.1, 0}, {10, 10, 0}, {31.2, 9.3, 90}}) {
        json project = json::parse(R"({"mode":"laser","operation":"fill","width":100,"height":100,"feed":1000,"power":500,"interval":0.1})");
        const double low = given[0], high = given[0] + given[1];
        project["hatch_angle"] = given[2];
        project["paths"] = given[2] == 0 ? json::array({json::array({json::array({10, low}), json::array({20, low}), json::array({20, high}), json::array({10, high}), json::array({10, low})})})
                                         : json::array({json::array({json::array({low, 10}), json::array({high, 10}), json::array({high, 20}), json::array({low, 20}), json::array({low, 10})})});
        const Job job = generate(project);
        const std::size_t along = given[2] == 0 ? 1 : 0;
        std::vector<double> rows;
        for (const auto &path : job.prepared_paths) rows.push_back(path[0][along]);
        std::sort(rows.begin(), rows.end());
        bool apart = true;
        for (std::size_t i = 1; i < rows.size(); ++i) apart = apart && std::fabs(rows[i] - rows[i - 1] - 0.1) < 1e-5;
        expect(rows.size() == static_cast<std::size_t>(std::lround(given[1] / 0.1)) + 1 && apart && std::fabs(rows.front() - low) < 1e-5 && std::fabs(rows.back() - high) < 1e-5,
               "the rows of a hatch " + text::repr(given[1]) + " mm high");
        take_own_rules();
    }
}

// Whether a point is in the pocket: inside an odd number of its contours.
static bool in_pocket(const json &contours, double px, double py) {
    bool inside = false;
    for (const json &contour : contours)
        for (std::size_t i = 0; i + 1 < contour.size(); ++i) {
            const double ax = contour[i][0].get<double>(), ay = contour[i][1].get<double>();
            const double bx = contour[i + 1][0].get<double>(), by = contour[i + 1][1].get<double>();
            if ((ay > py) != (by > py) && px < ax + (py - ay) * (bx - ax) / (by - ay)) inside = !inside;
        }
    return inside;
}

// Helical entries into pockets: where the helix goes, that the cutter stays clear of every wall and island
// there, the program built on it, and the refusals.
static void helical_entries() {
    // A 40 mm square pocket with a 12 mm square island, a 4 mm cutter and a helix of radius 1.5 mm.
    const char *settings = R"("mode":"router","protocol":"grbl","width":90,"height":90,"safe":3,"depth":2,"step":1,
        "power":9000,"feed":400,"plunge":90,"tool_diameter":4,"stepover":2,"operation":"pocket","router_entry":"helix",
        "entry_angle":3,"stock_thickness":4)";
    const std::string square = "[[10,10],[50,10],[50,50],[10,50],[10,10]]", island = "[[24,24],[36,24],[36,36],[24,36],[24,24]]";
    const auto pocket = [&](const std::string &paths, const std::string &radius) {
        return "{" + std::string(settings) + ",\"entry_radius\":" + radius + ",\"paths\":[" + paths + "]}";
    };
    const Job job = generate(json::parse(pocket(square + "," + island, "1.5")));
    const std::vector<std::string> &lines = job.lines;
    // The pass round the island starts at (22, 23.950903); its helix is centred 1.5024 mm away, inside the
    // region kept for centres, and starts on its circle at the point nearest that seam.
    expect(lines.size() == 3282 && lines[9] == "G0 Z3.000" && lines[10] == "G0 X21.998 Y23.951" &&
               lines[11] == "G1 X21.998 Y23.951 Z0.000 F90.0" && lines[12] == "G1 X21.966 Y24.190 Z-0.009 F90.0" &&
               lines[3281] == "M5",
           "a pocket entered by a helix");
    std::size_t falling = 0;
    bool steep = false;
    for (const Segment &move : job.segments) {
        if (!(move.end_z < move.start_z) || move.start_z > 0) continue;
        ++falling;
        const double run = std::hypot(move.nx - move.x, move.ny - move.y);
        if (!(run > 0) || (move.start_z - move.end_z) / run > std::tan(3 * 3.141592653589793 / 180) + 1e-7) steep = true;
    }
    expect(falling > 36 * 2 * 10 && !steep, "every fall into the stock is along a helix, no steeper than the entry angle");
    expect(job.warnings.size() == 3 && job.warnings[1] == "Concentric pocket clearing preserves islands. Narrow residual features may remain.",
           "its warnings");

    // The same places through the command Studio's Python calls.
    const json contours = json::parse("[" + square + "," + island + "]");
    const json passes = operation_call("operation", json{{"op", "pocket"}, {"paths", contours}, {"radius", 2.0}, {"step", 2.0}})["paths"];
    json seams = json::array();
    for (const json &pass : passes) seams.push_back(pass[0]);
    const json placed = operation_call("operation", json{{"op", "helix"}, {"paths", contours}, {"seams", seams},
                                                         {"bit_radius", 2.0}, {"radius", 1.5}})["entries"];
    expect(placed.size() == passes.size() && placed.size() == 10 && seams[1].dump() == "[12.0,12.0]" &&
               placed[1][0].dump() == "13.5024" && placed[1][1].dump() == "13.5024" &&
               std::fabs(placed[1][2].get<double>() + 2.356194490192345) < 1e-12 && placed[3].dump() == "[14.0,14.0,0.0]",
           "a helix is centred on the seam where that is clear, and otherwise as near it as the walls allow");

    // Refusals, with the reference's messages.
    const auto refusal = [&](const std::string &paths, const std::string &radius) {
        return message<ValueError>(pocket(paths, radius).c_str());
    };
    expect(refusal("[[10,10],[17,10],[17,17],[10,17],[10,10]]", "1.8") == "The pocket has insufficient room for the cutter and helix radius",
           "a pocket the cutter fits and the helix does not");
    expect(refusal("[[10,10],[40,10],[40,40],[10,40],[10,10]],[[50,10],[57,10],[57,17],[50,17],[50,10]]", "1.8") ==
               "No clear helix and connecting feed to this pocket contour; reduce the helix radius or use a contour ramp",
           "a small pocket beside a large one: no straight feed leads into it");
    expect(refusal(square, "2.5") == "Helix radius cannot exceed the cutter radius; a larger helix leaves a central core",
           "a helix wider than the cutter");
    expect(refusal(square, "\"wide\"") == "entry_radius must be numeric", "a helix radius that is not a number");
    expect(message<ValueError>(R"({"mode":"router","width":100,"height":50,"feed":600,"power":1,"operation":"pocket",
        "router_entry":"helix","tool_diameter":3,"stepover":1.5,"entry_radius":0.05,"entry_angle":0.25,"depth":10,"step":10,
        "paths":[[[20,20],[25,20],[25,25],[20,25],[20,20]]]})") == "Helix exceeds the path segment limit",
           "a helix of more turns than a program may hold");

    // Generated pockets: a rectangle with its corners cut by different amounts, sometimes with a triangular
    // island and sometimes with a small second pocket beside it. Every coordinate is a whole number of
    // thousandths, so the pockets are the same on every platform. For each helix placed, the centre must be
    // in the pocket and at least cutter radius + helix radius from every wall, and the feed to the seam at
    // least the cutter radius from every wall, less the two half steps of the kernel's grid.
    std::uint64_t state = 2026, digest = 1469598103934665603ULL;
    const auto draw = [&](std::uint64_t below) {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        return (state >> 33) % below;
    };
    const auto mm = [](std::uint64_t thousandths) { return static_cast<double>(thousandths) / 1000.0; };
    std::size_t helices = 0, refused = 0;
    bool clear = true;
    for (int round = 0; round < 120; ++round) {
        const double x0 = mm(20000 + draw(5000));
        const double y0 = mm(20000 + draw(5000));
        const double w = mm(9000 + draw(14000));
        const double h = mm(9000 + draw(14000));
        double cut[4];
        for (double &corner : cut) corner = mm(draw(4000));
        json outer = json::array({json::array({x0 + cut[0], y0}), json::array({x0 + w - cut[1], y0}), json::array({x0 + w, y0 + cut[1]}),
                                  json::array({x0 + w, y0 + h - cut[2]}), json::array({x0 + w - cut[2], y0 + h}),
                                  json::array({x0 + cut[3], y0 + h}), json::array({x0, y0 + h - cut[3]}), json::array({x0, y0 + cut[0]})});
        outer.push_back(outer[0]);
        json pockets = json::array({outer});
        const std::uint64_t extra = draw(3);
        if (extra == 1) {  // an island
            const double ix = x0 + w / 2 + mm(draw(3000)) - 1.5;
            const double iy = y0 + h / 2 + mm(draw(3000)) - 1.5;
            const double size = mm(500 + draw(2500));
            pockets.push_back(json::array({json::array({ix, iy}), json::array({ix + size, iy + size / 4}),
                                           json::array({ix + size / 3, iy + size}), json::array({ix, iy})}));
        } else if (extra == 2) {  // a second pocket, which the helix may not fit
            const double side = mm(1200 + draw(3500));
            pockets.push_back(json::array({json::array({x0 + w + 3, y0}), json::array({x0 + w + 3 + side, y0}),
                                           json::array({x0 + w + 3 + side, y0 + side}), json::array({x0 + w + 3, y0 + side}),
                                           json::array({x0 + w + 3, y0})}));
        }
        const double bit = mm(500 + 250 * draw(6));
        const double radius = std::min(bit, mm(50 + 150 * draw(8)));
        json entries, starts = json::array();
        try {
            const json cuts = operation_call("operation", json{{"op", "pocket"}, {"paths", pockets}, {"radius", bit}, {"step", bit}})["paths"];
            for (const json &pass : cuts) starts.push_back(pass[0]);
            entries = operation_call("operation", json{{"op", "helix"}, {"paths", pockets}, {"seams", starts},
                                                       {"bit_radius", bit}, {"radius", radius}})["entries"];
        } catch (const ValueError &) {
            ++refused;
            continue;
        }
        if (entries.size() != starts.size()) clear = false;
        for (std::size_t i = 0; i < entries.size() && i < starts.size(); ++i) {
            ++helices;
            const double cx = entries[i][0].get<double>(), cy = entries[i][1].get<double>(), angle = entries[i][2].get<double>();
            for (const double value : {cx, cy}) {
                std::uint64_t bits;
                static_assert(sizeof bits == sizeof value, "a double is 64 bits");
                std::copy(reinterpret_cast<const unsigned char *>(&value), reinterpret_cast<const unsigned char *>(&value) + 8,
                          reinterpret_cast<unsigned char *>(&bits));
                for (int byte = 0; byte < 8; ++byte) digest = (digest ^ ((bits >> (8 * byte)) & 0xff)) * 1099511628211ULL;
            }
            if (!in_pocket(pockets, cx, cy) || to_walls(pockets, cx, cy) < bit + radius) clear = false;
            // The feed, from the point of the circle where the helix ends to the seam, a tenth at a time.
            const double sx = cx + radius * std::cos(angle), sy = cy + radius * std::sin(angle);
            const double ex = starts[i][0].get<double>(), ey = starts[i][1].get<double>();
            for (int step = 0; step <= 10; ++step) {
                const double fx = sx + (ex - sx) * step / 10, fy = sy + (ey - sy) * step / 10;
                if (!in_pocket(pockets, fx, fy) || to_walls(pockets, fx, fy) < bit - 2e-6) clear = false;
            }
        }
    }
    expect(clear, "every helix and its feed keep the cutter clear of the pocket's walls and islands");
    expect(helices > 300 && refused > 5 && refused < 80, "the generated pockets place helices and refuse some");
    if (digest != HELIX_DIGEST) std::printf("helix centres: digest %llu\n", static_cast<unsigned long long>(digest));
    expect(digest == HELIX_DIGEST, "the helix centres are the recorded ones");
    std::printf("helical entries: %zu helices in generated pockets, %zu pockets refused\n", helices, refused);
}

// FNV-1a of the paths and depths carved in the generated shapes of v_carving(), recorded from x86-64 GCC.
// Nothing in a V-carve comes from the C library but square roots, so every platform must give this value.
static const std::uint64_t VCARVE_DIGEST = 9609829322037520089ULL;

// V-carving: the program, the refusals, and for generated shapes that the bit never cuts outside the
// outline, measured with the plain distance function above, which shares no code with the core.
static void v_carving() {
    // A 30 by 8 mm bar carved with a 90 degree bit: the middle of the bar is 4 mm from its sides, so with
    // half a millimetre taken off for the sampling the bit goes 3.5 mm deep there, less than the 6 mm asked.
    const char *settings = R"("mode":"router","protocol":"grbl","width":90,"height":90,"safe":3,"power":9000,"feed":400,
        "plunge":90,"operation":"vcarve")";
    const auto carve = [&](const std::string &paths, const std::string &more) {
        return "{" + std::string(settings) + "," + more + ",\"paths\":[" + paths + "]}";
    };
    const std::string bar = "[[10,10],[40,10],[40,18],[10,18],[10,10]]";
    const Job job = generate(json::parse(carve(bar, R"("v_angle":90,"v_resolution":0.5,"depth":6,"step":6,"tool_diameter":12)")));
    double deepest = 0, lowest_end = 0;
    for (const Segment &move : job.segments) deepest = std::min(deepest, move.end_z), lowest_end = std::min(lowest_end, std::min(move.start_z, move.end_z));
    expect(job.lines.size() > 400 && job.lines[9] == "G0 Z3.000" && job.lines.back() == "M5" && std::fabs(deepest + 3.5) < 1e-9,
           "a bar carved to the depth its width allows: " + std::to_string(job.lines.size()) + " lines, deepest " + std::to_string(deepest));
    expect(job.warnings.size() == 4 && job.warnings[1] == "Sampled medial-axis V-carve with conservative sampling allowance; fine detail and "
                                                           "wide-area flat clearing require inspection.",
           "its warning");
    expect(job.bounds[0] >= 10 && job.bounds[1] >= 10 && job.bounds[2] <= 40 && job.bounds[3] <= 18, "its bounds are inside the bar");
    // The depth of cut and the tool's radius each limit the depth.
    const auto deepest_of = [&](const std::string &more) {
        double low = 0;
        for (const Segment &move : generate(json::parse(carve(bar, more))).segments) low = std::min(low, move.end_z);
        return low;
    };
    expect(deepest_of(R"("v_angle":90,"v_resolution":0.5,"depth":2,"step":2,"tool_diameter":12)") == -2.0, "no deeper than the depth of cut");
    expect(std::fabs(deepest_of(R"("v_angle":90,"v_resolution":0.5,"depth":6,"step":6,"tool_diameter":5)") + 2.5) < 1e-12, "no deeper than the bit's radius allows");
    expect(deepest_of(R"("v_resolution":0.5,"depth":6,"step":3,"tool_diameter":12)") == -6.0, "two levels reach the depth of cut with a 60 degree bit");

    // The same paths through the command Studio's Python calls: a depth for every point, and every path
    // starting where the last ended or as near it as any path does.
    const json contours = json::parse("[" + bar + "]");
    const json carved = operation_call("operation", json{{"op", "vcarve"}, {"paths", contours}, {"resolution", 0.5}, {"angle", 90.0}, {"depth", 6.0}, {"radius", 6.0}});
    bool matched = carved["paths"].size() == carved["depths"].size() && carved["paths"].size() > 20;
    for (std::size_t i = 0; matched && i < carved["paths"].size(); ++i) matched = carved["paths"][i].size() == carved["depths"][i].size() && carved["paths"][i].size() >= 2;
    expect(matched, "the command gives a depth for every point");
    expect(carved["paths"][0][0].dump() == "[10.0,10.75]" && carved["depths"][0][0].dump() == "-0.0",
           "the first path starts at the smallest end, on the wall, at no depth: " + carved["paths"][0][0].dump() + " " + carved["depths"][0][0].dump());

    // A corner that turns into a place wider than the bit cuts: the wedge between its two walls was left standing, nearly to
    // the stock top. Round it the stock is as deep as beside a straight wall. An island has four such corners.
    for (const char *wide : {"[[[10,10],[60,10],[60,30],[35,30],[35,55],[10,55],[10,10]]]", "[[[5,0],[65,0],[65,60],[5,60],[5,0]],[[35,30],[50,30],[50,45],[35,45],[35,30]]]"}) {
        const json cut = operation_call("operation", json{{"op", "vcarve"}, {"paths", json::parse(wide)}, {"resolution", 0.2}, {"angle", 60.0}, {"depth", 2.0}, {"radius", 12.0}});
        const double slope = std::tan(30 * 3.141592653589793 / 180);
        const bool island = json::parse(wide).size() == 2;
        double left = -1e300;
        for (int turn = 1; turn < 18; ++turn)
            for (const double away : {0.4, 0.8, 1.2}) {
                // The L's wedge lies down and to the left of its corner; so does that of the island's first corner.
                const double way = (180 + 5.0 * turn) * 3.141592653589793 / 180, x = 35 + away * std::cos(way), y = 30 + away * std::sin(way);
                double low = 0;
                for (std::size_t i = 0; i < cut["paths"].size(); ++i)
                    for (std::size_t k = 0; k < cut["paths"][i].size(); ++k)
                        low = std::min(low, cut["depths"][i][k].get<double>() + std::hypot(cut["paths"][i][k][0].get<double>() - x, cut["paths"][i][k][1].get<double>() - y) / slope);
                left = std::max(left, low + std::min(2.0, away / slope));
            }
        expect(left < 0.7, std::string("the wedge at a corner is carved, ") + (island ? "an island: " : "an L: ") + std::to_string(left) + " mm left standing");
    }

    // Refusals, with the reference's messages and in its order.
    const auto refusal = [&](const std::string &paths, const std::string &more) { return message<ValueError>(carve(paths, more).c_str()); };
    expect(message<ValueError>(R"({"mode":"laser","operation":"vcarve","width":100,"height":50,"feed":600,"power":1,
        "paths":[[[10,10],[30,10],[30,30],[10,30],[10,10]]]})") == "V-carving requires router mode",
           "V-carving with a laser");
    expect(message<ValueError>(R"({"mode":"laser","operation":"vcarve","width":100,"height":50,"feed":600,"power":1,
        "paths":[[[10,10],[30,30],[30,10],[10,30],[10,10]]]})") == "Repair self-crossing or zero-area contours before CAM",
           "a contour that crosses itself is reported before the head");
    expect(refusal(bar, R"("v_resolution":0.05)") == "v_resolution must be between 0.1 and 5" && refusal(bar, R"("v_angle":171)") == "v_angle must be between 10 and 170" &&
               refusal(bar, R"("v_angle":"sharp")") == "v_angle must be numeric" && refusal(bar, R"("v_resolution":0.5,"tool_diameter":0.05)") == "tool_diameter must be between 0.1 and 100",
           "settings out of range");
    expect(refusal("[[2,2],[88,2],[88,88],[2,88],[2,2]],[[4,4],[86,4],[86,86],[4,86],[4,4]],[[6,6],[84,6],[84,84],[6,84],[6,6]],[[8,8],[82,8],[82,82],[8,82],[8,8]]",
                   R"("v_resolution":0.1)") == "V-carve outline too complex; increase sampling interval",
           "an outline of more than 12,000 samples");
    expect(refusal("[[10,10],[40,10],[40,10.8],[10,10.8],[10,10]]", R"("v_resolution":0.5)") == "Operation produced no toolpaths", "a bar narrower than the sampling allowance");
    expect(message<ValueError>(R"({"mode":"router","operation":"vcarve","width":2000,"height":2000,"feed":600,"power":1,"depth":50,"tool_diameter":100,
        "v_resolution":0.7,"paths":[[[10,10],[1990,10],[1990,1990],[10,1990],[10,10]]]})") == "Job exceeds 200,000 cutting segments",
           "a carve of more points than a job may hold");
    expect(refusal(bar, R"("v_resolution":0.5,"router_entry":"ramp")") == "Ramp and helix entries require flat end mills on closed profiles or pockets with one target depth",
           "a ramp into a V-carve");

    // Generated shapes: a rectangle with its corners cut by different amounts, sometimes with a triangular
    // island and sometimes with a second shape beside it, every coordinate a whole number of thousandths.
    // At every point of every path the circle the bit cuts at that depth must reach no wall: its radius is
    // at most the distance to the nearest wall less the sampling interval, so the straight move to the next
    // point, which is no longer than the interval, stays clear as well, and the middle of each move is
    // measured to show it.
    std::uint64_t state = 2027, digest = 1469598103934665603ULL;
    const auto draw = [&](std::uint64_t below) {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        return (state >> 33) % below;
    };
    const auto mm = [](std::uint64_t thousandths) { return static_cast<double>(thousandths) / 1000.0; };
    const auto absorb = [&](double value) {
        std::uint64_t bits;
        std::copy(reinterpret_cast<const unsigned char *>(&value), reinterpret_cast<const unsigned char *>(&value) + 8, reinterpret_cast<unsigned char *>(&bits));
        for (int byte = 0; byte < 8; ++byte) digest = (digest ^ ((bits >> (8 * byte)) & 0xff)) * 1099511628211ULL;
    };
    std::size_t points = 0, paths = 0, cutting = 0, empty = 0;
    double least_margin = 1e300, longest_step = 0;
    bool safe = true, inside = true, bounded = true, once = true;
    for (int round = 0; round < 100; ++round) {
        const double x0 = mm(20000 + draw(5000));
        const double y0 = mm(20000 + draw(5000));
        const double w = mm(3000 + draw(22000));
        const bool thin = round % 12 == 5;  // a sliver: nowhere further from its sides than the interval
        const double h = thin ? mm(100 + draw(300)) : mm(3000 + draw(14000));
        double cut[4];
        for (double &corner : cut) corner = thin ? 0 : mm(draw(1400));
        json outer = json::array({json::array({x0 + cut[0], y0}), json::array({x0 + w - cut[1], y0}), json::array({x0 + w, y0 + cut[1]}),
                                  json::array({x0 + w, y0 + h - cut[2]}), json::array({x0 + w - cut[2], y0 + h}),
                                  json::array({x0 + cut[3], y0 + h}), json::array({x0, y0 + h - cut[3]}), json::array({x0, y0 + cut[0]})});
        outer.push_back(outer[0]);
        json shapes = json::array({outer});
        const std::uint64_t extra = thin ? 0 : draw(3);
        if (extra == 1 && w > 8 && h > 8) {  // an island
            const double ix = x0 + w / 2 + mm(draw(2000)) - 1.5;
            const double iy = y0 + h / 2 + mm(draw(2000)) - 1.5;
            const double size = mm(500 + draw(2000));
            shapes.push_back(json::array({json::array({ix, iy}), json::array({ix + size, iy + size / 4}),
                                          json::array({ix + size / 3, iy + size}), json::array({ix, iy})}));
        } else if (extra == 2) {  // a second shape, thin enough at times that nothing is carved in it
            const double side = mm(600 + draw(5000));
            shapes.push_back(json::array({json::array({x0 + w + 3, y0}), json::array({x0 + w + 3 + side, y0}),
                                          json::array({x0 + w + 3 + side / 2, y0 + 2 * side}), json::array({x0 + w + 3, y0})}));
        }
        const double resolution = mm(200 + 100 * draw(9));
        const double angle = static_cast<double>(30 + 15 * draw(7));
        const double depth = mm(500 + 500 * draw(8));
        const double radius = mm(500 + 500 * draw(8));
        const json result = operation_call("operation", json{{"op", "vcarve"}, {"paths", shapes}, {"resolution", resolution}, {"angle", angle},
                                                             {"depth", depth}, {"radius", radius}});
        const json &lines = result["paths"], &depths = result["depths"];
        if (lines.empty()) ++empty;
        const double slope = std::tan(angle / 2 * 3.141592653589793 / 180);
        std::vector<std::array<double, 4>> moves;
        for (std::size_t i = 0; i < lines.size(); ++i) {
            ++paths;
            double px = 0, py = 0, pz = 0;
            for (std::size_t k = 0; k < lines[i].size(); ++k) {
                ++points;
                const double x = lines[i][k][0].get<double>(), y = lines[i][k][1].get<double>(), z = depths[i][k].get<double>();
                absorb(x), absorb(y), absorb(z);
                const double wall = to_walls(shapes, x, y), reach = -z * slope;
                if (!(z <= 0) || -z > depth || reach > radius * (1 + 1e-12)) bounded = false;
                if (z < 0) {
                    ++cutting;
                    if (!in_pocket(shapes, x, y)) inside = false;
                    // The interval less two steps of the kernel's grid, for the rounding of the point and of the walls.
                    if (reach > wall - resolution + 2e-6) safe = false;
                    least_margin = std::min(least_margin, wall - reach);
                } else if (wall > 2e-6 && !in_pocket(shapes, x, y)) {
                    inside = false;  // a point at no depth may sit on a wall, within the grid, but not beyond it
                }
                if (k) {
                    const double mx = (x + px) / 2, my = (y + py) / 2, mz = (z + pz) / 2;
                    if (mz < 0 && -mz * slope > to_walls(shapes, mx, my)) safe = false;
                    if (mz < 0) least_margin = std::min(least_margin, to_walls(shapes, mx, my) + mz * slope);
                    longest_step = std::max(longest_step, std::hypot(x - px, y - py) - resolution);
                    moves.push_back(x < px || (x == px && y < py) ? std::array<double, 4>{x, y, px, py} : std::array<double, 4>{px, py, x, y});
                }
                px = x, py = y, pz = z;
            }
        }
        std::sort(moves.begin(), moves.end());
        if (std::adjacent_find(moves.begin(), moves.end()) != moves.end()) once = false;
    }
    expect(safe, "the bit cuts outside an outline");
    expect(inside, "a point of a V-carve is outside its region");
    expect(bounded, "a V-carve goes deeper than the depth of cut or wider than the bit");
    expect(once, "a piece of a V-carve is cut twice");
    expect(longest_step < 1e-6, "a move of a V-carve is longer than the sampling interval");
    expect(points > 50000 && cutting > 20000 && empty > 0 && empty < 30, "the generated shapes are carved, and a few too thin to carve: " + std::to_string(empty));
    if (digest != VCARVE_DIGEST) std::printf("V-carving: digest %llu\n", static_cast<unsigned long long>(digest));
    expect(digest == VCARVE_DIGEST, "the V-carve paths are the recorded ones");
    std::printf("V-carving: %zu points in %zu paths of generated shapes, %zu of them cutting; the bit stays at least %.4f mm from every wall\n", points, paths,
                cutting, least_margin);
}

// FNV-1a of one isolation answer as JSON text, recorded from x86-64 GCC. See circuit_boards().
static const std::uint64_t ISOLATION_DIGEST = 14393510534754887855ULL;

// What a circuit board command answers, or the message it refuses with.
static json board(const char *command, const std::string &text, json request = json::object()) {
    request["text"] = text;
    try {
        return pcb_call(command, request);
    } catch (const ValueError &error) {
        return std::string(error.what());
    } catch (const std::exception &) {
        return "(another exception)";
    }
}

static void circuit_boards() {
    // Gerber: a flash, a line, a quarter arc and a macro with arithmetic, in millimetres with six decimals.
    const std::string head = "%FSLAX46Y46*%\n%MOMM*%\n";
    const json layer =
        board("gerber",
              head +
                  "%AMBOX*$3=$1x2*21,1,$3,$2,0,0,90*%\n%ADD10C,0.5*%\n%ADD11BOX,1.5X1*%\nD11*\nX2000000Y3000000D03*\n"
                  "D10*\nG01*\nX0Y0D02*\nX10000000Y0D01*\nG75*\nG03X0Y10000000I-10000000J0D01*\nM02*\n");
    expect(layer.is_object() && layer["counts"] == json::parse(R"({"flash":1,"line":1,"arc":1,"region":0})") &&
               layer["warnings"].empty(),
           "a Gerber layer is read");
    if (layer.is_object()) {
        const json &objects = layer["objects"];
        expect(objects[0] == json::parse(R"({"type":"flash","polarity":"dark","aperture":11,"at":[2.0,3.0]})"),
               "its flash");
        expect(objects[1]["end"] == json::parse("[10.0,0.0]") && objects[2]["centre"] == json::parse("[0.0,0.0]") &&
                   objects[2]["clockwise"] == false && objects[2]["points"].size() > 8,
               "its line and arc");
        bool on_arc = true;
        for (const json &point : objects[2]["points"])
            on_arc = on_arc && std::fabs(std::hypot(point[0].get<double>(), point[1].get<double>()) - 10) < 1e-5;
        expect(on_arc, "the flattened arc lies on the circle");
        // $3 = 1.5 x 2 wide and 1 high, turned a quarter turn: 1 wide and 3 high.
        expect(layer["apertures"][1]["parts"][0]["points"] ==
                   json::parse("[[0.5,-1.5],[0.5,1.5],[-0.5,1.5],[-0.5,-1.5],[0.5,-1.5]]"),
               "a macro with arithmetic and rotation");
        expect(layer["bounds"] == json::parse("[-0.25,-0.25,10.25,10.25]"),
               "the bounds include the apertures and the arc's reach");
    }
    expect(board("gerber", head + "%ADD10C,0.5*%\nD10*\nX0Y0D03*\n") ==
               "The Gerber file has no end-of-file command (M02); it may be truncated",
           "a truncated Gerber file is refused");
    expect(board("gerber", head + "D12*\nM02*\n") == "Line 3: aperture D12 is selected but not defined",
           "an unknown aperture is refused");
    expect(board("gerber", head + "%ADD10C,0.5*%\nD10*\n%SRX1000Y1000I1J1*%\nX0Y0D03*\nM02*\n") ==
               "Step-and-repeat would draw more than 100000 objects",
           "a huge step-and-repeat is refused before it is expanded");
    expect(
        board("gerber", head + "%AMD*1,1," + std::string(5000, '(') + "1" + std::string(5000, ')') +
                            ",0,0*%\n%ADD10D*%\nM02*\n") == "Line 4: aperture macro D nests brackets more than 32 deep",
        "deep macro nesting is refused");
    expect(board("gerber", head + "%ADD10C,0.5*%\nD10*\nX99999999999Y0D03*\nM02*\n") ==
               "Line 5: a coordinate lies outside -10000 to 10000 mm",
           "an absurd coordinate is refused");

    // A board outline: four lines out of order close into one path; with one missing it is open.
    const std::string edges = head +
                              "%ADD10C,0.1*%\nD10*\nG01*\nX0Y0D02*\nX8000000Y0D01*\nX0Y5000000D02*\nX0Y0D01*"
                              "\nX8000000Y5000000D02*\nX8000000Y0D01*\n";
    const json outline =
        board("gerber-outline", edges + "X8000000Y5000000D02*\nX0Y5000000D01*\nM02*\n", json{{"offset", {1, 2}}});
    expect(outline.is_object() &&
               outline["paths"] == json::parse("[[[1.0,2.0],[9.0,2.0],[9.0,7.0],[1.0,7.0],[1.0,2.0]]]") &&
               outline["bounds"] == json::parse("[1.0,2.0,9.0,7.0]"),
           "a board outline is joined into a closed path");
    const json open = board("gerber-outline", edges + "M02*\n");
    expect(open.is_string() && open.get<std::string>().find("The board outline is open at X") == 0,
           "an open outline is refused");

    // Excellon: inches with leading zeros omitted and a repeat; then a file that leaves its format unstated.
    const json drill = board("excellon", "M48\nINCH,TZ\nT1C0.04\n%\nT1\nX10000Y5000\nR2X2500\nM30\n");
    expect(drill.is_object() &&
               drill["tools"] ==
                   json::parse(R"([{"number":1,"diameter":1.016,"hits":[[25.4,12.7],[31.75,12.7],[38.1,12.7]]}])") &&
               drill["interpretation"]["omitted_zeros"] == "leading" && drill["warnings"].size() == 1,
           "a drill file in inches with a repeat");
    const std::string bare = "M48\nM72\nT1C0.04\n%\nT1\nX5200Y3400\nM30\n";
    const json guessed = board("excellon", bare),
               stated = board("excellon", bare, json{{"omitted_zeros", "leading"}, {"integer", 2}, {"decimal", 4}});
    expect(guessed.is_object() && guessed["warnings"].size() == 2 &&
               guessed["interpretation"]["zeros_from"] == "default" &&
               guessed["tools"][0]["hits"] == json::parse("[[1320.8,863.6]]"),
           "an unstated number format is read by the defaults and reported");
    expect(stated.is_object() && stated["warnings"].empty() &&
               stated["tools"][0]["hits"] == json::parse("[[13.208,8.636]]"),
           "the request can state the number format");
    expect(board("excellon", "M48\nT1C0.8\n%\nT1\nX1.0Y1.0\nM30\n") ==
               "The drill file does not state its units (METRIC, INCH, M71 or M72); give \"units\" in the request",
           "units are not assumed");
    const json drills = board(
        "excellon-drills", "M48\nMETRIC\nT1C0.8\nT2C0.4\nT3C0.8\n%\nT1\nX1.0Y1.0\nT2\nX2.0Y1.0\nT3\nX3.0Y1.0\nM30\n");
    expect(drills.is_object() && drills["operations"] == json::parse(R"([
               {"operation":"drill","tool_shape":"drill","tool_diameter":0.4,"paths":[[[2.0,1.0],[2.0,1.0]]]},
               {"operation":"drill","tool_shape":"drill","tool_diameter":0.8,"paths":[[[1.0,1.0],[1.0,1.0]],[[3.0,1.0],[3.0,1.0]]]}])"),
           "holes become drilling operations grouped by diameter");

    // Isolation: three round pads with gaps of 0.15 and 0.85 mm, and a tool that cuts 0.2 mm wide. The first
    // two stay joined, which is reported with the place and the gap; the contours are closed and lie half a
    // tool width outside the copper.
    const std::string pads = head + "%ADD10C,1.0*%\nD10*\nX0Y0D03*\nX1150000Y0D03*\nX3000000Y0D03*\nM02*\n";
    const json isolation = board("gerber-isolation", pads, json{{"tool_width", 0.2}});
    expect(isolation.is_object() && isolation["islands"] == 3 && isolation["path_count"] == 2 &&
               isolation["unreachable_count"] == 1 && isolation["unreachable"][0]["gap"] == 0.15 &&
               isolation["unreachable"][0]["islands"] == json::parse("[0,1]") && isolation["smallest_gap"] == 0.15 &&
               isolation["separating_tool_width"] == 0.147 && isolation["bounds"] == json::parse("[-0.6,-0.6,3.6,0.6]") &&
               isolation["warnings"].size() == 1,
           "isolation contours, and the place the tool cannot reach");
    if (isolation.is_object()) {
        bool closed = true, apart = true;
        for (const json &path : isolation["operations"][0]["paths"]) {
            closed = closed && path[0] == path[path.size() - 1];
            for (const json &point : path) {
                // No nearer than half the tool width to any pad, and no further than the round-corner allowance.
                double nearest = 1e9;
                for (const double centre : {0.0, 1.15, 3.0})
                    nearest = std::min(nearest, std::hypot(point[0].get<double>() - centre, point[1].get<double>()) - 0.5);
                apart = apart && nearest > 0.1 - 1e-9 && nearest < 0.1 + 0.005 + 0.001 + 1e-6;
            }
        }
        expect(closed && apart, "every contour point is half a tool width from the copper");
    }
    const json narrow = board("gerber-isolation", pads, json{{"tool_width", 0.147}, {"passes", 2}, {"mirror_x", 2}});
    expect(narrow.is_object() && narrow["unreachable_count"] == 0 && narrow["path_count"] == 5 && narrow["warnings"].empty() &&
               narrow["copper_bounds"] == json::parse("[0.5,-0.5,4.5,0.5]") &&
               narrow["cut"] == json::parse(R"([{"distance":0.1911,"pass":2,"paths":2},{"distance":0.0735,"pass":1,"paths":3}])"),
           "a tool narrow enough separates every pad; mirrored about X2, outer pass first");
    // The whole answer, to the last digit: the kernel works in whole nanometres, so every platform agrees.
    std::uint64_t digest = 1469598103934665603ULL;
    for (const unsigned char c : narrow.dump()) digest = (digest ^ c) * 1099511628211ULL;
    expect(digest == ISOLATION_DIGEST, "the isolation answer is the recorded one: digest " + std::to_string(digest));
    expect(board("gerber-isolation", pads) == "Give \"tool_width\": the width of cut at the engraving depth, in millimetres",
           "isolation needs the tool width");
}

// Rotary output (studio/rotary.py): small jobs as the reference writes them, a given program, and refusals.
static void rotary() {
    const auto program = [](const json &job) {
        std::string text;
        for (const json &line : job.at("lines")) text += line.get<std::string>() + "\n";
        return text;
    };
    const char *router_project = R"({"mode":"router","protocol":"grbl","width":100,"height":60,"feed":600,"plunge":200,
        "power":10000,"safe":3,"depth":1,"step":0.5,"paths":[[[10,20],[30,20],[30,40]]]})";
    const json router = generate_rotary(
        json::parse(router_project),
        json::parse(R"({"diameter":40,"wrap_axis":"X","postprocessor":"xpro-v5","direction":1,"angle_offset":10})"));
    expect(program(router) ==
               "G21\nG90\nG17\nG94\nG54\nM5\nG0 Z3.000000\nM3 S10000\nG4 P2\nG0 Z3.000000\n"
               "G0 A38.647890 X20.000000\nG93\nG1 Z-0.500000 F57.142857143\n"
               "G1 A95.943669 X20.000000 F30.000000000\nG1 A95.943669 X40.000000 F30.000000000\nG94\n"
               "G0 Z3.000000\nG0 Z3.000000\nG0 A38.647890 X20.000000\nG93\nG1 Z-1.000000 F50.000000000\n"
               "G1 A95.943669 X20.000000 F30.000000000\nG1 A95.943669 X40.000000 F30.000000000\nG94\n"
               "G0 Z3.000000\nM5\nG94 F600.000000\n",
           "a router job on a 40 mm cylinder for xPRO V5");
    expect(router.at("rotary").at("angle_bounds").dump() == "[38.64788975654116,95.94366926962348]" &&
               router.at("rotary").at("radial_bounds").dump() == "[-1.0,3.0]" &&
               router.at("rotary").at("feed_minutes").dump() == "0.17083333333333334" &&
               router.at("cut_length").dump() == "80.0" && router.at("cut_minutes").dump() == "0.13",
           "a router job on a 40 mm cylinder for xPRO V5: its rotary setup and totals");
    const json laser = generate_rotary(json::parse(R"({"mode":"laser","protocol":"grblhal","width":100,"height":60,"feed":1200,
        "power":500,"passes":1,"paths":[[[10,20],[30,20],[30,40]]]})"),
                                      json::parse(R"({"diameter":50,"wrap_axis":"Y","postprocessor":"grblhal","output_axis":"B","feed_reference":"cut","direction":-1})"));
    expect(program(laser) ==
               "G21\nG90\nG17\nG93\nG54\nM5\nM5\nG0 Y10.000000 B-45.836624\nM4 S500\n"
               "G1 Y30.000000 B-45.836624 F60.000000000 S500\nG1 Y30.000000 B-91.673247 F60.000000000 S500\nM5\n"
               "M5\nG94 F1200.000000\n",
           "a laser job on B, reversed, fed at the cut radius");
    expect(laser.at("rotary").at("angle_bounds").dump() == "[-91.67324722093171,-45.83662361046586]" &&
               laser.at("rotary").at("radial_bounds").dump() == "[0.0,0.0]" &&
               laser.at("rotary").at("feed_minutes").dump() == "0.03333333333333333" &&
               laser.at("cut_length").dump() == "40.0" && laser.at("cut_minutes").dump() == "0.03",
           "a laser job on B, reversed, fed at the cut radius: its rotary setup and totals");
    const json relief = generate_rotary(json::parse(R"({"mode":"router","width":100,"height":60,"feed":600,"plunge":200,
        "power":10000,"safe":3,"depth":1,"step":0.5,"paths":[[[10,20],[30,20],[30,40]]],"protocol":"linuxcnc",
        "path_depths":[[-0.25,-0.5,-1]]})"),
                                       json::parse(R"({"diameter":60,"wrap_axis":"X","postprocessor":"linuxcnc","output_axis":"C","feed_reference":"cut","fixture":{"axial_min":0,"axial_max":50,"min_radius":5}})"));
    expect(program(relief) ==
               "G21\nG90\nG40\nG49\nG80\nG61\nG17\nG93\nG54\nM5\nG0 X3.000000\nM3 S10000\nG4 P2\nG0 X3.000000\n"
               "G0 C19.098593 Z20.000000\nG1 X-0.250000 F61.538461538\n"
               "G1 C57.295780 Z20.000000 X-0.500000 F10.125771076\n"
               "G1 C57.295780 Z40.000000 X-0.500000 F10.000000000\nG0 X3.000000\nG0 X3.000000\n"
               "G0 C19.098593 Z20.000000\nG1 X-0.250000 F61.538461538\n"
               "G1 C57.295780 Z20.000000 X-0.500000 F10.125771076\n"
               "G1 C57.295780 Z40.000000 X-1.000000 F9.996876464\nG0 X3.000000\nM5\nG94 F200.000000\nM30\n",
           "a job with depths on C for LinuxCNC, in a fixture");
    expect(relief.at("rotary").at("angle_bounds").dump() == "[19.098593171027442,57.29577951308233]" &&
               relief.at("rotary").at("radial_bounds").dump() == "[-1.0,3.0]" &&
               relief.at("rotary").at("feed_minutes").dump() == "0.43004706736362863" &&
               relief.at("cut_length").dump() == "80.01" && relief.at("cut_minutes").dump() == "0.4",
           "a job with depths on C for LinuxCNC, in a fixture: its rotary setup and totals");
    // A given program: each block wrapped as it stands, and the job's other keys kept.
    const json given = wrap_job(json::parse(R"({"mode":"router","note":"kept","lines":["G21","G90","G94","M3 S1000","G0 Z5",
        "G0 X0 Y0","G1 Z-1 F100","G1 X10 Y5 F500","G1 X10 Y30 Z-2 F500","M5"]})"),
                                json::parse(R"({"diameter":20,"wrap_axis":"Y","postprocessor":"grblhal"})"));
    expect(program(given) ==
               "G21\nG90\nG93\nM3 S1000\nG0 Z5.000000\nG0 X0.000000 A0.000000\nG1 Z-1.000000 F16.666666667\n"
               "G1 X10.000000 A28.647890 F44.721359550\nG1 X10.000000 A171.887339 Z-2.000000 F19.984019174\nM5\n"
               "G94 F500.000000\n" &&
               given.at("note").dump() == "\"kept\"" && given.at("warnings").size() == 2 &&
               given.at("rotary").at("feed_minutes").dump() == "0.13240066378778512",
           "a given program wrapped onto a 20 mm cylinder");

    const auto refusal = [](const char *project, const char *options) -> std::string {
        try {
            generate_rotary(json::parse(project), json::parse(options));
        } catch (const ValueError &error) {
            return error.what();
        } catch (const std::exception &) {
            return "(another exception)";
        }
        return "(nothing thrown)";
    };
    expect(refusal(router_project, R"({"diameter":0.5,"wrap_axis":"X","postprocessor":"grblhal"})") ==
               "Diameter must be a finite number in 1..2000",
           "a diameter below the range");
    expect(refusal(router_project, R"({"diameter":40,"wrap_axis":"X","postprocessor":"xpro-v5","output_axis":"B"})") ==
               "Use A on xPRO V5, or A/B/C on grblHAL and LinuxCNC",
           "a drive xPRO V5 does not have");
    expect(refusal(router_project, R"({"diameter":40,"wrap_axis":"X","postprocessor":"grblhal",
               "fixture":{"axial_min":0,"axial_max":10,"min_radius":1}})") == "Rotary toolpath exceeds the fixture axial window",
           "a toolpath outside the fixture");
    expect(refusal(R"({"mode":"router","protocol":"marlin"})", R"({"diameter":40,"wrap_axis":"X","postprocessor":"grblhal"})") ==
               "Select a GRBL-family or LinuxCNC source for rotary CAM",
           "a source the rotary post does not take");
    const auto given_refusal = [](const char *job) -> std::string {
        try {
            wrap_job(json::parse(job), json::parse(R"({"diameter":20,"wrap_axis":"Y","postprocessor":"grblhal"})"));
        } catch (const ValueError &error) {
            return error.what();
        } catch (const NotPorted &error) {
            return std::string("declined: ") + error.what();
        } catch (const std::exception &) {
            return "(another exception)";
        }
        return "(nothing thrown)";
    };
    const std::string canonical = "Rotary requires canonical generated G-code without comments or duplicate words";
    expect(given_refusal(R"j({"mode":"router","lines":["G21","G90","G94","(note)","M5"]})j") == canonical, "a comment");
    expect(given_refusal(R"({"mode":"router","lines":["G21","G90","G94","G1 X1 X2","M5"]})") == canonical, "a word given twice");
    expect(given_refusal(R"({"mode":"router","lines":["G21","M3 S100"]})") == "Rotary source must end with spindle off (M5)",
           "a program that leaves the spindle on");
    // A rotary source is ASCII: the post copies its spindle and dwell lines into the program a controller runs.
    expect(given_refusal("{\"mode\":\"router\",\"lines\":[\"G21\",\"G1 X1\xc2\xa0Y2\",\"M5\"]}") == "Rotary source G-code must be ASCII text",
           "a space of another script in a rotary source");
    expect(given_refusal("{\"mode\":\"router\",\"lines\":[\"G21\",\"G90\",\"G94\",\"M3 S\xd9\xa1\xd9\xa0\",\"M5\"]}") ==
               "Rotary source G-code must be ASCII text",
           "Arabic-Indic digits in a spindle line are not copied to the controller");
}

// Relief finishing and the stock preview (studio/relief.py, studio/simulation.py): small cases as the reference
// computes them, to the bit, and refusals.
static void reliefs_and_stock() {
    const json numbers = prepare_relief(json::parse(R"({"heightmap":[[0,0.5,1],[1,0.5,0],[0.25,0.75,0.5]],"width":4,
        "height":2,"depth":2,"tool_diameter":1,"stepover":1,"tool_shape":"ball","allowance":0.1,"x":1,"y":2})"));
    expect(numbers.at("paths").dump() ==
               "[[[1.0,2.0],[2.0,2.0],[3.0,2.0],[4.0,2.0],[5.0,2.0]],[[5.0,3.0],[4.0,3.0],[3.0,3.0],[2.0,3.0],[1.0,3.0]],"
               "[[1.0,4.0],[2.0,4.0],[3.0,4.0],[4.0,4.0],[5.0,4.0]]]" &&
               numbers.at("path_depths").dump() == "[[0.0,0.0,0.0,0.0,0.0],[0.0,0.0,0.0,0.0,0.0],[0.0,0.0,0.0,0.0,-0.4]]" &&
               numbers.at("surface").at("sample_spacing").dump() == "[2.0,1.0]" && numbers.at("surface").at("rows").dump() == "3",
           "a relief from numbers: raster paths run back and forth, depths capped at the top");
    // White is a luminance of 0.9999999999999999 in the reference's order of arithmetic, not 1.
    const json image = prepare_relief(json::parse(R"({"heightmap_rgb":"AAAA////CsgeWlpa","heightmap_size":[2,2],"width":2,
        "height":2,"depth":1,"tool_diameter":1,"stepover":1,"tool_shape":"flat"})"));
    expect(image.at("path_depths").at(0).dump() == "[-1.1102230246251565e-16,-1.1102230246251565e-16,-1.1102230246251565e-16]",
           "a relief from image bytes, to the bit");
    const auto refusal = [](const char *text) -> std::string {
        try {
            prepare_relief(json::parse(text));
        } catch (const ValueError &error) {
            return error.what();
        }
        return "(nothing thrown)";
    };
    expect(refusal(R"({"width":4})") == "height must be a finite number", "a relief with no height");
    expect(refusal(R"({"heightmap":[[0,1],[1,0]],"width":4,"height":2,"depth":2,"tool_diameter":1,"stepover":2})") ==
               "stepover must not exceed tool_diameter",
           "a stepover wider than the cutter");
    expect(refusal(R"({"heightmap_rgb":"AA=AAAAA","heightmap_size":[2,1],"width":2,"height":2,"depth":1,"tool_diameter":1,
               "stepover":1})") == "heightmap_size must be [columns, rows], each 2..1024",
           "an image size outside the limits");
    expect(refusal(R"({"heightmap_rgb":"AA=AAAAAAAAAAAAA","heightmap_size":[2,2],"width":2,"height":2,"depth":1,
               "tool_diameter":1,"stepover":1})") == "heightmap_rgb must be base64 of columns x rows x 3 bytes",
           "padding inside the base64 text");

    const json stock = simulate_stock(json::parse(R"({"segments":[[0,0,8,0,-1,null,-1],[4,0,4,8,-2]],"width":8,"height":8,
        "resolution":16,"tool_diameter":2,"tool_shape":"ball","stock_thickness":3})"));
    const json &heights = stock.at("heights");
    std::string first, eighth;
    for (size_t i = 0; i < 6; ++i) first += (i ? "," : "") + heights.at(0).at(i).dump();
    for (size_t i = 0; i < 9; ++i) eighth += (i ? "," : "") + heights.at(7).at(i).dump();
    expect(heights.size() == 16 && first == "-1.0,-1.0,-1.0,-1.0,-1.0,-1.0" &&
               eighth == "0.0,0.0,0.0,0.0,0.0,0.0,-1.6000000000000003,-1.9637888196533972,-1.9637888196533972",
           "a stock preview with a ball cutter, to the bit");
    try {
        simulate_stock(json::parse(R"({"segments":[[0,0,1,1,-20]]})"));
        expect(false, "a cut below the stock is refused");
    } catch (const ValueError &error) {
        expect(std::string(error.what()) == "Cut exceeds simulated stock thickness", "a cut below the stock is refused");
    }
    // Text in a row is read by float(), and refused with float()'s message, repr() and all.
    const auto stock_refusal = [](const char *text) -> std::string {
        try {
            simulate_stock(json::parse(text));
        } catch (const ValueError &error) {
            return error.what();
        }
        return "(nothing thrown)";
    };
    expect(stock_refusal(R"({"segments":[[0,0,1,1,"deep"]]})") == "could not convert string to float: 'deep'", "text in a preview row");
    expect(stock_refusal(R"({"segments":[[0,0,1,1,"it's"]]})") == "could not convert string to float: \"it's\"",
           "repr() takes double quotes for text with a single quote");
    expect(stock_refusal(R"({"segments":[[0,0,1,1,"a\tb\u00e9\u200b"]]})") == "could not convert string to float: 'a\\tb\xc3\xa9\\u200b'",
           "repr() escapes a tab and a character that is not printable");
    // Padding after whole groups is refused, as Python 3.12.10 and later refuse it.
    expect(refusal(R"({"heightmap_rgb":"AAAAAAAAAAAAAAAA=","heightmap_size":[2,2],"width":2,"height":2,"depth":1,"tool_diameter":1,
               "stepover":1})") == "heightmap_rgb must be base64 of columns x rows x 3 bytes",
           "padding after whole groups");
}

// Plans for manual tool changes (studio/tool_changes.py): stages for runs of one tool, as the reference gives them.
static void tool_change_plans() {
    const char *project = R"({"mode":"router","protocol":"grbl","width":100,"height":100,"feed":600,"power":1000,
        "safe":5,"depth":1,"step":0.5,"plunge":100,"operation":"line","operations":[
        {"tool_id":1,"tool_name":" First ","paths":[[[10,10],[20,10]]],"tool_diameter":3,"tool_shape":"flat"},
        {"tool_id":1,"paths":[[[10,10],[20,10]]],"tool_diameter":3,"tool_shape":"flat"},
        {"tool_id":2,"paths":[[[10,10],[20,10]]],"tool_diameter":1.5,"tool_shape":"flat"}]})";
    const json plan = plan_tool_changes(json::parse(project));
    const json &stages = plan.at("stages");
    expect(stages.size() == 2 && plan.at("tool_changes").dump() == "1" &&
               stages.at(0).at("filename").dump() == "\"stage-001-tool-001.nc\"" &&
               stages.at(1).at("filename").dump() == "\"stage-002-tool-002.nc\"" &&
               stages.at(0).at("operation_indices").dump() == "[1,2]" && stages.at(1).at("operation_indices").dump() == "[3]",
           "two runs of tools are two stages, each with its operations");
    expect(stages.at(0).at("tool").dump() ==
                   R"({"diameter":3.0,"shape":"flat","tool_id":1,"tool_name":"First","v_angle":null})" &&
               stages.at(1).at("tool").dump() ==
                   R"({"diameter":1.5,"shape":"flat","tool_id":2,"tool_name":"Tool 2","v_angle":null})",
           "the tool of each stage, its name stripped as str.strip() strips it");
    const json &lines = stages.at(0).at("lines");
    expect(lines.size() == 40 && lines.at(38).dump() == "\"G0 Z5.000\"" && lines.at(39).dump() == "\"M5\"" &&
               stages.at(0).at("cut_length").dump() == "40.0",
           "each stage is a whole job that ends retracted with the spindle off");
    const auto refusal = [&](const std::string &changed) -> std::string {
        json given = json::parse(project);
        const json change = json::parse(changed);
        for (const auto &item : change.items()) given[item.key()] = item.value();
        try {
            plan_tool_changes(given);
        } catch (const ValueError &error) {
            return error.what();
        }
        return "(nothing thrown)";
    };
    expect(refusal(R"({"mode":"laser"})") == "Manual tool-change plans require router mode; head changes are not supported",
           "a laser project is refused");
    expect(refusal(R"({"operations":[{"tool_id":0,"paths":[[[10,10],[20,10]]]}]})") ==
               "Assign a tool number to every operation is out of range",
           "tool number 0 is refused");
    expect(refusal(R"({"operations":[{"tool_id":1,"tool_name":"a\tb","paths":[[[10,10],[20,10]]]}]})") ==
               "Tool name must contain 1..80 printable characters",
           "a tool name with a control character is refused");
    expect(refusal(R"({"rotary":{"diameter":10}})") == "Rotary tool-change plans require separate export and setup review",
           "a rotary project is refused");
}

// The fixture clearance check (studio/fixture_collision.py): contacts as the reference reports them, and refusals.
static void fixture_checks() {
    const char *payload = R"({"start":[0,0,4],"lines":["G21","G90","G0 X100"],"tool":{"diameter":2,"stickout":4,
        "holder_diameter":12,"holder_length":15},"fixtures":[{"name":"Bridge clamp","min":[30,1,7],"max":[32,3,10]}]})";
    const json result = check_fixtures(json::parse(payload));
    expect(result.dump() ==
               R"({"collision":true,"contact_count":2,"events":[{"component":"holder","fixture":"Bridge clamp","line":3,)"
               R"("motion":"G0","position":[24.08392,0.0,4.0]},{"component":"tool","fixture":"Bridge clamp","line":3,)"
               R"("motion":"G0","position":[30.0,0.0,4.0]}],"fixtures_checked":1,"moves_checked":1})",
           "a rapid past a clamp: the holder touches first, at the reference's rounded position");
    const auto refusal = [&](const std::string &changed) -> std::string {
        json given = json::parse(payload);
        const json change = json::parse(changed);
        for (const auto &item : change.items()) given[item.key()] = item.value();
        try {
            check_fixtures(given);
        } catch (const ValueError &error) {
            return error.what();
        }
        return "(nothing thrown)";
    };
    expect(refusal(R"({"lines":["G21","G90","G2 X1"]})") == "Cannot check line 3: unsupported instruction G2",
           "an arc is refused with its line number");
    expect(refusal(R"({"fixtures":[{"name":"Jaw","min":[0,0,0],"max":[0,1,1]}]})") ==
               "Jaw requires a positive size on every axis",
           "a box of no width is refused");
    expect(refusal(R"({"lines":[]})") == "Check a generated program with 1–250000 lines", "an empty program is refused");
    // Lines that are not ASCII are read as Python's str methods and re read them.
    expect(refusal("{\"lines\":[\"G21\",\"G90\",\"M3 \xc5\xbf" "1000\",\"G0 X1\"]}") == "(nothing thrown)",
           "str.upper() makes a long s an S");
    expect(refusal("{\"lines\":[\"G21\",\"G90\",\"G0 X1 \xc3\x9f\"]}") == "Cannot check line 3: unsupported or duplicate word SS",
           "a word is named upper-cased, as the reference names it");
    expect(refusal("{\"lines\":[\"G21\",\"G90\",\"\xef\xbc\xa7" "0 X1\"]}") == "Cannot check line 3: unsupported instruction \xef\xbc\xa7" "0",
           "a fullwidth G is no G");
}

// STL height fields (studio/mesh_import.py): a ramp of two facets as the reference rasterises it, and refusals.
static void stl_height_fields() {
    const std::string ramp =
        "c29saWQgcmFtcApmYWNldCBub3JtYWwgMCAwIDEKb3V0ZXIgbG9vcAp2ZXJ0ZXggMCAwIDAKdmVydGV4IDEwIDAgMTAKdmVydGV4IDEwIDEwIDEw"
        "CmVuZGxvb3AKZW5kZmFjZXQKZmFjZXQgbm9ybWFsIDAgMCAxCm91dGVyIGxvb3AKdmVydGV4IDAgMCAwCnZlcnRleCAxMCAxMCAxMAp2ZXJ0ZXgg"
        "MCAxMCAwCmVuZGxvb3AKZW5kZmFjZXQKZW5kc29saWQgcmFtcA==";
    json request = json::object();
    request["content_base64"] = ramp;
    request["resolution"] = 3;
    const json field = stl_heightmap(request);
    expect(field.at("heightmap").dump() == "[[0.5,1.0,1.0],[0.5,1.0,1.0],[0.5,1.0,1.0]]" &&
               field.at("source_bounds").dump() ==
                   R"({"max":[10.0,10.0,10.0],"min":[0.0,0.0,0.0],"size":[10.0,10.0,10.0],"triangles":2,"units":"unspecified"})",
           "an ASCII ramp as a height field: cells raised to the highest point clipped to them");
    const auto refusal = [](const json &given) -> std::string {
        try {
            stl_heightmap(given);
        } catch (const ValueError &error) {
            return error.what();
        }
        return "(nothing thrown)";
    };
    json low = request;
    low["resolution"] = 1;
    expect(refusal(low) == "resolution must be an integer in 2..128", "a resolution below two is refused");
    json empty = json::object();
    empty["content_base64"] = "c29saWQgeAplbmRzb2xpZA==";  // "solid x\nendsolid"
    expect(refusal(empty) == "ASCII STL requires solid and endsolid lines", "an ASCII file of two lines is refused");
}

// Artwork reliefs: squares on a grid of 5 mm steps, whose cells reach 5 mm to each side, so that every count is
// exact; and the reference's messages.
static void artwork_reliefs() {
    auto square = [](double low, double high) {
        return json::array({json::array({low, low}), json::array({high, low}), json::array({high, high}),
                            json::array({low, high}), json::array({low, low})});
    };
    json request = json::object();
    request["paths"] = json::array({square(30, 70)});
    request["width"] = 100;
    request["height"] = 100;
    auto ones = [](const std::vector<std::vector<int>> &matrix) {
        int count = 0;
        for (const auto &row : matrix)
            for (int value : row) count += value;
        return count;
    };
    const auto refusal_of = [](auto call) -> std::string {
        try {
            call();
        } catch (const kerfkite::ValueError &error) {
            return error.what();
        }
        return "";
    };
    request["resolution"] = 16;
    expect(kerfkite::artwork_raster(request).size() == 16, "an artwork raster has resolution rows");
    json low = request;
    low["resolution"] = 11;
    expect(refusal_of([&] { kerfkite::artwork_raster(low); }) == "resolution must be between 16 and 128",
           "a resolution below 16 is refused with the reference's message");
    // 21 points over 100 mm: 5 mm steps, cells reaching 5 mm each way. The square [30, 70] meets the closed cell
    // of every sample from 25 to 75 (11 a side) and covers those from 35 to 65 (7 a side).
    request["resolution"] = 21;
    expect(ones(kerfkite::artwork_raster(request)) == 121, "a raised square keeps the cells it meets, edges included");
    request["kind"] = "recessed";
    expect(ones(kerfkite::artwork_raster(request)) == 441 - 49, "a recessed square cuts only the cells it covers");
    // A hole: the square with a 20 mm square inside it cancels there under the even-odd rule.
    request["paths"] = json::array({square(30, 70), square(40, 60)});
    request["kind"] = "raised";
    // Only the cell of the sample at the hole's centre, [45, 55] square, lies wholly inside the hole.
    expect(ones(kerfkite::artwork_raster(request)) == 120, "a raised outline leaves the cell wholly inside its hole");
    request["kind"] = "recessed";
    // Covered: samples 35..65 whose cells avoid the hole's interior: none of 40..60 (5 a side) with cells
    // reaching into (40, 60); a cell [s - 5, s + 5] stays out of the open hole when s + 5 <= 40 or s - 5 >= 60.
    expect(ones(kerfkite::artwork_raster(request)) == 441 - (49 - 25), "a hole in a recessed outline is kept");
    json open = request;
    open["paths"] = json::array({json::array({json::array({0, 0}), json::array({1, 0}), json::array({1, 1})})});
    expect(refusal_of([&] { kerfkite::artwork_raster(open); }) == "This operation needs closed contours",
           "an open contour is refused");
    json both = request;
    both["paths"] = json::array({square(30, 70), square(30, 70)});
    expect(refusal_of([&] { kerfkite::artwork_raster(both); }) == "Contours cancel under even-odd fill",
           "contours that cancel are refused");
    json kind = request;
    kind["kind"] = "embossed";
    expect(refusal_of([&] { kerfkite::artwork_raster(kind); }) == "Choose raised or recessed relief", "an unknown kind is refused");
    json relief = request;
    relief["kind"] = "raised";
    relief["depth"] = 2;
    relief["tool_diameter"] = 3;
    relief["stepover"] = 1;
    const json answer = kerfkite::artwork_relief(relief);
    const json &warnings = answer.at("warnings");
    expect(warnings[warnings.size() - 1] == json("Artwork relief is conservatively rasterized; increase map resolution for small glyph details."),
           "the artwork relief adds the route's warning");
}

// A relief cut with another cutter than its depths were worked out for is told of, and whether that goes below the surface.
static void relief_cutters() {
    json project = json::parse(R"({"mode": "router", "operation": "line", "width": 100, "height": 100, "feed": 600, "plunge": 200, "power": 1000,
        "depth": 3, "step": 3, "safe": 5, "tool_diameter": 3, "paths": [[[10, 10], [30, 10]]], "path_depths": [[-1, -2]]})");
    const auto cut = [&project](const json &made, double diameter, const char *shape, double angle = 60) {
        json with = project;
        if (!made.is_null()) with["relief_cutter"] = made;
        with["tool_diameter"] = diameter;
        with["v_angle"] = angle;
        if (*shape) with["tool_shape"] = shape;
        return kerfkite::to_json(kerfkite::generate(with));
    };
    const auto told = [](const json &job) { return !job.contains("cutter_warnings") ? 0 : job.at("cuts_too_deep") == json(true) ? 2 : 1; };
    const json ball = json{{"diameter", 6}, {"shape", "ball"}}, flat = json{{"diameter", 6}, {"shape", "flat"}};
    struct Case {
        const json &made;
        double diameter;
        const char *shape;
        double angle;
        int told;  // 0 nothing, 1 leaves stock, 2 too deep
    };
    const Case cases[] = {
        {ball, 6, "", 60, 0},     {ball, 6, "ball", 60, 0}, {ball, 6.005, "ball", 60, 0}, {ball, 6.35, "", 60, 2},   {ball, 6.35, "ball", 60, 2},
        {ball, 3, "", 60, 1},     {ball, 3, "ball", 60, 1}, {ball, 3, "flat", 60, 2},     {ball, 6, "flat", 60, 2},  {ball, 6, "v", 60, 1},
        {ball, 6, "v", 120, 2},   {ball, 1, "v", 170, 1},   {ball, 3, "v", 120, 1},       {ball, 3, "v", 160, 2},    {flat, 6, "flat", 60, 0},
        {flat, 6, "ball", 60, 1}, {flat, 6, "v", 170, 1},   {flat, 3.175, "", 60, 1},     {flat, 8, "ball", 60, 2},
    };
    for (const Case &each : cases)
        expect(told(cut(each.made, each.diameter, each.shape, each.angle)) == each.told,
               "a relief for " + each.made.dump() + " cut with " + std::to_string(each.diameter) + " " + each.shape + " " + std::to_string(each.angle));
    // Against the cutters themselves: one goes too deep exactly when it takes away something that the other would leave.
    const auto edge = [](const std::string &shape, double diameter, double angle, double r) {
        return shape == "ball" ? diameter / 2 - std::sqrt(std::max(0.0, diameter * diameter / 4 - r * r)) : shape == "v" ? r / std::tan(angle * std::acos(-1.0) / 360) : 0;
    };
    for (const json &made : {ball, flat})
        for (const char *shape : {"ball", "flat", "v"})
            for (const double diameter : {1.0, 3.0, 6.0, 8.0})
                for (const double angle : {20.0, 60.0, 90.0, 120.0, 150.0}) {
                    bool below = diameter > 6;
                    for (int k = 0; k <= 400; ++k) {
                        const double r = diameter / 2 * k / 400;
                        if (r <= 3) below = below || edge(shape, diameter, angle, r) < edge(made.at("shape").get<std::string>(), 6, 0, r) - 0.01;
                    }
                    expect((told(cut(made, diameter, shape, angle)) == 2) == below, std::string("the reach of a ") + shape + " " + std::to_string(diameter) + " " + std::to_string(angle));
                }
    const json deep = cut(ball, 8, "flat");
    expect(deep.at("cutter_warnings") == json::array({"This relief was worked out for a ball-nose cutter of 6 mm, and the job cuts it with a flat end mill of 8 mm. That would "
                                                      "cut too deep: make the relief again for the cutter you use, or change the cutter back."}),
           "the warning names both cutters");
    expect(std::find(deep.at("warnings").begin(), deep.at("warnings").end(), deep.at("cutter_warnings").at(0)) != deep.at("warnings").end(), "it is among the job's warnings");
    expect(cut(ball, 8, "flat").at("lines") == cut(json(), 8, "flat").at("lines"), "the program is the same");
    expect(told(cut(json(), 8, "flat")) == 0, "nothing is said of depths that name no cutter");
    for (const char *odd : {"5", "null", "[]", "{}", R"({"diameter": "6", "shape": "ball"})", R"({"diameter": 0, "shape": "ball"})", R"({"diameter": 6, "shape": "v"})"})
        expect(told(cut(json::parse(odd), 8, "flat")) == 0, std::string("no cutter to compare in ") + odd);
    json entry = project;
    entry["relief_cutter"] = ball;
    entry["tool_diameter"] = 8;
    json rotary = entry;
    // An ordered job, its stages and a job wrapped around a cylinder say it as well, once.
    json ordered = project;
    for (const char *key : {"paths", "path_depths"}) ordered.erase(key);
    json first = json{{"paths", project.at("paths")}, {"path_depths", project.at("path_depths")}, {"relief_cutter", ball}, {"tool_diameter", 8}, {"tool_id", 1}};
    ordered["operations"] = json::array({first, first});
    const json both = kerfkite::to_json(kerfkite::generate(ordered));
    expect(told(both) == 2 && both.at("cutter_warnings").size() == 1, "an ordered job says it once");
    json second = first;
    second["tool_diameter"] = 6;
    second["tool_id"] = 2;
    ordered["operations"] = json::array({first, second});
    const json stages = kerfkite::plan_tool_changes(ordered).at("stages");
    expect(told(stages.at(0)) == 2 && told(stages.at(1)) == 0, "each stage says it of its own cutter");
    rotary["protocol"] = "grblhal";
    const json wrapped = kerfkite::generate_rotary(rotary, json{{"postprocessor", "grblhal"}, {"diameter", 60}, {"wrap_axis", "Y"}});
    expect(told(wrapped) == 2, "a rotary job says it");
}

// The contact shared between the threads and a device gives the threads' bits, whatever the share, and a device
// that disagrees is caught and turned off. A stand-in takes the GPU's place, so this runs on any computer.
static void shared_contacts() {
    using kerfkite::detail::relief_test_device;
    kerfkite::ReliefContact job;
    job.rows = 60;
    job.cols = 47;
    job.width = 40;
    job.height = 31;
    job.depth = 3;
    job.diameter = 3.175;
    job.allowance = 0.05;
    job.nx = 200;
    job.ny = 151;
    job.maxima.resize(std::size_t(job.rows) * job.cols);
    std::uint64_t state = 7;
    for (double &value : job.maxima) {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        value = -job.depth * double(state >> 11) / 9007199254740992.0;
    }
    auto same = [](const std::vector<double> &a, const std::vector<double> &b) {
        return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(double)) == 0;
    };
    std::string ran;
    for (bool ball : {true, false}) {
        job.ball = ball;
        const std::string shape = ball ? "ball" : "flat";
        relief_test_device(true, 1, -1, 0);
        const std::vector<double> threads = kerfkite::relief_depths(job, ran);
        expect(ran.rfind("CPU, ", 0) == 0, shape + ": a share of nothing stays on the threads");
        for (double share : {0.001, 0.37, 0.5, 0.95, 1.0}) {
            relief_test_device(true, 1, -1, share);
            const std::vector<double> shared = kerfkite::relief_depths(job, ran);
            expect(same(shared, threads), shape + ": share " + std::to_string(share) + " gives the threads' bits");
            expect(ran.rfind(share == 1.0 ? "GPU, test device" : "GPU+CPU, ", 0) == 0,
                   shape + ": share " + std::to_string(share) + " ran on " + ran);
        }
        // Wrong at item 0, which the guard always checks: the threads redo the device's part.
        relief_test_device(true, 1, 0, 0.5);
        expect(same(kerfkite::relief_depths(job, ran), threads), shape + ": a wrong device leaves the threads' bits");
        expect(ran.rfind("CPU, ", 0) == 0, shape + ": a wrong device's part is redone on the threads");
        expect(same(kerfkite::relief_depths(job, ran), threads) && ran.rfind("CPU, ", 0) == 0,
               shape + ": a device that was wrong once is not used again");
    }
    // A calibration with the stand-in: every measured run equals the threads' answer.
    relief_test_device(true);
    const json report = kerfkite::relief_calibrate();
    expect(report.at("device") == json("test device") && !report.contains("device_status"),
           "a calibration with a sound device keeps it: " + report.dump());
    expect(kerfkite::relief_calibration() == report, "the last calibration is kept");
    const std::string plan = report.at("plan").get<std::string>();
    expect(plan == "threads" || plan == "gpu" || plan == "gpu+cpu", "a calibration chooses a plan");
    expect(report.at("threads_ms").get<double>() > 0 && report.at("checks").get<double>() >= 2e7,
           "a calibration measures the threads on a large enough job");
    // Wrong at an item the guard's sample may miss: the calibration's whole comparison turns the device off.
    relief_test_device(true, 1, 12345);
    const json caught = kerfkite::relief_calibrate();
    expect(caught.at("plan") == json("threads") && caught.contains("device_status") &&
               caught.at("device_status").get<std::string>().find("differed") != std::string::npos,
           "a calibration catches a device that differs: " + caught.dump());
    relief_test_device(false);
    expect(kerfkite::relief_calibration().is_null(), "restoring the GPU forgets the calibration");
}

// The parametric solid history: a plate less a bore, its parameters resolved in the order given, and the
// reference's messages.
static void solid_histories() {
    json model = json::parse(R"({"version": 1, "parameters": {"w": 20, "h": "w / 2"}, "features": [
        {"id": "plate", "kind": "box", "size": ["w", "h", 4]},
        {"id": "bore", "kind": "cylinder", "op": "cut", "radius": 2, "height": 6, "origin": ["w / 2", "h / 2", -1]}]})");
    json request = json::object();
    request["model"] = model;
    const json answer = kerfkite::solid_cad_call("solid-cad", request);
    expect(answer.at("bounds") == json::array({0.0, 0.0, 0.0, 20.0, 10.0, 4.0}), "a plate's bounds");
    const double volume = answer.at("volume").get<double>();
    expect(volume < 800 && volume > 800 - 3.15 * 4 * 4, "a plate less a bore of radius 2");
    expect(answer.at("parameters") == json::parse(R"({"h": 10.0, "w": 20.0})"), "the parameters' values");
    const auto refusal = [](const json &given) -> std::string {
        try {
            kerfkite::solid_cad_call("solid-cad", given);
        } catch (const kerfkite::ValueError &error) {
            return error.what();
        } catch (const kerfkite::NotPorted &) {
            return "declined";
        }
        return "";
    };
    json circular = request;
    circular["model"]["parameters"] = json::parse(R"({"a": "b", "b": "a"})");
    circular["order"] = json::array({"b", "a"});
    expect(refusal(circular) == "Circular parameter reference: b", "a circular reference names the parameter it began from");
    json divided = request;
    divided["model"]["features"][0]["size"][2] = "4 / (w - 20)";
    expect(refusal(divided) == "plate: Division by zero in dimension", "a division by zero names its feature");
    json power = request;
    power["model"]["features"][0]["size"][2] = "w ** 2";
    expect(refusal(power) == "plate: Use numbers, named parameters, parentheses and + \xe2\x88\x92 * / in dimensions",
           "an expression beyond the core's grammar is refused");
    power["model"]["features"][0]["size"][2] = "(w + 2";
    expect(refusal(power) == "plate: Invalid dimension expression", "and one that does not parse");
    power["model"]["features"][0]["size"][2] = "w ** 2";
    kerfkite::set_reference_rules(true);
    expect(refusal(power) == "declined", "and declined with the reference's rules in force");
    kerfkite::set_reference_rules(false);
    json scripted = request;
    scripted["model"]["features"][1] = json::parse(R"({"id": "pins", "kind": "script", "op": "cut", "scriptParameters": {"n": 2},
        "source": "for (i = [0:n-1]) translate([4 + i * 12, h / 2, -1]) cylinder(h=6, r=1, $fn=12);"})");
    const double pinned = kerfkite::solid_cad_call("solid-cad", scripted).at("volume").get<double>();
    expect(pinned < 800 && pinned > 800 - 2 * 3.15 * 4, "a scripted feature cuts two pins with the model's parameters");
    scripted["model"]["features"][1]["source"] = "square(2);";
    expect(refusal(scripted) == "pins: A solid feature needs a 3D script. Use linear_extrude() to give a drawing thickness.",
           "a scripted feature must be a solid");
    // A loft from a 20 mm square to a circle of 20 mm: its volume lies between the circular and square prisms'.
    json lofted = request;
    lofted["model"]["features"] = json::parse(R"([{"id": "funnel", "kind": "loft", "height": 10, "baseShape": "rectangle",
        "baseWidth": 20, "baseDepth": 20, "topShape": "circle", "topWidth": 20}])");
    const double funnel = kerfkite::solid_cad_call("solid-cad", lofted).at("volume").get<double>();
    expect(funnel > 3141 && funnel < 4000, "a loft from a square to a circle");
    // A sketched triangle with a filleted corner, extruded: its volume is the triangle's area less what the
    // fillet rounds off, times the height.
    json sketched = request;
    sketched["model"]["features"] = json::parse(R"([{"id": "wedge", "kind": "extrude", "height": 2,
        "points": [[0, 0], [10, 0], [0, 10]], "fillets": [1, 0, 0]}])");
    const double wedge = kerfkite::solid_cad_call("solid-cad", sketched).at("volume").get<double>();
    expect(wedge < 100 && wedge > 99, "a filleted triangle extruded");
    sketched["model"]["features"][0]["points"] = json::parse("[[0, 0], [10, 10], [10, 0], [0, 10]]");
    sketched["model"]["features"][0].erase("fillets");
    expect(refusal(sketched) == "wedge: Sketch must enclose an area without crossing itself", "a sketch that crosses itself is refused");
    // A quadrilateral constrained to a 12 × 7 rectangle from its first corner.
    json solving = json::object();
    solving["parameters"] = json::parse(R"({"w": 12, "h": 7})");
    solving["feature"] = json::parse(R"({"points": [[0, 0], [11, 1], [12, 8], [-1, 6]], "constraints": [
        {"kind": "fixed", "point": 0, "value": [0, 0]}, {"kind": "fixed", "point": 1, "value": ["w", 0]},
        {"kind": "distance", "points": [1, 2], "value": "h"}, {"kind": "perpendicular", "edges": [0, 1]},
        {"kind": "parallel", "edges": [0, 2]}, {"kind": "equal", "edges": [0, 2]}]})");
    const json solved = kerfkite::solid_cad_call("sketch-solve", solving);
    const json &corner = solved.at("points")[2];
    expect(solved.at("dof") == json(0) && std::fabs(corner[0].get<double>() - 12) < 1e-7 && std::fabs(corner[1].get<double>() - 7) < 1e-7,
           "a constrained sketch solved to a rectangle with no freedom left");
    solving["feature"]["constraints"].push_back(json::parse(R"({"kind": "distance", "points": [1, 2], "value": 5})"));
    std::string conflict;
    try {
        kerfkite::solid_cad_call("sketch-solve", solving);
    } catch (const kerfkite::ValueError &error) {
        conflict = error.what();
    }
    expect(conflict.rfind("Cannot satisfy sketch constraint", 0) == 0, "contradictory constraints are refused");
    // A shaft in the bore of a plate, seated against its shoulder by an additional mate: its centre stays on
    // the bore's axis and its foot at Z = 6.
    json seated = json::parse(R"({"mesh": false, "assembly": {"version": 1, "parts": [
        {"id": "Plate", "model": {"version": 1, "features": [{"id": "plate", "kind": "box", "size": [40, 30, 8]},
            {"id": "bore", "kind": "cylinder", "op": "cut", "height": 10, "radius": 5, "origin": [20, 15, -1]}]}},
        {"id": "Shaft", "model": {"version": 1, "features": [{"id": "shaft", "kind": "cylinder", "radius": 4, "height": 24}]}}],
        "mates": [{"child": "Shaft", "parent": "Plate", "kind": "concentric", "parentFrame": {"origin": [20, 15, 0]}, "offset": [0, 0, -4]}],
        "constraints": [{"kind": "planar", "parent": "Plate", "child": "Shaft", "parentFrame": {"origin": [0, 0, 8]},
            "childFrame": {"origin": [0, 0, 2]}}]}})");
    const json placed = kerfkite::solid_cad_call("assembly-solve", seated);
    const json &shaft = placed.at("parts").at("Shaft").at("matrix");
    expect(std::fabs(shaft[0][3].get<double>() - 20) < 1e-5 && std::fabs(shaft[1][3].get<double>() - 15) < 1e-5 &&
               std::fabs(shaft[2][3].get<double>() - 6) < 1e-5 && placed.at("interferences").empty(),
           "an assembly's additional mate seats a shaft in its bore");
    json section = request;
    section["z"] = 2;
    const json cut = kerfkite::solid_cad_call("solid-cad-section", section);
    expect(cut.at("z") == json(2.0) && cut.at("profiles").size() == 2, "a section through the plate has its outline and the bore");
}

// The CAD script engine: a module with children, loops, functions and $fn, as a drawing and as a solid; and the
// reader's and the geometry's messages, with the line and column.
static void cad_scripts() {
    const auto preview = [](const char *source) {
        json request = json::object();
        request["source"] = source;
        return kerfkite::solid_cad_call("cad-script", request);
    };
    const auto refusal = [&](const char *source) -> std::string {
        try {
            preview(source);
        } catch (const kerfkite::ValueError &error) {
            return error.what();
        }
        return "";
    };
    const json ring = preview("module ring(r=4, t=1) { difference() { circle(r=r, $fn=32); circle(r=r-t, $fn=32); } } ring(5);");
    const double area = ring.at("area").get<double>();
    expect(ring.at("dimension") == json(2) && ring.at("profiles").size() == 2, "a ring is a drawing of two outlines");
    expect(area > 3.14 * 9 * 0.95 && area < 3.15 * 9, "a ring's area");
    const json posts = preview("function twice(x) = 2 * x; $fn = 8;\n"
                               "module stack(h=2) { for (i = [0:$children-1]) translate([0, 0, i*h]) children(i); }\n"
                               "stack(h=twice(1)) { cube(2); cylinder(h=2, r=1); }");
    expect(posts.at("dimension") == json(3) && posts.at("bounds") == json::array({-1.0, -1.0, 0.0, 2.0, 2.0, 4.0}), "a stack of a cube and a cylinder");
    expect(refusal("cube(1);\n  sphere(-1);") == "Line 2, column 3: sphere: Radius cannot be negative", "a geometry error names its line");
    expect(refusal("cube(1); \xc3\xa9") == "Line 1, column 10: Unsupported character '\xc3\xa9'", "a printable character is shown");
    expect(refusal("cube(1); \x07") == "Line 1, column 10: Unsupported character '\\x07'", "a control character is escaped");
    expect(refusal("x = y; y = x; cube(x);") == "Line 1, column 12: Circular variable definition 'x'", "a circular variable");
    expect(refusal("cube(\xd9\xa3);").empty(), "an Arabic-Indic digit is a number");
}

// Standard base64 with padding, for requests that carry a file.
static std::string base64_text(const std::string &bytes) {
    static const char *alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string encoded;
    for (size_t i = 0; i < bytes.size(); i += 3) {
        const unsigned a = static_cast<unsigned char>(bytes[i]), b = i + 1 < bytes.size() ? static_cast<unsigned char>(bytes[i + 1]) : 0,
                       c = i + 2 < bytes.size() ? static_cast<unsigned char>(bytes[i + 2]) : 0;
        const unsigned group = (a << 16) | (b << 8) | c;
        encoded += alphabet[(group >> 18) & 63];
        encoded += alphabet[(group >> 12) & 63];
        encoded += i + 1 < bytes.size() ? alphabet[(group >> 6) & 63] : '=';
        encoded += i + 2 < bytes.size() ? alphabet[group & 63] : '=';
    }
    return encoded;
}

static void program_imports() {
    const auto read = [](const char *name, const std::string &text, const char *unit = "mm") {
        json request = json::object();
        request["name"] = name;
        request["text"] = text;
        request["unit"] = unit;
        return kerfkite::program_import_call("program-import", request);
    };
    const auto refusal = [&](const char *name, const std::string &text) -> std::string {
        try {
            read(name, text);
        } catch (const kerfkite::ValueError &error) {
            return error.what();
        } catch (const kerfkite::NotPorted &) {
            return "declined";
        }
        return "";
    };
    const json square = read("part.nc", "G21 G90\nG0 X0 Y0 Z5\nG1 Z-1 F300\nG1 X10\nG1 Y10\nG2 X0 Y10 R5\nM30\n");
    const json &cut = square.at("objects").at(0);
    expect(square.at("mode") == json("router") && cut.at("name") == json("Toolpath"), "posted G-code is a router drawing");
    expect(cut.at("paths").at(0).at(0) == json::array({0.0, 0.0}) && cut.at("depths").at(0).at(0) == json(-1.0), "a contour starts where the plunge ended");
    expect(square.at("presets").at(0).at("name") == json("Posted feed \xc2\xb7 300 mm/min"), "a posted feed is a preset, written as Python's {:g}");
    // Where a laser is off it draws nothing, though it moves at a feed; a program that never states a power is drawn whole.
    const json beam = read("part.nc", "G21 G90\nM4 S0\nG0 X0 Y0\nG1 X10 S500 F900\nG1 X20 S0\nG1 X30 S400\nM5\nG1 X40\nM4\nG1 X50\n");
    expect(beam.at("objects").size() == 3 && beam.at("objects").at(0).at("paths").at(0) == json::parse("[[0.0, 0.0], [10.0, 0.0]]") &&
               beam.at("objects").at(1).at("paths").at(0) == json::parse("[[20.0, 0.0], [30.0, 0.0]]") && beam.at("objects").at(2).at("paths").at(0) == json::parse("[[40.0, 0.0], [50.0, 0.0]]"),
           "feed moves at S0 and after M5 are travel");
    expect(read("part.nc", "G21 G90 M5\nG0 X0 Y0\nG1 X10 F900\nM3 S500\nG1 X20\n").at("objects").at(0).at("paths") == json::parse("[[[10.0, 0.0], [20.0, 0.0]]]") &&
               read("part.nc", "G21 G90 M5\nG0 X0 Y0\nG1 X10 F900\nG1 X20\n").at("objects").at(0).at("paths").at(0).size() == 3,
           "moves between a first M5 and M3 are travel, and a knife's program, which never starts anything, is drawn");
    expect(read("part.nc", "G21 G90\nM3 S0\nG0 X0 Y0\nG1 X10 F900\nG1 X20\n").at("objects").at(0).at("paths").at(0).size() == 3, "a program at S0 throughout keeps its cuts");
    expect(read("part.nc", "(T1; 3 mm)\nG21 G0 X0 Y0 ; to (the\nG1 X3 Y4 (a) F100 ; b\n").at("objects").at(0).at("paths").at(0) == json::parse("[[0.0, 0.0], [3.0, 4.0]]"),
           "a semicolon within a comment in parentheses");
    const json inch = read("part.nc", "G0 X0 Y0\nG1 X1 Y0 F12.3456789", "in");
    expect(inch.at("objects").at(0).at("paths").at(0).at(1) == json::array({25.4, 0.0}), "motion before a units command takes the chosen unit");
    expect(inch.at("presets").at(0).at("settings").at("feed") == json(313.58024), "a feed is rounded to five places");
    const json pens = read("cutter.plt", "IN;SP1;VS2.5;PU0,0;PD400,0,400,400;SP2;PU800,800;CI40;");
    expect(pens.at("mode") == json("knife") && pens.at("layers").size() == 2, "each HP-GL pen is a layer");
    expect(pens.at("warnings").at(0) == json("Pen 1 velocity (cm/s): 2.5"), "pen speeds are reported");
    const json machine = read("machine.ini", "[TRAJ]\nLINEAR_UNITS = inch\n[AXIS_X]\nMIN_LIMIT = 0\nMAX_LIMIT = 10\n[AXIS_Y]\nMIN_LIMIT = -1\nMAX_LIMIT = 1E1\n");
    expect(machine.at("devices").at(0).at("width") == json(254.0) && machine.at("devices").at(0).at("height") == json(279.4), "an INI's travel is the workspace");
    expect(refusal("part.nc", "G21\nG0 X0 Y0\nG2 X10 Y0 I3 J0") == "G-code line 3: inconsistent arc endpoints and centre", "an arc off its circle");
    expect(refusal("part.nc", "M30\nG1 X1") == "G-code line 2: instructions after program end", "nothing after the end");
    expect(refusal("part.plt", "IN;LB text;") == "Invalid plotter values at instruction 2", "label text is not a value");
    expect(refusal("part.plt", "IN;EA4,4;") == "Unsupported HP-GL instruction 2: EA. Export plain, unscaled pen paths.", "filled shapes are refused");
    expect(refusal("part.svg", "G1") == "Choose an ASCII DXF, G-code or HP-GL drawing", "an unknown suffix");
    // Text that is not ASCII is read as Python's str methods and re read it.
    const json script = read("part.nc", "G21\nG0 X0 Y0 (\xc3\x98 6 mm)\nG1 X\xd9\xa3 Y\xd9\xa4 F100");
    expect(script.at("objects").at(0).at("paths").at(0) == json::parse("[[0.0, 0.0], [3.0, 4.0]]"),
           "a comment that is not ASCII is left out, and Arabic-Indic digits are numbers, as \\d and float() read them");
    expect(refusal("part.nc", "G21 (\xc3\xa9)").compare(0, 40, "File contains no supported drawing paths") == 0,
           "a program of a comment that is not ASCII has no paths");
    expect(refusal("part.nc", "G21\xe2\x80\xa8G0 X0 Y0\r\xe2\x80\xa8G1 X3 Y4 F100\nG1 X1 Q1") == "G-code line 5: unsupported or duplicate Q word",
           "U+2028 ends a line, and after a carriage return it ends another");
    expect(refusal("cutter.plt", "IN;SP1;PD400,0;\xc3\x84" "B1;") == "Unsupported HP-GL instruction 4: \xc3\x84" "B. Export plain, unscaled pen paths.",
           "an HP-GL instruction is named in its own letters");
    expect(refusal("cutter.plt", "IN;\xc3\x9fX;") == "Invalid plotter values at instruction 2", "str.upper() makes \xc3\x9f two letters");
    expect(refusal("machine.ini", "#\xc4\xb0NCLUDE other.ini\n[TRAJ]\nLINEAR_UNITS=mm") ==
               "Supply a self-contained LinuxCNC INI with resolved axis limits",
           "re.I matches U+0130 in INCLUDE as it matches i");
    const json german = read("machine.ini", "[TRAJ]\nLINEAR_UNITS = mm # f\xc3\xbcr\n[ax\xc4\xb1s_x]\nMIN_LIMIT = -\xd9\xa1\nMAX_LIMIT = 300\n"
                                              "[AXIS_Y]\nMIN_LIMIT = 0\nMAX_LIMIT = 200");
    expect(german.at("devices").at(0).at("width") == json(301.0), "a dotless i upper-cases to I, and Arabic-Indic digits are a limit");
    // A DXF drawing, by the core's own reader.
    std::string dxf;
    for (const char *pair : {"0", "SECTION", "2", "HEADER", "9", "$INSUNITS", "70", "4", "0", "ENDSEC", "0", "SECTION", "2", "TABLES", "0",
                             "TABLE", "2", "LAYER", "0", "LAYER", "2", "Cut", "62", "1", "70", "0", "0", "ENDTAB", "0", "ENDSEC", "0", "SECTION",
                             "2", "BLOCKS", "0", "BLOCK", "2", "Hole", "10", "0", "20", "0", "0", "CIRCLE", "8", "0", "10", "0", "20", "0", "40",
                             "2", "0", "ENDBLK", "0", "ENDSEC", "0", "SECTION", "2", "ENTITIES", "0", "LINE", "8", "Cut", "10", "0", "20", "0",
                             "11", "10", "21", "0", "0", "LWPOLYLINE", "8", "Cut", "90", "2", "70", "0", "10", "0", "20", "0", "42", "1", "10",
                             "10", "20", "0", "0", "INSERT", "8", "Cut", "2", "Hole", "10", "50", "20", "50", "0", "TEXT", "8", "0", "1", "Hi",
                             "0", "ENDSEC", "0", "EOF"})
        dxf += std::string(pair) + "\n";
    const json plate = read("plate.dxf", dxf);
    const json &objects = plate.at("objects");
    expect(objects.size() == 3 && objects.at(0).at("name") == json("Cut \xc2\xb7 Line") && objects.at(2).at("name") == json("Cut \xc2\xb7 Circle"),
           "a DXF's lines, polylines and block circles are read, the circle on the reference's layer");
    double lowest = 0;
    for (const json &p : objects.at(1).at("paths").at(0)) lowest = std::min(lowest, p.at(1).get<double>());
    expect(std::fabs(lowest + 5) < 0.03, "a bulge of 1 is a half circle, counter-clockwise");
    const json &circle = objects.at(2).at("paths").at(0);
    expect(circle.at(0) == json::array({52.0, 50.0}) && circle.at(0) == circle.at(circle.size() - 1) && circle.at(1).at(1).get<double>() < 50,
           "a circle starts at angle 0, turns clockwise and closes");
    expect(plate.at("layers").at(0).at("color") == json("#ff0000") && plate.at("warnings").at(0) == json("Skipped DXF entities: TEXT (1)"),
           "a DXF layer's colour and the entities skipped");
    expect(refusal("plate.dxf", "hello") == "Cannot read this ASCII DXF drawing", "text that is not a DXF");

    // A PDF page, written by hand: a stroke, a closed fill with a hole, and text that is skipped.
    const std::string content = "0 0 m 72 0 l S 10 10 50 50 re 20 20 10 10 re f* BT (Hi) Tj ET";
    std::string pdf = "%PDF-1.4\n";
    std::vector<size_t> offsets;
    const auto object = [&](const std::string &body) {
        offsets.push_back(pdf.size());
        pdf += std::to_string(offsets.size()) + " 0 obj\n" + body + "\nendobj\n";
    };
    object("<< /Type /Catalog /Pages 2 0 R >>");
    object("<< /Type /Pages /Count 1 /Kids [3 0 R] >>");
    object("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 144 144] /Contents 4 0 R >>");
    object("<< /Length " + std::to_string(content.size()) + " >>\nstream\n" + content + "\nendstream");
    const size_t xref = pdf.size();
    pdf += "xref\n0 5\n0000000000 65535 f \n";
    for (const size_t offset : offsets) {
        char line[32];
        std::snprintf(line, sizeof line, "%010zu 00000 n \n", offset);
        pdf += line;
    }
    pdf += "trailer\n<< /Size 5 /Root 1 0 R >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";
    json pdf_request = json::object();
    pdf_request["content"] = base64_text(pdf);
    const json page = kerfkite::program_import_call("pdf-import", pdf_request);
    const json &pdf_objects = page.at("objects");
    expect(pdf_objects.size() == 2 && pdf_objects.at(1).at("paths").size() == 2, "a stroke, and a fill with its hole as one object");
    expect(std::fabs(pdf_objects.at(0).at("paths").at(0).at(1).at(0).get<double>() - 25.4) < 1e-12, "72 points are 25.4 mm");
    expect(page.at("pageCount") == json(1) && page.at("warnings").at(1) == json("1 \xc3\x97 text objects omitted; convert text to paths in the source."),
           "the page count and the text skipped");
}

// A DXF of these entities ("0|LINE|8|Cut|10|0|..."), after sections of its own if any; as it ends without its last marks
// when `whole` is false.
static std::string dxf_of(const std::string &entities, const std::string &sections = std::string(), bool whole = true) {
    std::string text = "0|SECTION|2|HEADER|9|$INSUNITS|70|4|0|ENDSEC|" + sections + "0|SECTION|2|ENTITIES|" + entities + (whole ? "0|ENDSEC|0|EOF|" : "");
    std::replace(text.begin(), text.end(), '|', '\n');
    return text;
}
static json dxf_read(const std::string &text) {
    return kerfkite::program_import_call("program-import", json{{"name", "a.dxf"}, {"text", text}});
}

static void dxf_details() {
    // A whole turn is one however its angles were rounded.
    for (const char *end : {"6.283185307179586", "6.28318530717959", "6.2831853072", "6.283185", "6.28319"}) {
        const json path = dxf_read(dxf_of("0|ELLIPSE|8|Cut|10|0|20|0|11|20|21|0|40|0.5|41|0|42|" + std::string(end) + "|")).at("objects").at(0).at("paths").at(0);
        expect(path.size() > 40 && path.at(0) == path.at(path.size() - 1), std::string("a whole DXF ellipse to ") + end + " is a closed curve");
    }
    for (const char *ends : {"50|0|51|360.0000000001|", "50|45.0000000001|51|405|", "50|0|51|359.9999|"}) {
        const json path = dxf_read(dxf_of("0|ARC|8|Cut|10|0|20|0|40|10|" + std::string(ends))).at("objects").at(0).at("paths").at(0);
        expect(path.size() > 40 && path.at(0) == path.at(path.size() - 1), std::string("a whole DXF arc is a closed curve: ") + ends);
    }
    const json most = dxf_read(dxf_of("0|ARC|8|Cut|10|0|20|0|40|10|50|0|51|359|")).at("objects").at(0).at("paths").at(0);
    expect(most.at(0) != most.at(most.size() - 1) && most.at(1).at(1).get<double>() > 0, "a DXF arc one degree short of a turn stays open and counter-clockwise");
    // What the drawing hides stays out, also in a block.
    const std::string blocks = "0|SECTION|2|BLOCKS|0|BLOCK|2|Door|10|0|20|0|0|LINE|8|0|60|1|10|0|20|0|11|9|21|0|0|LINE|8|0|10|0|20|0|11|5|21|0|0|ENDBLK|0|ENDSEC|";
    const json shown = dxf_read(dxf_of("0|INSERT|8|Cut|2|Door|10|1|20|1|0|CIRCLE|8|Cut|60|1|10|0|20|0|40|2|", blocks));
    expect(shown.at("objects").size() == 1 && shown.at("objects").at(0).at("paths").at(0) == json::parse("[[1.0, 1.0], [6.0, 1.0]]") &&
               shown.at("warnings").at(0) == json("Skipped DXF entities: invisible CIRCLE (1), invisible LINE (1)"),
           "entities a DXF marks invisible are not imported, and are counted");
    // A block on a frozen layer is hidden whole, whatever layers its parts are on; one on a layer switched off is not.
    const std::string tables = "0|SECTION|2|TABLES|0|TABLE|2|LAYER|0|LAYER|2|Old|62|1|70|1|0|LAYER|2|Off|62|-1|70|0|0|LAYER|2|Cut|62|3|70|0|0|ENDTAB|0|ENDSEC|";
    const std::string part = "0|SECTION|2|BLOCKS|0|BLOCK|2|Part|10|0|20|0|0|LINE|8|Cut|10|0|20|0|11|5|21|0|0|ENDBLK|0|ENDSEC|";
    const json frozen = dxf_read(dxf_of("0|INSERT|8|old|2|Part|10|1|20|1|0|INSERT|8|Off|2|Part|10|1|20|9|", tables + part));
    expect(frozen.at("objects").at(0).at("sourceLayer") == json("old") && frozen.at("layers").at(0).at("visible") == json(false) &&
               frozen.at("objects").at(1).at("sourceLayer") == json("Cut") && frozen.at("layers").at(1).at("visible") == json(true),
           "what a DXF block on a frozen layer holds is hidden with it");
    // A polyline fitted to a spline keeps the frame it was fitted to beside the curve.
    std::string fitted = "0|POLYLINE|8|Cut|66|1|70|4|75|6|10|0|20|0|";
    for (const char *vertex : {"0|20|0|70|16", "5|20|10|70|16", "10|20|0|70|16", "0|20|0|70|8", "5|20|5|70|8", "10|20|0|70|8"}) fitted += "0|VERTEX|8|Cut|10|" + std::string(vertex) + "|";
    expect(dxf_read(dxf_of(fitted + "0|SEQEND|")).at("objects").at(0).at("paths") == json::parse("[[[0.0, 0.0], [5.0, 5.0], [10.0, 0.0]]]"),
           "the control frame of a DXF polyline fitted to a spline is not drawn");
    const std::string line = "0|LINE|8|Cut|10|0|20|0|11|5|21|0|";
    expect(dxf_read(dxf_of(line + "0|ARC|8|Cut|10|0|20|0|40|10|50|0|51|0|")).at("warnings").at(0) == json("Skipped DXF entities: ARC that ends where it starts (1)"),
           "a DXF arc from an angle to itself is counted, not dropped in silence");
    expect(dxf_read(dxf_of(line)).at("warnings").size() == 1 && dxf_read(dxf_of(line, "", false)).at("warnings").at(0).get<std::string>().find("may be missing") != std::string::npos,
           "a DXF that was cut short says that part of it may be missing");
}

// A one-page PDF written by hand, with what a file that departs from the usual form may hold, for the core's own
// rules (own_rule): a wrong stream length, cross-reference entries of a looser form, no %%EOF, a page without
// /Type, resources that are not there, a filter's data without its end marker, an unusual security handler.
struct PdfShape {
    std::string content = "0 0 m 72 0 l S";
    std::string filter;        // the content stream's /Filter entry, its data given as content
    long long length_shift = 0;  // added to the content stream's /Length
    bool loose_xref = false;     // entries ending in a single line feed
    bool no_eof = false;         // more after the %%EOF line
    std::string page = "/Type /Page /Parent 2 0 R /MediaBox [0 0 144 144] /Contents 4 0 R";
    std::string trailer_extra;
};

static std::string pdf_of(const PdfShape &shape) {
    std::string pdf = "%PDF-1.4\n";
    std::vector<size_t> offsets;
    const auto object = [&](const std::string &body) {
        offsets.push_back(pdf.size());
        pdf += std::to_string(offsets.size()) + " 0 obj\n" + body + "\nendobj\n";
    };
    object("<< /Type /Catalog /Pages 2 0 R >>");
    object("<< /Type /Pages /Count 1 /Kids [3 0 R] >>");
    object("<< " + shape.page + " >>");
    object("<< /Length " + std::to_string(static_cast<long long>(shape.content.size()) + shape.length_shift) + shape.filter + " >>\nstream\n" +
           shape.content + "\nendstream");
    const size_t xref = pdf.size();
    pdf += shape.loose_xref ? "xref\n0 5\n0000000000 65535 f\n" : "xref\n0 5\n0000000000 65535 f \n";
    for (const size_t offset : offsets) {
        char line[40];
        std::snprintf(line, sizeof line, shape.loose_xref ? "%zu 0 n\n" : "%010zu 00000 n \n", offset);
        pdf += line;
    }
    pdf += "trailer\n<< /Size 5 /Root 1 0 R" + shape.trailer_extra + " >>\nstartxref\n" + std::to_string(xref) + "\n";
    pdf += shape.no_eof ? "%%EOF\nappended by a mail program\n" : "%%EOF\n";
    return pdf;
}

static void pdf_own_rules() {
    const auto read = [](const PdfShape &shape) -> std::string {
        json request = json::object();
        request["content"] = base64_text(pdf_of(shape));
        try {
            const json page = kerfkite::program_import_call("pdf-import", request);
            std::string out = std::to_string(page.at("objects").size()) + " objects";
            for (const json &warning : page.at("warnings")) out += "; " + warning.get<std::string>();
            return out;
        } catch (const kerfkite::ValueError &error) {
            return std::string("refused: ") + error.what();
        } catch (const kerfkite::NotPorted &error) {
            return std::string("declined: ") + error.what();
        }
    };
    const auto reads = [&](const PdfShape &shape) { return read(shape).compare(0, 9, "1 objects") == 0; };
    PdfShape plain;
    expect(reads(plain), "a plain page is read");
    PdfShape longer = plain, shorter = plain;
    longer.length_shift = 5;
    shorter.length_shift = -3;
    expect(reads(longer) && reads(shorter), "a stream whose length is wrong ends at its endstream");
    PdfShape loose = plain;
    loose.loose_xref = true;
    expect(reads(loose), "cross-reference entries of a looser form are read");
    PdfShape unended = plain;
    unended.no_eof = true;
    expect(reads(unended), "with more after %%EOF, the last startxref is found");
    PdfShape untyped = plain;
    untyped.page = "/Parent 2 0 R /MediaBox [0 0 144 144] /Contents 4 0 R /Resources 9 0 R";
    expect(reads(untyped), "a page without /Type, whose resources are not there (the null object)");
    PdfShape run = plain;
    run.content = "0 0 m 72 0l S";
    expect(reads(run), "a number run into an operator ends where its characters do");
    PdfShape encoded = plain;
    encoded.filter = " /Filter /ASCII85Decode";
    encoded.content = "0H`%lD'1bm+>=pS+B&";  // "0 0 m 72 0 l S" without the ~> end marker
    expect(reads(encoded), "ASCII85 data without its end marker");
    PdfShape image = plain;
    image.content = "0 0 m 72 0 l S BI /W 2 /H 2 /CS /G /BPC 8 ID \x01\x45\x49\x02 EI q Q";
    const std::string skipped = read(image);
    expect(skipped.compare(0, 9, "1 objects") == 0 && skipped.find("1 \xc3\x97 image or shading omitted") != std::string::npos,
           "an inline image is skipped to its EI and counted");
    PdfShape escaped = plain;
    escaped.content = "0 0 m 72 0 l S BT (a\\qb) Tj ET";
    expect(reads(escaped), "an unusual escape in a string drops its backslash");
    PdfShape locked = plain;
    locked.trailer_extra = " /Encrypt << /Filter /Other /V 5 >>";
    expect(read(locked) == "refused: Export an unencrypted PDF for vector review", "an encrypted PDF of any kind is refused");
    // Files made to exhaust the reader are refused: they took the memory, or the stack and with it the program.
    const auto refused = [](const std::string &pdf) {
        try {
            kerfkite::program_import_call("pdf-import", json{{"content", base64_text(pdf)}});
        } catch (const kerfkite::ValueError &error) {
            return std::string(error.what()).find("Cannot read this PDF page") == 0;
        }
        return false;
    };
    expect(refused("%PDF-1.5\n1 0 obj\n<</Type/XRef/Size 9000000000000000000/W[0 0 0]/Root 1 0 R/Length 0>>stream\n\nendstream\nendobj\nstartxref\n9\n%%EOF\n"),
           "a PDF cross-reference whose rows are empty");
    std::string loop = "%PDF-1.5\n";
    const std::string table = "xref\n0 1\n0000000000 65535 f \ntrailer\n<</Root 1 0 R/XRefStm ";
    loop += table + std::to_string(9 + table.size() + 4 + 1) + ">>\n" + table + " 9>>\nstartxref\n9\n%%EOF\n";
    expect(loop.compare(9 + table.size() + 4 + 1, 4, "xref") == 0 && refused(loop), "two PDF cross-reference tables that name each other as hidden");
    std::string chain = "%PDF-1.4\n1 0 obj\n<</Type/Catalog/Pages 2 0 R>>\nendobj\n", places = "0000000009 00000 n \n";
    for (int i = 2; i < 30000; ++i) {
        char place[24];
        std::snprintf(place, sizeof place, "%010zu 00000 n \n", chain.size());
        places += place;
        chain += std::to_string(i) + " 0 obj\n<</Length " + std::to_string(i + 1) + " 0 R>>stream\nx\nendstream\nendobj\n";
    }
    const std::string chained = std::to_string(chain.size());
    expect(refused(chain + "xref\n0 30000\n0000000000 65535 f \n" + places + "trailer\n<</Size 30000/Root 1 0 R>>\nstartxref\n" + chained + "\n%%EOF\n"),
           "PDF streams whose lengths wait for one another");
    kerfkite::set_reference_rules(true);
    const std::string declined = read(longer);
    kerfkite::set_reference_rules(false);
    expect(declined == "declined: a PDF stream whose length pypdf would correct", "with the reference's rules in force such a file is declined");
}

// A LightBurn bundle written by hand: stored members, by default a device file and a text file the reader leaves
// out, with what an unusual archive may hold: ZIP64 fields and end records, an Info-ZIP Unicode path, a newer
// version, flags, entries that share a header and a directory offset that puts a header before the data.
struct BundleEntry {
    std::string name, data;
    unsigned offset_of = ~0u;  // the header of an earlier entry, for entries that share one
};
struct BundleShape {
    std::vector<BundleEntry> entries = {{"dev/one.lbdev", "{\"a\":1}"}, {"notes.txt", "x"}};
    bool zip64_fields = false, zip64_end = false;
    std::string unicode;        // the first member's Info-ZIP Unicode path
    bool unicode_crc_wrong = false;
    unsigned version = 20, flags = 0;
    uint32_t directory_shift = 0;  // added to the end record's directory offset
};

static uint32_t crc32_of(const std::string &bytes) {
    uint32_t c = 0xffffffffu;
    for (const unsigned char b : bytes) {
        c ^= b;
        for (int k = 0; k < 8; ++k) c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
    }
    return ~c;
}

static std::string bundle_of(const BundleShape &shape) {
    const auto u16 = [](std::string &s, unsigned v) {
        s += static_cast<char>(v & 255);
        s += static_cast<char>((v >> 8) & 255);
    };
    const auto u32 = [&](std::string &s, uint32_t v) {
        u16(s, v & 0xffff);
        u16(s, v >> 16);
    };
    const auto u64 = [&](std::string &s, uint64_t v) {
        u32(s, static_cast<uint32_t>(v));
        u32(s, static_cast<uint32_t>(v >> 32));
    };
    std::string zip, directory;
    std::vector<size_t> offsets;
    for (size_t i = 0; i < shape.entries.size(); ++i) {
        const BundleEntry &e = shape.entries[i];
        const uint32_t crc = crc32_of(e.data), size = static_cast<uint32_t>(e.data.size());
        size_t offset = zip.size();
        if (e.offset_of != ~0u) {
            offset = offsets[e.offset_of];
        } else {
            zip += "PK\x03\x04";
            u16(zip, 20), u16(zip, i == 0 ? shape.flags : 0), u16(zip, 0), u16(zip, 0), u16(zip, 0x21);
            u32(zip, crc), u32(zip, size), u32(zip, size);
            u16(zip, static_cast<unsigned>(e.name.size())), u16(zip, 0);
            zip += e.name + e.data;
        }
        offsets.push_back(offset);
        std::string extra;
        if (shape.zip64_fields) {
            u16(extra, 1), u16(extra, 24), u64(extra, size), u64(extra, size), u64(extra, offset);
        }
        if (i == 0 && !shape.unicode.empty()) {
            u16(extra, 0x7075), u16(extra, static_cast<unsigned>(5 + shape.unicode.size()));
            extra += '\x01';
            u32(extra, crc32_of(e.name) ^ (shape.unicode_crc_wrong ? 1u : 0u));
            extra += shape.unicode;
        }
        directory += "PK\x01\x02";
        u16(directory, 0x0314), u16(directory, i == 0 ? shape.version : 20), u16(directory, i == 0 ? shape.flags : 0), u16(directory, 0),
            u16(directory, 0), u16(directory, 0x21);
        u32(directory, crc), u32(directory, shape.zip64_fields ? 0xffffffffu : size), u32(directory, shape.zip64_fields ? 0xffffffffu : size);
        u16(directory, static_cast<unsigned>(e.name.size())), u16(directory, static_cast<unsigned>(extra.size())), u16(directory, 0),
            u16(directory, 0), u16(directory, 0);
        u32(directory, 0100644u << 16), u32(directory, shape.zip64_fields ? 0xffffffffu : static_cast<uint32_t>(offset));
        directory += e.name + extra;
    }
    const size_t start = zip.size();
    zip += directory;
    const uint32_t count = static_cast<uint32_t>(shape.entries.size());
    if (shape.zip64_end) {
        const size_t record = zip.size();
        zip += "PK\x06\x06";
        u64(zip, 44), u16(zip, 45), u16(zip, 45), u32(zip, 0), u32(zip, 0), u64(zip, count), u64(zip, count);
        u64(zip, directory.size()), u64(zip, start + shape.directory_shift);
        zip += "PK\x06\x07";
        u32(zip, 0), u64(zip, record), u32(zip, 1);
    }
    zip += "PK\x05\x06";
    u16(zip, 0), u16(zip, 0), u16(zip, shape.zip64_end ? 0xffff : count), u16(zip, shape.zip64_end ? 0xffff : count);
    u32(zip, shape.zip64_end ? 0xffffffffu : static_cast<uint32_t>(directory.size()));
    u32(zip, shape.zip64_end ? 0xffffffffu : static_cast<uint32_t>(start + shape.directory_shift)), u16(zip, 0);
    return zip;
}

static void bundle_imports() {
    BundleShape shape;
    std::string zip = bundle_of(shape);
    json request = json::object();
    request["content"] = base64_text(zip);
    const auto refusal = [&]() -> std::string {
        try {
            kerfkite::program_import_call("bundle-import", request);
        } catch (const kerfkite::ValueError &error) {
            return error.what();
        }
        return "";
    };
    const auto names = [&]() {
        request.erase("index");
        std::string out;
        const json listed = kerfkite::program_import_call("bundle-import", request);
        for (const json &file : listed.at("files")) out += file.at("name").get<std::string>() + ";";
        return out;
    };
    const auto text = [&](int index) {
        request["index"] = index;
        return kerfkite::program_import_call("bundle-import", request).at("text").get<std::string>();
    };
    const json listing = kerfkite::program_import_call("bundle-import", request);
    expect(listing.at("files").size() == 1 && listing.at("files").at(0).at("name") == json("one.lbdev") &&
               listing.at("skipped") == json(1),
           "a bundle lists its LightBurn member by name and counts the other");
    request["index"] = 0;
    expect(kerfkite::program_import_call("bundle-import", request).at("text") == json("{\"a\":1}"), "a stored member's text");
    request["index"] = 1;
    expect(refusal() == "Select a supported member of this bundle", "a member without a LightBurn suffix is not read");
    zip[30 + 13] ^= 1;  // the first member's data, which its CRC-32 no longer matches
    request["content"] = base64_text(zip);
    request["index"] = 0;
    expect(refusal() == "Cannot read the bundle or selected text member", "a member whose CRC-32 does not match");

    // ZIP64: the directory's sizes and offsets in extra fields, and its place in a ZIP64 end record.
    const auto with = [&](const BundleShape &changed) { request["content"] = base64_text(bundle_of(changed)); };
    BundleShape zip64;
    zip64.zip64_fields = zip64.zip64_end = true;
    with(zip64);
    expect(names() == "one.lbdev;" && text(0) == "{\"a\":1}", "an archive written with ZIP64 records and fields");
    zip64.directory_shift = 1;
    with(zip64);
    request.erase("index");
    expect(refusal() == "Cannot read the bundle or selected text member", "a ZIP64 record that does not lead to its directory");

    // The Info-ZIP Unicode path names the member when its CRC-32 is the stored name's.
    BundleShape unicode;
    unicode.unicode = "dev/\xc3\xbcn\xc3\xaf.lbdev";
    with(unicode);
    expect(names() == "\xc3\xbcn\xc3\xaf.lbdev;" && text(0) == "{\"a\":1}", "an Info-ZIP Unicode path names the member");
    unicode.unicode_crc_wrong = true;
    with(unicode);
    expect(names() == "one.lbdev;", "a Unicode path for another name is left aside");
    unicode.unicode_crc_wrong = false;
    unicode.unicode = "dev/\xff.lbdev";
    with(unicode);
    request.erase("index");
    expect(refusal() == "Cannot read the bundle or selected text member", "a Unicode path that is not UTF-8");

    // What zipfile cannot open: a newer entry, patched data, a header before the data.
    BundleShape newer;
    newer.version = 64;
    with(newer);
    request.erase("index");
    expect(refusal() == "Cannot read the bundle or selected text member", "an entry that needs ZIP 6.4");
    BundleShape patched;
    patched.flags = 0x20;
    with(patched);
    expect(names() == "one.lbdev;", "a member with patched data is listed");
    request["index"] = 0;
    expect(refusal() == "Cannot read the bundle or selected text member", "and not read");
    BundleShape shifted;
    shifted.directory_shift = 100;
    with(shifted);
    expect(names() == "one.lbdev;", "a directory offset past the directory puts the headers before the data");
    request["index"] = 0;
    expect(refusal() == "Cannot read the bundle or selected text member", "where they cannot be read");

    // Two entries at one header both read it.
    BundleShape shared;
    shared.entries = {{"dev/one.lbdev", "{\"a\":1}"}, {"dev/one.lbdev", "{\"a\":1}", 0}};
    with(shared);
    expect(names() == "one.lbdev;one.lbdev;" && text(0) == "{\"a\":1}" && text(1) == "{\"a\":1}", "entries that share a header");
}

// A bilinear patch on the reference's 25 by 25 grid, and an outline with a hole cut from it.
static void surfaces() {
    const json patch = json::parse(R"({"poles": [[[0, 0, 0], [0, 12, 3]], [[20, 0, 4], [20, 12, 0]]]})");
    json request = json::object();
    request["surface"] = patch;
    const json mesh = kerfkite::solid_cad_call("solid-cad-surface", request);
    expect(mesh.at("triangles").size() == 1152 && mesh.at("vertices").at(12 * 25 + 12) == json::array({10.0, 6.0, 1.75}),
           "a bilinear patch's grid and its midpoint");
    json cut = patch;
    cut["boundary"] = json::parse("[[[0.1, 0.1], [0.9, 0.1], [0.9, 0.9], [0.1, 0.9]], [[0.4, 0.4], [0.4, 0.6], [0.6, 0.6], [0.6, 0.4]]]");
    request["surface"] = cut;
    const json trimmed = kerfkite::solid_cad_call("solid-cad-surface", request);
    const double whole = mesh.at("area").get<double>(), kept = trimmed.at("area").get<double>();
    expect(kept > 0.55 * whole && kept < 0.62 * whole, "an outline with a hole keeps 0.64 - 0.04 of the parameters");
}

int main() {
    // Ties round to even on the exact binary value, as Python's formatting does.
    expect(fixed(0.125, 2) == "0.12", "0.125 to two places");
    expect(fixed(0.375, 2) == "0.38", "0.375 to two places");
    expect(fixed(2.5, 0) == "2", "2.5 to no places");
    expect(fixed(-0.0004, 3) == "-0.000", "a small negative keeps its sign");
    expect(fixed(1234.56789, 3) == "1234.568", "1234.56789 to three places");
    expect(fixed(0.1 + 0.2, 9) == "0.300000000", "0.1 + 0.2 to nine places");
    double r = 0;
    expect(text::rounded(2.675, 2, r) && r == 2.67, "round(2.675, 2)");
    expect(text::rounded(24.083920997, 5, r) && r == 24.08392 && text::rounded(-0.000001, 5, r) && r == 0 && std::signbit(r),
           "round to five places, a small negative to -0.0 as Python gives it");
    std::string untouched = "x";
    expect(!text::fixed(untouched, 1.0, 10) && !text::fixed(untouched, 1.0, -1) && untouched == "x" && !text::rounded(1.0, 10, r) &&
               !text::rounded(1.0, -1, r) && !text::rounded(1e10, 9, r),
           "places outside the supported range, and values beyond 2^53 units, are refused");
    expect(text::repr(680.0) == "680.0" && text::repr(0.1) == "0.1" && text::repr(1e16) == "1e+16" &&
               text::repr(0.00001) == "1e-05" && text::repr(-2.5) == "-2.5" && text::repr(123456789.125) == "123456789.125",
           "repr");

    const char *project = R"({"mode":"router","protocol":"grbl","width":100,"height":50,"feed":600,"power":12000,
        "depth":1,"step":0.5,"paths":[[[10,10],[20.5,10],[20.5,30]]]})";
    const Job job = generate(json::parse(project));
    std::string program;
    for (const std::string &line : job.lines) program += line + "\n";
    const std::string expected =
        "G21\nG90\nG17\nG94\nG54\nM5\nG0 Z5.000\nM3 S12000\nG4 P2\n"
        "G0 Z5.000\nG0 X10.000 Y10.000\nG1 Z-0.500 F100.0\nG1 X20.500 Y10.000 F600.0\nG1 X20.500 Y30.000 F600.0\nG0 Z5.000\n"
        "G0 Z5.000\nG0 X10.000 Y10.000\nG1 Z-1.000 F100.0\nG1 X20.500 Y10.000 F600.0\nG1 X20.500 Y30.000 F600.0\nG0 Z5.000\n"
        "M5\n";
    expect(program == expected, "a two-level router program");
    expect(job.cut_length == 61.0 && job.segments.size() == 4 && job.warnings.size() == 3, "its summary");
    expect(to_json(job).at("prepared_paths").dump() == "[[[10.0,10.0],[20.5,10.0],[20.5,30.0]]]" &&
               to_json(job).at("prepared_depths").is_null(),
           "the paths it cut");
    expect(job.bounds[0] == 10 && job.bounds[1] == 10 && job.bounds[2] == 20.5 && job.bounds[3] == 30, "its bounds");

    expect(message<ValueError>(R"({"mode":"plasma"})") == "Choose router, laser or knife", "an unknown head");
    expect(message<ValueError>(R"({"mode":"router","width":100,"height":50,"feed":600,"power":1,
        "paths":[[[0,0],[101,0]]]})") == "X must be between 0 and 100.0", "a point outside the work area");
    // float() reads digits of any script: fullwidth 600 is 600.
    const char *fullwidth = "{\"mode\":\"router\",\"width\":100,\"height\":50,\"feed\":\"\xef\xbc\x96\xef\xbc\x90\xef\xbc\x90\",\"power\":1,"
                            "\"paths\":[[[10,10],[30,10]]]}";
    const char *ascii = "{\"mode\":\"router\",\"width\":100,\"height\":50,\"feed\":\"600\",\"power\":1,\"paths\":[[[10,10],[30,10]]]}";
    expect(generate(json::parse(fullwidth)).lines == generate(json::parse(ascii)).lines, "a feed written in fullwidth digits");

    // Drilling: a peck at each marker, with the last peck at the full depth.
    const Job drilled = generate(json::parse(R"({"mode":"router","operation":"drill","protocol":"grbl","width":100,
        "height":50,"feed":600,"power":12000,"depth":1,"drill_peck":0.4,"paths":[[[10,10],[10,10]],[[30.5,20],[30.5,20]]]})"));
    program.clear();
    for (const std::string &line : drilled.lines) program += line + "\n";
    const std::string pecks = "G1 Z-0.400 F100.0\nG0 Z5.000\nG1 Z-0.800 F100.0\nG0 Z5.000\nG1 Z-1.000 F100.0\nG0 Z5.000\n";
    expect(program == "G21\nG90\nG17\nG94\nG54\nM5\nG0 Z5.000\nM3 S12000\nG4 P2\nG0 X10.000 Y10.000\n" + pecks +
                          "G0 X30.500 Y20.000\n" + pecks + "M5\n",
           "a peck-drilling program");
    expect(drilled.cut_length == 34.4 && drilled.cut_minutes == 0.34 && drilled.segments.size() == 6 &&
               drilled.segments[0].end_z == -0.4 && drilled.segments[0].start_z == 5 && drilled.warnings.size() == 2 &&
               drilled.bounds[0] == 10 && drilled.bounds[1] == 10 && drilled.bounds[2] == 30.5 && drilled.bounds[3] == 20,
           "its summary");
    // What Studio's stock simulation reads from the job: each hole with the drill's diameter, and the drill.
    const json drill_data = to_json(drilled);
    expect(drill_data.at("drill_holes").dump() == "[[10.0,10.0,3.175],[30.5,20.0,3.175]]" &&
               drill_data.at("simulation_tool").dump() == R"({"angle":118.0,"diameter":3.175,"shape":"drill"})" &&
               drill_data.at("prepared_depths").is_null() && drill_data.at("prepared_paths").size() == 2 &&
               !drill_data.contains("operations"),
           "its holes and drill");
    expect(message<ValueError>(R"({"mode":"router","operation":"drill","width":100,"height":50,"feed":600,"power":1,
        "paths":[[[10,10],[11,10]]]})") == "Drill requires point markers or closed circular hole outlines",
           "a line is not a hole");

    // A drag knife: the blade trails its pivot, so the path starts with a lead-in and swivels at the corner.
    const Job sliced = generate(json::parse(R"({"mode":"knife","protocol":"grbl","width":100,"height":50,"feed":600,
        "power":1,"depth":0.5,"paths":[[[10,10],[20,10],[20,20]]]})"));
    const std::vector<std::string> &cut = sliced.lines;
    expect(cut.size() == 33 && cut[6] == "G0 Z5.000" && cut[7] == "G0 Z5.000" && cut[8] == "G0 X9.250 Y10.000" &&
               cut[9] == "G1 Z-0.500 F100.0" && cut[10] == "G1 X10.250 Y10.000 F600.0" &&
               cut[11] == "G1 X20.250 Y10.000 F600.0" && cut[12] == "G1 X20.249 Y10.022 F600.0" &&
               cut[29] == "G1 X20.000 Y10.250 F600.0" && cut[30] == "G1 X20.000 Y20.250 F600.0" && cut[32] == "M5",
           "a drag-knife program");
    expect(sliced.cut_length == 21.39 && sliced.warnings.size() == 4 && sliced.bounds[0] == 9.25 &&
               sliced.bounds[3] == 20.25,
           "its summary");
    expect(message<ValueError>(R"({"mode":"knife","width":100,"height":50,"feed":600,"power":1,"knife_offset":2,
        "paths":[[[10,10],[20,10]]]})") == "knife_lead must be between 2.0 and 20", "a lead shorter than the offset");

    // Repeated points on a knife path. A point is kept only when it is further than 0.1 nm from the last
    // point kept, so no move has zero length. Two steps of 0.09 nm out and one step back are 0.18 nm each
    // way: the knife turns half round at the far end and half round again where the path closes. (The steps
    // out used to be dropped and the step back kept, a move of no length, on which the reference failed.)
    const auto knife_lines = [](const char *paths) {
        return generate(json::parse(std::string(R"({"mode":"knife","width":100,"height":50,"feed":600,"power":1,
            "paths":)") + paths + "}")).lines;
    };
    const std::vector<std::string> turned = knife_lines("[[[9,9],[9.00000009,9],[9.00000018,9],[9,9]]]");
    expect(turned.size() == 166 && turned[8] == "G0 X8.250 Y9.000" && turned[10] == "G1 X9.250 Y9.000 F600.0" &&
               turned[11] == "G1 X9.250 Y9.000 F600.0" && turned[29] == "G1 X9.000 Y8.750 F600.0" &&
               turned[47] == "G1 X8.750 Y9.000 F600.0" && turned[48] == "G1 X8.750 Y9.000 F600.0" &&
               turned[66] == "G1 X9.000 Y9.250 F600.0" && turned[84] == "G1 X9.250 Y9.000 F600.0" &&
               turned[85] == "G0 Z5.000",
           "a knife path that goes out and back by more than the tolerance");
    expect(turned == knife_lines("[[[9,9],[9.00000018,9],[9,9]]]"), "the step under the tolerance is not a point of it");
    // Within the tolerance of the point kept there is no move at all, and exact repeats change nothing.
    const std::vector<std::string> plain = knife_lines("[[[20,20],[30,25]]]");
    expect(plain == knife_lines("[[[20,20],[20.00000006,20],[20.00000006,20.00000006],[20,20],[30,25]]]"),
           "an excursion within the tolerance is dropped");
    expect(plain == knife_lines("[[[20,20],[20,20],[30,25],[30,25]]]"), "exact repeats are dropped");
    // Forty steps of 0.05 nm are 2 nm of travel: they are followed, where each used to be dropped.
    std::string creeping = "[[[30,30]";
    for (int i = 1; i <= 40; ++i) creeping += ",[" + text::repr(30 + 5e-8 * i) + ",30]";
    expect(knife_lines((creeping + "]]").c_str()).size() > 10, "many short steps add up to a move");
    expect(message<ValueError>(R"({"mode":"knife","width":100,"height":50,"feed":600,"power":1,
        "paths":[[[10,10],[20,10]],[[5,5],[5,5],[5.00000005,5]]]})") == "Knife paths must contain nonzero travel",
           "a knife path that is a single point is refused");

    // A ramp entry: one lap down a closed contour at no more than the entry angle, then a lap at depth.
    const Job ramp = generate(json::parse(R"({"mode":"router","width":100,"height":50,"feed":600,"power":12000,
        "depth":1,"step":1,"router_entry":"ramp","entry_angle":15,"paths":[[[10,10],[30,10],[30,20],[10,10]]]})"));
    program.clear();
    for (const std::string &line : ramp.lines) program += line + "\n";
    expect(program ==
               "G21\nG90\nG17\nG94\nG54\nM5\nG0 Z5.000\nM3 S12000\nG4 P2\nG0 Z5.000\nG0 X10.000 Y10.000\n"
               "G1 X10.000 Y10.000 Z0.000 F100.0\nG1 X30.000 Y10.000 Z-0.382 F100.0\nG1 X30.000 Y20.000 Z-0.573 F100.0\n"
               "G1 X10.000 Y10.000 Z-1.000 F100.0\nG1 X30.000 Y10.000 Z-1.000 F600.0\nG1 X30.000 Y20.000 Z-1.000 F600.0\n"
               "G1 X10.000 Y10.000 Z-1.000 F600.0\nG0 Z5.000\nM5\n",
           "a ramp entry program");
    expect(ramp.cut_length == 109.73 && ramp.cut_minutes == 0.66 && ramp.warnings.size() == 2, "its summary");
    expect(to_json(ramp)["segments"][0].dump() == "[10.0,10.0,10.0,10.0,0,null,5.0]",
           "the first height of a ramp is the reference's integer 0");
    expect(message<ValueError>(R"({"mode":"router","width":100,"height":50,"feed":600,"power":1,"router_entry":"ramp",
        "paths":[[[10,10],[30,30],[30,10],[10,30],[10,10]]]})") ==
               "Repair crossing or degenerate machining contours before using a ramp",
           "a ramp along a contour that crosses itself");
    expect(message<ValueError>(R"({"mode":"router","width":100,"height":50,"feed":600,"power":1,"router_entry":"helix",
        "paths":[[[10,10],[30,10],[30,20],[10,10]]]})") == "Helical entry requires a pocket with confirmed cutter clearance",
           "a helix on a contour");

    // Holding tabs: the contour rises to the tab height over each tab, with vertical moves at its shoulders.
    const Job tabbed = generate(json::parse(R"({"mode":"router","width":100,"height":50,"feed":600,"power":12000,
        "depth":2,"step":2,"stock_thickness":2,"tabs":{"width":2,"height":0.5,"count":1},
        "paths":[[[10,10],[30,10],[30,20],[10,20],[10,10]]]})"));
    program.clear();
    for (const std::string &line : tabbed.lines) program += line + "\n";
    expect(program ==
               "G21\nG90\nG17\nG94\nG54\nM5\nG0 Z5.000\nM3 S12000\nG4 P2\nG0 Z5.000\nG0 X10.000 Y10.000\nG1 Z-2.000 F100.0\n"
               "G1 X30.000 Y10.000 F100.0 Z-2.000\nG1 X30.000 Y17.413 F100.0 Z-2.000\nG1 X30.000 Y17.413 F100.0 Z-1.500\n"
               "G1 X30.000 Y20.000 F100.0 Z-1.500\nG1 X27.413 Y20.000 F100.0 Z-1.500\nG1 X27.413 Y20.000 F100.0 Z-2.000\n"
               "G1 X10.000 Y20.000 F100.0 Z-2.000\nG1 X10.000 Y10.000 F100.0 Z-2.000\nG0 Z5.000\nM5\n",
           "a program with one holding tab");
    expect(tabbed.cut_length == 61.0 && tabbed.cut_minutes == 0.61 && tabbed.warnings.size() == 6 && tabbed.segments.size() == 8,
           "its summary");
    expect(message<ValueError>(R"({"mode":"router","width":100,"height":50,"feed":600,"power":1,"depth":2,"stock_thickness":2,
        "tabs":{"width":40,"height":0.5,"count":2},"paths":[[[10,10],[30,10],[30,20],[10,20],[10,10]]]})") ==
               "Tabs overlap or cover the contour; reduce count/width or change positions",
           "tabs that cover the contour");

    // Probe levelling: a plan over the job, a tilted plane as the probed surface, and the job following it.
    const json plan = probe_plan(json{{"bounds", job.bounds}, {"width", 100}, {"height", 50}, {"zero", true}});
    expect(plan["grid"] == json::parse(R"({"x0":8.0,"y0":8.0,"dx":7.25,"dy":8.0,"columns":3,"rows":4})"), "the probe grid");
    expect(plan["lines"].size() == 7 + 3 * 12 + 1 && plan["lines"][4] == "G54" && plan["lines"][5] == "M5" && plan["lines"][7] == "G0 X8.000 Y8.000" &&
               plan["lines"][8] == "G38.2 Z-1.000 F25.0" && plan["lines"][9] == "G10 L20 P1 Z0.000" &&
               plan["lines"][11] == "G0 X15.250 Y8.000" && plan["order"][3] == json::parse("[2,1]"),
           "the probing program");
    json reports = json::array();
    for (const json &point : plan["points"]) {
        std::string z;
        text::fixed(z, -37.5 + 0.01 * point[0].get<double>(), 3);
        reports.push_back("[PRB:0.000,0.000," + z + ":1]");
    }
    const HeightMap surface = height_map_from_probes(json{{"grid", plan["grid"]}, {"order", plan["order"]}, {"reports", reports}});
    expect(surface.offsets[0] == 0 && std::fabs(surface.offsets[5] - 0.145) < 1e-12 && std::fabs(surface.highest() - 0.145) < 1e-12,
           "the height map is relative to the first point");
    const std::vector<std::string> followed = level_program(job.lines, surface, 5);
    const std::vector<std::string> first_pass(followed.begin() + 9, followed.begin() + 20);
    const std::vector<std::string> wanted = {
        "G0 Z5.000", "G0 X10.000 Y10.000", "G1 Z-0.480 F100.0",
        "G1 X13.500 Y10.000 F600.0 Z-0.445", "G1 X17.000 Y10.000 F600.0 Z-0.410", "G1 X20.500 Y10.000 F600.0 Z-0.375",
        "G1 X20.500 Y15.000 F600.0 Z-0.375", "G1 X20.500 Y20.000 F600.0 Z-0.375", "G1 X20.500 Y25.000 F600.0 Z-0.375",
        "G1 X20.500 Y30.000 F600.0 Z-0.375", "G0 Z5.000"};
    expect(first_pass == wanted && followed.size() == job.lines.size() + 10, "the first pass follows the surface");
    try {
        level_program({"G0 Z5.000", "G0 X10.000 Y10.000", "G2 X20.000 Y10.000 I5 J0 F600"}, surface, 5);
        expect(false, "an arc is refused");
    } catch (const ValueError &error) {
        expect(std::string(error.what()).find("only straight moves") != std::string::npos, "an arc is refused");
    }

    self_crossing();
    depth_passes();
    hatch_rows();
    helical_entries();
    v_carving();
    circuit_boards();
    rotary();
    reliefs_and_stock();
    relief_cutters();
    shared_contacts();
    tool_change_plans();
    fixture_checks();
    stl_height_fields();
    solid_histories();
    cad_scripts();
    program_imports();
    dxf_details();
    pdf_own_rules();
    bundle_imports();
    surfaces();
    artwork_reliefs();

    std::printf(failures ? "%d checks failed\n" : "PASS native core self-test%.0d\n", failures);
    return failures ? 1 : 0;
}
