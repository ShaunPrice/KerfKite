#include "main_window.hpp"

#include <QAction>
#include <QBoxLayout>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollArea>
#include <QStatusBar>
#include <QTimer>
#include <QToolBar>

#include "machine_view.hpp"

namespace kerfkite {
namespace desktop {

namespace {

const struct {
    const char *name, *label;
    double low, high, step;
    int decimals;
} kNumbers[] = {
    {"width", "Work area width", 1, 2000, 10, 1},      {"height", "Work area height", 1, 2000, 10, 1}, {"stock_thickness", "Stock thickness", 0.01, 200, 1, 2},
    {"tool_diameter", "Cutter diameter", 0.01, 100, 0.1, 3}, {"depth", "Total depth", 0.01, 50, 0.5, 2}, {"step", "Depth per pass", 0.01, 50, 0.1, 2},
    {"stepover", "Pocket stepover", 0.01, 100, 0.1, 2}, {"feed", "Feed (mm/min)", 1, 30000, 50, 0},     {"plunge", "Plunge (mm/min)", 1, 10000, 10, 0},
    {"power", "Spindle or laser S", 0, 100000, 100, 0}, {"safe", "Safe height", 0.1, 100, 1, 1},        {"passes", "Passes", 1, 100, 1, 0},
};
const struct {
    const char *name, *label;
    std::vector<std::pair<const char *, const char *>> values;
} kChoices[] = {
    {"mode", "Head", {{"router", "Router"}, {"laser", "Laser"}, {"knife", "Drag knife"}, {"pen", "Pen"}}},
    {"operation",
     "Operation",
     {{"line", "Along the line"}, {"outside", "Outside profile"}, {"inside", "Inside profile"}, {"pocket", "Pocket"}, {"fill", "Hatch fill"}, {"vcarve", "V-carve"},
      {"drill", "Drill circles"}}},
    {"protocol",
     "Controller",
     {{"grbl", "GRBL"}, {"xpro-v5", "xPRO V5"}, {"marlin", "Marlin"}, {"fluidnc", "FluidNC"}, {"grblhal", "grblHAL"}, {"linuxcnc", "LinuxCNC (file)"},
      {"mach3", "Mach3 (file)"}, {"uccnc", "UCCNC (file)"}, {"mach4", "Mach4 (file)"}}},
};

QString q(const std::string &text) { return QString::fromStdString(text); }

std::string words(const Json &object, const char *name) {
    const auto found = object.find(name);
    return found != object.end() && found->is_string() ? found->get<std::string>() : std::string();
}

bool flag(const Json &object, const char *name) {
    const auto found = object.find(name);
    return found != object.end() && found->is_boolean() && found->get<bool>();
}

}  // namespace

MainWindow::MainWindow(Workstation &workstation, QWidget *parent) : QMainWindow(parent), workstation_(workstation) {
    canvas_ = new Canvas(document_, this);
    setCentralWidget(canvas_);
    const auto dock = [this](const char *title, QWidget *content, Qt::DockWidgetArea area) {
        auto *scroll = new QScrollArea;
        scroll->setWidget(content);
        scroll->setWidgetResizable(true);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setMinimumWidth(content->minimumSizeHint().width() + 24);
        auto *panel = new QDockWidget(title, this);
        panel->setObjectName(title);
        panel->setWidget(scroll);
        panel->setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetFloatable);
        addDockWidget(area, panel);
    };
    dock("Drawing and machining", drawing_panel(), Qt::LeftDockWidgetArea);
    dock("Machine", machine_panel(), Qt::RightDockWidgetArea);
    menus();
    pointer_ = new QLabel;
    statusBar()->addPermanentWidget(pointer_);
    setStyleSheet(
        "QLabel#notice{padding:8px;border-radius:4px;background:#fff5e6;border:1px solid #e5c08d;color:#6b4410}"
        "QLabel#notice[error=\"true\"]{background:#fdeeee;border-color:#dcb5b5;color:#8a2323}"
        "QPushButton#stop{background:#b3261e;color:white;font-weight:bold;padding:10px;border-radius:4px}"
        "QPushButton#stop:disabled{background:#d9c3c1}");

