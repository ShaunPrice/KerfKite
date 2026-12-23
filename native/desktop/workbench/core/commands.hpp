// The typed drawing and view commands, and scripted drawings (cad-commands.js). Millimetres. No Qt here.
#ifndef KERFKITE_DESKTOP_WORKBENCH_COMMANDS_HPP
#define KERFKITE_DESKTOP_WORKBENCH_COMMANDS_HPP

#include <string>
#include <vector>

#include "../../document.hpp"
#include "kerfkite/json.hpp"

namespace kerfkite {
namespace desktop {
namespace workbench {

using Words = std::vector<std::string>;

Words words_of(const std::string &line);       // between white space
std::string lower(const std::string &text);    // for comparing names
std::string plain(double value, int decimals);  // at most so many decimals, none that are zero

std::vector<double> numeric(const Words &tokens);  // throws when one is not a finite number
bool is_shape(const std::string &action);
// {"name", "paths"} of rect, rectangle, circle or line; throws when it does not fit the work area.
Json drawing_instruction(const std::string &action, const Words &tokens, double width, double height);
Json view_instruction(const std::string &action, const Words &args);  // {"name", "args"}
// The steps of a command macro, all checked before any is taken: {"shape" or "view", "line"} each.
Json macro_commands(const std::string &text, const Json &parameters, double width, double height);
// The arguments of `macro name with spaces width=20`: {"name", "parameters"}.
Json macro_call(Words args);

Box bounds_of(const Json &paths);
// A rebuilt drawing laid as the old one was: moved, turned and scaled. Throws when single points were edited.
Json map_drawing(const Json &old_profiles, const Json &placed, const Json &profiles);
// A new drawing shifted just far enough to lie on the bed: {"paths", "dx", "dy"}.
Json place_on_bed(const Json &profiles, double width, double height);
std::string sizes(const Json &result);  // of a compiled script: 20 × 12 mm
// The view that shows these boxes with a little room, centred: none when there are none.
std::vector<Box> frame(const std::vector<Box> &boxes);

struct Example {
    const char *key, *label, *source;
};
extern const Example kExamples[3];

}  // namespace workbench
}  // namespace desktop
}  // namespace kerfkite

#endif
