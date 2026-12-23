// Shapes to add, by a click or by dragging the button onto the bed, and the settings of polygons and gears. Those
// settings are also the chosen polygon's or gear's own.
#include <QApplication>
#include <QDrag>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <algorithm>
#include <cmath>

#include "../../canvas.hpp"
#include "../core/shapes.hpp"
#include "drawing.hpp"
#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {

namespace {

const std::string kGearName = "Involute gear \xc2\xb7 ";

Json options_of(std::initializer_list<std::pair<const char *, double>> values) {
    Json out = Json::object();
    for (const auto &value : values) out[value.first] = number_json(value.second);
    return out;
}

QIcon icon_of(const Paths &paths) {
    QPixmap picture(72, 48);
    picture.setDevicePixelRatio(2);
    picture.fill(Qt::transparent);
    QPainter painter(&picture);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor(QApplication::palette().color(QPalette::Button).lightness() < 128 ? "#8fc7e6" : "#176a9a"), 1.4));
    const Box box = bounds(paths);
    const double scale = std::min(32 / (box[2] - box[0]), 20 / (box[3] - box[1]));
    for (const Path &path : paths) {
        QPolygonF line;
        for (const Point &p : path) line << QPointF(18 + (p[0] - (box[0] + box[2]) / 2) * scale, 12 - (p[1] - (box[1] + box[3]) / 2) * scale);
        painter.drawPolyline(line);
    }
    return QIcon(picture);
}

class ShapeButton : public QPushButton {
public:
    ShapeButton(const char *name, const QString &label, const Paths &picture) : QPushButton(icon_of(picture), label), picture_(picture) {
        setObjectName(name);
        setAutoDefault(false);
        setIconSize({36, 24});
        setToolTip("Click to add, or drag onto the bed");
        setStyleSheet("text-align:left;padding:4px");
    }

protected:
    void mousePressEvent(QMouseEvent *event) override {
        from_ = event->pos();
        QPushButton::mousePressEvent(event);
    }
    void changeEvent(QEvent *event) override {
        QPushButton::changeEvent(event);
        if (event->type() == QEvent::PaletteChange) setIcon(icon_of(picture_));
    }
    void mouseMoveEvent(QMouseEvent *event) override {
        if (!(event->buttons() & Qt::LeftButton) || (event->pos() - from_).manhattanLength() < QApplication::startDragDistance())
            return QPushButton::mouseMoveEvent(event);
        setDown(false);
        auto *data = new QMimeData;
        data->setData(kShapeMime, objectName().toUtf8());
        auto *drag = new QDrag(this);
        drag->setMimeData(data);
        drag->setPixmap(icon().pixmap(iconSize()));
        drag->exec(Qt::CopyAction);
    }

private:
    Paths picture_;
    QPoint from_;
};

