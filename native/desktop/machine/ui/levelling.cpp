#include <QBoxLayout>
#include <QFileDialog>
#include <QFormLayout>

#include "../../form.hpp"
#include "../core/words.hpp"
#include "panels.hpp"

namespace kerfkite {
namespace desktop {

namespace {

QString millimetres(double value) { return (value > 0 ? "+" : "") + text(machine::fixed(value, 3)); }

}  // namespace

Levelling::Levelling(Editor &editor) : editor_(editor) {
    auto *column = new QVBoxLayout(this);
    column->addWidget(hint("Probes the stock on a grid over the previewed router job and follows that surface while cutting. Needs a Grbl-family controller with a probe input. Connect "
                           "the probe, test that it triggers, stop the spindle and set work zero just above or on the stock before probing. Work Z zero is set where the first "
                           "point touches."));
    auto *form = new QFormLayout;
    column->addLayout(form);
    const auto field = [&](const QString &label, QDoubleSpinBox *box) {
        box->setAccessibleName(label);
        form->addRow(label, box);
        return box;
    };
    spacing_ = field("Probe spacing", number_field("levelSpacing", 1, 100, 10, 1, 1, "mm"));
    feed_ = field("Probe feed", number_field("levelFeed", 1, 200, 25, 0, 1, "mm/min"));
    clearance_ = field("Probe clearance Z", number_field("levelClearance", .5, 25, 2, 1, .5, "mm"));
    depth_ = field("Probe depth", number_field("levelDepth", .1, 5, 1, 1, .1, "mm"));
    column->addWidget(confirmed_ = new QCheckBox("Probe connected and tested,\nspindle stopped, work zero set at\nthe stock surface"));
    confirmed_->setObjectName("levelConfirmed");
    confirmed_->setAccessibleName("Probe connected and tested, spindle stopped, work zero set at the stock surface");
    column->addWidget(probe_ = push("levelProbe", "Probe surface", &editor, [this] { probe(); }));
    column->addWidget(push("levelClear", "Forget surface", &editor, [this] {
        editor_.workstation().ask("POST", "/api/level/clear", Json::object(), [this](const Json &answer) {
            if (answer.contains("error")) return editor_.say(text(string_of(answer, "error")), true);
            show_state(answer);
            editor_.say("Probed surface forgotten");
        });
    }));
    column->addWidget(push("levelExport", "Export levelled G-code…", &editor, [this] {
        const QString file = QFileDialog::getSaveFileName(this, "Export levelled G-code", "engraving-levelled.nc", "G-code (*.nc *.gcode)");
        if (!file.isEmpty()) export_program(file);
    }));
    column->addWidget(state_ = new QLabel("No surface probed"));
    state_->setObjectName("levelState");
    state_->setWordWrap(true);
    column->addWidget(use_ = new QCheckBox("Follow the probed surface\nwhen running"));
    use_->setObjectName("levelUse");
    use_->setEnabled(false);
    editor.add_run_options([this](const Json &) {
        Json out = Json::object();
        if (use_->isChecked()) out["leveled"] = true;
        return out;
    });
    // Another program than the one the operator has confirmed.
    connect(use_, &QCheckBox::toggled, this, [this] {
        if (auto *confirmed = editor_.window()->findChild<QCheckBox *>("confirmed")) confirmed->setChecked(false);
    });
    connect(&editor, &Editor::status_changed, this, [this] { probe_->setEnabled(!busy_ && ready_to_move(editor_)); });
    // Setting zero, homing, changing the head or reconnecting forgets the surface.
    connect(&timer_, &QTimer::timeout, this, [this] {
        if (busy_ || !(isVisible() || use_->isChecked())) return;
        editor_.workstation().ask("GET", "/api/level", Json(), [this](const Json &state) {
            if (!busy_) show_state(state);
        });
    });
    timer_.start(2000);
}

Json Levelling::current_job() const {
    if (!editor_.preview_current()) throw ValueError("Generate a current preview first");
    return editor_.previewed_request();
}

void Levelling::show_state(const Json &state) {
    const Json *surface = machine::find(state, "surface"), *plan = machine::find(state, "plan");
    if (surface && surface->is_object()) {
        const auto count = [&](const char *name) { return QString::number(static_cast<int>(number_of(*surface, name))); };
        state_->setText("Surface probed at " + QString::number(surface->at("offsets").size()) + " points (" + count("columns") + " × " + count("rows") +
                        "): " + millimetres(number_of(*surface, "lowest")) + " to " + millimetres(number_of(*surface, "highest")) + " mm from work zero");
        use_->setEnabled(true);
        return;
    }
    state_->setText(plan && plan->is_object() ? "Probing: " + QString::number(static_cast<int>(number_of(*plan, "probed"))) + " of " + QString::number(plan->at("points").size()) + " points"
                                              : QString("No surface probed"));
    use_->setEnabled(false);
    use_->setChecked(false);
}

void Levelling::probe() {
    if (busy_) return editor_.say("Probing is already running", true);
    Json request = Json::object();
    try {
        request["project"] = current_job();
    } catch (const std::exception &e) {
        return editor_.say(e.what(), true);
    }
    if (!confirmed_->isChecked()) return editor_.say("Confirm the probe setup first", true);
    request["confirmed"] = true;
    request["spacing"] = machine::plain(spacing_->value());
    request["feed"] = machine::plain(feed_->value());
    request["clearance"] = machine::plain(clearance_->value());
    request["depth"] = machine::plain(depth_->value());
    busy_ = true;
    probe_->setEnabled(false);
    editor_.command(
        "/api/level/probe", std::move(request),
        [this](const Json &state) {
            show_state(state);
            confirmed_->setChecked(false);
            editor_.say("Probing started; keep clear of the machine");
            watch();
        },
        [this](const Json &) { finished(); });
}

void Levelling::finished() {
    busy_ = false;
    probe_->setEnabled(ready_to_move(editor_));
}

void Levelling::watch() {
    QTimer::singleShot(400, this, [this] {
        editor_.workstation().ask("GET", "/api/status", Json(), [this](const Json &status) {
            editor_.workstation().ask("GET", "/api/level", Json(), [this, active = bool_of(status, "active")](const Json &state) {
                const Json *plan = machine::find(state, "plan");
                show_state(state);
                if (!plan || plan->is_null()) {
                    finished();
                    return editor_.say("Probing was cancelled", true);
                }
                active ? watch() : collect();
            });
        });
    });
}

void Levelling::collect() {
    editor_.workstation().ask("POST", "/api/level/collect", Json::object(), [this](const Json &answer) {
        finished();
        if (answer.contains("error")) return editor_.say(text(string_of(answer, "error")), true);
        show_state(answer);
        use_->setChecked(true);
        editor_.say("Surface probed. The next run follows it; untick to run without levelling.");
    });
}

void Levelling::export_program(const QString &file) {
    Json request = Json::object();
    try {
        request["project"] = current_job();
    } catch (const std::exception &e) {
        return editor_.say(e.what(), true);
    }
    editor_.workstation().ask("POST", "/api/level/program", std::move(request), [this, file](const Json &answer) {
        try {
            if (!answer.contains("lines")) throw ValueError(string_of(answer, "error"));
            std::string out;
            for (const Json &line : answer.at("lines")) out += line.get<std::string>() + '\n';
            write_file(file, out);
            editor_.say("Levelled G-code exported. It is valid only for this board in this position." + cutter_warning(editor_.preview()),
                        bool_of(editor_.preview(), "cuts_too_deep"));
        } catch (const std::exception &e) {
            editor_.say(e.what(), true);
        }
    });
}

}  // namespace desktop
}  // namespace kerfkite
