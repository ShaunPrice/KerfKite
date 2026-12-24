#include "../../desktop/machining/ui/panels.hpp"
#include "../../desktop/machining/ui/printing.hpp"
#include "bench.hpp"

#include <QKeyEvent>
#include <QPlainTextEdit>

using namespace bench;
using namespace kerfkite::desktop::machining;

namespace {

struct Cam : Bench {
    Cam() : Bench(false) {}
    void number(const char *name, double value) { find<QDoubleSpinBox>(name)->setValue(value); }
    void choose(const char *name, const char *value) {
        auto *box = find<QComboBox>(name);
        const int index = box->findData(QString(value));
        CHECK(index >= 0);
        box->setCurrentIndex(index);
        emit box->activated(index);
    }
    void type(const char *name, const QString &words) {
        auto *line = find<QLineEdit>(name);
        line->setText(words);
        emit line->editingFinished();
    }
    bool shown(const char *name) {  // apart from the tab and the section it is in
        const QWidget *found = find<QWidget>(name), *row = found->parentWidget();
        return !found->isHidden() && (row->objectName() != "" || !row->isHidden());
    }
    void picture(const char *name) {
        if (!pictures.isEmpty()) until([] { return false; }, 200);
        Bench::picture(name);
    }
    QString words(const char *name) { return find<QLabel>(name)->text(); }
    const Json &object(size_t index = 0) { return document().objects().at(index); }
    const Json &own(size_t index = 0) { return object(index).at("operationSettings"); }
    bool previewed() {
        press("preview");
        return says("Preview ready");
    }
    std::string program() {
        std::string out;
        for (const Json &line : editor().preview().at("lines")) out += line.get<std::string>() + "\n";
        return out;
    }
    void section(const char *title, const char *name = nullptr) {  // open, and a picture of it
        editor().show_section(title);
        QApplication::processEvents();
        if (!name || pictures.isEmpty()) return;
        until([] { return false; }, 200);
        for (QWidget *each : window.findChildren<QWidget *>())
            if (auto *head = qobject_cast<QAbstractButton *>(each); head && head->text() == title)
                head->parentWidget()->grab().save(pictures + "/" + name + ".png");
    }
};

// Every field stands for one setting, and only those of the head and the operation are shown.
void settings() {
    Cam b;
    b.press("rectangle");
    CHECK(b.shown("tool_diameter") && b.shown("step") && !b.shown("v_angle") && !b.shown("passes") && !b.shown("pen_lift") && !b.shown("dwell_units"));
    b.number("depth", 2.345678);
    CHECK(b.document().number("depth") == 2.345678 && b.find<QDoubleSpinBox>("depth")->text().replace(',', '.') == "2.345678");
    b.choose("operation", "vcarve");
    CHECK(b.shown("v_angle") && !b.shown("stepover") && b.document().setting("operation") == Json("vcarve"));
    b.choose("operation", "pocket");
    b.choose("router_entry", "helix");
    CHECK(b.shown("entry_radius") && b.shown("entry_angle") && b.words("entryHint").contains("Pocket only"));
    b.choose("mode", "laser");
    CHECK(b.shown("kerf") && b.shown("passes") && !b.shown("depth") && !b.shown("router_entry") && b.words("modeHint").contains("laser mode"));
    b.choose("laser_pattern", "bridges");
    CHECK(b.shown("laser_bridge_count") && b.shown("laser_gap") && !b.shown("laser_dash"));
    b.section("Operation", "machining-laser");
    b.choose("operation", "fill");
    b.choose("crosshatch", "1");
    CHECK(b.document().setting("crosshatch") == Json(1) && b.shown("hatch_angle"));
    b.choose("mode", "pen");
    b.choose("pen_lift", "servo");
    CHECK(b.shown("pen_dwell") && !b.shown("safe") && b.words("modeHint").contains("Z is not moved"));
    b.press("penDefaults");
    CHECK(b.said().contains("Pen settings applied") && b.document().number("feed") == 2000 && b.document().setting("operation") == Json("line"));
    b.section("Operation", "machining-pen");
    b.document().undo();  // one step
    CHECK(b.document().number("feed") == 600 && b.document().setting("operation") == Json("fill"));
    b.choose("mode", "router");
    b.choose("protocol", "mach3");
    CHECK(b.shown("dwell_units") && b.shown("exportHint") && b.words("protocolHint").contains("Mach3"));
    b.choose("operation", "line");
    b.choose("router_entry", "plunge");
    b.press("preview");
    CHECK(b.says("dwell units"));
    b.choose("dwell_units", "milliseconds");
    CHECK(b.previewed() && b.program().find("G4 P2000") != std::string::npos);
    // A connected controller keeps its kind, and runs no program made for another.
    b.choose("protocol", "grbl");
    b.press("connect");
    CHECK(b.until([&] { return b.state().contains("Idle"); }));
    CHECK(!b.find<QComboBox>("protocol")->isEnabled());
    for (const char *controller : {"grbl", "marlin"}) {
        b.document().set("protocol", controller);
        b.editor().act([] {});
        CHECK(b.previewed());
        b.find<QCheckBox>("confirmed")->setChecked(true);
        CHECK(b.button("run")->isEnabled() == (std::string(controller) == "grbl"));
    }
    b.press("connect");
    // What a project brings is shown as it is, even beyond what can be machined.
    b.document().load(R"({"format": "pi-cnc-studio/1", "settings": {"feed": 40000, "depth": 0.12345678}, "objects": []})");
    b.editor().act([] {});
    CHECK(b.find<QDoubleSpinBox>("feed")->value() == 40000 && b.document().number("depth") == 0.12345678);
}

void objects() {
    Cam b;
    QTemporaryDir folder;
    b.section("Ordered operations and materials");
    b.press("assignOperation");
    CHECK(b.said() == "Select an object");
    b.press("rectangle");
    b.press("rectangle");
    b.number("feed", 250);
    b.press("assignOperation");
    CHECK(b.own(1).at("feed") == Json(250) && b.own(1).at("pen_lift") == Json("z") && !b.object(0).contains("operationSettings"));
    b.number("feed", 900);
    b.section("Ordered operations and materials", "machining-ordered");
    CHECK(b.words("objectOperation").contains("settings of its own"));
    CHECK(b.previewed() && b.program().find("F250.0") != std::string::npos && b.program().find("F900.0") != std::string::npos);
    b.press("earlierOperation");
    CHECK(b.object(0).contains("operationSettings") && b.editor().selected() == 0);
    b.press("toggleOutput");
    CHECK(b.object(0).at("output") == Json(false) && b.said().contains("excluded"));
    b.press("toggleOutput");
    CHECK(!b.object(0).contains("output"));
    b.press("clearOperation");
    CHECK(!b.object(0).contains("operationSettings"));
    // Presets stay on this computer.
    b.type("materialName", "Birch 6 mm");
    b.press("saveMaterial");
    CHECK(b.editor().store().read("material-tool-presets").at("Birch 6 mm").at("feed") == Json(900));
    b.number("feed", 100);
    auto *presets = b.find<QComboBox>("materialPreset");
    CHECK(presets->currentText() == "Birch 6 mm");
    emit presets->activated(presets->currentIndex());
    CHECK(b.document().number("feed") == 900);

    b.choose("mode", "laser");
    b.section("Router drilling", "machining-drilling");
    b.press("addDrillHoles");
    CHECK(b.said().contains("router mode"));
    b.choose("mode", "router");
    b.number("tool_diameter", 4);
    b.number("drill_peck", 0.5);
    b.number("drillX", 100);
    b.number("drillCols", 3);
    b.number("drillRows", 2);
    b.press("addDrillHoles");
    CHECK(b.said().startsWith("6 drill locations") && b.object(2).at("paths").size() == 6 && b.own(2).at("operation") == Json("drill"));
    for (const size_t index : {1, 0}) b.document().remove(index);
    b.editor().select({0});
    CHECK(b.previewed() && b.editor().preview().at("drill_holes").size() == 6 && b.program().find("G1 Z-0.500") != std::string::npos);

    // A program for each tool, refused once the drawing has moved on.
    b.section("Manual tool changes");
    b.press("generateToolPlan");
    CHECK(b.says("tool"));
    b.type("manualToolName", "Drill 4 mm");
    b.choose("manualToolShape", "drill");
    b.choose("operation", "drill");
    b.press("assignManualTool");
    CHECK(b.own().at("tool_name") == Json("Drill 4 mm") && b.own().at("tool_shape") == Json("drill"));
    b.press("rectangle");
    b.type("manualToolName", "Mill");
    b.number("manualToolNumber", 2);
    b.choose("manualToolShape", "flat");
    b.choose("operation", "line");
    b.press("assignManualTool");
    b.press("generateToolPlan");
    CHECK(b.says("Prepared 2 independent stage files and 1 manual tool changes"));
    b.section("Manual tool changes", "machining-tools");
    auto *changes = static_cast<ToolChanges *>(b.find<QWidget>("toolChangesPanel"));
    const std::string first = changes->stage_text(0), second = changes->stage_text(1);
    CHECK(first.substr(0, 4) == "G21\n" && first != second && first.find("M6") == std::string::npos &&
          Json::parse(changes->plan_text()).at("stages").size() == 2);
    CHECK(b.find<QPushButton>("saveStage2")->isEnabled());
    b.number("depth", 3);
    bool refused = false;
    try {
        changes->stage_text(0);
    } catch (const std::exception &e) {
        refused = QString(e.what()).contains("Generate a new tool-change plan");
    }
    CHECK(refused);
}

void holding_tabs() {
    Cam b;
    b.press("rectangle");
    b.section("Holding tabs");
    b.press("assignHoldingTabs");
    CHECK(b.said().contains("cut depth must reach the stock bottom"));
    b.number("stock_thickness", 6);
    CHECK(b.find<QDoubleSpinBox>("tabStockThickness")->value() == 6);  // the job's, not the one the project was opened with
    b.number("depth", 6);
    b.number("step", 2);
    b.choose("operation", "outside");
    b.press("assignHoldingTabs");
    CHECK(b.own().at("tabs") == Json::parse(R"({"width": 5, "height": 2, "count": 4})") && b.own().at("operation") == Json("outside"));
    CHECK(b.previewed() && b.program().find("Z-4.000") != std::string::npos);
    b.press("clearOperation");
    CHECK(b.said().contains("Remove holding tabs explicitly") && b.own().contains("tabs"));

    // On the drawing: the cutter's own contour, a click that adds, a drag that moves, and the places as percentages.
    b.number("tabCount", 2);
    b.press("placeTabs");
    CHECK(b.until([&] { return b.canvas()->tool() != nullptr; }));
    CHECK(b.shown("tab-map") && b.find<QComboBox>("tab-outline")->count() == 1 && b.words("tab-map-info").startsWith("2 tabs"));
    const double edge = b.document().bounds(0)[3] + 3.175 / 2;  // half the cutter outside the rectangle
    const QPointF at = b.canvas()->to_screen(30, edge), to = b.canvas()->to_screen(45, edge + 4);
    b.mouse(QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::LeftButton);
    CHECK(b.words("tab-map-info").startsWith("3 tabs") && b.editor().selected() == 0);
    const double before = b.find<QDoubleSpinBox>("tab-station")->value();
    b.mouse(QEvent::MouseMove, to, Qt::NoButton, Qt::LeftButton);
    b.mouse(QEvent::MouseButtonRelease, to, Qt::LeftButton, Qt::NoButton);
    CHECK(std::fabs(b.find<QDoubleSpinBox>("tab-station")->value() - before) > 3);
    b.picture("machining-tabs");
    b.section("Holding tabs", "machining-tabs-panel");
    b.mouse(QEvent::MouseButtonPress, b.canvas()->to_screen(30, 30), Qt::LeftButton, Qt::LeftButton);  // away from the contour
    b.mouse(QEvent::MouseButtonRelease, b.canvas()->to_screen(30, 30), Qt::LeftButton, Qt::NoButton);
    CHECK(b.words("tab-map-info").startsWith("3 tabs"));
    QKeyEvent erase(QEvent::KeyPress, Qt::Key_Delete, Qt::NoModifier), override_(QEvent::ShortcutOverride, Qt::Key_Delete, Qt::NoModifier);
    override_.ignore();
    QApplication::sendEvent(b.canvas(), &override_);
    CHECK(override_.isAccepted());
    QApplication::sendEvent(b.canvas(), &erase);
    CHECK(b.words("tab-map-info").startsWith("2 tabs") && b.document().objects().size() == 1);
    b.number("tab-station", 12.5);
    b.press("tab-keep");
    CHECK(!b.canvas()->tool() && !b.shown("tab-map") && b.find<QComboBox>("tabPlacement")->currentData() == "positions");
    CHECK(b.find<QLineEdit>("tabPositions")->text().contains("12.5"));
    b.press("assignHoldingTabs");
    CHECK(b.own().at("tabs").at("positions").size() == 2);
    b.type("tabPositions", "5");
    b.press("loadHoldingTabs");
    CHECK(b.find<QLineEdit>("tabPositions")->text().contains("12.5"));
    // The contours belong to the object as it was.
    b.press("placeTabs");
    CHECK(b.until([&] { return b.canvas()->tool() != nullptr; }));
    b.number("tool_diameter", 2);
    CHECK(!b.canvas()->tool() && b.said().contains("Open tab placement again"));
    b.press("placeTabs");
    CHECK(b.until([&] { return b.canvas()->tool() != nullptr; }));
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    static_cast<QObject *>(b.canvas())->event(&escape);
    CHECK(!b.canvas()->tool() && !escape.isAccepted());  // the window hears it as well: there it stops a job
    // Delete while a marker is held: what was held is gone, and the mouse then moves nothing.
    b.choose("tabPlacement", "count");
    b.number("tabCount", 1);
    b.press("placeTabs");
    CHECK(b.until([&] { return b.canvas()->tool() != nullptr; }));
    const double side = b.document().bounds(0)[3] + 1;
    b.mouse(QEvent::MouseButtonPress, b.canvas()->to_screen(30, side), Qt::LeftButton, Qt::LeftButton);
    CHECK(b.words("tab-map-info").startsWith("2 tabs"));
    for (int i = 0; i < 2; ++i) QApplication::sendEvent(b.canvas(), &erase);
    b.mouse(QEvent::MouseMove, b.canvas()->to_screen(45, side), Qt::NoButton, Qt::LeftButton);
    b.mouse(QEvent::MouseButtonRelease, b.canvas()->to_screen(45, side), Qt::LeftButton, Qt::NoButton);
    CHECK(b.words("tab-map-info").startsWith("0 tabs") && !b.button("tab-keep")->isEnabled());
    b.press("tab-cancel");
    b.press("removeHoldingTabs");
    CHECK(!b.own().contains("tabs"));
    b.press("clearOperation");
    CHECK(!b.object().contains("operationSettings"));
}

void library() {
    Cam b;
    b.section("Tool library: feeds and speeds", "machining-library");
    auto *tools = b.find<QComboBox>("toolLibraryTool");
    CHECK(tools->count() == 12);
    tools->setCurrentIndex(1);
    b.choose("toolLibraryMaterial", "plywood");
    CHECK(b.words("toolLibraryResult").contains(QString("rev/min \xc2\xb7 feed")));
    b.press("toolLibraryApply");
    CHECK(b.said().contains("starting settings entered") && b.document().number("tool_diameter") == 6.35);
    CHECK(b.find<QLineEdit>("manualToolName")->text() == "6.35 mm (1/4 in) two-flute end mill");
    const double feed = b.document().number("feed");
    b.choose("toolLibraryRigidity", "light");
    b.press("toolLibraryApply");
    CHECK(b.document().number("feed") < feed && b.editor().store().read("tool-library").at("machine").at("rigidity") == Json("light"));
    b.type("toolLibraryName", "Shop compression bit");
    b.number("toolLibraryDiameter", 8);
    b.number("toolLibraryNumber", 7);
    b.press("toolLibrarySave");
    CHECK(tools->count() == 13 && tools->currentText().startsWith("T7"));
    b.type("toolLibraryName", " ");
    b.press("toolLibrarySave");
    CHECK(b.said().contains("name of 1 to 80") && tools->count() == 13);
    b.press("toolLibraryDelete");
    CHECK(tools->count() == 12);
    b.choose("mode", "laser");
    b.press("toolLibraryApply");
    CHECK(b.said().contains("router mode"));
}

void order_and_listing() {
    Cam b;
    b.document().load(R"({"format": "pi-cnc-studio/1", "settings": {"mode": "laser", "width": 200, "height": 100, "passes": 1}, "objects": [
        {"name": "far", "paths": [[[100, 10], [110, 10]]]}, {"name": "outer", "paths": [[[0, 0], [50, 0], [50, 50], [0, 50], [0, 0]]]},
        {"name": "inner", "paths": [[[10, 10], [20, 10], [20, 20], [10, 20], [10, 10]], [[20, 20], [10, 20], [10, 10], [20, 10], [20, 20]]]}]})");
    b.editor().act([] {});
    b.section("Laser cut order");
    CHECK(!b.find<QCheckBox>("laser-order-dedupe")->isEnabled() && b.words("laser-order-report") == "Original contour order.");
    b.find<QCheckBox>("laser-order-enabled")->click();
    b.find<QCheckBox>("laser-order-dedupe")->click();
    CHECK(b.document().extra("laserOrder") == Json::parse(R"({"enabled": true, "nearest": true, "inside": true, "dedupe": true})"));
    CHECK(b.words("laser-order-report").contains("Removed 1 duplicate"));
    const Json request = b.editor().request();
    CHECK(request.at("operations").size() == 1 && request.at("paths").size() == 3 && request.at("paths").at(0).at(0) == Json::parse("[10, 10]"));
    CHECK(b.document().objects().at(2).at("paths").size() == 2);  // the drawing is as it was
    b.section("Generated G-code");
    auto *code = b.find<QPlainTextEdit>("gcode");
    CHECK(b.previewed() && code->toPlainText().toStdString() == b.program());
    b.picture("machining-order");
    b.find<QCheckBox>("laser-order-enabled")->click();
    CHECK(code->toPlainText().contains("Generate a new preview") && b.editor().request().at("operations").size() == 3);
    b.document().undo();
    CHECK(b.document().extra("laserOrder").at("enabled") == Json(true));
}

