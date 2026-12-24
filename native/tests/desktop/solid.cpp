// The 3D CAD tab, the sketch editor, surfaces and STEP, and the assembly, worked as an operator would. The steps are
// those of the web editor's own acceptance lessons (validation/*_workflow.py).
#include <QDialog>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QToolButton>

#include "../../desktop/solid/ui/solid.hpp"
#include "../../desktop/view3d.hpp"
#include "bench.hpp"

using namespace bench;
namespace solid = kerfkite::desktop::solid;

namespace {

struct Shop : Bench {
    Shop() : Bench(false) { tab("3d_cad"); }
    ~Shop() {
        for (QDialog *each : window.findChildren<QDialog *>()) delete each;
    }
    void tab(const char *name) {
        find<QToolButton>((std::string("tab_") + name).c_str())->click();
        QApplication::processEvents();
    }
    // The fields of a form are made anew after a change: the one of that name that is in use.
    template <class T> T *in(const char *name) {
        QApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        for (T *found : window.findChildren<T *>(name))
            if (!found->isHidden()) return found;
        std::printf("no %s\n", name);
        ++failed;
        return nullptr;
    }
    void type(const char *name, const QString &words) {
        auto *line = in<QLineEdit>(name);
        if (!line) return;
        line->selectAll();
        if (words.isEmpty()) key(line, Qt::Key_Delete, QString());
        for (const QChar c : words) key(line, 0, QString(c));
        CHECK(line->text() == words);
    }
    static void key(QWidget *to, int code, const QString &words, Qt::KeyboardModifiers with = Qt::NoModifier) {
        QKeyEvent down(QEvent::KeyPress, code, with, words);
        QApplication::sendEvent(to, &down);
    }
    void click(const char *name) {
        auto *button = in<QAbstractButton>(name);
        CHECK(button && button->isEnabled());
        if (button) button->click();
        QApplication::processEvents();
    }
    void choose(const char *name, const QString &data) {
        auto *box = in<QComboBox>(name);
        if (!box) return;
        const int at = box->findData(data);
        CHECK(at >= 0);
        box->setCurrentIndex(at);
        emit box->activated(at);
    }
    void pick(const char *name, int at) {
        auto *box = in<QComboBox>(name);
        if (!box) return;
        CHECK(at < box->count());
        box->setCurrentIndex(at);
        emit box->activated(at);
    }
    void set(const char *name, double value) {
        if (auto *box = in<QDoubleSpinBox>(name)) box->setValue(value);
    }
    void add(const char *kind) {
        in<QComboBox>("solid-kind")->setCurrentIndex(in<QComboBox>("solid-kind")->findData(QString(kind)));
        click("solid-add");
    }
    void parameter(const char *name, const char *value) {
        type("solid-param-name", name);
        click("solid-add-param");
        type((std::string("solid-param-") + name).c_str(), value);
    }
    QString shown(const char *name) { return find<QLabel>(name)->text(); }
    bool shows(const char *name, const char *part) {
        const bool found = until([&] { return shown(name).contains(QString::fromUtf8(part)); });
        if (!found) std::printf("  %s says: %s\n", name, shown(name).toUtf8().constData());
        return found;
    }
    bool ready() { return until([&] { return shown("solid-status") == "Solid ready."; }) || (std::printf("  status: %s\n", shown("solid-status").toUtf8().constData()), false); }
    QWidget *page(const char *name) {
        QWidget *found = nullptr;
        until([&] {
            for (QDialog *each : window.findChildren<QDialog *>(name))
                if (each->isVisible()) found = each;
            return found != nullptr;
        });
        CHECK(found);
        return found;
    }
    bool gone(const char *name) {
        return until([&] {
            for (QDialog *each : window.findChildren<QDialog *>(name))
                if (each->isVisible()) return false;
            return true;
        });
    }
    // Opens the folded group that holds a field.
    static void unfold(QWidget *page, const char *inside) {
        for (QWidget *up = page->findChild<QWidget *>(inside); up && up != page; up = up->parentWidget())
            if (up->property("checkable").toBool()) up->setProperty("checked", true);
        QApplication::processEvents();
    }
    void shot(const char *name, QWidget *of) {
        if (!pictures.isEmpty()) of->grab().save(pictures + "/" + name + ".png");
    }
    static void mouse_on(QWidget *widget, QEvent::Type type, const QPointF &at) {
        const bool up = type == QEvent::MouseButtonRelease;
        QMouseEvent event(type, at, widget->mapToGlobal(at), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, up ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(widget, &event);
    }
    static void drag(QWidget *widget, const QPointF &from, const QPointF &to) {
        mouse_on(widget, QEvent::MouseButtonPress, from);
        mouse_on(widget, QEvent::MouseMove, (from + to) / 2);
        mouse_on(widget, QEvent::MouseMove, to);
        mouse_on(widget, QEvent::MouseButtonRelease, to);
    }
    // Runs what answers later, and what it said: empty when it was done.
    QString after(const std::function<void(const solid::Done &)> &start) {
        bool done = false;
        QString said;
        start([&](const QString &trouble) { said = trouble, done = true; });
        CHECK(until([&] { return done; }));
        return said;
    }
    Json part() { return document().extra("solidCAD"); }
    bool reopen() {
        const QString file = folder.filePath("part.cncstudio.json");
        const bool saved = window.save_to(file);
        window.document().clear();
        return saved && window.open(file);
    }
};

// What was typed into the part a moment ago is in the file, and is asked about when the window closes.
void typed_and_saved_at_once() {
    Shop b;
    b.parameter("width", "80");
    const QString file = b.folder.filePath("at-once.cncstudio.json");
    CHECK(b.window.save_to(file) && Json::parse(read_file(file)).at("extras").at("solidCAD").at("parameters").at("width") == Json("80"));
    b.until([] { return false; }, 500);
    CHECK(!b.window.isWindowModified());
    b.type("solid-param-width", "81");
    int asked = 0;
    QTimer cancel;
    QObject::connect(&cancel, &QTimer::timeout, [&] {
        if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
            if (box->button(QMessageBox::Discard)) ++asked, box->button(QMessageBox::Cancel)->click();
    });
    cancel.start(5);
    CHECK(!b.window.close() && asked == 1);
    b.document().mark_saved();
}

void lesson() {
    Shop b;
    CHECK(b.shown("solid-status").contains("Choose a feature type"));
    CHECK(!b.canvas()->isVisible() && b.find<QWidget>("solid-stage")->isVisible());
    b.click("solid-guide");
    CHECK(b.ready() && b.shown("solid-lesson-title").contains("1 of 3"));
    CHECK(!b.in<QPushButton>("solid-transfer")->isEnabled());  // practice is not machined
    b.type("solid-param-width", "80");
    CHECK(b.shows("solid-lesson-title", "2 of 3") && b.shown("solid-size") == QString::fromUtf8("80 \xc3\x97 32 \xc3\x97 6"));
    const QString bored = b.shown("solid-volume");
    b.find<QListWidget>("solid-tree")->setCurrentRow(1);
    b.click("solid-suppress");
    CHECK(b.shows("solid-instruction", "Choose Enable") && b.shown("solid-volume") == "15,360" && bored != "15,360");
    b.picture("solid-1-lesson");
    CHECK(b.document().extra("solidCAD").is_null());  // the project is untouched until it is kept
    b.click("solid-suppress");
    CHECK(b.shows("solid-lesson-title", "Plate tutorial complete"));
    b.click("solid-keep");
    CHECK(b.ready() && b.part().at("features").size() == 2 && b.part().at("parameters").at("width") == Json("80"));
    // A dimension nothing gives a value to.
    b.type("solid-param-width", "bad_dimension");
    CHECK(b.shows("solid-status", "Unknown parameter") && !b.in<QPushButton>("solid-transfer")->isEnabled());
    b.type("solid-param-width", "80");
    CHECK(b.ready());
    CHECK(b.reopen() && b.ready() && b.shown("solid-size").startsWith("80 "));
    // Another lesson, left: the part is as it was.
    const Json before = b.part();
    b.click("solid-guide");
    CHECK(b.ready());
    b.click("solid-exit");
    CHECK(b.ready() && b.part() == before && b.shown("solid-size").startsWith("80 "));

    b.find<QListWidget>("solid-tree")->setCurrentRow(1);
    b.choose("solid-f-pattern", "linear");
    CHECK(b.ready());
    const QString three = b.shown("solid-volume");
    b.type("solid-f-pattern-count", "2");
    CHECK(b.ready() && b.shown("solid-volume") != three);
    const QString file = b.folder.filePath("part.stl");
    CHECK(b.after([&](const solid::Done &done) { solid::export_stl(b.editor(), file, done); }).isEmpty());
    QFile stl(file);
    CHECK(stl.open(QIODevice::ReadOnly));
    const QByteArray bytes = stl.readAll();
    const auto byte = [&](int i) { return static_cast<unsigned>(static_cast<unsigned char>(bytes.at(80 + i))); };
    CHECK(bytes.size() > 84 && bytes.size() == static_cast<qsizetype>(84 + 50 * (byte(0) | byte(1) << 8 | byte(2) << 16)));
    for (const char *process : {"laser", "knife", "router"}) {
        b.tab("3d_cad");
        b.choose("solid-source", "section");
        b.set("solid-slice", 3);
        b.choose("solid-process", process);
        b.click("solid-transfer");
        CHECK(b.until([&] { return b.document().setting("mode") == Json(process) && b.document().objects().size() > 0; }));
        CHECK(b.canvas()->isVisible());
        b.press("preview");
        CHECK(b.says("Preview ready"));
    }
    CHECK(b.document().objects().size() == 3 && b.document().setting("operation") == Json("line"));
}

void edits() {
    Shop b;
    // Each kind of feature builds with its first values.
    for (const char *kind : {"box", "cylinder", "sphere", "extrude", "revolve", "loft"}) {
        b.add(kind);
        CHECK(b.ready());
        b.shot((std::string("solid-form-") + kind).c_str(), &b.window);
    }
    CHECK(b.part().at("features").size() == 6 && b.find<QListWidget>("solid-tree")->count() == 6);
    // The project steps back over them too, and the model follows.
    b.act("undo");
    CHECK(b.find<QListWidget>("solid-tree")->count() == 5 && b.ready());
    b.act("redo");
    CHECK(b.find<QListWidget>("solid-tree")->count() == 6 && b.ready());
    b.click("solid-undo");
    CHECK(b.part().at("features").size() == 5);
    b.click("solid-redo");
    CHECK(b.part().at("features").size() == 6);
    // What is typed at one go is one step.
    b.find<QListWidget>("solid-tree")->setCurrentRow(0);
    b.type("solid-f-size-0", "125");
    CHECK(b.ready() && b.part().at("features").at(0).at("size").at(0) == Json("125"));
    b.click("solid-undo");
    CHECK(b.in<QLineEdit>("solid-f-size-0")->text() == "60");
    b.click("solid-later");
    CHECK(b.part().at("features").at(1).at("id") == Json("box1") && b.find<QListWidget>("solid-tree")->currentRow() == 1);
    b.click("solid-earlier");
    b.type("solid-f-id", "base");
    CHECK(b.find<QListWidget>("solid-tree")->item(0)->text().startsWith("base"));
    b.find<QListWidget>("solid-tree")->setCurrentRow(1);
    b.click("solid-taper");
    b.type("solid-f-topRadius", "2");
    CHECK(b.ready() && b.part().at("features").at(1).at("topRadius") == Json("2"));
    b.click("solid-equal");
    b.choose("solid-f-op", "cut");
    b.choose("solid-f-pattern", "polar");
    CHECK(b.ready() && b.part().at("features").at(1).at("op") == Json("cut") && b.part().at("features").at(1).at("pattern").at("kind") == Json("polar"));
    b.type("solid-f-origin-2", "-3");
    b.find<QListWidget>("solid-tree")->setCurrentRow(3);
    b.click("solid-add-point");
    CHECK(b.part().at("features").at(3).at("points").size() == 4);
    b.click("solid-drop-point");
    CHECK(b.part().at("features").at(3).at("points").size() == 3 && !b.in<QPushButton>("solid-drop-point")->isEnabled());
    b.click("solid-remove");
    CHECK(b.part().at("features").size() == 5);
    b.type("solid-param-name", "9lives");
    b.click("solid-add-param");
    CHECK(b.shows("solid-status", "starting with a letter"));

    // The view: turned by hand, by keys and by command. It stays as it is while the part changes.
    auto *view = b.find<View3D>("solid-canvas");
    CHECK(b.ready());
    solid::camera(b.editor(), "top");
    CHECK(std::fabs(view->camera().pitch - 90) < 1e-9);
    Shop::key(view, Qt::Key_1, "1", Qt::KeypadModifier);
    CHECK(view->camera().pitch == 0 && view->camera().yaw == 0);
    solid::camera(b.editor(), "orbit", {15, 10});
    solid::camera(b.editor(), "zoom", {2});
    const Json turned = solid::camera(b.editor(), "pan", {5, -4});
    CHECK(std::fabs(turned.at("zoom").get<double>() - 2) < 1e-9 && turned.at("panX") == Json(5));
    b.type("solid-param-name", "size");
    b.click("solid-add-param");
    CHECK(b.ready());
    CHECK(std::fabs(solid::camera_state(b.editor()).at("zoom").get<double>() - 2) < 1e-6 && solid::camera_state(b.editor()).at("panY") == Json(-4));
    Shop::key(view, Qt::Key_F, "f");
    CHECK(solid::camera_state(b.editor()).at("zoom") == Json(1));
    solid::restore_camera(b.editor(), turned);
    CHECK(std::fabs(solid::camera_state(b.editor()).at("yaw").get<double>() - turned.at("yaw").get<double>()) < 1e-9);
    for (const auto &[command, arguments] : {std::pair<const char *, std::vector<double>>{"zoom", {-1}}, {"orbit", {1}}, {"sideways", {}}, {"pan", {1e9, 0}}}) {
        bool refused = false;
        try {
            solid::camera(b.editor(), command, arguments);
        } catch (const std::exception &) {
            refused = true;
        }
        CHECK(refused);
    }
    // A project whose model is of another kind is not touched.
    b.window.document().load(R"({"format": "pi-cnc-studio/1", "objects": [], "extras": {"solidCAD": {"version": 9}}})");
    emit b.editor().document_replaced();
    CHECK(b.shows("solid-status", "Unsupported CAD project format."));
    b.add("box");
    CHECK(b.part() == Json::parse(R"({"version": 9})"));
}

void commands() {
    // What the command line and the macros use.
    Shop b;
    const std::string cube = "cube([40,25,5]);";
    std::string made;
    CHECK(b.after([&](const solid::Done &done) {
        solid::apply_script(b.editor(), cube, Json(), solid::model(b.editor()), "", Json::parse(R"({"depth": 4})"), [&, done](const std::string &id) { made = id, done(QString()); }, done);
    }).isEmpty());
    CHECK(made == "script1" && b.ready() && b.shown("solid-size").startsWith("40 "));
    CHECK(solid::selected_script(b.editor()).at("source") == Json(cube));
    b.type("solid-script-depth", "6");
    emit b.in<QLineEdit>("solid-script-depth")->editingFinished();
    CHECK(b.part().at("features").at(0).at("scriptParameters").at("depth") == Json(6));
    const Json old = Json::parse(R"({"version":1,"parameters":{},"features":[]})");
    const auto script = [&](const std::string &source, const Json &id, const Json &expected) {
        return b.after([&](const solid::Done &done) { solid::apply_script(b.editor(), source, id, expected, "", Json(), [done](const std::string &) { done(QString()); }, done); });
    };
    CHECK(script(cube, Json("script1"), old).contains("The part changed"));
    CHECK(script("cube([1,2,", Json("script1"), solid::model(b.editor())).size() > 0 && b.part().at("features").at(0).at("source") == Json(cube));
    CHECK(script("cube([44,25,5]);", Json("script1"), solid::model(b.editor())).isEmpty() && b.ready() && b.shown("solid-size").startsWith("44 "));
    CHECK(b.after([&](const solid::Done &done) { solid::add_feature(b.editor(), Json::parse(R"({"kind":"box","op":"cut","size":[10,10,10]})"), done); }).isEmpty());
    CHECK(b.ready() && b.part().at("features").at(1).at("id") == Json("box1"));
    CHECK(!b.after([&](const solid::Done &done) { solid::add_feature(b.editor(), Json::parse(R"({"kind":"box","size":["nothing",10,10]})"), done); }).isEmpty());
    CHECK(b.part().at("features").size() == 2);
    solid::set_parameter(b.editor(), "wide", Json("20 * 2"));
    CHECK(b.part().at("parameters").at("wide") == Json("20 * 2"));
    bool opened = false;
    b.find<QListWidget>("solid-tree")->setCurrentRow(0);
    solid::set_script_opener(b.editor(), [&] { opened = true; });
    b.click("solid-edit-script");
    CHECK(opened && solid::shown(b.editor()));
    solid::show(b.editor(), false);
    CHECK(!solid::shown(b.editor()) && b.canvas()->isVisible());
}

void linked() {
    Shop b;
    b.add("box");
    CHECK(b.ready());
    b.choose("solid-source", "section");
    b.click("solid-transfer");
    CHECK(b.until([&] { return b.document().objects().size() == 1; }));
    const auto width = [&] { return b.document().bounds(0)[2] - b.document().bounds(0)[0]; };
    CHECK(width() == 60 && b.find<QPushButton>("solid-detach")->isVisibleTo(&b.window) && b.shown("solid-link-report").contains("linked to the current part"));
    b.picture("solid-2-linked");
    // Moved on the bed, it is made again where it stands.
    CHECK(b.editor().act([&] { b.document().move(0, 12.5, 3); }));
    b.tab("3d_cad");
    b.type("solid-f-size-0", "74");
    CHECK(b.ready() && width() == 74 && b.document().bounds(0)[0] == 22.5);
    b.type("solid-f-size-0", "bad_width");
    CHECK(b.shows("solid-status", "Unknown parameter"));
    b.press("preview");
    CHECK(b.said().contains("needs its CAD source rebuilt"));
    // Typed a moment ago, and asked for before it was built: still no job of the old shape.
    b.type("solid-f-size-0", "65");
    b.press("preview");
    CHECK(b.said().contains("needs its CAD source rebuilt"));
    CHECK(b.ready() && width() == 65);
    b.press("preview");
    CHECK(b.says("Preview ready"));
    // Nor is one started that was previewed before what has just been typed.
    b.press("connect");
    CHECK(b.until([&] { return b.state().contains("Idle"); }));
    b.find<QCheckBox>("confirmed")->setChecked(true);
    b.type("solid-f-size-0", "66");
    b.press("run");
    CHECK(b.said().contains("needs its CAD source rebuilt") && !kerfkite::desktop::bool_of(b.editor().status(), "active"));
    CHECK(b.ready() && width() == 66);
    b.type("solid-f-size-0", "65");
    CHECK(b.ready() && width() == 65);
    // Stepping back over the new outline and then over the edit leaves both as they were.
    b.act("undo");
    b.act("undo");
    CHECK(b.ready() && b.in<QLineEdit>("solid-f-size-0")->text() == "66" && width() == 66);
    b.press("preview");
    CHECK(b.says("Preview ready"));
    b.act("redo");
    b.act("redo");
    CHECK(b.ready() && width() == 65);
    // It no longer fits: said, and not machined.
    b.type("solid-f-size-0", "900");
    CHECK(b.shows("solid-status", "does not fit at its placement"));
    b.press("preview");
    CHECK(b.said().contains("needs its CAD source rebuilt"));
    b.type("solid-f-size-0", "70");
    CHECK(b.ready() && width() == 70);
    b.editor().select({0});
    b.tab("properties");
    b.click("solid-detach");
    CHECK(!b.document().objects().at(0).contains("solidLink"));
    b.tab("3d_cad");
    b.type("solid-f-size-0", "72");
    CHECK(b.ready() && width() == 70);
    // One left out of the job may wait.
    b.choose("solid-source", "project");
    b.click("solid-transfer");
    CHECK(b.until([&] { return b.document().objects().size() == 2; }));
    b.document().set_output(1, false);
    b.tab("3d_cad");
    b.type("solid-f-size-0", "nothing");
    CHECK(b.shows("solid-status", "Unknown parameter"));
    b.press("preview");
    CHECK(b.says("Preview ready"));
    b.set("solid-x", 700);
    b.type("solid-f-size-0", "72");
    CHECK(b.ready());
    b.click("solid-transfer");
    CHECK(b.shows("solid-status", "Set a placement that fits"));
}

void relief() {
    Shop b;
    b.window.document().load(R"({"format": "pi-cnc-studio/1", "objects": [], "extras": {"solidCAD": {"version": 1, "parameters": {"span": 36}, "features": [
        {"id": "part", "kind": "box", "op": "add", "size": ["span", 20, 4]}, {"id": "groove", "kind": "box", "op": "cut", "size": [18, 22, 3], "origin": [8, -1, 2]}]}}})");
    emit b.editor().document_replaced();
    CHECK(b.ready());
    solid::ReliefSource got;
    solid::set_relief_taker(b.editor(), [&](const solid::ReliefSource &source) { got = source; });
    b.choose("solid-process", "relief");
    b.set("solid-x", 22);
    b.set("solid-y", 33);
    b.click("solid-transfer");
    CHECK(b.until([&] { return !got.stl.empty(); }) && got.name == "solid-part.stl" && got.width == 36 && got.height == 20 && got.depth == 4 && got.x == 22 && !got.staged.is_null());
    CHECK(b.document().setting("mode") == Json("router"));
    // What the relief panel does with it: at half its size.
    Json data = Json::parse(R"({"x":22,"y":33,"width":18,"height":10,"depth":2,"tool_diameter":3,"stepover":1.5,"allowance":0,"tool_shape":"ball","resolution":20})");
    data["content_base64"] = QByteArray::fromStdString(got.stl).toBase64().toStdString();
    Json answer;
    b.workstation.ask("POST", "/api/relief", data, [&](const Json &result) { answer = result; });
    CHECK(b.until([&] { return !answer.is_null(); }) && answer.contains("paths"));
    const Json link = solid::relief_link(b.editor(), got.staged, data, answer);
    CHECK(link.at("kind") == Json("relief") && link.at("scale") == Json::parse("[0.5,0.5,0.5]"));
    b.editor().act([&] {
        Json object = Json::object();
        object["name"] = "Relief";
        object["paths"] = answer.at("paths");
        object["depths"] = answer.at("path_depths");
        object["solidLink"] = link;
        b.document().add_object(object);
    });
    const double before = b.document().bounds(0)[2];
    b.type("solid-param-span", "48");
    CHECK(b.until([&] { return std::fabs(b.document().bounds(0)[2] - before - 6) < 1e-6; }) && b.ready());
    CHECK(b.document().objects().at(0).at("solidLink").at("placement") == Json::parse("[22,33]"));
    bool refused = false;  // the part has changed since that STL was made
    try {
        solid::relief_link(b.editor(), got.staged, data, answer);
    } catch (const std::exception &e) {
        refused = std::string(e.what()).find("earlier CAD revision") != std::string::npos;
    }
    CHECK(refused);
    b.find<QCheckBox>("solid-link")->setChecked(false);
    got = {};
    b.click("solid-transfer");
    CHECK(b.until([&] { return !got.stl.empty(); }) && got.staged.is_null() && got.width == 48);
}

