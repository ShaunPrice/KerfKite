#include "sketch_dialog.hpp"

#include <QBoxLayout>
#include <QCloseEvent>
#include <QDialog>
#include <QGridLayout>
#include <QGroupBox>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollArea>
#include <algorithm>
#include <cmath>

#include "../../form.hpp"
#include "../core/sketch.hpp"

namespace kerfkite {
namespace desktop {
namespace solid {

namespace {

// The plane the profile lies in, and the mouse on it.
class Plane : public QWidget {
public:
    explicit Plane(Sketch &sketch) : sketch_(sketch) {
        setObjectName("sketch-plane");
        setAccessibleName("Editable planar sketch");
        setMinimumSize(420, 300);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        setMouseTracking(false);
    }
    std::function<double()> grid;               // the step, 0 for none
    std::function<void(size_t)> pick_edge;      // while a crossing is trimmed
    std::function<void(size_t)> pick_point;
    std::function<void(QPointF)> add_point, drag_point;
    std::function<void(size_t, QPointF)> drag_handle;
    bool trimming = false, asleep = false;
    size_t first = 0, second = 2;
    bool around = false;

    void fit() {
        double left = 0, right = 0, low = 0, high = 0;
        const auto take = [&](const P2 &p) {
            left = std::min(left, p[0]), right = std::max(right, p[0]);
            low = std::min(low, p[1]), high = std::max(high, p[1]);
        };
        for (const P2 &p : sketch_.coords) take(p);
        for (const Json &pair : sketch_.handles)
            for (const Json &p : pair) take(point(p));
        middle_ = QPointF((left + right) / 2, (low + high) / 2);
        scale_ = std::min((width() - 90) / std::max(12.0, right - left), (height() - 90) / std::max(12.0, high - low));
        fitted_ = true;
        update();
    }
    // The solver may have moved points out of the picture.
    void keep_in_view() {
        if (drag_ != Drag::None) return;
        for (const P2 &p : sketch_.coords)
            if (!rect().contains(to_screen(p).toPoint())) return fit();
    }
    QPointF to_screen(const P2 &p) const { return {width() / 2.0 + (p[0] - middle_.x()) * scale_, height() / 2.0 - (p[1] - middle_.y()) * scale_}; }
    QPointF to_world(const QPointF &p) const { return {(p.x() - width() / 2.0) / scale_ + middle_.x(), middle_.y() - (p.y() - height() / 2.0) / scale_}; }

protected:
    void resizeEvent(QResizeEvent *) override {
        if (fitted_) fit();
    }
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.fillRect(rect(), QColor("#f7fafb"));
        double step = grid ? grid() : 0;
        const QPointF zero = to_screen({0, 0});
        if (step > 0) {
            while (step * scale_ < 10) step *= 10;  // the snap stays as it is set
            painter.setPen(QPen(QColor("#dde7ea"), 1));
            const double gap = step * scale_;
            for (double x = std::fmod(std::fmod(zero.x(), gap) + gap, gap); x < width(); x += gap) painter.drawLine(QPointF(x, 0), QPointF(x, height()));
            for (double y = std::fmod(std::fmod(zero.y(), gap) + gap, gap); y < height(); y += gap) painter.drawLine(QPointF(0, y), QPointF(width(), y));
        }
        painter.setPen(QPen(QColor("#8ea6af"), 1.4));
        painter.drawLine(QPointF(zero.x(), 0), QPointF(zero.x(), height()));
        painter.drawLine(QPointF(0, zero.y()), QPointF(width(), zero.y()));
        painter.setPen(QColor("#5a6b74"));
        painter.drawText(QPointF(width() - 48, zero.y() - 6), sketch_.axis(0));
        painter.drawText(QPointF(zero.x() + 6, 14), sketch_.axis(1));

