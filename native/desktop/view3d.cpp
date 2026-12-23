#include "view3d.hpp"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>

namespace kerfkite {
namespace desktop {

namespace {
constexpr double kDegrees = 3.14159265358979323846 / 180;
constexpr float kNothing = -std::numeric_limits<float>::infinity();

QVector3D normal_of(const Mesh3D &mesh, const std::array<int, 3> &t) {
    const QVector3D &a = mesh.points[static_cast<size_t>(t[0])], &b = mesh.points[static_cast<size_t>(t[1])], &c = mesh.points[static_cast<size_t>(t[2])];
    return QVector3D::crossProduct(b - a, c - a).normalized();
}
}  // namespace

View3D::View3D(QWidget *parent) : QWidget(parent) {
    setFocusPolicy(Qt::StrongFocus);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setMinimumHeight(220);
    setAccessibleName("3D view. Drag to turn, right-drag to move, scroll to zoom.");
}

void View3D::show(std::vector<Mesh3D> meshes, std::vector<Lines3D> lines) {
    const bool was_empty = meshes_.empty() && lines_.empty();
    meshes_ = std::move(meshes);
    lines_ = std::move(lines);
    feature_edges_.assign(meshes_.size(), {});
    for (size_t m = 0; m < meshes_.size(); ++m) {
        const Mesh3D &mesh = meshes_[m];
        if (!mesh.edges) continue;
        std::map<std::pair<int, int>, QVector3D> open;
        const auto keep = [&](int a, int b) {
            feature_edges_[m].push_back(mesh.points[static_cast<size_t>(a)]);
            feature_edges_[m].push_back(mesh.points[static_cast<size_t>(b)]);
        };
        for (const auto &t : mesh.triangles) {
            const QVector3D normal = normal_of(mesh, t);
            for (int i = 0; i < 3; ++i) {
                const int a = t[static_cast<size_t>(i)], b = t[static_cast<size_t>((i + 1) % 3)];
                const auto other = open.find({b, a});
                if (other == open.end()) open[{a, b}] = normal;
                else {
                    if (QVector3D::dotProduct(other->second, normal) < 0.866f) keep(a, b);
                    open.erase(other);
                }
            }
        }
        for (const auto &edge : open) keep(edge.first.first, edge.first.second);
    }
    bounds();
    if (was_empty || fitted_) fit();
    dirty_ = true;
    update();
}

void View3D::bounds() {
    const float far = std::numeric_limits<float>::max();
    low_ = QVector3D(far, far, far);
    high_ = -low_;
    const auto take = [this](const QVector3D &p) {
        for (int i = 0; i < 3; ++i) low_[i] = std::min(low_[i], p[i]), high_[i] = std::max(high_[i], p[i]);
    };
    for (const Mesh3D &mesh : meshes_)
        for (const QVector3D &p : mesh.points) take(p);
    for (const Lines3D &lines : lines_)
        for (const QVector3D &p : lines.points) take(p);
    if (low_.x() > high_.x()) low_ = high_ = QVector3D();
    centre_ = (low_ + high_) / 2;
}

void View3D::highlight(int mesh, int group) {
    lit_mesh_ = mesh;
    lit_group_ = group;
    dirty_ = true;
    update();
}

void View3D::look(View view) {
    static const std::map<View, std::pair<double, double>> angles = {{View::Iso, {-45, 35}},  {View::Top, {0, 90}},   {View::Bottom, {0, -90}}, {View::Front, {0, 0}},
                                                                     {View::Back, {180, 0}}, {View::Left, {90, 0}}, {View::Right, {-90, 0}}};
    std::tie(yaw_, pitch_) = angles.at(view);
    fit();
}

void View3D::turn(double yaw, double pitch) {
    yaw_ = std::fmod(yaw_ + yaw, 360);
    pitch_ = std::max(-90.0, std::min(90.0, pitch_ + pitch));
    dirty_ = true;
    if (fitted_) fit();
    update();
}

void View3D::zoom(double factor) {
    scale_ = std::max(1e-3, std::min(1e4, scale_ * factor));
    fitted_ = false;
    dirty_ = true;
    update();
}

void View3D::pan(double dx, double dy) {
    shift_ += QPointF(dx, dy);
    fitted_ = false;
    dirty_ = true;
    update();
}

void View3D::set_perspective(bool on) {
    perspective_ = on;
    dirty_ = true;
    update();
}

void View3D::set_caption(const QString &text) {
    caption_ = text;
    update();
}

View3D::Camera View3D::camera() const { return {yaw_, pitch_, fitted_ ? 1 : scale_ / fitted_scale(), shift_}; }

void View3D::set_camera(const Camera &camera) {
    yaw_ = std::fmod(camera.yaw, 360);
    pitch_ = std::max(-90.0, std::min(90.0, camera.pitch));
    scale_ = fitted_scale() * camera.zoom;
    shift_ = camera.shift;
    fitted_ = camera.zoom == 1 && shift_.isNull();
    dirty_ = true;
    update();
}

double View3D::fitted_scale() const {
    const double radius = std::max(1e-3, static_cast<double>((high_ - low_).length()) / 2);
    return std::max(1e-3, 0.46 * std::min(width(), height()) / radius);
}

void View3D::fit() {
    scale_ = fitted_scale();
    shift_ = QPointF();
    fitted_ = true;
    dirty_ = true;
    update();
}

QVector3D View3D::project(const QVector3D &point) const {
    const QVector3D p = point - centre_;
    const double cy = std::cos(yaw_ * kDegrees), sy = std::sin(yaw_ * kDegrees), cp = std::cos(pitch_ * kDegrees), sp = std::sin(pitch_ * kDegrees);
    // Yaw about Z, then pitch towards the eye: at 0, 0 the eye looks along +Y, with X to the right and Z up.
    const double x = p.x() * cy - p.y() * sy, y = p.x() * sy + p.y() * cy;
    const double up = p.z() * cp + y * sp, near = p.z() * sp - y * cp;
    double scale = scale_;
    if (perspective_) {
        const double distance = std::max(1.0, 3.0 * static_cast<double>((high_ - low_).length()));
        scale *= distance / std::max(distance * 0.05, distance - near);
    }
    return QVector3D(static_cast<float>(width() / 2.0 + shift_.x() + x * scale), static_cast<float>(height() / 2.0 + shift_.y() - up * scale), static_cast<float>(near));
}

QPointF View3D::to_screen(const QVector3D &point) const {
    const QVector3D p = project(point);
    return {p.x(), p.y()};
}

void View3D::render() {
    if (!dirty_ && image_.size() == size()) return;
    dirty_ = false;
    const int w = std::max(1, width()), h = std::max(1, height());
    image_ = QImage(w, h, QImage::Format_RGB32);
    image_.fill(QColor("#152c38"));
    depth_.assign(static_cast<size_t>(w) * static_cast<size_t>(h), kNothing);
    auto *pixels = reinterpret_cast<QRgb *>(image_.bits());
    const int stride = static_cast<int>(image_.bytesPerLine() / 4);
    // The light stands at the eye, a little up and to the left.
    const double cy = std::cos(yaw_ * kDegrees), sy = std::sin(yaw_ * kDegrees), cp = std::cos(pitch_ * kDegrees), sp = std::sin(pitch_ * kDegrees);
    const QVector3D eye(static_cast<float>(-sy * cp), static_cast<float>(-cy * cp), static_cast<float>(sp));
    const QVector3D right(static_cast<float>(cy), static_cast<float>(-sy), 0), above = QVector3D::crossProduct(eye, right);
    const QVector3D light = (eye + above * 0.45f - right * 0.35f).normalized();
    for (size_t m = 0; m < meshes_.size(); ++m) {
        const Mesh3D &mesh = meshes_[m];
        std::vector<QVector3D> at(mesh.points.size());
        for (size_t i = 0; i < at.size(); ++i) at[i] = project(mesh.points[i]);
        for (size_t t = 0; t < mesh.triangles.size(); ++t) {
            const auto &tri = mesh.triangles[t];
            const QVector3D &a = at[static_cast<size_t>(tri[0])], &b = at[static_cast<size_t>(tri[1])], &c = at[static_cast<size_t>(tri[2])];
            const double area = (double(b.x()) - a.x()) * (double(c.y()) - a.y()) - (double(b.y()) - a.y()) * (double(c.x()) - a.x());
            if (std::fabs(area) < 1e-9) continue;
            const int x0 = std::max(0, static_cast<int>(std::floor(std::min({a.x(), b.x(), c.x()})))), x1 = std::min(w - 1, static_cast<int>(std::ceil(std::max({a.x(), b.x(), c.x()}))));
            const int y0 = std::max(0, static_cast<int>(std::floor(std::min({a.y(), b.y(), c.y()})))), y1 = std::min(h - 1, static_cast<int>(std::ceil(std::max({a.y(), b.y(), c.y()}))));
            if (x0 > x1 || y0 > y1) continue;
            const float lit = std::fabs(QVector3D::dotProduct(normal_of(mesh, tri), light));
            const bool chosen = static_cast<int>(m) == lit_mesh_ && (lit_group_ < 0 || (t < mesh.groups.size() && mesh.groups[t] == lit_group_));
            const QColor base = chosen ? QColor("#e0913f") : mesh.color;
            const double shade = 0.28 + 0.72 * static_cast<double>(lit);
            const QRgb color = qRgb(static_cast<int>(base.red() * shade), static_cast<int>(base.green() * shade), static_cast<int>(base.blue() * shade));
            const double inverse = 1 / area;
            for (int y = y0; y <= y1; ++y) {
                const double py = y + 0.5;
                for (int x = x0; x <= x1; ++x) {
                    const double px = x + 0.5;
                    const double u = ((b.x() - px) * (c.y() - py) - (b.y() - py) * (c.x() - px)) * inverse;
                    const double v = ((c.x() - px) * (a.y() - py) - (c.y() - py) * (a.x() - px)) * inverse;
                    const double r = 1 - u - v;
                    if (u < 0 || v < 0 || r < 0) continue;
                    const float z = static_cast<float>(u * a.z() + v * b.z() + r * c.z());
                    float &held = depth_[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)];
                    if (z <= held) continue;
                    held = z;
                    pixels[y * stride + x] = color;
                }
            }
        }
    }
    const float slack = 0.004f * std::max(1e-3f, (high_ - low_).length());
    const auto line = [&](const QVector3D &from, const QVector3D &to, QRgb color, bool in_front) {
        const QVector3D a = project(from), b = project(to);
        const double dx = b.x() - a.x(), dy = b.y() - a.y();
        // Only the part within the picture is walked.
        double t0 = 0, t1 = 1;
        for (const auto &[p, q] : {std::pair{-dx, double(a.x())}, {dx, w - 1.0 - a.x()}, {-dy, double(a.y())}, {dy, h - 1.0 - a.y()}}) {
            if (p == 0) {
                if (q < 0) return;
            } else if (p < 0) t0 = std::max(t0, q / p);
            else t1 = std::min(t1, q / p);
        }
        if (t0 > t1) return;
        const int steps = std::max(1, static_cast<int>(std::ceil(std::max(std::fabs(dx), std::fabs(dy)) * (t1 - t0))));
        for (int i = 0; i <= steps; ++i) {
            const double t = t0 + (t1 - t0) * i / steps;
            const int x = static_cast<int>(a.x() + dx * t), y = static_cast<int>(a.y() + dy * t);
            if (x < 0 || y < 0 || x >= w || y >= h) continue;
            const float z = static_cast<float>(a.z() + (b.z() - a.z()) * t) + slack;
            if (!in_front && z < depth_[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)]) continue;
            pixels[y * stride + x] = color;
        }
    };
    for (const auto &edges : feature_edges_)
        for (size_t i = 0; i + 1 < edges.size(); i += 2) line(edges[i], edges[i + 1], qRgb(16, 32, 40), false);
    for (const Lines3D &lines : lines_)
        for (size_t i = 0; i + 1 < lines.points.size(); i += 2) line(lines.points[i], lines.points[i + 1], lines.color.rgb(), lines.in_front);
}

