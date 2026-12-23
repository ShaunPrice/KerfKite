#include "main_window.hpp"

#include <QAction>
#include <QBoxLayout>
#include <QCheckBox>
#include <QCloseEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QUrl>
#include <cmath>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSlider>
#include <QSplitter>
#include <QStatusBar>
#include <QTimer>

#include "kerfkite/errors.hpp"
#include "machine_view.hpp"
#include "side_panel.hpp"

namespace kerfkite {
namespace desktop {

QString text(const std::string &value) { return QString::fromStdString(value); }
std::string text(const QString &value) { return value.toStdString(); }

std::string string_of(const Json &object, const char *name, const std::string &fallback) {
    if (!object.is_object()) return fallback;
    const auto found = object.find(name);
    return found != object.end() && found->is_string() ? found->get<std::string>() : fallback;
}

double number_of(const Json &object, const char *name, double fallback) {
    if (!object.is_object()) return fallback;
    const auto found = object.find(name);
    return found != object.end() && found->is_number() ? found->get<double>() : fallback;
}

bool bool_of(const Json &object, const char *name, bool fallback) {
    if (!object.is_object()) return fallback;
    const auto found = object.find(name);
    return found != object.end() && found->is_boolean() ? found->get<bool>() : fallback;
}

std::string read_file(const QString &name, qint64 limit) {
    QFile file(name);
    if (!file.open(QIODevice::ReadOnly)) throw ValueError("The file could not be opened: " + text(file.errorString()));
    if (file.size() > limit) throw ValueError("The file is larger than " + std::to_string(limit / 1000000) + " MB.");
    return file.readAll().toStdString();
}

void write_file(const QString &name, const std::string &bytes) {
    QSaveFile file(name);  // the old file stays until the new one is whole
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes.data(), static_cast<qint64>(bytes.size())) != static_cast<qint64>(bytes.size()) || !file.commit())
        throw ValueError("The file could not be saved: " + text(file.errorString()));
}

