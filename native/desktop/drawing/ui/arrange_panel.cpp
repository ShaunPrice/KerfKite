// Aligning and spacing the chosen objects, layout groups, and what a dragged point snaps to.
#include <QListWidget>
#include <QUuid>
#include <algorithm>

#include "../../canvas.hpp"
#include "../core/layout.hpp"
#include "drawing.hpp"
#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {

namespace {

const struct {
    const char *mode, *label;
} kModes[] = {{"left", "Left"},
              {"right", "Right"},
              {"top", "Top"},
              {"bottom", "Bottom"},
              {"centre", "Centre both"},
              {"centre-x", "Centre horizontally"},
              {"centre-y", "Centre vertically"},
              {"distribute-x", "Equal horizontal gaps"},
              {"distribute-y", "Equal vertical gaps"}};

class Arrange : public QWidget {
public:
    explicit Arrange(Editor &editor) : editor_(editor) {
        auto *column = new QVBoxLayout(this);
        column->setContentsMargins(4, 4, 4, 4);
        column->addWidget(hint(
            "Tick objects to arrange together, or Shift-click them on the drawing. Coordinates use the bottom-left origin. Alignment may intentionally overlap "
            "objects; distribution uses equal non-overlapping gaps."));
        auto *row = new QHBoxLayout;
        column->addLayout(row);
        row->addWidget(push("layoutAll", "Select all", &editor, [this] { choose_all(); }));
        row->addWidget(push("layoutNone", "Clear selection", &editor, [this] { editor_.select({}); }));
        list_ = new QListWidget;
        list_->setObjectName("layoutSelection");
        list_->setAccessibleName("Objects to arrange together");
        list_->setMaximumHeight(130);
        column->addWidget(list_);
        connect(list_, &QListWidget::itemChanged, this, [this] {
            if (showing_) return;
            std::vector<size_t> chosen;
            for (int i = 0; i < list_->count(); ++i)
                if (list_->item(i)->checkState() == Qt::Checked) chosen.push_back(static_cast<size_t>(i));
            editor_.select(chosen);
        });
        status_ = hint("");
        status_->setObjectName("layoutStatus");
        column->addWidget(status_);
        auto *within = new QLabel("Align within");
        column->addWidget(within);
        column->addWidget(reference_ = choice_field("layoutReference", {{"selection", "Selected objects' bounds"}, {"bed", "Entire work area"}}));
        within->setBuddy(reference_);
        reference_->setAccessibleName("Align within");
        auto *grid = new QGridLayout;
        column->addLayout(grid);
        int place = 0;
        for (const auto &each : kModes) {
            grid->addWidget(push(("layout-" + std::string(each.mode)).c_str(), each.label, &editor, [this, each] { arrange(each.mode, each.label); }),
                            place / 2, place % 2);
            ++place;
        }

        column->addWidget(new QLabel("Layout group"));
        auto *groups = new QHBoxLayout;
        column->addLayout(groups);
        groups->addWidget(push("placement-group", "Group", &editor, [this] { group(); }));
        groups->addWidget(ungroup_ = push("placement-ungroup", "Ungroup", &editor, [this] { ungroup(); }));
        auto *fields = new FieldGrid;
        column->addLayout(fields);
        x_ = fields->add("Group left X", number_field("placement-x", -2000, 2000, 0, 4, 1, "mm"));
        y_ = fields->add("Group bottom Y", number_field("placement-y", -2000, 2000, 0, 4, 1, "mm"));
        column->addWidget(move_ = push("placement-move", "Move selected group", &editor, [this] { move(); }));
        info_ = hint("");
        info_->setObjectName("placement-info");
        column->addWidget(info_);
        editor.add_action("Edit", "select_all", "Select &all", QKeySequence::SelectAll, [this] { choose_all(); });
        editor.add_action("Object", "group", "&Group", QKeySequence("Ctrl+G"), [this] { group(); });
        editor.add_action("Object", "ungroup", "&Ungroup", QKeySequence("Ctrl+Shift+G"), [this] { ungroup(); });
        connect(&editor, &Editor::changed, this, [this] { list(); });
        connect(&editor, &Editor::selection_changed, this, [this] { show(); });
    }

private:
    const Json &objects() const { return editor_.document().objects(); }
    void choose_all() {
        std::vector<size_t> all;
        for (size_t i = 0; i < objects().size(); ++i) all.push_back(i);
        editor_.select(all);
    }
    std::vector<size_t> group_of_selected() const {
        return editor_.selected() < 0 ? std::vector<size_t>() : group_members(objects(), static_cast<size_t>(editor_.selected()));
    }

