// Changes to the outlines themselves: turning, mirroring, arrays, combining and offsetting closed contours, a curve, and
// moving single vertices.
#include <QAction>
#include <QMouseEvent>
#include <QPainter>
#include <algorithm>

#include "../../canvas.hpp"
#include "../core/layers.hpp"
#include "../core/rotation.hpp"
#include "../core/shapes.hpp"
#include "drawing.hpp"
#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {

namespace {

constexpr size_t kNodes = 500;

// Moves the vertices of the chosen object. Everywhere else the canvas picks and drags as it always does.
class NodeTool : public CanvasTool {
public:
    explicit NodeTool(Editor &editor) : editor_(editor) {}
    std::function<void()> done;

    static void check(const Json &object) {
        if (object.contains("gear")) throw ValueError("Regenerate gears using their parameters");
        size_t count = 0;
        for (const Json &path : object.at("paths")) count += path.size();
        if (count > kNodes) throw ValueError("This object exceeds 500 editable vertices");
    }

    bool press(Canvas &canvas, QPointF world, QMouseEvent *event) override {
        if (event->button() != Qt::LeftButton || !read()) return false;
        const QPointF at = canvas.to_screen(world.x(), world.y());
        double least = 8;
        for (size_t i = 0; i < paths_.size(); ++i)
            for (size_t k = 0; k < shown(paths_[i]); ++k) {
                const QPointF off = canvas.to_screen(paths_[i][k][0], paths_[i][k][1]) - at;
                const double distance = std::hypot(off.x(), off.y());
                if (distance <= least) least = distance, path_ = i, node_ = k, held_ = true;
            }
        revision_ = editor_.document().revision();
        return held_;
    }
    bool move(Canvas &canvas, QPointF world, QMouseEvent *) override {
        if (!held_) return false;
        const Document &document = editor_.document();
        if (document.revision() != revision_) return true;  // changed under the hand: its vertices may be another's now
        Path &path = paths_[path_];
        const bool ring = shown(path) < path.size();
        path[node_] = {std::max(0.0, std::min(document.number("width"), world.x())), std::max(0.0, std::min(document.number("height"), world.y()))};
        if (ring && node_ == 0) path.back() = path[0];
        moved_ = true;
        canvas.show_object(object_, write_paths(paths_));
        return true;
    }
    bool release(Canvas &, QPointF, QMouseEvent *) override {
        if (!held_) return false;
        held_ = false;
        if (moved_ && editor_.document().revision() == revision_)
            editor_.act([&] {
                Json object = editor_.document().objects().at(object_);
                object["paths"] = write_paths(paths_);
                object.erase("textOptions");  // the outline is no longer what the text would give
                replace_object(editor_, object_, std::move(object));
            });
        moved_ = false;
        return true;
    }
    bool key(Canvas &canvas, QKeyEvent *event) override {
        if (!held_ || event->key() != Qt::Key_Escape) return false;
        held_ = moved_ = false;
        canvas.refresh();
        return true;
    }
    void paint(QPainter &painter, const Canvas &canvas) override {
        if (!held_ && !read()) return;
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor("#b63170"));
        for (const Path &path : paths_)
            for (size_t k = 0; k < shown(path); ++k) painter.drawEllipse(canvas.to_screen(path[k][0], path[k][1]), 4, 4);
        painter.setBrush(Qt::NoBrush);
    }
    void ended() override {
        held_ = moved_ = false;
        editor_.canvas().refresh();
        done();
    }

private:
    // The vertices to show: the end of a ring is its start.
    static size_t shown(const Path &path) { return path.size() > 2 && path.front() == path.back() ? path.size() - 1 : path.size(); }
    bool read() {
        if (editor_.selected() < 0) return false;
        object_ = static_cast<size_t>(editor_.selected());
        const Json &object = editor_.document().objects().at(object_);
        try {
            check(object);
        } catch (const ValueError &) {
            return false;
        }
        paths_ = read_paths(object.at("paths"));
        return editor_.document().visible(object_);
    }

    Editor &editor_;
    Paths paths_;
    size_t object_ = 0, path_ = 0, node_ = 0;
    unsigned long long revision_ = 0;
    bool held_ = false, moved_ = false;
};