void quote() {
    Cam b;
    b.press("rectangle");
    b.section("Machine cycle time");
    b.press("time-estimate");
    CHECK(b.said().contains("current toolpath preview"));
    CHECK(b.previewed());
    b.press("time-estimate");
    CHECK(b.words("time-result").contains("nominal rates, uncalibrated"));
    b.number("time-measured", 9);
    b.press("time-calibrate");
    CHECK(b.words("time-result").startsWith("9.00 min") && b.words("time-result").contains("measured motion factor") && b.editor().preview_current());
    b.section("Machine cycle time", "machining-cycle");
    b.press("time-quote");
    CHECK(b.find<QDoubleSpinBox>("cost_minutes")->value() == 9 && b.find<QDoubleSpinBox>("cost_timeFactor")->value() == 1);
    b.press("costFromPreview");
    CHECK(b.find<QDoubleSpinBox>("cost_minutes")->value() == number_of(b.editor().preview(), "cut_minutes"));
    b.number("cost_minutes", 30);
    b.number("cost_machineRate", 60);
    b.number("cost_quantity", 2);
    b.number("cost_margin", 20);
    b.number("cost_tax", 10);
    b.type("quoteCustomer", "Harbour Signs");
    b.type("quoteNumber", "Q-17");
    b.find<QPlainTextEdit>("quoteNotes")->setPlainText("Two signs, oiled.\nPickup only.");
    b.press("calculateCost");
    CHECK(b.words("costResult").contains("Quote total: AUD 82.50"));
    b.section("Cost estimate, quote and print", "machining-quote");
    const Json kept = b.document().extra("business");
    CHECK(kept.at("customer") == Json("Harbour Signs") && kept.at("quantity") == Json(2) && kept.at("notes").get<std::string>().size() > 20);
    b.type("quoteCurrency", "au");
    b.press("calculateCost");
    CHECK(b.said().contains("three-letter") && b.document().extra("business") == kept);
    // Neither the preview nor the way back is touched by a quote; the project keeps it.
    CHECK(b.editor().preview_current() && b.window.isWindowModified());
    QTemporaryDir folder;
    const QString project = folder.filePath("q.cncstudio.json");
    CHECK(b.window.save_to(project));
    b.document().clear();
    b.editor().act([] {});
    CHECK(b.window.open(project) && b.find<QDoubleSpinBox>("cost_machineRate")->value() == 60 && b.find<QLineEdit>("quoteCurrency")->text() == "AUD");

    // The printed quote and design.
    const Json given = Json::parse(
        R"({"created": "2026-12-23T01:02:03Z", "project": "Harbour sign", "input": {"number": "Q-17", "customer": "Harbour Signs", "currency": "AUD", "tax": 10,
        "notes": "Two signs, oiled.\nPickup only."}, "result": {"quantity": 2, "unitExTax": 37.5, "subtotal": 75, "tax": 7.5, "total": 82.5}})");
    const auto pages = [&](const QString &name, const Pages &print) {
        const QString file = (pictures.isEmpty() ? folder.path() : pictures) + "/" + name + ".pdf";
        to_pdf(file, name, print);
        QFile made(file);
        CHECK(made.open(QIODevice::ReadOnly));
        return made.readAll().count("/Type /Page\n");
    };
    CHECK(pages("quote", [&](QPagedPaintDevice &device) { print_quote(given, device); }) == 1);
    b.document().set("width", 300);
    b.document().set("height", 180);
    CHECK(pages("design-fit", [&](QPagedPaintDevice &device) { print_design(b.document(), "Harbour sign", false, device); }) == 1);
    CHECK(pages("design-actual", [&](QPagedPaintDevice &device) { print_design(b.document(), "Harbour sign", true, device); }) == 4);
    b.document().set("width", 2000);
    b.document().set("height", 2000);
    check_design(b.document(), true);  // 8 by 12 pages
    b.document().remove(0);
    bool refused = false;
    try {
        check_design(b.document(), true);
    } catch (const std::exception &e) {
        refused = QString(e.what()).contains("Add artwork");
    }
    CHECK(refused);
}

