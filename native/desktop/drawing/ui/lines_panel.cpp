// Drawing a line by its two ends, and trimming two crossing lines into one corner: each side to keep is picked, the
// exact corner is shown, and one step replaces both.
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>

#include "../../canvas.hpp"
#include "../core/corner.hpp"
#include "../core/layers.hpp"
#include "drawing.hpp"
#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {

namespace {

class LineEditing : public QWidget, public CanvasTool {
public:
    explicit LineEditing(Editor &editor) : editor_(editor) {
        auto *column = new QVBoxLayout(this);
        column->setContentsMargins(4, 4, 4, 4);
        auto *row = new QHBoxLayout;
        column->addLayout(row);
        row->addWidget(draw_ = push("cornerDraw", "Draw two-point line", &editor, [this] { start(Mode::Line); }));
        row->addWidget(trim_ = push("cornerStart", "Trim && join", &editor, [this] { start(Mode::Join); }));
        trim_->setAccessibleName("Trim and join");
        for (QPushButton *button : {draw_, trim_}) button->setCheckable(true);
        controls_ = new QWidget;
        column->addWidget(controls_);
        auto *inside = new QVBoxLayout(controls_);
        inside->setContentsMargins(0, 0, 0, 0);
        prompt_ = hint("");
        prompt_->setObjectName("cornerPrompt");
        inside->addWidget(prompt_);
        auto *fields = new FieldGrid;
        inside->addLayout(fields);
        auto *x = fields->add("X", number_field("cornerX", -2000, 2000, 0, 4, 1, "mm"));
        auto *y = fields->add("Y", number_field("cornerY", -2000, 2000, 0, 4, 1, "mm"));
        inside->addWidget(push("cornerPick", "Pick by coordinate", &editor, [this, x, y] { pick({x->value(), y->value()}); }));
        auto *buttons = new QHBoxLayout;
        inside->addLayout(buttons);
        buttons->addWidget(apply_ = push("cornerApply", "Apply join", &editor, [this] { apply(); }));
        buttons->addWidget(back_ = push("cornerBack", "Pick again", &editor, [this] {
                               picks_.pop_back();
                               plan_.reset();
                               show();
                           }));
        buttons->addWidget(push("cornerCancel", "Cancel", &editor, [this] {
            stop();
            editor_.say("Line edit cancelled.");
        }));
        controls_->hide();
        // What was picked belongs to the drawing as it was.
        connect(&editor, &Editor::changed, this, [this] { stop(); });
    }

