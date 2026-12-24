// The machine part's panels. Each does its work in functions that take values, so that a dialog only collects them.
#ifndef KERFKITE_DESKTOP_MACHINE_PANELS_HPP
#define KERFKITE_DESKTOP_MACHINE_PANELS_HPP

#include <QDialog>
#include <QElapsedTimer>
#include <QImage>
#include <QTimer>
#include <QWidget>
#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "../../editor.hpp"
#include "../core/camera_register.hpp"
#include "kerfkite/errors.hpp"
#include "pads.hpp"
#include "trace_source.hpp"

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QGridLayout;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QSlider;
class QTableWidget;

namespace kerfkite {
namespace desktop {

// Hears the machine's status once what was started has ended (or the machine was stopped or disconnected).
void when_idle(Editor &editor, QObject *owner, std::function<void(const Json &status)> done);
// Why a program that has ended did not end as it should have; empty when all of it was carried out.
std::string cut_short(const Json &status);
// Whether what needs an idle machine may be asked for now.
bool ready_to_move(const Editor &editor);

class Control : public QWidget {
    Q_OBJECT
public:
    explicit Control(Editor &editor);

private:
    void list_ports();
    void connect_or_leave();
    void jog(const char *axis, int direction);
    void apply_head();
    void show_status();

    Editor &editor_;
    QComboBox *port_, *step_;
    QPushButton *connect_, *find_, *head_;
    QDoubleSpinBox *feed_;
    QLabel *hint_;
    std::map<std::string, QPushButton *> buttons_;
    QPlainTextEdit *log_;
};

// Jogging with the arrow keys and Page Up and Down or a gamepad, one step a press or a push of the stick, only while it
// is switched on and in view.
class Pendant : public QWidget {
    Q_OBJECT
public:
    explicit Pendant(Editor &editor);
    ~Pendant() override;
    void disable(const QString &reason);
    void use_pads(std::unique_ptr<PadReader> pads);  // in place of this computer's, for tests

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;

private:
    bool enabled() const;
    double chosen_step() const;
    // `step` 0: the chosen one. `still` is asked again just before the jog is sent: false, and it is not.
    void jog(const Json &intent, double step = 0, const std::function<bool()> &still = nullptr);
    void hold();
    void stop(const QString &reason);
    std::string pad() const;  // the chosen gamepad's id, or empty
    void list_pads();
    void look();

    Editor &editor_;
    QCheckBox *enabled_;
    QComboBox *step_;
    QDoubleSpinBox *feed_;
    QLabel *note_;
    unsigned epoch_ = 0;    // counts every switch on or off: a jog asked for before one is not sent after it
    bool pending_ = false;  // one jog at a time
    std::unique_ptr<PadReader> pads_;
    machine::PadRules rules_;
    QComboBox *device_, *mapping_, *hold_to_jog_;
    QElapsedTimer clock_;
    QTimer look_, watch_;  // at the chosen gamepad while the pendant is on; for gamepads that come and go while it is not
};

// Pairs KerfKite Pocket or a phone's browser, and arms the previewed job for a start from the phone. The arm belongs to
// this very preview: it goes the moment the drawing or the preview changes.
class Phone : public QWidget {
    Q_OBJECT
public:
    explicit Phone(Editor &editor);
    void arm();

protected:
    void showEvent(QShowEvent *) override;

private:
    void change(const char *action);
    void display();
    void note(const QString &text, bool error = false);
    bool same(bool whole) const;
    void cancel();
    void send_disarm(const std::string &id);
    void check();

    struct Arm {
        std::string id;
        unsigned preview;
        Json job, run;  // the drawing's request, and what Run would have sent, when it was armed
    };
    Editor &editor_;
    Json state_;
    bool busy_ = false, arming_ = false, checking_ = false;
    unsigned preview_ = 0;  // counts the previews
    std::optional<Arm> arm_;
    std::set<std::string> disarms_, sending_;
    QTimer timer_;
    QPushButton *enable_, *disable_, *copy_, *armed_;
    QCheckBox *plaintext_;
    QWidget *fields_;
    QComboBox *host_;
    QLineEdit *link_;
    QLabel *code_, *code_hint_, *status_, *notice_;
};

// Work areas and controllers by name, and what a connected controller says about itself.
class Profiles : public QWidget {
    Q_OBJECT
public:
    explicit Profiles(Editor &editor);
    void export_profile(const QString &file);
    void import_profile(const QString &file);  // into the fields, to look at first
    void read_machine();
    std::string current() const;  // the chosen profile's id, or empty

private:
    friend class FirstSetup;
    const Json *own(const std::string &id) const;
    void options();
    void restore();
    void show_area();
    void fields(const Json &profile);
    Json read() const;
    std::vector<Json> stored() const;  // throws when the library cannot be read
    std::vector<Json> latest() const;  // stored(), or what this window knows of
    void store(std::vector<Json> profiles);
    void check_bed(const Json &profile) const;
    // Writes a profile and what else a controller's report asks for into the project, as one step to undo.
    void apply(const Json &profile, const Json &settings = Json::object());
    void choose();
    void save(bool update);
    void forget();
    void look();                                             // at a controller that has just connected
    void described(const Json &description, const Json &report, bool asked);
    void take_up(const Json &description, const Json &profile, bool use);

