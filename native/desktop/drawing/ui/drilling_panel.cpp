// A pattern of holes to drill: a circle of the cutter's diameter at each centre, so that the centres go through moves,
// projects and CAM, with the drill operation's settings of their own.
#include "../core/shapes.hpp"
#include "drawing.hpp"

namespace kerfkite {
namespace desktop {

void add_drilling(Editor &editor) {
    auto *panel = new QWidget;
    auto *column = new QVBoxLayout(panel);
    column->setContentsMargins(4, 4, 4, 4);
    column->addWidget(hint(
        "Uses the CAM cutter diameter, cut depth, clearance Z, plunge feed, spindle RPM, peck depth and drill point angle. Each peck returns to clearance Z."));
    auto *fields = new FieldGrid;
    column->addLayout(fields);
    const std::vector<std::pair<const char *, QDoubleSpinBox *>> all = {{"First hole centre X", number_field("drillX", 0, 2000, 20, 3, 1, "mm")},
                                                                        {"First hole centre Y", number_field("drillY", 0, 2000, 20, 3, 1, "mm")},
                                                                        {"Columns", number_field("drillCols", 1, 30, 1, 0)},
                                                                        {"Rows", number_field("drillRows", 1, 30, 1, 0)},
                                                                        {"Column pitch", number_field("drillDX", .01, 2000, 10, 3, 1, "mm")},
                                                                        {"Row pitch", number_field("drillDY", .01, 2000, 10, 3, 1, "mm")}};
    for (const auto &each : all) fields->add(each.first, each.second);
    column->addWidget(push("addDrillHoles", "Add drilling pattern", &editor, [&editor, all] {
        size_t holes = 0;
        const bool done = editor.act([&] {
            Json given = editor.document().settings();
            for (const auto &each : all) given[text(each.second->objectName())] = each.second->value();
            const Json made = drill_pattern(given);
            Json more = Json::object();
            more["operationSettings"] = made.at("operationSettings");
            holes = made.at("paths").size();
            add_generated(editor, string_of(made, "name"), made.at("paths"), std::move(more));
        });
        if (done)
            editor.say(QString("%1 drill location%2 added. Generate a preview to inspect the retracts and plunges.").arg(holes).arg(holes == 1 ? "" : "s"));
    }));
    editor.add_section(Tab::Cam, "Drilling pattern", panel, false);
    QObject::connect(&editor, &Editor::changed, panel, [&editor, panel] { panel->setEnabled(editor.document().setting("mode") == Json("router")); });
}

}  // namespace desktop
}  // namespace kerfkite