    bool press(Canvas &canvas, QPointF world, QMouseEvent *event) override {
        if (event->button() != Qt::LeftButton) return false;
        const Point point{world.x(), world.y()};
        pick(mode_ == Mode::Line && !(event->modifiers() & Qt::AltModifier) ? canvas.snap(point) : point);
        return true;
    }
    void paint(QPainter &painter, const Canvas &canvas) override {
        const auto trace = [&](const Path &path, const char *color, double width) {
            QPolygonF line;
            for (const Point &p : path) line << canvas.to_screen(p[0], p[1]);
            painter.setPen(QPen(QColor(color), width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter.drawPolyline(line);
        };
        const auto mark = [&](const Point &p) {
            painter.setPen(QPen(QColor("#204b40"), 2));
            painter.setBrush(Qt::white);
            painter.drawEllipse(canvas.to_screen(p[0], p[1]), 4, 4);
            painter.setBrush(Qt::NoBrush);
        };
        if (plan_) {
            trace(plan_->join.path, "#137353", 4);
            mark(plan_->join.point);
        } else if (!picks_.empty()) {
            const CornerPick &first = picks_[0];
            if (mode_ == Mode::Join) trace(read_paths(editor_.document().objects().at(first.object).at("paths"))[first.path], "#a86016", 3);
            mark(first.at.point);
        }
    }
    void ended() override { stop(); }

protected:
    void keyPressEvent(QKeyEvent *event) override {
        if (event->key() == Qt::Key_Escape) stop();
        QWidget::keyPressEvent(event);  // on to the window, where it also stops the machine
    }
    void hideEvent(QHideEvent *event) override {  // another tab: its words would be out of sight
        if (alive_) stop();
        QWidget::hideEvent(event);
    }

private:
    enum class Mode { None, Line, Join };

    void start(Mode mode) {
        stop();
        mode_ = mode;
        editor_.canvas().set_tool(this);
        show();
    }
    void stop() {
        if (stopping_) return;
        stopping_ = true;
        if (editor_.canvas().tool() == this) editor_.canvas().set_tool(nullptr);
        stopping_ = false;
        mode_ = Mode::None;
        picks_.clear();
        plan_.reset();
        controls_->hide();
        draw_->setChecked(false);
        trim_->setChecked(false);
        editor_.canvas().update();
    }
    void show() {
        controls_->show();
        draw_->setChecked(mode_ == Mode::Line);
        trim_->setChecked(mode_ == Mode::Join);
        apply_->setVisible(mode_ == Mode::Join);
        apply_->setEnabled(plan_.has_value());
        back_->setEnabled(!picks_.empty());
        QString words;
        if (mode_ == Mode::Line)
            words = picks_.empty() ? "Pick the start of the new line." : "Pick the end of the new line.";
        else if (plan_) {
            const auto number = [](double v) { return QString::number(std::round(v * 1e4) / 1e4, 'g', 10); };
            words = "The green path is retained. Join at X " + number(plan_->join.point[0]) + " mm, Y " + number(plan_->join.point[1]) +
                    " mm. Apply to replace the selected paths.";
        } else if (picks_.empty())
            words = "Pick the part of the first line to keep. You can pick two separate open paths inside one object.";
        else
            words = "Pick the part of the second crossing line to keep. Click away from the crossing.";
        prompt_->setText(words);
        editor_.canvas().update();
    }

    // The nearest open or closed path in reach, the one in front when two are as near.
    CornerPick nearest(const Point &point) const {
        const Json &objects = editor_.document().objects(), rows = editor_.document().layers();
        const double reach = 11 / editor_.canvas().scale();
        std::optional<CornerPick> best;
        for (size_t i = objects.size(); i-- > 0;) {
            if (layer_of(objects.at(i), rows).at("visible") != Json(true)) continue;
            const Paths paths = read_paths(objects.at(i).at("paths"));
            for (size_t j = 0; j < paths.size(); ++j) {
                if (!picks_.empty() && picks_[0].object == i && picks_[0].path == j) continue;
                const auto hit = nearest_on(paths[j], point);
                if (hit && hit->gap <= reach && (!best || hit->gap < best->at.gap - 1e-8)) best = CornerPick{i, j, *hit};
            }
        }
        if (!best) throw ValueError("Pick near a visible segment on a separate open path.");
        return *best;
    }
    void pick(const Point &point) {
        const Document &document = editor_.document();
        try {
            if (mode_ == Mode::Line) {
                if (point[0] < 0 || point[1] < 0 || point[0] > document.number("width") || point[1] > document.number("height"))
                    throw ValueError("Choose a point inside the work area.");
                if (!picks_.empty()) {
                    const Point from = picks_[0].at.point;
                    if (std::hypot(point[0] - from[0], point[1] - from[1]) < 1e-8) throw ValueError("Choose a different endpoint.");
                    stop();
                    if (editor_.act([&] { add_generated(editor_, "Line", write_paths({{from, point}})); })) editor_.say("Two-point line added.");
                    return;
                }
                picks_.push_back({0, 0, {0, 0, 0, point}});
            } else {
                if (mode_ == Mode::None || plan_) return;
                const CornerPick target = nearest(point);
                check_corner_path(document.objects().at(target.object), target.path);
                if (!picks_.empty()) plan_ = plan_corner(document.objects(), picks_[0], target);
                picks_.push_back(target);
            }
            show();
        } catch (const std::exception &e) {
            prompt_->setText(e.what());
        }
    }
    void apply() {
        if (!plan_) return;
        const CornerPick a = picks_[0], b = picks_[1];
        const bool done = editor_.act([&] {
            size_t joined = 0;
            editor_.document().edit([&](Document::Parts &parts) { joined = apply_corner(parts.objects, a, b); });
            editor_.select({joined});
        });
        if (done) editor_.say("Corner joined as one continuous path. Undo restores both originals.");
    }

    Editor &editor_;
    QPushButton *draw_, *trim_, *apply_, *back_;
    QWidget *controls_;
    QLabel *prompt_;
    Mode mode_ = Mode::None;
    std::vector<CornerPick> picks_;
    std::optional<CornerPlan> plan_;
    bool stopping_ = false;
    const QPointer<Editor> alive_{&editor_};  // the window hides its panels once more after the editor has gone
};

}  // namespace

void add_line_editing(Editor &editor) { editor.add_section(Tab::Design, "Line editing", new LineEditing(editor)); }

}  // namespace desktop
}  // namespace kerfkite
