// An AI assistant's own workshop: a window of this program in simulation, worked through the tools of KerfKite's
// assistant server (native/server/mcp*.hpp) over standard input and output. It has its own library and settings in
// the folder it is given, writes files only there, and reaches no machine, port, phone or web page.
#ifndef KERFKITE_DESKTOP_WORKBENCH_ASSISTANT_HPP
#define KERFKITE_DESKTOP_WORKBENCH_ASSISTANT_HPP

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QUrl>
#include <functional>
#include <mutex>
#include <string>

#include "../../main_window.hpp"
#include "mcp_tools.hpp"

namespace kerfkite {
namespace desktop {

class Assistant : public QObject {
    Q_OBJECT
public:
    // The window has to be shown. `artifacts` is where files are written.
    Assistant(MainWindow &window, Workstation &workstation, const server::Artifacts &artifacts);
    ~Assistant() override;

    // The tools of the same names (mcp_declarations.inc), called from any thread but the window's. Each throws
    // ValueError with what an operator would have been told.
    Json state();
    Json controls(const std::string &query, long long offset, long long limit, bool visible_only);
    Json action(const std::string &action, const std::string &ref, const std::string &value, const Json &points, const Json &confirm);
    Json command(const std::string &line);
    Json macros();
    Json save_macro(const Json &macro, bool replace);
    Json macro(const std::string &name, const Json &parameters);
    Json exported(const std::string &kind, const std::function<Json(const std::string &, const Json &)> &design_call);
    Json text(long long offset, long long length);
    Json print();
    std::string snapshot();

public slots:
    void outside(const QUrl &url);  // a link to the internet, which is not followed

private:
    Json on_window(const std::function<Json()> &work);
    void act(const std::function<void()> &work, const Json &confirm = Json());
    void settle();
    Json told(const std::function<void(const std::function<void(const QString &, bool)> &)> &start);
    void answer_dialog();
    Json described(QWidget *widget, const QHash<const QWidget *, QString> &names);
    QString ref_of(QWidget *widget);
    QWidget *control(const QString &ref);
    QAction *entry(const QString &ref);
    QWidget *page() const;
    QList<QWidget *> pages() const;
    Json state_here();
    void do_action(const std::string &action, const QString &ref, const QString &value, const Json &points);

    MainWindow &window_;
    Workstation &workstation_;
    const server::Artifacts &artifacts_;
    std::mutex one_;  // tool at a time
    // The rest is the window thread's.
    QTimer timer_;
    bool acting_ = false;
    Json confirm_, dialogs_ = Json::array(), downloads_ = Json::array();
    QString upload_;
    QHash<QWidget *, QString> refs_;
    int next_ = 0;
    QPointer<QWidget> page_;
};

void add_assistant_tools(server::mcp::Server &server, Assistant &assistant, std::function<Json(const std::string &, const Json &)> design_call);
// The whole program for one assistant: its window, and its messages until the client ends them or the window is closed.
int run_assistant(const QString &folder, const QString &templates);

}  // namespace desktop
}  // namespace kerfkite

#endif
