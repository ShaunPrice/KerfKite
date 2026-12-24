#include <QDockWidget>
#include <QImage>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QScrollArea>
#include <QScrollBar>
#include <QSlider>
#include <algorithm>
#include <fstream>
#include <regex>
#include <set>

#include "../../desktop/surfaces/core/rotary.hpp"
#include "../../desktop/surfaces/relief_source.hpp"
#include "../../desktop/surfaces/ui/panel.hpp"
#include "../../desktop/view3d.hpp"
#include "bench.hpp"
#include "kerfkite/rotary.hpp"

using namespace bench;

namespace {

void set(Bench &b, const char *name, double value) { b.find<QDoubleSpinBox>(name)->setValue(value); }
void choose(Bench &b, const char *name, const char *value) {
    auto *box = b.find<QComboBox>(name);
    CHECK(box->findData(QString(value)) >= 0);
    box->setCurrentIndex(box->findData(QString(value)));
}
QString shown(Bench &b, const char *name) { return b.find<QLabel>(name)->text(); }
void settings(Bench &b, std::initializer_list<std::pair<const char *, Json>> values) {
    CHECK(b.editor().act([&] {
        b.document().edit([&](Document::Parts &parts) {
            for (const auto &[name, value] : values) parts.settings[name] = value;
        });
    }));
}
void draw(Bench &b, const std::string &objects) {
    b.editor().act([&] { b.document().edit([&](Document::Parts &parts) { parts.objects = Json::parse(objects); }); });
    b.editor().select({0});
}
std::string name(Bench &b, size_t i) { return b.document().objects().at(i).at("name").get<std::string>(); }
const Json &own(Bench &b, size_t i) { return b.document().objects().at(i).at("operationSettings"); }
void picture(Bench &b, const char *name, const char *widget) {  // with that widget in view
    if (pictures.isEmpty()) return;
    auto *at = b.find<QWidget>(widget);
    for (QWidget *each = at; each; each = each->parentWidget())
        if (auto *area = qobject_cast<QScrollArea *>(each)) {
            for (int i = 0; i < 3; ++i) QApplication::processEvents();
            area->verticalScrollBar()->setValue(at->mapTo(area->widget(), QPoint()).y() - 20);
        }
    for (int i = 0; i < 3; ++i) QApplication::processEvents();
    b.picture(name);
}
bool previewed(Bench &b) {
    b.press("preview");
    return b.until([&] { return b.said().startsWith("Preview ready.") || (!b.said().startsWith("Working") && !b.editor().preview_current()); }, 60000) &&
           b.editor().preview_current();
}
bool has_line(const Json &job, const std::string &part) {
    return std::any_of(job.at("lines").begin(), job.at("lines").end(),
                       [&part](const Json &line) { return line.get<std::string>().find(part) != std::string::npos; });
}
bool idle(Bench &b) {
    return b.until([&] { return b.state().contains("Idle") && !bool_of(b.editor().status(), "active") && !bool_of(b.editor().status(), "commanding"); }, 60000);
}

void joinery() {
    Bench b(false);
    settings(b, {{"mode", "router"}, {"depth", 6}, {"step", 3}, {"width", 400}, {"height", 300}});
    // The wizards: panels that do not overlap, in one step to undo.
    b.editor().show_section("Project wizards");
    b.press("wizardAdd");
    CHECK(shown(b, "wizardStatus").contains("Box added: 5 panels, 7 × 5 × 3 fingers, inside 108.0 × 68.0 × 54.0 mm"));
    CHECK(b.document().objects().size() == 5 && name(b, 0) == "Box · Bottom" && own(b, 0).at("operation") == Json("outside"));
    for (size_t i = 0; i < 5; ++i)
        for (size_t k = 0; k < i; ++k) {
            const Box p = b.document().bounds(i), q = b.document().bounds(k);
            CHECK(p[2] <= q[0] || q[2] <= p[0] || p[3] <= q[1] || q[3] <= p[1]);
        }
    CHECK(previewed(b) && has_line(b.editor().preview(), "Z-6.000") && has_line(b.editor().preview(), "Z-3.000"));
    picture(b, "surfaces-wizards", "wizardKind");
    b.act("undo");
    CHECK(b.document().objects().empty());
    set(b, "boxWidth", 2);
    b.press("wizardAdd");
    CHECK(b.said() == "Box width must be between 18 and 2000" && b.document().objects().empty());
    set(b, "boxWidth", 120);
    b.find<QCheckBox>("boxLid")->setChecked(true);
    b.find<QCheckBox>("boxDogbones")->setChecked(false);
    b.press("wizardAdd");
    CHECK(b.document().objects().size() == 6 && !shown(b, "wizardStatus").contains("dog-bones"));
    b.act("undo");
    choose(b, "wizardKind", "dividers");
    b.press("wizardAdd");
    CHECK(shown(b, "wizardStatus").contains("3 dividers added; each compartment is 64.7 × 73.5 mm"));
    choose(b, "wizardKind", "sign");
    b.press("wizardAdd");
    CHECK(name(b, 3) == "Sign hanging holes" && name(b, 4) == "Sign blank");

    // Dog-bones no smaller than the cutter, then an inlay of each kind.
    draw(b, R"([{"name":"Rectangle","shape":{"kind":"rectangle"},"paths":[[[20,20],[60,20],[60,44],[20,44],[20,20]]]}])");
    b.editor().show_section("Joinery and nesting");
    CHECK(b.find<QDoubleSpinBox>("dogboneRadius")->value() == 1.64);
    set(b, "dogboneRadius", 1);
    b.press("dogboneApply");
    CHECK(b.said().contains("at least the cutter's radius"));
    set(b, "dogboneRadius", 1.64);
    b.press("dogboneApply");
    CHECK(b.said().contains("4 dog-bone corners added") && name(b, 0) == "Rectangle · dog-bones" && !b.document().objects().at(0).contains("shape") &&
          b.document().bounds(0)[0] < 20);
    b.act("undo");
    CHECK(b.document().objects().at(0).at("paths").at(0).size() == 5);
    b.editor().select({0});
    b.press("inlayMake");
    CHECK(b.says("Pocket and plug added") && b.document().objects().size() == 3 && b.editor().selected() == 2);
    const Box pocket = b.document().bounds(1), plug = b.document().bounds(2);
    CHECK(own(b, 1).at("operation") == Json("pocket") && own(b, 2).at("operation") == Json("outside"));
    CHECK(std::fabs((pocket[2] - pocket[0]) - (plug[2] - plug[0]) - .2) < 1e-6 && plug[0] > pocket[2]);
    b.editor().select({0});
    choose(b, "inlayKind", "v");
    CHECK(b.find<QDoubleSpinBox>("inlayAngle")->isVisible() && !b.find<QDoubleSpinBox>("inlayClearance")->isVisible());
    b.press("inlayMake");
    CHECK(b.says("V inlay added") && b.document().objects().size() == 7 && own(b, 6).at("operation") == Json("vcarve") && own(b, 6).contains("v_start_depth"));
    picture(b, "surfaces-joinery", "inlayKind");

    // An outline that cannot be offset has no plug: the stock is not cleared away in its place.
    draw(b, R"([{"name":"Bow tie","paths":[[[20,20],[60,60],[60,20],[20,60],[20,20]]]}])");
    b.press("inlayMake");
    CHECK(b.says("Repair self-crossing") && b.document().objects().size() == 1);

    // Two brackets nest into each other when they may be turned.
    draw(b, R"([{"name":"A","paths":[[[100,100],[160,100],[160,120],[120,120],[120,160],[100,160],[100,100]]]},
                {"name":"B","paths":[[[250,100],[310,100],[310,120],[270,120],[270,160],[250,160],[250,100]]]}])");
    const std::regex used("nested in ([0-9.]+) ");
    const auto across = [&](const char *turns) {
        choose(b, "nestTurns", turns);
        const auto before = b.document().revision();
        b.press("nestApply");
        CHECK(b.until([&] { return b.said().contains("parts nested in"); }) && b.document().revision() > before);
        std::smatch found;
        const std::string said = text(b.said());
        const double out = std::regex_search(said, found, used) ? QString::fromStdString(found[1]).toDouble() : 0;
        b.editor().say("");
        return out;
    };
    const double plain = across("0"), turned = across("90");
    CHECK(plain > 0 && turned < plain - 20);
}

