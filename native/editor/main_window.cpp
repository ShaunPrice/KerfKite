#include "main_window.hpp"

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QMenu>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStatusBar>
#include <QThread>
#include <QTreeWidget>

#include <algorithm>
#include <cmath>
#include <limits>

#include "canvas.hpp"

namespace kerfkite::editor {
namespace {

constexpr size_t UNDO_LIMIT = 100;

QString text(const std::string &s) { return QString::fromStdString(s); }

QIcon swatch(const std::string &color) {
    QPixmap pixmap(14, 14);
    pixmap.fill(Qt::transparent);
    QPainter g(&pixmap);
    g.setRenderHint(QPainter::Antialiasing);
    g.setBrush(QColor(text(color)));
    g.setPen(QPen(QColor(0, 0, 0, 90), 1));
    g.drawRoundedRect(QRectF(1, 1, 12, 12), 3, 3);
    return QIcon(pixmap);
}

// The project file's name as the web editor offers it: the project name with only safe characters.
QString file_name_for(const std::string &name) {
    QString out;
    for (const QChar c : text(name))
        out += (c.isLetterOrNumber() && c.unicode() < 128) || c == '.' || c == '_' || c == ' ' || c == '-' ? c : QChar('_');
    return out + QStringLiteral(".cncstudio.json");
}

// A menu entry with a shortcut, in a form every Qt 6 release accepts.
template <typename Slot>
QAction *entry(QMenu *menu, const QString &label, const QKeySequence &shortcut, QObject *context, Slot slot) {
    QAction *action = menu->addAction(label);
    action->setShortcut(shortcut);
    QObject::connect(action, &QAction::triggered, context, slot);
    return action;
}

}  // namespace

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent), document_(Document::blank()) {
    canvas_ = new Canvas(this);
    setCentralWidget(canvas_);
    cursor_ = new QLabel(this);
    job_ = new QLabel(this);
    statusBar()->addWidget(cursor_);
    statusBar()->addPermanentWidget(job_);
    build_panels();
    build_menus();
    connect(canvas_, &Canvas::selection_changed, this, [this](int index) { select(index); });
    connect(canvas_, &Canvas::cursor_moved, this, [this](double x, double y) {
        cursor_->setText(tr("X %1  Y %2 mm").arg(x, 0, 'f', 2).arg(y, 0, 'f', 2));
    });
    resize(1280, 800);
    refresh();
}

MainWindow::~MainWindow() {
    if (worker_) worker_->wait();
}

