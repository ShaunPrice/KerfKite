// The drawing on its stock: shapes, the chosen ones with their handles, and the toolpath of the last preview. Other
// parts paint over it with overlays and take the mouse with a tool.
//
// The canvas changes nothing: a drag shows what it would do, and a signal tells it once when the button is let go. What
// stands still is kept as a picture meanwhile, so that a drag stays smooth in a drawing of 100,000 points.
#ifndef KERFKITE_DESKTOP_CANVAS_HPP
#define KERFKITE_DESKTOP_CANVAS_HPP

#include <QPixmap>
#include <QPolygonF>
#include <QTransform>
#include <QWidget>
#include <functional>
#include <vector>

#include "document.hpp"
#include "drawing/core/layout.hpp"

namespace kerfkite {
namespace desktop {

class Canvas;

// Takes the mouse and the keys from the ordinary picking and dragging while it is the canvas's tool. Points are in
// work millimetres. A handler that returns false leaves the event to the canvas.
class CanvasTool {
public:
    virtual ~CanvasTool() = default;
    virtual bool press(Canvas &, QPointF, QMouseEvent *) { return false; }
    virtual bool move(Canvas &, QPointF, QMouseEvent *) { return false; }
    virtual bool release(Canvas &, QPointF, QMouseEvent *) { return false; }
    virtual bool double_click(Canvas &, QPointF, QMouseEvent *) { return false; }
    // Escape ends the tool when it returns false. The window hears Escape either way: it also stops the machine.
    virtual bool key(Canvas &, QKeyEvent *) { return false; }
    virtual void paint(QPainter &, const Canvas &) {}          // on the screen, over everything
    virtual void ended() {}                                    // another tool took its place, or it was cancelled
};

class Canvas : public QWidget {
    Q_OBJECT
public:
    explicit Canvas(Document &document, QWidget *parent = nullptr);

    void refresh();  // the document has changed
    void select(int index);
    void select(std::vector<size_t> indexes);  // the last one has the handles
    int selected() const { return selection_.empty() ? -1 : static_cast<int>(selection_.back()); }
    const std::vector<size_t> &selection() const { return selection_; }
    void show_toolpath(const Json &segments);  // null: none
    void show_preview(const Json &preview);    // an answer of /api/generate, or null: its segments, powers and drill holes
    void show_progress(double share);          // the preview up to this share of its cutting, 0 to 1
    void show_object(size_t index, const Json &paths);  // in place of its own until the next refresh(), for a tool's drag
    void show_machine(const Json &position);   // work X and Y, or null
    void fit();
    void fit_box(const Box &box);
    QPointF to_screen(double x, double y) const;
    QPointF to_world(const QPointF &at) const;
    double scale() const { return scale_; }  // pixels for a millimetre
    QSize minimumSizeHint() const override { return {320, 240}; }

    // Painted over the drawing, in the order they were added. to_screen() gives the place of a point.
    void add_overlay(std::function<void(QPainter &, const Canvas &)> paint);
    void set_tool(CanvasTool *tool);  // not owned; null: picking and dragging
    CanvasTool *tool() const { return tool_; }
    // Where a point goes by the project's snapping: a visible vertex within 8 pixels, or the grid.
    Point snap(const Point &point, const std::vector<size_t> &without = {}) const;

signals:
    void picked(int index);
    void opened(int index);            // double-clicked
    void moved(double dx, double dy);  // the chosen objects and their layout groups were dragged so far, in mm
    void resized(double scale_x, double scale_y, double dx, double dy);  // selected(): x' = x scale_x + dx
    void turned(double radians);                                         // selected(), about its pivot
    void pivot_moved(double x, double y);
    void pivot_reset();
    void shape_dropped(const QString &shape, double x, double y);  // kShapeMime was let go over the drawing
    void pointed(double x, double y);
    void said(const QString &text, bool error);  // for the message line

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void focusOutEvent(QFocusEvent *) override;
    void changeEvent(QEvent *) override;
    void dragEnterEvent(QDragEnterEvent *) override;
    void dragLeaveEvent(QDragLeaveEvent *) override;
    void dropEvent(QDropEvent *) override;

private:
    struct Drawn {
        std::vector<QPolygonF> lines;
        Box box;
        QColor color;
        bool visible, output;
        size_t points;
    };
    // What a press takes hold of. A resize handle also has its sides.
    enum class Drag { None, Object, View, Resize, Turn, Pivot };
    struct Handle {
        Drag drag = Drag::None;
        int x = 0, y = 0;  // -1 left or bottom, 1 right or top
        QPointF at;        // on the screen
    };

    bool chosen(size_t index) const;
    static void set_lines(Drawn &shape, const Json &paths);
    void selection_changed();
    void paint_still(QPainter &) const;
    void paint_shape(QPainter &, size_t index, const QTransform &moved) const;
    void paint_selection(QPainter &) const;
    void repaint_all();  // the still picture too
    QTransform view() const { return {scale_, 0, 0, -scale_, origin_.x(), origin_.y()}; }
    std::vector<Handle> handles() const;
    Handle handle_at(const QPointF &at) const;
    void begin(const Handle &handle, const QPointF &world);
    void drag_to(const Point &world, Qt::KeyboardModifiers keys);
    void cancel_drag();

    Document &document_;
    std::vector<Drawn> shapes_;
    struct Cut {
        QLineF line;
        int strength;  // 0 to 10, of the set power
    };
    std::vector<Cut> cuts_;
    std::vector<std::array<double, 3>> holes_;
    double progress_ = 1;
    std::vector<QPointF> machine_;  // none or one
    std::vector<size_t> selection_;
    std::vector<std::function<void(QPainter &, const Canvas &)>> overlays_;
    CanvasTool *tool_ = nullptr;
    double scale_ = 1;
    QPointF origin_;  // where work X0 Y0 is on the screen
    bool fitted_ = true, over_ = false;
    QPixmap still_;  // everything but what is dragged
    bool stale_ = true;

    // Of the object with the handles, and the box of its layout group when it has one.
    Point pivot_{};
    bool turns_ = false, grouped_ = false;
    Box group_{};

    // The drag under way.
    Drag drag_ = Drag::None;
    QPointF from_;
    bool begun_ = false, refused_ = false;
    Handle held_;
    std::vector<size_t> live_;  // the objects drawn apart from the still picture, and how they are moved
    QTransform moved_;
    Point start_{}, anchor_{}, by_{};
    double turn_ = 0;
    Box box_{};
    SnapPoints vertices_;
};

// The data of a shape button dragged onto the drawing: its name.
constexpr const char *kShapeMime = "application/x-cnc-shape";

}  // namespace desktop
}  // namespace kerfkite

#endif