        const size_t n = sketch_.size();
        painter.setPen(QPen(QColor("#176a9a"), 2));
        painter.setBrush(QColor(23, 106, 154, 34));
        std::vector<int> all;
        for (size_t i = 0; i < n; ++i) all.push_back(static_cast<int>(i));
        if (!sketch_.outline.is_null()) {
            QPolygonF line;
            for (const Json &p : sketch_.outline) line << to_screen(point(p));
            painter.drawPolygon(line);
        } else if (n) {
            painter.drawPath(loop(sketch_.coords, all));
        }
        const size_t active = static_cast<size_t>(std::max(0, sketch_.active));
        if (!trimming && has_handles(active))
            for (size_t side = 0; side < 2; ++side) {
                const QPointF at = handle(active, side);
                painter.setPen(QPen(QColor("#a86016"), 1, Qt::DashLine));
                painter.drawLine(to_screen(sketch_.coords[(active + side) % n]), at);
                painter.setPen(QPen(QColor("#a86016"), 1.5));
                painter.setBrush(Qt::white);
                painter.drawRect(QRectF(at.x() - 5, at.y() - 5, 10, 10));
            }
        if (trimming) paint_trim(painter);
        for (size_t i = 0; i < n; ++i) {
            const bool chosen = static_cast<int>(i) == sketch_.active;
            const QPointF at = to_screen(sketch_.coords[i]);
            painter.setPen(QPen(QColor(chosen ? "#a86016" : "#176a9a"), 2));
            painter.setBrush(chosen ? QColor("#f1b25e") : QColor(Qt::white));
            painter.drawEllipse(at, chosen ? 7 : 5, chosen ? 7 : 5);
            painter.setPen(QColor("#1f343d"));
            painter.drawText(at + QPointF(10, -8), QString::number(i + 1));
        }
    }
    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() != Qt::LeftButton || asleep) return;
        const QPointF at = event->position();
        from_ = at;
        const auto near = [&](const QPointF &to, double reach) { return QLineF(at, to).length() <= reach; };
        if (trimming) {
            for (size_t i = 0; i < sketch_.size(); ++i)
                if (!sketch_.has_curve(i) && distance(at, to_screen(sketch_.coords[i]), to_screen(sketch_.coords[(i + 1) % sketch_.size()])) <= 7)
                    return pick_edge(i);
            return;
        }
        const size_t active = static_cast<size_t>(std::max(0, sketch_.active));
        if (has_handles(active))
            for (size_t side = 0; side < 2; ++side)
                if (near(handle(active, side), 8)) {
                    drag_ = Drag::Handle;
                    side_ = side;
                    return;
                }
        for (size_t i = sketch_.size(); i-- > 0;)
            if (near(to_screen(sketch_.coords[i]), 9)) {
                drag_ = Drag::Point;
                return pick_point(i);
            }
        add_point(to_world(at));
    }
    void mouseMoveEvent(QMouseEvent *event) override {
        if (drag_ == Drag::None || QLineF(from_, event->position()).length() < 2) return;
        if (drag_ == Drag::Point) drag_point(to_world(event->position()));
        else drag_handle(side_, to_world(event->position()));
    }
    void mouseReleaseEvent(QMouseEvent *) override { drag_ = Drag::None; }

private:
    static double distance(const QPointF &at, const QPointF &a, const QPointF &b) {
        const QPointF along = b - a, to = at - a;
        const double length = QPointF::dotProduct(along, along), t = length > 0 ? std::max(0.0, std::min(1.0, QPointF::dotProduct(to, along) / length)) : 0;
        return QLineF(at, a + along * t).length();
    }
    bool has_handles(size_t i) const { return !sketch_.handles.is_null() && i < sketch_.handles.size() && !sketch_.handles.at(i).is_null(); }
    QPointF handle(size_t i, size_t side) const { return to_screen(point(sketch_.handles.at(i).at(side))); }
    // The loop through these points; edges[k] is the sketch's edge from the k-th, or kNew for a straight one.
    QPainterPath loop(const std::vector<P2> &points, const std::vector<int> &edges) const {
        QPainterPath path(to_screen(points[0]));
        for (size_t k = 0; k < points.size(); ++k) {
            const QPointF next = to_screen(points[(k + 1) % points.size()]);
            const int edge = edges[k];
            if (edge != kNew && has_handles(static_cast<size_t>(edge)))
                path.cubicTo(handle(static_cast<size_t>(edge), 0), handle(static_cast<size_t>(edge), 1), next);
            else path.lineTo(next);
        }
        return path;
    }
    void paint_trim(QPainter &painter) {
        const size_t n = sketch_.size();
        for (const auto &[edge, color] : {std::pair{first, "#8d5600"}, {second, "#405790"}}) {
            if (edge >= n || sketch_.has_curve(edge)) continue;
            painter.setPen(QPen(QColor(color), 3));
            painter.drawLine(to_screen(sketch_.coords[edge]), to_screen(sketch_.coords[(edge + 1) % n]));
        }
        const Crossing hit = sketch_.crossing(first, second, around);
        if (!hit.found) return;
        std::vector<P2> points{hit.at};
        std::vector<int> edges{kNew};
        for (size_t k = 0; k < hit.kept.size(); ++k) {
            points.push_back(sketch_.coords[static_cast<size_t>(hit.kept[k])]);
            edges.push_back(k + 1 < hit.kept.size() ? hit.kept[k] : kNew);
        }
        painter.setPen(QPen(QColor("#13714e"), 3));
        painter.setBrush(QColor(20, 164, 120, 68));
        painter.drawPath(loop(points, edges));
        painter.setPen(QPen(QColor("#13714e"), 2));
        painter.setBrush(Qt::white);
        painter.drawEllipse(to_screen(hit.at), 5, 5);
    }