// The window as its parts see it.
class MainWindow::Host : public Editor {
public:
    explicit Host(MainWindow &window) : Editor(&window), w_(window) {}
    Document &document() override { return w_.document_; }
    Workstation &workstation() override { return w_.workstation_; }
    Canvas &canvas() override { return *w_.canvas_; }
    Store &store() override { return w_.store_; }
    QWidget *window() override { return &w_; }
    std::vector<size_t> selection() const override { return w_.canvas_->selection(); }
    void select(std::vector<size_t> indexes) override {
        w_.canvas_->select(std::move(indexes));
        emit selection_changed();
    }
    bool act(const std::function<void()> &change) override { return w_.act(change); }
    void say(const QString &text, bool error) override { w_.say(text, error); }
    bool ask_yes(const QString &question) override {
        return QMessageBox::question(&w_, "KerfKite", question, QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) == QMessageBox::Yes;
    }
    Json request() override {
        std::string missing;  // it would be another job than the one the project describes
        for (const std::string &limit : w_.document_.limits()) missing += (missing.empty() ? "" : " and ") + limit;
        if (!missing.empty()) throw ValueError("This project uses " + missing + ", which this editor does not have yet. Machine it from the web editor.");
        Json out = w_.document_.project();
        for (const auto &step : w_.request_steps_) step(out);
        return out;
    }
    void add_request_step(std::function<void(Json &)> step) override { w_.request_steps_.push_back(std::move(step)); }
    void add_run_options(std::function<Json(const Json &)> options) override { w_.run_options_.push_back(std::move(options)); }
    void generate() override { w_.generate(); }
    void show_preview(const Json &result, const Json &request, bool runnable) override { w_.show_preview(result, request, runnable); }
    bool preview_current() const override { return w_.preview_current(); }
    const Json &preview() const override { return w_.preview_; }
    const Json &previewed_request() const override { return w_.request_; }
    const Json &status() const override { return w_.status_; }
    void command(const char *path, Json data, const std::function<void(const Json &)> &done) override { w_.send(path, std::move(data), done); }
    void add_section(Tab tab, const QString &title, QWidget *content, bool open) override {
        auto *section = new Section(title, content, open);
        (w_.left_->has(tab) ? w_.left_ : w_.right_)->add_section(tab, section);
        w_.sections_[title] = {tab, section};
        w_.section_names_ << title;
    }
    void show_section(const QString &title) override {
        const auto found = w_.sections_.find(title);
        if (found == w_.sections_.end()) return;
        (w_.left_->has(found->second.first) ? w_.left_ : w_.right_)->show_tab(found->second.first);
        found->second.second->open(true);
    }
    QAction *add_action(const QString &menu, const char *name, const QString &label, const QKeySequence &keys, const std::function<void()> &run) override {
        QAction *made = w_.menu(menu)->addAction(label);
        made->setObjectName(name);
        made->setShortcut(keys);
        connect(made, &QAction::triggered, &w_, [run] { run(); });
        w_.named_[name] = made;
        w_.actions_.push_back(made);
        return made;
    }
    const std::vector<QAction *> &actions() const override { return w_.actions_; }
    QStringList sections() const override { return w_.section_names_; }
    void add_import(const QString &label, const QStringList &patterns, std::function<void(const QString &)> open) override {
        QAction *made = w_.import_->addAction(label + "…");
        w_.actions_.push_back(made);
        connect(made, &QAction::triggered, &w_, [this, label, patterns] {
            const QString chosen = QFileDialog::getOpenFileName(&w_, label, QString(), label + " (" + patterns.join(' ') + ")");
            if (!chosen.isEmpty()) open_file(chosen);
        });
        w_.kinds_.push_back({label, patterns, std::move(open)});
    }
    void add_export(const QString &label, const char *name, const std::function<void()> &run) override {
        QAction *made = w_.export_->addAction(label + "…");
        made->setObjectName(name);
        w_.actions_.push_back(made);
        connect(made, &QAction::triggered, &w_, [this, run] {
            try {
                run();
            } catch (const std::exception &e) {
                say(e.what(), true);
            }
        });
    }
    bool open_file(const QString &file) override {
        // The longest pattern that fits: a .cncstudio.json is a project, whatever takes .json.
        const Kind *best = nullptr;
        int length = 0;
        const QString name = QFileInfo(file).fileName();
        for (const Kind &kind : w_.kinds_)
            for (const QString &pattern : kind.patterns)
                if (name.endsWith(pattern.mid(1), Qt::CaseInsensitive) && pattern.size() > length) best = &kind, length = static_cast<int>(pattern.size());
        if (!best) {
            say(name + " is not a kind of file KerfKite opens.", true);
            return false;
        }
        try {
            best->open(file);
            return true;
        } catch (const std::exception &e) {
            say(e.what(), true);
            return false;
        }
    }
    QString file() const override { return w_.file_; }
    bool open_project(const std::string &text, const QString &opened) override { return w_.may_discard() && w_.load(text, QString(), opened); }

private:
    MainWindow &w_;
};

MainWindow::MainWindow(Workstation &workstation, const QString &store, QWidget *parent) : QMainWindow(parent), workstation_(workstation), store_(store) {
    editor_ = std::make_unique<Host>(*this);
    setAcceptDrops(true);
    left_ = new SidePanel(false);
    for (const auto &[tab, name] : {std::pair{Tab::Design, "Design"}, {Tab::Solid, "3D CAD"}, {Tab::Properties, "Properties"}, {Tab::Layers, "Layers"},
                                    {Tab::Text, "Text"}, {Tab::Images, "Images"}, {Tab::Templates, "Templates"}, {Tab::Projects, "Projects"}, {Tab::Objects, "Objects"}})
        left_->add_tab(tab, name);
    right_ = new SidePanel(true);
    for (const auto &[tab, name] : {std::pair{Tab::Cam, "CAM"}, {Tab::Relief, "3D relief"}, {Tab::Rotary, "Rotary"}, {Tab::Control, "Control"}, {Tab::Quote, "Quote"}})
        right_->add_tab(tab, name);
    auto *right = new QWidget;
    auto *column = new QVBoxLayout(right);
    column->setContentsMargins(0, 0, 0, 0);
    column->addWidget(machine_bar());
    column->addWidget(right_, 1);
    auto *split = new QSplitter;
    split->addWidget(left_);
    split->addWidget(workspace());
    split->addWidget(right);
    split->setStretchFactor(1, 1);
    split->setSizes({380, 640, 400});
    split->setChildrenCollapsible(false);
    setCentralWidget(split);
    pointer_ = new QLabel;
    statusBar()->addPermanentWidget(pointer_);
    setStyleSheet(
        "QLabel#notice{padding:8px;border-radius:4px;background:#fff5e6;border:1px solid #e5c08d;color:#6b4410}"
        "QLabel#notice[error=\"true\"]{background:#fdeeee;border-color:#dcb5b5;color:#8a2323}"
        "QPushButton#stop{background:#b3261e;color:white;font-weight:bold;padding:10px;border-radius:4px}"
        "QPushButton#stop:disabled{background:#d9c3c1}"
        "QLabel[hint=\"true\"]{color:#5a6b74}");
    menus();
    add_drawing(*editor_);
    add_artwork(*editor_);
    add_files(*editor_);
    add_machining(*editor_);
    add_surfaces(*editor_);
    add_solid(*editor_);
    add_machine(*editor_);
    add_workbench(*editor_);

    connect(canvas_, &Canvas::picked, this, [this](int) { emit editor_->selection_changed(); });
    connect(canvas_, &Canvas::moved, this, [this](double dx, double dy) {
        act([&] {
            document_.edit([&](Document::Parts &parts) {
                for (const size_t index : canvas_->selection())
                    for (Json &path : parts.objects.at(index).at("paths"))
                        for (Json &p : path) p = Json::array({Json(std::round((p.at(0).get<double>() + dx) * 1e4) / 1e4), Json(std::round((p.at(1).get<double>() + dy) * 1e4) / 1e4)});
            });
        });
    });
    connect(canvas_, &Canvas::pointed, this, [this](double x, double y) { pointer_->setText(QString("X %1  Y %2 mm").arg(x, 0, 'f', 1).arg(y, 0, 'f', 1)); });
    timer_ = new QTimer(this);
    connect(timer_, &QTimer::timeout, this, &MainWindow::poll);
    timer_->start(250);
    changed();
    emit editor_->document_replaced();
    show_status(Json::object());
    say("Draw a shape or open a project.");
}