void guide() {
    Cam b;
    b.choose("operation", "pocket");
    b.press("openMaterialsGuide");
    auto *window = b.find<QDialog>("materials-guide");
    CHECK(window && window->isVisible());
    CHECK(b.find<QComboBox>("guide-tool")->currentData() == "flat" && b.find<QComboBox>("guide-operation")->currentData() == "pocket");
    auto *list = b.find<QListWidget>("guide-material");
    const auto material = [&](const char *name) {
        const auto found = list->findItems(name, Qt::MatchExactly);
        CHECK(found.size() == 1);
        if (!found.isEmpty()) list->setCurrentItem(found[0]);
        QApplication::processEvents();
    };
    CHECK(list->count() > 30 && b.words("guide-count").contains("of"));
    b.choose("guide-tool", "knife");
    b.find<QLineEdit>("guide-search")->setText("PVC");
    material("PVC adhesive sign vinyl");
    CHECK(b.find<QWidget>("guide-verdict")->property("status") == "candidate" && b.shown("guide-schematic") && b.words("schematic-caption").contains("liner"));
    CHECK(b.words("guide-sources").contains("https://"));
    b.find<QLineEdit>("sample-stock")->setText("Sample sheet A");
    b.find<QLineEdit>("sample-thickness")->setText("0.15");
    b.press("sample-save");
    CHECK(b.words("sample-status").contains("missing or invalid"));
    b.find<QPlainTextEdit>("sample-notes")->setPlainText("Slight edge lift.");
    const QString store = b.folder.filePath("material-samples.json");
    CHECK(QDir().mkpath(store));  // nothing can be written there
    b.press("sample-save");
    CHECK(b.words("sample-status").contains("could not be saved") && b.find<QPlainTextEdit>("sample-notes")->toPlainText() == "Slight edge lift.");
    CHECK(QDir().rmdir(store));
    b.press("sample-save");
    CHECK(b.words("sample-status").contains("saved") && b.editor().store().read("material-samples").at("samples").size() == 1);
    if (!pictures.isEmpty()) window->grab().save(pictures + "/machining-guide.png");
    QTemporaryDir folder;
    const QString file = folder.filePath("samples.json");
    write_file(file, b.editor().store().read("material-samples").dump());
    b.press("sample-edit");
    b.find<QPlainTextEdit>("sample-notes")->setPlainText("Rechecked; liner intact.");
    b.choose("sample-result", "pass");
    b.press("sample-save");
    const Json rows = b.editor().store().read("material-samples").at("samples");
    CHECK(rows.size() == 1 && rows.at(0).at("notes") == Json("Rechecked; liner intact.") && rows.at(0).at("result") == Json("pass"));
    QApplication::processEvents();
    b.press("sample-delete");
    CHECK(b.editor().store().read("material-samples").at("samples").empty() && b.words("sample-status") == "Sample deleted.");
    // The laser rules the same film out: its setup and the notebook's form are not offered.
    b.choose("guide-tool", "diode");
    CHECK(list->currentItem()->text() == "PVC adhesive sign vinyl" && b.find<QWidget>("guide-verdict")->property("status") == "avoid");
    CHECK(!b.shown("guide-schematic") && !b.find<QWidget>("sample-save")->isVisible() && b.shown("sample-avoid"));
    b.find<QLineEdit>("guide-search")->setText("no-such-stock");
    CHECK(list->count() == 0 && !b.find<QWidget>("guide-title")->isVisible() && b.find<QPushButton>("guide-empty-reset")->isVisible());
    b.press("guide-reset");
    CHECK(list->count() > 30);
    material("Dark opaque cast acrylic");
    b.find<QComboBox>("guide-compare")->setCurrentText("Clear cast acrylic");
    CHECK(b.words("guide-comparison").contains("Avoid") && b.shown("guide-comparison"));
    CHECK(b.document().setting("operation") == Json("pocket"));  // no setting changed
    b.press("guide-close");
    b.act("relief_materials_guide");
    CHECK(b.find<QComboBox>("guide-operation")->currentData() == "relief" && window->isVisible());
    b.press("guide-close");
}

}  // namespace

void test_machining() {
    settings();
    objects();
    holding_tabs();
    library();
    order_and_listing();
    quote();
    guide();
}