    connect(canvas_, &Canvas::picked, this, [this](int) { show_selection(); });
    connect(canvas_, &Canvas::moved, this, [this](double dx, double dy) {
        const int index = canvas_->selected();
        if (index >= 0) act([&] { document_.move(static_cast<size_t>(index), dx, dy); });
    });
    connect(canvas_, &Canvas::pointed, this, [this](double x, double y) { pointer_->setText(QString("X %1  Y %2 mm").arg(x, 0, 'f', 1).arg(y, 0, 'f', 1)); });
    timer_ = new QTimer(this);
    connect(timer_, &QTimer::timeout, this, &MainWindow::poll);
    timer_->start(250);
    changed();
    show_status(Json::object());
    list_ports();
    say("Draw a shape or open a project.");
}

QPushButton *MainWindow::button(const char *name, const QString &label) {
    auto *made = new QPushButton(label);
    made->setObjectName(name);
    made->setAutoDefault(false);
    buttons_[name] = made;
    return made;
}

QWidget *MainWindow::drawing_panel() {
    auto *panel = new QWidget;
    auto *column = new QVBoxLayout(panel);
    auto *shapes = new QHBoxLayout;
    column->addLayout(shapes);
    for (const auto &[name, label] : {std::pair{"rectangle", "Rectangle"}, {"ellipse", "Ellipse"}, {"polygon", "Polygon"}}) shapes->addWidget(button(name, label));
    // A new shape is laid clear of the one before it.
    const auto place = [this](auto &&add) {
        act([&] {
            const double at = 10 + 5.0 * static_cast<double>(document_.objects().size() % 10);
            canvas_->select(static_cast<int>(add(at)));
        });
    };
    connect(buttons_["rectangle"], &QPushButton::clicked, this, [this, place] { place([this](double at) { return document_.add_rectangle(at, at, 60, 40); }); });
    connect(buttons_["ellipse"], &QPushButton::clicked, this, [this, place] { place([this](double at) { return document_.add_ellipse(at, at, 50, 50); }); });
    connect(buttons_["polygon"], &QPushButton::clicked, this, [this, place] {
        bool chosen = false;
        const int sides = QInputDialog::getInt(this, "Polygon", "Number of sides", 6, 3, 64, 1, &chosen);
        if (chosen) place([&](double at) { return document_.add_polygon(at, at, 50, sides); });
    });

    list_ = new QListWidget;
    list_->setAccessibleName("Objects, in cutting order");
    list_->setMinimumHeight(110);
    column->addWidget(list_, 1);
    connect(list_, &QListWidget::currentRowChanged, this, [this](int row) {
        if (showing_) return;
        canvas_->select(row);
        show_selection();
    });
    auto *order = new QHBoxLayout;
    column->addLayout(order);
    order->addWidget(button("earlier", "Cut earlier"));
    order->addWidget(button("later", "Cut later"));
    order->addWidget(button("remove", "Delete"));
    for (const auto &[name, by] : {std::pair{"earlier", -1}, {"later", 1}})
        connect(buttons_[name], &QPushButton::clicked, this, [this, by = by] {
            const int index = canvas_->selected(), target = index + by;
            if (index < 0 || target < 0 || target >= static_cast<int>(document_.objects().size())) return;
            act([&] {
                document_.reorder(static_cast<size_t>(index), by);
                canvas_->select(target);
            });
        });
    connect(buttons_["remove"], &QPushButton::clicked, this, [this] {
        const int index = canvas_->selected();
        if (index < 0) return;
        act([&] {
            document_.remove(static_cast<size_t>(index));
            canvas_->select(-1);
        });
    });
    auto *chosen = new QFormLayout;
    column->addLayout(chosen);
    for (const auto &[name, label] : {std::pair{"x", "X"}, {"y", "Y"}, {"w", "Width"}, {"h", "Height"}}) {
        auto *box = new QDoubleSpinBox;
        box->setObjectName(QString("object_") + name);
        box->setRange(name[0] == 'x' || name[0] == 'y' ? -2000 : 0.001, 2000);
        box->setDecimals(3);
        box->setSuffix(" mm");
        box->setKeyboardTracking(false);
        size_[name] = box;
        chosen->addRow(label, box);
        connect(box, &QDoubleSpinBox::valueChanged, this, [this] {
            const int index = canvas_->selected();
            if (showing_ || index < 0) return;
            const double x = size_["x"]->value(), y = size_["y"]->value();
            act([&] { document_.place(static_cast<size_t>(index), {x, y, x + size_["w"]->value(), y + size_["h"]->value()}); });
        });
    }
    output_ = new QCheckBox("Machine this object");
    chosen->addRow(output_);
    connect(output_, &QCheckBox::clicked, this, [this](bool on) {
        const int index = canvas_->selected();
        if (index >= 0) act([&] { document_.set_output(static_cast<size_t>(index), on); });
    });

    auto *settings = new QGroupBox("Machining");
    column->addWidget(settings);
    auto *form = new QFormLayout(settings);
    for (const auto &choice : kChoices) {
        auto *box = new QComboBox;
        box->setObjectName(choice.name);
        for (const auto &value : choice.values) box->addItem(value.second, QString(value.first));
        choices_[choice.name] = box;
        form->addRow(choice.label, box);
        connect(box, &QComboBox::activated, this, [this, box, name = std::string(choice.name)] {
            act([&] { document_.set(name, Json(box->currentData().toString().toStdString())); });
        });
    }
    for (const auto &number : kNumbers) {
        auto *box = new QDoubleSpinBox;
        box->setObjectName(number.name);
        box->setRange(number.low, number.high);
        box->setSingleStep(number.step);
        box->setDecimals(number.decimals);
        box->setKeyboardTracking(false);
        numbers_[number.name] = box;
        form->addRow(number.label, box);
        connect(box, &QDoubleSpinBox::valueChanged, this, [this, name = std::string(number.name)](double value) {
            if (!showing_) act([&] { document_.set(name, value == static_cast<long long>(value) ? Json(static_cast<long long>(value)) : Json(value)); });
        });
    }
    column->addWidget(button("preview", "Preview toolpath"));
    connect(buttons_["preview"], &QPushButton::clicked, this, &MainWindow::preview);
    summary_ = new QLabel;
    summary_->setObjectName("summary");
    summary_->setWordWrap(true);
    column->addWidget(summary_);
    return panel;
}

QWidget *MainWindow::machine_panel() {
    auto *panel = new QWidget;
    auto *column = new QVBoxLayout(panel);
    auto *link = new QHBoxLayout;
    column->addLayout(link);
    port_ = new QComboBox;
    port_->setObjectName("port");
    port_->setAccessibleName("Controller port");
    link->addWidget(port_, 1);
    link->addWidget(button("connect", "Connect"));
    connect(buttons_["connect"], &QPushButton::clicked, this, &MainWindow::connect_or_leave);
    state_ = new QLabel;
    state_->setObjectName("state");
    state_->setStyleSheet("font-size:18px;font-weight:bold");
    position_ = new QLabel;
    position_->setObjectName("position");
    position_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    notice_ = new QLabel;
    notice_->setObjectName("notice");
    notice_->setWordWrap(true);
    column->addWidget(state_);
    column->addWidget(position_);
    column->addWidget(notice_);
    column->addWidget(button("stop", "STOP"));
    buttons_["stop"]->setToolTip("Aborts the job at once. It is no substitute for the machine's own emergency stop.");
    connect(buttons_["stop"], &QPushButton::pressed, this, [this] {  // when it is pressed, not when it is let go
        say("Stop sent.");
        workstation_.stop([this](const Json &answer) {
            if (answer.contains("error")) say(q(words(answer, "error")) + " Use the machine's own stop.", true);
        });
    });

    auto *setup = new QGroupBox("Set up");
    column->addWidget(setup);
    auto *grid = new QGridLayout(setup);
    grid->addWidget(button("home", "Home"), 0, 0);
    grid->addWidget(button("unlock", "Unlock"), 0, 1);
    grid->addWidget(button("zero", "Set work zero here"), 1, 0, 1, 2);
    connect(buttons_["home"], &QPushButton::clicked, this, [this] { machine_command("home", "Home the machine? The axes will move to their switches."); });
    connect(buttons_["zero"], &QPushButton::clicked, this, [this] { machine_command("zero", "Set work zero to where the tool is now, on X, Y and Z?"); });
    connect(buttons_["unlock"], &QPushButton::clicked, this, [this] {
        machine_command("unlock",
                        "Unlock the controller? Check first that the machine is clear and safe to move. Its position may have been lost: set work zero again, or "
                        "home it.");
    });
    step_ = new QComboBox;
    step_->setObjectName("jog_step");
    for (const char *step : {"0.01", "0.1", "1", "10"}) step_->addItem(QString(step) + " mm", QString(step).toDouble());
    step_->setCurrentIndex(1);
    jog_feed_ = new QDoubleSpinBox;
    jog_feed_->setObjectName("jog_feed");
    jog_feed_->setRange(1, 1000);
    jog_feed_->setDecimals(0);
    jog_feed_->setValue(300);
    jog_feed_->setSuffix(" mm/min");
    grid->addWidget(new QLabel("Jog step"), 2, 0);
    grid->addWidget(step_, 2, 1);
    grid->addWidget(new QLabel("Jog feed"), 3, 0);
    grid->addWidget(jog_feed_, 3, 1);
    int row = 4;
    for (const char *axis : {"X", "Y", "Z"}) {
        for (const int direction : {-1, 1}) {
            const std::string name = std::string("jog_") + axis + (direction < 0 ? "-" : "+");
            grid->addWidget(button(name.c_str(), QString(axis) + (direction < 0 ? QString::fromUtf8(" \xe2\x88\x92") : QString(" +"))), row, direction < 0 ? 0 : 1);
            connect(buttons_[name], &QPushButton::clicked, this, [this, axis, direction] { jog(axis, direction); });
        }
        ++row;
    }

    auto *job = new QGroupBox("Job");
    column->addWidget(job);
    auto *steps = new QVBoxLayout(job);
    confirmed_ = new QCheckBox("Work zero, tool and clear work area are checked");
    confirmed_->setObjectName("confirmed");
    steps->addWidget(confirmed_);
    connect(confirmed_, &QCheckBox::toggled, this, [this] { show_status(status_); });
    steps->addWidget(button("run", "Run job"));
    auto *held = new QHBoxLayout;
    steps->addLayout(held);
    held->addWidget(button("hold", "Hold"));
    held->addWidget(button("resume", "Resume"));
    connect(buttons_["run"], &QPushButton::clicked, this, &MainWindow::run);
    connect(buttons_["hold"], &QPushButton::clicked, this, [this] { machine_command("hold"); });
    connect(buttons_["resume"], &QPushButton::clicked, this, [this] { machine_command("resume"); });
    progress_ = new QProgressBar;
    steps->addWidget(progress_);
    log_ = new QPlainTextEdit;
    log_->setReadOnly(true);
    log_->setAccessibleName("Controller messages");
    log_->setMinimumHeight(90);
    column->addWidget(log_, 1);
    return panel;
}

void MainWindow::menus() {
    const auto action = [this](QMenu *menu, const char *name, const QString &label, const QKeySequence &keys, auto &&run) {
        QAction *made = menu->addAction(label);
        made->setShortcut(keys);
        connect(made, &QAction::triggered, this, run);
        actions_[name] = made;
    };
    const QString filter = "KerfKite projects (*.json)";
    QMenu *file = menuBar()->addMenu("&File");
    action(file, "new", "&New", QKeySequence::New, [this] {
        if (!may_discard()) return;
        document_.clear();
        file_.clear();
        canvas_->select(-1);
        changed();
        canvas_->fit();
    });
    action(file, "open", "&Open…", QKeySequence::Open, [this, filter] {
        if (!may_discard()) return;
        const QString chosen = QFileDialog::getOpenFileName(this, "Open project", QString(), filter);
        if (!chosen.isEmpty()) open(chosen);
    });
    const auto save_as = [this, filter] {
        const QString chosen = QFileDialog::getSaveFileName(this, "Save project", file_.isEmpty() ? "design.cncstudio.json" : file_, filter);
        return !chosen.isEmpty() && save_to(chosen);
    };
    action(file, "save", "&Save", QKeySequence::Save, [this, save_as] { file_.isEmpty() ? save_as() : save_to(file_); });
    action(file, "save_as", "Save &as…", QKeySequence::SaveAs, save_as);
    file->addSeparator();
    action(file, "export", "&Export G-code…", QKeySequence("Ctrl+E"), [this] {
        if (!preview_current()) return say("Preview the current drawing first.", true);
        const QString chosen = QFileDialog::getSaveFileName(this, "Export G-code", "job.nc", "G-code (*.nc *.gcode)");
        if (!chosen.isEmpty()) export_to(chosen);
    });
    file->addSeparator();
    action(file, "quit", "&Quit", QKeySequence::Quit, [this] { close(); });
    QMenu *edit = menuBar()->addMenu("&Edit");
    const auto step = [this](void (Document::*back)()) {
        (document_.*back)();
        canvas_->select(-1);
        changed();
    };
    action(edit, "undo", "&Undo", QKeySequence::Undo, [step] { step(&Document::undo); });
    action(edit, "redo", "&Redo", QKeySequence::Redo, [step] { step(&Document::redo); });
    action(edit, "delete", "&Delete object", QKeySequence::Delete, [this] { buttons_["remove"]->click(); });
    QMenu *view = menuBar()->addMenu("&View");
    action(view, "fit", "&Fit work area", QKeySequence("Ctrl+0"), [this] { canvas_->fit(); });
    QMenu *help = menuBar()->addMenu("&Help");
    action(help, "about", "&About KerfKite", QKeySequence(), [this] {
        QMessageBox::about(this, "KerfKite",
                           "KerfKite desktop editor, " KERFKITE_VERSION
                           "\n\nA first stage: basic shapes, machining and machine control. The web editor has the rest, and opens the same projects.\n\nMIT "
                           "licence. Uses Qt under the LGPL 3.");
    });
}

// ---- the drawing ---------------------------------------------------------------------------------------------

void MainWindow::say(const QString &text, bool error) {
    statusBar()->setStyleSheet(error ? "color:#b3261e;font-weight:bold" : "");
    statusBar()->showMessage(text);
}

void MainWindow::act(const std::function<void()> &change) {
    try {
        change();
        changed();
    } catch (const std::exception &e) {
        changed();  // the fields go back to what the drawing holds
        say(e.what(), true);
    }
}

void MainWindow::changed() {
    canvas_->refresh();
    if (!preview_current()) {
        preview_ = Json();
        canvas_->show_toolpath(preview_);
        confirmed_->setChecked(false);
        summary_->setText(document_.objects().empty() ? "" : "Preview the toolpath after editing.");
    }
    show_selection();
    show_settings();
    actions_["undo"]->setEnabled(document_.can_undo());
    actions_["redo"]->setEnabled(document_.can_redo());
    const QString name = file_.isEmpty() ? (document_.name().empty() ? "Untitled" : q(document_.name())) : QFileInfo(file_).fileName();
    setWindowTitle(name + "[*] - KerfKite");
    setWindowModified(document_.modified());
    show_status(status_);
}

void MainWindow::show_selection() {
    showing_ = true;
    const int index = canvas_->selected();
    list_->clear();
    for (size_t i = 0; i < document_.objects().size(); ++i)
        list_->addItem(q(document_.objects().at(i).at("name").get<std::string>()) + (document_.output(i) ? "" : "  (not machined)"));
    list_->setCurrentRow(index);
    const bool any = index >= 0;
    if (any) {
        const Box box = document_.bounds(static_cast<size_t>(index));
        size_["x"]->setValue(box[0]);
        size_["y"]->setValue(box[1]);
        size_["w"]->setValue(box[2] - box[0]);
        size_["h"]->setValue(box[3] - box[1]);
        output_->setChecked(document_.output(static_cast<size_t>(index)));
    }
    for (auto &box : size_) box.second->setEnabled(any);
    output_->setEnabled(any);
    for (const char *name : {"earlier", "later", "remove"}) buttons_[name]->setEnabled(any);
    showing_ = false;
}

void MainWindow::show_settings() {
    showing_ = true;
    for (auto &number : numbers_) number.second->setValue(document_.number(number.first));
    for (auto &choice : choices_) {
        const Json value = document_.setting(choice.first);
        choice.second->setCurrentIndex(value.is_string() ? choice.second->findData(q(value.get<std::string>())) : -1);
    }
    showing_ = false;
}

bool MainWindow::may_discard() {
    if (!document_.modified()) return true;
    return QMessageBox::question(this, "KerfKite", "This drawing has changes that are not saved. Leave them?", QMessageBox::Discard | QMessageBox::Cancel,
                                 QMessageBox::Cancel) == QMessageBox::Discard;
}

bool MainWindow::open(const QString &name) {
    QFile file(name);
    if (!file.open(QIODevice::ReadOnly)) {
        say("The file could not be opened: " + file.errorString(), true);
        return false;
    }
    try {
        document_.load(file.readAll().toStdString());
    } catch (const std::exception &e) {
        say(e.what(), true);
        return false;
    }
    file_ = name;
    canvas_->select(-1);
    changed();
    canvas_->fit();
    say("Opened " + QFileInfo(name).fileName() + ".");
    return true;
}

bool MainWindow::save_to(const QString &name) {
    QSaveFile file(name);  // the old file stays until the new one is whole
    const QByteArray text = QByteArray::fromStdString(document_.save());
    if (!file.open(QIODevice::WriteOnly) || file.write(text) != text.size() || !file.commit()) {
        say("The project could not be saved: " + file.errorString(), true);
        return false;
    }
    file_ = name;
    document_.mark_saved();
    changed();
    say("Saved " + QFileInfo(name).fileName() + ".");
    return true;
}

bool MainWindow::export_to(const QString &name) {
    if (!preview_current() || !preview_.is_object()) return false;
    QByteArray text;
    for (const Json &line : preview_.at("lines")) text += QByteArray::fromStdString(line.get<std::string>()) + '\n';
    QSaveFile file(name);
    if (!file.open(QIODevice::WriteOnly) || file.write(text) != text.size() || !file.commit()) {
        say("The G-code could not be saved: " + file.errorString(), true);
        return false;
    }
    say("Exported " + QFileInfo(name).fileName() + ".");
    return true;
}

void MainWindow::preview() {
    if (previewing_) return;
    const std::vector<std::string> limits = document_.limits();
    if (!limits.empty()) {
        // It would be another job than the one the project describes.
        QString names;
        for (const std::string &limit : limits) names += (names.isEmpty() ? "" : " and ") + q(limit);
        return say("This project uses " + names + ", which this editor does not have yet. Machine it from the web editor.", true);
    }
    const unsigned long long revision = document_.revision();
    previewing_ = true;
    say("Working out the toolpath…");
    workstation_.ask("POST", "/api/generate", document_.project(), [this, revision](const Json &answer) {
        previewing_ = false;
        if (revision != document_.revision()) return say("The drawing changed meanwhile. Preview it again.");
        if (!answer.contains("lines")) return say(q(words(answer, "error")), true);
        preview_ = answer;
        previewed_ = revision;
        canvas_->show_toolpath(answer.at("segments"));
        QString text = QString("%1 lines, %2 mm of cutting, about %3 minutes at the set feed.")
                           .arg(answer.at("lines").size())
                           .arg(answer.at("cut_length").get<double>(), 0, 'f', 0)
                           .arg(answer.at("cut_minutes").get<double>(), 0, 'f', 1);
        for (const Json &warning : answer.at("warnings")) text += "\n" + q(warning.get<std::string>());
        summary_->setText(text);
        show_status(status_);
        say("Preview ready.");
    });
}

// ---- the machine ---------------------------------------------------------------------------------------------

void MainWindow::list_ports() {
    port_->clear();
    port_->addItem("Simulator", "simulator");
    if (!workstation_.hardware()) return;
    workstation_.ask("GET", "/api/ports", Json(), [this](const Json &ports) {
        if (!ports.is_array()) return;
        for (const Json &port : ports) {
            const std::string device = port.is_string() ? port.get<std::string>() : words(port, "device");
            if (device.empty() || device == "simulator") continue;
            const std::string about = port.is_object() ? words(port, "description") : std::string();
            port_->addItem(q(about.empty() ? device : device + "  " + about), q(device));
        }
    });
}

void MainWindow::connect_or_leave() {
    if (flag(status_, "connected")) {
        if (flag(status_, "active")) return say("Stop the job before you disconnect.", true);
        workstation_.command("/api/disconnect", Json::object(), [this](const Json &) { poll(); });
        return;
    }
    Json data = Json::object();
    data["port"] = port_->currentData().toString().toStdString();
    data["protocol"] = document_.setting("protocol");
    say("Connecting…");
    workstation_.command("/api/connect", std::move(data), [this](const Json &answer) {
        if (answer.contains("error")) say(q(words(answer, "error")), true);
        else say("Connected.");
        poll();
    });
}

void MainWindow::poll() {
    if (polling_) return;
    polling_ = true;
    workstation_.ask("GET", "/api/status", Json(), [this](const Json &status) {
        polling_ = false;
        show_status(status);
    });
}

void MainWindow::show_status(const Json &status) {
    status_ = status;
    Allowed can = allowed(status);
    if (sending_ > 0) can.home = can.unlock = can.zero = can.jog = can.run = false;
    const bool connected = flag(status, "connected");
    const std::string state = words(status, "state");
    state_->setText(!connected ? "Not connected" : (flag(status, "simulated") ? "Simulator: " : "") + q(state));
    position_->setText(connected ? q(position_text(status)) : "");
    const Notice notice = notice_of(status);
    notice_->setVisible(!notice.text.empty());
    notice_->setText(q(notice.text));
    if (notice_->property("error").toBool() != notice.error) {
        notice_->setProperty("error", notice.error);
        notice_->setStyleSheet(notice_->styleSheet());  // read again
    }
    buttons_["connect"]->setText(connected ? "Disconnect" : "Connect");
    port_->setEnabled(!connected);
    choices_["protocol"]->setEnabled(!connected);
    buttons_["home"]->setEnabled(can.home);
    buttons_["unlock"]->setEnabled(can.unlock);
    buttons_["zero"]->setEnabled(can.zero);
    for (auto &each : buttons_)
        if (each.first.compare(0, 4, "jog_") == 0) each.second->setEnabled(can.jog);
    buttons_["run"]->setEnabled(can.run && preview_current() && confirmed_->isChecked());
    buttons_["hold"]->setEnabled(can.hold);
    buttons_["resume"]->setEnabled(can.resume);
    buttons_["stop"]->setEnabled(can.reset);
    progress_->setValue(connected && status.contains("progress") && status.at("progress").is_number() ? static_cast<int>(status.at("progress").get<double>()) : 0);
    const auto work = status.find("work_position"), reported = status.find("position");
    canvas_->show_machine(!connected ? Json()
                          : work != status.end() && work->is_object() ? *work
                          : reported != status.end() && reported->is_object() && words(*reported, "basis") != "MPos" ? *reported
                                                                                                                      : Json());
    if (status.contains("log") && status.at("log").is_array()) {
        QString text;
        for (const Json &line : status.at("log"))
            if (line.is_string()) text += q(line.get<std::string>()) + "\n";
        if (text != log_->toPlainText()) {
            log_->setPlainText(text);
            log_->moveCursor(QTextCursor::End);
        }
    }
    // What stands in the way stays in the panel. The message line says it once, and is then free for the answers.
    const std::string error = words(status, "error");
    if (!error.empty() && error != shown_error_) say(q(error), true);
    else if (error.empty() && !shown_error_.empty() && statusBar()->currentMessage() == q(shown_error_)) say(QString());
    shown_error_ = error;
    const auto count = status.find("notices");
    const long long notices = count != status.end() && count->is_number() ? count->get<long long>() : 0;
    if (notices > shown_notices_ && !words(status, "notice").empty()) say("The controller refused the command: " + q(words(status, "notice")), true);
    shown_notices_ = notices;
}

void MainWindow::send(const char *path, Json data, const std::function<void(const Json &)> &sent) {
    ++sending_;
    show_status(status_);  // what needs an idle machine waits: a second press does not add up unseen
    workstation_.command(path, std::move(data), [this, sent](const Json &answer) {
        --sending_;
        if (answer.contains("error")) say(q(words(answer, "error")), true);
        else if (sent) sent(answer);
        poll();
    });
}

void MainWindow::machine_command(const char *action, const QString &question) {
    if (!question.isEmpty() && QMessageBox::question(this, "KerfKite", question, QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) return;
    Json data = Json::object();
    data["action"] = action;
    send("/api/command", std::move(data));
}

void MainWindow::jog(const char *axis, int direction) {
    Json data = Json::object();
    data["action"] = "jog";
    data["axis"] = axis;
    data["distance"] = direction * step_->currentData().toDouble();
    data["feed"] = jog_feed_->value();
    send("/api/command", std::move(data));
}

void MainWindow::run() {
    if (!preview_current()) return say("Preview the current drawing first.", true);
    Json data = Json::object();
    data["project"] = document_.project();
    data["confirmed"] = confirmed_->isChecked();
    confirmed_->setChecked(false);  // for this job only
    send("/api/run", std::move(data), [this](const Json &answer) { say("Job sent: " + QString::number(answer.at("lines").get<long long>()) + " lines."); });
}

void MainWindow::keyPressEvent(QKeyEvent *event) {
    if (event->key() == Qt::Key_Escape && flag(status_, "active")) {
        emit buttons_["stop"]->pressed();
        return;
    }
    QMainWindow::keyPressEvent(event);
}

void MainWindow::closeEvent(QCloseEvent *event) {
    if (flag(status_, "active") && !leaving_) {
        if (QMessageBox::warning(this, "KerfKite", "A job is running. Stop it and quit?", QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
            return event->ignore();
        leaving_ = true;
    }
    if (!may_discard()) return event->ignore();
    timer_->stop();
    event->accept();
}

}  // namespace desktop
}  // namespace kerfkite
