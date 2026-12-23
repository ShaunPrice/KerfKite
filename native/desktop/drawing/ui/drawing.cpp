#include "drawing.hpp"

#include <algorithm>

#include "../../canvas.hpp"
#include "../core/rotation.hpp"
#include "../core/shapes.hpp"
#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {

namespace {

const char *const kBoxFields[] = {"shapeX", "shapeY", "shapeW", "shapeH"};
QDoubleSpinBox *field(Editor &editor, const char *name) { return editor.window()->findChild<QDoubleSpinBox *>(name); }

}  // namespace

ShapeBox shape_box(Editor &editor) {
    double v[4];
    for (size_t i = 0; i < 4; ++i) v[i] = field(editor, kBoxFields[i])->value();
    return {v[0], v[1], v[2], v[3]};
}

void set_shape_box(Editor &editor, const Box &box) {
    const double v[] = {box[0], box[1], box[2] - box[0], box[3] - box[1]};
    for (size_t i = 0; i < 4; ++i) field(editor, kBoxFields[i])->setValue(v[i]);
}

void add_generated(Editor &editor, const std::string &name, Json paths, Json more) {
    Document &document = editor.document();
    const Box box = bounds(paths);
    if (box[0] < 0 || box[1] < 0 || box[2] > document.number("width") || box[3] > document.number("height"))
        throw ValueError("Shape exceeds the work area; reduce its size or change X/Y");
    more["name"] = name;
    more["paths"] = std::move(paths);
    editor.select({document.add_object(std::move(more))});
}

void combine_geometry(Editor &editor, const char *action, const Json &objects, double distance, const std::function<void(Json)> &done) {
    Json request = Json::object(), given = Json::array();
    for (const Json &object : objects) {
        Json one = Json::object();
        one["paths"] = object.at("paths");
        given.push_back(std::move(one));
    }
    request["action"] = action;
    request["objects"] = std::move(given);
    request["distance"] = distance;
    const unsigned long long revision = editor.document().revision();
    editor.workstation().ask("POST", "/api/geometry", request, [&editor, revision, done](const Json &answer) {
        if (!answer.contains("paths")) return editor.say(text(string_of(answer, "error")), true);
        if (revision != editor.document().revision()) return editor.say("The drawing changed meanwhile. Try again.", true);
        editor.act([&] { done(answer.at("paths")); });
    });
}

void replace_object(Editor &editor, size_t index, Json object) {
    editor.document().edit([&](Document::Parts &parts) { parts.objects.at(index) = std::move(object); });
}

size_t selected_object(Editor &editor) {
    if (editor.selected() < 0) throw ValueError("Select an object");
    return static_cast<size_t>(editor.selected());
}

FieldGrid::FieldGrid() {
    setContentsMargins(0, 0, 0, 0);
    setHorizontalSpacing(8);
    setVerticalSpacing(2);
    setColumnStretch(0, 1);
    setColumnStretch(1, 1);
}

void FieldGrid::place(const QString &label, QWidget *field) {
    auto *name = new QLabel(label);
    name->setBuddy(field);
    name->setWordWrap(true);
    field->setAccessibleName(label);
    field->setMinimumWidth(60);
    const int row = cell_ / 2 * 2, column = cell_ % 2;
    addWidget(name, row, column, Qt::AlignBottom);
    addWidget(field, row + 1, column);
    ++cell_;
}

void add_drawing(Editor &editor) {
    add_shapes(editor);
    add_line_editing(editor);
    add_arranging(editor);
    add_geometry_editing(editor);
    add_properties(editor);
    add_layers(editor);
    add_objects(editor);
    add_drilling(editor);

    // What the pointer did on the canvas.
    Canvas *canvas = &editor.canvas();
    const auto fresh = [&editor](const char *words) { editor.say(QString(words) + " Generate a new toolpath preview."); };
    QObject::connect(canvas, &Canvas::said, &editor, [&editor](const QString &text, bool error) { editor.say(text, error); });
    QObject::connect(canvas, &Canvas::moved, &editor, [&editor](double dx, double dy) {
        const bool done = editor.act([&] {
            std::vector<Shift> shifts;
            for (const size_t index : with_groups(editor.document().objects(), editor.selection())) shifts.push_back({index, dx, dy});
            editor.document().edit([&](Document::Parts &parts) { shift_objects(parts.objects, shifts); });
        });
        if (done) set_shape_box(editor, editor.document().bounds(selected_object(editor)));
    });
    QObject::connect(canvas, &Canvas::resized, &editor, [&editor](double sx, double sy, double dx, double dy) {
        const bool done = editor.act([&] {
            const size_t index = selected_object(editor);
            editor.document().edit([&](Document::Parts &parts) { transform(parts.objects.at(index).at("paths"), {sx, 0, 0, sy, dx, dy}); });
        });
        if (done) set_shape_box(editor, editor.document().bounds(selected_object(editor)));
    });
    QObject::connect(canvas, &Canvas::turned, &editor, [&editor, fresh](double radians) {
        const bool done = editor.act([&] {
            const size_t index = selected_object(editor);
            const Document &document = editor.document();
            replace_object(editor, index, rotated(document.objects().at(index), radians, document.number("width"), document.number("height")));
        });
        if (done) fresh("Rotation applied.");
    });
    QObject::connect(canvas, &Canvas::pivot_moved, &editor, [&editor](double x, double y) {
        const bool done = editor.act([&] {
            const size_t index = selected_object(editor);
            Json object = editor.document().objects().at(index);
            object["rotationPivot"] = relative_pivot(object.at("paths"), {x, y});
            replace_object(editor, index, std::move(object));
        });
        if (done) editor.say("Rotation pivot saved.");
    });
    QObject::connect(canvas, &Canvas::pivot_reset, &editor, [&editor] {
        editor.act([&] {
            const size_t index = selected_object(editor);
            Json object = editor.document().objects().at(index);
            object.erase("rotationPivot");
            replace_object(editor, index, std::move(object));
        });
    });
    QObject::connect(canvas, &Canvas::opened, &editor, [&editor] { editor.show_section("Object properties"); });
}

}  // namespace desktop
}  // namespace kerfkite
