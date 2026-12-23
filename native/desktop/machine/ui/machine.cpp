#include <QBoxLayout>
#include <QGridLayout>
#include <QPlainTextEdit>
#include <map>

#include "../../editor.hpp"
#include "../../form.hpp"
#include "../../machine_view.hpp"

namespace kerfkite {
namespace desktop {

namespace {

class Control : public QWidget {
public:
    explicit Control(Editor &editor) : editor_(editor), port_(choice_field("port", {})) {
        auto *column = new QVBoxLayout(this);
        auto *link = new QHBoxLayout;
        column->addLayout(link);
        port_->setAccessibleName("Controller port");
        link->addWidget(port_, 1);
        link->addWidget(connect_ = push("connect", "Connect", &editor, [this] { connect_or_leave(); }));
        auto *grid = new QGridLayout;
        column->addLayout(grid);
        const auto add = [&](const char *name, const QString &label, const std::function<void()> &run) { return buttons_[name] = push(name, label, &editor, run); };
        const auto action = [this](const char *name, const char *question) {
            if (!editor_.ask_yes(question)) return;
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
        grid->addWidget(add("zero", "Set work zero here", [action] { action("zero", "Set work zero to where the tool is now, on X, Y and Z?"); }), 1, 0, 1, 2);
        step_ = new QComboBox;
        step_->setObjectName("jog_step");
        for (const char *step : {"0.01", "0.1", "1", "10"}) step_->addItem(QString(step) + " mm", QString(step).toDouble());
        step_->setCurrentIndex(1);
        feed_ = number_field("jog_feed", 1, 1000, 300, 0, 50, "mm/min");
        grid->addWidget(new QLabel("Jog step"), 2, 0);
        grid->addWidget(step_, 2, 1);
        grid->addWidget(new QLabel("Jog feed"), 3, 0);
        grid->addWidget(feed_, 3, 1);
        int row = 4;
        for (const char *axis : {"X", "Y", "Z"}) {
            for (const int direction : {-1, 1})
                grid->addWidget(add((std::string("jog_") + axis + (direction < 0 ? "-" : "+")).c_str(), QString(axis) + (direction < 0 ? QString::fromUtf8(" \xe2\x88\x92") : QString(" +")),
                                    [this, axis, direction] { jog(axis, direction); }),
                                row, direction < 0 ? 0 : 1);
            ++row;
        }
        log_ = new QPlainTextEdit;
        log_->setReadOnly(true);
        log_->setAccessibleName("Controller messages");
        log_->setMinimumHeight(120);
        column->addWidget(log_);
        QObject::connect(&editor, &Editor::status_changed, this, [this] { show(); });
        list_ports();
    }

private:
    void list_ports() {
        port_->clear();
        port_->addItem("Simulator", "simulator");
        if (!editor_.workstation().hardware()) return;
        editor_.workstation().ask("GET", "/api/ports", Json(), [this](const Json &ports) {
            if (!ports.is_array()) return;
            for (const Json &port : ports) {
                const std::string device = port.is_string() ? port.get<std::string>() : string_of(port, "device");
                if (device.empty() || device == "simulator") continue;
                const std::string about = string_of(port, "description");
                port_->addItem(text(about.empty() ? device : device + "  " + about), text(device));
            }
        });
    }
    void connect_or_leave() {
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
    void jog(const char *axis, int direction) {
        Json data = Json::object();
        data["action"] = "jog";
        data["axis"] = axis;
        data["distance"] = direction * step_->currentData().toDouble();
        data["feed"] = feed_->value();
        editor_.command("/api/command", std::move(data));
    }
    void show() {
        const Json &status = editor_.status();
        Allowed can = allowed(status);
        if (bool_of(status, "commanding")) can.home = can.unlock = can.zero = can.jog = false;
        const bool connected = bool_of(status, "connected");
        connect_->setText(connected ? "Disconnect" : "Connect");
        port_->setEnabled(!connected);
        buttons_["home"]->setEnabled(can.home);
        buttons_["unlock"]->setEnabled(can.unlock);
        buttons_["zero"]->setEnabled(can.zero);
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

    Editor &editor_;
    QComboBox *port_, *step_;
    QPushButton *connect_;
    QDoubleSpinBox *feed_;
    std::map<std::string, QPushButton *> buttons_;
    QPlainTextEdit *log_;
};

}  // namespace

void add_machine(Editor &editor) { editor.add_section(Tab::Control, "Machine", new Control(editor)); }

}  // namespace desktop
}  // namespace kerfkite
