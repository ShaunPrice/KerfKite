// A window worked as an operator would, for the tests of each part (tests/desktop/<part>.cpp).
#ifndef KERFKITE_TESTS_DESKTOP_BENCH_HPP
#define KERFKITE_TESTS_DESKTOP_BENCH_HPP

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPushButton>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <cmath>
#include <cstdio>

#include "../../desktop/canvas.hpp"
#include "../../desktop/main_window.hpp"
#include "../firmware_emulator.hpp"

namespace bench {

using namespace kerfkite::desktop;
using kerfkite::Json;
using kerfkite::server::MachineOptions;
using kerfkite::server::PortInfo;


inline int checks = 0, failed = 0;
inline int questions = 0;  // that the tests answered
inline QMessageBox::StandardButton answer = QMessageBox::Yes;  // what they are answered with
inline QString question;  // the last of them
inline QString pictures;
inline std::function<QString()> message;  // the window's message line, for a failed check

#define CHECK(condition) check((condition), #condition, __LINE__)
inline void check(bool holds, const char *what, int line) {
    ++checks;
    if (!holds) {
        ++failed;
        std::printf("line %d: %s  [%s]\n", line, what, message ? message().toUtf8().constData() : "");
    }
}

// A file of the source tree, wherever the test runs from.
inline QString source_file(const QString &name) {
    for (const QString &from : {QFileInfo(QString::fromUtf8(__FILE__)).absolutePath() + "/../../..", QCoreApplication::applicationDirPath() + "/../..",
                                QCoreApplication::applicationDirPath() + "/../../..", QDir::currentPath()})
        if (QFile::exists(from + "/" + name)) return QDir::cleanPath(from + "/" + name);
    std::printf("no file %s\n", name.toUtf8().constData());
    ++failed;
    return QString();
}

struct Bench {
    explicit Bench(bool hardware, MachineOptions machine = MachineOptions()) : workstation(hardware, std::move(machine)), window(workstation, folder.path()) { start(); }
    explicit Bench(kerfkite::server::Options options, MachineOptions machine = MachineOptions())
        : workstation(std::move(options), std::move(machine)), window(workstation, folder.path()) {
        start();
    }
    void start() {
        window.resize(1280, 900);
        window.show();
        QApplication::processEvents();
        message = [this] { return said(); };
        shape_box(10, 10, 60, 40);
    }
    void shape_box(double x, double y, double width, double height) {  // where the next shape goes
        const std::pair<const char *, double> fields[] = {{"shapeX", x}, {"shapeY", y}, {"shapeW", width}, {"shapeH", height}};
        for (const auto &field : fields) find<QDoubleSpinBox>(field.first)->setValue(field.second);
    }
    ~Bench() { message = nullptr; }
    template <class T> T *find(const char *name) {
        T *found = window.findChild<T *>(name);
        if (!found) std::printf("no %s\n", name), ++failed;
        return found;
    }
    Canvas *canvas() { return &window.editor().canvas(); }
    Editor &editor() { return window.editor(); }
    Document &document() { return window.document(); }
    void act(const char *name) {  // a menu entry
        QAction *action = find<QAction>(name);
        CHECK(action && action->isEnabled());
        if (action) action->trigger();
        QApplication::processEvents();
    }
    QPushButton *button(const char *name) { return find<QPushButton>(name); }
    bool until(const std::function<bool()> &done, int milliseconds = 15000) {
        QElapsedTimer timer;
        timer.start();
        while (!done()) {
            if (timer.elapsed() > milliseconds) return false;
            QApplication::processEvents(QEventLoop::AllEvents, 5);
            QThread::msleep(1);
        }
        return true;
    }
    void press(const char *name) {
        CHECK(button(name)->isEnabled());
        button(name)->click();
    }
    QString said() { return window.statusBar()->currentMessage(); }
    QString state() { return find<QLabel>("state")->text(); }
    bool says(const char *part) {
        return until([&] { return said().contains(part); });
    }
    void picture(const char *name) {
        if (!pictures.isEmpty()) window.grab().save(pictures + "/" + name + ".png");
    }
    void mouse(QEvent::Type type, const QPointF &at, Qt::MouseButton one, Qt::MouseButtons held) {
        QWidget *canvas = this->canvas();
        QMouseEvent event(type, at, canvas->mapToGlobal(at), one, held, Qt::NoModifier);
        QApplication::sendEvent(canvas, &event);
    }

    QTemporaryDir folder;  // what stays on this computer, for this bench only
    Workstation workstation;
    MainWindow window;
};

}  // namespace bench

// Each part's tests; an empty one lives until the part has some.
void test_drawing();
void test_artwork();
void test_files();
void test_machining();
void test_surfaces();
void test_solid();
void test_machine();
void test_workbench();
void test_safety();
void test_whole();
void test_devices();

#endif
