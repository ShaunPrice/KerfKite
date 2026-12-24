// The chosen object: its name, layer, place and size, its settings as a gear or a polygon, and its rotation.
#include <QLineEdit>
#include <QToolButton>
#include <cmath>
#include <set>

#include "../../canvas.hpp"
#include "../core/layers.hpp"
#include "../core/rotation.hpp"
#include "../core/shapes.hpp"
#include "drawing.hpp"
#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {

namespace {

const char *const kUpdated = "Object updated. Generate a new toolpath preview before cutting.";

class Properties : public QWidget {
public:
    explicit Properties(Editor &editor) : editor_(editor) {
        auto *column = new QVBoxLayout(this);
        column->setContentsMargins(4, 4, 4, 4);
        column->addWidget(empty_ = hint("Select an object on the canvas or in Objects."));
        column->addWidget(fields_ = new QWidget);
        column = new QVBoxLayout(fields_);
        column->setContentsMargins(0, 0, 0, 0);

        name_ = new QLineEdit;
        name_->setObjectName("propertyName");
        name_->setMaxLength(120);
        layer_ = choice_field("propertyLayer", {});
        auto *wide = new QGridLayout;
        column->addLayout(wide);
        int row = 0;
        for (const auto &[label, field] : {std::pair<const char *, QWidget *>{"Name", name_}, {"Layer", layer_}}) {
            auto *words = new QLabel(label);
            words->setBuddy(field);
            field->setAccessibleName(QString("Object ") + QString(label).toLower());
            wide->addWidget(words, row, 0);
            wide->addWidget(field, row++, 1);
        }
        wide->setColumnStretch(1, 1);
        column->addWidget(type_ = hint(""));
        type_->setObjectName("propertyType");

        auto *place = new FieldGrid;
        column->addLayout(place);
        for (const auto &[id, label] : {std::pair{"object_x", "X"}, {"object_y", "Y"}, {"object_w", "Width"}, {"object_h", "Height"}}) {
            const size_t which = size_.size();
            size_.push_back(place->add(label, number_field(id, -2000, 2000, 0, 4, 1, "mm")));
            connect(size_.back(), &QDoubleSpinBox::valueChanged, &editor, [this, which](double value) {
                if (!showing_) change([&] { resize(which, value); });
            });
        }
        column->addWidget(size_hint_ = hint(""));
        column->addWidget(output_ = new QCheckBox("Include in cutting output"));
        output_->setObjectName("propertyOutput");

        const auto shape_fields = [&](const char *kind, const QString &title, std::initializer_list<std::tuple<const char *, QString, QDoubleSpinBox *>> all) {
            auto *panel = new QWidget;
            column->addWidget(panel);
            auto *inside = new QVBoxLayout(panel);
            inside->setContentsMargins(0, 0, 0, 0);
            auto *heading = new QLabel("<b>" + title + "</b>");
            inside->addWidget(heading);
            auto *grid = new FieldGrid;
            inside->addLayout(grid);
            for (const auto &[key, label, field] : all) {
                grid->add(label, field);
                field->setAccessibleName("Selected " + QString(kind) + " " + label.toLower());
                settings_.push_back({kind, key, field});
                connect(field, &QDoubleSpinBox::valueChanged, &editor, [this, key = key](double value) {
                    if (!showing_) change([&] { regenerate(key, value); });
                });
            }
            return panel;
        };
        gear_ = shape_fields("gear", "Involute gear",
                             {{"teeth", "Teeth", number_field("propertyTeeth", 6, 200, 20, 0)},
                              {"module", "Module", number_field("propertyModule", .1, 50, 2, 3, .1, "mm")},
                              {"pressureAngle", "Pressure angle", number_field("propertyPressure", 14.5, 25, 20, 2, .5, "°")},
                              {"backlash", "Tooth thinning", number_field("propertyBacklash", 0, 10, 0, 3, .01, "mm")},
                              {"bore", "Centre hole", number_field("propertyGearBore", 0, 2000, 0, 3, .1, "mm")}});
        polygon_ = shape_fields("polygon", "Polygon",
                                {{"sides", "Sides", number_field("propertySides", 3, 128, 6, 0)},
                                 {"bore", "Centre hole", number_field("propertyPolygonBore", 0, 2000, 0, 3, .1, "mm")}});
        column->addWidget(text_ = push("propertyText", "Edit text and font", &editor, [this] {
                              if (auto *load = editor_.window()->findChild<QPushButton *>("editText")) load->click();
                              open_tab("tab_text");
                          }));

        column->addWidget(new QLabel("<b>Rotation</b>"));
        column->addWidget(
            hint("Drag the round rotation handle to turn freely, with Shift in 15° steps. Drag the crosshair to choose the pivot. "
                 "Double-click the crosshair to return it to the centre."));
        auto *turn = new FieldGrid;
        column->addLayout(turn);
        angle_ = turn->add("Rotate by", number_field("propertyRotation", -36000, 36000, 0, 3, 1, "°"));
        QPushButton *rotate = push("propertyRotate", "Apply rotation", &editor, [this] {
            const double angle = angle_->value() * kPi / 180;
            if (act([&](Json &object) { object = rotated(std::move(object), angle, bed("width"), bed("height")); }))
                editor_.say("Rotation applied. Generate a new toolpath preview.");
        });
        turn->addWidget(rotate, 1, 1);
        auto *pivot = new FieldGrid;
        column->addLayout(pivot);
        pivot_x_ = pivot->add("Pivot X", number_field("propertyPivotX", -2000, 2000, 0, 4, 1, "mm"));
        pivot_y_ = pivot->add("Pivot Y", number_field("propertyPivotY", -2000, 2000, 0, 4, 1, "mm"));
        auto *pivots = new QHBoxLayout;
        column->addLayout(pivots);
        pivots->addWidget(push("propertyPivotSet", "Set pivot", &editor, [this] {
            if (act([&](Json &object) {
                    const double x = pivot_x_->value(), y = pivot_y_->value();
                    if (x < 0 || y < 0 || x > bed("width") || y > bed("height")) throw ValueError("Pivot must be inside the work area.");
                    object["rotationPivot"] = relative_pivot(object.at("paths"), {x, y});
                }))
                editor_.say("Rotation pivot updated.");
        }));
        pivots->addWidget(push("propertyPivotReset", "Centre pivot", &editor, [this] { act([](Json &object) { object.erase("rotationPivot"); }); }));

        column->addWidget(new QLabel("<b>Machining</b>"));
        column->addWidget(machining_ = hint(""));
        machining_->setObjectName("propertyMachining");
        column->addWidget(push("propertyCAM", "Edit machining settings", &editor, [this] { edit_machining(); }));

        connect(name_, &QLineEdit::editingFinished, &editor, [this] {
            const std::string name = trimmed(text(name_->text()));
            if (showing_ || editor_.selected() < 0 || name == string_of(object(), "name")) return;
            change([&] {
                if (name.empty()) throw ValueError("Enter an object name");
                Json next = object();
                next["name"] = name;
                replace_object(editor_, selected_object(editor_), std::move(next));
            });
        });
        connect(layer_, &QComboBox::activated, &editor, [this] {
            editor_.act([&] {
                const std::string id = text(layer_->currentData().toString());
                editor_.document().edit([&](Document::Parts &parts) {
                    for (const size_t index : editor_.selection()) parts.objects.at(index)["designLayerId"] = id;
                });
            });
        });
        connect(output_, &QCheckBox::clicked, &editor, [this](bool on) {
            change([&] {
                Json next = object();
                next["output"] = on;
                replace_object(editor_, selected_object(editor_), std::move(next));
            });
        });
        editor.add_action("Object", "properties", "&Properties", QKeySequence("Alt+Return"), [&editor] { editor.show_section("Object properties"); });
        connect(&editor, &Editor::selection_changed, this, [this] { show(); });
    }

private:
    const Json &object() const { return editor_.document().objects().at(static_cast<size_t>(editor_.selected())); }
    double bed(const char *name) const { return editor_.document().number(name); }
    void open_tab(const char *name) {
        if (auto *tab = editor_.window()->findChild<QToolButton *>(name)) tab->click();
    }
    void change(const std::function<void()> &run) {
        if (editor_.selected() >= 0 && editor_.act(run)) editor_.say(kUpdated);
    }
    bool act(const std::function<void(Json &)> &run) {
        return editor_.act([&] {
            const size_t index = selected_object(editor_);
            Json next = object();
            run(next);
            replace_object(editor_, index, std::move(next));
        });
    }
    void regenerate(const char *key, double value) {
        Json changes = Json::object();
        changes[key] = number_json(value);
        replace_object(editor_, selected_object(editor_), regenerated(object(), changes, bed("width"), bed("height")));
    }
    void resize(size_t which, double value) {
        const size_t index = selected_object(editor_);
        const Box now = editor_.document().bounds(index);
        if (value < 0 || (which > 1 && value < .1)) throw ValueError("Enter a valid dimension");
        double to[] = {now[0], now[1], now[2] - now[0], now[3] - now[1]};
        if (which > 1 && (to[2] == 0 || to[3] == 0)) throw ValueError("Use node editing for zero-width or zero-height paths");
        to[which] = value;
        const double right = to[0] + to[2], top = to[1] + to[3];
        // Past 2000 mm the document refuses in its own words.
        if ((right > bed("width") || top > bed("height")) && right <= 2000 && top <= 2000) throw ValueError("Object exceeds work area");
        editor_.document().place(index, {to[0], to[1], right, top});
    }
    void edit_machining() {
        editor_.act([&] {
            const Json own = object(), rows = editor_.document().layers();
            editor_.document().edit([&](Document::Parts &parts) {
                // The controller and its work area are the project's: an object can still have those of the machine it was set up for.
                static const std::set<std::string> machine = {"protocol", "width", "height", "dwell_units"};
                const Json *mine = member(own, "operationSettings");
                for (const Json *from : {&layer_of(own, rows).at("settings"), mine})
                    if (from && from->is_object())
                        for (const auto &item : from->items())
                            if (parts.settings.contains(item.key()) && !machine.count(item.key())) parts.settings[item.key()] = item.value();
            });
        });
        open_tab("tab_cam");
        editor_.say("Edit CAM settings, then Assign current settings to selected to apply to this object.");
    }

