// Work round a cylinder: what studio/static/rotary-editor.js decides. The program itself is the core's (/api/rotary).
#ifndef KERFKITE_DESKTOP_SURFACES_ROTARY_HPP
#define KERFKITE_DESKTOP_SURFACES_ROTARY_HPP

#include "common.hpp"

namespace kerfkite {
namespace desktop {
namespace surfaces {

// The setup of a project (extras.rotary) with the web editor's first values for what it does not say.
Json rotary_setup(const Json &saved);
void check_rotary(const Json &setup);  // throws when the fixture's ends are the wrong way round
double circumference(const Json &setup);

// One closed wave round the cylinder, with matching position and tangent at the seam; the work area becomes one turn.
Change add_border(const Drawing &drawing, const Json &setup, double cycles);
// What the ends at the two edges of one turn have in common; throws when they do not match.
std::string check_seam(const Json &project, const Json &setup);
std::string describe_rotary(const Json &job, const Json &setup);

// Why the reviewed program cannot be streamed now, or nothing. previewed: the setup of the current wrapped preview,
// or null when there is none.
std::string rotary_blocked(const Json &previewed, const Json &status, const std::string &protocol);
// What /api/run is given beside the project; throws like the web editor's KerfKiteRotary.request.
Json rotary_run(const Json &previewed, const Json &status, const std::string &protocol, bool confirmed);

}  // namespace surfaces
}  // namespace desktop
}  // namespace kerfkite

#endif
