#include "main_window.hpp"

#include <QAbstractSpinBox>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QBoxLayout>
#include <QButtonGroup>
#include <QCheckBox>
#include <QCloseEvent>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QUrl>
#include <algorithm>
#include <cmath>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScrollArea>
#include <QSlider>
#include <QSplitter>
#include <QStatusBar>
#include <QStyle>
#include <QStyleHints>
#include <QTimer>
#include <QToolButton>

#include "kerfkite/errors.hpp"
#include "machine_view.hpp"
#include "side_panel.hpp"

// Outside every namespace, as Qt asks: the program's icon and guides are in a static library.
static void load_files() { Q_INIT_RESOURCE(kerfkite_files); }

namespace kerfkite {
namespace desktop {

QString text(const std::string &value) { return QString::fromStdString(value); }
std::string text(const QString &value) { return value.toStdString(); }

QString cutter_warning(const Json &job) {
    QString out;
    if (const auto list = job.is_object() ? job.find("cutter_warnings") : job.end(); job.is_object() && list != job.end())
        for (const Json &warning : *list) out += " " + text(warning.get<std::string>());
    return out;
}

bool cutter_agreed(Editor &editor, const Json &job, Json &word) {
    if (!bool_of(job, "cuts_too_deep")) return true;
    if (!editor.ask_yes(cutter_warning(job).trimmed() + "\n\nCut it with this cutter all the same?")) {
        editor.say("Nothing was sent." + cutter_warning(job), true);
        return false;
    }
    word = true;
    return true;
}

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
    if (!write_whole(file, bytes))
        throw ValueError("The file could not be saved: " + text(file.errorString()));
}

static QByteArray fingerprint(const std::string &bytes) {
    return QCryptographicHash::hash(QByteArray::fromRawData(bytes.data(), static_cast<qsizetype>(bytes.size())), QCryptographicHash::Sha256);
}

// A number or a line of text tells of itself when the keyboard leaves its field. A shortcut does not take it away, nor does
// closing the window, nor a button on a Mac.
static void take_typed() {
    if (auto *field = qobject_cast<QAbstractSpinBox *>(QApplication::focusWidget())) field->interpretText();
    else if (auto *line = qobject_cast<QLineEdit *>(QApplication::focusWidget()); line && line->isModified() && line->hasAcceptableInput()) emit line->editingFinished();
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
    Json run_request() const override {
        if (!w_.preview_current() || !w_.runnable_) throw ValueError("Preview the current drawing first.");
        Json data = Json::object();
        for (const auto &options : w_.run_options_) {
            const Json more = options(w_.preview_);
            if (more.is_object())
                for (const auto &item : more.items()) data[item.key()] = item.value();
        }
        data["project"] = w_.request_;
        return data;
    }
    void command(const char *path, Json data, const std::function<void(const Json &)> &done, const std::function<void(const Json &)> &refused) override {
        w_.send(path, std::move(data), done, refused);
    }
    void add_section(Tab tab, const QString &title, QWidget *content, bool open) override {
        auto *section = new Section(title, content, open);
        (w_.left_->has(tab) ? w_.left_ : w_.right_)->add_section(tab, section);
        w_.sections_[title] = {tab, section};
        w_.section_names_ << title;
    }
    void show_section(const QString &title) override {
        const auto found = w_.sections_.find(title);
        if (found == w_.sections_.end()) return;
        (w_.left_->has(found->second.first) ? w_.left_ : w_.right_)->show_section(found->second.first, found->second.second);
    }
    QAction *add_action(const QString &menu, const char *name, const QString &label, const QKeySequence &keys, const std::function<void()> &run) override {
        QAction *made = w_.menu(menu)->addAction(label);
        made->setObjectName(name);
        made->setShortcut(keys);
        connect(made, &QAction::triggered, &w_, [this, run] {
            w_.settle();
            run();
        });
        w_.named_[name] = made;
        w_.actions_.push_back(made);
        return made;
    }
    const std::vector<QAction *> &actions() const override { return w_.actions_; }
    QStringList sections() const override { return w_.section_names_; }
    void add_draft(std::function<QString()> unsaved) override { w_.drafts_.push_back(std::move(unsaved)); }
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
    load_files();
    editor_ = std::make_unique<Host>(*this);
    setWindowIcon(QIcon(":/kerfkite/icon.png"));
    setAcceptDrops(true);
    left_ = new SidePanel(false);
    left_->setObjectName("design_tabs");
    for (const auto &[tab, name] : {std::pair{Tab::Design, "Design"}, {Tab::Solid, "3D CAD"}, {Tab::Properties, "Properties"}, {Tab::Layers, "Layers"},
                                    {Tab::Text, "Text"}, {Tab::Images, "Images"}, {Tab::Templates, "Templates"}, {Tab::Projects, "Projects"}, {Tab::Objects, "Objects"}})
        left_->add_tab(tab, name);
    right_ = new SidePanel(true);
    right_->setObjectName("machine_tabs");
    for (const auto &[tab, name] : {std::pair{Tab::Cam, "CAM"}, {Tab::Relief, "3D relief"}, {Tab::Rotary, "Rotary"}, {Tab::Control, "Control"}, {Tab::Quote, "Quote"}})
        right_->add_tab(tab, name);
    auto *right = new QWidget;
    auto *column = new QVBoxLayout(right);
    column->setContentsMargins(0, 0, 0, 0);
    column->addWidget(machine_bar());
    column->addWidget(right_, 1);
    split_ = new QSplitter;
    split_->addWidget(left_);
    split_->addWidget(workspace());
    split_->addWidget(right);
    split_->setStretchFactor(1, 1);
    split_->setSizes({380, 640, 400});
    split_->setChildrenCollapsible(false);
    setCentralWidget(split_);
    pointer_ = new QLabel;
    statusBar()->addPermanentWidget(pointer_);
    menus();
    set_colours();
    add_drawing(*editor_);
    add_artwork(*editor_);
    add_files(*editor_);
    add_machining(*editor_);
    add_surfaces(*editor_);
    add_solid(*editor_);
    add_machine(*editor_);
    add_workbench(*editor_);
    connect_parts(*editor_);
    add_appearance();

    connect(canvas_, &Canvas::picked, this, [this](int) { emit editor_->selection_changed(); });
    connect(canvas_, &Canvas::pointed, this, [this](double x, double y) { pointer_->setText(QString("X %1  Y %2 mm").arg(x, 0, 'f', 1).arg(y, 0, 'f', 1)); });
    timer_ = new QTimer(this);
    connect(timer_, &QTimer::timeout, this, &MainWindow::poll);
    timer_->start(250);
    changed();
    emit editor_->document_replaced();
    show_status(Json::object());
    say("Draw a shape or open a project.");
    qApp->installEventFilter(this);
}

MainWindow::~MainWindow() {
    qApp->removeEventFilter(this);
    hide();  // while everything that hears of it is still there
}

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
    row->setContentsMargins(4, 0, 4, 0);
    row->setSpacing(4);
    column->addLayout(row);
    row->addWidget(button("preview", "Preview toolpath"));
    connect(buttons_["preview"], &QPushButton::clicked, this, &MainWindow::generate);
    row->addWidget(button("export_gcode", "Export G-code…"));
    connect(buttons_["export_gcode"], &QPushButton::clicked, this, [this] { named_["export"]->trigger(); });
    scrub_ = new QSlider(Qt::Horizontal);
    scrub_->setObjectName("scrub");
    scrub_->setAccessibleName("How much of the cut is shown");
    scrub_->setToolTip("How much of the cut is shown");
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
    panel->setObjectName("machine_bar");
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
    connect(buttons_["stop"], &QPushButton::pressed, this, &MainWindow::stop);  // when it is pressed, not when it is let go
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
    recent_ = menu("File")->addMenu("Open &recent");
    recent_->setObjectName("recent");
    connect(recent_, &QMenu::aboutToShow, this, &MainWindow::fill_recent);
    const auto save_as = [this, filter] {
        const QString chosen = QFileDialog::getSaveFileName(this, "Save project", file_.isEmpty() ? suggested_name() : file_, filter);
        return !chosen.isEmpty() && save_to(chosen);
    };
    action("File", "save", "&Save", QKeySequence::Save, [this, save_as] {
        if (file_.isEmpty()) return void(save_as());
        if (!changed_elsewhere() || editor_->ask_yes(QFileInfo(file_).fileName() + " was changed by another program since it was opened or saved here. Save over it?")) save_to(file_);
    });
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
    // For a narrow screen. The machine's side stays: STOP is on it.
    auto *beside = action("View", "design_panel", "Show the &design tabs", QKeySequence(Qt::Key_F9), [this] { left_->setVisible(named_["design_panel"]->isChecked()); });
    beside->setCheckable(true);
    beside->setChecked(true);
    connect(left_, &SidePanel::shown_or_hidden, beside, [this, beside] { beside->setChecked(!left_->isHidden()); });
    action("View", "preview_action", "&Preview toolpath", QKeySequence("Ctrl+P"), [this] { generate(); });
    // The choice "Physical machine access" of the launcher that starts the web editor: made anew at every start, never kept.
    if (!workstation_.hardware() && !workstation_.alone()) {
        action("Machine", "real_machine", "Use a &real machine...", QKeySequence(), [this] { use_real_machine(); });
        menu("Machine")->addSeparator();
    }
    action("Help", "about", "&About KerfKite", QKeySequence(), [this] {
        QMessageBox::about(this, "KerfKite",
                           "KerfKite desktop editor, " KERFKITE_VERSION
                           "\n\nIts machine control has been tested against simulated controllers only. Check homing, work zero, hold, resume and stop with "
                           "the tool clear of the work before the first cut.\n\nMIT licence. Uses Qt under the LGPL 3.");
    });
}

