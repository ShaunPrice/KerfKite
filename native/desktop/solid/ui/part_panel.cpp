#include "part_panel.hpp"

#include <QApplication>
#include <QBoxLayout>
#include <QGridLayout>
#include <QLineEdit>
#include <QListWidget>
#include <cmath>

#include "../../form.hpp"
#include "../core/links.hpp"
#include "../core/model.hpp"
#include "sketch_dialog.hpp"

namespace kerfkite {
namespace desktop {
namespace solid {

namespace {

const std::vector<std::pair<QString, QString>> kKinds = {{"box", "Box"},          {"cylinder", "Cylinder / cone"},   {"sphere", "Sphere"},
                                                         {"extrude", "Sketch extrusion"}, {"revolve", "Sketch revolution"}, {"loft", "Two-section loft"}};
const std::vector<std::pair<QString, QString>> kOperations = {{"add", "Join"}, {"cut", "Cut"}, {"intersect", "Intersect"}};

QString label_of(const std::vector<std::pair<QString, QString>> &list, const std::string &value, const char *otherwise) {
    for (const auto &each : list)
        if (each.first == text(value)) return each.second;
    return otherwise;
}

void empty(QLayout *layout) {
    while (QLayoutItem *item = layout->takeAt(0)) {
        if (QWidget *widget = item->widget()) {
            widget->hide();
            widget->setObjectName(QString());  // the name goes to the field that takes its place
            widget->deleteLater();
        } else if (item->layout()) {
            empty(item->layout());
        }
        delete item;
    }
}

QLabel *heading(const QString &words) {
    auto *made = new QLabel(words);
    made->setStyleSheet("font-weight:bold");
    made->setContentsMargins(0, 6, 0, 0);
    return made;
}

Json zeros(size_t count) {
    Json out = Json::array();
    for (size_t i = 0; i < count; ++i) out.push_back(0);
    return out;
}

// A list of a feature that may be left out, or be shorter than its fields.
Json list_of(const Json &feature, const char *key, size_t count) {
    const Json *found = member(feature, key);
    return found && found->is_array() && found->size() == count ? *found : zeros(count);
}

}  // namespace

PartPanel::PartPanel(Modeller &modeller) : modeller_(modeller), parameters_(new QVBoxLayout), form_(new QVBoxLayout) {
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(4, 0, 4, 4);
    column->addWidget(heading("Parameters"));
    column->addLayout(parameters_);
    auto *row = new QHBoxLayout;
    column->addLayout(row);
    row->addWidget(name_ = new QLineEdit, 1);
    name_->setObjectName("solid-param-name");
    name_->setAccessibleName("New parameter");
    name_->setPlaceholderText("New parameter, e.g. plate_width");
    name_->setMaxLength(64);
    const auto add = [this] {
        const std::string name = trimmed(text(name_->text()));
        if (!parameter_name_free(modeller_.model(), name)) return modeller_.say("Choose a unique parameter name starting with a letter, up to 32 characters.", true);
        modeller_.edit([&](Json &model) { model["parameters"][name] = 10; });
        name_->clear();
    };
    connect(name_, &QLineEdit::returnPressed, this, add);
    row->addWidget(push("solid-add-param", "Add parameter", this, add));

    column->addWidget(heading("Features"));
    list_ = new QListWidget;
    list_->setObjectName("solid-tree");
    list_->setAccessibleName("Feature history");
    list_->setMinimumHeight(90);
    list_->setMaximumHeight(150);
    column->addWidget(list_);
    connect(list_, &QListWidget::currentRowChanged, this, [this](int now) {
        if (now >= 0 && now != modeller_.index()) modeller_.choose(now);
    });
    auto *more = new QHBoxLayout;
    column->addLayout(more);
    more->addWidget(kind_ = choice_field("solid-kind", kKinds), 1);
    kind_->setAccessibleName("Feature type");
    more->addWidget(push("solid-add", "Add feature", this, [this] {
        const std::string kind = text(kind_->currentData().toString());
        const int place = static_cast<int>(modeller_.model().at("features").size());
        modeller_.edit([&](Json &model) {
            if (model.at("features").size() >= kMostFeatures) throw std::runtime_error("A part may contain up to 64 features.");
            model["features"].push_back(new_feature(kind, model.at("features")));
        });
        if (static_cast<int>(modeller_.model().at("features").size()) > place) modeller_.choose(place);
    }));
    auto *steps = new QHBoxLayout;
    column->addLayout(steps);
    steps->addWidget(undo_ = push("solid-undo", "Undo CAD edit", this, [this] { modeller_.undo(); }));
    steps->addWidget(redo_ = push("solid-redo", "Redo", this, [this] { modeller_.redo(); }));
    column->addLayout(form_);

    connect(&modeller_, &Modeller::model_changed, this, [this](bool forms) { refresh(forms); });
    connect(&modeller_, &Modeller::lesson_changed, this, [this] { controls(); });
    refresh(true);
}

void PartPanel::controls() {
    undo_->setEnabled(modeller_.can_undo());
    redo_->setEnabled(modeller_.can_redo());
}

void PartPanel::refresh(bool forms) {
    controls();
    features();
    if (!forms) return;
    // The fields are made anew; the one that was being used is taken up again.
    QWidget *used = QApplication::focusWidget();
    const QString name = used && isAncestorOf(used) ? used->objectName() : QString();
    try {
        parameters();
        form();
    } catch (const std::exception &) {  // in a project of another program's making
        form_->addWidget(hint("This feature's values cannot be read, so it cannot be changed here. Undo, or remove it from the project file."));
    }
    if (name.isEmpty()) return;
    if (auto *field = findChild<QLineEdit *>(name)) field->setFocus();
}

QPushButton *PartPanel::button(const char *name, const QString &label, const std::function<void()> &run) { return push(name, label, this, run); }

void PartPanel::change(const std::function<void(Json &)> &change) {
    const size_t at = static_cast<size_t>(modeller_.index());
    modeller_.edit([&](Json &model) { change(model["features"].at(at)); });
}

QLineEdit *PartPanel::field(QBoxLayout *into, const QString &label, const QString &name, const QString &value,
                            const std::function<void(Json &, const std::string &)> &set) {
    auto *box = new QVBoxLayout;
    box->setSpacing(1);
    auto *words = new QLabel(label);
    auto *line = new QLineEdit(value);
    line->setObjectName(name);
    line->setAccessibleName(label);
    line->setMaxLength(160);
    line->setMinimumWidth(40);
    words->setBuddy(line);
    box->addWidget(words);
    box->addWidget(line);
    into->addLayout(box, 1);
    const QString change = name + "@" + QString::number(modeller_.index());
    connect(line, &QLineEdit::textEdited, this, [this, change, set](const QString &typed) {
        modeller_.edit([&](Json &model) { set(model, text(typed)); }, change);
    });
    connect(line, &QLineEdit::editingFinished, this, [this] { modeller_.commit(); });
    return line;
}

void PartPanel::parameters() {
    empty(parameters_);
    for (const auto &item : modeller_.model().at("parameters").items()) {
        const std::string name = item.key();
        auto *row = new QHBoxLayout;
        parameters_->addLayout(row);
        auto *words = new QLabel(text(name));
        words->setMinimumWidth(90);
        auto *line = new QLineEdit(text(value_text(item.value())));
        line->setObjectName("solid-param-" + text(name));
        line->setAccessibleName(text(name));
        line->setMaxLength(160);
        row->addWidget(words);
        row->addWidget(line, 1);
        connect(line, &QLineEdit::textEdited, this, [this, name](const QString &typed) {
            modeller_.edit([&](Json &model) { model["parameters"][name] = text(typed); }, "parameter " + text(name));
        });
        connect(line, &QLineEdit::editingFinished, this, [this] { modeller_.commit(); });
        auto *drop =
            button("solid-drop-param", QString::fromUtf8("\xc3\x97"), [this, name] { modeller_.edit([&](Json &model) { model["parameters"].erase(name); }); });
        drop->setAccessibleName("Remove parameter " + text(name));
        drop->setToolTip(drop->accessibleName());
        drop->setFixedWidth(28);
        row->addWidget(drop);
    }
}

void PartPanel::features() {
    const QSignalBlocker quiet(list_);
    const Json &all = modeller_.model().at("features");
    while (list_->count() > static_cast<int>(all.size())) delete list_->takeItem(list_->count() - 1);
    for (size_t i = 0; i < all.size(); ++i) {
        const Json &feature = all.at(i);
        const bool off = feature.contains("enabled") && feature.at("enabled") == Json(false);
        const QString tag = off ? QString("Suppressed") : label_of(kOperations, string_of(feature, "op"), "Join");
        const QString words = text(value_text(feature.contains("id") ? feature.at("id") : Json())) + QString::fromUtf8("   \xc2\xb7   ") + tag;
        if (static_cast<int>(i) < list_->count()) list_->item(static_cast<int>(i))->setText(words);
        else list_->addItem(words);
    }
    list_->setCurrentRow(modeller_.index());
}

void PartPanel::scalar(QBoxLayout *into, const QString &label, const char *key, const Json &feature) {
    const size_t at = static_cast<size_t>(modeller_.index());
    field(into, label, QString("solid-f-") + key, text(value_text(feature.contains(key) ? feature.at(key) : Json())),
          [at, key](Json &model, const std::string &typed) { model["features"].at(at)[key] = typed; });
}

void PartPanel::vector(QVBoxLayout *into, const QStringList &labels, const QString &name, const Json &values, const Get &where) {
    const size_t at = static_cast<size_t>(modeller_.index());
    auto *row = new QHBoxLayout;
    into->addLayout(row);
    for (int i = 0; i < labels.size(); ++i) {
        const size_t k = static_cast<size_t>(i);
        field(row, labels.at(i), name + "-" + QString::number(i), text(value_text(values.at(k))), [at, k, values, where](Json &model, const std::string &typed) {
            Json *list = where(model["features"].at(at));
            if (!list->is_array() || list->size() != values.size()) *list = values;
            list->at(k) = typed;
        });
    }
}

QComboBox *PartPanel::choice(QBoxLayout *into, const QString &label, const char *name, const std::vector<std::pair<QString, QString>> &choices, const QString &now,
                             const std::function<void(Json &, const std::string &)> &set) {
    auto *row = new QHBoxLayout;
    into->addLayout(row);
    row->addWidget(new QLabel(label));
    auto *box = choice_field(name, choices);
    box->setAccessibleName(label);
    box->setCurrentIndex(std::max(0, box->findData(now)));
    row->addWidget(box, 1);
    connect(box, &QComboBox::activated, this, [this, box, set, now] {
        const QString chosen = box->currentData().toString();
        if (chosen != now) change([&](Json &feature) { set(feature, text(chosen)); });
    });
    return box;
}

void PartPanel::script_fields(QVBoxLayout *column, const Json &feature) {
    column->addWidget(button("solid-edit-script", QString::fromUtf8("Edit CAD script\xe2\x80\xa6"), [this] {
        if (modeller_.open_script) modeller_.open_script();
        else modeller_.say("The CAD script editor is not in this build.", true);
    }));
    const Json *own = member(feature, "scriptParameters");
    if (!own || !own->is_object()) return;
    for (const auto &item : own->items()) {
        const std::string name = item.key();
        auto *row = new QHBoxLayout;
        column->addLayout(row);
        row->addWidget(new QLabel(text(name)), 1);
        const QString shown = text(value_text(item.value()));
        auto *line = new QLineEdit(shown);
        line->setObjectName("solid-script-" + text(name));
        line->setAccessibleName(text(name));
        row->addWidget(line, 1);
        connect(line, &QLineEdit::editingFinished, this, [this, line, name, shown] {
            if (line->text() == shown) return;
            const double value = plain(Json(text(line->text())));
            if (!(std::fabs(value) <= 100000)) return line->setText(shown);
            change([&](Json &feature) { feature["scriptParameters"][name] = number(value); });
        });
    }
}

void PartPanel::points(QVBoxLayout *column, const Json &feature) {
    const Json *list = member(feature, "points");
    if (!list || !list->is_array()) return;
    const size_t at = static_cast<size_t>(modeller_.index());
    const bool round = string_of(feature, "kind") == "revolve";
    column->addWidget(button("solid-sketch", QString::fromUtf8("Edit sketch on plane\xe2\x80\xa6"), [this] { open_sketch(); }));
    column->addWidget(heading(round ? "Profile in radius and Z" : "Sketch points in XY"));
    for (size_t i = 0; i < list->size(); ++i) {
        auto *row = new QHBoxLayout;
        column->addLayout(row);
        for (size_t k = 0; k < 2; ++k) {
            const QString label = QString(k ? (round ? "Z" : "Y") : (round ? "R" : "X")) + " " + QString::number(i + 1);
            field(row, label, QString("solid-f-point-%1-%2").arg(i + 1).arg(k), text(value_text(list->at(i).at(k))),
                  [at, i, k](Json &model, const std::string &typed) { model["features"].at(at)["points"].at(i).at(k) = typed; });
        }
        auto *drop = button("solid-drop-point", QString::fromUtf8("\xc3\x97"), [this, i] { change([i](Json &feature) { remove_point(feature, i); }); });
        drop->setAccessibleName("Remove point " + QString::number(i + 1));
        drop->setToolTip(drop->accessibleName());
        drop->setFixedWidth(28);
        drop->setEnabled(list->size() > 3);
        row->addWidget(drop, 0, Qt::AlignBottom);
    }
    column->addWidget(button("solid-add-point", "Add point", [this] { change(add_point); }));
}

void PartPanel::pattern(QVBoxLayout *column, const Json &feature) {
    const Json *held = member(feature, "pattern");
    const std::string kind = held ? string_of(*held, "kind") : "none";
    column->addWidget(heading("Pattern copies"));
    choice(column, "Pattern", "solid-f-pattern", {{"none", "Single feature"}, {"linear", "Linear pattern"}, {"polar", "Polar pattern"}}, text(kind),
           [](Json &feature, const std::string &chosen) {
               if (chosen == "none") feature.erase("pattern");
               else feature["pattern"] = new_pattern(chosen);
           });
    if (!held) return;
    const size_t at = static_cast<size_t>(modeller_.index());
    auto *row = new QHBoxLayout;
    column->addLayout(row);
    const auto property = [&](const QString &label, const char *key) {
        field(row, label, QString("solid-f-pattern-") + key, text(value_text(held->contains(key) ? held->at(key) : Json())),
              [at, key](Json &model, const std::string &typed) { model["features"].at(at)["pattern"][key] = typed; });
    };
    property("Instance count", "count");
    if (kind == "polar") property(QString::fromUtf8("Angle per copy (\xc2\xb0)"), "angle");
    const char *key = kind == "linear" ? "step" : "center";
    const QString stem = kind == "linear" ? "Step " : "Centre ";
    vector(column, {stem + "X", stem + "Y", stem + "Z"}, QString("solid-f-pattern-") + key, list_of(*held, key, 3),
           [key](Json &feature) { return &feature["pattern"][key]; });
}

void PartPanel::form() {
    empty(form_);
    const int index = modeller_.index();
    const Json &all = modeller_.model().at("features");
    if (index < 0 || index >= static_cast<int>(all.size())) return;
    const Json &feature = all.at(static_cast<size_t>(index));
    const std::string kind = string_of(feature, "kind");
    form_->addWidget(heading(kind == "script" ? QString("Scripted solid")
                             : kind == "step" ? QString("Imported STEP solid")
                                              : label_of(kKinds, kind, "Unknown feature")));
    if (kind == "script") script_fields(form_, feature);
    scalar(form_, "Feature name", "id", feature);
    choice(form_, "Boolean operation", "solid-f-op", kOperations, text(string_of(feature, "op", "add")), [](Json &f, const std::string &op) { f["op"] = op; });
    const auto of = [](const char *key) { return [key](Json &f) { return &f[key]; }; };
    if (kind == "box") vector(form_, {"Length X", "Width Y", "Height Z"}, "solid-f-size", list_of(feature, "size", 3), of("size"));
    auto *row = new QHBoxLayout;
    form_->addLayout(row);
    if (kind == "cylinder" || kind == "sphere") scalar(row, "Radius", "radius", feature);
    if (kind == "cylinder" || kind == "extrude") scalar(row, "Height", "height", feature);
    if (kind == "revolve") {
        Json shown = feature;
        if (!member(shown, "angle")) shown["angle"] = 360;
        scalar(row, QString::fromUtf8("Sweep angle (\xc2\xb0)"), "angle", shown);
    }
    if (kind == "cylinder") {
        if (feature.contains("topRadius")) {
            scalar(row, "Top radius", "topRadius", feature);
            form_->addWidget(button("solid-equal", "Use equal radii", [this] { change([](Json &f) { f.erase("topRadius"); }); }));
        } else {
            form_->addWidget(button("solid-taper", "Taper cylinder", [this] { change([](Json &f) { f["topRadius"] = Json(f.at("radius")); }); }));
        }
    }
    if (kind == "loft") {
        for (const auto &[level, title] : {std::pair{"base", "Base"}, {"top", "Top"}}) {
            static const char *keys[][3] = {{"baseShape", "baseWidth", "baseDepth"}, {"topShape", "topWidth", "topDepth"}};
            const char *const *key = keys[level[0] == 't'];
            const char *shape = key[0];
            const std::string now = string_of(feature, shape);
            choice(form_, QString(title) + " section", QString("solid-f-%1").arg(shape).toUtf8().constData(),
                   {{"rectangle", "Rectangle"}, {"circle", "Circle"}, {"ellipse", "Ellipse"}}, text(now),
                   [shape](Json &f, const std::string &next) { f[shape] = next; });
            auto *measures = new QHBoxLayout;
            form_->addLayout(measures);
            scalar(measures, QString(title) + (now == "circle" ? " diameter" : " width X"), key[1], feature);
            if (now != "circle") scalar(measures, QString(title) + " depth Y", key[2], feature);
        }
        scalar(form_, "Loft height", "height", feature);
        vector(form_, {"Top centre offset X", "Top centre offset Y"}, "solid-f-offset", list_of(feature, "offset", 2), of("offset"));
    }
    points(form_, feature);
    form_->addWidget(heading("Position and rotation"));
    vector(form_, {"X", "Y", "Z"}, "solid-f-origin", list_of(feature, "origin", 3), of("origin"));
    const QString degree = QString::fromUtf8("\xc2\xb0");
    vector(form_, {"X" + degree, "Y" + degree, "Z" + degree}, "solid-f-rotation", list_of(feature, "rotation", 3), of("rotation"));
    pattern(form_, feature);

    auto *actions = new QGridLayout;
    form_->addLayout(actions);
    const auto move = [this](int by) {
        const size_t from = static_cast<size_t>(modeller_.index()), to = static_cast<size_t>(modeller_.index() + by);
        modeller_.edit([&](Json &model) { model["features"].at(from).swap(model["features"].at(to)); });
        modeller_.choose(static_cast<int>(to));
    };
    auto *up = button("solid-earlier", "Earlier", [move] { move(-1); }), *down = button("solid-later", "Later", [move] { move(1); });
    up->setEnabled(index > 0);
    down->setEnabled(index + 1 < static_cast<int>(all.size()));
    const bool off = feature.contains("enabled") && feature.at("enabled") == Json(false);
    actions->addWidget(up, 0, 0);
    actions->addWidget(down, 0, 1);
    actions->addWidget(button("solid-suppress", off ? "Enable" : "Suppress", [this, off] { change([off](Json &f) { f["enabled"] = off; }); }), 1, 0);
    actions->addWidget(button("solid-remove", "Remove", [this] {
        const size_t gone = static_cast<size_t>(modeller_.index());
        modeller_.edit([gone](Json &model) {
            Json left = Json::array();
            for (size_t i = 0; i < model.at("features").size(); ++i)
                if (i != gone) left.push_back(model.at("features").at(i));
            model["features"] = std::move(left);
        });
    }), 1, 1);
}

void PartPanel::open_sketch() {
    const int index = modeller_.index();
    const unsigned long long original = modeller_.revision();
    const Json feature = modeller_.model().at("features").at(static_cast<size_t>(index));
    const auto refused = [this](const QString &trouble) { modeller_.say(trouble, true); };
    edit_sketch(
        modeller_.editor(), feature, modeller_.model().at("parameters"),
        [this, index, original, refused](const Json &sketch) {
            if (modeller_.revision() != original || modeller_.index() != index) return refused("The feature changed while the sketch was open. Reopen the editor.");
            modeller_.edit([&](Json &model) {
                Json &f = model["features"].at(static_cast<size_t>(index));
                f["points"] = sketch.at("points");
                model["parameters"] = sketch.at("parameters");
                const auto keep = [&](const char *key, const std::function<bool(const Json &)> &says) {
                    bool any = false;
                    for (const Json &one : sketch.at(key)) any = any || says(one);
                    if (any) f[key] = sketch.at(key);
                    else f.erase(key);
                };
                keep("curves", [](const Json &curve) { return !curve.is_null(); });
                keep("constraints", [](const Json &) { return true; });
                keep("fillets", [](const Json &radius) { return radius != Json(0); });
            });
        },
        refused);
}

// ---- machining ----------------------------------------------------------------------------------------------

MachiningPanel::MachiningPanel(Modeller &modeller) : modeller_(modeller), contour_(new QWidget) {
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(4, 0, 4, 4);
    auto *grid = new QGridLayout;
    column->addLayout(grid);
    auto *x = number_field("solid-x", 0, 2000, 10, 3, 1, "mm"), *y = number_field("solid-y", 0, 2000, 10, 3, 1, "mm");
    x->setAccessibleName("Placement X (mm)");
    y->setAccessibleName("Placement Y (mm)");
    grid->addWidget(new QLabel("Placement X"), 0, 0);
    grid->addWidget(x, 0, 1);
    grid->addWidget(new QLabel("Placement Y"), 1, 0);
    grid->addWidget(y, 1, 1);
    grid->addWidget(new QLabel("Process"), 2, 0);
    grid->addWidget(
        process_ = choice_field("solid-process",
                                {{"router", "Router contour"}, {"laser", "Laser outline"}, {"knife", "Knife outline"}, {"relief", "Router top relief"}}),
        2, 1);
    process_->setAccessibleName("Machining process");
    auto *contour = new QGridLayout(contour_);
    contour->setContentsMargins(0, 0, 0, 0);
    contour->addWidget(new QLabel("Contour source"), 0, 0);
    contour->addWidget(source_ = choice_field("solid-source", {{"project", "Whole part silhouette"}, {"section", "Horizontal section at Z"}}), 0, 1);
    source_->setAccessibleName("Contour source");
    contour->addWidget(new QLabel("Section Z"), 1, 0);
    contour->addWidget(slice_ = number_field("solid-slice", -100000, 100000, 1, 4, 1, "mm"), 1, 1);
    slice_->setAccessibleName("Section Z (mm)");
    column->addWidget(contour_);
    auto *link = new QCheckBox("Keep it linked to the CAD part");
    link->setObjectName("solid-link");
    link->setAccessibleName("Keep machining geometry linked to the CAD part");
    link->setToolTip(link->accessibleName());
    link->setChecked(true);
    column->addWidget(link);
    column->addWidget(transfer_ = push("solid-transfer", "Prepare in CAM", this, [this, x, y, link] {
                          modeller_.transfer({x->value(), y->value(), process_->currentData().toString(), source_->currentData() == QVariant("section"),
                                              slice_->value(), link->isChecked()});
                      }));
    column->addWidget(
        hint("Placement sets the lower left of the part in the work area. Silhouettes include through holes. Sections include all boundaries at the chosen Z. "
             "Review the "
             "paths and their cutting depth in CAM. Linked contours update after a successful rebuild. Use Properties to detach a contour for independent "
             "drawing edits."));
    for (QComboBox *box : {process_, source_}) connect(box, &QComboBox::currentIndexChanged, this, [this] { arrange(); });
    const auto ready = [this] { transfer_->setEnabled(!modeller_.mesh().is_null() && modeller_.lesson_step() < 0); };
    connect(&modeller_, &Modeller::mesh_changed, this, ready);
    connect(&modeller_, &Modeller::lesson_changed, this, ready);
    ready();
    arrange();
}

void MachiningPanel::arrange() {
    contour_->setVisible(process_->currentData() != QVariant("relief"));
    slice_->setEnabled(source_->currentData() == QVariant("section"));
}

LinkPanel::LinkPanel(Modeller &modeller) : modeller_(modeller) {
    auto *column = new QVBoxLayout(this);
    column->setContentsMargins(4, 0, 4, 4);
    column->addWidget(report_ = hint(QString()));
    report_->setObjectName("solid-link-report");
    column->addWidget(detach_ = push("solid-detach", "Detach CAD link and keep current drawing", this, [this] {
        const int chosen = modeller_.editor().selected();
        if (chosen < 0) return;
        const bool done = modeller_.editor().act([&] {
            modeller_.editor().document().edit([&](Document::Parts &parts) { parts.objects.at(static_cast<size_t>(chosen)).erase("solidLink"); });
        });
        if (done) modeller_.editor().say("The current 2D paths can now be edited independently.");
    }));
    connect(&modeller_.editor(), &Editor::changed, this, [this] { refresh(); });
    connect(&modeller_.editor(), &Editor::selection_changed, this, [this] { refresh(); });
    refresh();
}

void LinkPanel::refresh() {
    const Document &d = modeller_.editor().document();
    const int chosen = modeller_.editor().selected();
    const Json *object = chosen >= 0 && chosen < static_cast<int>(d.objects().size()) ? &d.objects().at(static_cast<size_t>(chosen)) : nullptr;
    const Json *link = object ? member(*object, "solidLink") : nullptr;
    detach_->setVisible(link != nullptr);
    if (!link) return report_->setText("The chosen object is not made from the CAD part.");
    report_->setText(QString(string_of(*link, "kind") == "relief" ? "CAD relief" : "CAD contour") +
                     QString::fromUtf8(stale(*object, d.extra("solidRevision")) ? " \xc2\xb7 awaiting a source rebuild" : " \xc2\xb7 linked to the current part"));
}

}  // namespace solid
}  // namespace desktop
}  // namespace kerfkite
