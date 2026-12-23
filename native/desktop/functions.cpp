#include "functions.hpp"

namespace kerfkite {
namespace desktop {

const Functions &functions() {
    static const Functions all = [] {
        Functions made;
        add_drawing_functions(made);
        add_artwork_functions(made);
        add_files_functions(made);
        add_machining_functions(made);
        add_surfaces_functions(made);
        add_solid_functions(made);
        add_machine_functions(made);
        add_workbench_functions(made);
        return made;
    }();
    return all;
}

}  // namespace desktop
}  // namespace kerfkite
