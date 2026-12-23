// The built-in botanical line art. What a leaf covers is cut from the lines beneath it, so that a cut follows only what
// is seen.
#ifndef KERFKITE_DESKTOP_DRAWING_ORNAMENTS_HPP
#define KERFKITE_DESKTOP_DRAWING_ORNAMENTS_HPP

#include "geometry.hpp"

namespace kerfkite {
namespace desktop {

struct Ornament {
    std::string id, name, category;
    Paths paths;
};
std::vector<Ornament> ornaments();

struct Motif {
    Path mask;  // the outline that hides what is under it
    Paths paths;
};
Motif leaf(double length = 16, double width = 5, bool lobed = false);
Paths sprig(int style = 0);
bool inside(const Point &point, const Path &polygon);
Paths clipped(const Paths &paths, const Path &mask);  // the parts outside the mask

}  // namespace desktop
}  // namespace kerfkite

#endif
