// The Operation section: every CAM field, as far as it matters to the head and the operation.
#include <map>

#include "../core/settings.hpp"
#include "panels.hpp"
#include "protocols.hpp"

namespace kerfkite {
namespace desktop {
namespace machining {

namespace {

// The limits are the core's, so that what can be typed can be machined.
const struct NumberRow {
    const char *name, *label;
    double low, high, step;
    bool whole;
} kNumbers[] = {
    {"tool_diameter", "Cutter diameter \xc2\xb7 mm", .01, 100, .1, false},
    {"stepover", "Stepover \xc2\xb7 mm", .01, 100, .1, false},
    {"kerf", "Laser kerf \xc2\xb7 mm", 0, 5, .01, false},
    {"interval", "Hatch interval \xc2\xb7 mm", .02, 20, .01, false},
    {"hatch_angle", "Hatch angle \xc2\xb7 \xc2\xb0", -360, 360, 5, false},
    {"v_angle", "V-bit angle \xc2\xb7 \xc2\xb0", 10, 170, 5, false},
    {"v_resolution", "V detail sampling \xc2\xb7 mm", .1, 5, .1, false},
    {"knife_offset", "Knife blade offset \xc2\xb7 mm", .01, 5, .01, false},
    {"knife_lead", "Knife alignment lead \xc2\xb7 mm", .01, 20, .1, false},
    {"feed", "Feed \xc2\xb7 mm/min", 1, 10000, 50, false},
    {"power", "Spindle RPM", 1, 100000, 100, false},
    {"depth", "Depth \xc2\xb7 mm", .01, 50, .1, false},
    {"step", "Step down \xc2\xb7 mm", .01, 10, .1, false},
    {"safe", "Clearance Z \xc2\xb7 mm", .1, 100, .1, false},
    {"plunge", "Plunge \xc2\xb7 mm/min", 1, 1000, 10, false},
    {"drill_peck", "Peck depth \xc2\xb7 mm (0 for one plunge)", 0, 50, .1, false},
    {"drill_point_angle", "Drill point angle \xc2\xb7 \xc2\xb0", 60, 170, 1, false},
    {"entry_angle", "Maximum entry angle \xc2\xb7 \xc2\xb0", .25, 15, .25, false},
    {"entry_radius", "Helix centreline radius \xc2\xb7 mm", .05, 50, .1, false},
    {"passes", "Laser passes", 1, 100, 1, true},
    {"laser_dash", "Cut length \xc2\xb7 mm", .01, 1000, .1, false},
    {"laser_gap", "Beam-off gap \xc2\xb7 mm", .01, 100, .1, false},
    {"laser_bridge_count", "Bridges per closed contour", 1, 1000, 1, true},
    {"lead_in", "Lead-in \xc2\xb7 mm", 0, 100, .1, false},
    {"lead_out", "Lead-out \xc2\xb7 mm", 0, 100, .1, false},
    {"start_power", "Start \xc2\xb7 % of S", 0, 100, 5, false},
    {"end_power", "End \xc2\xb7 % of S", 0, 100, 5, false},
    {"ramp_in", "Ramp up \xc2\xb7 mm", 0, 1000, .1, false},
    {"ramp_out", "Ramp down \xc2\xb7 mm", 0, 1000, .1, false},
    {"pen_dwell", "Pause for the holder \xc2\xb7 s", 0, 5, .05, false},
    {"pen_up_power", "Pen-up S value \xc2\xb7 0 switches the output off", 0, 100000, 1, false},
    {"pen_nib", "Nib width \xc2\xb7 mm", 0, 20, .1, false},
    {"pen_nib_angle", "Nib angle \xc2\xb7 \xc2\xb0", -360, 360, 5, false},
    {"pen_tip", "Pen line width \xc2\xb7 mm", .1, 5, .05, false},
    {"stock_thickness", "Stock thickness \xc2\xb7 mm", .01, 200, 1, false},
    {"width", "Work area width \xc2\xb7 mm", 1, 2000, 10, false},
    {"height", "Work area height \xc2\xb7 mm", 1, 2000, 10, false},
};
const struct ChoiceRow {
    const char *name, *label;
    std::vector<std::pair<QString, QString>> values;
} kChoices[] = {
    {"dwell_units", "Configured dwell units", {{"", "Select to match controller"}, {"seconds", "Seconds"}, {"milliseconds", "Milliseconds"}}},
    {"mode", "Tool mode", {{"router", "CNC router"}, {"laser", "Laser"}, {"knife", "Vinyl drag knife"}, {"pen", "Pen \xc2\xb7 drawing"}}},
    {"operation",
     "Operation",
     {{"line", "Line / depth contour"},
      {"outside", "Outside profile \xc2\xb7 compensate"},
      {"inside", "Inside profile \xc2\xb7 compensate"},
      {"pocket", "Pocket clearing"},
      {"fill", "Hatch fill \xc2\xb7 laser or pen"},
      {"vcarve", "V-carve lettering"},
      {"drill", "Drill circular holes"}}},
    {"crosshatch", "Crosshatch", {{"0", "Off"}, {"1", "On"}}},
    {"router_entry", "Entry strategy", {{"plunge", "Vertical plunge"}, {"ramp", "Ramp along closed contour"}, {"helix", "Helix inside pocket"}}},
    {"laser_pattern", "Cut pattern", {{"continuous", "Continuous cut"}, {"perforate", "Perforation"}, {"bridges", "Holding bridges"}}},
    {"lead_shape",
     "Lead shape",
     {{"straight", "Straight tangent"}, {"arc-left", "Quarter arc \xc2\xb7 left of travel"}, {"arc-right", "Quarter arc \xc2\xb7 right of travel"}}},
    {"pen_lift",
     "Pen is lifted by",
     {{"z", "The Z axis \xc2\xb7 pen in the router's holder"}, {"servo", "A servo or solenoid on the spindle or laser output"}}},
};

class SettingsPanel : public QWidget {
public:
    SettingsPanel(Editor &editor, const std::function<void()> &open_guide) : editor_(editor), column_(new QVBoxLayout(this)) {
        column_->setSpacing(5);
        column_->addWidget(push("openMaterialsGuide", "Materials guide", &editor, open_guide));
        std::vector<std::pair<QString, QString>> controllers;
        for (const server::Protocol &each : server::protocols())
            controllers.emplace_back(text(each.id), text(each.name) + QString(each.live_transport ? " \xc2\xb7 serial" : " \xc2\xb7 file export"));
        choice("protocol", "Controller / G-code dialect", controllers);
        note("protocolHint", "");
        choice("dwell_units");
        note("exportHint", "File export only: load the program in the controller's own software. Studio cannot connect to it, jog it or start it.");
        choice("mode");
        choice("operation");
        note("modeHint", "");
        rows({"tool_diameter", "stepover", "kerf", "interval", "hatch_angle", "crosshatch", "v_angle", "v_resolution", "knife_offset", "knife_lead"});
        rows({"feed", "power", "depth", "step", "safe", "plunge", "drill_peck", "drill_point_angle"});
        title("router_entry", "Router entry");
        rows({"router_entry", "entry_angle", "entry_radius"});
        note("entryHint", "");
        title("pen_lift", "Pen");
        note("penHint",
             "A spring-loaded pen in place of the cutter or the laser. Choose how it is lifted, then draw Line or Hatch fill operations. For lettering that a "
             "pen writes in "
             "single strokes, choose the font Workshop Mono \xc2\xb7 single line in the Text tool; an outline font is drawn hollow, or filled with the hatch.");
        choice("pen_lift");
        number("passes");
        rows({"pen_dwell", "pen_up_power"});
        title("pen_nib", "Broad nib");
        note("nibHint",
             "Draws every stroke several times side by side along a slanted edge, so that a fine pen writes thick and thin as a calligraphy nib does. Leave "
             "the width at 0 "
             "for a plain line.");
        rows({"pen_nib", "pen_nib_angle", "pen_tip"});
        QPushButton *typical = push("penDefaults", "Use typical pen settings", &editor, [this] {
            if (editor_.act([&] { editor_.document().edit([](Document::Parts &parts) { take_pen_defaults(parts.settings); }); }))
                editor_.say("Pen settings applied: pressed 1 mm below Z zero, lifted 3 mm, 2000 mm/min. Set Z zero where the pen just touches the paper.");
        });
        column_->addWidget(typical);
        also_["pen_lift"].push_back(typical);
        title("laser_pattern", "Vector cut pattern");
        rows({"laser_pattern", "laser_dash", "laser_gap", "laser_bridge_count"});
        note("laserPatternHint", "");
        title("lead_shape", "Lead-in / lead-out");
        rows({"lead_shape", "lead_in", "lead_out"});
        title("start_power", "Start / end power ramps");
        rows({"start_power", "end_power", "ramp_in", "ramp_out"});
        note("laserHint",
             "Lead distances are measured along each cutting lead. Inspect the lead side before export. Ramps apply along each path including leads. A zero "
             "ramp length "
             "uses normal power immediately. Preview shows commanded power; M4 also varies output with speed.");
        title("width", "Stock and work area");
        rows({"stock_thickness", "width", "height"});
        also_["pen_lift"].push_back(notes_["penHint"]);
        also_["pen_nib"].push_back(notes_["nibHint"]);
        also_["lead_shape"].push_back(notes_["laserHint"]);
        QObject::connect(&editor, &Editor::changed, this, [this] { show(); });
        // A connected controller keeps the kind it was connected as.
        QObject::connect(&editor, &Editor::status_changed, this, [this] { choices_["protocol"]->setEnabled(!bool_of(editor_.status(), "connected")); });
    }

private:
    struct Row {
        QLabel *label;
        QWidget *field, *row;
    };
    void add(const std::string &name, const QString &label, QWidget *field) {
        QLabel *words = row_label(label);
        rows_[name] = {words, field, labelled(words, field)};
        column_->addWidget(rows_[name].row);
    }
    void choice(const std::string &name) {
        for (const ChoiceRow &row : kChoices)
            if (name == row.name) return choice(row.name, QString(row.label), row.values);
    }
    void choice(const char *name, const QString &label, const std::vector<std::pair<QString, QString>> &values) {
        QComboBox *box = narrow_choice(name, label, values);
        choices_[name] = box;
        add(name, label, box);
        QObject::connect(box, &QComboBox::activated, &editor_, [this, box, name = std::string(name)] {
            const std::string value = text(box->currentData().toString());
            editor_.act([&] { editor_.document().set(name, name == "crosshatch" ? Json(value == "1" ? 1 : 0) : Json(value)); });
        });
    }
    void number(const std::string &name) {
        for (const NumberRow &row : kNumbers) {
            if (name != row.name) continue;
            auto *box = new Number(row.name, QString(row.label), row.low, row.high, row.low, row.step, row.whole);
            numbers_[name] = box;
            add(name, QString(row.label), box);
            QObject::connect(box, &QDoubleSpinBox::valueChanged, &editor_, [this, name](double value) {
                if (!showing_) editor_.act([&] { editor_.document().set(name, as_json(value)); });
            });
        }
    }
    void rows(std::initializer_list<const char *> names) {
        for (const char *name : names) {
            number(name);
            choice(name);
        }
    }
    void note(const char *name, const char *words) {
        QLabel *made = small_print(QString(words));
        made->setObjectName(name);
        notes_[name] = made;
        column_->addWidget(made);
    }
    void title(const char *with, const char *words) {
        QLabel *made = heading(words);
        column_->addWidget(made);
        also_[with].push_back(made);
    }
    void tell(const char *name, const std::string &words) {
        set_words(notes_[name], text(words));
        notes_[name]->setVisible(!words.empty());
    }
    void show() {
        const Json &settings = editor_.document().settings();
        showing_ = true;
        for (auto &each : numbers_) each.second->show_value(number_of(settings, each.first.c_str()));
        for (auto &each : choices_) {
            const QString value =
                each.first == "crosshatch" ? QString::number(number_of(settings, "crosshatch") != 0) : text(string_of(settings, each.first.c_str()));
            each.second->setCurrentIndex(each.second->findData(value));
        }
        showing_ = false;
        const Panel panel = panel_of(settings);
        for (auto &row : rows_) {
            const bool on = panel.fields.count(row.first) > 0;
            row.second.row->setVisible(on);
            for (QWidget *each : also_[row.first]) each->setVisible(on);
        }
        for (const auto &[name, words] : {std::pair{"power", &panel.power}, {"depth", &panel.depth}, {"safe", &panel.safe}, {"passes", &panel.passes}}) {
            set_words(rows_[name].label, text(*words));
            rows_[name].field->setAccessibleName(text(*words));
        }
        const std::string id = string_of(settings, "protocol");
        const server::Protocol *protocol = nullptr;
        for (const server::Protocol &each : server::protocols())
            if (each.id == id) protocol = &each;
        tell("protocolHint", protocol ? protocol->notes : "Choose a controller.");
        notes_["exportHint"]->setVisible(protocol && !protocol->live_transport);
        tell("modeHint", panel.mode_hint);
        tell("entryHint", panel.fields.count("router_entry") ? panel.entry_hint : "");
        tell("laserPatternHint", panel.fields.count("laser_pattern") ? panel.pattern_hint : "");
    }

    Editor &editor_;
    QVBoxLayout *column_;
    std::map<std::string, Row> rows_;
    std::map<std::string, Number *> numbers_;
    std::map<std::string, QComboBox *> choices_;
    std::map<std::string, QLabel *> notes_;
    std::map<std::string, std::vector<QWidget *>> also_;  // shown with a field
    bool showing_ = false;
};

}  // namespace

QWidget *settings_panel(Editor &editor, const std::function<void()> &open_guide) { return new SettingsPanel(editor, open_guide); }

}  // namespace machining
}  // namespace desktop
}  // namespace kerfkite