void sketch() {
    Shop b;
    b.parameter("span", "30");
    b.add("extrude");
    b.click("solid-add-point");
    const auto points = [&](const std::vector<std::pair<const char *, const char *>> &list) {
        for (size_t i = 0; i < list.size(); ++i) {
            b.type(("solid-f-point-" + std::to_string(i + 1) + "-0").c_str(), list[i].first);
            b.type(("solid-f-point-" + std::to_string(i + 1) + "-1").c_str(), list[i].second);
        }
    };
    points({{"0", "0"}, {"span", "20"}, {"0", "20"}, {"span", "0"}});
    CHECK(b.shows("solid-status", "crossing"));
    b.click("solid-sketch");
    QWidget *page = b.page("sketch-dialog");
    b.click("sketch-trim");
    CHECK(b.shown("sketch-status").contains("Retain 3 vertices"));
    b.shot("solid-3-trim", page);
    CHECK(!b.find<QPushButton>("sketch-apply")->isEnabled());
    b.click("sketch-cut");
    CHECK(b.in<QComboBox>("sketch-vertex")->count() == 3 && b.shown("sketch-status").contains("Trimmed loop ready"));
    b.click("sketch-apply");
    CHECK(b.gone("sketch-dialog") && b.ready());
    CHECK(b.in<QLineEdit>("solid-f-point-1-0")->text() == "cross_x(0,0,span,20,0,20,span,0)");
    b.type("solid-param-span", "40");
    CHECK(b.shows("solid-volume", "1,600"));
    b.click("solid-sketch");
    page = b.page("sketch-dialog");
    b.pick("sketch-vertex", 0);
    CHECK(b.shown("sketch-position").contains("= 20"));
    b.pick("sketch-vertex", 1);
    b.click("sketch-horizontal");
    CHECK(b.shown("sketch-position").contains("edge_y_1"));
    b.type("sketch-radius", "2");
    b.click("sketch-round");
    CHECK(b.shows("sketch-status", "fillet updated"));
    b.click("sketch-apply");
    CHECK(b.gone("sketch-dialog") && b.ready());
    CHECK(b.in<QLineEdit>("solid-f-point-2-1")->text() == "edge_y_1" && b.in<QLineEdit>("solid-f-point-3-1")->text() == "edge_y_1");
    b.type("solid-param-edge_y_1", "24");
    CHECK(b.ready());
    CHECK(b.reopen() && b.ready());
    b.click("solid-sketch");
    page = b.page("sketch-dialog");
    b.pick("sketch-vertex", 1);
    CHECK(b.in<QLineEdit>("sketch-radius")->text() == "2" && b.shown("sketch-position").contains("edge_y_1 = 24"));

    // By hand: a point drawn in, one dragged, and the loop left as it was.
    auto *plane = b.in<QWidget>("sketch-plane");
    const int before = b.in<QComboBox>("sketch-vertex")->count();
    Shop::mouse_on(plane, QEvent::MouseButtonPress, QPointF(plane->width() * 0.5, plane->height() * 0.93));
    Shop::mouse_on(plane, QEvent::MouseButtonRelease, QPointF(plane->width() * 0.5, plane->height() * 0.93));
    CHECK(b.in<QComboBox>("sketch-vertex")->count() == before + 1 && b.in<QComboBox>("sketch-vertex")->currentIndex() == 2);
    const QString placed = b.shown("sketch-position");
    Shop::drag(plane, QPointF(plane->width() * 0.5, plane->height() * 0.93), QPointF(plane->width() * 0.4, plane->height() * 0.85));
    CHECK(b.shown("sketch-position") != placed);
    b.click("sketch-remove");
    CHECK(b.in<QComboBox>("sketch-vertex")->count() == before);
    b.click("sketch-cancel");
    CHECK(b.gone("sketch-dialog") && b.part().at("features").at(0).at("points").size() == 3);
}

