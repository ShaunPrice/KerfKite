// What an object is given of its own: a drilling pattern, its operation, saved presets.
#include <algorithm>

#include "../core/settings.hpp"
#include "kerfkite/errors.hpp"
#include "panels.hpp"

namespace kerfkite {
namespace desktop {
namespace machining {

QWidget *drilling_panel(Editor &editor) {
    auto *panel = new QWidget;
    QFormLayout *form = narrow_form(panel);
    form->addRow(
        small_print("Each peck returns to clearance Z. Use the CAM cutter diameter, cut depth, plunge feed and spindle RPM for this operation. The peck depth "
                    "and the drill point angle "
                    "are under Operation, with Drill circular holes chosen."));
    std::vector<Number *> fields;
    const struct {
        const char *name, *key, *label;
        double low, high, value;
        bool whole;
    } rows[] = {{"drillX", "x", "First hole centre X \xc2\xb7 mm", 0, 2000, 20, false},
                {"drillY", "y", "First hole centre Y \xc2\xb7 mm", 0, 2000, 20, false},
                {"drillCols", "columns", "Columns", 1, 30, 1, true},
                {"drillRows", "rows", "Rows", 1, 30, 1, true},
                {"drillDX", "dx", "Column pitch \xc2\xb7 mm", .01, 2000, 10, false},
                {"drillDY", "dy", "Row pitch \xc2\xb7 mm", .01, 2000, 10, false}};
    std::vector<std::string> keys;
    for (const auto &row : rows) {
        const QString label = QString(row.label);
        fields.push_back(new Number(row.name, label, row.low, row.high, row.value, 1, row.whole));
        keys.push_back(row.key);
        form->addRow(row_label(label), fields.back());
    }
    form->addRow(push("addDrillHoles", "Add drilling pattern", &editor, [&editor, fields, keys] {
        size_t holes = 0;
        if (editor.act([&] {
                Json pattern = Json::object();
                for (size_t i = 0; i < fields.size(); ++i) pattern[keys[i]] = as_json(fields[i]->value());
                Json object = drilling_pattern(editor.document().settings(), pattern);
                holes = object.at("paths").size();
                editor.select({editor.document().add_object(std::move(object))});
            }))
            editor.say(QString("%1 drill location%2 added. Preview to inspect the retracts and plunges.").arg(holes).arg(holes == 1 ? "" : "s"));
    }));
    return panel;
}

namespace {

class Ordered : public QWidget {
public:
    explicit Ordered(Editor &editor)
        : editor_(editor),
          about_(small_print("")),
          presets_(narrow_choice("materialPreset", "Saved material/tool settings", {})),
          name_(line_field("materialName", "Material/tool preset name", "", 80)) {
        auto *column = new QVBoxLayout(this);
        about_->setObjectName("objectOperation");
        column->addWidget(about_);
        column->addWidget(push("assignOperation", "Assign current settings to selected", &editor, [this] {
            if (change_chosen(editor_, [](Json &object, Json &settings) { assign_operation(object, settings); }))
                editor_.say(
                    "Selected object now has its own operation settings. Existing tabs and tool identity are retained; incompatible combinations are checked "
                    "during CAM. Object "
                    "order is cut order.");
        }));
        column->addWidget(push("clearOperation", "Use global settings", &editor, [this] {
            if (change_chosen(editor_, [](Json &object, Json &) { clear_operation(object); }))
                editor_.say("Selected object uses its layer's and the global settings.");
        }));
        column->addWidget(push("toggleOutput", "Enable / disable selected output", &editor, [this] {
            bool on = false;
            if (change_chosen(editor_, [&on, first = true](Json &object, Json &) mutable {
                    const Json *output = member(object, "output");
                    if (first) on = output && *output == Json(false);  // several follow the first
                    first = false;
                    if (on)
                        object.erase("output");
                    else
                        object["output"] = false;
                }))
                editor_.say(on ? "Selected object enabled" : "Selected object excluded from output");
        }));
        auto *order = new QHBoxLayout;
        column->addLayout(order);
        order->addWidget(push("earlierOperation", "Cut selected earlier", &editor, [this] { reorder(-1); }));
        order->addWidget(push("laterOperation", "Cut selected later", &editor, [this] { reorder(1); }));
        QFormLayout *form = narrow_form();
        column->addLayout(form);
        form->addRow(row_label("Saved material/tool settings"), presets_);
        form->addRow(row_label("Preset name"), name_);
        QObject::connect(presets_, &QComboBox::activated, &editor, [this](int index) {
            if (index > 0) take(presets_->itemText(index));
        });
        column->addWidget(push("saveMaterial", "Save settings preset", &editor, [this] { save(); }));
        column->addWidget(small_print(
            "Object order determines cut order. One job must use one head and controller dialect. Head changes need a separate job and setup check."));
        list(QString());
        QObject::connect(&editor, &Editor::selection_changed, this, [this] { show(); });
        show();
    }

private:
    void reorder(int by) {
        editor_.act([&] {
            const int index = editor_.selected(), target = index + by;
            if (index < 0) throw ValueError("Select an object");
            if (target < 0 || target >= static_cast<int>(editor_.document().objects().size())) return;
            editor_.document().reorder(static_cast<size_t>(index), by);
            editor_.select({static_cast<size_t>(target)});
        });
    }
    Json saved() {
        Json all = editor_.store().read("material-tool-presets");
        return all.is_object() ? all : Json::object();
    }
    void list(const QString &chosen) {
        presets_->clear();
        presets_->addItem("Choose saved settings");
        const Json all = saved();
        for (const auto &item : all.items()) presets_->addItem(text(item.key()));
        presets_->setCurrentIndex(std::max(0, presets_->findText(chosen)));
    }
    void take(const QString &name) {
        const Json all = saved(), *preset = member(all, text(name).c_str());
        if (!preset) return;
        if (editor_.act([&] { editor_.document().edit([&](Document::Parts &parts) { take_preset(parts.settings, *preset); }); }))
            editor_.say(name + " is in the CAM settings.");
    }
    void save() {
        const std::string name = trimmed(text(name_->text()));
        attempt(editor_, [&] {
            if (name.empty()) throw ValueError("Enter a name for the preset");
            Json all = saved();
            all[name] = preset_of(editor_.document().settings());
            editor_.store().write("material-tool-presets", all);
            list(text(name));
            editor_.say(text(name) + " saved.");
        });
    }
    void show() {
        const int index = editor_.selected();
        const Json *object = index >= 0 && index < static_cast<int>(editor_.document().objects().size())
                                 ? &editor_.document().objects().at(static_cast<size_t>(index))
                                 : nullptr;
        if (!object) return set_words(about_, "Select an object to give it settings of its own.");
        const Json *own = member(*object, "operationSettings");
        const QString name = text(string_of(*object, "name"));
        if (!own) return set_words(about_, name + " uses its layer's and the global settings.");
        QStringList words{text(string_of(*own, "mode", string_of(editor_.document().settings(), "mode"))), text(string_of(*own, "operation", "line"))};
        if (own->contains("tool_name")) words << "tool " + text(number_text(number_of(*own, "tool_id"))) + ", " + text(string_of(*own, "tool_name"));
        if (truthy(member(*own, "tabs"))) words << "holding tabs";
        set_words(about_, name + " has settings of its own: " + words.join(QString(" \xc2\xb7 ")) + ".");
    }

