// Machine profiles (studio/static/machine-library.js), and what a controller's own report means in plain words.
// No Qt here. Choosing a profile, or reading a report, never configures a controller.
#ifndef KERFKITE_DESKTOP_MACHINE_PROFILES_HPP
#define KERFKITE_DESKTOP_MACHINE_PROFILES_HPP

#include <string>
#include <vector>

#include "kerfkite/json.hpp"

namespace kerfkite {
namespace desktop {
namespace machine {

// {name, width, height, zTravel, protocol, source?}, checked.
Json profile(const Json &raw);
// Whether an id is one this library gave: user-<uuid>.
bool own_id(const std::string &id);

// What a project has to change to stay within what the controller reports (environment of /api/machine): the
// settings to write, and each change in words.
struct Fitted {
    Json settings = Json::object();
    std::vector<std::string> done;
};
Fitted fitted(const Json &environment, const Json &settings);
// What was reported, what was not, and what to watch for, after `done`.
std::string report_words(const Json &description, const std::vector<std::string> &done);

// One line of what the controller says about its machine.
struct Reported {
    std::string setting, meaning, value;  // "$130", "X travel", "300 mm"
};
// status: the numbered settings of a GRBL-family controller; report: Marlin's, from /api/setup.
std::vector<Reported> reported(const Json &status, const Json &report);

}  // namespace machine
}  // namespace desktop
}  // namespace kerfkite

#endif