void View3D::paintEvent(QPaintEvent *) {
    render();
    QPainter painter(this);
    painter.drawImage(0, 0, image_);
    // The axes, in the corner.
    const QPointF corner(34, height() - 34);
    const std::pair<QVector3D, QColor> axes[] = {{{1, 0, 0}, QColor("#ff6b5e")}, {{0, 1, 0}, QColor("#5fd18a")}, {{0, 0, 1}, QColor("#6db3ff")}};
    const QVector3D zero = project(centre_);
    int name = 0;
    for (const auto &[axis, color] : axes) {
        const QVector3D to = project(centre_ + axis);
        const QPointF way = QPointF(to.x() - zero.x(), to.y() - zero.y()) / scale_ * 24;
        painter.setPen(QPen(color, 2));
        painter.drawLine(corner, corner + way);
        painter.drawText(corner + way * 1.35 + QPointF(-4, 4), QString("XYZ").mid(name++, 1));
    }
    if (!caption_.isEmpty()) {
        painter.setPen(QColor("#d6e4ea"));
        painter.drawText(rect().adjusted(10, 8, -10, -8), Qt::AlignTop | Qt::AlignLeft | Qt::TextWordWrap, caption_);
    }
}

void View3D::resizeEvent(QResizeEvent *) {
    dirty_ = true;
    if (fitted_) fit();
}

