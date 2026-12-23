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
    column->addWidget(enabled_ = new QCheckBox("Enable manual keyboard jogging"));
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
    auto *hold = push("pendantHold", "Feed hold", &editor, [this] {
        disable("Feed hold requested");
        Json data = Json::object();
        data["action"] = "hold";
        editor_.command("/api/command", std::move(data));
    });
    auto *reset = push("pendantReset", "Reset / abort", &editor, [this] {
        // No question while the machine moves: it would only hold up the stop.
        const Allowed can = allowed(editor_.status());
        const bool moves = bool_of(editor_.status(), "active") || bool_of(editor_.status(), "commanding") || can.hold || can.resume;
        if (!moves && !editor_.ask_yes("Abort/reset the connected controller? Reconnection and re-establishing the work origin may be required.")) return;
        disable("Reset requested");
        editor_.workstation().stop([this](const Json &answer) {
            if (answer.contains("error")) editor_.say(text(string_of(answer, "error")) + " Use the machine's own stop.", true);
        });
    });
    grid->addWidget(hold, row, 0);
    grid->addWidget(reset, row, 1);
    column->addWidget(note_ = hint("Disabled"));
    note_->setObjectName("pendantStatus");
    column->addWidget(hint("The arrow keys move X and Y; Page Up and Page Down move Z, one step for each press. One axis moves at a time. Try it in the simulator first. "
                           "Letting a key go stops new requests; motion already accepted may continue. Feed hold and reset depend on the controller's firmware. This is "
                           "not a physical emergency stop. Gamepads and dedicated USB pendants are not read."));
    connect(enabled_, &QCheckBox::toggled, this, [this](bool on) {
        ++epoch_;
        note_->setText(on ? "Enabled. Each press moves one step while this panel is in view and this window has the keyboard." : "Disabled");
    });
    connect(&editor, &Editor::status_changed, this, [this, hold, reset] {
        const Allowed can = allowed(editor_.status());
        hold->setEnabled(can.hold);
        reset->setEnabled(can.reset);
    });
    qApp->installEventFilter(this);
}

Pendant::~Pendant() { qApp->removeEventFilter(this); }

bool Pendant::enabled() const { return enabled_->isChecked() && isVisible() && window()->isActiveWindow(); }

void Pendant::disable(const QString &reason) {
    if (!enabled_->isChecked() && !pending_) return;
    enabled_->setChecked(false);
    ++epoch_;
    note_->setText(reason);
}

void Pendant::jog(const Json &intent) {
    if (!enabled() || pending_) return;
    const unsigned asked = epoch_;
    Json jog;
    try {
        jog = machine::jog_command(intent, step_->currentData().toString().toDouble(), feed_->value());
    } catch (const std::exception &e) {
        disable("Jog stopped: " + QString(e.what()));
        return editor_.say(e.what(), true);
    }
    pending_ = true;
    // The status is asked for at the press: a machine that has begun something else since is not jogged.
    editor_.workstation().ask("GET", "/api/status", Json(), [this, asked, jog](const Json &status) {
        if (asked != epoch_ || !enabled() || !bool_of(status, "connected") || bool_of(status, "active") || string_of(status, "state") != "Idle") {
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
    disable("Disabled after leaving manual controls");
    QWidget::hideEvent(event);
}

}  // namespace desktop
}  // namespace kerfkite