    Sketch &sketch_;
    QPointF middle_, from_;
    double scale_ = 1;
    bool fitted_ = true;
    size_t side_ = 0;
    enum class Drag { None, Point, Handle } drag_ = Drag::None;
};

class SketchDialog : public QDialog {
public:
    SketchDialog(Editor &editor, Sketch sketch, const std::string &trouble, std::function<void(const Json &)> apply)
        : QDialog(editor.window()), editor_(editor), sketch_(std::move(sketch)), apply_(std::move(apply)), plane_(new Plane(sketch_)) {
        setObjectName("sketch-dialog");
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowTitle("Sketch plane");
        open_at(this, 1020, 700);
        auto *row = new QHBoxLayout(this);
        auto *left = new QVBoxLayout;
        row->addLayout(left, 1);
        left->addWidget(hint("Click empty space to insert a point after the selected vertex. Drag a vertex to move it. A linked coordinate follows its parameter."));
        left->addWidget(plane_, 1);
        left->addWidget(position_ = label("sketch-position"));
        left->addWidget(freedom_ = label("sketch-dof"));
        left->addWidget(status_ = label("sketch-status"));
        status_->setProperty("caution", true);
        auto *right = new QVBoxLayout;
        row->addLayout(right);
        auto *scroll = new QScrollArea;
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setFixedWidth(370);
        right->addWidget(scroll, 1);
        tools_ = new QWidget;
        auto *column = new QVBoxLayout(tools_);
        column->setContentsMargins(4, 0, 4, 0);
        column->addWidget(grid_box());
        column->addWidget(trim_ = trim_box());
        column->addWidget(point_ = point_box());
        column->addWidget(curve_ = curve_box());
        column->addWidget(relations_ = relation_box());
        column->addStretch(1);
        scroll->setWidget(tools_);
        auto *end = new QHBoxLayout;
        right->addLayout(end);
        end->addWidget(done_ = push("sketch-apply", "Apply sketch", this, [this] { finish(); }));
        end->addWidget(push("sketch-cancel", "Cancel sketch", this, [this] { QDialog::reject(); }));

        plane_->grid = [this] { return step_->value(); };
        plane_->pick_edge = [this](size_t edge) {
            (picks_first_ ? first_ : second_)->setCurrentIndex(static_cast<int>(edge));
            picks_first_ = !picks_first_;
        };
        plane_->pick_point = [this](size_t i) {
            sketch_.active = static_cast<int>(i);
            tell({});
            refresh();
        };
        plane_->add_point = [this](QPointF at) {
            if (attempt([&] { return sketch_.insert(place(at)); })) list_relations();
        };
        plane_->drag_point = [this](QPointF at) { attempt([&] { return sketch_.drag_point(place(at)); }); };
        plane_->drag_handle = [this](size_t side, QPointF at) { attempt([&] { return sketch_.drag_handle(side, place(at)); }); };
        settle_.setSingleShot(true);
        settle_.setInterval(100);
        connect(&settle_, &QTimer::timeout, this, [this] { ask_for(sketch_.solve(), true); });
        trim_->hide();
        list_relations();
        tell(trouble);
        refresh();
        plane_->fit();
    }

    void reject() override {  // Escape
        if (plane_->trimming) end_trim();
        else QDialog::reject();
    }

private:
    QLabel *label(const char *name) {
        auto *made = new QLabel;
        made->setObjectName(name);
        made->setWordWrap(true);
        made->setTextInteractionFlags(Qt::TextSelectableByMouse);
        return made;
    }
    QGroupBox *box(const QString &title, QGridLayout *&grid) {
        auto *made = new QGroupBox(title);
        grid = new QGridLayout(made);
        grid->setContentsMargins(8, 6, 8, 8);
        return made;
    }
    template <class Field> Field *named(Field *field, const QString &label) {
        field->setAccessibleName(label);
        return field;
    }
    QLineEdit *line(const char *name, const QString &label) {
        auto *made = named(new QLineEdit, label);
        made->setObjectName(name);
        made->setMaxLength(160);
        return made;
    }

