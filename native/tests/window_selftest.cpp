// The desktop editor's window, worked as an operator would, against the simulator and an emulated GRBL controller.
// No screen is needed: QT_QPA_PLATFORM=offscreen. With a folder name, saves a picture of the window at some steps.
#include <QAbstractButton>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFile>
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

#include "../desktop/main_window.hpp"
#include "firmware_emulator.hpp"

using namespace kerfkite::desktop;
using kerfkite::Json;
using kerfkite::server::MachineOptions;
using kerfkite::server::PortInfo;

namespace {

int checks = 0, failed = 0;
QString pictures;
std::function<QString()> message;  // the window's message line, for a failed check

#define CHECK(condition) check((condition), #condition, __LINE__)
void check(bool holds, const char *what, int line) {
    ++checks;
    if (!holds) {
        ++failed;
        std::printf("line %d: %s  [%s]\n", line, what, message ? message().toUtf8().constData() : "");
    }
}

struct Bench {
    explicit Bench(bool hardware, MachineOptions machine = MachineOptions()) : workstation(hardware, std::move(machine)), window(workstation) {
        window.resize(1280, 900);
        window.show();
        QApplication::processEvents();
        message = [this] { return said(); };
    }
    ~Bench() { message = nullptr; }
    template <class T> T *find(const char *name) {
        T *found = window.findChild<T *>(name);
        if (!found) std::printf("no %s\n", name), ++failed;
        return found;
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
        QWidget *canvas = window.centralWidget();
        QMouseEvent event(type, at, canvas->mapToGlobal(at), one, held, Qt::NoModifier);
        QApplication::sendEvent(canvas, &event);
    }