MainWindow::~MainWindow() = default;

Editor &MainWindow::editor() { return *editor_; }

QPushButton *MainWindow::button(const char *name, const QString &label) {
    auto *made = new QPushButton(label);
    made->setObjectName(name);
    made->setAutoDefault(false);
    buttons_[name] = made;
    return made;
}

QWidget *MainWindow::workspace() {
    auto *panel = new QWidget;
    auto *column = new QVBoxLayout(panel);
    column->setContentsMargins(0, 0, 0, 4);
    canvas_ = new Canvas(document_, this);
    column->addWidget(canvas_, 1);
    auto *row = new QHBoxLayout;
    row->setContentsMargins(6, 0, 6, 0);
    column->addLayout(row);
    row->addWidget(button("preview", "Preview toolpath"));
    connect(buttons_["preview"], &QPushButton::clicked, this, &MainWindow::generate);
    row->addWidget(button("export_gcode", "Export G-code…"));
    connect(buttons_["export_gcode"], &QPushButton::clicked, this, [this] { named_["export"]->trigger(); });
    row->addWidget(new QLabel("Cut"));
    scrub_ = new QSlider(Qt::Horizontal);
    scrub_->setObjectName("scrub");
    scrub_->setAccessibleName("How much of the cut is shown");
    scrub_->setRange(0, 1000);
    scrub_->setValue(1000);
    row->addWidget(scrub_, 1);
    connect(scrub_, &QSlider::valueChanged, this, [this](int value) { canvas_->show_progress(value / 1000.0); });
    summary_ = new QLabel;
    summary_->setObjectName("summary");
    summary_->setWordWrap(true);
    summary_->setContentsMargins(6, 0, 6, 0);
    summary_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    column->addWidget(summary_);
    return panel;
}

QWidget *MainWindow::machine_bar() {
    auto *panel = new QWidget;
    auto *column = new QVBoxLayout(panel);
    column->setContentsMargins(6, 6, 6, 0);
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
            if (answer.contains("error")) say(text(string_of(answer, "error")) + " Use the machine's own stop.", true);
        });
    });
    confirmed_ = new QCheckBox("Work zero, tool, head and clearances are checked");
    confirmed_->setObjectName("confirmed");
    column->addWidget(confirmed_);
    connect(confirmed_, &QCheckBox::toggled, this, [this] { show_status(status_); });
    auto *row = new QHBoxLayout;
    column->addLayout(row);
    row->addWidget(button("run", "Run job"));
    row->addWidget(button("hold", "Hold"));
    row->addWidget(button("resume", "Resume"));
    connect(buttons_["run"], &QPushButton::clicked, this, &MainWindow::run);
    for (const char *action : {"hold", "resume"})
        connect(buttons_[action], &QPushButton::clicked, this, [this, action] {
            Json data = Json::object();
            data["action"] = action;
            send("/api/command", std::move(data), nullptr);
        });
    progress_ = new QProgressBar;
    column->addWidget(progress_);
    return panel;
}

