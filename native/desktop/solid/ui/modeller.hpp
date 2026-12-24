// The solid model being edited: its history, its rebuilds and what is made from it. The panels show it.
#ifndef KERFKITE_DESKTOP_MODELLER_HPP
#define KERFKITE_DESKTOP_MODELLER_HPP

#include <QElapsedTimer>
#include <QPointer>
#include <QTimer>
#include <memory>
#include <vector>

#include "../../view3d.hpp"
#include "../core/values.hpp"
#include "solid.hpp"

namespace kerfkite {
namespace desktop {
namespace solid {

// Asks a design route for `owner`, which may be gone when the answer comes: nothing happens then.
void ask(Editor &editor, QObject *owner, const char *path, Json data, const std::function<void(const Json &)> &done, const Done &refused);
std::string digest(const std::string &text);
Bed bed_of(Editor &editor);
void show_tab(Editor &editor, const char *name);  // "properties", as the tab's button is named after "tab_"
Mesh3D mesh_of(const Json &answer, const QColor &color);
QString size_text(const Json &mesh, int decimals, bool trimmed);  // 60 × 32 × 6
QString amount_text(double value);                                 // at most two decimals, with the thousands apart
// Asks where to, then does it. Nothing happens when no name is given.
void save_file(Editor &editor, const QString &suggested, const QString &filter, const std::function<void(const QString &)> &write);

struct Transfer {
    double x, y;
    QString process;  // router, laser, knife, relief
    bool section;     // at z, or else the whole silhouette
    double z;
    bool link;
};

class Modeller : public QObject {
    Q_OBJECT
public:
    static Modeller &of(Editor &editor);  // the one of this window

    const Json &model() const { return model_; }
    const Json &mesh() const { return mesh_; }  // null unless it is the model's
    int index() const { return index_; }
    bool failed() const { return failed_; }
    bool can_undo() const { return !history_.empty(); }
    bool can_redo() const { return !future_.empty(); }
    unsigned long long revision() const { return revision_; }

    // One change. Changes of the same `field` within a second of one another are one step back. A refusal is said.
    void edit(const std::function<void(Json &model)> &change, const QString &field = QString());
    void commit();  // what was typed goes into the project now
    void choose(int index);
    void undo() { step(history_, future_); }
    void redo() { step(future_, history_); }
    void rebuild();
    void show(bool on);  // the model view is open
    void replace(const Json &model, int index);  // one CAD edit; the model has been built and is sound
    void propose(const Json &model, int index, const char *changed_meanwhile, const std::function<void()> &applied, const Done &refused);

    void stl(const std::function<void(const std::string &)> &done, const Done &refused);
    void transfer(const Transfer &how);
    void give_relief(ReliefSource source);
    std::string link_revision();  // the model's, given one when it has none

    // The guided plate: 0 to 3, or -1 when there is no lesson.
    int lesson_step() const { return lesson_ ? lesson_->step : -1; }
    void begin_lesson();
    void end_lesson(bool keep);

    void say(const QString &text, bool error = false);
    QString said() const { return said_; }
    bool said_error() const { return said_error_; }

    Editor &editor() { return editor_; }
    QPointer<View3D> view;
    std::function<void()> open_script;
    std::function<void(const ReliefSource &)> take_relief;

signals:
    void model_changed(bool forms);  // forms: the fields too, not only a value typed into one
    void mesh_changed();
    void status_changed();
    void lesson_changed();

private:
    explicit Modeller(Editor &editor);
    void follow();
    void load(bool fresh);
    void invalidate();
    void step(std::vector<Json> &from, std::vector<Json> &to);
    void relink(unsigned long long ticket);
    void finish(const std::vector<std::string> &issues);
    void store(const std::function<void(Document::Parts &)> &change);

    struct Lesson {
        Json model;
        std::vector<Json> history, future;
        int index, step;
    };
    Editor &editor_;
    Json model_, mesh_, stored_;  // stored_: what the project holds
    std::vector<Json> history_, future_;
    std::unique_ptr<Lesson> lesson_;
    int index_ = -1;
    unsigned long long revision_ = 0, request_ = 0;
    bool failed_ = false, pending_ = false, storing_ = false, shown_ = false, said_error_ = false;
    QString said_, field_;
    QElapsedTimer typed_;
    QTimer timer_;
};

}  // namespace solid
}  // namespace desktop
}  // namespace kerfkite

#endif