void constrained() {
    Shop b;
    b.parameter("plate_width", "24");
    b.parameter("plate_height", "13");
    b.add("extrude");
    b.click("solid-add-point");
    const char *corners[][2] = {{"0", "0"}, {"20", "0"}, {"19", "11"}, {"-1", "9"}};
    for (int i = 0; i < 4; ++i)
        for (int k = 0; k < 2; ++k) b.type(("solid-f-point-" + std::to_string(i + 1) + "-" + std::to_string(k)).c_str(), corners[i][k]);
    b.click("solid-sketch");
    QWidget *page = b.page("sketch-dialog");
    b.unfold(page, "sketch-relation-kind");
    const auto count = [&] { return b.in<QComboBox>("sketch-rel-list")->count(); };
    const auto relate = [&](const char *kind, int a, int second, const char *value, const char *y) {
        const int had = count();
        b.choose("sketch-relation-kind", kind);
        b.pick("sketch-ref-a", a);
        if (second >= 0) b.pick("sketch-ref-b", second);
        if (*value) b.type("sketch-val", value);
        if (*y) b.type("sketch-fixed-y", y);
        b.click("sketch-add-rel");
        return b.until([&] { return count() == had + 1; });
    };
    CHECK(relate("fixed", 0, -1, "0", "0"));
    CHECK(relate("fixed", 1, -1, "plate_width", "0"));
    CHECK(relate("distance", 1, 2, "plate_height", ""));
    CHECK(relate("perpendicular", 0, 1, "", ""));
    CHECK(relate("parallel", 0, 2, "", ""));
    CHECK(relate("equal", 0, 2, "", ""));
    CHECK(b.shown("sketch-dof") == "Fully constrained");
    b.shot("solid-4-relations", page);
    b.choose("sketch-relation-kind", "distance");
    b.pick("sketch-ref-a", 1);
    b.pick("sketch-ref-b", 2);
    b.type("sketch-val", "28");
    b.click("sketch-add-rel");
    CHECK(b.shows("sketch-status", "Cannot satisfy sketch constraint") && count() == 6);
    b.pick("sketch-rel-list", 2);
    CHECK(b.in<QLineEdit>("sketch-val")->text() == "plate_height");
    b.type("sketch-val", "plate_height + 1");
    b.click("sketch-change-rel");
    CHECK(b.until([&] { return b.in<QComboBox>("sketch-rel-list")->itemText(2).contains("plate_height + 1"); }));
    b.click("sketch-apply");
    CHECK(b.shows("solid-volume", "2,688"));
    b.type("solid-param-plate_width", "30");
    CHECK(b.shows("solid-volume", "3,360"));
    CHECK(b.reopen() && b.shows("solid-volume", "3,360"));
    b.click("solid-sketch");
    page = b.page("sketch-dialog");
    b.unfold(page, "sketch-relation-kind");
    CHECK(count() == 6);
    b.pick("sketch-rel-list", 5);
    b.click("sketch-remove-rel");
    CHECK(b.shows("sketch-dof", "1 remaining"));
    b.pick("sketch-vertex", 0);
    b.click("sketch-remove");
    CHECK(b.shown("sketch-status").contains("before changing its vertex"));
    b.click("sketch-cancel");
    CHECK(b.gone("sketch-dialog"));
}