    void arrange(const char *mode, const QString &label) {
        std::vector<size_t> chosen = editor_.selection();
        std::sort(chosen.begin(), chosen.end());
        const bool done = editor_.act([&] {
            const Document &document = editor_.document();
            const auto shifts =
                arranged(objects(), chosen, mode, document.number("width"), document.number("height"), text(reference_->currentData().toString()));
            editor_.document().edit([&](Document::Parts &parts) { shift_objects(parts.objects, shifts); });
        });
        if (done)
            editor_.say(
                QString("%1: %2 arranged. Generate a new preview.").arg(label, chosen.size() == 1 ? "1 object" : QString("%1 objects").arg(chosen.size())));
    }
    void group() {
        editor_.act([&] {
            const std::vector<size_t> members = with_groups(objects(), editor_.selection());
            if (members.size() < 2) throw ValueError("Check at least two objects to make a layout group.");
            const std::string id = text(QUuid::createUuid().toString(QUuid::WithoutBraces));
            editor_.document().edit([&](Document::Parts &parts) {
                for (const size_t index : members) parts.objects.at(index)["layoutGroup"] = id;
            });
            editor_.select({members[0]});
        });
    }
    void ungroup() {
        editor_.act([&] {
            editor_.document().edit([&](Document::Parts &parts) {
                for (const size_t index : with_groups(parts.objects, editor_.selection())) parts.objects.at(index).erase("layoutGroup");
            });
        });
    }
    void move() {
        editor_.act([&] {
            const std::vector<size_t> members = group_of_selected();
            const Box box = extent(objects(), members);
            const double x = x_->value(), y = y_->value();
            const Document &document = editor_.document();
            if (x < 0 || y < 0 || x + box[2] - box[0] > document.number("width") || y + box[3] - box[1] > document.number("height"))
                throw ValueError("Place the entire group inside the work area.");
            std::vector<Shift> shifts;
            for (const size_t index : members) shifts.push_back({index, x - box[0], y - box[1]});
            editor_.document().edit([&](Document::Parts &parts) { shift_objects(parts.objects, shifts); });
        });
    }

    void list() {
        showing_ = true;
        list_->clear();
        for (size_t i = 0; i < objects().size(); ++i) {
            const Json &object = objects().at(i);
            auto *item = new QListWidgetItem(
                QString("%1. ").arg(i + 1) + text(string_of(object, "name")) + (bool_of(object, "output", true) ? "" : " [output off]"), list_);
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
            item->setCheckState(Qt::Unchecked);
        }
        showing_ = false;
    }
    void show() {
        showing_ = true;
        const std::vector<size_t> chosen = editor_.selection();
        for (int i = 0; i < list_->count(); ++i)
            list_->item(i)->setCheckState(std::find(chosen.begin(), chosen.end(), static_cast<size_t>(i)) != chosen.end() ? Qt::Checked : Qt::Unchecked);
        status_->setText(QString(chosen.size() == 1 ? "%1 object selected" : "%1 objects selected").arg(chosen.size()));
        const std::vector<size_t> members = group_of_selected();
        const bool grouped = members.size() > 1;
        for (QWidget *each : std::initializer_list<QWidget *>{ungroup_, move_, x_, y_}) each->setEnabled(grouped);
        info_->setText(grouped ? QString("Layout group · %1 members. Drag a member to move the group.").arg(members.size())
                               : "Select two or more objects to group them.");
        const Box box = grouped ? extent(objects(), members) : Box{};
        x_->setValue(box[0]);
        y_->setValue(box[1]);
        showing_ = false;
    }

    Editor &editor_;
    QListWidget *list_;
    QLabel *status_, *info_;
    QComboBox *reference_;
    QDoubleSpinBox *x_, *y_;
    QPushButton *ungroup_, *move_;
    bool showing_ = false;
};

class Snapping : public QWidget {
public:
    explicit Snapping(Editor &editor) : editor_(editor) {
        auto *column = new QVBoxLayout(this);
        column->setContentsMargins(4, 4, 4, 4);
        column->addWidget(grid_ = new QCheckBox("Snap to grid"));
        grid_->setObjectName("placement-grid");
        auto *fields = new FieldGrid;
        column->addLayout(fields);
        pitch_ = fields->add("Grid pitch", number_field("placement-pitch", .01, 100, 1, 3, 1, "mm"));
        column->addWidget(vertices_ = new QCheckBox("Snap to nearby artwork vertices"));
        vertices_->setObjectName("placement-vertices");
        column->addWidget(hint("Drag artwork by a vertex, resize a handle, or draw a two-point line. Hold Alt to place freely."));
        for (QCheckBox *box : {grid_, vertices_}) connect(box, &QCheckBox::toggled, this, [this] { keep(); });
        connect(pitch_, &QDoubleSpinBox::valueChanged, this, [this] { keep(); });
        connect(&editor, &Editor::changed, this, [this] { show(); });
    }

private:
    void keep() {
        if (showing_) return;
        Json saved = Json::object();
        saved["grid"] = grid_->isChecked();
        saved["vertices"] = vertices_->isChecked();
        saved["pitch"] = number_json(pitch_->value());
        editor_.act([&] { editor_.document().keep_extra("placementSnap", saved); });
    }
    void show() {
        showing_ = true;
        const SnapSettings now = snap_settings(editor_.document().extra("placementSnap"));
        grid_->setChecked(now.grid);
        vertices_->setChecked(now.vertices);
        pitch_->setValue(now.pitch);
        showing_ = false;
    }

    Editor &editor_;
    QCheckBox *grid_, *vertices_;
    QDoubleSpinBox *pitch_;
    bool showing_ = false;
};

}  // namespace

void add_arranging(Editor &editor) {
    editor.add_section(Tab::Design, "Align and distribute", new Arrange(editor), false);
    editor.add_section(Tab::Design, "Placement snapping", new Snapping(editor), false);
}

}  // namespace desktop
}  // namespace kerfkite
