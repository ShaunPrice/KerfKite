// The calculations of the machine setup tools (studio/static/setup-tools.js): calibrating an axis, a surfacing pass
// and operator macros. No Qt here. What moves the machine goes through the workstation's setup routes.
#ifndef KERFKITE_DESKTOP_MACHINE_SETUP_TOOLS_HPP
#define KERFKITE_DESKTOP_MACHINE_SETUP_TOOLS_HPP

#include <string>
#include <vector>

#include "kerfkite/json.hpp"

namespace kerfkite {
namespace desktop {
namespace machine {

// What a numbered GRBL setting is, or empty.
std::string setting_name(int number);

struct Calibration {
    double steps, change;  // corrected steps per mm, and by how many per cent
};
// The axis was told to move `commanded` and moved `measured`.
Calibration calibrate(double steps, double commanded, double measured);

struct Surfacing {
    std::vector<std::vector<double>> path;
    int passes;
    double pitch;
};
// Back and forth along the longer side, then once round the edge; the cutter's centre stays its radius inside.
Surfacing surfacing(double width, double height, double diameter, double stepover);

// The lines of a macro as the server accepts them: plain G-code words, notes after a semicolon dropped.
std::vector<std::string> macro_lines(const std::string &text);
Json macro(const Json &raw);          // {name, text}, checked
Json macro_library(const Json &raw);  // {format, macros}, checked
Json starter_macros();

}  // namespace machine
}  // namespace desktop
}  // namespace kerfkite

#endif
