// What the controller's status means to the operator: the same answers as studio/static/machine-status.js gives the
// web editor. No Qt here.
#ifndef KERFKITE_DESKTOP_MACHINE_VIEW_HPP
#define KERFKITE_DESKTOP_MACHINE_VIEW_HPP

#include <string>

#include "kerfkite/json.hpp"

namespace kerfkite {
namespace desktop {

struct Notice {
    std::string text;    // empty when nothing stands in the way
    bool error = false;  // a fault, rather than something to do first
};

struct Allowed {
    bool home = false, unlock = false, zero = false, jog = false, run = false, hold = false, resume = false, reset = false;
};

std::string position_text(const Json &status);
std::string zero_question(const Json &status);  // asked before "Set work zero"
Notice notice_of(const Json &status);
Allowed allowed(const Json &status);

}  // namespace desktop
}  // namespace kerfkite

#endif