    Workstation workstation;
    MainWindow window;
};

void drawing() {
    Bench b(false);
    Document &d = b.window.document();
    auto *canvas = qobject_cast<Canvas *>(b.window.centralWidget());
    b.press("rectangle");
    b.press("ellipse");
    CHECK(d.objects().size() == 2 && canvas->selected() == 1);
    CHECK(b.window.isWindowModified());
    // Picked and dragged with the mouse; the drag is one step to undo.
    const QPointF from = canvas->to_screen(10, 30), to = canvas->to_screen(60, 80);
    b.mouse(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
    CHECK(canvas->selected() == 0);
    b.mouse(QEvent::MouseMove, (from + to) / 2, Qt::NoButton, Qt::LeftButton);
    b.mouse(QEvent::MouseMove, to, Qt::NoButton, Qt::LeftButton);
    b.mouse(QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton);
    CHECK(std::fabs(d.bounds(0)[0] - 60) < 1.5 && std::fabs(d.bounds(0)[1] - 60) < 1.5);
    CHECK(std::fabs(b.find<QDoubleSpinBox>("object_x")->value() - d.bounds(0)[0]) < 1e-6);
    d.undo();
    CHECK(d.bounds(0)[0] == 10);
    // Placed by numbers, and refused beyond what Studio works with.
    b.mouse(QEvent::MouseButtonPress, canvas->to_screen(10, 30), Qt::LeftButton, Qt::LeftButton);
    b.mouse(QEvent::MouseButtonRelease, canvas->to_screen(10, 30), Qt::LeftButton, Qt::NoButton);
    b.find<QDoubleSpinBox>("object_w")->setValue(100);
    CHECK((d.bounds(0) == Box{10, 10, 110, 50}));
    b.find<QDoubleSpinBox>("object_x")->setValue(1950);
    CHECK((d.bounds(0) == Box{10, 10, 110, 50}) && b.find<QDoubleSpinBox>("object_x")->value() == 10 && b.said().contains("2000 mm"));

    // A preview belongs to the drawing it was made from.
    b.press("preview");
    CHECK(b.says("Preview ready"));
    CHECK(b.find<QLabel>("summary")->text().contains("lines"));
    b.picture("1-preview");
    QTemporaryDir folder;
    const QString code = folder.filePath("job.nc"), project = folder.filePath("a.cncstudio.json");
    CHECK(b.window.export_to(code));
    QFile exported(code);
    CHECK(exported.open(QIODevice::ReadOnly) && exported.readAll().startsWith("G21\nG90\n"));
    b.find<QDoubleSpinBox>("depth")->setValue(2);
    CHECK(d.number("depth") == 2 && !b.window.export_to(folder.filePath("old.nc")) && !QFile::exists(folder.filePath("old.nc")));
    // A setting that does not machine says why, and the drawing stays.
    d.set("operation", "vcarve");
    d.set("v_angle", 500);
    b.press("preview");
    CHECK(b.until([&] { return !b.said().startsWith("Working") && !b.said().contains("Preview ready"); }));
    std::printf("refused preview: %s\n", b.said().toUtf8().constData());

    CHECK(b.window.save_to(project) && !b.window.isWindowModified());
    const Json before = d.project();
    b.press("remove");
    CHECK(d.objects().size() == 1);
    CHECK(b.window.open(project) && d.project() == before && !b.window.isWindowModified());
    QFile bad(folder.filePath("bad.json"));
    CHECK(bad.open(QIODevice::WriteOnly));
    bad.write("{\"format\":\"other\"}");
    bad.close();
    CHECK(!b.window.open(bad.fileName()) && d.project() == before && b.said().contains("not a KerfKite project"));
    d.load(R"({"format": "pi-cnc-studio/1", "objects": [{"name": "a", "paths": [[[0,0],[9,9]]]}], "extras": {"laserOrder": {"enabled": true}}})");
    b.press("preview");
    CHECK(b.said().contains("web editor"));
}

void simulator() {
    Bench b(false);
    CHECK(b.find<QComboBox>("port")->count() == 1);  // no physical port without the operator's opt-in
    for (const char *name : {"home", "unlock", "zero", "run", "hold", "resume", "stop", "jog_X+"}) CHECK(!b.button(name)->isEnabled());
    b.press("connect");
    CHECK(b.until([&] { return b.state().contains("Idle"); }));
    b.press("rectangle");
    CHECK(!b.button("run")->isEnabled());
    b.press("preview");
    CHECK(b.says("Preview ready"));
    CHECK(!b.button("run")->isEnabled());  // until the operator has confirmed the set-up
    b.find<QCheckBox>("confirmed")->setChecked(true);
    b.press("run");
    CHECK(b.says("Job sent"));
    CHECK(!b.find<QCheckBox>("confirmed")->isChecked());
    CHECK(b.until([&] { return b.state().contains("Idle") && b.button("zero")->isEnabled(); }, 60000));
    b.press("connect");
    CHECK(b.until([&] { return b.state() == "Not connected"; }));
}

void controller() {
    // A GRBL machine with homing switches: it starts locked. Its time runs many times faster than the clock.
    emulated::Clock clock;
    emulated::GrblSetup setup;
    setup.homing = true;
    setup.homing_seconds = 4;
    emulated::Grbl firmware(clock, setup);
    MachineOptions options;
    options.open = [&](const std::string &) { return std::make_unique<emulated::EmulatedLink>(firmware, 0.01); };
    options.ports = [] { return std::vector<PortInfo>{{"FAKE", "emulated firmware"}}; };
    options.clock = [&] { return clock.now.load(); };
    options.wait = [&] {
        firmware.pause(0.0002);
        QThread::usleep(20);
        return false;
    };
    Bench b(true, options);
    auto *port = b.find<QComboBox>("port");
    CHECK(b.until([&] { return port->count() == 2; }));
    port->setCurrentIndex(1);
    b.press("connect");
    CHECK(b.until([&] { return b.state() == "Alarm"; }));
    auto *notice = b.find<QLabel>("notice");
    CHECK(notice->isVisible() && notice->text().contains("Use Home"));
    CHECK(!b.button("jog_X+")->isEnabled() && !b.button("zero")->isEnabled() && b.button("unlock")->isEnabled());
    b.picture("2-locked");
    b.press("home");
    CHECK(b.until([&] { return b.state() == "Idle"; }));
    CHECK(!notice->isVisible());
    b.find<QComboBox>("jog_step")->setCurrentIndex(3);
    b.find<QDoubleSpinBox>("jog_feed")->setValue(1000);
    for (const char *axis : {"jog_X+", "jog_Y+"}) {
        CHECK(b.until([&] { return b.button(axis)->isEnabled(); }));
        b.press(axis);
        CHECK(!b.button(axis)->isEnabled());
    }
    CHECK(b.until([&] { return b.button("zero")->isEnabled(); }));
    CHECK(firmware.moved > 19.9 && firmware.moved < 20.1);
    b.press("zero");
    CHECK(b.until([&] { return b.find<QLabel>("position")->text().startsWith("Work  X 0.000  Y 0.000"); }));

    b.press("rectangle");
    b.window.document().set("width", 300);  // as far as this machine travels
    b.window.document().set("height", 200);
    b.find<QDoubleSpinBox>("feed")->setValue(300);
    const auto start = [&] {
        b.press("preview");
        CHECK(b.says("Preview ready"));
        b.find<QCheckBox>("confirmed")->setChecked(true);
        CHECK(b.until([&] { return b.button("run")->isEnabled(); }));
        b.press("run");
        CHECK(b.until([&] { return b.state() == "Run"; }));
    };
    start();
    b.press("hold");
    CHECK(b.until([&] { return b.state() == "Hold"; }));
    b.picture("3-held");
    b.press("resume");
    CHECK(b.until([&] { return b.state() == "Run"; }));
    CHECK(b.until([&] { return b.state() == "Idle" && b.button("zero")->isEnabled(); }, 60000));
    CHECK(firmware.resets == 0 && !firmware.spindle && firmware.moved > 400);

    // Stop acts when it is pressed, the machine stands still, and the panel says what comes next.
    start();
    CHECK(b.until([&] { return firmware.moved > 450 && firmware.at[0] > 20; }));  // under way
    emit b.button("stop")->pressed();
    CHECK(b.until([&] { return b.state() == "Stopped"; }));
    CHECK(firmware.resets == 1 && !firmware.spindle);
    const double stood = firmware.moved;
    CHECK(notice->isVisible() && notice->text().contains("Unlock or Home") && !b.button("run")->isEnabled());
    b.picture("4-stopped");
    b.until([] { return false; }, 200);
    CHECK(firmware.moved == stood);
    b.press("unlock");
    CHECK(b.until([&] { return b.state() == "Idle"; }));
    b.window.document().set("feed", 400);
    b.find<QCheckBox>("confirmed")->setChecked(true);
    b.until([] { return false; }, 300);
    CHECK(b.said().isEmpty());
    CHECK(notice->text().contains("Work zero is not set") && !b.button("run")->isEnabled());
    b.workstation.close();
}

}  // namespace

int main(int argc, char **argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication application(argc, argv);
    if (argc == 2) pictures = argv[1];
    // The questions before a machine moves are answered as an operator who means it.
    QTimer yes;
    QObject::connect(&yes, &QTimer::timeout, [] {
        if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
            if (QAbstractButton *button = box->button(QMessageBox::Yes)) button->click();
    });
    yes.start(5);
    drawing();
    simulator();
    controller();
    std::printf("%d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