class EditGeometry : public QWidget {
public:
    explicit EditGeometry(Editor &editor) : editor_(editor), nodes_(editor) {
        auto *column = new QVBoxLayout(this);
        column->setContentsMargins(4, 4, 4, 4);
        auto *turn = new FieldGrid;
        column->addLayout(turn);
        turn->add("Rotation", angle_ = number_field("rotateAngle", -360, 360, 45, 3, 15, "°"));
        turn->add("Offset (negative = inset)", offset_ = number_field("offsetDistance", -100, 100, 1, 3, .5, "mm"));
        auto *grid = new QGridLayout;
        column->addLayout(grid);
        const auto button = [&](const char *name, const QString &label, int row, int place, void (EditGeometry::*run)()) {
            QPushButton *made = push(name, label, &editor_, [this, run] { (this->*run)(); });
            grid->addWidget(made, row, place);
            return made;
        };
        one_ = {button("rotateObject", "Rotate selected", 0, 0, &EditGeometry::rotate), button("offsetObject", "Offset selected", 0, 1, &EditGeometry::offset),
                button("mirrorObject", "Mirror X", 1, 0, &EditGeometry::mirror)};
        button("bezierObject", "Create Bézier curve", 1, 1, &EditGeometry::bezier);
        any_ = {button("unionObjects", "Weld contours", 2, 0, &EditGeometry::weld),
                button("subtractObjects", "Subtract from first", 2, 1, &EditGeometry::subtract)};
        column->addWidget(
            hint("Weld and subtract use closed contours. They take the selected objects when two or more are selected, and otherwise the whole drawing."));
        auto *array = new FieldGrid;
        column->addLayout(array);
        array->add("Columns", columns_ = number_field("arrayColumns", 1, 30, 3, 0));
        array->add("Rows", rows_ = number_field("arrayRows", 1, 30, 2, 0));
        array->add("Gap", gap_ = number_field("arrayGap", 0, 100, 5, 3, 1, "mm"));
        QPushButton *copies = push("arrayObject", "Rectangular array", &editor, [this] { arrayed(); });
        column->addWidget(copies);
        one_.push_back(copies);
        column->addWidget(node_button_ = push("editNodes", "Edit nodes", &editor, [this] { edit_nodes(); }));
        node_button_->setCheckable(true);
        one_.push_back(node_button_);
        column->addWidget(hint("Node editing is available on paths with up to 500 vertices."));
        nodes_.done = [this] { node_button_->setChecked(false); };

        editor.add_action("Object", "mirror", "&Mirror X", QKeySequence(), [this] { mirror(); });
        editor.add_action("Object", "weld", "&Weld contours", QKeySequence(), [this] { weld(); });
        editor.add_action("Object", "subtract", "&Subtract from first", QKeySequence(), [this] { subtract(); });
        editor.add_action("Object", "edit_nodes", "Edit &nodes", QKeySequence(), [this] { edit_nodes(); });
        connect(&editor, &Editor::selection_changed, this, [this] {
            for (QPushButton *each : one_) each->setEnabled(editor_.selected() >= 0);
            for (QPushButton *each : any_) each->setEnabled(!editor_.document().objects().empty());
        });
    }

private:
    const Json &object(size_t index) const { return editor_.document().objects().at(index); }

    void rotate() {
        const bool done = editor_.act([&] {
            const size_t index = selected_object(editor_);
            const Document &document = editor_.document();
            replace_object(editor_, index, rotated(object(index), angle_->value() * kPi / 180, document.number("width"), document.number("height")));
        });
        if (done) editor_.say("Rotation applied. Generate a new toolpath preview.");
    }
    void mirror() {
        editor_.act([&] {
            const size_t index = selected_object(editor_);
            replace_object(editor_, index, mirrored(object(index)));
        });
    }
    void bezier() {
        editor_.act([&] {
            const ShapeBox box = shape_box(editor_);
            add_generated(editor_, "Bézier curve", write_paths({bezier_path(box.x, box.y, box.width, box.height)}));
        });
    }
    void arrayed() {
        editor_.act([&] {
            const std::vector<Json> copies = array_copies(object(selected_object(editor_)), columns_->value(), rows_->value(), gap_->value());
            editor_.document().edit([&](Document::Parts &parts) {
                for (const Json &copy : copies) parts.objects.push_back(copy);
            });
        });
    }
    void offset() {
        editor_.act([&] {
            const Json from = object(selected_object(editor_));
            combine_geometry(editor_, "offset", Json::array({from}), offset_->value(),
                             [this, name = string_of(from, "name")](Json paths) { add_generated(editor_, "Offset " + name, std::move(paths)); });
        });
    }
    void weld() { combine("union"); }
    void subtract() { combine("difference"); }
    void combine(const char *action) {
        std::vector<size_t> chosen = editor_.selection();
        if (chosen.size() < 2) {
            chosen.clear();
            for (size_t i = 0; i < editor_.document().objects().size(); ++i) chosen.push_back(i);
        }
        std::sort(chosen.begin(), chosen.end());
        Json given = Json::array();
        for (const size_t index : chosen) given.push_back(object(index));
        combine_geometry(editor_, action, given, 0, [this, chosen, action](Json paths) {
            const Json rows = editor_.document().layers();
            Json made = Json::object(), next = Json::array();
            made["name"] = std::string(action) + " result";
            made["paths"] = std::move(paths);
            // It stays on the layer they share, whose settings it was to be cut with.
            const Json &layer = layer_of(object(chosen[0]), rows);
            const bool shared = std::all_of(chosen.begin(), chosen.end(), [&](size_t index) { return &layer_of(object(index), rows) == &layer; });
            made["designLayerId"] = shared ? layer.at("id") : Json("default");
            for (size_t i = 0; i < editor_.document().objects().size(); ++i) {
                if (i == chosen[0])
                    next.push_back(made);
                else if (!std::binary_search(chosen.begin(), chosen.end(), i))
                    next.push_back(object(i));
            }
            editor_.document().edit([&](Document::Parts &parts) { parts.objects = std::move(next); });
            editor_.select({chosen[0]});
        });
    }
    void edit_nodes() {
        const bool on = editor_.canvas().tool() == &nodes_;
        if (on) return editor_.canvas().set_tool(nullptr);
        node_button_->setChecked(editor_.act([&] {
            NodeTool::check(object(selected_object(editor_)));
            editor_.canvas().set_tool(&nodes_);
        }));
    }

    Editor &editor_;
    NodeTool nodes_;
    QDoubleSpinBox *angle_, *offset_, *columns_, *rows_, *gap_;
    QPushButton *node_button_;
    std::vector<QPushButton *> one_, any_;
};

}  // namespace

void add_geometry_editing(Editor &editor) { editor.add_section(Tab::Design, "Edit geometry", new EditGeometry(editor)); }

}  // namespace desktop
}  // namespace kerfkite