std::string pyramid() {
    const double apex[] = {20, 20, 10}, corners[4][3] = {{0, 0, 0}, {40, 0, 0}, {40, 40, 0}, {0, 40, 0}};
    std::string out = "solid pyramid\n";
    const auto facet = [&out](std::initializer_list<const double *> points) {
        out += "facet normal 0 0 1\nouter loop\n";
        for (const double *p : points)
            out += "vertex " + std::to_string(static_cast<int>(p[0])) + " " + std::to_string(static_cast<int>(p[1])) + " " +
                   std::to_string(static_cast<int>(p[2])) + "\n";
        out += "endloop\nendfacet\n";
    };
    for (int i = 0; i < 4; ++i) facet({corners[i], corners[(i + 1) % 4], apex});
    facet({corners[0], corners[2], corners[1]});
    facet({corners[0], corners[3], corners[2]});
    return out + "endsolid pyramid\n";
}

void relief() {
    Bench b(false);
    settings(b, {{"mode", "laser"}, {"operation", "pocket"}, {"tool_diameter", 3.175}, {"stepover", 1}});
    b.editor().show_section("3D relief · image / STL");
    b.press("makeRoughing");
    CHECK(b.said() == "Choose a grayscale image or STL");
    const QString model = b.folder.filePath("pyramid.stl");
    write_file(model, pyramid());
    use_relief_file(b.editor(), model);
    CHECK(shown(b, "reliefName") == "pyramid.stl");
    for (const auto &[field, value] :
         {std::pair{"reliefX", 20.0}, {"reliefY", 20.0}, {"reliefWidth", 80.0}, {"reliefHeight", 80.0}, {"reliefDepth", 8.0}, {"reliefResolution", 200.0}})
        set(b, field, value);
    b.press("makeRelief");
    CHECK(b.said() == "STL relief resolution must be 16–128");
    set(b, "reliefResolution", 48);
    b.press("makeRelief");
    CHECK(b.says("C++ accelerated relief") && b.document().objects().size() == 1 && name(b, 0) == "Relief · pyramid.stl");
    CHECK(b.document().setting("mode") == Json("router") && b.document().setting("operation") == Json("line") &&
          b.document().objects().at(0).at("surface").at("tool_shape") == Json("ball"));

    set(b, "roughStepover", 9);
    b.press("makeRoughing");
    CHECK(b.says("no more than the cutter diameter"));
    set(b, "roughStepover", 2.5);
    b.press("makeRoughing");
    CHECK(b.says("Roughing added: 4 levels of 2 mm") && b.document().objects().size() == 2 && shown(b, "roughingStatus") == b.said());
    picture(b, "surfaces-roughing", "roughStrategy");
    CHECK(name(b, 0) == "Relief roughing · pyramid.stl" && name(b, 1) == "Relief · pyramid.stl");
    CHECK(own(b, 0).at("tool_id") == Json(1) && own(b, 1).at("tool_id") == Json(2) && own(b, 1).at("tool_name") == Json("Finishing · 3.175 mm ball"));
    choose(b, "roughStrategy", "adaptive");
    CHECK(shown(b, "roughStepoverLabel") == "Width of cut to keep");
    set(b, "roughStepover", .3);
    b.press("makeRoughing");
    CHECK(b.says("at least 8% of the cutter diameter"));
    set(b, "roughStepover", 2.5);
    b.press("makeRoughing");
    CHECK(b.says("adaptive clearing keeping about 2.5 mm of cut") && name(b, 1) == "Relief roughing (adaptive) · pyramid.stl");

    // Given another cutter, the relief is told of; a wider one is not sent before a yes. So for the roughing's own cutter.
    {
        const Json kept = b.document().objects();
        const auto give = [&](size_t index, double diameter, const char *shape) {
            b.editor().act([&] {
                b.document().edit([&](Document::Parts &parts) {
                    for (size_t i = 0; i < parts.objects.size(); ++i) parts.objects.at(i)["output"] = i == index;
                    parts.objects.at(index)["operationSettings"]["tool_diameter"] = diameter;
                    parts.objects.at(index)["operationSettings"]["tool_shape"] = shape;
                });
            });
        };
        const size_t finishing = b.document().objects().size() - 1;
        CHECK(b.document().objects().at(0).at("reliefCutter") == Json::parse(R"({"diameter":6.35,"shape":"flat"})"));
        give(finishing, 3.175, "ball");
        CHECK(previewed(b) && !b.editor().preview().contains("cutter_warnings") && b.said() == "Preview ready.");
        give(finishing, 2, "ball");
        CHECK(previewed(b) && b.said().contains("Preview ready. This relief was worked out for a ball-nose cutter of 3.175 mm") && b.said().contains("stock standing"));
        give(0, 8, "flat");
        CHECK(previewed(b) && b.said().contains("flat end mill of 6.35 mm") && b.said().contains("cut too deep"));
        give(finishing, 3.175, "flat");
        CHECK(previewed(b) && b.said().contains("flat end mill of 3.175 mm. That would cut too deep"));
        b.press("connect");
        CHECK(idle(b));
        const auto answered = [&](QMessageBox::StandardButton with, const char *button) {
            const int before = questions;
            answer = with;
            b.find<QCheckBox>("confirmed")->setChecked(true);
            CHECK(b.until([&] { return b.button(button)->isEnabled(); }));
            b.press(button);
            answer = QMessageBox::Yes;
            CHECK(questions == before || (question.contains("cut too deep") && question.contains("with this cutter all the same?")));
            return questions - before;
        };
        const size_t sent = b.editor().status().at("log").size();
        for (const char *button : {"run", "armPhone"}) {
            CHECK(answered(QMessageBox::Cancel, button) == 1 && b.said().startsWith("Nothing was sent. This relief"));
            CHECK(!bool_of(b.editor().status(), "active") && b.editor().status().at("log").size() == sent);
        }
        CHECK(answered(QMessageBox::Yes, "run") == 1 && b.says("Job sent"));
        b.press("stop");
        CHECK(idle(b));
        // A tile of it asks as well.
        b.press("tilePlan");
        CHECK(b.says("ready"));
        CHECK(answered(QMessageBox::Cancel, "tile_run_0_0") == 1 && b.said().startsWith("Nothing was sent. This relief"));
        CHECK(!bool_of(b.editor().status(), "active"));
        CHECK(answered(QMessageBox::Yes, "tile_run_0_0") == 1 && b.says("submitted"));
        b.press("stop");
        CHECK(idle(b));
        give(finishing, 3.175, "ball");
        CHECK(previewed(b) && answered(QMessageBox::Yes, "run") == 0 && b.says("Job sent"));
        b.press("stop");
        CHECK(idle(b));
        b.press("connect");
        CHECK(b.until([&] { return !bool_of(b.editor().status(), "connected"); }));
        b.editor().act([&] { b.document().edit([&](Document::Parts &parts) { parts.objects = kept; }); });
    }

    // The roughing alone, previewed, and the stock it leaves in 3D.
    b.editor().act([&] { b.document().edit([](Document::Parts &parts) { parts.objects.at(1)["output"] = parts.objects.at(2)["output"] = false; }); });
    CHECK(previewed(b) && has_line(b.editor().preview(), "Z-2.000"));
    auto *view = b.find<kerfkite::desktop::View3D>("preview3d");
    auto *dock = b.find<QDockWidget>("preview3d_dock");
    CHECK(!dock->isVisible());
    b.act("preview_3d");
    CHECK(dock->isVisible() && view->isVisible());
    const QImage paths = view->grab().toImage();
    b.press("simulateStock");
    CHECK(b.says("Sampled stock preview"));
    CHECK(view->grab().toImage() != paths && view->hit(QPointF(view->width() / 2.0, view->height() / 2.0)).mesh >= 0);
    b.picture("surfaces-relief-3d");
    set(b, "simulate_thickness", 4);  // thinner than the cut is deep: the preview goes, and the stock is refused
    CHECK(b.document().number("stock_thickness") == 4 && !b.editor().preview_current());
    b.press("simulateStock");
    CHECK(b.said() == "Generate a preview first");
    b.act("preview_3d");
    CHECK(!dock->isVisible());

    // An image: its own pixels when it is as large as the map, 512 points a side.
    QImage rings(512, 512, QImage::Format_RGB32);
    for (int y = 0; y < 512; ++y)
        for (int x = 0; x < 512; ++x) rings.setPixel(x, y, qRgb((x * x + y * y) / 97 % 256, 90, 200));
    const QString image = b.folder.filePath("rings.png");
    CHECK(rings.save(image));
    settings(b, {{"tool_diameter", 6}, {"stepover", 1.2}});
    b.editor().act([&] { b.document().edit([](Document::Parts &parts) { parts.objects = Json::array(); }); });
    use_relief_file(b.editor(), image);
    for (const auto &[field, value] : {std::pair{"reliefWidth", 100.0}, {"reliefHeight", 100.0}, {"reliefDepth", 3.0}, {"reliefResolution", 512.0}})
        set(b, field, value);
    b.press("makeRelief");
    CHECK(b.until([&] { return b.document().objects().size() == 1; }, 30000) && name(b, 0) == "Relief · rings.png");
    CHECK(b.document().objects().at(0).at("surface").at("rows") == Json(512) && b.document().objects().at(0).at("paths").size() == 85);
    set(b, "reliefX", 700);
    b.press("makeRelief");
    CHECK(b.until([&] { return b.said() == "Relief exceeds the work area."; }, 30000));
    // What is clear in a picture is white, the stock's top; the map takes the picture's whole width and height.
    QImage half(64, 32, QImage::Format_ARGB32);
    half.fill(Qt::transparent);
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 32; ++x) half.setPixel(x, y, qRgb(0, 0, 0));
    CHECK(half.save(image));
    set(b, "reliefX", 20);
    set(b, "reliefResolution", 16);
    b.press("makeRelief");
    CHECK(b.until([&] { return b.document().objects().size() == 2; }));
    const Json &row = b.document().objects().at(1).at("depths").at(40);
    CHECK(row.at(0) == Json(-3) && std::fabs(row.at(row.size() - 1).get<double>()) < 1e-9);
    b.act("undo");
    write_file(image, "not a picture");
    b.press("makeRelief");
    CHECK(b.says("The image could not be read"));

    // From the solid part: placed at the part's size, tied to it, and refused once the part has changed.
    bool current = true;
    ReliefSource part{"solid-part.stl",
                      pyramid(),
                      {5, 6, 40, 40, 10},
                      [&current] {
                          if (!current) throw kerfkite::ValueError("The staged relief belongs to an earlier CAD revision.");
                      },
                      [](const Json &request, const Json &) { return Json{{"kind", "relief"}, {"width", request.at("width")}}; }};
    use_relief_source(b.editor(), part);
    CHECK(b.find<QDoubleSpinBox>("reliefDepth")->value() == 10 && b.find<QDoubleSpinBox>("reliefX")->value() == 5);
    set(b, "reliefResolution", 32);
    b.press("makeRelief");
    CHECK(b.until([&] { return b.document().objects().size() == 2; }) && b.document().objects().at(1).at("solidLink").at("width") == Json(40));
    current = false;
    b.press("makeRelief");
    CHECK(b.says("earlier CAD revision") && b.document().objects().size() == 2);
    picture(b, "surfaces-relief", "reliefPlace");
}