QMenu *MainWindow::menu(const QString &name) {
    const auto found = menus_.find(name);
    return found != menus_.end() ? found->second : menus_[name] = menuBar()->addMenu("&" + name);
}

void MainWindow::menus() {
    for (const char *name : {"File", "Edit", "Object", "View", "Machine", "Tools", "Help"}) menu(name);
    const auto action = [this](const char *menu, const char *name, const QString &label, const QKeySequence &keys, const std::function<void()> &run) {
        return editor_->add_action(menu, name, label, keys, run);
    };
    const QString filter = "KerfKite projects (*.json)";
    action("File", "new", "&New", QKeySequence::New, [this] {
        if (!may_discard()) return;
        document_.clear();
        file_.clear();
        canvas_->select(-1);
        changed();
        canvas_->fit();
        emit editor_->document_replaced();
    });
    action("File", "open", "&Open…", QKeySequence::Open, [this, filter] {
        if (!may_discard()) return;
        const QString chosen = QFileDialog::getOpenFileName(this, "Open project", QString(), filter);
        if (!chosen.isEmpty()) open(chosen);
    });
    const auto save_as = [this, filter] {
        const QString chosen = QFileDialog::getSaveFileName(this, "Save project", file_.isEmpty() ? suggested_name() : file_, filter);
        return !chosen.isEmpty() && save_to(chosen);
    };
    action("File", "save", "&Save", QKeySequence::Save, [this, save_as] { file_.isEmpty() ? save_as() : save_to(file_); });
    action("File", "save_as", "Save &as…", QKeySequence::SaveAs, save_as);
    menu("File")->addSeparator();
    import_ = menu("File")->addMenu("&Import");
    export_ = menu("File")->addMenu("E&xport");
    menu("File")->addSeparator();
    action("File", "export", "&Export G-code…", QKeySequence("Ctrl+E"), [this] {
        if (!preview_current()) return say("Preview the current drawing first.", true);
        const QString chosen = QFileDialog::getSaveFileName(this, "Export G-code", "job.nc", "G-code (*.nc *.gcode)");
        if (!chosen.isEmpty()) export_to(chosen);
    });
    menu("File")->addSeparator();
    action("File", "quit", "&Quit", QKeySequence::Quit, [this] { close(); });
    kinds_.push_back({"KerfKite project", {"*.json", "*.cncstudio.json"}, [this](const QString &file) {
                          if (may_discard()) open(file);
                      }});
    const auto step = [this](void (Document::*back)()) {
        (document_.*back)();
        canvas_->select(-1);
        changed();
    };
    action("Edit", "undo", "&Undo", QKeySequence::Undo, [step] { step(&Document::undo); });
    action("Edit", "redo", "&Redo", QKeySequence::Redo, [step] { step(&Document::redo); });
    action("View", "fit", "&Fit work area", QKeySequence("Ctrl+0"), [this] { canvas_->fit(); });
    action("View", "preview_action", "&Preview toolpath", QKeySequence("Ctrl+P"), [this] { generate(); });
    action("Help", "about", "&About KerfKite", QKeySequence(), [this] {
        QMessageBox::about(this, "KerfKite",
                           "KerfKite desktop editor, " KERFKITE_VERSION
                           "\n\nIts machine control has been tested against simulated controllers only. Check homing, work zero, hold, resume and stop with "
                           "the tool clear of the work before the first cut.\n\nMIT licence. Uses Qt under the LGPL 3.");
    });
}

// ---- the drawing ---------------------------------------------------------------------------------------------

void MainWindow::say(const QString &text, bool error) {
    statusBar()->setStyleSheet(error ? "color:#b3261e;font-weight:bold" : "");
    statusBar()->showMessage(text);
}

bool MainWindow::act(const std::function<void()> &change) {
    try {
        change();
        changed();
        return true;
    } catch (const std::exception &e) {
        changed();  // the fields go back to what the drawing holds
        say(e.what(), true);
        return false;
    }
}

