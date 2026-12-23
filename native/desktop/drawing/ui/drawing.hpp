// What the drawing's panels share, and what other parts need of them: the box new artwork is laid in, and artwork
// added, combined and offset as the web editor does it.
#ifndef KERFKITE_DESKTOP_DRAWING_UI_HPP
#define KERFKITE_DESKTOP_DRAWING_UI_HPP

#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QLabel>

#include "../../editor.hpp"
#include "../../form.hpp"
#include "../core/geometry.hpp"

namespace kerfkite {
namespace desktop {

// X, Y, Width and Height of the Shapes section.
struct ShapeBox {
    double x, y, width, height;
};
ShapeBox shape_box(Editor &editor);
void set_shape_box(Editor &editor, const Box &box);

// Adds and chooses an object that has to lie on the bed. Call it inside Editor::act. `more` holds its other members.
void add_generated(Editor &editor, const std::string &name, Json paths, Json more = Json::object());
// /api/geometry on the closed contours of these objects: "union", "difference" of the first and the others,
// "intersection" or "offset". `done` runs inside Editor::act, unless the drawing changed meanwhile.
void combine_geometry(Editor &editor, const char *action, const Json &objects, double distance, const std::function<void(Json paths)> &done);
// Replaces an object, one step to undo.
void replace_object(Editor &editor, size_t index, Json object);
size_t selected_object(Editor &editor);  // throws when there is none

// Fields two to a row, each under its name.
class FieldGrid : public QGridLayout {
public:
    FieldGrid();
    template <class T>
    T *add(const QString &label, T *field) {
        place(label, field);
        return field;
    }

private:
    void place(const QString &label, QWidget *field);
    int cell_ = 0;
};

// ---- the sections, each in a file of its own
void add_shapes(Editor &editor);
void add_line_editing(Editor &editor);
void add_arranging(Editor &editor);
void add_geometry_editing(Editor &editor);
void add_properties(Editor &editor);
void add_layers(Editor &editor);
void add_objects(Editor &editor);
void add_drilling(Editor &editor);

}  // namespace desktop
}  // namespace kerfkite

#endif
