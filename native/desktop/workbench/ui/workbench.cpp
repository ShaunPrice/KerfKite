#include "workbench.hpp"

#include <QCheckBox>
#include <QHeaderView>
#include <QKeyEvent>
#include <QMenu>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

#include "../../form.hpp"
#include "inside.hpp"

namespace kerfkite {
namespace desktop {

Inside &inside(Editor &editor) {
    if (auto *found = editor.findChild<QObject *>("workbench", Qt::FindDirectChildrenOnly)) return *static_cast<Inside *>(found);
    auto *made = new Inside(editor);
    made->setObjectName("workbench");
    return *made;
}

CadLinks &cad_links(Editor &editor) { return inside(editor).links; }

bool pendant_has_keys(Editor &editor) {
    const auto *pendant = editor.window()->findChild<QCheckBox *>("pendantEnabled");
    return pendant && pendant->isChecked();
}

bool stopped_by_escape(Editor &editor, QKeyEvent *event) {
    if (event->key() != Qt::Key_Escape || !bool_of(editor.status(), "active")) return false;
    if (auto *stop = editor.window()->findChild<QPushButton *>("stop")) emit stop->pressed();
    return true;
}

Beside::Beside(Editor &editor, const char *name, const QString &title, const QSize &size) : QDialog(editor.window()), editor_(editor) {
    setObjectName(name);
    setWindowTitle(title);
    setWindowFlag(Qt::WindowContextHelpButtonHint, false);
    setModal(false);
    open_at(this, size.width(), size.height());
}

void Beside::bring() {
    show();
    raise();
    activateWindow();
}

void Beside::keyPressEvent(QKeyEvent *event) {
    if (!stopped_by_escape(editor_, event)) QDialog::keyPressEvent(event);
}

void add_shortcuts(Editor &editor) {
    editor.add_action("Help", "keyboard_shortcuts", "&Keyboard shortcuts", QKeySequence(), [&editor] {
        auto *window = editor.window()->findChild<Beside *>("shortcuts");
        if (window) return window->bring();
        window = new Beside(editor, "shortcuts", "Keyboard shortcuts", {620, 640});
        auto *table = new QTableWidget(0, 3);
        table->setObjectName("shortcut_list");
        table->setAccessibleName("Keyboard shortcuts");
        table->setHorizontalHeaderLabels({"Where", "Keys", "What it does"});
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        table->verticalHeader()->hide();
        table->horizontalHeader()->setStretchLastSection(true);
        const auto add = [table](const QString &where, const QString &keys, const QString &what) {
            const int row = table->rowCount();
            table->insertRow(row);
            int column = 0;
            for (const QString &each : {where, keys, what}) table->setItem(row, column++, new QTableWidgetItem(each));
        };
        const auto native = [](const char *keys) { return QKeySequence(keys).toString(QKeySequence::NativeText); };
        add("Machine", "Esc", "STOP, while a job runs");
        for (const QAction *action : editor.actions()) {
            if (action->shortcuts().isEmpty()) continue;
            QStringList keys;
            for (const QKeySequence &each : action->shortcuts()) keys << each.toString(QKeySequence::NativeText);
            add("Menus", keys.join(", "), action->text().remove('&').remove("…"));
        }
        const QString pan = "Arrow keys, middle-drag";
        for (const auto &[where, keys, what] : std::initializer_list<std::array<QString, 3>>{
                 {"Drawing", "F", "Fit the visible drawing"},
                 {"Drawing", "+ and -", "Zoom in and out"},
                 {"Drawing", "Scroll", "Zoom around the pointer"},
                 {"Drawing", pan, "Move the view"},
                 {"Drawing", "Shift+click", "Add to the selection, or take from it"},
                 {"Drawing", "Num 0, 1, 9, 3, 4, 7, 2", "3D view: isometric, front, back, right, left, top, bottom"},
                 {"Drawing", "Esc", "End the tool in use"},
                 {"3D view", "Arrow keys, drag", "Turn the model"},
                 {"3D view", "Shift+arrow keys, middle-drag", "Move the view"},
                 {"3D view", "F, + and -", "Fit, zoom in and out"},
                 {"3D view", "Num 0, 1, 9, 3, 4, 7, 2", "Isometric, front, back, right, left, top, bottom"},
                 {"Command line", "Enter", "Run the command"},
                 {"Command line", "↑ and ↓", "Recall what was entered"},
                 {"Command line", "Tab", "Complete a word"},
                 {"Command line", "Esc", "Back to the drawing"},
                 {"CAD script", "F5", "Build the preview"},
                 {"CAD script", "F6, " + native("Ctrl+Return"), "Build and apply"},
                 {"Find a tool", "↑, ↓ and Enter", "Choose a result and go to it"},
             })
            add(where, keys, what);
        table->resizeColumnsToContents();
        auto *column = new QVBoxLayout(window);
        column->addWidget(table);
        window->bring();
    });
}

void add_workbench(Editor &editor) {
    inside(editor).views = new Views(editor);
    add_commands(editor);
    add_macros(editor);
    add_finder(editor);
    add_guides(editor);
    add_lessons(editor);
    add_assistant(editor);
    add_shortcuts(editor);
}

}  // namespace desktop
}  // namespace kerfkite
