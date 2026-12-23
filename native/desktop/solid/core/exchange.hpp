// The project's surface patches and imported STEP document (the extras' cadExchange), as
// studio/static/cad-exchange.js keeps and edits them.
#ifndef KERFKITE_DESKTOP_SOLID_EXCHANGE_HPP
#define KERFKITE_DESKTOP_SOLID_EXCHANGE_HPP

#include "values.hpp"

namespace kerfkite {
namespace desktop {
namespace solid {

constexpr size_t kStepBytes = 1500000;

Json saddle(bool flat);  // the first patch: 4 by 4 control points over 60 by 36 mm
bool valid_exchange(const Json &saved);
Json read_exchange(const Json *saved);  // {version, surface, reference}; throws for a document it does not know

const Json &patch_of(const Json &surface, size_t patch);
size_t patches_of(const Json &surface);
// The control point follows the patch before it.
bool follows(const Json &surface, size_t patch, size_t row, size_t column);

struct PoleEdit {
    size_t patch, row, column;
    std::array<double, 3> at;
    std::string basis;  // bezier, bspline
    std::array<int, 2> degrees;
    double weight;
};
// Each gives the changed surface, for /api/solid-cad/surface to check.
Json with_pole(const Json &surface, const PoleEdit &edit);
Json extended(const Json &surface, size_t patch, bool along_u);  // null when it is as large as it may be
Json joined(const Json &surface, const std::string &axis);
Json without_last_patch(const Json &surface);
Json with_continuity(const Json &surface, size_t patch, const std::string &continuity);
Json with_trim(const Json &surface, const Json &trim);  // null: the whole surface
Json with_boundary(const Json &surface, const Json &rings);  // null: none

// One U, V pair on each line; throws when they are not up to 64 pairs from 0 to 1.
Json read_loop(const std::string &text);
std::string loop_text(const Json &ring);

}  // namespace solid
}  // namespace desktop
}  // namespace kerfkite

#endif
