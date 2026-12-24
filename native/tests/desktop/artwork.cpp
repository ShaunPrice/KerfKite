#include "bench.hpp"

#include <QFontDatabase>
#include <QImage>
#include <QLineEdit>
#include <QScrollArea>

#include "../../desktop/artwork/core/text.hpp"
#include "../../desktop/artwork/ui/image_panel.hpp"
#include "../../desktop/artwork/ui/library.hpp"
#include "../../desktop/artwork/ui/text_panel.hpp"

using namespace bench;
using namespace kerfkite::desktop::artwork;

namespace {

void set(Bench &b, const char *name, double value) {
    if (auto *box = b.find<QDoubleSpinBox>(name)) box->setValue(value);
}
void choose(Bench &b, const char *name, const QString &data) {
    auto *box = b.find<QComboBox>(name);
    const int index = box ? box->findData(data) : -1;
    CHECK(index >= 0);
    if (index >= 0) box->setCurrentIndex(index);
}
const Json &last(Bench &b) { return b.document().objects().at(b.document().objects().size() - 1); }
void look(Bench &b, const char *widget, const char *picture) {  // scrolled to it
    QApplication::processEvents();
    auto *shown = b.find<QWidget>(widget);
    for (QWidget *up = shown; up; up = up->parentWidget())
        if (auto *area = qobject_cast<QScrollArea *>(up)) area->ensureWidgetVisible(shown);
    CHECK(shown->height() >= shown->minimumSizeHint().height() && shown->width() >= shown->minimumSizeHint().width());  // not squeezed
    b.picture(picture);
}
QString words(Bench &b, const char *name) { return b.find<QLabel>(name)->text(); }
size_t points(const Json &object) {
    size_t count = 0;
    for (const Json &path : object.at("paths")) count += path.size();
    return count;
}

void lettering() {
    Bench b(false);
    b.shape_box(20, 20, 60, 30);
    Document &d = b.document();
    b.editor().show_section("Text and 3D contours");
    b.press("addText");
    CHECK(d.objects().size() == 1 && b.said() == "Text added.");
    CHECK(last(b).at("name") == Json("Text · Workshop") && last(b).at("textOptions").at("textSize") == Json("15") && last(b).at("textOptions").at("textFont") == Json("Lora"));
    CHECK(std::fabs(d.bounds(0)[0] - 20) < 1e-9 && std::fabs(d.bounds(0)[1] - 20) < 1e-9);
    CHECK(last(b).at("depths").at(0).at(0) == Json(-1));
    // The default control points keep every digit.
    CHECK(last(b).at("textOptions").at("textBezierC1X") == Json("33.333333333333336"));
    b.picture("artwork-text");
    // Changed, moved and named by the operator: its place and its name stay, its words change.
    d.edit([](Document::Parts &parts) {
        parts.objects.at(0)["operationSettings"] = Json::parse(R"({"feed":123})");
        parts.objects.at(0)["textOptions"]["textSpacing"] = "0.12345";
    });
    b.act("undo");
    CHECK(d.objects().size() == 1 && last(b).at("textOptions").at("textSpacing") == Json("0"));
    b.act("redo");
    b.editor().select({0});
    b.find<QLineEdit>("textValue")->setText("other");
    b.press("editText");
    CHECK(b.find<QLineEdit>("textValue")->text() == "Workshop" && b.said().startsWith("Text settings loaded. Use"));
    b.find<QLineEdit>("textValue")->setText("Knob 7");
    choose(b, "textFont", "Montserrat");
    set(b, "textSize", 10);
    b.press("replaceText");
    CHECK(b.said() == "Selected text updated." && d.objects().size() == 1 && last(b).at("name") == Json("Text · Knob 7"));
    CHECK(last(b).at("operationSettings").at("feed") == Json(123) && last(b).at("textOptions").at("textSpacing") == Json("0.12345") && last(b).at("textOptions").at("textSize") == Json("10"));
    CHECK(std::fabs(d.bounds(0)[0] - 20) < 1e-9);
    // Its toolpath follows the depth of every point.
    set(b, "textTilt", 20);
    b.press("replaceText");
    b.press("preview");
    CHECK(b.says("Preview ready"));
    // Refusals say why and change nothing.
    const Json before = d.objects();
    b.find<QLineEdit>("textValue")->setText("水");
    b.press("addText");
    CHECK(b.said() == "This font has no glyph for 水" && d.objects() == before);
    b.find<QLineEdit>("textValue")->setText("Workshop Workshop Workshop");
    set(b, "textTilt", 0);
    set(b, "textSize", 120);
    b.press("addText");
    CHECK(b.said().contains("outside the work area") && d.objects() == before);
    // The curve: a handle dragged with the mouse makes the controls the operator's own.
    set(b, "textSize", 15);
    b.find<QLineEdit>("textValue")->setText("Workshop");
    choose(b, "textLayout", "bezier");
    QApplication::processEvents();
    auto *view = b.find<BaselineView>("textBezierPreview");
    CHECK(view->isVisible() && words(b, "textBezierHint").startsWith("Baseline span") && !b.find<QDoubleSpinBox>("textBezierC1X")->isEnabled());
    const QPointF from = view->handle(1), to = from + QPointF(12, -14);
    const auto mouse = [&](QEvent::Type type, const QPointF &at, Qt::MouseButton one, Qt::MouseButtons held) {
        QMouseEvent event(type, at, view->mapToGlobal(at), one, held, Qt::NoModifier);
        QApplication::sendEvent(view, &event);
    };
    mouse(QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton);
    mouse(QEvent::MouseMove, to, Qt::NoButton, Qt::LeftButton);
    CHECK(QLineF(view->handle(1), to).length() < 1);
    mouse(QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton);
    CHECK(b.find<QComboBox>("textBezierMode")->currentData() == "custom" && b.find<QDoubleSpinBox>("textBezierC1X")->isEnabled() && !b.find<QDoubleSpinBox>("textCurve")->isEnabled());
    CHECK(b.find<QDoubleSpinBox>("textBezierC1Y")->value() > 11 && b.find<QDoubleSpinBox>("textBezierC2Y")->value() == 10);
    look(b, "textBezierHint", "artwork-curve");
    b.press("addText");
    CHECK(last(b).at("textOptions").at("textBezierMode") == Json("custom") && d.objects().size() == 2);
    // A project saved here is what the web editor saves, and gives the same lettering when it is loaded again.
    const Json made = last(b);
    d.load(d.save());
    b.editor().select({1});
    b.press("editText");
    b.press("replaceText");
    double off = 0;
    const Outlines was = outlines_of(made.at("paths")), now = outlines_of(last(b).at("paths"));
    CHECK(was.size() == now.size());
    for (size_t i = 0; i < std::min(was.size(), now.size()); ++i)
        for (size_t k = 0; k < std::min(was[i].size(), now[i].size()); ++k) off = std::max(off, std::hypot(was[i][k][0] - now[i][k][0], was[i][k][1] - now[i][k][1]));
    CHECK(off < 1e-9);
    // On the layer that is chosen, while there is such a layer.
    d.set_extra("designLayers", Json::parse(R"([{"id":"default","name":"Default","color":"#176a9a","visible":true,"output":true,"settings":{}},
        {"id":"plates","name":"Plates","color":"#c77829","visible":true,"output":true,"settings":{}}])"));
    d.set_active_layer("plates");
    b.press("addText");
    CHECK(last(b).at("designLayerId") == Json("plates"));
    d.set_active_layer("gone");
    b.press("addText");
    CHECK(last(b).at("designLayerId") == Json("default"));
    // Carved with a V-bit, as the panel proposes: no deeper than the operation says. As a line it is followed at its own depth.
    choose(b, "textFont", "Lora");
    set(b, "textSize", 40);
    choose(b, "textLayout", "straight");
    b.editor().act([&] { d.edit([](Document::Parts &parts) { parts.objects = Json::array(); }); });
    b.press("addText");
    b.editor().act([&] { d.set("depth", 2); });
    const auto lowest = [&] {
        b.press("preview");
        if (!b.until([&] { return b.editor().preview_current() || b.said().contains("line operation"); }) || !b.editor().preview_current()) return 0.0;
        double low = 0;
        for (const Json &s : b.editor().preview().at("segments")) low = std::min(low, s.at(4).get<double>());
        return low;
    };
    CHECK(lowest() == -1);
    b.editor().act([&] { d.set("operation", "vcarve"); });
    CHECK(lowest() == -2);
}

void fonts() {
    Bench b(false);
    b.shape_box(20, 20, 60, 30);
    auto *panel = b.find<TextPanel>("textPanel");
    QTemporaryDir folder;
    // A TrueType file is read by KerfKite's own reader: the same outlines as when it is bundled.
    const auto put = [&](const char *name, const std::string &bytes) {
        const QString file = folder.filePath(name);
        write_file(file, bytes);
        return file;
    };
    CHECK(b.editor().open_file(put("Mine.ttf", bundled("Lora.ttf"))));
    CHECK(b.find<QComboBox>("textFont")->currentText() == "Custom: Mine.ttf");
    b.press("addText");
    CHECK(last(b).at("textOptions").at("textFont") == Json("Custom: Mine.ttf"));
    const Json own = last(b).at("paths");
    choose(b, "textFont", "Lora");
    b.press("addText");
    CHECK(last(b).at("paths") == own);
    CHECK(b.editor().open_file(put("bad.ttf", "not a font")) && b.said().contains("TrueType or OpenType"));
    CHECK(b.editor().open_file(put("cut.ttf", bundled("Lora.ttf").substr(0, 60000))) && b.said() == "This font file cannot be read.");
    b.press("chooseLocalFont");
    auto *faces = b.find<QComboBox>("localFontList");
    CHECK(faces->isVisibleTo(panel) || faces->count() == 1);
    // One of each kind, where this computer has them: outlines of the system's, closed, near what the file's own say.
    int tried = 0;
    for (const auto &[family, style] : Fonts::installed()) {
        if (family != "DejaVu Sans" && family != "Inter") continue;
        if (style != "Book" && style != "Regular") continue;
        panel->add_installed_font(family, style);
        CHECK(b.find<QComboBox>("textFont")->currentText().startsWith("Installed: "));
        b.find<QLineEdit>("textValue")->setText("Ågo B8 " + QString::number(++tried));
        const size_t before = b.document().objects().size();
        b.press("addText");
        CHECK(b.document().objects().size() == before + 1);
        for (const Outline &path : outlines_of(last(b).at("paths"))) CHECK(path.size() > 3 && path.front() == path.back());
    }
    std::printf("installed fonts tried: %d\n", tried);
    b.picture("artwork-fonts");
    // A text whose font is not here says so, and is not remade with another.
    b.document().edit([](Document::Parts &parts) { parts.objects.at(0)["textOptions"]["textFont"] = "Custom: Lost.otf"; });
    b.editor().select({0});
    const Json before = b.document().objects();
    b.press("editText");
    CHECK(b.said().contains("Custom: Lost.otf, is not loaded here"));
    b.press("replaceText");
    CHECK(b.said() == "Choose or reload the original font to edit this text." && b.document().objects() == before);
}

void solids() {
    Bench b(false);
    b.shape_box(20, 20, 60, 30);
    auto *panel = b.find<TextPanel>("textPanel");
    QTemporaryDir folder;
    panel->export_xyz(folder.filePath("none.json"));
    CHECK(b.said() == "Add artwork first");
    panel->relief("raised");
    CHECK(b.said() == "Select an object");
    b.find<QLineEdit>("textValue")->setText("AB");
    b.press("addText");
    b.press("rectangle");
    panel->export_xyz(folder.filePath("a.json"));
    const Json xyz = Json::parse(read_file(folder.filePath("a.json")));
    CHECK(xyz.at("format") == Json("pi-cnc-paths3d/1") && xyz.at("paths").size() == b.document().objects().at(0).at("paths").size() + 1);
    CHECK(xyz.at("paths").at(0).at(0).at(2) == Json(-1) && xyz.at("paths").at(0).at(0).size() == 3);
    b.editor().select({0});
    set(b, "textDepth", 3);
    panel->export_solid(folder.filePath("a.stl"));
    CHECK(b.says("Exported solid extrusion"));
    CHECK(read_file(folder.filePath("a.stl"), 50000000).find("facet normal") != std::string::npos);
    set(b, "textDepth", 1);
    b.document().set("tool_diameter", 1);
    b.document().set("stepover", .5);
    b.press("raisedText");
    CHECK(b.says("Relief added."));
    CHECK(b.document().objects().size() == 2 && last(b).at("name") == Json("raised relief · Text · AB") && last(b).at("depths").size() == last(b).at("paths").size() && last(b).contains("surface"));
    CHECK(b.document().setting("mode") == Json("router") && b.document().setting("operation") == Json("line") && b.editor().selected() == 1);
    b.act("undo");
    CHECK(b.document().objects().at(0).contains("textOptions"));
    // An answer for a drawing that has changed is not put into it.
    b.editor().select({0});
    b.press("recessedText");
    b.press("rectangle");
    CHECK(b.says("changed meanwhile") && b.document().objects().size() == 3);
}

void labels() {
    Bench b(false);
    b.shape_box(20, 20, 60, 30);
    b.editor().show_section("Production labels");
    b.document().set("width", 500);
    b.document().set("height", 240);
    const QString single = QString::fromUtf8(kSingleLine);
    choose(b, "textFont", single);
    set(b, "textSize", 5);
    set(b, "label-count", 3);
    set(b, "label-start", 17);
    set(b, "label-columns", 3);
    CHECK(words(b, "label-summary").startsWith("PART-017 … PART-019 · Uses the selected text font"));
    b.press("label-add");
    const Json &objects = b.document().objects();
    CHECK(objects.size() == 3 && b.said() == "Inserted 3 labels.");
    for (size_t i = 0; i < 3; ++i) CHECK(objects.at(i).at("textOptions").at("textValue") == Json("PART-01" + std::to_string(7 + i)) && objects.at(i).at("depths").size() == objects.at(i).at("paths").size());
    CHECK(std::fabs(b.document().bounds(1)[0] - b.document().bounds(0)[2] - 3) < 1e-9 && b.document().bounds(1)[1] == b.document().bounds(0)[1]);
    b.press("editText");
    b.find<QLineEdit>("textValue")->setText("AA-019");
    b.press("replaceText");
    CHECK(objects.at(2).at("textOptions").at("textValue") == Json("AA-019"));
    b.act("undo");
    b.act("undo");
    CHECK(b.document().objects().empty());  // the whole batch at once
    move_frame(b.editor(), 20, 20);  // it stood at the text that was loaded
    choose(b, "label-kind", "qr");
    b.find<QLineEdit>("label-pattern")->setText("Gear-17");
    set(b, "label-count", 1);
    look(b, "label-add", "artwork-labels");
    CHECK(!b.find<Proof>("label-proof")->empty());
    b.press("label-add");
    CHECK(last(b).at("name") == Json("QR · Gear-17") && last(b).at("paths").size() > 100 && last(b).at("operationSettings").at("operation") == Json("line"));
    const Box box = b.document().bounds(b.document().objects().size() - 1);
    CHECK(box[0] >= 20 + 4 * .8 && box[2] <= 20 + 25 * .8);  // within the quiet zone
    set(b, "label-count", 2);
    CHECK(words(b, "label-summary").contains("Include {n}") && b.find<Proof>("label-proof")->empty());
    b.press("label-add");
    CHECK(b.document().objects().size() == 1 && b.said().contains("Include {n}"));
    choose(b, "label-kind", "barcode");
    set(b, "label-count", 1);
    CHECK(words(b, "label-summary").startsWith("Code 39 accepts"));
    b.find<QLineEdit>("label-pattern")->setText("PART-{n}");
    set(b, "label-spacing", .4);
    look(b, "label-add", "artwork-barcode");
    b.press("label-add");
    CHECK(last(b).at("name") == Json("Code 39 · PART-017"));
    b.document().set("mode", "laser");
    b.press("preview");
    CHECK(b.says("Preview ready"));
    set(b, "label-count", 100);
    b.press("label-add");
    CHECK(b.document().objects().size() == 2 && !b.said().startsWith("Inserted"));
}

void images() {
    Bench b(false);
    b.shape_box(20, 20, 60, 30);
    b.editor().show_section("Laser image engraving");
    CHECK(words(b, "rasterToneStatus") == "Choose an image or try the tonal wedge.");
    b.press("addRaster");
    CHECK(b.said() == "Choose an image or try the tonal wedge." && b.document().objects().empty());
    b.press("rasterSample");
    CHECK(words(b, "rasterToneStatus") == "Tonal wedge · 80 × 60 samples. Black is maximum power.");
    look(b, "addRaster", "artwork-raster");
    choose(b, "rasterStyle", "sliced");
    for (const auto &[name, value] : {std::pair{"rasterW", 16.0}, {"rasterH", 16.0}, {"rasterInterval", 1.0}, {"rasterSlices", 4.0}}) set(b, name, value);
    b.press("rasterDome");
    CHECK(words(b, "rasterToneStatus") == "Radial depth map · 16 × 16 samples. Black receives 4 exposures.");
    b.press("addRaster");
    CHECK(b.said().contains("4 exposure levels"));
    const Json sliced = last(b);
    CHECK(sliced.at("rasterRecipe").at("style") == Json("sliced") && sliced.at("rasterRecipe").at("slices") == Json(4) && sliced.at("operationSettings").at("passes") == Json(1) && sliced.at("paths").size() > 16);
    CHECK(b.document().setting("mode") == Json("laser") && b.document().setting("operation") == Json("line"));
    b.press("preview");
    CHECK(b.says("Preview ready"));
    int over_centre = 0;
    for (const Json &s : b.editor().preview().at("segments"))
        over_centre += s.at(5).get<double>() > 0 && std::max(s.at(0).get<double>(), s.at(2).get<double>()) > 18 && std::min(s.at(0).get<double>(), s.at(2).get<double>()) < 18 && std::fabs(s.at(1).get<double>() - 18.5) < 1e-6;
    CHECK(over_centre == 4);
    look(b, "rasterSlices", "artwork-sliced");
    // Recalled from the object; a mask of chosen artwork; what is clear stays dark for the beam.
    choose(b, "rasterStyle", "gray");
    set(b, "rasterW", 40);
    set(b, "rasterCropLeft", 10);
    b.press("rasterRestore");
    CHECK(b.find<QComboBox>("rasterStyle")->currentData() == "sliced" && b.find<QDoubleSpinBox>("rasterW")->value() == 16 && b.find<QDoubleSpinBox>("rasterCropLeft")->value() == 0);
    choose(b, "rasterStyle", "threshold");
    choose(b, "rasterMask", "selection");
    b.find<QCheckBox>("rasterInvert")->setChecked(true);
    b.press("addRaster");
    CHECK(b.said().contains("Close every contour"));
    b.document().add_object(Json::parse(R"({"name":"mask","paths":[[[12,12],[20,12],[20,20],[12,20],[12,12]],[[14,14],[18,14],[18,18],[14,18],[14,14]]]})"));
    b.editor().select({1});
    b.press("addRaster");
    CHECK(b.document().objects().size() == 3 && !last(b).at("rasterRecipe").contains("contours") && last(b).at("rasterRecipe").at("mask") == Json("selection"));
    for (size_t i = 0; i < last(b).at("paths").size(); ++i)
        for (size_t k = 0; k < last(b).at("paths").at(i).size(); ++k)
            if (last(b).at("powers").at(i).at(k).get<double>() > 0) {
                const double x = last(b).at("paths").at(i).at(k).at(0).get<double>(), y = last(b).at("paths").at(i).at(k).at(1).get<double>();
                CHECK(x >= 12 && x <= 21 && y > 12 && y < 20 && !(x > 15 && x < 18 && y > 14 && y < 18));
            }
    choose(b, "rasterMask", "none");
    set(b, "rasterX", 1);
    b.press("addRaster");
    CHECK(b.document().objects().size() == 3 && b.said().contains("overscan must fit"));

    // The material test.
    b.editor().show_section("Laser material test");
    b.press("materialGridAdd");
    CHECK(b.document().objects().size() == 12 && b.said().startsWith("9 material test cells") && last(b).at("name") == Json("Material test · 1200 mm/min · 30.0% (S300)"));
    look(b, "materialGridAdd", "artwork-material");
    set(b, "materialGridRows", 10);
    set(b, "materialGridCols", 10);
    b.press("materialGridAdd");
    CHECK(b.document().objects().size() == 12 && b.said().contains("100-operation"));
}

void tracing() {
    Bench b(false);
    b.shape_box(20, 20, 60, 30);
    b.editor().show_section("Image and camera line tracing");
    b.press("tracePreview");
    CHECK(words(b, "traceMessage") == "Choose an image or capture a frame first" && !b.button("traceAdd")->isEnabled());
    // A ring drawn into a file, opened as an operator drops it on the window.
    QImage ring(80, 60, QImage::Format_RGB32);
    ring.fill(Qt::white);
    for (int y = 10; y < 50; ++y)
        for (int x = 20; x < 60; ++x)
            if (x < 26 || x >= 54 || y < 16 || y >= 44) ring.setPixelColor(x, y, Qt::black);
    QTemporaryDir folder;
    const QString file = folder.filePath("ring.png");
    CHECK(ring.save(file) && b.editor().open_file(file));
    CHECK(words(b, "traceMessage").startsWith("Loaded 80 × 60 pixels") && words(b, "rasterToneStatus").startsWith("ring.png"));
    b.editor().show_section("Image and camera line tracing");
    b.press("tracePreview");
    CHECK(words(b, "traceMessage") == "2 closed contours · 10 vertices · 100 × 75 mm image area. Inspect before adding.");
    look(b, "traceMessage", "artwork-trace");
    set(b, "traceThreshold", 100);
    CHECK(!b.button("traceAdd")->isEnabled());  // it was traced with another threshold
    b.press("tracePreview");
    b.press("traceAdd");
    CHECK(last(b).at("name") == Json("Image contours · ring.png") && (b.document().bounds(0) == Box{45, 32.5, 95, 82.5}));
    choose(b, "traceMode", "centerline");
    b.press("tracePreview");
    CHECK(words(b, "traceMessage").contains("centreline strokes"));
    b.press("traceAdd");
    CHECK(last(b).at("name") == Json("Image centrelines · ring.png") && points(last(b)) < 30);
    set(b, "traceWidth", 1900);
    b.press("tracePreview");
    b.press("traceAdd");
    CHECK(b.document().objects().size() == 2 && b.said().contains("exceeds the work area"));
    write_file(folder.filePath("bad.png"), "not a picture");
    CHECK(!b.editor().open_file(folder.filePath("bad.png")) && !b.said().isEmpty());
    // A photograph is reduced before it is traced.
    QImage large(1600, 900, QImage::Format_RGB32);
    large.fill(Qt::white);
    CHECK(large.save(folder.filePath("large.jpg")) && b.editor().open_file(folder.filePath("large.jpg")) && words(b, "traceMessage").startsWith("Loaded 384 × 216"));
}

void library() {
    Bench b(false);
    b.shape_box(20, 20, 60, 30);
    b.press("openLibrary");
    auto *dialog = b.find<LibraryDialog>("libraryDialog");
    auto *grid = b.find<QListWidget>("libraryGrid");
    CHECK(dialog->isVisible() && !dialog->isModal());
    CHECK(words(b, "libraryCount") == "1768 built-in · 0 yours · 1768 matching" && words(b, "libraryPageInfo") == "Page 1 of 50" && grid->count() == 36);
    QApplication::processEvents();
    if (!pictures.isEmpty()) dialog->grab().save(pictures + "/artwork-library.png");
    CHECK(!b.button("libraryPrevious")->isEnabled() && !b.button("libraryInsert")->isEnabled());
    b.press("libraryNext");
    CHECK(words(b, "libraryPageInfo") == "Page 2 of 50");
    b.find<QLineEdit>("librarySearch")->setText("sydney OPERA");
    CHECK(grid->count() == 1 && words(b, "libraryPageInfo") == "Page 1 of 1");
    grid->setCurrentRow(0);
    b.press("libraryFavorite");
    b.press("libraryInsert");
    CHECK(!dialog->isVisible() && b.document().objects().size() == 1 && b.said().startsWith("Template inserted"));
    const Box box = b.document().bounds(0);  // within 60 by 30 at 20, 20, its proportions kept
    CHECK(box[0] == 20 && box[1] == 20 && box[2] <= 80 + 1e-9 && box[3] <= 50 + 1e-9 && (std::fabs(box[2] - 80) < 1e-6 || std::fabs(box[3] - 50) < 1e-6));
    // The operator's own: saved, marked, renamed, exported, deleted and imported again.
    b.press("rectangle");
    b.press("saveTemplate");
    CHECK(b.find<QLineEdit>("templateName")->text() == "Rectangle" && b.find<QComboBox>("templateSource")->currentData() == "selected");
    b.find<QLineEdit>("templateName")->setText("   ");
    b.press("confirmTemplate");
    CHECK(words(b, "templateMessage").contains("Invalid template") && b.find<QDialog>("templateDialog")->isVisible());
    b.find<QLineEdit>("templateName")->setText("Plate");
    b.press("confirmTemplate");
    CHECK(!b.find<QDialog>("templateDialog")->isVisible());
    b.press("openLibrary");
    b.find<QLineEdit>("librarySearch")->setText("");
    choose(b, "libraryCategory", "My templates");
    emit b.find<QComboBox>("libraryCategory")->activated(0);
    CHECK(grid->count() == 1 && words(b, "libraryCount") == "1768 built-in · 1 yours · 1 matching");
    grid->setCurrentRow(0);
    CHECK(b.button("libraryRename")->isEnabled() && b.button("libraryDelete")->isEnabled());
    dialog->rename("Name plate");
    CHECK(grid->item(0)->text() == "Name plate" && dialog->chosen() >= 0);
    dialog->rename("");
    CHECK(words(b, "libraryMessage").contains("Invalid template") && grid->item(0)->text() == "Name plate");
    b.press("libraryFavorite");
    choose(b, "libraryCategory", "");
    b.find<QCheckBox>("libraryFavorites")->setChecked(true);
    CHECK(grid->count() == 2);
    Library fresh(b.editor().store());  // as the next start reads it
    CHECK(fresh.own() == 1 && fresh.matching("", "", true).size() == 2 && fresh.problem().empty());
    const std::string exported = fresh.exported();
    CHECK(Json::parse(exported).at("format") == Json("pi-cnc-templates/1"));
    CHECK(fresh.import(exported) == 1 && fresh.own() == 2 && fresh.matching("", "", true).size() == 3);
    b.editor().store().write("template-library", Json::parse(R"({"custom":5})"));
    CHECK(Library(b.editor().store()).problem().find("could not be read") != std::string::npos);
    for (int row = 0; row < grid->count(); ++row)
        if (grid->item(row)->text().contains("Name plate")) grid->setCurrentRow(row);
    b.press("libraryDelete");
    CHECK(grid->count() == 1 && words(b, "libraryCount").contains("0 yours"));
    // The menu, and the licences of the fonts.
    b.press("closeLibrary");
    b.act("template_library");
    CHECK(dialog->isVisible());
    b.act("font_licences");
    CHECK(b.find<QDialog>("fontLicences")->isVisible());
}

}  // namespace

void test_artwork() {
    lettering();
    fonts();
    solids();
    labels();
    images();
    tracing();
    library();
}