    QGroupBox *grid_box() {
        QGridLayout *grid;
        auto *made = box("Grid", grid);
        step_ = named(number_field("sketch-step", 0.001, 100000, 1, 3, 1, "mm"), "Grid step (mm)");
        connect(step_, &QDoubleSpinBox::valueChanged, plane_, [this] { plane_->update(); });
        snap_ = new QCheckBox("Snap to grid");
        snap_->setObjectName("sketch-snap");
        snap_->setChecked(true);
        grid->addWidget(new QLabel("Grid step"), 0, 0);
        grid->addWidget(step_, 0, 1);
        grid->addWidget(snap_, 1, 0, 1, 2);
        grid->addWidget(push("sketch-fit", "Fit sketch", this, [this] { plane_->fit(); }), 2, 0);
        grid->addWidget(cross_ = push("sketch-trim", "Trim crossing", this, [this] { plane_->trimming ? end_trim() : begin_trim(); }), 2, 1);
        return made;
    }

    QGroupBox *trim_box() {
        QGridLayout *grid;
        auto *made = box("Join crossing edges", grid);
        grid->addWidget(hint("Pick two edges on the drawing or use their numbers. Choose the portion to keep and check the highlighted loop."), 0, 0, 1, 2);
        first_ = named(choice_field("sketch-first", {}), "First edge");
        second_ = named(choice_field("sketch-second", {}), "Second edge");
        retain_ = named(choice_field("sketch-retain", {{"0", "Between the two edges"}, {"1", "Around the closing edge"}}), "Retained loop");
        int row = 1;
        for (const auto &[words, field] : {std::pair{"First edge", first_}, {"Second edge", second_}, {"Retained loop", retain_}}) {
            grid->addWidget(new QLabel(words), row, 0);
            grid->addWidget(field, row++, 1);
            connect(field, &QComboBox::currentIndexChanged, this, [this] {
                if (plane_->trimming) show_trim();
            });
        }
        grid->addWidget(cut_ = push("sketch-cut", "Keep highlighted loop", this, [this] {
            if (!attempt([&] { return sketch_.trim(plane_->first, plane_->second, plane_->around); })) return;
            const QString told = status_->text();
            list_relations();
            end_trim();
            tell(text(told));
        }), row, 0, 1, 2);
        grid->addWidget(push("sketch-quit", "Cancel trim", this, [this] { end_trim(); }), row + 1, 0, 1, 2);
        return made;
    }

    QGroupBox *point_box() {
        QGridLayout *grid;
        auto *made = box("Vertex", grid);
        vertex_ = named(choice_field("sketch-vertex", {}), "Vertex");
        axis_ = named(choice_field("sketch-axis", {{"0", sketch_.axis(0)}, {"1", sketch_.axis(1)}}), "Coordinate");
        link_ = named(choice_field("sketch-link", {}), "Driving parameter");
        radius_ = line("sketch-radius", "Corner fillet radius (mm or parameter)");
        grid->addWidget(new QLabel("Vertex"), 0, 0);
        grid->addWidget(vertex_, 0, 1);
        grid->addWidget(new QLabel("Coordinate"), 1, 0);
        grid->addWidget(axis_, 1, 1);
        grid->addWidget(new QLabel("Driving parameter"), 2, 0);
        grid->addWidget(link_, 2, 1);
        connect(vertex_, &QComboBox::activated, this, [this](int i) {
            sketch_.active = i;
            refresh();
        });
        connect(axis_, &QComboBox::activated, this, [this] { refresh(); });
        grid->addWidget(assign_ = push("sketch-assign", "Link axis", this, [this] {
            attempt([&] { return sketch_.link(axis_->currentIndex(), text(link_->currentData().toString())); });
            plane_->fit();
        }), 3, 0);
        grid->addWidget(release_ = push("sketch-release", "Release axis", this, [this] { attempt([&] { return sketch_.release(axis_->currentIndex()); }); }), 3, 1);
        grid->addWidget(push("sketch-horizontal", "Make next edge horizontal", this, [this] { attempt([&] { return sketch_.align(1); }); }), 4, 0, 1, 2);
        grid->addWidget(push("sketch-vertical", "Make next edge vertical", this, [this] { attempt([&] { return sketch_.align(0); }); }), 5, 0, 1, 2);
        grid->addWidget(push("sketch-remove", "Remove vertex", this, [this] {
            if (attempt([&] { return sketch_.remove(); })) list_relations();
        }), 6, 0, 1, 2);
        grid->addWidget(new QLabel("Fillet radius"), 7, 0);
        grid->addWidget(radius_, 7, 1);
        grid->addWidget(push("sketch-round", "Set fillet", this, [this] {
            try_out([&] { return sketch_.fillet(text(radius_->text())); });
        }), 8, 0);
        grid->addWidget(sharpen_ = push("sketch-unround", "Remove fillet", this, [this] { attempt([&] { return sketch_.sharpen(); }); }), 8, 1);
        return made;
    }

