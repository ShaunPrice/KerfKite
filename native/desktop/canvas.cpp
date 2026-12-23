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
    for (const size_t index : selection_)
        if (index >= shapes_.size()) {
            selection_.clear();
            break;
        }
    if (fitted_) fit();
    update();
}

void Canvas::select(int index) {
    if (index < 0) select(std::vector<size_t>());
    else select(std::vector<size_t>{static_cast<size_t>(index)});
}

void Canvas::select(std::vector<size_t> indexes) {
    selection_ = std::move(indexes);
    update();
}

bool Canvas::chosen(size_t index) const { return std::find(selection_.begin(), selection_.end(), index) != selection_.end(); }

void Canvas::show_toolpath(const Json &segments) {
    Json preview = Json::object();
    preview["segments"] = segments;
    show_preview(preview);
}

void Canvas::show_preview(const Json &preview) {
    cuts_.clear();
    holes_.clear();
    progress_ = 1;
    const Json *segments = preview.is_object() && preview.contains("segments") ? &preview.at("segments") : nullptr;
    if (segments && segments->is_array()) {
        const bool laser = preview.contains("mode") && preview.at("mode") == Json("laser");
        const double full = std::max(1e-9, document_.number("power"));
        for (const Json &s : *segments) {
            const bool powered = s.size() > 5 && s.at(5).is_number();
            if (laser && powered && s.at(5).get<double>() == 0) continue;
            const double share = powered ? s.at(5).get<double>() / full : 1;
            cuts_.push_back({QLineF(s.at(0).get<double>(), s.at(1).get<double>(), s.at(2).get<double>(), s.at(3).get<double>()),
                             std::max(0, std::min(10, static_cast<int>(std::lround(share * 10))))});
        }
    }
    if (preview.is_object() && preview.contains("drill_holes") && preview.at("drill_holes").is_array())
        for (const Json &hole : preview.at("drill_holes")) holes_.push_back({hole.at(0).get<double>(), hole.at(1).get<double>(), hole.at(2).get<double>()});
    update();
}

void Canvas::show_progress(double share) {
    progress_ = std::max(0.0, std::min(1.0, share));
    update();
}

void Canvas::add_overlay(std::function<void(QPainter &, const Canvas &)> paint) {
    overlays_.push_back(std::move(paint));
    update();
}

void Canvas::set_tool(CanvasTool *tool) {
    if (tool == tool_) return;
    CanvasTool *was = tool_;
    tool_ = tool;
    if (was) was->ended();
    setCursor(tool ? Qt::CrossCursor : Qt::ArrowCursor);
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
    fit_box({0, 0, document_.number("width"), document_.number("height")});
    fitted_ = true;
}

void Canvas::fit_box(const Box &box) {
    const double width = std::max(1.0, box[2] - box[0]), height = std::max(1.0, box[3] - box[1]);
    scale_ = std::max(0.02, std::min(200.0, std::min((this->width() - 60) / width, (this->height() - 60) / height)));
    origin_ = QPointF((this->width() - width * scale_) / 2 - box[0] * scale_, (this->height() + height * scale_) / 2 + box[1] * scale_);
    fitted_ = false;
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
        const bool chosen = this->chosen(i);
        QPen pen(chosen ? QColor("#c77829") : shape.color, chosen ? 2.5 : 1.5, shape.output ? Qt::SolidLine : Qt::DashLine);
        pen.setCosmetic(true);
        painter.setPen(pen);
        const QPointF shift = chosen && drag_ == Drag::Object ? by_ : QPointF();
        painter.drawPath(shift.isNull() ? shape.path : shape.path.translated(shift));
    }
    if (!cuts_.empty()) {
        // From blue where the power is low to red at the set power, as the web editor shows it.
        const size_t shown = static_cast<size_t>(std::ceil(progress_ * static_cast<double>(cuts_.size())));
        std::vector<QLineF> lines[11];
        for (size_t i = 0; i < shown; ++i) lines[cuts_[i].strength].push_back(cuts_[i].line);
        for (int bin = 0; bin <= 10; ++bin) {
            if (lines[bin].empty()) continue;
            QColor color = bin == 10 ? QColor(0, 140, 90) : QColor::fromHsl(210 - bin * 16, 190, 115);
            color.setAlpha(170);
            QPen pen(color, 1.4);
            pen.setCosmetic(true);
            painter.setPen(pen);
            painter.drawLines(lines[bin].data(), static_cast<int>(lines[bin].size()));
        }
    }
    if (!holes_.empty()) {
        QPen pen(QColor("#116d80"), 2);
        pen.setCosmetic(true);
        painter.setPen(pen);
        for (const auto &hole : holes_) painter.drawEllipse(QPointF(hole[0], hole[1]), hole[2] / 2, hole[2] / 2);
    }
    painter.restore();
    if (!cuts_.empty() && progress_ < 1) {
        const size_t last = std::max<size_t>(1, static_cast<size_t>(std::ceil(progress_ * static_cast<double>(cuts_.size())))) - 1;
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor("#c77829"));
        painter.drawEllipse(to_screen(cuts_[last].line.x2(), cuts_[last].line.y2()), 5, 5);
        painter.setBrush(Qt::NoBrush);
    }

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
    for (const auto &overlay : overlays_) {
        painter.save();
        overlay(painter, *this);
        painter.restore();
    }
    if (tool_) tool_->paint(painter, *this);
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
    if (tool_ && tool_->press(*this, world, event)) return;
    const int hit = document_.at(world.x(), world.y(), kReach / scale_);
    if (event->modifiers() & Qt::ShiftModifier && hit >= 0) {  // adds to the selection, or takes from it
        const auto index = static_cast<size_t>(hit);
        const auto found = std::find(selection_.begin(), selection_.end(), index);
        if (found == selection_.end()) selection_.push_back(index);
        else selection_.erase(found);
        emit picked(selected());
        update();
        return;
    }
    if (hit < 0 || !chosen(static_cast<size_t>(hit))) select(hit);
    else {
        selection_.erase(std::find(selection_.begin(), selection_.end(), static_cast<size_t>(hit)));
        selection_.push_back(static_cast<size_t>(hit));
    }
    drag_ = hit >= 0 ? Drag::Object : Drag::View;
    emit picked(hit);
    update();
}

void Canvas::mouseMoveEvent(QMouseEvent *event) {
    const QPointF world = to_world(event->position());
    emit pointed(world.x(), world.y());
    if (drag_ == Drag::None && tool_ && tool_->move(*this, world, event)) return;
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

void Canvas::mouseReleaseEvent(QMouseEvent *event) {
    if (drag_ == Drag::None && tool_ && tool_->release(*this, to_world(event->position()), event)) return;
    const Drag was = drag_;
    drag_ = Drag::None;
    if (was == Drag::Object && !by_.isNull()) emit moved(by_.x(), by_.y());
    by_ = QPointF();
    update();
}

void Canvas::mouseDoubleClickEvent(QMouseEvent *event) {
    if (tool_ && tool_->double_click(*this, to_world(event->position()), event)) return;
    mousePressEvent(event);
}

void Canvas::keyPressEvent(QKeyEvent *event) {
    if (tool_ && tool_->key(*this, event)) return;
    if (tool_ && event->key() == Qt::Key_Escape) return set_tool(nullptr);
    QWidget::keyPressEvent(event);
}

}  // namespace desktop
}  // namespace kerfkite
