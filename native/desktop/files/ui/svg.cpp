// SVG in and out, and the example project.
#include <QBoxLayout>
#include <QFileDialog>
#include <QFileInfo>

#include "../../form.hpp"
#include "../core/script_text.hpp"
#include "../core/svg.hpp"
#include "common.hpp"
#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {
namespace files {

namespace {

class SvgPanel : public QWidget {
public:
    explicit SvgPanel(Editor &editor)
        : editor_(editor), sizing_(choice_field("svgSizing", {{"fit", "Fit artwork to shape box"}, {"physical", "Original page scale at X/Y"}})), background_(this) {
        auto *column = new QVBoxLayout(this);
        auto *form = new_form();
        column->addLayout(form);
        add_row(form, "SVG sizing", sizing_);
        column->addWidget(push("svgImport", "Import SVG…", &editor, [this] {
            const QString file = QFileDialog::getOpenFileName(editor_.window(), "Import SVG", QString(), "SVG drawings (*.svg)");
            if (!file.isEmpty()) editor_.open_file(file);
        }));
        column->addWidget(hint("The shape box and X/Y are those of Add geometry in Design. Convert SVG text to paths before import. Stroke width and colours make no machining operations."));
        QObject::connect(&editor, &Editor::document_replaced, this, [this] { ++drawing_; });
        editor.add_import("SVG drawing", {"*.svg"}, [this](const QString &file) { open(file); });
    }

private:
    void open(const QString &file) {
        if (QFileInfo(file).size() > 4000000) throw ValueError("File exceeds 4 MB");
        const Document &document = editor_.document();
        SvgPlace place;
        const char *fields[] = {"shapeX", "shapeY", "shapeW", "shapeH"};
        const double usual[] = {20, 20, 60, 30};
        for (size_t i = 0; i < 4; ++i) {
            const auto *field = editor_.window()->findChild<QDoubleSpinBox *>(fields[i]);
            place.box[i] = field ? field->value() : usual[i];
        }
        if (!(place.box[2] > 0) || !(place.box[3] > 0)) throw ValueError("Enter a positive shape width and height");
        place.physical = sizing_->currentData() == "physical";
        place.bed = {document.number("width"), document.number("height")};
        editor_.say("Reading the drawing…");
        const std::string name = text(QFileInfo(file).fileName());
        background_.run([bytes = read_file(file), place] { return parse_svg(bytes, place); },
                        [this, name, drawing = drawing_](const Json &paths) {
                            if (!paths.is_array()) return editor_.say(text(string_of(paths, "error")), true);
                            if (drawing != drawing_) return editor_.say("Another project was opened meanwhile. Import the drawing again.", true);
                            const size_t count = paths.size();
                            if (editor_.act([&] {
                                    Json object = Json::object();
                                    object["name"] = name;
                                    object["paths"] = paths;
                                    editor_.select({editor_.document().add_object(std::move(object))});
                                }))
                                editor_.say(QString("SVG imported with %1 separate %2.").arg(count).arg(count == 1 ? "path" : "paths"));
                        });
    }

    Editor &editor_;
    QComboBox *sizing_;
    unsigned drawing_ = 0;
    Background background_;
};

}  // namespace

QWidget *svg_panel(Editor &editor) { return new SvgPanel(editor); }

void write_svg(Editor &editor, const QString &file) {
    const Document &document = editor.document();
    write_file(file, svg_text(document.objects(), document.number("width"), document.number("height")));
    editor.say("Exported " + QFileInfo(file).fileName() + ".");
}

void load_example(Editor &editor) {
    editor.act([&] {
        editor.document().edit([](Document::Parts &parts) {
            parts.objects = Json::parse(R"([{"name":"Workshop badge","paths":[[[30,30],[130,30],[130,90],[30,90],[30,30]],[[40,40],[120,40],[120,80],[40,80],[40,40]]]},
                {"name":"Diamond","paths":[[[80,48],[105,60],[80,72],[55,60],[80,48]]]}])");
        });
        editor.select({0});
    });
}

}  // namespace files
}  // namespace desktop
}  // namespace kerfkite
