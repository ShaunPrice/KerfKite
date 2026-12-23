// A reviewed draft of another program's file becomes layers, objects and set-ups of the project:
// studio/static/interchange.js. A draft has the shape of /api/program-import's answer.
#ifndef KERFKITE_DESKTOP_FILES_INTERCHANGE_HPP
#define KERFKITE_DESKTOP_FILES_INTERCHANGE_HPP

#include <string>
#include <vector>

#include "kerfkite/json.hpp"

namespace kerfkite {
namespace desktop {
namespace files {

// The layers of a project's extras, at least the Default one.
Json layer_rows(const Json &extras);
// How many layers the draft would add; ValueError when the project would have more than 64.
size_t draft_layers(const Json &draft, const Json &extras);
// Adds the draft. `ids` holds an id for each new layer, at least draft_layers() of them; new layers have Output off.
void add_draft(Json &objects, Json &settings, Json &extras, const Json &draft, const std::vector<std::string> &ids);
std::string setup_text(const Json &setup);           // what an imported set-up holds, in words
void apply_setup(Json &settings, const Json &setup);  // to the work area or the machining settings
// The objects after an import, within what a project holds; ValueError with `message` otherwise.
void check_size(const Json &objects, const std::string &message);
// A layer an import adds, as the web editor checks it.
Json new_layer(const std::string &id, const std::string &name, const std::string &color, bool visible, Json settings);

}  // namespace files
}  // namespace desktop
}  // namespace kerfkite

#endif
