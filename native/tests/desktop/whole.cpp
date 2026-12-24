// What no one part answers for: the window on a small screen, dark colours, numbers as they are typed elsewhere, what is
// asked before the program ends, and damaged files.
#include <QCloseEvent>
#include <QDir>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMenuBar>
#include <QPlainTextEdit>
#include <QScrollArea>
#include <QScrollBar>
#include <QToolButton>
#include <algorithm>
#include <map>
#include <random>
#include <type_traits>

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
    CHECK(b.window.width() <= 1024);  // no tab makes it wider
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
            const int high = area->viewport()->height();
            // At the top, or as near to it as the last sections come. A line that wraps later may move them a little.
            const bool seen = top == 0 || (top > 0 && top < (bar->value() == bar->maximum() ? high : high / 2));
            CHECK(seen);
            if (!seen) std::printf("%s: at %d, scrolled %d of %d, %d high\n", title, top, bar->value(), bar->maximum(), high);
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

// The program open twice on one computer: what one window adds to a library stays when the other adds to it as well.
void two_windows() {
    QTemporaryDir folder;
    Workstation one(false), two(false);
    MainWindow first(one, folder.path()), second(two, folder.path());
    MainWindow *windows[] = {&first, &second};
    QTimer yes;
    QObject::connect(&yes, &QTimer::timeout, [] {
        if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) box->button(QMessageBox::Yes)->click();
    });
    yes.start(5);
    const auto press = [](MainWindow &window, const char *name) { window.findChild<QPushButton *>(name)->click(); };
    for (int i = 0; i < 2; ++i) {
        MainWindow &window = *windows[i];
        const QString name = i ? "Second" : "First";
        window.show();
        window.findChild<QLineEdit *>("toolLibraryName")->setText(name);
        press(window, "toolLibrarySave");
        window.findChild<QLineEdit *>("setupMacroName")->setText(name);
        press(window, "setupMacroSave");
        window.findChild<QLineEdit *>("machine-name")->setText(name);
        press(window, "machine-save");
        press(window, "rectangle");
        window.findChild<QAction *>("save_template")->trigger();
        window.findChild<QLineEdit *>("templateName")->setText(name);
        press(window, "confirmTemplate");
    }
    first.findChild<QDoubleSpinBox *>("toolLibraryMaxRpm")->setValue(20000);  // written with the tools, too
    Store store(folder.path());
    const auto names = [&](const char *file, const char *list) {
        const Json all = store.read(file);
        QStringList out;
        for (const Json &each : list ? all.at(list) : all) out << text(string_of(each, "name"));
        return out;
    };
    for (const auto &[file, list] : {std::pair<const char *, const char *>{"tool-library", "tools"}, {"sender-macros", "macros"}, {"machines", nullptr}, {"template-library", "custom"}}) {
        const QStringList all = names(file, list);
        if (!all.contains("First") || !all.contains("Second")) check(false, qPrintable(QString(file) + ": " + all.join(", ")), __LINE__);
    }
    // And what one takes out, the other does not bring back.
    auto *tools = second.findChild<QComboBox *>("toolLibraryTool");
    tools->setCurrentIndex(tools->findData("First"));
    press(second, "toolLibraryDelete");
    press(first, "toolLibrarySave");
    CHECK(names("tool-library", "tools").contains("Second"));
    for (MainWindow *window : windows) window->document().mark_saved();
}