void rotary() {
    Bench b(false);
    settings(
        b, {{"mode", "router"}, {"protocol", "grblhal"}, {"width", 40}, {"height", 40}, {"feed", 600}, {"power", 750}, {"safe", 3}, {"depth", 1}, {"step", 1}});
    draw(b, R"([{"name":"Wrapped","depths":[[-0.25,-0.8,-0.25]],"paths":[[[3,0],[6,15.707963267948966],[3,31.41592653589793]]]}])");
    b.editor().show_section("Rotary · cylindrical machining");
    CHECK(b.document().extra("rotary").is_null() && shown(b, "rotarySize").contains("157.0796"));
    set(b, "rotaryDiameter", 10);
    choose(b, "rotaryPost", "grblhal");
    choose(b, "rotaryFeed", "cut");
    b.press("rotarySeam");
    CHECK(shown(b, "rotaryStatus").contains("1 seam endpoint pair"));
    choose(b, "rotaryOutput", "B");
    const auto preview = [&] {
        b.press("rotaryPreview");
        return b.until([&] { return shown(b, "rotaryStatus") != "Building wrapped toolpath…"; });
    };
    CHECK(!b.button("rotaryExport")->isEnabled() && preview() && b.button("rotaryExport")->isEnabled());
    CHECK(shown(b, "rotaryMetrics").contains("B 0.000 to 360.000°"));
    const QString code = b.find<QPlainTextEdit>("rotaryCode")->toPlainText();
    CHECK(code.contains("B360.000000") && code.contains("Z-0.800000"));
    // The program is the web editor's for the same project and setup.
    const Json setup = b.document().extra("rotary");
    CHECK(b.editor().preview().at("lines") == kerfkite::generate_rotary(b.document().project(), setup).at("lines"));
    CHECK(setup.at("direction") == Json(1) && !setup.contains("fixture"));
    auto *view = b.find<kerfkite::desktop::View3D>("rotaryCanvas");
    const QImage whole = view->grab().toImage();
    b.find<QSlider>("rotaryProgress")->setValue(100);
    CHECK(view->grab().toImage() != whole);
    b.press("rotaryPlay");
    CHECK(b.until([&] { return b.find<QSlider>("rotaryProgress")->value() > 160; }));
    b.press("rotaryPlay");
    const int held = b.find<QSlider>("rotaryProgress")->value();
    QThread::msleep(40);
    QApplication::processEvents();
    CHECK(b.find<QSlider>("rotaryProgress")->value() == held);
    b.find<QSlider>("rotaryProgress")->setValue(1000);
    picture(b, "surfaces-rotary", "rotaryStatus");
    const QString file = b.folder.filePath("wrapped.nc");
    auto *panel = b.find<QWidget>("rotaryPanel");
    CHECK(surfaces::export_rotary(panel, file));
    const std::string program = read_file(file);
    CHECK(program.find("G93") != std::string::npos && program.find("Y3.000000 B360.000000") != std::string::npos);
    CHECK(!b.button("rotaryRun")->isEnabled());

    // Any change of the setup takes the review away.
    set(b, "rotaryAngle", 15);
    CHECK(!b.button("rotaryExport")->isEnabled() && !view->isVisible() && !b.editor().preview_current() && !surfaces::export_rotary(panel, file));
    b.find<QCheckBox>("rotaryFixture")->setChecked(true);
    set(b, "rotaryMax", 0);
    CHECK(shown(b, "rotaryStatus").contains("must exceed") && b.find<QDoubleSpinBox>("rotaryMax")->value() == 300);
    set(b, "rotaryMax", 5);
    CHECK(preview() && shown(b, "rotaryStatus").contains("fixture") && !b.button("rotaryExport")->isEnabled());
    b.find<QCheckBox>("rotaryFixture")->setChecked(false);

    // A laser job on the simulator: only when it reports the axis, and only after its own confirmation.
    b.editor().act([&] {
        b.document().edit([](Document::Parts &parts) {
            parts.settings["mode"] = "laser";
            parts.objects.at(0).erase("depths");
            parts.objects.at(0)["powers"] = Json::parse("[[0.2,0.8,0.2]]");
        });
    });
    b.press("rotarySeam");
    CHECK(shown(b, "rotaryStatus").contains("power"));
    choose(b, "rotaryOutput", "A");
    CHECK(preview() && has_line(b.editor().preview(), "M4 S150") && shown(b, "rotaryAvailability").contains("Connect the matching simulator"));
    CHECK(!b.find<QCheckBox>("rotaryConfirmed")->isEnabled());
    b.press("connect");
    CHECK(b.until([&] { return b.find<QCheckBox>("rotaryConfirmed")->isEnabled(); }) && shown(b, "rotaryAvailability") == "Target: rotary simulator.");
    CHECK(!b.button("rotaryRun")->isEnabled());
    // The ordinary Run carries the setup, and is refused without the rotary confirmation.
    b.find<QCheckBox>("confirmed")->setChecked(true);
    b.press("run");
    CHECK(b.said().contains("Confirm the independent rotary drive") && !bool_of(b.editor().status(), "active"));
    b.find<QCheckBox>("rotaryConfirmed")->setChecked(true);
    b.press("rotaryRun");
    CHECK(b.until([&] { return shown(b, "rotaryStatus").contains("Submitted"); }) && idle(b));
    CHECK(b.until([&] { return number_of(b.editor().status(), "progress") == 100; }, 60000) && !b.find<QCheckBox>("rotaryConfirmed")->isChecked());
    CHECK(b.until([&] { return b.find<QCheckBox>("rotaryConfirmed")->isEnabled(); }));
    // What was said of the machine is not for the one connected since, however short the time between them was.
    b.find<QCheckBox>("rotaryConfirmed")->setChecked(true);
    b.find<QCheckBox>("confirmed")->setChecked(true);
    const double before = number_of(b.editor().status(), "connections");
    b.workstation.command("/api/disconnect", Json::object(), nullptr);
    b.workstation.command("/api/connect", Json{{"port", "simulator"}, {"protocol", string_of(b.document().settings(), "protocol")}}, nullptr);
    CHECK(b.until([&] { return number_of(b.editor().status(), "connections") == before + 1; }));
    CHECK(!b.find<QCheckBox>("rotaryConfirmed")->isChecked() && !b.find<QCheckBox>("confirmed")->isChecked());
    CHECK(b.until([&] { return b.find<QCheckBox>("rotaryConfirmed")->isEnabled(); }));
    b.find<QCheckBox>("rotaryConfirmed")->setChecked(true);
    b.find<QCheckBox>("confirmed")->setChecked(true);
    b.press("run");
    CHECK(b.says("Job sent") && idle(b));
    // Its tick names the work zero, and is for one job as the other is.
    CHECK(!b.find<QCheckBox>("rotaryConfirmed")->isChecked());
    // The ordinary preview is the flat job again.
    CHECK(previewed(b) && !b.editor().preview().contains("rotary") && !view->isVisible() && !b.button("rotaryExport")->isEnabled());
    b.press("connect");

    // The border, and a project saved and opened again.
    b.press("rotaryWorkspace");
    CHECK(std::fabs(b.document().number("height") - 31.41592653589793) < 1e-9);
    set(b, "rotaryCycles", 3);
    b.press("rotaryBorder");
    CHECK(b.document().objects().size() == 2 && name(b, 1) == "Periodic rotary border · 3 cycles" &&
          b.document().objects().at(1).at("paths").at(0).size() == 193);
    const QString project = b.folder.filePath("r.cncstudio.json");
    CHECK(b.window.save_to(project));
    b.act("new");
    CHECK(b.find<QDoubleSpinBox>("rotaryDiameter")->value() == 50 && b.find<QComboBox>("rotaryPost")->currentData() == "linuxcnc");
    CHECK(b.window.open(project) && b.find<QDoubleSpinBox>("rotaryDiameter")->value() == 10 && b.find<QDoubleSpinBox>("rotaryAngle")->value() == 15);
    // What the fields cannot show in full is not cut short when another is changed.
    b.editor().act([&] { b.document().set_extra("rotary", Json::parse(R"({"diameter":33.3333333333,"wrap_axis":"X","fixture":{"axial_min":-1.23456789}})")); });
    choose(b, "rotaryDirection", "-1");
    CHECK(b.document().extra("rotary").at("diameter") == Json(33.3333333333) &&
          b.document().extra("rotary").at("fixture").at("axial_min") == Json(-1.23456789) && b.document().extra("rotary").at("direction") == Json(-1));
}

