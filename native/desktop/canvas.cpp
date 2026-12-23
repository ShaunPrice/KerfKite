#include "canvas.hpp"

#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace kerfkite {
namespace desktop {

namespace {
constexpr double kReach = 6;  // pixels from an outline that still pick it
}

Canvas::Canvas(Document &document, QWidget *parent) : QWidget(parent), document_(document) {
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setAccessibleName("Drawing");
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    refresh();
}

void Canvas::refresh() {
    shapes_.clear();
    const Json &objects = document_.objects();
    for (size_t i = 0; i < objects.size(); ++i) {
        Drawn shape{QPainterPath(), QColor(QString::fromStdString(document_.color(i))), document_.visible(i), document_.output(i)};
        for (const Json &path : objects.at(i).at("paths")) {
            shape.path.moveTo(path.at(0).at(0).get<double>(), path.at(0).at(1).get<double>());
            for (size_t k = 1; k < path.size(); ++k) shape.path.lineTo(path.at(k).at(0).get<double>(), path.at(k).at(1).get<double>());
        }
        shapes_.push_back(std::move(shape));
    }
    if (selected_ >= static_cast<int>(shapes_.size())) selected_ = -1;
    if (fitted_) fit();
    update();
}

void Canvas::select(int index) {
    selected_ = index;
    update();
}

void Canvas::show_toolpath(const Json &segments) {
    cuts_ = QPainterPath();
    if (segments.is_array())
        for (const Json &s : segments) {
            const QPointF a(s.at(0).get<double>(), s.at(1).get<double>()), b(s.at(2).get<double>(), s.at(3).get<double>());
            if (cuts_.elementCount() == 0 || cuts_.currentPosition() != a) cuts_.moveTo(a);
            cuts_.lineTo(b);
        }
    update();
}

void Canvas::show_machine(const Json &position) {
    std::vector<QPointF> next;
    if (position.is_object() && position.contains("x") && position.contains("y") && position.at("x").is_number() && position.at("y").is_number())
        next.emplace_back(position.at("x").get<double>(), position.at("y").get<double>());
    if (next == machine_) return;
    machine_ = next;
    update();
}

void Canvas::fit() {
    const double width = std::max(1.0, document_.number("width")), height = std::max(1.0, document_.number("height"));
    scale_ = std::max(0.01, std::min((this->width() - 60) / width, (this->height() - 60) / height));
    origin_ = QPointF((this->width() - width * scale_) / 2, (this->height() + height * scale_) / 2);
    fitted_ = true;
    update();
}

QPointF Canvas::to_screen(double x, double y) const { return {origin_.x() + x * scale_, origin_.y() - y * scale_}; }
QPointF Canvas::to_world(const QPointF &at) const { return {(at.x() - origin_.x()) / scale_, (origin_.y() - at.y()) / scale_}; }

void Canvas::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillRect(rect(), QColor("#e4edf1"));
    const double width = document_.number("width"), height = document_.number("height");
    const QRectF stock(to_screen(0, height), to_screen(width, 0));
    painter.fillRect(stock, Qt::white);
    // A grid whose lines stay at least 12 pixels apart.
    double step = 1;
    for (const double next : {5.0, 10.0, 50.0, 100.0, 500.0})
        if (step * scale_ < 12) step = next;
    painter.setPen(QPen(QColor("#dfe8ec"), 1));
    for (double x = step; x < width; x += step) painter.drawLine(to_screen(x, 0), to_screen(x, height));
    for (double y = step; y < height; y += step) painter.drawLine(to_screen(0, y), to_screen(width, y));
    painter.setPen(QPen(QColor("#8fa3ad"), 1));
    painter.drawRect(stock);

    painter.save();
    painter.translate(origin_);
    painter.scale(scale_, -scale_);
    for (size_t i = 0; i < shapes_.size(); ++i) {
        const Drawn &shape = shapes_[i];
        if (!shape.visible) continue;
        const bool chosen = static_cast<int>(i) == selected_;
        QPen pen(chosen ? QColor("#c77829") : shape.color, chosen ? 2.5 : 1.5, shape.output ? Qt::SolidLine : Qt::DashLine);
        pen.setCosmetic(true);
        painter.setPen(pen);
        const QPointF shift = chosen && drag_ == Drag::Object ? by_ : QPointF();
        painter.drawPath(shift.isNull() ? shape.path : shape.path.translated(shift));
    }
    if (!cuts_.isEmpty()) {
        QPen pen(QColor(0, 140, 90, 170), 1.2);
        pen.setCosmetic(true);
        painter.setPen(pen);
        painter.drawPath(cuts_);
    }
    painter.restore();

    painter.setPen(QPen(QColor("#b3261e"), 2));
    painter.drawLine(to_screen(0, 0), to_screen(0, 0) + QPointF(16, 0));
    painter.drawLine(to_screen(0, 0), to_screen(0, 0) - QPointF(0, 16));
    for (const QPointF &tool : machine_) {
        const QPointF at = to_screen(tool.x(), tool.y());
        painter.setPen(QPen(QColor("#6a1b9a"), 2));
        painter.drawEllipse(at, 6, 6);
        painter.drawLine(at - QPointF(10, 0), at + QPointF(10, 0));
        painter.drawLine(at - QPointF(0, 10), at + QPointF(0, 10));
    }
}

void Canvas::resizeEvent(QResizeEvent *) {
    if (fitted_) fit();
}

void Canvas::wheelEvent(QWheelEvent *event) {
    const QPointF at = event->position(), world = to_world(at);
    scale_ = std::max(0.02, std::min(200.0, scale_ * std::pow(1.0015, event->angleDelta().y())));
    origin_ = QPointF(at.x() - world.x() * scale_, at.y() + world.y() * scale_);
    fitted_ = false;
    update();
    event->accept();
}

void Canvas::mousePressEvent(QMouseEvent *event) {
    from_ = event->position();
    by_ = QPointF();
    if (event->button() == Qt::MiddleButton || event->button() == Qt::RightButton) {
        drag_ = Drag::View;
        return;
    }
    if (event->button() != Qt::LeftButton) return;
    const QPointF world = to_world(from_);
    const int hit = document_.at(world.x(), world.y(), kReach / scale_);
    selected_ = hit;
    drag_ = hit >= 0 ? Drag::Object : Drag::View;
    emit picked(hit);
    update();
}

void Canvas::mouseMoveEvent(QMouseEvent *event) {
    const QPointF world = to_world(event->position());
    emit pointed(world.x(), world.y());
    if (drag_ == Drag::View) {
        origin_ += event->position() - from_;
        from_ = event->position();
        fitted_ = false;
        update();
    } else if (drag_ == Drag::Object) {
        const QPointF moved = event->position() - from_;
        // A shaking hand that only picks does not move the shape; a drag goes in whole tenths of a millimetre.
        if (by_.isNull() && moved.manhattanLength() < 4) return;
        by_ = QPointF(std::round(moved.x() / scale_ * 10) / 10, std::round(-moved.y() / scale_ * 10) / 10);
        update();
    }
}

void Canvas::mouseReleaseEvent(QMouseEvent *) {
    const Drag was = drag_;
    drag_ = Drag::None;
    if (was == Drag::Object && !by_.isNull()) emit moved(by_.x(), by_.y());
    by_ = QPointF();
    update();
}

}  // namespace desktop
}  // namespace kerfkite
