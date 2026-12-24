// What comes from outside the window: Escape from anywhere while a job runs, a gamepad and a camera, both stood in for.
#include <QDialog>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QWindow>

#include "../../desktop/artwork/ui/image_panel.hpp"
#include "../../desktop/machine/ui/panels.hpp"
#include "bench.hpp"

using namespace bench;
using kerfkite::desktop::machine::PadState;

namespace {

void key(QWidget *to, int key, Qt::KeyboardModifiers with = Qt::NoModifier) {
    QKeyEvent event(QEvent::KeyPress, key, with);
    QApplication::sendEvent(to, &event);
}

void rest(Bench &b, int milliseconds) {
    b.until([] { return false; }, milliseconds);
}

// ---- Escape -------------------------------------------------------------------------------------------------------

void escape_from_anywhere() {
    Bench b(false);
    b.press("connect");
    CHECK(b.until([&] { return b.state().contains("Idle"); }));
    b.press("rectangle");
    b.find<QDoubleSpinBox>("feed")->setValue(60);
    b.editor().show_section("Operation");
    const auto run = [&] {
        b.press("preview");
        CHECK(b.says("Preview ready"));
        b.find<QCheckBox>("confirmed")->setChecked(true);
        CHECK(b.until([&] { return b.button("run")->isEnabled(); }));
        b.press("run");
        CHECK(b.until([&] { return bool_of(b.editor().status(), "active"); }));
    };
    int stops = 0;
    QObject::connect(b.button("stop"), &QPushButton::pressed, &b.window, [&] { ++stops; });
    const auto stopped = [&](int times) { return stops == times && b.until([&] { return !bool_of(b.editor().status(), "active") && b.state().contains("Idle"); }); };
    // A dialog that knows nothing of the machine, modal or not: the machine stops first, and what was typed stays.
    for (const bool modal : {false, true}) {
        run();
        stops = 0;
        QDialog dialog(&b.window);
        auto *field = new QLineEdit("typed", &dialog);
        dialog.setModal(modal);
        dialog.show();
        key(field, Qt::Key_Escape);
        CHECK(stopped(1) && dialog.isVisible());
        key(field, Qt::Key_Escape);
        CHECK(stops == 1 && !dialog.isVisible());
    }
    // A menu that is open closes, and the machine stops.
    run();
    stops = 0;
    QMenu menu(&b.window);
    menu.addAction("Entry");
    menu.popup(QPoint(10, 10));
    key(&menu, Qt::Key_Escape);
    CHECK(stopped(1) && !menu.isVisible());
    // A field of the window, and a tool of the drawing, which ends too.
    run();
    stops = 0;
    key(b.find<QDoubleSpinBox>("feed"), Qt::Key_Escape);
    CHECK(stopped(1));
    run();
    stops = 0;
    b.press("placeTabs");
    CHECK(b.until([&] { return b.canvas()->tool() != nullptr; }));
    key(b.canvas(), Qt::Key_Escape);
    CHECK(!b.canvas()->tool() && stopped(1));
    // With nothing running it is only the key it always was.
    stops = 0;
    key(b.canvas(), Qt::Key_Escape);
    CHECK(stops == 0);
    b.workstation.close();
}

// ---- the gamepad --------------------------------------------------------------------------------------------------

// A gamepad that does what the test says.
struct Script {
    PadState now;
    bool there = true;
    int reads = 0, pulled_at = -1;  // it is pulled out at that reading of it
};
class ScriptedPads : public PadReader {
public:
    explicit ScriptedPads(Script &script) : script_(script) {}
    std::vector<Name> list() override { return script_.there ? std::vector<Name>{{"pad", "Scripted gamepad"}} : std::vector<Name>(); }
    std::optional<PadState> read(const std::string &id) override {
        if (++script_.reads == script_.pulled_at) script_.there = false;
        if (id != "pad" || !script_.there) return std::nullopt;
        return script_.now;
    }

private:
    Script &script_;
};

// The window with an emulated GRBL controller, whose time runs faster than the clock, and the pendant in view.
struct Shop {
    static MachineOptions options(emulated::Clock &clock, emulated::Grbl &firmware, std::atomic<int> &nap) {
        MachineOptions out;
        out.open = [&firmware](const std::string &) { return std::make_unique<emulated::EmulatedLink>(firmware, 0.01); };
        out.ports = [] { return std::vector<PortInfo>{{"FAKE", "emulated firmware"}}; };
        out.clock = [&clock] { return clock.now.load(); };
        out.wait = [&firmware, &nap] {
            firmware.pause(0.0002);
            QThread::usleep(static_cast<unsigned long>(nap.load()));
            return false;
        };
        return out;
    }
    explicit Shop(emulated::GrblSetup setup = emulated::GrblSetup()) : firmware(clock, setup), b(true, options(clock, firmware, nap)) {
        auto *port = b.find<QComboBox>("port");
        CHECK(b.until([&] { return port->findData("FAKE") >= 0; }));
        port->setCurrentIndex(port->findData("FAKE"));
        b.press("connect");
        CHECK(b.until([&] { return b.state() == (setup.homing ? "Alarm" : "Idle"); }));
        if (b.until([&] { return b.window.findChild<FirstSetup *>("firstSetup") && b.find<FirstSetup>("firstSetup")->isVisible(); }, setup.homing ? 1500 : 15000)) b.press("setup-later");
        b.window.activateWindow();
        b.editor().show_section("Manual and pendant control");
        QApplication::processEvents();
        b.window.findChild<Pendant *>()->use_pads(std::make_unique<ScriptedPads>(pad));
        choose("pendantDevice", "pad");
        b.canvas()->setFocus();
    }
    ~Shop() { b.workstation.close(); }
    void choose(const char *name, const QString &data) {
        auto *box = b.find<QComboBox>(name);
        CHECK(box->findData(data) >= 0);
        box->setCurrentIndex(box->findData(data));
    }
    void enable(bool on = true) {
        if (on) {  // the operator is at this window: a question answered before took the keyboard from it
            b.window.activateWindow();
            CHECK(b.until([&] { return b.window.isActiveWindow(); }));
        }
        b.find<QCheckBox>("pendantEnabled")->setChecked(on);
    }
    bool enabled() { return b.find<QCheckBox>("pendantEnabled")->isChecked(); }
    QString says() { return b.find<QLabel>("pendantStatus")->text(); }
    void looks(int milliseconds = 120) { rest(b, milliseconds); }  // several looks at the pad
    void hold(bool down = true) { pad.now.buttons[4] = down; }
    void stick(double x, double y = 0, double z = 0) { pad.now.axes = {x, y, 0, z}; }
    void arm() {  // as the panel asks for it
        hold(false);
        stick(0);
        enable();
        looks();
        hold();
        looks();
    }
    bool settled() {
        return b.until([&] { return b.state() == "Idle" && !bool_of(b.editor().status(), "commanding") && !bool_of(b.editor().status(), "active"); });
    }
    bool moved(double much) { return std::fabs(firmware.moved - much) < 1e-6; }
    void job() {
        CHECK(b.until([&] { return b.button("zero")->isEnabled(); }));
        b.press("zero");
        CHECK(settled());
        b.press("rectangle");
        b.document().set("width", 300);
        b.document().set("height", 200);
        b.find<QDoubleSpinBox>("feed")->setValue(300);
        b.press("preview");
        CHECK(b.says("Preview ready"));
        b.find<QCheckBox>("confirmed")->setChecked(true);
        CHECK(b.until([&] { return b.button("run")->isEnabled(); }));
        b.press("run");
        CHECK(b.until([&] { return b.state() == "Run"; }));
    }