class Shapes : public QWidget {
public:
    explicit Shapes(Editor &editor) : editor_(editor) {
        auto *column = new QVBoxLayout(this);
        column->setContentsMargins(4, 4, 4, 4);
        auto *buttons = new QGridLayout;
        column->addLayout(buttons);
        struct Kind {
            const char *name, *label;
            Paths picture;
            void (Shapes::*add)();
        };
        const Json hexagon = options_of({{"x", 0}, {"y", 0}, {"width", 2}, {"height", 2}, {"sides", 6}});
        const Json wheel = options_of({{"x", 0}, {"y", 0}, {"teeth", 12}, {"module", 1}, {"pressureAngle", 25}, {"bore", 3}});
        const Kind kinds[] = {{"rectangle", "Rectangle", {rectangle_path(0, 0, 3, 2)}, &Shapes::rectangle},
                              {"ellipse", "Ellipse", {ellipse_path(0, 0, 3, 2)}, &Shapes::ellipse},
                              {"line", "Diagonal line", {Path{{0, 0}, {3, 2}}}, &Shapes::line},
                              {"polygon", "Polygon", polygon_paths(hexagon), &Shapes::polygon},
                              {"gear", "Gear", gear_paths(wheel), &Shapes::gear}};
        int place = 0;
        for (const auto &kind : kinds) {
            auto *button = new ShapeButton(kind.name, kind.label, kind.picture);
            buttons->addWidget(button, place / 2, place % 2);
            ++place;
            connect(button, &QPushButton::clicked, &editor, [this, add = kind.add] { editor_.act([&] { (this->*add)(); }); });
        }
        auto *fields = new FieldGrid;
        column->addLayout(fields);
        fields->add("X", number_field("shapeX", -2000, 2000, 20, 3, 1, "mm"));
        fields->add("Y", number_field("shapeY", -2000, 2000, 20, 3, 1, "mm"));
        fields->add("Width", width_ = number_field("shapeW", .01, 2000, 60, 3, 1, "mm"));
        fields->add("Height", height_ = number_field("shapeH", .01, 2000, 30, 3, 1, "mm"));
        auto *row = new QHBoxLayout;
        column->addLayout(row);
        row->addWidget(move_ = push("move", "Move to X / Y", &editor, [this] {
                           editor_.act([&] {
                               const ShapeBox to = shape_box(editor_);
                               const size_t index = selected_object(editor_);
                               const Box box = editor_.document().bounds(index);
                               editor_.document().move(index, to.x - box[0], to.y - box[1]);
                           });
                       }));
        row->addWidget(scale_ = push("scale", "Resize to W / H", &editor, [this] {
                           editor_.act([&] {
                               const ShapeBox to = shape_box(editor_);
                               const size_t index = selected_object(editor_);
                               const Box box = editor_.document().bounds(index);
                               editor_.document().place(index, {box[0], box[1], box[0] + to.width, box[1] + to.height});
                           });
                       }));
        column->addWidget(hint("Drag objects to move them; drag handles to resize. Shift-click adds to the selection. Escape cancels a drag."));
        connect(&editor, &Editor::selection_changed, this, [this] {
            for (QPushButton *button : {move_, scale_}) button->setEnabled(editor_.selected() >= 0);
        });
        connect(&editor.canvas(), &Canvas::shape_dropped, this, [this](const QString &shape, double x, double y) {
            auto *button = dynamic_cast<ShapeButton *>(findChild<QPushButton *>(shape));  // what is dropped may name any button
            if (!button) return;
            const Document &document = editor_.document();
            const bool gear = shape == "gear";
            const double size = gear ? value("gearDiameter") : 0, w = gear ? size : width_->value(), h = gear ? size : height_->value();
            const auto hundredth = [](double v) { return std::round(v * 100) / 100; };
            const double left = hundredth(std::max(0.0, std::min(document.number("width") - w, x)));
            const double bottom = hundredth(std::max(0.0, std::min(document.number("height") - h, y)));
            findChild<QDoubleSpinBox *>("shapeX")->setValue(left);
            findChild<QDoubleSpinBox *>("shapeY")->setValue(bottom);
            button->click();
        });
    }