void MainWindow::changed() {
    canvas_->refresh();
    if (!preview_current()) {
        const bool had = !preview_.is_null();
        preview_ = Json();
        request_ = Json();
        canvas_->show_preview(preview_);
        confirmed_->setChecked(false);
        summary_->setText(document_.objects().empty() ? "" : "Preview the toolpath after editing.");
        if (had) emit editor_->preview_changed();
    }
    named_["undo"]->setEnabled(document_.can_undo());
    named_["redo"]->setEnabled(document_.can_redo());
    const QString name = file_.isEmpty() ? (document_.name().empty() ? "Untitled" : text(document_.name())) : QFileInfo(file_).fileName();
    setWindowTitle(name + "[*] - KerfKite");
    setWindowModified(document_.modified());
    emit editor_->changed();
    emit editor_->selection_changed();
    show_status(status_);
}

bool MainWindow::may_discard() {
    if (!document_.modified()) return true;
    return QMessageBox::question(this, "KerfKite", "This drawing has changes that are not saved. Leave them?", QMessageBox::Discard | QMessageBox::Cancel,
                                 QMessageBox::Cancel) == QMessageBox::Discard;
}

bool MainWindow::open(const QString &name) {
    try {
        return load(read_file(name), name, "Opened " + QFileInfo(name).fileName() + ".");
    } catch (const std::exception &e) {
        say(e.what(), true);
        return false;
    }
}

bool MainWindow::load(const std::string &project, const QString &name, const QString &opened) {
    try {
        document_.load(project);
        if (document_.name().empty() && !name.isEmpty()) {  // a project without a name takes its file's
            Json metadata = document_.metadata();
            metadata["name"] = text(QFileInfo(name).fileName().remove(QRegularExpression("(\\.cncstudio)?\\.json$", QRegularExpression::CaseInsensitiveOption)).left(100));
            document_.set_metadata(std::move(metadata));
            document_.mark_saved();
        }
    } catch (const std::exception &e) {
        say(e.what(), true);
        return false;
    }
    file_ = name;
    canvas_->select(-1);
    changed();
    canvas_->fit();
    emit editor_->document_replaced();
    say(opened);
    return true;
}

QString MainWindow::suggested_name() const {
    const QString name = text(document_.name()).replace(QRegularExpression("[^a-zA-Z0-9._ -]"), "_").trimmed();
    return (name.isEmpty() ? "design" : name) + ".cncstudio.json";
}

bool MainWindow::save_to(const QString &name) {
    try {
        const std::string project = document_.save();
        if (project.size() > 4000000) throw ValueError("This project is larger than the 4 MB a project file may hold. Split the artwork into smaller projects.");
        write_file(name, project);
    } catch (const std::exception &e) {
        say(e.what(), true);
        return false;
    }
    file_ = name;
    document_.mark_saved();
    changed();
    say("Saved " + QFileInfo(name).fileName() + ".");
    return true;
}

bool MainWindow::export_to(const QString &name) {
    if (!preview_current() || !runnable_) {
        say("Preview the current drawing first.", true);
        return false;
    }
    std::string out;
    for (const Json &line : preview_.at("lines")) out += line.get<std::string>() + '\n';
    try {
        write_file(name, out);
    } catch (const std::exception &e) {
        say(e.what(), true);
        return false;
    }
    say("Exported " + QFileInfo(name).fileName() + ".");
    return true;
}

void MainWindow::generate() {
    if (previewing_) return;
    Json request;
    try {
        request = editor_->request();
    } catch (const std::exception &e) {
        return say(e.what(), true);
    }
    const unsigned long long revision = document_.revision();
    previewing_ = true;
    say("Working out the toolpath…");
    workstation_.ask("POST", "/api/generate", request, [this, revision, request](const Json &answer) {
        previewing_ = false;
        if (revision != document_.revision()) return say("The drawing changed meanwhile. Preview it again.");
        if (!answer.contains("lines")) return say(text(string_of(answer, "error")), true);
        show_preview(answer, request, true);
        say("Preview ready.");
    });
}

void MainWindow::show_preview(const Json &result, const Json &request, bool runnable) {
    preview_ = result;
    request_ = request;
    previewed_ = document_.revision();
    runnable_ = runnable;
    confirmed_->setChecked(false);
    canvas_->show_preview(result);
    scrub_->setValue(1000);
    QString words = QString("%1 lines, %2 mm of cutting, about %3 minutes at the set feed.")
                        .arg(result.at("lines").size())
                        .arg(number_of(result, "cut_length"), 0, 'f', 0)
                        .arg(number_of(result, "cut_minutes"), 0, 'f', 1);
    if (result.contains("warnings"))
        for (const Json &warning : result.at("warnings")) words += "\n" + text(warning.get<std::string>());
    summary_->setText(words);
    emit editor_->preview_changed();
    show_status(status_);
}