void View3D::wheelEvent(QWheelEvent *event) {
    zoom(std::pow(1.0015, event->angleDelta().y()));
    event->accept();
}

void View3D::mousePressEvent(QMouseEvent *event) {
    from_ = event->position();
    turned_ = false;
}

void View3D::mouseMoveEvent(QMouseEvent *event) {
    const QPointF by = event->position() - from_;
    if (!turned_ && by.manhattanLength() < 4) return;
    turned_ = true;
    from_ = event->position();
    if (event->buttons() & (Qt::RightButton | Qt::MiddleButton) || event->modifiers() & Qt::ShiftModifier) pan(by.x(), by.y());
    else if (event->buttons() & Qt::LeftButton) turn(-by.x() * 0.5, by.y() * 0.5);
}

void View3D::mouseReleaseEvent(QMouseEvent *event) {
    if (!turned_ && event->button() == Qt::LeftButton) emit picked(hit(event->position()));
}

void View3D::keyPressEvent(QKeyEvent *event) {
    switch (event->key()) {
        case Qt::Key_Left: return turn(-10, 0);
        case Qt::Key_Right: return turn(10, 0);
        case Qt::Key_Up: return turn(0, 10);
        case Qt::Key_Down: return turn(0, -10);
        case Qt::Key_Plus:
        case Qt::Key_Equal: return zoom(1.2);
        case Qt::Key_Minus: return zoom(1 / 1.2);
        case Qt::Key_0: return fit();
        default: QWidget::keyPressEvent(event);
    }
}

