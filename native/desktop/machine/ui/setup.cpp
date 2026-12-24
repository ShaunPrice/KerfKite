// The machine setup tools: work zero from a touch plate, the controller's settings, an axis's steps per millimetre, a
// surfacing job and the operator's macros. Everything that moves the machine or writes to its controller asks first
// and goes through the workstation's setup routes.
#include <QBoxLayout>
#include <QFileDialog>
#include <QFormLayout>
#include <QGridLayout>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QScrollArea>
#include <cmath>

#include "../../form.hpp"
#include "../core/setup_tools.hpp"
#include "../core/words.hpp"
#include "panels.hpp"

namespace kerfkite {
namespace desktop {

namespace {

QDoubleSpinBox *named(QDoubleSpinBox *box, const QString &name) {
    box->setAccessibleName(name);
    return box;
}

const Json *entry(const Json &object, const char *name) { return machine::find(object, name); }

}  // namespace

// ---- work zero from a touch plate

TouchPlate::TouchPlate(Editor &editor) : editor_(editor) {
    auto *column = new QVBoxLayout(this);
    column->addWidget(hint("Put the plate on the front-left corner of the stock with its lead connected, and the clip on the cutter. Touch the clip to the plate and check that "
                           "the controller reports the probe before trusting it. For Z alone, place the cutter over the plate. For X, Y and Z, place it over the plate within "
                           "the distance given of the plate's left and front faces, with room to its left and in front. A Marlin firmware has to be built with the G38 probing "
                           "move, and the program stops at the first probe when it is not. Keep a hand near the stop."));
    auto *form = new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    column->addLayout(form);
    form->addRow("Probe", axes_ = choice_field("setupProbeAxes", {{"z", "Z only · plate flat on the stock"}, {"xyz", "X, Y and Z · corner plate"}}));
    axes_->setAccessibleName("Probe");
    form->addRow("Plate thickness", thickness_ = named(number_field("setupProbeThickness", .1, 50, 15, 2, .01, "mm"), "Plate thickness"));
    form->addRow("Probe feed", feed_ = named(number_field("setupProbeFeed", 10, 500, 150, 0, 10, "mm/min"), "Probe feed"));
    column->addWidget(corner_ = new QWidget);
    auto *more = new QFormLayout(corner_);
    more->setContentsMargins(0, 0, 0, 0);
    more->setRowWrapPolicy(QFormLayout::WrapLongRows);
    more->addRow("Plate wall, face to stock edge", wall_ = named(number_field("setupProbeWall", 0, 50, 10, 2, .01, "mm"), "Plate wall, face to stock edge"));
    more->addRow("Cutter diameter", tool_ = named(number_field("setupProbeTool", .1, 100, 3.175, 3, .001, "mm"), "Cutter diameter"));
    more->addRow("Cutter is within this of the plate's faces", inset_ = named(number_field("setupProbeInset", 5, 40, 15, 0, 1, "mm"), "Cutter is within this of the plate's faces"));
    corner_->hide();
    column->addWidget(confirmed_ = new QCheckBox("Plate in place, lead tested,\nspindle stopped"));
    confirmed_->setObjectName("setupProbeConfirmed");
    column->addWidget(run_ = push("setupProbeRun", "Probe and set work zero", &editor, [this] { probe(); }));
    column->addWidget(state_ = hint(QString()));
    state_->setObjectName("setupProbeState");
    connect(axes_, &QComboBox::currentIndexChanged, this, [this] {
        corner_->setVisible(axes_->currentData() == "xyz");
        confirmed_->setChecked(false);  // the cutter has to stand elsewhere on the plate
    });
    connect(&editor, &Editor::changed, this, [this, last = 0.0]() mutable {  // the job's cutter, until it is typed here
        const double tool = editor_.document().number("tool_diameter");
        if (tool != last && tool > 0) tool_->setValue(last = tool);
    });
    connect(&editor, &Editor::status_changed, this, [this] { run_->setEnabled(ready_to_move(editor_)); });
}

void TouchPlate::probe() {
    if (!confirmed_->isChecked()) return editor_.say("Confirm the plate setup first", true);
    const bool corner = axes_->currentData() == "xyz";
    Json request{{"confirmed", true}, {"axes", corner ? "xyz" : "z"}, {"thickness", machine::plain(thickness_->value())}, {"feed", machine::plain(feed_->value())}};
    if (corner) {
        request["wall"] = machine::plain(wall_->value());
        request["tool_diameter"] = machine::plain(tool_->value());
        request["inset"] = machine::plain(inset_->value());
    }
    editor_.command("/api/setup/probe", std::move(request), [this, corner](const Json &) {
        confirmed_->setChecked(false);
        state_->setText("Probing; keep clear of the machine");
        when_idle(editor_, this, [this, corner](const Json &status) {
            const std::string why = cut_short(status);
            state_->setText(!why.empty() ? "Probing stopped: " + text(why) + ". Work zero was not set completely; check the plate and probe again."
                            : corner     ? QString("Work zero is the front-left corner of the stock, at its surface. Remove the plate and clip before cutting.")
                                         : QString("Work Z zero is the stock surface under the plate. Remove the plate and clip before cutting."));
            editor_.say(state_->text(), !why.empty());
        });
    });
}

// ---- the controller's settings

ControllerSettings::ControllerSettings(Editor &editor) : QObject(&editor), editor_(editor), settings_(new QWidget), calibration_(new QWidget) {
    auto *column = new QVBoxLayout(settings_);
    column->addWidget(hint("The settings the controller reported. Changing one writes it to the controller at once and reads the settings back. A Grbl-family controller keeps the "
                           "change; Marlin keeps it until it is switched off, unless you then store its settings. Export them first: a wrong value can make the machine move "
                           "wrongly."));
    auto *buttons = new QHBoxLayout;
    column->addLayout(buttons);
    buttons->addWidget(push("setupSettingsRefresh", "Show settings", &editor, [this] {
        forget_typed();
        refresh();
    }));
    buttons->addWidget(push("setupSettingsExport", "Export settings…", &editor, [this] {
        const QString file = QFileDialog::getSaveFileName(settings_, "Export settings", "controller-settings.json", "JSON (*.json)");
        if (!file.isEmpty()) export_settings(file);
    }));
    column->addWidget(store_ = push("setupSettingsStore", "Store in the controller · M500", &editor, [this] { store(); }));
    store_->hide();
    column->addWidget(empty_ = hint("Connect the controller, then choose Show settings."));
    list_ = new QWidget;
    rows_ = new QGridLayout(list_);
    rows_->setContentsMargins(0, 0, 0, 0);
    auto *scroll = new QScrollArea;
    scroll->setObjectName("setupSettingsList");
    scroll->setWidget(list_);
    scroll->setWidgetResizable(true);
    scroll->setMinimumHeight(260);
    scroll->hide();
    column->addWidget(scroll);

    auto *second = new QVBoxLayout(calibration_);
    second->addWidget(hint("Mark the axis, move it a known distance with the jog buttons or a macro, and measure how far it went. The steps per millimetre are corrected by "
                           "commanded ÷ measured. A longer move gives a better correction."));
    auto *form = new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    second->addLayout(form);
    form->addRow("Axis", axis_ = choice_field("setupCalAxis", {{"X", "X"}, {"Y", "Y"}, {"Z", "Z"}}));
    axis_->setAccessibleName("Axis");
    form->addRow("Current steps per mm", steps_ = named(number_field("setupCalSteps", 0, 100000, 0, 3, 1), "Current steps per mm"));
    form->addRow("Commanded distance", commanded_ = named(number_field("setupCalCommanded", 1, 5000, 100, 2, 1, "mm"), "Commanded distance"));
    form->addRow("Measured distance", measured_ = named(number_field("setupCalMeasured", .01, 5000, 100, 3, .01, "mm"), "Measured distance"));
    second->addWidget(result_ = hint(QString()));
    result_->setObjectName("setupCalResult");
    second->addWidget(write_steps_ = push("setupCalWrite", "Write the corrected steps per mm", &editor, [this] { write_steps(); }));
    for (QDoubleSpinBox *box : {steps_, commanded_, measured_}) connect(box, &QDoubleSpinBox::valueChanged, this, [this] { calibration_changed(); });
    connect(axis_, &QComboBox::currentIndexChanged, this, [this] { sync_calibration(); });
    calibration_changed();

    connect(&editor, &Editor::status_changed, this, [this] {
        const Json &status = editor_.status();
        const bool ready = bool_of(status, "connected") && bool_of(status, "ready"), may = ready_to_move(editor_);
        for (QPushButton *button : list_->findChildren<QPushButton *>()) button->setEnabled(may);
        store_->setEnabled(may);
        write_steps_->setEnabled(may);
        if (ready != was_ready_) {  // another controller, or none: what was shown is not its
            was_ready_ = ready;
            forget_typed();
            refresh([this] { sync_calibration(); });
        }
    });
}

// What the controller holds: a GRBL-family setting by its number ("100"), one of Marlin's by code and axis ("M92 X").
Json ControllerSettings::present(const std::string &key) const {
    const Json *found = nullptr;
    if (marlin()) {
        const Json *report = entry(setup_, "report"), *settings = report ? entry(*report, "settings") : nullptr;
        const Json *code = settings && key.size() > 2 ? entry(*settings, key.substr(0, key.size() - 2).c_str()) : nullptr;
        found = code ? entry(*code, key.substr(key.size() - 1).c_str()) : nullptr;
    } else if (const Json *settings = entry(status_, "settings")) {
        found = entry(*settings, key.c_str());
    }
    return found && found->is_number() ? *found : Json();
}

void ControllerSettings::refresh(const std::function<void()> &done) {
    editor_.workstation().ask("GET", "/api/setup", Json(), [this, done](const Json &setup) {
        editor_.workstation().ask("GET", "/api/status", Json(), [this, done, setup](const Json &status) {
            setup_ = setup;
            status_ = status;
            show_settings();
            if (done) done();
        });
    });
}

void ControllerSettings::forget_typed(const std::string &key) {
    for (auto *field : settings_->findChildren<QLineEdit *>())
        if (key.empty() || field->property("setting").toString() == text(key)) field->setProperty("shown", field->text());
}

void ControllerSettings::show_settings() {
    // What is being typed stays when the settings are read again: Write would send the controller's old value back to it.
    struct Typed {
        QString value;
        int cursor;
        bool focus;
    };
    std::map<QString, Typed> typed;
    for (auto *field : settings_->findChildren<QLineEdit *>()) {
        const bool changed = field->property("shown").isValid() && field->text() != field->property("shown").toString();
        if (changed || field->hasFocus()) typed[field->property("setting").toString()] = {changed ? field->text() : QString(), field->cursorPosition(), field->hasFocus()};
    }
    while (QLayoutItem *item = rows_->takeAt(0)) {
        if (QWidget *widget = item->widget()) widget->hide(), widget->setObjectName(QString()), widget->deleteLater();
        delete item;
    }
    std::vector<std::pair<std::string, QString>> rows;  // the key, and what it is
    if (marlin()) {
        const std::pair<const char *, const char *> codes[] = {{"M92", "Steps per mm"}, {"M203", "Maximum feed · mm/s"}, {"M201", "Maximum acceleration · mm/s²"}};
        for (const auto &code : codes)
            for (const char *axis : {"X", "Y", "Z"}) {
                const std::string key = std::string(code.first) + " " + axis;
                if (!present(key).is_null()) rows.emplace_back(key, text(key) + " · " + code.second);
            }
    } else if (const Json *settings = entry(status_, "settings")) {
        std::map<int, bool> numbers;
        for (const auto &item : settings->items()) {
            const std::string key(item.key());
            if (key.size() <= 3 && key.find_first_not_of("0123456789") == std::string::npos && item.value().is_number()) numbers[std::stoi(key)] = true;
        }
        for (const auto &each : numbers) {
            const std::string name = machine::setting_name(each.first);
            rows.emplace_back(std::to_string(each.first), "$" + QString::number(each.first) + (name.empty() ? QString() : " · " + text(name)));
        }
    }
    store_->setVisible(marlin());
    const bool connected = bool_of(status_, "connected");
    empty_->setText(marlin() && connected ? "The firmware did not report its settings (M503) when it connected."
                                          : "No numbered settings were reported. Connect the controller first.");
    empty_->setVisible(rows.empty());
    settings_->findChild<QScrollArea *>("setupSettingsList")->setVisible(!rows.empty());
    for (int old = 0; old < rows_->rowCount(); ++old) rows_->setRowStretch(old, 0);
    int at = 0;
    for (const auto &row : rows) {
        const std::string key = row.first;
        const QString name = text(key).replace(' ', '_');
        auto *label = new QLabel(row.second);
        label->setWordWrap(true);
        auto *value = new QLineEdit(text(machine::words(present(key).get<double>())));
        value->setObjectName("setting_" + name);
        value->setAccessibleName("Setting " + text(key));
        value->setProperty("setting", text(key));
        value->setProperty("shown", value->text());
        auto *button = push(("write_" + name).toUtf8().constData(), "Write", this, [this, key, value] { write(key, value->text()); });
        button->setAccessibleName("Write setting " + text(key));
        button->setEnabled(ready_to_move(editor_));
        rows_->addWidget(label, at, 0, 1, 2);
        rows_->addWidget(value, at + 1, 0);
        rows_->addWidget(button, at + 1, 1);
        const auto kept = typed.find(text(key));
        if (kept != typed.end()) {
            if (!kept->second.value.isNull()) value->setText(kept->second.value);
            value->setCursorPosition(kept->second.cursor);
            if (kept->second.focus) value->setFocus();
        }
        at += 2;
    }
    rows_->setRowStretch(at, 1);
}

void ControllerSettings::write(const std::string &key, const QString &value, const std::function<void()> &done) {
    bool sound = false;
    const double next = typed_number(value, &sound);
    if (!sound) return editor_.say("Enter a number for the setting", true);
    const bool other = marlin();
    const std::string code = key.substr(0, key.find(' ')), axis = other ? key.substr(key.size() - 1) : std::string();
    const std::string line = other ? key + machine::words(next) : "$" + key + "=" + machine::words(next);
    if (!editor_.ask_yes("Write " + text(line) + " to the controller? Its present value is " + text(present(key).dump()) + ".")) return;
    Json request{{"confirmed", true}, {"value", machine::plain(next)}};
    if (other) request["code"] = code, request["axis"] = axis;
    else request["key"] = key;
    editor_.command("/api/setup/setting", std::move(request), [this, key, other, done](const Json &) {
        when_idle(editor_, this, [this, key, other, done](const Json &status) {
            const std::string why = cut_short(status);
            if (!why.empty()) return editor_.say("The controller refused the setting: " + text(why), true);
            forget_typed(key);
            refresh([this, key, other, done] {
                sync_calibration();
                const QString now = text(present(key).dump());
                editor_.say(other ? text(key) + " is now " + now + ". It lasts until the controller is switched off unless you store the settings."
                                  : "$" + text(key) + " is now " + now);
                if (done) done();
            });
        });
    });
}

void ControllerSettings::store() {
    if (!editor_.ask_yes("Store the present settings in the controller (M500)? They then survive a power cycle.")) return;
    editor_.command("/api/setup/setting", Json{{"confirmed", true}, {"store", true}}, [this](const Json &) {
        when_idle(editor_, this, [this](const Json &status) {
            const std::string why = cut_short(status);
            if (!why.empty()) return editor_.say("The controller did not store its settings: " + text(why), true);
            editor_.say("Settings stored in the controller");
        });
    });
}

void ControllerSettings::export_settings(const QString &file) {
    refresh([this, file] {
        try {
            const Json *report = entry(setup_, "report");
            const Json *settings = marlin() ? (report ? entry(*report, "settings") : nullptr) : entry(status_, "settings");
            if (!settings || settings->empty()) throw ValueError("There are no settings to export; connect the controller first");
            const Json *identification = entry(status_, "identification");
            write_file(file, Json{{"format", "kerfkite-controller-settings/1"},
                                  {"protocol", setup_.contains("protocol") ? setup_.at("protocol") : Json()},
                                  {"identification", identification ? *identification : Json::array()},
                                  {"settings", *settings}}
                                 .dump());
            editor_.say("Settings exported.");
        } catch (const std::exception &e) {
            editor_.say(e.what(), true);
        }
    });
}

// ---- calibrating an axis

std::string ControllerSettings::steps_key() const {
    const std::string axis = text(axis_->currentData().toString());
    return marlin() ? "M92 " + axis : axis == "X" ? "100" : axis == "Y" ? "101" : "102";
}

void ControllerSettings::sync_calibration() {
    const Json steps = present(steps_key());
    if (!steps.is_null()) steps_->setValue(steps.get<double>());
    calibration_changed();
}

void ControllerSettings::calibration_changed() {
    try {
        const machine::Calibration made = machine::calibrate(steps_->value(), commanded_->value(), measured_->value());
        result_->setText("Corrected: " + text(machine::words(made.steps)) + " steps per mm (" + (made.change >= 0 ? "+" : "") + text(machine::words(made.change)) + "%)");
    } catch (const std::exception &e) {
        result_->setText(e.what());
    }
}

void ControllerSettings::write_steps() {
    try {
        const machine::Calibration made = machine::calibrate(steps_->value(), commanded_->value(), measured_->value());
        const QString axis = axis_->currentText(), steps = text(machine::words(made.steps));
        write(steps_key(), steps, [this, axis, steps] {
            measured_->setValue(commanded_->value());
            editor_.say(axis + " now has " + steps + " steps per mm. Repeat the move to confirm it, and set work zero again before a job.");
        });
    } catch (const std::exception &e) {
        editor_.say(e.what(), true);
    }
}

// ---- surfacing the spoilboard

Spoilboard::Spoilboard(Editor &editor) : editor_(editor) {
    auto *column = new QVBoxLayout(this);
    column->addWidget(hint("Adds a surfacing job to the design: passes back and forth over the area, then once round its edge. It uses router mode and the CAM feed, spindle speed "
                           "and depth. Set work zero at the front-left corner of the area and Z zero on its highest point, and preview before running."));
    auto *form = new QFormLayout;
    column->addLayout(form);
    form->addRow("Width", width_ = named(number_field("setupSurfaceWidth", 1, 2000, 1, 2, 1, "mm"), "Surfacing width"));
    form->addRow("Height", height_ = named(number_field("setupSurfaceHeight", 1, 2000, 1, 2, 1, "mm"), "Surfacing height"));
    form->addRow("Cutter diameter", tool_ = named(number_field("setupSurfaceTool", 1, 150, 25.4, 3, .1, "mm"), "Surfacing cutter diameter"));
    form->addRow("Stepover", over_ = named(number_field("setupSurfaceStep", .1, 150, 15, 2, .1, "mm"), "Surfacing stepover"));
    form->addRow("Depth to remove", depth_ = named(number_field("setupSurfaceDepth", .05, 5, .5, 2, .05, "mm"), "Depth to remove"));
    column->addWidget(push("setupSurfaceAdd", "Add surfacing job to the design", &editor, [this] { add(); }));
    connect(&editor, &Editor::changed, this, [this] {  // the work area, whenever that changes
        const double area[2] = {editor_.document().number("width"), editor_.document().number("height")};
        if (area[0] == area_[0] && area[1] == area_[1]) return;
        width_->setValue(area_[0] = area[0]);
        height_->setValue(area_[1] = area[1]);
    });
}

void Spoilboard::add() {
    size_t index = 0;
    QString words;
    const bool done = editor_.act([&] {
        const double width = width_->value(), height = height_->value(), tool = tool_->value(), depth = depth_->value();
        const Document &document = editor_.document();
        if (width > document.number("width") || height > document.number("height")) throw ValueError("The area is larger than the work area");
        const machine::Surfacing made = machine::surfacing(width, height, tool, over_->value());
        Json settings = Json::object();
        // The web editor's fields (app.js), for this object alone.
        for (const char *name : {"stock_thickness", "operation", "tool_diameter", "stepover", "kerf", "interval", "hatch_angle", "crosshatch", "v_angle", "v_resolution", "knife_offset",
                                 "knife_lead", "dwell_units", "protocol", "width", "height", "mode", "feed", "power", "depth", "step", "safe", "plunge", "passes", "lead_in", "lead_out",
                                 "start_power", "end_power", "ramp_in", "ramp_out", "lead_shape", "laser_pattern", "laser_dash", "laser_gap", "laser_bridge_count", "drill_peck",
                                 "drill_point_angle", "router_entry", "entry_angle", "entry_radius", "pen_lift", "pen_dwell", "pen_up_power", "pen_nib", "pen_nib_angle", "pen_tip"})
            if (document.settings().contains(name)) settings[name] = document.setting(name);
        settings["mode"] = "router";
        settings["operation"] = "line";
        settings["tool_diameter"] = machine::plain(tool);
        settings["depth"] = settings["step"] = machine::plain(depth);
        Json object = Json::object();
        object["name"] = "Spoilboard surfacing";
        object["paths"] = Json::array({Json(made.path)});
        object["operationSettings"] = settings;
        index = editor_.document().add_object(std::move(object));
        words = text("Surfacing job added: " + std::to_string(made.passes) + " passes " + machine::words(made.pitch) + " mm apart, " + machine::words(depth) +
                     " mm deep. It uses the CAM feed and spindle speed; preview it before running.");
    });
    if (!done) return;
    editor_.select({index});
    editor_.say(words);
}

// ---- macros

namespace {
const QString kMacroStore = "sender-macros";
const QString kMacroFiles = "KerfKite macros (*.json)";
}  // namespace

Macros::Macros(Editor &editor) : editor_(editor), library_(machine::starter_macros()) {
    auto *column = new QVBoxLayout(this);
    column->addWidget(hint("Short G-code programs of your own, sent to the idle controller when you choose Run. Plain G-code words only; a note may follow a semicolon. Macros stay on "
                           "this computer: export them to keep them."));
    auto *form = new QFormLayout;
    column->addLayout(form);
    form->addRow("Macro", list_ = choice_field("setupMacroList", {}));
    list_->setAccessibleName("Macro");
    form->addRow("Name", name_ = new QLineEdit);
    name_->setObjectName("setupMacroName");
    name_->setAccessibleName("Macro name");
    name_->setMaxLength(60);
    column->addWidget(text_ = new QPlainTextEdit);
    text_->setObjectName("setupMacroText");
    text_->setAccessibleName("Macro G-code");
    text_->setMinimumHeight(110);
    auto *grid = new QGridLayout;
    column->addLayout(grid);
    grid->addWidget(run_ = push("setupMacroRun", "Run macro", &editor, [this] { run(); }), 0, 0);
    grid->addWidget(push("setupMacroSave", "Save macro", &editor, [this] { save(); }), 0, 1);
    grid->addWidget(push("setupMacroDelete", "Delete macro", &editor,
                         [this] {
                             const std::string name = text(list_->currentText());
                             if (name.empty() || !editor_.ask_yes("Delete the macro " + list_->currentText() + "?")) return;
                             Json next = stored();
                             const Json all = next.at("macros");
                             next["macros"] = Json::array();
                             for (const Json &each : all)
                                 if (string_of(each, "name") != name) next["macros"].push_back(each);
                             store(std::move(next));
                             show_macros();
                         }),
                    1, 0);
    grid->addWidget(push("setupMacroExport", "Export macros…", &editor, [this] {
        const QString file = QFileDialog::getSaveFileName(this, "Export macros", "kerfkite-macros.json", kMacroFiles);
        if (!file.isEmpty()) export_macros(file);
    }), 2, 0);
    grid->addWidget(push("setupMacroImport", "Import macros…", &editor, [this] {
        const QString file = QFileDialog::getOpenFileName(this, "Import macros", QString(), kMacroFiles);
        if (!file.isEmpty()) import_macros(file);
    }), 2, 1);
    try {
        const Json saved = editor_.store().read(kMacroStore);
        if (!saved.is_null()) library_ = machine::macro_library(saved);
    } catch (const std::exception &) {  // the starters stay
    }
    show_macros();
    connect(list_, &QComboBox::activated, this, [this] { show_macros(list_->currentText()); });
    connect(&editor, &Editor::status_changed, this, [this] { run_->setEnabled(ready_to_move(editor_)); });
}

void Macros::show_macros(const QString &name) {
    list_->clear();
    for (const Json &each : library_.at("macros")) list_->addItem(text(string_of(each, "name")));
    if (!name.isEmpty()) list_->setCurrentIndex(std::max(0, list_->findText(name, Qt::MatchExactly | Qt::MatchCaseSensitive)));
    const int at = list_->currentIndex();
    const Json current = at < 0 ? Json() : library_.at("macros").at(static_cast<size_t>(at));
    name_->setText(text(string_of(current, "name")));
    text_->setPlainText(text(string_of(current, "text")));
}

// What is kept now: another window of the program may have added to it since this one read it.
Json Macros::stored() const {
    try {
        const Json saved = editor_.store().read(kMacroStore);
        if (!saved.is_null()) return machine::macro_library(saved);
    } catch (const std::exception &) {
    }
    return library_;
}

void Macros::store(Json library) {
    library_ = std::move(library);
    try {
        editor_.store().write(kMacroStore, library_);
    } catch (const std::exception &) {
        editor_.say("The macros could not be saved on this computer; export them to keep them.", true);
    }
}

void Macros::save() {
    try {
        const Json made = machine::macro(Json{{"name", text(name_->text())}, {"text", text(text_->toPlainText())}});
        const QString name = text(string_of(made, "name"));
        Json next = stored();
        Json *same = nullptr;
        for (Json &each : next["macros"])
            if (text(string_of(each, "name")).toLower() == name.toLower()) same = &each;
        if (same) *same = made;
        else if (next["macros"].size() >= 100) throw ValueError("A macro library holds at most 100 macros");
        else next["macros"].push_back(made);
        editor_.say("Macro " + name + " saved");
        store(std::move(next));
        show_macros(name);
    } catch (const std::exception &e) {
        editor_.say(e.what(), true);
    }
}

void Macros::run() {
    std::vector<std::string> lines;
    try {
        lines = machine::macro_lines(text(text_->toPlainText()));
    } catch (const std::exception &e) {
        return editor_.say(e.what(), true);
    }
    const QString count = QString::number(lines.size()) + (lines.size() > 1 ? " lines" : " line");
    QString shown;
    for (size_t i = 0; i < std::min<size_t>(lines.size(), 12); ++i) shown += "\n" + text(lines[i]);
    if (!editor_.ask_yes("Run " + count + " on the connected controller?\n" + shown + (lines.size() > 12 ? "\n…" : ""))) return;
    editor_.command("/api/setup/macro", Json{{"confirmed", true}, {"lines", Json(lines)}}, [this, count](const Json &) {
        when_idle(editor_, this, [this, count](const Json &status) {
            const std::string why = cut_short(status);
            if (!why.empty()) return editor_.say("The macro stopped: " + text(why), true);
            editor_.say("Macro finished: " + count + " sent");
        });
    });
}

void Macros::export_macros(const QString &file) {
    try {
        write_file(file, library_.dump());
        editor_.say("Macros exported.");
    } catch (const std::exception &e) {
        editor_.say(e.what(), true);
    }
}

void Macros::import_macros(const QString &file) {
    try {
        const Json read = Json::parse(read_file(file, 500000), nullptr, false);
        store(machine::macro_library(read));
        show_macros();
        editor_.say(QString::number(library_.at("macros").size()) + " macros imported");
    } catch (const std::exception &e) {
        editor_.say(e.what(), true);
    }
}

}  // namespace desktop
}  // namespace kerfkite