    Editor &editor_;
    std::vector<Json> profiles_, given_;
    Json project_copy_, seen_;
    bool looked_ = false, looking_ = false;
    std::set<std::string> declined_;
    QComboBox *profile_, *dialect_;
    QLabel *hint_, *info_;
    QLineEdit *name_;
    QDoubleSpinBox *width_, *height_, *z_;
    QPushButton *update_, *forget_, *read_;
    class FirstSetup *setup_ = nullptr;
};

// Offered when a controller connects that no profile was made from. It shows what the controller reported and keeps it
// when the operator says so. It reads only: nothing is written to the controller and nothing moves.
class FirstSetup : public QDialog {
    Q_OBJECT
public:
    FirstSetup(Profiles &profiles, Editor &editor);
    void offer(const Json &description, const Json &report);
    void accept() override;
    void reject() override;

private:
    Profiles &profiles_;
    Editor &editor_;
    Json description_;
    QLabel *found_, *watch_, *problem_;
    QTableWidget *rows_;
    QLineEdit *name_;
    QDoubleSpinBox *width_, *height_, *z_;
    QCheckBox *keep_, *use_;
};

class TouchPlate : public QWidget {
    Q_OBJECT
public:
    explicit TouchPlate(Editor &editor);

private:
    void probe();
    Editor &editor_;
    QComboBox *axes_;
    QDoubleSpinBox *thickness_, *feed_, *wall_, *tool_, *inset_;
    QWidget *corner_;
    QCheckBox *confirmed_;
    QPushButton *run_;
    QLabel *state_;
};

// The controller's settings, one at a time and read back, and the steps per millimetre among them.
class ControllerSettings : public QObject {
    Q_OBJECT
public:
    explicit ControllerSettings(Editor &editor);
    QWidget *settings_panel() { return settings_; }
    QWidget *calibration_panel() { return calibration_; }
    void export_settings(const QString &file);
    void write(const std::string &key, const QString &value, const std::function<void()> &done = nullptr);

private:
    bool marlin() const { return string_of(setup_, "protocol") == "marlin"; }
    Json present(const std::string &key) const;
    std::string steps_key() const;
    void refresh(const std::function<void()> &done = nullptr);
    void show_settings();
    void forget_typed(const std::string &key = std::string());  // one setting's field, or every one
    void store();
    void calibration_changed();
    void sync_calibration();
    void write_steps();

    Editor &editor_;
    Json setup_ = Json::object(), status_ = Json::object();
    bool was_ready_ = false;
    QWidget *settings_, *calibration_, *list_;
    QGridLayout *rows_;
    QPushButton *store_, *write_steps_;
    QLabel *empty_, *result_;
    QComboBox *axis_;
    QDoubleSpinBox *steps_, *commanded_, *measured_;
};

class Spoilboard : public QWidget {
    Q_OBJECT
public:
    explicit Spoilboard(Editor &editor);

private:
    void add();
    Editor &editor_;
    double area_[2] = {0, 0};
    QDoubleSpinBox *width_, *height_, *tool_, *over_, *depth_;
};

class Macros : public QWidget {
    Q_OBJECT
public:
    explicit Macros(Editor &editor);
    void export_macros(const QString &file);
    void import_macros(const QString &file);

private:
    void show_macros(const QString &name = QString());
    Json stored() const;
    void store(Json library);
    void save();
    void run();
    Editor &editor_;
    Json library_;
    QComboBox *list_;
    QLineEdit *name_;
    QPlainTextEdit *text_;
    QPushButton *run_;
};

// Measures the stock's surface on a grid and lets the next run follow it. Also for engraving circuit boards.
class Levelling : public QWidget {
    Q_OBJECT
public:
    explicit Levelling(Editor &editor);
    void export_program(const QString &file);

private:
    void probe();
    void watch();
    void collect();
    void finished();
    void show_state(const Json &state);
    Json current_job() const;
    Editor &editor_;
    bool busy_ = false;
    QTimer timer_;
    QDoubleSpinBox *spacing_, *feed_, *clearance_, *depth_;
    QCheckBox *confirmed_, *use_;
    QPushButton *probe_;
    QLabel *state_;
};

// Places artwork from a camera's picture in work millimetres, by landmarks measured on the bed.
class CameraRegistration : public QWidget {
    Q_OBJECT
public:
    CameraRegistration(Editor &editor, const Profiles &profiles);
    void load_file(const QString &file);
    void fetch(const QString &address);

private:
    struct Mark {
        std::optional<machine::camera::Point> image, work;
    };
    void guarded(const std::function<void()> &run);
    void reset();
    void reset_markers();
    void clear_fit();
    void marker_changed();
    void typed(bool work);
    void changed();
    void show_fields();
    void show_buttons();
    void solve();
    void render();
    void save();
    void recall();
    void measure();
    void place();
    void teach(bool lens);
    bool lens() const;
    int marker() const;
    machine::camera::Point bed() const;
    QString key() const;

    Editor &editor_;
    const Profiles &profiles_;
    TraceSource &source_;
    std::array<Mark, 10> marks_;
    std::optional<machine::camera::Calibration> active_;
    machine::camera::Point area_{0, 0};
    std::string profile_;
    QImage overlay_;
    class PictureView *view_;
    QComboBox *model_, *marker_;
    QLabel *limit_label_, *info_;
    QDoubleSpinBox *limit_;
    QLineEdit *address_, *px_, *py_, *wx_, *wy_;
    QSlider *opacity_;
    QPushButton *fetch_, *save_, *check_, *add_;
};

}  // namespace desktop
}  // namespace kerfkite

#endif
