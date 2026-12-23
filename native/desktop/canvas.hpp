// The drawing on its stock: shapes, the chosen one, and the toolpath of the last preview.
#ifndef KERFKITE_DESKTOP_CANVAS_HPP
#define KERFKITE_DESKTOP_CANVAS_HPP

#include <QPainterPath>
#include <QWidget>
#include <vector>

#include "document.hpp"

namespace kerfkite {
namespace desktop {

class Canvas : public QWidget {
    Q_OBJECT
public:
    explicit Canvas(Document &document, QWidget *parent = nullptr);

    void refresh();  // the document has changed
    void select(int index);
    int selected() const { return selected_; }
    void show_toolpath(const Json &segments);  // null: none
    void show_machine(const Json &position);   // work X and Y, or null
    void fit();
    QPointF to_screen(double x, double y) const;
    QSize minimumSizeHint() const override { return {320, 240}; }

signals:
    void picked(int index);
    void moved(double dx, double dy);  // the chosen object was dragged so far, in mm
    void pointed(double x, double y);

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;

private:
    QPointF to_world(const QPointF &at) const;

    struct Drawn {
        QPainterPath path;
        QColor color;
        bool visible, output;
    };
    Document &document_;
    std::vector<Drawn> shapes_;
    QPainterPath cuts_;
    std::vector<QPointF> machine_;  // none or one
    int selected_ = -1;
    double scale_ = 1;
    QPointF origin_;  // where work X0 Y0 is on the screen
    bool fitted_ = true;
    enum class Drag { None, Object, View } drag_ = Drag::None;
    QPointF from_, by_;
};

}  // namespace desktop
}  // namespace kerfkite

#endif
