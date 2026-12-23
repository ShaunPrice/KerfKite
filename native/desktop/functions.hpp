// The editor's own calculations by name, JSON in and JSON out, so that one program can be asked for any of them and
// its answers held against the web editor's module for the same input (tests/js/desktop-*.test.cjs). No Qt here.
#ifndef KERFKITE_DESKTOP_FUNCTIONS_HPP
#define KERFKITE_DESKTOP_FUNCTIONS_HPP

#include <map>
#include <string>

#include "kerfkite/json.hpp"

namespace kerfkite {
namespace desktop {

using Function = Json (*)(const Json &arguments);  // arguments: an array, in the order the web editor's function takes them
using Functions = std::map<std::string, Function>;  // "module.function"

const Functions &functions();

// Each part adds its own.
void add_drawing_functions(Functions &);
void add_artwork_functions(Functions &);
void add_files_functions(Functions &);
void add_machining_functions(Functions &);
void add_surfaces_functions(Functions &);
void add_solid_functions(Functions &);
void add_machine_functions(Functions &);
void add_workbench_functions(Functions &);

}  // namespace desktop
}  // namespace kerfkite

#endif