void curved() {
    Shop b;
    b.parameter("arch_rise", "4");
    b.add("extrude");
    b.click("solid-add-point");
    const char *corners[][2] = {{"0", "0"}, {"20", "0"}, {"20", "10"}, {"0", "10"}};
    for (int i = 0; i < 4; ++i)
        for (int k = 0; k < 2; ++k) b.type(("solid-f-point-" + std::to_string(i + 1) + "-" + std::to_string(k)).c_str(), corners[i][k]);
    b.type("solid-f-height", "5");
    b.click("solid-sketch");
    QWidget *page = b.page("sketch-dialog");
    b.pick("sketch-vertex", 2);
    b.unfold(page, "sketch-control-0-0");
    b.type("sketch-control-0-0", "40/3");
    b.type("sketch-control-0-1", "10+arch_rise");
    b.type("sketch-control-1-0", "20/3");
    b.type("sketch-control-1-1", "10+arch_rise");
    b.click("sketch-save-curve");
    CHECK(b.shows("sketch-status", "Cubic edge updated."));
    b.shot("solid-5-curve", page);
    b.click("sketch-apply");
    CHECK(b.shows("solid-volume", "1,199."));
    b.type("solid-param-arch_rise", "8");
    CHECK(b.shows("solid-volume", "1,399."));
    CHECK(b.reopen() && b.ready());
    b.click("solid-sketch");
    page = b.page("sketch-dialog");
    b.pick("sketch-vertex", 2);
    b.unfold(page, "sketch-control-0-0");
    CHECK(b.in<QLineEdit>("sketch-control-0-1")->text() == "10+arch_rise");
    b.type("sketch-control-0-0", "14");
    b.type("sketch-control-0-1", "18");
    b.click("sketch-save-curve");
    CHECK(b.shows("sketch-status", "Cubic edge updated."));
    b.in<QCheckBox>("sketch-tangent-start")->setChecked(true);
    b.click("sketch-save-curve");
    CHECK(b.until([&] { return b.workstation.idle(); }));
    b.until([] { return false; }, 50);  // its answer too
    CHECK(b.shown("sketch-status") == "Cubic edge updated.");
    b.click("sketch-remove");
    CHECK(b.shown("sketch-status").contains("affected cubic edge"));
    b.click("sketch-apply");
    CHECK(b.gone("sketch-dialog") && b.ready());
}

