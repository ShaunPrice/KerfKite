// Places of holding tabs along a cutter path (tab-placement.js): a share of the closed path's length from its start.
#ifndef KERFKITE_DESKTOP_MACHINING_TABS_HPP
#define KERFKITE_DESKTOP_MACHINING_TABS_HPP

#include <array>
#include <vector>

#include "kerfkite/json.hpp"

namespace kerfkite {
namespace desktop {
namespace machining {

struct Stations {
    struct Edge {
        double x, y, dx, dy, span, at;
    };
    std::vector<Edge> edges;
    double length = 0;
};
struct Station {
    double fraction = 0, distance = 0;
};

Stations stations(const Json &path);  // throws for a path that is not closed
Station nearest_station(const Stations &contour, double x, double y);
std::array<double, 2> at_station(const Stations &contour, double fraction);

// The places written as "12.5, 37.5", in percent; throws what the operator must put right.
std::vector<double> read_positions(const std::string &text);
std::vector<double> even_positions(double count);
std::string write_positions(std::vector<double> fractions);

}  // namespace machining
}  // namespace desktop
}  // namespace kerfkite

#endif
