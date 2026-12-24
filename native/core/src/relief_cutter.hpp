// A relief is worked out for one cutter: its paths are where that cutter touches the surface. Cut with another they are
// wrong, and with one that reaches further anywhere they go below the surface.
#ifndef KERFKITE_RELIEF_CUTTER_HPP
#define KERFKITE_RELIEF_CUTTER_HPP

#include <string>

#include "kerfkite/json.hpp"

namespace kerfkite {

struct CutterCheck {
    std::string warning;  // empty: the cutter is the one the depths are for, or nobody said which that is
    bool too_deep = false;
};

// Of a router operation with depths of its own. Its "relief_cutter", {"diameter", "shape": "flat" or "ball"}, is the cutter
// the depths were worked out for, as the editors keep it with the drawing.
CutterCheck relief_cutter(const Json &operation);

}  // namespace kerfkite

#endif