void MainWindow::build_menus() {
    QMenu *file = menuBar()->addMenu(tr("&File"));
    entry(file, tr("&New project"), QKeySequence::New, this, [this] { new_project(); });
    entry(file, tr("&Open\xE2\x80\xA6"), QKeySequence::Open, this, [this] { open_project(); });
    file->addSeparator();
    entry(file, tr("&Save"), QKeySequence::Save, this, [this] { save(); });
    entry(file, tr("Save &as\xE2\x80\xA6"), QKeySequence::SaveAs, this, [this] { save_as(); });
    file->addSeparator();
    entry(file, tr("&Export G-code\xE2\x80\xA6"), QKeySequence(tr("Ctrl+E")), this, [this] { export_program(); });
    file->addSeparator();
    entry(file, tr("&Quit"), QKeySequence::Quit, this, [this] { close(); });

    QMenu *edit_menu = menuBar()->addMenu(tr("&Edit"));
    undo_action_ = entry(edit_menu, tr("&Undo"), QKeySequence::Undo, this, [this] { undo(); });
    redo_action_ = entry(edit_menu, tr("&Redo"), QKeySequence::Redo, this, [this] { redo(); });
    edit_menu->addSeparator();
    rename_action_ = entry(edit_menu, tr("Re&name object\xE2\x80\xA6"), QKeySequence(Qt::Key_F2), this, [this] { rename_selected(); });
    move_action_ = entry(edit_menu, tr("&Move object\xE2\x80\xA6"), QKeySequence(tr("Ctrl+M")), this, [this] { move_selected(); });
    delete_action_ = entry(edit_menu, tr("&Delete object"), QKeySequence::Delete, this, [this] { delete_selected(); });
    edit_menu->addSeparator();
    entry(edit_menu, tr("Project &name\xE2\x80\xA6"), QKeySequence(), this, [this] {
        bool ok = false;
        const QString name = QInputDialog::getText(this, tr("Project name"), tr("Name"), QLineEdit::Normal,
                                                   text(document_.name()), &ok);
        if (ok) edit([&] { document_.set_name(name.toStdString()); });
    });

    QMenu *view = menuBar()->addMenu(tr("&View"));
    entry(view, tr("&Fit to window"), QKeySequence(tr("Ctrl+0")), this, [this] { canvas_->fit(); });
    preview_action_ = view->addAction(tr("Show &toolpath"));
    preview_action_->setCheckable(true);
    preview_action_->setChecked(true);
    preview_action_->setShortcut(QKeySequence(tr("Ctrl+T")));
    connect(preview_action_, &QAction::toggled, canvas_, &Canvas::set_show_preview);
    view->addSeparator();
    for (QDockWidget *dock : findChildren<QDockWidget *>()) view->addAction(dock->toggleViewAction());

    QMenu *machine_menu = menuBar()->addMenu(tr("&Machine"));
    entry(machine_menu, tr("&Generate toolpath"), QKeySequence(Qt::Key_F5), this, [this] { generate(); });
    entry(machine_menu, tr("&Export G-code\xE2\x80\xA6"), QKeySequence(), this, [this] { export_program(); });

    QMenu *help = menuBar()->addMenu(tr("&Help"));
    entry(help, tr("&About KerfKite Studio"), QKeySequence(), this, [this] {
        QMessageBox::about(this, tr("About KerfKite Studio"),
                           tr("<b>KerfKite Studio %1</b><p>The native editor, stage 1: open, view, arrange and machine "
                              "projects made in KerfKite Studio. Drawing tools and machine control follow.</p>"
                              "<p>MIT licence. Built with Qt %2 (LGPL&nbsp;3).</p>")
                               .arg(QStringLiteral(KERFKITE_VERSION), QString::fromLatin1(qVersion())));
    });
}

void MainWindow::build_panels() {
    auto *layers_dock = new QDockWidget(tr("Layers and cutting order"), this);
    layers_dock->setObjectName(QStringLiteral("layers"));
    layers_ = new QTreeWidget(layers_dock);
    layers_->setHeaderLabels({tr("Layer"), tr("Visible"), tr("Output")});
    layers_->setRootIsDecorated(false);
    layers_->header()->setStretchLastSection(false);
    layers_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    layers_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    layers_->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    layers_->setToolTip(tr("Layer order is cutting order. Hidden layers still cut while Output is on."));
    layers_dock->setWidget(layers_);
    addDockWidget(Qt::RightDockWidgetArea, layers_dock);
    connect(layers_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *item, int column) {
        if (refreshing_ || column == 0) return;
        const std::string id = item->data(0, Qt::UserRole).toString().toStdString();
        const bool on = item->checkState(column) == Qt::Checked;
        edit([&] {
            if (column == 1) document_.set_layer_visible(id, on);
            else document_.set_layer_output(id, on);
        });
    });

    auto *objects_dock = new QDockWidget(tr("Objects"), this);
    objects_dock->setObjectName(QStringLiteral("objects"));
    objects_ = new QListWidget(objects_dock);
    objects_dock->setWidget(objects_);
    addDockWidget(Qt::RightDockWidgetArea, objects_dock);
    connect(objects_, &QListWidget::currentRowChanged, this, [this](int row) {
        if (!refreshing_) select(row);
    });

    auto *properties_dock = new QDockWidget(tr("Properties"), this);
    properties_dock->setObjectName(QStringLiteral("properties"));
    auto *panel = new QWidget(properties_dock);
    properties_ = new QFormLayout(panel);
    properties_dock->setWidget(panel);
    addDockWidget(Qt::RightDockWidgetArea, properties_dock);
}

template <typename Edit>
void MainWindow::edit(Edit &&change) {
    Document before = document_;
    try {
        change();
    } catch (const std::exception &e) {
        document_ = std::move(before);
        report(text(e.what()));
        refresh();
        return;
    }
    undo_.push_back(std::move(before));
    if (undo_.size() > UNDO_LIMIT) undo_.erase(undo_.begin());
    redo_.clear();
    refresh();
}

