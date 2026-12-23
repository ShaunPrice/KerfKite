// The desktop editor's window: the drawing in the middle, its shapes and machining on the left, the machine on the
// right.
#ifndef KERFKITE_DESKTOP_MAIN_WINDOW_HPP
#define KERFKITE_DESKTOP_MAIN_WINDOW_HPP

#include <QMainWindow>
#include <map>
#include <string>

#include "canvas.hpp"
#include "document.hpp"
#include "workstation.hpp"

class QAction;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QTimer;

namespace kerfkite {
namespace desktop {

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(Workstation &workstation, QWidget *parent = nullptr);

    bool open(const QString &file);
    bool save_to(const QString &file);
    bool export_to(const QString &file);
    Document &document() { return document_; }

protected:
    void closeEvent(QCloseEvent *) override;
    void keyPressEvent(QKeyEvent *) override;

private:
    QWidget *drawing_panel();
    QWidget *machine_panel();
    void menus();
    QPushButton *button(const char *name, const QString &label);  // `name` finds it again, in tests and by style

    void act(const std::function<void()> &change);  // a change of the drawing; a refusal goes to the message line
    void changed();
    void show_selection();
    void show_settings();
    void say(const QString &text, bool error = false);
    bool may_discard();
    bool preview_current() const { return previewed_ == document_.revision(); }

    void preview();
    void poll();
    void show_status(const Json &status);
    void list_ports();
    void connect_or_leave();
    void send(const char *path, Json data, const std::function<void(const Json &)> &sent = nullptr);
    void machine_command(const char *action, const QString &question = QString());
    void jog(const char *axis, int direction);
    void run();

    Workstation &workstation_;
    Document document_;
    QString file_;
    Json status_ = Json::object(), preview_;
    unsigned long long previewed_ = 0;
    bool showing_ = false, polling_ = false, leaving_ = false, previewing_ = false;
    std::string shown_error_;
    long long shown_notices_ = 0;
    int sending_ = 0;  // commands not yet answered: until then what is shown of the machine is from before them

    Canvas *canvas_;
    QListWidget *list_;
    std::map<std::string, QDoubleSpinBox *> numbers_, size_;
    std::map<std::string, QComboBox *> choices_;
    std::map<std::string, QPushButton *> buttons_;
    std::map<std::string, QAction *> actions_;
    QCheckBox *output_, *confirmed_;
    QComboBox *port_, *protocol_, *step_;
    QDoubleSpinBox *jog_feed_;
    QLabel *summary_, *state_, *position_, *notice_, *pointer_;
    QProgressBar *progress_;
    QPlainTextEdit *log_;
    QTimer *timer_;
};

}  // namespace desktop
}  // namespace kerfkite

#endif
