// The solid model for the editor's other parts: the command line and the macros drive it, the relief panel takes a
// part's STL, and drawing objects made from it stay up to date. Everything runs on the window's thread; what takes
// time answers later. `done` hears an empty text when it was done, or why it was not.
#ifndef KERFKITE_DESKTOP_SOLID_HPP
#define KERFKITE_DESKTOP_SOLID_HPP

#include <functional>
#include <string>
#include <vector>

#include "../../editor.hpp"

namespace kerfkite {
namespace desktop {
namespace solid {

using Done = std::function<void(const QString &trouble)>;

// ---- the model (the web editor's CNCSolidExchange)
Json model(Editor &editor);            // {version, parameters, features}
// Another part's edit of the model, already built once: one step to undo, and what is cut from the part follows it.
void set_model(Editor &editor, const Json &model, const std::string &chosen);
Json selected_script(Editor &editor);  // the chosen feature when it is a script, or null
// A script's new source for the feature `id`, or a new feature when `id` is null. `expected` is the model it was
// written against; it is refused when that has changed, or when the part no longer builds. `overrides` are the
// script's own parameters, or null. `applied` hears the feature's name.
void apply_script(Editor &editor, const std::string &source, const Json &id, const Json &expected, const std::string &name, const Json &overrides,
                  const std::function<void(const std::string &id)> &applied, const Done &refused);
void add_step(Editor &editor, const std::string &content_base64, const Done &done);
void add_feature(Editor &editor, const Json &feature, const Done &done);  // as a project holds one; its id may be left out
void set_parameter(Editor &editor, const std::string &name, const Json &value);  // a number or an expression; null removes it
void rebuild(Editor &editor);
void undo(Editor &editor);
void redo(Editor &editor);
void export_stl(Editor &editor, const QString &file, const Done &done);
void export_step(Editor &editor, const Json &what, const QString &file, const Done &done);  // {model}, {surface} or {content}

// ---- the views (KerfKiteViews and CNCSolidCamera)
bool shown(Editor &editor);  // the model view is in the drawing's place: the 3D CAD tab is open
void show(Editor &editor, bool model);  // the 3D CAD tab, or the Design tab
// iso, top, bottom, front, back, left, right, fit; orbit with two angles in degrees, pan with two distances in pixels,
// zoom with a factor. Throws for anything else. The state: {yaw, pitch (radians), zoom, panX, panY}.
Json camera(Editor &editor, const std::string &command, const std::vector<double> &arguments = {});
Json camera_state(Editor &editor);
void restore_camera(Editor &editor, const Json &state);

// ---- what other parts give
// Opens the CAD script editor on the chosen scripted feature (KerfKiteCAD.openSelected).
void set_script_opener(Editor &editor, std::function<void()> open);
// Takes a part's or a surface's STL into the 3D relief panel, with the size and place it is to be cut at. `staged` is
// null, or goes back into relief_link() with the relief made from it.
struct ReliefSource {
    QString name;
    std::string stl;
    double x, y, width, height, depth;
    Json staged;
};
void set_relief_taker(Editor &editor, std::function<void(const ReliefSource &)> take);
// The relief object's solidLink: null when it is not to be linked. `data` is what /api/relief was asked with and
// `result` its answer. Throws when the part has changed since it was taken; call check_relief() before asking, too.
void check_relief(Editor &editor, const Json &staged);
Json relief_link(Editor &editor, const Json &staged, const Json &data, const Json &result);

// ---- the pages that are opened from 3D CAD
void open_exchange(Editor &editor, const QString &step_file = QString());  // Surfaces and STEP
void open_assembly(Editor &editor);

}  // namespace solid
}  // namespace desktop
}  // namespace kerfkite

#endif