// ---- the drawing ---------------------------------------------------------------------------------------------

void MainWindow::say(const QString &text, bool error) {
    statusBar()->setStyleSheet(error ? dark_ > 0 ? "color:#ff9a8f;font-weight:bold" : "color:#b3261e;font-weight:bold" : "");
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
    setWindowTitle(name + "[*] - " + program_);
    setWindowModified(document_.modified());
    emit editor_->changed();
    emit editor_->selection_changed();
    show_status(status_);
}

// Before the drawing is used, saved or left.
void MainWindow::settle() {
    take_typed();
    emit editor_->settling();
}

bool MainWindow::may_discard() {
    if (!document_.modified()) return true;
    return QMessageBox::question(this, "KerfKite", "This drawing has changes that are not saved. Leave them?", QMessageBox::Discard | QMessageBox::Cancel,
                                 QMessageBox::Cancel) == QMessageBox::Discard;
}

// Another window, or a folder that is kept the same on two computers, may have put other work in the project's file.
bool MainWindow::changed_elsewhere() const {
    QFile file(file_);
    return file.open(QIODevice::ReadOnly) && fingerprint(file.readAll().toStdString()) != on_disk_;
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
    on_disk_ = fingerprint(project);
    canvas_->select(-1);
    changed();
    canvas_->fit();
    emit editor_->document_replaced();
    if (!name.isEmpty()) remember(name);
    say(opened);
    return true;
}