    // The settings below the shapes, in a section of their own.
    QWidget *settings() {
        auto *panel = settings_ = new QWidget;
        auto *column = new QVBoxLayout(panel);
        column->setContentsMargins(4, 4, 4, 4);
        auto *fields = new FieldGrid;
        column->addLayout(fields);
        const auto field = [&](const char *kind, const char *key, const QString &label, QDoubleSpinBox *box) {
            fields->add(label, box);
            fields_.push_back({kind, key, box});
            connect(box, &QDoubleSpinBox::valueChanged, &editor_, [this, kind, key](double given) {
                size();
                if (!showing_) change(kind, key, given);
            });
        };
        field("polygon", "sides", "Polygon sides", number_field("polygonSides", 3, 128, 6, 0));
        field("", "rotation", "Rotation", number_field("shapeRotation", -360, 360, 0, 2, 1, "°"));
        QDoubleSpinBox *diameter = fields->add("Outside diameter", number_field("gearDiameter", 0, 1e6, 44, 3, 1, "mm"));
        diameter->setReadOnly(true);
        diameter->setButtonSymbols(QAbstractSpinBox::NoButtons);
        diameter->setFocusPolicy(Qt::ClickFocus);
        field("gear", "teeth", "Gear teeth", number_field("gearTeeth", 6, 200, 20, 0));
        field("gear", "module", "Module", number_field("gearModule", .1, 50, 2, 3, .1, "mm"));
        field("polygon", "bore", "Polygon centre hole", number_field("polygonBore", 0, 2000, 0, 3, .1, "mm"));
        field("gear", "pressureAngle", "Pressure angle", number_field("gearPressure", 14.5, 25, 20, 2, .5, "°"));
        field("gear", "backlash", "Tooth thinning", number_field("gearBacklash", 0, 10, 0, 3, .01, "mm"));
        field("gear", "bore", "Gear centre hole", number_field("gearBore", 0, 2000, 8, 3, .1, "mm"));
        column->addWidget(hint(
            "Polygon uses Width/Height. Involute spur gears: use matching module and pressure angle for a pair. "
            "Centre distance = module × (teeth A + teeth B) / 2. "
            "Tooth thinning is per gear at the pitch circle; pair thinning adds to backlash. Hole cuts first. "
            "Select a gear to edit its teeth/module directly. Gear "
            "drag-resizing is locked to preserve tooth geometry. Use Outside/Inside profile CAM for cutter or kerf compensation. Line mode follows the contour "
            "directly. Physical gear meshing still needs testing."));
        connect(&editor_, &Editor::selection_changed, this, [this] { show(); });
        return panel;
    }

private:
    double value(const char *name) const { return settings_->findChild<QDoubleSpinBox *>(name)->value(); }
    void add(const char *name, const Path &path) {
        Json object = Json::object();
        object["name"] = name;
        object["paths"] = write_paths({path});
        editor_.select({editor_.document().add_object(std::move(object))});
    }
    void rectangle() {
        const ShapeBox box = shape_box(editor_);
        add("Rectangle", rectangle_path(box.x, box.y, box.width, box.height));
    }
    void ellipse() {
        const ShapeBox box = shape_box(editor_);
        add("Ellipse", ellipse_path(box.x, box.y, box.width, box.height));
    }
    void line() {
        const ShapeBox box = shape_box(editor_);
        add("Line", {{box.x, box.y}, {box.x + box.width, box.y + box.height}});
    }
    void polygon() {
        const ShapeBox box = shape_box(editor_);
        Json more = Json::object();
        more["polygon"] = options_of({{"x", box.x},
                                      {"y", box.y},
                                      {"width", box.width},
                                      {"height", box.height},
                                      {"sides", value("polygonSides")},
                                      {"bore", value("polygonBore")},
                                      {"rotation", value("shapeRotation")}});
        add_generated(editor_, number_words(value("polygonSides")) + "-sided polygon", write_paths(polygon_paths(more.at("polygon"))), more);
    }
    void gear() {
        const ShapeBox box = shape_box(editor_);
        Json more = Json::object();
        more["gear"] = options_of({{"x", box.x},
                                   {"y", box.y},
                                   {"teeth", value("gearTeeth")},
                                   {"module", value("gearModule")},
                                   {"pressureAngle", value("gearPressure")},
                                   {"backlash", value("gearBacklash")},
                                   {"bore", value("gearBore")},
                                   {"rotation", value("shapeRotation")}});
        add_generated(editor_, kGearName + number_words(value("gearTeeth")) + " teeth", write_paths(gear_paths(more.at("gear"))), more);
        editor_.say("Involute gear added. Use matching module and pressure angle for the mating gear. Cutting requires cutter/kerf compensation in CAM.");
    }

    Json definition() const {
        try {
            return editor_.selected() < 0 ? Json() : shape_definition(editor_.document().objects().at(static_cast<size_t>(editor_.selected())));
        } catch (const std::exception &) {  // its outline was changed by hand: it has no settings any more
            return Json();
        }
    }
    void size() { settings_->findChild<QDoubleSpinBox *>("gearDiameter")->setValue(value("gearModule") * (value("gearTeeth") + 2)); }
    void show() {
        const Json shape = definition();
        if (shape.is_null()) return;
        showing_ = true;
        for (const Setting &each : fields_)
            if (!*each.kind || shape.at("kind") == Json(each.kind)) {
                const double now = as_number(shape.at("options"), each.key);
                each.box->setValue(std::isfinite(now) ? now : each.key == std::string("pressureAngle") ? 20 : 0);
            }
        showing_ = false;
    }
    void change(const char *kind, const char *key, double given) {
        const Json shape = definition();
        if (shape.is_null() || (*kind && shape.at("kind") != Json(kind))) return;
        const bool done = editor_.act([&] {
            const size_t index = selected_object(editor_);
            const Document &document = editor_.document();
            Json changes = Json::object();
            changes[key] = number_json(given);
            replace_object(editor_, index, regenerated(document.objects().at(index), changes, document.number("width"), document.number("height")));
        });
        if (done) editor_.say("Selected shape updated. Generate a new toolpath preview before exporting or running.");
    }

    struct Setting {
        const char *kind, *key;
        QDoubleSpinBox *box;
    };
    Editor &editor_;
    std::vector<Setting> fields_;
    QWidget *settings_ = nullptr;
    QDoubleSpinBox *width_, *height_;
    QPushButton *move_, *scale_;
    bool showing_ = false;
};

}  // namespace

void add_shapes(Editor &editor) {
    auto *panel = new Shapes(editor);
    editor.add_section(Tab::Design, "Shapes", panel);
    editor.add_section(Tab::Design, "Polygon and gear settings", panel->settings(), false);
}

}  // namespace desktop
}  // namespace kerfkite