    void show() {
        const bool any = editor_.selected() >= 0;
        empty_->setVisible(!any);
        fields_->setVisible(any);
        if (!any) return;
        showing_ = true;
        const Json &o = object(), rows = editor_.document().layers();
        name_->setText(text(string_of(o, "name")));
        layer_->clear();
        for (const Json &row : rows) layer_->addItem(text(string_of(row, "name")), text(string_of(row, "id")));
        const Json &layer = layer_of(o, rows);
        layer_->setCurrentIndex(layer_->findData(text(string_of(layer, "id"))));
        const Box box = editor_.document().bounds(static_cast<size_t>(editor_.selected()));
        const double values[] = {box[0], box[1], box[2] - box[0], box[3] - box[1]};
        const bool empty = o.at("paths").empty(), gear = o.contains("gear"), surface = o.contains("surface"), depths = has_depths_for_its_size(o);
        for (size_t i = 0; i < 4; ++i) {
            size_[i]->setValue(empty ? 0 : values[i]);
            size_[i]->setEnabled(!empty && !surface && !((gear || depths) && i > 1));
        }
        output_->setChecked(bool_of(o, "output", true));
        Json shape;
        try {
            shape = shape_definition(o);
        } catch (const std::exception &) {  // edited by hand since: plain paths now
        }
        const std::string kind = string_of(shape, "kind");
        gear_->setVisible(kind == "gear");
        polygon_->setVisible(kind == "polygon");
        for (const Setting &each : settings_)
            if (kind == each.kind) {
                const double value = as_number(shape.at("options"), each.key);
                each.field->setValue(std::isfinite(value) ? value : each.key == std::string("pressureAngle") ? 20 : 0);
            }
        text_->setVisible(o.contains("textOptions"));
        const char *what = kind == "gear"            ? "Gear"
                         : kind == "polygon"         ? "Polygon"
                         : o.contains("textOptions") ? "Text outlines"
                         : surface                   ? "Relief"
                                                     : "Vector paths";
        type_->setText(QString("%1 · %2 contours").arg(what).arg(o.at("paths").size()));
        size_hint_->setText(gear      ? "Change module to resize a gear while preserving its tooth geometry."
                            : surface ? "Edit relief placement and size through its 3D setup."
                            : depths  ? "Its depths are right at this size only. Make it again to change the size."
                                      : "Dimensions describe the current bounding box.");
        if (!empty) {
            const Point pivot = rotation_pivot(o);
            pivot_x_->setValue(pivot[0]);
            pivot_y_->setValue(pivot[1]);
        }
        const Json *own = member(o, "operationSettings");
        if (own && own->is_object())
            machining_->setText(QString("%1 · feed %2 mm/min · %3")
                                    .arg(text(string_of(*own, "operation", "line")), text(number_words(number_of(*own, "feed", bed("feed")))),
                                         text(string_of(*own, "mode", string_of(editor_.document().settings(), "mode")))));
        else
            machining_->setText(layer.at("settings").empty() ? "Uses current global CAM settings." : "Uses shared layer CAM settings.");
        showing_ = false;
    }

    struct Setting {
        std::string kind;
        const char *key;
        QDoubleSpinBox *field;
    };
    Editor &editor_;
    QWidget *fields_, *gear_, *polygon_;
    QLabel *empty_, *type_, *size_hint_, *machining_;
    QLineEdit *name_;
    QComboBox *layer_;
    QCheckBox *output_;
    QPushButton *text_;
    std::vector<QDoubleSpinBox *> size_;
    std::vector<Setting> settings_;
    QDoubleSpinBox *angle_, *pivot_x_, *pivot_y_;
    bool showing_ = false;
};

}  // namespace

void add_properties(Editor &editor) { editor.add_section(Tab::Properties, "Object properties", new Properties(editor)); }

}  // namespace desktop
}  // namespace kerfkite
