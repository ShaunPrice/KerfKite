#include <QLineEdit>
#include <QMimeData>
#include <QTreeWidget>

#include "../../desktop/drawing/core/geometry.hpp"
#include "../../desktop/drawing/core/rotation.hpp"
#include "../../desktop/drawing/core/shapes.hpp"
#include "bench.hpp"

using namespace bench;

namespace {

bool near(double a, double b, double slack = 1e-6) { return std::fabs(a - b) <= slack; }
bool near(const Box &a, const Box &b, double slack = 1e-6) {
    for (size_t i = 0; i < 4; ++i)
        if (!near(a[i], b[i], slack)) return false;
    return true;
}

struct Drawing : Bench {
    Drawing() : Bench(false) { shape_box(20, 20, 60, 30); }
    void mouse(QEvent::Type type, double x, double y, Qt::MouseButton one, Qt::MouseButtons held, Qt::KeyboardModifiers keys = Qt::NoModifier) {
        const QPointF at = canvas()->to_screen(x, y);
        QMouseEvent event(type, at, canvas()->mapToGlobal(at), one, held, keys);
        QApplication::sendEvent(canvas(), &event);
    }
    void press_at(double x, double y, Qt::KeyboardModifiers keys = Qt::NoModifier) { mouse(QEvent::MouseButtonPress, x, y, Qt::LeftButton, Qt::LeftButton, keys); }
    void move_to(double x, double y, Qt::KeyboardModifiers keys = Qt::NoModifier) { mouse(QEvent::MouseMove, x, y, Qt::NoButton, Qt::LeftButton, keys); }
    void let_go(double x, double y, Qt::KeyboardModifiers keys = Qt::NoModifier) { mouse(QEvent::MouseButtonRelease, x, y, Qt::LeftButton, Qt::NoButton, keys); }
    void click(double x, double y, Qt::KeyboardModifiers keys = Qt::NoModifier) {
        press_at(x, y, keys);
        let_go(x, y, keys);
    }
    void drag(double x, double y, double to_x, double to_y, Qt::KeyboardModifiers keys = Qt::NoModifier) {
        press_at(x, y, keys);
        move_to((x + to_x) / 2, (y + to_y) / 2, keys);
        move_to(to_x, to_y, keys);
        let_go(to_x, to_y, keys);
    }
    void key(int key, Qt::KeyboardModifiers keys = Qt::NoModifier) {
        QKeyEvent event(QEvent::KeyPress, key, keys);
        QApplication::sendEvent(canvas(), &event);
    }
    void set(const char *name, double value) { find<QDoubleSpinBox>(name)->setValue(value); }
    double field(const char *name) { return find<QDoubleSpinBox>(name)->value(); }
    void tick(const char *name, bool on) {
        if (find<QCheckBox>(name)->isChecked() != on) find<QCheckBox>(name)->click();
    }
    const Json &object(size_t index) { return document().objects().at(index); }
    std::string name(size_t index) { return object(index).at("name").get<std::string>(); }
    void picture(const char *name) {
        QApplication::processEvents();
        Bench::picture(name);
    }
    size_t count() { return document().objects().size(); }
    void close_up(double x, double y, double size) { canvas()->fit_box({x, y, x + size, y + size}); }
};

void shapes_and_canvas() {
    Drawing b;
    Document &d = b.document();
    // The web editor's shapes at the fields' place, on top of one another.
    for (const char *kind : {"rectangle", "ellipse", "line"}) b.press(kind);
    CHECK(b.count() == 3 && b.object(1).at("paths").at(0).size() == 129 && b.object(2).at("paths").at(0).size() == 2);
    for (size_t i = 0; i < 3; ++i) CHECK(near(d.bounds(i), {20, 20, 80, 50}));
    b.act("select_all");
    CHECK(b.editor().selection().size() == 3);
    b.press("remove");
    CHECK(b.count() == 0);

    // The eight handles, at a scale where they are well apart.
    b.press("rectangle");
    b.close_up(0, 0, 120);
    b.drag(80, 50, 90.04, 60);
    CHECK(near(d.bounds(0), {20, 20, 90, 60}) && b.field("shapeW") == 70 && b.field("object_w") == 70);
    b.drag(20, 40, 10, 5);  // the left side only
    CHECK(near(d.bounds(0), {10, 20, 90, 60}));
    b.drag(50, 20, 50, 100);  // never through itself
    CHECK(near(d.bounds(0), {10, 59.9, 90, 60}));
    b.act("undo");
    b.click(10, 30);
    b.drag(10, 60, -40, 500);  // and never off the bed
    CHECK(near(d.bounds(0), {0, 20, 90, 400}));
    b.act("undo");
    // A drag stops at the edge of the bed; Escape puts it back, and so does a change of the drawing.
    b.click(10, 30);
    b.drag(10, 30, -90, 30);
    CHECK(near(d.bounds(0), {0, 20, 80, 60}));
    const auto before = d.revision();
    b.press_at(0, 30);
    b.move_to(40, 50);
    b.key(Qt::Key_Escape);
    b.let_go(40, 50);
    CHECK(d.revision() == before);
    b.press_at(0, 30);
    b.move_to(40, 50);
    b.editor().act([&] { d.set("feed", 700); });
    b.let_go(40, 50);
    CHECK(near(d.bounds(0), {0, 20, 80, 60}));
    b.mouse(QEvent::MouseMove, 80, 60, Qt::NoButton, Qt::NoButton);  // and its handles are where it is again
    CHECK(b.canvas()->cursor().shape() == Qt::SizeBDiagCursor);
    b.press_at(0, 30);  // another choice made with the button held ends the drag
    b.move_to(40, 50);
    b.editor().select({});
    b.let_go(40, 50);
    CHECK(near(d.bounds(0), {0, 20, 80, 60}) && b.editor().selected() < 0);
    b.editor().select({0});
    b.press_at(0, 30);  // a hand that shakes moves nothing
    b.move_to(0.2, 30.1);
    b.let_go(0.2, 30.1);
    CHECK(near(d.bounds(0), {0, 20, 80, 60}));

    // Dropped from its button: at the pointer, wholly on the bed.
    const auto drop = [&](const char *shape, double x, double y) {
        QMimeData data;
        data.setData(kShapeMime, shape);
        const QPointF at = b.canvas()->to_screen(x, y);
        QDragEnterEvent enter(at.toPoint(), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(b.canvas(), &enter);
        CHECK(enter.isAccepted());
        QDropEvent event(at, Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(b.canvas(), &event);
    };
    b.shape_box(0, 0, 60, 30);
    drop("ellipse", 100, 40);
    CHECK(b.count() == 2 && near(d.bounds(1), {100, 40, 160, 70}, 0.6));
    drop("gear", 740, 390);
    CHECK(b.count() == 3 && near(d.bounds(2)[2], 750, .1) && b.name(2) == "Involute gear · 20 teeth");
    QMimeData file;
    file.setUrls({QUrl("file:///tmp/a.svg")});
    QDragEnterEvent other(QPoint(50, 50), Qt::CopyAction, &file, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(b.canvas(), &other);
    CHECK(near(b.field("shapeX"), 706));

    // Placed and sized by the fields.
    b.editor().select({0});
    b.shape_box(5, 6, 20, 10);
    b.press("move");
    b.press("scale");
    CHECK(near(d.bounds(0), {5, 6, 25, 16}));
    b.shape_box(5, 6, 20, 10);
    b.set("object_x", 740);
    CHECK(b.said().contains("exceeds work area") && b.field("object_x") == 5);
    b.set("object_y", -1);
    CHECK(b.said().contains("valid dimension") && b.field("object_y") == 6);
}

void gears_and_polygons() {
    Drawing b;
    Document &d = b.document();
    b.shape_box(20, 20, 60, 60);
    b.set("polygonSides", 5);
    b.set("polygonBore", 10);
    b.set("shapeRotation", 90);
    b.press("polygon");
    CHECK(b.name(0) == "5-sided polygon" && b.object(0).at("paths").size() == 2 && b.object(0).at("polygon").at("rotation") == Json(90));
    b.set("polygonSides", 8);  // the chosen polygon's own
    CHECK(b.name(0) == "8-sided polygon" && b.object(0).at("paths").at(1).size() == 9 && b.field("propertySides") == 8);
    b.set("polygonBore", 90);
    CHECK(b.said().contains("Centre hole must fit") && b.field("polygonBore") == 10);
    b.shape_box(100, 100, 60, 60);
    b.set("shapeRotation", 0);
    b.press("gear");
    CHECK(b.count() == 2 && b.said().contains("Involute gear added") && b.field("gearDiameter") == 44);
    // Moved with the mouse and then given other teeth, it stays where it was moved to.
    b.canvas()->fit_box({80, 80, 220, 220});
    const double cx = 122, cy = 122;
    b.press_at(cx + 21.5, cy + .5);
    b.move_to(cx + 40, cy + 20);
    b.let_go(cx + 51.5, cy + 30.5);
    b.move_to(cx, cy);
    const Box moved = d.bounds(1);
    CHECK(near(b.object(1).at("gear").at("x").get<double>(), moved[0], .1));
    b.set("propertyTeeth", 30);
    CHECK(b.name(1) == "Involute gear · 30 teeth" && b.field("gearDiameter") == 64 && b.said().startsWith("Object updated"));
    const Box grown = d.bounds(1);
    CHECK(near(grown[0] + grown[2], moved[0] + moved[2], .2) && near(grown[2] - grown[0], 64, .2));
    b.set("propertyModule", 40);
    CHECK(b.said().contains("work area") && b.field("propertyModule") == 2);
    CHECK(!b.find<QDoubleSpinBox>("object_w")->isEnabled());
    b.press_at(grown[2], grown[3]);  // its corner handle
    CHECK(b.said().contains("module"));
    b.let_go(grown[2], grown[3]);
    CHECK(near(d.bounds(1), grown));
    b.picture("drawing-gear");
    // The project opens with everything the web editor keeps.
    Document again;
    again.load(d.save());
    CHECK(again.objects() == d.objects());
}

void rotation() {
    Drawing b;
    Document &d = b.document();
    b.shape_box(100, 100, 40, 20);
    b.press("rectangle");
    b.canvas()->fit_box({60, 60, 180, 180});
    const double handle = 120 + 25 / b.canvas()->scale();
    const auto pivot = [&] { return rotation_pivot(b.object(0)); };
    // A quarter turn; with Shift, whole steps of 15 degrees.
    b.drag(120, handle, 170, 110);
    CHECK(near(d.bounds(0), {110, 90, 130, 130}, .3) && b.said().contains("Rotation applied"));
    b.act("undo");
    b.click(100, 115);
    b.drag(120, handle, 160, 108, Qt::ShiftModifier);
    CHECK(near(d.bounds(0), {110, 90, 130, 130}));
    b.act("undo");
    b.click(100, 115);
    // About a pivot of its own, which goes with the object and back to the centre by a double click.
    b.drag(120, 110, 100, 100);
    CHECK(near(pivot()[0], 100, .3) && b.object(0).contains("rotationPivot"));
    b.set("propertyPivotX", 100);
    b.set("propertyPivotY", 100);
    b.press("propertyPivotSet");
    b.set("propertyRotation", 90);
    b.press("propertyRotate");
    CHECK(near(d.bounds(0), {80, 100, 100, 140}) && near(pivot()[0], 100) && near(pivot()[1], 100));
    b.mouse(QEvent::MouseButtonDblClick, 100, 100, Qt::LeftButton, Qt::LeftButton);
    b.let_go(100, 100);
    CHECK(!b.object(0).contains("rotationPivot") && near(pivot()[0], 90));
    b.set("propertyPivotX", 800);
    b.press("propertyPivotSet");
    CHECK(b.said().contains("inside the work area"));
    // Never off the bed, by the mouse or by a number.
    b.set("object_x", 0);
    b.set("rotateAngle", 45);
    const Box there = d.bounds(0);
    b.press("rotateObject");
    CHECK(b.said().contains("exceeds the work area") && near(d.bounds(0), there));
}

void several() {
    Drawing b;
    Document &d = b.document();
    for (int i = 0; i < 3; ++i) {
        b.shape_box(20 + 70 * i, 20 + 30 * i, 40, 20 + 10 * i);
        b.press("rectangle");
    }
    b.shape_box(500, 300, 10, 10);
    b.press("ellipse");
    // Chosen with Shift on the canvas, the same ticks in the list.
    b.click(20, 25);
    b.click(90, 55, Qt::ShiftModifier);
    b.click(160, 85, Qt::ShiftModifier);
    auto *list = b.find<QListWidget>("layoutSelection");
    CHECK(b.editor().selection().size() == 3 && list->item(2)->checkState() == Qt::Checked && list->item(3)->checkState() == Qt::Unchecked);
    b.press("layout-top");
    CHECK(d.bounds(0)[3] == 120 && d.bounds(1)[3] == 120 && b.said().contains("3 objects arranged"));
    b.act("undo");
    b.press("layoutAll");
    list->item(3)->setCheckState(Qt::Unchecked);
    CHECK(b.editor().selection().size() == 3);
    b.find<QComboBox>("layoutReference")->setCurrentIndex(1);
    b.press("layout-distribute-x");
    CHECK(near(d.bounds(0)[0], 0) && near(d.bounds(1)[0], 355) && near(d.bounds(2)[2], 750));
    b.act("undo");
    b.press("layoutNone");
    b.press("layout-left");
    CHECK(b.said().contains("distinct objects"));

    // A group is dragged by any member and keeps the rest of each; a member is still sized alone.
    b.editor().select({0, 1});
    b.act("group");
    CHECK(b.object(0).at("layoutGroup") == b.object(1).at("layoutGroup") && !b.object(2).contains("layoutGroup"));
    b.click(700, 200);
    b.drag(90, 55, 100, 75);
    CHECK(near(d.bounds(0), {30, 40, 70, 60}, 1) && near(d.bounds(1)[0] - d.bounds(0)[0], 70) && near(d.bounds(2), {160, 80, 200, 120}));
    b.set("placement-x", 5);
    b.set("placement-y", 6);
    b.press("placement-move");
    CHECK(near(d.bounds(0), {5, 6, 45, 26}) && near(d.bounds(1)[0], 75));
    b.set("placement-x", 700);
    b.press("placement-move");
    CHECK(b.said().contains("entire group") && near(d.bounds(0)[0], 5));
    b.press("placement-ungroup");
    CHECK(!b.object(0).contains("layoutGroup") && !b.object(1).contains("layoutGroup") && !b.button("placement-move")->isEnabled());
    b.editor().select({0});
    b.press("placement-group");
    CHECK(b.said().contains("at least two"));
    b.editor().select({0, 1});
    b.act("group");
    b.editor().show_section("Align and distribute");
    b.picture("drawing-several");
}

void snapping() {
    Drawing b;
    Document &d = b.document();
    b.press("rectangle");
    b.shape_box(203.3, 107.7, 40, 20);
    b.press("rectangle");
    b.press("preview");
    CHECK(b.says("Preview ready"));
    b.tick("placement-grid", true);
    b.set("placement-pitch", 25);
    CHECK(b.editor().preview_current() && b.window.isWindowModified());  // no part of the job, but of the project
    CHECK(d.extra("placementSnap") == Json::parse(R"({"grid": true, "vertices": false, "pitch": 25})"));
    b.act("undo");  // the second shape, not the grid
    b.act("redo");
    CHECK(b.count() == 2 && b.field("placement-pitch") == 25);
    b.click(600, 300);
    b.drag(20.4, 20.4, 73, 48);  // taken by its corner: the corner goes to the grid
    CHECK(near(d.bounds(0), {75, 50, 135, 80}));
    b.drag(135, 80, 160, 104);
    CHECK(near(d.bounds(0), {75, 50, 150, 100}));
    b.click(600, 300);
    b.drag(75.2, 50.2, 90.3, 61.6, Qt::AltModifier);
    CHECK(near(d.bounds(0), {90.1, 61.4, 165.1, 111.4}, .11));
    b.tick("placement-vertices", true);
    const Box now = d.bounds(0);
    b.drag(now[2], now[1] + 25, 201, now[1] + 45);  // its right side goes level with the other's corner
    CHECK(near(d.bounds(0), {now[0], now[1], 203.3, now[3]}));
    b.click(600, 300);
    b.drag(now[0], now[1], 202, 106);
    CHECK(near(d.bounds(0)[0], 203.3) && near(d.bounds(0)[1], 107.7));
}

void lines_and_corners() {
    Drawing b;
    Document &d = b.document();
    const auto line = [&](double x, double y, double to_x, double to_y) {
        b.press("cornerDraw");
        b.click(x, y);
        b.click(to_x, to_y);
    };
    line(110, 110, 370, 110);
    line(240, 40, 240, 200);
    CHECK(b.count() == 2 && !b.find<QLabel>("cornerPrompt")->isVisible() && b.said().contains("line added"));
    const Json originals = d.objects();
    QLabel *prompt = b.find<QLabel>("cornerPrompt");
    b.press("cornerStart");
    b.click(150, 110);
    b.click(240, 175);
    CHECK(b.button("cornerApply")->isEnabled() && prompt->text().contains("green path") && d.objects() == originals);
    b.key(Qt::Key_Escape);
    CHECK(!prompt->isVisible() && !b.canvas()->tool());
    b.press("cornerStart");
    b.click(150, 110);
    b.click(240, 175);
    b.press("cornerBack");
    b.click(240, 70);
    b.picture("drawing-corner");
    b.press("cornerApply");
    CHECK(b.count() == 1 && b.object(0).at("paths").at(0).size() == 3 && b.said().contains("one continuous path"));
    b.act("undo");
    CHECK(d.objects() == originals);
    // What may not be joined says why; picking by numbers.
    b.editor().act([&] {
        d.edit([](Document::Parts &parts) { parts.objects.at(1)["operationSettings"] = Json::parse(R"({"feed": 333})"); });
    });
    b.press("cornerStart");
    b.set("cornerX", 150);
    b.set("cornerY", 110);
    b.press("cornerPick");
    b.click(240, 70);
    CHECK(prompt->text().contains("matching output") && !b.button("cornerApply")->isEnabled());
    b.click(600, 300);
    CHECK(prompt->text().contains("near a visible segment"));
    b.press("cornerCancel");
    b.press("cornerDraw");
    b.set("cornerX", 800);
    b.press("cornerPick");
    CHECK(prompt->text().contains("inside the work area"));
    b.find<QAbstractButton>("tab_layers")->click();
    CHECK(!b.canvas()->tool());
    b.find<QAbstractButton>("tab_design")->click();
}

void outlines() {
    Drawing b;
    Document &d = b.document();
    b.press("rectangle");
    b.shape_box(50, 30, 60, 40);
    b.press("rectangle");
    b.set("offsetDistance", 2);
    b.press("offsetObject");
    CHECK(b.until([&] { return b.count() == 3; }));
    CHECK(b.name(2) == "Offset Rectangle" && near(d.bounds(2), {48, 28, 112, 72}, .01));
    b.press("remove");
    b.editor().select({});
    b.press("unionObjects");
    CHECK(b.until([&] { return b.count() == 1; }));
    CHECK(b.name(0) == "union result" && near(d.bounds(0), {20, 20, 110, 70}) && b.object(0).at("paths").at(0).size() == 9);
    b.act("undo");
    // Only the chosen two of three, and refused for lines.
    b.shape_box(300, 300, 20, 20);
    b.press("line");
    b.editor().select({1, 0});
    b.act("subtract");
    CHECK(b.until([&] { return b.count() == 2; }));
    CHECK(b.name(0) == "difference result" && near(d.bounds(0), {20, 20, 80, 50}) && b.object(0).at("paths").at(0).size() == 7);
    b.press("layoutNone");
    b.press("unionObjects");
    CHECK(b.until([&] { return b.window.statusBar()->styleSheet().contains("bold"); }));
    CHECK(b.count() == 2);

    b.editor().select({0});
    b.press("arrayObject");
    CHECK(b.count() == 7 && near(d.bounds(6), {150, 55, 210, 85}));
    b.press("mirrorObject");
    CHECK(near(b.object(0).at("paths").at(0).at(0).at(0).get<double>(), 80) || near(b.object(0).at("paths").at(0).at(0).at(0).get<double>(), 50));
    b.shape_box(20, 200, 60, 30);
    b.press("bezierObject");
    CHECK(b.name(7) == "Bézier curve" && b.object(7).at("paths").at(0).size() == 81);

    // One vertex, by hand; the end of a ring goes with its start.
    b.shape_box(400, 100, 60, 40);
    b.press("rectangle");
    b.press("editNodes");
    CHECK(b.button("editNodes")->isChecked());
    b.drag(400, 100, 380, 90);
    CHECK(near(d.bounds(8), {380, 90, 460, 140}, 1) && b.object(8).at("paths").at(0).at(0) == b.object(8).at("paths").at(0).at(4));
    const auto before = d.revision();
    b.press_at(460, 140);
    b.move_to(500, 200);
    b.key(Qt::Key_Escape);
    b.let_go(500, 200);
    CHECK(d.revision() == before && b.canvas()->tool());
    b.press_at(460, 140);  // undone under the hand: nothing is written
    b.move_to(500, 200);
    b.act("undo");
    b.let_go(500, 200);
    CHECK(near(d.bounds(8), {400, 100, 460, 140}));
    b.act("redo");
    CHECK(d.revision() != before);
    b.editor().select({8});
    b.close_up(360, 70, 120);
    b.drag(405, 98, 425, 118);  // anywhere else the shape is dragged as always
    CHECK(near(d.bounds(8)[0], 400, 1));
    b.key(Qt::Key_Escape);
    CHECK(!b.canvas()->tool() && !b.button("editNodes")->isChecked());
    b.press("gear");
    b.press("editNodes");
    CHECK(b.said().contains("Regenerate gears") && !b.button("editNodes")->isChecked());
}

void layers_and_properties() {
    Drawing b;
    Document &d = b.document();
    b.press("rectangle");
    b.find<QAbstractButton>("tab_layers")->click();
    b.find<QLineEdit>("designLayerName")->setText("Finish");
    b.find<QLineEdit>("designLayerColor")->setText("#aa0000");
    b.press("designLayerCreate");
    auto *list = b.find<QTreeWidget>("designLayerList");
    CHECK(list->topLevelItemCount() == 2 && d.active_layer() != "default" && d.layers().at(1).at("name") == Json("Finish"));
    b.press("ellipse");  // new artwork goes on the chosen layer
    CHECK(d.color(1) == "#aa0000" && d.color(0) == "#176a9a");
    b.editor().select({0});
    b.press("designLayerAssign");
    CHECK(d.color(0) == "#aa0000");
    b.act("undo");
    b.editor().act([&] { d.set("feed", 250); });
    b.press("designLayerCapture");
    b.editor().act([&] { d.set("feed", 900); });
    CHECK(d.layers().at(1).at("settings").at("feed") == Json(250) && !d.layers().at(1).at("settings").contains("width"));
    CHECK(d.project().at("operations").at(1).at("feed") == Json(250) && d.project().at("operations").at(0).at("feed") == Json(900));
    b.press("designLayerEarlier");
    CHECK(d.project().at("operations").at(0).at("feed") == Json(250));
    // Hidden artwork is still cut; a layer whose output is off is not.
    list->topLevelItem(0)->setCheckState(1, Qt::Unchecked);
    CHECK(b.until([&] { return !d.visible(1); }));
    CHECK(d.output(1) && d.at(20, 35, 1) == 0);
    list->topLevelItem(0)->setCheckState(2, Qt::Unchecked);
    CHECK(b.until([&] { return !d.output(1); }));
    CHECK(d.project().at("operations").size() == 1);
    b.picture("drawing-layers");
    b.find<QLineEdit>("designLayerColor")->setText("red");
    b.press("designLayerRename");
    CHECK(b.said().contains("valid layer colour") && b.find<QLineEdit>("designLayerColor")->text() == "#aa0000");
    b.press("designLayerClear");
    CHECK(d.layers().at(0).at("settings").empty());
    b.press("designLayerDelete");
    CHECK(d.layers().size() == 1 && d.active_layer() == "default" && d.output(1) && d.visible(1));
    b.press("designLayerDelete");
    CHECK(b.said().contains("Keep the Default layer"));
    Document again;
    again.load(d.save());
    CHECK(again.layers() == d.layers());

    b.find<QAbstractButton>("tab_objects")->click();
    b.find<QListWidget>("objects")->setCurrentRow(1);
    CHECK(b.editor().selected() == 1);
    b.press("toggleOutput");
    CHECK(!d.output(1) && b.find<QListWidget>("objects")->item(1)->text() == "2. [OFF] Ellipse");
    b.press("earlier");
    CHECK(b.name(0) == "Ellipse" && b.editor().selected() == 0);
    b.act("properties");
    auto *name = b.find<QLineEdit>("propertyName");
    CHECK(name->isVisible() && name->text() == "Ellipse");
    name->setText("  Rim ");
    emit name->editingFinished();
    CHECK(b.name(0) == "Rim");
    name->setText(" ");
    emit name->editingFinished();
    CHECK(b.said().contains("Enter an object name") && name->text() == "Rim");
    b.find<QCheckBox>("propertyOutput")->click();
    CHECK(d.output(0) && b.find<QLabel>("propertyType")->text() == "Vector paths · 1 contours");
    b.picture("drawing-properties");
    b.editor().act([&] {
        d.edit([](Document::Parts &parts) { parts.objects.at(0)["operationSettings"] = Json::parse(R"({"feed": 77, "operation": "pocket"})"); });
    });
    CHECK(b.find<QLabel>("propertyMachining")->text() == "pocket · feed 77 mm/min · router");
    b.press("propertyCAM");
    CHECK(d.number("feed") == 77 && d.setting("operation") == Json("pocket"));
    // Set up for another machine: the work area stays this one's, and assigning the settings again puts the object right.
    b.press("assignOperation");
    b.editor().act([&] { d.set("width", 200), d.set("protocol", "fluidnc"), d.set("feed", 500); });
    b.press("propertyCAM");
    CHECK(d.number("width") == 200 && d.setting("protocol") == Json("fluidnc") && d.number("feed") == 77);
    b.press("assignOperation");
    CHECK(d.objects().at(0).at("operationSettings").at("width") == Json(200) && d.objects().at(0).at("operationSettings").at("protocol") == Json("fluidnc"));
}

// Lettering has depths too, but the same one everywhere unless it is tilted.
void lettering_is_resized() {
    Drawing b;
    const auto put = [&](const char *depths) {
        b.editor().act([&] {
            b.document().edit([&](Document::Parts &parts) {
                parts.objects = Json::parse(std::string(R"([{"name":"Text","textOptions":{"textValue":"L"},"paths":[[[20,20],[80,20],[80,50],[20,20]]],"depths":)") + depths + "}]");
            });
        });
        b.editor().select({0});
    };
    put("[[-2,-2,-2,-2]]");
    b.close_up(0, 0, 120);
    CHECK(b.find<QDoubleSpinBox>("object_w")->isEnabled());
    b.set("object_w", 40);
    CHECK(near(b.document().bounds(0), {20, 20, 60, 50}));
    b.drag(60, 50, 100, 90);
    CHECK(near(b.document().bounds(0), {20, 20, 100, 90}) && b.document().objects().at(0).at("depths") == Json::parse("[[-2,-2,-2,-2]]"));
    put("[[-2,-5,-5,-2]]");
    CHECK(!b.find<QDoubleSpinBox>("object_w")->isEnabled());
    b.drag(80, 50, 100, 90);
    CHECK(near(b.document().bounds(0), {20, 20, 80, 50}) && b.says("has depths for its size"));
}

// Escape ends a tool or a drag, and stops a machine that runs whatever else it ended.
void escape_stops() {
    Drawing b;
    b.press("rectangle");
    b.editor().act([&] { b.document().set("feed", 60); });
    b.press("connect");
    CHECK(b.until([&] { return b.state().contains("Idle"); }));
    const auto start = [&] {
        b.press("preview");
        CHECK(b.says("Preview ready"));
        b.find<QCheckBox>("confirmed")->setChecked(true);
        CHECK(b.until([&] { return b.button("run")->isEnabled(); }));
        b.press("run");
        CHECK(b.until([&] { return b.state().contains("Run"); }));
    };
    start();
    b.press("cornerDraw");
    b.key(Qt::Key_Escape);
    CHECK(!b.canvas()->tool() && b.said() == "Stop sent." && b.until([&] { return !b.state().contains("Run"); }));
    b.press("connect");
    CHECK(b.until([&] { return b.state() == "Not connected"; }));
    b.press("connect");
    CHECK(b.until([&] { return b.state().contains("Idle"); }));
    start();
    b.click(20, 35);
    b.press_at(20, 40);
    b.move_to(60, 60);
    b.key(Qt::Key_Escape);
    b.let_go(60, 60);
    CHECK(b.document().bounds(0)[0] == 20 && b.said() == "Stop sent." && b.until([&] { return !b.state().contains("Run"); }));
}

// 100,000 points: a drag only moves what is dragged, and the frames keep up with the hand.
void vast() {
    // A bed of any size, as a damaged file may give it, is drawn at once: its grid ends where Studio does.
    Drawing b;
    b.document().load(R"({"format": "pi-cnc-studio/1", "objects": [], "settings": {"width": 1e11, "height": 1e11}})");
    b.canvas()->refresh();
    b.canvas()->fit();
    QElapsedTimer timer;
    timer.start();
    b.canvas()->grab();
    CHECK(timer.elapsed() < 5000);
}

// The roughing of a relief: each pass has its depth where it is.
void depths_keep_their_size() {
    Drawing b;
    b.editor().act([&] {
        b.document().edit([](Document::Parts &parts) {
            parts.objects = Json::parse(R"([{"name":"Relief roughing","paths":[[[20,20],[80,20],[80,50]]],"depths":[[-1,-2,-3]]}])");
        });
    });
    b.close_up(0, 0, 120);
    b.click(50, 20);
    CHECK(b.editor().selected() == 0 && !b.find<QDoubleSpinBox>("object_w")->isEnabled() && b.find<QDoubleSpinBox>("object_x")->isEnabled());
    b.drag(80, 50, 100, 90);
    CHECK(near(b.document().bounds(0), {20, 20, 80, 50}) && b.says("has depths for its size"));
    b.set("shapeW", 90);
    b.press("scale");
    CHECK(near(b.document().bounds(0), {20, 20, 80, 50}) && b.says("has depths for its size"));
    b.set("object_x", 30);
    CHECK(near(b.document().bounds(0), {30, 20, 90, 50}));
}

void large() {
    Drawing b;
    Document &d = b.document();
    Json paths = Json::array();
    for (int k = 0; k < 100; ++k) {
        Path line;
        for (int i = 0; i < 990; ++i) line.push_back({50 + k * 3 + 1.4 * std::cos(i * .3), 50 + i * .2 + 1.4 * std::sin(i * .3)});
        paths.push_back(write_paths({line}).at(0));
    }
    b.editor().act([&] {
        d.edit([&](Document::Parts &parts) {
            Json object = Json::object();
            object["name"] = "Large";
            object["paths"] = paths;
            parts.objects.push_back(object);
            object["paths"] = Json::parse("[[[600,100],[700,100],[700,200],[600,200],[600,100]]]");
            parts.objects.push_back(object);
        });
    });
    QElapsedTimer timer;
    const auto frames = [&](const char *what, double x, double y, double dx, double dy) {
        b.click(x, y);
        b.press_at(x, y);
        double worst = 0, total = 0;
        for (int i = 1; i <= 20; ++i) {
            timer.start();
            b.move_to(x + dx * i / 20, y + dy * i / 20);
            b.canvas()->repaint();
            const double took = static_cast<double>(timer.nsecsElapsed()) / 1e6;
            if (i > 1) total += took, worst = std::max(worst, took);
        }
        timer.start();
        b.let_go(x + dx, y + dy);
        QApplication::processEvents();
        std::printf("large drawing, %s: %.1f ms a frame, %.1f at most, %.0f to set down\n", what, total / 19, worst, static_cast<double>(timer.nsecsElapsed()) / 1e6);
        CHECK(total / 19 < 60);
    };
    const Box small = d.bounds(1);
    frames("a small shape dragged", 600, 150, 30, 40);
    CHECK(near(d.bounds(1)[0], small[0] + 30, 1));
    const Box whole = d.bounds(0);
    frames("all of it dragged", 50, 90, 30, 40);
    CHECK(near(d.bounds(0)[0], whole[0] + 30, 1));
    b.click(d.bounds(0)[0], d.bounds(0)[1] + 2);
    frames("all of it sized", d.bounds(0)[2], d.bounds(0)[3], 20, 20);
    CHECK(near(d.bounds(0)[2], whole[2] + 50, 1.5));
    b.picture("drawing-large");
}

}  // namespace

void test_drawing() {
    shapes_and_canvas();
    depths_keep_their_size();
    lettering_is_resized();
    gears_and_polygons();
    rotation();
    several();
    snapping();
    lines_and_corners();
    outlines();
    layers_and_properties();
    escape_stops();
    vast();
    large();
}
