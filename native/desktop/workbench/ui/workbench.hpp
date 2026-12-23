// What the workbench asks of the other parts, and what it does for them: the command line, the CAD script editor,
// macros, views, the guides and the lessons.
#ifndef KERFKITE_DESKTOP_WORKBENCH_WORKBENCH_HPP
#define KERFKITE_DESKTOP_WORKBENCH_WORKBENCH_HPP

#include <QDialog>
#include <QString>
#include <functional>
#include <string>
#include <vector>

#include "../../editor.hpp"

namespace kerfkite {
namespace desktop {

// Set by the part that has it, at any time: `cad_links(editor).camera = ...`. What is left empty is refused in the
// operator's words, or done by the workbench itself where that is said.
struct CadLinks {
    // The solid part. Its model is extras' solidCAD, {"version", "parameters", "features"}.
    std::function<Json()> part;             // empty: what the project holds
    std::function<Json()> selected_script;  // the chosen feature when it is a script, or null; empty: none is
    // Adds {"id", "kind": "script", "op": "add", "source", "scriptParameters"} at the end, or gives the feature of that
    // id its new source. The model has been built once with it and is known to be sound. Empty: the workbench writes
    // extras' solidCAD itself, one step to undo.
    std::function<void(const Json &model, const std::string &id)> set_part;
    // iso, top, bottom, front, back, left, right, fit, zoom f, pan dx dy (pixels), orbit yaw pitch (degrees).
    std::function<void(const std::string &name, const std::vector<double> &arguments)> camera;
    std::function<Json()> camera_state;
    std::function<void(const Json &)> restore_camera;
    std::function<QImage()> solid_picture;

    std::function<std::string()> active_layer;  // the layer new objects go on; empty: default
    // The outlines of words set `height` high with their lower left corner at 0, 0, for the text command: [path, ...].
    std::function<Json(const std::string &words, double height)> text_paths;
    std::function<std::string()> svg;  // the drawing as an SVG file, for an assistant's export
};
CadLinks &cad_links(Editor &);

using Told = std::function<void(const QString &message, bool error)>;
// One line of the command bar, as if it were typed: `rect 60 30`, `view front`, `cube([40,25,5]);`.
void run_cad_command(Editor &, const QString &line, const Told &told);
// The script editor with the chosen scripted drawing or feature in it, or an example to start from. With `chosen` it
// refuses when nothing scripted is chosen.
void open_cad_script(Editor &, bool chosen = false);
void open_cad_script_file(Editor &, const QString &file);
void open_macros(Editor &);
// {"name", "kind", "source", "parameters"} run as given, or a saved one by its name.
void run_macro(Editor &, const Json &macro, const Told &told);
void run_saved_macro(Editor &, const std::string &name, const Json &parameters, const Told &told);
Json saved_macros(Editor &);
void save_macro(Editor &, const Json &macro, bool replace);
// "MCP" or "CAD-MACROS", and a heading's place in it.
void open_guide(Editor &, const QString &guide = QString(), const QString &place = QString());
void open_lessons(Editor &, const QString &place = QString());

// A window beside the main one. It never takes the main window's STOP away: it is not modal, and Escape stops a
// running job before it closes anything.
class Beside : public QDialog {
public:
    Beside(Editor &editor, const char *name, const QString &title, const QSize &size);
    void bring();  // shows it in front

protected:
    void keyPressEvent(QKeyEvent *) override;
    Editor &editor_;
};
bool stopped_by_escape(Editor &, QKeyEvent *);  // Escape while a job runs: STOP

}  // namespace desktop
}  // namespace kerfkite

#endif