    std::atomic<int> nap{20};  // microseconds a turn of the transport's loop takes: more, to catch the machine in a move
    emulated::Clock clock;
    emulated::Grbl firmware;
    Script pad;
    Bench b;
};

void pad_steps() {
    Shop s;
    // Off, it does nothing, whatever is pressed.
    s.hold();
    s.stick(1);
    s.pad.now.buttons[kerfkite::desktop::machine::kPadStop] = true;
    s.looks();
    CHECK(s.pad.reads == 0 && s.moved(0) && s.firmware.resets == 0);
    s.pad.now = PadState();
    // A stick that is stuck, and a button that is held, when it is switched on.
    s.hold();
    s.stick(1);
    s.enable();
    CHECK(s.says().startsWith("Enabled. Release the gamepad button"));
    s.looks();
    s.hold(false);
    s.looks();
    s.hold();
    s.looks(300);
    CHECK(s.moved(0) && s.enabled());
    // Centred once, a push is one step: 1 mm at most, however long the pad then reports the same.
    s.choose("pendantStep", "10");
    s.stick(.59);
    s.looks();
    CHECK(s.moved(0));
    s.stick(.61);
    CHECK(s.b.until([&] { return s.says() == "X 1 mm requested"; }) && s.settled() && s.moved(1));
    s.looks(1200);
    CHECK(s.moved(1) && std::fabs(s.firmware.at[0] - 1) < 1e-6);
    // The other axes: up is away from the operator, and only one moves.
    s.stick(0);
    s.looks();
    s.stick(.7, -.9, -1);
    CHECK(s.b.until([&] { return s.says() == "Y 1 mm requested"; }) && s.settled() && s.moved(2));
    s.choose("pendantMapping", "xyz");
    CHECK(!s.enabled() && s.says().startsWith("Mapping changed"));
    s.looks(300);
    CHECK(s.moved(2));
    s.choose("pendantStep", "0.1");
    s.arm();
    s.stick(.7, -.9, 1);
    CHECK(s.b.until([&] { return s.says() == "Z -0.1 mm requested"; }) && s.settled() && s.moved(2.1));
    // Without the hold-to-jog button, and with another one.
    s.stick(0);
    s.hold(false);
    s.looks(300);
    s.stick(1);
    s.looks(300);
    s.pad.now.buttons[5] = true;
    s.looks(300);
    CHECK(s.moved(2.1));
    s.pad.now.buttons[5] = false;
    // Let go before the machine has said that it is idle: nothing is sent.
    s.arm();
    s.pad.reads = 0;
    s.stick(1);
    CHECK(s.b.until([&] { return s.pad.reads >= 2; }));
    s.hold(false);
    s.stick(0);
    const double stood = s.firmware.moved;
    s.settled();
    s.looks(300);
    CHECK(s.firmware.moved - stood < .11);  // that one step at most
}

void pad_goes_away() {
    Shop s;
    s.b.find<QDoubleSpinBox>("pendantFeed")->setValue(1);  // a minute of the machine's time for a step
    s.arm();
    s.nap = 300;
    s.stick(1);
    CHECK(s.b.until([&] { return s.b.state() == "Jog"; }));
    s.pad.there = false;  // in the middle of the move
    CHECK(s.b.until([&] { return !s.enabled(); }, 200) && s.says() == "Disabled after gamepad disconnected");
    s.nap = 20;
    CHECK(s.settled());
    CHECK(s.firmware.moved < 1 + 1e-6);  // what the controller had accepted, and no more
    const double stood = s.firmware.moved;
    // Back again with the stick pushed and the button held, it is a gamepad nobody has switched on.
    s.pad.there = true;
    s.b.press("pendantRefresh");
    s.looks(400);
    CHECK(s.firmware.moved == stood && !s.enabled() && s.says() == "Choose the gamepad, then enable jogging.");
    s.b.find<QDoubleSpinBox>("pendantFeed")->setValue(300);
    // Pulled out after a step was asked for and before it was sent: at the reading just before it is sent.
    s.choose("pendantDevice", "pad");
    s.arm();
    s.pad.pulled_at = s.pad.reads + 3;  // the look that sees the push, the check before asking, the check before sending
    s.stick(1);
    CHECK(s.b.until([&] { return !s.enabled(); }));
    s.looks(400);
    CHECK(s.firmware.moved == stood && !s.pad.there);
}

void pad_elsewhere() {
    Shop s;
    // The window loses the keyboard: off, and it stays off when the window has it again.
    s.arm();
    QEvent away(QEvent::WindowDeactivate);
    QApplication::sendEvent(&s.b.window, &away);
    CHECK(!s.enabled() && s.says() == "Disabled after the window lost the keyboard");
    s.stick(1);
    s.looks(300);
    CHECK(s.moved(0));
    s.stick(0);
    // Another tab.
    s.arm();
    s.b.editor().show_section("Operation");
    CHECK(!s.enabled());
    s.stick(1);
    s.looks(300);
    CHECK(s.moved(0));
    s.b.editor().show_section("Manual and pendant control");
    // While something is typed, in a field, the command line or a dialog, it waits; then the stick has to come back first.
    s.arm();
    for (QWidget *field : {static_cast<QWidget *>(s.b.find<QDoubleSpinBox>("pendantFeed")), static_cast<QWidget *>(s.b.find<QLineEdit>("cad-command"))}) {
        field->setFocus();
        s.stick(1);
        s.looks(300);
        CHECK(s.moved(0) && s.enabled() && s.says().startsWith("The gamepad waits"));
        s.stick(0);
        s.looks();
    }
    // STOP is heard even then.
    s.pad.now.buttons[kerfkite::desktop::machine::kPadStop] = true;
    CHECK(s.b.until([&] { return s.firmware.resets == 1; }) && !s.enabled());
}

void pad_and_a_job() {
    Shop s;
    s.nap = 200;
    s.job();
    s.arm();
    s.stick(1);
    CHECK(s.b.until([&] { return s.says() == "Jog skipped: controller must be connected and idle"; }) && s.enabled());
    // Feed hold, and its button must be let go before it is heard again.
    s.pad.now.buttons[kerfkite::desktop::machine::kPadHold] = true;
    CHECK(s.b.until([&] { return s.b.state() == "Hold"; }) && !s.enabled() && s.says() == "Feed hold requested");
    s.pad.now = PadState();
    s.b.press("resume");
    CHECK(s.b.until([&] { return s.b.state() == "Run"; }));
    // STOP that is stuck down when the pendant is switched on neither stops nor lets anything be jogged.
    s.pad.now.buttons[kerfkite::desktop::machine::kPadStop] = true;
    s.enable();
    s.looks(300);
    CHECK(s.enabled() && s.firmware.resets == 0);
    CHECK(s.b.state() == "Run");
    s.pad.now.buttons[kerfkite::desktop::machine::kPadStop] = false;
    s.looks();
    // Pressed, it acts at once, whatever else is being asked.
    for (int i = 0; i < 20; ++i) s.b.workstation.command("/api/command", Json{{"action", "hold"}}, nullptr);
    s.pad.now.buttons[kerfkite::desktop::machine::kPadStop] = true;
    CHECK(s.b.until([&] { return s.firmware.resets == 1; }, 1000) && !s.enabled());
    CHECK(s.b.until([&] { return s.b.state() == "Stopped"; }) && !s.firmware.spindle);
    const double stood = s.firmware.moved;
    // A machine that has been stopped is not jogged, nor stopped again by the button that is still down.
    s.arm();
    s.stick(1);
    s.looks(300);
    CHECK(s.says().startsWith("Enabled") && s.firmware.resets == 1);
    s.pad.now.buttons[kerfkite::desktop::machine::kPadStop] = false;
    s.looks(300);
    CHECK(s.says().startsWith("Enabled"));  // the hold-to-jog button has not been let go since it was switched on
    s.arm();
    s.stick(1);
    CHECK(s.b.until([&] { return s.says().startsWith("Jog skipped"); }));
    s.looks(300);
    CHECK(s.firmware.moved == stood && s.firmware.resets == 1);
}

void pad_and_an_alarm() {
    emulated::GrblSetup setup;
    setup.homing = true;
    Shop s(setup);
    s.arm();
    s.stick(0, 1);
    CHECK(s.b.until([&] { return s.says() == "Jog skipped: controller must be connected and idle"; }));
    s.looks(300);
    CHECK(s.moved(0) && s.b.state() == "Alarm");
}

// STOP from the gamepad in the middle of one of its own steps.
void pad_stops_a_jog() {
    Shop s;
    s.b.find<QDoubleSpinBox>("pendantFeed")->setValue(1);
    s.arm();
    s.nap = 300;
    s.stick(1);
    CHECK(s.b.until([&] { return s.b.state() == "Jog"; }));
    s.pad.now.buttons[kerfkite::desktop::machine::kPadStop] = true;
    CHECK(s.b.until([&] { return s.firmware.resets == 1; }, 2000));
    s.nap = 20;
    const double stood = s.firmware.moved;
    s.looks(300);
    CHECK(stood < 1 && s.firmware.moved == stood && !s.enabled());
}

// The arrows jog from the pendant's panel. On the drawing they never move the machine: they pan it, and while the pendant
// is on they do nothing.
void arrows() {
    Shop s;
    const auto centre = [&] { return s.b.canvas()->to_world(QPointF(100, 100)); };
    s.enable();
    s.looks();
    // Through the window's own handle, as the system sends it, and with a tool on the drawing.
    const auto sent = [&](int each) {
        QKeyEvent event(QEvent::KeyPress, each, Qt::NoModifier);
        QApplication::sendEvent(s.b.window.windowHandle(), &event);
    };
    CanvasTool tool;
    for (CanvasTool *each : {static_cast<CanvasTool *>(nullptr), &tool}) {
        s.b.canvas()->set_tool(each);
        s.b.canvas()->setFocus();
        const QPointF before = centre();
        sent(Qt::Key_Right);
        sent(Qt::Key_Up);
        CHECK(centre() == before);  // before the panel, with its new words, is laid out again and takes room from the drawing
        s.looks();
        CHECK(s.moved(0) && s.enabled() && s.says().startsWith("The drawing has the keyboard"));
    }
    s.b.canvas()->set_tool(nullptr);
    s.b.find<QCheckBox>("pendantEnabled")->setFocus();
    const QPointF still = centre();
    sent(Qt::Key_Right);
    CHECK(centre() == still);
    CHECK(s.b.until([&] { return s.says() == "X 1 mm requested"; }) && s.settled() && s.moved(1));
    key(s.b.find<QCheckBox>("pendantEnabled"), Qt::Key_Right, Qt::ShiftModifier);
    s.looks();
    CHECK(s.moved(1));
    s.enable(false);
    s.looks();
    const QPointF before = centre();
    key(s.b.canvas(), Qt::Key_Right);
    CHECK(centre() != before);
    s.looks();
    CHECK(s.moved(1));
}

// The computer's own cameras, where this build has a way to them: none is opened. What it says reaches the program also from
// a file of its own.
void own_cameras() {
    const std::unique_ptr<artwork::CameraFeed> feed(artwork::system_camera(nullptr));
    if (!feed || !feed->cameras().empty()) return;
    QString said;
    QObject::connect(feed.get(), &artwork::CameraFeed::failed, [&](const QString &why) { said = why; });
    feed->open(QByteArray());
    // On a Mac the system answers first, for a program that is not installed as an application.
    check(said == "No camera was found." || said.startsWith("The system does not let KerfKite use the camera."), qPrintable("camera: " + said), __LINE__);
    feed->close();
}

void an_assistants_window_has_no_pad() {
    Script pad;
    Bench b(false);
    b.workstation.keep_to_itself();
    b.window.findChild<Pendant *>()->use_pads(std::make_unique<ScriptedPads>(pad));
    b.editor().show_section("Manual and pendant control");
    b.press("pendantRefresh");
    CHECK(b.find<QComboBox>("pendantDevice")->count() == 1 && pad.reads == 0 && b.find<QLabel>("pendantStatus")->text().contains("assistant"));
    b.editor().show_section("Phone pendant");  // nor a phone
    CHECK(b.until([&] { return b.button("phone-enable")->isEnabled(); }) && b.find<QLabel>("phone-pair-status")->text() == "Pairing is off.");
    CHECK(b.find<QComboBox>("phone-host")->count() == 0);
    b.press("phone-enable");
    CHECK(b.until([&] { return b.find<QLabel>("phone-pair-status")->text().contains("operator workstation"); }));
}

// ---- the camera ---------------------------------------------------------------------------------------------------

// A camera that does what the test says, and counts what is asked of it.
class ScriptedCamera : public artwork::CameraFeed {
public:
    std::vector<Name> cameras() override {
        ++listed;
        return {{"one", "Webcam"}, {"two", "Microscope"}};
    }
    void open(const QByteArray &id) override {
        ++opened;
        on = true;
        last = id;
    }
    void close() override { on = false; }
    void show(QColor colour) {
        QImage picture(1280, 720, QImage::Format_RGB32);
        picture.fill(Qt::white);
        for (int y = 200; y < 500; ++y)
            for (int x = 400; x < 900; ++x) picture.setPixelColor(x, y, colour);
        emit frame(picture);
    }
    int listed = 0, opened = 0;
    bool on = false;
    QByteArray last;
};

void live_camera() {
    Bench b(false);
    const auto words = [&](const char *name) { return b.find<QLabel>(name)->text(); };
    auto *panel = b.window.findChild<artwork::TracePanel *>("cameraTracePanel");
    auto *camera = new ScriptedCamera;
    panel->use_camera(camera);
    auto *video = b.find<QWidget>("traceVideo");
    b.editor().show_section("Image and camera line tracing");
    QApplication::processEvents();
    // Looking at the panel opens nothing, and asks for nothing.
    CHECK(camera->opened == 0 && camera->listed == 0 && !video->isVisible() && !b.button("traceCapture")->isEnabled() && !b.button("traceStop")->isEnabled());
    CHECK(!b.find<QLabel>("traceCameraHint")->isVisible());
    b.press("traceCamera");
    CHECK(camera->on && camera->last.isEmpty() && words("traceMessage") == "Waiting for the camera…" && !b.button("traceCamera")->isEnabled() && !b.button("traceCapture")->isEnabled());
    camera->show(Qt::gray);
    CHECK(video->isVisible() && b.button("traceCapture")->isEnabled() && words("traceMessage") == "Camera open. Capture freezes one image and releases the camera.");
    CHECK(panel->source().width == 0 && b.document().objects().empty());  // a live picture is only shown
    camera->show(Qt::black);
    if (!pictures.isEmpty()) {
        rest(b, 50);
        panel->grab().save(pictures + "/camera-live.png");
    }
    b.press("traceCapture");
    CHECK(!camera->on && !video->isVisible() && b.button("traceCamera")->isEnabled() && words("traceMessage").startsWith("Loaded 384 × 216 pixels"));
    // The frozen picture is the one that registration has, and what is traced comes from it.
    TraceSource &shared = TraceSource::of(b.editor());
    CHECK(shared.picture().size() == QSize(384, 216) && shared.name() == "Camera capture" && qGray(shared.picture().pixel(200, 100)) < 40);
    b.press("tracePreview");
    CHECK(words("traceMessage").startsWith("1 closed contours"));
    b.press("traceAdd");
    CHECK(b.document().objects().size() == 1 && string_of(b.document().objects().at(0), "name") == "Image contours · Camera capture");
    CHECK(b.document().project().dump().size() < 4000);  // the lines, not the picture
    // A frame that comes late, from a camera that was let go, shows and enables nothing.
    camera->show(Qt::black);
    CHECK(!video->isVisible() && !b.button("traceCapture")->isEnabled());
    // Stopped by its button, before and after the first picture.
    for (const bool shown : {false, true}) {
        b.press("traceCamera");
        if (shown) camera->show(Qt::black);
        b.press("traceStop");
        CHECK(!camera->on && !video->isVisible() && words("traceMessage") == "Camera stopped.");
    }
    // Another camera: the one before is let go, and the other opened only when it is asked for.
    b.press("traceCamera");
    auto *choice = b.find<QComboBox>("traceCameraChoice");
    CHECK(choice->count() == 3 && choice->itemText(2) == "Microscope");
    choice->setCurrentIndex(2);
    CHECK(!camera->on);
    b.press("traceCamera");
    CHECK(camera->on && camera->last == "two" && choice->currentIndex() == 2);
    // It is let go when the panel is folded or hidden, when the window is minimised, when a file is loaded, and when the window closes.
    b.editor().show_section("Text and 3D contours");
    CHECK(!camera->on);
    b.editor().show_section("Image and camera line tracing");
    QApplication::processEvents();
    CHECK(!camera->on);  // and not opened again by itself
    b.press("traceCamera");
    panel->window()->showMinimized();
    QApplication::processEvents();
    CHECK(!camera->on);
    panel->window()->showNormal();
    QApplication::processEvents();
    b.press("traceCamera");
    camera->show(Qt::black);
    b.press("camera-reg-demo");
    CHECK(!camera->on && !video->isVisible() && shared.name() == "Registration teaching card");
    // Refused, or taken by another program.
    b.press("traceCamera");
    emit camera->failed("The system does not let KerfKite use the camera.");
    CHECK(!camera->on && b.button("traceCamera")->isEnabled() && words("traceMessage") == "Camera unavailable or permission denied. The system does not let KerfKite use the camera." &&
          b.said() == words("traceMessage"));
    b.press("traceCamera");
    CHECK(camera->on);
    b.window.hide();
    QApplication::processEvents();
    CHECK(!camera->on);
    b.window.show();
    // An assistant's window has none, and a build without Qt Multimedia says what to do instead.
    b.workstation.keep_to_itself();
    const int opened = camera->opened, listed = camera->listed;
    b.press("traceCamera");
    CHECK(camera->opened == opened && camera->listed == listed && words("traceMessage").contains("assistant"));
    panel->use_camera(nullptr);
    b.editor().show_section("Image and camera line tracing");
    QApplication::processEvents();
    CHECK(!b.button("traceCamera")->isVisible() && b.find<QLabel>("traceCameraHint")->isVisible());
    b.workstation.close();
}

}  // namespace

void test_devices() {
    live_camera();
    pad_steps();
    pad_goes_away();
    pad_elsewhere();
    pad_and_a_job();
    pad_and_an_alarm();
    pad_stops_a_jog();
    own_cameras();
    arrows();
    an_assistants_window_has_no_pad();
    escape_from_anywhere();
}
