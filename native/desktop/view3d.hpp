// A turning view of solids, surfaces and toolpaths. It draws with its own depth buffer on the processor, so that it
// works without a graphics card and looks the same everywhere. Millimetres, Z up.
#ifndef KERFKITE_DESKTOP_VIEW3D_HPP
#define KERFKITE_DESKTOP_VIEW3D_HPP

#include <QImage>
#include <QVector3D>
#include <QWidget>
#include <array>
#include <functional>
#include <vector>

namespace kerfkite {
namespace desktop {

struct Mesh3D {
    std::vector<QVector3D> points;
    std::vector<std::array<int, 3>> triangles;  // counter-clockwise from outside
    std::vector<int> groups;                    // of each triangle, told by picked(); may be empty
    QColor color = QColor("#8fb4c4");
    bool edges = false;  // the edges where the surface turns by more than 30 degrees
};

struct Lines3D {
    std::vector<QVector3D> points;  // two for each line
    QColor color = QColor("#176a9a");
    bool in_front = false;  // drawn over what hides it
};

struct Hit3D {
    int mesh = -1, triangle = -1, group = -1;
    QVector3D at;
};

class View3D : public QWidget {
    Q_OBJECT
public:
    enum class View { Iso, Top, Bottom, Front, Back, Left, Right };
    explicit View3D(QWidget *parent = nullptr);
    void show(std::vector<Mesh3D> meshes, std::vector<Lines3D> lines);  // keeps the camera
    using QWidget::show;
    void clear() { show({}, {}); }
    void highlight(int mesh, int group);  // -1: none
    void face(View view);                 // keeps how near it is
    void look(View view);                 // and fits
    void turn(double yaw, double pitch);  // degrees
    void zoom(double factor);
    void pan(double dx, double dy);  // pixels
    void fit();
    void set_perspective(bool on);
    struct Camera {
        double yaw, pitch, zoom;  // degrees, and 1 where the view is fitted
        QPointF shift;            // pixels
    };
    Camera camera() const;
    void set_camera(const Camera &camera);
    Hit3D hit(const QPointF &at) const;
    QPointF to_screen(const QVector3D &point) const;
    QImage picture(const QSize &size);
    QSize minimumSizeHint() const override { return {240, 180}; }
    void set_caption(const QString &text);  // in a corner, or what an empty view says

signals:
    void picked(const kerfkite::desktop::Hit3D &hit);  // a click that did not turn the view; hit.mesh is -1 beside everything

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void keyPressEvent(QKeyEvent *) override;

private:
    struct Eye;
    Eye eye(double ratio = 1) const;                  // ratio: the picture's pixels for one of the window's
    QVector3D project(const QVector3D &point) const;  // screen x and y, and depth: larger is nearer
    void zoom_at(double factor, const QPointF &at);   // what is under this point stays there
    void bounds();
    double fitted_scale() const;
    void render();

    std::vector<Mesh3D> meshes_;
    std::vector<Lines3D> lines_;
    std::vector<std::vector<QVector3D>> feature_edges_, normals_;  // of each mesh
    QVector3D low_, high_, centre_;
    double yaw_ = -45, pitch_ = 35, scale_ = 1;
    QPointF shift_;
    bool perspective_ = false, fitted_ = true, dirty_ = true, turned_ = false;
    int lit_mesh_ = -1, lit_group_ = -1;
    QImage image_;
    std::vector<float> depth_;
    QPointF from_;
    QString caption_;
};

}  // namespace desktop
}  // namespace kerfkite

#endif
