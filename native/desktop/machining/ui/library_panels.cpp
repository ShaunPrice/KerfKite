// The tool library with its starting feeds and speeds, the planned laser cut order, and the program of the preview.
#include <QFileDialog>
#include <QFontDatabase>
#include <QPlainTextEdit>

#include "../../side_panel.hpp"
#include "../core/laser_order.hpp"
#include "../core/tool_library.hpp"
#include "kerfkite/errors.hpp"
#include "panels.hpp"

namespace kerfkite {
namespace desktop {
namespace machining {

namespace {

QComboBox *named_choice(const char *name, const QString &label, const std::vector<Named> &values) {
    std::vector<std::pair<QString, QString>> rows;
    for (const Named &each : values) rows.emplace_back(each.id, QString(each.name));
    return narrow_choice(name, label, rows);
}
std::string chosen(const QComboBox *box) { return text(box->currentData().toString()); }

class ToolLibrary : public QWidget {
public:
    ToolLibrary(Editor &editor, const ManualTool &manual) : editor_(editor), manual_(manual) {
        auto *column = new QVBoxLayout(this);
        column->addWidget(
            small_print("Choose a cutter and a material for starting values worked out from chip load. They are a place to begin, not a tested recipe: cut a "
                        "sample, listen to the cut "
                        "and adjust. Router mode only."));
        QFormLayout *form = narrow_form();
        column->addLayout(form);
        tool_ = narrow_choice("toolLibraryTool", "Tool", {});
        form->addRow(row_label("Tool"), tool_);
        form->addRow(row_label("Material"), material_ = named_choice("toolLibraryMaterial", "Material", STOCKS));
        form->addRow(row_label("Cut"), cut_ = named_choice("toolLibraryCut", "Cut", CUTS));
        auto *machine_group = new QWidget;
        QFormLayout *machine_form = narrow_form(machine_group);
        machine_form->setContentsMargins(0, 4, 0, 4);
        machine_form->addRow(row_label("Rigidity"), rigidity_ = named_choice("toolLibraryRigidity", "Rigidity", RIGIDITIES));
        machine_form->addRow(row_label(QString("Lowest spindle speed \xc2\xb7 rev/min")),
                             low_ = new Number("toolLibraryMinRpm", "Lowest spindle speed, rev/min", 100, 100000, 10000, 100));
        machine_form->addRow(row_label(QString("Highest spindle speed \xc2\xb7 rev/min")),
                             high_ = new Number("toolLibraryMaxRpm", "Highest spindle speed, rev/min", 100, 100000, 24000, 100));
        machine_form->addRow(row_label(QString("Highest cutting feed \xc2\xb7 mm/min")),
                             feed_ = new Number("toolLibraryMaxFeed", "Highest cutting feed, mm/min", 10, 50000, 2000, 10));
        column->addWidget(new Section("This machine", machine_group, false));
        result_ = small_print("");
        result_->setObjectName("toolLibraryResult");
        result_->setTextInteractionFlags(Qt::TextSelectableByMouse);
        column->addWidget(result_);
        column->addWidget(push("toolLibraryApply", "Use these settings", &editor, [this] { apply(); }));

        auto *edit_group = new QWidget;
        QFormLayout *edit = narrow_form(edit_group);
        edit->setContentsMargins(0, 4, 0, 4);
        edit->addRow(row_label("Name"), name_ = line_field("toolLibraryName", "Name of the tool", "", 80));
        edit->addRow(row_label("Shape"), shape_ = named_choice("toolLibraryShape", "Shape", TOOL_SHAPES));
        edit->addRow(row_label(QString("Diameter \xc2\xb7 mm")), diameter_ = new Number("toolLibraryDiameter", "Diameter, mm", .05, 100, 3, .1));
        edit->addRow(row_label("Flutes"), flutes_ = new Number("toolLibraryFlutes", "Flutes", 1, 8, 2, 1, true));
        angle_ = new Number("toolLibraryAngle", "Included angle, degrees", 10, 170, 60);
        QWidget *angle_row = labelled(row_label("Included angle \xc2\xb7 degrees"), angle_);
        edit->addRow(angle_row);
        edit->addRow(row_label("Tool number (optional)"), number_ = new Number("toolLibraryNumber", "Tool number, optional", 0, 999, 0, 1, true));
        number_->setSpecialValueText("None");
        const auto show_angle = [this, angle_row] { angle_row->setVisible(chosen(shape_) == "v" || chosen(shape_) == "drill"); };
        QObject::connect(shape_, &QComboBox::currentIndexChanged, this, show_angle);
        show_angle();
        auto *row = new QHBoxLayout;
        edit->addRow(row);
        row->addWidget(push("toolLibrarySave", "Save tool", &editor, [this] { save(); }));
        row->addWidget(push("toolLibraryDelete", "Delete tool", &editor, [this] { remove(); }));
        column->addWidget(new Section("Add or change a tool", edit_group, false));
        row = new QHBoxLayout;
        column->addLayout(row);
        row->addWidget(push("toolLibraryExport", QString("Export library\xe2\x80\xa6"), &editor, [this] {
            save_as(editor_, "Export tool library", "kerfkite-tools.json", "KerfKite tool library (*.json)", [this] { return library_.dump(); });
        }));
        row->addWidget(push("toolLibraryImport", QString("Import library\xe2\x80\xa6"), &editor, [this] {
            const QString file = QFileDialog::getOpenFileName(editor_.window(), "Import tool library", QString(), "KerfKite tool library (*.json)");
            if (!file.isEmpty()) import(file);
        }));

        const Json kept = editor.store().read("tool-library");
        try {
            library_ = kept.is_null() ? starter_library() : machining::tool_library(kept);
        } catch (const std::exception &) {
            library_ = starter_library();  // the damaged one stays on the disk until something is saved
        }
        show_library(QString());
        for (QComboBox *box : {material_, cut_}) QObject::connect(box, &QComboBox::currentIndexChanged, this, [this] { show(); });
        QObject::connect(rigidity_, &QComboBox::currentIndexChanged, this, [this] { keep_machine(); });
        for (Number *box : {low_, high_, feed_}) QObject::connect(box, &QDoubleSpinBox::valueChanged, this, [this] { keep_machine(); });
        QObject::connect(tool_, &QComboBox::currentIndexChanged, this, [this] {
            if (!showing_) show_tool();
        });
        QObject::connect(&editor, &Editor::changed, this, [this] {
            const double depth = editor_.document().number("depth");
            if (depth == depth_) return;
            depth_ = depth;
            show();
        });
    }
    void import(const QString &file) {
        attempt(editor_, [&] {
            const Json next = machining::tool_library(Json::parse(read_file(file, 200000)));
            editor_.store().write("tool-library", next);
            library_ = next;
            show_library(QString());
            editor_.say(QString("%1 tools imported").arg(library_.at("tools").size()));
        });
    }

private:
    // What is kept now: another window of the program may have added to it since this one read it.
    Json stored() const {
        try {
            const Json kept = editor_.store().read("tool-library");
            if (!kept.is_null()) return machining::tool_library(kept);
        } catch (const std::exception &) {
        }
        return library_;
    }
    const Json &current() const { return library_.at("tools").at(static_cast<size_t>(std::max(0, tool_->currentIndex()))); }
    Json machine() const {
        Json out = Json::object();
        out["rigidity"] = chosen(rigidity_);
        out["minRpm"] = as_json(low_->value());
        out["maxRpm"] = as_json(high_->value());
        out["maxFeed"] = as_json(feed_->value());
        return library_machine(out);
    }
    void keep_machine() {
        if (showing_) return;
        attempt(editor_, [&] {
            Json next = stored();
            next["machine"] = library_["machine"] = machine();
            editor_.store().write("tool-library", next);
        });
        show();
    }
    void show_library(const QString &name) {
        showing_ = true;
        tool_->clear();
        for (const Json &tool : library_.at("tools")) {
            const QString place = tool.contains("number") ? "T" + text(number_text(number_of(tool, "number"))) + QString(" \xc2\xb7 ") : QString();
            tool_->addItem(place + text(string_of(tool, "name")), text(string_of(tool, "name")));
        }
        tool_->setCurrentIndex(std::max(0, tool_->findData(name)));
        const Json &machine = library_.at("machine");
        rigidity_->setCurrentIndex(rigidity_->findData(text(string_of(machine, "rigidity"))));
        low_->setValue(number_of(machine, "minRpm"));
        high_->setValue(number_of(machine, "maxRpm"));
        feed_->setValue(number_of(machine, "maxFeed"));
        showing_ = false;
        show_tool();
    }
    void show_tool() {
        const Json &tool = current();
        name_->setText(text(string_of(tool, "name")));
        shape_->setCurrentIndex(shape_->findData(text(string_of(tool, "shape"))));
        diameter_->setValue(number_of(tool, "diameter"));
        flutes_->setValue(number_of(tool, "flutes"));
        angle_->setValue(number_of(tool, "angle", string_of(tool, "shape") == "drill" ? 118 : 60));
        number_->setValue(number_of(tool, "number"));
        show();
    }
    void show() {
        result_value_ = Json();
        try {
            const Json depth = editor_.document().setting("depth");
            result_value_ = recommend(current(), chosen(material_), machine(), chosen(cut_), truthy(&depth) ? depth : Json(1));
            set_words(result_, text(recommendation_text(result_value_)));
        } catch (const std::exception &e) {
            set_words(result_, e.what());
        }
    }
    void apply() {
        if (!editor_.act([&] {
                if (string_of(editor_.document().settings(), "mode") != "router")
                    throw ValueError("Feeds and speeds from the tool library are for router mode");
                if (result_value_.is_null()) throw ValueError(text(result_->text()));
                const Json fields = recommended_fields(result_value_);
                editor_.document().edit([&](Document::Parts &parts) {
                    for (const auto &item : fields.items()) parts.settings[item.key()] = as_json(item.value().get<double>());
                });
            }))
            return;
        const Json &tool = result_value_.at("tool");
        // The manual tool change takes the same identity, ready to assign.
        const std::string shape = string_of(tool, "shape");
        manual_.name->setText(text(string_of(tool, "name")));
        manual_.shape->setCurrentIndex(manual_.shape->findData(text(shape == "surfacing" ? "flat" : shape)));
        if (tool.contains("number")) manual_.number->setValue(number_of(tool, "number"));
        editor_.say(text(string_of(tool, "name")) + ": starting settings entered. Check the depth of cut for this job and test on scrap.");
    }
    void save() {
        attempt(editor_, [&] {
            Json raw = Json::object();
            raw["name"] = text(name_->text());
            raw["shape"] = chosen(shape_);
            raw["diameter"] = as_json(diameter_->value());
            raw["flutes"] = as_json(flutes_->value());
            raw["angle"] = as_json(angle_->value());
            if (number_->value() > 0) raw["number"] = as_json(number_->value());
            Json tool = library_tool(raw), next = stored();
            const QString name = text(string_of(tool, "name"));
            bool there = false;
            for (Json &each : next["tools"])
                if (text(string_of(each, "name")).compare(name, Qt::CaseInsensitive) == 0) {
                    if (each.contains("notes")) tool["notes"] = each.at("notes");
                    each = tool;
                    there = true;
                }
            if (!there) next["tools"].push_back(tool);
            next = machining::tool_library(next);
            editor_.store().write("tool-library", next);
            library_ = next;
            show_library(name);
            editor_.say(name + " saved in the tool library");
        });
    }
    void remove() {
        attempt(editor_, [&] {
            const auto keep_one = [](const Json &tools) {
                if (tools.size() < 2) throw ValueError("Keep at least one tool in the library");
            };
            keep_one(library_.at("tools"));
            const Json name = current().at("name");
            if (!editor_.ask_yes("Delete " + text(string_of(current(), "name")) + " from the tool library?")) return;
            Json next = stored(), tools = Json::array();
            keep_one(next.at("tools"));
            for (const Json &each : next.at("tools"))
                if (each.at("name") != name) tools.push_back(each);
            next["tools"] = std::move(tools);
            editor_.store().write("tool-library", next);
            library_ = next;
            show_library(QString());
        });
    }