// The project's file was changed by another window, or by a folder kept the same on two computers: a save asks first.
void changed_on_disk() {
    Bench b(false), other(false);
    QTemporaryDir folder;
    const QString file = folder.filePath("part.cncstudio.json");
    // Answered as soon as it is asked: the bench would say Yes a moment later.
    struct Answer : QObject {
        bool eventFilter(QObject *watched, QEvent *event) override {
            if (auto *box = qobject_cast<QMessageBox *>(watched); box && event->type() == QEvent::Show) {
                ++asked;
                QMetaObject::invokeMethod(box, [box, with = with] { box->button(with)->click(); }, Qt::QueuedConnection);
            }
            return false;
        }
        int asked = 0;
        QMessageBox::StandardButton with = QMessageBox::Cancel;
    } answer;
    qApp->installEventFilter(&answer);
    b.press("rectangle");
    CHECK(b.window.save_to(file) && other.window.open(file));
    b.press("ellipse");
    b.act("save");
    b.press("ellipse");
    b.act("save");
    CHECK(answer.asked == 0 && !b.window.isWindowModified());
    const std::string theirs = read_file(file);
    other.press("line");
    other.act("save");
    CHECK(answer.asked == 1 && read_file(file) == theirs && other.window.isWindowModified());
    answer.with = QMessageBox::Yes;
    other.act("save");
    CHECK(answer.asked == 2 && read_file(file) != theirs && !other.window.isWindowModified());
    other.press("line");
    other.act("save");
    CHECK(answer.asked == 2 && QFile::remove(file));
    other.press("line");
    other.act("save");  // there is nothing to lose
    CHECK(answer.asked == 2 && QFile::exists(file));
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

// ---- the web editor's own projects, made again here step by step

const Json *part(const Json &of, const std::string &name) {
    const auto found = of.find(name);
    return found == of.end() ? nullptr : &*found;
}

// Where two projects differ, or nothing. Names made at random differ, and a layer that is not named is the default one.
std::string unlike(const Json &got, const Json &want, const std::string &at = "$") {
    if (want.is_number() && got.is_number()) {
        const double a = got.get<double>(), b = want.get<double>();
        return std::fabs(a - b) <= 2e-5 * std::max(1.0, std::fabs(b)) ? "" : at + ": " + got.dump() + " for " + want.dump();
    }
    if (want.is_string() && got.is_string()) {
        const std::string a = got.get<std::string>(), b = want.get<std::string>();
        const bool made = a.size() == b.size() && a.size() >= 32;
        return a == b || made ? "" : at + ": " + a + " for " + b;
    }
    if (want.is_array() && got.is_array()) {
        if (got.size() != want.size()) return at + ": " + std::to_string(got.size()) + " for " + std::to_string(want.size());
        for (size_t i = 0; i < want.size(); ++i)
            if (const std::string found = unlike(got.at(i), want.at(i), at + "[" + std::to_string(i) + "]"); !found.empty()) return found;
        return "";
    }
    if (want.is_object() && got.is_object()) {
        for (const auto &item : want.items()) {
            const Json *own = part(got, item.key());
            if (!own) return at + "." + item.key() + " is missing";
            if (const std::string found = unlike(*own, item.value(), at + "." + item.key()); !found.empty()) return found;
        }
        for (const auto &item : got.items())
            if (!part(want, item.key()) && item.key() != "designLayerId" && item.key() != "rotationPivot") return at + "." + item.key() + " is not the web editor's";
        return "";
    }
    // A parameter is a number in one and the text of a number in the other: the web editor reads either.
    if (want.is_string() && got.is_number()) return QString::fromStdString(want.get<std::string>()).toDouble() == got.get<double>() ? "" : at;
    return got == want ? "" : at + ": " + got.dump() + " for " + want.dump();
}

// Every control is reached with Tab alone, column by column, and the tabs' names with the arrow keys.
void by_keyboard() {
    Bench b(false);
    b.window.resize(1280, 800);
    b.window.activateWindow();
    b.press("rectangle");
    const auto press = [](int key) {
        QWidget *on = QApplication::focusWidget();
        QKeyEvent event(QEvent::KeyPress, key, Qt::NoModifier, key == Qt::Key_Tab ? "\t" : "");
        QApplication::sendEvent(on, &event);
        QApplication::processEvents();
        return QApplication::focusWidget();
    };
    for (const char *front : {"tab_design", "tab_properties", "tab_3d_cad", "tab_control", "tab_quote"}) {
        b.find<QToolButton>(front)->click();
        settle(b);
        auto *start = b.find<QToolButton>("tab_cam")->isChecked() ? b.find<QToolButton>("tab_cam") : b.find<QToolButton>(front);
        start->setFocus();
        std::vector<QWidget *> order;
        do {
            order.push_back(QApplication::focusWidget());
            press(Qt::Key_Tab);
        } while (QApplication::focusWidget() != start && order.size() < 400);
        CHECK(order.size() < 400);
        QStringList columns;
        for (QWidget *each : order) {
            const QString column = each->window() != &b.window                            ? "elsewhere"
                                   : b.find<QWidget>("design_tabs")->isAncestorOf(each)   ? "design"
                                   : b.find<QWidget>("machine_tabs")->isAncestorOf(each) ? "machine"
                                                                                         : "";
            if (!column.isEmpty() && (columns.isEmpty() || columns.back() != column)) columns << column;
        }
        columns.removeDuplicates();
        CHECK(columns.size() == 2);
        for (QWidget *each : b.window.findChildren<QWidget *>()) {
            if (each->window() != &b.window || !each->isVisible() || !each->isEnabled() || each->focusProxy() || each->objectName().startsWith("tab_")) continue;
            if ((each->focusPolicy() & Qt::TabFocus) != Qt::TabFocus || std::find(order.begin(), order.end(), each) != order.end()) continue;
            std::printf("  %s: Tab does not reach %s %s\n", front, each->metaObject()->className(), each->objectName().toUtf8().constData());
            ++failed;
        }
    }
    for (const QAction *menu : b.window.menuBar()->actions()) CHECK(menu->menu() && !menu->menu()->isEmpty());
    b.act("machine_probe_levelling");
    CHECK(b.find<QToolButton>("tab_control")->isChecked() && b.button("levelProbe")->isVisible());
    b.find<QToolButton>("tab_design")->click();
    b.find<QToolButton>("tab_design")->setFocus();
    CHECK(press(Qt::Key_Down)->objectName() == "tab_3d_cad" && b.find<QToolButton>("tab_3d_cad")->isChecked());
}

void set_field(Bench &b, const std::string &name, const Json &value) {
    QWidget *field = b.window.findChild<QWidget *>(QString::fromStdString(name));
    if (!field) return check(false, ("no " + name).c_str(), __LINE__);
    if (auto *number = qobject_cast<QDoubleSpinBox *>(field)) number->setValue(value.get<double>());
    else if (auto *button = qobject_cast<QAbstractButton *>(field)) button->isChecked() != value.get<bool>() ? button->click() : void();
    else if (auto *line = qobject_cast<QLineEdit *>(field)) {
        line->setText(QString::fromStdString(value.is_string() ? value.get<std::string>() : value.dump()));
        emit line->textEdited(line->text());
        emit line->editingFinished();
    } else if (auto *box = qobject_cast<QComboBox *>(field)) {
        const QString wanted = QString::fromStdString(value.get<std::string>());
        const int at = std::max(box->findData(wanted), box->findText(wanted));
        check(at >= 0, ("no choice of " + name).c_str(), __LINE__);
        box->setCurrentIndex(at);
        emit box->activated(at);
    }
}

void made_as_the_web_editor_makes_it() {
    const Json entries = Json::parse(read_file(source_file("native/tests/data/web-editor.json"), 10000000));
    std::map<std::string, const Json *> projects;
    for (const Json &entry : entries) projects[entry.at("name").get<std::string>()] = &entry.at("project");
    const Json first = Json::parse(R"({"mode":"router","protocol":"grbl","operation":"line","feed":600,"power":1000,"depth":1,"step":0.5,"width":400,"height":300,
        "laser_pattern":"continuous","lead_shape":"straight","lead_in":0,"passes":1,"tool_diameter":3.175,"stepover":1,"safe":5,"plunge":100,"pen_lift":"z",
        "pen_nib":0,"knife_offset":0.25,"interval":0.2,"kerf":0.1,"pen_up_power":0})");
    Bench b(false);
    int made = 0;
    // Until what the last step began is finished and shown.
    const auto calm = [&](int milliseconds) {
        settle(b, milliseconds);
        b.until([&] { return !b.said().endsWith(QString::fromUtf8("…")) && !b.find<QLabel>("solid-status")->text().endsWith(QString::fromUtf8("…")); });
        settle(b, 15);
    };
    const auto click = [&](std::string name) {
        if (name == "rect") name = "rectangle";
        if (auto *button = b.window.findChild<QAbstractButton *>(QString::fromStdString(name))) button->click();
        else if (auto *entry = b.window.findChild<QAction *>(QString::fromStdString(name))) entry->trigger();
        else check(false, ("no " + name).c_str(), __LINE__);
        calm(15);
    };
    for (const Json &entry : entries) {
        const Json *steps = part(entry, "steps");
        if (!steps) continue;
        const std::string name = entry.at("name").get<std::string>();
        begin(b);
        b.document().edit([&](Document::Parts &parts) {
            for (const auto &item : first.items()) parts.settings[item.key()] = item.value();
        });
        b.editor().act([] {});
        for (const Json &step : *steps) {
            const std::string kind = step.at(0).get<std::string>();
            if (kind == "set") set_field(b, step.at(1).get<std::string>(), step.at(2));
            else if (kind == "click") click(step.at(1).get<std::string>());
            else if (kind == "button") click(step.at(2).get<std::string>());
            else if (kind == "checkall") click("layoutAll");
            else if (kind == "tab") click("tab_3d_cad");
            else if (kind == "wait") calm(static_cast<int>(step.at(1).get<double>()) / 2);
            else if (kind == "sel") {
                std::vector<size_t> all;
                for (const Json &index : step.at(1)) all.push_back(static_cast<size_t>(index.get<double>()));
                b.editor().select(all);
            } else if (kind == "prompt") {
                for (const Json &field : step.at(2)) set_field(b, field.at(0).get<std::string>(), field.at(1));
                click(step.at(1).get<std::string>());
            } else if (kind == "cmd") {
                set_field(b, "cad-command", step.at(1));
                click("cad-command-run");
            } else if (kind == "load") {
                b.document().mark_saved();
                CHECK(b.editor().open_project(projects.at(step.at(1).get<std::string>())->dump(), "Opened."));
                calm(60);
            } else if (kind == "file")
                set_field(b, step.at(1).get<std::string>(), Json(source_file("tests/pcb/" + QString::fromStdString(step.at(2).get<std::string>())).toStdString()));
            else check(false, ("no step " + kind).c_str(), __LINE__);
        }
        Json got = b.document().content(), want = entry.at("project");
        for (const char *key : {"paths", "operations", "path_depths", "path_powers"}) got["settings"].erase(key);
        got.erase("metadata"), want.erase("metadata");
        const std::string found = unlike(got, want);
        ++made;
        if (!found.empty()) check(false, (name + ": " + found.substr(0, 200)).c_str(), __LINE__);
    }
    std::printf("projects made as the web editor makes them: %d\n", made);
    CHECK(made > 50);
    b.document().mark_saved();
}

