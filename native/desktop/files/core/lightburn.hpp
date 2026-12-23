// LightBurn projects, libraries, device files and GRBL settings as a draft to review: studio/static/lightburn-import.js.
#ifndef KERFKITE_DESKTOP_FILES_LIGHTBURN_HPP
#define KERFKITE_DESKTOP_FILES_LIGHTBURN_HPP

#include <string>

#include "kerfkite/json.hpp"

namespace kerfkite {
namespace desktop {
namespace files {

// {"objects", "layers", "presets", "devices", "warnings", "mode"}, as /api/program-import answers. `power` is the
// controller's S value at 100%.
Json read_lightburn(const std::string &name, const std::string &text, double power);

}  // namespace files
}  // namespace desktop
}  // namespace kerfkite

#endif
