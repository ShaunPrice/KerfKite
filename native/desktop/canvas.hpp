// The drawing on its stock: shapes, the chosen ones, and the toolpath of the last preview. Other parts paint over it
// with overlays and take the mouse with a tool.
#ifndef KERFKITE_DESKTOP_CANVAS_HPP
#define KERFKITE_DESKTOP_CANVAS_HPP

#include <QPainterPath>
#include <QWidget>
#include <functional>
#include <vector>

#include "document.hpp"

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
    virtual bool key(Canvas &, QKeyEvent *) { return false; }  // Escape ends the tool when it returns false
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

signals:
    void picked(int index);
    void moved(double dx, double dy);  // the chosen objects were dragged so far, in mm
    void pointed(double x, double y);

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void keyPressEvent(QKeyEvent *) override;

private:
    bool chosen(size_t index) const;

    struct Drawn {
        QPainterPath path;
        QColor color;
        bool visible, output;
    };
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
    bool fitted_ = true;
    enum class Drag { None, Object, View } drag_ = Drag::None;
    QPointF from_, by_;
};

}  // namespace desktop
}  // namespace kerfkite

#endif