    Editor &editor_;
    ManualTool manual_;
    Json library_, result_value_;
    QComboBox *tool_, *material_, *cut_, *rigidity_, *shape_;
    Number *low_, *high_, *feed_, *diameter_, *flutes_, *angle_, *number_;
    QLineEdit *name_;
    QLabel *result_;
    double depth_ = -1;
    bool showing_ = false;
};

// The program as text, written into the widget only while it is seen: a long one takes a moment.
class Listing : public QPlainTextEdit {
public:
    explicit Listing(Editor &editor) : editor_(editor) {
        setObjectName("gcode");
        setAccessibleName("Generated G-code");
        setReadOnly(true);
        setLineWrapMode(NoWrap);
        setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        setMinimumHeight(260);
        setPlainText("No toolpath generated.");
        QObject::connect(&editor, &Editor::preview_changed, this, [this] {
            stale_ = true;
            if (isVisible()) fill();
        });
    }

protected:
    void showEvent(QShowEvent *event) override {
        QPlainTextEdit::showEvent(event);
        if (stale_) fill();
    }

private:
    void fill() {
        stale_ = false;
        const Json *lines = member(editor_.preview(), "lines");
        if (!editor_.preview_current() || !lines) return setPlainText("Generate a new preview after editing.");
        std::string all;
        for (const Json &line : *lines) all += line.get_ref<const std::string &>() + "\n";
        setPlainText(text(all));
    }

