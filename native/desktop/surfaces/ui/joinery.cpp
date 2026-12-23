#include "../core/joinery.hpp"

#include <QBoxLayout>

#include "panel.hpp"

namespace kerfkite {
namespace desktop {
namespace surfaces {

namespace {

class Joinery : public QWidget {
public:
    explicit Joinery(Editor &editor) : editor_(editor) {
        auto *column = new QVBoxLayout(this);
        column->setContentsMargins(4, 0, 0, 0);
        const auto heading = [column](const QString &text) {
            auto *label = new QLabel("<b>" + text + "</b>");
            column->addWidget(label);
        };
        heading("Dog-bone corners");
        column->addWidget(
            hint("A round cutter leaves inside corners round, so a square part will not seat. A dog-bone cuts a little past each such corner. Select a closed "
                 "outline first."));
        auto *bones = new Fields;
        column->addLayout(bones);
        bones->add("The cutter runs",
                   side_ = choice_field("dogboneSide", {{"inside", "Inside the outline · pocket or slot"}, {"outside", "Round the outside · a part"}}), true);
        bones->add("Relief radius", radius_ = number_field("dogboneRadius", .05, 50, 1.64, 2, .05, "mm"), true);
        column->addWidget(push("dogboneApply", "Add dog-bones to selected object", &editor, [this] {
            try {
                apply(editor_, add_dogbones(drawing_of(editor_), text(side_->currentData().toString()), radius_->value()));
            } catch (const std::exception &e) {
                editor_.say(e.what(), true);
            }
        }));

        heading("Inlay");
        column->addWidget(
            hint("Makes a pocket and a matching plug from the selected closed shape. <b>Straight-sided</b>: for an end mill; the plug's corners are rounded to "
                 "the cutter so that it fits "
                 "the pocket, and it is made smaller all round by the clearance. <b>V-carved</b>: both are carved with a V-bit, so the sloping walls wedge "
                 "together and inside corners stay "
                 "sharp; the plug is mirrored, glued in face down and its back cut away."));
        auto *inlay = new Fields;
        column->addLayout(inlay);
        inlay->add("Inlay", kind_ = choice_field("inlayKind", {{"straight", "Straight-sided · end mill"}, {"v", "V-carved · V-bit and a clearing cutter"}}),
                   true);
        tool_label_ = inlay->add("Cutter diameter", tool_ = number_field("inlayTool", .1, 50, 3.175, 3, .5, "mm"));
        clearance_label_ = inlay->add("Clearance all round", clearance_ = number_field("inlayClearance", 0, 2, .1, 2, .01, "mm"));
        v_ = new QWidget;
        auto *carved = new Fields;
        carved->setContentsMargins(0, 0, 0, 0);
        v_->setLayout(carved);
        column->addWidget(v_);
        carved->add("V-bit angle", angle_ = number_field("inlayAngle", 10, 170, 60, 0, 1, "°"));
        carved->add("V-bit diameter", diameter_ = number_field("inlayVDiameter", 1, 100, 12.7, 2, .5, "mm"));
        carved->add("Pocket depth", depth_ = number_field("inlayDepth", .5, 25, 4, 2, .1, "mm"));
        carved->add("Plug goes in by", start_ = number_field("inlayStart", .2, 25, 3, 2, .1, "mm"));
        carved->add("Plug left above the surface", above_ = number_field("inlayAbove", .2, 25, 1.5, 2, .1, "mm"), true);
        QPushButton *make = push("inlayMake", "Make pocket and plug", &editor, [] {});
        column->addWidget(make);
        column->addWidget(inlay_status_ = status_line("inlayStatus"));
        connect(make, &QPushButton::clicked, this, [this, make] {
            InlayRequest ask;
            ask.v = kind_->currentData() == "v";
            ask.tool = tool_->value(), ask.clearance = clearance_->value(), ask.angle = angle_->value(), ask.v_diameter = diameter_->value();
            ask.depth = depth_->value(), ask.start = start_->value(), ask.above = above_->value();
            work_out(editor_, make, inlay_status_, [drawing = drawing_of(editor_), ask] { return add_inlay(drawing, ask); });
        });
        connect(kind_, &QComboBox::currentIndexChanged, this, [this] { show_kind(); });
        show_kind();

        heading("Nest parts on the sheet");
        column->addWidget(
            hint("Packs every object whose output is on towards the bottom-left corner of the work area, by its own outline: a part can sit in the hollow of "
                 "another. Parts may be turned to "
                 "fit; choose no turning where the grain or a pattern matters. Nothing is placed inside a part's holes. Undo restores the layout."));
        auto *nesting = new Fields;
        column->addLayout(nesting);
        nesting->add("Turn parts",
                     turns_ = choice_field(
                         "nestTurns",
                         {{"90", "By quarter turns"}, {"0", "Not at all · keep the grain direction"}, {"45", "In steps of 45°"}, {"15", "In steps of 15°"}}),
                     true);
        nesting->add("Gap between parts", gap_ = number_field("nestGap", 0, 100, 4, 2, .5, "mm"));
        nesting->add("Margin at the sheet edge", margin_ = number_field("nestMargin", 0, 100, 2, 2, .5, "mm"));
        QPushButton *nest = push("nestApply", "Nest parts", &editor, [] {});
        column->addWidget(nest);
        column->addWidget(nest_status_ = status_line("nestStatus"));
        connect(nest, &QPushButton::clicked, this, [this, nest] {
            work_out(editor_, nest, nest_status_,
                     [drawing = drawing_of(editor_), gap = gap_->value(), margin = margin_->value(), step = turns_->currentData().toDouble()] {
                         return nest_objects(drawing, gap, margin, step);
                     });
        });
        connect(&editor, &Editor::changed, this, [this] { offer(false); });
        connect(&editor, &Editor::document_replaced, this, [this] { offer(true); });
        offer(true);
    }

private:
    void show_kind() {
        const bool v = kind_->currentData() == "v";
        v_->setVisible(v);
        clearance_->setVisible(!v);
        clearance_label_->setVisible(!v);
        tool_label_->setText(v ? "Clearing cutter diameter" : "Cutter diameter");
        tool_->setAccessibleName(tool_label_->text());
    }
    // The job's cutter, whenever it is another.
    void offer(bool always) {
        const double tool = editor_.document().number("tool_diameter");
        if (tool == offered_ && !always) return;
        offered_ = tool;
        radius_->setValue(relief_radius(editor_.document().settings()));
        tool_->setValue(tool != 0 ? tool : 3.175);
    }

    Editor &editor_;
    QComboBox *side_, *kind_, *turns_;
    QDoubleSpinBox *radius_, *tool_, *clearance_, *angle_, *diameter_, *depth_, *start_, *above_, *gap_, *margin_;
    QLabel *tool_label_, *clearance_label_, *inlay_status_, *nest_status_;
    QWidget *v_;
    double offered_ = 0;
};

}  // namespace

QWidget *joinery_panel(Editor &editor) { return new Joinery(editor); }

}  // namespace surfaces
}  // namespace desktop
}  // namespace kerfkite
