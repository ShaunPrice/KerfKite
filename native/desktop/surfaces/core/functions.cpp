#include "common.hpp"

namespace kerfkite {
namespace desktop {

void add_surfaces_functions(Functions &made) {
    surfaces::add_joinery_functions(made);
    surfaces::add_wizard_functions(made);
    surfaces::add_relief_functions(made);
    surfaces::add_rotary_functions(made);
    surfaces::add_setup_functions(made);
}

}  // namespace desktop
}  // namespace kerfkite
