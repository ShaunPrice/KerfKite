// Files in and out: SVG, the drawings and settings of other programs, circuit boards, and the projects themselves.
#include <QFileDialog>

#include "../../editor.hpp"
#include "common.hpp"

namespace kerfkite {
namespace desktop {

namespace {

// A project whose machining settings do not machine is opened all the same, for the operator to put right; that is said.
void check_settings(Editor &editor) {
    const Document &document = editor.document();
    if (document.objects().empty() || bool_of(editor.status(), "active")) return;
    const Json request = document.project();
    if (request.at("operations").empty()) return;
    editor.workstation().ask("POST", "/api/generate", request, [&editor, revision = document.revision()](const Json &answer) {
        if (answer.contains("lines") || revision != editor.document().revision()) return;
        editor.say("Project opened. Its machining settings need attention before a preview: " + text(string_of(answer, "error")), true);
    });
}

}  // namespace

void add_files(Editor &editor) {
    editor.add_section(Tab::Images, "SVG drawing", files::svg_panel(editor));
    editor.add_section(Tab::Projects, "Projects and recovery", files::projects_panel(editor));
    editor.add_section(Tab::Projects, "Import artwork and settings", files::import_panel(editor));
    editor.add_section(Tab::Projects, "Circuit board", files::board_panel(editor), false);
    editor.add_section(Tab::Projects, "Upload to a receiver", files::receiver_panel(editor), false);
    editor.add_export("SVG geometry", "saveSVG", [&editor] {
        const std::string name = editor.document().name();
        const QString file = QFileDialog::getSaveFileName(editor.window(), "Export SVG", (name.empty() ? "design" : text(name)) + ".svg", "SVG drawings (*.svg)");
        if (!file.isEmpty()) files::write_svg(editor, file);
    });
    editor.add_action("Help", "load_example", "Load &example", QKeySequence(), [&editor] { files::load_example(editor); });
    QObject::connect(&editor, &Editor::document_replaced, &editor, [&editor] { check_settings(editor); });
}

}  // namespace desktop
}  // namespace kerfkite
