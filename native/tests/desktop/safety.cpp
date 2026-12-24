// Every way from the window to the controller, tried as an operator in a hurry would, or with the computer in the way.
// Against the simulator and emulated controllers only.
#include <QDialog>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QLineEdit>
#include <clocale>

#include "../../desktop/form.hpp"
#include "../../desktop/machine_view.hpp"
#include "bench.hpp"

#ifndef _WIN32
#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>
#endif

using namespace bench;

namespace {

// A GRBL controller at a port called FAKE. `nap`: microseconds a turn of the transport's loop takes.
struct Machine {
    explicit Machine(emulated::GrblSetup setup = emulated::GrblSetup()) : firmware(clock, setup) {
        options.open = [this](const std::string &) { return std::make_unique<Link>(*this); };
        options.ports = [this] { return plugged ? std::vector<PortInfo>{{"FAKE", "emulated firmware"}} : std::vector<PortInfo>(); };
        options.clock = [this] { return clock.now.load(); };
        options.wait = [this] {
            firmware.pause(0.0002);
            QThread::usleep(static_cast<unsigned long>(nap.load()));
            return false;
        };
    }
    struct Link : emulated::EmulatedLink {
        explicit Link(Machine &m) : EmulatedLink(m.firmware, 0.01), machine(m) {}
        void write(const std::string &bytes) override {
            if (!machine.plugged) throw std::runtime_error("write failed: Input/output error");
            EmulatedLink::write(bytes);
        }
        std::string readline(size_t limit) override {
            if (!machine.plugged) throw std::runtime_error("read failed: Input/output error");
            return EmulatedLink::readline(limit);
        }
        Machine &machine;
    };
    std::atomic<int> nap{20};
    std::atomic<bool> plugged{true};
    emulated::Clock clock;
    emulated::Grbl firmware;
    MachineOptions options;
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
void ready(Bench &b) {  // connected, and its work zero set
    connect_port(b, "FAKE");
    CHECK(idle(b));
    b.press("zero");
    CHECK(idle(b));
}
QCheckBox *confirmed(Bench &b) { return b.find<QCheckBox>("confirmed"); }
Json asked(Bench &b, const char *method, const char *path, Json data = Json::object()) {
    Json out;
    bool done = false;
    b.workstation.ask(method, path, std::move(data), [&](const Json &answer) { out = answer, done = true; });
    CHECK(b.until([&] { return done; }));
    return out;
}
void mouse(QWidget *widget, QEvent::Type type) {
    const QPointF at(widget->rect().center());
    QMouseEvent event(type, at, widget->mapToGlobal(at), Qt::LeftButton, type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(widget, &event);
}
void rest(Bench &b, int milliseconds) {
    b.until([] { return false; }, milliseconds);
}

// A rectangle to be cut slowly on a machine of 300 x 200 mm, previewed.
void draw(Bench &b, double feed = 300) {
    b.press("rectangle");
    b.editor().act([&] { b.document().edit([&](Document::Parts &p) { p.settings["width"] = 300, p.settings["height"] = 200, p.settings["feed"] = feed; }); });
    b.press("preview");
    CHECK(b.says("Preview ready"));
}
void start(Bench &b) {
    confirmed(b)->setChecked(true);
    CHECK(b.until([&] { return b.button("run")->isEnabled(); }));
    b.press("run");
    CHECK(b.until([&] { return b.state() == "Run"; }));
}

// A calculation that takes a while, by the design routes.
Json long_calculation() {
    Json paths = Json::array();
    for (int y = 0; y < 95; ++y) {
        Json path = Json::array();
        for (int x = 0; x < 1000; ++x) path.push_back(Json::array({Json(5 + x * .29), Json(5 + y * 2 + (x % 2) * .5)}));
        paths.push_back(std::move(path));
    }
    return Json{{"mode", "router"}, {"operation", "line"}, {"protocol", "grbl"}, {"width", 300}, {"height", 200}, {"feed", 600}, {"plunge", 100}, {"power", 1000}, {"safe", 5},
                {"depth", 1}, {"step", .5}, {"passes", 1}, {"tool_diameter", 3}, {"stock_thickness", 10}, {"paths", std::move(paths)}};
}

void hold_and_stop_wait_for_nothing() {
    Machine m;
    Bench b(true, m.options);
    ready(b);
    draw(b);
    m.nap = 2000;
    start(b);
    const Json slow = long_calculation();
    int calculated = 0;
    const auto calculate = [&] {
        for (int i = 0; i < 4; ++i) b.workstation.ask("POST", "/api/generate", slow, [&](const Json &) { ++calculated; });
        for (int i = 0; i < 4; ++i)
            b.workstation.work([slow](const Workstation::Route &route) { return route("/api/generate", slow); }, [&](const Json &) { ++calculated; });
    };
    calculate();
    b.press("hold");
    CHECK(b.until([&] { return b.state() == "Hold" || b.state() == "Hold requested" || b.state() == "Decelerating"; }));
    CHECK(calculated < 4);
    CHECK(b.until([&] { return b.state() == "Hold"; }) && calculated < 8);  // and the state is seen, too
    CHECK(b.until([&] { return b.button("resume")->isEnabled(); }));
    b.press("resume");
    CHECK(b.until([&] { return b.state() == "Run"; }));
    CHECK(b.until([&] { return calculated == 8; }, 60000));
    calculated = 0;
    calculate();
    emit b.button("stop")->pressed();
    CHECK(b.until([&] { return m.firmware.resets == 1; }) && calculated < 4);
    b.workstation.close();
}

// What is in the queue when STOP is pressed, or the window goes, is not sent any more.
void nothing_after_a_stop() {
    const Json jog{{"action", "jog"}, {"axis", "X"}, {"distance", 10}, {"feed", 1000}};
    const Json macro{{"confirmed", true}, {"lines", Json::array({Json("G0 X50")})}}, run{{"confirmed", true}, {"project", long_calculation()}};
    for (const bool closing : {false, true}) {
        double whole = 0;  // how long this computer takes to work the job out, in milliseconds
        int during = 0;
        // The stop comes while the job is worked out, a little later in each turn. The first turn only takes the time.
        for (int turn = 0; turn < 12 && during < 2; ++turn) {
            Machine m;
            Bench b(true, m.options);
            ready(b);
            draw(b);
            CHECK(b.until([&] {  // a job is refused before the controller has said what it is set to
                const Json *settings = kerfkite::server::member(b.editor().status(), "settings");
                return settings && settings->is_object() && settings->contains("30") && settings->contains("32");
            }));
            std::vector<std::string> said;
            const auto answer = [&](const Json &a) { said.push_back(string_of(a, "error")); };
            QElapsedTimer clock;
            clock.start();
            b.workstation.command("/api/run", run, answer);
            if (!turn) {
                CHECK(b.until([&] { return said.size() == 1; }) && said[0].empty());
                whole = static_cast<double>(clock.nsecsElapsed()) / 1e6;
                b.workstation.close();
                continue;
            }
            b.workstation.command("/api/command", jog, answer);
            b.workstation.command("/api/setup/macro", macro, answer);
            QThread::usleep(static_cast<unsigned long>(whole * 1000 * ((turn - 1) % 5 + 1) / 8));
            const bool begun = m.firmware.executed.size() > 1;
            if (closing) b.workstation.close();
            else emit b.button("stop")->pressed();
            // The job was started just before the stop, and the stop ended it.
            if (begun || (b.until([&] { return !said.empty(); }, 5000) && said[0].empty())) {
                b.workstation.close();
                continue;
            }
            ++during;
            CHECK(b.until([&] { return said.size() == (closing ? 1u : 3u); }));
            for (const std::string &each : said) check(each.find("stopped first") != std::string::npos, each.c_str(), __LINE__);
            rest(b, 100);
            CHECK(m.firmware.moved == 0 && m.firmware.executed.size() == 1 && !m.firmware.spindle);  // work zero
            b.workstation.close();
        }
        std::printf("a job worked out in %.0f ms, stopped meanwhile in %d turns\n", whole, during);
        CHECK(during > 0);
    }
}

void stop_above_every_dialog() {
    Machine m;
    Bench b(true, m.options);
    ready(b);
    draw(b);
    const auto above = [&] { return b.window.findChild<QPushButton *>("stop_above"); };
    const auto dialog = [&](Qt::WindowModality modality) {
        auto *made = new QDialog(&b.window);
        made->setWindowModality(modality);
        made->resize(300, 200);
        made->show();
        return made;
    };
    // Not while nothing moves.
    std::unique_ptr<QDialog> quiet(dialog(Qt::WindowModal));
    rest(b, 600);
    CHECK(!above() && !QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs));
    quiet.reset();
    m.nap = 2000;
    int resets = 0;
    for (const Qt::WindowModality modality : {Qt::WindowModal, Qt::ApplicationModal}) {
        start(b);
        CHECK(b.until([&] { return QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs); }));
        CHECK(!above());
        std::unique_ptr<QDialog> open(dialog(modality));
        CHECK(b.until([&] { return above() && above()->isVisible(); }));
        // Of the dialog's own family, or it would be shut out as the window is.
        CHECK(above()->parentWidget() == QApplication::activeModalWidget() && above()->isWindow());
        CHECK(above()->mapToGlobal(QPoint(0, 0)) == b.button("stop")->mapToGlobal(QPoint(0, 0)) && above()->size() == b.button("stop")->size());
        if (modality == Qt::WindowModal && !pictures.isEmpty()) above()->grab().save(pictures + "/stop-above.png");
        mouse(above(), QEvent::MouseButtonPress);
        CHECK(b.until([&] { return m.firmware.resets == resets + 1; }));
        ++resets;
        CHECK(b.until([&] { return !above(); }));
        open.reset();
        CHECK(b.until([&] { return b.button("unlock")->isEnabled(); }));
        b.press("unlock");
        CHECK(idle(b));
        b.press("zero");
        CHECK(idle(b));
    }
    CHECK(!QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs));
    // A dialog of the program itself, by its menu entry.
    start(b);
    b.act("solid_assembly");
    CHECK(QApplication::activeModalWidget() && b.until([&] { return above() && above()->isVisible(); }));
    mouse(above(), QEvent::MouseButtonPress);
    CHECK(b.until([&] { return m.firmware.resets == resets + 1; }));
    if (auto *open = qobject_cast<QDialog *>(QApplication::activeModalWidget())) open->reject();
    b.workstation.close();
}