void tiles() {
    Bench b(false);
    settings(b, {{"mode", "router"}, {"width", 600}, {"height", 300}, {"depth", 1.5}, {"step", 1.5}, {"feed", 900}, {"plunge", 200}});
    draw(b, R"([{"name":"R","paths":[[[20,20],[520,20],[520,280],[20,280],[20,20]]]},{"name":"L","paths":[[[20,20],[520,280]]]}])");
    b.editor().show_section("Tile an oversized job");
    b.press("tilePlan");
    CHECK(b.said() == "Generate a current preview first");
    CHECK(previewed(b));
    set(b, "tileWidth", 200);
    set(b, "tileHeight", 150);
    b.press("tilePlan");
    CHECK(b.says("6 tiles ready") && shown(b, "tileState").contains("6 tiles with cutting in a grid of 3 × 2, each 200 × 150 mm"));
    auto *panel = b.find<QWidget>("tilingPanel");
    const QString file = b.folder.filePath("tile.nc");
    CHECK(surfaces::export_tile(panel, 5, file));
    std::ifstream program(file.toStdString());
    const std::regex move("G[01] X([-0-9.]+) Y([-0-9.]+).*");
    int moves = 0;
    for (std::string line; std::getline(program, line);) {
        std::smatch at;
        if (!std::regex_match(line, at, move)) continue;
        const double x = QString::fromStdString(at[1]).toDouble(), y = QString::fromStdString(at[2]).toDouble();
        CHECK(x >= -1e-6 && x <= 200 && y >= -1e-6 && y <= 150);
        ++moves;
    }
    CHECK(moves > 2);
    picture(b, "surfaces-tiles", "tilePlan");
    b.press("connect");
    CHECK(idle(b));
    b.press("tile_run_0_0");
    CHECK(b.said().contains("Tick the check that work zero") && !bool_of(b.editor().status(), "active"));
    // Never cut level while the probed surface is to be followed.
    b.find<QCheckBox>("levelUse")->setChecked(true);
    b.find<QCheckBox>("confirmed")->setChecked(true);
    b.press("tile_run_0_0");
    CHECK(b.says("cannot follow a probed surface") && !b.find<QCheckBox>("confirmed")->isChecked() && !bool_of(b.editor().status(), "active"));
    b.find<QCheckBox>("levelUse")->setChecked(false);
    b.find<QCheckBox>("confirmed")->setChecked(true);
    b.press("tile_run_0_0");
    CHECK(b.says("Tile column 1, row 1 submitted") && !b.find<QCheckBox>("confirmed")->isChecked());
    CHECK(b.until([&] { return number_of(b.editor().status(), "progress") == 100 && !bool_of(b.editor().status(), "active"); }, 60000));
    const Json at = b.editor().status().at("position");
    CHECK(number_of(at, "x", -1) >= 0 && number_of(at, "x", 999) <= 200 && number_of(at, "y", 999) <= 150);
    b.editor().act([&] { b.document().move(0, 1, 0); });
    CHECK(!surfaces::export_tile(panel, 0, file) && b.said().contains("Divide the job into tiles again"));
    b.press("connect");
    // A job for a cylinder is not divided.
    b.editor().act([&] { b.document().set_extra("rotary", Json::parse(R"({"diameter":300,"postprocessor":"grblhal"})")); });
    b.press("rotaryPreview");
    CHECK(b.until([&] { return b.editor().preview_current(); }));
    b.press("tilePlan");
    CHECK(b.said().contains("does not apply to rotary"));
}

