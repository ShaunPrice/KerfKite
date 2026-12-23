// What the panels for files share. Each panel puts its work in functions that take values; its dialogs only collect them.
#ifndef KERFKITE_DESKTOP_FILES_COMMON_HPP
#define KERFKITE_DESKTOP_FILES_COMMON_HPP

#include <QFormLayout>
#include <QThreadPool>
#include <functional>
#include <string>
#include <vector>

#include "../../editor.hpp"

namespace kerfkite {
namespace desktop {
namespace files {

// Work on a thread of its own, one at a time and in order, whose answer comes back on the window's. An answer has
// "error" when the work threw. Its owner keeps it as its last member: what is under way is waited for.
class Background {
public:
    explicit Background(QObject *owner) : owner_(owner) { pool_.setMaxThreadCount(1); }
    ~Background() { pool_.waitForDone(); }
    void run(std::function<Json()> work, std::function<void(const Json &)> done);

private:
    QObject *owner_;
    QThreadPool pool_;
};

// One change of the document whose result still fits in a project file; ValueError with `message` otherwise.
void edit_within_file(Document &document, const std::function<void(Document::Parts &)> &change, const char *message);
std::vector<std::string> new_ids(const char *prefix, size_t count);
// A row whose field is named by its label, for a screen reader too.
void add_row(QFormLayout *form, const QString &label, QWidget *field);
QFormLayout *new_form(QWidget *owner = nullptr);
std::string now_text();  // as 2026-12-24T09:30:00.000Z

void write_svg(Editor &editor, const QString &file);
void load_example(Editor &editor);

QWidget *svg_panel(Editor &editor);
QWidget *projects_panel(Editor &editor);
QWidget *import_panel(Editor &editor);
QWidget *board_panel(Editor &editor);
QWidget *receiver_panel(Editor &editor);

}  // namespace files
}  // namespace desktop
}  // namespace kerfkite

#endif
