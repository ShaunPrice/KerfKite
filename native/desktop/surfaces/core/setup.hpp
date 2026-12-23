// Tiles of an oversized job, clamps in the way, and the stock a job leaves: studio/static/tiling.js,
// fixture-collision.js and the stock preview of advanced-editor.js. The work is the core's.
#ifndef KERFKITE_DESKTOP_SURFACES_SETUP_HPP
#define KERFKITE_DESKTOP_SURFACES_SETUP_HPP

#include "common.hpp"

namespace kerfkite {
namespace desktop {
namespace surfaces {

std::string tile_file(const Json &tile);
std::string tile_label(const Json &tile);
std::string tiles_state(const Json &plan);  // null: none yet

// A fixture report in words, and its contacts one by one.
std::string clearance(const Json &report);
std::vector<std::string> contacts(const Json &report);
Json lesson_job();                                     // the job of the clamp clearance lesson
Json lesson_check(const Json &lines, double clamp_y);  // its request to /api/fixture-collision

// The request to /api/simulate for a preview of this project.
Json stock_request(const Json &preview, const Json &settings, const std::string &relief_tool);

}  // namespace surfaces
}  // namespace desktop
}  // namespace kerfkite

#endif
