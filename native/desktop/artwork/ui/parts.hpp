// What the artwork part's panels share.
#ifndef KERFKITE_DESKTOP_ARTWORK_PARTS_HPP
#define KERFKITE_DESKTOP_ARTWORK_PARTS_HPP

#include <QImage>
#include <QPainterPath>
#include <QWidget>
#include <functional>

#include "../../editor.hpp"
#include "../core/outline.hpp"
#include "../core/raster.hpp"

class QFormLayout;

namespace kerfkite {
namespace desktop {
namespace artwork {

// Where new artwork goes and how large it is: the fields shapeX, shapeY, shapeW and shapeH of the Design tab, found by
// their names. Without such a field, what was last set here.
struct Frame {
    double x, y, width, height;
};
Frame frame(Editor &editor);
void move_frame(Editor &editor, double x, double y);
// The value of another panel's field: a number, or the data of a choice.
double field_number(Editor &editor, const char *name, double fallback);
QString field_choice(Editor &editor, const char *name, const QString &fallback);

// The layer new objects go on: the editor's property "active_layer", which the layers panel sets, while there is such a
// layer; otherwise the Default one.
std::string active_layer(Editor &editor);
// Adds objects as one step to undo and selects the last; for use within Editor::act. With `laser`, the drawing is set to
// laser lines.
void add_objects(Editor &editor, std::vector<Json> objects, bool laser = false);
void check_in_bed(Editor &editor, const Outlines &paths);  // throws when they reach beyond the work area
void check_room(Editor &editor, const std::vector<Json> &objects, const char *refusal);  // for 3000 paths and 100000 points
std::string new_id();  // for a template of the operator's

// Asks for a file to open or to save; empty when it was not chosen.
QString ask_open(Editor &editor, const QString &title, const QString &filter);
QString ask_save(Editor &editor, const QString &title, const QString &name, const QString &filter);

Pixels pixels_of(const QImage &image);
QImage image_of(const Pixels &pixels);
QImage read_image(const QString &file);  // up to 8 MB and 40 megapixels, turned as the camera held it; throws ValueError
QPainterPath drawn(const Outlines &paths);

// A picture and an outline over it, fitted into a white box with its proportions; Y is up in the outline's own units
// unless there is a picture, whose pixels are then the units.
class Proof : public QWidget {
    Q_OBJECT
public:
    explicit Proof(const char *name, const QString &about, int height, QWidget *parent = nullptr);
    void show_image(QImage image);
    void show_outline(QPainterPath path, const QRectF &view, bool filled);  // the view in the path's units, Y down
    void show_over(QPainterPath path);                                      // over the picture
    void clear();
    bool empty() const { return image_.isNull() && path_.isEmpty(); }
    QSize sizeHint() const override { return {200, height_}; }
    QSize minimumSizeHint() const override { return {80, height_}; }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    QImage image_;
    QPainterPath path_;
    QRectF view_;
    bool filled_ = false;
    int height_;
};

// A panel that is as high as its contents are at the width it has: the tab scrolls, nothing in it is squeezed.
class Panel : public QWidget {
public:
    using QWidget::QWidget;

protected:
    bool event(QEvent *event) override;
};

// Fields one under the other, each with its label.
class Fields : public QWidget {
public:
    explicit Fields(QWidget *parent = nullptr);
    void add(const QString &label, QWidget *field);

private:
    QFormLayout *form_;
};

}  // namespace artwork
}  // namespace desktop
}  // namespace kerfkite

#endif
