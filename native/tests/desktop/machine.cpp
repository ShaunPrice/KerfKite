// The machine part of the desktop editor, worked against the simulator and emulated controllers. No machine is moved.
#include <QBuffer>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QSlider>
#include <QTableWidget>
#include <QToolButton>
#include <clocale>
#include <future>

#include "../../desktop/machine/ui/panels.hpp"
#include "../../desktop/view3d.hpp"
#include "bench.hpp"
#include "child_process.hpp"
#include "static_files.hpp"
#include "web_transfer.hpp"

using namespace bench;
using kerfkite::ValueError;

namespace {

// A GRBL controller behind a port called FAKE, whose time runs many times faster than the clock.
struct Machine {
    explicit Machine(emulated::GrblSetup setup = emulated::GrblSetup()) : firmware(clock, setup) {
        options.open = [this](const std::string &) { return std::make_unique<emulated::EmulatedLink>(firmware, 0.01); };
        options.ports = [] { return std::vector<PortInfo>{{"FAKE", "emulated firmware"}}; };
        options.clock = [this] { return clock.now.load(); };
        options.wait = [this] {
            firmware.pause(0.0002);
            QThread::usleep(static_cast<unsigned long>(nap.load()));
            return false;
        };
    }
    std::atomic<int> nap{20};  // microseconds a turn of the transport's loop takes; more, to catch the machine in the middle of a move
    emulated::Clock clock;
    emulated::Grbl firmware;
    MachineOptions options;
    bool ran(const std::string &line) const { return std::find(firmware.executed.begin(), firmware.executed.end(), line) != firmware.executed.end(); }
};

bool idle(Bench &b) {
    return b.until([&] { return b.state().endsWith("Idle") && b.button("zero")->isEnabled(); });
}

void connect_port(Bench &b, const char *port) {
    auto *box = b.find<QComboBox>("port");
    CHECK(b.until([&] { return box->findData(port) >= 0; }));
    box->setCurrentIndex(box->findData(port));
    b.press("connect");
    CHECK(b.until([&] { return bool_of(b.editor().status(), "connected"); }));
}

template <class T> T *part(Bench &b) { return b.window.findChild<T *>(); }
QString label(Bench &b, const char *name) { return b.find<QLabel>(name)->text(); }
void set(Bench &b, const char *name, double value) { b.find<QDoubleSpinBox>(name)->setValue(value); }
void choose(Bench &b, const char *name, const QString &data) {
    auto *box = b.find<QComboBox>(name);
    CHECK(box->findData(data) >= 0);
    box->setCurrentIndex(box->findData(data));
    emit box->activated(box->currentIndex());
}
void tick(Bench &b, const char *name, bool on = true) { b.find<QCheckBox>(name)->setChecked(on); }
void type(Bench &b, const char *name, const QString &text) {
    auto *box = b.find<QLineEdit>(name);
    box->setText(text);
    emit box->textEdited(text);
}

// The panel on its own, whole.
void picture(Bench &b, QWidget *panel, const char *name) {
    if (pictures.isEmpty()) return;
    b.until([] { return false; }, 50);
    panel->grab().save(pictures + "/" + name + ".png");
}

// An answer of the workstation, past the window's own checks.
Json asked(Bench &b, const char *method, const char *path, Json data = Json::object()) {
    Json out;
    bool done = false;
    b.workstation.ask(method, path, std::move(data), [&](const Json &answer) { out = answer, done = true; });
    CHECK(b.until([&] { return done; }));
    return out;
}
std::string refusal(Bench &b, const char *path, Json data) { return string_of(asked(b, "POST", path, std::move(data)), "error"); }
void rest(Bench &b, int milliseconds) {
    b.until([] { return false; }, milliseconds);
}

// ---- set-up tools ----------------------------------------------------------------------------------------------

void set_up_said_once() {
    Bench b(false);
    connect_port(b, "simulator");
    CHECK(idle(b));
    // What was said of the plate and the probe holds for this set-up: not for another probing, after a job, or for the
    // controller that is connected next.
    auto *plate = b.find<QCheckBox>("setupProbeConfirmed"), *probe = b.find<QCheckBox>("levelConfirmed");
    tick(b, "setupProbeConfirmed");
    choose(b, "setupProbeAxes", "xyz");
    CHECK(!plate->isChecked());
    b.press("rectangle");
    b.press("preview");
    CHECK(b.says("Preview ready"));
    for (const char *name : {"setupProbeConfirmed", "levelConfirmed", "confirmed"}) tick(b, name);
    CHECK(b.until([&] { return b.button("run")->isEnabled(); }));
    b.press("run");
    CHECK(!plate->isChecked() && !probe->isChecked() && b.says("Job sent"));
    CHECK(idle(b));
    for (const char *name : {"setupProbeConfirmed", "levelConfirmed"}) tick(b, name);
    b.press("connect");
    CHECK(b.until([&] { return !bool_of(b.editor().status(), "connected"); }));
    connect_port(b, "simulator");
    CHECK(idle(b) && !plate->isChecked() && !probe->isChecked());
}

void setup_tools_on_the_simulator() {
    Bench b(false);
    for (const char *name : {"setupProbeRun", "setupMacroRun", "setupCalWrite", "levelProbe", "applyHead", "armPhone"}) CHECK(!b.button(name)->isEnabled());
    connect_port(b, "simulator");
    CHECK(idle(b));

    // The simulator's stock corner is 12.5 mm to the left of the cutter and 9.5 mm in front.
    b.editor().show_section("Zero on a touch plate");
    b.press("setupProbeRun");
    CHECK(b.said() == "Confirm the plate setup first");
    choose(b, "setupProbeAxes", "xyz");
    set(b, "setupProbeThickness", 12);
    set(b, "setupProbeWall", 8);
    CHECK(b.find<QDoubleSpinBox>("setupProbeTool")->value() == 3.175);
    // A cutter too wide for the plate is refused, and not taken for a narrower one.
    b.editor().act([&] { b.document().set("tool_diameter", 25.4); });
    tick(b, "setupProbeConfirmed");
    b.press("setupProbeRun");
    CHECK(b.says("Cutter diameter must be between 0.1 and 25"));
    b.editor().act([&] { b.document().set("tool_diameter", 3.175); });
    CHECK(b.until([&] { return b.button("setupProbeRun")->isEnabled(); }));
    tick(b, "setupProbeConfirmed");
    picture(b, b.button("setupProbeRun")->parentWidget(), "machine-touch-plate");
    b.picture("machine-window");
    b.press("setupProbeRun");
    CHECK(b.says("Work zero is the front-left corner of the stock"));
    CHECK(!b.find<QCheckBox>("setupProbeConfirmed")->isChecked());
    CHECK(idle(b));
    const Json &at = b.editor().status().at("position");
    CHECK(std::fabs(number_of(at, "x") - 10) < 1e-6 && std::fabs(number_of(at, "y") - 10) < 1e-6 && std::fabs(number_of(at, "z") - 17) < 1e-6);

    auto *list = b.find<QComboBox>("setupMacroList");
    CHECK(list->count() == 4);
    b.find<QLineEdit>("setupMacroName")->setText("To the corner");
    b.find<QPlainTextEdit>("setupMacroText")->setPlainText("G90\nG0 X0 Y0 ; the corner of the stock");
    b.press("setupMacroSave");
    CHECK(list->count() == 5 && list->currentText() == "To the corner" && b.said() == "Macro To the corner saved");
    b.press("setupMacroRun");
    CHECK(b.says("Macro finished: 2 lines sent"));
    CHECK(idle(b));
    const Json &log = b.editor().status().at("log");
    CHECK(log.at(log.size() - 1) == Json("G0 X0 Y0") && log.at(log.size() - 2) == Json("G90"));
    b.find<QPlainTextEdit>("setupMacroText")->setPlainText("$X");
    b.press("setupMacroRun");
    CHECK(b.said().contains("plain G-code words only"));
    auto *macros = part<Macros>(b);
    const QString file = b.folder.filePath("macros.json");
    macros->export_macros(file);
    b.press("setupMacroDelete");
    CHECK(list->count() == 4);
    macros->import_macros(file);
    CHECK(list->count() == 5 && b.said() == "5 macros imported");
    CHECK(b.editor().store().read("sender-macros").at("macros").size() == 5);
    write_file(file, "{\"format\":\"other\"}");
    macros->import_macros(file);
    CHECK(b.said() == "This is not a KerfKite macro library" && list->count() == 5);
    b.editor().show_section("Macros");
    picture(b, b.button("setupMacroRun")->parentWidget(), "machine-macros");

    // A setting written and read back, exported, and an axis calibrated.
    b.press("setupSettingsRefresh");
    CHECK(b.until([&] { return b.window.findChild<QLineEdit *>("setting_30") != nullptr; }));
    CHECK(refusal(b, "/api/setup/setting", Json{{"confirmed", true}, {"key", "100"}, {"value", 80}}).empty());
    CHECK(b.until([&] { return number_of(b.editor().status().at("settings"), "100") == 80; }));
    b.press("setupSettingsRefresh");
    CHECK(b.until([&] { return b.window.findChild<QLineEdit *>("setting_100") != nullptr; }));
    b.find<QLineEdit>("setting_30")->setText("24000");
    CHECK(b.until([&] { return b.button("write_30")->isEnabled(); }));
    b.press("write_30");
    CHECK(b.says("$30 is now 24000"));
    CHECK(b.find<QLineEdit>("setting_30")->text() == "24000");
    // What is being typed stays through another setting's write, and goes when the settings are asked for.
    b.find<QLineEdit>("setting_100")->setText("81.");
    b.find<QLineEdit>("setting_30")->setText("23000");
    CHECK(b.until([&] { return b.button("write_30")->isEnabled(); }));
    b.press("write_30");
    CHECK(b.says("$30 is now 23000") && b.find<QLineEdit>("setting_100")->text() == "81.");
    b.press("setupSettingsRefresh");
    CHECK(b.until([&] { return b.find<QLineEdit>("setting_100")->text() == "80"; }));
    b.find<QLineEdit>("setting_30")->setText("24000");
    CHECK(b.until([&] { return b.button("write_30")->isEnabled(); }));  // the rows are new, and wait for the next status
    b.press("write_30");
    CHECK(b.says("$30 is now 24000"));
    b.find<QLineEdit>("setting_30")->setText("fast");
    CHECK(b.until([&] { return b.button("write_30")->isEnabled(); }));
    b.press("write_30");
    CHECK(b.said() == "Enter a number for the setting");
    const QString settings = b.folder.filePath("settings.json");
    part<ControllerSettings>(b)->export_settings(settings);
    CHECK(b.says("Settings exported"));
    const Json exported = Json::parse(read_file(settings));
    CHECK(string_of(exported, "format") == "kerfkite-controller-settings/1" && exported.at("settings").at("30") == Json(24000) && exported.at("settings").at("100") == Json(80));
    b.editor().show_section("Controller settings");
    picture(b, b.button("setupSettingsRefresh")->parentWidget(), "machine-settings");
    CHECK(b.find<QDoubleSpinBox>("setupCalSteps")->value() == 80);
    set(b, "setupCalMeasured", 99.2);
    CHECK(label(b, "setupCalResult") == "Corrected: 80.645 steps per mm (+0.806%)");
    CHECK(b.until([&] { return b.button("setupCalWrite")->isEnabled(); }));
    b.press("setupCalWrite");
    CHECK(b.says("X now has 80.645 steps per mm"));
    CHECK(number_of(b.editor().status().at("settings"), "100") == 80.645 && b.find<QDoubleSpinBox>("setupCalMeasured")->value() == 100);
    set(b, "setupCalMeasured", 40);
    CHECK(label(b, "setupCalResult").contains("Check the measurement"));
    b.editor().show_section("Calibrate an axis");
    picture(b, b.button("setupCalWrite")->parentWidget(), "machine-calibrate");
    CHECK(b.until([&] { return b.button("setupCalWrite")->isEnabled(); }));
    b.press("setupCalWrite");
    CHECK(b.said().contains("Check the measurement") && number_of(b.editor().status().at("settings"), "100") == 80.645);

    // A surfacing job in the drawing, with its own operation.
    b.editor().act([&] { b.document().edit([](Document::Parts &p) { p.settings["width"] = 300, p.settings["height"] = 180, p.settings["mode"] = "laser"; }); });
    CHECK(b.find<QDoubleSpinBox>("setupSurfaceWidth")->value() == 300 && b.find<QDoubleSpinBox>("setupSurfaceHeight")->value() == 180);
    b.editor().show_section("Surface the spoilboard");
    picture(b, b.button("setupSurfaceAdd")->parentWidget(), "machine-surface");
    set(b, "setupSurfaceStep", 40);
    b.press("setupSurfaceAdd");
    CHECK(b.said().contains("must not be more than the cutter diameter") && b.document().objects().empty());
    set(b, "setupSurfaceStep", 15);
    b.press("setupSurfaceAdd");
    CHECK(b.said().contains("Surfacing job added") && b.document().objects().size() == 1 && b.editor().selected() == 0);
    const Json object = b.document().objects().at(0);
    CHECK(string_of(object, "name") == "Spoilboard surfacing" && string_of(object.at("operationSettings"), "mode") == "router" &&
          number_of(object.at("operationSettings"), "tool_diameter") == 25.4 && number_of(object.at("operationSettings"), "depth") == .5);
    CHECK((b.document().bounds(0) == Box{12.7, 12.7, 287.3, 167.3}));
    b.editor().act([&] { b.document().set("mode", "router"); });
    b.press("preview");
    CHECK(b.says("Preview ready"));
    bool deep = false;
    for (const Json &line : b.editor().preview().at("lines")) deep = deep || line.get<std::string>().find("Z-0.500") != std::string::npos;
    CHECK(deep);
}

void setup_tools_on_simulated_marlin() {
    Bench b(false);
    b.editor().act([&] { b.document().set("protocol", "marlin"); });
    connect_port(b, "simulator");
    CHECK(idle(b));
    set(b, "setupProbeThickness", 12);
    tick(b, "setupProbeConfirmed");
    b.press("setupProbeRun");
    CHECK(b.says("Work Z zero is the stock surface"));
    CHECK(asked(b, "GET", "/api/setup").at("report").at("position") == Json::array({Json(0), Json(0), Json(17)}));
    b.press("setupSettingsRefresh");
    CHECK(b.until([&] { return b.window.findChild<QLineEdit *>("setting_M92_X") != nullptr; }));
    CHECK(!b.button("setupSettingsStore")->isHidden());
    CHECK(b.find<QDoubleSpinBox>("setupCalSteps")->value() == 80);
    set(b, "setupCalMeasured", 99.2);
    CHECK(b.until([&] { return b.button("setupCalWrite")->isEnabled(); }));
    b.press("setupCalWrite");
    CHECK(b.says("X now has 80.645 steps per mm"));
    CHECK(number_of(asked(b, "GET", "/api/setup").at("report").at("settings").at("M92"), "X") == 80.645);
    CHECK(b.until([&] { return b.button("setupSettingsStore")->isEnabled(); }));
    b.press("setupSettingsStore");
    CHECK(b.says("Settings stored in the controller"));
}

void setup_tools_on_an_emulated_controller() {
    emulated::GrblSetup setup;
    setup.homing = true;
    setup.homing_seconds = 2;
    Machine m(setup);
    Bench b(true, m.options);
    connect_port(b, "FAKE");
    CHECK(b.until([&] { return b.state() == "Alarm"; }));
    // Locked: nothing but home and unlock is offered, and the workstation refuses the rest by itself too.
    for (const char *name : {"setupProbeRun", "setupMacroRun", "setupCalWrite", "levelProbe", "applyHead", "armPhone", "zero"}) CHECK(!b.button(name)->isEnabled());
    const Json plate{{"confirmed", true}, {"axes", "z"}, {"thickness", 12}, {"feed", 150}};
    CHECK(refusal(b, "/api/setup/probe", plate).find("locked") != std::string::npos);
    CHECK(refusal(b, "/api/setup/macro", Json{{"confirmed", true}, {"lines", Json::array({Json("G0 X5")})}}).find("locked") != std::string::npos);
    CHECK(refusal(b, "/api/setup/setting", Json{{"confirmed", true}, {"key", "100"}, {"value", 81}}).find("locked") != std::string::npos);
    CHECK(refusal(b, "/api/head", Json{{"confirmed", true}, {"mode", "laser"}}).find("idle") != std::string::npos);
    CHECK(m.firmware.moved == 0 && m.firmware.executed.empty() && m.firmware.written.empty());
    b.press("home");
    CHECK(idle(b));
    CHECK(refusal(b, "/api/setup/probe", Json{{"axes", "z"}, {"thickness", 12}}).find("Confirm") != std::string::npos);

    // The plate's top is at machine Z 52; the work surface is its thickness below.
    m.firmware.surface = 52;
    m.nap = 3000;
    set(b, "setupProbeThickness", 12);
    tick(b, "setupProbeConfirmed");
    b.press("setupProbeRun");
    CHECK(!b.button("setupProbeRun")->isEnabled() && b.until([&] { return bool_of(b.editor().status(), "active"); }));
    // While it probes nothing else is taken.
    CHECK(!b.button("setupMacroRun")->isEnabled() && !refusal(b, "/api/setup/macro", Json{{"confirmed", true}, {"lines", Json::array({Json("G0 X5")})}}).empty());
    CHECK(b.says("Work Z zero is the stock surface"));
    m.nap = 20;
    CHECK(std::fabs(m.firmware.offset[2] - 40) < .01 && m.firmware.offset[0] == 0 && std::fabs(m.firmware.at[2] - 57) < .01);

    // A plate that is not touched: the probe ends in an alarm, and work zero stays as it was.
    CHECK(idle(b));
    m.firmware.surface = 10;
    tick(b, "setupProbeConfirmed");
    b.press("setupProbeRun");
    CHECK(b.says("Probing stopped: ALARM:5"));
    CHECK(b.said().contains("Work zero was not set completely") && std::fabs(m.firmware.offset[2] - 40) < .01);
    CHECK(b.until([&] { return b.button("unlock")->isEnabled(); }) && !b.button("setupProbeRun")->isEnabled());
    CHECK(b.until([&] { return !bool_of(b.editor().status(), "commanding"); }));
    b.press("home");
    CHECK(idle(b));

    // One setting, written once and read back.
    b.press("setupSettingsRefresh");
    CHECK(b.until([&] { return b.window.findChild<QLineEdit *>("setting_100") != nullptr; }));
    b.find<QLineEdit>("setting_100")->setText("80.125");
    CHECK(b.until([&] { return b.button("write_100")->isEnabled(); }));
    b.press("write_100");
    CHECK(b.says("$100 is now 80.125"));
    CHECK(m.firmware.written.size() == 1 && m.firmware.written[100] == 80.125 && b.find<QDoubleSpinBox>("setupCalSteps")->value() == 80.125);

    // The mounted head: outputs off first, then the mode, then the settings read again.
    CHECK(idle(b));
    b.editor().act([&] { b.document().set("mode", "laser"); });
    b.press("applyHead");
    CHECK(b.says("Outputs off and mode requested"));
    CHECK(b.until([&] { return number_of(b.editor().status().at("settings"), "32") == 1; }));
    CHECK(m.firmware.laser == 1 && !m.firmware.spindle && m.ran("M5"));

    // A macro that a limit switch ends.
    CHECK(idle(b));
    m.nap = 3000;
    b.find<QPlainTextEdit>("setupMacroText")->setPlainText("G91\nG1 X200 F600\nG90");
    b.press("setupMacroRun");
    CHECK(b.until([&] { return b.state() == "Run" && m.firmware.where(0) > 5; }));
    // Whichever is first told of it, the panel or the status line: what already names the alarm is not replaced by it alone.
    const QString alarm = "ALARM:1 (a limit switch was hit; the position may be lost)";
    b.editor().say("The macro stopped: " + alarm, true);
    bool alone = false;
    const auto watched = QObject::connect(b.window.statusBar(), &QStatusBar::messageChanged, [&](const QString &said) { alone = alone || said == alarm; });
    m.firmware.hit_limit_switch();
    m.nap = 20;
    CHECK(b.until([&] { return string_of(b.editor().status(), "error") == alarm.toStdString(); }));
    rest(b, 700);
    CHECK(b.says("The macro stopped: ALARM:1") && !alone);
    QObject::disconnect(watched);
    CHECK(b.until([&] { return bool_of(b.editor().status(), "position_lost") && !b.button("setupMacroRun")->isEnabled(); }));
    CHECK(b.until([&] { return b.button("home")->isEnabled(); }));
    CHECK(refusal(b, "/api/setup/probe", plate).find("Unlock or Home") != std::string::npos);

    // Stop in the middle of a probe.
    CHECK(b.until([&] { return b.button("home")->isEnabled(); }));
    b.press("home");
    CHECK(idle(b));
    m.nap = 3000;
    tick(b, "setupProbeConfirmed");
    b.press("setupProbeRun");
    CHECK(b.until([&] { return b.state() == "Run" && m.firmware.where(2) < 59.5; }));
    const double was = m.firmware.offset[2];
    emit b.button("stop")->pressed();
    CHECK(b.says("Probing stopped: Stopped."));
    CHECK(m.firmware.offset[2] == was && label(b, "setupProbeState").contains("not set completely"));
    b.workstation.close();
}

// ---- probe levelling -------------------------------------------------------------------------------------------

void levelling() {
    Bench b(false);
    b.press("rectangle");
    b.editor().act([&] {
        b.document().edit([](Document::Parts &p) { p.settings["width"] = 300, p.settings["height"] = 180, p.settings["depth"] = p.settings["step"] = .1, p.settings["feed"] = 1200; });
    });
    connect_port(b, "simulator");
    CHECK(idle(b));
    b.editor().show_section("Probe levelling");
    CHECK(!b.find<QCheckBox>("levelUse")->isEnabled());
    b.press("levelProbe");
    CHECK(b.said() == "Generate a current preview first");
    b.press("preview");
    CHECK(b.says("Preview ready"));
    const size_t plain = b.editor().preview().at("lines").size();
    b.press("levelProbe");
    CHECK(b.said() == "Confirm the probe setup first");
    set(b, "levelSpacing", 15);
    tick(b, "levelConfirmed");
    b.press("levelProbe");
    CHECK(b.says("Surface probed. The next run follows it"));
    CHECK(label(b, "levelState").startsWith("Surface probed at ") && b.find<QCheckBox>("levelUse")->isChecked() && !b.find<QCheckBox>("levelConfirmed")->isChecked());
    picture(b, b.button("levelProbe")->parentWidget(), "machine-levelling");
    const QString file = b.folder.filePath("levelled.nc");
    part<Levelling>(b)->export_program(file);
    CHECK(b.says("Levelled G-code exported"));
    const QString levelled = QString::fromStdString(read_file(file));
    CHECK(static_cast<size_t>(levelled.count('\n')) > plain);

    // The run follows the surface; a start from the phone cannot.
    CHECK(bool_of(b.editor().run_request(), "leveled"));
    tick(b, "confirmed");
    CHECK(b.until([&] { return b.button("armPhone")->isEnabled(); }));
    b.press("armPhone");
    CHECK(b.said().contains("A levelled job starts from this workstation"));
    b.press("run");
    CHECK(b.says("Job sent: " + QString::number(levelled.count('\n')).toUtf8() + " lines"));
    CHECK(b.until([&] { return idle(b) && number_of(b.editor().status(), "progress") == 100; }, 60000));
    b.press("zero");
    CHECK(b.until([&] { return label(b, "levelState") == "No surface probed"; }));
    CHECK(!b.find<QCheckBox>("levelUse")->isEnabled() && !b.find<QCheckBox>("levelUse")->isChecked());

    // Stopped half way: no surface is taken from what was probed.
    CHECK(idle(b));
    tick(b, "levelConfirmed");
    b.press("levelProbe");
    CHECK(b.says("Probing started"));
    emit b.button("stop")->pressed();
    CHECK(b.until([&] { return b.said() == "Probing was cancelled"; }));
    CHECK(!b.find<QCheckBox>("levelUse")->isEnabled());
}

void levelling_on_an_emulated_controller() {
    Machine m;
    Bench b(true, m.options);
    b.press("rectangle");
    b.editor().act([&] { b.document().edit([](Document::Parts &p) { p.settings["width"] = 300, p.settings["height"] = 200, p.settings["depth"] = p.settings["step"] = .1; }); });
    connect_port(b, "FAKE");
    CHECK(idle(b));
    b.press("zero");
    CHECK(idle(b));
    b.press("preview");
    CHECK(b.says("Preview ready"));
    m.firmware.surface = -.4;
    set(b, "levelSpacing", 30);
    tick(b, "levelConfirmed");
    b.press("levelProbe");
    CHECK(b.says("Surface probed"));
    CHECK(m.firmware.at[2] > -.4 && std::fabs(m.firmware.offset[2] + .4) < .01 && !m.firmware.spindle);
    // A board that is not where the probe looks.
    CHECK(idle(b));
    m.firmware.surface = -30;
    tick(b, "levelConfirmed");
    b.press("levelProbe");
    CHECK(b.says("Probing did not finish: ALARM:5"));
    CHECK(!b.find<QCheckBox>("levelUse")->isChecked());
    CHECK(b.until([&] { return b.button("unlock")->isEnabled() && !b.button("levelProbe")->isEnabled(); }));
    b.workstation.close();
}

// ---- the keyboard pendant --------------------------------------------------------------------------------------

void keyboard_pendant() {
    Machine m;
    Bench b(true, m.options);
    connect_port(b, "FAKE");
    CHECK(idle(b));
    CHECK(b.until([&] { return b.find<FirstSetup>("firstSetup")->isVisible(); }));
    b.press("setup-later");
    const auto press = [&](QWidget *to, int key, bool repeat = false, Qt::KeyboardModifiers with = Qt::NoModifier) {
        QKeyEvent event(QEvent::KeyPress, key, with, QString(), repeat);
        QApplication::sendEvent(to, &event);
    };
    const auto settled = [&] { return b.until([&] { return b.state() == "Idle" && !bool_of(b.editor().status(), "commanding") && !bool_of(b.editor().status(), "active"); }); };
    auto *canvas = b.canvas();
    b.window.activateWindow();
    b.editor().show_section("Manual and pendant control");
    QApplication::processEvents();
    CHECK(b.window.isActiveWindow());
    canvas->setFocus();
    press(canvas, Qt::Key_Right);  // off: the key is the drawing's
    rest(b, 200);
    CHECK(m.firmware.moved == 0);
    tick(b, "pendantEnabled");
    // The drawing and the 3D view never pass a key on to the machine.
    press(canvas, Qt::Key_Right);
    press(canvas, Qt::Key_PageDown);
    CHECK(label(b, "pendantStatus").startsWith("The drawing has the keyboard"));
    View3D solid(&b.window);
    press(&solid, Qt::Key_Up);
    rest(b, 200);
    CHECK(m.firmware.moved == 0);
    auto *tab = b.find<QToolButton>("tab_control");
    tab->setFocus();
    press(tab, Qt::Key_Left);  // from tab to tab
    rest(b, 200);
    CHECK(m.firmware.moved == 0);
    auto *panel = b.find<QCheckBox>("pendantEnabled");
    panel->setFocus();
    picture(b, b.button("pendantHold")->parentWidget(), "machine-pendant");
    press(panel, Qt::Key_Right);
    press(panel, Qt::Key_Right, true);  // held down: one press, one step
    press(panel, Qt::Key_Up);           // one axis at a time
    CHECK(b.until([&] { return label(b, "pendantStatus") == "X 1 mm requested"; }) && settled());
    CHECK(std::fabs(m.firmware.at[0] - 1) < 1e-6 && m.firmware.at[1] == 0);
    choose(b, "pendantStep", "0.1");
    press(panel, Qt::Key_PageDown);
    CHECK(b.until([&] { return label(b, "pendantStatus") == "Z -0.1 mm requested"; }) && settled());
    CHECK(std::fabs(m.firmware.at[2] + .1) < 1e-6);
    press(panel, Qt::Key_Left, false, Qt::ControlModifier);
    b.find<QDoubleSpinBox>("pendantFeed")->setFocus();
    press(b.find<QDoubleSpinBox>("pendantFeed"), Qt::Key_Down);  // the field's own
    rest(b, 200);
    CHECK(std::fabs(m.firmware.moved - 1.1) < 1e-6 && b.find<QDoubleSpinBox>("pendantFeed")->value() == 250);
    // A machine that is busy is not jogged, and a jog asked for before the pendant is off is not sent after it.
    panel->setFocus();
    choose(b, "pendantStep", "10");
    set(b, "pendantFeed", 5);  // two minutes of its own time
    press(panel, Qt::Key_Right);
    CHECK(b.until([&] { return b.state() == "Jog"; }));
    press(panel, Qt::Key_Up);
    CHECK(b.until([&] { return label(b, "pendantStatus") == "Jog skipped: controller must be connected and idle"; }));
    CHECK(b.button("pendantHold")->isEnabled());
    b.press("pendantHold");
    CHECK(b.until([&] { return b.state() == "Idle"; }) && !b.find<QCheckBox>("pendantEnabled")->isChecked());
    const double stood = m.firmware.moved;
    CHECK(stood < 11 && m.firmware.at[1] == 0);
    tick(b, "pendantEnabled");
    CHECK(settled());
    press(panel, Qt::Key_Up);
    tick(b, "pendantEnabled", false);
    rest(b, 300);
    CHECK(m.firmware.moved == stood);
    // It goes off by itself with the panel, and with the window's keyboard.
    tick(b, "pendantEnabled");
    b.editor().show_section("Operation");
    CHECK(!b.find<QCheckBox>("pendantEnabled")->isChecked() && label(b, "pendantStatus") == "Disabled after leaving manual controls");
    b.editor().show_section("Manual and pendant control");
    tick(b, "pendantEnabled");
    QEvent away(QEvent::WindowDeactivate);
    QApplication::sendEvent(&b.window, &away);
    CHECK(!b.find<QCheckBox>("pendantEnabled")->isChecked());
    // Reset stops a jog at once.
    b.window.activateWindow();
    tick(b, "pendantEnabled");
    b.press("pendant_Y+");
    CHECK(b.until([&] { return b.state() == "Jog"; }));
    const int asked = questions;
    b.press("pendantReset");
    CHECK(b.until([&] { return b.state() == "Stopped"; }) && m.firmware.resets == 1 && questions == asked);  // no question while it moves
    press(panel, Qt::Key_Right);
    rest(b, 200);
    CHECK(refusal(b, "/api/command", Json{{"action", "jog"}, {"axis", "X"}, {"distance", 1}, {"feed", 300}}).find("Unlock or Home") != std::string::npos);
    b.workstation.close();
}

// ---- machine profiles, and a machine that is not known yet -----------------------------------------------------

void profiles() {
    Bench b(false);
    auto *panel = part<Profiles>(b);
    auto *list = b.find<QComboBox>("profile");
    CHECK(b.until([&] { return list->count() == 3; }));
    CHECK(list->currentIndex() == 0 && label(b, "profileHint").contains("750 × 400 mm"));
    choose(b, "profile", "generic-xpro-v5");
    CHECK(b.document().number("width") == 600 && b.document().number("height") == 400 && b.document().extra("machineProfile").is_null() && label(b, "profileHint").contains("simulator only"));
    b.find<QLineEdit>("machine-name")->setText("Bench router");
    set(b, "machine-width", 420);
    set(b, "machine-height", 297.5);
    set(b, "machine-z", 60);
    choose(b, "machine-dialect", "grblhal");
    b.press("machine-save");
    const Json kept = b.document().extra("machineProfile");
    CHECK(string_of(kept, "name") == "Bench router" && number_of(kept, "height") == 297.5 && number_of(kept, "zTravel") == 60 && string_of(kept, "id").compare(0, 5, "user-") == 0);
    CHECK(b.document().number("width") == 420 && b.document().setting("protocol") == Json("grblhal") && list->count() == 4 && list->currentIndex() == 3);
    b.act("undo");  // one step
    CHECK(b.document().number("width") == 600 && b.document().extra("machineProfile").is_null() && list->currentIndex() == 0);
    b.act("redo");
    CHECK(list->currentIndex() == 3 && b.document().number("width") == 420);
    b.editor().show_section("My machine profiles");
    picture(b, b.button("machine-save")->parentWidget(), "machine-profiles");
    set(b, "machine-z", 0);  // not known
    b.press("machine-update");
    CHECK(b.document().extra("machineProfile").at("zTravel").is_null() && b.editor().store().read("machines").at(0).at("zTravel").is_null());
    // Artwork that would be left outside.
    b.press("rectangle");
    b.editor().act([&] { b.document().place(0, {300, 10, 400, 50}); });
    choose(b, "profile", "generic-grbl");
    CHECK(b.document().number("width") == 300);  // the example areas, as in the web editor, are not checked
    choose(b, "profile", text(string_of(kept, "id")));
    set(b, "machine-width", 350);
    b.press("machine-update");
    CHECK(b.said().contains("excludes existing artwork") && b.document().number("width") == 420);
    // A file, looked at before it is kept.
    const QString file = b.folder.filePath("profile.json");
    set(b, "machine-width", 420);
    panel->export_profile(file);
    CHECK(string_of(Json::parse(read_file(file)), "format") == "kerfkite-machine/1");
    b.find<QLineEdit>("machine-name")->setText("");
    b.press("machine-save");
    CHECK(b.said().contains("Enter a machine name"));
    panel->import_profile(file);
    CHECK(b.find<QLineEdit>("machine-name")->text() == "Bench router" && !b.button("machine-update")->isEnabled() && list->count() == 4);
    write_file(file, R"({"format":"kerfkite-machine/1","profile":{"name":"Vast","width":5000,"height":10,"zTravel":null,"protocol":"grbl"}})");
    panel->import_profile(file);
    CHECK(b.said().contains("between 1 and 2,000 mm"));
    // Forgotten here, it stays with the project; a project from elsewhere brings its own.
    b.press("machine-forget");
    CHECK(list->count() == 4 && list->currentText().endsWith("project copy") && b.editor().store().read("machines").empty());
    const std::string project = b.document().save();
    b.document().clear();
    b.editor().act([] {});
    CHECK(list->currentIndex() == 0);
    const QString saved = b.folder.filePath("a.cncstudio.json");
    write_file(saved, project);
    CHECK(b.window.open(saved) && list->currentText() == "Bench router · project copy" && label(b, "profileHint") == "Saved design profile · Bench router");
}

void a_machine_not_known_yet() {
    emulated::GrblSetup setup;
    setup.homing = true;
    Machine m(setup);
    Bench b(true, m.options);
    auto *offer = b.find<FirstSetup>("firstSetup");
    b.press("rectangle");
    b.editor().act([&] { b.document().edit([](Document::Parts &p) { p.settings["feed"] = 9000, p.settings["mode"] = "laser"; }); });
    const Json before = b.document().settings();
    connect_port(b, "FAKE");
    CHECK(b.until([&] { return offer->isVisible(); }));
    CHECK(!offer->isModal() && b.button("stop")->isEnabled());
    auto *rows = b.find<QTableWidget>("setup-rows");
    const auto row = [&](const char *setting) {
        for (int i = 0; i < rows->rowCount(); ++i)
            if (rows->item(i, 0)->text() == setting) return rows->item(i, 1)->text() + ": " + rows->item(i, 2)->text();
        return QString();
    };
    CHECK(row("$130") == "X travel: 300 mm" && row("$112") == "Z fastest feed: 800 mm/min" && row("$102") == "Z steps for a millimetre: 400");
    CHECK(row("$22").startsWith("Homing: On") && row("$20").startsWith("Soft limits: Off") && row("$32").startsWith("Laser mode: Off") && row("$30").endsWith(": 1000"));
    CHECK(b.find<QLineEdit>("setup-name")->text() == "Grbl 1.1h.20190825 · 300 × 200 mm");
    picture(b, offer, "machine-first-setup");
    // Refused, nothing is different: not the project, not the library, and never the controller.
    b.press("setup-later");
    CHECK(!offer->isVisible() && b.document().settings() == before && b.editor().store().read("machines").is_null());
    b.press("connect");
    CHECK(b.until([&] { return b.state() == "Not connected"; }));
    connect_port(b, "FAKE");
    CHECK(b.until([&] { return label(b, "machine-info").contains("not set up yet"); }) && !offer->isVisible());
    // Asked for, it comes back. The drawing is a rectangle of 80 x 40 mm at 10, 10.
    b.press("machine-read");
    CHECK(b.until([&] { return offer->isVisible(); }));
    set(b, "setup-width", 50);
    b.press("setup-save");
    CHECK(offer->isVisible() && label(b, "setup-problem").contains("excludes existing artwork") && b.editor().store().read("machines").is_null());
    set(b, "setup-width", 0);
    b.press("setup-save");
    CHECK(offer->isVisible() && label(b, "setup-problem").contains("X and Y travel"));
    set(b, "setup-width", 280);
    b.find<QLineEdit>("setup-name")->setText("Garage router");
    b.press("setup-save");
    CHECK(!offer->isVisible() && b.document().number("width") == 280 && b.document().number("height") == 200);
    CHECK(b.document().number("feed") == 5000 && b.document().setting("mode") == Json("router"));
    CHECK(string_of(b.document().extra("machineProfile"), "name") == "Garage router" && string_of(b.document().extra("machineProfile"), "source").find("Grbl 1.1h") != std::string::npos);
    CHECK(label(b, "machine-info").contains("New machine: Garage router") && label(b, "machine-info").contains("Feed lowered to the controller limit of 5000"));
    b.act("undo");
    CHECK(b.document().settings() == before && b.document().extra("machineProfile").is_null());
    // Known from now on: another project follows it without a question.
    b.press("connect");
    CHECK(b.until([&] { return b.state() == "Not connected"; }));
    connect_port(b, "FAKE");
    CHECK(b.until([&] { return b.said().contains("Recognised Garage router"); }));
    CHECK(!offer->isVisible() && b.document().number("width") == 280);
    CHECK(m.firmware.moved == 0 && m.firmware.executed.empty() && m.firmware.written.empty() && m.firmware.resets == 0);
    b.workstation.close();
}

// ---- the phone -------------------------------------------------------------------------------------------------

struct Answer {
    int status = 0;
    Json body;
    std::string error;
};

// What a phone asks over the network, through the same program that carries the pendant's TLS.
struct PhoneBench {
    explicit PhoneBench(bool hardware = false, MachineOptions machine = MachineOptions()) : b(options(hardware), std::move(machine)) {}
    static kerfkite::server::Options options(bool hardware) {
        kerfkite::server::Options out;
        out.enable_hardware = hardware;
        out.monitor_port = 0;
        out.monitor_host = "127.0.0.1";
        const std::string here = kerfkite::server::program_directory("");
        out.static_dir = kerfkite::server::find_static_dir("", (here + "/").c_str());
        for (const char *name : {"/kerfkite-pendant-tls", "/kerfkite-pendant-tls.exe"})
            if (kerfkite::server::file_exists(here + name)) out.pendant_tls = here + name;
        return out;
    }
    Answer call(const std::string &method, const std::string &path, const Json &body = Json(), bool paired = true) const {
        Json request{{"method", method}, {"url", base + path}, {"timeout_seconds", 5}, {"limit", 1000000}, {"headers", Json{{"Content-Type", "application/json"}}}};
        if (paired) request["headers"]["Authorization"] = "Bearer " + token;
        if (!body.is_null()) request["body"] = body.dump();
        const Json got = kerfkite::server::relay_fetch(b.workstation.tls_program(), request, 60);
        Answer out;
        out.status = static_cast<int>(number_of(got, "status"));
        out.error = string_of(got, "error");
        out.body = Json::parse(QByteArray::fromBase64(QByteArray::fromStdString(string_of(got, "body"))).toStdString(), nullptr, false);
        return out;
    }
    // While the window goes on working, as a phone is another program.
    Answer ask(const std::string &method, const std::string &path, const Json &body = Json(), bool paired = true) {
        auto answer = std::async(std::launch::async, [=] { return call(method, path, body, paired); });
        CHECK(b.until([&] { return answer.wait_for(std::chrono::seconds(0)) == std::future_status::ready; }, 60000));
        return answer.get();
    }
    Json status() { return ask("GET", "/api/status").body; }
    Answer act(const char *action) {
        const Json seen = status();
        return ask("POST", "/api/action", Json{{"action", action}, {"control_epoch", string_of(seen, "control_epoch")}, {"as_of", seen.at("as_of")}});
    }
    void pair(bool plain) {
        b.editor().show_section("Phone pendant");
        CHECK(b.until([&] { return label(b, "phone-pair-status") == "Pairing is off." && b.button("phone-enable")->isEnabled(); }));
        CHECK(!b.find<QCheckBox>("phone-plaintext")->isHidden());
        tick(b, "phone-plaintext", plain);
        b.press("phone-enable");
        CHECK(b.until([&] { return b.button("phone-disable")->isVisible(); }));
        b.find<QComboBox>("phone-host")->setCurrentText("127.0.0.1");
        link = b.find<QLineEdit>("phone-link")->text();
        base = text(link.section("/#", 0, 0));
        token = text(link.section("token=", 1).section('&', 0, 0));
    }
    void arm() {
        b.press("preview");
        CHECK(b.says("Preview ready"));
        CHECK(b.until([&] { return b.button("armPhone")->isEnabled(); }));
        tick(b, "confirmed");
        b.press("armPhone");
        CHECK(b.says("Preview armed"));
        CHECK(!b.find<QCheckBox>("confirmed")->isChecked());
    }
    Bench b;
    QString link;
    std::string base, token;
};

// Whether something listens at the port of an address.
bool taken(const std::string &base) {
    try {
        kerfkite::http::Server("127.0.0.1", std::stoi(base.substr(base.rfind(':') + 1)));
        return false;
    } catch (const std::runtime_error &) {
        return true;
    }
}

void phone_pendant() {
    PhoneBench p;
    if (p.b.workstation.tls_program().empty()) return std::puts("no kerfkite-pendant-tls: the phone is not tested"), void();
    Bench &b = p.b;
    p.pair(true);
    CHECK(p.link.startsWith("http://127.0.0.1:") && !b.find<QLabel>("phone-qr")->isHidden() && !b.find<QLabel>("phone-qr")->pixmap().isNull());
    CHECK(label(b, "phone-pair-status").contains("can be read on this network"));
    picture(b, b.button("armPhone")->parentWidget(), "machine-phone");
    b.find<QComboBox>("phone-host")->setCurrentText("not a host");
    CHECK(b.find<QLineEdit>("phone-link")->text().isEmpty() && !b.button("phone-copy")->isEnabled() && b.find<QLabel>("phone-qr")->isHidden());
    b.find<QComboBox>("phone-host")->setCurrentText("127.0.0.1");
    CHECK(p.ask("GET", "/api/status", Json(), false).status == 401);
    CHECK(p.ask("GET", "/").status == 200);  // the page for a phone's browser
    connect_port(b, "simulator");
    CHECK(idle(b));
    b.press("rectangle");
    CHECK(p.act("start").status == 400);

    // Not without the confirmation, and never what is no longer on the screen.
    b.press("preview");
    CHECK(b.says("Preview ready"));
    CHECK(b.until([&] { return b.button("armPhone")->isEnabled(); }));
    b.press("armPhone");
    CHECK(b.said() == "Confirm setup first" && !bool_of(p.status(), "armed"));
    p.arm();
    CHECK(bool_of(p.status(), "armed"));
    b.editor().act([&] { b.document().set("feed", 211); });  // the drawing's settings
    CHECK(label(b, "armNotice").contains("Confirming disarm"));
    CHECK(b.until([&] { return label(b, "armNotice") == "Phone Start is disarmed."; }) && !bool_of(p.status(), "armed"));
    p.arm();
    b.editor().act([&] { b.document().move(0, 1, 0); });  // the drawing
    CHECK(b.until([&] { return label(b, "armNotice") == "Phone Start is disarmed."; }) && !bool_of(p.status(), "armed"));
    p.arm();
    b.press("preview");  // the same drawing, another preview
    CHECK(b.until([&] { return label(b, "armNotice") == "Phone Start is disarmed."; }) && !bool_of(p.status(), "armed"));
    p.arm();
    b.document().set("feed", 212);  // even a change that no part was told of
    CHECK(p.act("start").body.contains("error") && b.until([&] { return !bool_of(b.editor().status(), "active"); }) && !bool_of(p.status(), "armed"));
    // A run option chosen after it was armed: what would run is no longer what was armed.
    p.arm();
    b.find<QCheckBox>("levelUse")->setChecked(true);
    CHECK(string_of(p.act("start").body, "error").find("No job started") != std::string::npos);
    b.find<QCheckBox>("levelUse")->setChecked(false);
    CHECK(!bool_of(b.editor().status(), "active") && number_of(b.editor().status(), "progress") == 0);

    // The very preview: confirmed by this window, once.
    p.arm();
    CHECK(p.act("start").status == 200);
    CHECK(b.until([&] { return label(b, "armNotice").contains("confirmed") || label(b, "armNotice").contains("no longer armed"); }));
    CHECK(b.until([&] { return bool_of(b.editor().status(), "active") || number_of(b.editor().status(), "progress") == 100; }));
    CHECK(b.until([&] { return idle(b); }, 60000) && number_of(b.editor().status(), "progress") == 100);
    CHECK(!bool_of(p.status(), "armed") && p.act("start").status == 400);
    // Stop here takes the arm with it.
    p.arm();
    emit b.button("stop")->pressed();
    CHECK(b.until([&] { return label(b, "armNotice").contains("no longer armed"); }) && p.act("start").status == 400);
    // Revoked, the phone is shut out.
    p.arm();
    b.press("phone-disable");
    CHECK(b.until([&] { return label(b, "phone-pair-status") == "Pairing is off."; }));
    CHECK(p.ask("GET", "/api/status").status != 200 && b.find<QLineEdit>("phone-link")->text().isEmpty());
    CHECK(b.until([&] { return label(b, "armNotice").contains("no longer armed"); }));
}

void phone_ends_with_the_window() {
    Machine m;
    auto p = std::make_unique<PhoneBench>(true, m.options);
    Bench &b = p->b;
    if (b.workstation.tls_program().empty()) return;
    p->pair(false);
    CHECK(p->link.startsWith("https://127.0.0.1:") && p->link.contains("&fp=") && label(b, "phone-pair-status").contains("Encrypted pairing enabled"));
    // The TLS program is there: it listens, and this phone does not know the session's own certificate.
    CHECK(!p->ask("GET", "/api/status").error.empty() && taken(p->base));
    b.press("phone-disable");
    CHECK(b.until([&] { return !b.button("phone-disable")->isVisible(); }));
    CHECK(!taken(p->base));
    p->pair(true);
    connect_port(b, "FAKE");
    CHECK(idle(b));
    const Json seen = p->status();
    const Json jog{{"action", "jog"}, {"axis", "X"}, {"distance", 10}, {"feed", 5}, {"request_id", "7e2b8a34-6f3f-4b66-9b9c-2f8a0c4b8d11"},
                   {"control_epoch", string_of(seen, "control_epoch")}, {"as_of", seen.at("as_of")}};
    CHECK(p->ask("POST", "/api/pendant", jog).status == 200);
    CHECK(b.until([&] { return b.state() == "Jog"; }));
    // The window is closed while the machine moves: it is stopped, and nothing answers a phone after it.
    b.workstation.close();
    const double stood = m.firmware.at[0];
    CHECK(m.firmware.resets == 1 && stood < 10);
    CHECK(p->call("GET", "/api/status").status == 0 && !taken(p->base));
    CHECK(!bool_of(asked(b, "GET", "/api/status"), "connected"));
    b.document().mark_saved();
    p.reset();
    CHECK(m.firmware.at[0] == stood);
}

// ---- a picture on the bed --------------------------------------------------------------------------------------

void camera() {
    Bench b(false);
    auto *panel = part<CameraRegistration>(b);
    TraceSource &source = TraceSource::of(b.editor());
    b.editor().act([&] { b.document().edit([](Document::Parts &p) { p.settings["width"] = 200, p.settings["height"] = 150; }); });
    CHECK(b.until([&] { return b.find<QComboBox>("profile")->count() == 3; }));
    b.press("camera-reg-fit");
    CHECK(label(b, "camera-reg-info").contains("Choose an image"));
    b.press("camera-reg-demo");
    CHECK(label(b, "camera-reg-info").contains("Teaching card solved") && b.button("camera-reg-check")->isEnabled() && !b.button("camera-reg-add")->isEnabled());
    source.set_trace(Json::parse("[[[100,66],[140,66],[140,94],[100,94],[100,66]]]"));
    b.press("camera-reg-add");
    CHECK(b.document().objects().size() == 1 && string_of(b.document().objects().at(0), "name") == "Registered trace · Registration teaching card");
    const Box box = b.document().bounds(0);
    CHECK(box[0] > 60 && box[2] < 140 && box[1] > 45 && box[3] < 105 && b.editor().selected() == 0);
    b.editor().show_section("Camera bed registration");
    b.canvas()->fit();
    picture(b, b.button("camera-reg-fit")->parentWidget(), "machine-camera");
    // An independent point: the picture's third target is the bed's lower right corner.
    choose(b, "camera-reg-marker", "4");
    type(b, "camera-reg-px", "120");
    type(b, "camera-reg-py", "80");
    type(b, "camera-reg-wx", "100");
    type(b, "camera-reg-wy", "75");
    b.press("camera-reg-check");
    CHECK(label(b, "camera-reg-info").startsWith("Independent check error "));
    b.press("camera-reg-save");
    CHECK(b.editor().store().read("camera-registration-project").at("pairs").size() == 10);
    // A target moved: solve again. Then the saved ones come back.
    choose(b, "camera-reg-marker", "0");
    type(b, "camera-reg-wx", "20");
    CHECK(!b.button("camera-reg-add")->isEnabled() && label(b, "camera-reg-info").contains("Registration changed"));
    b.press("camera-reg-recall");
    CHECK(label(b, "camera-reg-info").contains("Registration solved") && b.find<QLineEdit>("camera-reg-wx")->text() == "0");
    b.editor().act([&] { b.document().set("width", 190); });
    CHECK(!b.button("camera-reg-save")->isEnabled());
    b.press("camera-reg-recall");
    CHECK(label(b, "camera-reg-info").contains("Bed dimensions"));
    b.press("camera-reg-lens-demo");
    CHECK(label(b, "camera-reg-info").contains("Lens fit using nine measured targets") && label(b, "camera-reg-info").contains("k -0.3200"));
    CHECK(b.find<QComboBox>("camera-reg-marker")->count() == 10);
    choose(b, "camera-reg-marker", "4");
    b.press("camera-reg-check");
    CHECK(label(b, "camera-reg-info").contains("Within the chosen tolerance"));
    picture(b, b.button("camera-reg-fit")->parentWidget(), "machine-camera-lens");
    // Pictures from a file, and from an address.
    const QString file = b.folder.filePath("photo.png");
    QImage photo(800, 600, QImage::Format_ARGB32);
    photo.fill(Qt::transparent);
    CHECK(photo.save(file));
    panel->load_file(file);
    CHECK(source.picture().size() == QSize(384, 288) && source.picture().pixel(5, 5) == qRgb(255, 255, 255) && source.name() == "photo.png");
    write_file(file, "no picture");
    panel->load_file(file);
    CHECK(label(b, "camera-reg-info").contains("PNG, JPEG, WebP or BMP"));
    for (const char *bad : {"", "camera.jpg", "file:///etc/passwd", "ftp://camera/a.jpg"}) {
        panel->fetch(bad);
        CHECK(label(b, "camera-reg-info").contains("starting with http"));
    }
    if (b.workstation.tls_program().empty()) return;
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    CHECK(photo.save(&buffer, "BMP"));
    kerfkite::http::Server server("127.0.0.1", 0);
    std::thread worker([&] {
        server.serve(
            [&](const kerfkite::http::Request &request) {
                kerfkite::http::Response out;
                if (request.path != "/snapshot") out.status = 404;
                else out.body = bytes.toStdString();
                return out;
            },
            [](const kerfkite::http::Request &) { return size_t(1000); });
    });
    const QString address = "http://127.0.0.1:" + QString::number(server.port());
    panel->fetch(address + "/snapshot");
    CHECK(b.until([&] { return label(b, "camera-reg-info").contains("Picture taken and frozen"); }) && source.name() == "Camera capture");
    panel->fetch(address + "/other");
    CHECK(b.until([&] { return label(b, "camera-reg-info").contains("status 404"); }));
    server.stop();
    worker.join();
}

// Where the user's language writes a decimal comma, G-code and settings must not.
void decimal_comma() {
    if (!std::setlocale(LC_ALL, "de_DE.UTF-8") && !std::setlocale(LC_ALL, "German_Germany.1252")) return std::puts("no German locale here: decimal commas are not tested"), void();
    {
        Machine m;
        Bench b(true, m.options);
        connect_port(b, "FAKE");
        CHECK(idle(b));
        m.firmware.surface = -5.5;
        set(b, "setupProbeThickness", 12.25);
        tick(b, "setupProbeConfirmed");
        b.press("setupProbeRun");
        CHECK(b.says("Work Z zero is the stock surface"));
        CHECK(std::fabs(m.firmware.offset[2] + 17.75) < .01);
        CHECK(b.until([&] { return b.find<QLabel>("position")->text().contains("Z 17.250"); }));
        b.workstation.close();
    }
    std::setlocale(LC_ALL, "C");
}

}  // namespace

void test_machine() {
    set_up_said_once();
    setup_tools_on_the_simulator();
    setup_tools_on_simulated_marlin();
    setup_tools_on_an_emulated_controller();
    levelling();
    levelling_on_an_emulated_controller();
    keyboard_pendant();
    profiles();
    a_machine_not_known_yet();
    phone_pendant();
    phone_ends_with_the_window();
    camera();
    decimal_comma();
}