    QGroupBox *curve_box() {
        QGridLayout *grid;
        auto *made = box(QString::fromUtf8("Cubic B\xc3\xa9zier edge"), grid);
        made->setCheckable(true);
        auto *inside = new QWidget;
        auto *fields = new QGridLayout(inside);
        fields->setContentsMargins(0, 0, 0, 0);
        grid->addWidget(inside, 0, 0);
        folds(made, inside);
        fields->addWidget(hint("The edge from the selected vertex to the next. Drag its two square handles, or enter dimensions below. Tangent alignment "
                               "follows the adjoining edge as "
                               "the sketch changes."),
                          0, 0, 1, 3);
        for (int side = 0; side < 2; ++side) {
            fields->addWidget(new QLabel(side ? "End control" : "Start control"), side + 1, 0);
            for (int k = 0; k < 2; ++k) {
                auto *field = line(side ? (k ? "sketch-control-1-1" : "sketch-control-1-0") : (k ? "sketch-control-0-1" : "sketch-control-0-0"),
                                   QString(side ? "End" : "Start") + " control " + sketch_.axis(k) + " (mm or parameter)");
                field->setPlaceholderText(sketch_.axis(k));
                control_[side][k] = field;
                fields->addWidget(field, side + 1, k + 1);
            }
        }
        starts_ = new QCheckBox("Tangent at start");
        starts_->setObjectName("sketch-tangent-start");
        ends_ = new QCheckBox("Tangent at end");
        ends_->setObjectName("sketch-tangent-end");
        fields->addWidget(starts_, 3, 0, 1, 3);
        fields->addWidget(ends_, 4, 0, 1, 3);
        fields->addWidget(push("sketch-save-curve", "Set cubic edge", this, [this] {
            try_out([&] {
                const auto typed = [this](int side, int k) { return text(control_[side][k]->text()); };
                return sketch_.curve({{{typed(0, 0), typed(0, 1)}, {typed(1, 0), typed(1, 1)}}}, starts_->isChecked(), ends_->isChecked());
            });
        }), 5, 0, 1, 2);
        fields->addWidget(straight_ = push("sketch-straight", "Make straight", this, [this] { attempt([&] { return sketch_.straighten(); }); }), 5, 2);
        straight_->setToolTip("Make edge straight");
        return made;
    }

    QGroupBox *relation_box() {
        QGridLayout *grid;
        auto *made = box("Geometric constraints", grid);
        made->setCheckable(true);
        auto *inside = new QWidget;
        auto *fields = new QGridLayout(inside);
        fields->setContentsMargins(0, 0, 0, 0);
        grid->addWidget(inside, 0, 0);
        folds(made, inside);
        made->setChecked(!sketch_.constraints.empty());
        fields->addWidget(hint("Fix a point, dimension a point pair, or relate two edges. Each edge starts at the selected point and ends at the next point."),
                          0, 0, 1, 2);
        relation_ = named(choice_field("sketch-relation-kind", {{"fixed", "Fixed point"},
                                                                {"distance", "Point distance"},
                                                                {"parallel", "Parallel edges"},
                                                                {"perpendicular", "Perpendicular edges"},
                                                                {"equal", "Equal edge lengths"},
                                                                {"angle", "Directed edge angle"}}),
                          "Relation");
        a_ = named(choice_field("sketch-ref-a", {}), "First reference");
        b_ = named(choice_field("sketch-ref-b", {}), "Second reference");
        value_ = line("sketch-val", "Dimension");
        fixed_y_ = line("sketch-fixed-y", "Fixed Y or Z (mm)");
        list_ = named(choice_field("sketch-rel-list", {}), "Existing constraints");
        fields->addWidget(new QLabel("Relation"), 1, 0);
        fields->addWidget(relation_, 1, 1);
        fields->addWidget(new QLabel("First reference"), 2, 0);
        fields->addWidget(a_, 2, 1);
        fields->addWidget(b_label_ = new QLabel("Second reference"), 3, 0);
        fields->addWidget(b_, 3, 1);
        fields->addWidget(value_label_ = new QLabel, 4, 0);
        fields->addWidget(value_, 4, 1);
        fields->addWidget(y_label_ = new QLabel(QString("Fixed ") + sketch_.axis(1) + " (mm)"), 5, 0);
        fields->addWidget(fixed_y_, 5, 1);
        for (QComboBox *each : {relation_, a_, b_}) connect(each, &QComboBox::activated, this, [this] { relation_form(); });
        fields->addWidget(push("sketch-add-rel", "Add constraint", this, [this] { relate("add"); }), 6, 0, 1, 2);
        fields->addWidget(new QLabel("Existing"), 7, 0);
        fields->addWidget(list_, 7, 1);
        connect(list_, &QComboBox::activated, this, [this] { load_relation(); });
        fields->addWidget(replace_ = push("sketch-change-rel", "Replace selected", this, [this] { relate("replace"); }), 8, 0);
        fields->addWidget(drop_ = push("sketch-remove-rel", "Remove selected", this, [this] { relate("remove"); }), 8, 1);
        return made;
    }