void fixtures() {
    Bench b(false);
    b.editor().show_section("Fixture clearance");
    b.press("fixtureLesson");
    CHECK(b.until([&] { return shown(b, "fixtureLessonResults").contains("holder touches Bridge clamp"); }));
    set(b, "fixtureLessonY", 40);
    CHECK(shown(b, "fixtureLessonResults").isEmpty());
    b.press("fixtureLesson");
    CHECK(b.until([&] { return shown(b, "fixtureLessonResults").contains("Clear of 1"); }));
    CHECK(b.document().extra("fixtureSetup").is_null());
    const auto type = [&](const char *name, const char *value) {
        auto *field = b.find<QLineEdit>(name);
        field->setText(value);
        emit field->editingFinished();
    };
    draw(b, R"([{"name":"R","paths":[[[10,10],[50,10],[50,40],[10,40],[10,10]]]}])");
    CHECK(previewed(b));
    b.press("fixtureCheck");
    CHECK(b.until([&] { return !shown(b, "fixtureResults").isEmpty(); }) &&
          !shown(b, "fixtureResults").contains("Clear"));  // nothing measured yet: refused, not passed
    for (const auto &[field, value] : {std::pair{"fixture_diameter", "2"},
                                       {"fixture_stickout", "4"},
                                       {"fixture_holder_diameter", "12"},
                                       {"fixture_holder_length", "15"},
                                       {"fixture_start_X", "0"},
                                       {"fixture_start_Y", "0"},
                                       {"fixture_start_Z", "4"}})
        type(field, value);
    b.press("fixtureAdd");
    CHECK(b.find<QLineEdit>("clamp0_name")->text() == "Clamp 1");
    type("clamp0_name", "Workshop clamp");
    for (const auto &[field, value] :
         {std::pair{"clamp0_min_X", "10"}, {"clamp0_max_X", "11"}, {"clamp0_min_Y", "10"}, {"clamp0_max_Y", "12"}, {"clamp0_min_Z", "-1"}})
        type(field, value);
    const Json saved = b.document().extra("fixtureSetup");
    CHECK(saved.at("fixtures").at(0).at("max").at(2).is_null() && saved.at("start") == Json::parse("[0,0,4]") &&
          saved.at("tool").at("holder_length") == Json(15));
    type("clamp0_max_Z", "10");
    CHECK(b.editor().preview_current());  // measuring a clamp changes no job
    b.press("fixtureCheck");
    CHECK(b.until([&] { return shown(b, "fixtureResults").contains("touches Workshop clamp"); }));
    picture(b, "surfaces-fixtures", "fixture_diameter");
    b.press("fixtureAdd");
    CHECK(b.document().extra("fixtureSetup").at("fixtures").size() == 2 && shown(b, "fixtureResults").isEmpty());
    b.press("clamp0_remove");
    CHECK(b.document().extra("fixtureSetup").at("fixtures").size() == 1 && b.find<QLineEdit>("clamp0_name")->text() == "Clamp 2");
    const QString project = b.folder.filePath("clamps.cncstudio.json");
    CHECK(b.window.isWindowModified() && b.window.save_to(project));
    b.act("new");
    CHECK(b.find<QLineEdit>("fixture_diameter")->text().isEmpty() && !b.window.findChild<QLineEdit *>("clamp0_name")->isVisible());
    CHECK(b.window.open(project) && b.find<QLineEdit>("fixture_holder_diameter")->text() == "12" &&
          b.document().extra("fixtureSetup").at("fixtures").size() == 1);
}

