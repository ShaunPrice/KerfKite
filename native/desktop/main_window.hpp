// The desktop editor's window: the drawing in the middle, the design tabs on its left, the machining and machine tabs
// on its right, and the machine's state with STOP always in view above those. What the tabs hold comes from the
// parts (editor.hpp).
#ifndef KERFKITE_DESKTOP_MAIN_WINDOW_HPP
#define KERFKITE_DESKTOP_MAIN_WINDOW_HPP

#include <QMainWindow>
#include <QPointer>
#include <map>
#include <memory>
#include <string>

#include "canvas.hpp"
#include "document.hpp"
#include "editor.hpp"
#include "store.hpp"
#include "workstation.hpp"

class QCheckBox;
class QLabel;
class QMenu;
class QProgressBar;
class QPushButton;
class QSlider;
class QSplitter;
class QTimer;

namespace kerfkite {
namespace desktop {

class Section;
class SidePanel;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    // `store` is the folder of what stays on this computer; empty: the user's own.
    explicit MainWindow(Workstation &workstation, const QString &store = QString(), QWidget *parent = nullptr);
    ~MainWindow() override;

    bool open(const QString &file);
    bool save_to(const QString &file);
    bool export_to(const QString &file);  // the current preview's G-code
    Document &document() { return document_; }
    Editor &editor();
    void restore_layout();                       // the size, the columns and the tabs as they were left
    void set_program(const QString &name);       // in the title, after the drawing's name
    bool again_with_ports() const { return again_with_ports_; }  // it was closed to start again with the computer's ports
    void set_appearance(const QString &wanted);  // "light", "dark", or "system" to follow the desktop; kept

protected:
    void closeEvent(QCloseEvent *) override;
    bool eventFilter(QObject *watched, QEvent *event) override;  // Escape stops a running job wherever the keyboard is
    void dragEnterEvent(QDragEnterEvent *) override;
    void dropEvent(QDropEvent *) override;
    void changeEvent(QEvent *) override;
    bool focusNextPrevChild(bool next) override;

private:
    class Host;
    friend class Host;

    QWidget *workspace();
    QWidget *machine_bar();
    void menus();
    QMenu *menu(const QString &name);
    QPushButton *button(const char *name, const QString &label);  // `name` finds it again, in tests and by style

    void add_appearance();
    void show_appearance(const QString &wanted);
    void set_colours();  // of what has a meaning, to be read on a light or a dark window
    void save_layout();
    void fill_recent();
    void remember(const QString &file);

    bool act(const std::function<void()> &change);  // a change of the drawing; a refusal goes to the message line
    void changed();
    void say(const QString &text, bool error = false);
    void settle();
    bool may_discard();
    bool changed_elsewhere() const;  // the project's file, since it was read or written here
    QString suggested_name() const;
    bool load(const std::string &project, const QString &file, const QString &opened);
    bool preview_current() const { return !preview_.is_null() && previewed_ == document_.revision(); }

    void generate();
    void show_preview(const Json &result, const Json &request, bool runnable);
    void poll();
    void show_status(const Json &status);
    void send(const char *path, Json data, const std::function<void(const Json &)> &sent, const std::function<void(const Json &)> &refused = nullptr);
    void run();
    void use_real_machine();
    void stop();
    void withdraw();
    void stop_within_reach();  // a dialog that has the window shut out must not keep STOP from a moving machine

    Workstation &workstation_;
    Document document_;
    Store store_;
    QString file_, program_ = "KerfKite";
    QByteArray on_disk_;  // what the file held then
    Json status_ = Json::object(), preview_, request_;
    unsigned long long previewed_ = 0;
    bool polling_ = false, leaving_ = false, escaping_ = false, previewing_ = false, runnable_ = false, again_with_ports_ = false;
    std::string shown_error_;
    long long shown_notices_ = 0;
    int sending_ = 0;  // commands not yet answered: until then what is shown of the machine is from before them

    std::unique_ptr<Host> editor_;
    std::vector<std::function<void(Json &)>> request_steps_;
    std::vector<std::function<Json(const Json &)>> run_options_;
    std::vector<std::function<QString()>> drafts_;
    struct Kind {
        QString label;
        QStringList patterns;
        std::function<void(const QString &)> open;
    };
    std::vector<Kind> kinds_;

    Canvas *canvas_;
    SidePanel *left_, *right_;
    std::map<QString, std::pair<Tab, Section *>> sections_;
    QStringList section_names_;
    std::map<std::string, QPushButton *> buttons_;
    std::map<std::string, QAction *> named_;
    std::vector<QAction *> actions_;
    std::map<QString, QMenu *> menus_;
    QPointer<QPushButton> stop_above_;
    QMenu *import_, *export_, *recent_;
    QSplitter *split_;
    QString look_ = "system";
    int dark_ = -1;  // what the colours are set for; -1: not yet
    QCheckBox *confirmed_;
    QLabel *summary_, *state_, *position_, *notice_, *pointer_;
    QSlider *scrub_;
    QProgressBar *progress_;
    QTimer *timer_;
};

}  // namespace desktop
}  // namespace kerfkite

#endif