QString MainWindow::suggested_name() const {
    const QString name = text(document_.name()).replace(QRegularExpression("[^a-zA-Z0-9._ -]"), "_").trimmed();
    return (name.isEmpty() ? "design" : name) + ".cncstudio.json";
}

bool MainWindow::save_to(const QString &name) {
    settle();
    try {
        const std::string project = document_.save();
        if (project.size() > 4000000) throw ValueError("This project is larger than the 4 MB a project file may hold. Split the artwork into smaller projects.");
        write_file(name, project);
        on_disk_ = fingerprint(project);
    } catch (const std::exception &e) {
        say(e.what(), true);
        return false;
    }
    file_ = name;
    document_.mark_saved();
    changed();
    remember(name);
    say("Saved " + QFileInfo(name).fileName() + ".");
    return true;
}

bool MainWindow::export_to(const QString &name) {
    settle();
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
    say("Exported " + QFileInfo(name).fileName() + "." + cutter_warning(preview_), bool_of(preview_, "cuts_too_deep"));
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
        say("Preview ready." + cutter_warning(answer), bool_of(answer, "cuts_too_deep"));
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
    // The operator's word is for the machine as it was: not for one that was connected since, or lost its work zero.
    const auto gone = [](const Json &now, const Json &before) {
        return bool_of(before, "connected") != bool_of(now, "connected") || number_of(now, "connections") != number_of(before, "connections") || (bool_of(now, "position_lost") && !bool_of(before, "position_lost"));
    };
    if (gone(status, status_)) withdraw();
    status_ = status;
    if (sending_ > 0) status_["commanding"] = true;
    Allowed can = allowed(status);
    // A program is for one kind of controller. The workstation refuses another; so does the button.
    if (sending_ > 0 || string_of(status, "protocol", "grbl") != string_of(document_.settings(), "protocol")) can.run = false;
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
    if (!error.empty() && error != shown_error_) {
        // An answer that already names it, "The macro stopped: ALARM:1 ...", says more and stays.
        if (!statusBar()->currentMessage().contains(text(error))) say(text(error), true);
    }
    if (error.empty() && !shown_error_.empty() && statusBar()->currentMessage() == text(shown_error_)) say(QString());
    shown_error_ = error;
    const long long notices = static_cast<long long>(number_of(status, "notices"));
    if (notices > shown_notices_ && !string_of(status, "notice").empty()) say("The controller refused the command: " + text(string_of(status, "notice")), true);
    shown_notices_ = notices;
    stop_within_reach();
    emit editor_->status_changed();
}