// ---- the machine ---------------------------------------------------------------------------------------------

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
    if (sending_ > 0) status_["commanding"] = true;
    Allowed can = allowed(status);
    if (sending_ > 0) can.run = false;
    const bool connected = bool_of(status, "connected");
    const std::string state = string_of(status, "state");
    state_->setText(!connected ? "Not connected" : (bool_of(status, "simulated") ? "Simulator: " : "") + text(state));
    position_->setText(connected ? text(position_text(status)) : "");
    const Notice notice = notice_of(status);
    notice_->setVisible(!notice.text.empty());
    notice_->setText(text(notice.text));
    if (notice_->property("error").toBool() != notice.error) {
        notice_->setProperty("error", notice.error);
        notice_->setStyleSheet(notice_->styleSheet());  // read again
    }
    buttons_["run"]->setEnabled(can.run && preview_current() && runnable_ && confirmed_->isChecked());
    buttons_["hold"]->setEnabled(can.hold);
    buttons_["resume"]->setEnabled(can.resume);
    buttons_["stop"]->setEnabled(can.reset);
    buttons_["export_gcode"]->setEnabled(preview_current() && runnable_);
    progress_->setValue(connected ? static_cast<int>(number_of(status, "progress")) : 0);
    const auto work = status.find("work_position"), reported = status.find("position");
    canvas_->show_machine(!connected ? Json()
                          : work != status.end() && work->is_object() ? *work
                          : reported != status.end() && reported->is_object() && string_of(*reported, "basis") != "MPos" ? *reported
                                                                                                                         : Json());
    // What stands in the way stays in the panel. The message line says it once, and is then free for the answers.
    const std::string error = string_of(status, "error");
    if (!error.empty() && error != shown_error_) say(text(error), true);
    else if (error.empty() && !shown_error_.empty() && statusBar()->currentMessage() == text(shown_error_)) say(QString());
    shown_error_ = error;
    const long long notices = static_cast<long long>(number_of(status, "notices"));
    if (notices > shown_notices_ && !string_of(status, "notice").empty()) say("The controller refused the command: " + text(string_of(status, "notice")), true);
    shown_notices_ = notices;
    emit editor_->status_changed();
}

void MainWindow::send(const char *path, Json data, const std::function<void(const Json &)> &sent) {
    ++sending_;
    // What needs an idle machine waits: a second press does not add up unseen. The parts see it as "commanding".
    show_status(Json(status_));
    workstation_.command(path, std::move(data), [this, sent](const Json &answer) {
        --sending_;
        if (answer.contains("error")) say(text(string_of(answer, "error")), true);
        else if (sent) sent(answer);
        poll();
    });
}

void MainWindow::run() {
    if (!preview_current() || !runnable_) return say("Preview the current drawing first.", true);
    Json data = Json::object();
    try {
        for (const auto &options : run_options_) {
            const Json more = options(preview_);
            if (more.is_object())
                for (const auto &item : more.items()) data[item.key()] = item.value();
        }
    } catch (const std::exception &e) {
        return say(e.what(), true);
    }
    data["project"] = request_;
    data["confirmed"] = confirmed_->isChecked();
    confirmed_->setChecked(false);  // for this job only
    send("/api/run", std::move(data), [this](const Json &answer) { say("Job sent: " + QString::number(static_cast<long long>(number_of(answer, "lines"))) + " lines."); });
}

void MainWindow::keyPressEvent(QKeyEvent *event) {
    if (event->key() == Qt::Key_Escape && bool_of(status_, "active")) {
        emit buttons_["stop"]->pressed();
        return;
    }
    QMainWindow::keyPressEvent(event);
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event) {
    if (event->mimeData()->hasUrls()) event->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent *event) {
    const QList<QUrl> files = event->mimeData()->urls();
    if (files.size() != 1 || !files.first().isLocalFile()) return say("Drop one file at a time.", true);
    editor_->open_file(files.first().toLocalFile());
}

void MainWindow::closeEvent(QCloseEvent *event) {
    if (bool_of(status_, "active") && !leaving_) {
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