    Editor &editor_;
    QLabel *about_;
    QComboBox *presets_;
    QLineEdit *name_;
};

}  // namespace

QWidget *ordered_panel(Editor &editor) { return new Ordered(editor); }

// ---- manual tool changes ---------------------------------------------------------------------------------------

ToolChanges::ToolChanges(Editor &editor) : editor_(editor), stages_(new QVBoxLayout) {
    setObjectName("toolChangesPanel");
    auto *column = new QVBoxLayout(this);
    QFormLayout *form = narrow_form();
    column->addLayout(form);
    tool_.number = new Number("manualToolNumber", "Tool number", 1, 999, 1, 1, true);
    tool_.name = line_field("manualToolName", "Tool name", "Tool 1", 80);
    tool_.shape =
        narrow_choice("manualToolShape", "Tool shape", {{"flat", "Flat end mill"}, {"ball", "Ball end mill"}, {"v", "V bit"}, {"drill", "Drill bit"}});
    form->addRow(row_label("Tool number"), tool_.number);
    form->addRow(row_label("Tool name"), tool_.name);
    form->addRow(row_label("Tool shape"), tool_.shape);
    column->addWidget(push("assignManualTool", "Assign tool and settings to selected", &editor, [this] { assign(); }));
    column->addWidget(push("generateToolPlan", "Generate separate stage files", &editor, [this] { generate(); }));
    column->addWidget(save_ = push("downloadToolPlan", QString("Save tool-change plan\xe2\x80\xa6"), &editor, [this] {
                          save_as(editor_, "Save tool-change plan", "manual-tool-change-plan.json", "JSON (*.json)", [this] { return plan_text(); });
                      }));
    save_->setEnabled(false);
    column->addWidget(
        small_print("Router mode only. Set cutter diameter and cutting settings in CAM, then assign a tool to every object. Each stage ends retracted with "
                    "spindle off. Change tools "
                    "manually, set G54 Z zero for the current tool tip (desktop exports cancel tool-length offsets), check clearance, then start the next file "
                    "yourself. No automatic "
                    "continuation or M6 is sent."));
    column->addLayout(stages_);
}

void ToolChanges::forget() {
    plan_ = Json();
    save_->setEnabled(false);
    while (QLayoutItem *item = stages_->takeAt(0)) {
        if (item->widget()) item->widget()->deleteLater();
        delete item;
    }
}

const Json &ToolChanges::current() const {
    if (plan_.is_null() || made_at_ != editor_.document().revision())
        throw ValueError("The design or operation settings changed. Generate a new tool-change plan.");
    return plan_;
}

void ToolChanges::assign() {
    const std::string name = text(tool_.name->text()), shape = text(tool_.shape->currentData().toString());
    if (!change_chosen(editor_, [&](Json &object, Json &settings) { assign_tool(object, settings, tool_.number->value(), name, shape); })) return;
    forget();
    editor_.say(QString("Assigned tool %1: %2. Assign tools to all active objects before generating stages.")
                    .arg(text(number_text(tool_.number->value())), text(trimmed(name))));
}

void ToolChanges::generate() {
    attempt(editor_, [&] {
        Json data = Json::object();
        data["project"] = editor_.request();
        if (words(data.at("project"), "mode") != "router") throw ValueError("Manual tool changes require router mode");
        const unsigned long long revision = editor_.document().revision();
        editor_.workstation().ask("POST", "/api/tool-changes", std::move(data), [this, revision](const Json &answer) {
            attempt(editor_, [&] {
                if (answer.contains("error")) throw ValueError(string_of(answer, "error"));
                if (revision != editor_.document().revision()) throw ValueError("Design changed while generating. Generate the plan again.");
                forget();
                plan_ = answer;
                made_at_ = revision;
                const Json &stages = plan_.at("stages");
                QString warned;
                bool deep = false;
                for (size_t i = 0; i < stages.size(); ++i) {
                    const Json &stage = stages.at(i), &tool = stage.at("tool");
                    const QString number = text(number_text(number_of(stage, "stage")));
                    QStringList operations;
                    for (const Json &each : stage.at("operation_indices")) operations << text(number_text(each.get<double>()));
                    stages_->addWidget(
                        small_print(QString("Stage %1: tool %2 \xc2\xb7 %3 \xc2\xb7 %4 mm %5 \xc2\xb7 operations %6")
                                        .arg(number, text(number_text(number_of(tool, "tool_id"))), text(string_of(tool, "tool_name")),
                                             text(number_text(number_of(tool, "diameter"))), text(string_of(tool, "shape")), operations.join(", ")) +
                                    cutter_warning(stage)));
                    if (const QString said = cutter_warning(stage); !warned.contains(said)) warned += said;
                    deep = deep || bool_of(stage, "cuts_too_deep");
                    stages_->addWidget(
                        push(("saveStage" + number).toUtf8().constData(), QString("Save stage %1 G-code\xe2\x80\xa6").arg(number), this, [this, i, number] {
                            save_as(editor_, "Save stage " + number, text(string_of(plan_.at("stages").at(i), "filename")), "G-code (*.nc *.gcode)",
                                    [this, i] { return stage_text(i); });
                        }));
                }
                save_->setEnabled(true);
                editor_.say(
                    QString("Prepared %1 independent stage files and %2 manual tool changes. Review each stage and re-establish Z after changing tools.")
                        .arg(stages.size())
                        .arg(text(number_text(number_of(plan_, "tool_changes")))) +
                        warned,
                    deep);
            });
        });
        editor_.say(QString("Preparing the stages\xe2\x80\xa6"));
    });
}

std::string ToolChanges::stage_text(size_t index) const {
    std::string out;
    for (const Json &line : current().at("stages").at(index).at("lines")) out += line.get<std::string>() + "\n";
    return out;
}

std::string ToolChanges::plan_text() const { return current().dump(); }

}  // namespace machining
}  // namespace desktop
}  // namespace kerfkite
