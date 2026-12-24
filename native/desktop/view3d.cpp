#include "view3d.hpp"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <tuple>

#include "kerfkite/parallel.hpp"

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

// Where a point is seen: yaw about Z, then pitch towards the eye. At 0, 0 the eye looks along +Y, with X to the right
// and Z up.
struct View3D::Eye {
    double cy, sy, cp, sp, x, y, scale, distance;  // distance: of the eye, 0 for a parallel view
    QVector3D centre;

    QVector3D operator()(const QVector3D &point) const {
        const double px = double(point.x()) - centre.x(), py = double(point.y()) - centre.y(), pz = double(point.z()) - centre.z();
        const double across = px * cy - py * sy, along = px * sy + py * cy, up = pz * cp + along * sp, near = pz * sp - along * cp;
        const double size = distance > 0 ? scale * distance / std::max(distance * 0.05, distance - near) : scale;
        return QVector3D(static_cast<float>(x + across * size), static_cast<float>(y - up * size), static_cast<float>(near));
    }
};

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
    normals_.assign(meshes_.size(), {});
    struct Side {
        int low, high;
        size_t triangle;
    };
    for (size_t m = 0; m < meshes_.size(); ++m) {
        const Mesh3D &mesh = meshes_[m];
        std::vector<QVector3D> &normals = normals_[m];
        normals.reserve(mesh.triangles.size());
        for (const auto &t : mesh.triangles) normals.push_back(normal_of(mesh, t));
        if (!mesh.edges) continue;
        std::vector<Side> sides;
        sides.reserve(mesh.triangles.size() * 3);
        for (size_t t = 0; t < mesh.triangles.size(); ++t)
            for (size_t i = 0; i < 3; ++i) {
                const int a = mesh.triangles[t][i], b = mesh.triangles[t][(i + 1) % 3];
                sides.push_back({std::min(a, b), std::max(a, b), t});
            }
        std::sort(sides.begin(), sides.end(),
                  [](const Side &a, const Side &b) { return std::tie(a.low, a.high, a.triangle) < std::tie(b.low, b.high, b.triangle); });
        for (size_t i = 0, next = 0; i < sides.size(); i = next) {
            while (next < sides.size() && sides[next].low == sides[i].low && sides[next].high == sides[i].high) ++next;
            if (next - i == 2 && QVector3D::dotProduct(normals[sides[i].triangle], normals[sides[i + 1].triangle]) >= 0.866f) continue;
            feature_edges_[m].push_back(mesh.points[static_cast<size_t>(sides[i].low)]);
            feature_edges_[m].push_back(mesh.points[static_cast<size_t>(sides[i].high)]);
        }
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

void View3D::face(View view) {
    static const std::map<View, std::pair<double, double>> angles = {{View::Iso, {-45, 35.264389682754654}}, {View::Top, {0, 90}},   {View::Bottom, {0, -90}},
                                                                     {View::Front, {0, 0}},  {View::Back, {180, 0}}, {View::Left, {90, 0}},
                                                                     {View::Right, {-90, 0}}};
    const double zoomed = camera().zoom;
    std::tie(yaw_, pitch_) = angles.at(view);
    set_camera({yaw_, pitch_, zoomed, shift_});
}

void View3D::look(View view) {
    face(view);
    fit();
}

void View3D::turn(double yaw, double pitch) {
    yaw_ = std::fmod(yaw_ + yaw, 360);
    pitch_ = std::max(-90.0, std::min(90.0, pitch_ + pitch));  // the scale stays: the work does not swell and shrink under the hand
    dirty_ = true;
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

// A view that is fitted stays so, also when nothing was shown in it yet.
View3D::Camera View3D::camera() const { return {yaw_, pitch_, fitted_ && meshes_.empty() && lines_.empty() ? 1 : scale_ / fitted_scale(), shift_}; }

void View3D::set_camera(const Camera &camera) {
    yaw_ = std::fmod(camera.yaw, 360);
    pitch_ = std::max(-90.0, std::min(90.0, camera.pitch));
    scale_ = fitted_scale() * camera.zoom;
    shift_ = camera.shift;
    fitted_ = camera.zoom == 1 && shift_.isNull();
    dirty_ = true;
    update();
}

// At which the corners of everything shown fill the view, from where the eye stands.
double View3D::fitted_scale() const {
    Eye project = eye();
    project.x = project.y = 0;
    project.scale = 1;
    double across = 1e-3, up = 1e-3;
    for (int corner = 0; corner < 8; ++corner) {
        const QVector3D p = project(QVector3D(corner & 1 ? high_.x() : low_.x(), corner & 2 ? high_.y() : low_.y(), corner & 4 ? high_.z() : low_.z()));
        across = std::max(across, std::fabs(static_cast<double>(p.x())));
        up = std::max(up, std::fabs(static_cast<double>(p.y())));
    }
    return std::max(1e-3, std::min(1e4, 0.44 * std::min(width() / across, height() / up)));
}

void View3D::fit() {
    scale_ = fitted_scale();
    shift_ = QPointF();
    fitted_ = true;
    dirty_ = true;
    update();
}

View3D::Eye View3D::eye(double ratio) const {
    Eye out;
    out.cy = std::cos(yaw_ * kDegrees), out.sy = std::sin(yaw_ * kDegrees), out.cp = std::cos(pitch_ * kDegrees), out.sp = std::sin(pitch_ * kDegrees);
    out.x = (width() / 2.0 + shift_.x()) * ratio;
    out.y = (height() / 2.0 + shift_.y()) * ratio;
    out.scale = scale_ * ratio;
    out.distance = perspective_ ? std::max(1.0, 3.0 * static_cast<double>((high_ - low_).length())) : 0;
    out.centre = centre_;
    return out;
}

QVector3D View3D::project(const QVector3D &point) const { return eye()(point); }

QPointF View3D::to_screen(const QVector3D &point) const {
    const QVector3D p = project(point);
    return {p.x(), p.y()};
}

void View3D::render() {
    const double ratio = devicePixelRatioF();
    const int w = std::max(1, static_cast<int>(std::lround(width() * ratio))), h = std::max(1, static_cast<int>(std::lround(height() * ratio)));
    if (!dirty_ && image_.size() == QSize(w, h)) return;
    dirty_ = false;
    image_ = QImage(w, h, QImage::Format_RGB32);
    image_.setDevicePixelRatio(ratio);
    image_.fill(QColor("#152c38"));
    depth_.assign(static_cast<size_t>(w) * static_cast<size_t>(h), kNothing);
    auto *pixels = reinterpret_cast<QRgb *>(image_.bits());
    const int stride = static_cast<int>(image_.bytesPerLine() / 4);
    const Eye project = eye(ratio);
    // The light stands at the eye, a little up and to the left.
    const double cy = project.cy, sy = project.sy, cp = project.cp, sp = project.sp;
    const QVector3D towards(static_cast<float>(-sy * cp), static_cast<float>(-cy * cp), static_cast<float>(sp));
    const QVector3D right(static_cast<float>(cy), static_cast<float>(-sy), 0), above = QVector3D::crossProduct(towards, right);
    const QVector3D light = (towards + above * 0.45f - right * 0.35f).normalized();
    std::vector<QVector3D> at;
    for (size_t m = 0; m < meshes_.size(); ++m) {
        const Mesh3D &mesh = meshes_[m];
        const std::vector<QVector3D> &normals = normals_[m];
        at.resize(mesh.points.size());
        parallel::for_ranges(at.size(), parallel::threads_for(static_cast<double>(at.size()), 50000, at.size()), [&](size_t first, size_t last) {
            for (size_t i = first; i < last; ++i) at[i] = project(mesh.points[i]);
        });
        const QColor lit("#e0913f");
        // Each thread has rows of its own, so that the picture does not depend on how many there are.
        const auto fill = [&](size_t first_row, size_t last_row) {
            const float top = static_cast<float>(first_row), bottom = static_cast<float>(last_row);
            for (size_t t = 0; t < mesh.triangles.size(); ++t) {
                const auto &tri = mesh.triangles[t];
                const QVector3D &a = at[static_cast<size_t>(tri[0])], &b = at[static_cast<size_t>(tri[1])], &c = at[static_cast<size_t>(tri[2])];
                const float low = std::min({a.y(), b.y(), c.y()}), high = std::max({a.y(), b.y(), c.y()});
                if (high < top || low > bottom) continue;
                const float left = std::min({a.x(), b.x(), c.x()}), most = std::max({a.x(), b.x(), c.x()});
                if (most < 0 || left > static_cast<float>(w)) continue;
                // The pixels whose centres can be inside.
                const int x0 = std::max(0, static_cast<int>(std::ceil(left - 0.5f))), x1 = std::min(w - 1, static_cast<int>(std::floor(most - 0.5f)));
                const int y0 = std::max(static_cast<int>(first_row), static_cast<int>(std::ceil(low - 0.5f))),
                          y1 = std::min(static_cast<int>(last_row) - 1, static_cast<int>(std::floor(high - 0.5f)));
                if (x0 > x1 || y0 > y1) continue;
                const double area = (double(b.x()) - a.x()) * (double(c.y()) - a.y()) - (double(b.y()) - a.y()) * (double(c.x()) - a.x());
                if (std::fabs(area) < 1e-9) continue;
                const double inverse = 1 / area, du = (double(b.y()) - c.y()) * inverse, dv = (double(c.y()) - a.y()) * inverse;
                const bool chosen = static_cast<int>(m) == lit_mesh_ && (lit_group_ < 0 || (t < mesh.groups.size() && mesh.groups[t] == lit_group_));
                const QColor &base = chosen ? lit : mesh.color;
                const double shade = 0.28 + 0.72 * std::fabs(static_cast<double>(QVector3D::dotProduct(normals[t], light)));
                const QRgb color = qRgb(static_cast<int>(base.red() * shade), static_cast<int>(base.green() * shade), static_cast<int>(base.blue() * shade));
                for (int y = y0; y <= y1; ++y) {
                    const double px = x0 + 0.5, py = y + 0.5;
                    double u = ((b.x() - px) * (c.y() - py) - (b.y() - py) * (c.x() - px)) * inverse,
                           v = ((c.x() - px) * (a.y() - py) - (c.y() - py) * (a.x() - px)) * inverse;
                    float *held = &depth_[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x0)];
                    QRgb *pixel = pixels + y * stride + x0;
                    for (int x = x0; x <= x1; ++x, u += du, v += dv, ++held, ++pixel) {
                        const double r = 1 - u - v;
                        if (u < -1e-9 || v < -1e-9 || r < -1e-9) continue;
                        const float z = static_cast<float>(u * a.z() + v * b.z() + r * c.z());
                        if (z <= *held) continue;
                        *held = z;
                        *pixel = color;
                    }
                }
            }
        };
        const double work = static_cast<double>(mesh.triangles.size()) * 4 + static_cast<double>(w) * h / 4;
        parallel::for_ranges(static_cast<size_t>(h), parallel::threads_for(work, 100000, static_cast<size_t>(h)), fill);
    }
    const int thick = std::max(1, static_cast<int>(std::lround(ratio)));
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
            for (int down = y; down < std::min(h, y + thick); ++down)
                for (int across = x; across < std::min(w, x + thick); ++across)
                    if (in_front || z >= depth_[static_cast<size_t>(down) * static_cast<size_t>(w) + static_cast<size_t>(across)])
                        pixels[down * stride + across] = color;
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

void View3D::zoom_at(double factor, const QPointF &at) {
    const double before = scale_;
    const QPointF from = at - QPointF(width() / 2.0, height() / 2.0) - shift_;
    zoom(factor);
    shift_ += from * (1 - scale_ / before);
}

void View3D::wheelEvent(QWheelEvent *event) {
    zoom_at(std::pow(1.0015, event->angleDelta().y()), event->position());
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
    const Qt::KeyboardModifiers with = event->modifiers();
    if (with & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) return QWidget::keyPressEvent(event);
    if (with & Qt::KeypadModifier) {
        switch (event->key()) {
            case Qt::Key_0: return face(View::Iso);
            case Qt::Key_1: return face(View::Front);
            case Qt::Key_2: return face(View::Bottom);
            case Qt::Key_3: return face(View::Right);
            case Qt::Key_4: return face(View::Left);
            case Qt::Key_7: return face(View::Top);
            case Qt::Key_9: return face(View::Back);
            default: break;
        }
    }
    if (with & Qt::ShiftModifier) {
        switch (event->key()) {
            case Qt::Key_Left: return pan(-32, 0);
            case Qt::Key_Right: return pan(32, 0);
            case Qt::Key_Up: return pan(0, -32);
            case Qt::Key_Down: return pan(0, 32);
            default: break;
        }
    }
    switch (event->key()) {
        case Qt::Key_F: return fit();
        case Qt::Key_Left: return turn(-10, 0);
        case Qt::Key_Right: return turn(10, 0);
        case Qt::Key_Up: return turn(0, 10);
        case Qt::Key_Down: return turn(0, -10);
        case Qt::Key_Plus:
        case Qt::Key_Equal: return zoom(1.25);
        case Qt::Key_Minus: return zoom(.8);
        case Qt::Key_0: return fit();
        default: QWidget::keyPressEvent(event);
    }
}

Hit3D View3D::hit(const QPointF &at) const {
    Hit3D best;
    double nearest = -std::numeric_limits<double>::infinity();
    const Eye project = eye();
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