void MainWindow::send(const char *path, Json data, const std::function<void(const Json &)> &sent, const std::function<void(const Json &)> &refused) {
    ++sending_;
    if (std::string(path) == "/api/run") withdraw();
    // What needs an idle machine waits: a second press does not add up unseen. The parts see it as "commanding".
    show_status(Json(status_));
    workstation_.command(path, std::move(data), [this, sent, refused](const Json &answer) {
        --sending_;
        if (answer.contains("error")) {
            say(text(string_of(answer, "error")), true);
            if (refused) refused(answer);
        } else if (sent) {
            sent(answer);
        }
        poll();
    });
}

// What the operator has said of the machine as it stands: another controller, a lost position or a job makes it untrue.
void MainWindow::withdraw() {
    for (const char *name : {"confirmed", "setupProbeConfirmed", "levelConfirmed", "rotaryConfirmed"})
        if (auto *said = findChild<QCheckBox *>(name)) said->setChecked(false);
}

void MainWindow::stop() {
    say("Stop sent.");
    workstation_.stop([this](const Json &answer) {
        if (answer.contains("error")) say(text(string_of(answer, "error")) + " Use the machine's own stop.", true);
    });
}

void MainWindow::stop_within_reach() {
    const Allowed can = allowed(status_);
    const bool moving = can.reset && (bool_of(status_, "commanding") || can.hold || can.resume || bool_of(status_, "active"));
    // The desktop's own file dialogs can shut every window out. While the machine moves Qt's are used, which do not.
    static const bool always = QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
    if (!always) QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, moving);
    QWidget *dialog = moving && isVisible() && !isMinimized() ? QApplication::activeModalWidget() : nullptr;
    if (stop_above_ && stop_above_->parentWidget() != dialog) stop_above_->hide(), stop_above_->deleteLater(), stop_above_ = nullptr;
    if (!dialog) return;
    if (!stop_above_) {
        // The dialog's own window: any other would be shut out as this one is.
        stop_above_ = new QPushButton("STOP", dialog);
        stop_above_->setWindowFlags(Qt::ToolTip | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus);
        stop_above_->setAttribute(Qt::WA_ShowWithoutActivating);
        stop_above_->setObjectName("stop_above");
        stop_above_->setAccessibleName("Stop the machine");
        stop_above_->setStyleSheet("background:#b3261e;color:white;font-weight:bold;padding:10px");
        stop_above_->setAutoDefault(false);
        connect(stop_above_, &QPushButton::pressed, this, &MainWindow::stop);
    }
    // Where STOP is.
    const QRect place(buttons_["stop"]->mapToGlobal(QPoint(0, 0)), buttons_["stop"]->size());
    if (stop_above_->geometry() != place) stop_above_->setGeometry(place);
    if (!stop_above_->isVisible()) stop_above_->show();
}