// Buttons, fields, choices and drags in any order. Whatever was done: one undo is exactly what was before it, redo what
// came of it; a save opens as the same project; and what is said to be the current preview is of the job as it is now.
void in_any_order() {
    const auto drawing = [](const Document &d) {  // what is kept beside it is no step to undo
        Json extras = d.extras();
        for (const char *name : {"placementSnap", "fixtureSetup", "business", "cycleTime"}) extras.erase(name);
        return Json::array({d.objects(), d.settings(), std::move(extras)});
    };
    const QStringList left_out = {"tab_", "quit", "stop", "confirmed", "phone-", "print", "projectNew", "projectOpen", "projectRecover", "loadProject", "openLibrary", "traceCamera", "solid-undo", "solid-redo"};
    for (const unsigned seed : {3u, 14u, 15u}) {
        std::mt19937 random(seed);
        const auto pick = [&](size_t count) { return static_cast<size_t>(random() % count); };
        Bench b(false);
        Document &d = b.document();
        for (auto *section : b.window.findChildren<Section *>()) section->open(true);
        std::vector<QToolButton *> tabs;
        for (auto *tab : b.window.findChildren<QToolButton *>())
            if (tab->objectName().startsWith("tab_")) tabs.push_back(tab);
        QTimer refuse;  // a file is never chosen
        QObject::connect(&refuse, &QTimer::timeout, [] {
            if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget()); dialog && !qobject_cast<QMessageBox *>(dialog)) dialog->reject();
        });
        refuse.start(5);
        const auto quiet = [&] {
            for (int i = 0; i < 3; ++i) b.until([&] { return b.workstation.idle(); }), QApplication::processEvents();
        };
        const auto usable = [&](const QWidget *each) {
            if (!each->isVisible() || !each->isEnabled() || each->window() != &b.window || each->objectName().isEmpty()) return false;
            return std::none_of(left_out.begin(), left_out.end(), [&](const QString &name) { return each->objectName().startsWith(name); });
        };
        const auto any = [&](auto *kind) {
            using Kind = std::remove_pointer_t<decltype(kind)>;
            std::vector<Kind *> all;
            for (Kind *each : b.window.findChildren<Kind *>())
                if (usable(each)) all.push_back(each);
            return all.empty() ? nullptr : all[pick(all.size())];
        };
        b.press("rectangle");
        for (int step = 0; step < 70; ++step) {
            if (pick(3) == 0) tabs[pick(tabs.size())]->click();
            const Json before = drawing(d);
            QString did;
            const size_t kind = pick(9);
            if (kind < 4) {
                if (auto *button = any(static_cast<QAbstractButton *>(nullptr))) did = button->objectName(), button->click();
            } else if (kind < 6) {
                if (auto *box = any(static_cast<QDoubleSpinBox *>(nullptr)))
                    did = box->objectName(), box->setValue(pick(4) ? box->value() + (static_cast<double>(pick(21)) - 10) * box->singleStep() : pick(2) ? box->minimum() : box->maximum());
            } else if (kind == 6) {
                if (auto *box = any(static_cast<QComboBox *>(nullptr)); box && box->count()) {
                    did = box->objectName();
                    box->setCurrentIndex(static_cast<int>(pick(static_cast<size_t>(box->count()))));
                    emit box->activated(box->currentIndex());
                }
            } else if (!d.objects().empty()) {
                did = "drag";
                const Box box = d.bounds(pick(d.objects().size()));
                const QPointF from = b.canvas()->to_screen(pick(2) ? box[0] : box[2], pick(2) ? box[1] : (box[1] + box[3]) / 2), to = from + QPointF(static_cast<double>(pick(160)) - 80, static_cast<double>(pick(160)) - 80);
                b.mouse(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
                b.mouse(QEvent::MouseMove, (from + to) / 2, Qt::NoButton, Qt::LeftButton);
                if (pick(4) == 0) b.editor().act([] {});  // something else is done with the button held
                b.mouse(QEvent::MouseMove, to, Qt::NoButton, Qt::LeftButton);
                b.mouse(QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton);
            }
            quiet();
            const auto holds = [&](bool sound, const char *what) {
                if (!sound) std::printf("order %u, step %d, %s: %s\n", seed, step, did.toUtf8().constData(), what);
                CHECK(sound);
            };
            const Json after = drawing(d);
            if (after != before) {
                holds(d.can_undo(), "is no step to undo");
                b.act("undo");
                holds(drawing(d) == before, "one undo is not what was before");
                quiet();
                b.act("redo");
                holds(drawing(d) == after, "redo is not what came of it");
                quiet();
            }
            if (pick(4) == 0) b.press("preview"), quiet();
            if (b.editor().preview_current()) holds(b.editor().request() == b.editor().previewed_request(), "the preview is of another job");
            if (step % 5) continue;
            Document again;
            again.load(d.save());
            holds(drawing(again) == drawing(d) && again.save() == d.save(), "a save opens as another project");
        }
        d.mark_saved();
    }
}

}  // namespace

void test_whole() {
    made_as_the_web_editor_makes_it();
    between_parts();
    by_keyboard();
    small_screen();
    sections_in_view();
    contrast();
    numbers_typed();
    drafts();
    damaged_stores();
    two_windows();
    changed_on_disk();
    any_file_name();
    in_any_order();
}