// The operator's word is for one job, as it was when it was given.
void the_word_is_for_this_job() {
    Machine m;
    Bench b(true, m.options);
    ready(b);
    draw(b);
    auto *follow = b.find<QCheckBox>("levelUse");
    const auto change = [&](const std::function<void(Document::Parts &)> &how) { b.editor().act([&] { b.document().edit(how); }); };
    const std::vector<std::pair<const char *, std::function<void()>>> changes = {
        {"moved", [&] { b.editor().act([&] { b.document().move(0, 1, 0); }); }},
        {"undone", [&] { b.act("undo"); }},
        {"a setting", [&] { change([](Document::Parts &p) { p.settings["depth"] = 2; }); }},
        {"the controller", [&] { change([](Document::Parts &p) { p.settings["protocol"] = "fluidnc"; }); }},
        {"and back", [&] { change([](Document::Parts &p) { p.settings["protocol"] = "grbl"; }); }},
        {"a layer", [&] { change([](Document::Parts &p) { p.extras["designLayers"] = Json::parse(R"([{"id":"default","name":"D","color":"#176a9a","visible":true,"output":true,"settings":{"feed":310}}])"); }); }},
        {"an object", [&] { change([](Document::Parts &p) { p.objects.at(0)["operationSettings"] = Json{{"feed", 320}}; }); }},
        {"the machine profile", [&] { change([](Document::Parts &p) { p.extras["machineProfile"] = Json{{"name", "Other"}}; }); }},
        {"the rotary setup", [&] { change([](Document::Parts &p) { p.extras["rotary"] = Json{{"diameter", 60}}; }); }},
        {"another preview", [&] { b.press("preview"); CHECK(b.says("Preview ready")); }},
        {"levelling", [&] { follow->setChecked(true); }},
        {"no levelling", [&] { follow->setChecked(false); }},
        {"a new drawing", [&] { b.document().mark_saved(); b.act("new"); }}};
    for (const auto &each : changes) {
        if (!b.editor().preview_current()) {
            b.press("preview");
            CHECK(b.says("Preview ready"));
        }
        confirmed(b)->setChecked(true);
        const bool fits = b.document().setting("protocol") == Json("grbl");
        CHECK(b.until([&] { return b.button("run")->isEnabled() == fits; }));
        each.second();
        const bool taken_back = !confirmed(b)->isChecked() && !b.button("run")->isEnabled();
        CHECK(taken_back);
        if (!taken_back) std::printf("still confirmed after: %s\n", each.first);
    }
    // Another controller since, or a work zero that was lost.
    draw(b);
    confirmed(b)->setChecked(true);
    b.press("connect");
    CHECK(b.until([&] { return b.state() == "Not connected"; }) && !confirmed(b)->isChecked());
    confirmed(b)->setChecked(true);  // before there is a machine to speak of
    connect_port(b, "FAKE");
    CHECK(idle(b) && !confirmed(b)->isChecked() && !b.button("run")->isEnabled());
    b.press("zero");
    CHECK(idle(b));
    confirmed(b)->setChecked(true);
    CHECK(b.until([&] { return b.button("run")->isEnabled(); }));
    CHECK(asked(b, "POST", "/api/setup/setting", Json{{"confirmed", true}, {"key", "100"}, {"value", 90}}).contains("ok"));
    CHECK(b.until([&] { return !confirmed(b)->isChecked(); }) && !b.button("run")->isEnabled());
    CHECK(b.until([&] { return b.find<QLabel>("notice")->text().contains("steps, direction or homing"); }));
    b.workstation.close();
}

// The rotary panel's tick names the work zero too.
void the_word_for_a_cylinder() {
    emulated::GrblSetup setup;
    setup.rotary = true;
    Machine m(setup);
    struct Hal : Machine::Link {  // says of itself that it is a grblHAL with a rotary axis
        using Link::Link;
        std::string readline(size_t limit) override {
            if (!more.empty()) {
                const std::string line = more.front();
                more.erase(more.begin());
                return line;
            }
            const std::string line = Link::readline(limit);
            if (line.compare(0, 5, "[OPT:") == 0) more = {"[FIRMWARE:grblHAL]\r\n", "[AXS:4:XYZA]\r\n", "$376=1\r\n", "$113=1000\r\n", "$123=100\r\n"};
            return line;
        }
        std::vector<std::string> more;
    };
    m.options.open = [&m](const std::string &) { return std::make_unique<Hal>(m); };
    Bench b(true, m.options);
    b.editor().act([&] {
        b.document().edit([](Document::Parts &p) {
            for (const auto &[name, value] : {std::pair{"width", 40}, {"height", 40}, {"safe", 3}}) p.settings[name] = value;
            p.settings["protocol"] = "grblhal";
            p.objects = Json::parse(R"([{"name":"Wrapped","paths":[[[3,0],[6,15.7],[3,31.4]]]}])");
            p.extras["rotary"] = Json{{"diameter", 10}, {"postprocessor", "grblhal"}};
        });
    });
    ready(b);
    b.press("rotaryPreview");
    auto *said = b.find<QCheckBox>("rotaryConfirmed");
    CHECK(b.until([&] { return said->isEnabled(); }));
    said->setChecked(true);
    CHECK(b.button("rotaryRun")->isEnabled());
    // The steps of an axis changed, and with them where the work zero is. The machine is seen idle before and after.
    CHECK(asked(b, "POST", "/api/setup/setting", Json{{"confirmed", true}, {"key", "100"}, {"value", 90}}).contains("ok"));
    CHECK(b.until([&] { return bool_of(b.editor().status(), "position_lost") && b.button("zero")->isEnabled(); }));
    CHECK(!said->isChecked());
    b.workstation.close();
}

// The workstation refuses by itself what the window's buttons do not offer.
void refused_twice() {
    Machine m;
    Bench b(true, m.options);
    ready(b);
    draw(b);
    const Json project = b.editor().previewed_request();
    const auto run = [&](Json data) { return string_of(asked(b, "POST", "/api/run", std::move(data)), "error"); };
    CHECK(run(Json{{"project", project}}).find("Confirm") != std::string::npos);
    CHECK(run(Json{{"project", project}, {"confirmed", "yes"}}).find("Confirm") != std::string::npos);
    const auto with = [&project](const char *name, Json value) {  // for the whole job, as the window makes it
        Json out = project;
        for (Json &operation : out["operations"]) operation[name] = value;
        out[name] = std::move(value);
        return out;
    };
    Json other = with("protocol", "grblhal");
    CHECK(run(Json{{"project", other}, {"confirmed", true}}).find("protocol differs") != std::string::npos);
    other = with("protocol", "linuxcnc");
    CHECK(run(Json{{"project", other}, {"confirmed", true}}).find("File export only") != std::string::npos);
    CHECK(run(Json{{"project", project}, {"confirmed", true}, {"leveled", true}}).find("Probe the stock") != std::string::npos);
    other = with("width", 301);
    CHECK(run(Json{{"project", other}, {"confirmed", true}}).find("exceeds configured") != std::string::npos);
    other = project;
    other["rotary"] = Json{{"diameter", 50}};
    CHECK(run(Json{{"project", other}, {"confirmed", true}}).find("rotary") != std::string::npos);
    CHECK(run(Json{{"project", project}, {"confirmed", true}, {"rotary", Json{{"diameter", 50}}}}).find("Confirm") != std::string::npos);
    b.editor().act([&] { b.document().set("protocol", "fluidnc"); });
    b.press("preview");
    CHECK(b.says("Preview ready"));
    confirmed(b)->setChecked(true);
    rest(b, 400);
    CHECK(!b.button("run")->isEnabled());
    // A preview that is not to be run stays unrun.
    b.editor().act([&] { b.document().set("protocol", "grbl"); });
    b.editor().show_preview(asked(b, "POST", "/api/generate", b.editor().request()), b.editor().request(), false);
    confirmed(b)->setChecked(true);
    rest(b, 400);
    CHECK(!b.button("run")->isEnabled() && !b.button("export_gcode")->isEnabled());
    bool refused = false;
    try {
        b.editor().run_request();
    } catch (const std::exception &) {
        refused = true;
    }
    CHECK(refused && m.firmware.moved == 0 && m.firmware.executed.size() == 1 && m.firmware.resets == 0);
    // Pressed twice, run once.
    b.press("preview");
    CHECK(b.says("Preview ready"));
    m.nap = 500;
    confirmed(b)->setChecked(true);
    CHECK(b.until([&] { return b.button("run")->isEnabled(); }));
    b.button("run")->click();
    b.button("run")->click();
    CHECK(!b.button("run")->isEnabled() && b.says("Job sent"));
    m.nap = 5;
    CHECK(b.until([&] { return b.state() == "Idle" && number_of(b.editor().status(), "progress") == 100 && !bool_of(b.editor().status(), "commanding"); }, 60000));
    int spindle = 0;
    for (const std::string &line : m.firmware.executed) spindle += line.compare(0, 2, "M3") == 0;
    CHECK(spindle == 1);
    b.workstation.close();
}

void unplugged() {
    Machine m;
    Bench b(true, m.options);
    ready(b);
    draw(b);
    m.nap = 2000;
    start(b);
    m.plugged = false;
    CHECK(b.until([&] { return b.state() == "Not connected"; }));
    CHECK(b.find<QLabel>("notice")->text().contains("Serial connection failed") && !b.button("run")->isEnabled() && !b.button("stop")->isEnabled());
    CHECK(!confirmed(b)->isChecked());
    // Plugged in again nothing goes on by itself, and the board has started anew: work zero is to be set.
    m.plugged = true;
    m.nap = 20;
    const size_t before = m.firmware.executed.size();
    rest(b, 300);
    CHECK(m.firmware.executed.size() == before && b.state() == "Not connected");
    b.workstation.close();
}

void leaving() {
    Machine m;
    Bench b(true, m.options);
    ready(b);
    draw(b);
    m.nap = 2000;
    start(b);
    // The machine's question is answered with Yes (main's timer), the drawing's with Cancel: nothing has ended.
    QTimer cancel;
    int questions = 0;
    QObject::connect(&cancel, &QTimer::timeout, [&] {
        if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
            if (box->button(QMessageBox::Discard)) ++questions, box->button(QMessageBox::Cancel)->click();
    });
    cancel.start(5);
    CHECK(!b.window.close() && questions == 1 && b.window.isVisible());
    rest(b, 300);
    CHECK(m.firmware.resets == 0 && bool_of(b.editor().status(), "active"));
    cancel.stop();
    // And asked again the next time. With another window still open the machine stops all the same.
    QWidget other;
    other.show();
    b.document().mark_saved();
    CHECK(b.window.close() && !b.window.isVisible());
    CHECK(b.until([&] { return m.firmware.resets == 1; }));
    b.workstation.close();
}

void escape() {
    // Before the machine has said that it runs: with the job on its way, and with it just gone.
    for (const bool gone : {false, true}) {
        Machine m;
        Bench b(true, m.options);
        ready(b);
        draw(b);
        confirmed(b)->setChecked(true);
        CHECK(b.until([&] { return b.button("run")->isEnabled(); }));
        const auto press = [&] {
            CHECK(!bool_of(b.editor().status(), "active"));
            QKeyEvent key(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
            QApplication::sendEvent(&b.window, &key);
            CHECK(b.said() == "Stop sent.");
        };
        bool pressed = false;
        QObject::connect(b.window.statusBar(), &QStatusBar::messageChanged, &b.window, [&](const QString &text) {
            if (!gone || pressed || !text.startsWith("Job sent")) return;
            pressed = true;
            press();
        });
        b.press("run");
        if (!gone) press(), pressed = true;
        CHECK(b.until([&] { return pressed; }));
        CHECK(b.until([&] { return b.state() == "Stopped"; }));
        b.workstation.close();
    }
}

#ifndef _WIN32
// The program started twice, for one controller. A pseudo-terminal stands in for the port.
void two_copies() {
    const int controller = ::posix_openpt(O_RDWR | O_NOCTTY);
    CHECK(controller >= 0 && ::grantpt(controller) == 0 && ::unlockpt(controller) == 0);
    const std::string port = ::ptsname(controller);
    MachineOptions options;
    options.ports = [port] { return std::vector<PortInfo>{{port, "a controller"}}; };
    Bench first(true, options), second(true, options);
    connect_port(first, port.c_str());
    auto *box = second.find<QComboBox>("port");
    CHECK(second.until([&] { return box->findData(port.c_str()) >= 0; }));
    box->setCurrentIndex(box->findData(port.c_str()));
    second.press("connect");
    CHECK(second.until([&] { return second.said().contains("in use by another program"); }));
    CHECK(second.state() == "Not connected" && bool_of(first.editor().status(), "connected"));
    first.workstation.close();
    CHECK(second.until([&] { return second.button("connect")->isEnabled(); }));
    second.press("connect");
    CHECK(second.until([&] { return bool_of(second.editor().status(), "connected"); }));
    second.workstation.close();
    ::close(controller);
}
#endif

// Typed key by key, as at the keyboard, or pasted.
double typed(QDoubleSpinBox *box, const QString &text, bool pasted) {
    box->setValue(box->maximum() < 7 ? box->minimum() : 7);
    auto *line = box->findChild<QLineEdit *>();
    line->selectAll();
    if (pasted) line->insert(text);
    else
        for (const QChar c : text) {
            QKeyEvent key(QEvent::KeyPress, c.unicode(), Qt::NoModifier, c);
            QApplication::sendEvent(line, &key);
        }
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier, "\r");
    QApplication::sendEvent(box, &enter);
    return box->value();
}

// A point and a comma mean the same before the decimals, whatever the computer's language is.
void numbers_as_typed() {
    const QLocale own;
    for (const QLocale::Language language : {QLocale::English, QLocale::German, QLocale::French, QLocale::Arabic}) {
        QLocale::setDefault(QLocale(language));
        Bench b(false);
        const auto fields = b.window.findChildren<QDoubleSpinBox *>();
        CHECK(fields.size() > 100);
        for (QDoubleSpinBox *field : fields) {
            CHECK(dynamic_cast<NumberBox *>(field));
            if (!dynamic_cast<NumberBox *>(field)) std::printf("no NumberBox: %s\n", field->objectName().toUtf8().constData());
        }
        const std::unique_ptr<QDoubleSpinBox> two(number_field("two", 0, 100000, 0, 2, 1, "mm/min")), none(number_field("none", 0, 100000, 0, 0));
        for (const bool pasted : {false, true}) {
            for (QDoubleSpinBox *box : {b.find<QDoubleSpinBox>("depth"), two.get()}) {
                CHECK(typed(box, "0.5", pasted) == .5 && typed(box, "0,5", pasted) == .5 && typed(box, "12.25", pasted) == 12.25 && typed(box, "12,25", pasted) == 12.25);
                CHECK(typed(box, "15", pasted) == 15 && typed(box, ".5", pasted) == .5);
            }
            CHECK(std::fabs(typed(two.get(), "3.176", pasted) - 3.18) < 1e-9 && typed(none.get(), "1.6", pasted) == 2 && typed(none.get(), "300,4", pasted) == 300);
            CHECK(typed(two.get(), "1.234,5", pasted) < 7.01);  // not a number: a part of it, or what was there before
        }
        bool sound = false;
        CHECK(typed_number(" 80,125 ", &sound) == 80.125 && sound && typed_number("80.125", &sound) == 80.125 && sound);
        for (const char *bad : {"1,234.5", "1.2.3", "", "nan", "inf", "1 000", "fast"}) typed_number(bad, &sound), CHECK(!sound);
    }
    QLocale::setDefault(own);
}

// What stands in a field is what is meant, also while the keyboard is still in it: a shortcut, and a button on a Mac, leave it there.
void typed_and_not_left() {
    Bench b(false);
    b.press("rectangle");
    auto *depth = b.find<QDoubleSpinBox>("depth");
    b.editor().show_section("Operation");
    b.window.activateWindow();
    const auto type = [&](const QString &text) {
        depth->setFocus();
        CHECK(depth->hasFocus());
        depth->selectAll();
        for (const QChar c : text) {
            QKeyEvent key(QEvent::KeyPress, c.unicode(), Qt::NoModifier, c);
            QApplication::sendEvent(depth, &key);
        }
    };
    type("2");
    CHECK(b.document().number("depth") == 1);
    b.act("preview_action");
    CHECK(b.says("Preview ready") && b.document().number("depth") == 2 && b.editor().previewed_request().at("depth") == Json(2));
    type("3");
    CHECK(!b.window.export_to(b.folder.filePath("a.nc")) && b.document().number("depth") == 3);
    type("4");
    CHECK(b.window.save_to(b.folder.filePath("a.cncstudio.json")) && b.document().number("depth") == 4 && !b.window.isWindowModified());
    type("5");
    auto *jog = b.button("preview");
    jog->setFocusPolicy(Qt::TabFocus);  // as on a Mac
    mouse(jog, QEvent::MouseButtonPress);
    mouse(jog, QEvent::MouseButtonRelease);
    CHECK(depth->hasFocus() && b.says("Preview ready") && b.editor().previewed_request().at("depth") == Json(5));
    // A name, and a clamp that is measured in a line of text.
    const auto write = [&](const char *field, const QString &text) {
        auto *line = b.find<QLineEdit>(field);
        line->setFocus();
        CHECK(line->hasFocus());
        line->selectAll();
        line->insert(text);
    };
    b.editor().select({0});
    b.editor().show_section("Object properties");
    write("propertyName", "Lid");
    CHECK(b.window.save_to(b.folder.filePath("b.cncstudio.json")) && b.document().objects().at(0).at("name") == Json("Lid") && !b.window.isWindowModified());
    b.editor().show_section("Fixture clearance");
    write("fixture_stickout", "25");
    CHECK(b.window.save_to(b.folder.filePath("b.cncstudio.json")) && b.document().extra("fixtureSetup").is_object() && b.document().extra("fixtureSetup").at("tool").at("stickout") == Json(25) &&
          !b.window.isWindowModified());
}

// What goes to a file or to a controller is the same in every language.
struct Written {
    std::string project, program;
    std::vector<std::string> executed;
    std::map<int, double> settings;
    double tool_zero = 0;
    bool operator==(const Written &o) const { return project == o.project && program == o.program && executed == o.executed && settings == o.settings && tool_zero == o.tool_zero; }
};
Written everything() {
    Written out;
    Machine m;
    Bench b(true, m.options);
    ready(b);
    draw(b, 1234.5);
    b.find<QDoubleSpinBox>("depth")->setValue(.75);
    b.find<QDoubleSpinBox>("tool_diameter")->setValue(3.175);
    b.press("preview");
    CHECK(b.says("Preview ready"));
    const QString project = b.folder.filePath("a.cncstudio.json"), program = b.folder.filePath("a.nc");
    CHECK(b.window.save_to(project) && b.window.export_to(program));
    out.project = read_file(project);
    out.program = read_file(program);
    CHECK(out.program.find(',') == std::string::npos && out.program.find("Z-0.750") != std::string::npos);
    b.find<QComboBox>("jog_step")->setCurrentIndex(0);
    b.find<QDoubleSpinBox>("jog_feed")->setValue(250);
    b.press("jog_X+");
    CHECK(idle(b));
    m.firmware.surface = -5.5;
    b.find<QDoubleSpinBox>("setupProbeThickness")->setValue(12.25);
    b.find<QCheckBox>("setupProbeConfirmed")->setChecked(true);
    b.press("setupProbeRun");
    CHECK(b.says("Work Z zero is the stock surface"));
    CHECK(idle(b));
    b.press("setupSettingsRefresh");
    CHECK(b.until([&] { return b.window.findChild<QLineEdit *>("setting_100") != nullptr; }));
    b.find<QLineEdit>("setting_100")->setText("80,125");
    CHECK(b.until([&] { return b.button("write_100")->isEnabled(); }));
    b.press("write_100");
    CHECK(b.says("$100 is now 80.125"));
    CHECK(idle(b));
    b.press("zero");
    CHECK(idle(b));
    confirmed(b)->setChecked(true);
    CHECK(b.until([&] { return b.button("run")->isEnabled(); }));
    b.press("run");
    CHECK(b.says("Job sent"));
    m.nap = 5;
    CHECK(b.until([&] { return b.state() == "Idle" && number_of(b.editor().status(), "progress") == 100 && !bool_of(b.editor().status(), "commanding"); }, 60000));
    b.workstation.close();
    out.executed = m.firmware.executed;
    out.settings = m.firmware.written;
    out.tool_zero = std::round(m.firmware.offset[2] * 1000);
    return out;
}
void every_language() {
    const QLocale own;
    const Written here = everything();
    CHECK(here.settings.size() == 1 && here.settings.at(100) == 80.125 && here.executed.size() > 25);
    QLocale::setDefault(QLocale(QLocale::German, QLocale::Germany));
    if (!std::setlocale(LC_ALL, "de_DE.UTF-8") && !std::setlocale(LC_ALL, "German_Germany.1252")) std::puts("no German locale here: only Qt speaks German");
    CHECK(everything() == here);
    std::setlocale(LC_ALL, "C");
    QLocale::setDefault(own);
}

// The computer's ports are asked for at every start, with a question, and a program that has them does not offer them.
void real_machine() {
    Bench simulated(false);
    simulated.document().mark_saved();
    const int asked = questions;
    CHECK(!simulated.window.again_with_ports() && simulated.find<QAction>("real_machine")->isEnabled());
    simulated.act("real_machine");
    CHECK(questions == asked + 1 && simulated.window.again_with_ports() && !simulated.window.isVisible());
    // A project that is to be kept keeps the window, without the ports.
    Bench drawn(false);
    draw(drawn);
    QTimer cancel;
    QObject::connect(&cancel, &QTimer::timeout, [&] {
        if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
            if (box->button(QMessageBox::Discard)) box->button(QMessageBox::Cancel)->click();
    });
    cancel.start(5);
    drawn.act("real_machine");
    CHECK(!drawn.window.again_with_ports() && drawn.window.isVisible());
    Machine m;
    Bench real(true, m.options);
    CHECK(!real.window.findChild<QAction *>("real_machine"));
    real.workstation.close();
}

// Until the controller has told its settings only a stop is offered: the driver would refuse the rest.
void before_its_settings() {
    Json status{{"connected", true}, {"active", false}, {"error", nullptr}, {"state", "Idle"}, {"ready", false}, {"position_lost", false}};
    const kerfkite::desktop::Allowed can = allowed(status);
    CHECK(can.reset && !can.home && !can.unlock && !can.zero && !can.jog && !can.run && !can.hold && !can.resume);
    CHECK(notice_of(status).text.find("Reading the controller's settings") == 0);
    status["ready"] = true;
    CHECK(allowed(status).run && allowed(status).zero && notice_of(status).text.empty());
    // What "Set work zero" is for is named: a rotary axis whose zero has moved is set with the others.
    CHECK(kerfkite::desktop::zero_question(status) == "Set work zero to where the tool is now, on X, Y and Z?");
    status["position_lost"] = true;
    status["zero_axes"] = "XYZ";
    CHECK(notice_of(status).text.find("rotary") == std::string::npos);
    status["zero_axes"] = "XYZA";
    CHECK(kerfkite::desktop::zero_question(status) == "Set work zero to where the tool is now, on X, Y, Z and A? The rotary axis has to be at its start angle.");
    CHECK(notice_of(status).text.find("Turn the rotary axis to its start angle first: work zero is set on X, Y, Z and A together.") != std::string::npos);
    CHECK(notice_of(status).text.find("Homing does instead") != std::string::npos);
    status["protocol"] = "marlin";  // homing takes it away there
    CHECK(notice_of(status).text.find("Marlin forgets it when it restarts and when it homes") != std::string::npos);
}

}  // namespace

void test_safety() {
    before_its_settings();
    numbers_as_typed();
    typed_and_not_left();
    every_language();
    hold_and_stop_wait_for_nothing();
    nothing_after_a_stop();
    stop_above_every_dialog();
    the_word_is_for_this_job();
    the_word_for_a_cylinder();
    refused_twice();
    unplugged();
    leaving();
    real_machine();
    escape();
#ifndef _WIN32
    two_copies();
#endif
}
