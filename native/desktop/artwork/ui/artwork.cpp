#include <QDialog>
#include <QPlainTextEdit>
#include <QVBoxLayout>

#include "../../form.hpp"
#include "image_panel.hpp"
#include "library.hpp"
#include "text_panel.hpp"

namespace kerfkite {
namespace desktop {

namespace {

void show_licences(Editor &editor) {
    auto *dialog = editor.window()->findChild<QDialog *>("fontLicences");
    if (!dialog) {
        dialog = new QDialog(editor.window());
        dialog->setObjectName("fontLicences");
        dialog->setWindowTitle("Licences of the bundled fonts");
        open_at(dialog, 640, 560);
        auto *words = new QPlainTextEdit;
        words->setReadOnly(true);
        words->setAccessibleName(dialog->windowTitle());
        for (const char *name : {"Lora", "Montserrat", "CormorantGaramond"}) words->appendPlainText(text(artwork::bundled(QString(name) + "-OFL.txt")) + "\n");
        words->moveCursor(QTextCursor::Start);
        auto *column = new QVBoxLayout(dialog);
        column->addWidget(words);
    }
    dialog->show();
    dialog->raise();
}

}  // namespace

void add_artwork(Editor &editor) {
    auto *text_panel = new artwork::TextPanel(editor);
    auto *raster = new artwork::RasterPanel(editor);
    auto *trace = new artwork::TracePanel(editor);
    auto *templates = new artwork::TemplatesPanel(editor);
    editor.add_section(Tab::Text, "Text and 3D contours", text_panel);
    editor.add_section(Tab::Text, "Production labels", new artwork::LabelsPanel(editor, *text_panel), false);
    editor.add_section(Tab::Images, "Laser image engraving", raster);
    editor.add_section(Tab::Images, "Laser material test", new artwork::MaterialPanel(editor), false);
    editor.add_section(Tab::Images, "Image and camera line tracing", trace, false);
    editor.add_section(Tab::Templates, "Templates", templates);
    const auto action = [&](const char *menu, const char *name, const QString &label, const std::function<void()> &run) { editor.add_action(menu, name, label, QKeySequence(), run); };
    action("Tools", "template_library", "&Template library…", [templates] { templates->open_library(); });
    action("Object", "save_template", "Save as &template…", [templates] { templates->open_save(); });
    action("Help", "font_licences", "&Font licences", [&editor] { show_licences(editor); });
    // A picture opened from the menu or dropped on the window is there for either use.
    editor.add_import("Image to engrave or trace", {"*.png", "*.jpg", "*.jpeg", "*.webp", "*.bmp"}, [&editor, raster, trace](const QString &file) {
        raster->load(file);
        trace->load(file);
        editor.show_section("Laser image engraving");
        editor.say("Image loaded for laser engraving and for line tracing.");
    });
    editor.add_import("Font for lettering", {"*.ttf", "*.otf"}, [&editor, text_panel](const QString &file) {
        editor.show_section("Text and 3D contours");
        text_panel->add_font_file(file);
    });
    editor.add_export("XYZ paths", "export3D", [&editor, text_panel] {
        const QString file = artwork::ask_save(editor, "Export XYZ paths", "design.paths3d.json", "XYZ paths (*.json)");
        if (!file.isEmpty()) text_panel->export_xyz(file);
    });
}

}  // namespace desktop
}  // namespace kerfkite
