#include <QClipboard>
#include <QImage>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QPlainTextEdit>
#include <QScreen>
#include <QScrollBar>
#include <QSlider>
#include <QTableWidget>
#include <QTextBlock>
#include <QTextBrowser>
#include <QToolButton>
#include <QTreeWidget>
#include <future>
#include <thread>

#include "../../desktop/workbench/ui/assistant.hpp"
#include "../../desktop/workbench/ui/views.hpp"
#include "bench.hpp"
#include "kerfkite/errors.hpp"

using namespace bench;

namespace {

void key(QWidget *widget, int code, const QString &text = QString(), Qt::KeyboardModifiers held = Qt::NoModifier) {
    for (const auto type : {QEvent::KeyPress, QEvent::KeyRelease}) {
        QKeyEvent event(type, code, held, text);
        QApplication::sendEvent(widget, &event);
    }
}

// Seen at the size an operator has it; for the pictures.
void picture(QWidget *widget, const char *name) {
    if (pictures.isEmpty()) return;
    QApplication::processEvents();
    widget->grab().save(pictures + "/" + name + ".png");
}

struct Typed {
    Bench &b;
    QLineEdit *line;
    QLabel *said;
    explicit Typed(Bench &bench) : b(bench), line(bench.find<QLineEdit>("cad-command")), said(bench.find<QLabel>("cad-command-result")) {}
    // Enters a line and waits for its answer: true when the answer holds `expected`.
    bool enter(const char *text, const char *expected) {
        said->setText("");
        line->setText(text);
        key(line, Qt::Key_Return, "\r");
        const bool found = b.until([&] { return !said->text().isEmpty() && !line->isReadOnly(); }) && said->text().contains(expected);
        if (!found) std::printf("  %s: %s\n", text, said->text().toUtf8().constData());
        return found;
    }
};

bool near(const Box &a, const Box &b, double slack = 1e-6) {
    for (size_t i = 0; i < 4; ++i)
        if (std::fabs(a[i] - b[i]) > slack) return false;
    return true;
}

void typed_drawing() {
    Bench b(false);
    Typed t(b);
    Document &d = b.document();
    CHECK(t.enter("rect 18 12 3 4", "Added rectangle.") && t.line->text().isEmpty());
    CHECK(t.enter("circle 3 24 9", "Added circle.") && t.enter("LINE 0 0 15 10", "Added line."));
    CHECK(d.objects().size() == 3 && d.objects().at(0).at("name") == Json("Rectangle") && near(d.bounds(0), {3, 4, 21, 16}) && b.canvas()->selected() == 2);
    d.undo();
    CHECK(d.objects().size() == 2);
    d.redo();
    // What was entered comes back; a refusal leaves the line to be put right.
    key(t.line, Qt::Key_Up);
    CHECK(t.line->text() == "LINE 0 0 15 10");
    key(t.line, Qt::Key_Up);
    CHECK(t.line->text() == "circle 3 24 9");
    key(t.line, Qt::Key_Down);
    key(t.line, Qt::Key_Down);
    CHECK(t.line->text().isEmpty());
    CHECK(t.enter("rect 5000 3", "exceeds the work area") && t.line->text() == "rect 5000 3" && d.objects().size() == 3);
    CHECK(t.said->property("error").toBool());
    CHECK(t.enter("fly 3", "Unknown command") && t.enter("circle x", "finite numeric") && t.enter("zoom 0", "must be positive"));
    CHECK(t.enter("text 8 30 40 Hello", "Added text.") && d.objects().size() == 4 && d.bounds(3)[0] >= 30 && d.bounds(3)[1] >= 38 && d.bounds(3)[3] < 48);
    d.undo();
    CHECK(t.enter("help", "Command reference opened.") && b.find<QLabel>("cad-reference")->isVisible());
    b.picture("workbench-commands");
    key(t.line, Qt::Key_Escape);
    CHECK(!b.find<QLabel>("cad-reference")->isVisible());
    // Tab completes a word, as far as there is one answer.
    t.line->setText("rectan");
    key(t.line, Qt::Key_Tab, "\t");
    CHECK(t.line->text() == "rectangle ");
    t.line->setText("macro Mou");
    key(t.line, Qt::Key_Tab, "\t");
    CHECK(t.line->text() == "macro Mounting plate");
    // A place picked on the drawing is typed.
    t.line->setText("rect 20 10");
    b.find<QToolButton>("cad-command-pick")->click();
    CHECK(b.canvas()->tool() != nullptr);
    b.mouse(QEvent::MouseMove, b.canvas()->to_screen(40.2, 60.3), Qt::NoButton, Qt::NoButton);
    b.picture("workbench-pick");
    b.mouse(QEvent::MouseButtonPress, b.canvas()->to_screen(40.2, 60.3), Qt::LeftButton, Qt::LeftButton);
    b.mouse(QEvent::MouseButtonRelease, b.canvas()->to_screen(40.2, 60.3), Qt::LeftButton, Qt::NoButton);
    CHECK(t.line->text() == "rect 20 10 40 60");
    b.find<QToolButton>("cad-command-pick")->click();
    CHECK(b.canvas()->tool() == nullptr);
    cad_links(b.editor()).text_paths = [](const std::string &words, double height) {
        const double w = static_cast<double>(words.size()) * height;
        return Json::parse("[[[0,0],[" + std::to_string(static_cast<int>(w)) + "," + std::to_string(static_cast<int>(height)) + "]]]");
    };
    CHECK(t.enter("text 8 10 20 Hi  you", "Added text.") && d.objects().at(3).at("name") == Json("Hi  you") && near(d.bounds(3), {10, 20, 66, 28}));
    CHECK(t.enter("text 8 \"3 4 (x)\"", "Added text.") && d.objects().at(4).at("name") == Json("3 4 (x)"));
    CHECK(t.enter("text 0 a", "positive height") && t.enter("text 8", "Use text height"));
}

void views() {
    Bench b(false);
    Typed t(b);
    Canvas &canvas = *b.canvas();
    CHECK(t.enter("fit drawing", "visible drawing geometry"));
    CHECK(t.enter("rect 40 20 30 30", "Added"));
    const Json before = b.document().objects();
    const double bed = canvas.scale();
    canvas.setFocus();
    key(&canvas, Qt::Key_F, "f");
    CHECK(canvas.scale() > bed * 2);
    const QPointF middle = canvas.to_world(QPointF(canvas.width() / 2.0, canvas.height() / 2.0));
    CHECK(std::fabs(middle.x() - 50) < 0.01 && std::fabs(middle.y() - 40) < 0.01);
    const double fitted = canvas.scale();
    CHECK(t.enter("zoom 1.5", "View · zoom 1.5") && std::fabs(canvas.scale() - fitted * 1.5) < 1e-6);
    const QPointF at = canvas.to_screen(50, 40);
    CHECK(t.enter("pan 32 -12", "View") && std::fabs(canvas.to_screen(50, 40).x() - at.x() - 32) < 0.01 && std::fabs(canvas.to_screen(50, 40).y() - at.y() + 12) < 0.01);
    key(&canvas, Qt::Key_Left);
    CHECK(std::fabs(canvas.to_screen(50, 40).x() - at.x()) < 0.01);
    key(&canvas, Qt::Key_Minus, "-");
    CHECK(std::fabs(canvas.scale() - fitted * 1.2) < 1e-6);
    CHECK(t.enter("view fit bed", "View · fit bed") && std::fabs(canvas.scale() - bed) < 1e-9);
    CHECK(b.document().objects() == before);
    // The solid's views go to the part that has the solid.
    CHECK(t.enter("view front", "View · front") && b.find<QToolButton>("tab_3d_cad")->isChecked());
    CHECK(t.enter("fit drawing", "View"));
    std::vector<std::string> asked;
    cad_links(b.editor()).camera = [&](const std::string &name, const std::vector<double> &arguments) { asked.push_back(name + QString::number(arguments.empty() ? 0 : arguments[0]).toStdString()); };
    CHECK(t.enter("view front", "View · front") && t.enter("orbit 15 10", "View") && t.enter("fit", "View · fit"));
    CHECK((asked == std::vector<std::string>{"front0", "orbit15", "fit0"}) && b.find<QToolButton>("tab_3d_cad")->isChecked());
    CHECK(t.enter("fit drawing", "View") && b.find<QToolButton>("tab_design")->isChecked());
    key(&canvas, Qt::Key_7, "7", Qt::KeypadModifier);
    b.act("view_right");
    CHECK(asked.size() == 5 && asked[3] == "top0" && asked[4] == "right0");
    b.act("view_fit_drawing");
}

void scripts() {
    Bench b(false);
    Typed t(b);
    Document &d = b.document();
    const std::string tag = "difference(){ square([20,12],center=true); circle(d=4,$fn=24); }";
    b.press("cad-script-open");
    auto *window = b.find<QDialog>("cad-script-dialog");
    auto *source = b.find<QPlainTextEdit>("cad-script-source");
    auto *feedback = b.find<QLabel>("cad-script-feedback"), *metrics = b.find<QLabel>("cad-script-metrics");
    CHECK(window->isVisible() && !window->isModal() && source->toPlainText().contains("module bolt_hole"));
    source->setPlainText(QString::fromStdString(tag));
    b.press("cad-script-preview");
    CHECK(b.until([&] { return metrics->text().startsWith("2D · 20 × 12 mm · 227.58 mm²"); }));
    CHECK(d.objects().empty());
    // The hole is open in the picture, the material beside it is filled.
    QWidget *stage = b.find<QWidget>("cad-script-canvas");
    const QImage seen = stage->grab().toImage();
    CHECK(seen.pixelColor(seen.width() / 2, seen.height() / 2) == QColor("#233b47") && seen.pixelColor(seen.width() * 64 / 100, seen.height() / 2) == QColor("#85cbc6"));
    picture(window, "workbench-script-2d");
    b.press("cad-script-apply");
    CHECK(b.until([&] { return !window->isVisible(); }));
    CHECK(t.said->text().contains("Applied drawing · 20 × 12 mm · placed on bed at offset 10, 6 mm"));
    CHECK(d.objects().size() == 1 && d.objects().at(0).at("paths").size() == 2 && near(d.bounds(0), {0, 0, 20, 12}) && d.objects().at(0).at("scad").at("source") == Json(tag));
    // Moved, then built again from other words: it stays where it was put.
    d.place(0, {40, 24, 60, 36});
    b.editor().select({0});
    CHECK(t.enter("edit", "opened") && b.find<QLabel>("cad-script-target")->text() == "Editing drawing · Scripted drawing" && source->toPlainText().toStdString() == tag);
    source->setPlainText(QString::fromStdString(tag).replace("[20,12]", "[30,12]"));
    b.press("cad-script-apply");
    CHECK(b.until([&] { return !window->isVisible(); }) && d.objects().size() == 1 && near(d.bounds(0), {35, 24, 65, 36}, 2e-4));
    d.undo();
    CHECK(near(d.bounds(0), {40, 24, 60, 36}));
    d.redo();
    // The drawing changed under the open script, or lost its shape: both are refused.
    CHECK(t.enter("edit", "opened"));
    d.place(0, {36, 24, 66, 36});
    b.press("cad-script-apply");
    CHECK(b.until([&] { return feedback->text().contains("The drawing object changed"); }) && window->isVisible());
    window->close();
    d.edit([](Document::Parts &parts) { parts.objects.at(0)["paths"].at(0).at(1) = Json::array({Json(70), Json(20)}); });
    CHECK(t.enter("edit", "opened"));
    b.press("cad-script-apply");
    CHECK(b.until([&] { return feedback->text().contains("Individual nodes have changed"); }));
    window->close();

    // A solid joins the part; a mistake in it leaves the part as it was.
    CHECK(t.enter("cube([40,30,8]);", "Applied script1 · 40 × 30 × 8 mm") && b.find<QToolButton>("tab_3d_cad")->isChecked());
    CHECK(string_of(d.extra("solidCAD").at("features").at(0), "source") == "cube([40,30,8]);");
    const Json part = d.extra("solidCAD");
    CHECK(t.enter("cube([40,0,8]);", "ositive") && t.enter("cube([40,30,8]", "") && d.extra("solidCAD") == part);
    // The new feature is the chosen one.
    CHECK(t.enter("edit", "opened") && b.find<QLabel>("cad-script-target")->text() == "Editing feature · script1");
    source->setPlainText("module bore(x,y){ translate([x,y,-1]) cylinder(h=10,d=6,$fn=48); }\ndifference(){ cube([40,30,8]); bore(20,15); }");
    b.press("cad-script-preview");
    CHECK(b.until([&] { return metrics->text().startsWith("3D · 40 × 30 × 8 mm · 9,"); }));
    picture(window, "workbench-script-3d");
    b.press("cad-script-apply");
    CHECK(b.until([&] { return !window->isVisible(); }) && d.extra("solidCAD").at("features").size() == 1);
    CHECK(string_of(d.extra("solidCAD").at("features").at(0), "source").find("bore") != std::string::npos);
    CHECK(t.enter("edit", "opened"));
    source->setPlainText("square(4);");
    b.press("cad-script-apply");
    CHECK(b.until([&] { return feedback->text().contains("now produces a drawing"); }));
    window->close();

    // A file, there and back.
    QTemporaryDir folder;
    const QString file = folder.filePath("label.scad");
    write_file(file, "translate([4,6]) square([9,7]);");
    b.find<QToolButton>("tab_design")->click();
    CHECK(b.editor().open_file(file) && source->toPlainText() == "translate([4,6]) square([9,7]);");
    b.press("cad-script-apply");
    CHECK(b.until([&] { return !window->isVisible(); }));
    CHECK(d.objects().size() == 2 && d.objects().at(1).at("name") == Json("label") && near(d.bounds(1), {4, 6, 13, 13}));
    // Another project closes it.
    b.press("cad-script-open");
    d.mark_saved();
    b.act("new");
    CHECK(!window->isVisible() && d.objects().empty());
    // The program opens what was saved.
    CHECK(t.enter("circle(d=9);", "Applied drawing · 9 × 9 mm"));
}

void macros() {
    Bench b(false);
    Typed t(b);
    Document &d = b.document();
    b.press("cad-macros-open");
    auto *window = b.find<QDialog>("cad-macro-dialog");
    auto *list = b.find<QListWidget>("cad-macro-list");
    auto *name = b.find<QLineEdit>("cad-macro-name");
    auto *source = b.find<QPlainTextEdit>("cad-macro-source");
    auto *table = b.find<QTableWidget>("cad-macro-params");
    auto *status = b.find<QLabel>("cad-macro-status"), *dirty = b.find<QLabel>("cad-macro-dirty");
    CHECK(window->isVisible() && !window->isModal() && list->count() == 7 && name->text() == "Drawing frame" && dirty->text().isEmpty());
    picture(window, "workbench-macros");
    b.press("cad-macro-new");
    CHECK(name->text().isEmpty() && b.find<QLabel>("cad-macro-param-empty")->isVisible() && !b.button("cad-macro-delete")->isEnabled());
    b.press("cad-macro-save");
    CHECK(status->text().contains("1–64 characters"));
    name->setText("Border");
    source->setPlainText("# Registration border\nrect {width} 6 1 2\nline 1 5 $width 5\nfit drawing");
    b.press("cad-macro-param-add");
    table->item(0, 0)->setText("width");
    CHECK(dirty->text() == "Unsaved changes");
    b.press("cad-macro-save");
    CHECK(status->text() == "Enter a numeric default for width.");
    table->item(0, 1)->setText("18");
    b.press("cad-macro-save");
    CHECK(status->text() == "Saved “Border” on this computer." && list->count() == 8 && list->currentItem()->text() == "Border" && dirty->text().isEmpty());
    // Tried at another size, and run from the command line.
    table->item(0, 2)->setText("24");
    b.press("cad-macro-run");
    CHECK(b.until([&] { return status->text() == "Border · 2 drawing objects · 3 commands"; }));
    CHECK(d.objects().size() == 2 && near(d.bounds(0), {1, 2, 25, 8}) && near(d.bounds(1), {1, 5, 24, 5}));
    d.undo();
    CHECK(d.objects().empty());
    CHECK(t.enter("macro border width=32", "Border · 2 drawing objects") && near(d.bounds(0), {1, 2, 33, 8}));
    CHECK(t.enter("macro Border", "2 drawing objects") && near(d.bounds(2), {1, 2, 19, 8}));
    CHECK(t.enter("macro Border size=3", "Unknown parameter “size” for Border.") && t.enter("macro Nothing", "No saved macro named “Nothing”.") && t.enter("macro Border width=abc", "finite numeric"));
    // A line that cannot be done leaves the drawing and the view as they were.
    const Json objects = d.objects();
    const double scale = b.canvas()->scale();
    source->setPlainText("rect 5 6\npan 35 0\ncircle -1");
    b.press("cad-macro-run");
    CHECK(status->text().startsWith("Line 3: ") && d.objects() == objects && b.canvas()->scale() == scale);
    source->setPlainText("rect 5 6\nzoom 2\nview sideways");
    b.press("cad-macro-run");
    CHECK(status->text().startsWith("Line 3: ") && d.objects() == objects && std::fabs(b.canvas()->scale() - scale) < 1e-9);
    b.press("cad-macro-duplicate");
    CHECK(name->text() == "Border (2)");
    b.press("cad-macro-save");
    CHECK(list->count() == 9);

    // Solids by their parameters: one feature for each run, with its values kept.
    for (const auto &[line, size] : {std::pair{"macro Mounting plate width=80", "Applied Mounting plate1 · 80 × 40 × 5 mm"}, {"macro Drilled spacer", "Applied Drilled spacer1 · 18 × 18 × 8 mm"},
                                     {"macro Flanged bushing", "Applied Flanged bushing1 · 22 × 22 × 16 mm"}})
        CHECK(t.enter(line, size));
    CHECK(d.extra("solidCAD").at("features").size() == 3 && d.extra("solidCAD").at("features").at(0).at("scriptParameters").at("width") == Json(80));
    b.find<QToolButton>("tab_design")->click();
    d.clear();
    CHECK(t.enter("macro Rounded tag", "Applied drawing · 60 × 24 mm") && t.enter("macro Slotted panel", "Applied drawing · 80 × 40 mm") && t.enter("macro Fastener layout", "4 drawing objects"));
    CHECK(d.objects().at(1).at("paths").size() == 5 && d.objects().at(1).at("scad").at("overrides").at("slots") == Json(4));

    // The library, written out, cleared of one and read back.
    QTemporaryDir folder;
    const QString file = folder.filePath("kerfkite-cad-macros.json");
    b.press("cad-macros-open");
    cad_links(b.editor());
    list->setCurrentRow(list->row(list->findItems("Border", Qt::MatchExactly).first()));
    CHECK(name->text() == "Border");
    write_file(file, "");
    const Json all = saved_macros(b.editor());
    Json library = Json::object();
    library["format"] = "kerfkite-cad-macros";
    library["version"] = 1;
    library["macros"] = all;
    write_file(file, library.dump());
    b.press("cad-macro-delete");  // asked, and answered yes
    CHECK(status->text() == "Deleted “Border”." && list->count() == 8);
    Bench other(false);
    CHECK(saved_macros(other.editor()).size() == 7);
    // A draft of the same name is not written over.
    list->setCurrentRow(0);
    source->setPlainText("circle 5");
    bool refused = false;
    try {
        Json macro = saved_macros(b.editor()).at(0);
        macro["name"] = name->text().toStdString();
        save_macro(b.editor(), macro, true);
    } catch (const kerfkite::ValueError &e) {
        refused = std::string(e.what()).find("unsaved edits") != std::string::npos;
    }
    CHECK(refused);
    window->close();
    CHECK(!window->isVisible());
}

void finder() {
    Bench b(false);
    b.act("find_tool");
    auto *window = b.find<QDialog>("toolFinder");
    auto *query = b.find<QLineEdit>("toolFinderQuery");
    auto *results = b.find<QListWidget>("toolFinderResults");
    CHECK(window->isVisible() && results->count() == 32 && results->item(0)->text().startsWith("Design") && results->item(0)->text().contains("Workspace tab"));
    query->setText("this-tool-doesnt-exist-74583");
    CHECK(results->count() == 0 && b.find<QLabel>("toolFinderEmpty")->isVisible());
    // A field on another tab: its tab comes forward and it has the keyboard. Nothing is pressed.
    b.find<QToolButton>("tab_quote")->click();
    query->setText("feed · mm");
    CHECK(results->count() > 0 && results->item(0)->text().startsWith("Feed · mm/min"));
    picture(window, "workbench-finder");
    key(query, Qt::Key_Down);
    CHECK(results->currentRow() == (results->count() > 1 ? 1 : 0));
    key(query, Qt::Key_Up);
    key(query, Qt::Key_Return, "\r");
    CHECK(!window->isVisible() && b.find<QToolButton>("tab_cam")->isChecked() && b.window.focusWidget() == b.find<QDoubleSpinBox>("feed"));
    b.find<QToolButton>("toolFinderOpen")->click();
    query->setText("box");
    CHECK(results->item(0)->text().startsWith("Rectangle"));
    key(query, Qt::Key_Return, "\r");
    CHECK(b.window.focusWidget() == b.button("rectangle") && b.document().objects().empty());
    // A menu entry is shown in its menu, not run.
    b.act("find_tool");
    query->setText("appearance dark");
    key(query, Qt::Key_Return, "\r");
    QMenu *open = qobject_cast<QMenu *>(QApplication::activePopupWidget());
    CHECK(open && open->activeAction() && open->activeAction()->text().contains("Dark") && !open->activeAction()->isChecked());
    if (open) open->close();
}

void guides() {
    Bench b(false);
    b.act("help_centre");
    auto *window = b.find<QDialog>("help_window");
    auto *page = b.find<QTextBrowser>("guide_page");
    auto *index = b.find<QTreeWidget>("guide_index");
    auto *search = b.find<QLineEdit>("guide_search");
    auto *results = b.find<QListWidget>("guide_results");
    CHECK(window->isVisible() && index->topLevelItem(0)->childCount() > 30 && index->topLevelItem(1)->childCount() > 10);
    CHECK(page->toPlainText().size() > 10000);
    picture(window, "workbench-help");
    open_guide(b.editor(), "CAD-MACROS");
    CHECK(window->windowTitle().startsWith("CAD macros") && page->toPlainText().contains("Starter recipes"));
    picture(window, "workbench-help-macros");
    search->setText("mounting plate four holes");
    CHECK(results->isVisible() && results->count() > 0 && results->item(0)->text().contains("mounting plate", Qt::CaseInsensitive));
    picture(window, "workbench-help-search");
    key(search, Qt::Key_Return, "\r");
    CHECK(window->windowTitle().startsWith("Draw and model by typing") && page->verticalScrollBar()->value() > 0);
    search->setText("");
    b.press("guide_back");
    CHECK(window->windowTitle().startsWith("CAD macros"));
    emit page->anchorClicked(QUrl("CAD-SCRIPTING.md#save-and-exchange"));
    CHECK(window->windowTitle().startsWith("Draw and model") && page->textCursor().block().text() == "Save and exchange");
    emit page->anchorClicked(QUrl("../studio/static/machining-lessons.html#loft-practice"));
    CHECK(b.find<QDialog>("machining_lessons")->isVisible());
    // Every guide shows, with its pictures.
    int pictures_seen = 0, missing = 0;
    const auto look = [&](const QTextDocument &document) {
        for (QTextBlock block = document.begin(); block.isValid(); block = block.next())
            for (auto part = block.begin(); !part.atEnd(); ++part)
                if (part.fragment().charFormat().isImageFormat()) {
                    ++pictures_seen;
                    if (page->document()->resource(QTextDocument::ImageResource, QUrl(part.fragment().charFormat().toImageFormat().name())).value<QImage>().isNull()) ++missing;
                }
    };
    for (int group = 0; group < 2; ++group)
        for (int i = 0; i < index->topLevelItem(group)->childCount(); ++i) {
            emit index->itemClicked(index->topLevelItem(group)->child(i), 0);
            CHECK(!page->toPlainText().isEmpty());
            look(*page->document());
        }
    CHECK(pictures_seen >= 17 && missing == 0);
    b.act("keyboard_shortcuts");
    auto *shortcuts = b.find<QTableWidget>("shortcut_list");
    CHECK(shortcuts->rowCount() > 25 && shortcuts->item(0, 1)->text() == "Esc" && shortcuts->item(0, 2)->text().contains("STOP"));
    picture(b.find<QDialog>("shortcuts"), "workbench-shortcuts");
    b.act("assistant");
    CHECK(b.find<QPlainTextEdit>("assistant_command")->toPlainText().contains("--assistant") && !Json::parse(b.find<QPlainTextEdit>("assistant_settings")->toPlainText().toStdString(), nullptr, false).is_discarded());
    picture(b.find<QDialog>("assistant_window"), "workbench-assistant");
}

void lessons() {
    Bench b(false);
    b.act("lessons");
    auto *window = b.find<QDialog>("machining_lessons");
    auto *feedback = b.find<QLabel>("feedback");
    for (const auto &[head, setting] : {std::pair{"router", 1.0}, {"laser", 5.0}, {"knife", 0.5}}) {
        auto *choice = b.find<QComboBox>("lesson");
        choice->setCurrentIndex(choice->findData(head));
        CHECK(!b.find<QSlider>("lesson_step")->isEnabled() && feedback->text().isEmpty());
        b.press("lesson_generate");
        CHECK(b.until([&] { return feedback->text().startsWith("Preview ready"); }));
        b.find<QDoubleSpinBox>("setting")->setValue(setting);
        CHECK(feedback->text().isEmpty());
        b.press("lesson_generate");
        CHECK(b.until([&] { return feedback->text().startsWith("Lesson complete"); }));
        CHECK(b.find<QSlider>("lesson_step")->isEnabled() && b.find<QPlainTextEdit>("lesson_code")->toPlainText().startsWith("G21"));
        CHECK(b.find<QLabel>("lesson_metrics")->text().contains(std::string(head) == "laser" ? "cut segments · Z 0.00 mm" : "cut segments · Z -"));
        b.find<QSlider>("lesson_step")->setValue(0);
        CHECK(b.find<QLabel>("lesson_metrics")->text().startsWith("0 of "));
        b.find<QSlider>("lesson_step")->setValue(100);
    }
    picture(window, "workbench-lesson-1");
    open_lessons(b.editor(), "trim-practice");
    b.find<QComboBox>("trim-horizontal")->setCurrentIndex(1);
    b.find<QComboBox>("trim-vertical")->setCurrentIndex(1);
    CHECK(b.find<QLabel>("trim-feedback")->text().startsWith("Inside corner complete."));
    picture(window, "workbench-lesson-2");
    open_lessons(b.editor(), "loft-practice");
    auto *size = b.find<QLabel>("loft-size"), *answer = b.find<QLabel>("loft-feedback");
    CHECK(size->text().contains("29 × 21 mm · centre X 2 mm"));
    b.find<QDoubleSpinBox>("loft-diameter")->setValue(22);
    CHECK(answer->text().startsWith("Target reached"));
    b.find<QDoubleSpinBox>("loft-offset")->setValue(-8);
    b.find<QSlider>("loft-level")->setValue(40);
    CHECK(size->text().contains("22 × 22 mm · centre X -8 mm") && b.find<QLabel>("loft-level-value")->text().contains("20 mm"));
    b.find<QDoubleSpinBox>("loft-diameter")->setValue(4);
    CHECK(answer->text().contains("8 to 36 mm"));
    b.find<QDoubleSpinBox>("loft-diameter")->setValue(20);
    b.find<QSlider>("loft-level")->setValue(14);
    picture(window, "workbench-lesson-3");
    CHECK(b.document().objects().empty() && !b.window.isWindowModified());
}

double brightness(const QColor &color) {
    const auto part = [](double v) { return v <= 0.03928 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
    return 0.2126 * part(color.redF()) + 0.7152 * part(color.greenF()) + 0.0722 * part(color.blueF());
}
double contrast(const QColor &a, const QColor &b) {
    const double x = brightness(a), y = brightness(b);
    return (std::max(x, y) + 0.05) / (std::min(x, y) + 0.05);
}
// The two strongest tones of what is drawn: the ground, and the letters on it. They are drawn large meanwhile: a small
// letter's strokes are thinner than a pixel, and how much of their colour is left depends on the computer's fonts.
double seen_contrast(QWidget *widget) {
    const QFont usual = widget->font();
    QFont large = usual;
    large.setPixelSize(28);
    widget->setFont(large);
    const QImage image = widget->grab().toImage();
    widget->setFont(usual);
    const QColor ground = image.pixelColor(widget->width() / 2, 4);
    double best = 1;
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x) best = std::max(best, contrast(ground, image.pixelColor(x, y)));
    return best;
}

void window_itself() {
    QTemporaryDir folder;
    const QString project = folder.filePath("tag & plate.cncstudio.json");
    QTemporaryDir store;
    {
        Workstation workstation(false);
        MainWindow window(workstation, store.path());
        window.resize(1180, 820);
        window.restore_layout();
        window.show();
        QApplication::processEvents();
        CHECK(!window.windowIcon().isNull() && window.windowTitle().endsWith("KerfKite"));
        window.findChild<QToolButton *>("tab_layers")->click();
        window.findChild<QToolButton *>("tab_control")->click();
        window.document().add_rectangle(5, 5, 20, 20);
        CHECK(window.save_to(project));
        window.findChild<QAction *>("appearance_dark")->trigger();
        QApplication::processEvents();
        CHECK(QApplication::palette().color(QPalette::Window).lightness() < 80);
        CHECK(contrast(QApplication::palette().color(QPalette::WindowText), QApplication::palette().color(QPalette::Window)) > 7);
        window.close();
    }
    {
        Workstation workstation(false);
        MainWindow window(workstation, store.path());
        window.resize(1280, 900);
        window.restore_layout();
        window.show();
        // As it was left, or as much of it as the screen has room for.
        const QSize size = window.size(), room = window.screen()->availableSize();
        const auto kept = [](int now, int left, int most) { return now == left || (most < left && now < left); };
        check(kept(size.width(), 1180, room.width()) && kept(size.height(), 820, room.height()),
              qPrintable(QString("size kept: %1 x %2 on %3 x %4").arg(size.width()).arg(size.height()).arg(room.width()).arg(room.height())), __LINE__);
        CHECK(window.findChild<QToolButton *>("tab_layers")->isChecked() && window.findChild<QToolButton *>("tab_control")->isChecked());
        CHECK(window.findChild<QAction *>("appearance_dark")->isChecked());
        auto *recent = window.findChild<QMenu *>("recent");
        emit recent->aboutToShow();
        CHECK(recent->actions().first()->text().startsWith("tag && plate.cncstudio.json"));
        recent->actions().first()->trigger();
        CHECK(window.document().objects().size() == 1);
        QFile::remove(project);
        emit recent->aboutToShow();
        CHECK(!recent->actions().first()->isEnabled());
        recent->actions().last()->trigger();
        emit recent->aboutToShow();
        CHECK(recent->actions().first()->text() == "No projects yet");
    }
    // What has a meaning is read in the dark too: the machine's notice, STOP, hints and refusals.
    emulated::Clock clock;
    emulated::GrblSetup setup;
    setup.homing = true;
    emulated::Grbl firmware(clock, setup);
    MachineOptions options;
    options.open = [&](const std::string &) { return std::make_unique<emulated::EmulatedLink>(firmware, 0.01); };
    options.ports = [] { return std::vector<PortInfo>{{"FAKE", "emulated firmware"}}; };
    options.clock = [&] { return clock.now.load(); };
    options.wait = [&] {
        firmware.pause(0.0002);
        QThread::usleep(20);
        return false;
    };
    Bench b(true, options);
    CHECK(b.until([&] { return b.find<QComboBox>("port")->count() == 2; }));
    b.find<QComboBox>("port")->setCurrentIndex(1);
    b.press("connect");
    CHECK(b.until([&] { return b.state() == "Alarm"; }));
    Typed t(b);
    b.press("rectangle");
    b.press("preview");
    CHECK(b.says("Preview ready") && t.enter("rect 9000 1", "exceeds"));
    for (const char *look : {"appearance_dark", "appearance_light", "appearance_system"}) {
        b.act(look);
        for (const char *name : {"notice", "stop", "state", "cad-command-result"}) {
            const double ratio = seen_contrast(b.find<QWidget>(name));
            if (ratio < 4.5) std::printf("  %s %s %.2f\n", look, name, ratio);
            CHECK(ratio >= 4.5);
        }
        b.picture((std::string("workbench-") + look).c_str());
    }
    b.workstation.close();
}

// Escape stops a running job wherever the keyboard is, and closes nothing meanwhile. STOP stays within reach.
void stops() {
    Bench b(false);
    b.press("connect");
    CHECK(b.until([&] { return b.state().contains("Idle"); }));
    b.press("rectangle");
    b.find<QDoubleSpinBox>("feed")->setValue(60);
    const auto run = [&] {
        b.press("preview");
        CHECK(b.says("Preview ready"));
        b.find<QCheckBox>("confirmed")->setChecked(true);
        CHECK(b.until([&] { return b.button("run")->isEnabled(); }));
        b.press("run");
        CHECK(b.until([&] { return bool_of(b.editor().status(), "active"); }));
    };
    b.act("cad_macros");
    b.act("find_tool");
    b.act("help_centre");
    run();
    CHECK(QApplication::activeModalWidget() == nullptr && b.button("stop")->isEnabled());
    auto *query = b.find<QLineEdit>("toolFinderQuery");
    key(query, Qt::Key_Escape);
    CHECK(b.find<QDialog>("toolFinder")->isVisible());
    CHECK(b.until([&] { return !bool_of(b.editor().status(), "active"); }));
    CHECK(b.said() == "Stop sent.");
    key(query, Qt::Key_Escape);
    CHECK(!b.find<QDialog>("toolFinder")->isVisible());
    CHECK(b.until([&] { return b.state().contains("Idle"); }));
    b.editor().say("");
    run();
    auto *line = b.find<QLineEdit>("cad-command");
    line->setText("rect 1 1");
    key(line, Qt::Key_Escape);
    CHECK(b.said() == "Stop sent." && line->text() == "rect 1 1");
    CHECK(b.until([&] { return !bool_of(b.editor().status(), "active"); }));
}

// The assistant's tools, called as its messages call them: on a thread of their own, while the window lives.
void assistant() {
    QTemporaryDir folder;
    const kerfkite::server::Artifacts artifacts(folder.path().toStdString());
    Bench b(false);
    b.workstation.keep_to_itself();
    Assistant helper(b.window, b.workstation, artifacts);
    kerfkite::server::mcp::Server server("KerfKite Studio", "1", "");
    const auto design = kerfkite::server::add_design_tools(server, artifacts, "");
    add_assistant_tools(server, helper, design);
    kerfkite::server::add_artifact_tools(server, artifacts);
    kerfkite::server::mcp::NoExchange nobody;
    const auto call = [&](const char *name, const std::string &arguments) {
        Json message = Json::parse(R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{}})");
        message["params"]["name"] = name;
        message["params"]["arguments"] = Json::parse(arguments);
        auto answer = std::async(std::launch::async, [&, message] { return server.answer(message, nobody, false); });
        CHECK(b.until([&] { return answer.wait_for(std::chrono::seconds(0)) == std::future_status::ready; }, 60000));
        const Json out = Json::parse(answer.get());
        if (!out.contains("result")) return out;
        const Json &result = out.at("result");
        if (result.contains("isError") && result.at("isError") == Json(true)) {
            Json refused = Json::object();
            refused["error"] = result.at("content").at(0).at("text");
            return refused;
        }
        return result.contains("structuredContent") ? result.at("structuredContent") : result;
    };
    const auto bytes = [&](const Json &artifact) { return read_file(QString::fromStdString(artifacts.file(string_of(artifact, "artifact"))), 8000000); };
    Json state = call("workshop_state", "{}");
    CHECK(state.at("objects") == Json(0) && state.at("workshop") == Json("2d") && state.at("tabs").at(0) == Json("tab_design"));
    state = call("workshop_command", R"({"line":"rect 20 12"})");
    CHECK(state.at("message") == Json("Added rectangle.") && state.at("state").at("objects") == Json(1) && state.at("state").at("selection") == Json("Rectangle"));
    CHECK(string_of(call("workshop_command", R"({"line":"rect 9000 12"})"), "error").find("exceeds the work area") != std::string::npos);
    CHECK(string_of(call("workshop_command", R"({"line":"cube([4,5,6]);"})"), "message").find("Applied script1") == 0);
    // Controls are found by name; one that is folded away says what to open first.
    b.find<QToolButton>("tab_design")->click();
    Json found = call("workshop_controls", R"({"query":"feed · mm/min"})");
    CHECK(found.at("total") == Json(1) && found.at("controls").at(0).at("ref") == Json("feed") && found.at("controls").at(0).at("panel") == Json("tab_cam"));
    b.find<QToolButton>("tab_control")->click();
    CHECK(call("workshop_controls", R"({"query":"feed · mm/min"})").at("controls").at(0).at("openFirst").at(0) == Json("tab_cam"));
    CHECK(string_of(call("workshop_action", R"({"action":"fill","ref":"feed","value":"450"})"), "error").find("panel first") != std::string::npos);
    call("workshop_action", R"({"action":"click","ref":"tab_cam"})");
    CHECK(!call("workshop_action", R"({"action":"fill","ref":"feed","value":"450"})").contains("error") && b.document().number("feed") == 450);
    CHECK(call("workshop_action", R"({"action":"fill","ref":"feed","value":"abc"})").contains("error"));
    call("workshop_action", R"({"action":"select","ref":"mode","value":"Laser"})");
    CHECK(b.document().setting("mode") == Json("laser"));
    call("workshop_action", R"({"action":"select","ref":"mode","value":"router"})");
    // The mouse on the drawing: the rectangle dragged by 20 mm each way.
    std::string canvas;
    found = call("workshop_controls", R"({"query":"drawing","limit":100})");
    for (const Json &each : found.at("controls"))
        if (string_of(each, "type") == "canvas") canvas = string_of(each, "ref");
    const QPointF from = b.canvas()->to_screen(10, 0), to = b.canvas()->to_screen(30, 20);
    call("workshop_action", QString(R"({"action":"drag","ref":"%5","points":[%1,%2,%3,%4]})").arg(from.x()).arg(from.y()).arg(to.x()).arg(to.y()).arg(QString::fromStdString(canvas)).toStdString());
    CHECK(near(b.document().bounds(0), {20, 20, 40, 32}, 0.2));
    CHECK(string_of(call("workshop_action", QString(R"({"action":"point","ref":"%1","points":[5000,5]})").arg(QString::fromStdString(canvas)).toStdString()), "error").find("outside") != std::string::npos);
    // A question is answered with the way out unless the action confirms it.
    state = call("workshop_action", R"({"action":"click","ref":"new"})");
    CHECK(b.document().objects().size() == 1 && state.at("dialogs").size() == 1 && state.at("dialogs").at(0).at("accepted") == Json(false));
    // A drawing made here can be sent out, and one brought in.
    const Json project = call("workshop_export", R"({"kind":"project"})");
    CHECK(string_of(project, "name").find(".cncstudio.json") != std::string::npos && bytes(project).find("pi-cnc-studio/1") != std::string::npos);
    const Json program = call("workshop_export", R"({"kind":"gcode"})");
    CHECK(program.contains("artifact") && bytes(program).compare(0, 8, "G21\nG90\n") == 0);  // the solid beside the drawing is no part of the job
    const Json model = call("workshop_export", R"({"kind":"stl"})");
    CHECK(model.contains("artifact") && bytes(model).size() == 84 + 12 * 50);
    state = call("workshop_action", R"({"action":"click","ref":"new","confirm":"yes"})");
    CHECK(b.document().objects().empty() && state.at("dialogs").at(0).at("accepted") == Json(true));
    CHECK(string_of(call("workshop_export", R"({"kind":"stl"})"), "error").find("solid feature") != std::string::npos);
    Json open = Json::object();
    open["action"] = "upload";
    open["value"] = project.at("artifact");
    CHECK(call("workshop_action", open.dump()).at("objects") == Json(1));
    b.editor().act([&] { b.document().set_extra("solidCAD", Json()); });
    const Json lines = call("workshop_export", R"({"kind":"gcode"})");
    CHECK(lines.contains("artifact") && bytes(lines).compare(0, 8, "G21\nG90\n") == 0);
    // A save dialog gets a new file of the folder, an open dialog the artifact given to it.
    CHECK(string_of(call("workshop_action", R"({"action":"click","ref":"cad-macros-open"})"), "page") == "CAD macros");
    state = call("workshop_action", R"({"action":"click","ref":"cad-macro-export"})");
    CHECK(state.at("downloads").size() == 1 && bytes(state.at("downloads").at(0)).find("kerfkite-cad-macros") != std::string::npos);
    open["ref"] = "cad-macro-import";
    open["value"] = state.at("downloads").at(0).at("artifact");
    state = call("workshop_action", open.dump());
    CHECK(b.find<QLabel>("cad-macro-status")->text().contains("no new macros"));
    CHECK(call("workshop_action", R"({"action":"click","ref":"cad-macro-import"})").at("dialogs").at(0).at("type") == Json("file"));
    CHECK(!call("workshop_save_macro", R"({"name":"Test spacer","kind":"scad","source":"cube([width,5,3]);","parameters":{"width":10}})").contains("error"));
    state = call("workshop_macro", R"({"name":"Test spacer","parameters":{"width":22}})");
    CHECK(state.at("state").at("featureNames").at(0) == Json("Test spacer1"));
    CHECK(call("workshop_macros", "{}").at("result").size() == 8);
    const Json shot = call("workshop_snapshot", "{}");
    CHECK(shot.at("content").at(0).at("type") == Json("image"));
    CHECK(bytes(call("workshop_print", "{}")).compare(0, 5, "%PDF-") == 0);
    CHECK(string_of(call("workshop_text", R"({"length":12000})"), "text").size() > 150);
    CHECK(call("workshop_action", R"({"action":"page","value":"0"})").at("pages").size() == 2);
    // No phone can be paired from here.
    std::string paired;
    b.workstation.ask("POST", "/api/phone-monitor", Json::parse(R"({"action":"enable"})"), [&](const Json &answer) { paired = string_of(answer, "error"); });
    CHECK(b.until([&] { return !paired.empty(); }) && paired.find("operator workstation") != std::string::npos);
}

}  // namespace

void test_workbench() {
    typed_drawing();
    views();
    scripts();
    macros();
    finder();
    guides();
    lessons();
    window_itself();
    stops();
    assistant();
}
