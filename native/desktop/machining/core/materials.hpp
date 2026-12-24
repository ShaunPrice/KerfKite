// The materials guide's catalogue (materials-data.js, compiled in) and the sample notebook's rules
// (materials-notebook.js).
#ifndef KERFKITE_DESKTOP_MACHINING_MATERIALS_HPP
#define KERFKITE_DESKTOP_MACHINING_MATERIALS_HPP

#include <string>

#include "kerfkite/json.hpp"

namespace kerfkite {
namespace desktop {
namespace machining {

const Json &catalogue();                                        // {"tools", "materials", "sources"}
const Json *entry_of(const Json &list, const std::string &id);  // null when there is none

struct Assessment {
    const Json *entry;           // the material's words for the tool: summary, setup, inspect, sources
    std::string status, advice;  // candidate, conditional or avoid
};
Assessment assess(const Json &material, const std::string &tool, const std::string &operation);

// The notebook: {"format": "kerfkite-material-samples/1", "samples": [...]}, at most 1000 of them.
constexpr size_t SAMPLES = 1000;
Json checked_sample(const Json &sample);                               // as it is kept; throws when a value is missing or wrong
void save_sample(Json &samples, const Json &sample, const Json &was);  // was: the entry that is edited, or null
size_t import_samples(Json &samples, const Json &file);                // how many were new; what is there stays as it is
Json notebook_file(const Json &samples);

}  // namespace machining
}  // namespace desktop
}  // namespace kerfkite

#endif