void view() {
    // A roof over a plate: what is in front hides what is behind, a click finds it, and the wheel keeps what it points at.
    kerfkite::desktop::View3D v;
    v.resize(400, 300);
    Mesh3D plate, roof;
    plate.points = {{0, 0, 0}, {40, 0, 0}, {40, 40, 0}, {0, 40, 0}};
    plate.triangles = {{0, 1, 2}, {0, 2, 3}};
    plate.groups = {4, 5};
    plate.color = Qt::red;
    roof.points = {{10, 10, 9}, {30, 10, 9}, {30, 30, 9}, {10, 30, 9}};
    roof.triangles = {{0, 1, 2}, {0, 2, 3}};
    roof.color = Qt::green;
    roof.edges = true;
    v.show(std::vector<Mesh3D>{plate, roof}, {});
    v.look(View3D::View::Top);
    const auto at = [&](double x, double y, double z) { return v.to_screen({static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)}); };
    CHECK(v.hit(at(20, 20, 9)).mesh == 1 && v.hit(at(5, 3, 0)).mesh == 0 && v.hit(at(5, 3, 0)).group == 4 && v.hit(at(3, 5, 0)).group == 5 &&
          v.hit({1, 1}).mesh == -1);
    QImage seen = v.picture({400, 300});
    CHECK(qGreen(seen.pixel(at(20, 22, 9).toPoint())) > 100 && qRed(seen.pixel(at(5, 3, 0).toPoint())) > 100);
    v.look(View3D::View::Bottom);
    CHECK(v.hit(at(20, 20, 0)).mesh == 0);
    v.look(View3D::View::Front);
    CHECK(at(0, 0, 9).y() < at(0, 0, 0).y() && at(40, 0, 0).x() > at(0, 0, 0).x());
    v.look(View3D::View::Right);  // from +X: +Y lies to the right
    CHECK(at(40, 40, 0).x() > at(40, 0, 0).x());
    v.look(View3D::View::Iso);
    const QPointF pointed = at(10, 10, 9);
    QWheelEvent wheel(pointed, v.mapToGlobal(pointed), {}, {0, 240}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(&v, &wheel);
    CHECK((at(10, 10, 9) - pointed).manhattanLength() < .01 && at(30, 30, 9) != pointed);
    const auto camera = v.camera();
    const auto key = [&](int pressed, Qt::KeyboardModifiers with = Qt::NoModifier) {
        QKeyEvent event(QEvent::KeyPress, pressed, with);
        QApplication::sendEvent(&v, &event);
        return v.camera();
    };
    CHECK(key(Qt::Key_F).zoom == 1 && key(Qt::Key_Left).yaw == -55 && key(Qt::Key_Right).yaw == -45 && key(Qt::Key_Up).pitch > 45);
    key(Qt::Key_F);  // the model turned, so it fits at another scale
    CHECK(key(Qt::Key_Right, Qt::ShiftModifier).shift == QPointF(32, 0) && v.camera().yaw == -45 && std::fabs(key(Qt::Key_Plus).zoom - 1.25) < 1e-9);
    CHECK(key(Qt::Key_7, Qt::KeypadModifier).pitch == 90 && key(Qt::Key_9, Qt::KeypadModifier).yaw == 180 && key(Qt::Key_0, Qt::KeypadModifier).yaw == -45 &&
          std::fabs(v.camera().zoom - 1.25) < 1e-9);
    v.turn(30, -10);
    v.fit();
    CHECK(std::fabs(v.camera().zoom - 1) < 1e-12);
    v.set_camera(camera);
    CHECK((at(10, 10, 9) - pointed).manhattanLength() < .01);
    v.set_perspective(true);
    CHECK(v.hit(at(20, 20, 9)).mesh == 1);
}

}  // namespace

void test_surfaces() {
    view();
    joinery();
    relief();
    rotary();
    tiles();
    fixtures();
}
