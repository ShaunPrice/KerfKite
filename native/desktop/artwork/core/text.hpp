// Lettering as paths in millimetres: the web editor's text tool. The settings are the members of an object's
// textOptions, under the names and in the form the web editor keeps them (text of its fields; numbers are read too):
// textValue, textFont, textSize, textSpacing, textRotation, textTilt, textDepth, textCurve, textLayout (straight,
// vertical, bezier), textBezierMode (symmetric, custom), textBezierC1X, -C1Y, -C2X, -C2Y. What is missing has its
// default.
#ifndef KERFKITE_DESKTOP_ARTWORK_TEXT_HPP
#define KERFKITE_DESKTOP_ARTWORK_TEXT_HPP

#include <string>

#include "face.hpp"
#include "outline.hpp"

namespace kerfkite {
namespace desktop {
namespace artwork {

// The single-line face drawn by KerfKite itself. It has no Face.
extern const char *const kSingleLine;

Json text_defaults();

// The lettering of one line with its baseline from the origin; face null: the single-line face. Throws ValueError
// for a character the face does not have.
Outlines letters(const std::string &text, const Face *face, double size, double spacing);
Outlines single_line(const std::string &text, double size, double spacing);

// The baseline curve's four control points for lettering of a width, and the box of the curve. Throws ValueError for
// a curve without a clear direction somewhere.
struct Baseline {
    std::array<Point, 4> points;
    Point at(double t) const;
    Point direction(double t) const;
    Box box() const;
};
Baseline baseline(double width, const Json &options);
Outlines warped(const Outlines &paths, const Json &options);
// The members baseline() and warped() take (mode, rise, c1x, c1y, c2x, c2y), from the text's settings.
Json baseline_options(const Json &settings);

// The settings turned into an object of the drawing: name, paths, depths and textOptions, with the lower left corner of
// its box at x, y. Throws ValueError in the operator's words when it cannot be made or does not fit the work area.
Json text_object(const Json &settings, const Face *face, double x, double y, double bed_width, double bed_height);
// The same before the fit to the work area is asked for: only paths and depths.
Json text_paths(const Json &settings, const Face *face, double x, double y);

}  // namespace artwork
}  // namespace desktop
}  // namespace kerfkite

#endif
