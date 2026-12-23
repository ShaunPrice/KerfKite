// For the solid part: a relief made from the current part instead of from a file, and tied to it.
#ifndef KERFKITE_DESKTOP_RELIEF_SOURCE_HPP
#define KERFKITE_DESKTOP_RELIEF_SOURCE_HPP

#include <QString>
#include <array>
#include <functional>
#include <string>

#include "../editor.hpp"

namespace kerfkite {
namespace desktop {

struct ReliefSource {
    QString name;                 // "solid-part.stl"
    std::string stl;              // the file's bytes
    std::array<double, 5> place;  // x, y, width, height and depth: the part's own size
    // Both may be empty. check throws when the part has changed since; it is called before the relief is asked for and
    // again when it is there. link gives the object's solidLink for the request to /api/relief and its answer, or null.
    std::function<void()> check;
    std::function<Json(const Json &request, const Json &answer)> link;
};
// Puts it in the 3D relief panel, as the web editor's CNCSolidLinks.stageRelief does, and brings the panel forward.
void use_relief_source(Editor &, ReliefSource source);
void use_relief_file(Editor &, const QString &file);  // an image or an STL, as from the panel's button

}  // namespace desktop
}  // namespace kerfkite

#endif
