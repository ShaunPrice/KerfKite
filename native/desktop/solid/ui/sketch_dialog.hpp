// The sketch editor: opens on a feature's profile, and gives back what is applied.
#ifndef KERFKITE_DESKTOP_SKETCH_DIALOG_HPP
#define KERFKITE_DESKTOP_SKETCH_DIALOG_HPP

#include "modeller.hpp"

namespace kerfkite {
namespace desktop {
namespace solid {

// `apply` hears {points, fillets, curves, parameters, constraints} once the whole profile was found sound.
void edit_sketch(Editor &editor, const Json &feature, const Json &parameters, const std::function<void(const Json &)> &apply, const Done &refused);

}  // namespace solid
}  // namespace desktop
}  // namespace kerfkite

#endif