    static void folds(QGroupBox *box, QWidget *inside) {
        QObject::connect(box, &QGroupBox::toggled, inside, &QWidget::setVisible);
        box->setChecked(false);
        inside->hide();
    }

    // ---- edits
    void tell(const std::string &words) { status_->setText(text(words)); }
    P2 place(const QPointF &at) const { return snapped({at.x(), at.y()}, step_->value(), snap_->isChecked()); }
    bool attempt(const std::function<std::string()> &change) {
        bool done = true;
        try {
            tell(change());
        } catch (const std::exception &e) {
            tell(e.what());
            done = false;
        }
        if (sketch_.waiting) settle_.start();
        refresh();
        return done;
    }
    void try_out(const std::function<Trial()> &trial) {
        if (applying_ || plane_->trimming || sketch_.active < 0) return;
        try {
            ask_for(trial(), false);
        } catch (const std::exception &e) {
            tell(e.what());
        }
    }
    void ask_for(const Trial &trial, bool quiet) {
        const unsigned long long version = sketch_.revision;
        ask(
            editor_, this, "/api/solid-cad/sketch-points", trial.request,
            [this, trial, version, quiet](const Json &report) {
                if (applying_ || version != sketch_.revision || (trial.kind != Trial::Kind::Look && (plane_->trimming || trial.active != sketch_.active))) return;
                try {
                    const std::string told = sketch_.take(trial, report);
                    if (!quiet || !told.empty()) tell(told);
                    plane_->keep_in_view();
                    if (trial.kind == Trial::Kind::Relations) {
                        list_relations();
                        if (trial.action != "remove") list_->setCurrentIndex(static_cast<int>(trial.at));
                        load_relation();
                    }
                } catch (const std::exception &e) {
                    tell(e.what());
                }
                if (sketch_.waiting) settle_.start();
                refresh();
            },
            [this, version](const QString &trouble) {
                if (version == sketch_.revision) tell(text(trouble));
            });
    }
    void relate(const std::string &action) {
        try_out([&] {
            return sketch_.relation(action, static_cast<size_t>(std::max(0, list_->currentIndex())), text(relation_->currentData().toString()),
                                    static_cast<size_t>(a_->currentIndex()), static_cast<size_t>(b_->currentIndex()), text(value_->text()),
                                    text(fixed_y_->text()));
        });
    }
    void finish() {
        if (applying_) return;
        settle_.stop();
        applying_ = plane_->asleep = true;
        tools_->setEnabled(false);
        done_->setEnabled(false);
        const Json result = sketch_.result();
        ask(
            editor_, this, "/api/solid-cad/sketch-points", sketch_.solve(true).request,
            [this, result](const Json &) {
                const auto apply = apply_;
                QDialog::accept();
                apply(result);
            },
            [this](const QString &trouble) {
                tell(text(trouble));
                applying_ = plane_->asleep = false;
                tools_->setEnabled(true);
                if (sketch_.waiting) settle_.start();
                refresh();
            });
    }

