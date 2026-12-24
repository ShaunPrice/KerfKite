#include "canvas.hpp"

#include <QDragEnterEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

#include "drawing/core/layers.hpp"
#include "drawing/core/rotation.hpp"
#include "drawing/core/shapes.hpp"

namespace kerfkite {
namespace desktop {

namespace {
constexpr double kReach = 6;      // pixels from an outline that still pick it
constexpr double kSnapReach = 8;  // pixels within which a vertex draws the pointer
constexpr size_t kSmooth = 20000; // more points than this are drawn without smoothing while they are dragged

QPointF point_of(const Point &p) { return {p[0], p[1]}; }
Point point_of(const QPointF &p) { return {p.x(), p.y()}; }
double tenth(double v) { return std::round(v * 10) / 10; }
double within(double v, double low, double high) { return std::max(low, std::min(high, v)); }

// Which sides of the view a point lies beyond.
int beyond(const QPointF &p, const QRectF &view) {
    return (p.x() < view.left() ? 1 : p.x() > view.right() ? 2 : 0) | (p.y() < view.top() ? 4 : p.y() > view.bottom() ? 8 : 0);
}
}  // namespace

Canvas::Canvas(Document &document, QWidget *parent) : QWidget(parent), document_(document) {
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setAccessibleName("Drawing");
    setAcceptDrops(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    refresh();
}

void Canvas::repaint_all() {
    stale_ = true;
    update();
}

void Canvas::set_lines(Drawn &shape, const Json &paths) {
    shape.lines.clear();
    shape.points = 0;
    shape.box = bounds(paths);
    for (const Json &path : paths) {
        QPolygonF line;
        line.reserve(static_cast<int>(path.size()));
        for (const Json &p : path) line << QPointF(p.at(0).get<double>(), p.at(1).get<double>());
        shape.points += path.size();
        shape.lines.push_back(std::move(line));
    }
}

void Canvas::refresh() {
    if (drag_ != Drag::View) drag_ = Drag::None;
    begun_ = false;  // the selection is where the drawing now has it, not where a drag had taken it
    live_.clear();
    shapes_.clear();
    const Json &objects = document_.objects(), rows = document_.layers();
    for (const Json &object : objects) {
        const Json &layer = layer_of(object, rows);
        const bool out = layer.at("output") == Json(true) && !(object.contains("output") && object.at("output") == Json(false));
        Drawn shape{{}, {}, QColor(QString::fromStdString(layer.at("color").get<std::string>())), layer.at("visible") == Json(true), out, 0};
        set_lines(shape, object.at("paths"));
        shapes_.push_back(std::move(shape));
    }
    for (const size_t index : selection_)
        if (index >= shapes_.size()) {
            selection_.clear();
            break;
        }
    if (fitted_) fit();
    selection_changed();
}

void Canvas::show_object(size_t index, const Json &paths) {
    if (live_ != std::vector<size_t>{index}) {
        live_ = {index};
        moved_ = QTransform();
        stale_ = true;
    }
    set_lines(shapes_.at(index), paths);
    update();
}

void Canvas::select(int index) {
    if (index < 0) select(std::vector<size_t>());
    else select(std::vector<size_t>{static_cast<size_t>(index)});
}

void Canvas::select(std::vector<size_t> indexes) {
    cancel_drag();  // what was dragged is not what is chosen now
    selection_ = std::move(indexes);
    selection_changed();
}

void Canvas::selection_changed() {
    turns_ = grouped_ = false;
    const Json &objects = document_.objects();
    // While a change is under way the drawing can be ahead of the picture; refresh() then comes here again.
    if (selected() >= 0 && static_cast<size_t>(selected()) < shapes_.size() && shapes_.size() == objects.size()) {
        const Json &object = objects.at(selection_.back());
        turns_ = !object.contains("surface") && shapes_[selection_.back()].points > 0;
        if (turns_) pivot_ = rotation_pivot(object);
        const std::vector<size_t> members = group_members(objects, selection_.back());
        grouped_ = members.size() > 1;
        if (grouped_) {
            group_ = shapes_[members[0]].box;
            for (const size_t index : members) group_ = joined(group_, shapes_[index].box);
        }
    }
    repaint_all();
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
    repaint_all();
}

void Canvas::show_progress(double share) {
    progress_ = std::max(0.0, std::min(1.0, share));
    repaint_all();
}

void Canvas::add_overlay(std::function<void(QPainter &, const Canvas &)> paint) {
    overlays_.push_back(std::move(paint));
    update();
}

void Canvas::set_tool(CanvasTool *tool) {
    if (tool == tool_) return;
    cancel_drag();
    CanvasTool *was = tool_;
    tool_ = tool;
    if (was) was->ended();
    setCursor(tool ? Qt::CrossCursor : Qt::ArrowCursor);
    if (tool) setFocus();  // Escape is for the tool, not for the button that began it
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
    repaint_all();
}

Point Canvas::snap(const Point &point, const std::vector<size_t> &without) const {
    const SnapSettings settings = snap_settings(document_.extra("placementSnap"));
    SnapPoints vertices(kSnapReach / scale_);
    if (settings.vertices)
        for (size_t i = 0; i < shapes_.size(); ++i)
            if (shapes_[i].visible && std::find(without.begin(), without.end(), i) == without.end()) vertices.add(document_.objects().at(i).at("paths"));
    Point out = point;
    snapped(out, vertices, settings);
    return out;
}

QPointF Canvas::to_screen(double x, double y) const { return {origin_.x() + x * scale_, origin_.y() - y * scale_}; }
QPointF Canvas::to_world(const QPointF &at) const { return {(at.x() - origin_.x()) / scale_, (origin_.y() - at.y()) / scale_}; }

void Canvas::paint_shape(QPainter &painter, size_t index, const QTransform &moved) const {
    const Drawn &shape = shapes_[index];
    if (!shape.visible) return;
    const bool chosen = this->chosen(index);
    painter.setPen(QPen(chosen ? QColor("#c77829") : shape.color, chosen ? 2.5 : 1.5, shape.output ? Qt::SolidLine : Qt::DashLine));
    const QTransform to = moved * view();
    const QRectF seen = QRectF(rect()).adjusted(-20, -20, 20, 20);
    QPolygonF run;
    const auto flush = [&] {
        if (run.size() > 1) painter.drawPolyline(run);
        run.clear();
    };
    // Only what can be seen: no steps within a pixel, and nothing beyond an edge of the view.
    for (const QPolygonF &line : shape.lines) {
        QPointF last;
        int last_side = 0;
        for (int i = 0; i < line.size(); ++i) {
            const QPointF at = to.map(line[i]);
            const int side = beyond(at, seen);
            if (i > 0) {
                if (i + 1 < line.size() && std::fabs(at.x() - last.x()) < .7 && std::fabs(at.y() - last.y()) < .7) continue;
                if (side & last_side) flush();
                else {
                    if (run.isEmpty()) run << last;
                    run << at;
                }
            }
            last = at;
            last_side = side;
        }
        flush();
    }
}

void Canvas::paint_still(QPainter &painter) const {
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
    // To the 2000 mm Studio works with: a file may give any size of bed.
    for (double x = step; x < std::min(width, 2000.0); x += step) painter.drawLine(to_screen(x, 0), to_screen(x, height));
    for (double y = step; y < std::min(height, 2000.0); y += step) painter.drawLine(to_screen(0, y), to_screen(width, y));
    painter.setPen(QPen(QColor("#8fa3ad"), 1));
    painter.drawRect(stock);
    painter.setPen(QColor("#5a6b74"));
    painter.drawText(QRectF(stock.right() - 200, stock.bottom() + 4, 200, 20), Qt::AlignRight, QString("%1 × %2 mm").arg(width).arg(height));

    size_t points = 0;
    for (const Drawn &shape : shapes_) points += shape.points;
    painter.setRenderHint(QPainter::Antialiasing, drag_ != Drag::View || points <= kSmooth);
    for (size_t i = 0; i < shapes_.size(); ++i)
        if (std::find(live_.begin(), live_.end(), i) == live_.end()) paint_shape(painter, i, QTransform());
    painter.save();
    painter.setTransform(view(), true);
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
    painter.setRenderHint(QPainter::Antialiasing);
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
}

void Canvas::paint_selection(QPainter &painter) const {
    if (std::any_of(selection_.begin(), selection_.end(), [this](size_t index) { return index >= shapes_.size(); })) return;
    const QTransform to = (begun_ ? moved_ : QTransform()) * view();
    const auto outline = [&](const Box &box) {
        QPolygonF corners;
        for (const Point &p : {Point{box[0], box[1]}, Point{box[2], box[1]}, Point{box[2], box[3]}, Point{box[0], box[3]}}) corners << to.map(point_of(p));
        painter.drawPolygon(corners);
    };
    if (grouped_ && shapes_[selection_.back()].visible) {
        painter.setPen(QPen(QColor("#176a9a"), 1, Qt::DashLine));
        outline(group_);
    }
    painter.setPen(QPen(QColor("#c77829"), 1, Qt::DashLine));
    for (const size_t index : selection_)
        if (shapes_[index].visible && shapes_[index].points) outline(shapes_[index].box);
    const std::vector<Handle> all = handles();
    if (!all.empty() && all.back().drag == Drag::Turn) {
        painter.setPen(QPen(QColor("#a95c10"), 1, Qt::DashLine));
        painter.drawLine(to.map(point_of(pivot_)), all.back().at);
    }
    painter.setBrush(Qt::white);
    for (const Handle &handle : all) {
        if (handle.drag == Drag::Resize) {
            painter.setPen(QPen(QColor("#c77829"), 2));
            painter.drawRect(QRectF(handle.at - QPointF(4, 4), QSizeF(8, 8)));
            continue;
        }
        const bool pivot = handle.drag == Drag::Pivot;
        painter.setPen(QPen(QColor(pivot ? "#176a9a" : "#c77829"), 2));
        painter.drawEllipse(handle.at, 7, 7);
        if (pivot) {
            painter.setPen(QPen(QColor("#176a9a"), 1));
            painter.drawLine(handle.at - QPointF(4, 0), handle.at + QPointF(4, 0));
            painter.drawLine(handle.at - QPointF(0, 4), handle.at + QPointF(0, 4));
        }
    }
    painter.setBrush(Qt::NoBrush);
}

void Canvas::paintEvent(QPaintEvent *) {
    const QSize pixels = size() * devicePixelRatioF();
    if (stale_ || still_.size() != pixels) {
        still_ = QPixmap(pixels);
        still_.setDevicePixelRatio(devicePixelRatioF());
        QPainter still(&still_);
        paint_still(still);
        stale_ = false;
    }
    QPainter painter(this);
    painter.drawPixmap(0, 0, still_);
    size_t points = 0;
    for (const size_t index : live_) points += shapes_[index].points;
    painter.setRenderHint(QPainter::Antialiasing, points <= kSmooth);
    for (const size_t index : live_) paint_shape(painter, index, moved_);
    painter.setRenderHint(QPainter::Antialiasing);
    paint_selection(painter);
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
    if (over_) {
        painter.setPen(QPen(QColor("#176a9a"), 3, Qt::DashLine));
        painter.drawRect(QRectF(rect()).adjusted(3, 3, -3, -3));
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
    repaint_all();
    event->accept();
}

// ---- the handles and what they are dragged to ----------------------------------------------------------------

std::vector<Canvas::Handle> Canvas::handles() const {
    std::vector<Handle> out;
    if (selection_.empty() || selection_.back() >= shapes_.size() || !shapes_[selection_.back()].visible || !shapes_[selection_.back()].points) return out;
    const Box &box = shapes_[selection_.back()].box;
    const QTransform to = (begun_ ? moved_ : QTransform()) * view();
    // On a shape too small for all of them, those in the middle would cover it: it could not be taken hold of.
    const bool wide = (box[2] - box[0]) * scale_ >= 28, high = (box[3] - box[1]) * scale_ >= 28;
    for (const auto &[x, y] : {std::pair{-1, -1}, {0, -1}, {1, -1}, {1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}}) {
        if ((!x && !wide) || (!y && !high)) continue;
        const auto along = [](int side, double low, double high) { return side < 0 ? low : side > 0 ? high : (low + high) / 2; };
        out.push_back({Drag::Resize, x, y, to.map(QPointF(along(x, box[0], box[2]), along(y, box[1], box[3])))});
    }
    if (!turns_) return out;
    if (wide || high) out.push_back({Drag::Pivot, 0, 0, to.map(point_of(pivot_))});
    const double top = std::min(document_.number("height") + 8, box[3] + 25 / scale_);
    out.push_back({Drag::Turn, 0, 0, to.map(QPointF((box[0] + box[2]) / 2, top))});
    return out;
}

Canvas::Handle Canvas::handle_at(const QPointF &at) const {
    Handle best;
    double nearest = 0;
    for (const Handle &handle : handles()) {
        const QPointF off = handle.at - at;
        const bool on = handle.drag == Drag::Resize ? std::fabs(off.x()) <= 5 && std::fabs(off.y()) <= 5 : std::hypot(off.x(), off.y()) <= 8;
        const double distance = std::hypot(off.x(), off.y());
        if (on && (best.drag == Drag::None || distance <= nearest)) best = handle, nearest = distance;
    }
    return best;
}

void Canvas::begin(const Handle &handle, const QPointF &world) {
    drag_ = handle.drag;
    held_ = handle;
    begun_ = refused_ = false;
    start_ = anchor_ = point_of(world);
    const Json &objects = document_.objects();
    const std::vector<size_t> dragged = drag_ == Drag::Object ? with_groups(objects, selection_) : std::vector<size_t>{selection_.back()};
    box_ = shapes_[dragged[0]].box;
    for (const size_t index : dragged) box_ = joined(box_, shapes_[index].box);
    if (drag_ == Drag::Object || drag_ == Drag::Resize) {
        vertices_ = SnapPoints(kSnapReach / scale_);
        if (snap_settings(document_.extra("placementSnap")).vertices)
            for (size_t i = 0; i < shapes_.size(); ++i)
                if (shapes_[i].visible && std::find(dragged.begin(), dragged.end(), i) == dragged.end()) vertices_.add(objects.at(i).at("paths"));
        // Taken near one of its vertices, that vertex is what goes to the grid or to another.
        double least = kSnapReach / scale_ * kSnapReach / scale_;
        for (const QPolygonF &line : shapes_[selection_.back()].lines)
            for (const QPointF &p : line) {
                const double dx = p.x() - start_[0], dy = p.y() - start_[1], d = dx * dx + dy * dy;
                if (d <= least) anchor_ = point_of(p), least = d;
            }
    }
    live_ = dragged;
    moved_ = QTransform();
    by_ = {};
    turn_ = 0;
}

void Canvas::drag_to(const Point &world, Qt::KeyboardModifiers keys) {
    const double width = document_.number("width"), height = document_.number("height");
    const auto place = [&](Point &p) { return !(keys & Qt::AltModifier) && snapped(p, vertices_, snap_settings(document_.extra("placementSnap"))); };
    if (!begun_) {
        begun_ = true;
        stale_ = true;  // without what is dragged
    }
    if (drag_ == Drag::Object) {
        Point target{anchor_[0] + world[0] - start_[0], anchor_[1] + world[1] - start_[1]};
        const bool exact = place(target);
        for (size_t axis = 0; axis < 2; ++axis) {
            const double by = target[axis] - anchor_[axis];
            by_[axis] = std::max(-box_[axis], std::min((axis ? height : width) - box_[axis + 2], exact ? by : tenth(by)));
        }
        moved_ = QTransform::fromTranslate(by_[0], by_[1]);
    } else if (drag_ == Drag::Resize) {
        Point to = world;
        if (!place(to)) to = {tenth(to[0]), tenth(to[1])};
        Box next = box_;
        if (held_.x < 0) next[0] = std::max(0.0, std::min(box_[2] - .1, to[0]));
        if (held_.x > 0) next[2] = std::min(width, std::max(box_[0] + .1, to[0]));
        if (held_.y < 0) next[1] = std::max(0.0, std::min(box_[3] - .1, to[1]));
        if (held_.y > 0) next[3] = std::min(height, std::max(box_[1] + .1, to[1]));
        const double sx = box_[2] > box_[0] ? (next[2] - next[0]) / (box_[2] - box_[0]) : 1;
        const double sy = box_[3] > box_[1] ? (next[3] - next[1]) / (box_[3] - box_[1]) : 1;
        moved_ = QTransform(sx, 0, 0, sy, box_[2] > box_[0] ? next[0] - box_[0] * sx : 0, box_[3] > box_[1] ? next[1] - box_[1] * sy : 0);
    } else if (drag_ == Drag::Turn) {
        if (std::hypot(world[0] - pivot_[0], world[1] - pivot_[1]) < 1e-6) return;
        const double turn = turn_between(start_, world, pivot_, keys & Qt::ShiftModifier);
        const Affine by = turn_about(pivot_, turn);
        for (const QPolygonF &line : shapes_[selection_.back()].lines)
            for (const QPointF &p : line) {
                const Point at = by(point_of(p));
                if (at[0] >= -1e-8 && at[1] >= -1e-8 && at[0] <= width + 1e-8 && at[1] <= height + 1e-8) continue;
                if (!refused_) emit said("Rotation exceeds the work area. Move the object inward or change the pivot.", true);
                refused_ = true;
                return;
            }
        turn_ = turn;
        moved_ = QTransform(by.a, by.b, by.c, by.d, by.e, by.f);
    } else if (drag_ == Drag::Pivot) {
        pivot_ = {within(world[0], 0, width), within(world[1], 0, height)};
    }
    update();
}

void Canvas::cancel_drag() {
    if (drag_ == Drag::None) return;
    drag_ = Drag::None;
    begun_ = false;
    live_.clear();
    selection_changed();  // the pivot goes back too
}

void Canvas::mousePressEvent(QMouseEvent *event) {
    if (drag_ != Drag::None) return;
    from_ = event->position();
    if (event->button() == Qt::MiddleButton || event->button() == Qt::RightButton) {
        drag_ = Drag::View;
        return;
    }
    if (event->button() != Qt::LeftButton) return;
    const QPointF world = to_world(from_);
    if (tool_ && tool_->press(*this, world, event)) return;
    if (const Handle handle = handle_at(from_); handle.drag != Drag::None) {
        const Json &object = document_.objects().at(selection_.back());
        if (handle.drag == Drag::Resize && object.contains("gear")) return emit said("Change the selected gear module in Properties to resize it.", true);
        if (handle.drag == Drag::Resize && object.contains("surface")) return emit said("Use relief setup for this object.", true);
        if (handle.drag == Drag::Resize && has_depths_for_its_size(object)) return emit said("This object has depths for its size. Make it again at the size you want.", true);
        if (handle.drag == Drag::Turn) emit said("Drag to rotate; Shift snaps to 15°. Escape cancels.", false);
        if (handle.drag == Drag::Pivot) emit said("Drag pivot; double-click resets it to centre.", false);
        return begin(handle, world);
    }
    const int hit = document_.at(world.x(), world.y(), kReach / scale_);
    if (event->modifiers() & Qt::ShiftModifier && hit >= 0) {  // adds to the selection, or takes from it
        const auto index = static_cast<size_t>(hit);
        const auto found = std::find(selection_.begin(), selection_.end(), index);
        if (found == selection_.end()) selection_.push_back(index);
        else selection_.erase(found);
        selection_changed();
        emit picked(selected());
        return;
    }
    if (hit < 0 || !chosen(static_cast<size_t>(hit))) select(hit);
    else if (selected() != hit) {
        selection_.erase(std::find(selection_.begin(), selection_.end(), static_cast<size_t>(hit)));
        selection_.push_back(static_cast<size_t>(hit));
        selection_changed();
    }
    if (hit < 0) {
        drag_ = Drag::View;
    } else {
        begin({Drag::Object, 0, 0, {}}, world);
    }
    emit picked(hit);
}

void Canvas::mouseMoveEvent(QMouseEvent *event) {
    const QPointF world = to_world(event->position());
    emit pointed(world.x(), world.y());
    if (drag_ == Drag::None && tool_ && tool_->move(*this, world, event)) return;
    if (drag_ == Drag::None) {
        if (tool_) return;
        const Handle over = handle_at(event->position());
        setCursor(over.drag == Drag::Turn || over.drag == Drag::Pivot ? Qt::CrossCursor
                  : over.drag == Drag::None                          ? Qt::ArrowCursor
                  : !over.x                                          ? Qt::SizeVerCursor
                  : !over.y                                          ? Qt::SizeHorCursor
                  : over.x == over.y                                 ? Qt::SizeBDiagCursor
                                                                     : Qt::SizeFDiagCursor);
    } else if (drag_ == Drag::View) {
        origin_ += event->position() - from_;
        from_ = event->position();
        fitted_ = false;
        repaint_all();
    } else if (begun_ || (event->position() - from_).manhattanLength() >= 4) {  // a shaking hand that only picks moves nothing
        drag_to(point_of(world), event->modifiers());
    }
}

void Canvas::mouseReleaseEvent(QMouseEvent *event) {
    if (drag_ == Drag::None && tool_ && tool_->release(*this, to_world(event->position()), event)) return;
    const Drag was = drag_;
    const bool dragged = begun_;
    const Point pivot = pivot_;
    cancel_drag();
    if (!dragged) return;
    if (was == Drag::Object && (by_[0] != 0 || by_[1] != 0)) emit moved(by_[0], by_[1]);
    if (was == Drag::Resize && !moved_.isIdentity()) emit resized(moved_.m11(), moved_.m22(), moved_.dx(), moved_.dy());
    if (was == Drag::Turn && turn_ != 0) emit turned(turn_);
    if (was == Drag::Pivot) emit pivot_moved(pivot[0], pivot[1]);
}

void Canvas::mouseDoubleClickEvent(QMouseEvent *event) {
    if (tool_ && tool_->double_click(*this, to_world(event->position()), event)) return;
    if (handle_at(event->position()).drag == Drag::Pivot) return emit pivot_reset();
    mousePressEvent(event);
    if (drag_ == Drag::Object) emit opened(selected());
}

void Canvas::keyPressEvent(QKeyEvent *event) {
    const bool escape = event->key() == Qt::Key_Escape;
    if (escape && drag_ != Drag::None) {
        cancel_drag();
    } else if (tool_) {
        const bool taken = tool_->key(*this, event);
        if (taken && !escape) return;
        if (!taken && escape) set_tool(nullptr);
    }
    QWidget::keyPressEvent(event);  // on to the window, where Escape stops a running machine
}

void Canvas::focusOutEvent(QFocusEvent *event) {
    cancel_drag();
    QWidget::focusOutEvent(event);
}

void Canvas::changeEvent(QEvent *event) {
    if (event->type() == QEvent::ActivationChange && !isActiveWindow()) cancel_drag();
    QWidget::changeEvent(event);
}

// ---- a shape dropped from its button --------------------------------------------------------------------------

void Canvas::dragEnterEvent(QDragEnterEvent *event) {
    if (!event->mimeData()->hasFormat(kShapeMime)) return event->ignore();  // a file: the window takes it
    event->setDropAction(Qt::CopyAction);
    event->accept();
    over_ = true;
    update();
}

void Canvas::dragLeaveEvent(QDragLeaveEvent *) {
    over_ = false;
    update();
}

void Canvas::dropEvent(QDropEvent *event) {
    over_ = false;
    update();
    const QPointF world = to_world(event->position());
    event->acceptProposedAction();
    emit shape_dropped(QString::fromUtf8(event->mimeData()->data(kShapeMime)), world.x(), world.y());
}

}  // namespace desktop
}  // namespace kerfkite