void MainWindow::use_real_machine() {
    if (workstation_.hardware() || workstation_.alone()) return;
    if (bool_of(status_, "active") || bool_of(status_, "commanding")) return say("Stop the machine first.", true);
    if (!editor_->ask_yes("Use a real machine until you close the program?\n\nKerfKite starts again and then lists the computer's USB ports. Go on only when the machine is set up "
                          "and you will stay with it while it runs.\n\nMachine control has been tested against simulated controllers only. The first time, keep the tool clear of the "
                          "work and check homing, work zero, hold, resume and stop."))
        return;
    again_with_ports_ = close();
}

void MainWindow::run() {
    Json data, word;
    if (preview_current() && !cutter_agreed(*editor_, preview_, word)) return;
    try {
        data = editor_->run_request();
    } catch (const std::exception &e) {
        return say(e.what(), true);
    }
    if (!word.is_null()) data["cutter_confirmed"] = word;
    data["confirmed"] = confirmed_->isChecked();
    confirmed_->setChecked(false);  // for this job only
    send("/api/run", std::move(data), [this](const Json &answer) { say("Job sent: " + QString::number(static_cast<long long>(number_of(answer, "lines"))) + " lines."); });
}

// Tab goes as the eye does: the design tabs, the drawing, what is under it, then the machine's side. Of a row of tabs
// it stops at the one in front; the arrow keys go on from there.
bool MainWindow::focusNextPrevChild(bool next) {
    if (QGuiApplication::styleHints()->tabFocusBehavior() != Qt::TabFocusAllControls) return QMainWindow::focusNextPrevChild(next);
    std::vector<QWidget *> places[4];
    QWidget *each = this;
    while ((each = each->nextInFocusChain()) != this) {
        if (!each->isVisibleTo(this) || !each->isEnabled() || each->focusProxy()) continue;
        const auto *press = qobject_cast<QAbstractButton *>(each);
        const bool one_of_many = press && press->group() && press->group()->exclusive();
        if (one_of_many ? !press->isChecked() : (each->focusPolicy() & Qt::TabFocus) != Qt::TabFocus) continue;
        const QWidget *column = each;
        while (column && column->parentWidget() != split_) column = column->parentWidget();
        const int at = column ? split_->indexOf(const_cast<QWidget *>(column)) : -1;
        places[at < 0 || at > 2 ? 2 : at == 2 ? 3 : at].push_back(each);
    }
    std::vector<QWidget *> stops;
    for (const auto &place : places) stops.insert(stops.end(), place.begin(), place.end());
    const auto now = std::find(stops.begin(), stops.end(), focusWidget());
    if (stops.empty() || now == stops.end()) return QMainWindow::focusNextPrevChild(next);
    const size_t count = stops.size();
    QWidget *to = stops[(static_cast<size_t>(now - stops.begin()) + (next ? 1 : count - 1)) % count];
    to->setFocus(next ? Qt::TabFocusReason : Qt::BacktabFocusReason);
    for (QWidget *up = to->parentWidget(); up; up = up->parentWidget())
        if (auto *area = qobject_cast<QScrollArea *>(up)) area->ensureWidgetVisible(to, 10, 30);
    return true;
}