void MainWindow::undo() {
    if (undo_.empty()) return;
    redo_.push_back(std::move(document_));
    document_ = std::move(undo_.back());
    undo_.pop_back();
    refresh();
}

void MainWindow::redo() {
    if (redo_.empty()) return;
    undo_.push_back(std::move(document_));
    document_ = std::move(redo_.back());
    redo_.pop_back();
    refresh();
}

void MainWindow::refresh() {
    refreshing_ = true;
    if (selected_ >= static_cast<int>(document_.object_count())) selected_ = -1;

    layers_->clear();
    for (const Layer &layer : document_.layers()) {
        auto *item = new QTreeWidgetItem(layers_);
        item->setText(0, text(layer.name));
        item->setIcon(0, swatch(layer.color));
        item->setData(0, Qt::UserRole, text(layer.id));
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        item->setCheckState(1, layer.visible ? Qt::Checked : Qt::Unchecked);
        item->setCheckState(2, layer.output ? Qt::Checked : Qt::Unchecked);
    }

    const std::vector<Layer> layers = document_.layers();
    objects_->clear();
    for (size_t i = 0; i < document_.object_count(); ++i) {
        const Layer &layer = layers[document_.layer_of(i)];
        auto *item = new QListWidgetItem(swatch(layer.color), text(document_.object_name(i)), objects_);
        if (!document_.object_output(i)) item->setToolTip(tr("Excluded from output"));
    }
    objects_->setCurrentRow(selected_);

    canvas_->set_document(&document_);
    canvas_->set_selected(selected_);

    // A change to the design makes the preview out of date.
    std::string current;
    try {
        current = document_.machining_project().dump(false);
    } catch (const std::exception &) {
    }
    if (machined_project_.empty() || current != machined_project_) {
        canvas_->clear_preview();
        job_->setText(tr("No current toolpath: Machine \xE2\x86\x92 Generate (F5)"));
    }

    undo_action_->setEnabled(!undo_.empty());
    redo_action_->setEnabled(!redo_.empty());
    for (QAction *a : {rename_action_, move_action_, delete_action_}) a->setEnabled(selected_ >= 0);
    const QString name = path_.isEmpty() ? text(document_.name()) : QFileInfo(path_).fileName();
    setWindowTitle(tr("%1[*] \xE2\x80\x94 KerfKite Studio").arg(name));
    setWindowModified(document_.changed());
    refresh_properties();
    refreshing_ = false;
}

void MainWindow::refresh_properties() {
    while (properties_->rowCount()) properties_->removeRow(0);
    const auto row = [&](const QString &label, const QString &value) {
        auto *field = new QLabel(value);
        field->setTextInteractionFlags(Qt::TextSelectableByMouse);
        properties_->addRow(label, field);
    };
    if (selected_ < 0) {
        const auto area = document_.work_area();
        row(tr("Project"), text(document_.name()));
        row(tr("Head"), text(document_.mode()));
        row(tr("Work area"), tr("%1 \xC3\x97 %2 mm").arg(area[0]).arg(area[1]));
        row(tr("Objects"), QString::number(document_.object_count()));
        return;
    }
    const auto index = static_cast<size_t>(selected_);
    const auto paths = document_.object_paths(index);
    double x0 = std::numeric_limits<double>::infinity(), y0 = x0, x1 = -x0, y1 = -x0;
    size_t points = 0;
    for (const Path &path : paths)
        for (const Point &p : path) {
            ++points;
            x0 = std::min(x0, p[0]), y0 = std::min(y0, p[1]), x1 = std::max(x1, p[0]), y1 = std::max(y1, p[1]);
        }
    row(tr("Name"), text(document_.object_name(index)));
    row(tr("Layer"), text(document_.layers()[document_.layer_of(index)].name));
    row(tr("Output"), document_.object_output(index) ? tr("Yes") : tr("Excluded"));
    row(tr("Paths"), QString::number(paths.size()));
    row(tr("Points"), QString::number(points));
    row(tr("Position"), tr("X %1  Y %2 mm").arg(x0, 0, 'f', 3).arg(y0, 0, 'f', 3));
    row(tr("Size"), tr("%1 \xC3\x97 %2 mm").arg(x1 - x0, 0, 'f', 3).arg(y1 - y0, 0, 'f', 3));
    const Value &object = document_.object(index);
    if (const Value *own = object.find("operationSettings"); own && own->is_object())
        if (const Value *op = own->find("operation"); op && op->is_string()) row(tr("Own operation"), text(op->as_string()));
}

