// What no one part answers for: the window on a small screen, dark colours, numbers as they are typed elsewhere, what is
// asked before the program ends, and damaged files.
#include <QCloseEvent>
#include <QDir>
#include <QLineEdit>
#include <QLocale>
#include <QPlainTextEdit>
#include <QScrollArea>
#include <QScrollBar>
#include <QToolButton>

#include "../../desktop/form.hpp"
#include "../../desktop/side_panel.hpp"
#include "bench.hpp"

using namespace bench;

namespace {

void settle(Bench &b, int milliseconds = 60) {
    b.until([] { return false; }, milliseconds);
}

// Every tab can be read and reached: nothing squeezed or cut off sideways, however little room there is.
void small_screen() {
    Bench b(false);
    for (auto *section : b.window.findChildren<Section *>()) section->open(true);
    b.window.resize(1024, 700);
    settle(b);
    std::printf("least size of the window, every section open: %d x %d\n", b.window.minimumSizeHint().width(), b.window.minimumSizeHint().height());
    CHECK(b.window.width() <= 1024 && b.window.height() <= 700);
    int tabs = 0, words = 0;
    for (auto *tab : b.window.findChildren<QToolButton *>()) {
        if (!tab->objectName().startsWith("tab_")) continue;
        ++tabs;
        tab->click();
        settle(b, 20);
        for (auto *area : b.window.findChildren<QScrollArea *>()) {
            if (!area->isVisible() || !area->widget()) continue;
            CHECK(area->horizontalScrollBar()->maximum() == 0);
            for (auto *label : area->widget()->findChildren<QLabel *>()) {
                if (!label->isVisible() || !label->wordWrap() || label->text().isEmpty()) continue;
                ++words;
                if (label->height() < label->heightForWidth(label->width())) check(false, qPrintable("squeezed: " + label->text().left(60)), __LINE__);
            }
        }
    }
    CHECK(tabs >= 14 && words > 60);
    b.act("design_panel");  // the drawing gets the room of the design tabs
    CHECK(!b.find<SidePanel>("design_tabs")->isVisible() && b.find<QPushButton>("stop")->isVisible());
    b.editor().show_section("Layers and cutting order");
    CHECK(b.find<SidePanel>("design_tabs")->isVisible() && b.find<QAction>("design_panel")->isChecked());
}

// A section that is opened from elsewhere is in view.
void sections_in_view() {
    Bench b(false);
    for (auto *section : b.window.findChildren<Section *>()) section->open(true);
    for (const char *title : {"Joinery and nesting", "Shapes", "Camera bed registration", "Fixture clearance", "Macros", "Controller settings"}) {
        b.editor().show_section(title);
        settle(b, 30);
        for (auto *section : b.window.findChildren<Section *>()) {
            if (section->title() != title) continue;
            auto *area = qobject_cast<QScrollArea *>(section->parentWidget()->parentWidget()->parentWidget());
            CHECK(area && area->isVisible());
            if (!area) continue;
            const int top = section->mapTo(area->viewport(), QPoint(0, 0)).y();
            const QScrollBar *bar = area->verticalScrollBar();
            CHECK(top == 0 || (top > 0 && bar->value() == bar->maximum() && top < area->viewport()->height()));
        }
    }
}

double brightness(const QColor &c) {
    const auto part = [](double v) { return v <= 0.03928 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
    return 0.2126 * part(c.redF()) + 0.7152 * part(c.greenF()) + 0.0722 * part(c.blueF());
}

// The words of every label stand out from what is behind them, by WCAG's 4.5 to 1, light and dark.
void contrast() {
    for (const char *look : {"light", "dark"}) {
        Bench b(false);
        b.window.set_appearance(look);
        for (auto *section : b.window.findChildren<Section *>()) section->open(true);
        for (auto *tab : b.window.findChildren<QToolButton *>()) {
            if (!tab->objectName().startsWith("tab_")) continue;
            tab->click();
            settle(b, 10);
            for (auto *label : b.window.findChildren<QLabel *>()) {
                if (!label->isVisible() || !label->isEnabled() || label->text().trimmed().isEmpty() || label->width() < 8 || label->height() < 8) continue;
                const QImage seen = label->grab().toImage();
                const double behind = brightness(seen.pixelColor(1, 1));
                double most = 1;
                for (int y = 0; y < seen.height(); ++y)
                    for (int x = 0; x < seen.width(); ++x) {
                        const double ink = brightness(seen.pixelColor(x, y));
                        most = std::max(most, (std::max(ink, behind) + 0.05) / (std::min(ink, behind) + 0.05));
                    }
                if (most < 4.5) check(false, qPrintable(QString("%1: %2 to 1: %3").arg(look).arg(most, 0, 'f', 1).arg(label->text().left(50))), __LINE__);
            }
        }
        CHECK(true);
    }
}

void type(QWidget *field, const QString &words) {
    auto *line = qobject_cast<QLineEdit *>(field);
    (line ? line : field->findChild<QLineEdit *>())->selectAll();
    for (const QChar c : words) {
        QKeyEvent press(QEvent::KeyPress, 0, Qt::NoModifier, QString(c));
        QApplication::sendEvent(field, &press);
    }
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QApplication::sendEvent(field, &enter);
}

// A stop and a comma both begin the decimals, on any computer: a depth of 1.5 must never become 15.
void numbers_typed() {
    const QLocale before;
    for (const QLocale::Language language : {QLocale::German, QLocale::English, QLocale::French}) {
        QLocale::setDefault(QLocale(language));
        Bench b(false);
        for (const char *name : {"depth", "shapeX", "tool_diameter", "textSize"})
            for (const char *typed : {"1.5", "1,5"}) {
                auto *field = b.find<QDoubleSpinBox>(name);
                field->setValue(7);
                type(field, typed);
                CHECK(field->value() == 1.5);
            }
        CHECK(b.document().number("depth") == 1.5);
        b.press("fixtureAdd");
        auto *plain = b.find<QLineEdit>("fixture_diameter");
        type(plain, "12,5");
        CHECK(plain->text() == "12.5");
        bool sound = false;
        CHECK(typed_number("1,500", &sound) == 1.5 && sound);
        typed_number("1.234,5", &sound);
        CHECK(!sound);
        b.document().mark_saved();
    }
    QLocale::setDefault(before);
}

// Closing asks for what is open in the script and macro windows and saved nowhere.
void drafts() {
    Bench b(false);
    b.document().mark_saved();
    int asked = 0;
    QString question;
    bool leave = false;
    QTimer answer;
    QObject::connect(&answer, &QTimer::timeout, [&] {
        if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
            ++asked;
            question = box->text();
            box->button(leave ? QMessageBox::Discard : QMessageBox::Cancel)->click();
        }
    });
    answer.start(5);
    b.act("cad_script");
    b.act("cad_macros");
    b.find<QPlainTextEdit>("cad-script-source")->appendPlainText("cube(3);");
    b.find<QPlainTextEdit>("cad-macro-source")->appendPlainText("rect 5 5");
    b.window.close();
    CHECK(asked == 1 && question.contains("CAD script") && question.contains("CAD macro") && b.window.isVisible());
    leave = true;
    b.window.close();
    CHECK(asked == 2 && !b.window.isVisible());
}

bool waited(const std::function<bool()> &done) {
    QElapsedTimer timer;
    timer.start();
    while (!done())
        if (timer.elapsed() > 5000) return false;
        else QApplication::processEvents(QEventLoop::AllEvents, 5);
    return true;
}

// What is kept on this computer may be damaged; the window opens, and what can be made again is.
void damaged_stores() {
    QTemporaryDir folder;
    const auto put = [&](const char *name, const QByteArray &bytes) {
        QFile file(folder.filePath(QString(name) + ".json"));
        CHECK(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size());
    };
    {
        Workstation workstation(false);
        MainWindow window(workstation, folder.path());
        window.findChild<QPushButton *>("rectangle")->click();
        window.findChild<QPushButton *>("projectSaveLibrary")->click();
        waited([&] { return window.findChild<QLabel *>("projectLibraryStatus")->text().startsWith("Saved"); });
        window.document().mark_saved();
        workstation.close();
    }
    const QStringList names = QDir(folder.path()).entryList({"library-*.json"});
    CHECK(names.size() == 1);
    for (const char *name : {"window", "recent-projects", "machines", "sender-macros", "cad-macros", "tool-library", "material-tool-presets", "material-samples",
                             "template-library", "recovery-state", "recovery-draft"})
        put(name, name[0] == 'm' ? "{\"tools\":5" : "[5,{\"id\":[]},null]");
    put("library", "[{\"id\":\"x\",\"name\":7,\"revisions\":[1e300]},4]");
    Workstation workstation(false);
    MainWindow window(workstation, folder.path());
    window.restore_layout();
    window.show();
    auto *list = window.findChild<QListWidget *>("projectList");
    CHECK(waited([&] { return list->count() == 1 && list->item(0)->text().startsWith("Untitled project"); }));
    list->setCurrentRow(0);
    window.findChild<QPushButton *>("projectOpen")->click();
    CHECK(waited([&] { return window.document().objects().size() == 1; }));
    CHECK(QFile::exists(folder.filePath("machines.json.damaged")));
    window.document().mark_saved();
}

// A name in any script, with spaces and quotes, in every place a file is read or written.
void any_file_name() {
    Bench b(false);
    QTemporaryDir folder;
    const QString place = folder.filePath(QString::fromUtf8("Zeichnungen für 日本 & 'x'"));
    CHECK(QDir().mkpath(place));
    const QString project = place + QString::fromUtf8("/größe 猫.cncstudio.json"), code = place + QString::fromUtf8("/tëst.nc");
    b.press("rectangle");
    CHECK(b.window.save_to(project));
    CHECK(b.window.open(project) && b.document().objects().size() == 1 && b.window.windowTitle().startsWith(QString::fromUtf8("größe 猫")));
    b.press("preview");
    CHECK(b.says("Preview ready") && b.window.export_to(code) && QFile::exists(code));
    CHECK(b.editor().open_file(code) && b.says("Review ready"));
    b.document().mark_saved();
}

void pressed(Bench &b, const char *name) {
    auto *button = b.find<QAbstractButton>(name);
    CHECK(button && button->isEnabled());
    if (button) button->click();
    settle(b, 10);
}
void chosen(Bench &b, const char *name, const QString &data) {
    auto *box = b.find<QComboBox>(name);
    CHECK(box->findData(data) >= 0);
    box->setCurrentIndex(box->findData(data));
    emit box->activated(box->currentIndex());
}
bool ready(Bench &b) {
    return b.until([&] { return b.find<QLabel>("solid-status")->text() == "Solid ready."; });
}
double wide(const Bench &b, size_t index) {
    const Box box = const_cast<Bench &>(b).document().bounds(index);
    return box[2] - box[0];
}

void begin(Bench &b) {
    b.document().mark_saved();
    b.act("new");
}

// What one part makes, another takes further.
void between_parts() {
    Bench b(false);
    const auto &objects = b.document().objects();
    // Everything that is made goes on the chosen layer: a template, lettering, a wizard's parts, a typed shape.
    b.find<QLineEdit>("designLayerName")->setText("Second");
    b.press("designLayerCreate");
    const std::string layer = b.document().active_layer();
    CHECK(layer != "default");
    b.act("template_library");
    auto *grid = b.find<QListWidget>("libraryGrid");
    CHECK(b.until([&] { return grid->count() > 0; }));
    grid->setCurrentRow(0);
    b.press("libraryInsert");
    b.press("addText");
    b.press("wizardAdd");
    CHECK(b.says("Box added"));
    b.find<QLineEdit>("cad-command")->setText("circle 5 30 30");
    b.press("cad-command-run");
    CHECK(b.until([&] { return string_of(objects.at(objects.size() - 1), "name") == "Circle"; }));
    CHECK(objects.size() == 8);
    for (const Json &object : objects) CHECK(string_of(object, "designLayerId") == layer);
    // Lettering made a relief is cut as one, and one step takes it back to lettering that can be edited.
    begin(b);
    b.press("addText");
    b.press("raisedText");
    CHECK(b.until([&] { return objects.at(0).contains("surface"); }));
    b.press("preview");
    CHECK(b.says("Preview ready"));
    b.act("undo");
    CHECK(objects.size() == 1 && objects.at(0).contains("textOptions") && !objects.at(0).contains("surface"));
    b.editor().select({0});
    b.press("editText");
    CHECK(!b.said().contains("Select a text object"));

    // A script typed at the drawing is a feature of the part, is edited from the part's own panel, and what is cut
    // from it follows.
    begin(b);
    b.find<QToolButton>("tab_3d_cad")->click();
    b.find<QLineEdit>("cad-command")->setText("cube([40,25,5]);");
    b.press("cad-command-run");
    CHECK(ready(b));
    chosen(b, "solid-source", "section");
    pressed(b, "solid-transfer");
    CHECK(b.until([&] { return objects.size() == 1; }) && std::fabs(wide(b, 0) - 40) < 1e-6);
    pressed(b, "tab_3d_cad");
    b.find<QListWidget>("solid-tree")->setCurrentRow(0);
    pressed(b, "solid-edit-script");
    auto *source = b.find<QPlainTextEdit>("cad-script-source");
    CHECK(source->isVisible() && source->toPlainText().contains("cube([40,25,5])"));
    source->setPlainText("cube([44,25,5]);");
    pressed(b, "cad-script-apply");
    CHECK(b.until([&] { return std::fabs(wide(b, 0) - 44) < 1e-6; }));
    b.press("preview");
    CHECK(b.says("Preview ready"));
    b.act("undo");  // the script; what is cut follows back
    CHECK(b.until([&] { return std::fabs(wide(b, 0) - 40) < 1e-6; }));
    b.act("redo");
    CHECK(b.until([&] { return std::fabs(wide(b, 0) - 44) < 1e-6; }));

    // A trace goes to the bed through the camera's registration.
    begin(b);
    b.press("camera-reg-demo");
    CHECK(b.until([&] { return b.button("tracePreview")->isEnabled(); }));
    b.press("tracePreview");
    CHECK(b.until([&] { return b.button("traceAdd")->isEnabled(); }));
    b.press("camera-reg-fit");
    CHECK(b.until([&] { return b.button("camera-reg-add")->isEnabled(); }));
    b.press("camera-reg-add");
    CHECK(objects.size() == 1);

    QTemporaryDir folder;
    // An imported drawing is output only once its layers are turned on, and then previews.
    begin(b);
    const QString drawing = folder.filePath("part.dxf");
    write_file(drawing, "0\nSECTION\n2\nENTITIES\n0\nCIRCLE\n8\nHoles\n10\n40\n20\n40\n40\n8\n0\nENDSEC\n0\nEOF\n");
    CHECK(b.editor().open_file(drawing) && b.says("Review ready"));
    b.press("import-commit");
    CHECK(objects.size() == 1 && !b.document().output(0));
    b.document().edit([](Document::Parts &parts) {
        for (Json &row : parts.extras["designLayers"]) row["output"] = true;
    });
    b.editor().act([] {});
    b.press("preview");
    CHECK(b.says("Preview ready") && b.document().output(0));
    b.document().mark_saved();
}

}  // namespace

void test_whole() {
    between_parts();
    small_screen();
    sections_in_view();
    contrast();
    numbers_typed();
    drafts();
    damaged_stores();
    any_file_name();
}
