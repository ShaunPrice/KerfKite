#include <QBoxLayout>
#include <QGridLayout>
#include <QPlainTextEdit>
#include <QPointer>
#include <QTimer>

#include "../../form.hpp"
#include "../../machine_view.hpp"
#include "panels.hpp"
#include "protocols.hpp"

namespace kerfkite {
namespace desktop {

void when_idle(Editor &editor, QObject *owner, std::function<void(const Json &)> done) {
    QTimer::singleShot(300, owner, [&editor, owner = QPointer<QObject>(owner), done = std::move(done)] {
        editor.workstation().ask("GET", "/api/status", Json(), [&editor, owner, done](const Json &status) {
            if (!owner) return;
            if (bool_of(status, "active")) when_idle(editor, owner, done);
            else done(status);
        });
    });
}

std::string cut_short(const Json &status) {
    if (!bool_of(status, "connected")) return "the controller was disconnected";
    const std::string error = string_of(status, "error");
    if (!error.empty()) return error;
    return number_of(status, "progress") < 100 ? "it was stopped" : "";
}

bool ready_to_move(const Editor &editor) { return allowed(editor.status()).jog && !bool_of(editor.status(), "commanding"); }

Control::Control(Editor &editor) : editor_(editor), port_(choice_field("port", {})) {
    auto *column = new QVBoxLayout(this);
    port_->setAccessibleName("Controller port");
    column->addWidget(port_);
    auto *link = new QHBoxLayout;
    column->addLayout(link);
    link->addWidget(find_ = push("find_ports", "Find ports", &editor, [this] { list_ports(); }));
    link->addWidget(connect_ = push("connect", "Connect", &editor, [this] { connect_or_leave(); }));
    find_->setVisible(editor_.workstation().hardware());
    column->addWidget(hint_ = hint(QString()));
    hint_->setObjectName("protocolHint");
    auto *grid = new QGridLayout;
    column->addLayout(grid);
    const auto add = [&](const char *name, const QString &label, const std::function<void()> &run) { return buttons_[name] = push(name, label, &editor, run); };
    const auto action = [this](const char *name, const std::string &question) {
        if (!editor_.ask_yes(QString::fromStdString(question))) return;
        Json data = Json::object();
        data["action"] = name;
        editor_.command("/api/command", std::move(data));
    };
    grid->addWidget(add("home", "Home", [action] { action("home", "Home the machine? The axes will move to their switches."); }), 0, 0);
    grid->addWidget(add("unlock", "Unlock",
                        [action] {
                            action("unlock",
                                   "Unlock the controller? Check first that the machine is clear and safe to move. Its position may have been lost: set work zero "
                                   "again, or home it.");
                        }),
                    0, 1);
    grid->addWidget(add("zero", "Set work zero here", [this, action] { action("zero", zero_question(editor_.status())); }), 1, 0, 1, 2);
    grid->addWidget(head_ = push("applyHead", "Apply mounted head mode, outputs off", &editor, [this] { apply_head(); }), 2, 0, 1, 2);
    step_ = new QComboBox;
    step_->setObjectName("jog_step");
    step_->setAccessibleName("Jog step");
    for (const char *step : {"0.01", "0.1", "1", "10"}) step_->addItem(QString(step) + " mm", QString(step).toDouble());
    step_->setCurrentIndex(1);
    feed_ = number_field("jog_feed", 1, 1000, 300, 0, 50, "mm/min");
    feed_->setAccessibleName("Jog feed");
    grid->addWidget(new QLabel("Jog step"), 3, 0);
    grid->addWidget(step_, 3, 1);
    grid->addWidget(new QLabel("Jog feed"), 4, 0);
    grid->addWidget(feed_, 4, 1);
    int row = 5;
    for (const char *axis : {"X", "Y", "Z"}) {
        for (const int direction : {-1, 1})
            grid->addWidget(add((std::string("jog_") + axis + (direction < 0 ? "-" : "+")).c_str(), QString(axis) + (direction < 0 ? QString::fromUtf8(" \xe2\x88\x92") : QString(" +")),
                                [this, axis, direction] { jog(axis, direction); }),
                            row, direction < 0 ? 0 : 1);
        ++row;
    }
    column->addWidget(hint("Hold may leave the spindle running. Stop is not a hardware emergency stop."));
    log_ = new QPlainTextEdit;
    log_->setObjectName("log");
    log_->setReadOnly(true);
    log_->setAccessibleName("Controller messages");
    log_->setMinimumHeight(120);
    column->addWidget(log_);
    connect(&editor, &Editor::status_changed, this, [this] { show_status(); });
    connect(&editor, &Editor::changed, this, [this] { show_status(); });
    list_ports();
}

void Control::list_ports() {
    const QVariant chosen = port_->currentData();
    port_->clear();
    port_->addItem("Simulator", "simulator");
    if (!editor_.workstation().hardware()) return;
    editor_.workstation().ask("GET", "/api/ports", Json(), [this, chosen](const Json &ports) {
        if (!ports.is_array()) return;
        for (const Json &port : ports) {
            const std::string device = port.is_string() ? port.get<std::string>() : string_of(port, "device");
            if (device.empty() || port_->findData(text(device)) >= 0) continue;
            const std::string about = string_of(port, "description");
            port_->addItem(text(about.empty() ? device : device + "  " + about), text(device));
        }
        port_->setCurrentIndex(std::max(0, port_->findData(chosen)));
    });
}

void Control::connect_or_leave() {
    if (bool_of(editor_.status(), "connected")) {
        if (bool_of(editor_.status(), "active")) return editor_.say("Stop the job before you disconnect.", true);
        return editor_.command("/api/disconnect", Json::object());
    }
    Json data = Json::object();
    data["port"] = text(port_->currentData().toString());
    data["protocol"] = editor_.document().setting("protocol");
    editor_.say("Connecting…");
    editor_.command("/api/connect", std::move(data), [this](const Json &) { editor_.say("Connected."); });
}

void Control::jog(const char *axis, int direction) {
    Json data = Json::object();
    data["action"] = "jog";
    data["axis"] = axis;
    data["distance"] = direction * step_->currentData().toDouble();
    data["feed"] = feed_->value();
    editor_.command("/api/command", std::move(data));
}

void Control::apply_head() {
    if (!editor_.ask_yes("Confirm the selected head is mounted, then re-establish Z/focus and work origin. Apply controller mode with outputs off?")) return;
    Json data = Json::object();
    data["mode"] = editor_.document().setting("mode");
    data["confirmed"] = true;
    editor_.command("/api/head", std::move(data), [this](const Json &answer) { editor_.say(text(string_of(answer, "message"))); });
}

void Control::show_status() {
    const Json &status = editor_.status();
    Allowed can = allowed(status);
    if (bool_of(status, "commanding")) can.home = can.unlock = can.zero = can.jog = false;
    const bool connected = bool_of(status, "connected");
    bool live = true;
    QString about;
    try {
        const std::string id = string_of(editor_.document().settings(), "protocol", "grbl");
        const server::Protocol &protocol = server::protocol_named(id);
        live = protocol.live_transport;
        if (!live) about = text(protocol.name) + ": export the G-code and open it in that program. There is no live connection to it from here.";
    } catch (const std::exception &e) {
        live = false;
        about = e.what();
    }
    hint_->setText(about);
    hint_->setVisible(!about.isEmpty());
    connect_->setText(connected ? "Disconnect" : "Connect");
    connect_->setEnabled((connected || live) && !bool_of(status, "commanding"));
    port_->setEnabled(!connected);
    find_->setEnabled(!connected);
    buttons_["home"]->setEnabled(can.home);
    buttons_["unlock"]->setEnabled(can.unlock);
    buttons_["zero"]->setEnabled(can.zero);
    head_->setEnabled(can.jog);
    for (auto &each : buttons_)
        if (each.first.compare(0, 4, "jog_") == 0) each.second->setEnabled(can.jog);
    if (!status.contains("log") || !status.at("log").is_array()) return;
    QString lines;
    for (const Json &line : status.at("log"))
        if (line.is_string()) lines += text(line.get<std::string>()) + "\n";
    if (lines == log_->toPlainText()) return;
    log_->setPlainText(lines);
    log_->moveCursor(QTextCursor::End);
}

void add_machine(Editor &editor) {
    auto *profiles = new Profiles(editor);
    auto *settings = new ControllerSettings(editor);
    editor.add_section(Tab::Control, "Machine", new Control(editor));
    editor.add_section(Tab::Control, "Manual and pendant control", new Pendant(editor), false);
    editor.add_section(Tab::Control, "Phone pendant", new Phone(editor), false);
    editor.add_section(Tab::Control, "My machine profiles", profiles, false);
    editor.add_section(Tab::Control, "Zero on a touch plate", new TouchPlate(editor), false);
    editor.add_section(Tab::Control, "Probe levelling", new Levelling(editor), false);
    editor.add_section(Tab::Control, "Controller settings", settings->settings_panel(), false);
    editor.add_section(Tab::Control, "Calibrate an axis", settings->calibration_panel(), false);
    editor.add_section(Tab::Control, "Surface the spoilboard", new Spoilboard(editor), false);
    editor.add_section(Tab::Control, "Macros", new Macros(editor), false);
    editor.add_section(Tab::Images, "Camera bed registration", new CameraRegistration(editor, *profiles), false);
    // The menu shows where each thing is; only a panel's own buttons move the machine.
    for (const char *title : {"Machine", "Manual and pendant control", "Phone pendant", "My machine profiles", "Zero on a touch plate", "Probe levelling", "Controller settings",
                              "Calibrate an axis", "Surface the spoilboard", "Macros"})
        editor.add_action("Machine", ("machine_" + QString(title).toLower().replace(' ', '_')).toUtf8().constData(), QString(title) == "Machine" ? "&Connect and machine state" : title,
                          QKeySequence(), [&editor, title] { editor.show_section(title); });
}

}  // namespace desktop
}  // namespace kerfkite