// Heard before whatever has the keyboard: no tool, field, menu or dialog can keep it. In this window the key then goes
// on, and also ends the tool or the drag it would have ended. A dialog stays as it is until the machine has stopped.
bool MainWindow::eventFilter(QObject *watched, QEvent *event) {
    if (event->type() == QEvent::MouseButtonPress && watched != buttons_["stop"] && qobject_cast<QAbstractButton *>(watched)) take_typed();
    if (event->type() != QEvent::KeyPress || static_cast<QKeyEvent *>(event)->key() != Qt::Key_Escape) return QMainWindow::eventFilter(watched, event);
    auto *widget = qobject_cast<QWidget *>(watched);
    // Also before the machine has said that it runs: "commanding" stays until the first status after the answer.
    const bool runs = bool_of(status_, "active") || (bool_of(status_, "commanding") && bool_of(status_, "connected"));
    if (!widget || !(escaping_ || runs)) return false;
    if (!escaping_) {  // once for a press, which goes from a widget to those around it
        escaping_ = true;
        QTimer::singleShot(0, this, [this] { escaping_ = false; });
        emit buttons_["stop"]->pressed();
    }
    if (!qobject_cast<QDialog *>(widget->window())) return false;
    event->accept();
    return true;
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
    if (leaving_) return event->accept();
    settle();
    if (!may_discard()) return event->ignore();
    QStringList drafts;
    for (const auto &unsaved : drafts_)
        if (const QString name = unsaved(); !name.isEmpty()) drafts << name;
    if (!drafts.isEmpty() && QMessageBox::question(this, "KerfKite", drafts.join(" and ") + (drafts.size() > 1 ? " have" : " has") + " edits that are not saved. Leave them?",
                                                   QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Discard)
        return event->ignore();
    // The machine last: with a yes to this it stops at once, whatever other window is still open.
    const bool running = bool_of(status_, "active") || (bool_of(status_, "commanding") && bool_of(status_, "connected"));
    if (running &&
        QMessageBox::warning(this, "KerfKite", "A job is running. Stop it and quit?", QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
        return event->ignore();
    if (running) workstation_.stop(nullptr);
    leaving_ = true;
    emit editor_->leaving();
    timer_->stop();
    save_layout();
    event->accept();
    QMetaObject::invokeMethod(qApp, &QCoreApplication::quit, Qt::QueuedConnection);
}

// ---- the window itself -----------------------------------------------------------------------------------------

void MainWindow::set_program(const QString &name) {
    program_ = name;
    changed();
}

void MainWindow::save_layout() {
    Json kept = store_.read("window");
    if (!kept.is_object()) kept = Json::object();
    kept["geometry"] = saveGeometry().toBase64().toStdString();
    kept["columns"] = split_->saveState().toBase64().toStdString();
    kept["tabs"] = Json::array({Json(text(left_->shown())), Json(text(right_->shown()))});
    try {
        store_.write("window", kept);
    } catch (const std::exception &) {  // it opens as new the next time
    }
}

void MainWindow::restore_layout() {
    const Json kept = store_.read("window");
    const auto bytes = [&](const char *name) { return QByteArray::fromBase64(QByteArray::fromStdString(string_of(kept, name))); };
    if (kept.is_object() && kept.contains("geometry")) restoreGeometry(bytes("geometry"));
    if (kept.is_object() && kept.contains("columns")) split_->restoreState(bytes("columns"));
    if (kept.is_object() && kept.contains("tabs") && kept.at("tabs").is_array())
        for (const Json &name : kept.at("tabs"))
            if (auto *button = name.is_string() ? findChild<QToolButton *>(text(name.get<std::string>())) : nullptr) button->click();
    show_appearance(text(string_of(kept, "appearance", "system")));
}

void MainWindow::fill_recent() {
    recent_->clear();
    const Json kept = store_.read("recent-projects");
    if (kept.is_array())
        for (const Json &each : kept) {
            if (!each.is_string()) continue;
            const QString file = text(each.get<std::string>());
            QAction *made = recent_->addAction(QFileInfo(file).fileName().replace("&", "&&") + "   " + QDir::toNativeSeparators(QFileInfo(file).path()).replace("&", "&&"));
            made->setEnabled(QFileInfo::exists(file));
            connect(made, &QAction::triggered, this, [this, file] {
                if (may_discard()) open(file);
            });
        }
    if (recent_->isEmpty()) {
        recent_->addAction("No projects yet")->setEnabled(false);
        return;
    }
    recent_->addSeparator();
    connect(recent_->addAction("Clear this list"), &QAction::triggered, this, [this] { store_.remove("recent-projects"); });
}

void MainWindow::remember(const QString &name) {
    const std::string file = text(QFileInfo(name).absoluteFilePath());
    const Json before = store_.read("recent-projects");
    Json kept = Json::array({Json(file)});
    if (before.is_array())
        for (const Json &each : before)
            if (each != Json(file) && kept.size() < 10) kept.push_back(each);
    if (kept == before) return;
    try {
        store_.write("recent-projects", kept);
    } catch (const std::exception &) {  // the list is only a convenience
    }
}

void MainWindow::add_appearance() {
    menu("View")->addSeparator();
    auto *look = menu("View")->addMenu("&Appearance");
    auto *group = new QActionGroup(this);
    for (const auto &[wanted, label] : {std::pair{"system", "&Follow the system"}, {"light", "&Light"}, {"dark", "&Dark"}}) {
        QAction *made = editor_->add_action("View", (std::string("appearance_") + wanted).c_str(), label, QKeySequence(), [this, wanted = QString(wanted)] { set_appearance(wanted); });
        made->setCheckable(true);
        menu("View")->removeAction(made);
        look->addAction(made);
        group->addAction(made);
    }
    named_["appearance_system"]->setChecked(true);
}

void MainWindow::set_appearance(const QString &wanted) {
    show_appearance(wanted);
    Json kept = store_.read("window");
    if (!kept.is_object()) kept = Json::object();
    kept["appearance"] = text(wanted);
    try {
        store_.write("window", kept);
    } catch (const std::exception &e) {
        say(e.what(), true);
    }
}

void MainWindow::show_appearance(const QString &wanted) {
    static const QString own = QApplication::style()->objectName();  // the desktop's style, before any other was asked for
    const auto action = named_.find("appearance_" + text(wanted));
    if (action == named_.end()) return;
    action->second->setChecked(true);
    if (wanted == look_) return;
    look_ = wanted;
    if (wanted == "system") {
        QApplication::setStyle(own);
        QApplication::setPalette(QPalette());
    } else {
        QApplication::setStyle("fusion");
        const bool dark = wanted == "dark";
        QPalette colours(QColor(dark ? "#323a40" : "#e8edf0"), QColor(dark ? "#23292d" : "#f3f6f8"));
        const std::pair<QPalette::ColorRole, const char *> roles[] = {
            {QPalette::WindowText, dark ? "#e6ecef" : "#1b2a33"}, {QPalette::Text, dark ? "#e6ecef" : "#1b2a33"},      {QPalette::ButtonText, dark ? "#e6ecef" : "#1b2a33"},
            {QPalette::Base, dark ? "#1b2023" : "#ffffff"},       {QPalette::AlternateBase, dark ? "#2b3338" : "#e9eff2"}, {QPalette::ToolTipBase, dark ? "#323a40" : "#ffffff"},
            {QPalette::ToolTipText, dark ? "#e6ecef" : "#1b2a33"}, {QPalette::Highlight, "#176a9a"},                       {QPalette::HighlightedText, "#ffffff"},
            {QPalette::Link, dark ? "#7cc4ea" : "#176a9a"},       {QPalette::LinkVisited, dark ? "#b9a6e8" : "#5b4796"},   {QPalette::PlaceholderText, dark ? "#93a3ab" : "#66757d"}};
        for (const auto &role : roles) colours.setColor(role.first, QColor(role.second));
        for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) colours.setColor(QPalette::Disabled, role, QColor(dark ? "#7f8d95" : "#8d999f"));
        QApplication::setPalette(colours);
    }
    set_colours();
}

void MainWindow::set_colours() {
    const int dark = QApplication::palette().color(QPalette::Window).lightness() < 128;
    if (dark == dark_) return;
    dark_ = dark;
    const auto either = [&](const char *light, const char *dark_one) { return QString(dark ? dark_one : light); };
    const QString warm = either("background:#fff5e6;border:1px solid #e5c08d;color:#6b4410", "background:#43361f;border:1px solid #8a6b36;color:#f5dcae"),
                  red = either("background:#fdeeee;border:1px solid #dcb5b5;color:#8a2323", "background:#4a2b29;border:1px solid #8f5450;color:#ffc9c2"),
                  green = either("background:#e8f4ee;border:1px solid #9cc8b2;color:#1d4a34", "background:#203b2f;border:1px solid #4b8066;color:#c4ead6");
    QString sheet = "QLabel#notice{padding:8px;border-radius:4px;" + warm + "}QLabel#notice[error=\"true\"]{" + red + "}"
                    "QPushButton#stop{background:#b3261e;color:white;font-weight:bold;padding:10px;border-radius:4px}"
                    "QPushButton#stop:disabled{" + either("background:#d9c3c1;color:#6f5653", "background:#4a3533;color:#b59a97") + "}"
                    "QLabel[error=\"true\"]{color:" + either("#b3261e", "#ff9a8f") + "}QLabel[hint=\"true\"]{color:" + either("#4a5a62", "#a9bac2") + "}"
                    "QLabel[caution=\"true\"]{color:" + either("#8a4b10", "#ecb873") + "}"
                    "QLabel[heading=\"true\"]{font-weight:bold;padding-top:6px;color:" + either("#4a5a62", "#a9bac2") + "}"
                    "QLabel#costResult{padding:8px;border-radius:4px;" + either("background:#eaf0f4;color:#1f343d", "background:#2f3d45;color:#e3edf1") + "}";
    for (const auto &[status, look] : {std::pair{"avoid", red}, {"conditional", warm}, {"candidate", green}})
        sheet += QString("QFrame#guide-verdict[status=\"%1\"]{border-radius:4px;%2}QFrame#guide-verdict[status=\"%1\"] QLabel{%3}")
                     .arg(status, look, look.mid(look.lastIndexOf("color:")));
    // A box to tick has to be seen: the style's own outline is lost on a dark window.
    if (dark)
        for (const char *kind : {"QCheckBox", "QGroupBox", "QListView", "QTreeView"})
            sheet += QString("%1::indicator{width:14px;height:14px;border:1px solid #9fb1ba;border-radius:3px;background:#161a1d}"
                             "%1::indicator:checked{background:#176a9a;image:url(:/kerfkite/check.png)}%1::indicator:disabled{border-color:#5d6a71}")
                         .arg(kind);
    setStyleSheet(sheet);
}

void MainWindow::changeEvent(QEvent *event) {
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::PaletteChange && editor_) set_colours();
}

}  // namespace desktop
}  // namespace kerfkite