void loft() {
    Shop b;
    b.add("loft");
    CHECK(b.ready());
    b.parameter("outlet_dia", "18");
    b.type("solid-f-baseWidth", "40");
    b.type("solid-f-baseDepth", "24");
    b.type("solid-f-height", "20");
    b.type("solid-f-offset-0", "4");
    b.type("solid-f-topWidth", "outlet_dia");
    CHECK(b.ready());
    b.choose("solid-source", "section");
    b.set("solid-slice", 10);
    b.click("solid-transfer");
    CHECK(b.until([&] { return b.document().objects().size() == 1; }));
    const auto is = [&](double width, double height) {
        const Box box = b.document().bounds(0);
        return std::fabs(box[2] - box[0] - width) < 0.01 && std::fabs(box[3] - box[1] - height) < 0.01;
    };
    CHECK(is(29, 21));
    b.tab("3d_cad");
    b.type("solid-param-outlet_dia", "22");
    CHECK(b.ready() && is(31, 23));
}

void surfaces() {
    qputenv("KERFKITE_STEP", "none");  // without the add-on, also where one was built beside this program
    Shop b;
    qunsetenv("KERFKITE_STEP");
    const auto held = [&] { return b.document().extra("cadExchange"); };
    b.click("cad-exchange-open");
    QWidget *page = b.page("exchange-dialog");
    CHECK(b.shows("exchange-status", "1 faces"));
    b.shot("solid-6-surface", page);
    auto *seen = b.find<View3D>("exchange-canvas");
    CHECK(std::fabs(seen->camera().zoom - 1) < 1e-9 && QLineF(seen->to_screen({0, 0, 0}), seen->to_screen({60, 0, 0})).length() > 100);
    b.click("exchange-guide");
    CHECK(b.until([&] { return b.shown("exchange-status").contains("faces"); }));
    b.set("exchange-Z", 12);
    b.click("exchange-apply");
    CHECK(b.shows("exchange-instruction", "Turn the patch") && held().is_null());
    // Without the add-on, STEP says what it needs; with it, a part goes to a file and comes back as geometry.
    const QString file = b.folder.filePath("sheet.step");
    const QString told = b.after([&](const solid::Done &done) {
        solid::export_step(b.editor(), Json::parse(R"({"model":{"version":1,"features":[{"kind":"box","id":"a","size":[7,5,3]}]}})"), file, done);
    });
    if (!told.contains("Open CASCADE")) {
        CHECK(QFile::exists(file));
        Shop other;
        CHECK(other.editor().open_file(file) && other.until([&] { return !other.document().extra("cadExchange").is_null(); }, 30000));
        other.page("exchange-dialog");
        other.shows("exchange-status", "solids");
        std::printf("STEP came back as: %s\n", other.shown("exchange-status").toUtf8().constData());
        CHECK(other.shown("exchange-status").contains("6 faces") && other.shown("exchange-status").contains("7.00"));
        other.document().mark_saved();
    }
    b.click("exchange-lesson-exit");
    CHECK(b.shows("exchange-status", "faces"));
    b.pick("exchange-point", 5);
    b.set("exchange-Z", 12);
    b.click("exchange-apply");
    CHECK(b.until([&] { return !held().is_null() && held().at("surface").at("poles").at(1).at(1).at(2) == Json(12); }));
    b.choose("exchange-basis", "bspline");
    b.set("exchange-du", 2);
    b.set("exchange-weight", 2.5);
    b.click("exchange-apply");
    CHECK(b.until([&] { return held().at("surface").contains("weights") && held().at("surface").at("weights").at(1).at(1) == Json(2.5); }));
    b.click("exchange-row");
    CHECK(b.until([&] { return held().at("surface").at("poles").size() == 5; }));
    b.click("exchange-append");
    CHECK(b.shows("exchange-status", "2 faces"));
    b.choose("exchange-continuity", "tangent");
    CHECK(b.until([&] { return held().at("surface").at("patches").at(1).at("continuity") == Json("tangent"); }) && b.find<QLabel>("exchange-driven")->isVisible());
    b.set("exchange-u0", 0.1);
    b.set("exchange-u1", 0.9);
    b.click("exchange-trim");
    CHECK(b.until([&] { return held().at("surface").at("trim").at(0) == Json(0.1); }));
    b.click("exchange-outline");
    QWidget *outline = b.page("outline-dialog");
    b.click("outline-square");
    b.click("outline-hole");
    b.in<QPlainTextEdit>("outline-points")->setPlainText("0.35,0.25\n0.68,2");
    CHECK(b.shown("outline-status").contains("between 0 and 1"));
    b.in<QPlainTextEdit>("outline-points")->setPlainText("0.35,0.25\n0.68,0.25\n0.54,0.56");
    b.shot("solid-7-outline", outline);
    b.click("outline-apply");
    CHECK(b.gone("outline-dialog") && held().at("surface").at("boundary").at(1).size() == 3);
    b.shot("solid-8-sheet", page);
    // A crop the kernel refuses leaves the last sound one.
    const Json sound = held();
    b.set("exchange-u0", 0.9);
    b.set("exchange-u1", 0.1);
    b.click("exchange-trim");
    CHECK(b.until([&] { return b.shown("exchange-status").size() > 0 && !b.shown("exchange-status").contains("faces") && !b.shown("exchange-status").startsWith("Building"); }));
    CHECK(held() == sound);
    solid::ReliefSource got;
    solid::set_relief_taker(b.editor(), [&](const solid::ReliefSource &source) { got = source; });
    CHECK(b.until([&] { return b.in<QPushButton>("exchange-relief")->isEnabled(); }));
    b.click("exchange-relief");
    CHECK(b.gone("exchange-dialog") && got.name == "geometry.stl" && got.stl.size() > 84 && got.staged.is_null());
    CHECK(b.reopen());
    b.tab("3d_cad");
    b.click("cad-exchange-open");
    const QPointer<QWidget> last = b.page("exchange-dialog");
    CHECK(b.shows("exchange-status", "2 faces"));
    // The relief is ready while the dialog asks something else: it closes after that, and not from under the question.
    const Json two = held();
    got = {};
    auto *relief = b.in<QPushButton>("exchange-relief"), *remove = b.in<QPushButton>("exchange-remove");
    relief->click();
    bool there = false;
    QTimer::singleShot(0, &b.window, [&] {
        b.until([&] { return !got.name.isEmpty(); });
        b.until([] { return false; }, 100);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        there = last;
    });
    remove->click();
    CHECK(there && b.gone("exchange-dialog") && got.name == "geometry.stl" && held() == two);
}