    Editor &editor_;
    bool stale_ = false;
};

}  // namespace

QWidget *tool_library_panel(Editor &editor, const ManualTool &manual) {
    auto *panel = new ToolLibrary(editor, manual);
    panel->setObjectName("toolLibraryPanel");
    return panel;
}

QWidget *listing_panel(Editor &editor) { return new Listing(editor); }

QWidget *order_panel(Editor &editor) {
    auto *panel = new QWidget;
    auto *column = new QVBoxLayout(panel);
    std::vector<std::pair<QCheckBox *, bool OrderOptions::*>> boxes;
    const struct {
        const char *name, *label;
        bool OrderOptions::*value;
    } rows[] = {{"laser-order-enabled", "Plan compatible line cuts\nwithin each layer", &OrderOptions::enabled},
                {"laser-order-nearest", "Minimise travel", &OrderOptions::nearest},
                {"laser-order-inside", "Inside before outside", &OrderOptions::inside},
                {"laser-order-dedupe", "Remove exact duplicate paths", &OrderOptions::dedupe}};
    for (const auto &row : rows) {
        auto *box = new QCheckBox(row.label);
        box->setObjectName(row.name);
        column->addWidget(box);
        boxes.emplace_back(box, row.value);
        QObject::connect(box, &QCheckBox::clicked, &editor, [&editor, value = row.value](bool on) {
            editor.act([&] {
                OrderOptions options = order_options(editor.document());
                options.*value = on;
                editor.document().set_extra("laserOrder", order_extra(options));
            });
        });
    }
    QLabel *report = small_print("");
    report->setObjectName("laser-order-report");
    column->addWidget(report);
    QObject::connect(&editor, &Editor::changed, panel, [&editor, boxes, report] {
        const OrderOptions options = order_options(editor.document());
        for (const auto &[box, value] : boxes) {
            box->setChecked(options.*value);
            if (value != &OrderOptions::enabled) box->setEnabled(options.enabled);
        }
        Json request = options.enabled ? editor.document().project() : Json();
        set_words(report, text(plan_request(editor.document(), request)));
    });
    editor.add_request_step([&editor](Json &request) { plan_request(editor.document(), request); });
    return panel;
}

}  // namespace machining
}  // namespace desktop
}  // namespace kerfkite
