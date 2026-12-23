// The time a posted program takes at the machine's own rates (cycle-time.js), and the cost estimate and quote
// (business.js).
#ifndef KERFKITE_DESKTOP_MACHINING_QUOTE_HPP
#define KERFKITE_DESKTOP_MACHINING_QUOTE_HPP

#include <array>
#include <string>
#include <vector>

#include "kerfkite/json.hpp"

namespace kerfkite {
namespace desktop {
namespace machining {

struct Cycle {
    double cut = 0, travel = 0, dwell = 0;  // minutes
};
// lines: the program as posted. rapid: mm/min of X, Y and Z; start: the tool tip in work millimetres.
Cycle cycle_time(const Json &lines, const std::array<double, 3> &rapid, const std::array<double, 3> &start, const std::string &protocol,
                 const std::string &dwell_units);
// What the motion takes against the nominal rates, from a measured duration in minutes.
double cycle_factor(const Cycle &cycle, double measured);

struct CostField {
    const char *name, *label;
    double first;
};
extern const std::vector<CostField> COST_FIELDS;
Json estimate(const Json &input);  // throws for a value out of its range

}  // namespace machining
}  // namespace desktop
}  // namespace kerfkite

#endif