    // ---- crossings
    void begin_trim() {
        plane_->trimming = false;
        const size_t n = sketch_.size();
        for (QComboBox *box : {first_, second_}) {
            box->clear();
            for (size_t i = 0; i < n; ++i) box->addItem(QString::fromUtf8("Points %1\xe2\x80\x93%2").arg(i + 1).arg((i + 1) % n + 1));
        }
        size_t first = 0, second = 2;
        for (size_t i = 0, found = 0; i < n && !found; ++i)
            for (size_t j = i + 2; j < n && !found; ++j)
                if (sketch_.crossing(i, j, retain_->currentIndex() == 1).found) first = i, second = j, found = 1;
        first_->setCurrentIndex(static_cast<int>(first));
        second_->setCurrentIndex(static_cast<int>(second));
        plane_->trimming = picks_first_ = true;
        trim_->show();
        show_trim();
        refresh();
    }
    void show_trim() {
        plane_->first = static_cast<size_t>(std::max(0, first_->currentIndex()));
        plane_->second = static_cast<size_t>(std::max(0, second_->currentIndex()));
        plane_->around = retain_->currentIndex() == 1;
        const Crossing hit = sketch_.crossing(plane_->first, plane_->second, plane_->around);
        cut_->setEnabled(hit.found);
        tell(hit.found ? "Retain " + std::to_string(hit.kept.size() + 1) + " vertices including the join."
                       : "Choose two nonadjacent straight edges with sharp endpoints and a crossing in both interiors.");
        plane_->update();
    }
    void end_trim() {
        plane_->trimming = false;
        trim_->hide();
        tell({});
        refresh();
    }

    // ---- fields
    void refresh() {
        const bool trims = plane_->trimming;
        const int active = sketch_.active, n = static_cast<int>(sketch_.size());
        while (vertex_->count() > n) vertex_->removeItem(vertex_->count() - 1);
        while (vertex_->count() < n) vertex_->addItem("Point " + QString::number(vertex_->count() + 1));
        vertex_->setCurrentIndex(active);
        if (static_cast<size_t>(link_->count()) != std::max<size_t>(1, sketch_.parameters.size()) || !link_->isEnabled() != sketch_.parameters.empty()) {
            const QString old = link_->currentData().toString();
            link_->clear();
            for (const auto &item : sketch_.parameters.items()) link_->addItem(text(item.key()), text(item.key()));
            if (sketch_.parameters.empty()) link_->addItem("No parameters", "");
            link_->setCurrentIndex(std::max(0, link_->findData(old)));
            link_->setEnabled(!sketch_.parameters.empty());
        }
        const Json *value = active >= 0 ? &sketch_.points.at(static_cast<size_t>(active)).at(static_cast<size_t>(axis_->currentIndex())) : nullptr;
        assign_->setEnabled(value && !sketch_.parameters.empty());
        release_->setEnabled(value && driven(*value));
        const size_t at = static_cast<size_t>(std::max(0, active));
        const QString round = value ? text(value_text(sketch_.fillets.at(at))) : QString();
        if (!radius_->hasFocus() || shown_ != active) radius_->setText(round);
        sharpen_->setEnabled(value && sketch_.has_fillet(at));
        curve_form(value != nullptr);
        point_->setEnabled(!trims && value);
        curve_->setEnabled(!trims && value);
        relations_->setEnabled(!trims);
        cross_->setEnabled(trims || n >= 4);
        done_->setEnabled(!trims && !applying_ && n >= 3);
        position_->setText(text(sketch_.position()));
        freedom_->setText(text(sketch_.freedom()));
        shown_ = active;
        plane_->update();
    }
    void curve_form(bool any) {
        const size_t at = static_cast<size_t>(std::max(0, sketch_.active));
        straight_->setEnabled(any && sketch_.has_curve(at));
        if (!any) return;
        // Written anew only when the edge is another one or has changed: what is being typed stays.
        const auto controls = sketch_.curve_defaults();
        const Json edge = sketch_.curves.at(at);
        const P2 a = sketch_.coords[at], b = sketch_.coords[(at + 1) % sketch_.size()];
        const Json key = Json::array({static_cast<long long>(at), edge, point(a), point(b)});
        if (key == curve_key_) return;
        curve_key_ = key;
        for (size_t side = 0; side < 2; ++side)
            for (size_t k = 0; k < 2; ++k) control_[side][k]->setText(text(controls[side][k]));
        starts_->setChecked(bool_of(edge, "tangentStart"));
        ends_->setChecked(bool_of(edge, "tangentEnd"));
    }
    void list_relations() {
        const int n = static_cast<int>(sketch_.size());
        for (QComboBox *box : {a_, b_}) {
            box->clear();
            for (int i = 0; i < n; ++i) box->addItem(QString::number(i + 1));
        }
        if (n > 1) b_->setCurrentIndex(1);
        list_->clear();
        for (size_t i = 0; i < sketch_.constraints.size(); ++i) list_->addItem(text(sketch_.relation_label(i)));
        list_->setCurrentIndex(list_->count() - 1);
        replace_->setEnabled(list_->count() > 0);
        drop_->setEnabled(list_->count() > 0);
        relation_form();
    }
    void relation_form() {
        const QString kind = relation_->currentData().toString();
        const bool points = kind == "fixed" || kind == "distance", fixed = kind == "fixed", valued = points || kind == "angle";
        const int n = static_cast<int>(sketch_.size());
        for (QComboBox *box : {a_, b_})
            for (int i = 0; i < n; ++i)
                box->setItemText(i, points ? "Point " + QString::number(i + 1) : QString::fromUtf8("Edge %1 (%1\xe2\x80\x93%2)").arg(i + 1).arg((i + 1) % n + 1));
        b_->setVisible(!fixed);
        b_label_->setVisible(!fixed);
        value_->setVisible(valued);
        value_label_->setVisible(valued);
        fixed_y_->setVisible(fixed);
        y_label_->setVisible(fixed);
        value_label_->setText(kind == "angle" ? QString::fromUtf8("Angle (\xc2\xb0)")
                              : fixed         ? QString("Fixed ") + sketch_.axis(0) + " (mm)"
                                              : QString("Distance (mm)"));
        value_->setAccessibleName(kind == "angle" ? QString::fromUtf8("Angle (\xc2\xb0 or expression)")
                                  : fixed         ? value_label_->text()
                                                  : QString("Distance (mm or expression)"));
        const auto first =
            sketch_.relation_defaults(text(kind), static_cast<size_t>(std::max(0, a_->currentIndex())), static_cast<size_t>(std::max(0, b_->currentIndex())));
        value_->setText(text(first[0]));
        fixed_y_->setText(text(first[1]));
    }
    void load_relation() {
        const int chosen = list_->currentIndex();
        if (chosen < 0) return;
        const Json &relation = sketch_.constraints.at(static_cast<size_t>(chosen));
        const std::string kind = string_of(relation, "kind");
        relation_->setCurrentIndex(relation_->findData(text(kind)));
        if (kind == "fixed") a_->setCurrentIndex(relation.at("point").get<int>());
        else {
            const Json &two = relation.at(kind == "distance" ? "points" : "edges");
            a_->setCurrentIndex(two.at(0).get<int>());
            b_->setCurrentIndex(two.at(1).get<int>());
        }
        relation_form();
        const Json *value = member(relation, "value");
        if (kind == "fixed") {
            value_->setText(text(value_text(value->at(0))));
            fixed_y_->setText(text(value_text(value->at(1))));
        } else if (value) {
            value_->setText(text(value_text(*value)));
        }
    }

