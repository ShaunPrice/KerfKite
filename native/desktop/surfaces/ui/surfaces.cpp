#include <memory>

#include "panel.hpp"

namespace kerfkite {
namespace desktop {
namespace surfaces {

Drawing drawing_of(Editor &editor) {
    const QString layer = editor.property("activeLayer").toString();  // the drawing part's, when it has chosen one
    return {editor.document().objects(), editor.document().settings(), layer.isEmpty() ? "default" : text(layer), editor.selected()};
}

bool apply(Editor &editor, const Change &change, QLabel *status) {
    const bool done = editor.act([&] {
        editor.document().edit([&](Document::Parts &parts) {
            parts.objects = change.objects;
            for (const auto &item : change.settings.items()) parts.settings[item.key()] = item.value();
        });
    });
    if (!done) return false;
    if (change.selected >= 0) editor.select({static_cast<size_t>(change.selected)});
    editor.say(text(change.message));
    if (status) status->setText(text(change.message)), status->show();
    return true;
}

QLabel *status_line(const char *name) {
    QLabel *made = hint(QString());
    made->setObjectName(name);
    made->hide();
    return made;
}

QLabel *Fields::add(const QString &label, QWidget *field, bool whole_row) {
    auto *name = new QLabel(label);
    name->setWordWrap(true);
    name->setAlignment(Qt::AlignLeft | Qt::AlignBottom);
    name->setBuddy(field);
    field->setAccessibleName(label);
    field->setMinimumWidth(60);
    if (whole_row && cell_ % 2) ++cell_;
    const int row = cell_ / 2 * 2, column = cell_ % 2;
    addWidget(name, row, column, 1, whole_row ? 2 : 1);
    addWidget(field, row + 1, column, 1, whole_row ? 2 : 1);
    cell_ += whole_row ? 2 : 1;
    return name;
}

void Worker::run(std::function<Json()> work, std::function<void(const Json &, const std::string &)> done) {
    pool_.start([this, work = std::move(work), done = std::move(done)] {
        auto answer = std::make_shared<Json>();
        std::string error;
        try {
            *answer = work();
        } catch (const std::exception &e) {
            error = e.what();
        }
        QMetaObject::invokeMethod(this, [done, answer, error] { done(*answer, error); }, Qt::QueuedConnection);
    });
}

void Worker::change(Editor &editor, QPushButton *button, QLabel *status, std::function<Change()> work) {
    const unsigned long long revision = editor.document().revision();
    auto made = std::make_shared<Change>();
    button->setEnabled(false);
    editor.say("Working it out…");
    run(
        [work = std::move(work), made] {
            *made = work();
            return Json();
        },
        [&editor, button, status, made, revision](const Json &, const std::string &error) {
            button->setEnabled(true);
            if (!error.empty()) editor.say(text(error), true);
            else if (revision != editor.document().revision()) editor.say("The drawing changed meanwhile. Try it again.", true);
            else apply(editor, *made, status);
        });
}

}  // namespace surfaces

void add_surfaces(Editor &editor) {
    using namespace surfaces;
    editor.add_section(Tab::Design, "Joinery and nesting", joinery_panel(editor), false);
    editor.add_section(Tab::Templates, "Project wizards", wizards_panel(editor), false);
    QWidget *relief = relief_panel(editor);
    editor.add_section(Tab::Relief, "3D relief · image / STL", relief);
    editor.add_section(Tab::Relief, "Roughing first", roughing_panel(editor, relief));
    editor.add_section(Tab::Rotary, "Rotary · cylindrical machining", rotary_panel(editor));
    editor.add_section(Tab::Cam, "Tile an oversized job", tiles_panel(editor), false);
    editor.add_section(Tab::Cam, "Fixture clearance", fixtures_panel(editor), false);
    add_preview_3d(editor);
}

}  // namespace desktop
}  // namespace kerfkite