#ifdef Q_OS_UNIX
// The STEP add-on's part of the conversation, by a stand-in: what it is asked and what is done with its answers.
void step() {
    QTemporaryDir folder;
    const QString program = folder.filePath("kerfkite-step");
    QFile script(program);
    CHECK(script.open(QIODevice::WriteOnly));
    script.write("#!/bin/sh\nread -r asked\ncase \"$asked\" in\n*'\"inspect\"'*) echo '{\"vertices\":[[0,0,0],[40,0,0],[0,20,0],[0,0,5]],\"triangles\":[[0,2,1],[0,1,3],[1,2,3],[2,0,3]],"
                 "\"bounds\":[0,0,0,40,20,5],\"area\":1,\"volume\":666.6,\"faces\":6,\"solids\":1,\"solidOnly\":true}';;\n*) echo '{\"step\":\"SVNPLTEwMzAzLTIxOwo=\"}';;\nesac\n");
    script.close();
    script.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    qputenv("KERFKITE_STEP", program.toUtf8());
    Shop b;
    qunsetenv("KERFKITE_STEP");
    const QString file = folder.filePath("plate.stp");
    QFile given(file);
    CHECK(given.open(QIODevice::WriteOnly));
    given.write("ISO-10303-21;\nHEADER;\nENDSEC;\nEND-ISO-10303-21;\n");
    given.close();
    CHECK(b.editor().open_file(file));
    b.page("exchange-dialog");
    CHECK(b.shows("exchange-status", "plate.stp") && b.shows("exchange-status", "6 faces"));
    CHECK(b.document().extra("cadExchange").at("reference").at("name") == Json("plate.stp"));
    const QString out = folder.filePath("out.step");
    CHECK(b.after([&](const solid::Done &done) {
        Json what = Json::object();
        what["content"] = b.document().extra("cadExchange").at("reference").at("content");
        solid::export_step(b.editor(), what, out, done);
    }).isEmpty());
    QFile written(out);
    CHECK(written.open(QIODevice::ReadOnly) && written.readAll() == "ISO-10303-21;\n");
    b.click("exchange-add");
    CHECK(b.gone("exchange-dialog") && b.ready());
    CHECK(b.shown("solid-size") == QString::fromUtf8("40 \xc3\x97 20 \xc3\x97 5") && b.part().at("features").at(0).at("kind") == Json("step"));
    CHECK(!b.document().extra("cadExchange").contains("reference") || b.document().extra("cadExchange").at("reference").is_null());
}
#endif