    Editor &editor_;
    Sketch sketch_;
    std::function<void(const Json &)> apply_;
    Plane *plane_;
    QTimer settle_;
    bool applying_ = false, picks_first_ = true;
    int shown_ = -1;
    Json curve_key_;
    QLabel *position_, *freedom_, *status_, *b_label_ = nullptr, *value_label_ = nullptr, *y_label_ = nullptr;
    QWidget *tools_;
    QGroupBox *trim_, *point_, *curve_, *relations_;
    QDoubleSpinBox *step_ = nullptr;
    QCheckBox *snap_ = nullptr, *starts_ = nullptr, *ends_ = nullptr;
    QComboBox *first_ = nullptr, *second_ = nullptr, *retain_ = nullptr, *vertex_ = nullptr, *axis_ = nullptr, *link_ = nullptr, *relation_ = nullptr,
              *a_ = nullptr, *b_ = nullptr, *list_ = nullptr;
    QLineEdit *radius_ = nullptr, *control_[2][2] = {}, *value_ = nullptr, *fixed_y_ = nullptr;
    QPushButton *cross_ = nullptr, *cut_ = nullptr, *assign_ = nullptr, *release_ = nullptr, *sharpen_ = nullptr, *straight_ = nullptr, *replace_ = nullptr,
                *drop_ = nullptr, *done_;
};

}  // namespace

void edit_sketch(Editor &editor, const Json &feature, const Json &parameters, const std::function<void(const Json &)> &apply, const Done &refused) {
    Sketch sketch(feature, parameters);
    const Json request = sketch.solve().request;
    ask(
        editor, &editor, "/api/solid-cad/sketch-points", request,
        [&editor, sketch, apply](const Json &report) mutable {
            const std::string trouble = sketch.begin(report);
            (new SketchDialog(editor, std::move(sketch), trouble, apply))->open();
        },
        refused);
}

}  // namespace solid
}  // namespace desktop
}  // namespace kerfkite
