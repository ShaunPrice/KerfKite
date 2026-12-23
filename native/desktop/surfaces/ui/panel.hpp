// What this part's panels share.
#ifndef KERFKITE_DESKTOP_SURFACES_PANEL_HPP
#define KERFKITE_DESKTOP_SURFACES_PANEL_HPP

#include <QGridLayout>
#include <functional>

#include "../../editor.hpp"
#include "../../form.hpp"
#include "../core/common.hpp"

namespace kerfkite {
namespace desktop {
namespace surfaces {

Drawing drawing_of(Editor &editor);
// Makes the change one step to undo, selects what it says and says what it did; false when it was refused. A message
// too long for the window's line stands whole in `status`, the panel's own.
bool apply(Editor &editor, const Change &change, QLabel *status = nullptr);
QLabel *status_line(const char *name);  // hidden until it has something to say

// Labelled fields, two to a row.
class Fields : public QGridLayout {
public:
    Fields() {
        setColumnStretch(0, 1);
        setColumnStretch(1, 1);
        setHorizontalSpacing(8);
        setVerticalSpacing(4);
    }
    // The label, which can change with what it stands for.
    QLabel *add(const QString &label, QWidget *field, bool whole_row = false);

private:
    int cell_ = 0;
};

// A design route, on a thread that holds back no command to the machine. A refusal is the answer's "error".
void ask_design(Editor &editor, const char *path, Json data, Workstation::Answer answer);
// Works out a change of the drawing on another thread and makes it, unless the drawing has changed meanwhile. The
// button waits.
void work_out(Editor &editor, QPushButton *button, QLabel *status, std::function<Change()> work);

// What is not loading a value into it is an edit of the operator's.
class Quiet {
public:
    explicit Quiet(bool &on) : on_(on), was_(on) { on_ = true; }
    ~Quiet() { on_ = was_; }
    Quiet(const Quiet &) = delete;
    Quiet &operator=(const Quiet &) = delete;

private:
    bool &on_, was_;
};

QWidget *relief_panel(Editor &);
QWidget *roughing_panel(Editor &, QWidget *relief);
QWidget *rotary_panel(Editor &);
bool export_rotary(QWidget *panel, const QString &file);  // the reviewed program; false when it was refused
QWidget *joinery_panel(Editor &);
QWidget *wizards_panel(Editor &);
QWidget *tiles_panel(Editor &);
bool export_tile(QWidget *panel, size_t tile, const QString &file);
QWidget *fixtures_panel(Editor &);
void add_preview_3d(Editor &);

}  // namespace surfaces
}  // namespace desktop
}  // namespace kerfkite

#endif
