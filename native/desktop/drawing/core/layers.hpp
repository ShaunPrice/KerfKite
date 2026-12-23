// The design layers as a project keeps them: checked, found and changed. Each function takes the rows of
// Document::layers() and gives new ones or throws.
#ifndef KERFKITE_DESKTOP_DRAWING_LAYERS_HPP
#define KERFKITE_DESKTOP_DRAWING_LAYERS_HPP

#include "geometry.hpp"

namespace kerfkite {
namespace desktop {

Json checked_layers(const Json &rows);
const Json &layer_of(const Json &object, const Json &rows);
size_t layer_index(const Json &rows, const std::string &id);  // throws when there is none
Json captured_settings(const Json &settings);                 // what of the general settings a layer may hold
std::string trimmed(const std::string &text);                 // as JavaScript's trim()
size_t text_length(const std::string &text);                  // as JavaScript counts it

}  // namespace desktop
}  // namespace kerfkite

#endif