void MainWindow::select(int index) {
    if (index >= static_cast<int>(document_.object_count())) index = -1;
    selected_ = index;
    refreshing_ = true;
    objects_->setCurrentRow(index);
    refreshing_ = false;
    canvas_->set_selected(index);
    for (QAction *a : {rename_action_, move_action_, delete_action_}) a->setEnabled(selected_ >= 0);
    refresh_properties();
}

void MainWindow::report(const QString &message) { QMessageBox::warning(this, tr("KerfKite Studio"), message); }

bool MainWindow::confirm_discard() {
    if (!document_.changed()) return true;
    const auto answer = QMessageBox::question(this, tr("Unsaved changes"),
                                              tr("Save the changes to %1 first?").arg(text(document_.name())),
                                              QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    if (answer == QMessageBox::Save) return save();
    return answer == QMessageBox::Discard;
}

void MainWindow::new_project() {
    if (!confirm_discard()) return;
    document_ = Document::blank();
    path_.clear();
    undo_.clear();
    redo_.clear();
    selected_ = -1;
    refresh();
    canvas_->fit();
}

void MainWindow::open_project() {
    if (!confirm_discard()) return;
    const QString path = QFileDialog::getOpenFileName(this, tr("Open project"), QFileInfo(path_).absolutePath(),
                                                      tr("KerfKite projects (*.cncstudio.json *.json)"));
    if (!path.isEmpty()) open_file(path);
}

bool MainWindow::open_file(const QString &path) {
    QFile file(path);
    if (file.size() > static_cast<qint64>(Document::MAX_BYTES)) {
        report(tr("File exceeds 4 MB"));
        return false;
    }
    if (!file.open(QIODevice::ReadOnly)) {
        report(tr("Cannot read %1: %2").arg(QDir::toNativeSeparators(path), file.errorString()));
        return false;
    }
    const QByteArray bytes = file.readAll();
    try {
        document_ = Document::open(std::string_view(bytes.constData(), static_cast<size_t>(bytes.size())),
                                   QFileInfo(path).fileName().toStdString());
    } catch (const std::exception &e) {
        report(tr("%1 cannot be opened: %2").arg(QFileInfo(path).fileName(), text(e.what())));
        return false;
    }
    path_ = path;
    undo_.clear();
    redo_.clear();
    selected_ = -1;
    machining_ = {};
    machined_project_.clear();
    refresh();
    canvas_->fit();
    return true;
}

bool MainWindow::save() { return path_.isEmpty() ? save_as() : write_to(path_); }

bool MainWindow::save_as() {
    const QString folder = path_.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)
                                           : QFileInfo(path_).absolutePath();
    const QString path = QFileDialog::getSaveFileName(this, tr("Save project"), folder + '/' + file_name_for(document_.name()),
                                                      tr("KerfKite projects (*.cncstudio.json)"));
    return !path.isEmpty() && write_to(path);
}

bool MainWindow::write_to(const QString &path) {
    std::string bytes;
    try {
        bytes = document_.save_text();
    } catch (const std::exception &e) {
        report(tr("The project cannot be saved: %1").arg(text(e.what())));
        return false;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes.data(), static_cast<qint64>(bytes.size())) != static_cast<qint64>(bytes.size()) ||
        !file.commit()) {
        report(tr("Cannot write %1: %2").arg(QDir::toNativeSeparators(path), file.errorString()));
        return false;
    }
    document_.mark_saved();
    path_ = path;
    refresh();
    statusBar()->showMessage(tr("Saved %1").arg(QFileInfo(path).fileName()), 4000);
    return true;
}

bool MainWindow::preview_current() const {
    if (!machining_.ok || machined_project_.empty()) return false;
    try {
        return document_.machining_project().dump(false) == machined_project_;
    } catch (const std::exception &) {
        return false;
    }
}

