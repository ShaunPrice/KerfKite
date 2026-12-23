// The drawing: the work area, the design's objects in their layers' colours, and the toolpath preview, in
// millimetres with Y upward as on the machine. The wheel zooms about the cursor; the middle or right button, or
// the left button with Space held, pans; a left click selects the object whose line is nearest, within a few
// pixels.
#ifndef KERFKITE_EDITOR_CANVAS_HPP
#define KERFKITE_EDITOR_CANVAS_HPP

#include <QPointF>
#include <QWidget>

#include <optional>
#include <vector>

#include "document.hpp"

namespace kerfkite::editor {

struct PreviewSegment {
    double x0, y0, x1, y1;
};

class Canvas : public QWidget {
    Q_OBJECT
public:
    explicit Canvas(QWidget *parent = nullptr);

    void set_document(const Document *document);  // after any change to the design
    void set_selected(int index);
    int selected() const { return selected_; }
    void set_preview(std::vector<PreviewSegment> segments);
    void clear_preview();
    void set_show_preview(bool show);
    void fit();

    QPointF to_world(QPointF screen) const;
    QPointF to_screen(QPointF world) const;
    int hit(QPointF screen) const;  // the object under a screen point, or -1

signals:
    void selection_changed(int index);
    void cursor_moved(double x, double y);

protected:
    void paintEvent(QPaintEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    struct Shape {
        std::vector<Path> paths;
        size_t layer = 0;
        bool output = true;
    };

    const Document *document_ = nullptr;
    std::vector<Shape> shapes_;
    std::vector<Layer> layers_;
    std::array<double, 2> area_{750, 400};
    std::vector<PreviewSegment> preview_;
    bool show_preview_ = true;
    int selected_ = -1;

    double scale_ = 1;          // pixels per millimetre
    QPointF origin_{40, 400};   // the screen position of X0 Y0
    bool fitted_ = false;
    bool space_ = false;
    std::optional<QPointF> pan_from_;
};

}  // namespace kerfkite::editor

#endif
