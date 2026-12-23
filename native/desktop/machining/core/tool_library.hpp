// The cutters an operator owns, and starting feeds and speeds worked out from chip load (tool-library.js). They are a
// place to begin: applying one only fills the CAM fields. Millimetres, mm/min, rev/min.
#ifndef KERFKITE_DESKTOP_MACHINING_TOOL_LIBRARY_HPP
#define KERFKITE_DESKTOP_MACHINING_TOOL_LIBRARY_HPP

#include <string>
#include <vector>

#include "kerfkite/json.hpp"

namespace kerfkite {
namespace desktop {
namespace machining {

struct Named {
    const char *id, *name;
};
extern const std::vector<Named> TOOL_SHAPES, RIGIDITIES, CUTS, STOCKS;

// Each gives the value as it is kept, or throws what is wrong with it.
Json library_tool(const Json &raw);
Json library_machine(const Json &raw);
Json tool_library(const Json &raw);  // {"format": "kerfkite-tools/1", "tools", "machine"}
Json starter_library();

// Starting settings of a tool in a material on a machine. cut: "profile", "pocket" or "finish"; depth: of the job, for a V bit.
Json recommend(const Json &tool, const std::string &material, const Json &machine, const std::string &cut, const Json &depth);
Json recommended_fields(const Json &recommendation);  // the CAM fields it fills
std::string recommendation_text(const Json &recommendation);

}  // namespace machining
}  // namespace desktop
}  // namespace kerfkite

#endif
