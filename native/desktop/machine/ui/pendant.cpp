#include "../core/pendant.hpp"

#include <QAbstractItemView>
#include <QAbstractSlider>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QBoxLayout>
#include <QButtonGroup>
#include <QGridLayout>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QTextEdit>
#include <algorithm>

#include "../../canvas.hpp"
#include "../../form.hpp"
#include "../../machine_view.hpp"
#include "../../view3d.hpp"
#include "panels.hpp"

namespace kerfkite {
namespace desktop {

namespace {

// The key of a jog as the web editor names it, or empty.
const char *jog_key(int key) {
    switch (key) {
    case Qt::Key_Left: return "ArrowLeft";
    case Qt::Key_Right: return "ArrowRight";
    case Qt::Key_Up: return "ArrowUp";
    case Qt::Key_Down: return "ArrowDown";
    case Qt::Key_PageUp: return "PageUp";
    case Qt::Key_PageDown: return "PageDown";
    default: return "";
    }
}

// Whether the keys belong to what has the focus: a field, a list, a slider, a menu or the names of the tabs.
bool typing() {
    if (QApplication::activeModalWidget() || QApplication::activePopupWidget()) return true;
    const QWidget *focus = QApplication::focusWidget();
    if (const auto *press = qobject_cast<const QAbstractButton *>(focus)) return press->group();
    return qobject_cast<const QLineEdit *>(focus) || qobject_cast<const QAbstractSpinBox *>(focus) || qobject_cast<const QComboBox *>(focus) ||
           qobject_cast<const QTextEdit *>(focus) || qobject_cast<const QPlainTextEdit *>(focus) || qobject_cast<const QAbstractItemView *>(focus) ||
           qobject_cast<const QAbstractSlider *>(focus);
}

}  // namespace

Pendant::Pendant(Editor &editor) : editor_(editor) {
    setFocusPolicy(Qt::ClickFocus);  // a click beside the fields gives the keys to the pendant
    auto *column = new QVBoxLayout(this);
    column->addWidget(enabled_ = new QCheckBox("Enable manual keyboard /\ngamepad jogging"));
    enabled_->setObjectName("pendantEnabled");
    auto *grid = new QGridLayout;
    column->addLayout(grid);
    step_ = choice_field("pendantStep", {{"0.01", "0.01 mm"}, {"0.1", "0.1 mm"}, {"1", "1 mm"}, {"10", "10 mm"}});
    step_->setCurrentIndex(2);
    step_->setAccessibleName("Pendant step");
    feed_ = number_field("pendantFeed", 1, 1000, 300, 0, 50, "mm/min");
    feed_->setAccessibleName("Pendant feed");
    grid->addWidget(new QLabel("Step"), 0, 0);
    grid->addWidget(step_, 0, 1);
    grid->addWidget(new QLabel("Feed"), 1, 0);
    grid->addWidget(feed_, 1, 1);
    int row = 2;
    for (const char *axis : {"X", "Y", "Z"}) {
        for (const int direction : {-1, 1})
            grid->addWidget(push((std::string("pendant_") + axis + (direction < 0 ? "-" : "+")).c_str(),
                                 QString(axis) + (direction < 0 ? QString::fromUtf8(" \xe2\x88\x92") : QString(" +")), &editor,
                                 [this, axis, direction] { jog(Json::array({Json(axis), Json(direction)})); }),
                            row, direction < 0 ? 0 : 1);
        ++row;
    }
    device_ = choice_field("pendantDevice", {{"", "Disabled"}});
    mapping_ = choice_field("pendantMapping", {{"xy", "Left stick: X / Y"}, {"xyz", "Left stick: X / Y; right vertical: Z"}});
    hold_to_jog_ = choice_field("pendantDeadman", {{"4", "Button 4 · left shoulder"}, {"5", "Button 5 · right shoulder"}, {"0", "Button 0 · lower face button"}});
    const std::pair<const char *, QComboBox *> choices[] = {{"Gamepad", device_}, {"Axis mapping", mapping_}, {"Hold-to-jog button", hold_to_jog_}};
    for (const auto &each : choices) {
        each.second->setAccessibleName(each.first);
        grid->addWidget(new QLabel(each.first), row, 0);
        grid->addWidget(each.second, row++, 1);
        connect(each.second, &QComboBox::currentIndexChanged, this, [this] {
            disable(QString());
            note_->setText("Mapping changed; check it, then enable jogging again");
        });
    }
    grid->addWidget(push("pendantRefresh", "Find gamepads", &editor,
                         [this] {
                             list_pads();
                             note_->setText(editor_.workstation().alone() ? "No gamepad is read in an assistant's window."
                                            : !pads_                      ? "Gamepads are not read on this system."
                                            : device_->count() > 1        ? "Choose the gamepad, then enable jogging."
                                                                          : "No gamepad was found. Only those with the standard layout, as an Xbox or PlayStation pad has it, are listed. "
                                                                            "Connect it or press a button on it, then find gamepads again.");
                         }),
                    row++, 0, 1, 2);
    auto *hold = push("pendantHold", "Feed hold", &editor, [this] { this->hold(); });
    auto *reset = push("pendantReset", "Reset / abort", &editor, [this] {
        // No question while the machine moves: it would only hold up the stop.
        const Allowed can = allowed(editor_.status());
        const bool moves = bool_of(editor_.status(), "active") || bool_of(editor_.status(), "commanding") || can.hold || can.resume;
        if (!moves && !editor_.ask_yes("Abort/reset the connected controller? Reconnection and re-establishing the work origin may be required.")) return;
        stop("Reset requested");
    });
    grid->addWidget(hold, row, 0);
    grid->addWidget(reset, row, 1);
    column->addWidget(note_ = hint("Disabled"));
    note_->setObjectName("pendantStatus");
    column->addWidget(hint("The arrow keys move X and Y; Page Up and Page Down move Z, one step for each press. Gamepad: hold the chosen button with the stick centred, then push the "
                           "stick for one step (1 mm at most). Let it return to the centre before another step. One axis moves at a time. While jogging is enabled, the right face "
                           "button (B or circle) is STOP and Start or Menu is feed hold. Check the mapping in the simulator first. Letting a key or a button go stops new requests; motion already "
                           "accepted may continue. Feed hold and reset depend on the controller's firmware. This is not a physical emergency stop. Dedicated USB pendants are not read."));
    connect(enabled_, &QCheckBox::toggled, this, [this](bool on) {
        ++epoch_;
        note_->setText(!on           ? "Disabled"
                       : pad().empty() ? "Enabled. Each press moves one step while this panel is in view and this window has the keyboard."
                                       : "Enabled. Release the gamepad button, then hold it with the stick centred before jogging.");
        rules_.start();
        if (on && !pad().empty()) look_.start();
        else look_.stop();
    });
    // The keys and the gamepad wait while a field has the keyboard, as the one just used to choose the gamepad would.
    connect(enabled_, &QCheckBox::clicked, this, [this] { enabled_->setFocus(); });
    clock_.start();
    look_.setInterval(16);
    look_.setTimerType(Qt::PreciseTimer);
    connect(&look_, &QTimer::timeout, this, [this] { look(); });
    watch_.setInterval(2000);
    connect(&watch_, &QTimer::timeout, this, [this] {
        if (!enabled_->isChecked() && !QApplication::activePopupWidget()) list_pads();
    });
    connect(&editor, &Editor::status_changed, this, [this, hold, reset] {
        const Allowed can = allowed(editor_.status());
        hold->setEnabled(can.hold);
        reset->setEnabled(can.reset);
    });
    qApp->installEventFilter(this);
}

Pendant::~Pendant() { qApp->removeEventFilter(this); }

double Pendant::chosen_step() const { return step_->currentData().toString().toDouble(); }

bool Pendant::enabled() const { return enabled_->isChecked() && isVisible() && window()->isActiveWindow(); }

void Pendant::disable(const QString &reason) {
    if (!enabled_->isChecked() && !pending_) return;
    enabled_->setChecked(false);
    ++epoch_;
    note_->setText(reason);
}

void Pendant::hold() {
    disable("Feed hold requested");
    Json data = Json::object();
    data["action"] = "hold";
    editor_.command("/api/command", std::move(data));
}

void Pendant::stop(const QString &reason) {
    editor_.workstation().stop([this](const Json &answer) {
        if (answer.contains("error")) editor_.say(text(string_of(answer, "error")) + " Use the machine's own stop.", true);
    });
    disable(reason);
}

void Pendant::jog(const Json &intent, double step, const std::function<bool()> &still) {
    if (!enabled() || pending_ || (still && !still())) return;
    const unsigned asked = epoch_;
    Json jog;
    try {
        jog = machine::jog_command(intent, step > 0 ? step : chosen_step(), feed_->value());
    } catch (const std::exception &e) {
        disable("Jog stopped: " + QString(e.what()));
        return editor_.say(e.what(), true);
    }
    pending_ = true;
    // The status is asked for at the press: a machine that has begun something else since is not jogged.
    editor_.workstation().ask("GET", "/api/status", Json(), [this, asked, jog, still](const Json &status) {
        if (asked != epoch_ || !enabled() || (still && !still()) || !bool_of(status, "connected") || bool_of(status, "active") || string_of(status, "state") != "Idle") {
            pending_ = false;
            if (asked == epoch_) note_->setText("Jog skipped: controller must be connected and idle");
            return;
        }
        editor_.command(
            "/api/command", jog,
            [this, asked, jog](const Json &) {
                pending_ = false;
                if (asked == epoch_) note_->setText(text(string_of(jog, "axis")) + " " + QString::number(number_of(jog, "distance")) + " mm requested");
            },
            [this](const Json &answer) {
                disable("Jog stopped: " + text(string_of(answer, "error")));
                pending_ = false;
            });
    });
}

// ---- the gamepad

void Pendant::use_pads(std::unique_ptr<PadReader> pads) {
    pads_ = std::move(pads);
    list_pads();
}

std::string Pendant::pad() const { return text(device_->currentData().toString()); }

void Pendant::list_pads() {
    if (editor_.workstation().alone()) return;
    if (!pads_) pads_ = system_pads();
    if (!pads_) return;
    const std::vector<PadReader::Name> found = pads_->list();
    rules_.relisted();
    bool same = device_->count() == static_cast<int>(found.size()) + 1;
    for (size_t i = 0; same && i < found.size(); ++i) same = text(device_->itemData(static_cast<int>(i) + 1).toString()) == found[i].id && text(device_->itemText(static_cast<int>(i) + 1)) == found[i].name;
    if (same) return;
    const QVariant chosen = device_->currentData();
    const QSignalBlocker quiet(device_);
    while (device_->count() > 1) device_->removeItem(1);
    for (const PadReader::Name &each : found) device_->addItem(text(each.name), text(each.id));
    device_->setCurrentIndex(std::max(0, device_->findData(chosen)));
    if (device_->currentData() != chosen) disable("Disabled after gamepad disconnected");
}

void Pendant::look() {
    const std::string id = pad();
    if (!enabled_->isChecked() || !pads_ || id.empty()) return;
    const auto now = pads_->read(id);
    if (!now) return disable("Disabled after gamepad disconnected");
    const int button = hold_to_jog_->currentData().toInt();
    const bool elsewhere = typing();
    const machine::PadRules::Asked asked = rules_.look(static_cast<double>(clock_.elapsed()), *now, text(mapping_->currentData().toString()), button, chosen_step(), feed_->value(),
                                                       enabled() && !elsewhere && !pending_);
    using Ask = machine::PadRules::Ask;
    if (asked.what == Ask::Stop) {
        editor_.say("Stop sent.");
        stop("Stop sent from the gamepad. Check the machine, then enable jogging again.");
    } else if (asked.what == Ask::Hold) {
        hold();
    } else if (asked.what == Ask::Jog) {
        jog(asked.intent, asked.step, [this, id, button] {
            const auto last = pads_->read(id);
            return !typing() && last && last->buttons[static_cast<size_t>(button)] && !last->buttons[machine::kPadStop];
        });
    } else if (elsewhere && now->buttons[static_cast<size_t>(button)]) {
        note_->setText("The gamepad waits while a field or a dialog has the keyboard.");
    }
}

void Pendant::showEvent(QShowEvent *event) {
    list_pads();
    watch_.start();
    QWidget::showEvent(event);
}

bool Pendant::eventFilter(QObject *watched, QEvent *event) {
    switch (event->type()) {
    case QEvent::WindowDeactivate:
        if (watched == window()) disable("Disabled after the window lost the keyboard");
        break;
    // A shortcut of the drawing on the same key gives way while the pendant is on.
    case QEvent::ShortcutOverride:
    case QEvent::KeyPress: {
        auto *key = static_cast<QKeyEvent *>(event);
        const std::string name = jog_key(key->key());
        if (name.empty() || (key->modifiers() & ~Qt::KeypadModifier) || !enabled() || typing()) break;
        auto *widget = qobject_cast<QWidget *>(watched);
        if (!widget || widget->window() != window()) break;
        event->accept();
        // A drawing or a model that has the keyboard never sends a key to the machine: it is too easily taken for moving the view.
        if (qobject_cast<Canvas *>(widget) || qobject_cast<View3D *>(widget)) {
            if (event->type() == QEvent::KeyPress) note_->setText("The drawing has the keyboard, so nothing moved. Click in this panel, then press the key again.");
            return true;
        }
        if (event->type() == QEvent::KeyPress && !key->isAutoRepeat()) jog(machine::jog_of_key(name));
        return true;
    }
    default: break;
    }
    return QWidget::eventFilter(watched, event);
}

void Pendant::hideEvent(QHideEvent *event) {
    watch_.stop();
    disable("Disabled after leaving manual controls");
    QWidget::hideEvent(event);
}

}  // namespace desktop
}  // namespace kerfkite
