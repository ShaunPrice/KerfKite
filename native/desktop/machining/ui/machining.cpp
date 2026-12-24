// The CAM and Quote tabs, and the laser cut order on the Layers tab.
#include "../core/settings.hpp"
#include "panels.hpp"

namespace kerfkite {
namespace desktop {

using namespace machining;

void add_machining(Editor &editor) {
    auto *changes = new ToolChanges(editor);
    const ManualTool manual = changes->tool();
    const auto guide = [&editor, manual] {
        const GuideEntry entry = guide_entry(editor.document().settings(), text(manual.shape->currentData().toString()));
        show_materials_guide(editor, entry.tool, entry.operation);
    };
    editor.add_section(Tab::Cam, "Operation", settings_panel(editor, guide));
    editor.add_section(Tab::Cam, "Router drilling", drilling_panel(editor), false);
    editor.add_section(Tab::Cam, "Ordered operations and materials", ordered_panel(editor), false);
    editor.add_section(Tab::Cam, "Holding tabs", tabs_panel(editor), false);
    editor.add_section(Tab::Cam, "Manual tool changes", changes, false);
    editor.add_section(Tab::Cam, "Tool library: feeds and speeds", tool_library_panel(editor, manual), false);
    editor.add_section(Tab::Cam, "Generated G-code", listing_panel(editor), false);
    editor.add_section(Tab::Layers, "Laser cut order", order_panel(editor), false);
    add_quote_panels(editor);
    editor.add_action("Tools", "materials_guide", "&Materials guide", QKeySequence(), guide);
    // The 3D relief tab opens it for its own cutter.
    editor.add_action("Tools", "relief_materials_guide", "Materials guide for 3D &relief", QKeySequence(), [&editor] {
        const auto *cutter = editor.window()->findChild<QComboBox *>("reliefTool");
        show_materials_guide(editor, cutter ? text(cutter->currentData().toString()) : "flat", "relief");
    });
}

}  // namespace desktop
}  // namespace kerfkite
