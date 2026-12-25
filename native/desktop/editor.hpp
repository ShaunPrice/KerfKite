// What the parts of the desktop editor share: the drawing, the workstation, the canvas, the last preview and the
// places where a part puts its panels, menu entries and file kinds. The window implements it; a part (drawing,
// artwork, files, machining, surfaces, solid, machine) only ever sees this.
#ifndef KERFKITE_DESKTOP_EDITOR_HPP
#define KERFKITE_DESKTOP_EDITOR_HPP

#include <QKeySequence>
#include <QObject>
#include <QStringList>
#include <functional>
#include <vector>

#include "document.hpp"
#include "store.hpp"
#include "workstation.hpp"

class QAction;
class QWidget;

namespace kerfkite {
namespace desktop {

class Canvas;

// The tabs beside the drawing, named as the web editor names them.
enum class Tab { Design, Solid, Properties, Layers, Text, Images, Templates, Projects, Objects, Cam, Relief, Rotary, Control, Quote };

class Editor : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;

    virtual Document &document() = 0;
    virtual Workstation &workstation() = 0;
    virtual Canvas &canvas() = 0;
    virtual Store &store() = 0;     // what belongs to this computer, not to a project
    virtual QWidget *window() = 0;  // the parent for dialogs

    // The chosen objects, the one with the handles last. selected() is that one, or -1.
    virtual std::vector<size_t> selection() const = 0;
    virtual void select(std::vector<size_t> indexes) = 0;
    int selected() const {
        const auto all = selection();
        return all.empty() ? -1 : static_cast<int>(all.back());
    }

    // Runs a change of the drawing. What it throws goes to the message line; true when it did not throw. The
    // window, the canvas and every part then hear changed(). Use Document::edit inside for one step to undo.
    virtual bool act(const std::function<void()> &change) = 0;
    virtual void say(const QString &text, bool error = false) = 0;  // the message line
    virtual bool ask_yes(const QString &question) = 0;              // Yes or Cancel, Cancel first

    // ---- the job
    // The job request of this drawing after every part's amendments (add_request_step); throws what an operator
    // must put right first.
    virtual Json request() = 0;
    // A part that decides the job (cut order, tool changes, a solid that must be up to date) changes the request
    // here, or throws. Steps run in the order they were added.
    virtual void add_request_step(std::function<void(Json &request)> step) = 0;
    // Members a part adds to /api/run beside project and confirmed (rotary, levelling). `preview` is the last one.
    virtual void add_run_options(std::function<Json(const Json &preview)> options) = 0;
    // The ordinary preview, /api/generate, asked and shown.
    virtual void generate() = 0;
    // Shows an answer in the shape of /api/generate's as the preview of the drawing as it is now. A preview that
    // is not to be run or exported from the main buttons has runnable false.
    virtual void show_preview(const Json &result, const Json &request, bool runnable = true) = 0;
    virtual bool preview_current() const = 0;     // a preview is there and the drawing has not changed since
    virtual const Json &preview() const = 0;      // null when there is none
    virtual const Json &previewed_request() const = 0;
    // What Run sends to /api/run for the last preview (project and the parts' run options), without "confirmed";
    // throws when there is nothing to run.
    virtual Json run_request() const = 0;

    // ---- the machine
    virtual const Json &status() const = 0;  // the last /api/status
    // POST through Workstation::command, with the machine buttons waiting for the answer. `done` hears a success;
    // a refusal goes to the message line, and `refused` hears it too.
    virtual void command(const char *path, Json data, const std::function<void(const Json &)> &done = nullptr,
                         const std::function<void(const Json &)> &refused = nullptr) = 0;

    // ---- the window
    // A titled part of a tab, folded or open. The section takes the content.
    virtual void add_section(Tab tab, const QString &title, QWidget *content, bool open = true) = 0;
    virtual void show_section(const QString &title) = 0;  // brings its tab forward and opens it
    // An entry in a menu ("File", "Edit", "Object", "View", "Machine", "Tools", "Help"), found by its name in tests
    // and by Find a tool.
    virtual QAction *add_action(const QString &menu, const char *name, const QString &label, const QKeySequence &keys, const std::function<void()> &run) = 0;
    virtual const std::vector<QAction *> &actions() const = 0;
    virtual QStringList sections() const = 0;
    // What a window of a part holds that is in no project yet: its name, or nothing. Asked for before the program ends.
    virtual void add_draft(std::function<QString()> unsaved) = 0;
    // A kind of file this part opens: from File > Import, dropped on the window, or given on the command line.
    // `patterns` as "*.dxf".
    virtual void add_import(const QString &label, const QStringList &patterns, std::function<void(const QString &file)> open) = 0;
    virtual void add_export(const QString &label, const char *name, const std::function<void()> &run) = 0;
    virtual bool open_file(const QString &file) = 0;  // a project, or by the kinds above
    virtual QString file() const = 0;                 // the project's own file, or empty
    // Opens a project that is in no file of its own: from the library, or a recovery draft. It asks first when the
    // drawing has changes that are not saved. False when it did not.
    virtual bool open_project(const std::string &text, const QString &opened) = 0;

signals:
    void changed();            // the drawing, its settings or its extras
    void selection_changed();
    void preview_changed();
    void status_changed();
    void document_replaced();  // another project was opened, or a new one begun
    void settling();           // what a part still holds back of what was typed goes into the drawing now
    void leaving();            // the window was closed: what is not saved is left on purpose
};

// Helpers every part uses.
QString text(const std::string &value);
std::string text(const QString &value);
// The value of a member, or a default when it is missing or of another kind.
std::string string_of(const Json &object, const char *name, const std::string &fallback = std::string());
double number_of(const Json &object, const char *name, double fallback = 0);
bool bool_of(const Json &object, const char *name, bool fallback = false);
// What a job says of a relief that it cuts with another cutter than it was worked out for, after a space; empty for any other.
QString cutter_warning(const Json &job);
// Before a job goes to the machine or a phone. Where its cutter would go below a relief the operator is asked: a yes is put in
// `word`, for the request, and without one this is false and says that nothing was sent. Look at the machine and the drawing
// after it, not before: both may have changed while it was asked.
bool cutter_agreed(Editor &editor, const Json &job, Json &word);
// Reads or writes a whole file; throws ValueError in the operator's words. A write leaves the old file until the new
// one is whole.
std::string read_file(const QString &file, qint64 limit = 4000000);
void write_file(const QString &file, const std::string &bytes);

// ---- the parts: each adds its panels, menu entries and file kinds.
void add_drawing(Editor &);
void add_artwork(Editor &);
void add_files(Editor &);
void add_machining(Editor &);
void add_surfaces(Editor &);
void add_solid(Editor &);
void add_machine(Editor &);
void add_workbench(Editor &);
void connect_parts(Editor &);  // what they give one another (connect.cpp), when all of them are there

}  // namespace desktop
}  // namespace kerfkite

#endif
