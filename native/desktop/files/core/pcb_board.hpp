// What the circuit board panel works out for itself: studio/static/pcb-board.js, and how a reviewed board is added to
// the project (pcb-import.js). The geometry comes from /api/pcb-import.
#ifndef KERFKITE_DESKTOP_FILES_PCB_BOARD_HPP
#define KERFKITE_DESKTOP_FILES_PCB_BOARD_HPP

#include <string>
#include <vector>

#include "kerfkite/json.hpp"

namespace kerfkite {
namespace desktop {
namespace files {

double v_bit_width(const Json &tip, const Json &angle, const Json &depth);
Json hole_circle(double x, double y, double diameter);
// The body of the import request. files: {"copper", "outline", "drill"} as text; values: as the web panel's values().
Json board_request(const Json &files, const Json &values);
std::string format_words(const Json &interpretation);
bool format_guessed(const Json &interpretation);
std::vector<std::string> board_summary(const Json &answer);
std::vector<std::string> board_warnings(const Json &answer);
Json board_plan(const Json &answer, const Json &values);  // {"layers", "objects", "tools", "paths", "points"}
Json board_record(const Json &answer, const Json &layer_ids);
// Adds a plan and its record; `ids` holds an id for each of its layers.
void add_board(Json &objects, Json &settings, Json &extras, const Json &answer, const Json &plan, const std::vector<std::string> &ids);

}  // namespace files
}  // namespace desktop
}  // namespace kerfkite

#endif