void MainWindow::export_program() {
    if (!preview_current()) {
        report(tr("Generate a current preview first"));
        return;
    }
    const QString folder = path_.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)
                                           : QFileInfo(path_).absolutePath();
    const QString path = QFileDialog::getSaveFileName(this, tr("Export G-code"), folder + QStringLiteral("/engraving.nc"),
                                                      tr("G-code (*.nc *.ngc *.gcode);;All files (*)"));
    if (path.isEmpty()) return;
    const std::string bytes = machining_.program_text();
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes.data(), static_cast<qint64>(bytes.size())) != static_cast<qint64>(bytes.size()) ||
        !file.commit()) {
        report(tr("Cannot write %1: %2").arg(QDir::toNativeSeparators(path), file.errorString()));
        return;
    }
    statusBar()->showMessage(tr("Exported %1").arg(QFileInfo(path).fileName()), 4000);
}

void MainWindow::generate() {
    Value project;
    try {
        project = document_.machining_project();
    } catch (const std::exception &e) {
        report(text(e.what()));
        return;
    }
    if (worker_) return;  // one at a time; the next press after it finishes uses the design as it is then
    const int generation = ++generation_;
    auto result = std::make_shared<Machining>();
    auto shared_project = std::make_shared<Value>(std::move(project));
    job_->setText(tr("Generating\xE2\x80\xA6"));
    QThread *thread = QThread::create([result, shared_project] { *result = machine(*shared_project); });
    worker_ = thread;
    connect(thread, &QThread::finished, this, [this, thread, result, shared_project, generation] {
        thread->deleteLater();
        if (generation == generation_) show_machining(*result, shared_project->dump(false));
    });
    thread->start();
}

const Machining &MainWindow::generate_now() {
    if (worker_) worker_->wait();
    QApplication::processEvents();
    Value project;
    try {
        project = document_.machining_project();
    } catch (const std::exception &e) {
        machining_ = {};
        machining_.error = e.what();
        return machining_;
    }
    ++generation_;
    show_machining(machine(project), project.dump(false));
    return machining_;
}

void MainWindow::show_machining(const Machining &result, const std::string &project_text) {
    machining_ = result;
    if (!result.ok) {
        machined_project_.clear();
        canvas_->clear_preview();
        job_->setText(tr("Toolpath refused"));
        if (isVisible()) report(text(result.error));
        return;
    }
    machined_project_ = project_text;
    canvas_->set_preview(result.segments);
    QString summary = tr("%1 lines \xC2\xB7 cut %2 mm \xC2\xB7 about %3 min")
                          .arg(result.lines.size())
                          .arg(result.cut_length, 0, 'f', 1)
                          .arg(result.cut_minutes, 0, 'f', 1);
    if (!result.warnings.empty()) {
        summary += tr(" \xC2\xB7 %n warning(s)", nullptr, static_cast<int>(result.warnings.size()));
        QStringList notes;
        for (const std::string &w : result.warnings) notes << text(w);
        job_->setToolTip(notes.join('\n'));
    } else {
        job_->setToolTip(QString());
    }
    job_->setText(summary);
}

void MainWindow::rename_selected() {
    if (selected_ < 0) return;
    bool ok = false;
    const auto index = static_cast<size_t>(selected_);
    const QString name = QInputDialog::getText(this, tr("Rename object"), tr("Name"), QLineEdit::Normal,
                                               text(document_.object_name(index)), &ok);
    if (ok && name.toStdString() != document_.object_name(index))
        edit([&] { document_.rename_object(index, name.toStdString()); });
}

void MainWindow::move_selected() {
    if (selected_ < 0) return;
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Move object"));
    auto *form = new QFormLayout(&dialog);
    auto *dx = new QDoubleSpinBox(&dialog), *dy = new QDoubleSpinBox(&dialog);
    for (QDoubleSpinBox *box : {dx, dy}) {
        box->setRange(-4000, 4000);
        box->setDecimals(3);
        box->setSuffix(tr(" mm"));
    }
    form->addRow(tr("Across (X)"), dx);
    form->addRow(tr("Up (Y)"), dy);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted || (dx->value() == 0 && dy->value() == 0)) return;
    const auto index = static_cast<size_t>(selected_);
    edit([&] { document_.move_object(index, dx->value(), dy->value()); });
}

void MainWindow::delete_selected() {
    if (selected_ < 0) return;
    const auto index = static_cast<size_t>(selected_);
    selected_ = -1;
    edit([&] { document_.delete_object(index); });
}

void MainWindow::closeEvent(QCloseEvent *event) {
    if (confirm_discard()) event->accept();
    else event->ignore();
}

}  // namespace kerfkite::editor