void assembled() {
    Shop b;
    b.click("assembly-open");
    QWidget *page = b.page("assembly-editor");
    b.click("assembly-example");
    CHECK(b.shows("assembly-status", "No interference detected"));
    b.shot("solid-9-assembly", page);
    b.type("assembly-parent-origin", "24,15,0");
    b.click("assembly-solve");
    CHECK(b.shows("assembly-status", "Bearing plate \xc3\x97 Shaft"));
    b.shot("solid-10-overlap", page);
    b.type("assembly-parent-origin", "24,15");
    b.click("assembly-solve");
    CHECK(b.shown("assembly-status").contains("three comma-separated numbers"));
    b.type("assembly-parent-origin", "20,15,0");
    b.type("assembly-extra-parent", "0,0,8");
    b.type("assembly-extra-child", "0,0,2");
    b.click("assembly-add-relation");
    CHECK(b.shows("assembly-status", "No interference"));
    b.click("assembly-apply");
    CHECK(b.gone("assembly-editor"));
    const Json saved = b.document().extra("assembly");
    CHECK(saved.at("mates").at(0).at("parentFrame").at("origin").at(0) == Json(20) && saved.at("constraints").size() == 1);
    CHECK(b.reopen());
    b.tab("3d_cad");
    b.add("box");
    CHECK(b.ready());
    b.click("assembly-open");
    b.page("assembly-editor");
    CHECK(b.shows("assembly-status", "No interference") && b.in<QLabel>("assembly-relations")->text().contains("Shaft"));
    b.click("assembly-remove");
    CHECK(b.shown("assembly-status").contains("Remove additional mates"));
    b.click("assembly-add");
    CHECK(b.until([&] { return b.in<QComboBox>("assembly-part")->currentText() == "Part 1"; }));
    b.type("assembly-name", "Shaft");
    b.click("assembly-rename");
    CHECK(b.shown("assembly-status").contains("unique"));
    b.type("assembly-name", "Lid");
    b.click("assembly-rename");
    CHECK(b.in<QComboBox>("assembly-part")->currentText() == "Lid");
    b.click("assembly-close");
    CHECK(b.gone("assembly-editor") && b.document().extra("assembly") == saved);
}

}  // namespace

void test_solid() {
    typed_and_saved_at_once();
    lesson();
    edits();
    commands();
    linked();
    relief();
    sketch();
    constrained();
    curved();
    loft();
    surfaces();
#ifdef Q_OS_UNIX
    step();
#endif
    assembled();
}
