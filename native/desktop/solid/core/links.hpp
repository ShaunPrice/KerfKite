// Drawing objects made from the solid and kept up to date with it (studio/static/solid-links.js). An object's
// solidLink names the revision of the model it was made from; the extras' solidRevision names the model's own.
#ifndef KERFKITE_DESKTOP_SOLID_LINKS_HPP
#define KERFKITE_DESKTOP_SOLID_LINKS_HPP

#include "values.hpp"

namespace kerfkite {
namespace desktop {
namespace solid {

bool stale(const Json &object, const Json &revision);
bool any_stale(const Json &objects, const Json &revision);
// Throws when an object that goes to the machine was made from an earlier model. `goes` tells whether it does.
void require_current(const Json &objects, const Json &revision, const std::function<bool(size_t)> &goes);

Json place(const Json &rings, const Json &mesh, P2 at, Bed bed);
// What a link's key is the digest of: the outline (and depths), wherever it was moved to.
std::string geometry_text(const Json &paths, const Json *depths);
Json link_for(const Json &paths, P2 at, const Json &section, const std::string &revision, const Digest &digest);

Json sizes(const Json &mesh);
// The link of a relief made with /api/relief from the part's STL. `staged` is {revision, size} of the part then.
Json relief_link(const Json &staged, const Json &data, const Json &result, const Digest &digest);
Json relief_settings(const Json &link, const Json &mesh, P2 at, Bed bed);

// The stale objects made again from the rebuilt model: {"updates": [{index, link, name, was, paths, depths, surface, next}],
// "errors": [text]}. It asks the routes, so it runs beside the window.
Json refresh(const Json &objects, const std::string &revision, const Json &model, const Json &mesh, Bed bed, const Route &route, const Digest &digest);
// Puts them in the drawing, where the objects are still as they were; what was not adds to the errors.
void apply(Json &objects, const Json &refreshed, std::vector<std::string> &errors);

}  // namespace solid
}  // namespace desktop
}  // namespace kerfkite

#endif
