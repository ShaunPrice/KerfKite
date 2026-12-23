#include "canvas.hpp"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <limits>

namespace kerfkite::editor {
namespace {

double segment_distance(QPointF p, QPointF a, QPointF b) {
    const QPointF ab = b - a, ap = p - a;
    const double length = ab.x() * ab.x() + ab.y() * ab.y();
    const double t = length > 0 ? std::clamp((ap.x() * ab.x() + ap.y() * ab.y()) / length, 0.0, 1.0) : 0.0;
    const QPointF d = p - (a + t * ab);
    return std::hypot(d.x(), d.y());
}

}  // namespace

Canvas::Canvas(QWidget *parent) : QWidget(parent) {
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(320, 240);
    setAttribute(Qt::WA_OpaquePaintEvent);
}

void Canvas::set_document(const Document *document) {
    document_ = document;
    shapes_.clear();
    layers_.clear();
    if (document_) {
        layers_ = document_->layers();
        area_ = document_->work_area();
        for (size_t i = 0; i < document_->object_count(); ++i)
            shapes_.push_back({document_->object_paths(i), document_->layer_of(i), document_->object_output(i)});
    }
    if (selected_ >= static_cast<int>(shapes_.size())) selected_ = -1;
    if (!fitted_ && width() > 0) fit();
    update();
}

void Canvas::set_selected(int index) {
    if (index == selected_) return;
    selected_ = index;
    update();
}

void Canvas::set_preview(std::vector<PreviewSegment> segments) {
    preview_ = std::move(segments);
    update();
}

void Canvas::clear_preview() {
    if (preview_.empty()) return;
    preview_.clear();
    update();
}

void Canvas::set_show_preview(bool show) {
    show_preview_ = show;
    update();
}

void Canvas::fit() {
    double x0 = 0, y0 = 0, x1 = area_[0], y1 = area_[1];
    for (const Shape &s : shapes_)
        for (const Path &path : s.paths)
            for (const Point &p : path) {
                x0 = std::min(x0, p[0]);
                y0 = std::min(y0, p[1]);
                x1 = std::max(x1, p[0]);
                y1 = std::max(y1, p[1]);
            }
    const double margin = 24, w = std::max(x1 - x0, 1.0), h = std::max(y1 - y0, 1.0);
    scale_ = std::max(0.01, std::min((width() - 2 * margin) / w, (height() - 2 * margin) / h));
    origin_ = QPointF((width() - w * scale_) / 2 - x0 * scale_, (height() + h * scale_) / 2 + y0 * scale_);
    fitted_ = true;
    update();
}

QPointF Canvas::to_world(QPointF s) const { return {(s.x() - origin_.x()) / scale_, (origin_.y() - s.y()) / scale_}; }
QPointF Canvas::to_screen(QPointF w) const { return {origin_.x() + w.x() * scale_, origin_.y() - w.y() * scale_}; }

int Canvas::hit(QPointF screen) const {
    const double tolerance = 6;  // pixels
    int best = -1;
    double best_distance = std::numeric_limits<double>::infinity();
    for (size_t i = 0; i < shapes_.size(); ++i) {
        const Shape &s = shapes_[i];
        if (s.layer < layers_.size() && !layers_[s.layer].visible) continue;
        for (const Path &path : s.paths)
            for (size_t k = 1; k < path.size(); ++k) {
                const double d = segment_distance(screen, to_screen({path[k - 1][0], path[k - 1][1]}),
                                                  to_screen({path[k][0], path[k][1]}));
                if (d < best_distance) best_distance = d, best = static_cast<int>(i);
            }
    }
    return best_distance <= tolerance ? best : -1;
}

void Canvas::paintEvent(QPaintEvent *) {
    QPainter g(this);
    g.fillRect(rect(), palette().color(QPalette::Mid));
    g.setRenderHint(QPainter::Antialiasing, true);

    // The work area, with a grid every 10 mm where it is far enough apart to read, and every 50 mm stronger.
    const QRectF area(to_screen({0, area_[1]}), to_screen({area_[0], 0}));
    g.fillRect(area, palette().color(QPalette::Base));
    for (double step : {10.0, 50.0}) {
        if (step * scale_ < 8) continue;
        QColor line = palette().color(QPalette::Text);
        line.setAlphaF(step == 10 ? 0.07f : 0.16f);
        g.setPen(QPen(line, 0));
        for (double x = 0; x <= area_[0] + 1e-9; x += step) g.drawLine(to_screen({x, 0}), to_screen({x, area_[1]}));
        for (double y = 0; y <= area_[1] + 1e-9; y += step) g.drawLine(to_screen({0, y}), to_screen({area_[0], y}));
    }
    QColor edge = palette().color(QPalette::Text);
    edge.setAlphaF(0.45f);
    g.setPen(QPen(edge, 1));
    g.drawRect(area);
    const QPointF zero = to_screen({0, 0});
    g.setPen(QPen(QColor(200, 40, 40), 2));
    g.drawLine(zero, zero + QPointF(18, 0));
    g.setPen(QPen(QColor(40, 150, 40), 2));
    g.drawLine(zero, zero - QPointF(0, 18));

    // The design.
    for (size_t i = 0; i < shapes_.size(); ++i) {
        const Shape &s = shapes_[i];
        const Layer *layer = s.layer < layers_.size() ? &layers_[s.layer] : nullptr;
        if (layer && !layer->visible) continue;
        QColor colour(layer ? QString::fromStdString(layer->color) : QStringLiteral("#176a9a"));
        const bool chosen = static_cast<int>(i) == selected_;
        QPen pen(chosen ? palette().color(QPalette::Highlight) : colour, chosen ? 2.5 : 1.5);
        if (!s.output || (layer && !layer->output)) pen.setStyle(Qt::DashLine);
        g.setPen(pen);
        for (const Path &path : s.paths) {
            QPainterPath line;
            line.moveTo(to_screen({path[0][0], path[0][1]}));
            for (size_t k = 1; k < path.size(); ++k) line.lineTo(to_screen({path[k][0], path[k][1]}));
            g.drawPath(line);
        }
    }

    // The toolpath preview: the cutting moves of the generated program.
    if (show_preview_ && !preview_.empty()) {
        QColor cut(214, 72, 32);
        cut.setAlphaF(0.85f);
        g.setPen(QPen(cut, 1));
        for (const PreviewSegment &s : preview_) g.drawLine(to_screen({s.x0, s.y0}), to_screen({s.x1, s.y1}));
    }
}

void Canvas::wheelEvent(QWheelEvent *event) {
    const double steps = event->angleDelta().y() / 120.0;
    if (steps == 0) return;
    const QPointF at = event->position();
    const QPointF world = to_world(at);
    scale_ = std::clamp(scale_ * std::pow(1.2, steps), 0.01, 2000.0);
    origin_ = QPointF(at.x() - world.x() * scale_, at.y() + world.y() * scale_);
    update();
}

void Canvas::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::MiddleButton || event->button() == Qt::RightButton ||
        (event->button() == Qt::LeftButton && space_)) {
        pan_from_ = event->position();
        setCursor(Qt::ClosedHandCursor);
        return;
    }
    if (event->button() == Qt::LeftButton) {
        const int index = hit(event->position());
        if (index != selected_) {
            selected_ = index;
            update();
            emit selection_changed(index);
        }
    }
}

void Canvas::mouseMoveEvent(QMouseEvent *event) {
    if (pan_from_) {
        origin_ += event->position() - *pan_from_;
        pan_from_ = event->position();
        update();
    }
    const QPointF w = to_world(event->position());
    emit cursor_moved(w.x(), w.y());
}

void Canvas::mouseReleaseEvent(QMouseEvent *) {
    if (pan_from_) {
        pan_from_.reset();
        setCursor(space_ ? Qt::OpenHandCursor : Qt::ArrowCursor);
    }
}

void Canvas::keyPressEvent(QKeyEvent *event) {
    if (event->key() == Qt::Key_Space && !event->isAutoRepeat()) {
        space_ = true;
        setCursor(Qt::OpenHandCursor);
        return;
    }
    QWidget::keyPressEvent(event);
}

void Canvas::keyReleaseEvent(QKeyEvent *event) {
    if (event->key() == Qt::Key_Space && !event->isAutoRepeat()) {
        space_ = false;
        if (!pan_from_) setCursor(Qt::ArrowCursor);
        return;
    }
    QWidget::keyReleaseEvent(event);
}

void Canvas::resizeEvent(QResizeEvent *) {
    if (!fitted_) fit();
}

}  // namespace kerfkite::editor