Hit3D View3D::hit(const QPointF &at) const {
    Hit3D best;
    double nearest = -std::numeric_limits<double>::infinity();
    for (size_t m = 0; m < meshes_.size(); ++m) {
        const Mesh3D &mesh = meshes_[m];
        std::vector<QVector3D> on(mesh.points.size());
        for (size_t i = 0; i < on.size(); ++i) on[i] = project(mesh.points[i]);
        for (size_t t = 0; t < mesh.triangles.size(); ++t) {
            const auto &tri = mesh.triangles[t];
            const QVector3D &a = on[static_cast<size_t>(tri[0])], &b = on[static_cast<size_t>(tri[1])], &c = on[static_cast<size_t>(tri[2])];
            const double area = (double(b.x()) - a.x()) * (double(c.y()) - a.y()) - (double(b.y()) - a.y()) * (double(c.x()) - a.x());
            if (std::fabs(area) < 1e-9) continue;
            const double u = ((b.x() - at.x()) * (c.y() - at.y()) - (b.y() - at.y()) * (c.x() - at.x())) / area;
            const double v = ((c.x() - at.x()) * (a.y() - at.y()) - (c.y() - at.y()) * (a.x() - at.x())) / area;
            const double r = 1 - u - v;
            if (u < 0 || v < 0 || r < 0) continue;
            const double z = u * a.z() + v * b.z() + r * c.z();
            if (z <= nearest) continue;
            nearest = z;
            best.mesh = static_cast<int>(m);
            best.triangle = static_cast<int>(t);
            best.group = t < mesh.groups.size() ? mesh.groups[t] : -1;
            best.at = mesh.points[static_cast<size_t>(tri[0])] * static_cast<float>(u) + mesh.points[static_cast<size_t>(tri[1])] * static_cast<float>(v) +
                      mesh.points[static_cast<size_t>(tri[2])] * static_cast<float>(r);
        }
    }
    return best;
}

QImage View3D::picture(const QSize &size) {
    resize(size);
    render();
    return image_;
}

}  // namespace desktop
}  // namespace kerfkite
