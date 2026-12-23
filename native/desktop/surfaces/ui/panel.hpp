// What this part's panels share.
#ifndef KERFKITE_DESKTOP_SURFACES_PANEL_HPP
#define KERFKITE_DESKTOP_SURFACES_PANEL_HPP

#include <QGridLayout>
#include <QThreadPool>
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

// Calculations of this part's own that can take a while, off the window's thread.
class Worker : public QObject {
public:
    explicit Worker(QObject *parent) : QObject(parent) { pool_.setMaxThreadCount(1); }
    ~Worker() override { pool_.waitForDone(); }
    // done hears the answer, or what was wrong with it, on the window's thread.
    void run(std::function<Json()> work, std::function<void(const Json &answer, const std::string &error)> done);
    // Works out a change of the drawing and makes it, unless the drawing has changed meanwhile. The button waits.
    void change(Editor &editor, QPushButton *button, QLabel *status, std::function<Change()> work);

private:
    QThreadPool pool_;
};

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
