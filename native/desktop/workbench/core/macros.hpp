// The macro library (cad-macros.js): named command sequences and OpenSCAD-style models with numeric parameters,
// each {"name", "kind": "commands" or "scad", "source", "parameters"}. The file is the web editor's. No Qt here.
#ifndef KERFKITE_DESKTOP_WORKBENCH_MACROS_HPP
#define KERFKITE_DESKTOP_WORKBENCH_MACROS_HPP

#include <string>

#include "kerfkite/json.hpp"

namespace kerfkite {
namespace desktop {
namespace workbench {

constexpr size_t kMacroFile = 1024 * 1024, kMacroSource = 65536, kMacroParameters = 32;

Json validate_parameters(const Json &parameters);
Json validate_macro(const Json &macro);
Json validate_library(const Json &file);          // the macros of a library file
Json parse_library(const std::string &text);      // the same from its text
Json package_macros(const Json &macros);          // the file of a library, checked
Json starter_macros();
bool same_macro(const Json &a, const Json &b);    // whatever they are called
const Json *find_macro(const Json &macros, const std::string &name);
std::string unique_name(const std::string &base, const Json &macros);
// The library with the macros of another in it: {"macros", "added"}. What it has already is not added again; a
// different one of the same name gets a number.
Json merge_macros(const Json &macros, const Json &incoming);
// A saved macro with other values for a run.
Json with_values(const Json &macro, const Json &values);

}  // namespace workbench
}  // namespace desktop
}  // namespace kerfkite

#endif
